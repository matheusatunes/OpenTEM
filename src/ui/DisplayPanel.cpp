#include "DisplayPanel.h"
#include "HistogramWidget.h"
#include "Theme.h"
#include "core/Colormaps.h"
#include "core/Processing.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <cmath>

DisplayPanel::DisplayPanel(QWidget* parent) : QWidget(parent) {
    m_tabs = new QTabWidget(this);
    // ---- histogram tab
    auto* histPage = new QWidget;
    m_hist = new HistogramWidget(histPage);
    m_min = new QDoubleSpinBox;
    m_max = new QDoubleSpinBox;
    for (auto* s : {m_min, m_max}) {
        s->setRange(-1e30, 1e30);
        s->setDecimals(4);
        s->setKeyboardTracking(false);
        s->setButtonSymbols(QAbstractSpinBox::NoButtons);
        s->setMinimumWidth(70);
    }
    m_gamma = new QDoubleSpinBox;
    m_gamma->setRange(0.1, 5.0);
    m_gamma->setSingleStep(0.05);
    m_gamma->setDecimals(2);
    m_gamma->setValue(1.0);
    m_gamma->setPrefix(QString::fromUtf8("γ "));
    m_gammaSlider = new QSlider(Qt::Horizontal);
    m_gammaSlider->setRange(-100, 100);  // log2 scale ×50
    m_cmap = new QComboBox;
    QStringList names = Colormaps::names();
    for (int i = 0; i < names.size(); ++i) m_cmap->addItem(QIcon(QPixmap::fromImage(Colormaps::preview(i, 48, 12))), names[i]);
    m_cmap->setIconSize(QSize(48, 12));
    auto* bAuto = new QPushButton("Auto");
    bAuto->setToolTip("Clip 0.1 % darkest and brightest pixels (A)");
    auto* bAuto2 = new QPushButton("Auto 1 %");
    bAuto2->setToolTip("Clip 1 % darkest and brightest pixels — stronger contrast");
    auto* bFull = new QPushButton("Full");
    bFull->setToolTip("Full data range");

    auto* g = new QGridLayout(histPage);
    g->setContentsMargins(6, 6, 6, 6);
    g->addWidget(m_hist, 0, 0, 1, 4);
    g->addWidget(new QLabel("Min"), 1, 0);
    g->addWidget(m_min, 1, 1);
    g->addWidget(new QLabel("Max"), 1, 2);
    g->addWidget(m_max, 1, 3);
    g->addWidget(m_gammaSlider, 2, 0, 1, 3);
    g->addWidget(m_gamma, 2, 3);
    auto* btns = new QHBoxLayout;
    btns->addWidget(bAuto);
    btns->addWidget(bAuto2);
    btns->addWidget(bFull);
    g->addLayout(btns, 3, 0, 1, 4);
    g->addWidget(new QLabel("Colour map"), 4, 0, 1, 1);
    g->addWidget(m_cmap, 4, 1, 1, 3);
    m_tabs->addTab(histPage, "Histogram");

    // ---- live FFT tab
    auto* fftPage = new QWidget;
    m_fftLabel = new QLabel;
    m_fftLabel->setAlignment(Qt::AlignCenter);
    m_fftLabel->setMinimumSize(220, 220);
    m_fftLabel->setStyleSheet(Theme::css("background:#161d26;"));
    m_fftInfo = new QLabel;
    m_fftInfo->setWordWrap(true);
    m_fftInfo->setStyleSheet(Theme::css("color:#8a98ad;"));
    auto* fl = new QVBoxLayout(fftPage);
    fl->setContentsMargins(6, 6, 6, 6);
    fl->addWidget(m_fftLabel, 1);
    fl->addWidget(m_fftInfo);
    m_tabs->addTab(fftPage, "Live FFT");

    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->addWidget(m_tabs);

    connect(m_hist, &HistogramWidget::levelsDragged, this, [this](double a, double b) {
        m_d.vmin = a;
        m_d.vmax = b;
        pushToControls();
        emitChange();
    });
    connect(m_min, &QDoubleSpinBox::valueChanged, this, [this](double v) { m_d.vmin = v; m_hist->setLevels(m_d.vmin, m_d.vmax, m_d.gamma); emitChange(); });
    connect(m_max, &QDoubleSpinBox::valueChanged, this, [this](double v) { m_d.vmax = v; m_hist->setLevels(m_d.vmin, m_d.vmax, m_d.gamma); emitChange(); });
    connect(m_gamma, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        m_d.gamma = v;
        QSignalBlocker b(m_gammaSlider);
        m_gammaSlider->setValue(int(std::lround(std::log2(v) * 50)));
        m_hist->setLevels(m_d.vmin, m_d.vmax, m_d.gamma);
        emitChange();
    });
    connect(m_gammaSlider, &QSlider::valueChanged, this, [this](int s) { m_gamma->setValue(std::pow(2.0, s / 50.0)); });
    connect(m_cmap, &QComboBox::currentIndexChanged, this, [this](int i) { m_d.colormap = i; m_hist->setColormap(i); emitChange(); });
    connect(bAuto, &QPushButton::clicked, this, [this] { autoLevels(0.1, 99.9); });
    connect(bAuto2, &QPushButton::clicked, this, [this] { autoLevels(1.0, 99.0); });
    connect(bFull, &QPushButton::clicked, this, &DisplayPanel::fullRange);

    m_fftTimer.setSingleShot(true);
    m_fftTimer.setInterval(80);
    connect(&m_fftTimer, &QTimer::timeout, this, [this] {
        if (!m_img || m_tabs->currentIndex() != 1 || m_fftWatcher.isRunning()) {
            if (m_fftWatcher.isRunning()) m_fftTimer.start();
            return;
        }
        ImagePtr img = m_img;
        QRect roi = m_fftRoi;
        // limit preview cost: centre 1024² when no ROI on large images
        if (roi.isNull() && (img->width > 1024 || img->height > 1024))
            roi = QRect((img->width - std::min(1024, img->width)) / 2, (img->height - std::min(1024, img->height)) / 2,
                        std::min(1024, img->width), std::min(1024, img->height));
        m_fftInfo->setText(m_fftRoi.isNull() ? "FFT of the image centre. Draw a rectangle (R) to choose the region."
                                             : QString("FFT of selection %1 × %2 px").arg(roi.width()).arg(roi.height()));
        m_fftWatcher.setFuture(QtConcurrent::run([img, roi]() {
            auto f = Proc::fftPower(*img, roi, true, true);
            DisplayParams d;
            auto lv = Proc::autoLevels(*f, 30.0, 99.98);
            d.vmin = lv.first;
            d.vmax = lv.second;
            d.colormap = 0;
            return Render::toQImage(*f, d);
        }));
    });
    connect(&m_fftWatcher, &QFutureWatcher<QImage>::finished, this, [this] {
        QImage q = m_fftWatcher.result();
        m_fftLabel->setPixmap(QPixmap::fromImage(q).scaled(m_fftLabel->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    });
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int i) { if (i == 1) scheduleFft(); });
    m_tabs->setCurrentIndex(0);
}

void DisplayPanel::setTarget(ImagePtr img, const DisplayParams& d) {
    m_img = std::move(img);
    m_d = d;
    // Adapting the boxes (decimals / step) to the new image makes Qt round the value still shown —
    // from the PREVIOUS image — and emit valueChanged, which wrote that image's levels into the new
    // one ("contrast explodes when I click a map"). Nothing may be emitted while switching targets.
    QSignalBlocker bMin(m_min), bMax(m_max), bGamma(m_gamma), bSlider(m_gammaSlider), bCmap(m_cmap);
    if (m_img) {
        auto s = Proc::stats(*m_img);
        m_lo = s.min;
        m_hi = s.max > s.min ? s.max : s.min + 1;
        m_hist->setHistogram(Proc::histogram(*m_img, m_lo, m_hi, 256), m_lo, m_hi);
        double step = (m_hi - m_lo) / 200.0;
        for (auto* sb : {m_min, m_max}) sb->setSingleStep(step);
        int dec = step >= 1 ? 1 : std::clamp(int(std::ceil(-std::log10(step))) + 1, 1, 8);
        m_min->setDecimals(dec);
        m_max->setDecimals(dec);
    } else {
        m_hist->setHistogram({}, 0, 1);
    }
    setEnabled(m_img != nullptr);
    pushToControls();
    scheduleFft();
}

void DisplayPanel::setFftRegion(const QRect& roi) {
    m_fftRoi = roi;
    scheduleFft();
}

void DisplayPanel::scheduleFft() {
    if (m_tabs->currentIndex() == 1) m_fftTimer.start();
}

void DisplayPanel::pushToControls() {
    QSignalBlocker b1(m_min), b2(m_max), b3(m_gamma), b4(m_gammaSlider), b5(m_cmap);
    m_min->setValue(m_d.vmin);
    m_max->setValue(m_d.vmax);
    m_gamma->setValue(m_d.gamma);
    m_gammaSlider->setValue(int(std::lround(std::log2(std::max(0.1, m_d.gamma)) * 50)));
    m_cmap->setCurrentIndex(m_d.colormap);
    m_hist->setLevels(m_d.vmin, m_d.vmax, m_d.gamma);
    m_hist->setColormap(m_d.colormap);
}

void DisplayPanel::emitChange() { emit displayChanged(m_d); }

void DisplayPanel::autoLevels(double lowPct, double highPct) {
    if (!m_img) return;
    auto lv = Proc::autoLevels(*m_img, lowPct, highPct);
    m_d.vmin = lv.first;
    m_d.vmax = lv.second;
    pushToControls();
    emitChange();
}

void DisplayPanel::fullRange() {
    if (!m_img) return;
    m_d.vmin = m_lo;
    m_d.vmax = m_hi;
    pushToControls();
    emitChange();
}
