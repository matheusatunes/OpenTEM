#include "PeriodicTable.h"
#include "Theme.h"
#include "core/EdsQuant.h"
#include "core/Xray.h"
#include <QContextMenuEvent>
#include <QMenu>
#include <QStyle>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

PeriodicTable::PeriodicTable(QWidget* parent) : QWidget(parent) {
    auto* grid = new QGridLayout;
    grid->setSpacing(1);
    grid->setContentsMargins(0, 0, 0, 0);
    const QString style =
        "QToolButton { background:#222c39; color:#c9d4e3; border:1px solid #2b3644; border-radius:3px; padding:0; font-size:8pt; }"
        "QToolButton:hover { border-color:#3fd3ff; }"
        "QToolButton:checked { background:#1f6f93; color:white; border-color:#3fd3ff; font-weight:600; }"
        "QToolButton:disabled { color:#4a5668; }"
        "QToolButton[ownLine=\"true\"] { border-bottom:3px solid #ffffff; }";
    for (int z = 1; z <= Xray::maxZ() && z < 120; ++z) {
        auto pos = Xray::gridPos(z);
        auto* b = new QToolButton;
        b->setText(Xray::symbol(z));
        b->setCheckable(true);
        b->setFixedSize(19, 17);
        b->setStyleSheet(Theme::css(style));
        auto ml = Xray::mainLine(z);
        b->setEnabled(z >= 4 && ml.energy > 0.1);
        b->setToolTip(QString("%1  %2 (Z = %3)\nMap line: %4 %5 keV").arg(Xray::symbol(z), Xray::name(z)).arg(z).arg(Xray::pretty(ml.name)).arg(ml.energy, 0, 'f', 3));
        b->installEventFilter(this);
        b->setProperty("z", z);
        connect(b, &QToolButton::toggled, this, [this, z](bool on) {
            if (on) m_sel.insert(z); else m_sel.erase(z);
            showInfo(z);
            emit toggled(z, on);
        });
        grid->addWidget(b, pos.first + (pos.first >= 8 ? 0 : 0), pos.second);
        m_btn[z] = b;
    }
    grid->setRowMinimumHeight(7, 6);
    m_info = new QLabel;
    m_info->setMinimumHeight(52);
    m_info->setStyleSheet(Theme::css("color:#d8e0ec; background:#161d26; border-radius:4px; padding:4px;"));
    auto* autoId = new QPushButton("Auto ID");
    autoId->setToolTip("Identify elements from the peaks of the sum spectrum");
    auto* clear = new QPushButton("Clear");
    auto* top = new QHBoxLayout;
    top->addWidget(m_info, 1);
    auto* bl = new QVBoxLayout;
    bl->addWidget(autoId);
    bl->addWidget(clear);
    top->addLayout(bl);
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(6, 6, 6, 6);
    l->addLayout(top);
    l->addLayout(grid);
    connect(autoId, &QPushButton::clicked, this, &PeriodicTable::autoIdRequested);
    connect(clear, &QPushButton::clicked, this, &PeriodicTable::clearRequested);
    showInfo(14);
}

void PeriodicTable::setSelected(const std::set<int>& zs) {
    m_sel = zs;
    for (int z = 1; z < 120; ++z)
        if (m_btn[z]) {
            QSignalBlocker b(m_btn[z]);
            m_btn[z]->setChecked(zs.count(z) > 0);
        }
}

void PeriodicTable::setLines(const std::map<int, QString>& lines) {
    m_lines = lines;
    for (int z = 1; z < 120; ++z) {
        if (!m_btn[z]) continue;
        auto it = m_lines.find(z);
        const bool own = m_lineChoice && it != m_lines.end() && !it->second.isEmpty() && it->second != Xray::mainLine(z).name;
        if (m_btn[z]->property("ownLine").toBool() != own) {
            m_btn[z]->setProperty("ownLine", own);
            m_btn[z]->style()->unpolish(m_btn[z]);
            m_btn[z]->style()->polish(m_btn[z]);
        }
    }
}

QString PeriodicTable::lineOf(int z) const {
    auto it = m_lines.find(z);
    return it == m_lines.end() ? QString() : it->second;
}

void PeriodicTable::showInfo(int z) {
    QString lines;
    for (auto& l : Xray::lines(z, 0.3)) lines += QString("%1 %2  ").arg(Xray::pretty(l.name)).arg(l.energy, 0, 'f', 3);
    QString extra;
    if (m_lineChoice) {
        const Xray::Line q = EdsQuant::lineFor(z, lineOf(z));
        extra = QString("<br>Quantified with <b>%1 %2 keV</b>%3")
                    .arg(Xray::pretty(q.name)).arg(q.energy, 0, 'f', 3)
                    .arg(lineOf(z).isEmpty() ? QString(" (automatic)") : QString());
        // lines of the selected elements on top of it, then the main lines of every other element close to it
        std::vector<int> sel(m_sel.begin(), m_sel.end());
        QStringList hits;
        for (const auto& o : EdsQuant::interferences(z, q, sel, m_maxKeV))
            hits << QString("<b>%1 %2</b>").arg(Xray::symbol(o.zOther), Xray::pretty(o.other.name));
        std::vector<int> rest;
        for (int k = 4; k <= Xray::maxZ() && k < 120; ++k) if (!m_sel.count(k) && m_btn[k] && m_btn[k]->isEnabled()) rest.push_back(k);
        int more = 0;
        for (const auto& o : EdsQuant::interferences(z, q, rest, m_maxKeV, 0.5, 0.5)) {
            if (hits.size() < 7) hits << QString("%1 %2").arg(Xray::symbol(o.zOther), Xray::pretty(o.other.name));
            else ++more;
        }
        if (more) hits << QString("+%1").arg(more);
        if (!hits.isEmpty())
            extra += QString("<br><span style='color:#ffb347'>⚠ Close lines: %1</span>").arg(hits.join(", "));
        extra += "<br><span style='color:#8a98ad'>Right-click an element to choose its line (K, L, M).</span>";
    }
    m_info->setText(QString(Theme::css("<b style='font-size:13pt'>%1</b> &nbsp;%2 &nbsp;<span style='color:#8a98ad'>Z = %3 · A = %4</span><br>"
                            "<span style='color:#3fd3ff'>%5</span>%6"))
                        .arg(Xray::symbol(z), Xray::name(z)).arg(z).arg(Xray::atomicWeight(z), 0, 'f', 2)
                        .arg(lines.isEmpty() ? "no lines" : lines + "keV", Theme::css(extra)));
}

void PeriodicTable::chooseLine(int z, const QString& name) {
    if (name.isEmpty()) m_lines.erase(z); else m_lines[z] = name;
    setLines(m_lines);
    if (!m_sel.count(z) && m_btn[z]) m_btn[z]->setChecked(true);  // choosing a line also selects the element
    emit lineChosen(z, name);
    showInfo(z);
}

QMenu* PeriodicTable::buildLineMenu(int z) {
    auto* mp = new QMenu(this);
    QMenu& m = *mp;
    m.setToolTipsVisible(true);
    const Xray::Line ml = Xray::mainLine(z);
    const QString cur = lineOf(z);
    // section headers as disabled bold rows (QMenu::addSection draws only a separator in most styles)
    auto header = [&m](const QString& t, bool sep) {
        if (sep) m.addSeparator();
        QAction* h = m.addAction(t);
        h->setEnabled(false);
        QFont f = h->font();
        f.setBold(true);
        h->setFont(f);
    };
    header(QString("%1 — X-ray line for map and quantification").arg(Xray::symbol(z)), false);
    std::vector<int> others;
    for (int k : m_sel) if (k != z) others.push_back(k);
    auto warn = [&](const Xray::Line& l) {
        QStringList w;
        for (const auto& o : EdsQuant::interferences(z, l, others, m_maxKeV))
            w << QString("%1 %2").arg(Xray::symbol(o.zOther), Xray::pretty(o.other.name));
        return w;
    };
    auto add = [&](const QString& text, const QString& name, const Xray::Line& l) {
        const QStringList w = warn(l);
        QAction* a = m.addAction(text + (w.isEmpty() ? QString() : QString("   ⚠ overlaps %1").arg(w.join(", "))));
        a->setCheckable(true);
        a->setChecked(cur == name);
        if (!w.isEmpty())
            a->setToolTip(QString("Within one detector FWHM (%1 eV) of a line of a selected element: the window integrates both. "
                                  "Choose another line or use the optimized fit (overlap deconvolution).").arg(Xray::fwhm(l.energy) * 1000, 0, 'f', 0));
        connect(a, &QAction::triggered, this, [this, z, name] { chooseLine(z, name); });
    };
    add(QString("Automatic — %1 %2 keV").arg(Xray::pretty(ml.name)).arg(ml.energy, 0, 'f', 3), QString(), ml);
    QChar fam;
    const auto ls = EdsQuant::choosableLines(z, m_e0, m_maxKeV);
    for (const auto& l : ls) {
        if (l.name[0] != fam) { fam = l.name[0]; header(QString("%1 family").arg(fam), true); }
        add(QString("%1   %2 keV").arg(Xray::pretty(l.name)).arg(l.energy, 0, 'f', 3), l.name, l);
    }
    if (ls.empty()) m.addAction(QString("No line between 0.1 keV and %1 keV at %2 kV").arg(m_maxKeV, 0, 'f', 1).arg(m_e0, 0, 'f', 0))->setEnabled(false);
    return mp;
}

bool PeriodicTable::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::ContextMenu && m_lineChoice) {
        int z = o->property("z").toInt();
        auto* b = z > 0 && z < 120 ? m_btn[z] : nullptr;
        if (b && b->isEnabled()) {
            QMenu* m = buildLineMenu(z);
            m->exec(static_cast<QContextMenuEvent*>(e)->globalPos());
            m->deleteLater();
            return true;
        }
    }
    if (e->type() == QEvent::Enter) {
        int z = o->property("z").toInt();
        if (z > 0) showInfo(z);
    }
    return QWidget::eventFilter(o, e);
}

QWidget* PeriodicTable::button(int z) const { return z > 0 && z < 120 ? m_btn[z] : nullptr; }
