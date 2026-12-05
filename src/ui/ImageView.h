#pragma once
#include "core/ImageData.h"
#include "io/Export.h"
#include <QLineF>
#include <QOpenGLBuffer>
#include <QOpenGLExtraFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWidget>
#include <QRectF>
#include <QTransform>
#include <functional>

// GPU-accelerated image display: levels, gamma and colour map are applied in
// a fragment shader, so contrast changes and zoom/pan are instantaneous.
class ImageView : public QOpenGLWidget, protected QOpenGLExtraFunctions {
    Q_OBJECT
public:
    enum Tool { Pan, Rect, Line };
    explicit ImageView(QWidget* parent = nullptr);
    ~ImageView() override;

    void setImage(ImagePtr img, const DisplayParams& d, bool keepView = false);
    void setDisplay(const DisplayParams& d);
    // Show a pre-rendered RGB image (e.g. element colour mix) instead of the
    // levels/LUT rendering; the ImageData still provides calibration and values.
    void setRgbOverride(const QImage& rgb);
    void setLegend(const QList<QPair<QString, QColor>>& chips) { m_legend = chips; update(); }
    // Extra vector overlay (arrows, colour wheel …): painter, image→screen transform, visible image rect.
    using Overlay = std::function<void(QPainter&, const QTransform&, const QRectF&)>;
    void setOverlay(Overlay o) { m_overlay = std::move(o); update(); }
    ImagePtr image() const { return m_img; }
    const DisplayParams& display() const { return m_disp; }

    void setTool(Tool t);
    Tool tool() const { return m_tool; }
    // Pick mode: a plain left click emits clicked(image position); dragging still pans.
    void setPickMode(bool on) { m_pick = on; setCursor(on ? Qt::CrossCursor : (m_tool == Pan ? Qt::OpenHandCursor : Qt::CrossCursor)); }
    bool pickMode() const { return m_pick; }
    // Screen pixels per image pixel (for hit tests in image coordinates).
    double screenScale() const { return m_zoom; }
    void setScaleBarVisible(bool v) { m_scaleBar = v; update(); }
    bool scaleBarVisible() const { return m_scaleBar; }
    void setScaleBarPlate(bool on) { m_sbPlate = on; update(); }  // dark plate behind the scale bar (light images)

    QRect roi() const;            // integer pixel ROI (null if none)
    void setRoi(const QRectF& r);
    QLineF lineSel() const { return m_line; }
    void clearSelections();

    void zoomFit();
    void zoomTo(double z);
    double zoom() const { return m_zoom; }
    // Render exactly what is on screen (for clipboard / quick export).
    QImage grabView();
    // Same picture as paintGL (levels / gamma / colour map, then the overlays) drawn with QPainter — works without OpenGL
    // (off-screen screenshots for the manual).
    QImage renderSoftware();
    void zoomIn();
    void zoomOut();
    void zoomFill();  // "zoom to export view": image fills the window
    // Views sharing a sync group follow each other's zoom/pan when Synchronize Zoom is on.
    void setSyncGroup(QObject* g) { m_syncGroup = g; }
    QObject* syncGroup() const { return m_syncGroup; }
    void setCrosshair(bool on) { m_crosshair = on; update(); }
    void setOfferSaed(bool on) { m_offerSaed = on; }
    void setOfferSideView(bool on) { m_offerSide = on; }  // show "Index as diffraction pattern" in the context menu
    bool crosshair() const { return m_crosshair; }
    static bool s_syncZoom;      // global, like the reference software
    static bool s_interpolate;   // smooth (bilinear) display when magnified
    static bool s_dataBar;
    static bool s_labels;
    static int s_scaleCorner;    // Render::Sb… (corners, centres, custom)
    static QPointF s_scaleFrac;
    static double s_scaleText;   // scale-bar label size multiplier (independent of the bar length)  // custom position: top-left of the scale bar as a fraction of the image area
    static void loadScaleBarSettings();
    static void saveScaleBarSettings();
    static double s_scaleSize;   // 0.75 small, 1 medium, 1.4 large
    static void updateAll();

signals:
    void cursorInfo(const QString& text);
    void roiChanged(const QRect& r);
    void roiCommitted(const QRect& r);  // mouse released after drawing/moving
    void activated();                   // clicked (focus for Display Settings)
    void clicked(const QPointF& imagePos, Qt::KeyboardModifiers mods);  // pick mode only
    void lineChanged(const QLineF& l);
    void zoomChanged(double z);
    void copyRequested();
    void exportRequested();
    void propertiesRequested();
    void saedRequested();  // right-click › Index as diffraction pattern
    void sideViewRequested();  // right-click › Side view (image tabs only: setOfferSideView)

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void wheelEvent(QWheelEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;

private:
    QPointF toImage(const QPointF& s) const { return (s - m_offset) / m_zoom; }
    QPointF toScreen(const QPointF& i) const { return i * m_zoom + m_offset; }
    void uploadTexture();
    void uploadLut();
    void drawOverlays(QPainter& p);
    void emitCursor(const QPointF& screenPos);
    double fitZoom() const;
    void fitInternal();
    void broadcastView();
    void applyViewFraction(double zoomRel, const QPointF& centreFrac);
    void drawDataBar(QPainter& p, const QRectF& imgRect);

    ImagePtr m_img;
    DisplayParams m_disp;
    bool m_texDirty = false, m_lutDirty = true;
    bool m_rgbMode = false;

    QOpenGLShaderProgram* m_prog = nullptr;
    QOpenGLVertexArrayObject m_vao;
    QOpenGLBuffer m_vbo;
    GLuint m_tex = 0, m_lut = 0;
    bool m_glReady = false;

    double m_zoom = 1.0;
    QPointF m_offset;
    bool m_userZoomed = false;
    Tool m_tool = Pan;
    bool m_pick = false, m_pickPending = false;
    bool m_offerSaed = true;
    bool m_scaleBar = true;
    bool m_sbPlate = false;

    // interaction state
    enum Drag { None, Panning, DrawRect, MoveRect, ResizeRect, DrawLine, MoveScaleBar } m_drag = None;
    QRectF m_sbRect, m_sbArea;  // last drawn scale bar (screen) and the area it was placed in
    QPointF m_sbGrab;
    bool m_sbHover = false;
    int m_handle = -1;  // 0 TL,1 TR,2 BR,3 BL,4 T,5 R,6 B,7 L
    int handleAt(const QPointF& screen) const;
    QString m_roiLabel;
public:
    void setRoiLabel(const QString& s) { m_roiLabel = s; update(); }
private:
    QPointF m_pressScreen, m_pressImage, m_offsetAtPress;
    QRectF m_roi, m_roiAtPress;
    QLineF m_line;
    QImage m_rgbOverride;
    QObject* m_syncGroup = nullptr;
    bool m_offerSide = false;
    Overlay m_overlay;
    bool m_crosshair = false;
    QPointF m_cursorScreen{-1, -1};
    QList<QPair<QString, QColor>> m_legend;
};
