#include "FourD.h"
#include <QFileInfo>
#include <QRegularExpression>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>
#ifdef _OPENMP
#include <omp.h>
#endif

namespace FourD {

namespace {
int threadId() {
#ifdef _OPENMP
    return omp_get_thread_num();
#else
    return 0;
#endif
}
// Calls f with a typed null pointer for the dataset's pixel type.
template <class F>
void dispatch(const Dataset& ds, F&& f) {
    if (ds.bytesPerPixel == 2) f(static_cast<const uint16_t*>(nullptr));
    else f(static_cast<const uint8_t*>(nullptr));
}
// Pattern at scan position i: the mapped file, or (compressed files) decoded into a per-thread buffer that stays
// valid until the thread's next call.
template <class T>
const T* typed(const Dataset& ds, int i) {
    if (!ds.compressed()) return reinterpret_cast<const T*>(ds.framePtr(i));
    thread_local std::vector<uint16_t> buf;
    buf.resize(size_t(ds.dpW) * ds.dpH);
    ds.decodeFrame(i, buf.data());
    return reinterpret_cast<const T*>(buf.data());  // compressed datasets are 16-bit
}
double median(std::vector<float> v) {
    if (v.empty()) return 0;
    auto m = v.begin() + v.size() / 2;
    std::nth_element(v.begin(), m, v.end());
    return *m;
}
}  // namespace

// ================================================================= dataset
bool Dataset::isFourDFile(const QString& path) {
    const QString s = QFileInfo(path).suffix().toLower();
    return s == "blo" || isMibCandidate(path) || isArinaCandidate(path);
}

Dataset::~Dataset() {
    if (m_map) m_file.unmap(m_map);
    for (size_t i = 0; i < m_files.size() && i < m_maps.size(); ++i) m_files[i]->unmap(m_maps[i]);
}

std::unique_ptr<Dataset> Dataset::open(const QString& path, QString* err) {
    if (isArinaCandidate(path)) return openArina(path, err);
    if (isMibCandidate(path)) return openMib(path, err);
    auto fail = [&](const QString& m) {
        if (err) *err = m;
        return std::unique_ptr<Dataset>();
    };
    auto d = std::make_unique<Dataset>();
    d->path = path;
    d->m_file.setFileName(path);
    if (!d->m_file.open(QIODevice::ReadOnly)) return fail("Cannot open " + path);
    const qint64 size = d->m_file.size();
    QByteArray h = d->m_file.read(qMin<qint64>(size, 1 << 16));
    if (h.size() < 0x100 || !h.startsWith("IMGBLO")) return fail("Not a NanoMegas block file (no IMGBLO header).");
    auto u16 = [&](int o) { return qFromLittleEndian<quint16>(h.constData() + o); };
    auto u32 = [&](int o) { return qFromLittleEndian<quint32>(h.constData() + o); };
    auto f64 = [&](int o) {
        quint64 v = qFromLittleEndian<quint64>(h.constData() + o);
        double x;
        std::memcpy(&x, &v, 8);
        return x;
    };
    d->format = "NanoMegas block file (.blo)";
    const qint64 off1 = u32(8), off2 = u32(12);
    const int dp = u16(0x14), nx = u16(0x18), ny = u16(0x1A);
    const double sx = f64(0x1E), sy = f64(0x26);
    const quint32 volts = u32(0x2E);
    if (dp <= 0 || nx <= 0 || ny <= 0 || off2 <= 0 || off2 >= size) return fail("Block file header is inconsistent.");
    d->dpW = d->dpH = dp;
    d->scanStepNm = sx > 0 ? sx : sy;
    d->energyKeV = volts / 1000.0;
    // acquisition notes (text after the binary header)
    if (off1 > 0xF0 && off1 <= h.size()) {
        QByteArray t = h.mid(0xF0, int(off1 - 0xF0));
        int z = t.indexOf('\0');
        if (z >= 0) t.truncate(z);
        d->notes = QString::fromLatin1(t).replace("\r", "");
    }
    auto noteValue = [&](const QString& key) -> double {
        QRegularExpression re(QRegularExpression::escape(key) + R"(\s*:\s*([-+0-9.eE]+))");
        auto m = re.match(d->notes);
        return m.hasMatch() ? m.captured(1).toDouble() : 0.0;
    };
    double calNm = noteValue("Diffraction mode calibration (1/nm/pxl)");
    if (calNm > 0) d->dpCal = calNm / 10.0;
    d->precessionDeg = d->notes.contains("Precession: Off") ? 0 : noteValue("Precession Angle (degrees)");
    d->precessionHz = noteValue("Precession Freq. (Hz)");
    d->exposureMs = noteValue("Exposure (ms)");
    // pixel depth: the frame stride that puts a 0x55AA frame marker at the start of frames 0 and 1
    auto markerAt = [&](qint64 off) {
        if (off + 2 > size) return false;
        d->m_file.seek(off);
        QByteArray m = d->m_file.read(2);
        return m.size() == 2 && uchar(m[0]) == 0xAA && uchar(m[1]) == 0x55;
    };
    d->bytesPerPixel = 0;
    for (int bpp : {2, 1, 4}) {
        qint64 stride = 6 + qint64(dp) * dp * bpp;
        if (markerAt(off2) && (size - off2 < 2 * stride || markerAt(off2 + stride))) {
            d->bytesPerPixel = bpp;
            break;
        }
    }
    if (d->bytesPerPixel == 0 || d->bytesPerPixel == 4) return fail("Unsupported block-file pixel depth.");
    d->m_stride = 6 + qint64(dp) * dp * d->bytesPerPixel;
    const qint64 avail = (size - off2) / d->m_stride;
    d->headerW = nx;
    d->headerH = ny;
    d->framesInFile = int(std::min<qint64>(avail, qint64(nx) * ny));
    d->scanW = nx;
    d->rowStride = nx;
    d->scanH = int(std::min<qint64>(ny, avail / nx));  // truncated file: keep complete rows
    if (d->scanH <= 0) return fail("Block file contains no complete scan row.");
    d->frames = d->scanW * d->scanH;
    d->m_map = d->m_file.map(0, size);
    if (!d->m_map) return fail("Cannot memory-map " + path);
    d->m_data = d->m_map + off2 + 6;
    // navigation image stored by the acquisition software (8-bit)
    if (off2 - off1 >= qint64(nx) * ny) {
        auto img = std::make_shared<ImageData>();
        img->width = d->scanW;
        img->height = d->scanH;
        img->px.resize(img->count());
        const uchar* v = d->m_map + off1;
        for (size_t i = 0; i < img->count(); ++i) img->px[i] = v[i];
        img->scaleX = img->scaleY = d->scanStepNm * 1e-9;
        img->title = "VBF (stored)";
        img->source = QFileInfo(path).fileName();
        d->storedVbf = img;
    }
    auto& P = d->properties;
    P << qMakePair(QString("§4D-STEM dataset"), QString());
    P << qMakePair(QString("Format"), d->format);
    P << qMakePair(QString("Scan"), QString("%1 × %2 positions").arg(d->scanW).arg(d->scanH));
    P << qMakePair(QString("Scan step"), QString("%1 nm").arg(d->scanStepNm, 0, 'g', 4));
    P << qMakePair(QString("Pattern size"), QString("%1 × %2 px, %3-bit").arg(d->dpW).arg(d->dpH).arg(8 * d->bytesPerPixel));
    if (d->dpCal > 0) P << qMakePair(QString("Calibration"), QString("%1 1/Å per px").arg(d->dpCal, 0, 'g', 5));
    if (d->energyKeV > 0) P << qMakePair(QString("Beam energy"), QString("%1 keV").arg(d->energyKeV));
    if (d->precessionDeg > 0) P << qMakePair(QString("Precession"), QString("%1° at %2 Hz").arg(d->precessionDeg).arg(d->precessionHz));
    if (d->exposureMs > 0) P << qMakePair(QString("Exposure"), QString("%1 ms per pattern").arg(d->exposureMs));
    if (avail < qint64(nx) * ny) P << qMakePair(QString("Note"), QString("file truncated: %1 complete patterns").arg(avail));
    P << qMakePair(QString("§Acquisition notes"), QString());
    for (const QString& line : d->notes.split('\n', Qt::SkipEmptyParts)) {
        int c = line.indexOf(':');
        if (c > 0) P << qMakePair(line.left(c).trimmed(), line.mid(c + 1).trimmed());
        else P << qMakePair(line.trimmed(), QString());
    }
    return d;
}

bool Dataset::setLayout(int w, int h, int stride, QString* err) {
    if (w <= 0 || h <= 0 || stride < w) {
        if (err) *err = "Invalid scan layout.";
        return false;
    }
    if (qint64(h - 1) * stride + w > framesInFile) {
        if (err) *err = QString("%1 × %2 (row stride %3) needs more than the %4 patterns in the file.").arg(w).arg(h).arg(stride).arg(framesInFile);
        return false;
    }
    scanW = w, scanH = h, rowStride = stride, frames = w * h;
    if (storedVbf) storedVbf->scaleX = storedVbf->scaleY = scanStepNm * 1e-9;
    return true;
}

int detectRepeatedLines(const Dataset& ds) {
    const int W = ds.scanW;
    if (W < 16 || W % 2 || ds.frames < 4 * W) return 0;
    // central 128×128 region of the pattern, every 2nd pixel
    const int c0x = ds.dpW / 4, c0y = ds.dpH / 4, cw = ds.dpW / 2, ch = ds.dpH / 2;
    auto diff = [&](int a, int b) {
        std::vector<float> A(size_t(ds.dpW) * ds.dpH), B(A.size());
        ds.frameFloat(a, A.data());
        ds.frameFloat(b, B.data());
        double d = 0, s = 0;
        for (int y = c0y; y < c0y + ch; y += 2)
            for (int x = c0x; x < c0x + cw; x += 2) {
                const size_t i = size_t(y) * ds.dpW + x;
                d += std::abs(A[i] - B[i]);
                s += A[i];
            }
        return s > 0 ? d / s : 1.0;
    };
    double dN = 0, dHalf = 0, dQuarter = 0;
    int n = 0;
    for (int k = 0; k < 40; ++k) {
        const int row = 1 + (k * 7919) % std::max(1, ds.scanH - 2);
        const int x = (k * 104729) % (W / 4);
        const int p = row * W + x;
        dN += diff(p, p + 1);
        dHalf += diff(p, p + W / 2);
        dQuarter += diff(p, p + W / 4);
        ++n;
    }
    // repeated lines: half a row away is as similar as the neighbour, a quarter row away clearly less
    return (dHalf < 1.15 * dN && dQuarter > 1.3 * dHalf) ? W / 2 : 0;
}

double dropoutFraction(const std::vector<float>& total) {
    if (total.size() < 10) return 0;
    std::vector<float> s(total);
    const double med = median(s);
    if (med <= 0) return 0;
    size_t n = 0;
    for (float v : total) n += v < 0.7 * med;
    return double(n) / total.size();
}

std::vector<uint8_t> dropoutMask(const std::vector<float>& total, int W, int H) {
    std::vector<uint8_t> m(total.size(), 0);
    if (int(total.size()) < W * H) return m;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            std::vector<float> nb;
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx) {
                    const int xx = x + dx, yy = y + dy;
                    if (xx >= 0 && yy >= 0 && xx < W && yy < H) nb.push_back(total[size_t(yy) * W + xx]);
                }
            const double med = median(nb);
            if (total[size_t(y) * W + x] < 0.7 * med) m[size_t(y) * W + x] = 1;
        }
    return m;
}

void fillMasked(std::vector<float>& img, const std::vector<uint8_t>& mask, int W, int H) {
    if (mask.size() != img.size()) return;
    const std::vector<float> src(img);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = size_t(y) * W + x;
            if (!mask[i]) continue;
            std::vector<float> nb;
            for (int r = 1; r <= 4 && nb.empty(); ++r)
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                        const size_t j = size_t(yy) * W + xx;
                        if (!mask[j]) nb.push_back(src[j]);
                    }
            if (!nb.empty()) img[i] = float(median(nb));
        }
}

void Dataset::frameFloat(int i, float* out) const {
    const size_t n = size_t(dpW) * dpH;
    if (compressed()) {
        thread_local std::vector<uint16_t> buf;
        buf.resize(n);
        decodeFrame(i, buf.data());
        for (size_t k = 0; k < n; ++k) out[k] = buf[k];
        return;
    }
    if (bytesPerPixel == 2) {
        const uint16_t* p = typed<uint16_t>(*this, i);
        for (size_t k = 0; k < n; ++k) out[k] = p[k];
    } else {
        const uint8_t* p = typed<uint8_t>(*this, i);
        for (size_t k = 0; k < n; ++k) out[k] = p[k];
    }
}

QImage readThumbnail(const QString& path) {
    if (Dataset::isArinaCandidate(path) || Dataset::isMibCandidate(path)) return QImage();  // no navigation image stored
    auto ds = Dataset::open(path, nullptr);
    if (!ds || !ds->storedVbf) return QImage();
    const ImageData& v = *ds->storedVbf;
    QImage img(v.width, v.height, QImage::Format_Grayscale8);
    float lo = 255, hi = 0;
    for (float x : v.px) lo = std::min(lo, x), hi = std::max(hi, x);
    for (int y = 0; y < v.height; ++y)
        for (int x = 0; x < v.width; ++x)
            img.scanLine(y)[x] = uchar(std::clamp((v.at(x, y) - lo) / std::max(1.f, hi - lo) * 255.f, 0.f, 255.f));
    return img;
}

double Dataset::wavelengthA() const {
    const double V = (energyKeV > 0 ? energyKeV : 200) * 1000.0;
    return 12.2643 / std::sqrt(V * (1 + 0.97848e-6 * V));
}

// ================================================================= statistics / bad pixels
void findBadPixels(const std::vector<float>& mean, int w, int h, std::vector<uint8_t>& bad, std::vector<BadFix>& fixes) {
    bad.assign(size_t(w) * h, 0);
    fixes.clear();
    // rows / columns (chip edges of hybrid-pixel detectors)
    std::vector<float> rowMed(static_cast<size_t>(h)), colMed(static_cast<size_t>(w));
    for (int y = 0; y < h; ++y) rowMed[size_t(y)] = float(median(std::vector<float>(mean.begin() + size_t(y) * w, mean.begin() + size_t(y + 1) * w)));
    for (int x = 0; x < w; ++x) {
        std::vector<float> c(static_cast<size_t>(h));
        for (int y = 0; y < h; ++y) c[size_t(y)] = mean[size_t(y) * w + x];
        colMed[size_t(x)] = float(median(c));
    }
    auto lineBad = [](const std::vector<float>& m, int i) {
        const int n = int(m.size());
        double s = 0;
        int k = 0;
        for (int d : {-4, -3, 3, 4})
            if (i + d >= 0 && i + d < n) s += m[size_t(i + d)], ++k;
        if (k == 0 || s <= 0) return false;
        const double r = m[size_t(i)] / (s / k);
        return r > 1.3 || r < 0.7;
    };
    for (int y = 0; y < h; ++y)
        if (lineBad(rowMed, y))
            for (int x = 0; x < w; ++x) bad[size_t(y) * w + x] = 1;
    for (int x = 0; x < w; ++x)
        if (lineBad(colMed, x))
            for (int y = 0; y < h; ++y) bad[size_t(y) * w + x] = 1;
    // isolated dead / hot pixels
    for (int y = 1; y < h - 1; ++y)
        for (int x = 1; x < w - 1; ++x) {
            const size_t i = size_t(y) * w + x;
            if (bad[i]) continue;
            float nb[8];
            int k = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (dx || dy) {
                        const size_t j = size_t(y + dy) * w + x + dx;
                        if (!bad[j]) nb[k++] = mean[j];
                    }
            if (k < 3) continue;
            std::nth_element(nb, nb + k / 2, nb + k);
            const double med = nb[k / 2];
            if (med <= 0) continue;
            const double r = mean[i] / med;
            if (r < 0.3 || r > 5) bad[i] = 2;
        }
    // replacement neighbours (good pixels in the smallest square ring that has some)
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * w + x;
            if (!bad[i]) continue;
            BadFix f;
            f.idx = int(i);
            for (int r = 2; r <= 6 && f.nbrs.empty(); ++r)
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                        const size_t j = size_t(yy) * w + xx;
                        if (!bad[j]) f.nbrs.push_back(int(j));
                    }
            if (!f.nbrs.empty()) fixes.push_back(std::move(f));
        }
}

void applyFixes(float* dp, const std::vector<BadFix>& fixes) {
    for (const auto& f : fixes) {
        double s = 0;
        for (int j : f.nbrs) s += dp[j];
        dp[f.idx] = float(s / f.nbrs.size());
    }
}

void findCentralDisk(const std::vector<float>& dp, int w, int h, double* cx, double* cy, double* radius) {
    // brightest 5×5 box (robust to single hot pixels)
    double best = -1;
    int bx = w / 2, by = h / 2;
    for (int y = 2; y < h - 2; y += 1)
        for (int x = 2; x < w - 2; x += 1) {
            double s = 0;
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx) s += dp[size_t(y + dy) * w + x + dx];
            if (s > best) best = s, bx = x, by = y;
        }
    const double peak = best / 25.0;
    const double bg = median(dp);
    const double T = 0.5 * (peak + bg);
    // flood fill above T from the maximum
    std::vector<uint8_t> seen(size_t(w) * h, 0);
    std::vector<int> stack{by * w + bx};
    seen[size_t(by) * w + bx] = 1;
    double sw = 0, sx = 0, sy = 0;
    int area = 0;
    while (!stack.empty() && area < w * h / 4) {
        int i = stack.back();
        stack.pop_back();
        const int x = i % w, y = i / w;
        const double v = dp[size_t(i)] - bg;
        sw += v, sx += v * x, sy += v * y, ++area;
        const int nb[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (auto& d : nb) {
            const int xx = x + d[0], yy = y + d[1];
            if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
            const size_t j = size_t(yy) * w + xx;
            if (!seen[j] && dp[j] >= T) seen[j] = 1, stack.push_back(int(j));
        }
    }
    *cx = sw > 0 ? sx / sw : bx;
    *cy = sw > 0 ? sy / sw : by;
    *radius = std::max(2.0, std::sqrt(area / M_PI));
}

Stats computeStats(const Dataset& ds, Job* job) {
    Stats st;
    const int N = ds.frames;
    const size_t P = size_t(ds.dpW) * ds.dpH;
    std::vector<double> sum(P, 0.0);
    std::vector<float> mx(P, 0.f);
    st.total.assign(size_t(N), 0.f);
    std::atomic<int> done{0};
    dispatch(ds, [&](auto tag) {
        using T = std::remove_cv_t<std::remove_pointer_t<decltype(tag)>>;
#pragma omp parallel
        {
            std::vector<double> ls(P, 0.0);
            std::vector<T> lm(P, 0);
#pragma omp for schedule(dynamic, 32)
            for (int i = 0; i < N; ++i) {
                if (job && job->cancel) continue;
                const T* p = typed<T>(ds, i);
                double s = 0;
                for (size_t k = 0; k < P; ++k) {
                    const T v = p[k];
                    ls[k] += v;
                    s += v;
                    if (v > lm[k]) lm[k] = v;
                }
                st.total[size_t(i)] = float(s);
                const int d = ++done;
                if (job && threadId() == 0) job->progress = double(d) / N;
            }
#pragma omp critical
            for (size_t k = 0; k < P; ++k) {
                sum[k] += ls[k];
                if (lm[k] > mx[k]) mx[k] = lm[k];
            }
        }
    });
    st.mean.resize(P);
    for (size_t k = 0; k < P; ++k) st.mean[k] = float(sum[k] / std::max(1, N));
    if (ds.detectorMask.size() == P)  // excluded detector pixels: zero → flagged as dead and repaired
        for (size_t k = 0; k < P; ++k)
            if (ds.detectorMask[k]) st.mean[k] = 0, mx[k] = 0;
    st.max = std::move(mx);
    findBadPixels(st.mean, ds.dpW, ds.dpH, st.bad, st.fixes);
    applyFixes(st.mean.data(), st.fixes);
    applyFixes(st.max.data(), st.fixes);
    findCentralDisk(st.mean, ds.dpW, ds.dpH, &st.cx, &st.cy, &st.bfRadius);
    // correct the per-position totals for the replaced pixels is unnecessary (constant offset pattern)
    if (job) job->progress = 1;
    return st;
}

std::vector<float> meanPattern(const Dataset& ds, const std::vector<int>& positions, const std::vector<BadFix>& fixes, Job* job) {
    const size_t P = size_t(ds.dpW) * ds.dpH;
    std::vector<double> sum(P, 0.0);
    const int n = int(positions.size());
    dispatch(ds, [&](auto tag) {
        using T = std::remove_cv_t<std::remove_pointer_t<decltype(tag)>>;
#pragma omp parallel
        {
            std::vector<double> ls(P, 0.0);
#pragma omp for schedule(dynamic, 16)
            for (int k = 0; k < n; ++k) {
                if (job && job->cancel) continue;
                const T* p = typed<T>(ds, positions[size_t(k)]);
                for (size_t q = 0; q < P; ++q) ls[q] += p[q];
                if (job && threadId() == 0) job->progress = double(k + 1) / n;
            }
#pragma omp critical
            for (size_t q = 0; q < P; ++q) sum[q] += ls[q];
        }
    });
    std::vector<float> out(P);
    for (size_t q = 0; q < P; ++q) out[q] = float(sum[q] / std::max(1, n));
    applyFixes(out.data(), fixes);
    return out;
}

// ================================================================= virtual detectors
std::vector<int> maskPixels(int w, int h, const std::vector<Shape>& shapes, const std::vector<uint8_t>& bad) {
    std::vector<uint8_t> m(size_t(w) * h, 0);
    for (const Shape& s : shapes) {
        const int x0 = std::max(0, int(std::floor(s.cx - s.rOut))), x1 = std::min(w - 1, int(std::ceil(s.cx + s.rOut)));
        const int y0 = std::max(0, int(std::floor(s.cy - s.rOut))), y1 = std::min(h - 1, int(std::ceil(s.cy + s.rOut)));
        const double ro2 = s.rOut * s.rOut, ri2 = s.rIn > 0 ? s.rIn * s.rIn : -1;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const double d2 = (x - s.cx) * (x - s.cx) + (y - s.cy) * (y - s.cy);
                if (d2 <= ro2 && d2 >= ri2) m[size_t(y) * w + x] = 1;
            }
    }
    std::vector<int> idx;
    for (size_t i = 0; i < m.size(); ++i)
        if (m[i] && (bad.empty() || !bad[i])) idx.push_back(int(i));
    return idx;
}

std::vector<float> virtualImage(const Dataset& ds, const std::vector<int>& pixels, Job* job) {
    const int N = ds.frames;
    std::vector<float> out(size_t(N), 0.f);
    if (pixels.empty()) return out;
    std::atomic<int> done{0};
    dispatch(ds, [&](auto tag) {
        using T = std::remove_cv_t<std::remove_pointer_t<decltype(tag)>>;
#pragma omp parallel for schedule(dynamic, 64)
        for (int i = 0; i < N; ++i) {
            if (job && job->cancel) continue;
            const T* p = typed<T>(ds, i);
            double s = 0;
            for (int k : pixels) s += p[k];
            out[size_t(i)] = float(s);
            const int d = ++done;
            if (job && (d & 255) == 0) job->progress = double(d) / N;
        }
    });
    if (job) job->progress = 1;
    return out;
}

void comImages(const Dataset& ds, const std::vector<int>& pixels, std::vector<float>& comX, std::vector<float>& comY, Job* job) {
    const int N = ds.frames, w = ds.dpW;
    comX.assign(size_t(N), 0.f);
    comY.assign(size_t(N), 0.f);
    if (pixels.empty()) return;
    dispatch(ds, [&](auto tag) {
        using T = std::remove_cv_t<std::remove_pointer_t<decltype(tag)>>;
#pragma omp parallel for schedule(dynamic, 64)
        for (int i = 0; i < N; ++i) {
            if (job && job->cancel) continue;
            const T* p = typed<T>(ds, i);
            double s = 0, sx = 0, sy = 0;
            for (int k : pixels) {
                const double v = p[k];
                s += v, sx += v * (k % w), sy += v * (k / w);
            }
            comX[size_t(i)] = s > 0 ? float(sx / s) : 0.f;
            comY[size_t(i)] = s > 0 ? float(sy / s) : 0.f;
            if (job && threadId() == 0) job->progress = double(i + 1) / N;
        }
    });
}

// ================================================================= Bragg peaks
std::vector<Peak> findPeaks(const float* dp, int w, int h, const PeakParams& p) {
    const int b = (w < 256 || h < 256) ? 1 : std::max(1, p.bin);  // small patterns (e.g. 96² ARINA): full resolution
    const int bw = w / b, bh = h / b;
    std::vector<float> B(size_t(bw) * bh, 0.f);
    for (int y = 0; y < bh * b; ++y) {
        const float* row = dp + size_t(y) * w;
        float* br = B.data() + size_t(y / b) * bw;
        for (int x = 0; x < bw * b; ++x) br[x / b] += row[x];
    }
    // Gaussian smoothing (separable)
    const int R = std::max(1, int(std::ceil(3 * p.sigma)));
    std::vector<float> k(size_t(2 * R + 1));
    double ks = 0;
    for (int i = -R; i <= R; ++i) ks += k[size_t(i + R)] = float(std::exp(-0.5 * i * i / (p.sigma * p.sigma)));
    for (auto& v : k) v = float(v / ks);
    std::vector<float> T(B.size()), S(B.size());
    for (int y = 0; y < bh; ++y)
        for (int x = 0; x < bw; ++x) {
            double s = 0;
            for (int i = -R; i <= R; ++i) s += k[size_t(i + R)] * B[size_t(y) * bw + std::clamp(x + i, 0, bw - 1)];
            T[size_t(y) * bw + x] = float(s);
        }
    for (int y = 0; y < bh; ++y)
        for (int x = 0; x < bw; ++x) {
            double s = 0;
            for (int i = -R; i <= R; ++i) s += k[size_t(i + R)] * T[size_t(std::clamp(y + i, 0, bh - 1)) * bw + x];
            S[size_t(y) * bw + x] = float(s);
        }
    // local background: box mean of the binned pattern (integral image)
    std::vector<double> I(size_t(bw + 1) * (bh + 1), 0.0);
    for (int y = 0; y < bh; ++y) {
        double row = 0;
        for (int x = 0; x < bw; ++x) {
            row += B[size_t(y) * bw + x];
            I[size_t(y + 1) * (bw + 1) + x + 1] = I[size_t(y) * (bw + 1) + x + 1] + row;
        }
    }
    const int G = std::max(2, int(std::lround(p.bgRadius)));
    auto boxMean = [&](int x, int y) {
        const int x0 = std::max(0, x - G), x1 = std::min(bw, x + G + 1), y0 = std::max(0, y - G), y1 = std::min(bh, y + G + 1);
        const double s = I[size_t(y1) * (bw + 1) + x1] - I[size_t(y0) * (bw + 1) + x1] - I[size_t(y1) * (bw + 1) + x0] + I[size_t(y0) * (bw + 1) + x0];
        return s / double((x1 - x0) * (y1 - y0));
    };
    const double noiseK = 1.0 / (2 * p.sigma * std::sqrt(M_PI));  // std reduction of a normalised 2-D Gaussian
    struct Cand {
        int x, y;
        float s, bg;
    };
    std::vector<Cand> cand;
    for (int y = 1; y < bh - 1; ++y)
        for (int x = 1; x < bw - 1; ++x) {
            const float v = S[size_t(y) * bw + x];
            bool mx = true;
            for (int dy = -1; dy <= 1 && mx; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if ((dx || dy) && S[size_t(y + dy) * bw + x + dx] > v) { mx = false; break; }
            if (!mx) continue;
            const double bg = boxMean(x, y);
            const double sig = (v - bg) / (std::sqrt(std::max(bg, 1.0) / std::max(1.0, p.countScale)) * noiseK);
            if (sig >= p.threshold) cand.push_back({x, y, float(v - bg), float(bg)});
        }
    std::sort(cand.begin(), cand.end(), [](const Cand& a, const Cand& c) { return a.s > c.s; });
    if (cand.size() > 3000) cand.resize(3000);
    std::vector<Cand> keep;
    const int sep2 = p.minSep * p.minSep;
    for (const Cand& c : cand) {
        bool ok = true;
        for (const Cand& q : keep)
            if ((q.x - c.x) * (q.x - c.x) + (q.y - c.y) * (q.y - c.y) < sep2) { ok = false; break; }
        if (ok) keep.push_back(c);
        if (int(keep.size()) >= 3 * p.maxPeaks) break;
    }
    // refine at full resolution: background-subtracted centroid + integrated intensity
    std::vector<Peak> out;
    const double rr = p.intRadius, rr2 = rr * rr;
    for (const Cand& c : keep) {
        double x = c.x * b + (b - 1) / 2.0, y = c.y * b + (b - 1) / 2.0;
        const double bg = c.bg / double(b * b);
        double Isum = 0;
        for (int it = 0; it < 3; ++it) {
            double sw = 0, sx = 0, sy = 0, si = 0;
            const int x0 = std::max(0, int(std::floor(x - rr))), x1 = std::min(w - 1, int(std::ceil(x + rr)));
            const int y0 = std::max(0, int(std::floor(y - rr))), y1 = std::min(h - 1, int(std::ceil(y + rr)));
            for (int yy = y0; yy <= y1; ++yy)
                for (int xx = x0; xx <= x1; ++xx) {
                    if ((xx - x) * (xx - x) + (yy - y) * (yy - y) > rr2) continue;
                    const double v = dp[size_t(yy) * w + xx] - bg;
                    si += v;
                    if (v > 0) sw += v, sx += v * xx, sy += v * yy;
                }
            Isum = si;
            if (sw <= 0) break;
            const double nx = sx / sw, ny = sy / sw;
            if (std::hypot(nx - x, ny - y) > 2 * b + rr) break;  // drifted away: keep the previous estimate
            x = nx, y = ny;
        }
        if (Isum <= p.minI) continue;
        out.push_back({float(x), float(y), float(Isum)});
    }
    std::sort(out.begin(), out.end(), [](const Peak& a, const Peak& c) { return a.I > c.I; });
    if (int(out.size()) > p.maxPeaks) out.resize(size_t(p.maxPeaks));
    return out;
}

PeakList findPeaksAll(const Dataset& ds, const std::vector<BadFix>& fixes, const PeakParams& p, Job* job, const std::vector<uint8_t>* mask) {
    const int N = ds.frames;
    const bool useMask = mask && int(mask->size()) == N;
    int todo = N;
    if (useMask) todo = int(std::count_if(mask->begin(), mask->end(), [](uint8_t v) { return v != 0; }));
    std::vector<std::vector<Peak>> per(static_cast<size_t>(N));
    std::atomic<int> done{0};
#pragma omp parallel
    {
        std::vector<float> buf(size_t(ds.dpW) * ds.dpH);
#pragma omp for schedule(dynamic, 16)
        for (int i = 0; i < N; ++i) {
            if (job && job->cancel) continue;
            if (useMask && !(*mask)[size_t(i)]) continue;
            ds.frameFloat(i, buf.data());
            applyFixes(buf.data(), fixes);
            per[size_t(i)] = findPeaks(buf.data(), ds.dpW, ds.dpH, p);
            const int d = ++done;
            if (job && threadId() == 0) job->progress = double(d) / std::max(1, todo);
        }
    }
    PeakList pl;
    if (job && job->cancel) return pl;
    pl.start.resize(size_t(N) + 1);
    size_t tot = 0;
    for (int i = 0; i < N; ++i) pl.start[size_t(i)] = uint32_t(tot), tot += per[size_t(i)].size();
    pl.start[size_t(N)] = uint32_t(tot);
    pl.peaks.reserve(tot);
    for (auto& v : per) pl.peaks.insert(pl.peaks.end(), v.begin(), v.end());
    if (job) job->progress = 1;
    return pl;
}

void directBeam(const Peak* pk, int n, double gx, double gy, double radius, double* cx, double* cy) {
    double best = -1;
    *cx = gx, *cy = gy;
    for (int i = 0; i < n; ++i)
        if (std::hypot(pk[i].x - gx, pk[i].y - gy) <= radius && pk[i].I > best) best = pk[i].I, *cx = pk[i].x, *cy = pk[i].y;
}

// ================================================================= lattice
namespace {
struct LS3 {
    double A[3][3] = {}, bx[3] = {}, by[3] = {};
    void add(double h, double k, double x, double y, double w) {
        const double f[3] = {1, h, k};
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) A[i][j] += w * f[i] * f[j];
            bx[i] += w * f[i] * x;
            by[i] += w * f[i] * y;
        }
    }
    static double det3(const double M[3][3]) {
        return M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
               M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
    }
    bool solve(double ox[3], double oy[3]) const {
        const double d = det3(A);
        if (std::abs(d) < 1e-9 * (A[0][0] * A[1][1] * A[2][2] + 1e-30)) return false;
        for (int c = 0; c < 3; ++c) {
            double M[3][3], N[3][3];
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) M[i][j] = N[i][j] = A[i][j];
            for (int i = 0; i < 3; ++i) M[i][c] = bx[i], N[i][c] = by[i];
            ox[c] = det3(M) / d;
            oy[c] = det3(N) / d;
        }
        return true;
    }
};
}  // namespace

int refineLattice(const Peak* pk, int n, Lattice& L, double tolFrac, double* rms, int maxIter) {
    int matched = 0;
    double err2 = 0;
    for (int it = 0; it < maxIter; ++it) {
        const double det = L.g1x * L.g2y - L.g1y * L.g2x;
        if (std::abs(det) < 1e-9) return 0;
        const double tol = tolFrac * std::min(std::hypot(L.g1x, L.g1y), std::hypot(L.g2x, L.g2y));
        LS3 ls;
        matched = 0;
        err2 = 0;
        int hk = 0;  // spots other than the origin
        double sw = 0;
        for (int i = 0; i < n; ++i) {
            const double dx = pk[i].x - L.ox, dy = pk[i].y - L.oy;
            const double fh = (L.g2y * dx - L.g2x * dy) / det, fk = (-L.g1y * dx + L.g1x * dy) / det;
            const double h = std::round(fh), k = std::round(fk);
            const double ex = L.ox + h * L.g1x + k * L.g2x - pk[i].x, ey = L.oy + h * L.g1y + k * L.g2y - pk[i].y;
            const double e = std::hypot(ex, ey);
            if (e > tol) continue;
            const double w = std::sqrt(std::max(0.f, pk[i].I));
            ls.add(h, k, pk[i].x, pk[i].y, w);
            ++matched;
            err2 += w * e * e;
            sw += w;
            if (h != 0 || k != 0) ++hk;
        }
        if (hk < 3) return 0;
        double px[3], py[3];
        if (!ls.solve(px, py)) return 0;
        L.ox = px[0], L.g1x = px[1], L.g2x = px[2];
        L.oy = py[0], L.g1y = py[1], L.g2y = py[2];
        if (rms) *rms = sw > 0 ? std::sqrt(err2 / sw) : 0;
    }
    return matched;
}

bool findLattice(const std::vector<Peak>& peaks, double cx, double cy, Lattice* out, int* indexed) {
    if (peaks.size() < 4) return false;
    double ox, oy;
    directBeam(peaks.data(), int(peaks.size()), cx, cy, 20, &ox, &oy);
    // candidate vectors: the strongest non-central peaks
    struct V {
        double x, y, w;
    };
    std::vector<V> all;
    for (const Peak& p : peaks) {
        const double dx = p.x - ox, dy = p.y - oy;
        if (std::hypot(dx, dy) < 4) continue;
        all.push_back({dx, dy, std::sqrt(std::max(0.f, p.I))});
    }
    if (all.size() < 3) return false;
    std::vector<V> strong = all;
    std::sort(strong.begin(), strong.end(), [](const V& a, const V& b) { return a.w > b.w; });
    if (strong.size() > 20) strong.resize(20);
    std::vector<double> ws;
    for (auto& v : strong) ws.push_back(v.w);
    std::nth_element(ws.begin(), ws.begin() + ws.size() / 2, ws.end());
    const double wMed = ws[ws.size() / 2];
    std::vector<double> radii;
    for (auto& v : strong) radii.push_back(std::hypot(v.x, v.y));
    std::sort(radii.begin(), radii.end());
    const double rMax = radii[size_t(std::min<size_t>(radii.size() - 1, size_t(radii.size() * 0.8)))];
    std::sort(strong.begin(), strong.end(), [](const V& a, const V& b) { return std::hypot(a.x, a.y) < std::hypot(b.x, b.y); });
    if (strong.size() > 14) strong.resize(14);
    double bestScore = -1e30;
    Lattice best;
    for (size_t i = 0; i < strong.size(); ++i)
        for (size_t j = i + 1; j < strong.size(); ++j) {
            double ax = strong[i].x, ay = strong[i].y, bx = strong[j].x, by = strong[j].y;
            const double cr = ax * by - ay * bx;
            if (std::abs(cr) < 0.3 * std::hypot(ax, ay) * std::hypot(bx, by)) continue;
            // Lagrange–Gauss reduction
            for (int it = 0; it < 20; ++it) {
                if (bx * bx + by * by < ax * ax + ay * ay) std::swap(ax, bx), std::swap(ay, by);
                const double mu = std::round((ax * bx + ay * by) / (ax * ax + ay * ay));
                if (mu == 0) break;
                bx -= mu * ax, by -= mu * ay;
            }
            if (ax * by - ay * bx < 0) bx = -bx, by = -by;  // consistent handedness
            const double det = ax * by - ay * bx;
            const double gmin = std::min(std::hypot(ax, ay), std::hypot(bx, by));
            if (gmin < 4) continue;
            const double tol = std::max(1.5, 0.12 * gmin);
            double score = 0;
            int nIdx = 0;
            std::vector<std::pair<int, int>> hit;
            for (const V& v : all) {
                const double fh = (by * v.x - bx * v.y) / det, fk = (-ay * v.x + ax * v.y) / det;
                const double h = std::round(fh), k = std::round(fk);
                if (std::hypot(h * ax + k * bx - v.x, h * ay + k * by - v.y) <= tol) {
                    score += v.w, ++nIdx;
                    hit.push_back({int(h), int(k)});
                }
            }
            // penalise predicted spots (inside the strong-peak radius) that are not observed
            const int H = int(std::ceil(rMax / gmin)) + 1;
            int missing = 0;
            for (int h = -H; h <= H; ++h)
                for (int k = -H; k <= H; ++k) {
                    if (!h && !k) continue;
                    if (std::hypot(h * ax + k * bx, h * ay + k * by) > rMax) continue;
                    if (std::find(hit.begin(), hit.end(), std::make_pair(h, k)) == hit.end()) ++missing;
                }
            score -= 0.3 * wMed * missing;
            if (score > bestScore) {
                bestScore = score;
                best = {ox, oy, ax, ay, bx, by};
                if (indexed) *indexed = nIdx;
            }
        }
    if (!best.valid()) return false;
    double rms = 0;
    Lattice r = best;
    if (refineLattice(peaks.data(), int(peaks.size()), r, 0.15, &rms) >= 4) best = r;
    *out = best;
    return true;
}

std::vector<LatticeFit> fitLatticeAll(const PeakList& pl, const Lattice& ref, double tolFrac, int minPeaks, Job* job, const std::vector<uint8_t>* mask) {
    const int N = int(pl.start.size()) - 1;
    std::vector<LatticeFit> out(size_t(std::max(0, N)));
    const double gmin = std::min(std::hypot(ref.g1x, ref.g1y), std::hypot(ref.g2x, ref.g2y));
#pragma omp parallel for schedule(dynamic, 64)
    for (int i = 0; i < N; ++i) {
        if (job && job->cancel) continue;
        if (mask && int(mask->size()) == N && !(*mask)[size_t(i)]) continue;
        const Peak* pk = pl.at(i);
        const int n = pl.count(i);
        Lattice L = ref;
        directBeam(pk, n, ref.ox, ref.oy, 0.35 * gmin, &L.ox, &L.oy);
        double rms = 0;
        const int m = refineLattice(pk, n, L, tolFrac, &rms, 3);
        LatticeFit& f = out[size_t(i)];
        if (m >= minPeaks) {
            f = {float(L.ox), float(L.oy), float(L.g1x), float(L.g1y), float(L.g2x), float(L.g2y), uint16_t(m), float(rms)};
        }
        if (job && threadId() == 0) job->progress = double(i + 1) / N;
    }
    if (job) job->progress = 1;
    return out;
}

Lattice medianLattice(const std::vector<LatticeFit>& fits, int scanW, int scanH, const QRect& region) {
    std::vector<float> c[6];
    for (int y = 0; y < scanH; ++y)
        for (int x = 0; x < scanW; ++x) {
            if (!region.isEmpty() && !region.contains(x, y)) continue;
            const size_t i = size_t(y) * scanW + x;
            if (i >= fits.size() || fits[i].n == 0) continue;
            const LatticeFit& f = fits[i];
            const float v[6] = {f.ox, f.oy, f.g1x, f.g1y, f.g2x, f.g2y};
            for (int k = 0; k < 6; ++k) c[k].push_back(v[k]);
        }
    Lattice L;
    if (c[0].empty()) return L;
    double m[6];
    for (int k = 0; k < 6; ++k) m[k] = median(c[k]);
    L = {m[0], m[1], m[2], m[3], m[4], m[5]};
    return L;
}

double vecAngleDeg(double dx, double dy) { return std::atan2(-dy, dx) * 180 / M_PI; }

StrainMaps strain(const std::vector<LatticeFit>& fits, const Lattice& ref, double axisDeg) {
    StrainMaps s;
    const size_t N = fits.size();
    s.exx.assign(N, 0.f), s.eyy.assign(N, 0.f), s.exy.assign(N, 0.f), s.rot.assign(N, 0.f), s.dil.assign(N, 0.f);
    s.valid.assign(N, 0);
    // reference reciprocal basis, y up
    const double G0[2][2] = {{ref.g1x, ref.g2x}, {-ref.g1y, -ref.g2y}};
    const double c = std::cos(axisDeg * M_PI / 180), sn = std::sin(axisDeg * M_PI / 180);
#pragma omp parallel for schedule(static)
    for (long long ii = 0; ii < (long long)N; ++ii) {
        const size_t i = size_t(ii);
        const LatticeFit& f = fits[i];
        if (f.n == 0) continue;
        const double G[2][2] = {{f.g1x, f.g2x}, {-f.g1y, -f.g2y}};
        const double det = G[0][0] * G[1][1] - G[0][1] * G[1][0];
        if (std::abs(det) < 1e-12) continue;
        const double Gi[2][2] = {{G[1][1] / det, -G[0][1] / det}, {-G[1][0] / det, G[0][0] / det}};
        // F = (G0 G^-1)^T  (real-space deformation gradient)
        double M[2][2];
        for (int a = 0; a < 2; ++a)
            for (int b = 0; b < 2; ++b) M[a][b] = G0[a][0] * Gi[0][b] + G0[a][1] * Gi[1][b];
        const double F[2][2] = {{M[0][0], M[1][0]}, {M[0][1], M[1][1]}};
        double e[2][2] = {{F[0][0] - 1, 0.5 * (F[0][1] + F[1][0])}, {0.5 * (F[0][1] + F[1][0]), F[1][1] - 1}};
        const double rot = std::atan2(F[1][0] - F[0][1], F[0][0] + F[1][1]) * 180 / M_PI;
        // tensor in axes rotated by axisDeg: e' = R^T e R
        const double R[2][2] = {{c, -sn}, {sn, c}};
        double t[2][2] = {}, ep[2][2] = {};
        for (int a = 0; a < 2; ++a)
            for (int b = 0; b < 2; ++b)
                for (int k = 0; k < 2; ++k) t[a][b] += e[a][k] * R[k][b];
        for (int a = 0; a < 2; ++a)
            for (int b = 0; b < 2; ++b)
                for (int k = 0; k < 2; ++k) ep[a][b] += R[k][a] * t[k][b];
        s.exx[i] = float(ep[0][0]);
        s.eyy[i] = float(ep[1][1]);
        s.exy[i] = float(ep[0][1]);
        s.dil[i] = float(0.5 * (ep[0][0] + ep[1][1]));
        s.rot[i] = float(rot);
        s.valid[i] = 1;
    }
    return s;
}

}  // namespace FourD
