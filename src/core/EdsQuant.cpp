#include "EdsQuant.h"
#include "Xray.h"
#include "MassAbsorption.inc"
#include <algorithm>
#include <cmath>
#include <map>

namespace EdsQuant {

QStringList xsModelNames() { return {"Bethe–Powell (relativistic, Zaluzec)", "Bethe–Powell (non-relativistic)", "Bethe (b = c = 1)"}; }
QStringList bgModelNames() { return {"Multi-polynomial", "Side windows (linear)"}; }

double massAbsorption(int z, double e) {
    if (z < 1 || z > 92 || e <= 0) return 0;
    const float* m = kMac[z - 1];
    if (e <= kMacE[0]) return m[0];
    if (e >= kMacE[kMacN - 1]) return m[kMacN - 1];
    int i = int(std::upper_bound(kMacE, kMacE + kMacN, e) - kMacE) - 1;
    // log-log interpolation; edges fall between grid points (grid is fine enough)
    double x0 = std::log(kMacE[i]), x1 = std::log(kMacE[i + 1]);
    double y0 = std::log(std::max(1e-6f, m[i])), y1 = std::log(std::max(1e-6f, m[i + 1]));
    return std::exp(y0 + (y1 - y0) * (std::log(e) - x0) / (x1 - x0));
}

double elementDensity(int z) { return (z >= 1 && z <= 92) ? kDensity[z - 1] : 0; }

static double fluorescenceYield(int z, QChar shell) {
    double A, B, C;
    if (shell == 'K') { A = 0.015; B = 0.0327; C = -0.64e-6; }
    else if (shell == 'L') { A = -0.11107; B = 0.01368; C = -2.177e-7; }
    else { A = -0.00036; B = 0.00386; C = 2.0101e-7; }
    double q = A + B * z + C * double(z) * z * z;
    if (q <= 0) return 1e-6;
    double q4 = q * q * q * q;
    return q4 / (1 + q4);
}

static double detectorEfficiency(double e) { return std::exp(-std::pow(0.30 / std::max(e, 0.05), 3.0)); }

static double crossSection(int model, QChar sh, double e0, double ec) {
    if (ec <= 0 || e0 <= ec) return 0;
    const double ns = sh == 'K' ? 2 : sh == 'L' ? 4 : 6;  // electrons in K, L3, M5 (edges used)
    // Powell constants (approximate for L, M)
    double b = sh == 'K' ? 0.9 : sh == 'L' ? 0.75 : 0.6, c = sh == 'K' ? 0.65 : 0.6;
    if (model == 2) { b = 1; c = 1; }
    const double U = e0 / ec;
    if (model == 0) {
        const double mc2 = 511.0;  // keV
        double g = 1 + e0 / mc2;
        double beta2 = 1 - 1 / (g * g);
        double e0p = mc2 * beta2 / 2;  // m0 v² / 2
        double L = std::log(c * U) - std::log(1 - beta2) - beta2;
        return std::max(0.0, ns * b * L / (e0p * ec));
    }
    return std::max(0.0, ns * b * std::log(c * U) / (U * ec * ec));
}

double sensitivity(int z, const QString& line, const Settings& s, bool wholeFamily) {
    if (line.isEmpty()) return 0;
    QChar sh = line[0];
    double ec = Xray::edgeEnergy(z, line);
    double sigma = crossSection(s.xsModel, sh, s.e0, ec);
    double wsum = 0, wl = 0, eff = 0;
    for (auto& l : Xray::lines(z)) {
        if (l.name.isEmpty() || l.name[0] != sh) continue;
        wsum += l.weight;
        if (wholeFamily) { wl += l.weight; eff += l.weight * detectorEfficiency(l.energy); }
        else if (l.name == line) { wl = l.weight; eff = l.weight * detectorEfficiency(l.energy); }
    }
    if (wsum <= 0 || wl <= 0) return 0;
    double A = Xray::atomicWeight(z);
    return sigma * fluorescenceYield(z, sh) * (eff / wsum) / std::max(1.0, A);
}

// ---------------------------------------------------------------- linear algebra
static bool solve(std::vector<double> A, std::vector<double> b, int n, std::vector<double>& x) {
    for (int c = 0; c < n; ++c) {
        int piv = c;
        for (int r = c + 1; r < n; ++r) if (std::fabs(A[r * n + c]) > std::fabs(A[piv * n + c])) piv = r;
        if (std::fabs(A[piv * n + c]) < 1e-300) return false;
        if (piv != c) { for (int k = 0; k < n; ++k) std::swap(A[c * n + k], A[piv * n + k]); std::swap(b[c], b[piv]); }
        for (int r = c + 1; r < n; ++r) {
            double f = A[r * n + c] / A[c * n + c];
            for (int k = c; k < n; ++k) A[r * n + k] -= f * A[c * n + k];
            b[r] -= f * b[c];
        }
    }
    x.assign(n, 0);
    for (int r = n - 1; r >= 0; --r) {
        double v = b[r];
        for (int k = r + 1; k < n; ++k) v -= A[r * n + k] * x[k];
        x[r] = v / A[r * n + r];
    }
    return true;
}

// weighted polynomial fit on x in [-1,1]
static std::vector<double> polyfit(const std::vector<double>& x, const std::vector<double>& y, const std::vector<double>& w, int order) {
    int n = order + 1;
    std::vector<double> A(n * n, 0), b(n, 0), c;
    for (size_t i = 0; i < x.size(); ++i) {
        double p[8], t = 1;
        for (int k = 0; k < n; ++k) { p[k] = t; t *= x[i]; }
        for (int r = 0; r < n; ++r) {
            b[r] += w[i] * p[r] * y[i];
            for (int k = 0; k < n; ++k) A[r * n + k] += w[i] * p[r] * p[k];
        }
    }
    if (!solve(A, b, n, c)) c.assign(n, 0);
    return c;
}

static std::vector<double> multiPolyBackground(const std::vector<double>& y, double disp, double off, const std::vector<bool>& isBg, int order) {
    const int n = int(y.size());
    std::vector<double> bg(n, 0), wsum(n, 0);
    const double edges[] = {0.2, 0.9, 2.2, 4.5, 8.0, 12.0, 20.5};
    const int nseg = 6;
    for (int sgi = 0; sgi < nseg; ++sgi) {
        // overlapping segments for smooth joins
        double a = edges[sgi] - (sgi > 0 ? 0.3 : 0), b = edges[sgi + 1] + (sgi < nseg - 1 ? 0.3 : 0);
        int i0 = std::clamp(int((a - off) / disp), 0, n - 1), i1 = std::clamp(int((b - off) / disp), 0, n - 1);
        if (i1 - i0 < 8) continue;
        std::vector<bool> use(n, false);
        for (int i = i0; i <= i1; ++i) use[i] = isBg[i];
        std::vector<double> c;
        for (int it = 0; it < 3; ++it) {  // iterative clipping of unassigned peaks
            std::vector<double> xs, ys, ws;
            for (int i = i0; i <= i1; ++i)
                if (use[i]) { xs.push_back(2.0 * (i - i0) / (i1 - i0) - 1); ys.push_back(y[i]); ws.push_back(1.0 / (y[i] + 1)); }
            if (int(xs.size()) < order + 3) break;
            c = polyfit(xs, ys, ws, std::min(order, int(xs.size()) - 2));
            for (int i = i0; i <= i1; ++i) {
                double x = 2.0 * (i - i0) / (i1 - i0) - 1, v = 0, t = 1;
                for (double ck : c) { v += ck * t; t *= x; }
                if (y[i] > v + 3 * std::sqrt(std::max(v, 1.0))) use[i] = false;
            }
        }
        if (c.empty()) continue;
        for (int i = i0; i <= i1; ++i) {
            double x = 2.0 * (i - i0) / (i1 - i0) - 1, v = 0, t = 1;
            for (double ck : c) { v += ck * t; t *= x; }
            double e = off + disp * i;
            double w = 1.0;  // triangular blend in the overlaps
            if (sgi > 0 && e < edges[sgi] + 0.3) w = std::clamp((e - (edges[sgi] - 0.3)) / 0.6, 0.0, 1.0);
            if (sgi < nseg - 1 && e > edges[sgi + 1] - 0.3) w = std::min(w, std::clamp(((edges[sgi + 1] + 0.3) - e) / 0.6, 0.0, 1.0));
            bg[i] += w * std::max(0.0, v);
            wsum[i] += w;
        }
    }
    for (int i = 0; i < n; ++i) bg[i] = wsum[i] > 0 ? bg[i] / wsum[i] : 0;
    return bg;
}

Xray::Line lineFor(int z, const QString& name) {
    if (!name.isEmpty())
        for (const auto& l : Xray::lines(z))
            if (l.name == name) return l;
    return Xray::mainLine(z);
}

std::vector<Xray::Line> choosableLines(int z, double e0, double maxKeV, double minWeight) {
    std::vector<Xray::Line> out;
    for (QChar sh : {QChar('K'), QChar('L'), QChar('M')}) {
        std::vector<Xray::Line> fam;
        for (const auto& l : Xray::lines(z, minWeight))
            if (!l.name.isEmpty() && l.name[0] == sh && l.energy >= 0.1 && l.energy <= maxKeV && Xray::edgeEnergy(z, l.name) < e0)
                fam.push_back(l);
        std::sort(fam.begin(), fam.end(), [](const Xray::Line& a, const Xray::Line& b) { return a.energy < b.energy; });
        out.insert(out.end(), fam.begin(), fam.end());
    }
    return out;
}

std::vector<Overlap> interferences(int z, const Xray::Line& l, const std::vector<int>& others, double maxKeV, double tol, double minWeight) {
    std::vector<Overlap> out;
    if (l.energy <= 0) return out;
    const double w = Xray::fwhm(l.energy);
    for (int zo : others) {
        if (zo == z) continue;
        Overlap best;  // one entry per interfering element: its closest line
        for (const auto& o : Xray::lines(zo, minWeight)) {
            if (o.energy > maxKeV || o.energy < 0.1) continue;
            const double sep = std::fabs(o.energy - l.energy) / w;
            if (sep < tol && (best.zOther == 0 || sep < best.sepFwhm)) best = {z, l, zo, o, sep};
        }
        if (best.zOther) out.push_back(best);
    }
    std::sort(out.begin(), out.end(), [](const Overlap& a, const Overlap& b) { return a.sepFwhm < b.sepFwhm; });
    return out;
}

std::vector<Overlap> overlaps(const std::vector<int>& els, const std::vector<QString>& names, double maxKeV, double tol) {
    std::vector<Overlap> out;
    for (size_t k = 0; k < els.size(); ++k) {
        auto v = interferences(els[k], lineFor(els[k], k < names.size() ? names[k] : QString()), els, maxKeV, tol);
        out.insert(out.end(), v.begin(), v.end());
    }
    return out;
}

QString describe(const Overlap& o) {
    return QString("%1 %2 %3 keV ↔ %4 %5 %6 keV (%7 FWHM apart)")
        .arg(Xray::symbol(o.z), Xray::pretty(o.line.name)).arg(o.line.energy, 0, 'f', 3)
        .arg(Xray::symbol(o.zOther), Xray::pretty(o.other.name)).arg(o.other.energy, 0, 'f', 3).arg(o.sepFwhm, 0, 'f', 2);
}

QString overlapNote(const std::vector<Overlap>& ovl, bool fit) {
    if (ovl.empty()) return {};
    QStringList items;
    for (const Overlap& o : ovl) {
        if (items.size() == 4) { items << QString("+%1 more").arg(int(ovl.size()) - 4); break; }
        items << describe(o);
    }
    return QString("⚠ Possible X-ray line overlaps: %1. %2").arg(items.join("; "),
        fit ? QString("The optimized fit separates overlapping line families, but check the fit against the spectrum.")
            : QString("Each window counts both lines — choose another line (right-click the element in the periodic table) "
                      "or switch on the optimized fit (overlap deconvolution)."));
}

QString noteHtml(const QString& note, const std::vector<Overlap>& ovl, bool fit) {
    const QString w = overlapNote(ovl, fit);
    return note.toHtmlEscaped() + (w.isEmpty() ? QString() : "<br><span style='color:#ffb347'>" + w.toHtmlEscaped() + "</span>");
}

Output quantify(const std::vector<double>& y, double disp, double off, const std::vector<int>& els, const Settings& s,
                const std::vector<QString>& lineNames) {
    Output out;
    const int n = int(y.size());
    if (n == 0) return out;
    auto chan = [&](double e) { return std::clamp(int(std::lround((e - off) / disp)), 0, n - 1); };
    // channels considered background: away from all lines of the selected elements
    std::vector<bool> isBg(n, true);
    for (int i = 0; i < n; ++i) if (off + disp * i < 0.15) isBg[i] = false;
    if (s.bgAutoWindows)
        for (int z : els)
            for (auto& l : Xray::lines(z, 0.03)) {
                double w = 1.3 * Xray::fwhm(l.energy);
                for (int i = chan(l.energy - w); i <= chan(l.energy + w); ++i) isBg[i] = false;
            }
    // ---- background
    out.background.assign(n, 0);
    if (s.bgModel == 0) out.background = multiPolyBackground(y, disp, off, isBg, std::clamp(s.bgOrder, 1, 6));
    // ---- intensities
    struct Item { int z; QString line; double energy; bool family; double net, sigma; };
    std::vector<Item> items;
    for (size_t k = 0; k < els.size(); ++k) {
        const int z = els[k];
        auto ml = lineFor(z, k < lineNames.size() ? lineNames[k] : QString());
        if (ml.energy <= 0) continue;
        items.push_back({z, ml.name, ml.energy, s.fit, 0, 0});
    }
    if (s.fit && !items.empty()) {
        // basis: every line family (K, L, M) of every element, Gaussian lines weighted by line weights
        struct Basis { int item; QChar shell; std::vector<double> v; };
        std::vector<Basis> basis;
        const int lo = chan(0.15), hi = chan(std::min(20.0, s.e0));
        for (size_t k = 0; k < items.size(); ++k)
            for (QChar sh : {QChar('K'), QChar('L'), QChar('M')}) {
                std::vector<double> v(n, 0);
                double tot = 0;
                for (auto& l : Xray::lines(items[k].z, 0.005)) {
                    if (l.name.isEmpty() || l.name[0] != sh || l.energy < 0.15 || l.energy > 20) continue;
                    double sg = Xray::fwhm(l.energy) / 2.3548;
                    for (int i = chan(l.energy - 4 * sg); i <= chan(l.energy + 4 * sg); ++i) {
                        double e = off + disp * i;
                        double g = l.weight * std::exp(-0.5 * (e - l.energy) * (e - l.energy) / (sg * sg)) * disp / (sg * std::sqrt(2 * M_PI));
                        v[i] += g;
                        tot += g;
                    }
                }
                if (tot <= 0) continue;
                for (double& x : v) x /= tot;  // coefficient = total counts of the family
                basis.push_back({int(k), sh, std::move(v)});
            }
        // NNLS by active-set elimination on the normal equations (Poisson weights)
        const int m = int(basis.size());
        std::vector<bool> active(m, true);
        std::vector<double> coef(m, 0);
        for (int iter = 0; iter < m + 1; ++iter) {
            std::vector<int> idx;
            for (int j = 0; j < m; ++j) if (active[j]) idx.push_back(j);
            int q = int(idx.size());
            if (q == 0) break;
            std::vector<double> A(q * q, 0), b(q, 0), x;
            for (int i = lo; i <= hi; ++i) {
                double w = 1.0 / std::max(1.0, y[i]);
                double r = y[i] - out.background[i];
                for (int a = 0; a < q; ++a) {
                    double va = basis[idx[a]].v[i];
                    if (va == 0) continue;
                    b[a] += w * va * r;
                    for (int c = 0; c < q; ++c) A[a * q + c] += w * va * basis[idx[c]].v[i];
                }
            }
            for (int a = 0; a < q; ++a) A[a * q + a] += 1e-12;
            if (!solve(A, b, q, x)) break;
            bool neg = false;
            for (int a = 0; a < q; ++a) if (x[a] < 0) { active[idx[a]] = false; neg = true; }
            coef.assign(m, 0);
            for (int a = 0; a < q; ++a) coef[idx[a]] = std::max(0.0, x[a]);
            if (!neg) break;
        }
        out.fit = out.background;
        for (int j = 0; j < m; ++j)
            for (int i = 0; i < n; ++i) out.fit[i] += coef[j] * basis[j].v[i];
        for (int j = 0; j < m; ++j) {
            Item& it = items[size_t(basis[j].item)];
            if (basis[j].shell == it.line[0]) {
                it.net = coef[j];
                it.line = QString(basis[j].shell);
                // σ from counts under the family peak region
                double var = 0;
                for (int i = lo; i <= hi; ++i) if (basis[j].v[i] > 1e-4) var += y[i];
                it.sigma = std::sqrt(std::max(1.0, var));
            }
        }
    } else {
        for (Item& it : items) {
            double w = s.window * Xray::fwhm(it.energy);
            int a = chan(it.energy - w / 2), b = chan(it.energy + w / 2);
            double gross = 0, bgc = 0;
            for (int i = a; i <= b; ++i) gross += y[i];
            if (s.bgModel == 0) {
                for (int i = a; i <= b; ++i) bgc += out.background[i];
            } else {
                double l = 0, r = 0;
                int nl = 0, nr = 0;
                for (int i = chan(it.energy - 1.5 * w); i <= chan(it.energy - w); ++i) { l += y[i]; ++nl; }
                for (int i = chan(it.energy + w); i <= chan(it.energy + 1.5 * w); ++i) { r += y[i]; ++nr; }
                double dens = 0;
                int nd = 0;
                if (nl) { dens += l / nl; ++nd; }
                if (nr) { dens += r / nr; ++nd; }
                bgc = nd ? dens / nd * (b - a + 1) : 0;
                for (int i = a; i <= b; ++i) out.background[i] = nd ? dens / nd : 0;
            }
            bgc = std::min(bgc, gross);
            it.net = gross - bgc;
            it.sigma = std::sqrt(gross + bgc);
        }
    }
    // ---- Cliff–Lorimer with optional thin-film absorption correction
    const size_t K = items.size();
    std::vector<double> S(K), A(K, 1.0), wt(K, 0), at(K, 0);
    for (size_t k = 0; k < K; ++k) S[k] = sensitivity(items[k].z, items[k].line, s, items[k].family);
    auto composition = [&]() {
        double tc = 0;
        for (size_t k = 0; k < K; ++k) { wt[k] = S[k] > 0 ? std::max(0.0, items[k].net) / (S[k] * A[k]) : 0; tc += wt[k]; }
        for (size_t k = 0; k < K; ++k) wt[k] = tc > 0 ? wt[k] / tc : 0;
    };
    composition();
    double rho = s.density;
    if (s.absorption && K > 0) {
        const double cosec = 1.0 / std::sin(std::max(1.0, s.takeoff) * M_PI / 180);
        for (int iter = 0; iter < 8; ++iter) {
            if (!s.useDensity) {  // ideal-mixture density from element densities
                double inv = 0;
                for (size_t k = 0; k < K; ++k) { double d = elementDensity(items[k].z); if (d > 0) inv += wt[k] / d; }
                rho = inv > 0 ? 1 / inv : 3.0;
            }
            const double t = s.thicknessNm * 1e-7;  // cm
            for (size_t k = 0; k < K; ++k) {
                double mu = 0;
                for (size_t j = 0; j < K; ++j) mu += wt[j] * massAbsorption(items[j].z, items[k].energy);
                double chi = mu * cosec * rho * t;
                A[k] = chi > 1e-9 ? (1 - std::exp(-chi)) / chi : 1.0;
            }
            composition();
        }
    }
    out.density = rho;
    double ta = 0;
    for (size_t k = 0; k < K; ++k) { at[k] = wt[k] / std::max(1.0, Xray::atomicWeight(items[k].z)); ta += at[k]; }
    for (size_t k = 0; k < K; ++k) {
        Result r;
        r.z = items[k].z;
        r.line = items[k].line;
        r.energy = items[k].energy;
        r.net = items[k].net;
        r.sigma = items[k].sigma;
        r.wt = 100 * wt[k];
        r.at = ta > 0 ? 100 * at[k] / ta : 0;
        r.atErr = items[k].net > 0 ? 2 * r.at * items[k].sigma / items[k].net : 0;
        r.absorptionFactor = A[k];
        out.results.push_back(r);
    }
    return out;
}

}  // namespace EdsQuant
