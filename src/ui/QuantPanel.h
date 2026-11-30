#pragma once
#include "core/EdsQuant.h"
#include <QWidget>

class QDoubleSpinBox;
class QComboBox;
class QCheckBox;
class QLabel;

// "EDX Quantification" side panel (experiment conditions, background, model, post-filtering).
class QuantPanel : public QWidget {
    Q_OBJECT
public:
    explicit QuantPanel(QWidget* parent = nullptr);
    void setSettings(const EdsQuant::Settings& s, const EdsQuant::Settings& defaults);
    EdsQuant::Settings settings() const;
    void setShowPostFilter(bool on);
signals:
    void changed(const EdsQuant::Settings& s);
private:
    void emitChanged();
    EdsQuant::Settings m_defaults;
    bool m_blocking = false;
    QDoubleSpinBox *m_e0, *m_takeoff, *m_thick, *m_density, *m_window, *m_postSigma;
    QLabel* m_tilt;
    QComboBox *m_bgModel, *m_bgOrder, *m_xs, *m_postType;
    QCheckBox *m_bgWin, *m_bgAuto, *m_abs, *m_useDensity, *m_fit, *m_post;
    QWidget* m_postBox;
};
