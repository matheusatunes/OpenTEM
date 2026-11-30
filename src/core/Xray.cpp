#include "Xray.h"
#include "XrayLines.inc"
#include <QPair>
#include <algorithm>
#include <cmath>
#include <map>

namespace Xray {

static constexpr int kN = int(sizeof(kElements) / sizeof(kElements[0]));

int maxZ() { return kN; }
static const XElement* el(int z) { return (z >= 1 && z <= kN) ? &kElements[z - 1] : nullptr; }
QString symbol(int z) { auto* e = el(z); return e ? QString::fromLatin1(e->symbol) : QString(); }
QString name(int z) {
    auto* e = el(z);
    if (!e) return {};
    QString n = QString::fromLatin1(e->name);
    if (!n.isEmpty()) n[0] = n[0].toUpper();
    return n;
}
int zOf(const QString& s) {
    for (int z = 1; z <= kN; ++z)
        if (s.compare(QLatin1String(kElements[z - 1].symbol), Qt::CaseInsensitive) == 0) return z;
    return 0;
}

std::vector<Line> lines(int z, double minW) {
    std::vector<Line> out;
    auto* e = el(z);
    if (!e) return out;
    for (int i = 0; i < e->nLines; ++i)
        if (e->lines[i].weight >= minW && e->lines[i].energy > 0)
            out.push_back({QString::fromLatin1(e->lines[i].name), e->lines[i].energy, e->lines[i].weight});
    return out;
}

Line mainLine(int z) {
    auto ls = lines(z);
    auto find = [&](const char* n) -> const Line* {
        for (auto& l : ls) if (l.name == n) return &l;
        return nullptr;
    };
    if (auto* k = find("Ka"); k && k->energy <= 12.0) return *k;
    if (auto* l = find("La"); l && l->energy <= 12.0) return *l;
    if (auto* m = find("Ma")) return *m;
    if (auto* k = find("Ka")) return *k;
    if (!ls.empty()) return *std::max_element(ls.begin(), ls.end(), [](auto& a, auto& b) { return a.weight < b.weight; });
    return {"", 0, 0};
}

QString pretty(const QString& l) {
    QString s = l;
    s.replace("a", QString::fromUtf8("α")).replace("b", QString::fromUtf8("β")).replace("g", QString::fromUtf8("γ"))
        .replace("n", QString::fromUtf8("η")).replace("z", QString::fromUtf8("ζ")).replace("l", QString::fromUtf8("ℓ"));
    return s;
}

double fwhm(double e) {
    double v = 130.0 * 130.0 + 2.5 * (e * 1000.0 - 5898.75);
    return std::sqrt(std::max(v, 40.0 * 40.0)) / 1000.0;
}

QPair<int, int> gridPos(int z) {
    static const int periodStart[] = {1, 3, 11, 19, 37, 55, 87, 200};
    if (z >= 57 && z <= 71) return {8, z - 57 + 3};
    if (z >= 89 && z <= 103) return {9, z - 89 + 3};
    int row = 0;
    while (row < 7 && z >= periodStart[row + 1]) ++row;
    int idx = z - periodStart[row];
    int col;
    if (row == 0) col = z == 1 ? 0 : 17;
    else if (row <= 2) col = idx < 2 ? idx : idx + 10;
    else if (row <= 4) col = idx;
    else {  // periods 6, 7: La/Ac placeholder in group 3
        if (idx < 2) col = idx;
        else col = (z >= 72 && z <= 86) || (z >= 104) ? z - (row == 5 ? 72 : 104) + 3 : 2;
    }
    return {row, col};
}

QColor colorFor(int i) {
    static const QColor pal[] = {QColor(255, 40, 40), QColor(40, 230, 60), QColor(50, 90, 255), QColor(0, 230, 230), QColor(255, 60, 255),
                                 QColor(255, 220, 0), QColor(255, 140, 0), QColor(160, 120, 255), QColor(120, 255, 180), QColor(255, 120, 160),
                                 QColor(180, 220, 60), QColor(80, 180, 255)};
    return pal[i % int(sizeof(pal) / sizeof(pal[0]))];
}

double atomicWeight(int z) { auto* e = el(z); return e ? e->weight : 0; }

double edgeEnergy(int z, const QString& line) {
    auto* e = el(z);
    if (!e) return 0;
    QChar sh = line.isEmpty() ? QChar('K') : line[0];
    double v = sh == 'K' ? e->edgeK : sh == 'L' ? e->edgeL3 : e->edgeM5;
    if (v > 0) return v;
    double mx = 0;  // fallback: just above the highest line of that shell
    for (auto& l : lines(z)) if (!l.name.isEmpty() && l.name[0] == sh) mx = std::max(mx, l.energy);
    return mx * 1.02;
}

static double fluorescenceYield(int z, QChar shell) {
    // Burhop / Bambynek semi-empirical fit: (w/(1-w))^(1/4) = A + B Z + C Z^3
    double A, B, C;
    if (shell == 'K') { A = 0.015; B = 0.0327; C = -0.64e-6; }
    else if (shell == 'L') { A = -0.11107; B = 0.01368; C = -2.177e-7; }
    else { A = -0.00036; B = 0.00386; C = 2.0101e-7; }
    double q = A + B * z + C * double(z) * z * z;
    if (q <= 0) return 1e-6;
    double q4 = q * q * q * q;
    return q4 / (1 + q4);
}

static double detectorEfficiency(double e) {
    // windowless SDD: losses only at low energy (approximate)
    return std::exp(-std::pow(0.30 / std::max(e, 0.05), 3.0));
}

double sensitivity(int z, const QString& line, double e0) {
    if (line.isEmpty()) return 0;
    QChar sh = line[0];
    double ec = edgeEnergy(z, line);
    if (ec <= 0 || e0 <= ec) return 0;
    double U = e0 / ec;
    double ns = sh == 'K' ? 2 : sh == 'L' ? 4 : 6;
    double sigma = ns * std::log(U) / (U * ec * ec);  // Bethe, common constants cancel
    double wsum = 0, wl = 0, el_ = 0;
    for (auto& l : lines(z)) {
        if (l.name.isEmpty() || l.name[0] != sh) continue;
        wsum += l.weight;
        if (l.name == line) { wl = l.weight; el_ = l.energy; }
    }
    if (wsum <= 0 || wl <= 0) return 0;
    double A = atomicWeight(z);
    return sigma * fluorescenceYield(z, sh) * (wl / wsum) * detectorEfficiency(el_) / std::max(1.0, A);
}

std::vector<int> autoIdentify(const std::vector<double>& counts, double disp, double off) {
    const int n = int(counts.size());
    if (n < 16) return {};
    // smooth (σ = 1.5 ch) and estimate background with a wide moving minimum + smoothing
    std::vector<double> s(n), bg(n);
    for (int i = 0; i < n; ++i) {
        double a = 0, w = 0;
        for (int k = -4; k <= 4; ++k) {
            int j = std::clamp(i + k, 0, n - 1);
            double g = std::exp(-k * k / (2 * 1.5 * 1.5));
            a += g * counts[j];
            w += g;
        }
        s[i] = a / w;
    }
    const int R = std::max(10, int(0.25 / disp));
    for (int i = 0; i < n; ++i) {
        double m = s[i];
        for (int k = -R; k <= R; ++k) m = std::min(m, s[std::clamp(i + k, 0, n - 1)]);
        bg[i] = m;
    }
    struct Peak { double e, h; };
    std::vector<Peak> peaks;
    for (int i = 2; i < n - 2; ++i) {
        double e = off + disp * i;
        if (e < 0.15 || e > 19.5) continue;
        double net = s[i] - bg[i];
        if (net <= 0 || s[i] < s[i - 1] || s[i] < s[i + 1] || s[i] < s[i - 2] || s[i] < s[i + 2]) continue;
        if (net > 6 * std::sqrt(bg[i] + 4) && net > 20) peaks.push_back({e, net});
    }
    std::sort(peaks.begin(), peaks.end(), [](auto& a, auto& b) { return a.h > b.h; });
    auto netAt = [&](double e) {
        int i = int(std::lround((e - off) / disp));
        if (i < 0 || i >= n) return 0.0;
        return s[i] - bg[i];
    };
    auto excluded = [](int z) {
        return z <= 3 || z == 2 || z == 10 || z == 18 || z == 36 || z == 54 || z == 86 || z == 43 || z == 61 || (z >= 84 && z != 90 && z != 92);
    };
    const double maxNet = peaks.empty() ? 0 : peaks.front().h;
    peaks.erase(std::remove_if(peaks.begin(), peaks.end(), [&](const Peak& p) { return p.h < 1e-3 * maxNet; }), peaks.end());
    {   // drop pile-up (sum) peaks and Si escape peaks of the strong peaks
        std::vector<Peak> strong;
        for (auto& p : peaks) if (p.h > 0.05 * maxNet) strong.push_back(p);
        peaks.erase(std::remove_if(peaks.begin(), peaks.end(), [&](const Peak& p) {
            for (auto& a : strong) {
                if (std::fabs(p.e - (a.e - 1.74)) < 0.04 && p.h < 0.02 * a.h) return true;  // Si Kα escape
                for (auto& b : strong)
                    if (std::fabs(p.e - (a.e + b.e)) < 0.05 && p.h < 0.05 * std::min(a.h, b.h)) return true;  // sum peak
            }
            return false;
        }), peaks.end());
    }
    auto tolAt = [](double e) { return std::max(0.03, 0.5 * fwhm(e)); };
    // score: each observed peak counts once (max weight of the element's lines on it);
    // strong lines of the element that fall where nothing is observed are penalised.
    auto score = [&](int z, double definingE) {
        auto ls = lines(z, 0.05);
        double sc = 0;
        std::vector<bool> used(peaks.size(), false);
        for (auto& l : ls) {
            if (l.energy < 0.2 || l.energy > 19.5) continue;
            int hit = -1;
            for (size_t q = 0; q < peaks.size(); ++q)
                if (std::fabs(peaks[q].e - l.energy) < tolAt(l.energy)) { hit = int(q); break; }
            if (hit >= 0) {
                if (!used[size_t(hit)]) { sc += l.weight; used[size_t(hit)] = true; }
            } else if (l.weight >= 0.5) {
                double h = netAt(l.energy);
                double b = bg[std::clamp(int((l.energy - off) / disp), 0, n - 1)];
                if (h < 3 * std::sqrt(b + 4)) sc -= 1.0;
            }
        }
        double best = 1e9;  // closeness of the defining line
        for (auto& l : ls) if (l.weight >= 0.5) best = std::min(best, std::fabs(l.energy - definingE));
        return sc - 0.3 * best / tolAt(definingE);
    };
    std::vector<int> found;
    std::vector<bool> explained(peaks.size(), false);
    for (size_t p = 0; p < peaks.size() && found.size() < 16; ++p) {
        if (explained[p]) continue;
        const double tol = tolAt(peaks[p].e);
        int best = 0;
        double bestScore = 0.2;
        for (int z = 4; z <= maxZ(); ++z) {
            if (excluded(z) || std::find(found.begin(), found.end(), z) != found.end()) continue;
            bool hit = false;
            for (auto& l : lines(z, 0.5)) if (std::fabs(l.energy - peaks[p].e) < tol) hit = true;
            if (!hit) continue;
            double sc = score(z, peaks[p].e);
            if (sc > bestScore) { bestScore = sc; best = z; }
        }
        if (best) {
            found.push_back(best);
            for (size_t q = 0; q < peaks.size(); ++q)
                for (auto& l : lines(best, 0.05))
                    if (std::fabs(peaks[q].e - l.energy) < tolAt(l.energy)) explained[q] = true;
        }
    }
    std::sort(found.begin(), found.end());
    return found;
}

}  // namespace Xray
