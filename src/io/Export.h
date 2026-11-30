#pragma once
#include <QStringList>
#include <QRectF>
#include "core/ImageData.h"
#include <QImage>
#include <QPainter>
#include <QString>

struct DisplayParams {
    double vmin = 0, vmax = 1, gamma = 1;
    int colormap = 0;
    bool colorWheel = false;  // complex images: render as DPC colour wheel
};

namespace Render {
// Apply levels, gamma and colour map: one RGB pixel per image pixel.
QImage toQImage(const ImageData& img, const DisplayParams& d);
// Draw a scale bar in the bottom-left corner of `area` (widget or export
// coordinates); `zoom` = target pixels per image pixel.
// corner: 0 bottom-left, 1 bottom-right, 2 top-left, 3 top-right, 4 bottom-centre, 5 top-centre,
// 6 custom: `customFrac` = top-left of the scale-bar block as a fraction of `area`.
// Returns the area covered by the scale bar and its label (for hit testing / dragging).
enum { SbBottomLeft = 0, SbBottomRight, SbTopLeft, SbTopRight, SbBottomCentre, SbTopCentre, SbCustom };
QStringList scaleBarPositionNames();
// plate: draw a translucent dark plate behind the bar (for light / white images, e.g. diverging strain maps).
QRectF scaleBar(QPainter& p, const QRectF& area, const ImageData& img, double zoom, double fontScale = 1.0, int corner = 0,
                QPointF customFrac = QPointF(0.04, 0.85), double textScale = 1.0, bool plate = false);
// Text-size choices for the scale bar label (multiplier, independent of the bar length).
QList<QPair<QString, double>> scaleBarTextSizes();
}

namespace Export {
bool png(const QString& path, const ImageData& img, const DisplayParams& d, bool withScaleBar, QString* err, double sbSize = 1.0, int sbCorner = 0,
         QPointF sbFrac = QPointF(0.04, 0.85), double sbText = 1.0);
bool tiffFloat(const QString& path, const ImageData& img, QString* err);
bool spectrumCsv(const QString& path, const SpectrumData& s, QString* err);
bool profileCsv(const QString& path, const std::vector<double>& x, const std::vector<double>& y, const QString& xUnit, QString* err);
}
