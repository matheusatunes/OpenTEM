#pragma once
#include <map>
#include <functional>
#include "core/ImageData.h"
#include "core/EdsQuant.h"
#include <QColor>
#include <QWidget>
#include <vector>
#include <set>
#include <QStringList>

// Fast x–y plot (QPainter): several series, legend, labelled markers,
// wheel zoom / drag pan on x, double-click to reset.
class XYPlot : public QWidget {
    Q_OBJECT
public:
    struct Series {
        std::vector<double> x, y;
        QColor color;
        QString label;
        bool filled = false;
    };
    struct Marker {
        double x;
        QString label;
        QColor color;
        double weight = 1.0;  // relative height of the marker line (0–1)
    };
    explicit XYPlot(QWidget* parent = nullptr);
    void setData(std::vector<double> x, std::vector<double> y, bool resetView = true);  // single series
    void setSeries(std::vector<Series> s, bool resetView = false);
    void setMarkers(std::vector<Marker> m) { m_markers = std::move(m); update(); }
    struct Band {  // shaded x window (e.g. EELS background / signal windows)
        double a, b;
        QColor color;
        QString label;
    };
    void setBands(std::vector<Band> b) { m_bands = std::move(b); update(); }
    void setLabels(const QString& xl, const QString& yl) { m_xLabel = xl; m_yLabel = yl; update(); }
    QString xLabel() const { return m_xLabel; }
    void setLogY(bool on) { m_logY = on; update(); }
    bool logY() const { return m_logY; }
    void setFilled(bool on) { m_filled = on; for (auto& s : m_series) s.filled = on; update(); }
    void setXRange(double a, double b);
    void setFixedYRange(double a, double b) { m_fixY = true; m_fy0 = a; m_fy1 = b; update(); }
    void resetView();
    const std::vector<double>& xs() const;
    const std::vector<double>& ys() const;
    const std::vector<Series>& series() const { return m_series; }
    QSize sizeHint() const override { return {600, 260}; }
    // Right-click "Export data as CSV / TXT" (off unless a base file name is set).
    // `info` lines go into the TXT header (source file, settings, …).
    void enableDataExport(const QString& baseName, std::function<QStringList()> info = {});
    bool writeData(const QString& path, bool txt, QString* err) const;
    // Save the plot as shown (PNG at `scale`× resolution, or vector SVG / PDF by extension).
    // light = white background and dark text (for papers).
    bool exportImage(const QString& path, bool light, double scale, QString* err);
signals:
    void clicked(double x);  // plain left click (no drag), in data coordinates
public:

protected:
    void paintEvent(QPaintEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    QRectF plotRect() const;
    double tx(double x) const;
    double ty(double y, double y0, double y1) const;
    std::vector<Series> m_series;
    std::vector<Marker> m_markers;
    std::vector<Band> m_bands;
    double m_x0 = 0, m_x1 = 1;
    QString m_xLabel, m_yLabel;
    QString m_exportName;
    bool m_light = false;  // paper colours while exporting
    std::function<QStringList()> m_exportInfo;
    bool m_logY = false, m_filled = true;
    bool m_fixY = false;
    double m_fy0 = 0, m_fy1 = 1;
    bool m_dragging = false;
    double m_pressX = 0, m_pressX0 = 0, m_pressX1 = 0;
    double m_cursorX = -1;
};

class QCheckBox;
class QPushButton;

// Spectrum view for a single (sum) spectrum, with element markers.
class SpectrumView : public QWidget {
    Q_OBJECT
public:
    explicit SpectrumView(QWidget* parent = nullptr);
    void setSpectrum(SpectrumPtr s);
    SpectrumPtr spectrum() const { return m_spec; }
    XYPlot* plot() const { return m_plot; }
    std::set<int> elements() const { return m_elements; }
    void setElement(int z, bool on);
    void setElementLine(int z, const QString& line);  // "" = automatic main line
    std::map<int, QString> elementLines() const { return m_lines; }
    double spectrumMaxKeV() const;
    void clearElements();
    QStringList autoIdentify();  // returns the symbols found
    const EdsQuant::Settings& quantSettings() const { return m_qs; }
    const EdsQuant::Settings& quantDefaults() const { return m_qsDefault; }
    void setQuantSettings(const EdsQuant::Settings& s) { m_qs = s; updateQuant(); }
signals:
    void elementsChanged();
private:
    void updateMarkers();
    void updateQuant();
    std::set<int> m_elements;
    std::map<int, QString> m_lines;  // chosen lines (elements on their automatic line are not listed)
    EdsQuant::Settings m_qs, m_qsDefault;
    class QTableWidget* m_table = nullptr;
    class QLabel* m_note = nullptr;
    XYPlot* m_plot;
    QCheckBox* m_log;
    SpectrumPtr m_spec;
};

// Markers for the given elements (all lines ≥ minWeight within 0–20 keV).
std::vector<XYPlot::Marker> elementMarkers(const std::vector<std::pair<int, QColor>>& elements, double minWeight = 0.08);
