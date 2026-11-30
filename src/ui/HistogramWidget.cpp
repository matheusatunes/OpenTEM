#include "HistogramWidget.h"
#include "Theme.h"
#include "core/Colormaps.h"
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

HistogramWidget::HistogramWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(110);
    setMouseTracking(true);
}

void HistogramWidget::setHistogram(const std::vector<double>& h, double lo, double hi) {
    m_h = h;
    m_lo = lo;
    m_hi = hi > lo ? hi : lo + 1;
    update();
}

void HistogramWidget::setLevels(double vmin, double vmax, double gamma) {
    m_vmin = vmin;
    m_vmax = vmax;
    m_gamma = gamma;
    update();
}

QRectF HistogramWidget::plotRect() const { return QRectF(6, 6, width() - 12, height() - 24); }

double HistogramWidget::valueToX(double v) const {
    QRectF r = plotRect();
    return r.left() + (v - m_lo) / (m_hi - m_lo) * r.width();
}

double HistogramWidget::xToValue(double x) const {
    QRectF r = plotRect();
    return m_lo + (x - r.left()) / r.width() * (m_hi - m_lo);
}

void HistogramWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), Theme::canvas());
    QRectF r = plotRect();
    p.setPen(QPen(Theme::line(), 1));
    p.drawRect(r);
    if (!m_h.empty()) {
        double mx = 0;
        for (double v : m_h) mx = std::max(mx, std::log1p(v));
        if (mx > 0) {
            QPainterPath path;
            path.moveTo(r.left(), r.bottom());
            for (size_t i = 0; i < m_h.size(); ++i) {
                double x = r.left() + (i + 0.5) / m_h.size() * r.width();
                double y = r.bottom() - std::log1p(m_h[i]) / mx * r.height();
                path.lineTo(x, y);
            }
            path.lineTo(r.right(), r.bottom());
            path.closeSubpath();
            QLinearGradient g(r.topLeft(), r.bottomLeft());
            g.setColorAt(0, Theme::c("#3fd3ff", 220));
            g.setColorAt(1, Theme::isLight() ? QColor(42, 107, 216, 120) : Theme::c("#1792c4", 120));
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawPath(path);
        }
    }
    // gamma / transfer curve between the handles
    double x0 = valueToX(m_vmin), x1 = valueToX(m_vmax);
    QPainterPath curve;
    curve.moveTo(r.left(), r.bottom());
    curve.lineTo(std::clamp(x0, r.left(), r.right()), r.bottom());
    for (int i = 0; i <= 64; ++i) {
        double t = i / 64.0;
        double x = x0 + t * (x1 - x0);
        double y = r.bottom() - std::pow(t, 1.0 / std::max(0.05, m_gamma)) * r.height();
        if (x >= r.left() && x <= r.right()) curve.lineTo(x, y);
    }
    curve.lineTo(std::clamp(x1, r.left(), r.right()), r.top());
    curve.lineTo(r.right(), r.top());
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(Theme::roi(), 1.5));
    p.drawPath(curve);
    // handles
    for (double x : {x0, x1}) {
        if (x < r.left() - 1 || x > r.right() + 1) continue;
        p.setPen(QPen(Theme::roi(), 1.5, Qt::DashLine));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        QPolygonF tri;
        tri << QPointF(x, r.bottom()) << QPointF(x - 5, r.bottom() + 8) << QPointF(x + 5, r.bottom() + 8);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::roi());
        p.drawPolygon(tri);
    }
    // colormap strip
    QImage strip = Colormaps::preview(m_cmap, 256, 1);
    QRectF sr(r.left(), height() - 6, r.width(), 4);
    double sx0 = std::clamp(x0, r.left(), r.right()), sx1 = std::clamp(x1, r.left(), r.right());
    p.fillRect(QRectF(r.left(), sr.top(), sx0 - r.left(), sr.height()), QColor(strip.pixel(0, 0)));
    p.drawImage(QRectF(sx0, sr.top(), std::max(1.0, sx1 - sx0), sr.height()), strip);
    p.fillRect(QRectF(sx1, sr.top(), r.right() - sx1, sr.height()), QColor(strip.pixel(255, 0)));
}

void HistogramWidget::mousePressEvent(QMouseEvent* e) {
    double x = e->position().x();
    double d0 = std::fabs(x - valueToX(m_vmin)), d1 = std::fabs(x - valueToX(m_vmax));
    if (std::min(d0, d1) < 8) m_dragHandle = d0 < d1 ? 0 : 1;
    else if (x > valueToX(m_vmin) && x < valueToX(m_vmax)) m_dragHandle = 2;
    else m_dragHandle = -1;
    m_pressX = x;
    m_pressMin = m_vmin;
    m_pressMax = m_vmax;
}

void HistogramWidget::mouseMoveEvent(QMouseEvent* e) {
    double x = e->position().x();
    if (m_dragHandle < 0) {
        double d = std::min(std::fabs(x - valueToX(m_vmin)), std::fabs(x - valueToX(m_vmax)));
        setCursor(d < 8 ? Qt::SizeHorCursor : Qt::ArrowCursor);
        return;
    }
    double v = xToValue(x);
    if (m_dragHandle == 0) m_vmin = std::min(v, m_vmax - (m_hi - m_lo) * 1e-4);
    else if (m_dragHandle == 1) m_vmax = std::max(v, m_vmin + (m_hi - m_lo) * 1e-4);
    else {
        double dv = xToValue(x) - xToValue(m_pressX);
        m_vmin = m_pressMin + dv;
        m_vmax = m_pressMax + dv;
    }
    update();
    emit levelsDragged(m_vmin, m_vmax);
}

void HistogramWidget::mouseReleaseEvent(QMouseEvent*) { m_dragHandle = -1; }
