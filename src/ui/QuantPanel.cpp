#include "QuantPanel.h"
#include "Theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

static QLabel* heading(const QString& t) {
    auto* l = new QLabel("<b>" + t + "</b>");
    l->setStyleSheet(Theme::css("color:#d8e0ec; margin-top:6px;"));
    return l;
}

QuantPanel::QuantPanel(QWidget* parent) : QWidget(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 4, 8, 8);
    auto dspin = [](double lo, double hi, double step, int dec, const QString& suf) {
        auto* s = new QDoubleSpinBox;
        s->setRange(lo, hi);
        s->setSingleStep(step);
        s->setDecimals(dec);
        s->setSuffix(suf);
        s->setKeyboardTracking(false);
        return s;
    };
    // Experiment conditions
    v->addWidget(heading("Experiment conditions"));
    auto* f1 = new QFormLayout;
    m_e0 = dspin(20, 400, 10, 0, " kV");
    m_tilt = new QLabel;
    m_takeoff = dspin(1, 90, 0.5, 1, "°");
    m_takeoff->setToolTip("X-ray take-off angle (detector elevation; used by the absorption correction)");
    f1->addRow("Accelerating voltage", m_e0);
    f1->addRow("Specimen tilt", m_tilt);
    f1->addRow("Take-off angle", m_takeoff);
    v->addLayout(f1);
    // Background
    v->addWidget(heading("Background correction"));
    auto* f2 = new QFormLayout;
    m_bgModel = new QComboBox;
    m_bgModel->addItems(EdsQuant::bgModelNames());
    f2->addRow("Model", m_bgModel);
    m_bgWin = new QCheckBox("Use background windows");
    m_bgAuto = new QCheckBox("Auto");
    m_bgWin->setChecked(true);
    m_bgAuto->setChecked(true);
    m_bgAuto->setToolTip("Exclude the line regions of the selected elements automatically");
    auto* wr = new QHBoxLayout;
    wr->addWidget(m_bgWin);
    wr->addWidget(m_bgAuto);
    f2->addRow(wr);
    m_bgOrder = new QComboBox;
    m_bgOrder->addItems({"1: Linear", "2: Parabolic", "3: Cubic", "4: Quartic"});
    m_bgOrder->setCurrentIndex(1);
    f2->addRow("Background order", m_bgOrder);
    m_window = dspin(0.5, 4, 0.1, 1, " × FWHM");
    f2->addRow("Line window", m_window);
    v->addLayout(f2);
    // Quantification
    v->addWidget(heading("Quantification"));
    auto* f3 = new QFormLayout;
    m_abs = new QCheckBox("Use absorption correction");
    f3->addRow(m_abs);
    m_thick = dspin(1, 2000, 5, 0, " nm");
    f3->addRow("Sample thickness", m_thick);
    m_useDensity = new QCheckBox("Density");
    m_density = dspin(0.1, 25, 0.1, 2, " g/cm³");
    m_useDensity->setToolTip("Unchecked: density estimated from the composition (ideal mixture)");
    f3->addRow(m_useDensity, m_density);
    m_xs = new QComboBox;
    m_xs->addItems(EdsQuant::xsModelNames());
    f3->addRow("Ionization cross-section", m_xs);
    m_fit = new QCheckBox("Use optimized spectrum fit");
    m_fit->setToolTip("Least-squares fit of Gaussian line families (resolves overlaps such as N Kα / Ti Lℓ)");
    f3->addRow(m_fit);
    v->addLayout(f3);
    auto* restore = new QPushButton("Restore defaults");
    v->addWidget(restore);
    // Post-filtering
    m_postBox = new QWidget;
    auto* pv = new QVBoxLayout(m_postBox);
    pv->setContentsMargins(0, 0, 0, 0);
    m_post = new QCheckBox("Post-filtering (element maps)");
    m_post->setStyleSheet(Theme::css("font-weight:600; margin-top:8px;"));
    auto* f4 = new QFormLayout;
    m_postType = new QComboBox;
    m_postType->addItems({"Gaussian blur", "Average", "Radial Wiener"});
    m_postSigma = dspin(0.25, 20, 0.25, 2, " px");
    f4->addRow("Filter", m_postType);
    f4->addRow("Sigma", m_postSigma);
    pv->addWidget(m_post);
    pv->addLayout(f4);
    v->addWidget(m_postBox);
    auto* note = new QLabel("Standardless Cliff–Lorimer with theoretical k-factors (thin film). Semi-quantitative: compare with standards for absolute values.");
    note->setWordWrap(true);
    note->setStyleSheet(Theme::css("color:#8a98ad; font-size:8.5pt;"));
    v->addWidget(note);

    for (auto* s : findChildren<QDoubleSpinBox*>()) connect(s, &QDoubleSpinBox::valueChanged, this, &QuantPanel::emitChanged);
    for (auto* c : findChildren<QComboBox*>()) connect(c, &QComboBox::currentIndexChanged, this, &QuantPanel::emitChanged);
    for (auto* c : findChildren<QCheckBox*>()) connect(c, &QCheckBox::toggled, this, &QuantPanel::emitChanged);
    connect(restore, &QPushButton::clicked, this, [this] { setSettings(m_defaults, m_defaults); emit changed(settings()); });
    auto enable = [this] {
        m_thick->setEnabled(m_abs->isChecked());
        m_useDensity->setEnabled(m_abs->isChecked());
        m_density->setEnabled(m_abs->isChecked() && m_useDensity->isChecked());
        m_bgOrder->setEnabled(m_bgModel->currentIndex() == 0);
        m_bgAuto->setEnabled(m_bgWin->isChecked());
        m_postType->setEnabled(m_post->isChecked());
        m_postSigma->setEnabled(m_post->isChecked() && m_postType->currentIndex() != 2);
    };
    for (auto* c : findChildren<QCheckBox*>()) connect(c, &QCheckBox::toggled, this, enable);
    for (auto* c : findChildren<QComboBox*>()) connect(c, &QComboBox::currentIndexChanged, this, enable);
    enable();
}

void QuantPanel::setShowPostFilter(bool on) { m_postBox->setVisible(on); }

void QuantPanel::setSettings(const EdsQuant::Settings& s, const EdsQuant::Settings& defaults) {
    m_blocking = true;
    m_defaults = defaults;
    m_e0->setValue(s.e0);
    m_tilt->setText(QString("α: %1°   β: %2°").arg(s.tiltA, 0, 'f', 2).arg(s.tiltB, 0, 'f', 2));
    m_takeoff->setValue(s.takeoff);
    m_bgModel->setCurrentIndex(s.bgModel);
    m_bgWin->setChecked(true);
    m_bgAuto->setChecked(s.bgAutoWindows);
    m_bgOrder->setCurrentIndex(std::clamp(s.bgOrder, 1, 4) - 1);
    m_window->setValue(s.window);
    m_abs->setChecked(s.absorption);
    m_thick->setValue(s.thicknessNm);
    m_useDensity->setChecked(s.useDensity);
    m_density->setValue(s.density);
    m_xs->setCurrentIndex(s.xsModel);
    m_fit->setChecked(s.fit);
    m_post->setChecked(s.postFilter);
    m_postType->setCurrentIndex(s.postType);
    m_postSigma->setValue(s.postSigma);
    m_blocking = false;
}

EdsQuant::Settings QuantPanel::settings() const {
    EdsQuant::Settings s = m_defaults;
    s.e0 = m_e0->value();
    s.takeoff = m_takeoff->value();
    s.bgModel = m_bgModel->currentIndex();
    s.bgAutoWindows = m_bgWin->isChecked() && m_bgAuto->isChecked();
    s.bgOrder = m_bgOrder->currentIndex() + 1;
    s.window = m_window->value();
    s.absorption = m_abs->isChecked();
    s.thicknessNm = m_thick->value();
    s.useDensity = m_useDensity->isChecked();
    s.density = m_density->value();
    s.xsModel = m_xs->currentIndex();
    s.fit = m_fit->isChecked();
    s.postFilter = m_post->isChecked();
    s.postType = m_postType->currentIndex();
    s.postSigma = m_postSigma->value();
    return s;
}

void QuantPanel::emitChanged() {
    if (!m_blocking) emit changed(settings());
}
