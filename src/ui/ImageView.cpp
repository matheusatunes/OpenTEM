#include "ImageView.h"
#include "Theme.h"
#include "core/Colormaps.h"
#include "core/Processing.h"
#include "core/Units.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <QContextMenuEvent>
#include <QSettings>
#include <QMenu>
#include <QActionGroup>
#include <cmath>

static const char* kVert = R"(#version 330 core
layout(location = 0) in vec2 pos;   // image pixel coordinates of the quad corners
layout(location = 1) in vec2 uv;
uniform vec2 viewSize;              // widget size in device pixels
uniform vec2 offset;                // screen position of image origin (device px)
uniform float zoom;                 // device px per image px
out vec2 vUv;
void main() {
    vec2 s = pos * zoom + offset;
    vec2 ndc = vec2(s.x / viewSize.x * 2.0 - 1.0, 1.0 - s.y / viewSize.y * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vUv = uv;
})";

static const char* kFrag = R"(#version 330 core
in vec2 vUv;
out vec4 color;
uniform sampler2D img;
uniform sampler2D lut;
uniform float vmin;
uniform float vmax;
uniform float invGamma;
uniform int rgbMode;
void main() {
    if (rgbMode == 1) { color = vec4(texture(img, vUv).rgb, 1.0); return; }
    float v = texture(img, vUv).r;
    float t = clamp((v - vmin) / max(vmax - vmin, 1e-30), 0.0, 1.0);
    t = pow(t, invGamma);
    color = vec4(texture(lut, vec2(t * (255.0 / 256.0) + 0.5 / 256.0, 0.5)).rgb, 1.0);
})";

// Text on the GL canvas is drawn as vector paths (robust against GL state).
static void pathText(QPainter& p, const QRectF& r, int align, const QString& text, const QFont& f, const QColor& c, bool halo = false) {
    QFontMetricsF fm(f);
    double w = fm.horizontalAdvance(text);
    double x = (align & Qt::AlignHCenter) ? r.center().x() - w / 2 : (align & Qt::AlignRight) ? r.right() - w : r.left();
    double y = (align & Qt::AlignVCenter) ? r.center().y() + (fm.ascent() - fm.descent()) / 2 : (align & Qt::AlignBottom) ? r.bottom() - fm.descent() : r.top() + fm.ascent();
    QPainterPath path;
    path.addText(QPointF(x, y), f, text);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    if (halo) {
        p.setPen(QPen(QColor(0, 0, 0, 170), std::max(1.5, f.pixelSize() / 9.0), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawPath(path);
    p.restore();
}

bool ImageView::s_syncZoom = true;
bool ImageView::s_interpolate = true;
bool ImageView::s_dataBar = false;
bool ImageView::s_labels = true;
int ImageView::s_scaleCorner = 0;
QPointF ImageView::s_scaleFrac(0.04, 0.85);
double ImageView::s_scaleText = 1.0;

void ImageView::loadScaleBarSettings() {
    QSettings st;
    s_scaleCorner = std::clamp(st.value("view/scaleBarPosition", 0).toInt(), 0, int(Render::SbCustom));
    s_scaleFrac = st.value("view/scaleBarFrac", QPointF(0.04, 0.85)).toPointF();
    s_scaleSize = st.value("view/scaleBarSize", 1.0).toDouble();
    s_scaleText = st.value("view/scaleBarText", 1.0).toDouble();
}

void ImageView::saveScaleBarSettings() {
    QSettings st;
    st.setValue("view/scaleBarPosition", s_scaleCorner);
    st.setValue("view/scaleBarFrac", s_scaleFrac);
    st.setValue("view/scaleBarSize", s_scaleSize);
    st.setValue("view/scaleBarText", s_scaleText);
}
double ImageView::s_scaleSize = 1.0;
static QList<ImageView*>& allViews() {
    static QList<ImageView*> v;
    return v;
}

void ImageView::updateAll() {
    for (ImageView* v : allViews()) v->update();
}

ImageView::ImageView(QWidget* parent) : QOpenGLWidget(parent) {
    allViews().append(this);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(200, 200);
}

ImageView::~ImageView() {
    allViews().removeAll(this);
    makeCurrent();
    if (m_tex) glDeleteTextures(1, &m_tex);
    if (m_lut) glDeleteTextures(1, &m_lut);
    m_vbo.destroy();
    m_vao.destroy();
    delete m_prog;
    doneCurrent();
}

void ImageView::setImage(ImagePtr img, const DisplayParams& d, bool keepView) {
    bool sizeChanged = !m_img || !img || m_img->width != img->width || m_img->height != img->height;
    m_img = std::move(img);
    m_disp = d;
    m_texDirty = true;
    m_lutDirty = true;
    if (sizeChanged) {
        m_roi = QRectF();
        m_line = QLineF();
    }
    if (!keepView || sizeChanged) m_userZoomed = false;
    if (!m_userZoomed) fitInternal();
    update();
}

void ImageView::setDisplay(const DisplayParams& d) {
    bool rgbChanged = d.colorWheel != m_disp.colorWheel;
    bool lutChanged = d.colormap != m_disp.colormap;
    m_disp = d;
    if (rgbChanged) m_texDirty = true;
    if (lutChanged) m_lutDirty = true;
    update();
}

void ImageView::setRgbOverride(const QImage& rgb) {
    m_rgbOverride = rgb;
    m_texDirty = true;
    update();
}

void ImageView::setTool(Tool t) {
    m_tool = t;
    setCursor(t == Pan ? Qt::OpenHandCursor : Qt::CrossCursor);
}

QRect ImageView::roi() const {
    if (m_roi.isNull() || !m_img) return QRect();
    QRect r = QRectF(m_roi.normalized()).toAlignedRect().intersected(QRect(0, 0, m_img->width, m_img->height));
    return r.width() >= 2 && r.height() >= 2 ? r : QRect();
}

void ImageView::setRoi(const QRectF& r) {
    m_roi = r;
    update();
    emit roiChanged(roi());
}

void ImageView::clearSelections() {
    m_roi = QRectF();
    m_line = QLineF();
    update();
    emit roiChanged(QRect());
    emit lineChanged(QLineF());
}

double ImageView::fitZoom() const {
    if (!m_img || width() <= 0) return 1.0;
    return std::min(width() / double(m_img->width), height() / double(m_img->height)) * 0.98;
}

void ImageView::broadcastView() {
    if (!s_syncZoom || !m_syncGroup || !m_img) return;
    double rel = m_zoom / fitZoom();
    QPointF c = toImage(QPointF(width() / 2.0, height() / 2.0));
    QPointF frac(c.x() / m_img->width, c.y() / m_img->height);
    for (ImageView* v : allViews())
        if (v != this && v->m_syncGroup == m_syncGroup && v->m_img) v->applyViewFraction(rel, frac);
}

void ImageView::applyViewFraction(double rel, const QPointF& frac) {
    m_zoom = std::clamp(fitZoom() * rel, 0.01, 64.0);
    QPointF ic(frac.x() * m_img->width, frac.y() * m_img->height);
    m_offset = QPointF(width() / 2.0, height() / 2.0) - ic * m_zoom;
    m_userZoomed = std::fabs(rel - 1.0) > 1e-6 || std::hypot(frac.x() - 0.5, frac.y() - 0.5) > 1e-6;
    update();
}

void ImageView::zoomIn() { zoomTo(m_zoom * 1.25); }
void ImageView::zoomOut() { zoomTo(m_zoom / 1.25); }

void ImageView::zoomFill() {
    if (!m_img || width() <= 0) return;
    double z = std::max(width() / double(m_img->width), height() / double(m_img->height));
    m_zoom = z;
    m_offset = QPointF((width() - m_img->width * z) / 2.0, (height() - m_img->height * z) / 2.0);
    m_userZoomed = true;
    update();
    broadcastView();
}

void ImageView::zoomFit() {
    fitInternal();
    broadcastView();
}

void ImageView::fitInternal() {
    if (!m_img || width() <= 0) return;
    double z = fitZoom();
    m_zoom = z;
    m_offset = QPointF((width() - m_img->width * z) / 2.0, (height() - m_img->height * z) / 2.0);
    m_userZoomed = false;
    update();
    emit zoomChanged(m_zoom);
}

void ImageView::zoomTo(double z) {
    QPointF c(width() / 2.0, height() / 2.0);
    QPointF ic = toImage(c);
    m_zoom = std::clamp(z, 0.01, 64.0);
    m_offset = c - ic * m_zoom;
    m_userZoomed = true;
    update();
    emit zoomChanged(m_zoom);
    broadcastView();
}

void ImageView::initializeGL() {
    initializeOpenGLFunctions();
    m_prog = new QOpenGLShaderProgram;
    m_prog->addShaderFromSourceCode(QOpenGLShader::Vertex, kVert);
    m_prog->addShaderFromSourceCode(QOpenGLShader::Fragment, kFrag);
    m_prog->link();
    m_vao.create();
    m_vao.bind();
    m_vbo.create();
    m_vbo.bind();
    m_vbo.allocate(16 * sizeof(float));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    m_vao.release();
    glGenTextures(1, &m_tex);
    glGenTextures(1, &m_lut);
    m_glReady = true;
    m_texDirty = true;
    m_lutDirty = true;
}

void ImageView::resizeGL(int, int) {
    if (!m_userZoomed) fitInternal();
}

void ImageView::uploadTexture() {
    if (!m_img) return;
    glBindTexture(GL_TEXTURE_2D, m_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    m_rgbMode = !m_rgbOverride.isNull() || (m_disp.colorWheel && m_img->isComplex());
    if (m_rgbMode) {
        QImage q = (!m_rgbOverride.isNull() ? m_rgbOverride : Proc::colorWheel(*m_img, 0)).convertToFormat(QImage::Format_RGBA8888);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, q.width(), q.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, q.constBits());
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, m_img->width, m_img->height, 0, GL_RED, GL_FLOAT, m_img->px.data());
    }
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_texDirty = false;
}

void ImageView::uploadLut() {
    glBindTexture(GL_TEXTURE_2D, m_lut);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 256, 1, 0, GL_RGB, GL_UNSIGNED_BYTE, Colormaps::table(m_disp.colormap));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_lutDirty = false;
}

void ImageView::paintGL() {
    QPainter p(this);
    p.beginNativePainting();
    const QColor bg = Theme::canvas();
    glClearColor(bg.redF(), bg.greenF(), bg.blueF(), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (m_img && m_glReady) {
        if (m_texDirty) uploadTexture();
        if (m_lutDirty) uploadLut();
        const qreal dpr = devicePixelRatioF();
        float W = float(m_img->width), H = float(m_img->height);
        float quad[16] = {0, 0, 0, 0, W, 0, 1, 0, 0, H, 0, 1, W, H, 1, 1};
        m_vbo.bind();
        m_vbo.write(0, quad, sizeof(quad));
        m_prog->bind();
        m_prog->setUniformValue("viewSize", QVector2D(float(width() * dpr), float(height() * dpr)));
        m_prog->setUniformValue("offset", QVector2D(float(m_offset.x() * dpr), float(m_offset.y() * dpr)));
        m_prog->setUniformValue("zoom", float(m_zoom * dpr));
        m_prog->setUniformValue("vmin", float(m_disp.vmin));
        m_prog->setUniformValue("vmax", float(m_disp.vmax));
        m_prog->setUniformValue("invGamma", float(1.0 / std::max(0.05, m_disp.gamma)));
        m_prog->setUniformValue("rgbMode", m_rgbMode ? 1 : 0);
        m_prog->setUniformValue("img", 0);
        m_prog->setUniformValue("lut", 1);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_tex);
        // pixel-sharp when magnified, smooth (mipmapped) when reduced
        bool magnified = m_zoom * dpr >= 1.0;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (magnified && !s_interpolate) ? GL_NEAREST : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, m_lut);
        m_vao.bind();
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        m_vao.release();
        m_prog->release();
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        m_vbo.release();
    }
    p.endNativePainting();
    if (m_img) drawOverlays(p);
    else {
        QFont lf = font();
        lf.setPixelSize(15);
        pathText(p, QRectF(rect()), Qt::AlignCenter, "Open a folder or a .emd / .dm3 / .dm4 file  (Ctrl+O)", lf, Theme::textDim());
    }
}

void ImageView::drawOverlays(QPainter& p) {
    p.setRenderHint(QPainter::Antialiasing, true);
    QRectF imgRect(toScreen(QPointF(0, 0)), toScreen(QPointF(m_img->width, m_img->height)));
    QRectF visible = imgRect.intersected(QRectF(rect()));
    if (m_overlay) {
        p.save();
        p.setClipRect(visible);
        m_overlay(p, QTransform(m_zoom, 0, 0, m_zoom, m_offset.x(), m_offset.y()), visible);
        p.restore();
    }
    if (m_scaleBar && !visible.isEmpty()) {
        QRectF area = visible;
        if (s_dataBar) area.setBottom(area.bottom() - 26);
        m_sbArea = area;
        m_sbRect = Render::scaleBar(p, area, *m_img, m_zoom, s_scaleSize, s_scaleCorner, s_scaleFrac, s_scaleText, m_sbPlate);
    } else {
        m_sbRect = QRectF();
    }
    if (s_dataBar && !visible.isEmpty()) drawDataBar(p, visible);
    if (m_crosshair && m_cursorScreen.x() >= 0 && imgRect.contains(m_cursorScreen)) {
        p.setPen(QPen(QColor(255, 255, 255, 150), 1, Qt::DashLine));
        p.drawLine(QPointF(visible.left(), m_cursorScreen.y()), QPointF(visible.right(), m_cursorScreen.y()));
        p.drawLine(QPointF(m_cursorScreen.x(), visible.top()), QPointF(m_cursorScreen.x(), visible.bottom()));
    }
    if (s_labels && !m_legend.isEmpty()) {
        QFont f("Roboto Condensed");
        f.setPixelSize(15);
        f.setBold(true);
        p.setFont(f);
        QFontMetricsF fm(f);
        double x = imgRect.left() + 6, y = imgRect.top() + 6;
        for (auto& [label, c] : m_legend) {
            double w = fm.horizontalAdvance(label) + 10;
            QRectF chip(x, y, w, 20);
            p.setPen(QPen(QColor(255, 255, 255, 180), 1));
            p.setBrush(c);
            p.drawRoundedRect(chip, 3, 3);
            pathText(p, chip, Qt::AlignCenter, label, f, c.lightness() > 150 ? QColor(Qt::black) : QColor(Qt::white));
            x += w + 3;
        }
        p.setFont(QFont());
    }
    if (!m_roi.isNull()) {
        QRectF r(toScreen(m_roi.normalized().topLeft()), toScreen(m_roi.normalized().bottomRight()));
        p.setBrush(QColor(255, 197, 51, 28));
        p.setPen(QPen(Theme::roi(), 1.5));
        p.drawRect(r);
        if (m_tool == Rect) {
            p.setPen(QPen(Qt::black, 1));
            p.setBrush(Theme::roi());
            for (QPointF c : {r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), QPointF(r.center().x(), r.top()), QPointF(r.right(), r.center().y()),
                              QPointF(r.center().x(), r.bottom()), QPointF(r.left(), r.center().y())})
                p.drawRect(QRectF(c.x() - 3.5, c.y() - 3.5, 7, 7));
        }
        if (!m_roiLabel.isEmpty()) {
            QFont lf("Roboto Condensed");
            lf.setPixelSize(13);
            lf.setBold(true);
            pathText(p, QRectF(r.left(), r.bottom() + 3, 300, 16), Qt::AlignLeft | Qt::AlignVCenter, m_roiLabel, lf, Theme::roi(), true);
        }
        QRect ir = roi();
        QString sz = QString("%1 × %2 px").arg(ir.width()).arg(ir.height());
        if (m_img->calibrated() && !m_img->reciprocal)
            sz += "  (" + Units::formatLength(ir.width() * m_img->scaleX) + " × " + Units::formatLength(ir.height() * m_img->scaleY) + ")";
        if (s_labels) {
            QFont lf("Roboto Condensed");
            lf.setPixelSize(13);
            pathText(p, QRectF(r.left() + 2, r.top() - 19, 600, 16), Qt::AlignLeft | Qt::AlignVCenter, sz, lf, Theme::roi(), true);
        }
    }
    if (!m_line.isNull()) {
        QLineF l(toScreen(m_line.p1()), toScreen(m_line.p2()));
        p.setPen(QPen(Theme::accent(), 2));
        p.drawLine(l);
        p.setBrush(Theme::accent());
        p.drawEllipse(l.p1(), 3, 3);
        p.drawEllipse(l.p2(), 3, 3);
        double dx = m_line.dx(), dy = m_line.dy();
        QString len;
        if (m_img->calibrated()) {
            double phys = std::hypot(dx * m_img->scaleX, dy * (m_img->scaleY > 0 ? m_img->scaleY : m_img->scaleX));
            len = m_img->reciprocal ? Units::formatReciprocal(phys, 4) + QString("  (d = %1)").arg(Units::formatLength(1.0 / phys, 4))
                                    : Units::formatLength(phys, 4);
        } else {
            len = QString::number(std::hypot(dx, dy), 'f', 1) + " px";
        }
        double ang = std::atan2(-dy, dx) * 180 / M_PI;
        len += QString("   %1°").arg(ang, 0, 'f', 1);
        if (s_labels) {
            QFont lf("Roboto Condensed");
            lf.setPixelSize(14);
            pathText(p, QRectF(l.p2().x() + 8, l.p2().y() - 22, 800, 18), Qt::AlignLeft | Qt::AlignVCenter, len, lf, Theme::accent(), true);
        }
    }
}

void ImageView::wheelEvent(QWheelEvent* e) {
    if (!m_img) return;
    double steps = e->angleDelta().y() / 120.0;
    double nz = std::clamp(m_zoom * std::pow(1.2, steps), 0.01, 64.0);
    QPointF pos = e->position();
    QPointF ip = toImage(pos);
    m_zoom = nz;
    m_offset = pos - ip * m_zoom;
    m_userZoomed = true;
    update();
    emit zoomChanged(m_zoom);
    broadcastView();
}

void ImageView::mousePressEvent(QMouseEvent* e) {
    emit activated();
    if (!m_img) return;
    m_pressScreen = e->position();
    m_pressImage = toImage(e->position());
    m_offsetAtPress = m_offset;
    if (e->button() == Qt::RightButton) return;  // context menu
    if (e->button() == Qt::LeftButton && m_sbRect.contains(e->position())) {  // drag the scale bar anywhere
        m_drag = MoveScaleBar;
        m_sbGrab = e->position() - m_sbRect.topLeft();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    m_pickPending = m_pick && e->button() == Qt::LeftButton;
    if (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && (m_tool == Pan || m_pick))) {
        m_drag = Panning;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (e->button() != Qt::LeftButton) return;
    if (m_tool == Rect) {
        int h = handleAt(e->position());
        if (h >= 0) {
            m_drag = ResizeRect;
            m_handle = h;
            m_roi = m_roi.normalized();
            m_roiAtPress = m_roi;
        } else if (!m_roi.isNull() && m_roi.normalized().contains(m_pressImage)) {
            m_drag = MoveRect;
            m_roiAtPress = m_roi.normalized();
        } else {
            m_drag = DrawRect;
            m_roi = QRectF(m_pressImage, m_pressImage);
        }
    } else if (m_tool == Line) {
        m_drag = DrawLine;
        m_line = QLineF(m_pressImage, m_pressImage);
    }
    update();
}

void ImageView::mouseMoveEvent(QMouseEvent* e) {
    emitCursor(e->position());
    m_cursorScreen = e->position();
    if (m_drag == None && m_tool == Rect) {
        static const Qt::CursorShape cs[] = {Qt::SizeFDiagCursor, Qt::SizeBDiagCursor, Qt::SizeFDiagCursor, Qt::SizeBDiagCursor,
                                             Qt::SizeVerCursor, Qt::SizeHorCursor, Qt::SizeVerCursor, Qt::SizeHorCursor};
        int h = handleAt(e->position());
        setCursor(h >= 0 ? cs[h] : Qt::CrossCursor);
    }
    if (m_crosshair) update();
    if (m_drag == MoveScaleBar) {
        const QPointF tl = e->position() - m_sbGrab + QPointF(4, 4);  // the returned rect has a 4 px margin
        if (m_sbArea.width() > 0 && m_sbArea.height() > 0) {
            s_scaleCorner = Render::SbCustom;
            s_scaleFrac = QPointF((tl.x() - m_sbArea.left()) / m_sbArea.width(), (tl.y() - m_sbArea.top()) / m_sbArea.height());
            updateAll();
        }
        return;
    }
    if (m_drag == None) {  // hint that the scale bar can be grabbed
        const bool over = m_sbRect.contains(e->position());
        if (over != m_sbHover) {
            m_sbHover = over;
            if (over) setCursor(Qt::OpenHandCursor);
            else setCursor(m_pick || m_tool != Pan ? Qt::CrossCursor : Qt::OpenHandCursor);
            setToolTip(over ? "Drag to move the scale bar (right-click › Scale bar for preset positions)" : QString());
        }
    }
    if (!m_img || m_drag == None) return;
    QPointF ip = toImage(e->position());
    auto clampPt = [&](QPointF q) {
        return QPointF(std::clamp(q.x(), 0.0, double(m_img->width)), std::clamp(q.y(), 0.0, double(m_img->height)));
    };
    switch (m_drag) {
        case Panning:
            m_offset = m_offsetAtPress + (e->position() - m_pressScreen);
            m_userZoomed = true;
            broadcastView();
            break;
        case DrawRect: {
            QPointF q = clampPt(ip);
            if (e->modifiers() & Qt::ShiftModifier) {  // square
                double s = std::max(std::fabs(q.x() - m_pressImage.x()), std::fabs(q.y() - m_pressImage.y()));
                q = m_pressImage + QPointF(q.x() >= m_pressImage.x() ? s : -s, q.y() >= m_pressImage.y() ? s : -s);
            }
            m_roi = QRectF(m_pressImage, q);
            emit roiChanged(roi());
            break;
        }
        case ResizeRect: {
            QPointF q(std::clamp(ip.x(), 0.0, double(m_img->width)), std::clamp(ip.y(), 0.0, double(m_img->height)));
            QRectF r = m_roiAtPress;
            switch (m_handle) {
                case 0: r.setTopLeft(q); break;
                case 1: r.setTopRight(q); break;
                case 2: r.setBottomRight(q); break;
                case 3: r.setBottomLeft(q); break;
                case 4: r.setTop(q.y()); break;
                case 5: r.setRight(q.x()); break;
                case 6: r.setBottom(q.y()); break;
                case 7: r.setLeft(q.x()); break;
            }
            m_roi = r.normalized();
            emit roiChanged(roi());
            break;
        }
        case MoveRect: {
            QPointF d = ip - m_pressImage;
            QRectF r = m_roiAtPress.translated(d);
            r.moveLeft(std::clamp(r.left(), 0.0, m_img->width - r.width()));
            r.moveTop(std::clamp(r.top(), 0.0, m_img->height - r.height()));
            m_roi = r;
            emit roiChanged(roi());
            break;
        }
        case DrawLine: {
            QPointF q = clampPt(ip);
            if (e->modifiers() & Qt::ShiftModifier) {  // snap to 0/45/90°
                QLineF l(m_pressImage, q);
                double a = std::round(l.angle() / 45.0) * 45.0;
                l.setAngle(a);
                q = l.p2();
            }
            m_line.setP2(q);
            emit lineChanged(m_line);
            break;
        }
        default: break;
    }
    update();
}

void ImageView::mouseReleaseEvent(QMouseEvent* e) {
    if (m_drag == MoveScaleBar) {
        m_drag = None;
        setCursor(Qt::OpenHandCursor);
        saveScaleBarSettings();
        return;
    }
    if (m_pickPending) {
        m_pickPending = false;
        const QPointF d = e->position() - m_pressScreen;
        if (std::hypot(d.x(), d.y()) < 4) {
            m_offset = m_offsetAtPress;  // a click, not a pan
            emit clicked(toImage(e->position()), e->modifiers());
        }
    }
    if ((m_drag == DrawRect || m_drag == MoveRect || m_drag == ResizeRect) && !roi().isNull()) emit roiCommitted(roi());
    if (m_drag == Panning) setCursor(m_tool == Pan && !m_pick ? Qt::OpenHandCursor : Qt::CrossCursor);
    if (m_drag == DrawRect && roi().isNull()) {
        m_roi = QRectF();
        emit roiChanged(QRect());
    }
    if (m_drag == DrawLine && m_line.length() < 1) {
        m_line = QLineF();
        emit lineChanged(m_line);
    }
    m_drag = None;
    update();
}

int ImageView::handleAt(const QPointF& sp) const {
    if (m_roi.isNull() || m_tool != Rect) return -1;
    QRectF r(toScreen(m_roi.normalized().topLeft()), toScreen(m_roi.normalized().bottomRight()));
    QPointF pts[] = {r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), QPointF(r.center().x(), r.top()), QPointF(r.right(), r.center().y()),
                     QPointF(r.center().x(), r.bottom()), QPointF(r.left(), r.center().y())};
    for (int i = 0; i < 8; ++i)
        if (std::fabs(sp.x() - pts[i].x()) <= 7 && std::fabs(sp.y() - pts[i].y()) <= 7) return i;
    return -1;
}

void ImageView::mouseDoubleClickEvent(QMouseEvent*) { zoomFit(); }

void ImageView::keyPressEvent(QKeyEvent* e) {
    const auto mods = e->modifiers();
    if (e->key() == Qt::Key_Home && (mods & Qt::ControlModifier)) zoomTo(1.0 / devicePixelRatioF());
    else if (e->key() == Qt::Key_Home) zoomFit();
    else if ((e->key() == Qt::Key_Plus || e->key() == Qt::Key_Equal) && (mods & Qt::ControlModifier)) zoomIn();
    else if (e->key() == Qt::Key_Minus && (mods & Qt::ControlModifier)) zoomOut();
    else if (e->key() == Qt::Key_F5 && (mods & Qt::ShiftModifier)) setCrosshair(!m_crosshair);
    else if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && (mods & Qt::AltModifier)) emit propertiesRequested();
    else if (e->key() == Qt::Key_Escape) clearSelections();
    else if (e->key() == Qt::Key_F) zoomFit();
    else if (e->key() == Qt::Key_1) zoomTo(1.0 / devicePixelRatioF());
    else QOpenGLWidget::keyPressEvent(e);
}

void ImageView::leaveEvent(QEvent*) {
    m_cursorScreen = QPointF(-1, -1);
    if (m_crosshair) update();
    emit cursorInfo(QString());
}

void ImageView::emitCursor(const QPointF& s) {
    if (!m_img) return;
    QPointF ip = toImage(s);
    int x = int(std::floor(ip.x())), y = int(std::floor(ip.y()));
    if (x < 0 || y < 0 || x >= m_img->width || y >= m_img->height) {
        emit cursorInfo(QString());
        return;
    }
    size_t i = size_t(y) * m_img->width + x;
    QString v = m_img->isComplex()
                    ? QString("|v| = %1  φ = %2°").arg(std::hypot(m_img->px[i], m_img->im[i]), 0, 'g', 5).arg(std::atan2(m_img->im[i], m_img->px[i]) * 180 / M_PI, 0, 'f', 1)
                    : QString("value = %1").arg(m_img->px[i], 0, 'g', 6);
    QString pos = QString("x = %1, y = %2").arg(x).arg(y);
    if (m_img->calibrated()) {
        if (m_img->reciprocal) {
            double kx = (x - m_img->width / 2) * m_img->scaleX, ky = (y - m_img->height / 2) * m_img->scaleY;
            double k = std::hypot(kx, ky);
            pos += "   |k| = " + Units::formatReciprocal(k, 4) + (k > 0 ? "   d = " + Units::formatLength(1.0 / k, 4) : QString());
        } else {
            pos += "   (" + Units::formatLength(x * m_img->scaleX, 4) + ", " + Units::formatLength(y * m_img->scaleY, 4) + ")";
        }
    }
    emit cursorInfo(pos + "     " + v + QString("     zoom %1 %").arg(m_zoom * devicePixelRatioF() * 100, 0, 'f', 0));
}

QImage ImageView::grabView() { return grabFramebuffer(); }

QImage ImageView::renderSoftware() {
    QImage out(size(), QImage::Format_RGB32);
    out.fill(Theme::canvas());
    if (!m_img) return out;
    if (!m_userZoomed) fitInternal();
    QPainter p(&out);
    const QImage src = m_rgbMode ? m_rgbOverride : Render::toQImage(*m_img, m_disp);
    p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 1.0 || s_interpolate);
    p.drawImage(QRectF(m_offset, QSizeF(m_img->width * m_zoom, m_img->height * m_zoom)), src);
    drawOverlays(p);
    return out;
}

void ImageView::drawDataBar(QPainter& p, const QRectF& area) {
    if (!m_img) return;
    auto prop = [&](const QString& k) {
        for (auto& [a, b] : m_img->properties) if (a == k) return b;
        return QString();
    };
    QStringList parts;
    QString title = m_img->title;
    if (!title.isEmpty()) parts << title;
    for (const QString& k : {"High tension", "Magnification", "Field of view", "Dwell time", "Acquisition start"}) {
        QString v = prop(k);
        if (!v.isEmpty()) parts << v;
    }
    if (parts.size() <= 1 && m_img->calibrated() && !m_img->reciprocal) parts << "FOV " + Units::formatLength(m_img->width * m_img->scaleX);
    QRectF bar(area.left(), area.bottom() - 24, area.width(), 24);
    p.fillRect(bar, QColor(10, 14, 20, 215));
    QFont f("Roboto Condensed");
    f.setPixelSize(14);
    p.setFont(f);
    pathText(p, bar.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, QFontMetricsF(f).elidedText(parts.join("   ·   "), Qt::ElideRight, bar.width() - 16), f, QColor(220, 228, 240));
}

void ImageView::contextMenuEvent(QContextMenuEvent* e) {
    QMenu m(this);
    m.addAction("Reset Zoom", QKeySequence("Home"), this, &ImageView::zoomFit);
    m.addAction("Zoom 1:1", QKeySequence("Ctrl+Home"), this, [this] { zoomTo(1.0 / devicePixelRatioF()); });
    m.addAction("Zoom In", QKeySequence("Ctrl++"), this, &ImageView::zoomIn);
    m.addAction("Zoom Out", QKeySequence("Ctrl+-"), this, &ImageView::zoomOut);
    m.addAction("Zoom to export view", this, &ImageView::zoomFill);
    auto* sync = m.addAction("Synchronize Zoom");
    sync->setCheckable(true);
    sync->setChecked(s_syncZoom);
    connect(sync, &QAction::toggled, this, [this](bool on) { s_syncZoom = on; if (on) broadcastView(); });
    m.addSeparator();
    auto* interp = m.addAction("Use Interpolation");
    interp->setCheckable(true);
    interp->setChecked(s_interpolate);
    connect(interp, &QAction::toggled, this, [](bool on) { s_interpolate = on; updateAll(); });
    auto* sbMenu = m.addMenu("Scale bar");
    auto* sbShow = sbMenu->addAction("Show");
    sbShow->setCheckable(true);
    sbShow->setChecked(m_scaleBar);
    connect(sbShow, &QAction::toggled, this, [this](bool on) { setScaleBarVisible(on); });
    sbMenu->addSeparator();
    auto* posGroup = new QActionGroup(sbMenu);
    const QStringList corners = Render::scaleBarPositionNames();
    for (int i = 0; i < corners.size(); ++i) {
        auto* a = sbMenu->addAction(corners[i]);
        a->setCheckable(true);
        a->setChecked(s_scaleCorner == i);
        posGroup->addAction(a);
        connect(a, &QAction::triggered, this, [i] { s_scaleCorner = i; saveScaleBarSettings(); updateAll(); });
    }
    sbMenu->addSeparator();
    auto* sizeGroup = new QActionGroup(sbMenu);
    const std::pair<const char*, double> sizes[] = {{"Small", 0.75}, {"Medium", 1.0}, {"Large", 1.4}};
    for (auto [n, v] : sizes) {
        auto* a = sbMenu->addAction(n);
        a->setCheckable(true);
        a->setChecked(std::fabs(s_scaleSize - v) < 1e-6);
        sizeGroup->addAction(a);
        double vv = v;
        connect(a, &QAction::triggered, this, [vv] { s_scaleSize = vv; saveScaleBarSettings(); updateAll(); });
    }
    auto* textMenu = sbMenu->addMenu("Text size");
    auto* textGroup = new QActionGroup(textMenu);
    for (const auto& [n, v] : Render::scaleBarTextSizes()) {
        auto* a = textMenu->addAction(n);
        a->setCheckable(true);
        a->setChecked(std::fabs(s_scaleText - v) < 1e-6);
        textGroup->addAction(a);
        const double vv = v;
        connect(a, &QAction::triggered, this, [vv] { s_scaleText = vv; saveScaleBarSettings(); updateAll(); });
    }
    sbShow->setIconVisibleInMenu(false);
    auto* dataBar = m.addAction("Data bar");
    dataBar->setCheckable(true);
    dataBar->setChecked(s_dataBar);
    connect(dataBar, &QAction::toggled, this, [](bool on) { s_dataBar = on; updateAll(); });
    auto* cross = m.addAction("Crosshair", QKeySequence("Shift+F5"));
    cross->setCheckable(true);
    cross->setChecked(m_crosshair);
    connect(cross, &QAction::toggled, this, &ImageView::setCrosshair);
    auto* labels = m.addAction("Labels");
    labels->setCheckable(true);
    labels->setChecked(s_labels);
    connect(labels, &QAction::toggled, this, [](bool on) { s_labels = on; updateAll(); });
    m.addSeparator();
    m.addAction("Copy", QKeySequence("Ctrl+C"), this, &ImageView::copyRequested);
    m.addAction("Export...", QKeySequence("Ctrl+E"), this, &ImageView::exportRequested);
    m.addAction("Properties...", QKeySequence("Alt+Return"), this, &ImageView::propertiesRequested);
    if (m_offerSide) {
        m.addSeparator();
        m.addAction("Side view: FFT / filter next to the image (Ctrl+Shift+V)", this, &ImageView::sideViewRequested);
    }
    if (m_offerSaed && m_img && !m_img->isComplex()) {
        m.addSeparator();
        auto* a = m.addAction(m_img->reciprocal ? "Index as diffraction pattern (SAED)…" : "Index as diffraction pattern (SAED, enter calibration)…",
                              this, &ImageView::saedRequested);
        a->setToolTip("Open this image (e.g. a crop of a pattern) in the SAED indexing workspace");
    }
    m.exec(e->globalPos());
}
