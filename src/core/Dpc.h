#pragma once
#include "ImageData.h"
#include <QColor>
#include <QImage>
#include <QPainter>
#include <QRect>
#include <QTransform>
#include <vector>

// DPC vector-field analysis (port of the user's "DPC Viewer").
namespace Dpc {

struct Fields {
    ImagePtr mag;    // |DPC|
    ImagePtr angle;  // direction in degrees (−180…180 or 0…360)
};
// Magnitude and direction of a complex DPC image; σ > 0 blurs magnitude and
// direction (circularly, via cos/sin) like DPC Viewer.
Fields compute(const ImageData& complexImg, double sigma, bool use360);

// Hue = direction (0° = red), brightness = magnitude (99th percentile = full).
QImage directionRgb(const ImageData& mag, const ImageData& angle, bool brightness, bool flipY);

struct Arrow { float x, y, u, v; };  // centre (image px) and vector (px, screen orientation, y down)
// One arrow per step×step block (block-averaged vector). With uniform=true all
// arrows have unit length. Returns arrows + the reference magnitude (99th pct).
std::vector<Arrow> arrowField(const ImageData& mag, const ImageData& angle, int step, bool uniform, bool flipY, double* refMag);

enum class ArrowStyle { Classic, Slim, BigHead, Triangle, Swept, Outlined, Line };
QStringList arrowStyleNames();
struct ArrowParams {
    int step = 32;
    double length = 1.0;     // longest arrow ≈ step × length
    double thickness = 1.0;  // shaft width multiplier
    bool proportional = true;
    QColor color = Qt::white;
    ArrowStyle style = ArrowStyle::Classic;
};
// Draw arrows (vector graphics) with an image→device transform.
void drawArrows(QPainter& p, const std::vector<Arrow>& arrows, double refMag, const ArrowParams& a, const QTransform& imageToDevice);
// Colour-wheel legend (hue = direction) inside `r`.
void drawColorWheel(QPainter& p, const QRectF& r, bool brightness, bool flipY, double fontPx);

struct Segment { double lo, hi; QColor color; };
// Segmentation image: pixels whose angle falls in any segment are painted
// (pixel hue or segment colour), blended with the grayscale magnitude by `opacity`.
QImage segmentation(const ImageData& mag, const ImageData& angle, const std::vector<Segment>& segs, double opacity,
                    bool useSegmentColor, bool use360, std::vector<double>* areaFractions = nullptr);
// 2nd–98th percentile of the angle inside a rectangle (picker).
QPair<double, double> anglePercentiles(const ImageData& angle, const QRect& r, double lowPct = 2, double highPct = 98);
QColor hueColor(double angleDeg, bool use360);

}  // namespace Dpc
