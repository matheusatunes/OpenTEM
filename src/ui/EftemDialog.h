#pragma once
#include "core/ImageData.h"
#include <QDialog>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QStackedWidget;

// EFTEM maps from energy-filtered images that are already open: jump ratio, three-window elemental map
// (power-law background through two pre-edge images) and log-ratio thickness (unfiltered ÷ zero-loss).
class EftemDialog : public QDialog {
    Q_OBJECT
public:
    // images: (label shown in the lists, image)
    EftemDialog(const QList<QPair<QString, ImagePtr>>& images, QWidget* parent = nullptr);
    QList<ImagePtr> results() const { return m_results; }
private:
    void compute();
    QList<QPair<QString, ImagePtr>> m_imgs;
    QComboBox* m_mode;
    QComboBox* m_pick[3];
    QDoubleSpinBox* m_energy[3];
    QLabel* m_rowLabel[3];
    QLabel* m_info;
    QDoubleSpinBox* m_lambda;
    QList<ImagePtr> m_results;
};
