#include "Saed.h"
#include "Processing.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace Saed {

namespace {

double median(std::vector<float> v) {
    if (v.empty()) return 0;
    auto mid = v.begin() + long(v.size() / 2);
    std::nth_element(v.begin(), mid, v.end());
    return *mid;
}

// log-compressed, background-free copy (the direct beam would dominate otherwise)
std::vector<float> compress(const std::vector<float>& px) {
    std::vector<float> sample;
    const size_t step = std::max<size_t>(1, px.size() / 200000);
    for (size_t i = 0; i < px.size(); i += step) sample.push_back(px[i]);
    const float med = float(median(std::move(sample)));
    std::vector<float> out(px.size());
#pragma omp parallel for
    for (long long i = 0; i < (long long)px.size(); ++i) out[size_t(i)] = std::log1p(std::max(0.f, px[size_t(i)] - med));
    return out;
}

// Binned (≤ maxSide) log image, high-passed (halo / diffuse background removed), with a mask of the
// beam stop and other shadowed areas (dilated). Used to judge ring sharpness without the halo.
struct Prepared {
    int f = 1, w = 0, h = 0;
    std::vector<float> v;      // high-passed log intensity
    std::vector<uint8_t> bad;  // 1 = beam stop / shadow
};
Prepared prepare(const ImageData& img, int maxSide) {
    Prepared P;
    P.f = std::max(1, (std::max(img.width, img.height) + maxSide - 1) / maxSide);
    P.w = img.width / P.f;
    P.h = img.height / P.f;
    auto bin = std::make_shared<ImageData>();
    bin->width = P.w;
    bin->height = P.h;
    bin->px.assign(size_t(P.w) * P.h, 0.f);
    for (int y = 0; y < P.h * P.f; ++y)
        for (int x = 0; x < P.w * P.f; ++x) bin->px[size_t(y / P.f) * P.w + size_t(x / P.f)] += img.px[size_t(y) * img.width + x];
    for (auto& v : bin->px) v = std::log1p(std::max(0.f, v));
    auto sm = Proc::gaussian(*bin, 1.0);
    auto bg = Proc::gaussian(*bin, std::max(6.0, P.w / 60.0));
    P.v.resize(bin->px.size());
    for (size_t i = 0; i < P.v.size(); ++i) P.v[i] = sm->px[i] - bg->px[i];
    // shadow mask: clearly darker than typical (beam stop), dilated
    std::vector<float> t = sm->px;
    auto pct = [&](double q) {
        std::vector<float> u = t;
        auto it = u.begin() + long(q * (u.size() - 1));
        std::nth_element(u.begin(), it, u.end());
        return double(*it);
    };
    const double p2 = pct(0.02), p50 = pct(0.5);
    std::vector<uint8_t> dark(t.size(), 0);
    if (p50 - p2 > 0.3)
        for (size_t i = 0; i < t.size(); ++i) dark[i] = t[i] < p50 - 0.55 * (p50 - p2);
    const int D = std::max(4, P.w / 100);
    std::vector<uint8_t> tmp(t.size(), 0);
    P.bad.assign(t.size(), 0);
    for (int y = 0; y < P.h; ++y)
        for (int x = 0; x < P.w; ++x) {
            bool m = false;
            for (int k = std::max(0, x - D); k <= std::min(P.w - 1, x + D) && !m; ++k) m = dark[size_t(y) * P.w + k];
            tmp[size_t(y) * P.w + x] = m;
        }
    for (int y = 0; y < P.h; ++y)
        for (int x = 0; x < P.w; ++x) {
            bool m = false;
            for (int k = std::max(0, y - D); k <= std::min(P.h - 1, y + D) && !m; ++k) m = tmp[size_t(k) * P.w + x];
            P.bad[size_t(y) * P.w + x] = m;
        }
    return P;
}

// ring sharpness of the high-passed image around (cx, cy) with distortion d (binned coordinates)
double ringSharpness(const Prepared& P, double cx, double cy, const Distortion& d, double rMinBinned) {
    const int nb = int(std::hypot(P.w, P.h) * 1.3) + 4;
    std::vector<double> sum(static_cast<size_t>(nb), 0.0), cnt(static_cast<size_t>(nb), 0.0);
    for (int y = 0; y < P.h; ++y)
        for (int x = 0; x < P.w; ++x) {
            const size_t i = size_t(y) * P.w + x;
            if (P.bad[i]) continue;
            const int r = int(d.radius(x - cx, y - cy));
            if (r >= nb || r < rMinBinned) continue;
            sum[size_t(r)] += P.v[i];
            cnt[size_t(r)] += 1;
        }
    double e = 0;
    for (int r = 2; r < nb - 2; ++r) {
        if (cnt[size_t(r)] < 16 || cnt[size_t(r - 2)] < 16 || cnt[size_t(r + 2)] < 16) continue;
        const double m = sum[size_t(r)] / cnt[size_t(r)];
        const double s = (sum[size_t(r - 2)] / cnt[size_t(r - 2)] + sum[size_t(r + 2)] / cnt[size_t(r + 2)]) / 2;
        e += (m - s) * (m - s) * r;  // weight by circumference: big rings carry the shape information
    }
    return e;
}

}  // namespace

double pixelSizeInvA(const ImageData& img) { return img.reciprocal && img.scaleX > 0 ? img.scaleX * 1e-10 : 0.0; }

QPointF findCentre(const ImageData& img) {
    if (!img.valid()) return {};
    // 1) coarse: binned to ≤ 512 px
    const int f = std::max(1, (std::max(img.width, img.height) + 511) / 512);
    const int bw = img.width / f, bh = img.height / f;
    std::vector<float> binned(size_t(bw) * bh, 0.f);
    for (int y = 0; y < bh * f; ++y)
        for (int x = 0; x < bw * f; ++x) binned[size_t(y / f) * bw + size_t(x / f)] += img.px[size_t(y) * img.width + x];
    QPointF c = Proc::symmetryCentre(compress(binned), bw, bh);
    c = QPointF((c.x() + 0.5) * f - 0.5, (c.y() + 0.5) * f - 0.5);
    if (f == 1) return c;
    // 2) refine on a full-resolution window around the estimate
    const int half = std::min({256, img.width / 2, img.height / 2});
    const int x0 = std::clamp(int(std::lround(c.x())) - half, 0, img.width - 2 * half);
    const int y0 = std::clamp(int(std::lround(c.y())) - half, 0, img.height - 2 * half);
    const int n = 2 * half;
    std::vector<float> win(size_t(n) * n);
    for (int y = 0; y < n; ++y) std::copy_n(img.px.data() + size_t(y + y0) * img.width + x0, n, win.data() + size_t(y) * n);
    QPointF r = Proc::symmetryCentre(compress(win), n, n);
    QPointF fine(r.x() + x0, r.y() + y0);
    // trust the refinement only if it stays near the coarse estimate
    return std::hypot(fine.x() - c.x(), fine.y() - c.y()) < 2.5 * f ? fine : c;
}

QPointF refineSpot(const ImageData& img, QPointF guess, int radius) {
    const int W = img.width, H = img.height;
    QPointF p = guess;
    for (int iter = 0; iter < 3; ++iter) {
        const int cx = int(std::lround(p.x())), cy = int(std::lround(p.y()));
        const int x0 = std::max(0, cx - radius), x1 = std::min(W - 1, cx + radius);
        const int y0 = std::max(0, cy - radius), y1 = std::min(H - 1, cy + radius);
        if (x1 <= x0 || y1 <= y0) return guess;
        // background from the window border
        std::vector<float> border;
        for (int x = x0; x <= x1; ++x) border.push_back(img.at(x, y0)), border.push_back(img.at(x, y1));
        for (int y = y0; y <= y1; ++y) border.push_back(img.at(x0, y)), border.push_back(img.at(x1, y));
        const double bg = median(std::move(border));
        // brightest pixel (3×3 mean to resist hot pixels) inside the circle
        double best = -1e300;
        int bx = cx, by = cy;
        for (int y = y0 + 1; y < y1; ++y)
            for (int x = x0 + 1; x < x1; ++x) {
                if (std::hypot(x - p.x(), y - p.y()) > radius) continue;
                double s = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) s += img.at(x + dx, y + dy);
                if (s > best) { best = s; bx = x; by = y; }
            }
        // weighted centroid of the positive part around the maximum
        const int r2 = std::max(3, radius / 2);
        double sw = 0, sx = 0, sy = 0;
        for (int y = std::max(0, by - r2); y <= std::min(H - 1, by + r2); ++y)
            for (int x = std::max(0, bx - r2); x <= std::min(W - 1, bx + r2); ++x) {
                if (std::hypot(x - bx, y - by) > r2) continue;
                double w = img.at(x, y) - bg;
                if (w <= 0) continue;
                sw += w;
                sx += w * x;
                sy += w * y;
            }
        QPointF np = sw > 0 ? QPointF(sx / sw, sy / sw) : QPointF(bx, by);
        if (std::hypot(np.x() - p.x(), np.y() - p.y()) < 0.05) return np;
        p = np;
    }
    return p;
}

QPointF refineCentreFriedel(const std::vector<QPointF>& spots, QPointF c, int* pairs) {
    if (pairs) *pairs = 0;
    for (int iter = 0; iter < 4; ++iter) {
        double sx = 0, sy = 0;
        int n = 0;
        for (size_t i = 0; i < spots.size(); ++i) {
            const QPointF& p = spots[i];
            const double r = std::hypot(p.x() - c.x(), p.y() - c.y());
            if (r < 1) continue;
            const QPointF want(2 * c.x() - p.x(), 2 * c.y() - p.y());
            double best = 0.04 * r + 3;  // partner must be close to the mirrored position
            int bj = -1;
            for (size_t j = 0; j < spots.size(); ++j) {
                if (j == i) continue;
                double d = std::hypot(spots[j].x() - want.x(), spots[j].y() - want.y());
                if (d < best) { best = d; bj = int(j); }
            }
            if (bj < 0) continue;
            sx += (p.x() + spots[size_t(bj)].x()) / 2;
            sy += (p.y() + spots[size_t(bj)].y()) / 2;
            ++n;
        }
        if (n < 4) return c;  // each pair is counted twice
        QPointF nc(sx / n, sy / n);
        if (pairs) *pairs = n / 2;
        if (std::hypot(nc.x() - c.x(), nc.y() - c.y()) < 0.05) return nc;
        c = nc;
    }
    return c;
}

QPointF refineCentreRings(const ImageData& img, QPointF c, double rMin) {
    QPointF cc = c;
    Distortion d;
    const Prepared P = prepare(img, 768);
    const int f = P.f;
    const double r0 = std::max(rMin, 0.06 * std::max(img.width, img.height)) / f;
    double cx = (cc.x() + 0.5) / f - 0.5, cy = (cc.y() + 0.5) / f - 0.5;
    double best = ringSharpness(P, cx, cy, d, r0);
    for (double step : {2.0, 1.0, 0.5, 0.25}) {
        bool moved = true;
        int guard = 0;
        while (moved && guard++ < 40) {
            moved = false;
            for (auto [dx, dy] : {std::pair{step, 0.0}, {-step, 0.0}, {0.0, step}, {0.0, -step}}) {
                const double v = ringSharpness(P, cx + dx, cy + dy, d, r0);
                if (v > best) { best = v; cx += dx; cy += dy; moved = true; }
            }
        }
    }
    return QPointF((cx + 0.5) * f - 0.5, (cy + 0.5) * f - 0.5);
}

std::vector<QPointF> findSpots(const ImageData& img, QPointF centre, double rMin, int maxSpots) {
    const int f = std::max(1, (std::max(img.width, img.height) + 1023) / 1024);
    const int bw = img.width / f, bh = img.height / f;
    auto bin = std::make_shared<ImageData>();
    bin->width = bw;
    bin->height = bh;
    bin->px.assign(size_t(bw) * bh, 0.f);
    for (int y = 0; y < bh * f; ++y)
        for (int x = 0; x < bw * f; ++x) bin->px[size_t(y / f) * bw + size_t(x / f)] += img.px[size_t(y) * img.width + x];
    for (auto& v : bin->px) v = std::log1p(std::max(0.f, v));
    // all scales in full-resolution pixels (tuned on 4k Ceta patterns), so a crop behaves like the full pattern
    auto bg = Proc::gaussian(*bin, 40.0 / f);
    auto sm = Proc::gaussian(*bin, std::max(0.8, 8.0 / f));
    std::vector<float> d(bin->px.size());
    for (size_t i = 0; i < d.size(); ++i) d[i] = sm->px[i] - bg->px[i];
    std::vector<float> tmp = d;
    const double med = median(tmp);
    for (auto& t : tmp) t = std::fabs(t - float(med));
    const double sigma = 1.4826 * median(tmp) + 1e-9;
    struct Pk {
        int x, y;
        double v;
    };
    // Beam stop / shadowed areas: clearly darker than the diffuse background. Their edges
    // create false maxima, so mask them (dilated) out.
    std::vector<float> lv(sm->px);
    auto pct = [&](double q) {
        std::vector<float> t = lv;
        auto it = t.begin() + long(q * (t.size() - 1));
        std::nth_element(t.begin(), it, t.end());
        return double(*it);
    };
    const double p2 = pct(0.02), p50 = pct(0.5);
    std::vector<uint8_t> dark(lv.size(), 0), mask(lv.size(), 0);
    if (p50 - p2 > 0.3)  // only if there is a distinctly dark region
        for (size_t i = 0; i < lv.size(); ++i) dark[i] = lv[i] < p50 - 0.55 * (p50 - p2);
    const int D = std::max(2, int(std::lround(32.0 / f)));  // dilation (binned px) ≈ 32 px
    {
        std::vector<uint8_t> tmpm(lv.size(), 0);
        for (int y = 0; y < bh; ++y)
            for (int x = 0; x < bw; ++x) {
                bool m = false;
                for (int k = std::max(0, x - D); k <= std::min(bw - 1, x + D) && !m; ++k) m = dark[size_t(y) * bw + k];
                tmpm[size_t(y) * bw + x] = m;
            }
        for (int y = 0; y < bh; ++y)
            for (int x = 0; x < bw; ++x) {
                bool m = false;
                for (int k = std::max(0, y - D); k <= std::min(bh - 1, y + D) && !m; ++k) m = tmpm[size_t(k) * bw + x];
                mask[size_t(y) * bw + x] = m;
            }
    }
    std::vector<Pk> pk;
    const int R = std::max(3, int(std::lround(20.0 / f)));  // local-maximum neighbourhood ≈ 20 px
    for (int y = R + 3; y < bh - R - 3; ++y)
        for (int x = R + 3; x < bw - R - 3; ++x) {
            const double v = d[size_t(y) * bw + x];
            if (v - med < 6 * sigma) continue;
            if (mask[size_t(y) * bw + x]) continue;
            if (std::hypot((x + 0.5) * f - centre.x(), (y + 0.5) * f - centre.y()) < rMin) continue;
            // compact spot, not a ridge: clearly above the mean of its surrounding annulus
            double ring = 0;
            int nr = 0;
            for (int dy = -R - 3; dy <= R + 3; ++dy)
                for (int dx = -R - 3; dx <= R + 3; ++dx) {
                    const double rr = std::hypot(dx, dy);
                    if (rr < R || rr > R + 3) continue;
                    ring += d[size_t(y + dy) * bw + x + dx];
                    ++nr;
                }
            if (nr && v - ring / nr < 3 * sigma) continue;
            bool isMax = true;
            for (int dy = -R; dy <= R && isMax; ++dy)
                for (int dx = -R; dx <= R; ++dx)
                    if ((dx || dy) && d[size_t(y + dy) * bw + x + dx] > v) { isMax = false; break; }
            if (isMax) pk.push_back({x, y, v});
        }
    std::sort(pk.begin(), pk.end(), [](const Pk& a, const Pk& b) { return a.v > b.v; });
    // drop faint maxima (noise): keep candidates of at least a fraction of a typical clear spot
    if (pk.size() > 10) {
        const double ref = pk[std::min<size_t>(pk.size() - 1, 9)].v;
        while (!pk.empty() && pk.back().v < 0.35 * ref) pk.pop_back();
    }
    // strongest candidates first (refined, de-duplicated) …
    std::vector<QPointF> cand;
    for (const Pk& p : pk) {
        if (int(cand.size()) >= 3 * maxSpots) break;
        QPointF q = refineSpot(img, QPointF((p.x + 0.5) * f - 0.5, (p.y + 0.5) * f - 0.5), 20);
        bool dup = false;
        for (const QPointF& o : cand) dup |= std::hypot(o.x() - q.x(), o.y() - q.y()) < 24.0;  // one spot
        if (!dup) cand.push_back(q);
    }
    // … then keep the innermost ones: low-order reflections are the reliable ones for indexing
    auto r = [&](const QPointF& q) { return std::hypot(q.x() - centre.x(), q.y() - centre.y()); };
    std::sort(cand.begin(), cand.end(), [&](const QPointF& a, const QPointF& b) { return r(a) < r(b); });
    if (int(cand.size()) > maxSpots) cand.resize(size_t(maxSpots));
    return cand;
}

std::vector<std::pair<double, double>> radialProfile(const ImageData& img, QPointF c, double binPx, const Distortion& d, int stat) {
    double rmax = 0;
    for (auto [x, y] : {std::pair{0.0, 0.0}, {double(img.width), 0.0}, {0.0, double(img.height)}, {double(img.width), double(img.height)}})
        rmax = std::max(rmax, d.radius(x - c.x(), y - c.y()));
    const int nb = int(rmax / binPx) + 2;
    std::vector<std::pair<double, double>> out;
    if (stat == 0) {
        std::vector<double> sum(static_cast<size_t>(nb), 0.0), cnt(static_cast<size_t>(nb), 0.0);
        for (int y = 0; y < img.height; ++y)
            for (int x = 0; x < img.width; ++x) {
                const int b = int(d.radius(x - c.x(), y - c.y()) / binPx);
                if (b >= nb) continue;
                sum[size_t(b)] += img.px[size_t(y) * img.width + x];
                cnt[size_t(b)] += 1;
            }
        // only radii where a good part of the ring lies inside the image (corners = a few noisy pixels)
        for (int b = 0; b < nb; ++b) {
            const double full = 2 * M_PI * (b + 0.5) * binPx * binPx;
            if (cnt[size_t(b)] > 0 && cnt[size_t(b)] >= 0.35 * full) out.push_back({(b + 0.5) * binPx, sum[size_t(b)] / cnt[size_t(b)]});
        }
        return out;
    }
    // percentile: values per bin (large images are sampled every 2nd pixel — plenty per ring)
    const int step = img.count() > 8000000 ? 2 : 1;
    std::vector<std::vector<float>> vals(static_cast<size_t>(nb));
    for (int y = 0; y < img.height; y += step)
        for (int x = 0; x < img.width; x += step) {
            const int b = int(d.radius(x - c.x(), y - c.y()) / binPx);
            if (b < nb) vals[size_t(b)].push_back(img.px[size_t(y) * img.width + x]);
        }
    for (int b = 0; b < nb; ++b) {
        auto& v = vals[size_t(b)];
        const double full = 2 * M_PI * (b + 0.5) * binPx * binPx / (step * step);
        if (v.size() < 4 || v.size() < 0.35 * full) continue;
        auto it = v.begin() + long(0.9 * double(v.size() - 1));
        std::nth_element(v.begin(), it, v.end());
        out.push_back({(b + 0.5) * binPx, *it});
    }
    return out;
}

double refineEllipse(const ImageData& img, QPointF& centre, Distortion& dist, double rMin) {
    const Prepared P = prepare(img, 768);
    const int f = P.f;
    // ignore the direct beam / halo region: at least rMin, and 6 % of the image
    const double r0 = std::max(rMin, 0.06 * std::max(img.width, img.height)) / f;
    auto score = [&](double cx, double cy, const Distortion& d) { return ringSharpness(P, cx, cy, d, r0); };
    double cx = (centre.x() + 0.5) / f - 0.5, cy = (centre.y() + 0.5) / f - 0.5;
    // centre first (no distortion), then distortion + centre together
    Distortion d;
    double best = score(cx, cy, d);
    for (double step : {2.0, 1.0, 0.5}) {
        bool moved = true;
        int guard = 0;
        while (moved && guard++ < 40) {
            moved = false;
            for (auto [dx, dy] : {std::pair{step, 0.0}, {-step, 0.0}, {0.0, step}, {0.0, -step}}) {
                const double v = score(cx + dx, cy + dy, d);
                if (v > best) { best = v; cx += dx; cy += dy; moved = true; }
            }
        }
    }
    const double circular = best;
    for (double s = 0.90; s <= 1.1001; s += 0.01)
        for (int t = 0; t < 18; ++t) {
            Distortion q{s, t * M_PI / 18};
            const double v = score(cx, cy, q);
            if (v > best) { best = v; d = q; }
        }
    for (double step : {1.0, 0.5, 0.25}) {
        bool moved = true;
        int guard = 0;
        while (moved && guard++ < 40) {
            moved = false;
            const double ds = 0.004 * step, dt = 0.04 * step;
            const double tries[8][4] = {{step, 0, 0, 0}, {-step, 0, 0, 0}, {0, step, 0, 0}, {0, -step, 0, 0},
                                        {0, 0, ds, 0},   {0, 0, -ds, 0},   {0, 0, 0, dt},   {0, 0, 0, -dt}};
            for (const auto& t : tries) {
                Distortion q{d.s + t[2], d.theta + t[3]};
                const double v = score(cx + t[0], cy + t[1], q);
                if (v > best) { best = v; cx += t[0]; cy += t[1]; d = q; moved = true; }
            }
        }
    }
    // only keep a distortion that clearly sharpens the rings (otherwise it is fitting noise)
    if (best < 1.10 * circular) d = Distortion{};
    if (d.s < 1) { d.s = 1 / d.s; d.theta += M_PI / 2; }  // canonical: s ≥ 1, theta in [0, π)
    d.theta = std::fmod(std::fmod(d.theta, M_PI) + M_PI, M_PI);
    centre = QPointF((cx + 0.5) * f - 0.5, (cy + 0.5) * f - 0.5);
    dist = d;
    return circular > 0 ? best / circular : 1.0;
}

std::vector<double> ringPeaks(const std::vector<double>& prof, double rMin, int maxRings, double sigmaK, std::vector<double>* residual) {
    const int n = int(prof.size());
    if (n < 16) return {};
    std::vector<double> ly(static_cast<size_t>(n));
    double floorV = 1e300;
    for (double v : prof) if (v > 0) floorV = std::min(floorV, v);
    if (floorV == 1e300) floorV = 1;
    for (int i = 0; i < n; ++i) ly[size_t(i)] = std::log(std::max(prof[size_t(i)], floorV));
    // background: rolling minimum (narrow enough to follow the fall-off between close rings), smoothed
    const int W = std::max(5, n / 60);
    std::vector<double> mn(static_cast<size_t>(n)), bg(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        double m = 1e300;
        for (int k = std::max(0, i - W); k <= std::min(n - 1, i + W); ++k) m = std::min(m, ly[size_t(k)]);
        mn[size_t(i)] = m;
    }
    for (int i = 0; i < n; ++i) {
        double s = 0;
        int c = 0;
        for (int k = std::max(0, i - W); k <= std::min(n - 1, i + W); ++k) s += mn[size_t(k)], ++c;
        bg[size_t(i)] = s / c;
    }
    std::vector<double> d(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        double s = 0;
        int c = 0;
        for (int k = std::max(0, i - 2); k <= std::min(n - 1, i + 2); ++k) s += ly[size_t(k)] - bg[size_t(k)], ++c;
        d[size_t(i)] = s / c;
    }
    if (residual) *residual = d;
    const int i0 = std::max(2, int(std::ceil(rMin)));
    if (i0 + 8 >= n) return {};
    // noise of the smoothed residual, from point-to-point differences of the raw log profile
    std::vector<float> diffs;
    for (int i = i0 + 1; i < n; ++i) diffs.push_back(float(std::fabs(ly[size_t(i)] - ly[size_t(i - 1)])));
    const double sigma = 1.4826 * median(diffs) / std::sqrt(2.0) / std::sqrt(5.0) * 2 + 1e-9;
    struct Pk {
        double r, h;
    };
    std::vector<Pk> pk;
    // a ring = local maximum over ±sep samples that rises above BOTH neighbouring minima by sigmaK·σ
    // (prominence), so noise riding on broad humps is not counted
    for (int i = i0 + 3; i < n - 3; ++i) {
        const int sep = std::max(4, int(0.004 * i));
        const double v = d[size_t(i)];
        bool isMax = true;
        for (int k = -sep; k <= sep && isMax; ++k)
            if (k && i + k >= 0 && i + k < n && d[size_t(i + k)] > v) isMax = false;
        if (!isMax) continue;
        const int span = std::max(8, int(0.04 * i));
        double lmin = v, rmin = v;
        for (int k = 1; k <= span && i - k >= i0; ++k) lmin = std::min(lmin, d[size_t(i - k)]);
        for (int k = 1; k <= span && i + k < n; ++k) rmin = std::min(rmin, d[size_t(i + k)]);
        const double prom = v - std::max(lmin, rmin);
        if (prom < sigmaK * sigma) continue;
        const double m = d[size_t(i - 1)], p = d[size_t(i + 1)], den = m - 2 * v + p;
        const double off = den < 0 ? 0.5 * (m - p) / den : 0.0;
        pk.push_back({i + off, prom / sigma});
    }
    // shoulders: strong negative curvature without a local maximum (weak ring on a strong ring's flank)
    std::vector<double> c2(static_cast<size_t>(n), 0.0);
    for (int i = i0 + 3; i < n - 3; ++i) c2[size_t(i)] = -(d[size_t(i - 3)] - 2 * d[size_t(i)] + d[size_t(i + 3)]);
    std::vector<float> c2abs;
    for (int i = i0 + 3; i < n - 3; ++i) c2abs.push_back(float(std::fabs(c2[size_t(i)])));
    const double s2 = 1.4826 * median(c2abs) + 1e-9;
    for (int i = i0 + 4; i < n - 4; ++i) {
        const double v = c2[size_t(i)];
        if (v < 2.5 * sigmaK * s2 || d[size_t(i)] < 0.5 * sigmaK * sigma) continue;
        bool isMax = true;
        for (int k = -3; k <= 3 && isMax; ++k) if (k && c2[size_t(i + k)] > v) isMax = false;
        if (!isMax) continue;
        bool near = false;
        for (const Pk& q : pk) near |= std::fabs(q.r - i) < 6;
        if (!near) pk.push_back({double(i), 0.6 * v / s2});
    }
    std::sort(pk.begin(), pk.end(), [](const Pk& a, const Pk& b) { return a.h > b.h; });
    if (int(pk.size()) > maxRings) pk.resize(size_t(maxRings));
    std::vector<double> r;
    for (auto& p : pk) r.push_back(p.r);
    std::sort(r.begin(), r.end());
    return r;
}

}  // namespace Saed
