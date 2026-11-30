#include "TileTabs.h"
#include "Theme.h"
#include <QApplication>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QTabBar>
#include <QVBoxLayout>

TileTabs::TileTabs(QWidget* parent) : QWidget(parent) {
    m_bar = new QTabBar;
    m_bar->setExpanding(false);
    m_bar->setElideMode(Qt::ElideRight);
    m_area = new QWidget;
    m_grid = new QGridLayout(m_area);
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setSpacing(4);
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    l->addWidget(m_bar);
    l->addWidget(m_area, 1);

    connect(m_bar, &QTabBar::currentChanged, this, [this](int i) {
        relayout();
        emit currentChanged(i);
    });
    connect(m_bar, &QTabBar::tabCloseRequested, this, &TileTabs::tabCloseRequested);
    connect(m_bar, &QTabBar::tabMoved, this, [this](int from, int to) {
        m_pages.move(from, to);
        relayout();
    });
    // Clicking into a tile makes it the current tab.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) { onFocusChanged(now); });
}

int TileTabs::insertTab(int index, QWidget* w, const QString& title) {
    index = std::clamp(index, 0, count());
    auto* tile = new QFrame(m_area);
    tile->setObjectName("tile");
    auto* v = new QVBoxLayout(tile);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* hdr = new QLabel(title);
    hdr->setCursor(Qt::PointingHandCursor);
    hdr->installEventFilter(this);
    v->addWidget(hdr);
    v->addWidget(w, 1);
    tile->hide();
    // closeTab() deletes the page after removeTab(); take the (now empty) tile with it.
    connect(w, &QObject::destroyed, tile, &QObject::deleteLater);
    m_pages.insert(index, {w, tile, hdr});
    int i = m_bar->insertTab(index, title);  // may emit currentChanged → relayout
    relayout();
    return i;
}

void TileTabs::removeTab(int index) {
    if (index < 0 || index >= count()) return;
    Page p = m_pages.takeAt(index);
    m_grid->removeWidget(p.tile);
    p.tile->hide();
    m_bar->removeTab(index);
    relayout();
}

QWidget* TileTabs::widget(int index) const { return index >= 0 && index < count() ? m_pages[index].w : nullptr; }

int TileTabs::indexOf(const QWidget* w) const {
    for (int i = 0; i < count(); ++i)
        if (m_pages[i].w == w) return i;
    return -1;
}

int TileTabs::currentIndex() const { return m_bar->currentIndex(); }
void TileTabs::setCurrentIndex(int index) { m_bar->setCurrentIndex(index); }

void TileTabs::setTabText(int index, const QString& t) {
    if (index < 0 || index >= count()) return;
    m_bar->setTabText(index, t);
    m_pages[index].title->setText(t);
}
void TileTabs::setTabToolTip(int index, const QString& t) {
    if (index < 0 || index >= count()) return;
    m_bar->setTabToolTip(index, t);
    m_pages[index].title->setToolTip(t);
}
void TileTabs::setTabIcon(int index, const QIcon& icon) {
    if (index >= 0 && index < count()) m_bar->setTabIcon(index, icon);
}
void TileTabs::setDocumentMode(bool on) { m_bar->setDocumentMode(on); }
void TileTabs::setMovable(bool on) { m_bar->setMovable(on); }
void TileTabs::setTabsClosable(bool on) { m_bar->setTabsClosable(on); }

void TileTabs::setCells(const QList<QRect>& cells) {
    if (cells.isEmpty() || cells == m_cells) return;
    m_cells = cells;
    relayout();
}

QList<QWidget*> TileTabs::visiblePages() const {
    QList<QWidget*> out;
    for (const Page& p : m_pages)
        if (p.tile->isVisibleTo(m_area)) out << p.w;
    return out;
}

void TileTabs::relayout() {
    while (auto* it = m_grid->takeAt(0)) delete it;
    for (int c = 0; c < m_grid->columnCount(); ++c) m_grid->setColumnStretch(c, 0);
    for (int r = 0; r < m_grid->rowCount(); ++r) m_grid->setRowStretch(r, 0);
    const int n = count(), cur = currentIndex();
    if (n == 0) return;
    const int cells = int(m_cells.size());
    // Which tabs are on screen: the block of `cells` tabs containing the current one
    // (the last block is shifted back so it stays full).
    int first = 0, last = n - 1;
    if (n > cells) {
        first = (std::max(0, cur) / cells) * cells;
        last = std::min(n, first + cells) - 1;
        if (last - first + 1 < cells) first = std::max(0, last - cells + 1);
    }
    if (!tiled()) first = last = std::max(0, cur);
    // hide first, then show: never more GL views on screen than needed
    for (int i = 0; i < n; ++i)
        if (i < first || i > last) m_pages[i].tile->hide();
    for (int i = first; i <= last; ++i) {
        const Page& p = m_pages[i];
        const QRect& c = m_cells[i - first];
        m_grid->addWidget(p.tile, c.y(), c.x(), c.height(), c.width());
        p.title->setVisible(tiled());
        const bool act = i == cur;
        p.title->setStyleSheet(Theme::css(act ? "background:#1f6f93; color:white; font-weight:600; padding:3px 8px;"
                                   : "background:#1c2430; color:#8a98ad; padding:3px 8px;"));
        p.tile->setStyleSheet(Theme::css(tiled() ? (act ? "QFrame#tile { border:1px solid #3fd3ff; }" : "QFrame#tile { border:1px solid #334052; }")
                                      : QString()));
        p.tile->show();
    }
    // Stretch every row/column of the layout, so unused cells stay as empty panes.
    int cols = 1, rows = 1;
    for (const QRect& c : m_cells) {
        cols = std::max(cols, c.x() + c.width());
        rows = std::max(rows, c.y() + c.height());
    }
    for (int c = 0; c < cols; ++c) m_grid->setColumnStretch(c, 1);
    for (int r = 0; r < rows; ++r) m_grid->setRowStretch(r, 1);
}

void TileTabs::onFocusChanged(QWidget* now) {
    if (!now || !tiled()) return;
    for (int i = 0; i < count(); ++i)
        if (m_pages[i].tile->isAncestorOf(now)) {
            if (i != currentIndex()) setCurrentIndex(i);
            return;
        }
}

bool TileTabs::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::MouseButtonPress)
        for (int i = 0; i < count(); ++i)
            if (m_pages[i].title == o) {
                setCurrentIndex(i);
                break;
            }
    return QWidget::eventFilter(o, e);
}
