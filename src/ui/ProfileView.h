#pragma once
#include "core/ImageData.h"
#include <QLineF>
#include <QWidget>

class XYPlot;
class QSpinBox;
class QLabel;

// Line profile along the line drawn with the Line tool.
class ProfileView : public QWidget {
    Q_OBJECT
public:
    explicit ProfileView(QWidget* parent = nullptr);
    void setSource(ImagePtr img, const QLineF& line);
    void exportCsv();
    // Show an arbitrary curve (e.g. radial profile).
    void setCurve(std::vector<double> x, std::vector<double> y, const QString& unit, const QString& info);
private:
    void recompute();
    XYPlot* m_plot;
    QSpinBox* m_width;
    QLabel* m_info;
    ImagePtr m_img;
    QLineF m_line;
    QString m_unit;
};
