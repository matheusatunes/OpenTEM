#include "Processing.h"
#include <fftw3.h>
#include <omp.h>
#include <QImage>
#include <QColor>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <numeric>

namespace Proc {

static std::mutex g_fftwPlanMutex;  // FFTW planner is not thread-safe

void init() {
    fftwf_init_threads();
    fftwf_plan_with_nthreads(std::max(1, omp_get_max_threads()));
}

static ImagePtr like(const ImageData& in, int w, int h) {
    auto o = std::make_shared<ImageData>();
    o->width = w;
    o->height = h;
    o->px.assign(size_t(w) * h, 0.f);
    o->scaleX = in.scaleX * (in.width > 0 ? double(in.width) / in.width : 1);
    o->scaleY = in.scaleY;
    o->reciprocal = in.reciprocal;
    o->source = in.source;
    o->title = in.title;
    return o;
}

ImageStats stats(const ImageData& img, const QRect& roiIn) {
    ImageStats s;
    if (!img.valid()) return s;
    QRect roi = roiIn.isNull() ? QRect(0, 0, img.width, img.height) : roiIn.intersected(QRect(0, 0, img.width, img.height));
    if (roi.isEmpty()) return s;
    double mn = std::numeric_limits<double>::max(), mx = -mn, sum = 0, sum2 = 0;
    size_t n = 0;
#pragma omp parallel for reduction(min : mn) reduction(max : mx) reduction(+ : sum, sum2, n)
    for (int y = roi.top(); y <= roi.bottom(); ++y) {
        const float* row = img.px.data() + size_t(y) * img.width;
        for (int x = roi.left(); x <= roi.right(); ++x) {
            double v = row[x];
            if (!std::isfinite(v)) continue;
            mn = std::min(mn, v);
            mx = std::max(mx, v);
            sum += v;
            sum2 += v * v;
            ++n;
        }
    }
    if (n == 0) return s;
    s.min = mn;
    s.max = mx;
    s.mean = sum / n;
    s.stddev = std::sqrt(std::max(0.0, sum2 / n - s.mean * s.mean));
    return s;
}

std::vector<double> histogram(const ImageData& img, double lo, double hi, int bins) {
    std::vector<double> h(bins, 0.0);
    if (!img.valid() || hi <= lo) return h;
    const double k = bins / (hi - lo);
    const size_t n = img.count();
#pragma omp parallel
    {
        std::vector<double> loc(bins, 0.0);
#pragma omp for nowait
        for (long long i = 0; i < (long long)n; ++i) {
            float v = img.px[i];
            if (!std::isfinite(v)) continue;
            int b = int((v - lo) * k);
            if (b >= 0 && b < bins) loc[b] += 1;
            else if (b == bins && v == hi) loc[bins - 1] += 1;
        }
#pragma omp critical
        for (int b = 0; b < bins; ++b) h[b] += loc[b];
    }
    return h;
}

QPair<double, double> autoLevels(const ImageData& img, double lowPct, double highPct) {
    ImageStats s = stats(img);
    if (s.max <= s.min) return {s.min, s.min + 1};
    const int bins = 4096;
    auto h = histogram(img, s.min, s.max, bins);
    double total = std::accumulate(h.begin(), h.end(), 0.0);
    double lo = s.min, hi = s.max, acc = 0;
    double w = (s.max - s.min) / bins;
    bool loSet = false;
    for (int i = 0; i < bins; ++i) {
        acc += h[i];
        if (!loSet && acc >= total * lowPct / 100.0) { lo = s.min + i * w; loSet = true; }
        if (acc >= total * highPct / 100.0) { hi = s.min + (i + 1) * w; break; }
    }
    if (hi <= lo) hi = lo + w;
    return {lo, hi};
}

ImagePtr crop(const ImageData& in, const QRect& r0) {
    QRect r = r0.intersected(QRect(0, 0, in.width, in.height));
    if (r.isEmpty()) return nullptr;
    auto o = like(in, r.width(), r.height());
    o->scaleX = in.scaleX;
    o->properties = in.properties;  // same acquisition: camera length, voltage, detector …
    o->meta = in.meta;
    for (int y = 0; y < r.height(); ++y)
        std::copy_n(in.px.data() + size_t(y + r.top()) * in.width + r.left(), r.width(), o->px.data() + size_t(y) * r.width());
    if (in.isComplex()) {
        o->im.resize(o->px.size());
        for (int y = 0; y < r.height(); ++y)
            std::copy_n(in.im.data() + size_t(y + r.top()) * in.width + r.left(), r.width(), o->im.data() + size_t(y) * r.width());
    }
    return o;
}

// ---------------------------------------------------------------- FFT helpers
struct FftBuffers {
    int w, h;
    std::vector<float> real;
    fftwf_complex* spec = nullptr;
    FftBuffers(int w_, int h_) : w(w_), h(h_), real(size_t(w_) * h_) {
        spec = fftwf_alloc_complex(size_t(h_) * (w_ / 2 + 1));
    }
    ~FftBuffers() { fftwf_free(spec); }
    void forward() {
        fftwf_plan p;
        {
            std::lock_guard<std::mutex> l(g_fftwPlanMutex);
            p = fftwf_plan_dft_r2c_2d(h, w, real.data(), spec, FFTW_ESTIMATE);
        }
        fftwf_execute(p);
        std::lock_guard<std::mutex> l(g_fftwPlanMutex);
        fftwf_destroy_plan(p);
    }
    void inverse() {
        fftwf_plan p;
        {
            std::lock_guard<std::mutex> l(g_fftwPlanMutex);
            p = fftwf_plan_dft_c2r_2d(h, w, spec, real.data(), FFTW_ESTIMATE);
        }
        fftwf_execute(p);
        {
            std::lock_guard<std::mutex> l(g_fftwPlanMutex);
            fftwf_destroy_plan(p);
        }
        const float k = 1.f / (float(w) * h);
#pragma omp parallel for
        for (long long i = 0; i < (long long)real.size(); ++i) real[i] *= k;
    }
};

ImagePtr fftPower(const ImageData& in0, const QRect& roi, bool hann, bool logScale) {
    ImagePtr cropped;
    const ImageData* in = &in0;
    if (!roi.isNull() && roi.width() > 4 && roi.height() > 4) {
        cropped = crop(in0, roi);
        in = cropped.get();
    }
    const int w = in->width, h = in->height;
    FftBuffers b(w, h);
    double mean = stats(*in).mean;
#pragma omp parallel for
    for (int y = 0; y < h; ++y) {
        double wy = hann ? 0.5 - 0.5 * std::cos(2 * M_PI * y / std::max(1, h - 1)) : 1.0;
        for (int x = 0; x < w; ++x) {
            double wx = hann ? 0.5 - 0.5 * std::cos(2 * M_PI * x / std::max(1, w - 1)) : 1.0;
            b.real[size_t(y) * w + x] = float((in->px[size_t(y) * w + x] - mean) * wx * wy);
        }
    }
    b.forward();
    auto o = std::make_shared<ImageData>();
    o->width = w;
    o->height = h;
    o->px.resize(size_t(w) * h);
    o->source = in0.source;
    o->reciprocal = true;
    o->scaleX = in0.scaleX > 0 ? 1.0 / (w * in0.scaleX) : 0;
    o->scaleY = in0.scaleY > 0 ? 1.0 / (h * in0.scaleY) : 0;
    const int hw = w / 2 + 1;
#pragma omp parallel for
    for (int y = 0; y < h; ++y) {
        int ky = (y + h / 2) % h;  // centred row
        for (int x = 0; x < w; ++x) {
            int kx = x - w / 2;     // centred column, -w/2..w/2-1
            int sy = ky, sx = kx;
            if (sx < 0) {           // use Hermitian symmetry
                sx = -sx;
                sy = (h - ky) % h;
            }
            if (sx >= hw) sx = hw - 1;
            const fftwf_complex& c = b.spec[size_t(sy) * hw + sx];
            double p = double(c[0]) * c[0] + double(c[1]) * c[1];
            o->px[size_t(y) * w + x] = float(logScale ? std::log1p(p) : std::sqrt(p));
        }
    }
    return o;
}

// ---------------------------------------------------------------- filters
static std::vector<float> gaussKernel(double sigma) {
    int r = std::max(1, int(std::ceil(3.0 * sigma)));
    std::vector<float> k(2 * r + 1);
    double s = 0;
    for (int i = -r; i <= r; ++i) s += k[i + r] = float(std::exp(-0.5 * i * i / (sigma * sigma)));
    for (auto& v : k) v = float(v / s);
    return k;
}

static void gaussInPlace(std::vector<float>& data, int w, int h, double sigma) {
    if (sigma <= 0) return;
    auto k = gaussKernel(sigma);
    const int r = int(k.size() / 2);
    std::vector<float> tmp(data.size());
#pragma omp parallel for
    for (int y = 0; y < h; ++y) {
        const float* src = data.data() + size_t(y) * w;
        float* dst = tmp.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            double acc = 0;
            for (int i = -r; i <= r; ++i) {
                int xx = std::clamp(x + i, 0, w - 1);
                acc += src[xx] * k[i + r];
            }
            dst[x] = float(acc);
        }
    }
#pragma omp parallel for
    for (int y = 0; y < h; ++y) {
        float* dst = data.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            double acc = 0;
            for (int i = -r; i <= r; ++i) {
                int yy = std::clamp(y + i, 0, h - 1);
                acc += tmp[size_t(yy) * w + x] * k[i + r];
            }
            dst[x] = float(acc);
        }
    }
}

static ImagePtr copyOf(const ImageData& in) {
    auto o = std::make_shared<ImageData>(in);
    o->properties.clear();
    return o;
}

ImagePtr gaussian(const ImageData& in, double sigma) {
    auto o = copyOf(in);
    o->im.clear();
    gaussInPlace(o->px, o->width, o->height, sigma);
    return o;
}

ImagePtr median(const ImageData& in, int radius) {
    auto o = copyOf(in);
    o->im.clear();
    const int w = in.width, h = in.height, r = std::max(1, radius);
#pragma omp parallel
    {
        std::vector<float> win((2 * r + 1) * (2 * r + 1));
#pragma omp for
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int n = 0;
                for (int dy = -r; dy <= r; ++dy) {
                    int yy = std::clamp(y + dy, 0, h - 1);
                    const float* row = in.px.data() + size_t(yy) * w;
                    for (int dx = -r; dx <= r; ++dx) win[n++] = row[std::clamp(x + dx, 0, w - 1)];
                }
                std::nth_element(win.begin(), win.begin() + n / 2, win.begin() + n);
                o->px[size_t(y) * w + x] = win[n / 2];
            }
        }
    }
    return o;
}

ImagePtr meanFilter(const ImageData& in, int radius) {
    auto o = copyOf(in);
    o->im.clear();
    const int w = in.width, h = in.height, r = std::max(1, radius);
    std::vector<float> tmp(in.px.size());
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double acc = 0;
            for (int dx = -r; dx <= r; ++dx) acc += in.px[size_t(y) * w + std::clamp(x + dx, 0, w - 1)];
            tmp[size_t(y) * w + x] = float(acc / (2 * r + 1));
        }
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double acc = 0;
            for (int dy = -r; dy <= r; ++dy) acc += tmp[size_t(std::clamp(y + dy, 0, h - 1)) * w + x];
            o->px[size_t(y) * w + x] = float(acc / (2 * r + 1));
        }
    return o;
}

ImagePtr unsharp(const ImageData& in, double sigma, double amount) {
    auto blur = gaussian(in, sigma);
    auto o = copyOf(in);
    o->im.clear();
#pragma omp parallel for
    for (long long i = 0; i < (long long)o->px.size(); ++i)
        o->px[i] = float(in.px[i] + amount * (in.px[i] - blur->px[i]));
    return o;
}

ImagePtr backgroundSubtract(const ImageData& in, double sigma) {
    auto bg = gaussian(in, sigma);
    auto o = copyOf(in);
    o->im.clear();
#pragma omp parallel for
    for (long long i = 0; i < (long long)o->px.size(); ++i) o->px[i] = in.px[i] - bg->px[i];
    return o;
}

ImagePtr fftBandpass(const ImageData& in, double lowCutPx, double highCutPx, int order) {
    // lowCutPx: remove structures larger than this (high-pass), 0 = off
    // highCutPx: remove structures smaller than this (low-pass), 0 = off
    const int w = in.width, h = in.height;
    FftBuffers b(w, h);
    double mean = stats(in).mean;
#pragma omp parallel for
    for (long long i = 0; i < (long long)in.count(); ++i) b.real[i] = float(in.px[i] - mean);
    b.forward();
    const int hw = w / 2 + 1;
    order = std::max(1, order);
#pragma omp parallel for
    for (int y = 0; y < h; ++y) {
        double fy = (y <= h / 2 ? y : y - h) / double(h);
        for (int x = 0; x < hw; ++x) {
            double fx = x / double(w);
            double f = std::sqrt(fx * fx + fy * fy);  // cycles per pixel
            double g = 1.0;
            if (highCutPx > 0) {  // Butterworth low-pass at period highCutPx
                double fc = 1.0 / highCutPx;
                g *= 1.0 / (1.0 + std::pow(f / fc, 2 * order));
            }
            if (lowCutPx > 0) {   // Butterworth high-pass at period lowCutPx
                double fc = 1.0 / lowCutPx;
                g *= f == 0 ? 0.0 : 1.0 / (1.0 + std::pow(fc / f, 2 * order));
            }
            fftwf_complex& c = b.spec[size_t(y) * hw + x];
            c[0] *= float(g);
            c[1] *= float(g);
        }
    }
    b.inverse();
    auto o = copyOf(in);
    o->im.clear();
    bool keepMean = lowCutPx <= 0;
#pragma omp parallel for
    for (long long i = 0; i < (long long)o->px.size(); ++i) o->px[i] = b.real[i] + (keepMean ? float(mean) : 0.f);
    return o;
}

ImagePtr sobel(const ImageData& in) {
    auto o = copyOf(in);
    o->im.clear();
    const int w = in.width, h = in.height;
    auto P = [&](int x, int y) { return in.px[size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)]; };
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float gx = -P(x - 1, y - 1) - 2 * P(x - 1, y) - P(x - 1, y + 1) + P(x + 1, y - 1) + 2 * P(x + 1, y) + P(x + 1, y + 1);
            float gy = -P(x - 1, y - 1) - 2 * P(x, y - 1) - P(x + 1, y - 1) + P(x - 1, y + 1) + 2 * P(x, y + 1) + P(x + 1, y + 1);
            o->px[size_t(y) * w + x] = std::sqrt(gx * gx + gy * gy);
        }
    return o;
}

ImagePtr laplacian(const ImageData& in, double sigma) {
    auto s = sigma > 0 ? gaussian(in, sigma) : copyOf(in);
    auto o = copyOf(in);
    o->im.clear();
    const int w = in.width, h = in.height;
    auto P = [&](int x, int y) { return s->px[size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)]; };
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            o->px[size_t(y) * w + x] = -(P(x - 1, y) + P(x + 1, y) + P(x, y - 1) + P(x, y + 1) - 4 * P(x, y));
    return o;
}

// ---------------------------------------------------------------- geometry
template <typename F>
static ImagePtr remap(const ImageData& in, int w, int h, F src) {
    auto o = like(in, w, h);
    if (in.isComplex()) o->im.resize(o->px.size());
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            auto [sx, sy] = src(x, y);
            size_t si = size_t(sy) * in.width + sx;
            o->px[size_t(y) * w + x] = in.px[si];
            if (!o->im.empty()) o->im[size_t(y) * w + x] = in.im[si];
        }
    return o;
}

ImagePtr rotate90(const ImageData& in, bool cw) {
    const int W = in.width, H = in.height;
    auto o = cw ? remap(in, H, W, [&](int x, int y) { return std::pair<int, int>(y, H - 1 - x); })
                : remap(in, H, W, [&](int x, int y) { return std::pair<int, int>(W - 1 - y, x); });
    std::swap(o->scaleX, o->scaleY);
    return o;
}

ImagePtr rotate180(const ImageData& in) {
    const int W = in.width, H = in.height;
    return remap(in, W, H, [&](int x, int y) { return std::pair<int, int>(W - 1 - x, H - 1 - y); });
}

ImagePtr flip(const ImageData& in, bool horizontal) {
    const int W = in.width, H = in.height;
    if (horizontal) return remap(in, W, H, [&](int x, int y) { return std::pair<int, int>(W - 1 - x, y); });
    return remap(in, W, H, [&](int x, int y) { return std::pair<int, int>(x, H - 1 - y); });
}

ImagePtr bin(const ImageData& in, int f) {
    f = std::max(1, f);
    const int w = in.width / f, h = in.height / f;
    if (w < 1 || h < 1) return nullptr;
    auto o = like(in, w, h);
    o->scaleX = in.scaleX * f;
    o->scaleY = in.scaleY * f;
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double acc = 0;
            for (int dy = 0; dy < f; ++dy)
                for (int dx = 0; dx < f; ++dx) acc += in.px[size_t(y * f + dy) * in.width + x * f + dx];
            o->px[size_t(y) * w + x] = float(acc);
        }
    return o;
}

// ---------------------------------------------------------------- maths
template <typename F>
static ImagePtr pointwise(const ImageData& in, F f) {
    auto o = copyOf(in);
    o->im.clear();
#pragma omp parallel for
    for (long long i = 0; i < (long long)o->px.size(); ++i) o->px[i] = f(in.px[i]);
    return o;
}

ImagePtr invert(const ImageData& in) {
    auto s = stats(in);
    float t = float(s.max + s.min);
    return pointwise(in, [t](float v) { return t - v; });
}

ImagePtr normalize(const ImageData& in) {
    auto s = stats(in);
    float lo = float(s.min), k = s.max > s.min ? float(1.0 / (s.max - s.min)) : 1.f;
    return pointwise(in, [=](float v) { return (v - lo) * k; });
}

ImagePtr logImage(const ImageData& in) {
    auto s = stats(in);
    float lo = float(s.min);
    return pointwise(in, [=](float v) { return std::log1p(std::max(0.f, v - lo)); });
}

ImagePtr complexPart(const ImageData& in, int which) {
    auto o = copyOf(in);
    o->im.clear();
    if (!in.isComplex()) return o;
#pragma omp parallel for
    for (long long i = 0; i < (long long)o->px.size(); ++i) {
        float re = in.px[i], im = in.im[i];
        switch (which) {
            case 0: o->px[i] = std::hypot(re, im); break;
            case 1: o->px[i] = std::atan2(im, re); break;
            case 2: o->px[i] = re; break;
            default: o->px[i] = im; break;
        }
    }
    return o;
}

ImagePtr arithmetic(const ImageData& a, const ImageData& b, MathOp op) {
    if (a.width != b.width || a.height != b.height) return nullptr;
    auto o = copyOf(a);
    o->im.clear();
#pragma omp parallel for
    for (long long i = 0; i < (long long)o->px.size(); ++i) {
        float x = a.px[i], y = b.px[i];
        switch (op) {
            case MathOp::Add: o->px[i] = x + y; break;
            case MathOp::Subtract: o->px[i] = x - y; break;
            case MathOp::Multiply: o->px[i] = x * y; break;
            case MathOp::Divide: o->px[i] = y != 0 ? x / y : 0.f; break;
            case MathOp::Average: o->px[i] = 0.5f * (x + y); break;
        }
    }
    return o;
}

std::vector<double> lineProfile(const ImageData& img, double x0, double y0, double x1, double y1, int width) {
    std::vector<double> out;
    double len = std::hypot(x1 - x0, y1 - y0);
    int n = std::max(2, int(std::round(len)) + 1);
    double ux = (x1 - x0) / std::max(1e-9, len), uy = (y1 - y0) / std::max(1e-9, len);
    double nx = -uy, ny = ux;
    width = std::max(1, width);
    out.resize(n);
    auto sample = [&](double x, double y) -> double {  // bilinear
        x = std::clamp(x, 0.0, img.width - 1.0);
        y = std::clamp(y, 0.0, img.height - 1.0);
        int ix = std::min(int(x), img.width - 2 < 0 ? 0 : img.width - 2), iy = std::min(int(y), img.height - 2 < 0 ? 0 : img.height - 2);
        double fx = x - ix, fy = y - iy;
        int ix1 = std::min(ix + 1, img.width - 1), iy1 = std::min(iy + 1, img.height - 1);
        return (1 - fx) * (1 - fy) * img.at(ix, iy) + fx * (1 - fy) * img.at(ix1, iy) + (1 - fx) * fy * img.at(ix, iy1) + fx * fy * img.at(ix1, iy1);
    };
    for (int i = 0; i < n; ++i) {
        double t = len * i / (n - 1);
        double acc = 0;
        for (int k = 0; k < width; ++k) {
            double o = k - (width - 1) / 2.0;
            acc += sample(x0 + ux * t + nx * o, y0 + uy * t + ny * o);
        }
        out[i] = acc / width;
    }
    return out;
}

QImage colorWheel(const ImageData& c, double magClip) {
    QImage img(c.width, c.height, QImage::Format_RGB32);
    if (!c.isComplex()) return img;
    if (magClip <= 0) {
        // 99.5th percentile of magnitude
        auto mag = complexPart(c, 0);
        magClip = autoLevels(*mag, 0.0, 99.5).second;
    }
#pragma omp parallel for
    for (int y = 0; y < c.height; ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < c.width; ++x) {
            size_t i = size_t(y) * c.width + x;
            double re = c.px[i], im = c.im[i];
            double h = (std::atan2(im, re) + M_PI) / (2 * M_PI);
            double v = std::min(1.0, std::hypot(re, im) / magClip);
            line[x] = QColor::fromHsvF(float(h), 1.0f, float(v)).rgb();
        }
    }
    return img;
}

}  // namespace Proc

// ============================================================================
// Extra tools
// ============================================================================
namespace Proc {

static void boxSum(const std::vector<float>& src, std::vector<float>& dst, int w, int h, int r) {
    // separable box *mean* with clamped edges, O(1) per pixel
    std::vector<float> tmp(src.size());
    const float k = 1.f / float(2 * r + 1);
#pragma omp parallel for
    for (int y = 0; y < h; ++y) {
        const float* s = src.data() + size_t(y) * w;
        float* t = tmp.data() + size_t(y) * w;
        double acc = 0;
        for (int i = -r; i <= r; ++i) acc += s[std::clamp(i, 0, w - 1)];
        for (int x = 0; x < w; ++x) {
            t[x] = float(acc) * k;
            acc += s[std::min(x + r + 1, w - 1)] - s[std::max(x - r, 0)];
        }
    }
    dst.resize(src.size());
#pragma omp parallel for
    for (int x = 0; x < w; ++x) {
        double acc = 0;
        for (int i = -r; i <= r; ++i) acc += tmp[size_t(std::clamp(i, 0, h - 1)) * w + x];
        for (int y = 0; y < h; ++y) {
            dst[size_t(y) * w + x] = float(acc) * k;
            acc += tmp[size_t(std::min(y + r + 1, h - 1)) * w + x] - tmp[size_t(std::max(y - r, 0)) * w + x];
        }
    }
}

// Robust noise estimate (MAD of the discrete Laplacian, Immerkaer-style)
static double noiseSigma(const ImageData& in) {
    const int w = in.width, h = in.height;
    if (w < 3 || h < 3) return 1;
    std::vector<float> v;
    v.reserve(size_t(w / 2) * (h / 2));
    for (int y = 1; y < h - 1; y += 2)
        for (int x = 1; x < w - 1; x += 2) {
            float l = in.at(x - 1, y) + in.at(x + 1, y) + in.at(x, y - 1) + in.at(x, y + 1) - 4 * in.at(x, y);
            v.push_back(std::fabs(l));
        }
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return std::max(1e-12, v[v.size() / 2] / 0.6745 / std::sqrt(20.0));
}

ImagePtr nonLocalMeans(const ImageData& in, double strength, int pr, int sr) {
    // Fast NLM: loop over search offsets, box-filter squared differences.
    const int w = in.width, h = in.height;
    const double sigma = noiseSigma(in);
    const double hh = std::max(1e-12, strength * sigma);
    const float inv = float(1.0 / (hh * hh));
    std::vector<float> acc(in.count(), 0.f), wsum(in.count(), 0.f), wmax(in.count(), 0.f), diff(in.count()), box;
    const float s2 = float(2 * sigma * sigma);
    for (int dy = -sr; dy <= sr; ++dy)
        for (int dx = -sr; dx <= sr; ++dx) {
            if (dx == 0 && dy == 0) continue;
#pragma omp parallel for
            for (int y = 0; y < h; ++y) {
                int yy = std::clamp(y + dy, 0, h - 1);
                for (int x = 0; x < w; ++x) {
                    float d = in.px[size_t(y) * w + x] - in.px[size_t(yy) * w + std::clamp(x + dx, 0, w - 1)];
                    diff[size_t(y) * w + x] = d * d;
                }
            }
            boxSum(diff, box, w, h, pr);
#pragma omp parallel for
            for (int y = 0; y < h; ++y) {
                int yy = std::clamp(y + dy, 0, h - 1);
                for (int x = 0; x < w; ++x) {
                    size_t i = size_t(y) * w + x;
                    float wt = std::exp(-std::max(box[i] - s2, 0.f) * inv);
                    acc[i] += wt * in.px[size_t(yy) * w + std::clamp(x + dx, 0, w - 1)];
                    wsum[i] += wt;
                    wmax[i] = std::max(wmax[i], wt);
                }
            }
        }
    auto o = copyOf(in);
    o->im.clear();
#pragma omp parallel for
    for (long long i = 0; i < (long long)o->px.size(); ++i) {
        float wc = wmax[i] > 0 ? wmax[i] : 1.f;  // weight of the centre pixel
        o->px[i] = (acc[i] + wc * in.px[i]) / (wsum[i] + wc);
    }
    return o;
}

ImagePtr bilateral(const ImageData& in, double ss, double sr) {
    const int w = in.width, h = in.height;
    const int r = std::max(1, int(std::ceil(2 * ss)));
    const double rangeSigma = std::max(1e-12, sr * stats(in).stddev);
    std::vector<float> ks((2 * r + 1) * (2 * r + 1));
    for (int dy = -r; dy <= r; ++dy)
        for (int dx = -r; dx <= r; ++dx) ks[(dy + r) * (2 * r + 1) + dx + r] = float(std::exp(-(dx * dx + dy * dy) / (2 * ss * ss)));
    const float ir = float(1.0 / (2 * rangeSigma * rangeSigma));
    auto o = copyOf(in);
    o->im.clear();
#pragma omp parallel for schedule(dynamic, 8)
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float c = in.px[size_t(y) * w + x];
            double a = 0, ws = 0;
            for (int dy = -r; dy <= r; ++dy) {
                const float* row = in.px.data() + size_t(std::clamp(y + dy, 0, h - 1)) * w;
                for (int dx = -r; dx <= r; ++dx) {
                    float v = row[std::clamp(x + dx, 0, w - 1)];
                    float d = v - c;
                    double wt = ks[(dy + r) * (2 * r + 1) + dx + r] * std::exp(-d * d * ir);
                    a += wt * v;
                    ws += wt;
                }
            }
            o->px[size_t(y) * w + x] = float(a / ws);
        }
    return o;
}

ImagePtr anisotropicDiffusion(const ImageData& in, int iters, double kappaRel) {
    // Perona–Malik, exponential conductance; kappa relative to noise sigma
    const int w = in.width, h = in.height;
    std::vector<float> u = in.px, nu(u.size());
    const double k = std::max(1e-12, kappaRel * noiseSigma(in) * 3);
    const float ik2 = float(1.0 / (k * k));
    const float lambda = 0.2f;
    for (int it = 0; it < iters; ++it) {
#pragma omp parallel for
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                size_t i = size_t(y) * w + x;
                float c = u[i];
                float n = u[size_t(std::max(y - 1, 0)) * w + x] - c, s = u[size_t(std::min(y + 1, h - 1)) * w + x] - c;
                float e = u[size_t(y) * w + std::min(x + 1, w - 1)] - c, wv = u[size_t(y) * w + std::max(x - 1, 0)] - c;
                nu[i] = c + lambda * (std::exp(-n * n * ik2) * n + std::exp(-s * s * ik2) * s + std::exp(-e * e * ik2) * e + std::exp(-wv * wv * ik2) * wv);
            }
        std::swap(u, nu);
    }
    auto o = copyOf(in);
    o->im.clear();
    o->px = std::move(u);
    return o;
}

ImagePtr wiener(const ImageData& in, int r) {
    std::vector<float> mean, sq(in.count()), mean2;
    boxSum(in.px, mean, in.width, in.height, r);
#pragma omp parallel for
    for (long long i = 0; i < (long long)sq.size(); ++i) sq[i] = in.px[i] * in.px[i];
    boxSum(sq, mean2, in.width, in.height, r);
    double noise = 0;
#pragma omp parallel for reduction(+ : noise)
    for (long long i = 0; i < (long long)sq.size(); ++i) noise += std::max(0.f, mean2[i] - mean[i] * mean[i]);
    noise /= double(sq.size());
    auto o = copyOf(in);
    o->im.clear();
#pragma omp parallel for
    for (long long i = 0; i < (long long)sq.size(); ++i) {
        double var = std::max(0.f, mean2[i] - mean[i] * mean[i]);
        double g = var > noise ? (var - noise) / var : 0.0;
        o->px[i] = float(mean[i] + g * (in.px[i] - mean[i]));
    }
    return o;
}

ImagePtr removeOutliers(const ImageData& in, double thr, int r) {
    auto med = median(in, r);
    double sigma = noiseSigma(in);
    auto o = copyOf(in);
    o->im.clear();
    float t = float(thr * sigma);
#pragma omp parallel for
    for (long long i = 0; i < (long long)o->px.size(); ++i)
        if (std::fabs(in.px[i] - med->px[i]) > t) o->px[i] = med->px[i];
    return o;
}

ImagePtr clahe(const ImageData& in, int tiles, double clip) {
    const int w = in.width, h = in.height, B = 256;
    tiles = std::clamp(tiles, 1, 64);
    auto lv = autoLevels(in, 0.01, 99.99);
    const double lo = lv.first, k = (B - 1) / std::max(1e-30, lv.second - lv.first);
    auto bin = [&](float v) { return std::clamp(int((v - lo) * k), 0, B - 1); };
    const int tx = tiles, ty = std::max(1, int(std::round(tiles * double(h) / w)));
    std::vector<float> maps(size_t(tx) * ty * B);
#pragma omp parallel for collapse(2)
    for (int j = 0; j < ty; ++j)
        for (int i = 0; i < tx; ++i) {
            int x0 = i * w / tx, x1 = (i + 1) * w / tx, y0 = j * h / ty, y1 = (j + 1) * h / ty;
            std::vector<double> hist(B, 0);
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) hist[bin(in.px[size_t(y) * w + x])] += 1;
            double n = double(x1 - x0) * (y1 - y0);
            double limit = std::max(1.0, clip * n / B), excess = 0;
            for (double& c : hist) if (c > limit) { excess += c - limit; c = limit; }
            for (double& c : hist) c += excess / B;
            double acc = 0;
            float* m = maps.data() + (size_t(j) * tx + i) * B;
            for (int b = 0; b < B; ++b) { acc += hist[b]; m[b] = float(acc / n); }
        }
    auto o = copyOf(in);
    o->im.clear();
#pragma omp parallel for
    for (int y = 0; y < h; ++y) {
        double fy = (y + 0.5) * ty / h - 0.5;
        int j0 = std::clamp(int(std::floor(fy)), 0, ty - 1), j1 = std::min(j0 + 1, ty - 1);
        double wy = std::clamp(fy - j0, 0.0, 1.0);
        for (int x = 0; x < w; ++x) {
            double fx = (x + 0.5) * tx / w - 0.5;
            int i0 = std::clamp(int(std::floor(fx)), 0, tx - 1), i1 = std::min(i0 + 1, tx - 1);
            double wx = std::clamp(fx - i0, 0.0, 1.0);
            int b = bin(in.px[size_t(y) * w + x]);
            auto M = [&](int i, int j) { return maps[(size_t(j) * tx + i) * B + b]; };
            o->px[size_t(y) * w + x] = float((1 - wy) * ((1 - wx) * M(i0, j0) + wx * M(i1, j0)) + wy * ((1 - wx) * M(i0, j1) + wx * M(i1, j1)));
        }
    }
    return o;
}

ImagePtr equalize(const ImageData& in) {
    auto s = stats(in);
    const int B = 4096;
    auto hist = histogram(in, s.min, s.max, B);
    std::vector<double> cdf(B);
    double acc = 0, n = 0;
    for (double v : hist) n += v;
    for (int b = 0; b < B; ++b) { acc += hist[b]; cdf[b] = acc / std::max(1.0, n); }
    const double k = (B - 1) / std::max(1e-30, s.max - s.min);
    return pointwise(in, [&](float v) { return float(cdf[std::clamp(int((v - s.min) * k), 0, B - 1)]); });
}

ImagePtr scanLineCorrection(const ImageData& in, bool rows) {
    // Remove line-to-line offsets (scan noise): subtract each line's median.
    const int w = in.width, h = in.height;
    const int n = rows ? h : w, len = rows ? w : h;
    std::vector<float> med(n);
#pragma omp parallel
    {
        std::vector<float> buf(len);
#pragma omp for
        for (int k = 0; k < n; ++k) {
            for (int i = 0; i < len; ++i) buf[i] = rows ? in.px[size_t(k) * w + i] : in.px[size_t(i) * w + k];
            std::nth_element(buf.begin(), buf.begin() + len / 2, buf.end());
            med[k] = buf[len / 2];
        }
    }
    std::vector<float> sorted = med;
    std::nth_element(sorted.begin(), sorted.begin() + n / 2, sorted.end());
    float global = sorted[n / 2];
    auto o = copyOf(in);
    o->im.clear();
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) o->px[size_t(y) * w + x] = in.px[size_t(y) * w + x] - med[rows ? y : x] + global;
    return o;
}

static std::vector<float> minmaxFilter(const std::vector<float>& src, int w, int h, int r, bool isMax) {
    std::vector<float> tmp(src.size()), dst(src.size());
    auto pick = [isMax](float a, float b) { return isMax ? std::max(a, b) : std::min(a, b); };
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float v = src[size_t(y) * w + x];
            for (int d = -r; d <= r; ++d) v = pick(v, src[size_t(y) * w + std::clamp(x + d, 0, w - 1)]);
            tmp[size_t(y) * w + x] = v;
        }
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float v = tmp[size_t(y) * w + x];
            for (int d = -r; d <= r; ++d) v = pick(v, tmp[size_t(std::clamp(y + d, 0, h - 1)) * w + x]);
            dst[size_t(y) * w + x] = v;
        }
    return dst;
}

ImagePtr morphology(const ImageData& in, Morph op, int r) {
    const int w = in.width, h = in.height;
    auto o = copyOf(in);
    o->im.clear();
    switch (op) {
        case Morph::Erode: o->px = minmaxFilter(in.px, w, h, r, false); break;
        case Morph::Dilate: o->px = minmaxFilter(in.px, w, h, r, true); break;
        case Morph::Open: o->px = minmaxFilter(minmaxFilter(in.px, w, h, r, false), w, h, r, true); break;
        case Morph::Close: o->px = minmaxFilter(minmaxFilter(in.px, w, h, r, true), w, h, r, false); break;
        case Morph::TopHatWhite: {
            auto op_ = minmaxFilter(minmaxFilter(in.px, w, h, r, false), w, h, r, true);
            for (size_t i = 0; i < op_.size(); ++i) o->px[i] = in.px[i] - op_[i];
            break;
        }
        case Morph::TopHatBlack: {
            auto cl = minmaxFilter(minmaxFilter(in.px, w, h, r, true), w, h, r, false);
            for (size_t i = 0; i < cl.size(); ++i) o->px[i] = cl[i] - in.px[i];
            break;
        }
    }
    return o;
}

ImagePtr localStd(const ImageData& in, int r) {
    std::vector<float> mean, mean2, sq(in.count());
    boxSum(in.px, mean, in.width, in.height, r);
#pragma omp parallel for
    for (long long i = 0; i < (long long)sq.size(); ++i) sq[i] = in.px[i] * in.px[i];
    boxSum(sq, mean2, in.width, in.height, r);
    auto o = copyOf(in);
    o->im.clear();
#pragma omp parallel for
    for (long long i = 0; i < (long long)sq.size(); ++i) o->px[i] = std::sqrt(std::max(0.f, mean2[i] - mean[i] * mean[i]));
    return o;
}

ImagePtr thresholdPercentile(const ImageData& in, double pct) {
    auto lv = autoLevels(in, pct, pct + 1e-9);
    float t = float(lv.first);
    return pointwise(in, [t](float v) { return v >= t ? 1.f : 0.f; });
}

ImagePtr thresholdOtsu(const ImageData& in) {
    auto s = stats(in);
    const int B = 1024;
    auto h = histogram(in, s.min, s.max, B);
    double total = 0, sumAll = 0;
    for (int i = 0; i < B; ++i) { total += h[i]; sumAll += i * h[i]; }
    double wB = 0, sumB = 0, best = -1;
    int bestT = B / 2;
    for (int t = 0; t < B; ++t) {
        wB += h[t];
        if (wB == 0) continue;
        double wF = total - wB;
        if (wF == 0) break;
        sumB += t * h[t];
        double mB = sumB / wB, mF = (sumAll - sumB) / wF;
        double between = wB * wF * (mB - mF) * (mB - mF);
        if (between > best) { best = between; bestT = t; }
    }
    float thr = float(s.min + (bestT + 1) * (s.max - s.min) / B);
    return pointwise(in, [thr](float v) { return v >= thr ? 1.f : 0.f; });
}

ImagePtr braggFilter(const ImageData& in, double kSigma, double rad, double minF, bool removePeaks) {
    const int w = in.width, h = in.height, hw = w / 2 + 1;
    FftBuffers b(w, h);
    double mean = stats(in).mean;
#pragma omp parallel for
    for (long long i = 0; i < (long long)in.count(); ++i) b.real[i] = float(in.px[i] - mean);
    b.forward();
    // log power on the stored half plane
    std::vector<float> lp(size_t(h) * hw);
#pragma omp parallel for
    for (long long i = 0; i < (long long)lp.size(); ++i) lp[i] = float(std::log1p(double(b.spec[i][0]) * b.spec[i][0] + double(b.spec[i][1]) * b.spec[i][1]));
    double m = 0, m2 = 0;
    for (float v : lp) { m += v; m2 += double(v) * v; }
    m /= lp.size();
    double sd = std::sqrt(std::max(0.0, m2 / lp.size() - m * m));
    const float thr = float(m + kSigma * sd);
    // peaks: local maxima (5×5) above threshold and beyond minF from DC
    std::vector<std::pair<int, int>> peaks;  // (x, signed y)
    for (int y = 0; y < h; ++y) {
        int fy = y <= h / 2 ? y : y - h;
        for (int x = 0; x < hw; ++x) {
            float v = lp[size_t(y) * hw + x];
            if (v < thr || std::hypot(double(x), double(fy)) < minF) continue;
            bool isMax = true;
            for (int dy = -2; dy <= 2 && isMax; ++dy)
                for (int dx = -2; dx <= 2; ++dx) {
                    int xx = x + dx, yy = (y + dy + h) % h;
                    if (xx < 0 || xx >= hw || (dx == 0 && dy == 0)) continue;
                    if (lp[size_t(yy) * hw + xx] > v) { isMax = false; break; }
                }
            if (isMax) peaks.push_back({x, fy});
        }
    }
    const double s2 = 2 * (rad / 2) * (rad / 2);
#pragma omp parallel for
    for (int y = 0; y < h; ++y) {
        int fy = y <= h / 2 ? y : y - h;
        for (int x = 0; x < hw; ++x) {
            double keep = std::exp(-(x * x + fy * fy) / s2);  // DC / mean level
            for (auto [px, py] : peaks) {
                double d2 = double(x - px) * (x - px) + double(fy - py) * (fy - py);
                keep = std::max(keep, std::exp(-d2 / s2));
            }
            double g = removePeaks ? 1.0 - keep * (std::hypot(double(x), double(fy)) >= minF ? 1.0 : 0.0) : keep;
            b.spec[size_t(y) * hw + x][0] *= float(g);
            b.spec[size_t(y) * hw + x][1] *= float(g);
        }
    }
    b.inverse();
    auto o = copyOf(in);
    o->im.clear();
#pragma omp parallel for
    for (long long i = 0; i < (long long)o->px.size(); ++i) o->px[i] = b.real[i] + float(mean);
    o->properties = {{"Bragg peaks used", QString::number(peaks.size())}};
    return o;
}

ImagePtr autocorrelation(const ImageData& in) {
    const int w = in.width, h = in.height, hw = w / 2 + 1;
    FftBuffers b(w, h);
    double mean = stats(in).mean;
#pragma omp parallel for
    for (long long i = 0; i < (long long)in.count(); ++i) b.real[i] = float(in.px[i] - mean);
    b.forward();
#pragma omp parallel for
    for (long long i = 0; i < (long long)h * hw; ++i) {
        b.spec[i][0] = b.spec[i][0] * b.spec[i][0] + b.spec[i][1] * b.spec[i][1];
        b.spec[i][1] = 0;
    }
    b.inverse();
    auto o = copyOf(in);
    o->im.clear();
    float c0 = b.real[0] != 0 ? b.real[0] : 1.f;
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) o->px[size_t(y) * w + x] = b.real[size_t((y + h / 2) % h) * w + (x + w / 2) % w] / c0;
    return o;
}

static float bilinear(const ImageData& im, double x, double y, float fill) {
    if (x < 0 || y < 0 || x > im.width - 1 || y > im.height - 1) return fill;
    int x0 = std::min(int(x), im.width - 1), y0 = std::min(int(y), im.height - 1);
    int x1 = std::min(x0 + 1, im.width - 1), y1 = std::min(y0 + 1, im.height - 1);
    double fx = x - x0, fy = y - y0;
    return float((1 - fx) * (1 - fy) * im.at(x0, y0) + fx * (1 - fy) * im.at(x1, y0) + (1 - fx) * fy * im.at(x0, y1) + fx * fy * im.at(x1, y1));
}

ImagePtr rotateFree(const ImageData& in, double deg, int mode) {
    const int w = in.width, h = in.height;
    const double a = -deg * M_PI / 180, c = std::cos(a), s = std::sin(a);
    const double ac = std::fabs(c), as = std::fabs(s);
    int W = w, H = h;
    if (mode == 0) {
        // largest centred w:h rectangle that stays inside the rotated image
        const double k = std::min(w / (w * ac + h * as), h / (w * as + h * ac));
        W = std::max(1, int(std::floor(w * k)));
        H = std::max(1, int(std::floor(h * k)));
    } else if (mode == 2) {
        W = int(std::ceil(w * ac + h * as - 1e-6));
        H = int(std::ceil(w * as + h * ac - 1e-6));
    }
    const double cx = (w - 1) / 2.0, cy = (h - 1) / 2.0, ox = (W - 1) / 2.0, oy = (H - 1) / 2.0;
    float fill = float(stats(in).mean);
    auto o = like(in, W, H);
    o->im.clear();
    o->properties = in.properties;
    o->meta = in.meta;
#pragma omp parallel for
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            double dx = x - ox, dy = y - oy;
            o->px[size_t(y) * W + x] = bilinear(in, cx + c * dx - s * dy, cy + s * dx + c * dy, fill);
        }
    return o;
}

ImagePtr resize(const ImageData& in, double f) {
    int w = std::max(1, int(std::lround(in.width * f))), h = std::max(1, int(std::lround(in.height * f)));
    if (size_t(w) * h > 400000000ull) return nullptr;
    auto src = f < 1 ? gaussian(in, 0.5 / f) : nullptr;  // anti-alias when shrinking
    const ImageData& S = src ? *src : in;
    auto o = like(in, w, h);
    o->scaleX = in.scaleX / f;
    o->scaleY = in.scaleY / f;
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            o->px[size_t(y) * w + x] = bilinear(S, std::clamp((x + 0.5) / f - 0.5, 0.0, in.width - 1.0), std::clamp((y + 0.5) / f - 0.5, 0.0, in.height - 1.0), 0);
    return o;
}

ImagePtr scaleOffset(const ImageData& in, double mul, double add) {
    return pointwise(in, [=](float v) { return float(v * mul + add); });
}
ImagePtr sqrtImage(const ImageData& in) { return pointwise(in, [](float v) { return std::sqrt(std::max(0.f, v)); }); }
ImagePtr squareImage(const ImageData& in) { return pointwise(in, [](float v) { return v * v; }); }
ImagePtr absImage(const ImageData& in) { return pointwise(in, [](float v) { return std::fabs(v); }); }

ImagePtr gradientDirection(const ImageData& in, double sigma) {
    auto s = sigma > 0 ? gaussian(in, sigma) : copyOf(in);
    const int w = in.width, h = in.height;
    auto P = [&](int x, int y) { return s->px[size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)]; };
    auto o = copyOf(in);
    o->im.assign(in.count(), 0.f);
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            o->px[size_t(y) * w + x] = 0.5f * (P(x + 1, y) - P(x - 1, y));
            o->im[size_t(y) * w + x] = 0.5f * (P(x, y + 1) - P(x, y - 1));
        }
    return o;  // complex: shown as colour wheel (direction + magnitude)
}

std::vector<double> radialProfile(const ImageData& img, double cx, double cy) {
    int rmax = int(std::ceil(std::hypot(std::max(cx, img.width - cx), std::max(cy, img.height - cy))));
    std::vector<double> sum(rmax + 1, 0), cnt(rmax + 1, 0);
    for (int y = 0; y < img.height; ++y)
        for (int x = 0; x < img.width; ++x) {
            int r = int(std::lround(std::hypot(x - cx, y - cy)));
            if (r > rmax) continue;
            sum[r] += img.at(x, y);
            cnt[r] += 1;
        }
    for (int r = 0; r <= rmax; ++r) sum[r] = cnt[r] > 0 ? sum[r] / cnt[r] : 0;
    return sum;
}

}  // namespace Proc

namespace Proc {
QPointF symmetryCentre(const std::vector<float>& f, int w, int h) {
    // zero-padded to 2w×2h so the convolution does not wrap
    const int W = 2 * w, H = 2 * h, hw = W / 2 + 1;
    FftBuffers b(W, H);
    std::fill(b.real.begin(), b.real.end(), 0.f);
    for (int y = 0; y < h; ++y) std::copy_n(f.data() + size_t(y) * w, w, b.real.data() + size_t(y) * W);
    b.forward();
#pragma omp parallel for
    for (long long i = 0; i < (long long)H * hw; ++i) {
        const float re = b.spec[i][0], im = b.spec[i][1];
        b.spec[i][0] = re * re - im * im;
        b.spec[i][1] = 2 * re * im;
    }
    b.inverse();
    size_t best = 0;
    for (size_t i = 1; i < b.real.size(); ++i)
        if (b.real[i] > b.real[best]) best = i;
    int px = int(best % W), py = int(best / W);
    // sub-pixel: parabola through the neighbours
    auto at = [&](int x, int y) { return double(b.real[size_t(std::clamp(y, 0, H - 1)) * W + size_t(std::clamp(x, 0, W - 1))]); };
    auto para = [](double m, double c, double p) { double d = m - 2 * c + p; return d < 0 ? 0.5 * (m - p) / d : 0.0; };
    double sx = px + para(at(px - 1, py), at(px, py), at(px + 1, py));
    double sy = py + para(at(px, py - 1), at(px, py), at(px, py + 1));
    return {sx / 2.0, sy / 2.0};
}

ImagePtr radialWiener(const ImageData& in) {
    const int w = in.width, h = in.height, hw = w / 2 + 1;
    FftBuffers b(w, h);
    double mean = stats(in).mean;
#pragma omp parallel for
    for (long long i = 0; i < (long long)in.count(); ++i) b.real[i] = float(in.px[i] - mean);
    b.forward();
    const int R = int(std::ceil(std::hypot(w / 2.0, h / 2.0))) + 1;
    std::vector<double> ps(R, 0), cnt(R, 0);
    auto radius = [&](int x, int y) { double fy = (y <= h / 2 ? y : y - h) * double(w) / h; return int(std::lround(std::hypot(double(x), fy))); };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < hw; ++x) {
            int r = std::min(R - 1, radius(x, y));
            const fftwf_complex& c = b.spec[size_t(y) * hw + x];
            ps[r] += double(c[0]) * c[0] + double(c[1]) * c[1];
            cnt[r] += 1;
        }
    for (int r = 0; r < R; ++r) ps[r] = cnt[r] > 0 ? ps[r] / cnt[r] : 0;
    // noise floor: median of the outer 25 % of radii (white noise is flat)
    std::vector<double> outer(ps.begin() + int(R * 0.6), ps.begin() + int(R * 0.85));
    std::nth_element(outer.begin(), outer.begin() + outer.size() / 2, outer.end());
    const double noise = outer.empty() ? 0 : outer[outer.size() / 2];
    std::vector<double> W(R);
    for (int r = 0; r < R; ++r) W[r] = ps[r] > 0 ? std::max(0.0, (ps[r] - noise) / ps[r]) : 0;
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < hw; ++x) {
            double g = W[std::min(R - 1, radius(x, y))];
            b.spec[size_t(y) * hw + x][0] *= float(g);
            b.spec[size_t(y) * hw + x][1] *= float(g);
        }
    b.inverse();
    auto o = copyOf(in);
    o->im.clear();
#pragma omp parallel for
    for (long long i = 0; i < (long long)o->px.size(); ++i) o->px[i] = b.real[i] + float(mean);
    return o;
}
}  // namespace Proc
