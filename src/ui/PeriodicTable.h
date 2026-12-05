#pragma once
#include <QWidget>
#include <map>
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
    // EDX: right-click an element to choose the X-ray line used for its map and quantification.
    void setLineChoice(bool on) { m_lineChoice = on; }
    // chosen lines (z → line name, e.g. "La"); elements not listed use the automatic main line
    void setLines(const std::map<int, QString>& lines);
    // limits for choosable lines: beam energy (kV) and the spectrum's upper energy (keV)
    void setLimits(double e0, double maxKeV) { m_e0 = e0; m_maxKeV = maxKeV; }
    // the right-click menu of z (caller owns it) and what choosing an entry does (also used by screenshot hooks)
    class QMenu* buildLineMenu(int z);
    void chooseLine(int z, const QString& line);
    QWidget* button(int z) const;
signals:
    void toggled(int z, bool on);
    void autoIdRequested();
    void clearRequested();
    void lineChosen(int z, const QString& line);  // empty line = automatic
protected:
    bool eventFilter(QObject* o, QEvent* e) override;
private:
    void showInfo(int z);
    QString lineOf(int z) const;
    std::set<int> m_sel;
    std::map<int, QString> m_lines;
    bool m_lineChoice = false;
    double m_e0 = 200, m_maxKeV = 20;
    QToolButton* m_btn[120] = {};
    QLabel* m_info;
};
