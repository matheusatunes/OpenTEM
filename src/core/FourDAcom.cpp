#include "FourDAcom.h"
#include <QHash>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <atomic>
#include <numeric>
#ifdef _OPENMP
#include <omp.h>
#endif

using Cryst::V3;

namespace Acom {

namespace {
V3 mul(const std::array<double, 9>& R, const V3& v) {
    return {R[0] * v.x + R[1] * v.y + R[2] * v.z, R[3] * v.x + R[4] * v.y + R[5] * v.z, R[6] * v.x + R[7] * v.y + R[8] * v.z};
}
V3 unit(const V3& v) {
    const double n = Cryst::norm(v);
    return n > 0 ? v * (1 / n) : v;
}
qint64 hklKey(int h, int k, int l) { return (qint64(h + 512) << 20) | (qint64(k + 512) << 10) | qint64(l + 512); }
// Generic direction used to pick one representative of each set of symmetry-equivalent directions.
const V3 kRef = unit(V3{0.913, 0.355, 0.201});
}  // namespace

void preparePhase(Phase& ph, double gmax) {
    const Cryst::Crystal& c = ph.crystal;
    ph.refl = Cryst::reflections(c, gmax);
    // Laue group: integer matrices (entries −1…1) in the direct basis that are orthogonal in Cartesian
    // space and map every strong reflection onto one of equal intensity.
    QHash<qint64, double> I;
    for (const auto& r : ph.refl) I.insert(hklKey(r.h, r.k, r.l), r.I);
    std::vector<const Cryst::Reflection*> test;
    for (const auto& r : ph.refl)
        if (r.I > 0.003) test.push_back(&r);
    std::sort(test.begin(), test.end(), [](auto* a, auto* b) { return a->g < b->g; });
    if (test.size() > 300) test.resize(300);
    // A (columns a,b,c) and its inverse (rows a*, b*, c*)
    double A[3][3], Ai[3][3];
    for (int i = 0; i < 3; ++i) {
        const double ac[3] = {c.A[i].x, c.A[i].y, c.A[i].z};
        const double bc[3] = {c.Bs[i].x, c.Bs[i].y, c.Bs[i].z};
        for (int r = 0; r < 3; ++r) A[r][i] = ac[r], Ai[i][r] = bc[r];
    }
    ph.laue.clear();
    int M[9];
    for (int code = 0; code < 19683; ++code) {
        int t = code;
        for (int k = 0; k < 9; ++k) M[k] = t % 3 - 1, t /= 3;
        const int det = M[0] * (M[4] * M[8] - M[5] * M[7]) - M[1] * (M[3] * M[8] - M[5] * M[6]) + M[2] * (M[3] * M[7] - M[4] * M[6]);
        if (det != 1 && det != -1) continue;
        // Rc = A M A^-1
        double AM[3][3] = {}, R[3][3] = {};
        for (int r = 0; r < 3; ++r)
            for (int s = 0; s < 3; ++s)
                for (int k = 0; k < 3; ++k) AM[r][s] += A[r][k] * M[k * 3 + s];
        for (int r = 0; r < 3; ++r)
            for (int s = 0; s < 3; ++s)
                for (int k = 0; k < 3; ++k) R[r][s] += AM[r][k] * Ai[k][s];
        double err = 0;
        for (int r = 0; r < 3; ++r)
            for (int s = 0; s < 3; ++s) {
                double d = 0;
                for (int k = 0; k < 3; ++k) d += R[k][r] * R[k][s];
                err = std::max(err, std::abs(d - (r == s)));
            }
        if (err > 2e-3) continue;
        std::array<double, 9> Rc{R[0][0], R[0][1], R[0][2], R[1][0], R[1][1], R[1][2], R[2][0], R[2][1], R[2][2]};
        bool ok = true;
        for (const auto* rf : test) {
            const V3 g2 = mul(Rc, rf->gc);
            const double h = Cryst::dot(c.A[0], g2), k = Cryst::dot(c.A[1], g2), l = Cryst::dot(c.A[2], g2);
            const int hi = int(std::lround(h)), ki = int(std::lround(k)), li = int(std::lround(l));
            if (std::abs(h - hi) > 1e-3 || std::abs(k - ki) > 1e-3 || std::abs(l - li) > 1e-3) { ok = false; break; }
            auto it = I.constFind(hklKey(hi, ki, li));
            if (it == I.constEnd() || std::abs(*it - rf->I) > 0.02 * std::max(*it, rf->I) + 1e-4) { ok = false; break; }
        }
        if (ok) ph.laue.push_back(Rc);
    }
    // Friedel's law: the pattern is centrosymmetric, so −1 is always part of the Laue group
    const size_t n0 = ph.laue.size();
    for (size_t i = 0; i < n0; ++i) {
        std::array<double, 9> m = ph.laue[i];
        for (double& v : m) v = -v;
        bool have = false;
        for (const auto& q : ph.laue) {
            double d = 0;
            for (int k = 0; k < 9; ++k) d = std::max(d, std::abs(q[size_t(k)] - m[size_t(k)]));
            if (d < 1e-6) { have = true; break; }
        }
        if (!have) ph.laue.push_back(m);
    }
    if (ph.laue.empty()) ph.laue.push_back({1, 0, 0, 0, 1, 0, 0, 0, 1});
    ph.cubic = ph.laue.size() >= 24 && std::abs(c.a - c.b) < 1e-3 && std::abs(c.a - c.c) < 1e-3;
    ph.hexagonal = !ph.cubic && std::abs(c.gamma - 120) < 0.1 && ph.laue.size() >= 12;
}

Template makeTemplate(const Phase& ph, int phaseIndex, const V3& dirIn, const BankParams& p) {
    Template t;
    t.phase = phaseIndex;
    t.dir = unit(dirIn);
    const V3 helper = std::abs(t.dir.z) < 0.9 ? V3{0, 0, 1} : V3{1, 0, 0};
    t.e1 = unit(Cryst::cross(helper, t.dir));
    t.e2 = Cryst::cross(t.dir, t.e1);
    const double tp = std::tan(p.precessionDeg * M_PI / 180);
    double n2 = 0;
    for (const auto& r : ph.refl) {
        if (r.I < p.minRelI || r.g > p.gmax) continue;
        const double s = Cryst::dot(r.gc, t.dir);
        const double lim = r.g * tp + p.excitation + 0.5 * p.wavelength * r.g * r.g;
        if (std::abs(s) > lim) continue;
        const V3 gp = r.gc - t.dir * s;
        const double rr = Cryst::norm(gp);
        if (rr < 1e-6) continue;
        const double q = s / lim;
        const float w = float(std::sqrt(r.I) * (1 - q * q));
        t.spots.push_back({float(rr), float(std::atan2(Cryst::dot(gp, t.e2), Cryst::dot(gp, t.e1))), w});
        n2 += double(w) * w;
    }
    if (p.maxSpots > 0 && int(t.spots.size()) > p.maxSpots) {
        std::nth_element(t.spots.begin(), t.spots.begin() + p.maxSpots, t.spots.end(), [](const TSpot& a, const TSpot& b) { return a.w > b.w; });
        t.spots.resize(size_t(p.maxSpots));
        n2 = 0;
        for (const auto& s : t.spots) n2 += double(s.w) * s.w;
    }
    std::sort(t.spots.begin(), t.spots.end(), [](const TSpot& a, const TSpot& b) { return a.r < b.r; });
    t.norm = float(std::sqrt(n2));
    return t;
}

Bank buildBank(std::vector<Phase> phases, const BankParams& p, FourD::Job* job) {
    Bank b;
    b.p = p;
    b.phases = std::move(phases);
    const double step = p.stepDeg * M_PI / 180;
    const int N = std::max(200, int(std::lround(4 * M_PI / (step * step))));
    const double golden = M_PI * (3 - std::sqrt(5.0));
    for (size_t pi = 0; pi < b.phases.size(); ++pi) {
        Phase& ph = b.phases[pi];
        if (ph.refl.empty()) preparePhase(ph, p.gmax);
        std::vector<V3> dirs;
        // zone constraint: unit zone axes (Cartesian); a direction is kept if any symmetry equivalent lies within the cone
        std::vector<V3> zc;
        for (const auto& z : ph.zones) {
            const V3 v = ph.crystal.rvec(z[0], z[1], z[2]);
            if (Cryst::norm(v) > 1e-9) zc.push_back(unit(v));
        }
        const double cz = std::cos(ph.zoneTolDeg * M_PI / 180);
        auto inCone = [&](const V3& v) {
            for (const auto& z : zc)
                for (const auto& R : ph.laue)
                    if (std::abs(Cryst::dot(mul(R, z), v)) >= cz) return true;
            return false;
        };
        const int Np = zc.empty() ? N : 9 * N;  // 3× finer inside the cones
        auto isRep = [&](const V3& v) {
            const double own = Cryst::dot(v, kRef);
            for (const auto& R : ph.laue)
                if (Cryst::dot(mul(R, v), kRef) > own + 1e-9) return false;
            return true;
        };
        for (int i = 0; i < Np; ++i) {
            const double z = 1 - (2 * i + 1.0) / Np, r = std::sqrt(std::max(0.0, 1 - z * z)), phi = i * golden;
            const V3 v{r * std::cos(phi), r * std::sin(phi), z};
            if (!zc.empty() && !inCone(v)) continue;
            if (isRep(v)) dirs.push_back(v);
        }
        for (const auto& z : zc) dirs.push_back(z);  // the exact zone axes (any equivalent is fine: matching is per direction)
        std::vector<Template> tp(dirs.size());
#pragma omp parallel for schedule(dynamic, 16)
        for (int i = 0; i < int(dirs.size()); ++i) tp[size_t(i)] = makeTemplate(ph, int(pi), dirs[size_t(i)], p);
        int kept = 0;
        for (auto& t : tp)
            if (t.spots.size() >= 2 && t.norm > 0) b.t.push_back(std::move(t)), ++kept;
        b.perPhase.push_back(kept);
        if (job) job->progress = double(pi + 1) / b.phases.size();
    }
    // neighbour lists and a coarse cover, per phase (directions + Laue symmetry: the closest equivalent counts)
    {
        const double cn = std::cos(2.2 * step), cc = std::cos(3.0 * step);
        b.nbr.assign(b.t.size(), {});
        std::vector<int> start;
        for (size_t i = 0; i < b.t.size(); ++i)
            if (i == 0 || b.t[i].phase != b.t[i - 1].phase) start.push_back(int(i));
        start.push_back(int(b.t.size()));
        for (size_t k = 0; k + 1 < start.size(); ++k) {
            const int i0 = start[k], i1 = start[k + 1];
            const auto& laue = b.phases[size_t(b.t[size_t(i0)].phase)].laue;
            auto cosEq = [&](const V3& a, const V3& c) {  // max over symmetry equivalents
                double m = -1;
                for (const auto& R : laue) m = std::max(m, Cryst::dot(mul(R, a), c));
                return m;
            };
#pragma omp parallel for schedule(dynamic, 16)
            for (int i = i0; i < i1; ++i)
                for (int j = i0; j < i1; ++j)
                    if (i != j && cosEq(b.t[size_t(i)].dir, b.t[size_t(j)].dir) > cn) b.nbr[size_t(i)].push_back(j);
            std::vector<char> covered(size_t(i1 - i0), 0);
            for (int i = i0; i < i1; ++i) {
                if (covered[size_t(i - i0)]) continue;
                b.coarse.push_back(i);
                for (int j = i0; j < i1; ++j)
                    if (!covered[size_t(j - i0)] && cosEq(b.t[size_t(i)].dir, b.t[size_t(j)].dir) > cc) covered[size_t(j - i0)] = 1;
            }
        }
    }
    // distinct spot radii on a 0.0005 1/Å grid; each template spot points at its radius
    std::vector<int> qs;
    for (const auto& t : b.t)
        for (const auto& s : t.spots) qs.push_back(int(std::lround(s.r / 0.0005)));
    std::sort(qs.begin(), qs.end());
    qs.erase(std::unique(qs.begin(), qs.end()), qs.end());
    b.radii.resize(qs.size());
    for (size_t i = 0; i < qs.size(); ++i) b.radii[i] = float(qs[i] * 0.0005);
    for (auto& t : b.t)
        for (auto& s : t.spots) s.q = uint32_t(std::lower_bound(qs.begin(), qs.end(), int(std::lround(s.r / 0.0005))) - qs.begin());
    return b;
}

std::vector<TSpot> toSpots(const FourD::Peak* pk, int n, double cx, double cy, double cal, double gmax, double minR) {
    std::vector<TSpot> s;
    s.reserve(size_t(n));
    for (int i = 0; i < n; ++i) {
        const double dx = (pk[i].x - cx) * cal, dy = -(pk[i].y - cy) * cal;
        const double r = std::hypot(dx, dy);
        if (r < minR || r > gmax) continue;
        s.push_back({float(r), float(std::atan2(dy, dx)), float(std::sqrt(std::max(0.f, pk[i].I)))});
    }
    std::sort(s.begin(), s.end(), [](const TSpot& a, const TSpot& b) { return a.r < b.r; });
    return s;
}

std::atomic<long long>* g_evalCount = nullptr;  // diagnostics (tests)

Match matchSpots(const Bank& bank, const std::vector<TSpot>& spots, const MatchParams& mp, int onlyPhase, int seed) {
    Match best;
    if (spots.size() < 2 || bank.t.empty()) return best;
    const int nb = std::max(36, int(std::lround(360.0 / mp.angStepDeg)));
    const double binW = 2 * M_PI / nb;
    std::vector<float> hist(size_t(nb), 0.f);
    std::vector<int> touched;
    touched.reserve(4096);
    double fn2 = 0;
    for (const auto& s : spots) fn2 += double(s.w) * s.w;
    const double fn = std::sqrt(fn2);
    std::vector<float> phaseBest(bank.phases.size(), 0.f);
    const float tolA = float(mp.tolG), tolR = float(mp.tolRel);
    auto evaluate = [&](size_t ti) {
        const Template& t = bank.t[ti];
        const auto& ts = t.spots;
        for (const TSpot& s : spots) {
            const float tol = tolA + tolR * s.r;
            // template spots with |r − r_s| < tol (sorted by r)
            auto lo = std::lower_bound(ts.begin(), ts.end(), s.r - tol, [](const TSpot& a, float v) { return a.r < v; });
            const double hwRad = std::max(binW, double(tol) / std::max(0.05f, s.r));
            const int hwb = int(std::ceil(hwRad / binW));
            for (auto it = lo; it != ts.end() && it->r <= s.r + tol; ++it) {
                const double kr = 1 - std::abs(it->r - s.r) / tol;
                const double base = double(s.w) * it->w * kr;
                double d = s.a - it->a;  // rotation taking the template spot onto the measured one
                d -= 2 * M_PI * std::floor(d / (2 * M_PI));
                const double fb = d / binW;
                const int c0 = int(std::floor(fb));
                for (int b = c0 - hwb; b <= c0 + hwb + 1; ++b) {
                    const double dist = std::abs(b - fb) * binW;
                    if (dist >= hwRad) continue;
                    const int bi = ((b % nb) + nb) % nb;
                    if (hist[size_t(bi)] == 0.f) touched.push_back(bi);
                    hist[size_t(bi)] += float(base * (1 - dist / hwRad));
                }
            }
        }
        float mx = 0;
        int mb = 0;
        for (int bi : touched) {
            if (hist[size_t(bi)] > mx) mx = hist[size_t(bi)], mb = bi;
        }
        for (int bi : touched) hist[size_t(bi)] = 0.f;
        touched.clear();
        const float score = float(mx / (fn * t.norm));
        if (score > phaseBest[size_t(t.phase)]) phaseBest[size_t(t.phase)] = score;
        if (score > best.score) {
            best.score = score;
            best.tmpl = int(ti);
            best.phase = t.phase;
            best.angle = float(mb * 360.0 / nb);
        }
    };
    if (!mp.prune || bank.radii.empty()) {
        for (size_t ti = 0; ti < bank.t.size(); ++ti)
            if (onlyPhase < 0 || bank.t[ti].phase == onlyPhase) evaluate(ti);
    } else {
        // Upper bound of a template's score over all in-plane rotations: every (measured, template) spot pair
        // contributes to the rotation histogram at most once, with angular weight ≤ 1, so
        //   max_θ H(θ) ≤ Σ_template-spots w_t · A(r_t),  A(r) = Σ_measured w_s · max(0, 1 − |r − r_s| / tol_s).
        // Templates whose bound cannot beat the best score of their phase are skipped: same result, much faster.
        std::vector<float> A(bank.radii.size(), 0.f);
        for (const TSpot& s : spots) {
            const float tol = tolA + tolR * s.r;
            auto lo = std::lower_bound(bank.radii.begin(), bank.radii.end(), s.r - tol);
            for (auto it = lo; it != bank.radii.end() && *it <= s.r + tol; ++it) A[size_t(it - bank.radii.begin())] += s.w * (1 - std::abs(*it - s.r) / tol);
        }
        std::vector<std::pair<float, int>> order;
        order.reserve(bank.t.size());
        for (size_t ti = 0; ti < bank.t.size(); ++ti) {
            const Template& t = bank.t[ti];
            if (onlyPhase >= 0 && t.phase != onlyPhase) continue;
            double ub = 0;
            for (const TSpot& q : t.spots) ub += q.w * A[q.q];
            // 1.05: radii are quantised to 0.0005 1/Å (kernel change ≤ 3 %)
            const float bound = float(1.05 * ub / (fn * t.norm)) + 1e-5f;
            if (bound > 0) order.push_back({bound, int(ti)});
        }
        std::sort(order.begin(), order.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        if (seed >= 0 && seed < int(bank.t.size()) && (onlyPhase < 0 || bank.t[size_t(seed)].phase == onlyPhase)) evaluate(size_t(seed));
        const float of = float(mp.otherFloor);
        auto need = [&](int phase) { return std::max(phaseBest[size_t(phase)], phase == best.phase ? 0.f : of * best.score); };
        for (const auto& [bound, ti] : order) {
            // sorted by bound: once no phase can improve (or reach the floor), stop
            float floorAll = 1e9f;
            for (size_t p = 0; p < phaseBest.size(); ++p)
                if (onlyPhase < 0 || int(p) == onlyPhase) floorAll = std::min(floorAll, need(int(p)));
            if (bound <= floorAll) break;
            if (bound <= need(bank.t[size_t(ti)].phase)) continue;
            evaluate(size_t(ti));
            if (g_evalCount) ++*g_evalCount;
        }
    }
    for (size_t p = 0; p < phaseBest.size(); ++p)
        if (int(p) != best.phase) best.other = std::max(best.other, phaseBest[p]);
    // sub-bin refinement of the in-plane angle (weighted mean of matched spot rotations)
    if (best.tmpl >= 0) {
        const Template& t = bank.t[size_t(best.tmpl)];
        const double a0 = best.angle * M_PI / 180;
        double sw = 0, sd = 0;
        for (const TSpot& s : spots)
            for (const TSpot& q : t.spots) {
                const float tol = tolA + tolR * s.r;
                if (std::abs(q.r - s.r) > tol) continue;
                double d = s.a - q.a - a0;
                d = std::remainder(d, 2 * M_PI);
                if (std::abs(d) * s.r > tol) continue;
                const double w = double(s.w) * q.w;
                sw += w, sd += w * d;
            }
        if (sw > 0) best.angle = float(std::fmod((a0 + sd / sw) * 180 / M_PI + 720, 360));
    }
    return best;
}

// Neighbour-guided search: hill-climb from the seed through neighbouring directions of its phase; other phases are
// screened on the coarse cover and refined locally only if they come within reach (reliability). Falls back to the
// full search when the local best is clearly worse than the seed's previous score (grain / phase boundary).
static Match matchFast(const Bank& bank, const std::vector<TSpot>& spots, const MatchParams& mp, int seed, float seedScore) {
    MatchParams full = mp;
    full.fast = false;
    if (seed < 0 || bank.nbr.empty()) return matchSpots(bank, spots, full);
    // evaluate a list of templates with matchSpots' scorer: reuse it through a one-template view is costly, so score directly
    const int nb = std::max(36, int(std::lround(360.0 / mp.angStepDeg)));
    const double binW = 2 * M_PI / nb;
    std::vector<float> hist(size_t(nb), 0.f);
    std::vector<int> touched;
    double fn2 = 0;
    for (const auto& s : spots) fn2 += double(s.w) * s.w;
    const double fn = std::sqrt(fn2);
    if (spots.size() < 2 || fn <= 0) return Match();
    const float tolA = float(mp.tolG), tolR = float(mp.tolRel);
    std::vector<float> score(bank.t.size(), -1.f);
    std::vector<int> bin(bank.t.size(), 0);
    auto eval = [&](int ti) {
        if (score[size_t(ti)] >= 0) return score[size_t(ti)];
        const auto& ts = bank.t[size_t(ti)].spots;
        for (const TSpot& s : spots) {
            const float tol = tolA + tolR * s.r;
            auto lo = std::lower_bound(ts.begin(), ts.end(), s.r - tol, [](const TSpot& a, float v) { return a.r < v; });
            const double hwRad = std::max(binW, double(tol) / std::max(0.05f, s.r));
            const int hwb = int(std::ceil(hwRad / binW));
            for (auto it = lo; it != ts.end() && it->r <= s.r + tol; ++it) {
                const double base = double(s.w) * it->w * (1 - std::abs(it->r - s.r) / tol);
                double d = s.a - it->a;
                d -= 2 * M_PI * std::floor(d / (2 * M_PI));
                const double fb = d / binW;
                const int c0 = int(std::floor(fb));
                for (int b = c0 - hwb; b <= c0 + hwb + 1; ++b) {
                    const double dist = std::abs(b - fb) * binW;
                    if (dist >= hwRad) continue;
                    const int bi = ((b % nb) + nb) % nb;
                    if (hist[size_t(bi)] == 0.f) touched.push_back(bi);
                    hist[size_t(bi)] += float(base * (1 - dist / hwRad));
                }
            }
        }
        float mx = 0;
        int mb = 0;
        for (int bi : touched)
            if (hist[size_t(bi)] > mx) mx = hist[size_t(bi)], mb = bi;
        for (int bi : touched) hist[size_t(bi)] = 0.f;
        touched.clear();
        score[size_t(ti)] = float(mx / (fn * bank.t[size_t(ti)].norm));
        bin[size_t(ti)] = mb;
        return score[size_t(ti)];
    };
    auto climb = [&](int start) {
        int cur = start;
        float cs = eval(cur);
        for (int it = 0; it < 12; ++it) {
            int next = cur;
            for (int j : bank.nbr[size_t(cur)])
                if (eval(j) > cs) cs = score[size_t(j)], next = j;
            if (next == cur) break;
            cur = next;
        }
        return cur;
    };
    const int top = climb(seed);
    if (score[size_t(top)] < 0.85f * seedScore) return matchSpots(bank, spots, full);  // something changed here
    const int phase = bank.t[size_t(top)].phase;
    // other phases: coarse cover, then a local climb if they come within reach
    std::vector<int> bestOf(bank.phases.size(), -1);
    for (int ti : bank.coarse) {
        const int ph = bank.t[size_t(ti)].phase;
        if (ph == phase) continue;
        if (bestOf[size_t(ph)] < 0 || eval(ti) > score[size_t(bestOf[size_t(ph)])]) {
            eval(ti);
            if (bestOf[size_t(ph)] < 0 || score[size_t(ti)] > score[size_t(bestOf[size_t(ph)])]) bestOf[size_t(ph)] = ti;
        }
    }
    Match m;
    m.tmpl = top, m.phase = phase, m.score = score[size_t(top)], m.angle = float(bin[size_t(top)] * 360.0 / nb);
    for (size_t ph = 0; ph < bank.phases.size(); ++ph) {
        if (int(ph) == phase || bestOf[ph] < 0) continue;
        int b = bestOf[ph];
        if (score[size_t(b)] >= float(mp.otherFloor) * m.score) b = climb(b);
        if (score[size_t(b)] > m.score) return matchSpots(bank, spots, full);  // another phase wins: do it properly
        m.other = std::max(m.other, score[size_t(b)]);
    }
    // in-plane refinement as in matchSpots
    const Template& t = bank.t[size_t(m.tmpl)];
    const double a0 = m.angle * M_PI / 180;
    double sw = 0, sd = 0;
    for (const TSpot& s : spots)
        for (const TSpot& q : t.spots) {
            const float tol = tolA + tolR * s.r;
            if (std::abs(q.r - s.r) > tol) continue;
            double d = std::remainder(s.a - q.a - a0, 2 * M_PI);
            if (std::abs(d) * s.r > tol) continue;
            const double w = double(s.w) * q.w;
            sw += w, sd += w * d;
        }
    if (sw > 0) m.angle = float(std::fmod((a0 + sd / sw) * 180 / M_PI + 720, 360));
    return m;
}

Match matchWithMatrix(const Bank& bank, const std::vector<TSpot>& spots, const MatchParams& mp, int matrixSeed) {
    const int mph = mp.matrixPhase;
    MatchParams one = mp;
    one.fast = false;
    one.prune = true;  // exact for a single phase
    Match mm = matchSpots(bank, spots, one, mph, matrixSeed);
    Match out = mm;
    out.other = 0;
    if (mm.tmpl < 0) return out;
    const float tolA = float(mp.tolG), tolR = float(mp.tolRel);
    // matrix spot positions in the detector frame
    std::vector<TSpot> mat;
    for (const TSpot& q : bank.t[size_t(mm.tmpl)].spots) mat.push_back({q.r, float(q.a + mm.angle * M_PI / 180), q.w});
    auto onMatrix = [&](float r, float a) {
        const float tol = tolA + tolR * r;
        for (const TSpot& m : mat) {
            if (std::abs(m.r - r) > tol) continue;
            if (std::abs(std::remainder(double(a - m.a), 2 * M_PI)) * r <= tol) return true;
        }
        return false;
    };
    std::vector<TSpot> res;
    for (const TSpot& s : spots)
        if (!onMatrix(s.r, s.a)) res.push_back(s);
    if (res.size() < 2) return out;
    double fn2 = 0;
    for (const auto& s : res) fn2 += double(s.w) * s.w;
    const double fn = std::sqrt(fn2);
    if (fn <= 0) return out;
    const int nb = std::max(36, int(std::lround(360.0 / mp.angStepDeg)));
    const double binW = 2 * M_PI / nb;
    std::vector<float> hist(size_t(nb), 0.f);
    std::vector<int> touched;
    std::vector<float> phaseBest(bank.phases.size(), 0.f);
    Match best;
    for (size_t ti = 0; ti < bank.t.size(); ++ti) {
        const Template& t = bank.t[ti];
        if (t.phase == mph) continue;
        const auto& ts = t.spots;
        for (const TSpot& s : res) {
            const float tol = tolA + tolR * s.r;
            auto lo = std::lower_bound(ts.begin(), ts.end(), s.r - tol, [](const TSpot& a, float v) { return a.r < v; });
            const double hwRad = std::max(binW, double(tol) / std::max(0.05f, s.r));
            const int hwb = int(std::ceil(hwRad / binW));
            for (auto it = lo; it != ts.end() && it->r <= s.r + tol; ++it) {
                const double base = double(s.w) * it->w * (1 - std::abs(it->r - s.r) / tol);
                double d = s.a - it->a;
                d -= 2 * M_PI * std::floor(d / (2 * M_PI));
                const double fb = d / binW;
                const int c0 = int(std::floor(fb));
                for (int b = c0 - hwb; b <= c0 + hwb + 1; ++b) {
                    const double dist = std::abs(b - fb) * binW;
                    if (dist >= hwRad) continue;
                    const int bi = ((b % nb) + nb) % nb;
                    if (hist[size_t(bi)] == 0.f) touched.push_back(bi);
                    hist[size_t(bi)] += float(base * (1 - dist / hwRad));
                }
            }
        }
        float mx = 0;
        int mb = 0;
        for (int bi : touched)
            if (hist[size_t(bi)] > mx) mx = hist[size_t(bi)], mb = bi;
        for (int bi : touched) hist[size_t(bi)] = 0.f;
        touched.clear();
        if (mx <= 0) continue;
        // template norm without the spots that land on matrix positions at this rotation
        double n2 = 0;
        const double rot = (mb + 0.5) * binW;
        for (const TSpot& q : ts)
            if (!onMatrix(q.r, float(q.a + rot))) n2 += double(q.w) * q.w;
        if (n2 <= 0) continue;
        const float score = float(std::min(1.0, mx / (fn * std::sqrt(n2))));
        if (score > phaseBest[size_t(t.phase)]) phaseBest[size_t(t.phase)] = score;
        if (score > best.score) best.score = score, best.tmpl = int(ti), best.phase = t.phase, best.angle = float(mb * 360.0 / nb);
    }
    if (best.tmpl < 0) return out;
    if (best.score < float(mp.precipMin)) {
        out.other = best.score;
        return out;
    }
    for (size_t p = 0; p < phaseBest.size(); ++p)
        if (int(p) != best.phase && int(p) != mph) best.other = std::max(best.other, phaseBest[p]);
    // in-plane refinement on the residual spots
    const Template& t = bank.t[size_t(best.tmpl)];
    const double a0 = best.angle * M_PI / 180;
    double sw = 0, sd = 0;
    for (const TSpot& s : res)
        for (const TSpot& q : t.spots) {
            const float tol = tolA + tolR * s.r;
            if (std::abs(q.r - s.r) > tol) continue;
            const double d = std::remainder(s.a - q.a - a0, 2 * M_PI);
            if (std::abs(d) * s.r > tol) continue;
            sw += double(s.w) * q.w, sd += double(s.w) * q.w * d;
        }
    if (sw > 0) best.angle = float(std::fmod((a0 + sd / sw) * 180 / M_PI + 720, 360));
    return best;
}

std::vector<Match> matchAll(const Bank& bank, const FourD::PeakList& pl, double cx, double cy, double beamRadius, double cal,
                            const MatchParams& mp, FourD::Job* job, int scanW, const std::vector<uint8_t>* mask) {
    const int N = int(pl.start.size()) - 1;
    const bool useMask = mask && int(mask->size()) == N;
    const int todo = useMask ? int(std::count_if(mask->begin(), mask->end(), [](uint8_t v) { return v != 0; })) : N;
    std::vector<Match> out(size_t(std::max(0, N)));
    std::atomic<int> done{0};
    const int W = scanW > 0 ? scanW : 1;
    const int rows = (N + W - 1) / W;
#pragma omp parallel for schedule(dynamic, 1)
    for (int row = 0; row < rows; ++row) {
        int seed = -1;
        float seedScore = 0;
        for (int i = row * W; i < std::min(N, (row + 1) * W); ++i) {
            if (job && job->cancel) break;
            if (useMask && !(*mask)[size_t(i)]) {
                seed = -1;
                continue;
            }
            double bx, by;
            FourD::directBeam(pl.at(i), pl.count(i), cx, cy, beamRadius, &bx, &by);
            const auto sp = toSpots(pl.at(i), pl.count(i), bx, by, cal, bank.p.gmax);
            if (mp.matrixPhase >= 0 && mp.matrixPhase < int(bank.phases.size())) {
                out[size_t(i)] = matchWithMatrix(bank, sp, mp, scanW > 0 ? seed : -1);
                seed = out[size_t(i)].phase == mp.matrixPhase ? out[size_t(i)].tmpl : seed;  // seed = last matrix template
                const int d = ++done;
#ifdef _OPENMP
                if (job && omp_get_thread_num() == 0) job->progress = double(d) / std::max(1, todo);
#endif
                (void)d;
                continue;
            }
            out[size_t(i)] = (mp.fast && scanW > 0) ? matchFast(bank, sp, mp, seed, seedScore) : matchSpots(bank, sp, mp, -1, scanW > 0 ? seed : -1);
            seed = out[size_t(i)].tmpl;
            seedScore = out[size_t(i)].score;
            const int d = ++done;
#ifdef _OPENMP
            if (job && omp_get_thread_num() == 0) job->progress = double(d) / std::max(1, todo);
#else
            if (job) job->progress = double(d) / N;
#endif
        }
    }
    if (job) job->progress = 1;
    return out;
}

void majorityFilter(std::vector<Match>& m, int W, int H, const std::vector<uint8_t>* mask) {
    if (W <= 0 || H <= 0 || int(m.size()) != W * H) return;
    const bool useMask = mask && int(mask->size()) == W * H;
    const std::vector<Match> src = m;
#pragma omp parallel for schedule(static)
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int i = y * W + x;
            if (useMask && !(*mask)[size_t(i)]) continue;
            int ph[9], nb[9], n = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int xx = x + dx, yy = y + dy;
                    if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                    const int j = yy * W + xx;
                    if (useMask && !(*mask)[size_t(j)]) continue;
                    ph[n] = src[size_t(j)].phase, nb[n] = j, ++n;
                }
            auto count = [&](int p) { int c = 0; for (int k = 0; k < n; ++k) c += ph[k] == p; return c; };
            const int own = src[size_t(i)].phase, ownC = count(own);
            int bestP = own, bestC = ownC;
            for (int k = 0; k < n; ++k) {
                const int c = count(ph[k]);
                if (c > bestC || (c == bestC && ph[k] != own && bestP != own && ph[k] < bestP)) bestP = ph[k], bestC = c;
            }
            if (bestP == own) continue;
            int pick = -1;
            for (int k = 0; k < n; ++k)
                if (ph[k] == bestP && (pick < 0 || src[size_t(nb[k])].score > src[size_t(pick)].score)) pick = nb[k];
            if (pick >= 0) m[size_t(i)] = src[size_t(pick)];
        }
}

double calibrate(const Bank& bank, const std::vector<FourD::Peak>& peaks, double cx, double cy, double cal0, double range,
                 const MatchParams& mp, Match* bestOut) {
    double bestCal = cal0;
    Match best;
    auto tryCal = [&](double cal) {
        const auto sp = toSpots(peaks.data(), int(peaks.size()), cx, cy, cal, bank.p.gmax);
        const Match m = matchSpots(bank, sp, mp);
        if (m.score > best.score) best = m, bestCal = cal;
    };
    for (double f = 1 - range; f <= 1 + range + 1e-9; f += 0.004) tryCal(cal0 * f);
    const double c1 = bestCal;
    for (double f = -0.004; f <= 0.004 + 1e-9; f += 0.0005) tryCal(c1 * (1 + f));
    // least squares on the matched spots: |g_calc| ≈ cal · |r_measured (px)|
    for (int it = 0; it < 5 && best.tmpl >= 0; ++it) {
        const auto sim = simulate(bank, best, cx, cy, bestCal);
        double sgr = 0, srr = 0;
        for (const auto& s : sim) {
            const double gx = (s.x - cx) * bestCal, gy = (s.y - cy) * bestCal, g = std::hypot(gx, gy);
            if (g < 0.1 || s.w < 0.05) continue;
            double bd = 1e9;
            const FourD::Peak* bp = nullptr;
            for (const auto& q : peaks) {
                const double d = std::hypot(q.x - s.x, q.y - s.y);
                if (d < bd) bd = d, bp = &q;
            }
            if (!bp || bd * bestCal > mp.tolG + mp.tolRel * g) continue;
            const double r = std::hypot(bp->x - cx, bp->y - cy);
            const double w = std::sqrt(std::max(0.f, bp->I)) * s.w;
            sgr += w * g * r, srr += w * r * r;
        }
        if (srr <= 0) break;
        const double c2 = sgr / srr;
        const auto sp = toSpots(peaks.data(), int(peaks.size()), cx, cy, c2, bank.p.gmax);
        const Match m = matchSpots(bank, sp, mp);
        if (qEnvironmentVariableIsSet("FD_DEBUGCAL")) std::fprintf(stderr, "cal LS: %.6g -> %.6g, score %.3f -> %.3f\n", bestCal, c2, best.score, m.score);
        if (m.score < 0.9 * best.score) break;
        best = m, bestCal = c2;
    }
    if (bestOut) *bestOut = best;
    return bestCal;
}

std::vector<DrawSpot> simulate(const Bank& bank, const Match& m, double cx, double cy, double cal) {
    std::vector<DrawSpot> out;
    if (m.tmpl < 0) return out;
    const Template& t = bank.t[size_t(m.tmpl)];
    const Phase& ph = bank.phases[size_t(t.phase)];
    const double tp = std::tan(bank.p.precessionDeg * M_PI / 180);
    const double a0 = m.angle * M_PI / 180;
    for (const auto& r : ph.refl) {
        if (r.I < bank.p.minRelI || r.g > bank.p.gmax) continue;
        const double s = Cryst::dot(r.gc, t.dir);
        const double lim = r.g * tp + bank.p.excitation + 0.5 * bank.p.wavelength * r.g * r.g;
        if (std::abs(s) > lim) continue;
        const double u = Cryst::dot(r.gc, t.e1), v = Cryst::dot(r.gc, t.e2);
        const double x = u * std::cos(a0) - v * std::sin(a0), y = u * std::sin(a0) + v * std::cos(a0);
        const double q = s / lim;
        out.push_back({cx + x / cal, cy - y / cal, std::sqrt(r.I) * (1 - q * q), r.h, r.k, r.l});
    }
    return out;
}

QString zoneString(const Cryst::Crystal& c, const V3& dir) {
    // direct-lattice components: dir = u a + v b + w c  →  u = dir · a*
    const double u[3] = {Cryst::dot(dir, c.Bs[0]), Cryst::dot(dir, c.Bs[1]), Cryst::dot(dir, c.Bs[2])};
    const double m = std::max({std::abs(u[0]), std::abs(u[1]), std::abs(u[2])});
    if (m <= 0) return "?";
    // smallest indices within 2.2° (the template grid is ~1.5°); otherwise the closest up to 12
    int bestI[3] = {0, 0, 1};
    double bestAng = 1e9;
    for (int n = 1; n <= 12; ++n) {
        int q[3];
        for (int k = 0; k < 3; ++k) q[k] = int(std::lround(u[k] / m * n));
        const V3 r = c.rvec(q[0], q[1], q[2]);
        const double nr = Cryst::norm(r);
        if (nr <= 0) continue;
        const double ang = std::acos(std::clamp(Cryst::dot(r, dir) / nr, -1.0, 1.0)) * 180 / M_PI;
        if (ang < bestAng - 1e-6) {
            bestAng = ang;
            std::copy(q, q + 3, bestI);
        }
        if (ang < 2.2) break;
    }
    // reduce by the common divisor
    int g = 0;
    for (int v : bestI) g = std::gcd(g, std::abs(v));
    if (g > 1)
        for (int& v : bestI) v /= g;
    // canonical sign: first non-zero index positive
    for (int k = 0; k < 3; ++k)
        if (bestI[k] != 0) {
            if (bestI[k] < 0)
                for (int& v : bestI) v = -v;
            break;
        }
    return (bestAng < 0.6 ? QString() : QString("≈")) + Cryst::uvwString(bestI[0], bestI[1], bestI[2]);
}

namespace {
// direction folded into one fundamental sector for the colour key
V3 foldCubic(V3 v) {
    double a[3] = {std::abs(v.x), std::abs(v.y), std::abs(v.z)};
    std::sort(a, a + 3);  // a0 ≤ a1 ≤ a2  → triangle [001]-[101]-[111]
    return {a[0], a[1], a[2]};
}
QColor cubicColor(V3 f) {
    // f = (x ≤ y ≤ z) on the unit sphere: [001] red, [101] green, [111] blue
    double r = f.z - f.y, g = f.y - f.x, b = f.x * std::sqrt(3.0);
    const double m = std::max({r, g, b, 1e-9});
    r = std::sqrt(r / m), g = std::sqrt(g / m), b = std::sqrt(b / m);
    return QColor::fromRgbF(float(r), float(g), float(b));
}
QColor genericColor(V3 v) {
    if (v.z < 0) v = v * -1;
    const double pol = std::acos(std::clamp(v.z, -1.0, 1.0));  // 0…π/2
    double az = std::atan2(v.y, v.x);
    if (az < 0) az += 2 * M_PI;
    return QColor::fromHsvF(float(az / (2 * M_PI)), float(std::min(1.0, pol / (M_PI / 2))), 1.0f);
}
}  // namespace

QColor ipfColor(const Phase& ph, const V3& dir) {
    if (ph.cubic) return cubicColor(foldCubic(unit(dir)));
    return genericColor(unit(dir));
}

QImage ipfLegend(const Phase& ph, int size) {
    QImage img(size, size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    QFont f = p.font();
    f.setPixelSize(std::max(9, size / 11));
    p.setFont(f);
    if (ph.cubic) {
        // stereographic standard triangle 001–101–111 ([001] at the origin, [101] on +x)
        const double sc = size * 0.8 / 0.41421, ox = size * 0.08, oy = size * 0.86;
        auto toImg = [&](V3 v) {
            v = unit(v);
            return QPointF(ox + sc * v.x / (1 + v.z), oy - sc * v.y / (1 + v.z));
        };
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const double qx = (x - ox) / sc, qy = (oy - y) / sc, r2 = qx * qx + qy * qy;
                const V3 v{2 * qx / (1 + r2), 2 * qy / (1 + r2), (1 - r2) / (1 + r2)};
                if (v.y < 0 || v.y > v.x || v.x > v.z) continue;
                img.setPixelColor(x, y, cubicColor(foldCubic(v)));
            }
        p.setPen(QColor(230, 230, 230));
        p.drawText(toImg({0, 0, 1}) + QPointF(-6, 14), "001");
        p.drawText(toImg({1, 0, 1}) + QPointF(-14, 14), "101");
        p.drawText(toImg({1, 1, 1}) + QPointF(-10, -5), "111");
    } else {
        const int R = size / 2 - 6, c = size / 2;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const double qx = double(x - c) / R, qy = double(c - y) / R, r2 = qx * qx + qy * qy;
                if (r2 > 1) continue;
                const V3 v{2 * qx / (1 + r2), 2 * qy / (1 + r2), (1 - r2) / (1 + r2)};
                img.setPixelColor(x, y, genericColor(v));
            }
        p.setPen(QColor(230, 230, 230));
        p.drawText(QPointF(c - 4, c + 4), "c");
    }
    return img;
}

}  // namespace Acom
