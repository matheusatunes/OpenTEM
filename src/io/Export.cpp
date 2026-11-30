#include "Export.h"
#include "core/Colormaps.h"
#include "core/Processing.h"
#include "core/Units.h"
#include <tiffio.h>
#include <QFile>
#include <QFontDatabase>
#include <QPainterPath>
#include <QTextStream>
#include <cmath>

namespace Render {

QImage toQImage(const ImageData& img, const DisplayParams& d) {
    if (d.colorWheel && img.isComplex()) return Proc::colorWheel(img, 0);
    QImage out(img.width, img.height, QImage::Format_RGB32);
    const unsigned char* lut = Colormaps::table(d.colormap);
    const double lo = d.vmin, range = std::max(1e-30, d.vmax - d.vmin);
    const double g = d.gamma > 0 ? d.gamma : 1.0;
    // Precompute gamma on a fine grid for speed
    std::vector<unsigned char> gtab(4096);
    for (int i = 0; i < 4096; ++i) gtab[i] = (unsigned char)std::lround(255.0 * std::pow(i / 4095.0, 1.0 / g));
#pragma omp parallel for
    for (int y = 0; y < img.height; ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(out.scanLine(y));
        const float* src = img.px.data() + size_t(y) * img.width;
        for (int x = 0; x < img.width; ++x) {
            double t = (src[x] - lo) / range;
            int i = std::isfinite(t) ? int(std::clamp(t, 0.0, 1.0) * 4095.0) : 0;
            int c = gtab[i];
            line[x] = qRgb(lut[3 * c], lut[3 * c + 1], lut[3 * c + 2]);
        }
    }
    return out;
}

QStringList scaleBarPositionNames() {
    return {"Bottom left", "Bottom right", "Top left", "Top right", "Bottom centre", "Top centre", "Custom (drag it on the image)"};
}

QList<QPair<QString, double>> scaleBarTextSizes() {
    return {{"Tiny", 0.6}, {"Small", 0.8}, {"Normal", 1.0}, {"Large", 1.3}, {"Larger", 1.6}, {"Huge", 2.0}, {"Giant", 2.6}};
}

QRectF scaleBar(QPainter& p, const QRectF& area, const ImageData& img, double zoom, double fontScale, int corner, QPointF customFrac, double textScale, bool plate) {
    if (!img.calibrated() || zoom <= 0) return {};
    // target ~18 % of the visible width
    double targetPx = area.width() * 0.18 * std::clamp(fontScale, 0.6, 1.6);
    double physPerPx = img.scaleX / zoom;  // physical units per screen pixel
    double phys = Units::niceNumber(targetPx * physPerPx);
    if (phys <= 0) return {};
    double barPx = phys / physPerPx;
    QString label = img.reciprocal ? Units::formatReciprocal(phys) : Units::formatLength(phys);

    QFont f("Roboto Condensed");
    f.setPixelSize(std::max(8, int(std::round(std::min(area.width(), area.height()) * 0.032 * fontScale * std::clamp(textScale, 0.3, 4.0)))));
    f.setWeight(QFont::Medium);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setFont(f);
    QFontMetricsF fm(f);
    double margin = std::max(8.0, area.width() * 0.02);
    double barH = std::max(3.0, f.pixelSize() * 0.22);
    const double textH = fm.ascent() + fm.descent();
    const double blockW = std::max(barPx, fm.horizontalAdvance(label)), blockH = textH + barH * 1.8;
    double x0, barTop;
    if (corner == SbCustom) {
        // block top-left at the given fraction of the area, kept inside it
        const double bx = std::clamp(area.left() + customFrac.x() * area.width(), area.left(), area.right() - blockW);
        const double by = std::clamp(area.top() + customFrac.y() * area.height(), area.top(), area.bottom() - blockH);
        x0 = bx;
        barTop = by + textH + barH * 0.8;
    } else {
        const bool right = corner == SbBottomRight || corner == SbTopRight;
        const bool centre = corner == SbBottomCentre || corner == SbTopCentre;
        const bool top = corner == SbTopLeft || corner == SbTopRight || corner == SbTopCentre;
        x0 = centre ? area.center().x() - blockW / 2 : right ? area.right() - margin - blockW : area.left() + margin;
        barTop = top ? area.top() + margin + textH + barH * 0.8 : area.bottom() - margin - barH;
    }
    if (corner == SbBottomCentre || corner == SbTopCentre) x0 += (blockW - barPx) / 2;  // centre the bar under its label
    QRectF bar(x0, barTop, barPx, barH);
    const double labelX = (corner == SbBottomCentre || corner == SbTopCentre) ? bar.center().x() - fm.horizontalAdvance(label) / 2 : x0;
    QPointF textPos(labelX, bar.top() - fm.descent() - barH * 0.8);
    if (plate) {
        const double left = std::min(bar.left(), labelX);
        const QRectF r = QRectF(left, bar.top() - barH * 0.8 - textH, std::max(bar.right(), labelX + fm.horizontalAdvance(label)) - left, textH + barH * 1.8)
                             .adjusted(-0.6 * barH - 3, -0.3 * barH - 2, 0.6 * barH + 3, 0.5 * barH + 2);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 150));
        p.drawRoundedRect(r, 4, 4);
    }
    // dark halo for contrast on any background
    QPainterPath path;
    path.addText(textPos, f, label);
    p.setPen(QPen(QColor(0, 0, 0, 140), std::max(1.5, f.pixelSize() / 11.0), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    p.drawRect(bar.adjusted(-1, -1, 1, 1));
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawPath(path);
    p.drawRect(bar);
    p.restore();
    const double left = std::min(bar.left(), labelX);
    return QRectF(left, bar.top() - barH * 0.8 - textH, std::max(bar.right(), labelX + fm.horizontalAdvance(label)) - left, textH + barH * 1.8).adjusted(-4, -4, 4, 4);
}

}  // namespace Render

namespace Export {

bool png(const QString& path, const ImageData& img, const DisplayParams& d, bool withScaleBar, QString* err, double sbSize, int sbCorner, QPointF sbFrac, double sbText) {
    QImage q = Render::toQImage(img, d);
    if (withScaleBar) {
        QPainter p(&q);
        Render::scaleBar(p, QRectF(0, 0, q.width(), q.height()), img, 1.0, sbSize, sbCorner, sbFrac, sbText);
    }
    if (!q.save(path)) {
        if (err) *err = "Could not write " + path;
        return false;
    }
    return true;
}

bool tiffFloat(const QString& path, const ImageData& img, QString* err) {
    TIFF* t = TIFFOpen(QFile::encodeName(path).constData(), "w");
    if (!t) {
        if (err) *err = "Could not write " + path;
        return false;
    }
    TIFFSetField(t, TIFFTAG_IMAGEWIDTH, img.width);
    TIFFSetField(t, TIFFTAG_IMAGELENGTH, img.height);
    TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 32);
    TIFFSetField(t, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_IEEEFP);
    TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, img.height);
    if (img.calibrated() && !img.reciprocal) {
        // ImageJ/Fiji-style calibration: pixels per micron + unit in the description
        QByteArray desc = QString("ImageJ=1.54\nunit=micron\n").toLatin1();
        TIFFSetField(t, TIFFTAG_XRESOLUTION, float(1.0 / (img.scaleX * 1e6)));
        TIFFSetField(t, TIFFTAG_YRESOLUTION, float(1.0 / ((img.scaleY > 0 ? img.scaleY : img.scaleX) * 1e6)));
        TIFFSetField(t, TIFFTAG_RESOLUTIONUNIT, RESUNIT_NONE);
        TIFFSetField(t, TIFFTAG_IMAGEDESCRIPTION, desc.constData());
    }
    for (int y = 0; y < img.height; ++y) {
        if (TIFFWriteScanline(t, const_cast<float*>(img.px.data() + size_t(y) * img.width), uint32_t(y), 0) < 0) {
            TIFFClose(t);
            if (err) *err = "Write error";
            return false;
        }
    }
    TIFFClose(t);
    return true;
}

bool spectrumCsv(const QString& path, const SpectrumData& s, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (err) *err = "Could not write " + path;
        return false;
    }
    QTextStream o(&f);
    o << "energy_keV,counts\n";
    for (size_t i = 0; i < s.counts.size(); ++i) o << QString::number(s.energy(int(i)), 'f', 4) << "," << s.counts[i] << "\n";
    return true;
}

bool profileCsv(const QString& path, const std::vector<double>& x, const std::vector<double>& y, const QString& xUnit, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (err) *err = "Could not write " + path;
        return false;
    }
    QTextStream o(&f);
    o << "distance_" << xUnit << ",intensity\n";
    for (size_t i = 0; i < x.size() && i < y.size(); ++i) o << x[i] << "," << y[i] << "\n";
    return true;
}

}  // namespace Export
