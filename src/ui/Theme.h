#pragma once
#include <QColor>
#include <QString>
#include <QWidget>
#include <QToolButton>
#include <QVBoxLayout>

class QApplication;
class QTableView;

namespace Theme {
void apply(QApplication& app);  // reads the saved choice ("ui/theme", see available()) — call once, before any widget exists
bool isLight();                 // running theme has a light background (dark ink)
QList<QPair<QString, QString>> available();  // (key, menu label) of every theme
QString themeName();            // saved theme key (may differ from the running theme until restart)
QString runningName();          // key of the running theme
void saveThemeName(const QString& name);
// Map the dark-theme colours inside an inline style sheet to the running theme (identity in dark mode).
QString css(const QString& darkSheet);
// One source-palette colour (as written in the sheets, e.g. "#3fd3ff") in the running theme.
QColor c(const char* sourceHex, int alpha = 255);
QColor bg();       // main background
QColor panel();    // dock panels
QColor canvas();   // image area
QColor line();
QColor text();
QColor textDim();
QColor accent();     // main accent (dark: X-MAT orange)
QColor accent2();    // second accent
QColor highlight();  // selection background
inline QColor roi() { return QColor(0xff, 0xc5, 0x33); }  // gold (icon atom) — drawn on images, same in both themes
// Table columns the user can drag to resize (double-click a divider to fit one column),
// with a right-click header menu "Autofit columns" / "Stretch to width".
void makeColumnsResizable(QTableView* t);
// Fit every column to its contents (call after filling the table).
void autofitColumns(QTableView* t);
}

// A titled, collapsible section like the side panels of microscope software.
class Section : public QWidget {
    Q_OBJECT
public:
    Section(const QString& title, QWidget* content, QWidget* parent = nullptr, bool expanded = true);
    void setExpanded(bool e);
private:
    QToolButton* m_header;
    QWidget* m_content;
};
