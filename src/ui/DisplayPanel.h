#pragma once
#include "core/ImageData.h"
#include "io/Export.h"
#include <QFutureWatcher>
#include <QRect>
#include <QTimer>
#include <QWidget>

class HistogramWidget;
class QDoubleSpinBox;
class QComboBox;
class QSlider;
class QLabel;
class QTabWidget;
class QCheckBox;

// Display Settings: histogram, levels, gamma, colour map and a live FFT preview.
class DisplayPanel : public QWidget {
    Q_OBJECT
public:
    explicit DisplayPanel(QWidget* parent = nullptr);
    void setTarget(ImagePtr img, const DisplayParams& d);
    void setFftRegion(const QRect& roi);
    const DisplayParams& params() const { return m_d; }

public slots:
    void autoLevels(double lowPct = 0.1, double highPct = 99.9);
    void fullRange();

signals:
    void displayChanged(const DisplayParams& d);

private:
    void pushToControls();
    void emitChange();
    void scheduleFft();
    ImagePtr m_img;
    DisplayParams m_d;
    double m_lo = 0, m_hi = 1;
    QRect m_fftRoi;

    QTabWidget* m_tabs;
    HistogramWidget* m_hist;
    QDoubleSpinBox* m_min;
    QDoubleSpinBox* m_max;
    QDoubleSpinBox* m_gamma;
    QSlider* m_gammaSlider;
    QComboBox* m_cmap;
    QLabel* m_fftLabel;
    QLabel* m_fftInfo;
    QTimer m_fftTimer;
    QFutureWatcher<QImage> m_fftWatcher;
};
