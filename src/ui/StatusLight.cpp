#include "StatusLight.h"
#include "Theme.h"
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>

StatusLight::StatusLight(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumHeight(46);
    m_flash.setStartValue(1.0);
    m_flash.setEndValue(0.0);
    m_flash.setDuration(900);
    m_flash.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_flash, &QVariantAnimation::valueChanged, this, [this] { update(); });
}

QColor StatusLight::color(State s) {
    switch (s) {
    case Good: return QColor(0x39, 0xe0, 0x8a);
    case Partial: return QColor(0xff, 0xc2, 0x33);
    case Bad: return QColor(0xff, 0x4d, 0x5e);
    default: return Theme::c("#6b7a8f");
    }
}

static void drawLed(QPainter& p, QPointF c, double r, const QColor& col, bool lit, double flash) {
    if (lit) {  // outer glow
        QRadialGradient glow(c, r * (2.6 + 1.6 * flash));
        QColor g = col;
        g.setAlphaF(0.55 + 0.35 * flash);
        glow.setColorAt(0, g);
        g.setAlphaF(0);
        glow.setColorAt(1, g);
        p.setPen(Qt::NoPen);
        p.setBrush(glow);
        p.drawEllipse(c, r * (2.6 + 1.6 * flash), r * (2.6 + 1.6 * flash));
    }
    QRadialGradient body(c + QPointF(-r * 0.35, -r * 0.4), r * 1.3);
    body.setColorAt(0, lit ? col.lighter(170) : col.lighter(120));
    body.setColorAt(0.45, col);
    body.setColorAt(1, col.darker(lit ? 190 : 260));
    p.setBrush(body);
    p.setPen(QPen(col.darker(250), 1));
    p.drawEllipse(c, r, r);
    // specular highlight
    QRadialGradient hi(c + QPointF(-r * 0.3, -r * 0.45), r * 0.55);
    hi.setColorAt(0, QColor(255, 255, 255, lit ? 200 : 90));
    hi.setColorAt(1, QColor(255, 255, 255, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(hi);
    p.drawEllipse(c + QPointF(-r * 0.3, -r * 0.45), r * 0.55, r * 0.45);
}

QIcon StatusLight::ledIcon(State s) {
    QIcon icon;
    for (int px : {16, 32}) {
        QPixmap pm(px, px);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        drawLed(p, QPointF(px / 2.0, px / 2.0), px * 0.26, color(s), s != Idle, 0);
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

void StatusLight::setState(State s, const QString& title, const QString& detail) {
    const bool changed = s != m_state;
    m_state = s;
    m_title = title;
    m_detail = detail;
    setToolTip(detail.isEmpty() ? title : title + "\n" + detail);
    if (changed) {
        if (s != Idle) m_flash.start();
        emit stateChanged(s);
    }
    update();
}

void StatusLight::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor col = color(m_state);
    const double flash = m_flash.state() == QAbstractAnimation::Running ? m_flash.currentValue().toDouble() : 0.0;
    // pill
    QRectF r = QRectF(rect()).adjusted(1, 3, -1, -3);
    QLinearGradient bg(r.topLeft(), r.bottomLeft());
    bg.setColorAt(0, Theme::panel());
    bg.setColorAt(1, Theme::isLight() ? QColor(0xe3, 0xe8, 0xef) : Theme::c("#18202a"));
    QColor edge = col;
    edge.setAlphaF(m_state == Idle ? 0.35 : 0.75);
    p.setPen(QPen(edge, 1.2));
    p.setBrush(bg);
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    // tinted wash behind the LED
    if (m_state != Idle) {
        QLinearGradient wash(r.topLeft(), r.topRight());
        QColor w = col;
        w.setAlphaF(0.16 + 0.2 * flash);
        wash.setColorAt(0, w);
        w.setAlphaF(0);
        wash.setColorAt(0.55, w);
        p.setPen(Qt::NoPen);
        p.setBrush(wash);
        p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    }
    const double ledR = r.height() * 0.24;
    const QPointF c(r.left() + r.height() / 2 + 2, r.center().y());
    drawLed(p, c, ledR, col, m_state != Idle, flash);
    // text
    const double tx = c.x() + ledR + 12;
    QFont f = font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() * 1.05);
    p.setFont(f);
    p.setPen(m_state == Idle ? Theme::c("#a9b6c8") : col.lighter(115));
    const QRectF tr(tx, r.top(), r.right() - tx - 12, m_detail.isEmpty() ? r.height() : r.height() / 2 + 2);
    p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(f).elidedText(m_title, Qt::ElideRight, int(tr.width())));
    if (!m_detail.isEmpty()) {
        QFont d = font();
        d.setPointSizeF(d.pointSizeF() * 0.88);
        p.setFont(d);
        p.setPen(Theme::c("#a9b6c8"));
        const QRectF dr(tx, r.center().y() - 1, r.right() - tx - 12, r.height() / 2);
        p.drawText(dr, Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(d).elidedText(m_detail, Qt::ElideRight, int(dr.width())));
    }
}
