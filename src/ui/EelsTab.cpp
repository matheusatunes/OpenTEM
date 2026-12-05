#include "EelsTab.h"
#include "ImageView.h"
#include "PeriodicTable.h"
#include "SpectrumView.h"
#include "Theme.h"
#include "core/Processing.h"
#include "core/Xray.h"
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSplitter>
#include <QSignalBlocker>
#include <QTimer>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QFileInfo>
#include <QRegularExpression>
#include <cmath>
#include <set>

namespace {
// colour maps (Colormaps.inc order)
constexpr int kGray = 0, kInferno = 2, kViridis = 4, kCoolwarm = 11;

struct BusyCursor {
    BusyCursor() { QApplication::setOverrideCursor(Qt::WaitCursor); }
    ~BusyCursor() { QApplication::restoreOverrideCursor(); }
};

QString stats(const std::vector<float>& v, int prec = 3, const QString& unit = QString()) {
    double s = 0, s2 = 0;
    int k = 0;
    for (float x : v)
        if (std::isfinite(x)) { s += x; s2 += double(x) * x; ++k; }
    if (!k) return "–";
    const double m = s / k, sd = std::sqrt(std::max(0.0, s2 / k - m * m));
    return QString("%1 ± %2%3").arg(m, 0, 'f', prec).arg(sd, 0, 'f', prec).arg(unit.isEmpty() ? QString() : " " + unit);
}

QLabel* note(const QString& t) {
    auto* l = new QLabel(t);
    l->setWordWrap(true);
    l->setStyleSheet(Theme::css("QLabel{color:#9aa8bd;}"));
    return l;
}

QGroupBox* group(const QString& title) {
    auto* g = new QGroupBox(title);
    return g;
}
}  // namespace

// =====================================================================================================
EelsTab::EelsTab(QList<Eels::DataPtr> data, const QString& source, QWidget* parent) : QWidget(parent), m_source(source) {
    for (auto& d : data) {
        if (!d || d->n < 4) continue;
        if (d->pixels() > 1) {
            if (d->lowLoss && !m_llOrig) m_llOrig = d;
            else if (!d->lowLoss && !m_hlOrig) m_hlOrig = d;
            else m_extra << d;
        }
    }
    m_si = m_llOrig || m_hlOrig;
    if (!m_si)  // single spectra: low loss and core loss as found, the rest selectable
        for (auto& d : data) {
            if (!d || d->n < 4) continue;
            if (d->lowLoss && !m_llOrig) m_llOrig = d;
            else if (!d->lowLoss && !m_hlOrig && !d->name.contains("inelastic", Qt::CaseInsensitive)) m_hlOrig = d;
            else m_extra << d;
        }
    // working copies (alignment changes them; the originals stay for Undo)
    if (m_llOrig) m_ll = std::make_shared<Eels::Data>(*m_llOrig);
    if (m_hlOrig) m_hl = std::make_shared<Eels::Data>(*m_hlOrig);

    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto* split = new QSplitter(Qt::Horizontal);
    lay->addWidget(split);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(buildControls());
    scroll->setMinimumWidth(410);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    split->addWidget(scroll);

    auto* right = new QSplitter(Qt::Vertical);
    split->addWidget(right);
    // map + its bar
    auto* top = new QWidget;
    auto* tl = new QVBoxLayout(top);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(2);
    {
        auto* bar = new QHBoxLayout;
        bar->setContentsMargins(6, 4, 6, 0);
        bar->addWidget(new QLabel("Map:"));
        m_mapCombo = new QComboBox;
        m_mapCombo->setMinimumWidth(220);
        m_mapCombo->setToolTip("Survey and result maps of the spectrum image");
        bar->addWidget(m_mapCombo, 1);
        m_pickPixel = new QRadioButton("Pixel (click)");
        m_pickRegion = new QRadioButton("Region (drag)");
        m_pickPixel->setChecked(true);
        m_pickPixel->setToolTip("Click a pixel of the map to see its spectrum");
        m_pickRegion->setToolTip("Drag a rectangle on the map: summed spectrum of the region (shown per pixel)");
        bar->addWidget(m_pickPixel);
        bar->addWidget(m_pickRegion);
        auto* whole = new QPushButton("Whole scan");
        whole->setToolTip("Spectrum = mean of all pixels");
        bar->addWidget(whole);
        m_splitBtn = new QPushButton("Two maps");
        m_splitBtn->setCheckable(true);
        m_splitBtn->setToolTip("Split the map area in two: a second map with its own list, side by side.\n"
                               "Both panels zoom and pan together, and a pixel or region picked in either is the spectrum shown.");
        bar->addWidget(m_splitBtn);
        auto* open = new QPushButton("Open as image tab");
        open->setToolTip("Open the shown map as an ordinary image tab (export, filters, line profiles, colour bar)");
        bar->addWidget(open);
        tl->addLayout(bar);
        connect(whole, &QPushButton::clicked, this, [this] { selectRegion(QRect()); });
        connect(open, &QPushButton::clicked, this, [this] { if (auto im = selectedImage()) emit openImageRequested(im); });
        connect(m_mapCombo, &QComboBox::currentTextChanged, this, [this](const QString& t) { if (!m_block && !t.isEmpty()) showMap(t); });
    }
    m_view = new ImageView;
    m_view->setPickMode(true);
    // second panel (split): its own map list, hidden until "Two maps"
    m_panel2 = new QWidget;
    {
        auto* v2 = new QVBoxLayout(m_panel2);
        v2->setContentsMargins(0, 0, 0, 0);
        v2->setSpacing(2);
        auto* b2 = new QHBoxLayout;
        b2->setContentsMargins(6, 0, 6, 0);
        b2->addWidget(new QLabel("Right:"));
        auto* pc = new PopupCombo;
        m_mapCombo2 = pc;
        m_mapCombo2->setMaxVisibleItems(30);
        m_mapCombo2->setToolTip("Right panel: a map of this spectrum image, or an image open in another tab (e.g. the ADF survey image).\n"
                                "Pixels and regions can be picked on images of the spectrum-image size.");
        pc->beforePopup = [this] { fillMapCombo2(); };
        b2->addWidget(m_mapCombo2, 1);
        v2->addLayout(b2);
        m_view2 = new ImageView;
        m_view2->setPickMode(true);
        v2->addWidget(m_view2, 1);
        connect(m_mapCombo2, &QComboBox::currentTextChanged, this, [this](const QString& t) { if (!m_block && !t.isEmpty()) showMap2(t); });
    }
    m_mapSplit = new QSplitter(Qt::Horizontal);
    m_mapSplit->addWidget(m_view);
    m_mapSplit->addWidget(m_panel2);
    m_panel2->hide();
    tl->addWidget(m_mapSplit, 1);
    connect(m_splitBtn, &QPushButton::toggled, this, [this](bool on) {
        // GL widgets are shown/hidden outside the click handler (see CLAUDE.md)
        QMetaObject::invokeMethod(this, [this, on] { setSplit(on); }, Qt::QueuedConnection);
    });
    right->addWidget(top);
    if (!m_si) top->hide();
    connect(m_pickPixel, &QRadioButton::toggled, this, [this](bool px) {
        for (ImageView* v : {m_view, m_view2}) {
            v->setPickMode(px);
            v->setTool(px ? ImageView::Pan : ImageView::Rect);
        }
    });
    for (ImageView* v : {m_view, m_view2}) {
        ImageView* other = v == m_view ? m_view2 : m_view;
        connect(v, &ImageView::clicked, this, [this, v](const QPointF& p, Qt::KeyboardModifiers) {
            const auto* d = (m_hl ? m_hl : m_ll).get();
            if (d && v->image() && (v->image()->width != d->w || v->image()->height != d->h)) return;  // another tab's image of another size
            selectPixel(int(std::floor(p.x())), int(std::floor(p.y())));
        });
        connect(v, &ImageView::roiChanged, this, [v, other](const QRect& r) {
            const bool same = v->image() && other->image() && v->image()->width == other->image()->width && v->image()->height == other->image()->height;
            if (same && other->roi() != r) other->setRoi(QRectF(r));
        });  // same rectangle on both panels
        connect(v, &ImageView::roiCommitted, this, [this, v](const QRect& r) {
            const auto* d = (m_hl ? m_hl : m_ll).get();
            if (d && v->image() && (v->image()->width != d->w || v->image()->height != d->h)) return;
            selectRegion(r.isNull() ? QRect() : r);
        });
        connect(v, &ImageView::cursorInfo, this, &EelsTab::cursorInfo);
        connect(v, &ImageView::activated, this, [this, v] {
            const int a = v == m_view2 ? 1 : 0;
            if (a != m_active) { m_active = a; emit selectionChanged(); }
        });
        v->setOverlay([this](QPainter& p, const QTransform& t, const QRectF&) {
            if (m_px.x() < 0 || !m_roi.isNull()) return;
            p.setPen(QPen(QColor(255, 80, 80), 2));
            p.setBrush(Qt::NoBrush);
            p.drawPolygon(t.map(QPolygonF(QRectF(m_px.x(), m_px.y(), 1, 1))));
        });
    }

    // spectrum + its bar
    auto* bot = new QWidget;
    auto* bl = new QVBoxLayout(bot);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->setSpacing(2);
    {
        auto* bar = new QHBoxLayout;
        bar->setContentsMargins(6, 2, 6, 0);
        bar->addWidget(new QLabel("Spectrum:"));
        m_itemCombo = new QComboBox;
        m_itemCombo->setMinimumWidth(240);
        bar->addWidget(m_itemCombo, 1);
        m_logY = new QCheckBox("Log scale");
        m_showBg = new QCheckBox("Background of the selected edge");
        m_showBg->setChecked(true);
        m_subtract = new QCheckBox("Subtract it");
        m_showSsd = new QCheckBox("Fourier-log SSD");
        m_showSsd->setToolTip("Overlay the single-scattering distribution (Fourier-log deconvolution) of the low-loss spectrum shown");
        for (QCheckBox* c : {m_logY, m_showBg, m_subtract, m_showSsd}) {
            bar->addWidget(c);
            connect(c, &QCheckBox::toggled, this, [this] { refreshPlot(); });
        }
        bl->addLayout(bar);
        m_selLabel = new QLabel;
        m_selLabel->setContentsMargins(8, 0, 8, 0);
        bl->addWidget(m_selLabel);
        connect(m_itemCombo, &QComboBox::currentIndexChanged, this, [this](int i) { if (!m_block) setSpectrumItem(i); });
    }
    m_plot = new XYPlot;
    m_plot->setLabels("Energy loss (eV)", "Counts");
    m_plot->enableDataExport(QFileInfo(source).completeBaseName() + "_EELS", [this] {
        return QStringList{"Source: " + m_source, "Selection: " + m_selLabel->text(), "Spectrum: " + m_itemCombo->currentText()};
    });
    bl->addWidget(m_plot, 1);
    right->addWidget(bot);
    connect(m_plot, &XYPlot::clicked, this, [this](double e) {
        QStringList near;
        std::vector<Eels::Edge> all = Eels::edgesIn(e - 25, e + 25);
        std::sort(all.begin(), all.end(), [e](const Eels::Edge& a, const Eels::Edge& b) { return std::fabs(a.onset - e) < std::fabs(b.onset - e); });
        for (size_t i = 0; i < all.size() && i < 6; ++i) near << QString("%1 %2").arg(all[i].label()).arg(all[i].onset, 0, 'f', 0);
        m_nearInfo->setText(QString("Edges near %1 eV: %2").arg(e, 0, 'f', 1).arg(near.isEmpty() ? "none tabulated" : near.join(", ")));
    });
    right->setStretchFactor(0, 3);
    right->setStretchFactor(1, 2);
    split->setStretchFactor(1, 1);
    split->setSizes({420, 1100});

    // initial maps: integrated intensities
    if (m_si) {
        if (m_hl) addMap("High-loss total intensity", Eels::windowImage(*m_hl, m_hl->e0, m_hl->energy(m_hl->n)), kGray, false);
        if (m_ll) addMap("Low-loss total intensity", Eels::windowImage(*m_ll, m_ll->e0, m_ll->energy(m_ll->n)), kGray, false);
        if (m_ll) {
            auto z = Eels::zlpMap(*m_ll);
            m_zlpBefore = z;
            addMap("ZLP position before alignment (eV)", Eels::mapImage(*m_ll, z, "ZLP position (eV)"), kCoolwarm, false);
        }
        showMap(m_mapOrder.value(0));
    }
    rebuildItems();
    refreshZlpInfo();
    refreshMaterial();
    if (m_hl) addElements("");  // nothing selected yet: markers off
    selectRegion(QRect());
}

QList<ImageView*> EelsTab::views() const { return {m_view, m_view2}; }

ImagePtr EelsTab::selectedImage() const {
    auto it = m_maps.find(m_split && m_active == 1 ? m_mapShown2 : m_mapShown);
    return it == m_maps.end() ? nullptr : it->second.img;
}
DisplayParams EelsTab::selectedDisplay() const {
    auto it = m_maps.find(m_split && m_active == 1 ? m_mapShown2 : m_mapShown);
    return it == m_maps.end() ? DisplayParams{} : it->second.disp;
}
void EelsTab::setSelectedDisplay(const DisplayParams& d) {
    const QString name = m_split && m_active == 1 ? m_mapShown2 : m_mapShown;
    auto it = m_maps.find(name);
    if (it == m_maps.end()) return;
    it->second.disp = d;
    if (name == m_mapShown) m_view->setDisplay(d);  // the same map in both panels shares its display
    if (name == m_mapShown2) m_view2->setDisplay(d);
}

QList<QPair<QString, QString>> EelsTab::properties() const {
    QList<QPair<QString, QString>> p;
    p << QPair<QString, QString>{"§EELS analysis", ""};
    p << QPair<QString, QString>{"Source", m_source};
    const auto m = microscope();
    p << QPair<QString, QString>{"Beam energy", QString("%1 kV").arg(m.e0keV * 1000 / 1000, 0, 'f', 0)};
    p << QPair<QString, QString>{"Convergence α", QString("%1 mrad").arg(m.alpha, 0, 'f', 2)};
    p << QPair<QString, QString>{"Collection β", QString("%1 mrad").arg(m.beta, 0, 'f', 2)};
    for (auto* d : {m_ll.get(), m_hl.get()})
        if (d)
            p << QPair<QString, QString>{d->lowLoss ? "Low loss" : "High loss",
                                         QString("%1 × %2 px × %3 ch, %4 … %5 eV, %6 eV/ch").arg(d->w).arg(d->h).arg(d->n)
                                             .arg(d->e0, 0, 'f', 1).arg(d->energy(d->n - 1), 0, 'f', 1).arg(d->de, 0, 'g', 4)};
    p << QPair<QString, QString>{"ZLP alignment", m_aligned ? "applied (per pixel)" : "not applied"};
    if (!m_thickSummary.isEmpty()) p << QPair<QString, QString>{"Thickness", m_thickSummary};
    if (!m_edgeSummary.isEmpty()) p << QPair<QString, QString>{"Edges", m_edgeSummary};
    if (auto im = selectedImage()) p << QPair<QString, QString>{"Shown map", im->title};
    const auto* src = m_hl ? m_hl.get() : m_ll.get();
    if (src) {
        p << QPair<QString, QString>{"§Acquisition (file)", ""};
        for (auto& kv : src->properties) p << kv;
    }
    return p;
}

// =====================================================================================================
//  controls
// =====================================================================================================
QWidget* EelsTab::buildControls() {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(10);
    const Eels::Microscope m0 = Eels::microscopeFrom((m_hl ? m_hl : m_ll) ? (m_hl ? m_hl : m_ll)->meta.get() : nullptr);

    // ---- data
    {
        auto* g = group("Data and microscope");
        auto* f = new QFormLayout(g);
        m_dataInfo = new QLabel;
        m_dataInfo->setWordWrap(true);
        QStringList info;
        for (auto* d : {m_ll.get(), m_hl.get()})
            if (d)
                info << QString("<b>%1</b>: %2 %3 … %4 eV (%5 eV/ch)").arg(d->lowLoss ? "Low loss" : "High loss")
                            .arg(d->pixels() > 1 ? QString("%1 × %2 px,").arg(d->w).arg(d->h) : QString("spectrum,"))
                            .arg(d->e0, 0, 'f', 1).arg(d->energy(d->n - 1), 0, 'f', 0).arg(d->de, 0, 'g', 4);
        m_dataInfo->setText(info.join("<br>"));
        f->addRow(m_dataInfo);
        m_e0 = new QDoubleSpinBox;
        m_e0->setRange(10, 1500);
        m_e0->setSuffix(" kV");
        m_e0->setDecimals(0);
        m_e0->setValue(m0.e0keV);
        m_alpha = new QDoubleSpinBox;
        m_alpha->setRange(0, 200);
        m_alpha->setSuffix(" mrad");
        m_alpha->setValue(m0.alpha);
        m_beta = new QDoubleSpinBox;
        m_beta->setRange(0, 500);
        m_beta->setSuffix(" mrad");
        m_beta->setValue(m0.beta > 0 ? m0.beta : 50);
        m_alpha->setToolTip("Convergence semi-angle (0 for parallel-beam TEM)");
        m_beta->setToolTip("Collection semi-angle of the spectrometer");
        f->addRow("Beam energy E₀", m_e0);
        f->addRow("Convergence α", m_alpha);
        f->addRow("Collection β", m_beta);
        if (!m0.known) f->addRow(note("Not found in the file: check E₀, α and β."));
        for (auto* s : {m_e0, m_alpha, m_beta}) connect(s, &QDoubleSpinBox::valueChanged, this, [this] { refreshMaterial(); });
        v->addWidget(g);
    }
    // ---- ZLP
    if (m_ll) {
        auto* g = group("Zero-loss peak");
        auto* gl = new QVBoxLayout(g);
        m_zlpInfo = new QLabel;
        m_zlpInfo->setWordWrap(true);
        gl->addWidget(m_zlpInfo);
        auto* row = new QHBoxLayout;
        m_alignBtn = new QPushButton("Align ZLP");
        m_alignBtn->setToolTip("Find the ZLP of every pixel (maximum, sub-channel) and shift that pixel's low-loss AND high-loss\n"
                               "spectra so the ZLP sits at 0 eV: removes the energy drift along the scan and calibrates the axis");
        m_undoBtn = new QPushButton("Undo");
        m_undoBtn->setEnabled(false);
        row->addWidget(m_alignBtn, 1);
        row->addWidget(m_undoBtn);
        gl->addLayout(row);
        connect(m_alignBtn, &QPushButton::clicked, this, &EelsTab::alignZlp);
        connect(m_undoBtn, &QPushButton::clicked, this, &EelsTab::undoAlignment);
        v->addWidget(g);
    }
    // ---- thickness
    if (m_ll) {
        auto* g = group("Thickness (log-ratio)");
        auto* f = new QFormLayout(g);
        m_material = new QComboBox;
        m_material->addItem("Custom composition");
        for (const auto& mt : Eels::materials()) m_material->addItem(QString("%1  (%2 g/cm³)").arg(QString::fromUtf8(mt.name)).arg(mt.density, 0, 'f', 2));
        m_material->setMaxVisibleItems(25);
        f->addRow("Material", m_material);
        m_comp = new QLineEdit("TiO2");
        m_comp->setToolTip("Element, formula or alloy:\n  TiO2, Al2O3, (Ti0.5Al0.5)N, Ca(OH)2\n  Ti-6Al-4V, Al-5.6Zn-2.5Mg-1.6Cu (balance element first)\n"
                           "  Fe 70 Cr 18 Ni 12   or   Fe:70, Cr:18, Ni:12");
        m_units = new QComboBox;
        m_units->addItems({"wt%", "at%"});
        m_units->setToolTip("Units of the numbers in alloy / list notation (formulas are always atoms)");
        auto* cr = new QHBoxLayout;
        cr->addWidget(m_comp, 1);
        cr->addWidget(m_units);
        f->addRow("Composition", cr);
        m_compInfo = new QLabel;
        m_compInfo->setWordWrap(true);
        f->addRow(m_compInfo);
        m_density = new QDoubleSpinBox;
        m_density->setRange(0.1, 25);
        m_density->setDecimals(3);
        m_density->setSuffix(" g/cm³");
        m_density->setValue(4.23);
        auto* useMix = new QPushButton("From composition");
        useMix->setToolTip("Rule of mixtures 1/ρ = Σ wᵢ/ρᵢ of the element densities (alloys; compounds need their own density)");
        auto* dr = new QHBoxLayout;
        dr->addWidget(m_density, 1);
        dr->addWidget(useMix);
        f->addRow("Density", dr);
        m_method = new QComboBox;
        m_method->addItems({"Iakoubovskii et al. 2008 (density)", "Malis et al. 1988 (Z_eff)"});
        m_method->setToolTip("Inelastic mean free path λ:\n• Iakoubovskii: from the density, valid for large β, with the α/β correction below\n"
                             "• Malis: from Z_eff of the composition and β (Egerton's Z_eff = Σ fZ^1.3 / Σ fZ^0.3)");
        f->addRow("Mean free path", m_method);
        m_angCorr = new QCheckBox("Angular correction for α and β (Iakoubovskii)");
        m_angCorr->setChecked(true);
        f->addRow(m_angCorr);
        m_lambdaInfo = new QLabel;
        m_lambdaInfo->setWordWrap(true);
        f->addRow(m_lambdaInfo);
        auto* run = new QPushButton(m_si ? "Compute thickness map" : "Compute thickness");
        f->addRow(run);
        m_thickInfo = new QLabel;
        m_thickInfo->setWordWrap(true);
        m_thickInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
        f->addRow(m_thickInfo);
        f->addRow(note("t/λ = ln(I_total / I_zero-loss); the zero-loss integral ends where the spectrum stops falling after the "
                       "ZLP (same rule as exSpy). Valid for t/λ ≲ 3."));
        connect(m_material, &QComboBox::currentIndexChanged, this, [this](int i) {
            if (i <= 0) return;
            const auto& mt = Eels::materials()[size_t(i - 1)];
            m_block = true;
            m_comp->setText(QString::fromUtf8(mt.formula));
            m_units->setCurrentIndex(0);
            m_density->setValue(mt.density);
            m_block = false;
            refreshMaterial();
        });
        connect(m_comp, &QLineEdit::textEdited, this, [this] { m_material->setCurrentIndex(0); refreshMaterial(); });
        connect(m_units, &QComboBox::currentIndexChanged, this, [this] { refreshMaterial(); });
        connect(m_density, &QDoubleSpinBox::valueChanged, this, [this] { if (!m_block) refreshMaterial(); });
        connect(m_method, &QComboBox::currentIndexChanged, this, [this] { refreshMaterial(); });
        connect(m_angCorr, &QCheckBox::toggled, this, [this] { refreshMaterial(); });
        connect(useMix, &QPushButton::clicked, this, [this] {
            const auto c = Eels::parseComposition(m_comp->text(), m_units->currentIndex() == 0);
            const double rho = c.ok() ? Eels::densityMixture(c) : 0;
            if (rho > 0) m_density->setValue(rho);
            else m_compInfo->setText(m_compInfo->text() + "<br><span style='color:#ffb070'>No mixture density: an element is a gas "
                                                          "(compound) — choose a preset or type its density.</span>");
        });
        connect(run, &QPushButton::clicked, this, &EelsTab::computeThickness);
        v->addWidget(g);
    }
    // ---- deconvolution
    if (m_ll) {
        auto* g = group("Plural-scattering deconvolution");
        auto* gl = new QVBoxLayout(g);
        gl->addWidget(note("Fourier-log: low loss → single-scattering distribution (SSD). Fourier-ratio: core loss ÷ low loss of the "
                           "same pixel, reconvolved with a Gaussian of the ZLP width (Egerton 2011)."));
        if (m_si) {
            auto* r = new QHBoxLayout;
            auto* bl = new QPushButton("Fourier-log (whole SI)");
            auto* br = new QPushButton("Fourier-ratio (whole SI)");
            br->setEnabled(bool(m_hl));
            r->addWidget(bl);
            r->addWidget(br);
            gl->addLayout(r);
            connect(bl, &QPushButton::clicked, this, &EelsTab::runFourierLogSI);
            connect(br, &QPushButton::clicked, this, &EelsTab::runFourierRatioSI);
        } else {
            auto* bl = new QPushButton("Fourier-log of the low loss");
            auto* br = new QPushButton("Fourier-ratio of the core loss");
            br->setEnabled(bool(m_hl));
            gl->addWidget(bl);
            gl->addWidget(br);
            connect(bl, &QPushButton::clicked, this, &EelsTab::runFourierLogSI);
            connect(br, &QPushButton::clicked, this, &EelsTab::runFourierRatioSI);
        }
        m_decInfo = new QLabel;
        m_decInfo->setWordWrap(true);
        gl->addWidget(m_decInfo);
        v->addWidget(g);
    }
    // ---- edges
    if (m_hl) {
        auto* g = group("Core-loss edges");
        auto* gl = new QVBoxLayout(g);
        auto* r = new QHBoxLayout;
        m_elements = new QLineEdit;
        m_elements->setPlaceholderText("Elements, e.g. Ti O Al");
        auto* add = new QPushButton("Add");
        auto* pt = new QPushButton("Periodic table…");
        r->addWidget(m_elements, 1);
        r->addWidget(add);
        r->addWidget(pt);
        gl->addLayout(r);
        {   // automatic search
            auto* ar = new QHBoxLayout;
            auto* find = new QPushButton("Find edges automatically");
            find->setToolTip("Look for edge onsets in the spectrum shown (pixel, region or whole scan — the whole scan is the most\n"
                             "sensitive) and match each one to the tabulated EELS edges (Gatan EELS Atlas onsets)");
            m_sens = new QDoubleSpinBox;
            m_sens->setRange(3, 50);
            m_sens->setValue(6);
            m_sens->setDecimals(1);
            m_sens->setSuffix(" σ");
            m_sens->setToolTip("Threshold: how far above the noise a rise must be. Lower finds weaker edges and more false alarms.");
            ar->addWidget(find, 1);
            ar->addWidget(new QLabel("Threshold"));
            ar->addWidget(m_sens);
            gl->addLayout(ar);
            m_found = new QTableWidget(0, 3);
            m_found->setHorizontalHeaderLabels({"Onset ≈", "Edge (most likely first)", "Strength"});
            m_found->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
            m_found->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
            m_found->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
            m_found->verticalHeader()->hide();
            m_found->setSelectionBehavior(QAbstractItemView::SelectRows);
            m_found->setSelectionMode(QAbstractItemView::SingleSelection);
            m_found->setEditTriggers(QAbstractItemView::NoEditTriggers);
            m_found->setMinimumHeight(110);
            m_found->setVisible(false);
            gl->addWidget(m_found);
            m_foundInfo = new QLabel;
            m_foundInfo->setWordWrap(true);
            m_foundInfo->setVisible(false);
            gl->addWidget(m_foundInfo);
            auto* addF = new QPushButton("Add the ticked elements");
            addF->setVisible(false);
            gl->addWidget(addF);
            connect(find, &QPushButton::clicked, this, [this, addF] { findEdgesAuto(); addF->setVisible(!m_cands.empty()); });
            connect(addF, &QPushButton::clicked, this, [this] { addFoundEdges(); });
            connect(m_found, &QTableWidget::itemSelectionChanged, this, [this] {
                const int r = m_found->currentRow();
                if (r < 0 || r >= int(m_cands.size())) return;
                const double e = m_cands[size_t(r)].energy;
                m_plot->setXRange(e - std::max(60.0, 0.12 * e), e + std::max(90.0, 0.18 * e));
            });
        }
        m_nearInfo = new QLabel("Click the spectrum to list the edges near that energy.");
        m_nearInfo->setWordWrap(true);
        gl->addWidget(m_nearInfo);
        m_allEdges = new QCheckBox("Mark every tabulated edge in view");
        gl->addWidget(m_allEdges);
        connect(m_allEdges, &QCheckBox::toggled, this, [this] { refreshEdgeMarkers(); });
        m_table = new QTableWidget(0, 5);
        m_table->setHorizontalHeaderLabels({"Edge", "Bg from", "Bg to", "Signal from", "Signal to"});
        m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        m_table->verticalHeader()->hide();
        m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_table->setSelectionMode(QAbstractItemView::SingleSelection);
        m_table->setMinimumHeight(140);
        m_table->setToolTip("Energies in eV; edit the windows by double-clicking a cell");
        gl->addWidget(m_table);
        auto* r2 = new QHBoxLayout;
        auto* rm = new QPushButton("Remove edge");
        m_bgMethod = new QComboBox;
        m_bgMethod->addItems({"Power law, log-log least squares", "Power law, two-area (Egerton)"});
        r2->addWidget(m_bgMethod, 1);
        r2->addWidget(rm);
        gl->addLayout(r2);
        m_useRatio = new QCheckBox("Maps from the Fourier-ratio data (after deconvolution)");
        m_useRatio->setEnabled(false);
        gl->addWidget(m_useRatio);
        auto* run = new QPushButton(m_si ? "Compute edge maps" : "Integrate edges");
        gl->addWidget(run);
        m_edgeInfo = new QLabel;
        m_edgeInfo->setWordWrap(true);
        m_edgeInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
        gl->addWidget(m_edgeInfo);
        gl->addWidget(note("Maps: background-subtracted integral over the signal window, and jump ratio (mean post-edge / "
                           "mean pre-edge). Elemental quantification (cross-sections) is not included yet."));
        connect(add, &QPushButton::clicked, this, [this] { addElements(m_elements->text()); m_elements->clear(); });
        connect(m_elements, &QLineEdit::returnPressed, this, [this] { addElements(m_elements->text()); m_elements->clear(); });
        connect(pt, &QPushButton::clicked, this, [this] {
            QDialog dlg(this);
            dlg.setWindowTitle("EELS edges: elements");
            auto* dl = new QVBoxLayout(&dlg);
            auto* table = new PeriodicTable;
            std::set<int> sel;
            for (auto& e : m_edges) sel.insert(e.z);
            table->setSelected(sel);
            dl->addWidget(table);
            auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
            dl->addWidget(bb);
            connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
            connect(table, &PeriodicTable::toggled, this, [this](int z, bool on) {
                if (on) addElements(Xray::symbol(z));
                else {
                    for (int i = int(m_edges.size()) - 1; i >= 0; --i)
                        if (m_edges[size_t(i)].z == z) { m_edges.erase(m_edges.begin() + i); m_table->removeRow(i); }
                    refreshEdgeMarkers();
                    refreshPlot();
                }
            });
            dlg.exec();
        });
        connect(rm, &QPushButton::clicked, this, [this] {
            const int r = m_table->currentRow();
            if (r < 0) return;
            m_edges.erase(m_edges.begin() + r);
            m_table->removeRow(r);
            refreshEdgeMarkers();
            refreshPlot();
        });
        connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] {
            refreshPlot();
            zoomToEdge();
        });
        connect(m_table, &QTableWidget::cellChanged, this, [this] { if (!m_block) refreshPlot(); });
        connect(m_bgMethod, &QComboBox::currentIndexChanged, this, [this] { refreshPlot(); });
        connect(run, &QPushButton::clicked, this, &EelsTab::computeEdgeMaps);
        v->addWidget(g);
    }
    v->addStretch(1);
    return w;
}

// =====================================================================================================
//  selection, maps and the plot
// =====================================================================================================
void EelsTab::rebuildItems() {
    const QString cur = m_itemCombo->currentText();
    m_items.clear();
    if (m_hl) m_items.push_back({m_si ? "High loss" : "Core loss: " + m_hl->name, m_hl});
    if (m_ll) m_items.push_back({m_si ? "Low loss" : "Low loss: " + m_ll->name, m_ll});
    if (m_llDec) m_items.push_back({"Low loss — Fourier-log SSD", m_llDec});
    if (m_hlDec) m_items.push_back({"High loss — Fourier-ratio", m_hlDec});
    for (auto& d : m_extra) m_items.push_back({d->name, d});
    m_block = true;
    m_itemCombo->clear();
    for (auto& it : m_items) m_itemCombo->addItem(it.label);
    const int i = m_itemCombo->findText(cur);
    m_itemCombo->setCurrentIndex(i >= 0 ? i : 0);
    m_block = false;
    refreshPlot(i < 0);
    if (i < 0) defaultRange();
}

void EelsTab::setSpectrumItem(int i) {
    if (i < 0 || i >= int(m_items.size())) return;
    if (m_itemCombo->currentIndex() != i) {
        m_block = true;
        m_itemCombo->setCurrentIndex(i);
        m_block = false;
    }
    m_showSsd->setEnabled(m_items[size_t(i)].d->lowLoss);
    refreshEdgeMarkers();
    refreshPlot(true);
    defaultRange();
}

void EelsTab::addMap(const QString& name, ImagePtr img, int cmap, bool show, bool symmetric) {
    if (!img) return;
    img->title = name;
    img->source = m_source;
    Map m;
    m.img = img;
    m.disp.colormap = cmap;
    const auto lv = Proc::autoLevels(*img, 0.5, 99.5);
    m.disp.vmin = lv.first;
    m.disp.vmax = lv.second;
    if (symmetric) {
        const double a = std::max(std::fabs(lv.first), std::fabs(lv.second));
        m.disp.vmin = -a;
        m.disp.vmax = a;
    }
    if (!m_maps.count(name)) m_mapOrder << name;
    m_maps[name] = m;
    m_block = true;
    if (m_mapCombo->findText(name) < 0) m_mapCombo->addItem(name);
    if (m_mapCombo2->findText(name) < 0) m_mapCombo2->addItem(name);
    m_block = false;
    if (name == m_mapShown2 && m_split) m_view2->setImage(img, m_maps[name].disp, true);  // recomputed map shown on the right
    if (show) showMap(name);
}

void EelsTab::showMap(const QString& name) {
    auto it = m_maps.find(name);
    if (it == m_maps.end()) return;
    const bool first = m_mapShown.isEmpty();
    m_mapShown = name;
    m_block = true;
    m_mapCombo->setCurrentText(name);
    m_block = false;
    m_view->setImage(it->second.img, it->second.disp, !first);
    emit selectionChanged();
}

QStringList EelsTab::mapNames() const { return m_mapOrder; }

void EelsTab::fillMapCombo2() {
    const QSignalBlocker b(m_mapCombo2);
    m_ext = extSources(this);
    m_mapCombo2->clear();
    for (const QString& n : m_mapOrder) m_mapCombo2->addItem(n);
    if (!m_ext.isEmpty()) m_mapCombo2->insertSeparator(m_mapCombo2->count());
    for (const ExtSource& e : m_ext) m_mapCombo2->addItem("Tab › " + e.title);
    m_mapCombo2->setCurrentText(m_mapShown2);
}

void EelsTab::showMap2(const QString& name) {
    if (name.startsWith("Tab › ")) {  // an image of another tab
        if (m_ext.isEmpty()) m_ext = extSources(this);
        for (const ExtSource& e : m_ext)
            if ("Tab › " + e.title == name || e.title.endsWith(name.mid(6))) {
                ImagePtr img = e.image ? e.image() : nullptr;
                if (!img) return;
                m_mapShown2 = "Tab › " + e.title;
                m_view2->setImage(img, e.display ? e.display() : DisplayParams{}, false);
                fillMapCombo2();
                return;
            }
        return;
    }
    auto it = m_maps.find(name);
    if (it == m_maps.end()) return;
    const bool first = m_mapShown2.isEmpty();
    m_mapShown2 = name;
    m_block = true;
    m_mapCombo2->setCurrentText(name);
    m_block = false;
    m_view2->setImage(it->second.img, it->second.disp, !first);
    if (m_active == 1) emit selectionChanged();
}

void EelsTab::setSplit(bool on) {
    if (!m_si || on == m_split) return;
    m_split = on;
    {
        const QSignalBlocker b(m_splitBtn);
        m_splitBtn->setChecked(on);
    }
    if (on && m_mapShown2.isEmpty()) {  // start with a different map than the left one: the latest result
        QString pick = m_mapOrder.value(0);
        for (int i = int(m_mapOrder.size()) - 1; i >= 0; --i)
            if (m_mapOrder[i] != m_mapShown) { pick = m_mapOrder[i]; break; }
        showMap2(pick);
    }
    m_panel2->setVisible(on);
    if (!on && m_active == 1) { m_active = 0; emit selectionChanged(); }
    if (on) {
        m_mapSplit->setSizes({1000, 1000});
        m_view2->setRoi(m_roi.isNull() || (m_roi.width() == (m_hl ? m_hl : m_ll)->w && m_roi.height() == (m_hl ? m_hl : m_ll)->h) ? QRectF() : QRectF(m_roi));
        QTimer::singleShot(0, this, [this] { m_view2->zoomFit(); m_view->zoomFit(); });
    }
}

void EelsTab::selectPixel(int x, int y) {
    const auto* d = (m_hl ? m_hl : m_ll).get();
    if (!d || x < 0 || y < 0 || x >= d->w || y >= d->h) return;
    m_px = {x, y};
    m_roi = QRect();
    for (ImageView* v : {m_view, m_view2}) {
        v->setRoi(QRectF());
        v->update();
    }
    refreshPlot();
}

void EelsTab::selectRegion(const QRect& r) {
    const auto* d = (m_hl ? m_hl : m_ll).get();
    if (!d) return;
    m_roi = r.isNull() ? QRect(0, 0, d->w, d->h) : r.intersected(QRect(0, 0, d->w, d->h));
    m_px = {-1, -1};
    for (ImageView* v : {m_view, m_view2}) {
        if (r.isNull()) v->setRoi(QRectF());
        v->update();
    }
    refreshPlot();
}

std::vector<double> EelsTab::currentSpectrum(const Eels::Data& d) const {
    if (d.pixels() == 1) return d.spectrum(0, 0);
    if (m_px.x() >= 0 && m_roi.isNull()) return d.spectrum(std::min(m_px.x(), d.w - 1), std::min(m_px.y(), d.h - 1));
    const QRect r = m_roi.isNull() ? QRect(0, 0, d.w, d.h) : m_roi;
    auto s = d.sum(r);
    const double k = std::max(1, r.width() * r.height());
    for (double& v : s) v /= k;
    return s;
}

void EelsTab::refreshPlot(bool resetView) {
    const int i = m_itemCombo ? m_itemCombo->currentIndex() : -1;
    if (i < 0 || i >= int(m_items.size())) return;
    const auto& d = *m_items[size_t(i)].d;
    const auto x = d.axis();
    auto y = currentSpectrum(d);
    // selection text
    if (d.pixels() == 1) m_selLabel->setText("Single spectrum");
    else if (m_px.x() >= 0 && m_roi.isNull()) m_selLabel->setText(QString("Pixel (%1, %2)").arg(m_px.x()).arg(m_px.y()));
    else if (m_roi.width() == d.w && m_roi.height() == d.h) m_selLabel->setText(QString("Whole scan, mean of %1 pixels").arg(d.pixels()));
    else m_selLabel->setText(QString("Region %1 × %2 px at (%3, %4), mean per pixel").arg(m_roi.width()).arg(m_roi.height()).arg(m_roi.x()).arg(m_roi.y()));

    std::vector<XYPlot::Series> series;
    std::vector<XYPlot::Band> bands;
    const int row = m_table ? m_table->currentRow() : -1;
    const bool core = !d.lowLoss && row >= 0 && row < int(m_edges.size());
    QString extra;
    if (core) {
        const auto w = rowWindows(row);
        bands.push_back({w.bg0, w.bg1, QColor(120, 220, 255), "bg"});
        bands.push_back({w.sig0, w.sig1, QColor(140, 255, 150), "signal"});
        std::vector<double> bg;
        Eels::PowerLaw pl;
        const double I = Eels::edgeSpectrum(y, d.e0, d.de, w, Eels::BgMethod(m_bgMethod->currentIndex()), &bg, &pl);
        extra = pl.ok ? QString("   ·   %1: r = %2, signal %3 counts").arg(m_edges[size_t(row)].label()).arg(pl.r, 0, 'f', 2).arg(I, 0, 'g', 5)
                      : QString("   ·   %1: background fit failed (window outside the data or no counts)").arg(m_edges[size_t(row)].label());
        if (m_subtract->isChecked() && pl.ok) {
            const int c0 = d.channel(w.bg0);
            std::vector<double> xs(x.begin() + c0, x.end()), ys;
            for (int c = c0; c < d.n; ++c) ys.push_back(y[size_t(c)] - bg[size_t(c)]);
            series.push_back({xs, ys, Theme::accent(), "Background-subtracted", true});
        } else {
            series.push_back({x, y, Theme::accent(), m_items[size_t(i)].label, true});
            if (m_showBg->isChecked() && pl.ok) {
                const int c0 = d.channel(w.bg0);
                std::vector<double> xs(x.begin() + c0, x.end()), ys(bg.begin() + c0, bg.end());
                series.push_back({xs, ys, QColor(120, 220, 255), "Power-law background", false});
            }
        }
    } else {
        series.push_back({x, y, Theme::accent(), m_items[size_t(i)].label, true});
    }
    if (d.lowLoss && m_showSsd->isChecked()) {
        double I0 = 0;
        auto ssd = Eels::fourierLog(y, d.e0, d.de, false, &I0);
        series.push_back({x, ssd, QColor(120, 230, 140), "Fourier-log SSD", false});
    }
    if (d.lowLoss) {
        double I0 = 0, It = 0, thr = 0;
        const double tl = Eels::logRatioSpectrum(y, d.e0, d.de, &I0, &It, &thr);
        const double z = Eels::zlpPosition(y.data(), d.n, d.e0, d.de), fw = Eels::zlpFwhm(y.data(), d.n, d.e0, d.de);
        extra = QString("   ·   ZLP %1 eV, FWHM %2 eV, t/λ = %3").arg(z, 0, 'f', 2).arg(fw, 0, 'f', 2).arg(tl, 0, 'f', 3);
        const double lam = lambdaNm();
        if (std::isfinite(tl) && lam > 0) extra += QString(" → t ≈ %1 nm").arg(tl * lam, 0, 'f', 1);
        if (std::isfinite(thr)) bands.push_back({d.e0, thr, QColor(200, 200, 255), "zero loss"});
    }
    m_selLabel->setText(m_selLabel->text() + extra);
    m_plot->setBands(bands);
    m_plot->setLogY(m_logY->isChecked());
    m_plot->setSeries(series, resetView);
}

void EelsTab::refreshEdgeMarkers() {
    if (!m_plot) return;
    const int i = m_itemCombo ? m_itemCombo->currentIndex() : -1;
    std::vector<XYPlot::Marker> mk;
    if (i >= 0 && i < int(m_items.size())) {
        const auto& d = *m_items[size_t(i)].d;
        const double a = std::max(5.0, d.e0), b = d.energy(d.n - 1);
        std::set<int> sel;
        for (auto& e : m_edges) sel.insert(e.z);
        for (const auto& e : Eels::edgesIn(a, b)) {
            const bool chosen = sel.count(e.z) > 0;
            if (!chosen && !(m_allEdges && m_allEdges->isChecked())) continue;
            mk.push_back({e.onset, e.label(), chosen ? QColor(255, 210, 90) : QColor(160, 170, 190), chosen ? 0.9 : 0.35});
        }
        if (!d.lowLoss)
            for (const auto& c : m_cands)  // automatic search results
                mk.push_back({!c.matches.empty() && c.matches.front().first.delayed() ? c.energy : c.peak, "▲", QColor(255, 90, 200), 0.6});
    }
    m_plot->setMarkers(mk);
}

// =====================================================================================================
//  ZLP
// =====================================================================================================
void EelsTab::refreshZlpInfo() {
    if (!m_zlpInfo || !m_ll) return;
    const auto s = m_ll->pixels() > 1 ? m_ll->sum() : m_ll->spectrum(0, 0);
    const double fw = Eels::zlpFwhm(s.data(), m_ll->n, m_ll->e0, m_ll->de);
    QString t;
    if (m_ll->pixels() > 1) {
        auto z = m_aligned ? Eels::zlpMap(*m_ll) : m_zlpBefore;
        float mn = 1e30f, mx = -1e30f;
        for (float v : z) { mn = std::min(mn, v); mx = std::max(mx, v); }
        t = QString("ZLP position %1 eV (range %2 … %3 eV)%4.<br>Energy resolution (FWHM of the summed ZLP): %5 eV.")
                .arg(stats(z, 2)).arg(mn, 0, 'f', 2).arg(mx, 0, 'f', 2).arg(m_aligned ? ", after alignment" : "").arg(fw, 0, 'f', 2);
        if (m_aligned) {
            float bmn = 1e30f, bmx = -1e30f;
            for (float v : m_zlpBefore) { bmn = std::min(bmn, v); bmx = std::max(bmx, v); }
            t += QString("<br>Shifts applied: %1 … %2 eV (low and high loss).").arg(-bmx, 0, 'f', 2).arg(-bmn, 0, 'f', 2);
        }
    } else {
        const double z = Eels::zlpPosition(s.data(), m_ll->n, m_ll->e0, m_ll->de);
        t = QString("ZLP at %1 eV, FWHM %2 eV.").arg(z, 0, 'f', 2).arg(fw, 0, 'f', 2);
    }
    m_zlpInfo->setText(t);
}

void EelsTab::alignZlp() {
    if (!m_ll) return;
    BusyCursor busy;
    if (m_aligned) undoAlignment();
    const auto z = Eels::zlpMap(*m_ll);
    m_zlpBefore = z;
    Eels::shiftSpectra(*m_ll, z);
    if (m_hl && m_hl->w == m_ll->w && m_hl->h == m_ll->h) Eels::shiftSpectra(*m_hl, z);
    m_aligned = true;
    m_llDec.reset();
    m_hlDec.reset();
    if (m_useRatio) { m_useRatio->setChecked(false); m_useRatio->setEnabled(false); }
    if (m_undoBtn) m_undoBtn->setEnabled(true);
    if (m_alignBtn) m_alignBtn->setText("Align ZLP again");
    rebuildItems();
    refreshZlpInfo();
    emit selectionChanged();
}

void EelsTab::undoAlignment() {
    if (!m_aligned) return;
    if (m_llOrig) m_ll = std::make_shared<Eels::Data>(*m_llOrig);
    if (m_hlOrig) m_hl = std::make_shared<Eels::Data>(*m_hlOrig);
    m_aligned = false;
    m_llDec.reset();
    m_hlDec.reset();
    if (m_undoBtn) m_undoBtn->setEnabled(false);
    if (m_alignBtn) m_alignBtn->setText("Align ZLP");
    rebuildItems();
    refreshZlpInfo();
}

// =====================================================================================================
//  thickness
// =====================================================================================================
Eels::Microscope EelsTab::microscope() const {
    Eels::Microscope m;
    m.e0keV = m_e0 ? m_e0->value() : 300;
    m.alpha = m_alpha ? m_alpha->value() : 0;
    m.beta = m_beta ? m_beta->value() : 0;
    m.known = true;
    return m;
}

double EelsTab::lambdaNm(QString* how) const {
    if (!m_method) return 0;
    const auto m = microscope();
    if (m_method->currentIndex() == 1) {
        const auto c = Eels::parseComposition(m_comp->text(), m_units->currentIndex() == 0);
        if (!c.ok()) return 0;
        const double z = Eels::zeffMalis(c), l = Eels::mfpMalis(m.e0keV, m.beta, z);
        if (how) *how = QString("Malis: Z_eff = %1, E₀ = %2 kV, β = %3 mrad").arg(z, 0, 'f', 2).arg(m.e0keV, 0, 'f', 0).arg(m.beta, 0, 'f', 1);
        return std::isfinite(l) ? l : 0;
    }
    const double rho = m_density->value();
    double l = Eels::mfpIakoubovskii(rho, m.e0keV);
    QString h = QString("Iakoubovskii: ρ = %1 g/cm³, E₀ = %2 kV").arg(rho, 0, 'f', 3).arg(m.e0keV, 0, 'f', 0);
    if (m_angCorr->isChecked() && (m.alpha > 0 || m.beta > 0)) {
        const double k = Eels::iakoubovskiiAngularCorrection(rho, m.e0keV, m.alpha, m.beta);
        l /= k;  // t = (t/λ)·k·λ  ⇔  effective λ / k
        h += QString(", α/β correction ×%1").arg(k, 0, 'f', 4);
    }
    if (how) *how = h;
    return std::isfinite(l) ? l : 0;
}

void EelsTab::refreshMaterial() {
    if (!m_compInfo) { refreshPlot(); return; }
    const auto c = Eels::parseComposition(m_comp->text(), m_units->currentIndex() == 0);
    if (!c.ok()) m_compInfo->setText("<span style='color:#ff8080'>" + c.error.toHtmlEscaped() + "</span>");
    else {
        const double rho = Eels::densityMixture(c);
        m_compInfo->setText(QString("%1<br>Z_eff (Malis) = %2%3").arg(c.describe().toHtmlEscaped()).arg(Eels::zeffMalis(c), 0, 'f', 2)
                                .arg(rho > 0 ? QString(" · rule-of-mixtures density %1 g/cm³").arg(rho, 0, 'f', 2) : QString()));
    }
    m_angCorr->setEnabled(m_method->currentIndex() == 0);
    m_density->setEnabled(m_method->currentIndex() == 0);
    QString how;
    const double l = lambdaNm(&how);
    m_lambdaInfo->setText(l > 0 ? QString("<b>λ = %1 nm</b>  (%2)").arg(l, 0, 'f', 1).arg(how)
                                : QString("<span style='color:#ff8080'>No mean free path: check the composition, density and β.</span>"));
    refreshPlot();
}

void EelsTab::computeThickness() {
    if (!m_ll) return;
    BusyCursor busy;
    QString how;
    const double lam = lambdaNm(&how);
    if (m_si) {
        const auto lr = Eels::logRatio(*m_ll);
        addMap("t/λ (log-ratio)", Eels::mapImage(*m_ll, lr.tOverLambda, "t/λ"), kViridis, lam <= 0);
        addMap("Elastic threshold (eV)", Eels::mapImage(*m_ll, lr.threshold, "Elastic threshold (eV)"), kViridis, false);
        addMap("Zero-loss intensity", Eels::mapImage(*m_ll, lr.I0, "Zero-loss intensity"), kGray, false);
        QString t = QString("t/λ = %1").arg(stats(lr.tOverLambda, 3));
        if (lam > 0) {
            std::vector<float> tn(lr.tOverLambda.size());
            for (size_t k = 0; k < tn.size(); ++k) tn[k] = float(lr.tOverLambda[k] * lam);
            addMap("Thickness (nm)", Eels::mapImage(*m_ll, tn, "Thickness (nm)"), kViridis, true);
            t += QString("<br><b>t = %1</b> with λ = %2 nm<br>(%3)").arg(stats(tn, 1, "nm")).arg(lam, 0, 'f', 1).arg(how);
            m_thickSummary = QString("t/λ %1; t %2 (λ %3 nm, %4)").arg(stats(lr.tOverLambda, 3), stats(tn, 1, "nm")).arg(lam, 0, 'f', 1).arg(how);
        } else {
            m_thickSummary = "t/λ " + stats(lr.tOverLambda, 3);
        }
        int bad = 0;
        for (float v : lr.tOverLambda) bad += !std::isfinite(v);
        if (bad) t += QString("<br><span style='color:#ffb070'>%1 pixels without an elastic threshold (NaN).</span>").arg(bad);
        bool thick = false;
        for (float v : lr.tOverLambda) thick |= std::isfinite(v) && v > 3;
        if (thick) t += "<br><span style='color:#ffb070'>t/λ > 3 in places: the log-ratio method becomes unreliable.</span>";
        m_thickInfo->setText(t);
    } else {
        const auto s = m_ll->spectrum(0, 0);
        double I0 = 0, It = 0, thr = 0;
        const double tl = Eels::logRatioSpectrum(s, m_ll->e0, m_ll->de, &I0, &It, &thr);
        QString t = QString("t/λ = <b>%1</b> (I₀ up to %2 eV)").arg(tl, 0, 'f', 3).arg(thr, 0, 'f', 1);
        if (lam > 0 && std::isfinite(tl)) t += QString("<br><b>t = %1 nm</b> with λ = %2 nm (%3)").arg(tl * lam, 0, 'f', 1).arg(lam, 0, 'f', 1).arg(how);
        m_thickSummary = QString("t/λ %1, t %2 nm").arg(tl, 0, 'f', 3).arg(tl * lam, 0, 'f', 1);
        m_thickInfo->setText(t);
    }
    emit selectionChanged();
}

QString EelsTab::thicknessSummary() const { return m_thickSummary; }
QString EelsTab::edgeSummary() const { return m_edgeSummary; }

void EelsTab::setMaterial(const QString& comp, double density, bool iak) {
    if (!m_comp) return;
    m_material->setCurrentIndex(0);
    m_comp->setText(comp);
    if (density > 0) m_density->setValue(density);
    m_method->setCurrentIndex(iak ? 0 : 1);
    refreshMaterial();
}

// =====================================================================================================
//  deconvolution
// =====================================================================================================
void EelsTab::runFourierLogSI() {
    if (!m_ll) return;
    BusyCursor busy;
    if (m_ll->pixels() > 1) m_llDec = Eels::fourierLogSI(*m_ll);
    else {
        m_llDec = std::make_shared<Eels::Data>(*m_ll);
        const auto r = Eels::fourierLog(m_ll->spectrum(0, 0), m_ll->e0, m_ll->de);
        for (int c = 0; c < m_ll->n; ++c) m_llDec->d[size_t(c)] = float(r[size_t(c)]);
    }
    if (!m_llDec) return;
    m_llDec->name = m_ll->name + " (Fourier-log SSD)";
    if (m_decInfo) m_decInfo->setText("Fourier-log done: “Low loss — Fourier-log SSD” in the spectrum list.");
    rebuildItems();
    setSpectrumItem(m_itemCombo->findText("Low loss — Fourier-log SSD"));
}

void EelsTab::runFourierRatioSI() {
    if (!m_ll || !m_hl) return;
    if (std::fabs(m_ll->de - m_hl->de) > 1e-6 * m_hl->de) {
        m_decInfo->setText("<span style='color:#ff8080'>Fourier-ratio needs the same eV/channel in the low and high loss.</span>");
        return;
    }
    BusyCursor busy;
    if (m_hl->pixels() > 1) m_hlDec = Eels::fourierRatioSI(*m_hl, *m_ll);
    else {
        m_hlDec = std::make_shared<Eels::Data>(*m_hl);
        const auto r = Eels::fourierRatio(m_hl->spectrum(0, 0), m_hl->e0, m_ll->spectrum(0, 0), m_ll->e0, m_hl->de);
        for (int c = 0; c < m_hl->n; ++c) m_hlDec->d[size_t(c)] = float(r[size_t(c)]);
    }
    if (!m_hlDec) {
        m_decInfo->setText("<span style='color:#ff8080'>Fourier-ratio needs low and high loss on the same pixel grid.</span>");
        return;
    }
    m_hlDec->name = m_hl->name + " (Fourier-ratio)";
    if (m_decInfo) m_decInfo->setText("Fourier-ratio done: “High loss — Fourier-ratio” in the spectrum list. For edges, the background "
                                      "is fitted after deconvolution (edges sharpen, the pre-edge keeps its power law).");
    if (m_useRatio) m_useRatio->setEnabled(true);
    rebuildItems();
    setSpectrumItem(m_itemCombo->findText("High loss — Fourier-ratio"));
}

// =====================================================================================================
//  edges
// =====================================================================================================
void EelsTab::addEdgeRow(const Eels::Edge& e) {
    for (auto& x : m_edges)
        if (x.z == e.z && x.shell == e.shell) return;
    const auto* d = m_hl.get();
    std::vector<double> others;
    for (auto& x : m_edges) others.push_back(x.onset);
    others.push_back(e.onset);
    const auto w = Eels::defaultWindows(e, d->e0, d->energy(d->n - 1), others);
    m_edges.push_back(e);
    const int r = m_table->rowCount();
    m_block = true;
    m_table->insertRow(r);
    auto* it = new QTableWidgetItem(QString("%1 (%2)").arg(e.label()).arg(e.onset, 0, 'f', 0));
    it->setFlags(it->flags() & ~Qt::ItemIsEditable);
    m_table->setItem(r, 0, it);
    const double v[4] = {w.bg0, w.bg1, w.sig0, w.sig1};
    for (int k = 0; k < 4; ++k) m_table->setItem(r, k + 1, new QTableWidgetItem(QString::number(v[k], 'f', 1)));
    m_block = false;
}

void EelsTab::addElements(const QString& text) {
    if (!m_hl || !m_table) return;
    static const QRegularExpression sep("[\\s,;]+");
    const auto* d = m_hl.get();
    const double a = d->e0 + 10, b = d->energy(d->n - 1) - 20;
    QStringList none;
    for (const QString& sym : text.split(sep, Qt::SkipEmptyParts)) {
        const int z = Xray::zOf(sym);
        if (z <= 0) { none << sym; continue; }
        int k = 0;
        for (const auto& e : Eels::edgesOf(z))
            if (e.onset > a && e.onset < b) { addEdgeRow(e); ++k; }
        if (!k) none << sym;
    }
    // re-derive windows so each background window stays clear of the lower edges now in the table
    std::vector<size_t> order(m_edges.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::vector<double> onsets;
    for (auto& e : m_edges) onsets.push_back(e.onset);
    m_block = true;
    for (size_t r = 0; r < m_edges.size(); ++r) {
        const auto w = Eels::defaultWindows(m_edges[r], d->e0, d->energy(d->n - 1), onsets);
        const double v[4] = {w.bg0, w.bg1, w.sig0, w.sig1};
        for (int k = 0; k < 4; ++k) m_table->item(int(r), k + 1)->setText(QString::number(v[k], 'f', 1));
    }
    m_block = false;
    if (!none.isEmpty() && m_nearInfo) m_nearInfo->setText("No K, L2,3 or M4,5 edge of " + none.join(", ") + " in this energy range.");
    if (m_table->currentRow() < 0 && m_table->rowCount() > 0) m_table->selectRow(0);
    refreshEdgeMarkers();
    refreshPlot();
}

Eels::Edge EelsTab::rowEdge(int row) const { return m_edges[size_t(row)]; }

Eels::EdgeWindows EelsTab::rowWindows(int row) const {
    Eels::EdgeWindows w;
    auto val = [&](int c) { auto* it = m_table->item(row, c); return it ? it->text().toDouble() : 0.0; };
    w.bg0 = val(1);
    w.bg1 = val(2);
    w.sig0 = val(3);
    w.sig1 = val(4);
    return w;
}

void EelsTab::selectEdgeRow(int row) {
    if (m_table && row >= 0 && row < m_table->rowCount()) m_table->selectRow(row);
    zoomToEdge();
}

void EelsTab::zoomToEdge() {
    const int r = m_table ? m_table->currentRow() : -1;
    const int it = m_itemCombo->currentIndex();
    if (r < 0 || it < 0 || it >= int(m_items.size()) || m_items[size_t(it)].d->lowLoss) return;
    const auto w = rowWindows(r);
    const double span = w.sig1 - w.bg0;
    m_plot->setXRange(w.bg0 - 0.25 * span, w.sig1 + 0.5 * span);  // double-click the plot: whole spectrum
}

void EelsTab::defaultRange() {
    const int it = m_itemCombo->currentIndex();
    if (it < 0 || it >= int(m_items.size())) return;
    const auto& d = *m_items[size_t(it)].d;
    if (d.lowLoss) m_plot->setXRange(std::max(d.e0, -20.0), std::min(d.energy(d.n - 1), 150.0));  // ZLP + plasmons
}

void EelsTab::computeEdgeMaps() {
    if (!m_hl || m_edges.empty()) {
        if (m_edgeInfo) m_edgeInfo->setText("Add elements first (e.g. “Ti O Al”).");
        return;
    }
    BusyCursor busy;
    const bool ratio = m_useRatio && m_useRatio->isChecked() && m_hlDec;
    const auto& d = ratio ? *m_hlDec : *m_hl;
    const auto method = Eels::BgMethod(m_bgMethod->currentIndex());
    QStringList lines, summary;
    QString first;
    for (int r = 0; r < int(m_edges.size()); ++r) {
        const auto e = m_edges[size_t(r)];
        const auto w = rowWindows(r);
        if (m_si) {
            const auto res = Eels::edgeMap(d, w, method);
            const QString base = e.label() + (ratio ? " (Fourier-ratio)" : "");
            addMap(base + " signal", Eels::mapImage(d, res.signal, base + " signal"), kInferno, false);
            addMap(base + " jump ratio", Eels::mapImage(d, res.jump, base + " jump ratio"), kInferno, false);
            addMap(base + " background exponent r", Eels::mapImage(d, res.r, base + " r"), kViridis, false);
            if (first.isEmpty()) first = base + " signal";
            int neg = 0, n = 0;
            for (float v : res.signal) if (std::isfinite(v)) { ++n; neg += v < 0; }
            QString l = QString("<b>%1</b>: signal %2, jump ratio %3, r %4").arg(e.label(), stats(res.signal, 0), stats(res.jump, 2), stats(res.r, 2));
            if (n && neg > n / 4) l += QString(" <span style='color:#ffb070'>(%1 % of pixels negative: weak edge or windows overlap another edge)</span>").arg(100 * neg / n);
            lines << l;
            summary << QString("%1 signal %2").arg(e.label(), stats(res.signal, 0));
        } else {
            const auto s = d.spectrum(0, 0);
            Eels::PowerLaw p;
            const double I = Eels::edgeSpectrum(s, d.e0, d.de, w, method, nullptr, &p);
            lines << QString("<b>%1</b>: signal %2 counts (r = %3)").arg(e.label()).arg(I, 0, 'g', 5).arg(p.r, 0, 'f', 2);
            summary << QString("%1 %2").arg(e.label()).arg(I, 0, 'g', 5);
        }
    }
    m_edgeInfo->setText(lines.join("<br>"));
    m_edgeSummary = summary.join("; ");
    if (!first.isEmpty()) showMap(first);
    emit selectionChanged();
}

void EelsTab::setShowSsd(bool on) { m_showSsd->setChecked(on); }

// =====================================================================================================
//  automatic edge search
// =====================================================================================================
int EelsTab::findEdgesAuto() {
    if (!m_hl || !m_found) return 0;
    // the spectrum shown if it is a core-loss one, else the high loss with the same selection
    const int it = m_itemCombo->currentIndex();
    Eels::DataPtr d = (it >= 0 && it < int(m_items.size()) && !m_items[size_t(it)].d->lowLoss) ? m_items[size_t(it)].d : m_hl;
    if (d != m_items[size_t(std::max(0, it))].d) setSpectrumItem(m_itemCombo->findText(m_items.front().label));
    const auto s = currentSpectrum(*d);
    m_cands = Eels::findEdges(s, d->e0, d->de, m_sens->value());
    m_found->setRowCount(0);
    std::set<int> have;
    for (auto& e : m_edges) have.insert(e.z);
    for (int r = 0; r < int(m_cands.size()); ++r) {
        const auto& c = m_cands[size_t(r)];
        m_found->insertRow(r);
        const bool delayed = !c.matches.empty() && c.matches.front().first.delayed();
        auto* e = new QTableWidgetItem(QString("%1 eV").arg(delayed ? c.energy : c.peak, 0, 'f', 0));  // ≈ onset
        e->setFlags(e->flags() | Qt::ItemIsUserCheckable);
        // ticked: a good tabulated match comfortably above the threshold
        const bool good = c.best >= 0.3 && c.significance >= m_sens->value() + 2 && !c.matches.empty();
        e->setCheckState(good ? Qt::Checked : Qt::Unchecked);
        m_found->setItem(r, 0, e);
        auto* cb = new QComboBox;
        for (auto& [ed, sc] : c.matches)
            cb->addItem(QString("%1  (%2 eV)%3").arg(ed.label()).arg(ed.onset, 0, 'f', 0).arg(ed.major ? "" : ", minor"), ed.z);
        cb->addItem(c.matches.empty() ? "no tabulated edge fits (fine structure?)" : "— none of these —", 0);
        if (c.matches.empty()) e->setCheckState(Qt::Unchecked);
        cb->setToolTip("Tabulated edges that fit this rise, most likely first (position, edge shape, other edges of the element "
                       "found or missing, how common the element is). Pick another one if you know better.");
        m_found->setCellWidget(r, 1, cb);
        connect(cb, &QComboBox::currentIndexChanged, this, [this, r, cb] {
            if (auto* x = m_found->item(r, 0)) x->setCheckState(cb->currentData().toInt() > 0 ? Qt::Checked : Qt::Unchecked);
        });
        const QString strength = c.significance >= 100 ? "very strong" : c.significance >= 25 ? "strong" : c.significance >= 10 ? "clear" : "weak";
        auto* st = new QTableWidgetItem(QString("%1 (%2σ)").arg(strength).arg(c.significance, 0, 'f', 0));
        st->setToolTip(QString("Steepest at %1 eV, rise width %2 eV, intensity after the rise %3× the extrapolated background")
                           .arg(c.peak, 0, 'f', 1).arg(c.width, 0, 'f', 1).arg(c.jump, 0, 'f', 3));
        m_found->setItem(r, 2, st);
    }
    m_found->setVisible(true);
    m_foundInfo->setVisible(true);
    m_foundInfo->setText(m_cands.empty()
        ? QString("No edge above %1σ in this spectrum. Select a larger region (or the whole scan), or lower the threshold.").arg(m_sens->value(), 0, 'f', 1)
        : QString("%1 rise(s) found in “%2” (%3). Ticked: confident matches. Check each one on the spectrum (click a row), "
                  "then add.").arg(m_cands.size()).arg(m_itemCombo->currentText(), m_selLabel->text().section("   ·", 0, 0)));
    refreshEdgeMarkers();
    return int(m_cands.size());
}

int EelsTab::addFoundEdges() {
    if (!m_found) return 0;
    QStringList syms;
    for (int r = 0; r < m_found->rowCount(); ++r) {
        auto* it = m_found->item(r, 0);
        auto* cb = qobject_cast<QComboBox*>(m_found->cellWidget(r, 1));
        if (!it || !cb || it->checkState() != Qt::Checked) continue;
        const int z = cb->currentData().toInt();
        if (z > 0 && !syms.contains(Xray::symbol(z))) syms << Xray::symbol(z);
    }
    if (!syms.isEmpty()) addElements(syms.join(' '));
    return int(syms.size());
}

QStringList EelsTab::foundSummary() const {
    QStringList out;
    for (int r = 0; m_found && r < m_found->rowCount(); ++r) {
        auto* it = m_found->item(r, 0);
        auto* cb = qobject_cast<QComboBox*>(m_found->cellWidget(r, 1));
        out << QString("%1 %2 → %3").arg(it && it->checkState() == Qt::Checked ? "[x]" : "[ ]", it ? it->text() : QString(),
                                          cb ? cb->currentText() : QString());
    }
    return out;
}
