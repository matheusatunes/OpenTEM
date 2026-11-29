#pragma once
#include <QWidget>
#include <set>

class QToolButton;
class QLabel;

// Compact periodic table for choosing elements (like microscope software).
class PeriodicTable : public QWidget {
    Q_OBJECT
public:
    explicit PeriodicTable(QWidget* parent = nullptr);
    void setSelected(const std::set<int>& zs);
    std::set<int> selected() const { return m_sel; }
signals:
    void toggled(int z, bool on);
    void autoIdRequested();
    void clearRequested();
protected:
    bool eventFilter(QObject* o, QEvent* e) override;
private:
    void showInfo(int z);
    std::set<int> m_sel;
    QToolButton* m_btn[120] = {};
    QLabel* m_info;
};
