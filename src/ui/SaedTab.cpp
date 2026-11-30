#include "SaedTab.h"
#include "ImageView.h"
#include "SpectrumView.h"
#include "StatusLight.h"
#include "Theme.h"
#include "core/Saed.h"
#include "core/Xray.h"
#include "io/CifLibrary.h"
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QSpinBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextStream>
#include <QTimer>
#include <QDateTime>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <cmath>

namespace {

const QColor kPhaseColors[] = {QColor("#ffcc33"), QColor("#ff5c8a"), QColor("#7ee07e"), QColor("#b388ff"), QColor("#ff9f43"), QColor("#4dd0e1")};
constexpr const char* kCodBase = "https://www.crystallography.net/cod/";

QGroupBox* group(const QString& t) {
    auto* g = new QGroupBox(t);
    g->setStyleSheet(Theme::css("QGroupBox { color:#3fd3ff; font-weight:600; border:1px solid #334052; border-radius:6px; margin-top:10px; padding-top:6px; }"
                     "QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; }"));
    return g;
}

QTableWidget* table(const QStringList& headers) {
    auto* t = new QTableWidget(0, headers.size());
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    Theme::makeColumnsResizable(t);
    return t;
}

void setRow(QTableWidget* t, int row, const QStringList& vals, const QColor& fg = QColor()) {
    for (int c = 0; c < vals.size(); ++c) {
        auto* it = new QTableWidgetItem(vals[c]);
        if (fg.isValid() && c == 0) it->setForeground(fg);
        it->setTextAlignment(Qt::AlignVCenter | (c == 0 ? Qt::AlignLeft : Qt::AlignRight));
        t->setItem(row, c, it);
    }
}

QString plainHkl(int h, int k, int l) { return QString("%1 %2 %3").arg(h).arg(k).arg(l); }

// "TiB2" → "B2 Ti" (COD/Hill order: C, H first if carbon present, else alphabetical)
QString hillFormula(const QString& in, bool* ok) {
    static const QRegularExpression tok("([A-Z][a-z]?)(\\d*\\.?\\d*)");
    QMap<QString, double> n;
    int consumed = 0;
    auto it = tok.globalMatch(in);
    while (it.hasNext()) {
        auto m = it.next();
        if (m.capturedStart() != consumed) { *ok = false; return {}; }
        consumed = m.capturedEnd();
        if (Xray::zOf(m.captured(1)) == 0) { *ok = false; return {}; }
        n[m.captured(1)] += m.captured(2).isEmpty() ? 1.0 : m.captured(2).toDouble();
    }
    *ok = consumed == in.size() && !n.isEmpty();
    if (!*ok) return {};
    QStringList order;
    if (n.contains("C")) {
        order << "C";
        if (n.contains("H")) order << "H";
    }
    for (auto k = n.keyBegin(); k != n.keyEnd(); ++k)
        if (!order.contains(*k)) order << *k;  // QMap keys are sorted
    if (n.contains("C")) {
        QStringList rest = order.mid(n.contains("H") ? 2 : 1);
        rest.sort();
        order = order.mid(0, n.contains("H") ? 2 : 1) + rest;
    }
    QStringList parts;
    for (const QString& e : order) {
        double v = n[e];
        parts << (std::fabs(v - 1) < 1e-9 ? e : e + QString::number(v, 'g', 6));
    }
    return parts.join(' ');
}

// Hover help for the rms column: how to judge an indexing.
QString rmsGuide(bool rings) {
    const QString what = rings ? "rings" : "spots";
    return QString(
               "<b>rms</b> = typical mismatch between measured and calculated spacings (|g| or d), in %."
               "<table cellspacing='0' cellpadding='3' style='margin-top:6px'>"
               "<tr><td style='color:#39e08a'><b>&lt; 1 %</b></td><td>very good — about as precise as SAED gets</td></tr>"
               "<tr><td style='color:#ffc233'><b>1 – 2 %</b></td><td>acceptable — typical with a nominal calibration or a slightly off centre</td></tr>"
               "<tr><td style='color:#ff4d5e'><b>&gt; 2 – 3 %</b></td><td>suspect — calibration, centre, wrong phase, or a forced fit</td></tr>"
               "</table>"
               "<p style='margin-top:6px'>Judge it <b>together with</b>:</p><ul style='margin-top:0'>"
               "<li><b>How much is explained</b> — aim for ≥ %1 of the %2; a low rms on a few matches is easy by chance "
               "(big cells have many reflections).</li>"
               "<li><b>Number of matches</b> — 2–3 %2 fit almost anything; use ≥ 4–5.</li>"
               "<li><b>Scale</b> ≈ 1.00 ± 0.02 once calibrated; far off = calibration error or a coincidence.</li>"
               "%3"
               "<li><b>Look-alikes (≈)</b> — spacings alone cannot decide between them.</li></ul>"
               "<p>The status light combines these: green = ≥ 4 %2, ≥ %1 matched and rms ≤ 1.5 %.</p>")
        .arg(rings ? "80 %" : "75 %", what,
             rings ? "<li><b>Strong rings present</b> — a real phase shows its strong rings (“% of its strong rings seen”).</li>" : QString());
}

// "a = 4.0499 Å" (cubic), "a = 3.03, c = 3.23 Å, γ = 120°" (hexagonal) … scaled by k
QString latticeText(const Cryst::Crystal& c, double k = 1.0) {
    auto L = [&](double v) { return QString::number(v * k, 'f', 4); };
    auto A = [](double v) { return QString::number(v, 'f', 2) + "°"; };
    const bool ab = std::fabs(c.a - c.b) < 1e-4, bc = std::fabs(c.b - c.c) < 1e-4;
    const bool right = std::fabs(c.alpha - 90) < 1e-3 && std::fabs(c.beta - 90) < 1e-3 && std::fabs(c.gamma - 90) < 1e-3;
    const bool hex = ab && std::fabs(c.alpha - 90) < 1e-3 && std::fabs(c.beta - 90) < 1e-3 && std::fabs(c.gamma - 120) < 1e-3;
    if (right && ab && bc) return "a = " + L(c.a) + " Å";
    if (right && ab) return "a = " + L(c.a) + ",  c = " + L(c.c) + " Å";
    if (hex) return "a = " + L(c.a) + ",  c = " + L(c.c) + " Å,  γ = 120°";
    if (right) return "a = " + L(c.a) + ",  b = " + L(c.b) + ",  c = " + L(c.c) + " Å";
    return "a = " + L(c.a) + ",  b = " + L(c.b) + ",  c = " + L(c.c) + " Å,  α = " + A(c.alpha) + ",  β = " + A(c.beta) + ",  γ = " + A(c.gamma);
}


}  // namespace

// ================================================================ construction
SaedTab::SaedTab(ImagePtr pattern, QWidget* parent) : QWidget(parent), m_img(std::move(pattern)) {
    m_pxNominal = Saed::pixelSizeInvA(*m_img);
    // display: diffraction has a huge dynamic range
    auto lv = Proc::autoLevels(*m_img, 1.0, 99.9);
    m_disp.vmin = lv.first;
    m_disp.vmax = lv.second;
    m_disp.gamma = 0.45;
    m_net = new QNetworkAccessManager(this);
    buildUi();
    loadSavedCalibration();
    autoCentre();
}

QList<ImageView*> SaedTab::views() const { return {m_view}; }

void SaedTab::setSelectedDisplay(const DisplayParams& d) {
    m_disp = d;
    m_view->setDisplay(d);
}

void SaedTab::buildUi() {
    m_view = new ImageView;
    m_view->setOfferSaed(false);  // already the SAED workspace
    m_view->setImage(m_img, m_disp);
    connect(m_view, &ImageView::clicked, this, &SaedTab::onClicked);

    auto* ctrl = new QWidget;
    auto* cl = new QVBoxLayout(ctrl);
    cl->setContentsMargins(6, 6, 6, 6);
    m_light = new StatusLight;
    connect(m_light, &StatusLight::stateChanged, this, [this](StatusLight::State st) { emit indexStatusChanged(int(st)); });
    cl->addWidget(m_light);
    cl->addWidget(buildCalibration());
    cl->addWidget(buildPhases());
    cl->addWidget(buildFinder());
    m_mode = new QTabWidget;
    m_mode->addTab(buildSpots(), "Spots (single crystal)");
    m_mode->addTab(buildRings(), "Rings (polycrystalline)");
    connect(m_mode, &QTabWidget::currentChanged, this, [this] { setPick(PickNone); updateOverlay(); updateLight(); });
    cl->addWidget(m_mode, 1);
    {
        // labels on the pattern (spots and rings) — can be changed any time, also after indexing
        auto* lh = new QHBoxLayout;
        m_labelMode = new QComboBox;
        m_labelMode->addItems({"hkl", "hkl + d (Å)", "hkl on all calculated reflections / rings", "Spot / ring numbers", "No labels"});
        m_labelMode->setToolTip("Labels on the pattern:\n"
                                "• hkl — indexed spots / indexed rings\n"
                                "• hkl + d — plus the measured d (spots) or the calculated d (rings)\n"
                                "• all calculated — every simulated spot / every calculated ring of the phase (unobserved rings dotted)\n"
                                "• numbers — spot numbers / detected-ring numbers (#1, #2 …, as in the tables)\n"
                                "Save the labelled view with \"Save labelled pattern\" or Ctrl+C.");
        m_labelSize = new QSpinBox;
        m_labelSize->setRange(8, 60);
        m_labelSize->setSuffix(" px");
        m_labelSize->setToolTip("Size of the spot / ring labels; applies immediately, including to saved / copied images");
        auto* smaller = new QPushButton("A−");
        auto* larger = new QPushButton("A+");
        for (auto* b : {smaller, larger}) b->setFixedWidth(34);
        smaller->setToolTip("Smaller labels");
        larger->setToolTip("Larger labels");
        QSettings st;
        m_labelMode->setCurrentIndex(std::clamp(st.value("saed/labelMode", 0).toInt(), 0, 4));
        m_labelSize->setValue(st.value("saed/labelSize", 14).toInt());
        lh->addWidget(new QLabel("Labels"));
        lh->addWidget(m_labelMode, 1);
        lh->addWidget(smaller);
        lh->addWidget(m_labelSize);
        lh->addWidget(larger);
        cl->addLayout(lh);
        // info box (top-left panel) size, independent of the labels
        auto* ih = new QHBoxLayout;
        m_infoSize = new QSpinBox;
        m_infoSize->setRange(8, 60);
        m_infoSize->setSuffix(" px");
        m_infoSize->setValue(st.value("saed/infoSize", 14).toInt());
        m_infoSize->setToolTip("Text size of the info box (phase, lattice parameters, zone axis, fit)");
        auto* iSmaller = new QPushButton("A−");
        auto* iLarger = new QPushButton("A+");
        for (auto* b : {iSmaller, iLarger}) b->setFixedWidth(34);
        ih->addWidget(new QLabel("Info box"));
        ih->addStretch();
        ih->addWidget(iSmaller);
        ih->addWidget(m_infoSize);
        ih->addWidget(iLarger);
        cl->addLayout(ih);
        connect(m_infoSize, &QSpinBox::valueChanged, this, [this](int v) { QSettings().setValue("saed/infoSize", v); updateOverlay(); });
        connect(iSmaller, &QPushButton::clicked, this, [this] { m_infoSize->setValue(m_infoSize->value() - 2); });
        connect(iLarger, &QPushButton::clicked, this, [this] { m_infoSize->setValue(m_infoSize->value() + 2); });
        connect(m_labelMode, &QComboBox::currentIndexChanged, this, [this](int i) { QSettings().setValue("saed/labelMode", i); updateOverlay(); });
        connect(m_labelSize, &QSpinBox::valueChanged, this, [this](int v) { QSettings().setValue("saed/labelSize", v); updateOverlay(); });
        connect(smaller, &QPushButton::clicked, this, [this] { m_labelSize->setValue(m_labelSize->value() - 2); });
        connect(larger, &QPushButton::clicked, this, [this] { m_labelSize->setValue(m_labelSize->value() + 2); });
    }
    m_showInfo = new QCheckBox("Info box on the pattern (phase, lattice parameters, zone, fit)");
    m_showInfo->setChecked(QSettings().value("saed/showInfo", true).toBool());
    cl->addWidget(m_showInfo);
    connect(m_showInfo, &QCheckBox::toggled, this, [this](bool on) { QSettings().setValue("saed/showInfo", on); updateOverlay(); });
    auto* eh = new QHBoxLayout;
    auto* expImg = new QPushButton("Save labelled pattern (PNG)…");
    expImg->setToolTip("The pattern with labels, simulated spots / rings, zone axis and scale bar (up to 2048 px wide).\nCtrl+C copies the same image.");
    auto* exp = new QPushButton("Export results (CSV)…");
    eh->addWidget(expImg);
    eh->addWidget(exp);
    cl->addLayout(eh);
    connect(exp, &QPushButton::clicked, this, &SaedTab::exportCsv);
    connect(expImg, &QPushButton::clicked, this, [this] {
        QString path = QFileDialog::getSaveFileName(this, "Save labelled pattern", QFileInfo(m_img->source).completeBaseName() + "_indexed.png",
                                                    "PNG (*.png);;TIFF (*.tif);;JPEG (*.jpg)");
        if (path.isEmpty()) return;
        if (!renderLabelled().save(path)) QMessageBox::warning(this, "Save", "Could not write " + path);
        else status("Saved " + QFileInfo(path).fileName());
    });
    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_status->setStyleSheet(Theme::css("color:#8a98ad; font-size:8.5pt;"));
    cl->addWidget(m_status);

    auto* scroll = new QScrollArea;
    scroll->setWidget(ctrl);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumWidth(540);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* split = new QSplitter(Qt::Horizontal);
    split->addWidget(m_view);
    split->addWidget(scroll);
    split->setStretchFactor(0, 1);
    split->setSizes({1000, 560});
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->addWidget(split);
}

QWidget* SaedTab::buildCalibration() {
    auto* g = group("Calibration && centre");
    auto* v = new QVBoxLayout(g);
    m_calLabel = new QLabel;
    m_calLabel->setWordWrap(true);
    m_calLabel->setStyleSheet(Theme::css("color:#8a98ad;"));
    v->addWidget(m_calLabel);
    auto* f = new QFormLayout;
    if (m_pxNominal <= 0) {
        m_manualPx = new QDoubleSpinBox;
        m_manualPx->setDecimals(6);
        m_manualPx->setRange(1e-6, 10);
        m_manualPx->setSingleStep(0.0005);
        m_manualPx->setValue(0.01);
        m_manualPx->setSuffix(" nm⁻¹/px");
        m_manualPx->setKeyboardTracking(false);
        m_manualPx->setToolTip("This image has no reciprocal-space calibration: enter nm⁻¹ per pixel");
        f->addRow("Pixel size", m_manualPx);
        connect(m_manualPx, &QDoubleSpinBox::valueChanged, this, [this] { setCalibration(m_cal, "manual"); });
    }
    m_calSpin = new QDoubleSpinBox;
    m_calSpin->setDecimals(4);
    m_calSpin->setRange(0.05, 20);
    m_calSpin->setSingleStep(0.001);
    m_calSpin->setValue(1.0);
    m_calSpin->setPrefix("× ");
    m_calSpin->setKeyboardTracking(false);
    m_calSpin->setToolTip("Correction applied to the nominal (Velox) calibration.\nIndex a known phase, then use \"Apply fitted scale\" to calibrate.");
    f->addRow("Correction", m_calSpin);
    v->addLayout(f);
    connect(m_calSpin, &QDoubleSpinBox::valueChanged, this, [this](double x) { setCalibration(x, "manual"); });
    auto* h = new QHBoxLayout;
    auto* apply = new QPushButton("Apply fitted scale");
    apply->setToolTip("Multiply the correction by the scale found by the selected solution (spots or rings)");
    auto* save = new QPushButton("Remember for this setup");
    save->setToolTip("Store this correction for the same detector, camera length and voltage; it is applied automatically to future patterns");
    h->addWidget(apply);
    h->addWidget(save);
    v->addLayout(h);
    connect(apply, &QPushButton::clicked, this, [this] {
        double s = 0;
        if (m_mode->currentIndex() == 0 && m_selSol >= 0 && m_selSol < int(m_sols.size())) s = m_sols[size_t(m_selSol)].scale;
        if (m_mode->currentIndex() == 1 && m_ringPhase >= 0 && m_ringPhase < int(m_phases.size())) s = m_phases[size_t(m_ringPhase)].rings.scale;
        if (s <= 0) { status("Select an indexing solution first."); return; }
        setCalibration(m_cal * s, QString("fitted (×%1)").arg(s, 0, 'f', 4));
        if (m_mode->currentIndex() == 0) indexSpots(); else indexRings();
    });
    connect(save, &QPushButton::clicked, this, [this] {
        QSettings().setValue("saed/cal/" + setupKey(), m_cal);
        // the elliptical distortion belongs to the same lens setting
        QSettings().setValue("saed/dist/" + setupKey(), m_dist.none() ? QVariant() : QVariant(QPointF(m_dist.s, m_dist.theta)));
        status(QString("Correction ×%1%2 saved for %3.").arg(m_cal, 0, 'f', 4)
                   .arg(m_dist.none() ? QString() : QString(" and ellipse %1 at %2°").arg(m_dist.ratio(), 0, 'f', 3).arg(m_dist.theta * 180 / M_PI, 0, 'f', 1))
                   .arg(setupLabel()));
        setCalibration(m_cal, "saved for this setup");
    });

    auto* ch = new QHBoxLayout;
    m_centreLabel = new QLabel;
    auto* autoC = new QPushButton("Auto");
    autoC->setToolTip("Find the centre from the pattern's inversion (Friedel) symmetry");
    m_pickCentreBtn = new QPushButton("Click to set");
    m_pickCentreBtn->setCheckable(true);
    ch->addWidget(new QLabel("Centre"));
    ch->addWidget(m_centreLabel, 1);
    ch->addWidget(autoC);
    ch->addWidget(m_pickCentreBtn);
    v->addLayout(ch);
    connect(autoC, &QPushButton::clicked, this, &SaedTab::autoCentre);
    auto* crh = new QHBoxLayout;
    auto* cropBtn = new QPushButton("Crop to selection");
    cropBtn->setToolTip("Draw a rectangle on the pattern (R tool), then crop to it — e.g. the useful part of a pattern\n"
                        "taken at a short camera length. Centre, phases and calibration are kept.");
    m_undoCrop = new QPushButton("Undo crop");
    m_undoCrop->setEnabled(false);
    crh->addWidget(cropBtn);
    crh->addWidget(m_undoCrop);
    crh->addStretch();
    v->addLayout(crh);
    connect(cropBtn, &QPushButton::clicked, this, &SaedTab::cropToSelection);
    connect(m_undoCrop, &QPushButton::clicked, this, &SaedTab::undoCrop);
    connect(m_pickCentreBtn, &QPushButton::toggled, this, [this](bool on) { setPick(on ? PickCentre : PickNone); });
    return g;
}

QWidget* SaedTab::buildPhases() {
    auto* g = group("Candidate phases");
    auto* v = new QVBoxLayout(g);
    m_phaseList = new QListWidget;
    m_phaseList->setMaximumHeight(110);
    m_phaseList->setToolTip("Tick the phases to index against");
    v->addWidget(m_phaseList);
    connect(m_phaseList, &QListWidget::itemChanged, this, [this](QListWidgetItem* it) {
        int i = m_phaseList->row(it);
        if (i >= 0 && i < int(m_phases.size())) m_phases[size_t(i)].on = it->checkState() == Qt::Checked;
    });
    auto* h = new QHBoxLayout;
    auto* load = new QPushButton("Load CIF…");
    load->setToolTip("Load CIF files from disk; they are also kept in your local phase library (available offline)");
    auto* libBtn = new QPushButton("Library…");
    libBtn->setToolTip("Your local phase library: every CIF you loaded or downloaded, searchable offline");
    auto* rem = new QPushButton("Remove");
    rem->setToolTip("Remove the selected phase from this analysis (it stays in the library)");
    auto* packBtn = new QPushButton("Packs…");
    packBtn->setToolTip("Phase packs: ready-made sets of phases for a material system (e.g. battery black mass), or your own");
    h->addWidget(load);
    h->addWidget(libBtn);
    h->addWidget(packBtn);
    h->addWidget(rem);
    connect(libBtn, &QPushButton::clicked, this, &SaedTab::openLibrary);
    connect(packBtn, &QPushButton::clicked, this, &SaedTab::openPacks);
    h->addStretch();
    v->addLayout(h);
    connect(load, &QPushButton::clicked, this, [this] {
        QString start = QSettings().value("saed/cifDir", QDir::homePath()).toString();
        const QStringList files = QFileDialog::getOpenFileNames(this, "Load crystal structure", start, "CIF (*.cif *.CIF);;All files (*)");
        for (const QString& f : files) {
            QFile file(f);
            if (!file.open(QIODevice::ReadOnly)) { QMessageBox::warning(this, "CIF", f + ":\n" + file.errorString()); continue; }
            const QByteArray data = file.readAll();
            QString err;
            auto c = Cryst::parseCif(QString::fromUtf8(data), &err);
            if (!c) { QMessageBox::warning(this, "CIF", QFileInfo(f).fileName() + ":\n" + err); continue; }
            c->source = QFileInfo(f).fileName();
            const QString key = CifLibrary::instance().store(data, *c, QFileInfo(f).fileName(), QFileInfo(f).absoluteFilePath());
            addPhase(*c, key);
            QSettings().setValue("saed/cifDir", QFileInfo(f).absolutePath());
        }
    });
    connect(rem, &QPushButton::clicked, this, [this] {
        int i = m_phaseList->currentRow();
        if (i < 0 || i >= int(m_phases.size())) return;
        m_phases.erase(m_phases.begin() + i);
        m_sols.clear();
        m_spotTried = m_ringTried = false;
        m_multiActive = false;
        m_grains.clear();
        m_selSol = -1;
        m_ringPhase = -1;
        refreshPhaseList();
        refreshSolutionTable();
        refreshRingTables();
        updateOverlay();
    });

    // --- Crystallography Open Database
    auto* sh = new QHBoxLayout;
    m_codQuery = new QLineEdit;
    m_codQuery->setPlaceholderText("Search library + COD: Al, TiB2, Fe2O3, \"Ti B\", corundum, 9008460");
    m_codQuery->setToolTip("Formula (TiB2), element list (Ti B — all structures with exactly these elements),\n"
                           "a name (corundum, hematite, titanium diboride) or a COD ID.\n"
                           "Your local library is searched instantly (works offline); then the Crystallography Open Database\n"
                           "(crystallography.net) is searched — that needs internet and can take up to a minute.");
    auto* go = m_codGo = new QPushButton("Search");
    m_codTick = new QTimer(this);
    m_codTick->setInterval(1000);
    sh->addWidget(m_codQuery, 1);
    sh->addWidget(go);
    v->addLayout(sh);
    m_codTable = table({"Source", "Formula", "Name", "Space group", "a (Å)", "b (Å)", "c (Å)", "Year"});
    m_codTable->setMinimumHeight(130);
    m_codTable->hide();
    v->addWidget(m_codTable);
    auto* ih = new QHBoxLayout;
    m_codStatus = new QLabel;
    m_codStatus->setStyleSheet(Theme::css("color:#8a98ad; font-size:8.5pt;"));
    m_codStatus->setWordWrap(true);
    m_codImport = new QPushButton("Import selected");
    m_codImport->hide();
    ih->addWidget(m_codStatus, 1);
    ih->addWidget(m_codImport);
    v->addLayout(ih);
    connect(go, &QPushButton::clicked, this, [this] {
        if (m_codReply && m_codReply->isRunning()) {  // acts as Cancel while a request runs
            m_codReply->abort();
            return;
        }
        codSearch();
    });
    connect(m_codQuery, &QLineEdit::returnPressed, this, &SaedTab::codSearch);
    auto importSel = [this] {
        int r = m_codTable->currentRow();
        if (r < 0) return;
        const QString ref = m_codTable->item(r, 0)->data(Qt::UserRole).toString();
        if (ref.startsWith("lib:")) addFromLibrary(ref.mid(4));
        else if (ref.startsWith("cod:")) codImport(ref.mid(4));
    };
    connect(m_codImport, &QPushButton::clicked, this, importSel);
    connect(m_codTable, &QTableWidget::cellDoubleClicked, this, importSel);
    return g;
}

QWidget* SaedTab::buildSpots() {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(4, 6, 4, 4);
    auto* h = new QHBoxLayout;
    auto* autoBtn = new QPushButton("Auto-index");
    autoBtn->setStyleSheet(Theme::css("font-weight:600;"));
    autoBtn->setToolTip("Detect spots and index them in one go (uses the tolerance settings below)");
    connect(autoBtn, &QPushButton::clicked, this, [this] { autoIndex(m_unknownCal->isChecked()); });
    h->addWidget(autoBtn);
    auto* det = new QPushButton("Detect spots");
    det->setToolTip("Find diffraction spots automatically (beam stop masked) and refine the centre from Friedel pairs");
    m_pickSpotBtn = new QPushButton("Click to add/remove");
    m_pickSpotBtn->setCheckable(true);
    m_pickSpotBtn->setToolTip("Click a spot to add it (snaps to the spot centre); click an existing spot to remove it");
    auto* clr = new QPushButton("Clear");
    h->addWidget(det);
    h->addWidget(m_pickSpotBtn);
    h->addWidget(clr);
    v->addLayout(h);
    connect(det, &QPushButton::clicked, this, &SaedTab::detectSpots);
    connect(m_pickSpotBtn, &QPushButton::toggled, this, [this](bool on) { setPick(on ? PickSpot : PickNone); });
    connect(clr, &QPushButton::clicked, this, [this] {
        m_spots.clear();
        m_sols.clear();
        m_spotTried = false;
        m_grains.clear();
        m_selSol = -1;
        refreshSpotTable();
        refreshSolutionTable();
        updateOverlay();
    });
    m_spotTable = table({"#", "|g| (nm⁻¹)", "d (Å)", "Angle (°)", "hkl"});
    m_spotTable->setMinimumHeight(120);
    v->addWidget(m_spotTable, 1);

    auto* f = new QFormLayout;
    auto spin = [](double val, double lo, double hi, const QString& suf, int dec = 1) {
        auto* s = new QDoubleSpinBox;
        s->setRange(lo, hi);
        s->setDecimals(dec);
        s->setValue(val);
        s->setSuffix(suf);
        return s;
    };
    m_lenTol = spin(2.5, 0.2, 15, " %");
    m_angTol = spin(2.0, 0.2, 10, " °");
    m_calTol = spin(5.0, 0, 50, " %");
    m_lenTol->setToolTip("How far a measured |g| may deviate from the calculated one");
    m_angTol->setToolTip("Allowed angle mismatch between the two reference spots");
    m_calTol->setToolTip("Allowed error of the calibration (camera length)");
    auto* tol = new QHBoxLayout;
    tol->addWidget(new QLabel("|g|"));
    tol->addWidget(m_lenTol);
    tol->addSpacing(8);
    tol->addWidget(new QLabel("Angle"));
    tol->addWidget(m_angTol);
    tol->addSpacing(8);
    tol->addWidget(new QLabel("Calibration"));
    tol->addWidget(m_calTol);
    tol->addStretch();
    f->addRow("Tolerances", tol);
    v->addLayout(f);
    m_unknownCal = new QCheckBox("Calibration unknown — search the scale (ratios + angles)");
    v->addWidget(m_unknownCal);
    m_multiGrain = new QCheckBox("Several grains / phases: index the remaining spots again");
    m_multiGrain->setToolTip("After the best zone axis, the spots it does not explain are indexed again (up to 4 grains),\n"
                             "e.g. two crystals or two phases in the selected area.");
    v->addWidget(m_multiGrain);
    auto* idx = new QPushButton("Index spots");
    idx->setStyleSheet(Theme::css("font-weight:600;"));
    v->addWidget(idx);
    connect(idx, &QPushButton::clicked, this, &SaedTab::indexSpots);

    m_solTable = table({"Phase", "Zone axis", "Matched", "rms (%)", "Scale"});
    m_solTable->horizontalHeaderItem(3)->setToolTip(rmsGuide(false));
    m_solTable->horizontalHeaderItem(2)->setToolTip("Spots explained by this zone axis / spots measured. Aim for ≥ 75 % and ≥ 4–5 spots.");
    m_solTable->horizontalHeaderItem(4)->setToolTip("Measured / calculated |g|. ≈ 1.00 ± 0.02 once calibrated; far off = calibration error or coincidence.");
    m_solTable->setMinimumHeight(120);
    m_solTable->setToolTip("Solutions ranked by matched spots, then rms error. Select one to overlay it.");
    v->addWidget(m_solTable, 1);
    connect(m_solTable, &QTableWidget::currentCellChanged, this, [this](int r) {
        m_selSol = r;
        refreshSpotTable();
        updateOverlay();
    });
    auto* oh = new QHBoxLayout;
    m_showSim = new QCheckBox("Simulated pattern");
    m_showSim->setChecked(true);
    oh->addWidget(m_showSim);
    oh->addStretch();
    v->addLayout(oh);
    // reflection labels drawn on the pattern (also used for ring labels)
    connect(m_showSim, &QCheckBox::toggled, this, &SaedTab::updateOverlay);
    return w;
}

QWidget* SaedTab::buildRings() {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(4, 6, 4, 4);
    auto* h = new QHBoxLayout;
    auto* det = new QPushButton("Detect rings");
    det->setToolTip("Rotational average around the centre; peaks become rings (the centre is refined for sharp rings first)");
    m_pickRingBtn = new QPushButton("Click to add ring");
    m_pickRingBtn->setCheckable(true);
    m_pickRingBtn->setToolTip("Click on a ring to add its radius; click near an existing ring to remove it");
    auto* clr = new QPushButton("Clear");
    h->addWidget(det);
    h->addWidget(m_pickRingBtn);
    h->addWidget(clr);
    v->addLayout(h);
    connect(det, &QPushButton::clicked, this, &SaedTab::detectRings);
    connect(m_pickRingBtn, &QPushButton::toggled, this, [this](bool on) { setPick(on ? PickRing : PickNone); });
    connect(clr, &QPushButton::clicked, this, [this] {
        m_ringsPx.clear();
        m_ringTried = false;
        m_multiActive = false;
        for (auto& p : m_phases) p.rings = {};
        refreshRingTables();
        updateProfilePlot();
        updateOverlay();
    });
    // detection controls
    auto* dh = new QHBoxLayout;
    m_ringSigma = new QDoubleSpinBox;
    m_ringSigma->setRange(2, 30);
    m_ringSigma->setSingleStep(0.5);
    m_ringSigma->setDecimals(1);
    m_ringSigma->setValue(QSettings().value("saed/ringSigma", 6.0).toDouble());
    m_ringSigma->setSuffix(" σ");
    m_ringSigma->setToolTip("Detection threshold: how far a ring must rise above its surroundings (in noise units).\n"
                            "Lower = also the weaker rings (and some noise); higher = only clear rings.");
    m_maxRings = new QSpinBox;
    m_maxRings->setRange(3, 80);
    m_maxRings->setValue(QSettings().value("saed/maxRings", 40).toInt());
    m_maxRings->setToolTip("Keep at most this many rings (the clearest ones)");
    dh->addWidget(new QLabel("Threshold"));
    dh->addWidget(m_ringSigma);
    dh->addSpacing(8);
    dh->addWidget(new QLabel("Max rings"));
    dh->addWidget(m_maxRings);
    dh->addStretch();
    v->addLayout(dh);
    connect(m_ringSigma, &QDoubleSpinBox::valueChanged, this, [this](double x) { QSettings().setValue("saed/ringSigma", x); });
    connect(m_maxRings, &QSpinBox::valueChanged, this, [this](int x) { QSettings().setValue("saed/maxRings", x); });
    auto* eh = new QHBoxLayout;
    m_ellipseOn = new QCheckBox("Correct elliptical distortion");
    m_ellipseOn->setToolTip("Fit the ellipticity of the rings (projector-lens distortion) together with the centre and average\n"
                            "along ellipses. Use it when the fitted rings (dashed) clearly follow the pattern better;\n"
                            "\"Remember for this setup\" stores it with the calibration. Also corrects spot positions.");
    m_ellipseLabel = new QLabel;
    m_ellipseLabel->setStyleSheet(Theme::css("color:#8a98ad;"));
    eh->addWidget(m_ellipseOn);
    eh->addWidget(m_ellipseLabel, 1);
    v->addLayout(eh);
    connect(m_ellipseOn, &QCheckBox::toggled, this, [this](bool on) {
        if (!on) {
            m_dist = Saed::Distortion{};
            m_ellipseLabel->clear();
        }
        if (!m_ringsPx.empty() || !on) detectRings();
    });
    m_profPlot = new XYPlot;
    m_profPlot->setFilled(false);
    m_profPlot->setLogY(true);
    m_profPlot->setLabels("g (nm⁻¹)", "Mean intensity");
    m_profPlot->setToolTip("Click a peak to add a ring there (click a ring marker to remove it). Drag to pan, wheel to zoom.");
    connect(m_profPlot, &XYPlot::clicked, this, [this](double gNm) {
        if (m_profile.empty()) return;
        const double rPx = gNm / (pxInvA() * 10);
        const double tol = std::max(3.0, 0.006 * rPx);
        for (size_t i = 0; i < m_ringsPx.size(); ++i)
            if (std::fabs(m_ringsPx[i] - rPx) < tol) {  // remove
                m_ringsPx.erase(m_ringsPx.begin() + long(i));
                m_ringTried = false;
                m_multiActive = false;
                refreshRingTables();
                updateProfilePlot();
                updateOverlay();
                return;
            }
        // snap to the local maximum of the (background-subtracted) profile within ±1 %
        double best = rPx, bv = -1e300;
        for (size_t i = 0; i < m_profile.size(); ++i) {
            const double r = m_profile[i].first;
            if (std::fabs(r - rPx) > 0.01 * rPx + 2) continue;
            const double v = i < m_resid.size() ? m_resid[i] : m_profile[i].second;
            if (v > bv) { bv = v; best = r; }
        }
        m_ringsPx.push_back(best);
        std::sort(m_ringsPx.begin(), m_ringsPx.end());
        m_ringTried = false;
        m_multiActive = false;
        refreshRingTables();
        updateProfilePlot();
        updateOverlay();
    });
    m_profResidual = new QCheckBox("Background-subtracted profile (weak rings stand out)");
    m_profResidual->setChecked(true);
    connect(m_profResidual, &QCheckBox::toggled, this, &SaedTab::updateProfilePlot);
    m_profPlot->setMinimumHeight(150);
    m_profPlot->enableDataExport("radial_profile", [this] {
        return QStringList{"Source: " + m_img->title + "  (" + m_img->source + ")",
                           QString("Centre (px): %1, %2").arg(m_centre.x(), 0, 'f', 2).arg(m_centre.y(), 0, 'f', 2),
                           QString("Calibration: %1 nm⁻¹/px (correction ×%2)").arg(pxInvA() * 10, 0, 'g', 6).arg(m_cal, 0, 'f', 4)};
    });
    v->addWidget(m_profPlot, 1);
    v->addWidget(m_profResidual);
    m_ringTable = table({"#", "g (nm⁻¹)", "d (Å)", "hkl", "d calc (Å)", "Δ (%)"});
    m_ringTable->setMinimumHeight(110);
    v->addWidget(m_ringTable, 1);
    auto* tol = new QHBoxLayout;
    m_ringTol = new QDoubleSpinBox;
    m_ringTol->setRange(0.2, 10);
    m_ringTol->setValue(2.0);
    m_ringTol->setSuffix(" %");
    m_ringCalTol = new QDoubleSpinBox;
    m_ringCalTol->setRange(0, 50);
    m_ringCalTol->setValue(5.0);
    m_ringCalTol->setSuffix(" %");
    tol->addWidget(new QLabel("Match d within"));
    tol->addWidget(m_ringTol);
    tol->addWidget(new QLabel("Calibration"));
    tol->addWidget(m_ringCalTol);
    tol->addStretch();
    v->addLayout(tol);
    m_ringUnknownCal = new QCheckBox("Calibration unknown — search the scale (ring ratios)");
    v->addWidget(m_ringUnknownCal);
    m_multiPhase = new QCheckBox("Multi-phase: explain the rings with several of the ticked phases");
    m_multiPhase->setChecked(true);
    m_multiPhase->setToolTip("Adds phases while they explain more rings and show their strong rings; one common calibration.\n"
                             "Phases that explain the same rings equally well (e.g. isostructural) are listed as alternatives (≈).");
    v->addWidget(m_multiPhase);
    auto* idx = new QPushButton("Index rings");
    idx->setStyleSheet(Theme::css("font-weight:600;"));
    v->addWidget(idx);
    connect(idx, &QPushButton::clicked, this, &SaedTab::indexRings);
    m_ringSolTable = table({"Phase", "Rings matched", "rms (%)", "Scale"});
    m_ringSolTable->horizontalHeaderItem(2)->setToolTip(rmsGuide(true));
    m_ringSolTable->horizontalHeaderItem(1)->setToolTip("Rings explained by this phase. Aim for ≥ 80 % of the rings and ≥ 4–5 matches.");
    m_ringSolTable->horizontalHeaderItem(3)->setToolTip("Measured / calculated |g|. ≈ 1.00 ± 0.02 once calibrated; far off = calibration error or coincidence.");
    m_ringSolTable->setMinimumHeight(90);
    m_ringSolTable->setToolTip("Select a phase to show its calculated rings and assignments");
    v->addWidget(m_ringSolTable);
    connect(m_ringSolTable, &QTableWidget::currentCellChanged, this, [this](int r) {
        if (r < 0) return;
        const int ph = m_ringSolTable->item(r, 0)->data(Qt::UserRole).toInt();
        if (ph < 0) return;
        m_ringPhase = ph;
        refreshRingTables();
        updateProfilePlot();
        updateOverlay();
    });
    auto* sh2 = new QHBoxLayout;
    m_showCalcRings = new QCheckBox("Indexed rings");
    m_showCalcRings->setToolTip("Calculated rings of the indexed phase(s), in the phase colours, with hkl labels");
    m_showDetRings = new QCheckBox("Detected rings");
    m_showDetRings->setToolTip("The measured rings (white, dashed)");
    QSettings st;
    m_showCalcRings->setChecked(st.value("saed/showIndexedRings", true).toBool());
    m_showDetRings->setChecked(st.value("saed/showDetectedRings", true).toBool());
    sh2->addWidget(new QLabel("Show:"));
    sh2->addWidget(m_showCalcRings);
    sh2->addWidget(m_showDetRings);
    sh2->addStretch();
    v->addLayout(sh2);
    connect(m_showCalcRings, &QCheckBox::toggled, this, [this](bool on) { QSettings().setValue("saed/showIndexedRings", on); updateOverlay(); });
    connect(m_showDetRings, &QCheckBox::toggled, this, [this](bool on) { QSettings().setValue("saed/showDetectedRings", on); updateOverlay(); });
    return w;
}

// ================================================================ calibration & centre
double SaedTab::pxInvA() const {
    double base = m_pxNominal > 0 ? m_pxNominal : (m_manualPx ? m_manualPx->value() / 10.0 : 0.001);  // nm⁻¹ → Å⁻¹
    return base * m_cal;
}

Cryst::V2 SaedTab::gOf(const QPointF& p) const {
    const QPointF q = m_dist.toCircle(p.x() - m_centre.x(), p.y() - m_centre.y());
    const double k = pxInvA();
    return {q.x() * k, -q.y() * k};
}

QPointF SaedTab::imgOf(double gx, double gy) const {
    const double k = pxInvA();
    const QPointF d = m_dist.toImage(gx / k, -gy / k);
    return {m_centre.x() + d.x(), m_centre.y() + d.y()};
}

QString SaedTab::setupKey() const {
    QString det = m_img->title.section(' ', 0, 0), cl, ht;
    for (auto& p : m_img->properties) {
        if (p.first == "Camera length") cl = p.second;
        if (p.first == "High tension") ht = p.second;
    }
    QString k = det + "|" + cl + "|" + ht;
    return k.replace('/', '_').replace(' ', "");
}

QString SaedTab::setupLabel() const {
    QString cl, ht;
    for (auto& p : m_img->properties) {
        if (p.first == "Camera length") cl = p.second;
        if (p.first == "High tension") ht = p.second;
    }
    QStringList parts{m_img->title.section(' ', 0, 0)};
    if (!cl.isEmpty()) parts << cl;
    if (!ht.isEmpty()) parts << ht;
    return parts.join(" · ");
}

void SaedTab::loadSavedCalibration() {
    const QVariant dv = QSettings().value("saed/dist/" + setupKey());
    if (dv.isValid() && dv.toPointF().x() > 1) {
        m_dist = Saed::Distortion{dv.toPointF().x(), dv.toPointF().y()};
        if (m_ellipseLabel)
            m_ellipseLabel->setText(QString("saved: axis ratio %1 at %2°").arg(m_dist.ratio(), 0, 'f', 3).arg(m_dist.theta * 180 / M_PI, 0, 'f', 1));
        if (m_ellipseOn) { QSignalBlocker b(m_ellipseOn); m_ellipseOn->setChecked(true); }
    }
    QVariant v = QSettings().value("saed/cal/" + setupKey());
    if (v.isValid() && v.toDouble() > 0) setCalibration(v.toDouble(), "saved for this setup");
    else setCalibration(1.0, m_pxNominal > 0 ? "nominal" : "manual");
}

void SaedTab::setCalibration(double factor, const QString& note) {
    m_cal = factor;
    {
        QSignalBlocker b(m_calSpin);
        m_calSpin->setValue(factor);
    }
    const QString px = QString::number(pxInvA() * 10, 'g', 5) + " nm⁻¹/px";
    if (m_pxNominal > 0)
        m_calLabel->setText(QString("%1 — Velox %2 nm⁻¹/px × %3 (%4).").arg(setupLabel(), QString::number(m_pxNominal * 10, 'g', 5))
                                .arg(m_cal, 0, 'f', 4).arg(note) + "<br><b>" + px + "</b>");
    else
        m_calLabel->setText("<span style='color:#ffb84d'>No reciprocal calibration in this image — enter the pixel size.</span><br><b>" + px + "</b>");
    for (auto& p : m_phases) p.gmax = 0;  // the visible g range changed
    if (!m_ringsPx.empty()) {
        refreshRingTables();
        updateProfilePlot();
    }
    refreshSpotTable();
    updateOverlay();
}

void SaedTab::setCentre(QPointF c, const QString& how) {
    m_centre = c;
    m_centreHow = how;
    m_centreLabel->setText(QString("(%1, %2) px — %3").arg(c.x(), 0, 'f', 1).arg(c.y(), 0, 'f', 1).arg(how));
    refreshSpotTable();
    updateOverlay();
}

void SaedTab::autoCentre() {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QPointF c = Saed::findCentre(*m_img);
    QApplication::restoreOverrideCursor();
    setCentre(c, "auto (symmetry)");
}

void SaedTab::setPick(Pick p) {
    m_pick = p;
    for (auto [btn, which] : {std::pair{m_pickCentreBtn, PickCentre}, std::pair{m_pickSpotBtn, PickSpot}, std::pair{m_pickRingBtn, PickRing}}) {
        QSignalBlocker b(btn);
        btn->setChecked(p == which);
    }
    m_view->setPickMode(p != PickNone);
}

void SaedTab::onClicked(const QPointF& pos0, Qt::KeyboardModifiers) {
    const QPointF pos(pos0.x() - 0.5, pos0.y() - 0.5);  // pixel-centre coordinates
    const double hit = 10.0 / std::max(1e-6, m_view->screenScale());  // 10 screen px in image px
    if (m_pick == PickCentre) {
        setCentre(Saed::refineSpot(*m_img, pos, int(std::max(6.0, hit))), "clicked");
        setPick(PickNone);
    } else if (m_pick == PickSpot) {
        for (size_t i = 0; i < m_spots.size(); ++i)
            if (std::hypot(m_spots[i].x() - pos.x(), m_spots[i].y() - pos.y()) < hit) {
                m_spots.erase(m_spots.begin() + long(i));
                m_sols.clear();
                m_spotTried = false;
        m_grains.clear();
                m_selSol = -1;
                refreshSpotTable();
                refreshSolutionTable();
                updateOverlay();
                return;
            }
        m_spots.push_back(Saed::refineSpot(*m_img, pos, int(std::max(8.0, hit * 1.5))));
        m_sols.clear();
        m_spotTried = false;
        m_grains.clear();
        m_selSol = -1;
        refreshSpotTable();
        refreshSolutionTable();
        updateOverlay();
    } else if (m_pick == PickRing) {
        const double r = m_dist.radius(pos.x() - m_centre.x(), pos.y() - m_centre.y());
        for (size_t i = 0; i < m_ringsPx.size(); ++i)
            if (std::fabs(m_ringsPx[i] - r) < hit) {
                m_ringsPx.erase(m_ringsPx.begin() + long(i));
                refreshRingTables();
                updateProfilePlot();
                updateOverlay();
                return;
            }
        // snap to the nearest profile maximum within ±hit
        double best = r, bestV = -1e300;
        for (auto& [rr, val] : m_profile)
            if (std::fabs(rr - r) <= hit && val > bestV) { bestV = val; best = rr; }
        m_ringsPx.push_back(best);
        std::sort(m_ringsPx.begin(), m_ringsPx.end());
        refreshRingTables();
        updateProfilePlot();
        updateOverlay();
    }
}

// ================================================================ phases
double SaedTab::patternGmax() const {
    const double c[4][2] = {{0, 0}, {double(m_img->width), 0}, {0, double(m_img->height)}, {double(m_img->width), double(m_img->height)}};
    double r = 0;
    for (auto& k : c) r = std::max(r, std::hypot(k[0] - m_centre.x(), k[1] - m_centre.y()));
    return r * pxInvA() * 1.05;
}

void SaedTab::ensureReflections(Phase& p) {
    double want = patternGmax();
    // cap the work for big cells (≈ number of reciprocal lattice points inside the sphere)
    // number of reciprocal lattice points inside |g| < G is ≈ (4/3)π G³ V
    const double cap = std::cbrt(80000.0 * 3 / (4 * M_PI * std::max(1.0, p.c.volume)));
    want = std::min({want, 4.0, cap});
    if (p.gmax >= want * 0.999 && !p.refl.empty()) return;
    p.refl = Cryst::reflections(p.c, want);
    p.fam = Cryst::families(p.refl);
    p.gmax = want;
}

void SaedTab::addPhase(Cryst::Crystal c, const QString& libKey) {
    if (!libKey.isEmpty()) CifLibrary::instance().touch(libKey);
    Phase p;
    p.c = std::move(c);
    p.color = kPhaseColors[m_phases.size() % 6];
    QApplication::setOverrideCursor(Qt::WaitCursor);
    ensureReflections(p);
    QApplication::restoreOverrideCursor();
    QString w = p.c.warnings.isEmpty() ? QString() : "  ⚠ " + p.c.warnings.join("; ");
    status(QString("Loaded %1 — %2 atoms in the cell, %3 reflections, %4 rings up to %5 nm⁻¹.%6")
               .arg(p.c.summary()).arg(p.c.cell.size()).arg(p.refl.size()).arg(p.fam.size()).arg(p.gmax * 10, 0, 'f', 1).arg(w));
    m_phases.push_back(std::move(p));
    refreshPhaseList();
}

void SaedTab::refreshPhaseList() {
    QSignalBlocker b(m_phaseList);
    m_phaseList->clear();
    for (const Phase& p : m_phases) {
        auto* it = new QListWidgetItem(p.c.summary() + (p.c.source.isEmpty() ? QString() : "   [" + p.c.source + "]"));
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(p.on ? Qt::Checked : Qt::Unchecked);
        it->setForeground(p.color);
        QStringList tip{p.c.summary(), "Formula: " + p.c.formula, QString("%1 atoms in the unit cell, V = %2 Å³").arg(p.c.cell.size()).arg(p.c.volume, 0, 'f', 2)};
        tip += p.c.warnings;
        it->setToolTip(tip.join('\n'));
        m_phaseList->addItem(it);
    }
}

// ================================================================ spots
void SaedTab::detectSpots() {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const double rMin = 0.03 * std::max(m_img->width, m_img->height);
    m_spots = Saed::findSpots(*m_img, m_centre, rMin, 40);
    int pairs = 0;
    QPointF c = Saed::refineCentreFriedel(m_spots, m_centre, &pairs);
    QApplication::restoreOverrideCursor();
    if (pairs >= 2) setCentre(c, QString("refined from %1 Friedel pairs").arg(pairs));
    m_sols.clear();
    m_spotTried = false;
        m_grains.clear();
    m_selSol = -1;
    refreshSpotTable();
    refreshSolutionTable();
    updateOverlay();
    status(QString("%1 spots found. Remove spurious ones (Click to add / remove) or add missing ones, then Index.").arg(m_spots.size()));
}

void SaedTab::indexSpots() {
    if (m_spots.size() < 2) { status("Need at least two spots (three or more make the solution unambiguous)."); return; }
    std::vector<int> active;
    for (int i = 0; i < int(m_phases.size()); ++i) if (m_phases[size_t(i)].on) active.push_back(i);
    if (active.empty()) { status("Load or tick at least one candidate phase (CIF or COD search)."); return; }
    m_spotTried = true;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const double px = pxInvA();
    auto gvecs = [&](double k) {
        std::vector<Cryst::V2> g;
        for (const QPointF& s : m_spots) {
            const auto v = gOf(s);
            g.push_back({v.x * k, v.y * k});
        }
        return g;
    };
    m_sols.clear();
    QString note;
    for (int pi : active) {
        Phase& ph = m_phases[size_t(pi)];
        ensureReflections(ph);
        std::vector<Cryst::SpotSolution> s;
        if (m_unknownCal->isChecked()) {
            // stage 1: scale-free search; stage 2: normal indexing at the scale found
            auto s1 = Cryst::indexSpots(ph.c, ph.refl, gvecs(1.0), m_lenTol->value(), m_angTol->value(), 1000.0, 5);
            if (s1.empty()) continue;
            const double k = 1 / s1[0].scale;
            Phase tmp = ph;
            tmp.refl = Cryst::reflections(ph.c, std::min(4.0, patternGmax() * k));
            s = Cryst::indexSpots(ph.c, tmp.refl, gvecs(k), m_lenTol->value(), m_angTol->value(), m_calTol->value(), 15);
            for (auto& x : s) x.scale /= k;  // report relative to the current calibration
            note = " Calibration was searched: use \"Apply fitted scale\" to adopt it.";
        } else {
            s = Cryst::indexSpots(ph.c, ph.refl, gvecs(1.0), m_lenTol->value(), m_angTol->value(), m_calTol->value(), 15);
        }
        for (auto& x : s) x.phase = pi;
        m_sols.insert(m_sols.end(), s.begin(), s.end());
    }
    std::sort(m_sols.begin(), m_sols.end(), [](const Cryst::SpotSolution& a, const Cryst::SpotSolution& b) {
        if (a.matched != b.matched) return a.matched > b.matched;
        return a.rmsPct < b.rmsPct;
    });
    if (m_sols.size() > 60) m_sols.resize(60);
    // several grains / phases: index the spots the best solution leaves unexplained, repeatedly
    m_grains.clear();
    if (m_multiGrain->isChecked() && !m_sols.empty()) {
        m_grains.push_back(m_sols[0]);
        const double k = m_unknownCal->isChecked() ? 1 / m_sols[0].scale : 1.0;  // adopt the scale of grain 1
        for (int grain = 1; grain < 4; ++grain) {
            std::vector<int> left;
            for (int i = 0; i < int(m_spots.size()); ++i) {
                bool taken = false;
                for (const auto& gr : m_grains) {
                    const auto& h = gr.spotHkl[size_t(i)];
                    taken |= h[0] || h[1] || h[2];
                }
                if (!taken) left.push_back(i);
            }
            if (left.size() < 3) break;
            std::vector<Cryst::V2> sub;
            for (int i : left) {
                const auto v = gOf(m_spots[size_t(i)]);
                sub.push_back({v.x * k, v.y * k});
            }
            Cryst::SpotSolution best;
            best.matched = 0;
            for (int pi : active) {
                Phase& ph = m_phases[size_t(pi)];
                auto r = Cryst::indexSpots(ph.c, ph.refl, sub, m_lenTol->value(), m_angTol->value(), m_calTol->value(), 3);
                if (!r.empty() && (r[0].matched > best.matched || (r[0].matched == best.matched && r[0].rmsPct < best.rmsPct))) {
                    best = r[0];
                    best.phase = pi;
                }
            }
            if (best.matched < 3 || best.matched < 0.5 * left.size()) break;
            // spot indices of the subset → all spots
            std::vector<std::array<int, 3>> full(m_spots.size(), {0, 0, 0});
            for (size_t j = 0; j < left.size(); ++j) full[size_t(left[j])] = best.spotHkl[j];
            best.spotHkl = full;
            best.total = int(m_spots.size());
            best.scale /= k;
            m_grains.push_back(best);
        }
        if (m_grains.size() < 2) m_grains.clear();  // a single grain is just the normal solution
    }
    QApplication::restoreOverrideCursor();
    m_selSol = m_sols.empty() ? -1 : 0;
    refreshSolutionTable();
    refreshSpotTable();
    updateOverlay();
    if (m_sols.empty())
        status("No solution. Check the centre, remove spurious spots, widen the tolerances or tick \"Calibration unknown\".");
    else
        status(QString("%1 solutions. Best: %2 %3, %4/%5 spots, rms %6 %, scale %7.%8")
                   .arg(m_sols.size()).arg(m_phases[size_t(m_sols[0].phase)].c.name)
                   .arg(Cryst::uvwString(m_sols[0].uvw[0], m_sols[0].uvw[1], m_sols[0].uvw[2]))
                   .arg(m_sols[0].matched).arg(m_sols[0].total).arg(m_sols[0].rmsPct, 0, 'f', 2).arg(m_sols[0].scale, 0, 'f', 4).arg(note));
}

void SaedTab::refreshSpotTable() {
    if (!m_spotTable) return;
    const double px = pxInvA();
    const Cryst::SpotSolution* s = (m_selSol >= 0 && m_selSol < int(m_sols.size())) ? &m_sols[size_t(m_selSol)] : nullptr;
    m_spotTable->setRowCount(int(m_spots.size()));
    for (int i = 0; i < int(m_spots.size()); ++i) {
        const auto gv = gOf(m_spots[size_t(i)]);
        const double dx = gv.x, dy = gv.y, g = std::hypot(dx, dy);
        QString hkl = "—";
        if (s && i < int(s->spotHkl.size())) {
            auto& h = s->spotHkl[size_t(i)];
            if (h[0] || h[1] || h[2]) hkl = Cryst::hklString(h[0], h[1], h[2]);
        }
        setRow(m_spotTable, i, {QString::number(i + 1), QString::number(g * 10, 'f', 3), g > 0 ? QString::number(1 / g, 'f', 4) : "—",
                                QString::number(std::atan2(dy, dx) * 180 / M_PI, 'f', 1), hkl});
    }
}

void SaedTab::refreshSolutionTable() {
    QSignalBlocker b(m_solTable);
    const QString guide = rmsGuide(false);
    m_solTable->setRowCount(int(m_sols.size()));
    for (int i = 0; i < int(m_sols.size()); ++i) {
        const auto& s = m_sols[size_t(i)];
        const Phase& p = m_phases[size_t(s.phase)];
        setRow(m_solTable, i, {p.c.name, Cryst::uvwString(s.uvw[0], s.uvw[1], s.uvw[2]), QString("%1/%2").arg(s.matched).arg(s.total),
                               QString::number(s.rmsPct, 'f', 2), QString::number(s.scale, 'f', 4)}, p.color);
        m_solTable->item(i, 3)->setToolTip(guide);
    }
    if (m_selSol >= 0 && m_selSol < m_solTable->rowCount()) m_solTable->selectRow(m_selSol);
    if (m_solTable->rowCount() > 0) Theme::autofitColumns(m_solTable);
}

// ================================================================ rings
void SaedTab::detectRings() {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const double rMin = 0.05 * std::max(m_img->width, m_img->height);
    if (m_ellipseOn && m_ellipseOn->isChecked()) {
        QPointF c = m_centre;
        Saed::Distortion d;
        const double gain = Saed::refineEllipse(*m_img, c, d, rMin);
        m_dist = d;
        setCentre(c, "refined with ellipse");
        m_ellipseLabel->setText(d.none() ? QString("no clear distortion (sharpness ×%1)").arg(gain, 0, 'f', 2)
                                         : QString("axis ratio %1 at %2°, rings ×%3 sharper").arg(d.ratio(), 0, 'f', 3).arg(d.theta * 180 / M_PI, 0, 'f', 1).arg(gain, 0, 'f', 2));
    } else {
        QPointF c = Saed::refineCentreRings(*m_img, m_centre, rMin);
        if (std::hypot(c.x() - m_centre.x(), c.y() - m_centre.y()) > 0.1) setCentre(c, "refined (ring sharpness)");
    }
    m_profile = Saed::radialProfile(*m_img, m_centre, 0.5, m_dist);
    std::vector<double> y;
    for (auto& p : m_profile) y.push_back(p.second);
    const double bin = m_profile.size() > 1 ? m_profile[1].first - m_profile[0].first : 0.5;
    const double r0 = m_profile.empty() ? 0 : m_profile[0].first;
    auto pk = Saed::ringPeaks(y, (rMin - r0) / bin, m_maxRings ? m_maxRings->value() : 40, m_ringSigma ? m_ringSigma->value() : 6.0, &m_resid);
    m_ringsPx.clear();
    m_ringTried = false;
    m_multiActive = false;
    for (double i : pk) m_ringsPx.push_back(r0 + i * bin);
    QApplication::restoreOverrideCursor();
    for (auto& p : m_phases) p.rings = {};
    refreshRingTables();
    refreshSpotTable();
    updateProfilePlot();
    updateOverlay();
    status(QString("%1 rings found (threshold %2 σ). Missing weak rings? Lower the threshold, or click the peak in the profile / on the image.")
               .arg(m_ringsPx.size()).arg(m_ringSigma ? m_ringSigma->value() : 6.0, 0, 'f', 1));
}

void SaedTab::indexRings() {
    if (m_ringsPx.empty()) { status("Detect or click some rings first."); return; }
    m_ringTried = true;
    bool any = false;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const double px = pxInvA();
    std::vector<double> g;
    for (double r : m_ringsPx) g.push_back(r * px);
    for (Phase& p : m_phases) {
        if (!p.on) { p.rings = {}; continue; }
        any = true;
        ensureReflections(p);
        if (m_ringUnknownCal->isChecked()) {
            // scale-free: try every (ring, family) pairing as the calibration, keep the best
            p.rings = Cryst::indexRings(p.fam, g, m_ringTol->value(), 1000.0);
        } else {
            p.rings = Cryst::indexRings(p.fam, g, m_ringTol->value(), m_ringCalTol->value());
        }
        p.rings.phase = int(&p - m_phases.data());
    }
    QApplication::restoreOverrideCursor();
    if (!any) { status("Load or tick at least one candidate phase."); return; }
    m_multiActive = false;
    int nOn = 0;
    for (const Phase& p : m_phases) nOn += p.on;
    if (m_multiPhase->isChecked() && nOn >= 2) {
        std::vector<const std::vector<Cryst::Family>*> fams;
        std::vector<int> idx;
        for (int i = 0; i < int(m_phases.size()); ++i)
            if (m_phases[size_t(i)].on) { fams.push_back(&m_phases[size_t(i)].fam); idx.push_back(i); }
        const double calTol = m_ringUnknownCal->isChecked() ? 1000.0 : m_ringCalTol->value();
        QApplication::setOverrideCursor(Qt::WaitCursor);
        m_multi = Cryst::indexRingsMulti(fams, g, m_ringTol->value(), calTol);
        QApplication::restoreOverrideCursor();
        for (auto& a : m_multi.phases) {  // phase indices → m_phases indices
            a.phase = idx[size_t(a.phase)];
            for (int& x : a.alternatives) x = idx[size_t(x)];
            a.sol.phase = a.phase;
        }
        for (Phase& p : m_phases) p.rings = {};
        for (auto& a : m_multi.phases) m_phases[size_t(a.phase)].rings = a.sol;
        m_multiActive = true;
        m_ringPhase = m_multi.phases.empty() ? -1 : m_multi.phases[0].phase;
        refreshRingTables();
        updateProfilePlot();
        updateOverlay();
        QStringList names;
        for (auto& a : m_multi.phases) names << m_phases[size_t(a.phase)].c.name;
        status(m_multi.phases.empty() ? "No combination of the ticked phases explains these rings."
                                      : QString("%1 phase(s): %2 — %3/%4 rings explained, common scale %5.")
                                            .arg(m_multi.phases.size()).arg(names.join(", "))
                                            .arg(int(m_ringsPx.size() - m_multi.unexplained.size())).arg(m_ringsPx.size()).arg(m_multi.scale, 0, 'f', 4));
        return;
    }
    // best phase first
    int best = -1;
    for (int i = 0; i < int(m_phases.size()); ++i) {
        const auto& r = m_phases[size_t(i)].rings;
        if (!m_phases[size_t(i)].on || r.matched < 0) continue;
        if (best < 0 || r.matched > m_phases[size_t(best)].rings.matched ||
            (r.matched == m_phases[size_t(best)].rings.matched && r.rmsPct < m_phases[size_t(best)].rings.rmsPct))
            best = i;
    }
    m_ringPhase = best;
    refreshRingTables();
    updateProfilePlot();
    updateOverlay();
    if (best >= 0)
        status(QString("Best match: %1 — %2/%3 rings, rms %4 %, scale %5.").arg(m_phases[size_t(best)].c.name).arg(m_phases[size_t(best)].rings.matched)
                   .arg(m_ringsPx.size()).arg(m_phases[size_t(best)].rings.rmsPct, 0, 'f', 2).arg(m_phases[size_t(best)].rings.scale, 0, 'f', 4));
}

void SaedTab::refreshRingTables() {
    if (!m_ringTable) return;
    const double px = pxInvA();
    const Phase* ph = (m_ringPhase >= 0 && m_ringPhase < int(m_phases.size())) ? &m_phases[size_t(m_ringPhase)] : nullptr;
    m_ringTable->setRowCount(int(m_ringsPx.size()));
    for (int i = 0; i < int(m_ringsPx.size()); ++i) {
        const double g = m_ringsPx[size_t(i)] * px;
        QString hkl = "—", dc, err;
        if (m_multiActive) {
            // owner phase first, then other phases of the solution that also have a ring here
            QStringList parts, dcs, errs;
            for (int pass = 0; pass < 2; ++pass)
                for (const auto& a : m_multi.phases) {
                    const bool own = std::find(a.newRings.begin(), a.newRings.end(), i) != a.newRings.end();
                    if ((pass == 0) != own || i >= int(a.sol.matches.size())) continue;
                    const auto& m = a.sol.matches[size_t(i)];
                    if (m.family < 0) continue;
                    const Phase& p = m_phases[size_t(a.phase)];
                    parts << p.c.name + " " + p.fam[size_t(m.family)].label;
                    dcs << QString::number(1 / m.gCalc, 'f', 4);
                    errs << QString::number(m.errPct, 'f', 2);
                }
            if (!parts.isEmpty()) { hkl = parts.join("  /  "); dc = dcs.join(" / "); err = errs.join(" / "); }
            else hkl = "unexplained";
            setRow(m_ringTable, i, {QString::number(i + 1), QString::number(g * 10, 'f', 3), QString::number(1 / g, 'f', 4), hkl, dc, err});
            continue;
        }
        if (ph && i < int(ph->rings.matches.size())) {
            const auto& m = ph->rings.matches[size_t(i)];
            if (m.family >= 0) {
                hkl = ph->fam[size_t(m.family)].label;
                dc = QString::number(1 / m.gCalc, 'f', 4);
                err = QString::number(m.errPct, 'f', 2);
            }
        }
        setRow(m_ringTable, i, {QString::number(i + 1), QString::number(g * 10, 'f', 3), QString::number(1 / g, 'f', 4), hkl, dc, err});
    }
    QSignalBlocker b(m_ringSolTable);
    m_ringSolTable->setRowCount(0);
    int row = 0;
    if (m_multiActive) {
        for (const auto& a : m_multi.phases) {
            const Phase& p = m_phases[size_t(a.phase)];
            QStringList alt;
            for (int x : a.alternatives) alt << m_phases[size_t(x)].c.name;
            m_ringSolTable->insertRow(row);
            setRow(m_ringSolTable, row, {p.c.name + (alt.isEmpty() ? QString() : "   ≈ " + alt.join(", ")),
                                         QString("%1 own, %2 fit (%3 % of its strong rings seen)").arg(a.newRings.size()).arg(a.sol.matched).arg(a.coverage * 100, 0, 'f', 0),
                                         QString::number(a.sol.rmsPct, 'f', 2), QString::number(a.sol.scale, 'f', 4)}, p.color);
            m_ringSolTable->item(row, 0)->setData(Qt::UserRole, a.phase);
            m_ringSolTable->item(row, 2)->setToolTip(rmsGuide(true));
            if (!alt.isEmpty()) m_ringSolTable->item(row, 0)->setToolTip("These phases explain the same rings about as well (e.g. same structure type):\n" + alt.join("\n"));
            ++row;
        }
        if (!m_multi.unexplained.empty()) {
            QStringList r;
            for (int x : m_multi.unexplained) r << QString("#%1").arg(x + 1);
            m_ringSolTable->insertRow(row);
            setRow(m_ringSolTable, row, {"Unexplained rings", r.join(" "), "", ""}, QColor(255, 120, 120));
            m_ringSolTable->item(row, 0)->setData(Qt::UserRole, -1);
        }
        return;
    }
    for (int i = 0; i < int(m_phases.size()); ++i) {
        const Phase& p = m_phases[size_t(i)];
        if (!p.on || p.rings.matches.empty()) continue;
        m_ringSolTable->insertRow(row);
        setRow(m_ringSolTable, row, {p.c.name, QString("%1/%2").arg(p.rings.matched).arg(m_ringsPx.size()), QString::number(p.rings.rmsPct, 'f', 2),
                                     QString::number(p.rings.scale, 'f', 4)}, p.color);
        m_ringSolTable->item(row, 0)->setData(Qt::UserRole, i);
        m_ringSolTable->item(row, 2)->setToolTip(rmsGuide(true));
        if (i == m_ringPhase) m_ringSolTable->selectRow(row);
        ++row;
    }
}

void SaedTab::updateProfilePlot() {
    if (m_profile.empty()) { m_profPlot->setSeries({}); return; }
    const double px = pxInvA() * 10;  // nm⁻¹ per px
    XYPlot::Series s;
    s.color = Theme::accent();
    const bool resid = m_profResidual && m_profResidual->isChecked() && m_resid.size() == m_profile.size();
    s.label = resid ? "Background-subtracted (log)" : "Rotational average";
    for (size_t i = 0; i < m_profile.size(); ++i) {
        const double r = m_profile[i].first;
        if (r < 0.04 * std::max(m_img->width, m_img->height)) continue;
        s.x.push_back(r * px);
        s.y.push_back(resid ? m_resid[i] : std::max(m_profile[i].second, 1e-3));
    }
    if (s.x.empty()) { m_profPlot->setSeries({}); return; }
    m_profPlot->setLogY(!resid);
    m_profPlot->setLabels("g (nm⁻¹)", resid ? "Above background (log)" : "Mean intensity");
    std::vector<XYPlot::Marker> mk;
    for (size_t i = 0; i < m_ringsPx.size(); ++i) mk.push_back({m_ringsPx[i] * px, QString("#%1").arg(i + 1), QColor(255, 255, 255), 1.0});
    if (m_ringPhase >= 0 && m_ringPhase < int(m_phases.size())) {
        const Phase& p = m_phases[size_t(m_ringPhase)];
        const double sc = p.rings.scale > 0 ? p.rings.scale : 1;
        for (const auto& f : p.fam) {
            const double x = f.g * sc * 10;
            if (x > s.x.back()) break;
            mk.push_back({x, QString(f.label).remove(QChar(0x0305)), p.color, 0.25 + 0.75 * std::sqrt(f.I)});
        }
    }
    m_profPlot->setSeries({s}, true);
    m_profPlot->setMarkers(mk);
}

// ================================================================ overlay
void SaedTab::updateOverlay() {
    if (!m_view || !m_labelMode || !m_labelSize) return;  // still building the UI
    struct Lbl {
        QPointF p;
        QString t;
        QColor c;
        double r;
        bool measured;
    };
    std::vector<Lbl> marks;
    const double px = pxInvA();
    const QPointF c = m_centre;
    const bool spotsMode = m_mode && m_mode->currentIndex() == 0;
    // measured spots / rings
    std::vector<double> rings;
    struct CalcRing {
        double r;
        QString label;
        QColor color;
        bool faint = false;  // calculated but not observed
    };
    std::vector<CalcRing> calcRings;
    static const QColor kGrain[] = {QColor("#ffcc33"), QColor("#ff5c8a"), QColor("#7ee07e"), QColor("#b388ff")};
    const bool grains = spotsMode && !m_grains.empty();
    if (grains) {
        // several grains: every spot labelled by the grain that explains it, all simulated patterns
        const int mode = m_labelMode->currentIndex();
        for (size_t i = 0; i < m_spots.size(); ++i) {
            QString t;
            QColor col = Theme::accent();
            for (size_t gi = 0; gi < m_grains.size(); ++gi) {
                const auto& h = m_grains[gi].spotHkl[i];
                if (!(h[0] || h[1] || h[2])) continue;
                col = kGrain[gi % 4];
                if (mode == LabelIndexed || mode == LabelIndexedD) t = Cryst::hklString(h[0], h[1], h[2]);
                break;
            }
            if (mode == LabelNumbers) t = QString::number(i + 1);
            marks.push_back({m_spots[i], t, col, 9, true});
        }
        if (m_showSim->isChecked())
            for (size_t gi = 0; gi < m_grains.size(); ++gi) {
                const auto& gr = m_grains[gi];
                for (const auto& z : Cryst::simulateZone(m_phases[size_t(gr.phase)].refl, gr)) {
                    QPointF ip = imgOf(z.p.x, z.p.y);
                    if (ip.x() < -20 || ip.y() < -20 || ip.x() > m_img->width + 20 || ip.y() > m_img->height + 20) continue;
                    marks.push_back({ip, m_labelMode->currentIndex() == LabelAllSim ? Cryst::hklString(z.h, z.k, z.l) : QString(), kGrain[gi % 4],
                                     3 + 7 * std::sqrt(z.I), false});
                }
            }
    } else if (spotsMode) {
        const Cryst::SpotSolution* s = (m_selSol >= 0 && m_selSol < int(m_sols.size())) ? &m_sols[size_t(m_selSol)] : nullptr;
        // without a selected solution the hkl modes fall back to spot numbers
        const int mode = m_labelMode->currentIndex();
        const bool hklMode = s && (mode == LabelIndexed || mode == LabelIndexedD);
        const bool numbers = mode == LabelNumbers || (!s && (mode == LabelIndexed || mode == LabelIndexedD || mode == LabelAllSim));
        for (size_t i = 0; i < m_spots.size(); ++i) {
            QString t;
            if (numbers) t = QString::number(i + 1);
            else if (hklMode && i < s->spotHkl.size()) {
                const auto& h = s->spotHkl[i];
                if (h[0] || h[1] || h[2]) {
                    t = Cryst::hklString(h[0], h[1], h[2]);
                    if (mode == LabelIndexedD) {
                        const double g = gLen(m_spots[i]);
                        if (g > 0) t += QString("  %1 Å").arg(1 / g, 0, 'f', 3);
                    }
                }
            }
            marks.push_back({m_spots[i], t, Theme::accent(), 9, true});
        }
        if (s && m_showSim->isChecked()) {
            const Phase& ph = m_phases[size_t(s->phase)];
            auto sim = Cryst::simulateZone(ph.refl, *s);
            for (const auto& z : sim) {
                QPointF ip = imgOf(z.p.x, z.p.y);
                if (ip.x() < -20 || ip.y() < -20 || ip.x() > m_img->width + 20 || ip.y() > m_img->height + 20) continue;
                const bool lab = m_labelMode->currentIndex() == LabelAllSim;
                marks.push_back({ip, lab ? Cryst::hklString(z.h, z.k, z.l) : QString(), ph.color, 3 + 7 * std::sqrt(z.I), false});
            }
        }
    } else {
        if (!m_showDetRings || m_showDetRings->isChecked()) rings = m_ringsPx;
        // label modes for rings: hkl | hkl + calculated d | all calculated rings (also unmatched) | ring numbers | none
        const int mode = m_labelMode->currentIndex();
        auto ringText = [&](const Cryst::Family& f) {
            if (mode == LabelIndexed || mode == LabelAllSim) return f.label;
            if (mode == LabelIndexedD) return f.label + QString("  %1 Å").arg(1 / f.g, 0, 'f', 3);
            return QString();
        };
        // one phase: its matched rings (solid, labelled); with "all" also the unmatched ones (faint)
        auto addPhase = [&](const Phase& ph, const Cryst::RingSolution& sol) {
            const double sc = sol.scale > 0 ? sol.scale : 1;
            std::vector<char> hit(ph.fam.size(), 0);
            for (const auto& m : sol.matches) if (m.family >= 0) hit[size_t(m.family)] = 1;
            const bool any = std::find(hit.begin(), hit.end(), 1) != hit.end();
            const double gEdge = patternGmax();
            for (size_t k = 0; k < ph.fam.size(); ++k) {
                const auto& f = ph.fam[k];
                if (f.g * sc > gEdge) break;
                const bool matched = hit[k] || !any;  // not indexed yet: show the phase's rings as they are
                if (!matched && mode != LabelAllSim) continue;
                QColor col = ph.color;
                if (!matched) col.setAlpha(110);
                calcRings.push_back({f.g * sc / px, ringText(f), col, !matched});
            }
        };
        if (m_showCalcRings && m_showCalcRings->isChecked()) {
            if (m_multiActive)
                for (const auto& a : m_multi.phases) addPhase(m_phases[size_t(a.phase)], a.sol);
            else if (m_ringPhase >= 0 && m_ringPhase < int(m_phases.size()))
                addPhase(m_phases[size_t(m_ringPhase)], m_phases[size_t(m_ringPhase)].rings);
        }
    }
    // info box: phase, space group, lattice parameters (CIF and from the pattern), zone axis / rings, fit
    QStringList info;
    QColor infoColor = Qt::white;
    QList<QColor> infoColors;  // optional colour per line (multi-phase / grains)
    if (!spotsMode && m_multiActive && !m_multi.phases.empty()) {
        info << QString("%1 phases  (%2/%3 rings explained)").arg(m_multi.phases.size()).arg(int(m_ringsPx.size() - m_multi.unexplained.size())).arg(m_ringsPx.size());
        infoColors << QColor(Qt::white);
        for (const auto& a : m_multi.phases) {
            const Phase& ph = m_phases[size_t(a.phase)];
            QStringList alt;
            for (int x : a.alternatives) alt << m_phases[size_t(x)].c.name;
            info << QString("●  %1   %2   %3   — %4 rings").arg(ph.c.name, QString(ph.c.spaceGroup).remove(' '), latticeText(ph.c)).arg(a.sol.matched) +
                        (alt.isEmpty() ? QString() : "   (≈ " + alt.join(", ") + ")");
            infoColors << ph.color;
        }
        if (std::fabs(m_multi.scale - 1) > 0.05) {
            info << QString("Pattern scale ×%1 vs. calibration — check it").arg(m_multi.scale, 0, 'f', 4);
            infoColors << QColor(255, 184, 77);
        }
    } else if (grains) {
        info << QString("%1 grains").arg(m_grains.size());
        infoColors << QColor(Qt::white);
        for (size_t gi = 0; gi < m_grains.size(); ++gi) {
            const auto& gr = m_grains[gi];
            const Phase& ph = m_phases[size_t(gr.phase)];
            info << QString("●  %1   %2   B = %3   — %4 spots,  rms %5 %").arg(ph.c.name, latticeText(ph.c), Cryst::uvwString(gr.uvw[0], gr.uvw[1], gr.uvw[2]))
                        .arg(gr.matched).arg(gr.rmsPct, 0, 'f', 2);
            infoColors << kGrain[gi % 4];
        }
    } else {
        const Phase* ph = nullptr;
        double scale = 0;
        QString what, fit;
        if (spotsMode && m_selSol >= 0 && m_selSol < int(m_sols.size())) {
            const auto& s = m_sols[size_t(m_selSol)];
            ph = &m_phases[size_t(s.phase)];
            scale = s.scale;
            what = "Zone axis  B = " + Cryst::uvwString(s.uvw[0], s.uvw[1], s.uvw[2]);
            fit = QString("%1/%2 spots indexed,  rms %3 %").arg(s.matched).arg(s.total).arg(s.rmsPct, 0, 'f', 2);
        } else if (!spotsMode && m_ringPhase >= 0 && m_ringPhase < int(m_phases.size()) && !m_phases[size_t(m_ringPhase)].rings.matches.empty()) {
            ph = &m_phases[size_t(m_ringPhase)];
            scale = ph->rings.scale;
            what = QString("%1/%2 rings indexed").arg(ph->rings.matched).arg(m_ringsPx.size());
            fit = QString("rms %1 %").arg(ph->rings.rmsPct, 0, 'f', 2);
        } else if (m_phases.size() == 1) {
            ph = &m_phases[0];
        }
        if (ph) {
            infoColor = ph->color;
            QString sg = ph->c.spaceGroup.isEmpty() ? QString() : "   " + QString(ph->c.spaceGroup).remove(' ');
            info << ph->c.name + sg;
            info << latticeText(ph->c) + (ph->c.source.isEmpty() ? QString() : "   (" + ph->c.source + ")");
            if (!what.isEmpty()) info << what;
            if (!fit.isEmpty()) info << fit;
            if (scale > 0 && std::fabs(1 / scale - 1) > 0.05)
                info << QString("Pattern scale ×%1 vs. calibration — check it (Apply fitted scale)").arg(scale, 0, 'f', 4);
            else if (scale > 0 && std::fabs(scale - 1) > 1e-4)
                info << QString("From pattern: %1  (%2%3 %, if the calibration is right)")
                            .arg(latticeText(ph->c, 1 / scale))
                            .arg(1 / scale >= 1 ? "+" : "")
                            .arg((1 / scale - 1) * 100, 0, 'f', 2);
        }
    }
    if (m_showInfo && !m_showInfo->isChecked()) info.clear();
    while (infoColors.size() < info.size()) infoColors << QColor();
    const int fontPx = m_labelSize ? m_labelSize->value() : 14;
    const Saed::Distortion dist = m_dist;
    const int infoPx = m_infoSize ? m_infoSize->value() : 14;
    const bool ringNumbers = m_labelMode->currentIndex() == LabelNumbers;
    m_overlayFn = [marks, rings, calcRings, c, info, infoColor, infoColors, fontPx, infoPx, ringNumbers, dist](QPainter& p, const QTransform& T, const QRectF& vis) {
        p.setRenderHint(QPainter::Antialiasing);
        auto toS = [&](QPointF ip) { return T.map(QPointF(ip.x() + 0.5, ip.y() + 0.5)); };
        const double z = T.m11();
        QFont f("Roboto Condensed");
        f.setPixelSize(fontPx);
        f.setBold(true);
        const QFontMetricsF fm(f);
        auto text = [&](QPointF at, const QString& s, const QColor& col) {
            QPainterPath path;
            path.addText(at, f, s);
            p.setPen(QPen(QColor(0, 0, 0, 200), std::max(3.0, fontPx / 4.5)));
            p.drawPath(path);
            p.fillPath(path, col);
        };
        const QPointF cs = toS(c);
        // calculated rings (phase colour) and measured rings (white, dashed)
        int ri = 0;
        // a ring of radius r in the corrected frame is an ellipse on the image (r·s along θ, r/s across)
        auto ring = [&](double r) {
            p.save();
            p.translate(cs);
            p.rotate(dist.theta * 180 / M_PI);
            p.drawEllipse(QPointF(0, 0), r * z * dist.s, r * z / dist.s);
            p.restore();
        };
        for (const auto& cr : calcRings) {
            const double rs = cr.r * z;
            p.setPen(QPen(cr.color, cr.faint ? 1.0 : 1.3, cr.faint ? Qt::DotLine : Qt::SolidLine));
            p.setBrush(Qt::NoBrush);
            ring(cr.r);
            // stagger the label angle so labels of neighbouring rings do not collide
            const double ang = (35 + 12 * (ri++ % 4)) * M_PI / 180;
            const QPointF onRing = dist.toImage(rs * std::cos(ang), -rs * std::sin(ang));
            QPointF at = cs + onRing;
            if (!cr.label.isEmpty() && vis.contains(at)) text(at + QPointF(4, -2), cr.label, cr.color);
        }
        for (size_t i = 0; i < rings.size(); ++i) {
            p.setPen(QPen(QColor(255, 255, 255, 220), 1.2, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            ring(rings[i]);
            if (ringNumbers) {  // "#n" on the lower right of each detected ring
                const double ang = (-40.0 - 8 * (i % 3)) * M_PI / 180, rs = rings[i] * z;
                const QPointF at = cs + dist.toImage(rs * std::cos(ang), -rs * std::sin(ang));
                if (vis.contains(at)) text(at + QPointF(4, fontPx), QString("#%1").arg(i + 1), QColor(255, 255, 255));
            }
        }
        // simulated spots first, then measured on top
        for (const auto& m : marks) {
            if (m.measured) continue;
            const QPointF s = toS(m.p);
            if (!vis.adjusted(-30, -30, 30, 30).contains(s)) continue;
            QColor fill = m.c;
            fill.setAlpha(70);
            p.setPen(QPen(m.c, 1.4));
            p.setBrush(fill);
            p.drawEllipse(s, m.r, m.r);
            if (!m.t.isEmpty()) text(s + QPointF(m.r + 2, -m.r - 1), m.t, m.c);  // simulated: upper right
        }
        for (const auto& m : marks) {
            if (!m.measured) continue;
            const QPointF s = toS(m.p);
            p.setPen(QPen(m.c, 1.6));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(s, m.r, m.r);
            // label centred above the spot
            if (!m.t.isEmpty()) text(s + QPointF(-fm.horizontalAdvance(m.t) / 2, -m.r - 4), m.t, QColor(255, 255, 255));
        }
        // centre
        p.setPen(QPen(QColor(255, 210, 60), 1.6));
        p.drawLine(cs + QPointF(-12, 0), cs + QPointF(12, 0));
        p.drawLine(cs + QPointF(0, -12), cs + QPointF(0, 12));
        p.drawEllipse(cs, 4, 4);
        if (!info.isEmpty()) {
            QFont tf = f, bf = f;
            tf.setPixelSize(infoPx + 3);
            bf.setPixelSize(infoPx);
            bf.setBold(false);
            const QFontMetricsF tm(tf), bm(bf);
            const double pad = 8, lh = bm.height() * 1.15;
            double w = tm.horizontalAdvance(info[0]);
            for (int i = 1; i < info.size(); ++i) w = std::max(w, bm.horizontalAdvance(info[i]));
            const QRectF box(vis.left() + 10, vis.top() + 10, w + 2 * pad, tm.height() * 1.2 + lh * (info.size() - 1) + 2 * pad - 4);
            p.setPen(QPen(QColor(255, 255, 255, 60), 1));
            p.setBrush(QColor(10, 14, 20, 190));
            p.drawRoundedRect(box, 6, 6);
            double y = box.top() + pad + tm.ascent();
            for (int i = 0; i < info.size(); ++i) {
                QPainterPath path;
                path.addText(QPointF(box.left() + pad, y), i == 0 ? tf : bf, info[i]);
                p.setPen(Qt::NoPen);
                const QColor lc = infoColors.value(i).isValid() ? infoColors.value(i) : (i == 0 ? infoColor : QColor(230, 236, 245));
                p.fillPath(path, lc);
                y += i == 0 ? tm.height() * 1.2 : lh;
            }
        }
    };
    m_view->setOverlay(m_overlayFn);
    updateLight();
}

void SaedTab::updateLight() {
    if (!m_light || !m_mode) return;
    using S = StatusLight;
    if (m_mode->currentIndex() == 0) {
        if (!m_spotTried) {
            m_light->setState(S::Idle, "Not indexed yet", m_spots.empty() ? "Auto-index, or detect / click spots and Index" : QString("%1 spots — press Index spots").arg(m_spots.size()));
            return;
        }
        if (m_sols.empty()) {
            m_light->setState(S::Bad, "Not indexed", "No zone axis fits these spots — check centre, phases, tolerances or calibration");
            return;
        }
        if (!m_grains.empty()) {
            int covered = 0;
            QStringList names;
            double rms = 0;
            for (const auto& gr : m_grains) {
                names << m_phases[size_t(gr.phase)].c.name + " " + Cryst::uvwString(gr.uvw[0], gr.uvw[1], gr.uvw[2]);
                rms = std::max(rms, gr.rmsPct);
            }
            for (size_t i = 0; i < m_spots.size(); ++i)
                for (const auto& gr : m_grains) {
                    const auto& h = gr.spotHkl[i];
                    if (h[0] || h[1] || h[2]) { ++covered; break; }
                }
            const double frac = m_spots.empty() ? 0 : double(covered) / m_spots.size();
            const QString det = QString("%1/%2 spots (%3 %) in %4 grains,  rms ≤ %5 %").arg(covered).arg(m_spots.size()).arg(frac * 100, 0, 'f', 0)
                                    .arg(m_grains.size()).arg(rms, 0, 'f', 2);
            const QString t = QString("%1 grains — ").arg(m_grains.size()) + names.join(",  ");
            if (frac >= 0.75 && rms <= 1.5) m_light->setState(S::Good, "Indexed — " + t, det);
            else if (frac >= 0.4) m_light->setState(S::Partial, "Partially indexed — " + t, det);
            else m_light->setState(S::Bad, "Not indexed (weak fit) — " + t, det);
            return;
        }
        const auto& s = m_sols[size_t(std::clamp(m_selSol, 0, int(m_sols.size()) - 1))];
        const double frac = s.total ? double(s.matched) / s.total : 0;
        const QString name = m_phases[size_t(s.phase)].c.name + "  " + Cryst::uvwString(s.uvw[0], s.uvw[1], s.uvw[2]);
        const QString det = QString("%1/%2 spots (%3 %),  rms %4 %").arg(s.matched).arg(s.total).arg(frac * 100, 0, 'f', 0).arg(s.rmsPct, 0, 'f', 2) +
                            (std::fabs(s.scale - 1) > 0.05 ? QString(",  scale ×%1 — check calibration").arg(s.scale, 0, 'f', 3) : QString());
        if (s.matched >= 4 && frac >= 0.75 && s.rmsPct <= 1.5) m_light->setState(S::Good, "Indexed — " + name, det);
        else if (s.matched >= 3 && frac >= 0.4) m_light->setState(S::Partial, "Partially indexed — " + name, det);
        else m_light->setState(S::Bad, "Not indexed (weak fit) — " + name, det);
    } else {
        if (!m_ringTried) {
            m_light->setState(S::Idle, "Not indexed yet", m_ringsPx.empty() ? "Detect or click rings, then Index rings" : QString("%1 rings — press Index rings").arg(m_ringsPx.size()));
            return;
        }
        if (m_multiActive) {
            const int n = int(m_ringsPx.size()), ok = n - int(m_multi.unexplained.size());
            const double frac = n ? double(ok) / n : 0;
            if (m_multi.phases.empty()) {
                m_light->setState(S::Bad, "Not indexed", "No combination of the ticked phases explains these rings — try Find phases");
                return;
            }
            QStringList names;
            int ambiguous = 0;
            for (const auto& a : m_multi.phases) {
                names << m_phases[size_t(a.phase)].c.name;
                ambiguous += !a.alternatives.empty();
            }
            const QString det = QString("%1/%2 rings (%3 %) explained by %4 phase(s)").arg(ok).arg(n).arg(frac * 100, 0, 'f', 0).arg(m_multi.phases.size()) +
                                (ambiguous ? QString(",  %1 with look-alike alternatives (≈)").arg(ambiguous) : QString());
            const QString t = names.join(" + ");
            if (frac >= 0.85) m_light->setState(S::Good, "Indexed — " + t, det);
            else if (frac >= 0.5) m_light->setState(S::Partial, "Partially indexed — " + t, det);
            else m_light->setState(S::Bad, "Mostly unexplained — " + t, det);
            return;
        }
        if (m_ringPhase < 0 || m_ringPhase >= int(m_phases.size()) || m_phases[size_t(m_ringPhase)].rings.matched <= 0) {
            m_light->setState(S::Bad, "Not indexed", "No phase matches these rings — check centre, phases or calibration");
            return;
        }
        const Phase& ph = m_phases[size_t(m_ringPhase)];
        const int n = int(m_ringsPx.size());
        const double frac = n ? double(ph.rings.matched) / n : 0;
        const QString det = QString("%1/%2 rings (%3 %),  rms %4 %").arg(ph.rings.matched).arg(n).arg(frac * 100, 0, 'f', 0).arg(ph.rings.rmsPct, 0, 'f', 2) +
                            (std::fabs(ph.rings.scale - 1) > 0.05 ? QString(",  scale ×%1 — check calibration").arg(ph.rings.scale, 0, 'f', 3) : QString());
        if (ph.rings.matched >= 3 && frac >= 0.8 && ph.rings.rmsPct <= 1.5) m_light->setState(S::Good, "Indexed — " + ph.c.name, det);
        else if (ph.rings.matched >= 2 && frac >= 0.4) m_light->setState(S::Partial, "Partially indexed — " + ph.c.name, det);
        else m_light->setState(S::Bad, "Not indexed (weak fit) — " + ph.c.name, det);
    }
}

QImage SaedTab::renderLabelled(int maxWidth) const {
    const double sc = std::min(1.0, double(maxWidth) / m_img->width);
    QImage base = Render::toQImage(*m_img, m_disp);
    QImage q = sc < 1 ? base.scaled(int(m_img->width * sc), int(m_img->height * sc), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                      : base.convertToFormat(QImage::Format_RGB32);
    QPainter p(&q);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF all(0, 0, q.width(), q.height());
    if (m_overlayFn) {
        // WYSIWYG: draw the overlay as it looks on screen with the whole pattern in view, then scale it
        // to the export size — labels, markers and lines keep their size relative to the pattern
        // (a view that is not on screen has no meaningful size: assume a typical ~1000 px view)
        const bool shown = m_view->isVisible() && m_view->width() > 200 && m_view->height() > 200;
        const double vw = shown ? m_view->width() : 1000.0, vh = shown ? m_view->height() : 1000.0;
        const double z = std::min(vw / m_img->width, vh / m_img->height);  // screen px per image px when fitted
        const double k = sc / z;
        p.save();
        p.scale(k, k);
        m_overlayFn(p, QTransform(z, 0, 0, z, 0, 0), QRectF(0, 0, m_img->width * z, m_img->height * z));
        p.restore();
    }
    if (m_view->scaleBarVisible()) Render::scaleBar(p, all, *m_img, sc, ImageView::s_scaleSize, ImageView::s_scaleCorner, ImageView::s_scaleFrac, ImageView::s_scaleText);
    return q;
}

// ================================================================ COD
void SaedTab::codSearch() {
    QString q = m_codQuery->text().trimmed();
    if (q.isEmpty()) return;
    if (m_codReply) m_codReply->abort();
    QUrlQuery uq;
    uq.addQueryItem("format", "json");
    QString how;
    static const QRegularExpression idRe("^\\d{7}$");
    if (idRe.match(q).hasMatch()) {
        codImport(q);
        return;
    }
    const QStringList toks = q.split(QRegularExpression("[\\s,;]+"), Qt::SkipEmptyParts);
    bool allElements = toks.size() >= 1;
    for (const QString& t : toks) allElements &= t.size() <= 2 && t[0].isUpper() && Xray::zOf(t) > 0;
    bool fOk = false;
    QString hill = toks.size() == 1 ? hillFormula(q, &fOk) : QString();
    if (allElements && toks.size() > 1) {
        for (int i = 0; i < toks.size() && i < 8; ++i) uq.addQueryItem(QString("el%1").arg(i + 1), toks[i]);
        uq.addQueryItem("strictmin", QString::number(toks.size()));
        uq.addQueryItem("strictmax", QString::number(toks.size()));
        how = "structures containing exactly " + toks.join(", ");
    } else if (fOk) {
        uq.addQueryItem("formula", hill);
        how = "formula " + hill;
    } else {
        uq.addQueryItem("text", q);
        how = "text \"" + q + "\"";
    }
    fillLibraryRows(q);
    const int nLib = m_codTable->rowCount();
    QUrl url(QString(kCodBase) + "result");
    url.setQuery(uq);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, "OpenTEM/" BV_VERSION);
    // COD can be slow (searches of 30–60 s happen): generous timeout, live elapsed time, Cancel button
    req.setTransferTimeout(120000);
    m_codReply = m_net->get(req);
    QNetworkReply* r = m_codReply;
    m_codStart = QDateTime::currentMSecsSinceEpoch();
    m_codGo->setText("Cancel");
    auto tick = [this, how, nLib] {
        m_codStatus->setText(QString("%1 in your library.  Searching COD for %2 … %3 s (can take up to a minute)")
                                 .arg(nLib).arg(how).arg((QDateTime::currentMSecsSinceEpoch() - m_codStart) / 1000));
    };
    tick();
    m_codTick->disconnect();
    connect(m_codTick, &QTimer::timeout, this, tick);
    m_codTick->start();
    connect(r, &QNetworkReply::finished, this, [this, r, how, nLib] {
        r->deleteLater();
        m_codTick->stop();
        m_codGo->setText("Search");
        const qint64 secs = (QDateTime::currentMSecsSinceEpoch() - m_codStart) / 1000;
        const QString libNote = nLib ? QString(" Showing %1 match(es) from your library.").arg(nLib) : QString(" Nothing matching in your library yet.");
        if (r->error() != QNetworkReply::NoError) {
            if (r->error() == QNetworkReply::OperationCanceledError)
                m_codStatus->setText((secs >= 119 ? "COD did not answer within 2 minutes — the server is busy." : "COD search cancelled.") + libNote);
            else
                m_codStatus->setText("COD not reachable (" + r->errorString() + ")." + libNote);
            return;
        }
        QJsonParseError jerr;
        const QJsonDocument doc = QJsonDocument::fromJson(r->readAll(), &jerr);
        if (jerr.error != QJsonParseError::NoError || !doc.isArray()) {
            m_codStatus->setText("COD returned an unexpected answer (" + jerr.errorString() + "). Try again, or a different query.");
            return;
        }
        const QJsonArray arr = doc.array();
        // keep the library rows on top, replace the COD rows
        m_codTable->setRowCount(nLib);
        int row = nLib;
        QStringList inLib;
        for (int i = 0; i < nLib; ++i) inLib << m_codTable->item(i, 0)->data(Qt::UserRole).toString();
        for (const QJsonValue& v : arr) {
            const QJsonObject o = v.toObject();
            if (row - nLib >= 300) break;
            const QString id = o.value("file").toVariant().toString();
            static const QRegularExpression codIdRe("^[0-9]{1,10}$");
            if (!codIdRe.match(id).hasMatch()) continue;  // malformed answer: never list it
            if (inLib.contains("lib:COD_" + id)) continue;  // already listed as a library row
            QString formula = o.value("formula").toString();
            formula.remove(QRegularExpression("^-\\s*|\\s*-$"));
            QString name = o.value("mineral").toString();
            if (name.isEmpty()) name = o.value("chemname").toString();
            if (name.isEmpty()) name = o.value("commonname").toString();
            m_codTable->insertRow(row);
            setRow(m_codTable, row, {"COD " + id, formula, name, o.value("sg").toString(), o.value("a").toVariant().toString(),
                                     o.value("b").toVariant().toString(), o.value("c").toVariant().toString(), o.value("year").toVariant().toString()});
            m_codTable->item(row, 0)->setData(Qt::UserRole, "cod:" + id);
            m_codTable->item(row, 0)->setToolTip(o.value("title").toString());
            ++row;
        }
        m_codTable->setVisible(row > 0);
        m_codImport->setVisible(row > 0);
        if (row > 0) {
            Theme::autofitColumns(m_codTable);
            m_codTable->selectRow(0);
        }
        m_codStatus->setText(row ? QString("%1 in your library (★), %2 in COD for %3%4. Double-click or Import to add a phase.")
                                       .arg(nLib).arg(arr.size()).arg(how).arg(arr.size() > 300 ? " (first 300 shown)" : "")
                                 : "Nothing for " + how + " in your library or in COD. Try a formula (TiB2), elements (Ti B) or a mineral name.");
    });
}

void SaedTab::codImport(const QString& id) { fetchCod(id, {}); }

void SaedTab::fetchCod(const QString& id, std::function<void(bool)> done) {
    // COD ids are plain numbers; the id goes into a URL and a library file name, so accept nothing else
    static const QRegularExpression codIdRe("^[0-9]{1,10}$");
    if (!codIdRe.match(id).hasMatch()) {
        m_codStatus->setText("Not a valid COD id: \"" + id.left(40) + "\"");
        if (done) done(false);
        return;
    }
    CifLibrary& lib = CifLibrary::instance();
    const QString key = lib.keyForCod(id);
    lib.entries();  // make sure the folder has been scanned
    if (lib.find(key)) {  // already in the library: works offline
        addFromLibrary(key);
        if (done) done(true);
        return;
    }
    QNetworkRequest req(QUrl(QString(kCodBase) + id + ".cif"));
    req.setHeader(QNetworkRequest::UserAgentHeader, "OpenTEM/" BV_VERSION);
    req.setTransferTimeout(120000);
    m_codStatus->setText("Downloading COD " + id + " … (the database can be slow)");
    QNetworkReply* r = m_net->get(req);
    connect(r, &QNetworkReply::finished, this, [this, r, id, key, done] {
        r->deleteLater();
        if (r->error() != QNetworkReply::NoError) {
            m_codStatus->setText(r->error() == QNetworkReply::OperationCanceledError ? "COD did not answer within 2 minutes — try again later."
                                                                                     : "Download failed: " + r->errorString());
            if (done) done(false);
            return;
        }
        const QByteArray data = r->readAll();
        QString err;
        auto c = Cryst::parseCif(QString::fromUtf8(data), &err);
        if (!c) {
            m_codStatus->setText("COD " + id + ": " + err);
            if (done) done(false);
            return;
        }
        c->source = "COD " + id;
        const QString k = CifLibrary::instance().store(data, *c, "COD " + id, QString(), key);
        addPhase(*c, k);
        m_codStatus->setText("Imported COD " + id + " — " + c->summary() + "  (saved to your library)");
        if (done) done(true);
    });
}

void SaedTab::addFromLibrary(const QString& key) {
    QString err;
    auto c = CifLibrary::instance().load(key, &err);
    if (!c) { m_codStatus->setText(err); return; }
    addPhase(*c, key);
    m_codStatus->setText("Added " + c->summary() + " from your library.");
}

void SaedTab::fillLibraryRows(const QString& query) {
    const auto hits = CifLibrary::instance().search(query);
    m_codTable->setRowCount(0);
    int row = 0;
    for (const auto& e : hits) {
        if (row >= 100) break;
        m_codTable->insertRow(row);
        setRow(m_codTable, row, {"★ " + e.source, e.formula, e.name, e.spaceGroup, QString::number(e.a, 'f', 4), QString::number(e.b, 'f', 4),
                                 QString::number(e.c, 'f', 4), e.lastUsed.isValid() ? e.lastUsed.toString("yyyy-MM-dd") : QString()},
               QColor(255, 204, 51));
        m_codTable->item(row, 0)->setData(Qt::UserRole, "lib:" + e.key);
        m_codTable->item(row, 0)->setToolTip(QString("In your library (works offline)%1\nUsed %2×").arg(e.origin.isEmpty() ? QString() : "\nFrom " + e.origin).arg(e.uses));
        ++row;
    }
    m_codTable->setVisible(row > 0);
    m_codImport->setVisible(row > 0);
    if (row > 0) {
        Theme::autofitColumns(m_codTable);
        m_codTable->selectRow(0);
    }
}

void SaedTab::openLibrary() {
    CifLibrary& lib = CifLibrary::instance();
    lib.rescan();
    QDialog dlg(this);
    dlg.setWindowTitle("Phase library");
    dlg.resize(980, 560);
    auto* v = new QVBoxLayout(&dlg);
    auto* info = new QLabel(QString("Every CIF you load or download is kept here and works offline. "
                                    "You can also copy .cif files into <a href='file://%1'>%1</a>.").arg(lib.dir()));
    info->setWordWrap(true);
    info->setOpenExternalLinks(true);
    info->setStyleSheet(Theme::css("color:#8a98ad;"));
    v->addWidget(info);
    auto* filter = new QLineEdit;
    filter->setPlaceholderText("Filter: name, formula (TiB2), elements (Ti B), space group, source…");
    filter->setClearButtonEnabled(true);
    v->addWidget(filter);
    auto* t = table({"Name", "Formula", "Space group", "Cell", "Source", "Added", "Last used", "Uses"});
    v->addWidget(t, 1);
    auto fill = [&lib, t](const QString& q) {
        const auto hits = lib.search(q);
        t->setRowCount(int(hits.size()));
        for (int i = 0; i < int(hits.size()); ++i) {
            const auto& e = hits[i];
            setRow(t, i, {e.name, e.formula, e.spaceGroup, e.cell(), e.source, e.added.toString("yyyy-MM-dd"),
                          e.lastUsed.isValid() ? e.lastUsed.toString("yyyy-MM-dd hh:mm") : "—", QString::number(e.uses)});
            t->item(i, 0)->setData(Qt::UserRole, e.key);
            if (!e.origin.isEmpty()) t->item(i, 4)->setToolTip(e.origin);
        }
        if (t->rowCount()) Theme::autofitColumns(t);
    };
    fill(QString());
    connect(filter, &QLineEdit::textChanged, &dlg, fill);
    auto* h = new QHBoxLayout;
    auto* add = new QPushButton("Add to candidates");
    add->setStyleSheet(Theme::css("font-weight:600;"));
    auto* imp = new QPushButton("Import CIF files…");
    auto* del = new QPushButton("Delete from library");
    auto* open = new QPushButton("Open folder");
    auto* count = new QLabel;
    count->setStyleSheet(Theme::css("color:#8a98ad;"));
    h->addWidget(add);
    h->addWidget(imp);
    h->addWidget(del);
    h->addWidget(open);
    h->addStretch();
    h->addWidget(count);
    v->addLayout(h);
    auto updCount = [&] { count->setText(QString("%1 of %2 phases").arg(t->rowCount()).arg(lib.entries().size())); };
    updCount();
    connect(filter, &QLineEdit::textChanged, &dlg, updCount);
    auto addSel = [&, t] {
        const auto rows = t->selectionModel()->selectedRows();
        for (const auto& ix : rows) addFromLibrary(t->item(ix.row(), 0)->data(Qt::UserRole).toString());
        if (!rows.isEmpty()) dlg.accept();
    };
    t->setSelectionMode(QAbstractItemView::ExtendedSelection);
    connect(add, &QPushButton::clicked, &dlg, addSel);
    connect(t, &QTableWidget::cellDoubleClicked, &dlg, addSel);
    connect(del, &QPushButton::clicked, &dlg, [&] {
        const auto rows = t->selectionModel()->selectedRows();
        if (rows.isEmpty()) return;
        if (QMessageBox::question(&dlg, "Phase library", QString("Delete %1 phase(s) from the library? (The CIF file(s) in the library folder are removed.)").arg(rows.size())) !=
            QMessageBox::Yes)
            return;
        QStringList keys;
        for (const auto& ix : rows) keys << t->item(ix.row(), 0)->data(Qt::UserRole).toString();
        for (const QString& k : keys) lib.remove(k);
        fill(filter->text());
        updCount();
    });
    connect(imp, &QPushButton::clicked, &dlg, [&] {
        const QStringList files = QFileDialog::getOpenFileNames(&dlg, "Import CIF files into the library", QSettings().value("saed/cifDir", QDir::homePath()).toString(),
                                                                "CIF (*.cif *.CIF);;All files (*)");
        int n = 0;
        QStringList bad;
        for (const QString& f : files) {
            QFile file(f);
            if (!file.open(QIODevice::ReadOnly)) { bad << QFileInfo(f).fileName(); continue; }
            const QByteArray data = file.readAll();
            QString err;
            auto c = Cryst::parseCif(QString::fromUtf8(data), &err);
            if (!c) { bad << QFileInfo(f).fileName() + " (" + err + ")"; continue; }
            if (!lib.store(data, *c, QFileInfo(f).fileName(), QFileInfo(f).absoluteFilePath()).isEmpty()) ++n;
            QSettings().setValue("saed/cifDir", QFileInfo(f).absolutePath());
        }
        fill(filter->text());
        updCount();
        if (!bad.isEmpty()) QMessageBox::warning(&dlg, "Import", QString("%1 imported. Not imported:\n").arg(n) + bad.join('\n'));
    });
    connect(open, &QPushButton::clicked, &dlg, [&lib] { QDesktopServices::openUrl(QUrl::fromLocalFile(lib.dir())); });
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(bb);
    dlg.exec();
}

// ================================================================ export
void SaedTab::exportCsv() {
    QString path = QFileDialog::getSaveFileName(this, "Export indexing results", QFileInfo(m_img->source).completeBaseName() + "_indexing.csv", "CSV (*.csv)");
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) { QMessageBox::warning(this, "Export", f.errorString()); return; }
    QTextStream o(&f);
    auto q = [](QString s) { s.remove(QChar(0x0305)); return s.contains(',') || s.contains('"') ? '"' + s.replace("\"", "\"\"") + '"' : s; };
    o << "# OpenTEM SAED indexing\n";
    o << "# Source," << q(m_img->source) << "," << q(m_img->title) << "\n";
    o << "# Calibration (1/nm per px)," << pxInvA() * 10 << ",correction," << m_cal << "\n";
    o << "# Centre (px)," << m_centre.x() << "," << m_centre.y() << "," << q(m_centreHow) << "\n";
    for (const Phase& p : m_phases) o << "# Phase," << q(p.c.summary()) << "," << q(p.c.formula) << "," << q(p.c.source) << "\n";
    const double px = pxInvA();
    if (!m_spots.empty()) {
        const Cryst::SpotSolution* s = (m_selSol >= 0 && m_selSol < int(m_sols.size())) ? &m_sols[size_t(m_selSol)] : nullptr;
        o << "\nSpots" << (s ? "," + q(m_phases[size_t(s->phase)].c.name) + " zone " + Cryst::uvwString(s->uvw[0], s->uvw[1], s->uvw[2]) : QString()) << "\n";
        o << "#,x (px),y (px),g (1/nm),d (A),angle (deg),h,k,l\n";
        for (size_t i = 0; i < m_spots.size(); ++i) {
            const auto gv = gOf(m_spots[i]);
            const double dx = gv.x, dy = gv.y, g = std::hypot(dx, dy);
            o << i + 1 << "," << m_spots[i].x() << "," << m_spots[i].y() << "," << g * 10 << "," << (g > 0 ? 1 / g : 0) << "," << std::atan2(dy, dx) * 180 / M_PI;
            if (s && i < s->spotHkl.size() && (s->spotHkl[i][0] || s->spotHkl[i][1] || s->spotHkl[i][2]))
                o << "," << s->spotHkl[i][0] << "," << s->spotHkl[i][1] << "," << s->spotHkl[i][2];
            else
                o << ",,,";
            o << "\n";
        }
        if (!m_sols.empty()) {
            o << "\nZone-axis solutions\nphase,u,v,w,matched,total,rms (%),scale\n";
            for (const auto& x : m_sols)
                o << q(m_phases[size_t(x.phase)].c.name) << "," << x.uvw[0] << "," << x.uvw[1] << "," << x.uvw[2] << "," << x.matched << "," << x.total << ","
                  << x.rmsPct << "," << x.scale << "\n";
        }
    }
    if (!m_ringsPx.empty()) {
        o << "\nRings\n#,r (px),g (1/nm),d (A)";
        for (const Phase& p : m_phases)
            if (p.on && !p.rings.matches.empty()) o << "," << q(p.c.name) << " hkl," << q(p.c.name) << " d calc (A)," << q(p.c.name) << " err (%)";
        o << "\n";
        for (size_t i = 0; i < m_ringsPx.size(); ++i) {
            const double g = m_ringsPx[i] * px;
            o << i + 1 << "," << m_ringsPx[i] << "," << g * 10 << "," << 1 / g;
            for (const Phase& p : m_phases) {
                if (!p.on || p.rings.matches.empty()) continue;
                const auto& m = p.rings.matches[i];
                if (m.family >= 0) o << "," << q(p.fam[size_t(m.family)].label) << "," << 1 / m.gCalc << "," << m.errPct;
                else o << ",,,";
            }
            o << "\n";
        }
    }
    status("Exported " + QFileInfo(path).fileName());
}

bool SaedTab::loadCifFile(const QString& path, QString* err) {
    auto c = Cryst::loadCif(path, err);
    if (!c) return false;
    addPhase(*c);
    return true;
}

void SaedTab::setLabelSize(int px) {
    QSignalBlocker b(m_labelSize);  // the spin box would store it in QSettings
    m_labelSize->setValue(px);
    updateOverlay();
}

void SaedTab::setLabelMode(int mode) {
    QSignalBlocker b(m_labelMode);
    m_labelMode->setCurrentIndex(mode);
    updateOverlay();
}

void SaedTab::setInfoSize(int px) {
    QSignalBlocker b(m_infoSize);
    m_infoSize->setValue(px);
    updateOverlay();
}

void SaedTab::detectAndIndexRings() {
    m_mode->setCurrentIndex(1);
    detectRings();
    indexRings();
}

void SaedTab::autoIndex(bool calibrationUnknown) {
    m_mode->setCurrentIndex(0);
    m_unknownCal->setChecked(calibrationUnknown);
    detectSpots();
    indexSpots();
}

void SaedTab::cropToSelection() {
    const QRect r = m_view->roi();
    if (r.isNull()) {
        m_view->setTool(ImageView::Rect);
        status("Draw a rectangle on the pattern first (R tool is now active), then press Crop to selection again.");
        return;
    }
    auto c = Proc::crop(*m_img, r);
    if (!c) return;
    if (!m_uncropped) { m_uncropped = m_img; m_cropOffset = QPoint(); }
    m_cropOffset += r.topLeft();
    c->title = m_uncropped->title + " (crop)";
    m_img = c;
    // keep everything that lives in pattern coordinates
    const QPointF d(r.left(), r.top());
    m_centre -= d;
    std::vector<QPointF> keep;
    for (const QPointF& p : m_spots)
        if (r.contains(p.toPoint())) keep.push_back(p - d);
    m_spots.swap(keep);
    m_sols.clear();
    m_grains.clear();
    m_selSol = -1;
    m_spotTried = m_ringTried = false;
    m_multiActive = false;
    m_ringsPx.clear();
    m_profile.clear();
    m_resid.clear();
    for (auto& p : m_phases) { p.rings = {}; p.gmax = 0; }  // the visible g range changed
    m_view->clearSelections();
    m_view->setImage(m_img, m_disp, false);
    m_undoCrop->setEnabled(true);
    refreshSpotTable();
    refreshSolutionTable();
    refreshRingTables();
    updateProfilePlot();
    setCentre(m_centre, m_centreHow + ", cropped");
    status(QString("Cropped to %1 × %2 px. Detect spots / rings again, then index.").arg(r.width()).arg(r.height()));
    emit selectionChanged();
}

void SaedTab::undoCrop() {
    if (!m_uncropped) return;
    const QPointF d(m_cropOffset);
    m_img = m_uncropped;
    m_uncropped.reset();
    m_cropOffset = QPoint();
    m_centre += d;
    for (QPointF& p : m_spots) p += d;
    m_sols.clear();
    m_grains.clear();
    m_selSol = -1;
    m_spotTried = m_ringTried = false;
    m_multiActive = false;
    m_ringsPx.clear();
    m_profile.clear();
    m_resid.clear();
    for (auto& p : m_phases) { p.rings = {}; p.gmax = 0; }
    m_view->clearSelections();
    m_view->setImage(m_img, m_disp, false);
    m_undoCrop->setEnabled(false);
    refreshSpotTable();
    refreshSolutionTable();
    refreshRingTables();
    updateProfilePlot();
    setCentre(m_centre, "restored");
    status("Back to the full pattern.");
    emit selectionChanged();
}

// ================================================================ misc
void SaedTab::status(const QString& s) { m_status->setText(s); }

QList<QPair<QString, QString>> SaedTab::properties() const {
    QList<QPair<QString, QString>> pl;
    pl.append({"§SAED pattern", QString()});
    pl.append({"Image", m_img->title});
    pl.append({"Size", QString("%1 × %2").arg(m_img->width).arg(m_img->height)});
    pl.append({"Calibration", QString("%1 nm⁻¹/px").arg(pxInvA() * 10, 0, 'g', 6)});
    pl.append({"Correction", QString("× %1").arg(m_cal, 0, 'f', 4)});
    pl.append({"Centre", QString("%1, %2 px").arg(m_centre.x(), 0, 'f', 2).arg(m_centre.y(), 0, 'f', 2)});
    if (m_selSol >= 0 && m_selSol < int(m_sols.size())) {
        const auto& s = m_sols[size_t(m_selSol)];
        pl.append({"§Indexing", QString()});
        pl.append({"Phase", m_phases[size_t(s.phase)].c.summary()});
        pl.append({"Zone axis", Cryst::uvwString(s.uvw[0], s.uvw[1], s.uvw[2])});
        pl.append({"Matched spots", QString("%1 / %2").arg(s.matched).arg(s.total)});
        pl.append({"rms error", QString("%1 %").arg(s.rmsPct, 0, 'f', 2)});
    }
    for (auto& p : m_img->properties) pl.append(p);
    return pl;
}
