#pragma once
#include <QPointF>
#include "core/ImageData.h"
#include <QColor>
#include <QImage>
#include <QPainter>
#include <QString>
#include <QStringList>
#include <QTransform>
#include <functional>

// Publication figure renderer shared by Export and Batch export.
// The same layout is painted to raster (PNG/JPEG/TIFF), SVG or PDF; overlays
// (arrows, ROI) are drawn as vectors.
namespace Figure {

struct ColorBar {
    enum Kind { None, Lut, Cyclic, Wheel } kind = None;
    int colormap = 0;
    double vmin = 0, vmax = 1;
    QString label;
    bool use360 = false;          // Cyclic: 0…360 instead of −180…180
    bool wheelBright = true, wheelFlip = false;
    QColor ramp;                  // if valid: black → ramp colour (element maps)
};

struct Panel {
    QImage image;                 // rendered RGB(A) at native resolution
    double scaleX = 0;            // m (or 1/m) per pixel, 0 = uncalibrated
    bool reciprocal = false;
    QString title;
    ColorBar cb;
    std::function<void(QPainter&, const QTransform&)> overlay;  // image px → figure coords
    QList<QPair<QString, QColor>> chips;  // element legend chips
    QString dataBar;              // text for the data bar
    bool inset = false;           // draw the wheel as an inset in the image corner
};

struct Options {
    int columns = 0;              // 0 = automatic (≤ 3)
    bool titles = true, scaleBar = true, colorBar = true, dataBar = false, chips = true;
    int sbCorner = 0;             // Render::Sb… (corners, centres, custom)
    QPointF sbFrac{0.04, 0.85};   // custom position (fraction of the panel)
    double sbText = 1.0;          // scale-bar label size multiplier
    double sbSize = 1.0;
    double fontPx = 0;            // 0 = automatic
    double rasterScale = 1.0;     // pixel multiplier for raster formats
    int panelWidth = 0;           // 0 = native image width
    QColor background = Qt::white;
    bool plain = false;           // image only (no margins/titles/colour bars)
    int jpegQuality = 95;
};

QSizeF size(const QList<Panel>& panels, const Options& o);
void paint(QPainter& p, const QList<Panel>& panels, const Options& o);

QStringList figureFormats();      // png, jpg, tif, svg, pdf (svg only if available)
bool hasSvg();
// Save in the format given by `fmt` (extension without dot).
bool save(const QString& path, const QString& fmt, const QList<Panel>& panels, const Options& o, QString* err);

// Spectrum plot (energy axis, counts) with optional element markers.
struct SpectrumMarker { double energy; QString label; QColor color; };
bool saveSpectrum(const QString& path, const QString& fmt, const SpectrumData& s, const QList<SpectrumMarker>& markers,
                  const Options& o, QString* err, double emax = 20.0, bool logY = false);

// Raw data writers
bool writeTiff16(const QString& path, const ImageData& img, bool rescale, QString* err);
bool writeCsv(const QString& path, const ImageData& img, QString* err);
bool writeNpy(const QString& path, const ImageData& img, QString* err);
bool writeMetadataJson(const QString& path, const ImageData& img, QString* err);
bool writeRgbTiff(const QString& path, const QImage& img, QString* err);

// Filename-safe text
QString safeName(QString s);
}
