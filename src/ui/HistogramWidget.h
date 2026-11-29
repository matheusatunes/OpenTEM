#pragma once
#include <QWidget>
#include <vector>

// Histogram with draggable black/white level handles and the gamma curve.
class HistogramWidget : public QWidget {
    Q_OBJECT
public:
    explicit HistogramWidget(QWidget* parent = nullptr);
    void setHistogram(const std::vector<double>& h, double lo, double hi);
    void setLevels(double vmin, double vmax, double gamma);
    void setColormap(int idx) { m_cmap = idx; update(); }
    QSize sizeHint() const override { return {260, 130}; }

signals:
    void levelsDragged(double vmin, double vmax);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;

private:
    QRectF plotRect() const;
    double xToValue(double x) const;
    double valueToX(double v) const;
    std::vector<double> m_h;
    double m_lo = 0, m_hi = 1, m_vmin = 0, m_vmax = 1, m_gamma = 1;
    int m_cmap = 0;
    int m_dragHandle = -1;  // 0 = min, 1 = max, 2 = both
    double m_pressX = 0, m_pressMin = 0, m_pressMax = 0;
};
