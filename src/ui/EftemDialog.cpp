#include "EftemDialog.h"
#include "core/Eels.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <cmath>

EftemDialog::EftemDialog(const QList<QPair<QString, ImagePtr>>& images, QWidget* parent) : QDialog(parent), m_imgs(images) {
    setWindowTitle("EFTEM maps");
    auto* v = new QVBoxLayout(this);
    auto* intro = new QLabel("Energy-filtered images of the same area, same exposure and slit width (aligned). Energies are the "
                             "slit centres; they are read from the files when Gatan stored them.");
    intro->setWordWrap(true);
    v->addWidget(intro);
    auto* f = new QFormLayout;
    m_mode = new QComboBox;
    m_mode->addItems({"Jump ratio  (post-edge ÷ pre-edge)", "Three-window elemental map", "Relative thickness t/λ  (unfiltered ÷ zero-loss)"});
    f->addRow("Method", m_mode);
    for (int k = 0; k < 3; ++k) {
        m_pick[k] = new QComboBox;
        for (auto& [label, img] : m_imgs) m_pick[k]->addItem(label);
        m_energy[k] = new QDoubleSpinBox;
        m_energy[k]->setRange(-100, 5000);
        m_energy[k]->setSuffix(" eV");
        m_energy[k]->setDecimals(1);
        auto* row = new QHBoxLayout;
        row->addWidget(m_pick[k], 1);
        row->addWidget(m_energy[k]);
        m_rowLabel[k] = new QLabel;
        f->addRow(m_rowLabel[k], row);
        connect(m_pick[k], &QComboBox::currentIndexChanged, this, [this, k](int i) {
            if (i < 0 || i >= m_imgs.size()) return;
            bool found = false;
            const double e = Eels::imageEnergyLoss(*m_imgs[i].second, &found);
            if (found) m_energy[k]->setValue(e);
        });
        m_pick[k]->setCurrentIndex(std::min(k, int(m_imgs.size()) - 1));
        emit m_pick[k]->currentIndexChanged(m_pick[k]->currentIndex());
    }
    m_lambda = new QDoubleSpinBox;
    m_lambda->setRange(0, 1000);
    m_lambda->setSuffix(" nm");
    m_lambda->setSpecialValueText("— (t/λ only)");
    m_lambda->setToolTip("Inelastic mean free path, to give the thickness in nm (the EELS workspace computes it from the composition)");
    f->addRow("Mean free path λ", m_lambda);
    v->addLayout(f);
    m_info = new QLabel;
    m_info->setWordWrap(true);
    v->addWidget(m_info);
    auto* bb = new QDialogButtonBox;
    auto* run = bb->addButton("Compute → new tabs", QDialogButtonBox::AcceptRole);
    bb->addButton(QDialogButtonBox::Cancel);
    v->addWidget(bb);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(run, &QPushButton::clicked, this, &EftemDialog::compute);
    auto relabel = [this] {
        const int m = m_mode->currentIndex();
        const char* names[3][3] = {{"Pre-edge image", "Post-edge image", ""},
                                   {"Pre-edge 1 (lower E)", "Pre-edge 2", "Post-edge image"},
                                   {"Unfiltered image", "Zero-loss image", ""}};
        for (int k = 0; k < 3; ++k) {
            const bool on = names[m][k][0] != 0;
            m_rowLabel[k]->setText(names[m][k]);
            m_rowLabel[k]->setVisible(on);
            m_pick[k]->setVisible(on);
            m_energy[k]->setVisible(on && m == 1);
        }
        m_lambda->setVisible(m == 2);
        m_info->setText(m == 1 ? "Background I = A·E^−r through the two pre-edge images, extrapolated to the post-edge energy and "
                                 "subtracted. Also gives the map of r."
                               : QString());
    };
    connect(m_mode, &QComboBox::currentIndexChanged, this, relabel);
    relabel();
    resize(620, sizeHint().height());
}

void EftemDialog::compute() {
    auto img = [&](int k) { return m_imgs.value(m_pick[k]->currentIndex()).second; };
    m_results.clear();
    const int m = m_mode->currentIndex();
    for (int k = 0; k < (m == 1 ? 3 : 2); ++k)
        if (!img(k)) { m_info->setText("Choose the images."); return; }
    auto sameSize = [&](int n) {
        for (int k = 1; k < n; ++k)
            if (img(k)->width != img(0)->width || img(k)->height != img(0)->height) return false;
        return true;
    };
    if (!sameSize(m == 1 ? 3 : 2)) { m_info->setText("<span style='color:#ff8080'>The images must have the same size.</span>"); return; }
    if (m == 0) {
        if (auto r = Eels::eftemJumpRatio(*img(1), *img(0))) { r->title = "EFTEM jump ratio"; m_results << r; }
    } else if (m == 1) {
        const double e1 = m_energy[0]->value(), e2 = m_energy[1]->value(), e3 = m_energy[2]->value();
        if (!(e1 > 0 && e2 > e1 && e3 > e2)) {
            m_info->setText("<span style='color:#ff8080'>Energies must rise: pre-edge 1 < pre-edge 2 < post-edge (all > 0 eV).</span>");
            return;
        }
        ImagePtr rmap;
        if (auto r = Eels::eftemThreeWindow(*img(0), e1, *img(1), e2, *img(2), e3, &rmap)) {
            r->title = QString("EFTEM three-window map (%1 eV)").arg(e3, 0, 'f', 0);
            m_results << r;
            if (rmap) { rmap->title = "EFTEM background exponent r"; m_results << rmap; }
        }
    } else {
        if (auto r = Eels::eftemLogRatio(*img(0), *img(1))) {
            r->title = "EFTEM t/λ (log-ratio)";
            m_results << r;
            if (m_lambda->value() > 0) {
                auto t = std::make_shared<ImageData>(*r);
                for (float& v : t->px) v = float(v * m_lambda->value());
                t->title = QString("EFTEM thickness (nm, λ = %1 nm)").arg(m_lambda->value(), 0, 'f', 1);
                m_results << t;
            }
        }
    }
    if (m_results.isEmpty()) { m_info->setText("<span style='color:#ff8080'>Nothing computed.</span>"); return; }
    for (auto& r : m_results) r->properties = img(0)->properties;
    accept();
}
