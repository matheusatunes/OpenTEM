#include "ui/PaletteMenu.h"
#include "ui/Theme.h"
#include <QApplication>
#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QWidgetAction>

namespace {
// One menu row: tick, a large swatch strip and the palette name (menu icons are tiny squares).
class PaletteRow : public QWidget {
public:
    PaletteRow(const QList<QColor>& colors, const QString& name, bool current, std::function<void()> onPick)
        : m_colors(colors), m_name(name), m_current(current), m_pick(std::move(onPick)) {
        setMouseTracking(true);
        setMinimumHeight(30);
        setMinimumWidth(swatchW() + 40 + QFontMetrics(font()).horizontalAdvance(name) + 24);
    }
protected:
    int swatchW() const { return std::min<int>(int(m_colors.size()), 9) * 22; }
    void enterEvent(QEnterEvent*) override { m_hover = true; update(); }
    void leaveEvent(QEvent*) override { m_hover = false; update(); }
    void mouseReleaseEvent(QMouseEvent*) override {
        // close the whole menu cascade, then apply
        while (QWidget* w = QApplication::activePopupWidget()) w->close();
        if (m_pick) m_pick();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (m_hover) p.fillRect(rect(), Theme::highlight());
        if (m_current) {
            p.setPen(QPen(Theme::accent(), 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(QPolygonF({QPointF(9, 15), QPointF(13, 19), QPointF(21, 10)}));
        }
        const int n = std::min<int>(int(m_colors.size()), 9);
        for (int i = 0; i < n; ++i) {
            QRectF r(30 + i * 22, 5, 20, height() - 10);
            p.setPen(QPen(QColor(0, 0, 0, 90), 1));
            p.setBrush(m_colors[i]);
            p.drawRoundedRect(r, 3, 3);
        }
        p.setPen(m_hover ? QColor(Qt::white) : Theme::text());
        QFont f = font();
        f.setBold(m_current);
        p.setFont(f);
        p.drawText(QRectF(30 + swatchW() + 10, 0, width(), height()), Qt::AlignVCenter | Qt::AlignLeft, m_name);
    }
private:
    QList<QColor> m_colors;
    QString m_name;
    bool m_current = false, m_hover = false;
    std::function<void()> m_pick;
};
}  // namespace

namespace PaletteMenu {
void fill(QMenu& m, const QList<Palettes::Palette>& all, const QString& current, const std::function<void(const QString&)>& apply) {
    auto swatch = [](const QList<QColor>& c) {
        const int n = std::min<int>(int(c.size()), 9), w = 12;
        QPixmap pm(n * w, 14);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        for (int i = 0; i < n; ++i) p.fillRect(QRect(i * w, 0, w - 1, 14), c[i]);
        return QIcon(pm);
    };
    m.setToolTipsVisible(true);
    auto add = [&](QMenu* menu, const Palettes::Palette& p) {
        const QString key = p.key();
        auto* wa = new QWidgetAction(menu);
        auto* row = new PaletteRow(p.colors, p.name, key == current, [apply, key] { apply(key); });
        row->setToolTip(p.description);
        wa->setDefaultWidget(row);
        menu->addAction(wa);
    };
    QStringList collections;
    for (const auto& p : all)
        if (!collections.contains(p.collection)) collections << p.collection;
    for (const QString& c : collections) {
        QList<Palettes::Palette> ps;
        for (const auto& p : all)
            if (p.collection == c) ps << p;
        QMenu* sub = m.addMenu(swatch(ps.first().colors), QString("%1  (%2)").arg(c).arg(ps.size()));
        sub->setToolTipsVisible(true);
        if (ps.size() <= 30) {
            for (const auto& p : ps) add(sub, p);
        } else {  // long collections (e.g. a large user palette file): groups of ten
            for (int i = 0; i < ps.size(); i += 10) {
                const QString a = ps[i].name, b = ps[std::min<int>(i + 9, ps.size() - 1)].name;
                auto shortName = [](const QString& n) { return n.size() > 18 ? n.left(17) + "…" : n; };
                QMenu* g = sub->addMenu(QString("%1  …  %2").arg(shortName(a), shortName(b)));
                g->setToolTipsVisible(true);
                for (int k = i; k < std::min<int>(i + 10, ps.size()); ++k) add(g, ps[k]);
            }
        }
    }
}
}  // namespace PaletteMenu
