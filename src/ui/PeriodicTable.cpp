#include "PeriodicTable.h"
#include "Theme.h"
#include "core/Xray.h"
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
        "QToolButton:disabled { color:#4a5668; }";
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

void PeriodicTable::showInfo(int z) {
    auto ml = Xray::mainLine(z);
    QString lines;
    for (auto& l : Xray::lines(z, 0.3)) lines += QString("%1 %2  ").arg(Xray::pretty(l.name)).arg(l.energy, 0, 'f', 3);
    m_info->setText(QString(Theme::css("<b style='font-size:13pt'>%1</b> &nbsp;%2 &nbsp;<span style='color:#8a98ad'>Z = %3 · A = %4</span><br>"
                            "<span style='color:#3fd3ff'>%5</span>"))
                        .arg(Xray::symbol(z), Xray::name(z)).arg(z).arg(Xray::atomicWeight(z), 0, 'f', 2).arg(lines.isEmpty() ? "no lines" : lines + "keV"));
}

bool PeriodicTable::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::Enter) {
        int z = o->property("z").toInt();
        if (z > 0) showInfo(z);
    }
    return QWidget::eventFilter(o, e);
}
