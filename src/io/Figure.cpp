#include "Figure.h"
#include "Export.h"
#include "core/Colormaps.h"
#include "core/Dpc.h"
#include "core/Processing.h"
#include "core/Units.h"
#include <QFile>
#include <QFontMetricsF>
#include <QPainterPath>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QTextStream>
#include <nlohmann/json.hpp>
#include <tiffio.h>
#include <cmath>
#ifdef BV_HAVE_SVG
#include <QSvgGenerator>
#endif

namespace Figure {

namespace {
struct Layout {
    int cols = 1, rows = 1;
    double font = 14, margin = 16, titleH = 0, cbW = 0, dataH = 0, panelW = 512;
    std::vector<double> imgH;  // per panel
    std::vector<QRectF> cell, image, cbar, title, data;
    QSizeF total;
};

Layout layout(const QList<Panel>& panels, const Options& o) {
    Layout L;
    const int n = panels.size();
    if (n == 0) return L;
    L.cols = o.columns > 0 ? std::min(o.columns, n) : std::min(n, 3);
    L.rows = (n + L.cols - 1) / L.cols;
    double maxW = 0;
    for (auto& p : panels) maxW = std::max(maxW, double(p.image.width()));
    L.panelW = o.panelWidth > 0 ? o.panelWidth : std::clamp(maxW, 64.0, 4096.0);
    L.font = o.fontPx > 0 ? o.fontPx : std::max(11.0, L.panelW * 0.03);
    if (o.plain) {
        L.margin = n > 1 ? L.font * 0.5 : 0;
        L.titleH = L.cbW = 0;
        L.dataH = o.dataBar ? L.font * 1.7 : 0;
    } else {
        L.margin = L.font * 1.1;
        L.titleH = o.titles ? L.font * 1.9 : 0;
        bool anyCb = false;
        for (auto& p : panels) anyCb |= p.cb.kind != ColorBar::None && !(p.cb.kind == ColorBar::Wheel && p.inset);
        L.cbW = (o.colorBar && anyCb) ? L.font * 5.2 : 0;
        L.dataH = o.dataBar ? L.font * 1.7 : 0;
    }
    // row heights = tallest image in row
    std::vector<double> rowH(size_t(L.rows), 0);
    for (int i = 0; i < n; ++i) {
        const QImage& im = panels[i].image;
        double h = im.width() > 0 ? L.panelW * im.height() / double(im.width()) : L.panelW;
        L.imgH.push_back(h);
        rowH[size_t(i / L.cols)] = std::max(rowH[size_t(i / L.cols)], h);
    }
    const double cellW = L.panelW + L.cbW;
    double y = L.margin;
    for (int r = 0; r < L.rows; ++r) {
        double x = L.margin;
        for (int c = 0; c < L.cols; ++c) {
            int i = r * L.cols + c;
            if (i >= n) break;
            QRectF cell(x, y, cellW, L.titleH + rowH[size_t(r)] + L.dataH);
            L.cell.push_back(cell);
            L.title.push_back(QRectF(x, y, L.panelW, L.titleH));
            QRectF img(x, y + L.titleH, L.panelW, L.imgH[size_t(i)]);
            L.image.push_back(img);
            L.data.push_back(QRectF(x, img.bottom(), L.panelW, L.dataH));
            L.cbar.push_back(QRectF(img.right() + L.font * 0.6, img.top(), L.cbW - L.font * 0.6, img.height()));
            x += cellW + L.margin;
        }
        y += L.titleH + rowH[size_t(r)] + L.dataH + L.margin;
    }
    L.total = QSizeF(L.margin + L.cols * (cellW + L.margin), y);
    return L;
}

QColor textColorFor(const QColor& bg) {
    if (bg.alpha() < 128) return Qt::black;
    return bg.lightness() > 128 ? Qt::black : Qt::white;
}

void drawColorBar(QPainter& p, const QRectF& r, const ColorBar& cb, double font, const QColor& fg, const Options& o) {
    QFont f("Roboto Condensed");
    f.setPixelSize(std::max(1, int(font * 0.85)));
    p.setFont(f);
    QFontMetricsF fm(f);
    if (cb.kind == ColorBar::Wheel) {
        QRectF wr(r.left(), r.top(), r.width(), r.width());
        p.fillRect(wr.adjusted(-2, -2, 2, 2), o.background.alpha() > 0 ? o.background : QColor(0, 0, 0, 0));
        Dpc::drawColorWheel(p, wr, cb.wheelBright, cb.wheelFlip, font * 0.7);
        p.setPen(fg);
        p.drawText(QRectF(r.left(), wr.bottom() + 4, r.width(), font * 3), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, cb.label);
        return;
    }
    const double barW = font * 1.1;
    QRectF bar(r.left(), r.top(), barW, r.height());
    QImage grad(1, 256, QImage::Format_RGB32);
    if (cb.kind == ColorBar::Cyclic) {
        for (int i = 0; i < 256; ++i) {
            double t = 1.0 - i / 255.0;
            double a = cb.use360 ? t * 360 : t * 360 - 180;
            grad.setPixel(0, i, Dpc::hueColor(a, cb.use360).rgb());
        }
    } else if (cb.ramp.isValid()) {
        for (int i = 0; i < 256; ++i) {
            double t = 1.0 - i / 255.0;
            grad.setPixel(0, i, qRgb(int(cb.ramp.red() * t), int(cb.ramp.green() * t), int(cb.ramp.blue() * t)));
        }
    } else {
        const unsigned char* lut = Colormaps::table(cb.colormap);
        for (int i = 0; i < 256; ++i) {
            int k = 255 - i;
            grad.setPixel(0, i, qRgb(lut[3 * k], lut[3 * k + 1], lut[3 * k + 2]));
        }
    }
    p.drawImage(bar, grad);
    p.setPen(QPen(fg, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(bar);
    double lo = cb.kind == ColorBar::Cyclic ? (cb.use360 ? 0 : -180) : cb.vmin;
    double hi = cb.kind == ColorBar::Cyclic ? (cb.use360 ? 360 : 180) : cb.vmax;
    std::vector<double> ticks;
    if (hi > lo) {
        double step = Units::niceNumber((hi - lo) / 4);
        if (cb.kind == ColorBar::Cyclic) step = 90;
        for (double v = std::ceil(lo / step) * step; v <= hi + step * 1e-6; v += step) ticks.push_back(v);
    }
    for (double v : ticks) {
        double y = bar.bottom() - (v - lo) / (hi - lo) * bar.height();
        p.drawLine(QPointF(bar.right(), y), QPointF(bar.right() + font * 0.3, y));
        QString s = QString::number(std::fabs(v) < 1e-12 ? 0.0 : v, 'g', 4);
        p.drawText(QRectF(bar.right() + font * 0.4, y - font, font * 3.2, font * 2), Qt::AlignLeft | Qt::AlignVCenter, s);
    }
    if (!cb.label.isEmpty()) {
        p.save();
        p.translate(r.right() - font * 0.1, bar.center().y());
        p.rotate(-90);
        p.drawText(QRectF(-bar.height() / 2, -font * 1.1, bar.height(), font * 1.2), Qt::AlignCenter, cb.label);
        p.restore();
    }
}
}  // namespace

QSizeF size(const QList<Panel>& panels, const Options& o) { return layout(panels, o).total; }

void paint(QPainter& p, const QList<Panel>& panels, const Options& o) {
    Layout L = layout(panels, o);
    if (panels.isEmpty()) return;
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (o.background.alpha() > 0) p.fillRect(QRectF(QPointF(0, 0), L.total), o.background);
    const QColor fg = textColorFor(o.background);
    for (int i = 0; i < panels.size(); ++i) {
        const Panel& pn = panels[i];
        const QRectF img = L.image[size_t(i)];
        if (L.titleH > 0) {
            QFont f("Roboto Condensed");
            f.setPixelSize(std::max(1, int(L.font)));
            f.setWeight(QFont::DemiBold);
            p.setFont(f);
            p.setPen(fg);
            p.drawText(L.title[size_t(i)], Qt::AlignHCenter | Qt::AlignVCenter, QFontMetricsF(f).elidedText(pn.title, Qt::ElideRight, img.width()));
        }
        // keep pixels sharp when upscaling small maps
        bool upscale = img.width() > pn.image.width() * 1.5;
        p.setRenderHint(QPainter::SmoothPixmapTransform, !upscale);
        p.drawImage(img, pn.image);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const double zoom = pn.image.width() > 0 ? img.width() / pn.image.width() : 1;
        if (pn.overlay) {
            p.save();
            p.setClipRect(img);
            QTransform T(zoom, 0, 0, zoom, img.left(), img.top());
            pn.overlay(p, T);
            p.restore();
        }
        if (o.chips && !pn.chips.isEmpty()) {
            QFont f("Roboto Condensed");
            f.setPixelSize(std::max(1, int(L.font * 0.9)));
            f.setBold(true);
            p.setFont(f);
            QFontMetricsF fm(f);
            double x = img.left() + L.font * 0.4, y = img.top() + L.font * 0.4;
            for (auto& [label, c] : pn.chips) {
                double w = fm.horizontalAdvance(label) + L.font * 0.6;
                QRectF chip(x, y, w, L.font * 1.3);
                p.setPen(QPen(QColor(255, 255, 255, 200), 1));
                p.setBrush(c);
                p.drawRoundedRect(chip, 3, 3);
                p.setPen(c.lightness() > 150 ? Qt::black : Qt::white);
                p.drawText(chip, Qt::AlignCenter, label);
                x += w + L.font * 0.25;
            }
        }
        if (o.scaleBar && pn.scaleX > 0) {
            ImageData cal;
            cal.width = pn.image.width();
            cal.height = pn.image.height();
            cal.scaleX = pn.scaleX;
            cal.reciprocal = pn.reciprocal;
            Render::scaleBar(p, img, cal, zoom, o.sbSize, o.sbCorner, o.sbFrac, o.sbText);
        }
        if (pn.cb.kind == ColorBar::Wheel && pn.inset) {
            double d = img.width() * 0.24;
            QRectF wr(img.right() - d - img.width() * 0.02, img.bottom() - d - img.width() * 0.02, d, d);
            Dpc::drawColorWheel(p, wr, pn.cb.wheelBright, pn.cb.wheelFlip, std::max(8.0, L.font * 0.6));
        }
        if (L.dataH > 0 && !pn.dataBar.isEmpty()) {
            QRectF db = L.data[size_t(i)];
            p.fillRect(db, QColor(12, 16, 22));
            QFont f("Roboto Condensed");
            f.setPixelSize(std::max(1, int(L.font * 0.75)));
            p.setFont(f);
            p.setPen(QColor(225, 232, 242));
            p.drawText(db.adjusted(L.font * 0.4, 0, -L.font * 0.4, 0), Qt::AlignVCenter | Qt::AlignLeft,
                       QFontMetricsF(f).elidedText(pn.dataBar, Qt::ElideRight, db.width() - L.font));
        }
        if (L.cbW > 0 && pn.cb.kind != ColorBar::None && !(pn.cb.kind == ColorBar::Wheel && pn.inset))
            drawColorBar(p, L.cbar[size_t(i)], pn.cb, L.font, fg, o);
    }
}

bool hasSvg() {
#ifdef BV_HAVE_SVG
    return true;
#else
    return false;
#endif
}

QStringList figureFormats() {
    QStringList f{"png", "jpg", "tif"};
    if (hasSvg()) f << "svg";
    f << "pdf";
    return f;
}

bool writeRgbTiff(const QString& path, const QImage& in, QString* err) {
    QImage img = in.convertToFormat(in.hasAlphaChannel() ? QImage::Format_RGBA8888 : QImage::Format_RGB888);
    TIFF* t = TIFFOpen(QFile::encodeName(path).constData(), "w");
    if (!t) { if (err) *err = "Could not write " + path; return false; }
    int spp = img.hasAlphaChannel() ? 4 : 3;
    TIFFSetField(t, TIFFTAG_IMAGEWIDTH, img.width());
    TIFFSetField(t, TIFFTAG_IMAGELENGTH, img.height());
    TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, spp);
    TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_LZW);
    if (spp == 4) { uint16_t ex = EXTRASAMPLE_UNASSALPHA; TIFFSetField(t, TIFFTAG_EXTRASAMPLES, 1, &ex); }
    TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(t, 0));
    for (int y = 0; y < img.height(); ++y)
        if (TIFFWriteScanline(t, const_cast<uchar*>(img.constScanLine(y)), uint32_t(y), 0) < 0) {
            TIFFClose(t);
            if (err) *err = "Write error";
            return false;
        }
    TIFFClose(t);
    return true;
}

bool save(const QString& path, const QString& fmt0, const QList<Panel>& panels, const Options& o, QString* err) {
    const QString fmt = fmt0.toLower();
    QSizeF sz = size(panels, o);
    if (sz.isEmpty()) { if (err) *err = "Nothing to export"; return false; }
    if (fmt == "pdf") {
        QPdfWriter w(path);
        w.setResolution(72);
        w.setPageSize(QPageSize(QSizeF(sz.width(), sz.height()), QPageSize::Point));
        w.setPageMargins(QMarginsF(0, 0, 0, 0));
        w.setCreator("OpenTEM");
        w.setTitle(panels.size() == 1 ? panels.first().title : QString("OpenTEM figure"));
        QPainter p(&w);
        if (!p.isActive()) { if (err) *err = "Could not write " + path; return false; }
        paint(p, panels, o);
        return true;
    }
    if (fmt == "svg") {
#ifdef BV_HAVE_SVG
        QSvgGenerator g;
        g.setFileName(path);
        g.setSize(sz.toSize());
        g.setViewBox(QRectF(QPointF(0, 0), sz));
        g.setTitle(panels.size() == 1 ? panels.first().title : QString("OpenTEM figure"));
        g.setDescription("Exported with OpenTEM");
        QPainter p(&g);
        paint(p, panels, o);
        return true;
#else
        if (err) *err = "SVG export needs the Qt SVG module (sudo apt install qt6-svg-dev, then rebuild).";
        return false;
#endif
    }
    const double s = std::max(0.25, o.rasterScale);
    QImage img(int(std::ceil(sz.width() * s)), int(std::ceil(sz.height() * s)),
               (fmt == "png" || fmt == "tif") && o.background.alpha() < 255 ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32);
    img.fill(o.background.alpha() > 0 ? o.background : QColor(0, 0, 0, 0));
    {
        QPainter p(&img);
        p.scale(s, s);
        paint(p, panels, o);
    }
    // physical resolution: 300 dpi nominal at 1×
    img.setDotsPerMeterX(int(300 / 0.0254 * s / s));
    img.setDotsPerMeterY(int(300 / 0.0254 * s / s));
    if (fmt == "tif" || fmt == "tiff") return writeRgbTiff(path, img, err);
    bool ok = (fmt == "jpg" || fmt == "jpeg") ? img.convertToFormat(QImage::Format_RGB32).save(path, "JPG", o.jpegQuality) : img.save(path, fmt.toLatin1().constData());
    if (!ok && err) *err = "Could not write " + path;
    return ok;
}

bool saveSpectrum(const QString& path, const QString& fmt, const SpectrumData& s, const QList<SpectrumMarker>& markers, const Options& o, QString* err,
                  double emax, bool logY) {
    // Render a plot into an image-sized panel with a custom overlay.
    const int W = 1400, H = 700;
    Panel pn;
    pn.image = QImage(W, H, QImage::Format_ARGB32);
    pn.image.fill(o.background.alpha() > 0 ? o.background : QColor(255, 255, 255));
    pn.title = s.title + (s.source.isEmpty() ? QString() : "  —  " + s.source);
    const QColor fg = textColorFor(o.background.alpha() > 0 ? o.background : QColor(Qt::white));
    pn.overlay = [&s, markers, emax, logY, fg, W, H](QPainter& p, const QTransform& T) {
        p.save();
        p.setTransform(T, true);
        QRectF r(90, 30, W - 120, H - 100);
        double ymax = 1;
        for (size_t i = 0; i < s.counts.size(); ++i)
            if (s.energy(int(i)) <= emax && s.energy(int(i)) >= 0.1) ymax = std::max(ymax, s.counts[i]);
        auto Y = [&](double v) {
            double t = logY ? std::log10(std::max(v, 0.5)) / std::log10(ymax * 1.5) : v / (ymax * 1.08);
            return r.bottom() - std::clamp(t, 0.0, 1.0) * r.height();
        };
        auto X = [&](double e) { return r.left() + e / emax * r.width(); };
        QFont f("Roboto Condensed");
        f.setPixelSize(20);
        p.setFont(f);
        p.setPen(QPen(fg, 1.5));
        p.drawRect(r);
        for (double e = 0; e <= emax + 1e-9; e += Units::niceNumber(emax / 10)) {
            p.drawLine(QPointF(X(e), r.bottom()), QPointF(X(e), r.bottom() + 6));
            p.drawText(QRectF(X(e) - 40, r.bottom() + 8, 80, 24), Qt::AlignHCenter, QString::number(e, 'g', 4));
        }
        p.drawText(QRectF(r.left(), H - 34, r.width(), 28), Qt::AlignHCenter, "Energy (keV)");
        p.save();
        p.translate(24, r.center().y());
        p.rotate(-90);
        p.drawText(QRectF(-r.height() / 2, -14, r.height(), 28), Qt::AlignCenter, logY ? "Counts (log)" : "Counts");
        p.restore();
        if (!logY)
            for (double v = 0; v <= ymax * 1.08; v += Units::niceNumber(ymax / 5)) {
                p.drawLine(QPointF(r.left() - 6, Y(v)), QPointF(r.left(), Y(v)));
                p.drawText(QRectF(0, Y(v) - 12, r.left() - 10, 24), Qt::AlignRight | Qt::AlignVCenter, QString::number(v, 'g', 4));
            }
        p.setClipRect(r);
        for (auto& m : markers) {
            if (m.energy > emax) continue;
            p.setPen(QPen(m.color, 1.2, Qt::DashLine));
            p.drawLine(QPointF(X(m.energy), r.bottom()), QPointF(X(m.energy), r.top() + 40));
            p.setPen(m.color);
            p.drawText(QRectF(X(m.energy) - 60, r.top() + 14, 120, 24), Qt::AlignHCenter, m.label);
        }
        QPainterPath path;
        bool started = false;
        for (size_t i = 0; i < s.counts.size(); ++i) {
            double e = s.energy(int(i));
            if (e < 0 || e > emax) continue;
            QPointF q(X(e), Y(s.counts[i]));
            if (!started) { path.moveTo(q); started = true; }
            else path.lineTo(q);
        }
        p.setPen(QPen(QColor(31, 111, 147), 1.6));
        p.drawPath(path);
        p.restore();
    };
    Options oo = o;
    oo.scaleBar = false;
    oo.colorBar = false;
    oo.dataBar = false;
    oo.panelWidth = W;
    if (oo.fontPx <= 0) oo.fontPx = 26;
    return save(path, fmt, {pn}, oo, err);
}

bool writeTiff16(const QString& path, const ImageData& img, bool rescale, QString* err) {
    TIFF* t = TIFFOpen(QFile::encodeName(path).constData(), "w");
    if (!t) { if (err) *err = "Could not write " + path; return false; }
    auto st = Proc::stats(img);
    double lo = rescale ? st.min : 0, k = rescale ? 65535.0 / std::max(1e-30, st.max - st.min) : 1.0;
    TIFFSetField(t, TIFFTAG_IMAGEWIDTH, img.width);
    TIFFSetField(t, TIFFTAG_IMAGELENGTH, img.height);
    TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 16);
    TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_LZW);
    TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(t, 0));
    if (img.calibrated() && !img.reciprocal) {
        QByteArray desc = QString("ImageJ=1.54\nunit=micron\n").toLatin1();
        TIFFSetField(t, TIFFTAG_XRESOLUTION, float(1.0 / (img.scaleX * 1e6)));
        TIFFSetField(t, TIFFTAG_YRESOLUTION, float(1.0 / ((img.scaleY > 0 ? img.scaleY : img.scaleX) * 1e6)));
        TIFFSetField(t, TIFFTAG_RESOLUTIONUNIT, RESUNIT_NONE);
        TIFFSetField(t, TIFFTAG_IMAGEDESCRIPTION, desc.constData());
    }
    std::vector<uint16_t> row(size_t(img.width));
    for (int y = 0; y < img.height; ++y) {
        for (int x = 0; x < img.width; ++x) row[size_t(x)] = uint16_t(std::clamp((img.at(x, y) - lo) * k, 0.0, 65535.0) + 0.5);
        if (TIFFWriteScanline(t, row.data(), uint32_t(y), 0) < 0) { TIFFClose(t); if (err) *err = "Write error"; return false; }
    }
    TIFFClose(t);
    return true;
}

bool writeCsv(const QString& path, const ImageData& img, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) { if (err) *err = "Could not write " + path; return false; }
    QTextStream o(&f);
    for (int y = 0; y < img.height; ++y) {
        for (int x = 0; x < img.width; ++x) {
            if (x) o << ',';
            o << img.at(x, y);
        }
        o << '\n';
    }
    return true;
}

bool writeNpy(const QString& path, const ImageData& img, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) { if (err) *err = "Could not write " + path; return false; }
    QByteArray header = QString("{'descr': '<f4', 'fortran_order': False, 'shape': (%1, %2), }").arg(img.height).arg(img.width).toLatin1();
    int total = 10 + header.size() + 1;
    header += QByteArray((64 - total % 64) % 64, ' ');
    header += '\n';
    QByteArray magic("\x93NUMPY\x01\x00", 8);
    f.write(magic);
    uint16_t hl = uint16_t(header.size());
    f.write(reinterpret_cast<const char*>(&hl), 2);
    f.write(header);
    f.write(reinterpret_cast<const char*>(img.px.data()), qint64(img.px.size() * sizeof(float)));
    return true;
}

bool writeMetadataJson(const QString& path, const ImageData& img, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) { if (err) *err = "Could not write " + path; return false; }
    nlohmann::json j;
    j["title"] = img.title.toStdString();
    j["source"] = img.source.toStdString();
    j["width"] = img.width;
    j["height"] = img.height;
    j["pixel_size_m"] = img.scaleX;
    j["reciprocal"] = img.reciprocal;
    nlohmann::json props = nlohmann::json::array();
    for (auto& [k, v] : img.properties) props.push_back({k.toStdString(), v.toStdString()});
    j["summary"] = props;
    if (img.meta) j["original_metadata"] = *img.meta;
    f.write(QByteArray::fromStdString(j.dump(2)));
    return true;
}

QString safeName(QString s) {
    s.replace(QRegularExpression(QString::fromUtf8("[/\\\\:*?\"<>|]+")), "_");
    s.replace(QString::fromUtf8("—"), "-");
    return s.trimmed();
}

}  // namespace Figure
