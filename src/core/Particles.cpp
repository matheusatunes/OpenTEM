#include "Particles.h"
#include <QStringList>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>
#include <queue>
#include <omp.h>
#include <cstdio>
#include <cstdlib>

namespace Part {

QStringList modeNames() { return {"Bubbles / voids", "Precipitates", "Grains (ASTM E112)"}; }
QStringList thrNames() { return {"Otsu", "Yen", "Li", "Triangle", "Mean", "Manual (percentile)"}; }
QStringList boundaryNames() { return {"Gradient (Sobel)", "Direct threshold", "Tophat (thin lines)", "Ridge filter (Frangi)"}; }
QStringList lineNames() { return {"Circles (E112 grid)", "Horizontal + vertical", "Horizontal", "Vertical"}; }
QStringList shapeNames() { return {"Prolate spheroid (rod / needle)", "Sphere (from equivalent diameter)", "Oblate spheroid (plate / disc)"}; }

Detect Params::precipDefaults() {
    Detect d;
    d.polarity = Polarity::Dark;
    d.sigmaBg = 20;
    d.sigmaSmooth = 1.5;
    d.split = false;
    d.splitMinDist = 6;
    d.minCirc = 0;      // shape is a result, not a filter
    d.minSolidity = 0.4;
    return d;
}

// ---------------------------------------------------------------------------------------------
//  small helpers
// ---------------------------------------------------------------------------------------------
namespace {

struct Prof {  // PT_PROF=1: per-step timing on stderr
    const char* name;
    std::chrono::steady_clock::time_point t = std::chrono::steady_clock::now();
    static bool on() { static const bool b = std::getenv("PT_PROF") != nullptr; return b; }
    ~Prof() { if (on()) std::fprintf(stderr, "  %-16s %7.1f ms\n", name, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count()); }
};

constexpr double kPi = 3.14159265358979323846;

inline int reflect(int i, int n) {  // scipy.ndimage 'reflect': d c b a | a b c d | d c b a
    if (n == 1) return 0;
    const int period = 2 * n;
    i %= period;
    if (i < 0) i += period;
    return i < n ? i : period - 1 - i;
}

struct Box { int x0, y0, x1, y1; int w() const { return x1 - x0; } int h() const { return y1 - y0; } };

bool maskBox(const std::vector<uint8_t>& m, int w, int h, int pad, Box& b) {
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
#pragma omp parallel for reduction(min : x0, y0) reduction(max : x1, y1) schedule(static)
    for (int y = 0; y < h; ++y) {
        const uint8_t* r = &m[size_t(y) * w];
        int a = -1, c = -1;
        for (int x = 0; x < w; ++x) if (r[x]) { if (a < 0) a = x; c = x; }
        if (a >= 0) { x0 = std::min(x0, a); x1 = std::max(x1, c); y0 = std::min(y0, y); y1 = std::max(y1, y); }
    }
    if (x1 < 0) return false;
    b = {std::max(0, x0 - pad), std::max(0, y0 - pad), std::min(w, x1 + 1 + pad), std::min(h, y1 + 1 + pad)};
    return true;
}

template <class T>
std::vector<T> cropBuf(const std::vector<T>& v, int w, const Box& b) {
    std::vector<T> o(size_t(b.w()) * b.h());
    for (int y = 0; y < b.h(); ++y) std::copy_n(&v[size_t(y + b.y0) * w + b.x0], b.w(), &o[size_t(y) * b.w()]);
    return o;
}

// Exact squared Euclidean distance transform (Felzenszwalb–Huttenlocher).
// Returns, for each pixel, the squared distance to the nearest pixel where `isSite` is true
// (sites outside the image are not considered, like scipy's distance_transform_edt).
std::vector<float> sqDist(const std::vector<uint8_t>& sites, int w, int h) {
    const float INF = 1e20f;
    std::vector<float> f(size_t(w) * h);
#pragma omp parallel
    {
        std::vector<float> g(std::max(w, h)), d(std::max(w, h));
        std::vector<double> z(std::max(w, h) + 1);
        std::vector<int> v(std::max(w, h));
        auto pass = [&](int n) {  // 1-D lower envelope of parabolas on g → d (infinite g are not sites)
            int k = -1;
            for (int q = 0; q < n; ++q) {
                if (g[q] >= INF) continue;
                if (k < 0) { k = 0; v[0] = q; z[0] = -1e300; z[1] = 1e300; continue; }
                double s;
                while (true) {
                    const int p = v[k];
                    s = ((double(g[q]) + double(q) * q) - (double(g[p]) + double(p) * p)) / (2.0 * (q - p));
                    if (s <= z[k]) --k; else break;  // z[0] = −∞ ends the loop
                }
                ++k;
                v[k] = q;
                z[k] = s;
                z[k + 1] = 1e300;
            }
            if (k < 0) { std::fill_n(d.begin(), n, INF); return; }
            k = 0;
            for (int q = 0; q < n; ++q) {
                while (z[k + 1] < q) ++k;
                const float dq = float(q - v[k]);
                d[q] = dq * dq + g[v[k]];
            }
        };
#pragma omp for schedule(static)
        for (int x = 0; x < w; ++x) {  // columns
            for (int y = 0; y < h; ++y) g[y] = sites[size_t(y) * w + x] ? 0.f : INF;
            pass(h);
            for (int y = 0; y < h; ++y) f[size_t(y) * w + x] = d[y];
        }
#pragma omp for schedule(static)
        for (int y = 0; y < h; ++y) {  // rows
            float* r = &f[size_t(y) * w];
            std::copy_n(r, w, g.begin());
            pass(w);
            std::copy_n(d.begin(), w, r);
        }
    }
    return f;
}

// Binary dilation / erosion with skimage.morphology.disk(r) (x² + y² ≤ r²), via the exact EDT.
// Erosion treats outside the image as foreground (skimage's border_value for erosion).
// Small disks: OR / AND of shifted rows (faster than two distance transforms).
void diskSmall(std::vector<uint8_t>& b, int w, int h, int r, bool dilate) {
    std::vector<uint8_t> o(b.size(), dilate ? 0 : 1);
#pragma omp parallel for schedule(static)
    for (int y = 0; y < h; ++y) {
        uint8_t* d = &o[size_t(y) * w];
        for (int dy = -r; dy <= r; ++dy) {
            const int yy = y + dy;
            const int hw = int(std::floor(std::sqrt(double(r) * r - double(dy) * dy) + 1e-9));
            if (yy < 0 || yy >= h) continue;  // outside: background for dilation, foreground for erosion
            const uint8_t* s = &b[size_t(yy) * w];
            for (int dx = -hw; dx <= hw; ++dx) {
                const int x0 = std::max(0, -dx), x1 = std::min(w, w - dx);
                if (dilate) for (int x = x0; x < x1; ++x) d[x] |= s[x + dx];
                else {
                    for (int x = x0; x < x1; ++x) d[x] &= s[x + dx];
                }
            }
        }
    }
    b.swap(o);
}

void dilateDisk(std::vector<uint8_t>& b, int w, int h, int r) {
    if (r <= 0) return;
    if (r <= 3) { diskSmall(b, w, h, r, true); return; }
    auto d = sqDist(b, w, h);
    const float r2 = float(r) * r + 1e-3f;
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(b.size()); ++i) b[size_t(i)] = d[size_t(i)] <= r2;
}
void erodeDisk(std::vector<uint8_t>& b, int w, int h, int r) {
    if (r <= 0) return;
    if (r <= 3) { diskSmall(b, w, h, r, false); return; }
    std::vector<uint8_t> bg(b.size());
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(b.size()); ++i) bg[size_t(i)] = !b[size_t(i)];
    auto d = sqDist(bg, w, h);
    const float r2 = float(r) * r + 1e-3f;
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(b.size()); ++i) b[size_t(i)] = d[size_t(i)] > r2;
}

// Connected-component labelling (4- or 8-connectivity); returns the number of labels.
// Run-length union–find: rows are split into runs in parallel, runs of neighbouring rows are merged,
// labels are numbered in raster order of first appearance (like scipy / skimage).
int label(const std::vector<uint8_t>& b, int w, int h, std::vector<int32_t>& lab, bool eight) {
    struct Run { int x0, x1; int parent; };
    std::vector<std::vector<Run>> rows(static_cast<size_t>(h));
#pragma omp parallel for schedule(static)
    for (int y = 0; y < h; ++y) {
        const uint8_t* r = &b[size_t(y) * w];
        auto& R = rows[size_t(y)];
        for (int x = 0; x < w;) {
            if (!r[x]) { ++x; continue; }
            const int x0 = x;
            while (x < w && r[x]) ++x;
            R.push_back({x0, x - 1, 0});
        }
    }
    std::vector<int> rowStart(static_cast<size_t>(h) + 1, 0);
    for (int y = 0; y < h; ++y) rowStart[size_t(y) + 1] = rowStart[size_t(y)] + int(rows[size_t(y)].size());
    const int nr = rowStart[size_t(h)];
    std::vector<int> par(static_cast<size_t>(nr));
    std::iota(par.begin(), par.end(), 0);
    auto find = [&](int i) { while (par[size_t(i)] != i) { par[size_t(i)] = par[size_t(par[size_t(i)])]; i = par[size_t(i)]; } return i; };
    auto unite = [&](int a, int c) { a = find(a); c = find(c); if (a != c) { if (a < c) par[size_t(c)] = a; else par[size_t(a)] = c; } };
    const int slack = eight ? 1 : 0;
    for (int y = 1; y < h; ++y) {
        const auto& P = rows[size_t(y - 1)];
        const auto& R = rows[size_t(y)];
        size_t j = 0;
        for (size_t i = 0; i < R.size(); ++i) {
            while (j < P.size() && P[j].x1 + slack < R[i].x0) ++j;
            for (size_t k = j; k < P.size() && P[k].x0 <= R[i].x1 + slack; ++k)
                unite(rowStart[size_t(y)] + int(i), rowStart[size_t(y - 1)] + int(k));
        }
    }
    std::vector<int> id(static_cast<size_t>(nr), 0);
    int n = 0;
    for (int r = 0; r < nr; ++r) {  // roots are the smallest run index of their component = raster order
        const int root = find(r);
        if (root == r) id[size_t(r)] = ++n;
        else id[size_t(r)] = id[size_t(root)];
    }
    lab.assign(b.size(), 0);
#pragma omp parallel for schedule(static)
    for (int y = 0; y < h; ++y) {
        const auto& R = rows[size_t(y)];
        for (size_t i = 0; i < R.size(); ++i) std::fill(&lab[size_t(y) * w + R[i].x0], &lab[size_t(y) * w + R[i].x1] + 1, id[size_t(rowStart[size_t(y)] + int(i))]);
    }
    return n;
}

// skimage.morphology.remove_small_objects (default connectivity 1 = 4-connected): drop objects < minSize.
void removeSmall(std::vector<uint8_t>& b, int w, int h, int minSize) {
    if (minSize <= 1) return;
    std::vector<int32_t> lab;
    const int n = label(b, w, h, lab, false);
    std::vector<int> cnt(size_t(n) + 1, 0);
    for (int32_t v : lab) ++cnt[size_t(v)];
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(b.size()); ++i)
        if (lab[size_t(i)] && cnt[size_t(lab[size_t(i)])] < minSize) b[size_t(i)] = 0;
}

// scipy binary_fill_holes: background not 4-connected to the image border becomes foreground.
void fillHoles(std::vector<uint8_t>& b, int w, int h) {
    std::vector<uint8_t> bg(b.size());
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(b.size()); ++i) bg[size_t(i)] = !b[size_t(i)];
    std::vector<int32_t> lab;
    const int n = label(bg, w, h, lab, false);
    std::vector<uint8_t> outside(size_t(n) + 1, 0);
    for (int x = 0; x < w; ++x) { outside[size_t(lab[size_t(x)])] = 1; outside[size_t(lab[size_t(h - 1) * w + x])] = 1; }
    for (int y = 0; y < h; ++y) { outside[size_t(lab[size_t(y) * w])] = 1; outside[size_t(lab[size_t(y) * w + w - 1])] = 1; }
    outside[0] = 0;
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(b.size()); ++i)
        if (!b[size_t(i)] && !outside[size_t(lab[size_t(i)])]) b[size_t(i)] = 1;
}

// Marker-controlled watershed (priority flood, 4-connected, like skimage's default).
void watershed(const std::vector<float>& img, std::vector<int32_t>& markers, const std::vector<uint8_t>& mask, int w, int h) {
    struct E { float v; uint32_t age; int i; };
    auto cmp = [](const E& a, const E& b) { return a.v > b.v || (a.v == b.v && a.age > b.age); };
    std::priority_queue<E, std::vector<E>, decltype(cmp)> q(cmp);
    uint32_t age = 0;
    std::vector<uint8_t> queued(markers.size(), 0);
    // Only seed pixels with an unlabelled neighbour can grow: queueing interior seed pixels changes nothing
    // (they pop and find no free neighbour), so they are skipped. Same result as queueing all, far fewer heap ops.
    for (size_t i = 0; i < markers.size(); ++i) {
        if (!mask[i]) { markers[i] = 0; continue; }
        if (markers[i]) queued[i] = 1;
    }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * w + x;
            if (!markers[i]) continue;
            const bool front = (x > 0 && mask[i - 1] && !markers[i - 1]) || (x < w - 1 && mask[i + 1] && !markers[i + 1]) ||
                               (y > 0 && mask[i - w] && !markers[i - w]) || (y < h - 1 && mask[i + w] && !markers[i + w]);
            if (front) q.push({img[i], age++, int(i)});
        }
    while (!q.empty()) {
        const E e = q.top();
        q.pop();
        const int x = e.i % w, y = e.i / w;
        const int32_t L = markers[size_t(e.i)];
        const int nb[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
        for (const auto& n : nb) {
            if (n[0] < 0 || n[1] < 0 || n[0] >= w || n[1] >= h) continue;
            const size_t k = size_t(n[1]) * w + n[0];
            if (!mask[k] || queued[k]) continue;
            markers[k] = L;
            queued[k] = 1;
            q.push({img[k], age++, int(k)});
        }
    }
}

// Separable running max with a (2r+1)² square window, 'nearest' border (scipy maximum_filter).
std::vector<float> maxFilter(const std::vector<float>& a, int w, int h, int r) {
    std::vector<float> t(a.size()), o(a.size());
#pragma omp parallel for schedule(static)
    for (int y = 0; y < h; ++y) {
        const float* s = &a[size_t(y) * w];
        float* d = &t[size_t(y) * w];
        std::copy_n(s, w, d);
        for (int dx = 1; dx <= r; ++dx) {
            for (int x = 0; x + dx < w; ++x) d[x] = std::max(d[x], s[x + dx]);
            for (int x = dx; x < w; ++x) d[x] = std::max(d[x], s[x - dx]);
        }
    }
#pragma omp parallel for schedule(static)
    for (int y = 0; y < h; ++y) {
        float* d = &o[size_t(y) * w];
        std::fill_n(d, w, -1e30f);
        for (int k = std::max(0, y - r); k <= std::min(h - 1, y + r); ++k) {
            const float* s = &t[size_t(k) * w];
            for (int x = 0; x < w; ++x) d[x] = std::max(d[x], s[x]);
        }
    }
    return o;
}

// BubbleScope split_touching: watershed on the smoothed distance transform, seeded at its peaks
// (skimage peak_local_max: square window, Chebyshev min_distance). Done per blob and in parallel:
// a blob with a single seed needs no flooding at all, so only real clusters pay for the watershed.
// Unlike the Python version a blob never loses its label (a seedless blob keeps one), and seeds
// do not suppress each other across different blobs.
std::vector<int32_t> splitTouching(const std::vector<uint8_t>& bin, int w, int h, int minDist) {
    std::vector<int32_t> comp;
    const int nc = label(bin, w, h, comp, true);
    if (!nc) return comp;
    std::vector<uint8_t> bg(bin.size());
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(bin.size()); ++i) bg[size_t(i)] = !bin[size_t(i)];
    auto d2 = sqDist(bg, w, h);
    std::vector<float> dist(d2.size());
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(d2.size()); ++i) dist[size_t(i)] = std::sqrt(d2[size_t(i)]);
    std::vector<float> ds(dist.size());
    gaussian(dist.data(), ds.data(), w, h, 1.0);
    const int md = std::max(1, minDist);
    auto mx = maxFilter(ds, w, h, md);
    float vmin = 1e30f;
#pragma omp parallel for reduction(min : vmin) schedule(static)
    for (long i = 0; i < long(ds.size()); ++i) vmin = std::min(vmin, ds[size_t(i)]);
    struct C { int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1; std::vector<int> seeds; int first = 0; };
    std::vector<C> cs(size_t(nc) + 1);
    std::vector<std::vector<int>> cand(size_t(nc) + 1);
    {   // bounding boxes and seed candidates, rows in parallel (per-thread boxes, merged afterwards)
        const int nt = omp_get_max_threads();
        std::vector<std::vector<int>> tb(static_cast<size_t>(nt));
        std::vector<std::vector<int>> tc(static_cast<size_t>(nt));
#pragma omp parallel
        {
            const int t = omp_get_thread_num();
            auto& B = tb[size_t(t)];
            B.assign(size_t(nc + 1) * 4, 0);
            for (int c = 0; c <= nc; ++c) { B[size_t(c) * 4] = 1 << 30; B[size_t(c) * 4 + 1] = 1 << 30; B[size_t(c) * 4 + 2] = -1; B[size_t(c) * 4 + 3] = -1; }
#pragma omp for schedule(static)
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const size_t i = size_t(y) * w + x;
                    const int c = comp[i];
                    if (!c) continue;
                    int* b4 = &B[size_t(c) * 4];
                    b4[0] = std::min(b4[0], x); b4[2] = std::max(b4[2], x);
                    b4[1] = std::min(b4[1], y); b4[3] = std::max(b4[3], y);
                    if (ds[i] == mx[i] && ds[i] > vmin) tc[size_t(t)].push_back(int(i));
                }
        }
        for (int t = 0; t < nt; ++t) {
            if (tb[size_t(t)].empty()) continue;
            for (int c = 1; c <= nc; ++c) {
                const int* b4 = &tb[size_t(t)][size_t(c) * 4];
                C& k = cs[size_t(c)];
                k.x0 = std::min(k.x0, b4[0]); k.y0 = std::min(k.y0, b4[1]);
                k.x1 = std::max(k.x1, b4[2]); k.y1 = std::max(k.y1, b4[3]);
            }
            for (int i : tc[size_t(t)]) cand[size_t(comp[size_t(i)])].push_back(i);  // thread order = raster order
        }
    }
#pragma omp parallel for schedule(dynamic, 64)
    for (int c = 1; c <= nc; ++c) {
        auto& cd = cand[size_t(c)];
        std::stable_sort(cd.begin(), cd.end(), [&](int a, int b) { return ds[size_t(a)] > ds[size_t(b)]; });
        auto& kept = cs[size_t(c)].seeds;
        for (int i : cd) {
            const int x = i % w, y = i / w;
            bool ok = true;
            for (int j : kept) if (std::max(std::abs(j % w - x), std::abs(j / w - y)) <= md) { ok = false; break; }
            if (ok) kept.push_back(i);
        }
    }
    int next = 1;
    for (int c = 1; c <= nc; ++c) { cs[size_t(c)].first = next; next += std::max<int>(1, int(cs[size_t(c)].seeds.size())); }
    std::vector<int32_t> out(bin.size(), 0);
#pragma omp parallel for schedule(dynamic, 16)
    for (int c = 1; c <= nc; ++c) {
        const C& k = cs[size_t(c)];
        if (k.seeds.size() <= 1) {
            for (int y = k.y0; y <= k.y1; ++y)
                for (int x = k.x0; x <= k.x1; ++x)
                    if (comp[size_t(y) * w + x] == c) out[size_t(y) * w + x] = k.first;
            continue;
        }
        const int bw = k.x1 - k.x0 + 1, bh = k.y1 - k.y0 + 1;
        std::vector<float> neg(size_t(bw) * bh);
        std::vector<int32_t> mk(size_t(bw) * bh, 0);
        std::vector<uint8_t> msk(size_t(bw) * bh, 0);
        for (int y = 0; y < bh; ++y)
            for (int x = 0; x < bw; ++x) {
                const size_t g = size_t(y + k.y0) * w + x + k.x0, l = size_t(y) * bw + x;
                neg[l] = -ds[g];
                msk[l] = comp[g] == c;
            }
        for (size_t s2 = 0; s2 < k.seeds.size(); ++s2) {
            const int g = k.seeds[s2];
            mk[size_t(g / w - k.y0) * bw + (g % w - k.x0)] = k.first + int(s2);
        }
        watershed(neg, mk, msk, bw, bh);
        for (int y = 0; y < bh; ++y)
            for (int x = 0; x < bw; ++x) {
                const size_t l = size_t(y) * bw + x;
                if (msk[l]) out[size_t(y + k.y0) * w + x + k.x0] = mk[l] ? mk[l] : k.first;
            }
    }
    return out;
}

// Pixels of the region's own edge (mask & ~erosion(mask, 3×3, border 0)).
std::vector<uint8_t> maskEdge(const std::vector<uint8_t>& m, int w, int h) {
    std::vector<uint8_t> e(m.size(), 0);
#pragma omp parallel for schedule(static)
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * w + x;
            if (!m[i]) continue;
            bool edge = x == 0 || y == 0 || x == w - 1 || y == h - 1;
            for (int dy = -1; dy <= 1 && !edge; ++dy)
                for (int dx = -1; dx <= 1 && !edge; ++dx) edge = !m[size_t(y + dy) * w + x + dx];
            e[i] = edge;
        }
    return e;
}

void dropBorderObjects(std::vector<int32_t>& lab, const std::vector<uint8_t>& m, int w, int h) {
    auto e = maskEdge(m, w, h);
    int32_t mx = 0;
    for (int32_t v : lab) mx = std::max(mx, v);
    std::vector<uint8_t> bad(size_t(mx) + 1, 0);
    for (size_t i = 0; i < lab.size(); ++i) if (e[i] && lab[i]) bad[size_t(lab[i])] = 1;
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(lab.size()); ++i) if (bad[size_t(lab[size_t(i)])]) lab[size_t(i)] = 0;
}

// ---- threshold helpers (skimage, 256-bin histograms over the masked values)
struct Hist { std::vector<double> h, c; };

double otsu(const Hist& H) {
    const int n = 256;
    std::vector<double> w1(n), w2(n), m1(n), m2(n);
    double cw = 0, cm = 0;
    for (int i = 0; i < n; ++i) { cw += H.h[i]; cm += H.h[i] * H.c[i]; w1[i] = cw; m1[i] = cw > 0 ? cm / cw : 0; }
    cw = 0; cm = 0;
    for (int i = n - 1; i >= 0; --i) { cw += H.h[i]; cm += H.h[i] * H.c[i]; w2[i] = cw; m2[i] = cw > 0 ? cm / cw : 0; }
    double best = -1; int bi = 0;
    for (int i = 0; i < n - 1; ++i) {
        const double v = w1[i] * w2[i + 1] * (m1[i] - m2[i + 1]) * (m1[i] - m2[i + 1]);
        if (v > best) { best = v; bi = i; }
    }
    return H.c[size_t(bi)];
}

double yen(const Hist& H) {
    const int n = 256;
    double tot = std::accumulate(H.h.begin(), H.h.end(), 0.0);
    std::vector<double> p(n), P1(n), P1s(n), P2s(n);
    for (int i = 0; i < n; ++i) p[i] = H.h[i] / tot;
    double a = 0, b = 0;
    for (int i = 0; i < n; ++i) { a += p[i]; b += p[i] * p[i]; P1[i] = a; P1s[i] = b; }
    b = 0;
    for (int i = n - 1; i >= 0; --i) { b += p[i] * p[i]; P2s[i] = b; }
    double best = -1e300; int bi = 0;
    for (int i = 0; i < n - 1; ++i) {
        const double num = P1[i] * (1 - P1[i]);
        const double den = P1s[i] * P2s[i + 1];
        if (den <= 0 || num <= 0) continue;
        const double c = std::log(num * num / den);
        if (c > best) { best = c; bi = i; }
    }
    return H.c[size_t(bi)];
}

double triangle(const Hist& Hin) {
    const int nb = 256;
    std::vector<double> h = Hin.h;
    int peak = int(std::max_element(h.begin(), h.end()) - h.begin());
    double ph = h[size_t(peak)];
    int lo = -1, hi = -1;
    for (int i = 0; i < nb; ++i) if (h[i] > 0) { if (lo < 0) lo = i; hi = i; }
    if (lo == hi) return Hin.c[size_t(lo)];
    const bool flip = peak - lo < hi - peak;
    if (flip) { std::reverse(h.begin(), h.end()); lo = nb - hi - 1; peak = nb - peak - 1; }
    double width = peak - lo;
    if (width <= 0) return Hin.c[size_t(peak)];
    const double norm = std::sqrt(ph * ph + width * width);
    ph /= norm; width /= norm;
    double best = -1e300; int bi = 0;
    for (int x = 0; x < int(peak - lo); ++x) {
        const double l = ph * x - width * h[size_t(x + lo)];
        if (l > best) { best = l; bi = x; }
    }
    int lev = bi + lo;
    if (flip) lev = nb - lev - 1;
    return Hin.c[size_t(lev)];
}

// Li's minimum cross entropy (iterative, skimage threshold_li) on a fine 4096-bin histogram.
double liHist(const std::vector<double>& h, double lo, double bw) {
    const int nb = int(h.size());
    if (bw <= 0) return lo;
    auto cen = [&](int i) { return (i + 0.5) * bw; };  // shifted so the minimum is ~0
    double s = 0, n = 0;
    for (int i = 0; i < nb; ++i) { s += h[size_t(i)] * cen(i); n += h[size_t(i)]; }
    double tNext = s / n, tCurr = -1e30;
    const double tol = bw / 2;
    for (int it = 0; it < 1000 && std::abs(tNext - tCurr) > tol; ++it) {
        tCurr = tNext;
        double sf = 0, nf = 0, sb = 0, nbk = 0;
        for (int i = 0; i < nb; ++i) (cen(i) > tCurr ? (sf += h[size_t(i)] * cen(i), nf += h[size_t(i)]) : (sb += h[size_t(i)] * cen(i), nbk += h[size_t(i)]));
        if (nf <= 0 || nbk <= 0) break;
        const double mf = sf / nf, mb = sb / nbk;
        if (mb <= 0 || mf <= 0) break;
        tNext = (mb - mf) / (std::log(mb) - std::log(mf));
    }
    return tNext + lo;
}

double percentile(std::vector<float> v, double pct) {
    if (v.empty()) return 0;
    const double pos = std::clamp(pct, 0.0, 100.0) / 100.0 * double(v.size() - 1);
    const size_t k = size_t(pos);
    std::nth_element(v.begin(), v.begin() + long(k), v.end());
    const double a = v[k];
    if (k + 1 >= v.size()) return a;
    const double b = *std::min_element(v.begin() + long(k) + 1, v.end());
    return a + (b - a) * (pos - double(k));
}

// Grey-level erosion / dilation with a disk (row-chord decomposition + van Herk running min/max).
std::vector<float> greyDisk(const std::vector<float>& a, int w, int h, int r, bool dilate) {
    std::vector<float> out(a.size(), dilate ? -1e30f : 1e30f);
    // per-row 1-D filtered copies for every chord half-width that occurs
    std::vector<int> half(size_t(2 * r + 1));
    for (int dy = -r; dy <= r; ++dy) half[size_t(dy + r)] = int(std::floor(std::sqrt(double(r) * r - double(dy) * dy) + 1e-9));
    std::vector<int> uniq(half.begin(), half.end());
    std::sort(uniq.begin(), uniq.end());
    uniq.erase(std::unique(uniq.begin(), uniq.end()), uniq.end());
    for (int hw : uniq) {
        std::vector<float> f(a.size());
#pragma omp parallel for schedule(static)
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                float m = dilate ? -1e30f : 1e30f;
                for (int k = std::max(0, x - hw); k <= std::min(w - 1, x + hw); ++k) {
                    const float v = a[size_t(y) * w + k];
                    m = dilate ? std::max(m, v) : std::min(m, v);
                }
                f[size_t(y) * w + x] = m;
            }
#pragma omp parallel for schedule(static)
        for (int y = 0; y < h; ++y)
            for (int dy = -r; dy <= r; ++dy) {
                if (half[size_t(dy + r)] != hw) continue;
                const int yy = y + dy;
                if (yy < 0 || yy >= h) continue;
                float* o = &out[size_t(y) * w];
                const float* s = &f[size_t(yy) * w];
                for (int x = 0; x < w; ++x) o[x] = dilate ? std::max(o[x], s[x]) : std::min(o[x], s[x]);
            }
    }
    return out;
}

// Zhang–Suen thinning (one-pixel skeleton), in place.
void skeletonize(std::vector<uint8_t>& b, int w, int h) {
    std::vector<int> del;
    bool changed = true;
    auto P = [&](int x, int y) -> int { return (x < 0 || y < 0 || x >= w || y >= h) ? 0 : b[size_t(y) * w + x] != 0; };
    // candidate list: only boundary pixels need testing
    while (changed) {
        changed = false;
        for (int step = 0; step < 2; ++step) {
            del.clear();
#pragma omp parallel
            {
                std::vector<int> mine;
#pragma omp for schedule(static) nowait
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) {
                        if (!b[size_t(y) * w + x]) continue;
                        const int p2 = P(x, y - 1), p3 = P(x + 1, y - 1), p4 = P(x + 1, y), p5 = P(x + 1, y + 1);
                        const int p6 = P(x, y + 1), p7 = P(x - 1, y + 1), p8 = P(x - 1, y), p9 = P(x - 1, y - 1);
                        const int B = p2 + p3 + p4 + p5 + p6 + p7 + p8 + p9;
                        if (B < 2 || B > 6) continue;
                        const int A = (!p2 && p3) + (!p3 && p4) + (!p4 && p5) + (!p5 && p6) + (!p6 && p7) + (!p7 && p8) + (!p8 && p9) + (!p9 && p2);
                        if (A != 1) continue;
                        if (step == 0 ? (p2 * p4 * p6 || p4 * p6 * p8) : (p2 * p4 * p8 || p2 * p6 * p8)) continue;
                        mine.push_back(y * w + x);
                    }
#pragma omp critical
                del.insert(del.end(), mine.begin(), mine.end());
            }
            for (int i : del) b[size_t(i)] = 0;
            changed |= !del.empty();
        }
    }
}

// skimage measure.perimeter(neighborhood=4) on a padded binary patch.
double perimeterOf(const std::vector<uint8_t>& p, int pw, int ph) {
    static const double wts[50] = {0};
    double W[50] = {0};
    for (int k : {5, 7, 15, 17, 25, 27}) W[k] = 1;
    W[21] = W[33] = std::sqrt(2.0);
    W[13] = W[23] = (1 + std::sqrt(2.0)) / 2;
    (void)wts;
    std::vector<uint8_t> border(p.size(), 0);
    for (int y = 1; y < ph - 1; ++y)
        for (int x = 1; x < pw - 1; ++x) {
            const size_t i = size_t(y) * pw + x;
            if (!p[i]) continue;
            const bool er = p[i - 1] && p[i + 1] && p[i - pw] && p[i + pw];
            border[i] = !er;
        }
    double tot = 0;
    for (int y = 1; y < ph - 1; ++y)
        for (int x = 1; x < pw - 1; ++x) {
            const size_t i = size_t(y) * pw + x;
            if (!border[i]) continue;
            int v = 1 + 2 * (border[i - 1] + border[i + 1] + border[i - pw] + border[i + pw]) +
                    10 * (border[i - pw - 1] + border[i - pw + 1] + border[i + pw - 1] + border[i + pw + 1]);
            if (v < 50) tot += W[v];
        }
    return tot;
}

double cross(const QPointF& o, const QPointF& a, const QPointF& b) { return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x()); }

// Convex area as skimage's convex_hull_image: hull of the pixel corners, then count pixel centres inside it.
double convexPixelArea(std::vector<QPointF>& pts) {
    if (pts.size() < 3) return double(pts.size());
    std::sort(pts.begin(), pts.end(), [](const QPointF& a, const QPointF& b) { return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y()); });
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    std::vector<QPointF> H(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) { while (k >= 2 && cross(H[k - 2], H[k - 1], pts[i]) <= 0) --k; H[k++] = pts[i]; }
    for (size_t i = pts.size() - 1, t = k + 1; i > 0; --i) { while (k >= t && cross(H[k - 2], H[k - 1], pts[i - 1]) <= 0) --k; H[k++] = pts[i - 1]; }
    H.resize(k - 1);
    double ymin = 1e30, ymax = -1e30;
    for (auto& q : H) { ymin = std::min(ymin, q.y()); ymax = std::max(ymax, q.y()); }
    double count = 0;
    const double eps = 1e-9;
    for (int y = int(std::ceil(ymin - eps)); y <= int(std::floor(ymax + eps)); ++y) {
        double xl = 1e30, xr = -1e30;
        for (size_t i = 0; i < H.size(); ++i) {
            const QPointF& a = H[i];
            const QPointF& b = H[(i + 1) % H.size()];
            if ((y < std::min(a.y(), b.y()) - eps) || (y > std::max(a.y(), b.y()) + eps)) continue;
            if (std::abs(b.y() - a.y()) < eps) { xl = std::min({xl, a.x(), b.x()}); xr = std::max({xr, a.x(), b.x()}); continue; }
            const double x = a.x() + (y - a.y()) * (b.x() - a.x()) / (b.y() - a.y());
            xl = std::min(xl, x); xr = std::max(xr, x);
        }
        if (xr >= xl) count += std::floor(xr + eps) - std::ceil(xl - eps) + 1;
    }
    return count;
}

double zscoreInPlace(std::vector<float>& r, const std::vector<uint8_t>& m) {
    double s = 0, s2 = 0, n = 0;
#pragma omp parallel for reduction(+ : s, s2, n) schedule(static)
    for (long i = 0; i < long(r.size()); ++i)
        if (m[size_t(i)]) { s += r[size_t(i)]; s2 += double(r[size_t(i)]) * r[size_t(i)]; n += 1; }
    if (n < 1) return 1;
    const double mu = s / n;
    double sd = std::sqrt(std::max(0.0, s2 / n - mu * mu));
    if (!(sd > 0)) sd = 1;
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(r.size()); ++i) r[size_t(i)] = float((r[size_t(i)] - mu) / sd);
    return sd;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
//  public building blocks
// ---------------------------------------------------------------------------------------------
void gaussian(const float* in, float* out, int w, int h, double sigma) {
    if (sigma <= 0) { std::copy_n(in, size_t(w) * h, out); return; }
    const int r = int(4.0 * sigma + 0.5);
    std::vector<float> k(size_t(2 * r + 1));
    double sum = 0;
    for (int i = -r; i <= r; ++i) sum += k[size_t(i + r)] = float(std::exp(-0.5 * i * i / (sigma * sigma)));
    for (auto& v : k) v = float(v / sum);
    std::vector<float> tmp(size_t(w) * h);
#pragma omp parallel
    {
        std::vector<float> line(size_t(std::max(w, h) + 2 * r));
#pragma omp for schedule(static)
        for (int y = 0; y < h; ++y) {
            const float* s = in + size_t(y) * w;
            for (int i = -r; i < w + r; ++i) line[size_t(i + r)] = s[reflect(i, w)];
            float* d = &tmp[size_t(y) * w];
            std::fill_n(d, w, 0.f);
            for (int j = 0; j <= 2 * r; ++j) {  // vectorises over x (a per-pixel sum over j would not, without fast-math)
                const float kv = k[size_t(j)];
                const float* l = &line[size_t(j)];
                for (int x = 0; x < w; ++x) d[x] += kv * l[x];
            }
        }
        // columns, processed in strips of 8 for cache friendliness
#pragma omp for schedule(static)
        for (int x0 = 0; x0 < w; x0 += 16) {
            const int nx = std::min(16, w - x0);
            std::vector<float> col(size_t(h + 2 * r) * 16);
            for (int i = -r; i < h + r; ++i) {
                const float* s = &tmp[size_t(reflect(i, h)) * w + x0];
                std::copy_n(s, nx, &col[size_t(i + r) * 16]);
            }
            for (int y = 0; y < h; ++y) {
                float acc[16] = {0};
                for (int j = 0; j <= 2 * r; ++j) {
                    const float kv = k[size_t(j)];
                    const float* c = &col[size_t(y + j) * 16];
                    for (int q = 0; q < 16; ++q) acc[q] += kv * c[q];
                }
                std::copy_n(acc, nx, out + size_t(y) * w + x0);
            }
        }
    }
}

double threshold(const std::vector<float>& sig, const std::vector<uint8_t>& mask, Thr method, double pct) {
    double lo = 1e300, hi = -1e300, sum = 0, cnt = 0;
#pragma omp parallel for reduction(min : lo) reduction(max : hi) reduction(+ : sum, cnt) schedule(static)
    for (long i = 0; i < long(sig.size()); ++i)
        if (mask[size_t(i)]) { const double x = sig[size_t(i)]; lo = std::min(lo, x); hi = std::max(hi, x); sum += x; cnt += 1; }
    if (cnt < 16) return 1e30;
    if (!(hi > lo)) return hi;
    if (method == Thr::Mean) return sum / cnt;
    if (method == Thr::Percentile) {
        std::vector<float> v;
        v.reserve(size_t(cnt));
        for (size_t i = 0; i < sig.size(); ++i) if (mask[i]) v.push_back(sig[i]);
        return percentile(std::move(v), pct);
    }
    // 256 bins (skimage) for Otsu / Yen / Triangle; Li uses a fine 4096-bin histogram
    const int nb = method == Thr::Li ? 4096 : 256;
    const double bw = (hi - lo) / nb;
    std::vector<double> hist(size_t(nb), 0.0);
#pragma omp parallel
    {
        std::vector<double> hl(size_t(nb), 0.0);
#pragma omp for schedule(static) nowait
        for (long i = 0; i < long(sig.size()); ++i)
            if (mask[size_t(i)]) hl[size_t(std::clamp(int((sig[size_t(i)] - lo) / bw), 0, nb - 1))] += 1;
#pragma omp critical
        for (int k = 0; k < nb; ++k) hist[size_t(k)] += hl[size_t(k)];
    }
    if (method == Thr::Li) return liHist(hist, lo, bw);
    Hist H{hist, std::vector<double>(256)};
    for (int i = 0; i < 256; ++i) H.c[size_t(i)] = lo + bw * (i + 0.5);
    switch (method) {
        case Thr::Yen: return yen(H);
        case Thr::Triangle: return triangle(H);
        case Thr::Otsu: default: return otsu(H);
    }
}

std::vector<uint8_t> regionMask(int w, int h, const QRect& rect, const QPolygonF& poly) {
    std::vector<uint8_t> m(size_t(w) * h, 0);
    if (poly.size() >= 3) {
        // even–odd scanline fill at pixel centres (like skimage.draw.polygon)
        const int n = int(poly.size());
#pragma omp parallel for schedule(static)
        for (int y = 0; y < h; ++y) {
            std::vector<double> xs;
            for (int i = 0; i < n; ++i) {
                const QPointF a = poly[i], b = poly[(i + 1) % n];
                if ((a.y() <= y && b.y() > y) || (b.y() <= y && a.y() > y))
                    xs.push_back(a.x() + (y - a.y()) * (b.x() - a.x()) / (b.y() - a.y()));
            }
            std::sort(xs.begin(), xs.end());
            for (size_t k = 0; k + 1 < xs.size(); k += 2) {
                const int x0 = std::max(0, int(std::ceil(xs[k])));
                const int x1 = std::min(w - 1, int(std::floor(xs[k + 1])));
                for (int x = x0; x <= x1; ++x) m[size_t(y) * w + x] = 1;
            }
        }
        bool any = false;
        for (auto v : m) if (v) { any = true; break; }
        if (any) return m;
    }
    QRect r = rect.isValid() ? rect.intersected(QRect(0, 0, w, h)) : QRect();
    if (r.isEmpty()) r = QRect(0, 0, w, h);
    for (int y = r.top(); y <= r.bottom(); ++y) std::fill_n(&m[size_t(y) * w + r.left()], r.width(), uint8_t(1));
    return m;
}

// ---------------------------------------------------------------------------------------------
//  segmentation
// ---------------------------------------------------------------------------------------------
namespace {

std::vector<int32_t> shapeFilter(const std::vector<int32_t>& lab, int w, int h, const Detect& d, double nmPerPx) {
    int32_t n = 0;
    for (int32_t v : lab) n = std::max(n, v);
    if (!n) return lab;
    std::vector<uint8_t> all(lab.size(), 1);
    auto objs = measure(lab, w, h, nmPerPx, all, false);
    const double dminPx = d.minDnm / nmPerPx;
    const double dmaxPx = d.maxDnm > 0 ? d.maxDnm / nmPerPx : 1e300;
    const double amin = std::max(kPi * dminPx * dminPx / 4, double(d.minAreaPx));
    const double amax = d.maxDnm > 0 ? kPi * dmaxPx * dmaxPx / 4 : 1e300;
    std::vector<int32_t> lut(size_t(n) + 1, 0);
    int32_t k = 0;
    for (const auto& o : objs) {
        if (o.areaPx < amin || o.areaPx > amax) continue;
        if (o.circ < d.minCirc) continue;
        if (o.solidity < d.minSolidity) continue;
        if (d.maxAspect > 0 && o.aspect > d.maxAspect) continue;
        lut[size_t(o.id)] = ++k;  // consecutive ids; touching split objects stay separate
    }
    std::vector<int32_t> out(lab.size());
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(lab.size()); ++i) out[size_t(i)] = lut[size_t(lab[size_t(i)])];
    return out;
}

void segmentBlobs(const std::vector<float>& sub, int w, int h, const std::vector<uint8_t>& m, const Detect& d,
                  double nmPerPx, Seg& s) {
    std::vector<float> sig(sub.size());
    { Prof pr{"background"};
    if (d.sigmaBg > 0) {
        gaussian(sub.data(), sig.data(), w, h, d.sigmaBg);
#pragma omp parallel for schedule(static)
        for (long i = 0; i < long(sig.size()); ++i) sig[size_t(i)] = sub[size_t(i)] - sig[size_t(i)];
    } else {
        double a = 0, n = 0;
        for (size_t i = 0; i < sub.size(); ++i) if (m[i]) { a += sub[i]; n += 1; }
        const float mu = float(n > 0 ? a / n : 0);
        for (size_t i = 0; i < sub.size(); ++i) sig[i] = sub[i] - mu;
    }
    }
    if (d.sigmaSmooth > 0) {
        Prof pr{"smooth"};
        std::vector<float> t(sig.size());
        gaussian(sig.data(), t.data(), w, h, d.sigmaSmooth);
        sig.swap(t);
    }
    if (d.polarity == Polarity::Dark) for (auto& v : sig) v = -v;
    else if (d.polarity == Polarity::Either) for (auto& v : sig) v = std::abs(v);
    {   // unit variance within the region (no mean removal: the threshold works on the signal itself)
        double a = 0, a2 = 0, n = 0;
#pragma omp parallel for reduction(+ : a, a2, n) schedule(static)
        for (long i = 0; i < long(sig.size()); ++i)
            if (m[size_t(i)]) { a += sig[size_t(i)]; a2 += double(sig[size_t(i)]) * sig[size_t(i)]; n += 1; }
        double sd = n > 1 ? std::sqrt(std::max(0.0, a2 / n - (a / n) * (a / n))) : 1;
        if (!(sd > 0)) sd = 1;
        const float k = float(1.0 / sd);
#pragma omp parallel for schedule(static)
        for (long i = 0; i < long(sig.size()); ++i) sig[size_t(i)] *= k;
    }
    double thr;
    { Prof pr{"threshold"}; thr = threshold(sig, m, d.thr, d.thrPct) + d.thrOffset; }
    std::vector<uint8_t> b(sig.size());
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(b.size()); ++i) b[size_t(i)] = m[size_t(i)] && sig[size_t(i)] > thr;
    { Prof pr{"morphology"};
    if (Prof::on()) { long c = 0; for (auto v : b) c += v != 0; std::fprintf(stderr, "  [thr] %ld\n", c); }
    if (d.fillHoles) fillHoles(b, w, h);
    if (Prof::on()) { long c = 0; for (auto v : b) c += v != 0; std::fprintf(stderr, "  [fill] %ld\n", c); }

    if (d.closeR > 0) { dilateDisk(b, w, h, d.closeR); erodeDisk(b, w, h, d.closeR); }
    if (Prof::on()) { long c = 0; for (auto v : b) c += v != 0; std::fprintf(stderr, "  [close] %ld\n", c); }
    if (d.openR > 0) { erodeDisk(b, w, h, d.openR); dilateDisk(b, w, h, d.openR); }
    for (size_t i = 0; i < b.size(); ++i) b[i] = b[i] && m[i];
    removeSmall(b, w, h, std::max(1, d.minAreaPx));
    }
    if (Prof::on()) { long c = 0; for (auto v : b) c += v != 0; std::fprintf(stderr, "  [small] %ld\n", c); }

    std::vector<int32_t> lab;
    { Prof pr{"split/label"};
    if (d.split) lab = splitTouching(b, w, h, d.splitMinDist);
    else label(b, w, h, lab, true);
    if (d.excludeBorder) dropBorderObjects(lab, m, w, h); }
    if (Prof::on()) { int32_t m = 0; std::vector<uint8_t> seen; for (auto v : lab) m = std::max(m, v); seen.assign(size_t(m) + 1, 0); long n = 0; for (auto v : lab) if (v && !seen[size_t(v)]) { seen[size_t(v)] = 1; ++n; } std::fprintf(stderr, "  [border n] %ld\n", n); }
    { Prof pr{"shape filter"}; s.labels = shapeFilter(lab, w, h, d, nmPerPx); }
    s.signal = std::move(sig);
    s.binary = std::move(b);
    s.threshold = thr;
}

std::vector<float> enhanceBoundaries(const std::vector<float>& sub, int w, int h, const std::vector<uint8_t>& m, const Params& p) {
    std::vector<float> im(sub.size());
    gaussian(sub.data(), im.data(), w, h, p.gSmooth);
    const int sc = std::max(1, p.gScale);
    std::vector<float> r(im.size());
    switch (p.gMethod) {
        case Boundary::Sobel: {
#pragma omp parallel for schedule(static)
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    auto I = [&](int xx, int yy) { return im[size_t(reflect(yy, h)) * w + reflect(xx, w)]; };
                    const float gx = (I(x + 1, y - 1) + 2 * I(x + 1, y) + I(x + 1, y + 1)) - (I(x - 1, y - 1) + 2 * I(x - 1, y) + I(x - 1, y + 1));
                    const float gy = (I(x - 1, y + 1) + 2 * I(x, y + 1) + I(x + 1, y + 1)) - (I(x - 1, y - 1) + 2 * I(x, y - 1) + I(x + 1, y - 1));
                    r[size_t(y) * w + x] = std::sqrt((gx * gx + gy * gy) * 0.5f) * 0.25f;
                }
            break;
        }
        case Boundary::Tophat: {
            if (p.gDark) {  // black tophat = closing − image
                auto c = greyDisk(greyDisk(im, w, h, sc, true), w, h, sc, false);
                for (size_t i = 0; i < r.size(); ++i) r[i] = c[i] - im[i];
            } else {        // white tophat = image − opening
                auto o = greyDisk(greyDisk(im, w, h, sc, false), w, h, sc, true);
                for (size_t i = 0; i < r.size(); ++i) r[i] = im[i] - o[i];
            }
            break;
        }
        case Boundary::Frangi: {
            float lo = 1e30f, hi = -1e30f;
            for (float v : im) { lo = std::min(lo, v); hi = std::max(hi, v); }
            const float k = hi > lo ? 1.f / (hi - lo) : 0.f;
            std::vector<float> nrm(im.size());
            for (size_t i = 0; i < im.size(); ++i) nrm[i] = (im[i] - lo) * k * (p.gDark ? 1.f : -1.f);
            std::fill(r.begin(), r.end(), 0.f);
            double gamma = -1;
            for (int sg = 1; sg <= sc + 1; ++sg) {
                std::vector<float> g(nrm.size());
                gaussian(nrm.data(), g.data(), w, h, sg);
                std::vector<float> l1(g.size()), l2(g.size()), S(g.size());
                double smax = 0;
#pragma omp parallel for reduction(max : smax) schedule(static)
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) {
                        auto G = [&](int xx, int yy) { return double(g[size_t(reflect(yy, h)) * w + reflect(xx, w)]); };
                        const double s2 = double(sg) * sg;
                        const double hxx = s2 * (G(x + 1, y) - 2 * G(x, y) + G(x - 1, y));
                        const double hyy = s2 * (G(x, y + 1) - 2 * G(x, y) + G(x, y - 1));
                        const double hxy = s2 * 0.25 * (G(x + 1, y + 1) - G(x - 1, y + 1) - G(x + 1, y - 1) + G(x - 1, y - 1));
                        const double tr = 0.5 * (hxx + hyy), dd = std::sqrt(0.25 * (hxx - hyy) * (hxx - hyy) + hxy * hxy);
                        double a = tr + dd, b = tr - dd;
                        if (std::abs(a) < std::abs(b)) std::swap(a, b);  // |b| ≤ |a|
                        const size_t i = size_t(y) * w + x;
                        l1[i] = float(b);
                        l2[i] = float(a);
                        S[i] = float(std::sqrt(a * a + b * b));
                        smax = std::max(smax, double(S[i]));
                    }
                if (gamma < 0) gamma = smax > 0 ? smax / 2 : 1;
#pragma omp parallel for schedule(static)
                for (long i = 0; i < long(r.size()); ++i) {
                    const double L2 = std::max(double(l2[size_t(i)]), 1e-10);
                    const double rb = std::abs(l1[size_t(i)]) / L2;
                    double v = std::exp(-rb * rb / (2 * 0.25)) * (1 - std::exp(-double(S[size_t(i)]) * S[size_t(i)] / (2 * gamma * gamma)));
                    if (l2[size_t(i)] <= 0) v = 0;
                    r[size_t(i)] = std::max(r[size_t(i)], float(v));
                }
            }
            break;
        }
        case Boundary::Direct:
        default: {
            for (size_t i = 0; i < r.size(); ++i) r[i] = p.gDark ? -im[i] : im[i];
            std::vector<float> bg(r.size());
            gaussian(r.data(), bg.data(), w, h, std::max(2.0, 2.0 * sc));
            for (size_t i = 0; i < r.size(); ++i) r[i] -= bg[i];
            break;
        }
    }
    zscoreInPlace(r, m);
    return r;
}

void segmentGrains(const std::vector<float>& sub, int w, int h, const std::vector<uint8_t>& m, const Params& p, Seg& s) {
    std::vector<float> ridge;
    { Prof pr{"enhance"}; ridge = enhanceBoundaries(sub, w, h, m, p); }
    const double thr = threshold(ridge, m, p.gThr, p.gThrPct) + p.gThrOffset;
    std::vector<uint8_t> bnd(ridge.size());
#pragma omp parallel for schedule(static)
    for (long i = 0; i < long(bnd.size()); ++i) bnd[size_t(i)] = m[size_t(i)] && ridge[size_t(i)] > thr;
    if (p.gClose > 0) { dilateDisk(bnd, w, h, p.gClose); erodeDisk(bnd, w, h, p.gClose); }
    if (p.gSkeleton) { Prof pr{"skeleton"}; skeletonize(bnd, w, h); }
    for (size_t i = 0; i < bnd.size(); ++i) bnd[i] = bnd[i] && m[i];
    std::vector<uint8_t> inter(bnd.size());
    for (size_t i = 0; i < bnd.size(); ++i) inter[i] = m[i] && !bnd[i];
    removeSmall(inter, w, h, std::max(4, p.gMinAreaPx));
    // 4-connectivity is essential: a one-pixel boundary does not separate 8-connected regions.
    std::vector<int32_t> markers;
    const int n = label(inter, w, h, markers, false);
    if (n) { Prof pr{"watershed"}; watershed(ridge, markers, m, w, h); }
    s.labels = std::move(markers);
    s.signal = std::move(ridge);
    s.binary = std::move(bnd);
    s.threshold = thr;
}

}  // namespace

Seg segment(const std::vector<float>& img, int w, int h, const std::vector<uint8_t>& mask, const Params& p, double nmPerPx) {
    const auto t0 = std::chrono::steady_clock::now();
    Seg out;
    out.w = w;
    out.h = h;
    Box b;
    const int pad = p.mode == Mode::Grains ? 8 : int(std::max(8.0, 3 * p.det().sigmaBg));
    if (!maskBox(mask, w, h, pad, b)) {
        out.labels.assign(size_t(w) * h, 0);
        out.signal.assign(size_t(w) * h, 0.f);
        out.binary.assign(size_t(w) * h, 0);
        return out;
    }
    const bool full = b.x0 == 0 && b.y0 == 0 && b.x1 == w && b.y1 == h;
    Seg s;
    if (full) {  // whole frame: work in place, no copies
        if (p.mode == Mode::Grains) segmentGrains(img, w, h, mask, p, s);
        else segmentBlobs(img, w, h, mask, p.det(), nmPerPx, s);
        out.labels = std::move(s.labels);
        out.signal = std::move(s.signal);
        out.binary = std::move(s.binary);
    } else {
        auto sub = cropBuf(img, w, b);
        auto msub = cropBuf(mask, w, b);
        if (p.mode == Mode::Grains) segmentGrains(sub, b.w(), b.h(), msub, p, s);
        else segmentBlobs(sub, b.w(), b.h(), msub, p.det(), nmPerPx, s);
        out.labels.assign(size_t(w) * h, 0);
        out.signal.assign(size_t(w) * h, 0.f);
        out.binary.assign(size_t(w) * h, 0);
        for (int y = 0; y < b.h(); ++y) {
            const size_t so = size_t(y) * b.w(), dof = size_t(y + b.y0) * w + b.x0;
            std::copy_n(&s.labels[so], b.w(), &out.labels[dof]);
            std::copy_n(&s.signal[so], b.w(), &out.signal[dof]);
            std::copy_n(&s.binary[so], b.w(), &out.binary[dof]);
        }
    }
    out.threshold = s.threshold;
    out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return out;
}

// ---------------------------------------------------------------------------------------------
//  measurement
// ---------------------------------------------------------------------------------------------
std::vector<Obj> measure(const std::vector<int32_t>& lab, int w, int h, double nmPerPx, const std::vector<uint8_t>& mask, bool grains) {
    int32_t n = 0;
    for (int32_t v : lab) n = std::max(n, v);
    if (!n) return {};
    struct Acc { double n = 0, sx = 0, sy = 0; int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1; };
    std::vector<Acc> A(size_t(n) + 1);
    {
        const int nt = omp_get_max_threads();
        std::vector<std::vector<Acc>> T(static_cast<size_t>(nt));
#pragma omp parallel
        {
            auto& M = T[size_t(omp_get_thread_num())];
            M.assign(size_t(n) + 1, Acc{});
#pragma omp for schedule(static)
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const int32_t L = lab[size_t(y) * w + x];
                    if (!L) continue;
                    Acc& a = M[size_t(L)];
                    a.n += 1; a.sx += x; a.sy += y;
                    a.x0 = std::min(a.x0, x); a.x1 = std::max(a.x1, x);
                    a.y0 = std::min(a.y0, y); a.y1 = std::max(a.y1, y);
                }
        }
        for (const auto& M : T) {
            if (M.empty()) continue;
#pragma omp parallel for schedule(static)
            for (long L = 1; L <= long(n); ++L) {
                const Acc& m = M[size_t(L)];
                if (m.n == 0) continue;
                Acc& a = A[size_t(L)];
                a.n += m.n; a.sx += m.sx; a.sy += m.sy;
                a.x0 = std::min(a.x0, m.x0); a.x1 = std::max(a.x1, m.x1);
                a.y0 = std::min(a.y0, m.y0); a.y1 = std::max(a.y1, m.y1);
            }
        }
    }
    std::vector<uint8_t> onEdge(size_t(n) + 1, 0);
    if (grains) {
        auto e = maskEdge(mask, w, h);
        for (size_t i = 0; i < lab.size(); ++i) if (e[i] && lab[i]) onEdge[size_t(lab[i])] = 1;
    }
    std::vector<int> ids;
    for (int32_t L = 1; L <= n; ++L) if (A[size_t(L)].n > 0) ids.push_back(L);
    std::vector<Obj> out(ids.size());
    const double s = nmPerPx;
#pragma omp parallel for schedule(dynamic, 16)
    for (long k = 0; k < long(ids.size()); ++k) {
        const int L = ids[size_t(k)];
        const Acc& a = A[size_t(L)];
        Obj o;
        o.id = L;
        o.areaPx = a.n;
        o.x = a.sx / a.n;
        o.y = a.sy / a.n;
        o.x0 = a.x0; o.y0 = a.y0; o.x1 = a.x1; o.y1 = a.y1;
        const int pw = a.x1 - a.x0 + 3, ph = a.y1 - a.y0 + 3;
        std::vector<uint8_t> patch(size_t(pw) * ph, 0);
        double srr = 0, scc = 0, src = 0;
        std::vector<QPointF> corners;
        for (int y = a.y0; y <= a.y1; ++y)
            for (int x = a.x0; x <= a.x1; ++x)
                if (lab[size_t(y) * w + x] == L) {
                    patch[size_t(y - a.y0 + 1) * pw + (x - a.x0 + 1)] = 1;
                    const double dx = x - o.x, dy = y - o.y;
                    scc += dx * dx; srr += dy * dy; src += dx * dy;
                }
        if (!grains)
            for (int y = 1; y < ph - 1; ++y)
                for (int x = 1; x < pw - 1; ++x) {
                    const size_t i = size_t(y) * pw + x;
                    if (!patch[i]) continue;
                    if (patch[i - 1] && patch[i + 1] && patch[i - pw] && patch[i + pw]) continue;
                    const double cx = x - 1 + a.x0, cy = y - 1 + a.y0;
                    corners.insert(corners.end(), {{cx - 0.5, cy - 0.5}, {cx + 0.5, cy - 0.5}, {cx - 0.5, cy + 0.5}, {cx + 0.5, cy + 0.5}});
                }
        // inertia tensor (skimage): [[Scc, -Src], [-Src, Srr]] / n
        const double ia = scc / a.n, ib = -src / a.n, ic = srr / a.n;
        const double tr = 0.5 * (ia + ic), dd = std::sqrt(0.25 * (ia - ic) * (ia - ic) + ib * ib);
        const double l1 = std::max(0.0, tr + dd), l2 = std::max(0.0, tr - dd);
        const double maj = 4 * std::sqrt(l1), mnr = 4 * std::sqrt(l2);
        o.orient = (ia - ic == 0) ? (ib < 0 ? -kPi / 4 : kPi / 4) : 0.5 * std::atan2(-2 * ib, ic - ia);
        const double per = perimeterOf(patch, pw, ph);
        o.circ = per > 0 ? 4 * kPi * a.n / (per * per) : 0;
        o.aspect = mnr > 0 ? maj / mnr : std::numeric_limits<double>::quiet_NaN();
        o.solidity = grains ? 1.0 : a.n / std::max(1.0, convexPixelArea(corners));
        o.areaNm2 = a.n * s * s;
        o.dEq = 2 * std::sqrt(a.n / kPi) * s;
        o.dMaj = maj * s;
        o.dMin = mnr * s;
        o.dMeanAxis = 0.5 * (maj + mnr) * s;
        o.interior = !onEdge[size_t(L)];
        out[size_t(k)] = o;
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
//  statistics
// ---------------------------------------------------------------------------------------------
SizeStat sizeStat(std::vector<double> v) {
    v.erase(std::remove_if(v.begin(), v.end(), [](double x) { return !(x > 0) || !std::isfinite(x); }), v.end());
    SizeStat s;
    s.n = int(v.size());
    if (v.empty()) return s;
    std::sort(v.begin(), v.end());
    double a = 0;
    for (double x : v) a += x;
    s.mean = a / v.size();
    s.median = v.size() % 2 ? v[v.size() / 2] : 0.5 * (v[v.size() / 2 - 1] + v[v.size() / 2]);
    double q = 0;
    for (double x : v) q += (x - s.mean) * (x - s.mean);
    s.sd = v.size() > 1 ? std::sqrt(q / (v.size() - 1)) : 0;
    s.min = v.front();
    s.max = v.back();
    return s;
}

Summary summarise(const std::vector<double>& din, double roiAreaNm2, double thicknessNm) {
    Summary s;
    auto st = sizeStat(din);
    s.n = st.n;
    s.roiAreaNm2 = roiAreaNm2;
    if (!s.n) return s;
    s.mean = st.mean; s.median = st.median; s.sd = st.sd; s.dmin = st.min; s.dmax = st.max;
    double d2 = 0, d3 = 0, ln = 0, ln2 = 0;
    int m = 0;
    for (double d : din) {
        if (!(d > 0) || !std::isfinite(d)) continue;
        d2 += d * d; d3 += d * d * d; ln += std::log(d); ++m;
    }
    s.sauter = d3 / d2;
    s.lnMu = ln / m;
    for (double d : din) if (d > 0 && std::isfinite(d)) ln2 += (std::log(d) - s.lnMu) * (std::log(d) - s.lnMu);
    s.lnSigma = std::sqrt(ln2 / m);
    s.lognormal = m >= 8 && s.lnSigma > 0;
    if (roiAreaNm2 > 0) s.arealPerUm2 = s.n / roiAreaNm2 * 1e6;
    if (thicknessNm > 0 && roiAreaNm2 > 0) {
        const double vol = roiAreaNm2 * thicknessNm;
        s.numberPerM3 = s.n / vol * 1e27;
        s.swellingPct = kPi / 6 * d3 / vol * 100;
    }
    return s;
}

PrecipReport precipReport(std::vector<Obj>& objs, double roiAreaNm2, const Params& p) {
    PrecipReport r;
    std::vector<double> L, W, E, AR, Eeq, Lel, Wel;
    double c = 0, sn = 0;
    for (auto& o : objs) {
        o.elongated = std::isfinite(o.aspect) && o.aspect >= p.aspectCut;
        L.push_back(o.dMaj); W.push_back(o.dMin); E.push_back(o.dEq); AR.push_back(o.aspect);
        if (o.elongated) {
            Lel.push_back(o.dMaj); Wel.push_back(o.dMin);
            c += std::cos(2 * o.orient); sn += std::sin(2 * o.orient);
            ++r.nOriented;
        } else Eeq.push_back(o.dEq);
    }
    r.n = int(objs.size());
    r.nEl = int(Lel.size());
    r.nEq = r.n - r.nEl;
    r.length = sizeStat(L); r.width = sizeStat(W); r.ecd = sizeStat(E); r.aspect = sizeStat(AR);
    r.ecdEq = sizeStat(Eeq); r.lengthEl = sizeStat(Lel); r.widthEl = sizeStat(Wel);
    if (r.nOriented >= 2) {
        c /= r.nOriented; sn /= r.nOriented;
        r.alignR = std::hypot(c, sn);
        const double mean = 0.5 * std::atan2(sn, c);
        r.meanAngleDeg = std::fmod(mean * 180 / kPi + 90.0 + 360.0, 180.0) - 90.0;
        r.alignNote = r.alignR > 0.7 ? "strongly aligned" : r.alignR > 0.35 ? "weakly aligned" : "no preferred direction";
    }
    if (r.n && roiAreaNm2 > 0) {
        r.arealPerUm2 = r.n / roiAreaNm2 * 1e6;
        if (p.thicknessNm > 0) {
            r.haveThickness = true;
            const double dmean = r.ecd.mean;
            r.tEff = p.thicknessNm + (p.thickCorr ? dmean : 0);
            r.numberPerM3 = r.n / (roiAreaNm2 * r.tEff) * 1e27;
            double v = 0;
            for (const auto& o : objs) {
                const double a = 0.5 * o.dMaj, b = 0.5 * o.dMin;
                if (p.shape == Shape3D::Sphere) v += kPi / 6 * o.dEq * o.dEq * o.dEq;
                else if (p.shape == Shape3D::Oblate) v += 4.0 / 3 * kPi * a * a * b;
                else v += 4.0 / 3 * kPi * a * b * b;
            }
            r.volFracPct = 100 * v / (roiAreaNm2 * p.thicknessNm);
        }
    }
    return r;
}

// ---------------------------------------------------------------------------------------------
//  ASTM E112
// ---------------------------------------------------------------------------------------------
namespace {
// Regularised incomplete beta (Numerical Recipes continued fraction).
double betacf(double a, double b, double x) {
    const double EPS = 1e-14, FPMIN = 1e-300;
    double qab = a + b, qap = a + 1, qam = a - 1, c = 1, d = 1 - qab * x / qap;
    if (std::abs(d) < FPMIN) d = FPMIN;
    d = 1 / d;
    double hh = d;
    for (int m = 1; m <= 300; ++m) {
        const int m2 = 2 * m;
        double aa = m * (b - m) * x / ((qam + m2) * (a + m2));
        d = 1 + aa * d; if (std::abs(d) < FPMIN) d = FPMIN;
        c = 1 + aa / c; if (std::abs(c) < FPMIN) c = FPMIN;
        d = 1 / d; hh *= d * c;
        aa = -(a + m) * (qab + m) * x / ((a + m2) * (qap + m2));
        d = 1 + aa * d; if (std::abs(d) < FPMIN) d = FPMIN;
        c = 1 + aa / c; if (std::abs(c) < FPMIN) c = FPMIN;
        d = 1 / d;
        const double del = d * c;
        hh *= del;
        if (std::abs(del - 1) < EPS) break;
    }
    return hh;
}
double ibeta(double a, double b, double x) {
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    const double bt = std::exp(std::lgamma(a + b) - std::lgamma(a) - std::lgamma(b) + a * std::log(x) + b * std::log(1 - x));
    return x < (a + 1) / (a + b + 2) ? bt * betacf(a, b, x) / a : 1 - bt * betacf(b, a, 1 - x) / b;
}
double tCdf(double t, double df) {
    const double x = df / (df + t * t);
    const double p = 0.5 * ibeta(df / 2, 0.5, x);
    return t >= 0 ? 1 - p : p;
}
}  // namespace

double studentT975(int df) {
    if (df < 1) return std::numeric_limits<double>::quiet_NaN();
    double lo = 0, hi = 1000;
    for (int i = 0; i < 200; ++i) {
        const double mid = 0.5 * (lo + hi);
        (tCdf(mid, df) < 0.975 ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
}

std::vector<QPolygonF> testLines(const std::vector<uint8_t>& mask, int w, int h, Lines pattern, int nLines) {
    std::vector<QPolygonF> out;
    Box b;
    if (!maskBox(mask, w, h, 0, b)) return out;
    const int n = std::max(1, nLines);
    const double H = b.h(), W = b.w();
    auto horiz = [&](int c) {
        for (int i = 0; i < c; ++i) {
            const int r = int(std::lround(b.y0 + H * (i + 1) / (c + 1.0)));
            QPolygonF l;
            for (int x = b.x0; x < b.x1; ++x) l << QPointF(x, r);
            out.push_back(l);
        }
    };
    auto vert = [&](int c) {
        for (int i = 0; i < c; ++i) {
            const int col = int(std::lround(b.x0 + W * (i + 1) / (c + 1.0)));
            QPolygonF l;
            for (int y = b.y0; y < b.y1; ++y) l << QPointF(col, y);
            out.push_back(l);
        }
    };
    if (pattern == Lines::H) horiz(n);
    else if (pattern == Lines::V) vert(n);
    else if (pattern == Lines::Circles) {
        const double cy = b.y0 + H / 2, cx = b.x0 + W / 2, rmax = 0.46 * std::min(H, W);
        for (int i = 0; i < n; ++i) {
            const double rad = rmax * (i + 1) / n;
            if (rad < 3) continue;
            const int steps = std::max(16, int(std::lround(2 * kPi * rad)));
            QPolygonF l;
            for (int k = 0; k < steps; ++k) {
                const double th = 2 * kPi * k / steps;
                l << QPointF(std::clamp(double(std::lround(cx + rad * std::cos(th))), 0.0, double(w - 1)),
                             std::clamp(double(std::lround(cy + rad * std::sin(th))), 0.0, double(h - 1)));
            }
            out.push_back(l);
        }
    } else { horiz(std::max(1, n / 2)); vert(std::max(1, n - n / 2)); }
    return out;
}

Astm astm(const std::vector<int32_t>& lab, int w, int h, const std::vector<uint8_t>& mask, double nmPerPx, Lines pattern, int nLines) {
    Astm a;
    int32_t n = 0;
    for (int32_t v : lab) n = std::max(n, v);
    double areaPx = 0;
    for (auto v : mask) areaPx += v;
    a.areaMm2 = areaPx * (nmPerPx * 1e-6) * (nmPerPx * 1e-6);
    if (!n) return a;
    // Jeffries counting: interior grains 1, grains cut by the region edge ½
    auto e = maskEdge(mask, w, h);
    std::vector<uint8_t> present(size_t(n) + 1, 0), edge(size_t(n) + 1, 0);
    for (size_t i = 0; i < lab.size(); ++i) if (lab[i]) { present[size_t(lab[i])] = 1; if (e[i]) edge[size_t(lab[i])] = 1; }
    for (int32_t L = 1; L <= n; ++L) if (present[size_t(L)]) (edge[size_t(L)] ? a.nBoundary : a.nInterior)++;
    a.nEff = a.nInterior + 0.5 * a.nBoundary;
    if (a.nEff > 0 && a.areaMm2 > 0) {
        a.plan = true;
        a.NA = a.nEff / a.areaMm2;
        a.meanAreaUm2 = areaPx * (nmPerPx * 1e-3) * (nmPerPx * 1e-3) / a.nEff;
        a.meanDiamUm = std::sqrt(a.meanAreaUm2);
        a.meanEcdUm = 2 * std::sqrt(a.meanAreaUm2 / kPi);
        a.Gplan = 3.321928 * std::log10(a.NA) - 2.954;
    }
    // intercept (Heyn)
    auto lines = testLines(mask, w, h, pattern, nLines);
    a.nLines = int(lines.size());
    std::vector<double> perLine;
    double totLen = 0;
    for (const auto& l : lines) {
        int ni = 0;
        double len = 0;
        int prevIdx = -2;
        int32_t prev = 0;
        for (int k = 0; k < l.size(); ++k) {
            const int x = int(l[k].x()), y = int(l[k].y());
            const size_t i = size_t(y) * w + x;
            if (!mask[i]) { prevIdx = -2; continue; }
            const int32_t v = lab[i];
            if (v > 0) len += 1;
            if (prevIdx == k - 1 && prev > 0 && v > 0 && prev != v) ++ni;
            prev = v;
            prevIdx = k;
        }
        a.nIntercepts += ni;
        totLen += len;
        if (ni > 0) perLine.push_back(len / ni);
    }
    a.lineLenUm = totLen * nmPerPx * 1e-3;
    if (a.nIntercepts > 0 && totLen > 0) {
        a.inter = true;
        a.meanInterceptUm = totLen / a.nIntercepts * nmPerPx * 1e-3;
        a.Ginter = -6.643856 * std::log10(a.meanInterceptUm * 1e-3) - 3.288;
        if (perLine.size() >= 2) {
            double m = 0;
            for (double& v : perLine) { v *= nmPerPx * 1e-3; m += v; }
            m /= perLine.size();
            double q = 0;
            for (double v : perLine) q += (v - m) * (v - m);
            a.sdUm = std::sqrt(q / (perLine.size() - 1));
            a.ci95Um = studentT975(int(perLine.size()) - 1) * a.sdUm / std::sqrt(double(perLine.size()));
            a.pctRA = 100 * a.ci95Um / a.meanInterceptUm;
            a.ci = true;
        }
    }
    const double ecd = a.meanEcdUm;
    a.sizeClass = !a.plan ? "-" : ecd < 10 ? "Very fine" : ecd < 30 ? "Fine" : ecd < 100 ? "Medium" : ecd < 300 ? "Coarse" : "Very coarse";
    return a;
}

}  // namespace Part
