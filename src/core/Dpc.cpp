#include "Dpc.h"
#include "Processing.h"
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace Dpc {

static double percentile(std::vector<float> v, double pct) {
    if (v.empty()) return 0;
    size_t k = size_t(std::clamp(pct / 100.0, 0.0, 1.0) * (v.size() - 1));
    std::nth_element(v.begin(), v.begin() + k, v.end());
    return v[k];
}

Fields compute(const ImageData& c, double sigma, bool use360) {
    Fields f;
    const size_t n = c.count();
    auto mk = [&](const QString& t) {
        auto o = std::make_shared<ImageData>();
        o->width = c.width;
        o->height = c.height;
        o->scaleX = c.scaleX;
        o->scaleY = c.scaleY;
        o->source = c.source;
        o->meta = c.meta;
        o->properties = c.properties;
        o->title = c.title + " — " + t;
        o->px.resize(n);
        return o;
    };
    f.mag = mk("magnitude");
    f.angle = mk("angle");
    ImageData cs, sn;
    cs.width = sn.width = c.width;
    cs.height = sn.height = c.height;
    cs.px.resize(n);
    sn.px.resize(n);
#pragma omp parallel for
    for (long long i = 0; i < (long long)n; ++i) {
        float re = c.px[i], im = c.isComplex() ? c.im[i] : 0.f;
        f.mag->px[i] = std::hypot(re, im);
        float a = std::atan2(im, re);
        cs.px[i] = std::cos(a);
        sn.px[i] = std::sin(a);
    }
    if (sigma > 0) {
        f.mag = [&] { auto g = Proc::gaussian(*f.mag, sigma); g->title = f.mag->title; g->properties = f.mag->properties; g->meta = f.mag->meta; return g; }();
        auto gc = Proc::gaussian(cs, sigma), gs = Proc::gaussian(sn, sigma);
        cs.px = std::move(gc->px);
        sn.px = std::move(gs->px);
    }
#pragma omp parallel for
    for (long long i = 0; i < (long long)n; ++i) {
        float a = std::atan2(sn.px[i], cs.px[i]) * float(180.0 / M_PI);
        if (use360 && a < 0) a += 360.f;
        f.angle->px[i] = a;
    }
    return f;
}

QColor hueColor(double a, bool use360) {
    double h = std::fmod(a + (use360 ? 0.0 : 360.0), 360.0) / 360.0;
    if (h < 0) h += 1;
    return QColor::fromHsvF(float(h), 1.f, 1.f);
}

QImage directionRgb(const ImageData& mag, const ImageData& angle, bool bright, bool /*flipY: only the wheel legend and arrows change*/) {
    QImage q(mag.width, mag.height, QImage::Format_RGB32);
    double ref = bright ? percentile(mag.px, 99) : 1.0;
    if (ref <= 0) ref = 1;
#pragma omp parallel for
    for (int y = 0; y < mag.height; ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(q.scanLine(y));
        for (int x = 0; x < mag.width; ++x) {
            size_t i = size_t(y) * mag.width + x;
            double a = angle.px[i];
            double h = std::fmod(a + 720.0, 360.0) / 360.0;
            double v = bright ? std::clamp(mag.px[i] / ref, 0.0, 1.0) : 1.0;
            line[x] = QColor::fromHsvF(float(h), 1.f, float(v)).rgb();
        }
    }
    return q;
}

std::vector<Arrow> arrowField(const ImageData& mag, const ImageData& angle, int step, bool uniform, bool flipY, double* refMag) {
    std::vector<Arrow> out;
    const int w = mag.width, h = mag.height;
    step = std::clamp(step, 1, std::max(1, std::min(w, h)));
    const int hb = h / step, wb = w / step;
    out.reserve(size_t(hb) * wb);
    std::vector<float> mags;
    for (int by = 0; by < hb; ++by)
        for (int bx = 0; bx < wb; ++bx) {
            double u = 0, v = 0;
            for (int y = by * step; y < (by + 1) * step; ++y)
                for (int x = bx * step; x < (bx + 1) * step; ++x) {
                    size_t i = size_t(y) * w + x;
                    double th = angle.px[i] * M_PI / 180.0;
                    u += mag.px[i] * std::cos(th);
                    v += mag.px[i] * std::sin(th);
                }
            u /= double(step) * step;
            v /= double(step) * step;
            // angle is measured counter-clockwise with y up; screen y points down
            double sv = flipY ? v : -v;
            if (uniform) {
                double m = std::hypot(u, sv);
                if (m > 0) { u /= m; sv /= m; }
            }
            out.push_back({float((bx + 0.5) * step), float((by + 0.5) * step), float(u), float(sv)});
            mags.push_back(float(std::hypot(u, sv)));
        }
    double ref = uniform ? 1.0 : percentile(mags, 99);
    if (refMag) *refMag = ref > 0 ? ref : 1.0;
    return out;
}

QStringList arrowStyleNames() { return {"Classic", "Slim", "Big head", "Triangle", "Swept", "Outlined", "Line (no head)"}; }

void drawArrows(QPainter& p, const std::vector<Arrow>& arrows, double ref, const ArrowParams& a, const QTransform& T) {
    if (arrows.empty()) return;
    // head geometry in multiples of the shaft width (matplotlib quiver-like)
    struct H { double hw, hl, hal; };
    static const H heads[] = {{3.5, 4, 3.5}, {2.5, 4.5, 4}, {5, 5, 4.5}, {4, 4, 4}, {4, 5, 2.5}, {3.5, 4, 3.5}, {0, 0, 0}};
    const H hd = heads[int(a.style)];
    const double scale = std::hypot(T.m11(), T.m12());  // device px per image px
    const double maxLen = a.step * a.length * scale;      // device px of the longest arrow
    const double shaft = std::max(0.5, 0.09 * maxLen * a.thickness);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const Arrow& ar : arrows) {
        double m = std::hypot(ar.u, ar.v);
        if (m <= 0) continue;
        double len = (a.proportional ? m / ref : 1.0) * maxLen;
        if (len < 0.5) continue;
        QPointF c = T.map(QPointF(ar.x, ar.y));
        double ux = ar.u / m, uy = ar.v / m;  // device direction (no rotation in T)
        QPointF dir(ux, uy), nrm(-uy, ux);
        QPointF tail = c - dir * (len / 2), tip = c + dir * (len / 2);
        double hl = std::min(hd.hl * shaft, len * 0.6), hw = hd.hw * shaft / 2, hal = std::min(hd.hal * shaft, len * 0.6);
        QPainterPath path;
        if (a.style == ArrowStyle::Line || hl <= 0) {
            QPointF b = tip;
            path.moveTo(tail + nrm * shaft / 2);
            path.lineTo(b + nrm * shaft / 2);
            path.lineTo(b - nrm * shaft / 2);
            path.lineTo(tail - nrm * shaft / 2);
            path.closeSubpath();
        } else {
            QPointF base = tip - dir * hl, axisBase = tip - dir * hal;
            path.moveTo(tail + nrm * shaft / 2);
            path.lineTo(axisBase + nrm * shaft / 2);
            path.lineTo(base + nrm * hw);
            path.lineTo(tip);
            path.lineTo(base - nrm * hw);
            path.lineTo(axisBase - nrm * shaft / 2);
            path.lineTo(tail - nrm * shaft / 2);
            path.closeSubpath();
        }
        if (a.style == ArrowStyle::Outlined) p.setPen(QPen(Qt::black, std::max(0.6, shaft * 0.35)));
        else p.setPen(Qt::NoPen);
        p.setBrush(a.color);
        p.drawPath(path);
    }
    p.restore();
}

void drawColorWheel(QPainter& p, const QRectF& r, bool bright, bool flipY, double fontPx) {
    const int N = 160;
    QImage wheel(N, N, QImage::Format_ARGB32);
    wheel.fill(Qt::transparent);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            double X = (x + 0.5) / N * 2 - 1, Y = 1 - (y + 0.5) / N * 2;
            double rr = std::hypot(X, Y);
            if (rr > 1) continue;
            double a = std::atan2(flipY ? -Y : Y, X) * 180 / M_PI;
            double h = std::fmod(a + 720, 360) / 360;
            wheel.setPixel(x, y, QColor::fromHsvF(float(h), 1.f, float(bright ? rr : 1.0)).rgba());
        }
    double d = std::min(r.width(), r.height()) * 0.62;
    QRectF wr(r.center().x() - d / 2, r.center().y() - d / 2, d, d);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(wr, wheel);
    p.setPen(QPen(QColor(255, 255, 255, 160), 1));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(wr);
    QFont f("Roboto Condensed");
    f.setPixelSize(int(std::max(8.0, fontPx)));
    f.setBold(true);
    p.setFont(f);
    for (int deg : {0, 90, 180, 270}) {
        double t = deg * M_PI / 180;
        double rad = d / 2 + fontPx * 1.1;
        QPointF pt = wr.center() + QPointF(std::cos(t) * rad, -std::sin(t) * rad * (flipY ? -1 : 1));
        QString s = QString::number(deg) + "°";
        QRectF tr(pt.x() - 30, pt.y() - fontPx, 60, fontPx * 2);
        QPainterPath path;
        QFontMetricsF fm(f);
        path.addText(pt.x() - fm.horizontalAdvance(s) / 2, pt.y() + fm.ascent() / 2 - 1, f, s);
        p.setPen(QPen(Qt::black, 2.5));
        p.drawPath(path);
        p.fillPath(path, Qt::white);
        Q_UNUSED(tr);
    }
    p.restore();
}

QImage segmentation(const ImageData& mag, const ImageData& angle, const std::vector<Segment>& segs, double opacity, bool segColor, bool use360,
                    std::vector<double>* frac) {
    QImage q(mag.width, mag.height, QImage::Format_RGB32);
    auto lv = Proc::autoLevels(mag, 0.5, 99.5);
    const double lo = lv.first, k = 1.0 / std::max(1e-30, lv.second - lv.first);
    std::vector<long long> counts(segs.size(), 0);
    const double op = std::clamp(opacity, 0.0, 1.0);
    for (int y = 0; y < mag.height; ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(q.scanLine(y));
        for (int x = 0; x < mag.width; ++x) {
            size_t i = size_t(y) * mag.width + x;
            double g = std::clamp((mag.px[i] - lo) * k, 0.0, 1.0) * 255;
            double a = angle.px[i];
            int hit = -1;
            for (size_t s = 0; s < segs.size(); ++s) {
                double l = segs[s].lo, h = segs[s].hi;
                bool in = l <= h ? (a >= l && a <= h) : (a >= l || a <= h);
                if (in) { hit = int(s); break; }
            }
            if (hit >= 0) {
                ++counts[size_t(hit)];
                QColor c = segColor ? segs[size_t(hit)].color : hueColor(a, use360);
                line[x] = qRgb(int(op * c.red() + (1 - op) * g), int(op * c.green() + (1 - op) * g), int(op * c.blue() + (1 - op) * g));
            } else {
                int v = int(g * (1 - op));
                line[x] = qRgb(v, v, v);
            }
        }
    }
    if (frac) {
        frac->assign(segs.size(), 0);
        double n = double(mag.count());
        for (size_t s = 0; s < segs.size(); ++s) (*frac)[s] = n > 0 ? counts[s] / n : 0;
    }
    return q;
}

QPair<double, double> anglePercentiles(const ImageData& angle, const QRect& r0, double lp, double hp) {
    QRect r = r0.intersected(QRect(0, 0, angle.width, angle.height));
    std::vector<float> v;
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x) v.push_back(angle.at(x, y));
    if (v.empty()) return {0, 0};
    return {percentile(v, lp), percentile(v, hp)};
}

}  // namespace Dpc
