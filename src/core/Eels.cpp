#include "Eels.h"
#include "Xray.h"
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <fftw3.h>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <omp.h>
#include <set>
#include <cstdlib>
#include <cstdio>

namespace Eels {

// ======================================================================= data
int Data::channel(double e) const {
    const long c = std::lround((e - e0) / de);
    return int(std::clamp<long>(c, 0, std::max(0, n - 1)));
}

std::vector<double> Data::spectrum(int x, int y) const {
    std::vector<double> s(static_cast<size_t>(n));
    x = std::clamp(x, 0, w - 1);
    y = std::clamp(y, 0, h - 1);
    const size_t p = pixels(), o = size_t(y) * w + x;
    for (int c = 0; c < n; ++c) s[size_t(c)] = d[size_t(c) * p + o];
    return s;
}

std::vector<double> Data::sum(const QRect& r0) const {
    const QRect r = r0.isNull() ? QRect(0, 0, w, h) : r0.intersected(QRect(0, 0, w, h));
    std::vector<double> s(size_t(n), 0.0);
    const size_t p = pixels();
#pragma omp parallel for schedule(static)
    for (int c = 0; c < n; ++c) {
        double acc = 0;
        const float* plane = d.data() + size_t(c) * p;
        for (int y = r.top(); y <= r.bottom(); ++y)
            for (int x = r.left(); x <= r.right(); ++x) acc += plane[size_t(y) * w + x];
        s[size_t(c)] = acc;
    }
    return s;
}

std::vector<double> Data::axis() const {
    std::vector<double> a(static_cast<size_t>(n));
    for (int c = 0; c < n; ++c) a[size_t(c)] = energy(c);
    return a;
}

namespace {
// channel range [c0, c1) of an energy window
void range(double e0, double de, int n, double a, double b, int& c0, int& c1) {
    if (b < a) std::swap(a, b);
    c0 = int(std::clamp<long>(std::lround((a - e0) / de), 0, n));
    c1 = int(std::clamp<long>(std::lround((b - e0) / de), 0, n));
    if (c1 <= c0) c1 = std::min(n, c0 + 1);
}

// progress from inside an OpenMP loop: counter + one reporting thread; returns false to cancel
struct Progress {
    const std::function<bool(int, int)>& f;
    int total;
    std::atomic<int> done{0};
    std::atomic<bool> cancel{false};
    bool step() {
        const int d = ++done;
        if (f && omp_get_thread_num() == 0 && (d % 64 == 0 || d == total))
            if (!f(d, total)) cancel = true;
        return !cancel;
    }
};

// ---- FFT (FFTW single precision; plans cached per size, created under a lock, executed thread-safely)
struct Plan {
    int n = 0;
    fftwf_plan fwd = nullptr, inv = nullptr;
};
const Plan& plan(int n) {
    static std::mutex m;
    static std::map<int, Plan> cache;
    std::lock_guard<std::mutex> l(m);
    auto it = cache.find(n);
    if (it != cache.end()) return it->second;
    Plan p;
    p.n = n;
    float* r = fftwf_alloc_real(size_t(n));
    fftwf_complex* c = fftwf_alloc_complex(size_t(n / 2 + 1));
    p.fwd = fftwf_plan_dft_r2c_1d(n, r, c, FFTW_ESTIMATE);
    p.inv = fftwf_plan_dft_c2r_1d(n, c, r, FFTW_ESTIMATE);
    fftwf_free(r);
    fftwf_free(c);
    return cache.emplace(n, p).first->second;
}
using cvec = std::vector<std::complex<double>>;
struct Buf {  // aligned scratch for one transform size
    int n;
    float* r;
    fftwf_complex* c;
    explicit Buf(int n_) : n(n_), r(fftwf_alloc_real(size_t(n_))), c(fftwf_alloc_complex(size_t(n_ / 2 + 1))) {}
    ~Buf() { fftwf_free(r); fftwf_free(c); }
    Buf(const Buf&) = delete;
    Buf& operator=(const Buf&) = delete;
};
cvec rfft(const std::vector<double>& x, int n, Buf& b) {
    for (int i = 0; i < n; ++i) b.r[i] = i < int(x.size()) ? float(x[size_t(i)]) : 0.f;
    fftwf_execute_dft_r2c(plan(n).fwd, b.r, b.c);
    cvec out(size_t(n / 2 + 1));
    for (size_t k = 0; k < out.size(); ++k) out[k] = {b.c[k][0], b.c[k][1]};
    return out;
}
std::vector<double> irfft(const cvec& X, int n, Buf& b) {
    for (size_t k = 0; k < X.size(); ++k) { b.c[k][0] = float(X[k].real()); b.c[k][1] = float(X[k].imag()); }
    fftwf_execute_dft_c2r(plan(n).inv, b.c, b.r);
    std::vector<double> out(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) out[size_t(i)] = b.r[i] / double(n);
    return out;
}
int fastSize(int n) {  // smallest 2^a 3^b 5^c ≥ n
    for (int m = std::max(n, 1);; ++m) {
        int k = m;
        for (int f : {2, 3, 5}) while (k % f == 0) k /= f;
        if (k == 1) return m;
    }
}

// Hann taper of both ends (HyperSpy hanning_taper defaults: 2 % of the channels, at least 20)
int hannTaper(std::vector<double>& s) {
    const int n = int(s.size());
    int ch = std::max(20, int(std::lround(n * 0.02)));
    ch = std::min(ch, n / 2);
    for (int i = 0; i < ch; ++i) {
        const double wv = 0.5 - 0.5 * std::cos(M_PI * i / ch);
        s[size_t(i)] *= wv;
        s[size_t(n - 1 - i)] *= wv;
    }
    return ch;
}

// power law through the last `window` channels, then `extra` channels appended (HyperSpy power_law_extrapolation)
std::vector<double> extrapolate(const std::vector<double>& s, double e0, double de, int window, int extra) {
    const int n = int(s.size());
    std::vector<double> out = s;
    window = std::min(window, n);
    const PowerLaw p = fitPowerLaw(s.data(), e0, de, n, e0 + de * (n - window), e0 + de * n, BgMethod::TwoArea);
    for (int i = 0; i < extra; ++i) out.push_back(p.ok ? p.at(e0 + de * (n + i)) : s.back());
    return out;
}
}  // namespace

Microscope microscopeFrom(const nlohmann::json* t) {
    Microscope m;
    if (!t || !t->is_object()) return m;
    auto num = [&](std::initializer_list<const char*> path, double& out) {
        const nlohmann::json* j = t;
        for (const char* k : path) {
            if (!j->is_object() || !j->contains(k)) return false;
            j = &(*j)[k];
        }
        if (!j->is_number()) return false;
        out = j->get<double>();
        return true;
    };
    double v = 0;
    if (num({"Microscope Info", "Voltage"}, v) && v > 0) { m.e0keV = v / 1000; m.known = true; }
    if (num({"EELS", "Experimental Conditions", "Collection semi-angle (mrad)"}, v)) m.beta = v;
    if (num({"EELS", "Experimental Conditions", "Convergence semi-angle (mrad)"}, v)) m.alpha = v;
    return m;
}

// ======================================================================= zero-loss peak
double zlpPosition(const double* s, int n, double e0, double de, double search) {
    if (n < 3) return e0;
    int c0 = 0, c1 = n;
    const double eEnd = e0 + de * (n - 1);
    if (e0 < -search * 0.2 && eEnd > search * 0.2) range(e0, de, n, -search, search, c0, c1);
    int p = c0;
    for (int c = c0; c < c1; ++c)
        if (s[c] > s[p]) p = c;
    double frac = 0;
    if (p > 0 && p < n - 1) {
        const double a = s[p - 1], b = s[p], c = s[p + 1], den = a - 2 * b + c;
        if (std::fabs(den) > 1e-12) frac = std::clamp(0.5 * (a - c) / den, -0.5, 0.5);
    }
    return e0 + de * (p + frac);
}

double zlpFwhm(const double* s, int n, double e0, double de) {
    const double pos = zlpPosition(s, n, e0, de);
    const int p = int(std::lround((pos - e0) / de));
    if (p <= 0 || p >= n - 1) return 0;
    const double half = s[p] / 2;
    int l = p, r = p;
    while (l > 0 && s[l] > half) --l;
    while (r < n - 1 && s[r] > half) ++r;
    auto cross = [&](int a, int b) {  // linear interpolation of the half-maximum between channels a and b
        const double ya = s[a], yb = s[b];
        return std::fabs(yb - ya) > 1e-12 ? a + (half - ya) / (yb - ya) * (b - a) : double(a);
    };
    const double xl = cross(l, l + 1), xr = cross(r - 1, r);
    return std::max(0.0, (xr - xl) * de);
}

std::vector<float> zlpMap(const Data& ll, double search) {
    std::vector<float> out(ll.pixels());
#pragma omp parallel for schedule(dynamic, 16)
    for (int i = 0; i < int(ll.pixels()); ++i) {
        const auto s = ll.spectrum(i % ll.w, i / ll.w);
        out[size_t(i)] = float(zlpPosition(s.data(), ll.n, ll.e0, ll.de, search));
    }
    return out;
}

void shiftSpectra(Data& d, const std::vector<float>& zlp, double target) {
    if (zlp.size() != d.pixels()) return;
    const size_t P = d.pixels();
#pragma omp parallel for schedule(dynamic, 16)
    for (int i = 0; i < int(P); ++i) {
        const double sh = (double(zlp[size_t(i)]) - target) / d.de;  // read the input at c + sh
        if (std::fabs(sh) < 1e-6) continue;
        std::vector<float> in(static_cast<size_t>(d.n));
        for (int c = 0; c < d.n; ++c) in[size_t(c)] = d.d[size_t(c) * P + size_t(i)];
        for (int c = 0; c < d.n; ++c) {
            const double x = std::clamp(c + sh, 0.0, double(d.n - 1));
            const int a = int(std::floor(x));
            const int b = std::min(a + 1, d.n - 1);
            const double f = x - a;
            d.d[size_t(c) * P + size_t(i)] = float(in[size_t(a)] * (1 - f) + in[size_t(b)] * f);
        }
    }
}

// ======================================================================= thickness
namespace {
// first derivative, Savitzky–Golay window 5 / order 3 (interior), on channels [c0, c1)
std::vector<double> sgDerivative(const double* s, int c0, int c1) {
    const int m = c1 - c0;
    std::vector<double> d(size_t(std::max(m, 0)), 0.0);
    for (int i = 0; i < m; ++i) {
        const int c = c0 + i;
        if (i >= 2 && i < m - 2) d[size_t(i)] = (s[c - 2] - 8 * s[c - 1] + 8 * s[c + 1] - s[c + 2]) / 12.0;
        else {  // ends: plain differences (as close as possible without a polynomial fit)
            const int a = std::max(c0, c - 1), b = std::min(c1 - 1, c + 1);
            d[size_t(i)] = b > a ? (s[b] - s[a]) / (b - a) : 0.0;
        }
    }
    return d;
}
int thresholdIndex(const std::vector<double>& der, double tol) {
    for (size_t i = 0; i < der.size(); ++i)
        if (std::fabs(der[i]) <= tol) return int(i);
    return -1;
}
}  // namespace

double elasticThreshold(const double* s, int n, double e0, double de, double window, double start) {
    const double z = zlpPosition(s, n, e0, de);
    int c0, c1;
    range(e0, de, n, z + start, z + start + window, c0, c1);
    if (c1 - c0 < 5) return z + start;
    const auto der = sgDerivative(s, c0, c1);
    double tol = 1e300;
    for (double v : der) tol = std::min(tol, std::fabs(v));
    const int i = thresholdIndex(der, tol);
    return i <= 0 ? std::nan("") : e0 + de * (c0 + i);
}

LogRatio logRatio(const Data& ll, double window, double start) {
    LogRatio out;
    const size_t P = ll.pixels();
    out.tOverLambda.assign(P, std::nanf(""));
    out.I0.assign(P, 0.f);
    out.It.assign(P, 0.f);
    out.threshold.assign(P, std::nanf(""));
    // exSpy: one tolerance for the whole image (largest per-pixel minimum |slope|), then per pixel the first
    // channel at or below it. Window relative to each pixel's ZLP (identical to exSpy when the ZLP is at 0 eV).
    std::vector<std::vector<double>> der(P);
    std::vector<int> c0s(P);
    std::vector<double> minAbs(P, 1e300);
#pragma omp parallel for schedule(dynamic, 16)
    for (int i = 0; i < int(P); ++i) {
        const auto s = ll.spectrum(i % ll.w, i / ll.w);
        const double z = zlpPosition(s.data(), ll.n, ll.e0, ll.de);
        int c0, c1;
        range(ll.e0, ll.de, ll.n, z + start, z + start + window, c0, c1);
        c0s[size_t(i)] = c0;
        der[size_t(i)] = sgDerivative(s.data(), c0, c1);
        for (double v : der[size_t(i)]) minAbs[size_t(i)] = std::min(minAbs[size_t(i)], std::fabs(v));
        double t = 0;
        for (double v : s) t += v;
        out.It[size_t(i)] = float(t);
    }
    double tol = 0;
    for (double v : minAbs) if (v < 1e299) tol = std::max(tol, v);
#pragma omp parallel for schedule(dynamic, 16)
    for (int i = 0; i < int(P); ++i) {
        const int k = thresholdIndex(der[size_t(i)], tol);
        if (k <= 0) continue;
        const int ind = c0s[size_t(i)] + k;
        out.threshold[size_t(i)] = float(ll.energy(ind));
        double I0 = 0;
        for (int c = 0; c < ind; ++c) I0 += ll.d[size_t(c) * P + size_t(i)];
        out.I0[size_t(i)] = float(I0);
        if (I0 > 0 && out.It[size_t(i)] > 0) out.tOverLambda[size_t(i)] = float(std::log(out.It[size_t(i)] / I0));
    }
    return out;
}

double logRatioSpectrum(const std::vector<double>& s, double e0, double de, double* I0o, double* Ito, double* thr) {
    const int n = int(s.size());
    const double t = elasticThreshold(s.data(), n, e0, de);
    if (thr) *thr = t;
    if (!std::isfinite(t)) return std::nan("");
    const int ind = int(std::lround((t - e0) / de));
    double I0 = 0, It = 0;
    for (int c = 0; c < n; ++c) {
        It += s[size_t(c)];
        if (c < ind) I0 += s[size_t(c)];
    }
    if (I0o) *I0o = I0;
    if (Ito) *Ito = It;
    return I0 > 0 && It > 0 ? std::log(It / I0) : std::nan("");
}

double relativisticF(double e0) { return (1 + e0 / 1022) / std::pow(1 + e0 / 511, 2); }

double mfpMalis(double e0, double beta, double zeff) {
    // λ = 106 F E0 / (Em ln(2 β E0 / Em)), Em = 7.6 Z_eff^0.36 eV, E0 keV, β mrad → nm
    if (zeff <= 0 || beta <= 0) return std::nan("");
    const double Em = 7.6 * std::pow(zeff, 0.36);
    const double arg = 2 * beta * e0 / Em;
    if (arg <= 1) return std::nan("");
    return 106 * relativisticF(e0) * e0 / (Em * std::log(arg));
}

static double thetaE(double rho, double e0) { return 5.5 * std::pow(rho, 0.3) / (relativisticF(e0) * e0); }

double mfpIakoubovskii(double rho, double e0) {
    if (rho <= 0) return std::nan("");
    const double thetaC = 20;  // mrad
    const double inv = 11 * std::pow(rho, 0.3) / (200 * relativisticF(e0) * e0) * std::log(thetaC * thetaC / std::pow(thetaE(rho, e0), 2));
    return 1 / inv;
}

double iakoubovskiiAngularCorrection(double rho, double e0, double a, double b) {
    if (rho <= 0) return 1;
    const double thetaC = 20, tE = thetaE(rho, e0);
    const double A = a * a + b * b + 2 * tE * tE + std::fabs(a * a - b * b);
    const double B = a * a + b * b + 2 * thetaC * thetaC + std::fabs(a * a - b * b);
    return std::log(thetaC * thetaC / (tE * tE)) / std::log(A * thetaC * thetaC / B / (tE * tE));
}

// ======================================================================= compositions
double elementDensity(int z) {
    static const double rho[] = {0,  // index = Z
        0, 0, 0.534, 1.85, 2.34, 2.26, 0, 0, 0, 0,                       // H–Ne (C = graphite)
        0.971, 1.738, 2.698, 2.33, 1.82, 2.07, 0, 0, 0.862, 1.55,        // Na–Ca
        2.99, 4.506, 6.0, 7.19, 7.21, 7.874, 8.90, 8.908, 8.96, 7.14,    // Sc–Zn
        5.91, 5.323, 5.727, 4.81, 0, 0, 1.532, 2.64, 4.472, 6.52,        // Ga–Zr
        8.57, 10.28, 11.5, 12.37, 12.41, 12.02, 10.49, 8.65, 7.31, 7.31, // Nb–Sn
        6.697, 6.24, 4.93, 0, 1.93, 3.51, 6.145, 6.77, 6.77, 7.01,       // Sb–Nd
        7.26, 7.52, 5.24, 7.90, 8.23, 8.55, 8.80, 9.07, 9.32, 6.90,      // Pm–Yb
        9.84, 13.31, 16.69, 19.25, 21.02, 22.59, 22.56, 21.45, 19.30, 13.53,  // Lu–Hg
        11.85, 11.34, 9.78, 9.20, 0, 0, 0, 5.5, 10.07, 11.72,            // Tl–Th
        15.37, 19.1};                                                    // Pa, U
    return z >= 1 && z < int(sizeof(rho) / sizeof(rho[0])) ? rho[z] : 0;
}

const std::vector<Material>& materials() {
    static const std::vector<Material> m = {
        {"Aluminium", "Al", 2.70}, {"Titanium", "Ti", 4.51}, {"Iron", "Fe", 7.87}, {"Copper", "Cu", 8.96},
        {"Nickel", "Ni", 8.91}, {"Silicon", "Si", 2.33}, {"Tungsten", "W", 19.25}, {"Molybdenum", "Mo", 10.28},
        {"Zirconium", "Zr", 6.52}, {"Magnesium", "Mg", 1.74}, {"Chromium", "Cr", 7.19}, {"Gold", "Au", 19.30},
        {"Carbon, amorphous", "C", 2.0}, {"Graphite", "C", 2.26},
        {"TiO₂ rutile", "TiO2", 4.23}, {"TiO₂ anatase", "TiO2", 3.89}, {"α-Al₂O₃ (corundum)", "Al2O3", 3.99},
        {"SiO₂ amorphous", "SiO2", 2.20}, {"SiO₂ quartz", "SiO2", 2.65}, {"Si₃N₄", "Si3N4", 3.17}, {"SiC", "SiC", 3.21},
        {"MgO", "MgO", 3.58}, {"ZrO₂ (monoclinic)", "ZrO2", 5.68}, {"HfO₂", "HfO2", 9.68}, {"CeO₂", "CeO2", 7.22},
        {"Fe₂O₃ hematite", "Fe2O3", 5.26}, {"Fe₃O₄ magnetite", "Fe3O4", 5.17}, {"NiO", "NiO", 6.67},
        {"Cr₂O₃", "Cr2O3", 5.22}, {"ZnO", "ZnO", 5.61}, {"CuO", "CuO", 6.31}, {"Cu₂O", "Cu2O", 6.0},
        {"TiN", "TiN", 5.22}, {"TiC", "TiC", 4.93}, {"TiB₂", "TiB2", 4.52}, {"WC", "WC", 15.63}, {"B₄C", "B4C", 2.52},
        {"GaN", "GaN", 6.15}, {"GaAs", "GaAs", 5.32}, {"LiCoO₂", "LiCoO2", 5.05},
        {"γ-TiAl", "TiAl", 3.90}, {"Ti₃Al", "Ti3Al", 4.20}, {"Ni₃Al", "Ni3Al", 7.50},
        {"Ti-6Al-4V (wt%)", "Ti-6Al-4V", 4.43}, {"Stainless steel 304 (wt%)", "Fe-18Cr-8Ni", 8.00},
        {"Inconel 718 (approx., wt%)", "Ni-19Fe-18Cr-5Nb-3Mo", 8.19}, {"Zircaloy-4 (approx., wt%)", "Zr-1.5Sn", 6.56},
        {"AA7075 (approx., wt%)", "Al-5.6Zn-2.5Mg-1.6Cu", 2.81}, {"AA6061 (approx., wt%)", "Al-1Mg-0.6Si", 2.70},
        {"Vitreous ice", "H2O", 0.93},
    };
    return m;
}

QString Composition::describe() const {
    QStringList p;
    for (const auto& [z, f] : atomic) p << QString("%1 %2").arg(Xray::symbol(z)).arg(100 * f, 0, 'f', f < 0.1 ? 2 : 1);
    return p.join(" · ") + " at%";
}

namespace {
// chemical formula with optional parentheses and decimal counts → atoms per formula unit
bool parseFormula(const QString& s, int& i, std::map<int, double>& out, QString& err, int depth = 0) {
    while (i < s.size()) {
        if (s[i] == '(') {
            if (depth > 8) { err = "Too many nested parentheses."; return false; }
            ++i;
            std::map<int, double> inner;
            if (!parseFormula(s, i, inner, err, depth + 1)) return false;
            if (i >= s.size() || s[i] != ')') { err = "Missing ')'."; return false; }
            ++i;
            int j = i;
            while (j < s.size() && (s[j].isDigit() || s[j] == '.')) ++j;
            const double k = j > i ? s.mid(i, j - i).toDouble() : 1.0;
            i = j;
            for (auto& [z, c] : inner) out[z] += c * k;
        } else if (s[i] == ')') {
            return true;
        } else if (s[i].isUpper()) {
            int j = i + 1;
            if (j < s.size() && s[j].isLower()) ++j;
            const QString sym = s.mid(i, j - i);
            const int z = Xray::zOf(sym);
            if (z <= 0) { err = "Unknown element “" + sym + "”."; return false; }
            int k = j;
            while (k < s.size() && (s[k].isDigit() || s[k] == '.')) ++k;
            const double cnt = k > j ? s.mid(j, k - j).toDouble() : 1.0;
            out[z] += cnt;
            i = k;
        } else {
            err = QString("Unexpected “%1” in the formula.").arg(s[i]);
            return false;
        }
    }
    return true;
}
Composition fromAmounts(const std::map<int, double>& amt, bool weight) {
    Composition c;
    double tot = 0;
    std::vector<std::pair<int, double>> v;
    for (auto& [z, a] : amt) {
        if (a <= 0) continue;
        const double n = weight ? a / std::max(1e-9, Xray::atomicWeight(z)) : a;
        v.push_back({z, n});
        tot += n;
    }
    if (tot <= 0) { c.error = "No elements."; return c; }
    for (auto& [z, n] : v) c.atomic.push_back({z, n / tot});
    return c;
}
}  // namespace

Composition parseComposition(const QString& text, bool weight) {
    Composition c;
    const QString t = text.trimmed();
    if (t.isEmpty()) { c.error = "Enter an element, formula or alloy."; return c; }
    // alloy notation: Ti-6Al-4V, Al-5.6Zn-2.5Mg-1.6Cu (base element = balance)
    static const QRegularExpression alloy("^([A-Z][a-z]?)((?:\\s*-\\s*\\d+(?:\\.\\d+)?\\s*[A-Z][a-z]?)+)$");
    if (auto m = alloy.match(t); m.hasMatch()) {
        const int base = Xray::zOf(m.captured(1));
        if (base <= 0) { c.error = "Unknown element “" + m.captured(1) + "”."; return c; }
        std::map<int, double> amt;
        double sum = 0;
        static const QRegularExpression part("-\\s*(\\d+(?:\\.\\d+)?)\\s*([A-Z][a-z]?)");
        auto it = part.globalMatch(m.captured(2));
        while (it.hasNext()) {
            auto p = it.next();
            const int z = Xray::zOf(p.captured(2));
            if (z <= 0) { c.error = "Unknown element “" + p.captured(2) + "”."; return c; }
            amt[z] += p.captured(1).toDouble();
            sum += p.captured(1).toDouble();
        }
        if (sum >= 100) { c.error = "The alloying additions add up to 100 % or more."; return c; }
        amt[base] += 100 - sum;
        return fromAmounts(amt, weight);
    }
    // list: "Fe 70 Cr 18 Ni 12", "Fe:70, Cr:18" (numbers in wt% or at%)
    static const QRegularExpression item("([A-Z][a-z]?)\\s*[:=]?\\s*(\\d+(?:\\.\\d+)?)");
    if (t.contains(QRegularExpression("[A-Za-z]\\s*[:=\\s]\\s*\\d"))) {
        std::map<int, double> amt;
        auto it = item.globalMatch(t);
        while (it.hasNext()) {
            auto p = it.next();
            const int z = Xray::zOf(p.captured(1));
            if (z <= 0) { c.error = "Unknown element “" + p.captured(1) + "”."; return c; }
            amt[z] += p.captured(2).toDouble();
        }
        return fromAmounts(amt, weight);
    }
    // chemical formula (atoms)
    QString f = t;
    f.remove(' ');
    std::map<int, double> amt;
    int i = 0;
    QString err;
    if (!parseFormula(f, i, amt, err) || i != f.size()) {
        c.error = err.isEmpty() ? "Could not read the formula." : err;
        return c;
    }
    return fromAmounts(amt, false);
}

double zeffMalis(const Composition& c) {
    double a = 0, b = 0;
    for (auto& [z, f] : c.atomic) {
        a += f * std::pow(double(z), 1.3);
        b += f * std::pow(double(z), 0.3);
    }
    return b > 0 ? a / b : 0;
}

double densityMixture(const Composition& c) {
    double mtot = 0;
    for (auto& [z, f] : c.atomic) mtot += f * Xray::atomicWeight(z);
    double inv = 0;
    for (auto& [z, f] : c.atomic) {
        const double rho = elementDensity(z);
        if (rho <= 0) return 0;
        inv += (f * Xray::atomicWeight(z) / mtot) / rho;
    }
    return inv > 0 ? 1 / inv : 0;
}

// ======================================================================= background and edges
PowerLaw fitPowerLaw(const double* s, double e0, double de, int n, double a, double b, BgMethod m) {
    PowerLaw p;
    int c0, c1;
    range(e0, de, n, a, b, c0, c1);
    if (c1 - c0 < 3) return p;
    if (m == BgMethod::TwoArea) {
        const int cm = (c0 + c1) / 2;
        double I1 = 0, I2 = 0;
        for (int c = c0; c < cm; ++c) I1 += s[c];
        for (int c = cm; c < c1; ++c) I2 += s[c];
        const double E1 = e0 + de * c0, E3 = e0 + de * c1;
        if (I1 <= 0 || I2 <= 0 || E1 <= 0 || E3 <= E1) return p;
        p.r = 2 * std::log(I1 / I2) / std::log(E3 / E1);
        double norm = 0;
        for (int c = c0; c < c1; ++c) norm += std::pow(e0 + de * c, -p.r);
        p.A = norm > 0 ? (I1 + I2) / norm : 0;
        p.ok = std::isfinite(p.r) && std::isfinite(p.A) && p.A > 0;
        return p;
    }
    // least squares in log-log space: ln I = ln A − r ln E
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    int k = 0;
    for (int c = c0; c < c1; ++c) {
        const double e = e0 + de * c;
        if (s[c] <= 0 || e <= 0) continue;
        const double x = std::log(e), y = std::log(s[c]);
        sx += x; sy += y; sxx += x * x; sxy += x * y;
        ++k;
    }
    if (k < 3) return p;
    const double den = k * sxx - sx * sx;
    if (std::fabs(den) < 1e-30) return p;
    const double slope = (k * sxy - sx * sy) / den;
    const double icpt = (sy - slope * sx) / k;
    p.r = -slope;
    p.A = std::exp(icpt);
    p.ok = std::isfinite(p.r) && std::isfinite(p.A);
    return p;
}

QString Edge::label() const { return Xray::symbol(z) + " " + shell; }

#include "EelsEdges.inc"

std::vector<Edge> edgesOf(int z, bool withMinor) {
    // group the subshells the way EELS edges are named: L2+L3 → L2,3 (onset of L3), M4+M5 → M4,5, …
    struct G { QString name; double onset = 1e9; bool major = false; char shape = '?'; double shapeOnset = 1e9; };
    std::map<QString, G> g;
    auto group = [](const QString& sh) -> QString {
        static const std::map<QString, QString> m = {{"L2", "L2,3"}, {"L3", "L2,3"}, {"M2", "M2,3"}, {"M3", "M2,3"}, {"M4", "M4,5"},
                                                     {"M5", "M4,5"}, {"N2", "N2,3"}, {"N3", "N2,3"}, {"N4", "N4,5"}, {"N5", "N4,5"},
                                                     {"N6", "N6,7"}, {"N7", "N6,7"}, {"O2", "O2,3"}, {"O3", "O2,3"}, {"O4", "O4,5"}, {"O5", "O4,5"}};
        auto it = m.find(sh);
        return it == m.end() ? sh : it->second;
    };
    for (const auto& r : kEelsShells) {
        if (r.z != z) continue;
        G& x = g[group(r.shell)];
        x.name = group(r.shell);
        x.major |= r.major;
        if (r.onset < x.onset) x.onset = r.onset;
        if (r.shape != '?' && r.onset < x.shapeOnset) { x.shape = r.shape; x.shapeOnset = r.onset; }
    }
    std::vector<Edge> out;
    for (auto& [k, x] : g)
        if (x.onset > 5 && (x.major || withMinor)) out.push_back({z, x.name, x.onset, x.major, x.shape});
    std::sort(out.begin(), out.end(), [](const Edge& a, const Edge& b) { return a.onset < b.onset; });
    return out;
}

std::vector<Edge> edgesIn(double a, double b, bool withMinor) {
    std::vector<Edge> out;
    for (int z = 2; z <= 95; ++z)
        for (const Edge& e : edgesOf(z, withMinor))
            if (e.onset >= a && e.onset <= b) out.push_back(e);
    std::sort(out.begin(), out.end(), [](const Edge& x, const Edge& y) { return x.onset < y.onset; });
    return out;
}

double elementPrior(int z) {
    static const std::set<int> common = {3, 4, 5, 6, 7, 8, 9, 11, 12, 13, 14, 15, 16, 17, 19, 20, 22, 23, 24, 25, 26, 27, 28, 29, 30,
                                         31, 32, 33, 34, 38, 39, 40, 41, 42, 47, 49, 50, 51, 56, 57, 58, 60, 64, 72, 73, 74, 75, 78, 79, 82, 83,
                                         2, 18};  // + He, Ar (implantation, ion milling)
    static const std::set<int> rare = {10, 36, 43, 54, 61, 84, 85, 86, 87, 88, 89, 91, 93, 94, 95};
    return common.count(z) ? 1.0 : rare.count(z) ? 0.12 : 0.45;
}

namespace {
double median(std::vector<double> v) {
    if (v.empty()) return 0;
    const size_t m = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + long(m), v.end());
    return v[m];
}
}  // namespace

std::vector<EdgeCandidate> findEdges(const std::vector<double>& s0, double e0, double de, double sensitivity) {
    std::vector<EdgeCandidate> out;
    const int n = int(s0.size());
    if (n < 64 || de <= 0) return out;
    // 1. smooth (Gaussian, σ ≈ 1 eV) and take the logarithmic slope d ln I / d ln E
    const double sg = std::max(1.0, 1.0 / de);
    const int r = int(std::ceil(3 * sg));
    std::vector<double> s(size_t(n), 0.0);
    for (int i = 0; i < n; ++i) {
        double a = 0, w = 0;
        for (int j = std::max(0, i - r); j <= std::min(n - 1, i + r); ++j) {
            const double k = std::exp(-0.5 * (j - i) * (j - i) / (sg * sg));
            a += k * s0[size_t(j)];
            w += k;
        }
        s[size_t(i)] = a / w;
    }
    const int k = std::max(1, int(std::lround(1.5 / de)));
    const double eLo = std::max(e0, 30.0) + 15, eHi = e0 + de * (n - 1) - 15;
    std::vector<double> D(size_t(n), std::nan(""));
    for (int i = k; i < n - k; ++i) {
        const double ea = e0 + de * (i - k), eb = e0 + de * (i + k);
        if (ea <= 0 || s[size_t(i - k)] <= 0 || s[size_t(i + k)] <= 0) continue;
        D[size_t(i)] = (std::log(s[size_t(i + k)]) - std::log(s[size_t(i - k)])) / (std::log(eb) - std::log(ea));
    }
    // 2. remove the slowly varying background slope (running median) and scale by the local noise (running MAD)
    const int hw = std::max(20, int(std::lround(30 / de)));
    std::vector<double> R(size_t(n), std::nan("")), Z(size_t(n), 0.0);
    for (int i = 0; i < n; ++i) {
        if (!std::isfinite(D[size_t(i)])) continue;
        std::vector<double> w;
        for (int j = std::max(0, i - hw); j <= std::min(n - 1, i + hw); ++j) if (std::isfinite(D[size_t(j)])) w.push_back(D[size_t(j)]);
        R[size_t(i)] = D[size_t(i)] - median(w);
    }
    // counting noise of the raw spectrum (robust: MAD of second differences over ±50 channels), propagated
    // through the smoothing and the log-slope: real fine structure is signal, not noise
    std::vector<double> d2(size_t(n), 0.0);
    for (int i = 1; i < n - 1; ++i) d2[size_t(i)] = std::fabs(s0[size_t(i - 1)] - 2 * s0[size_t(i)] + s0[size_t(i + 1)]) / std::sqrt(6.0);
    const double neff = 2 * std::sqrt(M_PI) * sg;
    for (int i = k; i < n - k; ++i) {
        if (!std::isfinite(R[size_t(i)]) || s[size_t(i)] <= 0) continue;
        std::vector<double> w(d2.begin() + std::max(1, i - 50), d2.begin() + std::min(n - 1, i + 51));
        const double sigS = 1.4826 * median(w);
        const double ea = e0 + de * (i - k), eb = e0 + de * (i + k);
        const double sigD = std::sqrt(2.0) * sigS / s[size_t(i)] / std::sqrt(neff) / (std::log(eb) - std::log(ea));
        Z[size_t(i)] = R[size_t(i)] / std::max(sigD, 1e-9);
    }
    // self-calibration: detector noise is correlated between channels, so the counting estimate can be too small;
    // the robust spread of Z over the whole spectrum (edges are rare outliers) rescales it
    {
        std::vector<double> z;
        for (int i = 0; i < n; ++i) if (Z[size_t(i)] != 0 && e0 + de * i > eLo && e0 + de * i < eHi) z.push_back(Z[size_t(i)]);
        const double m = median(z);
        for (double& v : z) v = std::fabs(v - m);
        const double scale = 1.4826 * median(z);
        if (std::getenv("EELS_DEBUG")) std::fprintf(stderr, "findEdges: Z scale %.3f\n", scale);
        if (scale > 1) for (double& v : Z) v /= scale;
    }
    // 3. peaks of Z above the threshold (one per run), at least 10 eV apart
    const int sep = std::max(3, int(std::lround(10 / de)));
    std::vector<int> peaks;
    for (int i = 1; i < n - 1; ++i) {
        const double e = e0 + de * i;
        if (e < eLo || e > eHi || Z[size_t(i)] < sensitivity) continue;
        bool isMax = true;
        for (int j = std::max(0, i - sep); j <= std::min(n - 1, i + sep) && isMax; ++j)
            if (j != i && Z[size_t(j)] > Z[size_t(i)]) isMax = false;
        if (isMax && (peaks.empty() || i - peaks.back() >= sep)) peaks.push_back(i);
    }
    // 4. describe each rise: start (25 % of the slope peak), jump over the extrapolated power law
    for (int p : peaks) {
        EdgeCandidate c;
        c.peak = e0 + de * p;
        c.significance = Z[size_t(p)];
        int a = p, b = p, h = p;
        while (a > 0 && std::isfinite(R[size_t(a - 1)]) && R[size_t(a - 1)] > 0.25 * R[size_t(p)] && p - a < int(60 / de)) --a;
        while (h > 0 && std::isfinite(R[size_t(h - 1)]) && R[size_t(h - 1)] > 0.5 * R[size_t(p)] && p - h < int(60 / de)) --h;
        while (b < n - 1 && std::isfinite(R[size_t(b + 1)]) && R[size_t(b + 1)] > 0.5 * R[size_t(p)] && b - p < int(60 / de)) ++b;
        c.energy = e0 + de * a;
        c.width = de * (b - h + 1);
        const double bgw = std::clamp(0.1 * c.energy, 15.0, 80.0), post = std::clamp(0.05 * c.energy, 10.0, 40.0);
        const PowerLaw pl = fitPowerLaw(s0.data(), e0, de, n, c.energy - 4 - bgw, c.energy - 4, BgMethod::LogLeastSquares);
        int c0, c1;
        range(e0, de, n, c.energy, c.energy + post, c0, c1);
        double I = 0, B = 0;
        for (int i = c0; i < c1; ++i) { I += s0[size_t(i)]; B += pl.ok ? pl.at(e0 + de * i) : 0; }
        c.jump = B > 0 ? I / B : 0;
        if (pl.ok && c.jump <= 1.0) continue;  // the slope rose but no intensity above the background: not an edge
        out.push_back(c);
    }
    // 5. match to tabulated onsets
    const double eMin = std::max(e0, 30.0), eMax = e0 + de * (n - 1);
    for (auto& c : out) {
        const double E = c.energy;
        for (const Edge& e : edgesIn(E - std::max(40.0, 0.08 * E), E + std::max(12.0, 0.03 * E), true)) {
            // sharp edges (abrupt, white lines): the steepest point sits at the onset; delayed edges: the rise starts there
            const double tol = e.delayed() ? std::max(8.0, 0.03 * e.onset) : std::max(4.0, 0.012 * e.onset);
            const double off = e.delayed() ? std::min(30.0, 0.02 * e.onset) : 0.0;
            const double d = ((e.delayed() ? c.energy : c.peak) - e.onset - off) / tol;
            double sc = std::exp(-0.5 * d * d) * (e.major ? 1.0 : 0.25) * elementPrior(e.z);
            if (e.delayed() && c.width < 8) sc *= 0.3;                     // a delayed maximum cannot rise this sharply
            if (!e.delayed() && c.width > std::max(20.0, 0.04 * e.onset)) sc *= 0.5;  // too gradual for a sharp edge
            if (sc > 1e-3) c.matches.push_back({e, sc});
        }
    }
    // 6. consistency: other major edges of the element inside the range found too (bonus) or missing (penalty)
    auto detectedNear = [&](double onset, bool delayed) {
        const double tol = delayed ? std::max(10.0, 0.04 * onset) : std::max(6.0, 0.015 * onset);
        for (auto& c : out) if (std::fabs(c.energy - onset - (delayed ? std::min(30.0, 0.02 * onset) : 0.0)) < 2 * tol) return true;
        return false;
    };
    for (auto& c : out) {
        for (auto& [e, sc] : c.matches) {
            for (const Edge& o : edgesOf(e.z)) {
                if (o.shell == e.shell || o.onset < eMin + 20 || o.onset > eMax - 30) continue;
                if (detectedNear(o.onset, o.delayed())) sc *= 1.6;
                else sc *= o.onset < e.onset ? 0.35 : 0.8;  // lower edges are usually the stronger ones
            }
        }
        std::sort(c.matches.begin(), c.matches.end(), [](auto& x, auto& y) { return x.second > y.second; });
        c.best = c.matches.empty() ? 0 : c.matches.front().second;
        std::vector<std::pair<Edge, double>> kept;
        for (auto& m : c.matches)
            if (kept.size() < 6 && m.second >= 0.03 * c.best) kept.push_back({m.first, m.second / c.best});
        c.matches = kept;
    }
    // 7. unmatched rises just after a stronger edge are its fine structure (white lines, ELNES): dropped
    std::vector<EdgeCandidate> keep;
    for (auto& c : out) {
        bool fine = false;
        if (c.best < 0.4)  // weakly matched rises after a stronger edge: its fine structure (white lines, ELNES)
            for (auto& o : out)
                if (&o != &c && o.best >= 0.05 && o.significance > c.significance && c.energy > o.energy &&
                    c.energy - o.energy < std::max(30.0, 0.1 * o.energy)) fine = true;
        if (!fine) keep.push_back(c);
    }
    return keep;
}

EdgeWindows defaultWindows(const Edge& e, double eMin, double eMax, const std::vector<double>& below) {
    EdgeWindows w;
    const double gap = std::max(5.0, 0.01 * e.onset);
    const double bgW = std::clamp(0.15 * e.onset, 20.0, 150.0);
    w.bg1 = e.onset - gap;
    w.bg0 = std::max(eMin, w.bg1 - bgW);
    double prev = -1e9;
    for (double o : below)
        if (o < e.onset - 1) prev = std::max(prev, o);
    if (prev > -1e8) w.bg0 = std::max(w.bg0, std::min(prev + 0.5 * (e.onset - prev), w.bg1 - 10));
    w.sig0 = e.onset;
    w.sig1 = std::min(eMax, e.onset + std::clamp(0.1 * e.onset, 30.0, 150.0));
    return w;
}

double edgeSpectrum(const std::vector<double>& s, double e0, double de, const EdgeWindows& w, BgMethod m,
                    std::vector<double>* bg, PowerLaw* fitOut) {
    const int n = int(s.size());
    const PowerLaw p = fitPowerLaw(s.data(), e0, de, n, w.bg0, w.bg1, m);
    if (fitOut) *fitOut = p;
    int b0, b1, s0, s1;
    range(e0, de, n, w.bg0, w.bg1, b0, b1);
    range(e0, de, n, w.sig0, w.sig1, s0, s1);
    if (bg) {
        bg->assign(size_t(n), std::nan(""));
        if (p.ok)
            for (int c = b0; c < n; ++c) (*bg)[size_t(c)] = p.at(e0 + de * c);
    }
    if (!p.ok) return std::nan("");
    double sum = 0;
    for (int c = s0; c < s1; ++c) sum += s[size_t(c)] - p.at(e0 + de * c);
    return sum;
}

EdgeResult edgeMap(const Data& hl, const EdgeWindows& w, BgMethod m, const std::function<bool(int, int)>& progress) {
    EdgeResult out;
    const size_t P = hl.pixels();
    out.signal.assign(P, std::nanf(""));
    out.jump.assign(P, std::nanf(""));
    out.r.assign(P, std::nanf(""));
    int b0, b1, s0, s1;
    range(hl.e0, hl.de, hl.n, w.bg0, w.bg1, b0, b1);
    range(hl.e0, hl.de, hl.n, w.sig0, w.sig1, s0, s1);
    Progress pr{progress, int(P)};
#pragma omp parallel for schedule(dynamic, 32)
    for (int i = 0; i < int(P); ++i) {
        if (pr.cancel) continue;
        const auto s = hl.spectrum(i % hl.w, i / hl.w);
        const PowerLaw p = fitPowerLaw(s.data(), hl.e0, hl.de, hl.n, w.bg0, w.bg1, m);
        double pre = 0, post = 0;
        for (int c = b0; c < b1; ++c) pre += s[size_t(c)];
        for (int c = s0; c < s1; ++c) post += s[size_t(c)];
        if (pre > 0) out.jump[size_t(i)] = float((post / (s1 - s0)) / (pre / (b1 - b0)));
        if (p.ok) {
            double sum = 0;
            for (int c = s0; c < s1; ++c) sum += s[size_t(c)] - p.at(hl.energy(c));
            out.signal[size_t(i)] = float(sum);
            out.r[size_t(i)] = float(p.r);
        }
        pr.step();
    }
    return out;
}

// ======================================================================= deconvolution
std::vector<double> fourierLog(const std::vector<double>& s0, double e0, double de, bool addZlp, double* I0out) {
    const int n = int(s0.size());
    double thr = elasticThreshold(s0.data(), n, e0, de);
    if (!std::isfinite(thr)) thr = zlpPosition(s0.data(), n, e0, de) + 3 * std::max(de, zlpFwhm(s0.data(), n, e0, de));
    const int zn = std::clamp(int(std::lround((thr - e0) / de)), 1, n);
    std::vector<double> zlp(s0.begin(), s0.begin() + zn);
    double I0 = 0;
    for (double v : zlp) I0 += v;
    if (I0out) *I0out = I0;
    std::vector<double> s = s0;
    hannTaper(s);
    const int N = fastSize(zn + n - 1);
    Buf b(N);
    const cvec z = rfft(zlp, N, b), j = rfft(s, N, b);
    cvec r(z.size());
    for (size_t k = 0; k < z.size(); ++k) {
        std::complex<double> v = std::abs(z[k]) > 0 ? std::log(j[k] / z[k]) : std::complex<double>(0, 0);
        if (!std::isfinite(v.real()) || !std::isfinite(v.imag())) v = 0;
        r[k] = z[k] * v;
    }
    std::vector<double> out = irfft(r, N, b);
    out.resize(size_t(n));
    if (addZlp)
        for (int c = 0; c < zn; ++c) out[size_t(c)] += zlp[size_t(c)];
    return out;
}

std::vector<double> fourierRatio(const std::vector<double>& core0, double e0c, const std::vector<double>& ll0, double e0l, double de) {
    const int ncl = int(core0.size()), nll0 = int(ll0.size());
    if (ncl < 8 || nll0 < 8) return core0;
    const std::vector<double> cl = extrapolate(core0, e0c, de, 20, 100);
    const std::vector<double> ll = extrapolate(ll0, e0l, de, 100, 100);
    const int N = fastSize(int(ll.size() + cl.size()) - 1);
    // ZLP: position (index), width, elastic intensity
    const double zpos = zlpPosition(ll0.data(), nll0, e0l, de);
    const double fwhm = std::max(de, zlpFwhm(ll0.data(), nll0, e0l, de));
    double thr = elasticThreshold(ll0.data(), nll0, e0l, de);
    if (!std::isfinite(thr)) thr = zpos + 3 * fwhm;
    double I0 = 0;
    const int ti = std::clamp(int(std::lround((thr - e0l) / de)), 0, nll0);
    for (int c = 0; c < ti; ++c) I0 += ll0[size_t(c)];
    // unit-area Gaussian at the ZLP position of the low-loss axis (the shift cancels against J_l)
    std::vector<double> g(size_t(N), 0.0);
    const double sig = fwhm / 2.3548 / de, mu = (zpos - e0l) / de;
    double gs = 0;
    for (int i = 0; i < N; ++i) {
        const double x = (i - mu) / sig;
        g[size_t(i)] = std::exp(-0.5 * x * x);
        gs += g[size_t(i)];
    }
    for (double& v : g) v /= gs;
    Buf b(N);
    const cvec G = rfft(g, N, b), Jk = rfft(cl, N, b), Jl = rfft(ll, N, b);
    cvec r(G.size());
    for (size_t k = 0; k < G.size(); ++k) r[k] = std::abs(Jl[k]) > 0 ? G[k] * Jk[k] / Jl[k] : 0;
    std::vector<double> out = irfft(r, N, b);
    out.resize(size_t(ncl));
    for (double& v : out) v *= I0;
    return out;
}

DataPtr fourierLogSI(const Data& ll, const std::function<bool(int, int)>& progress) {
    auto out = std::make_shared<Data>(ll);
    out->name = ll.name + " (Fourier-log SSD)";
    const size_t P = ll.pixels();
    Progress pr{progress, int(P)};
#pragma omp parallel for schedule(dynamic, 16)
    for (int i = 0; i < int(P); ++i) {
        if (pr.cancel) continue;
        const auto s = ll.spectrum(i % ll.w, i / ll.w);
        const auto r = fourierLog(s, ll.e0, ll.de);
        for (int c = 0; c < ll.n; ++c) out->d[size_t(c) * P + size_t(i)] = float(r[size_t(c)]);
        pr.step();
    }
    if (pr.cancel) return nullptr;
    return out;
}

DataPtr fourierRatioSI(const Data& hl, const Data& ll, const std::function<bool(int, int)>& progress) {
    if (hl.w != ll.w || hl.h != ll.h || std::fabs(hl.de - ll.de) > 1e-6 * hl.de) return nullptr;
    auto out = std::make_shared<Data>(hl);
    out->name = hl.name + " (Fourier-ratio)";
    const size_t P = hl.pixels();
    Progress pr{progress, int(P)};
#pragma omp parallel for schedule(dynamic, 16)
    for (int i = 0; i < int(P); ++i) {
        if (pr.cancel) continue;
        const auto r = fourierRatio(hl.spectrum(i % hl.w, i / hl.w), hl.e0, ll.spectrum(i % ll.w, i / ll.w), ll.e0, hl.de);
        for (int c = 0; c < hl.n; ++c) out->d[size_t(c) * P + size_t(i)] = float(r[size_t(c)]);
        pr.step();
    }
    if (pr.cancel) return nullptr;
    return out;
}

// ======================================================================= EFTEM
namespace {
ImagePtr like(const ImageData& a, const QString& title) {
    auto o = std::make_shared<ImageData>();
    o->width = a.width;
    o->height = a.height;
    o->px.assign(a.px.size(), std::nanf(""));
    o->scaleX = a.scaleX;
    o->scaleY = a.scaleY;
    o->reciprocal = a.reciprocal;
    o->title = title;
    o->source = a.source;
    return o;
}
bool same(const ImageData& a, const ImageData& b) { return a.width == b.width && a.height == b.height && a.px.size() == b.px.size(); }
}  // namespace

ImagePtr eftemJumpRatio(const ImageData& post, const ImageData& pre) {
    if (!same(post, pre)) return nullptr;
    auto o = like(post, "Jump ratio");
    for (size_t i = 0; i < o->px.size(); ++i)
        if (pre.px[i] > 0) o->px[i] = post.px[i] / pre.px[i];
    return o;
}

ImagePtr eftemThreeWindow(const ImageData& p1, double e1, const ImageData& p2, double e2, const ImageData& post, double e3, ImagePtr* rMap) {
    if (!same(p1, p2) || !same(p1, post) || e1 <= 0 || e2 <= e1 || e3 <= 0) return nullptr;
    auto o = like(post, "Three-window map");
    ImagePtr rm = like(post, "Background exponent r");
    const double l21 = std::log(e2 / e1), l32 = std::log(e3 / e2);
    for (size_t i = 0; i < o->px.size(); ++i) {
        const double a = p1.px[i], b = p2.px[i];
        if (a <= 0 || b <= 0) continue;
        const double r = std::log(a / b) / l21;             // I = A E^-r through both pre-edge images
        const double bg = b * std::exp(-r * l32);           // extrapolated to the post-edge energy
        o->px[i] = float(post.px[i] - bg);
        rm->px[i] = float(r);
    }
    if (rMap) *rMap = rm;
    return o;
}

ImagePtr eftemLogRatio(const ImageData& unf, const ImageData& zl) {
    if (!same(unf, zl)) return nullptr;
    auto o = like(unf, "t/λ (log-ratio)");
    for (size_t i = 0; i < o->px.size(); ++i)
        if (zl.px[i] > 0 && unf.px[i] > 0) o->px[i] = float(std::log(double(unf.px[i]) / zl.px[i]));
    return o;
}

double imageEnergyLoss(const ImageData& img, bool* found) {
    if (found) *found = false;
    if (!img.meta) return 0;
    const auto& j = *img.meta;
    for (const char* grp : {"EELS Spectrometer", "Energy Filter", "GIF"}) {
        if (!j.contains(grp) || !j[grp].is_object()) continue;
        for (const char* key : {"Energy loss (eV)", "Energy Loss (eV)", "Energy offset (eV)"})
            if (j[grp].contains(key) && j[grp][key].is_number()) {
                if (found) *found = true;
                return j[grp][key].get<double>();
            }
    }
    return 0;
}

ImagePtr windowImage(const Data& d, double a, double b) {
    int c0, c1;
    range(d.e0, d.de, d.n, a, b, c0, c1);
    auto o = std::make_shared<ImageData>();
    o->width = d.w;
    o->height = d.h;
    o->px.assign(d.pixels(), 0.f);
    for (int c = c0; c < c1; ++c)
        for (size_t i = 0; i < d.pixels(); ++i) o->px[i] += d.d[size_t(c) * d.pixels() + i];
    o->scaleX = o->scaleY = d.scaleX;
    o->title = QString("%1 – %2 eV").arg(d.energy(c0), 0, 'f', 1).arg(d.energy(c1), 0, 'f', 1);
    return o;
}

ImagePtr mapImage(const Data& d, const std::vector<float>& v, const QString& title) {
    auto o = std::make_shared<ImageData>();
    o->width = d.w;
    o->height = d.h;
    o->px = v;
    o->scaleX = o->scaleY = d.scaleX;
    o->title = title;
    return o;
}

}  // namespace Eels
