#pragma once
#include <QList>
#include <QRect>
#include <QWidget>

class QTabBar;
class QGridLayout;
class QFrame;
class QLabel;

// Drop-in for the subset of QTabWidget that MainWindow uses, plus a tiled mode:
// with a cols × rows layout the pages are shown side by side in a grid (a tiled
// window layout). 1 × 1 is the classic one-tab-at-a-time view. When there are
// more tabs than cells, the grid shows the "page" of tiles that holds the current tab.
class TileTabs : public QWidget {
    Q_OBJECT
public:
    explicit TileTabs(QWidget* parent = nullptr);

    int addTab(QWidget* w, const QString& title) { return insertTab(count(), w, title); }
    int insertTab(int index, QWidget* w, const QString& title);
    void removeTab(int index);  // does not delete the widget (like QTabWidget)
    int count() const { return int(m_pages.size()); }
    QWidget* widget(int index) const;
    int indexOf(const QWidget* w) const;
    int currentIndex() const;
    QWidget* currentWidget() const { return widget(currentIndex()); }
    void setCurrentIndex(int index);
    void setTabText(int index, const QString& t);
    void setTabToolTip(int index, const QString& t);
    void setTabIcon(int index, const QIcon& icon);
    void setDocumentMode(bool on);
    void setMovable(bool on);
    void setTabsClosable(bool on);
    QTabBar* tabBar() const { return m_bar; }

    // Window layout: one rectangle per tile, in grid units (x = column, y = row,
    // width/height = spans). Tabs fill the cells in order; a single cell = plain tabs.
    void setCells(const QList<QRect>& cells);
    QList<QWidget*> visiblePages() const;

signals:
    void currentChanged(int index);
    void tabCloseRequested(int index);

private:
    struct Page {
        QWidget* w;
        QFrame* tile;
        QLabel* title;
    };
    void relayout();
    void onFocusChanged(QWidget* now);
    bool eventFilter(QObject* o, QEvent* e) override;

    QTabBar* m_bar;
    QWidget* m_area;
    QGridLayout* m_grid;
    QList<Page> m_pages;
    QList<QRect> m_cells{QRect(0, 0, 1, 1)};
    bool tiled() const { return m_cells.size() > 1; }
};
