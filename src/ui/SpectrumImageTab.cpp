#include "SpectrumImageTab.h"
#include "ImageView.h"
#include "ExtSources.h"
#include "SpectrumView.h"
#include "Theme.h"
#include "core/Colormaps.h"
#include "core/Processing.h"
#include "core/Units.h"
#include "core/Xray.h"
#include <QButtonGroup>
#include <QCheckBox>
#include <QTimer>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QJsonArray>
#include <QApplication>
#include <QEnterEvent>
#include <QWidgetAction>
#include <functional>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTextStream>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <QDesktopServices>
#include <QMenu>
#include <QPainter>
#include <QRandomGenerator>
#include <QSettings>
#include <QUrl>
#include "core/Palettes.h"
#include "ui/PaletteMenu.h"
#include <cmath>
#include <nlohmann/json.hpp>

static QImage tintedImage(const ImageData& img, const DisplayParams& d, QColor c, bool gray) {
    QImage q(img.width, img.height, QImage::Format_RGB32);
    const double lo = d.vmin, k = 1.0 / std::max(1e-30, d.vmax - d.vmin), ig = 1.0 / std::max(0.05, d.gamma);
#pragma omp parallel for
    for (int y = 0; y < img.height; ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(q.scanLine(y));
        for (int x = 0; x < img.width; ++x) {
            double t = std::clamp((img.px[size_t(y) * img.width + x] - lo) * k, 0.0, 1.0);
            t = std::pow(t, ig);
            line[x] = gray ? qRgb(int(255 * t), int(255 * t), int(255 * t)) : qRgb(int(c.red() * t), int(c.green() * t), int(c.blue() * t));
        }
    }
    return q;
}

static QPixmap tilePixmap(const QImage& img, const QColor& color, bool isElement, bool inMix) {
    QPixmap pm(118, 118);
    pm.fill(Theme::canvas());
    QPainter p(&pm);
    if (!img.isNull()) p.drawImage(QRect(0, 0, 118, 118), img.scaled(118, 118, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    QColor c = isElement ? color : QColor(Qt::white);
    p.fillRect(QRect(0, 104, 14, 14), c);
    if (inMix) {
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(Theme::accent(), 4));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(2, 2, 114, 114));
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::accent());
        p.drawEllipse(QRectF(96, 4, 18, 18));
        p.setPen(QPen(Qt::black, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygonF({QPointF(100, 13), QPointF(104, 17), QPointF(110, 9)}));
    }
    return pm;
}

SpectrumImageTab::SpectrumImageTab(EdsPtr eds, QList<ImagePtr> refs, const QStringList& initial, const QString& source, QWidget* parent)
    : QWidget(parent), m_eds(std::move(eds)), m_source(source) {
    for (const ImagePtr& r : refs) {
        Tile t;
        t.raw = t.shown = r;
        auto lv = Proc::autoLevels(*r, 0.1, 99.9);
        t.disp.vmin = lv.first;
        t.disp.vmax = lv.second;
        t.levelsSet = true;
        t.color = Qt::white;
        m_tiles.push_back(t);
    }
    {
        auto& q = m_qsDefault;
        q.e0 = m_eds->e0;
        if (m_eds->meta) {
            auto num = [&](std::initializer_list<const char*> keys, double def) {
                const nlohmann::json* cur = m_eds->meta.get();
                for (const char* k : keys) { if (!cur->is_object() || !cur->contains(k)) return def; cur = &(*cur)[k]; }
                try { return cur->is_string() ? std::stod(cur->get<std::string>()) : cur->get<double>(); } catch (...) { return def; }
            };
            q.tiltA = num({"Stage", "AlphaTilt"}, 0) * 180 / M_PI;
            q.tiltB = num({"Stage", "BetaTilt"}, 0) * 180 / M_PI;
            if (m_eds->meta->contains("Detectors"))
                for (auto& [k, v] : (*m_eds->meta)["Detectors"].items())
                    if (v.contains("ElevationAngle")) {
                        try { q.takeoff = std::stod(v["ElevationAngle"].get<std::string>()) * 180 / M_PI; } catch (...) {}
                        break;
                    }
        }
        m_qs = m_qsDefault;
    }
    {
        QSettings st;
        if (st.value("edx/autoPalette", true).toBool()) m_palette = st.value("edx/palette").toString();
        if (!m_palette.isEmpty() && !Palettes::find(m_palette)) m_palette.clear();  // palette file removed
    }
    buildUi();
    std::set<int> zs;
    for (const QString& s : initial) if (int z = Xray::zOf(s)) zs.insert(z);
    for (int z : zs) setElement(z, true);
    m_sel = -1;
    for (int i = 0; i < int(m_tiles.size()); ++i) if (m_tiles[size_t(i)].isElement) { m_sel = i; break; }
    if (m_sel < 0 && !m_tiles.empty()) m_sel = 0;
    m_mapTimer.start();  // first computation (also computes the sum spectrum)
    if (qEnvironmentVariableIsSet("BV_SPLIT"))  // screenshot hook: two views, right = this tile name (e.g. "Ti Kα") or the first element
        QTimer::singleShot(0, this, [this] {
            const QString want = qEnvironmentVariable("BV_SPLIT");
            for (int i = 0; i < int(m_tiles.size()); ++i) if (tileName(i) == want) m_right = i;
            if (want.startsWith("tab=")) {  // another tab, e.g. BV_SPLIT="tab=A: HAADF"
                const auto ext = extSources(this);
                for (int k = 0; k < ext.size(); ++k)
                    if (ext[k].title.endsWith(want.mid(4))) { m_rightExt = {ext[k].title, ext[k].image, ext[k].display}; m_right = -1; }
            }
            setSplit(true);
        });
}

void SpectrumImageTab::buildUi() {
    // ---- top bar
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(8, 4, 8, 4);
    m_f0 = new QSpinBox;
    m_f1 = new QSpinBox;
    for (auto* s : {m_f0, m_f1}) { s->setRange(1, std::max(1, m_eds->frames)); s->setKeyboardTracking(false); }
    m_f1->setValue(m_eds->frames);
    m_sigma = new QDoubleSpinBox;
    m_sigma->setRange(0, 10);
    m_sigma->setSingleStep(0.25);
    m_sigma->setValue(1.0);
    m_sigma->setSuffix(" px");
    m_sigma->setToolTip("Gaussian pre-filter applied to the element maps (0 = off). Recommended ≥ 1 px for noisy maps.");
    m_window = new QDoubleSpinBox;
    m_window->setRange(0.5, 4);
    m_window->setSingleStep(0.1);
    m_window->setValue(1.2);
    m_window->setSuffix(" × FWHM");
    m_window->setToolTip("Integration window around each line (FWHM from detector resolution, 130 eV at Mn Kα)");
    m_e0 = new QDoubleSpinBox;
    m_e0->setRange(20, 400);
    m_e0->setValue(m_eds->e0);
    m_e0->setSuffix(" kV");
    for (auto* s : {m_sigma, m_window, m_e0}) s->setKeyboardTracking(false);
    m_modeGroup = new QButtonGroup(this);
    auto* modes = new QHBoxLayout;
    modes->setSpacing(2);
    int id = 0;
    for (const QString& n : {"Counts", "Net", "wt%", "at%"}) {
        auto* b = new QPushButton(n);
        b->setCheckable(true);
        b->setMinimumWidth(52);
        b->setToolTip(QStringList{"Gross counts in the line window", "Background-subtracted counts",
                                  "Mass fraction (standardless Cliff–Lorimer, approximate)", "Atomic fraction (standardless Cliff–Lorimer, approximate)"}[id]);
        m_modeGroup->addButton(b, id++);
        modes->addWidget(b);
    }
    m_modeGroup->button(0)->setChecked(true);
    m_paletteBtn = new QToolButton;
    m_paletteBtn->setText("Palette ▾");
    m_paletteBtn->setToolTip("Colour palette for the element maps: scientific, art-inspired, or your own");
    connect(m_paletteBtn, &QToolButton::clicked, this, &SpectrumImageTab::paletteMenu);
    auto* exportBtn = new QToolButton;
    exportBtn->setText("Export ▾");
    exportBtn->setPopupMode(QToolButton::InstantPopup);
    m_busy = new QLabel;
    m_busy->setStyleSheet(Theme::css("color:#3fd3ff;"));
    bar->addWidget(new QLabel("Frames"));
    bar->addWidget(m_f0);
    bar->addWidget(new QLabel("–"));
    bar->addWidget(m_f1);
    bar->addSpacing(10);
    bar->addWidget(new QLabel("Pre-filter σ"));
    bar->addWidget(m_sigma);
    bar->addSpacing(10);
    m_window->hide();
    m_e0->hide();
    bar->addSpacing(14);
    bar->addLayout(modes);
    bar->addSpacing(10);
    bar->addWidget(m_busy, 1);
    bar->addWidget(m_paletteBtn);
    m_splitBtn = new QPushButton("Two views");
    m_splitBtn->setCheckable(true);
    m_splitBtn->setToolTip("Split the view in two: the colour mix on the left, one map (element or reference image) at full size on the right.\n"
                           "Both zoom and pan together; a rectangle drawn on either gives the area spectrum.");
    bar->addWidget(m_splitBtn);
    bar->addWidget(exportBtn);
    connect(exportBtn, &QToolButton::clicked, this, &SpectrumImageTab::exportMenu);

    // ---- colour mix view
    m_view = new ImageView;
    // ---- composition profile
    m_profile = new XYPlot;
    m_profile->setFilled(false);
    m_profile->setLabels("Position", "Counts");
    m_profWidth = new QSpinBox;
    m_profWidth->setRange(1, 100);
    m_profWidth->setValue(3);
    m_profWidth->setSuffix(" px wide");
    m_profile->enableDataExport("intensity_profile", [this] {
        QStringList info{"Source: " + m_source, "Profile: EDX composition along a line on the colour mix",
                         "Quantity: " + modeUnit(), QString("Integration width: %1 px").arg(m_profWidth->value())};
        QLineF l = m_view->lineSel();
        if (!l.isNull())
            info << QString("Line (px): (%1, %2) → (%3, %4)").arg(l.x1(), 0, 'f', 1).arg(l.y1(), 0, 'f', 1).arg(l.x2(), 0, 'f', 1).arg(l.y2(), 0, 'f', 1);
        return info;
    });
    auto* profBox = new QWidget;
    auto* pl = new QVBoxLayout(profBox);
    pl->setContentsMargins(4, 2, 4, 2);
    auto* ph = new QHBoxLayout;
    ph->addWidget(new QLabel(Theme::css("<b>Intensity profile</b> <span style='color:#8a98ad'>— draw a line (L) on the colour mix</span>")), 1);
    ph->addWidget(m_profWidth);
    pl->addLayout(ph);
    pl->addWidget(m_profile, 1);

    // ---- image browser
    m_browser = new QListWidget;
    m_browser->setViewMode(QListView::IconMode);
    m_browser->setIconSize(QSize(118, 118));
    m_browser->setGridSize(QSize(128, 146));
    m_browser->setResizeMode(QListView::Adjust);
    m_browser->setMovement(QListView::Static);
    m_browser->setSpacing(2);
    m_browser->setToolTip("Click a map to add it to / remove it from the colour mix (framed = in mix; it also becomes the map edited in Display Settings).\nDouble-click: open as an image for processing.");
    // ---- spectrum + quant
    m_spec = new XYPlot;
    m_spec->setLabels("Energy (keV)", "Counts");
    m_logSpec = new QCheckBox("Log");
    auto* specBox = new QWidget;
    auto* sl = new QVBoxLayout(specBox);
    sl->setContentsMargins(4, 2, 4, 2);
    auto* sh = new QHBoxLayout;
    sh->addWidget(new QLabel(Theme::css("<b>EDX spectrum</b> <span style='color:#8a98ad'>— draw a rectangle (R) for an area spectrum</span>")), 1);
    sh->addWidget(m_logSpec);
    sl->addLayout(sh);
    m_quant = new QTableWidget(0, 6);
    m_quant->setHorizontalHeaderLabels({"Element", "Line", "Net counts", "wt%", "at%", "± at%"});
    m_quant->verticalHeader()->hide();
    Theme::makeColumnsResizable(m_quant);
    m_quant->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_quant->setSelectionMode(QAbstractItemView::NoSelection);
    m_quant->setMinimumHeight(90);
    m_quantNote = new QLabel;
    m_quantNote->setWordWrap(true);
    m_quantNote->setTextFormat(Qt::RichText);
    m_quantNote->setStyleSheet(Theme::css("color:#8a98ad; font-size:8.5pt;"));
    // spectrum above, quantification below; drag the divider to give the table more room
    auto* quantBox = new QWidget;
    auto* ql = new QVBoxLayout(quantBox);
    ql->setContentsMargins(0, 0, 0, 0);
    ql->addWidget(m_quant, 1);
    ql->addWidget(m_quantNote);
    auto* specSplit = new QSplitter(Qt::Vertical);
    specSplit->addWidget(m_spec);
    specSplit->addWidget(quantBox);
    specSplit->setStretchFactor(0, 3);
    specSplit->setStretchFactor(1, 1);
    specSplit->setChildrenCollapsible(false);
    sl->addWidget(specSplit, 1);

    auto* browserBox = new QWidget;
    {
        auto* bl = new QVBoxLayout(browserBox);
        bl->setContentsMargins(4, 2, 4, 0);
        auto* bh = new QHBoxLayout;
        bh->addWidget(new QLabel(Theme::css("<b>Maps</b> <span style='color:#8a98ad'>— click to add/remove from the overlay</span>")), 1);
        auto* bAll = new QPushButton("All elements");
        auto* bNone = new QPushButton("None");
        auto* bSel = new QPushButton("Only current");
        bSel->setToolTip("Show only the last clicked map in the overlay");
        for (auto* b : {bAll, bNone, bSel}) { b->setMaximumHeight(24); bh->addWidget(b); }
        bl->addLayout(bh);
        bl->addWidget(m_browser, 1);
        connect(bAll, &QPushButton::clicked, this, [this] { for (auto& t : m_tiles) t.inMix = t.isElement; refreshTiles(); renderMix(); });
        connect(bNone, &QPushButton::clicked, this, [this] { for (auto& t : m_tiles) t.inMix = false; refreshTiles(); renderMix(); });
        connect(bSel, &QPushButton::clicked, this, [this] {
            for (int i = 0; i < int(m_tiles.size()); ++i) m_tiles[size_t(i)].inMix = i == m_sel;
            refreshTiles();
            renderMix();
        });
    }
    m_panel2 = new QWidget;
    {
        auto* v2 = new QVBoxLayout(m_panel2);
        v2->setContentsMargins(0, 0, 0, 0);
        v2->setSpacing(2);
        auto* h2 = new QHBoxLayout;
        h2->setContentsMargins(6, 2, 6, 0);
        h2->addWidget(new QLabel("Right:"));
        auto* pc = new PopupCombo;
        m_rightCombo = pc;
        m_rightCombo->setMaxVisibleItems(30);
        m_rightCombo->setToolTip("Right panel: one map of this spectrum image at full size, or an image open in another tab");
        pc->beforePopup = [this] { updateRight(); };
        h2->addWidget(m_rightCombo, 1);
        v2->addLayout(h2);
        m_view2 = new ImageView;
        v2->addWidget(m_view2, 1);
        connect(m_rightCombo, &QComboBox::activated, this, [this](int i) {
            const int v = m_rightCombo->itemData(i).toInt();
            if (v <= -2) showRightExt(-v - 2); else showRight(v);
        });
        connect(m_view2, &ImageView::roiChanged, this, [this](const QRect& r) { if (m_view->roi() != r) m_view->setRoi(QRectF(r)); });
        connect(m_view, &ImageView::roiChanged, this, [this](const QRect& r) { if (m_view2->roi() != r) m_view2->setRoi(QRectF(r)); });
    }
    m_viewSplit = new QSplitter(Qt::Horizontal);
    m_viewSplit->addWidget(m_view);
    m_viewSplit->addWidget(m_panel2);
    m_panel2->hide();
    connect(m_splitBtn, &QPushButton::toggled, this, [this](bool on) {
        QMetaObject::invokeMethod(this, [this, on] { setSplit(on); }, Qt::QueuedConnection);  // GL show/hide outside the click
    });
    auto* left = new QSplitter(Qt::Vertical);
    left->addWidget(m_viewSplit);
    left->addWidget(profBox);
    left->setStretchFactor(0, 3);
    left->setStretchFactor(1, 1);
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(browserBox);
    right->addWidget(specBox);
    right->setStretchFactor(0, 2);
    right->setStretchFactor(1, 3);
    auto* split = new QSplitter(Qt::Horizontal);
    split->addWidget(left);
    split->addWidget(right);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 1);
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    l->addLayout(bar);
    l->addWidget(split, 1);

    // ---- behaviour
    m_mapTimer.setSingleShot(true);
    m_mapTimer.setInterval(150);
    m_areaTimer.setSingleShot(true);
    m_areaTimer.setInterval(120);
    connect(&m_mapTimer, &QTimer::timeout, this, &SpectrumImageTab::computeMaps);
    connect(&m_areaTimer, &QTimer::timeout, this, &SpectrumImageTab::computeAreaSpectrum);
    for (auto* s : {m_f0, m_f1}) connect(s, &QSpinBox::valueChanged, this, [this] { scheduleMaps(); m_areaTimer.start(); });
    for (auto* s : {m_sigma, m_window, m_e0}) connect(s, &QDoubleSpinBox::valueChanged, this, &SpectrumImageTab::scheduleMaps);
    connect(m_modeGroup, &QButtonGroup::idClicked, this, [this](int i) {
        // remember each map's levels in the mode we leave; restore them in the mode we enter
        for (auto& t : m_tiles) {
            if (!t.isElement) continue;
            t.modeDisp[m_mode] = t.disp;
            t.modeSet[m_mode] = true;
        }
        m_mode = Mode(i);
        for (auto& t : m_tiles) {
            if (!t.isElement) { t.levelsSet = true; continue; }
            if (t.modeSet[m_mode]) {
                t.disp = t.modeDisp[m_mode];
                t.levelsSet = true;
            } else {
                t.levelsSet = false;  // first visit: automatic (signal-aware) levels
            }
        }
        applyMode();
    });
    connect(m_logSpec, &QCheckBox::toggled, m_spec, &XYPlot::setLogY);
    connect(m_profWidth, &QSpinBox::valueChanged, this, &SpectrumImageTab::updateProfile);
    connect(m_view, &ImageView::roiChanged, this, [this](const QRect& r) { m_areaRoi = r; m_areaTimer.start(); });
    connect(m_view, &ImageView::lineChanged, this, &SpectrumImageTab::updateProfile);
    connect(m_browser, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        int i = tileOf(it);
        if (i < 0) return;
        Tile& t = m_tiles[size_t(i)];
        t.inMix = !t.inMix;
        if (t.shown) {
            QSignalBlocker b(m_browser);
            it->setIcon(QIcon(tilePixmap(tintedImage(*t.shown, t.disp, t.color, !t.isElement), t.color, t.isElement, t.inMix)));
        }
        selectTile(i);
        renderMix();
    });
    connect(m_browser, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
        int i = tileOf(it);
        if (i < 0 || !m_tiles[size_t(i)].shown) return;
        const Tile& t = m_tiles[size_t(i)];
        auto img = std::make_shared<ImageData>(*t.shown);
        emit openAsImage(img, t.isElement ? 0 : 0);
    });
    connect(&m_mapWatcher, &QFutureWatcher<MapResult>::finished, this, [this] {
        MapResult r = m_mapWatcher.result();
        m_sum = std::move(r.sum);
        const size_t npx = size_t(m_eds->width) * m_eds->height;
        for (size_t k = 0; k < r.maps.size() && k < m_mapOrder.size(); ++k) {
            int ti = m_mapOrder[k];
            if (ti < 0 || ti >= int(m_tiles.size())) continue;
            Tile& t = m_tiles[size_t(ti)];
            auto img = std::make_shared<ImageData>();
            img->width = m_eds->width;
            img->height = m_eds->height;
            img->px = std::move(r.maps[k]);
            if (img->px.size() != npx) continue;
            img->scaleX = m_eds->scaleX;
            img->scaleY = m_eds->scaleY;
            img->source = m_source;
            img->meta = m_eds->meta;
            t.raw = img;
            auto nr = netCounts(m_sum, t.energy);
            t.bgFraction = nr.gross > 0 ? std::clamp(nr.bg / nr.gross, 0.0, 1.0) : 0.0;
        }
        quantWhole();
        applyMode();
        updateSpectrumPlot();
        if (!m_areaRoi.isNull()) m_areaTimer.start();
        if (m_mapPending) { m_mapPending = false; computeMaps(); }
        else m_busy->clear();
    });
    connect(&m_areaWatcher, &QFutureWatcher<std::vector<double>>::finished, this, [this] {
        m_area = m_areaWatcher.result();
        updateSpectrumPlot();
        updateQuantTable();
        if (m_areaPending) { m_areaPending = false; computeAreaSpectrum(); }
    });
}

int SpectrumImageTab::tileOf(QListWidgetItem* it) const { return it ? it->data(Qt::UserRole).toInt() : -1; }

double SpectrumImageTab::windowWidth(double e) const { return m_qs.window * Xray::fwhm(e); }

SpectrumImageTab::NetResult SpectrumImageTab::netCounts(const std::vector<double>& spec, double e) const {
    NetResult r{0, 0, 0, 0};
    if (spec.empty()) return r;
    const double disp = m_eds->dispersion, off = m_eds->offset;
    const int n = int(spec.size());
    auto sumRange = [&](double a, double b, int* cnt) {
        int i0 = std::clamp(int(std::ceil((a - off) / disp)), 0, n - 1), i1 = std::clamp(int(std::floor((b - off) / disp)), 0, n - 1);
        double s = 0;
        for (int i = i0; i <= i1; ++i) s += spec[size_t(i)];
        *cnt = std::max(0, i1 - i0 + 1);
        return s;
    };
    const double w = windowWidth(e);
    int nc = 0, nl = 0, nr = 0;
    r.gross = sumRange(e - w / 2, e + w / 2, &nc);
    double left = sumRange(e - 1.5 * w, e - w, &nl), right = sumRange(e + w, e + 1.5 * w, &nr);
    double density = 0;
    int nd = 0;
    if (nl > 0) { density += left / nl; ++nd; }
    if (nr > 0) { density += right / nr; ++nd; }
    r.bg = nd ? density / nd * nc : 0;
    r.bg = std::min(r.bg, r.gross);
    r.net = r.gross - r.bg;
    r.sigma = std::sqrt(r.gross + r.bg);
    return r;
}

// ---------------------------------------------------------------- elements
std::set<int> SpectrumImageTab::elements() const {
    std::set<int> s;
    for (auto& t : m_tiles) if (t.isElement) s.insert(t.z);
    return s;
}

void SpectrumImageTab::setElement(int z, bool on) {
    auto it = std::find_if(m_tiles.begin(), m_tiles.end(), [z](const Tile& t) { return t.isElement && t.z == z; });
    if (on && it == m_tiles.end()) {
        Tile t;
        t.isElement = true;
        t.z = z;
        auto ml = Xray::mainLine(z);
        t.line = ml.name;
        t.energy = ml.energy;
        int nEl = 0;
        for (auto& x : m_tiles) nEl += x.isElement;
        t.color = Xray::colorFor(nEl);
        t.inMix = true;
        m_tiles.push_back(t);
        std::stable_sort(m_tiles.begin(), m_tiles.end(), [](const Tile& a, const Tile& b) {
            if (a.isElement != b.isElement) return !a.isElement;
            return a.z < b.z;
        });
    } else if (!on && it != m_tiles.end()) {
        m_tiles.erase(it);
    } else {
        return;
    }
    if (!m_palette.isEmpty()) recolorElements();  // keep the whole set harmonious
    m_sel = std::min(m_sel, int(m_tiles.size()) - 1);
    refreshTiles();
    updateSpectrumPlot();
    scheduleMaps();
    emit elementsChanged();
}

void SpectrumImageTab::setElementLine(int z, const QString& line) {
    for (Tile& t : m_tiles) {
        if (!t.isElement || t.z != z) continue;
        const Xray::Line l = EdsQuant::lineFor(z, line);
        if (l.name == t.line) return;
        t.line = l.name;
        t.energy = l.energy;
        t.levelsSet = false;
        for (bool& b : t.modeSet) b = false;
        refreshTiles();
        updateSpectrumPlot();
        scheduleMaps();
        emit elementsChanged();
        return;
    }
}

std::map<int, QString> SpectrumImageTab::elementLines() const {
    std::map<int, QString> m;
    for (const Tile& t : m_tiles)
        if (t.isElement && t.line != Xray::mainLine(t.z).name) m[t.z] = t.line;
    return m;
}

double SpectrumImageTab::spectrumMaxKeV() const { return m_eds->offset + m_eds->dispersion * m_eds->channels; }

// ---------------------------------------------------------------- palettes

void SpectrumImageTab::recolorElements() {
    const Palettes::Palette* p = Palettes::find(m_palette);
    int n = 0;
    for (const Tile& t : m_tiles) n += t.isElement;
    if (n == 0) return;
    QList<QColor> cols;
    if (p) cols = Palettes::pickForMaps(*p, n);
    int k = 0;
    for (Tile& t : m_tiles)
        if (t.isElement) {
            if (p && p->byElement.contains(t.z)) t.color = Palettes::visibleOnBlack(p->byElement.value(t.z));  // e.g. Jmol/CPK
            else t.color = p ? cols[k] : Xray::colorFor(k);
            ++k;
        }
}

void SpectrumImageTab::applyPalette(const QString& key, bool remember) {
    m_palette = key;
    if (remember) QSettings().setValue("edx/palette", key);
    recolorElements();
    refreshTiles();
    renderMix();
    updateSpectrumPlot();
    updateQuantTable();
    const Palettes::Palette* p = Palettes::find(key);
    m_paletteBtn->setToolTip("Palette: " + (p ? p->key() : QString("default")) + (p && !p->description.isEmpty() ? "\n" + p->description : QString()));
    emit status("Palette: " + (p ? p->name : QString("OpenTEM default")));
}

void SpectrumImageTab::paletteMenu() {
    Palettes::reload();  // pick up palette files added meanwhile
    const auto all = Palettes::all();
    QMenu m(this);
    PaletteMenu::fill(m, all, m_palette, [this](const QString& key) { applyPalette(key, true); });
    m.addSeparator();
    m.addAction("Next palette", this, [this, all] {
        int i = 0;
        for (int k = 0; k < all.size(); ++k) if (all[k].key() == m_palette) i = k + 1;
        applyPalette(all[i % all.size()].key(), true);
    });
    m.addAction("Surprise me (random palette)", this, [this, all] {
        applyPalette(all[int(QRandomGenerator::global()->bounded(int(all.size())))].key(), true);
    });
    m.addAction("OpenTEM default colours", this, [this] { applyPalette(QString(), true); });
    m.addSeparator();
    auto* autoA = m.addAction("Use this palette automatically for new EDX maps");
    autoA->setCheckable(true);
    autoA->setChecked(QSettings().value("edx/autoPalette", true).toBool());
    connect(autoA, &QAction::toggled, this, [](bool on) { QSettings().setValue("edx/autoPalette", on); });
    m.addAction("Add your own palettes… (open the palette folder)", this, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(Palettes::userDir())); });
    m.exec(m_paletteBtn->mapToGlobal(QPoint(0, m_paletteBtn->height())));
}

// ---------------------------------------------------------------- EDX settings presets
QJsonObject SpectrumImageTab::presetSettings() const {
    QJsonObject o;
    QJsonArray els;
    for (const Tile& t : m_tiles) {
        if (!t.isElement) continue;
        els.append(QJsonObject{{"symbol", Xray::symbol(t.z)}, {"line", t.line}, {"color", t.color.name()}, {"inMix", t.inMix}, {"gamma", t.disp.gamma}});
    }
    o["elements"] = els;
    o["palette"] = m_palette;
    o["mode"] = m_modeGroup->checkedId();
    o["prefilter"] = m_sigma->value();
    o["profileWidth"] = m_profWidth->value();
    const EdsQuant::Settings& q = m_qs;
    o["quant"] = QJsonObject{{"bgModel", q.bgModel}, {"bgAutoWindows", q.bgAutoWindows}, {"bgOrder", q.bgOrder}, {"absorption", q.absorption},
                             {"thicknessNm", q.thicknessNm}, {"useDensity", q.useDensity}, {"density", q.density}, {"xsModel", q.xsModel},
                             {"fit", q.fit}, {"window", q.window}, {"postFilter", q.postFilter}, {"postType", q.postType}, {"postSigma", q.postSigma}};
    return o;
}

void SpectrumImageTab::applyPreset(const QJsonObject& o) {
    // elements (with their lines)
    m_tiles.erase(std::remove_if(m_tiles.begin(), m_tiles.end(), [](const Tile& t) { return t.isElement; }), m_tiles.end());
    const QString keepPalette = m_palette;
    m_palette.clear();  // colours are set explicitly below
    for (const QJsonValue& v : o["elements"].toArray()) {
        const QJsonObject e = v.toObject();
        const int z = Xray::zOf(e["symbol"].toString());
        if (z <= 0) continue;
        setElement(z, true);
        for (Tile& t : m_tiles) {
            if (!t.isElement || t.z != z) continue;
            const QString line = e["line"].toString();
            for (const auto& l : Xray::lines(z))
                if (l.name == line) { t.line = l.name; t.energy = l.energy; }
            const QColor c(e["color"].toString());
            if (c.isValid()) t.color = c;
            t.inMix = e["inMix"].toBool(true);
            t.disp.gamma = e["gamma"].toDouble(1.0);
        }
    }
    // colours: the preset's palette if it has one (re-picked for this element count), else its explicit colours
    const QString pal = o["palette"].toString();
    m_palette = pal.isEmpty() ? QString() : (Palettes::find(pal) ? pal : keepPalette);
    if (!pal.isEmpty() && Palettes::find(pal)) recolorElements();
    // maps
    QSignalBlocker b1(m_sigma), b2(m_profWidth);
    m_sigma->setValue(o["prefilter"].toDouble(m_sigma->value()));
    m_profWidth->setValue(o["profileWidth"].toInt(m_profWidth->value()));
    const int mode = std::clamp(o["mode"].toInt(0), 0, 3);
    if (auto* btn = m_modeGroup->button(mode)) btn->setChecked(true);
    m_mode = Mode(mode);
    for (Tile& t : m_tiles) if (t.isElement) { t.levelsSet = false; for (bool& b : t.modeSet) b = false; }
    // quantification model (acquisition values — E0, tilt, take-off — stay those of this dataset)
    EdsQuant::Settings q = m_qs;
    const QJsonObject j = o["quant"].toObject();
    q.bgModel = j["bgModel"].toInt(q.bgModel);
    q.bgAutoWindows = j["bgAutoWindows"].toBool(q.bgAutoWindows);
    q.bgOrder = j["bgOrder"].toInt(q.bgOrder);
    q.absorption = j["absorption"].toBool(q.absorption);
    q.thicknessNm = j["thicknessNm"].toDouble(q.thicknessNm);
    q.useDensity = j["useDensity"].toBool(q.useDensity);
    q.density = j["density"].toDouble(q.density);
    q.xsModel = j["xsModel"].toInt(q.xsModel);
    q.fit = j["fit"].toBool(q.fit);
    q.window = j["window"].toDouble(q.window);
    q.postFilter = j["postFilter"].toBool(q.postFilter);
    q.postType = j["postType"].toInt(q.postType);
    q.postSigma = j["postSigma"].toDouble(q.postSigma);
    m_sel = -1;
    for (int i = 0; i < int(m_tiles.size()); ++i) if (m_tiles[size_t(i)].isElement) { m_sel = i; break; }
    if (m_sel < 0 && !m_tiles.empty()) m_sel = 0;
    setQuantSettings(q);  // recomputes maps / quantification
    refreshTiles();
    renderMix();
    updateSpectrumPlot();
    updateQuantTable();
    scheduleMaps();
    emit elementsChanged();
    emit selectionChanged();
    emit status("Applied EDX settings preset \"" + o["name"].toString() + "\"");
}

void SpectrumImageTab::clearElements() {
    m_tiles.erase(std::remove_if(m_tiles.begin(), m_tiles.end(), [](const Tile& t) { return t.isElement; }), m_tiles.end());
    m_sel = m_tiles.empty() ? -1 : 0;
    refreshTiles();
    renderMix();
    updateSpectrumPlot();
    updateQuantTable();
    emit elementsChanged();
}

void SpectrumImageTab::autoIdentify() {
    if (m_sum.empty()) {
        emit status("Sum spectrum not ready yet.");
        return;
    }
    auto zs = Xray::autoIdentify(m_sum, m_eds->dispersion, m_eds->offset);
    for (int z : zs) setElement(z, true);
    QStringList names;
    for (int z : zs) names << Xray::symbol(z);
    emit status("Auto ID: " + (names.isEmpty() ? QString("no clear peaks found") : names.join(", ")) + "  — check the markers against the spectrum.");
}

// ---------------------------------------------------------------- maps
void SpectrumImageTab::scheduleMaps() { m_mapTimer.start(); }

void SpectrumImageTab::computeMaps() {
    if (m_mapWatcher.isRunning()) {
        m_mapPending = true;
        return;
    }
    // channel -> map lookup; overlapping windows go to the nearest line
    std::vector<int8_t> lut(size_t(m_eds->channels), -1);
    std::vector<double> dist(size_t(m_eds->channels), 1e9);
    m_mapOrder.clear();
    int k = 0;
    for (int ti = 0; ti < int(m_tiles.size()); ++ti) {
        const Tile& t = m_tiles[size_t(ti)];
        if (!t.isElement || t.energy <= 0) continue;
        if (k >= 120) break;
        double w = windowWidth(t.energy);
        for (int c = 0; c < m_eds->channels; ++c) {
            double e = m_eds->offset + m_eds->dispersion * c;
            double d = std::fabs(e - t.energy);
            if (d <= w / 2 && d < dist[size_t(c)]) { lut[size_t(c)] = int8_t(k); dist[size_t(c)] = d; }
        }
        m_mapOrder.push_back(ti);
        ++k;
    }
    const int f0 = m_f0->value() - 1, f1 = m_f1->value() - 1;
    const double sigma = m_sigma->value();
    EdsPtr eds = m_eds;
    const int nMaps = k;
    m_busy->setText(QString("Computing maps from %1 frames …").arg(f1 - f0 + 1));
    m_mapWatcher.setFuture(QtConcurrent::run([eds, lut, nMaps, f0, f1, sigma]() {
        MapResult r;
        r.f0 = f0;
        r.f1 = f1;
        r.sum = SI::spectrum(*eds, f0, f1);
        if (nMaps > 0) r.maps = SI::maps(*eds, lut, nMaps, f0, f1);
        if (sigma > 0)
            for (auto& m : r.maps) {
                ImageData tmp;
                tmp.width = eds->width;
                tmp.height = eds->height;
                tmp.px = std::move(m);
                m = Proc::gaussian(tmp, sigma)->px;
            }
        return r;
    }));
}

QString SpectrumImageTab::modeUnit() const {
    switch (m_mode) {
        case Counts: return "Counts";
        case Net: return "Net counts";
        case WtPct: return "Mass fraction (wt%)";
        default: return "Atomic fraction (at%)";
    }
}

void SpectrumImageTab::applyMode() {
    // derive shown maps from raw counts for the current mode
    std::vector<Tile*> els;
    for (auto& t : m_tiles) if (t.isElement && t.raw) els.push_back(&t);
    const size_t npx = size_t(m_eds->width) * m_eds->height;
    for (Tile* t : els) {
        auto img = std::make_shared<ImageData>(*t->raw);
        img->title = QString("%1 %2 — %3").arg(Xray::symbol(t->z), Xray::pretty(t->line), modeUnit());
        img->properties = {{"§Element map " + Xray::symbol(t->z), ""},
                           {"Line", QString("%1 %2 keV").arg(Xray::pretty(t->line)).arg(t->energy, 0, 'f', 3)},
                           {"Window", QString("%1 eV").arg(windowWidth(t->energy) * 1000, 0, 'f', 0)},
                           {"Background fraction", QString("%1 %").arg(t->bgFraction * 100, 0, 'f', 1)},
                           {"Quantity", modeUnit()},
                           {"Image size", QString("%1 × %2").arg(img->width).arg(img->height)}};
        if (m_eds->scaleX > 0) img->properties.append({"Pixel size", Units::formatLength(m_eds->scaleX, 4)});
        if (m_mode != Counts) {
            float f = float(1.0 - t->bgFraction);
            for (auto& r : m_qWhole.results)
                if (r.z == t->z) {
                    auto nr = netCounts(m_sum, t->energy);
                    if (nr.gross > 0) f = float(std::clamp(r.net / nr.gross, 0.0, 1.5));
                }
            for (auto& v : img->px) v *= f;
        }
        t->shown = img;
    }
    // per-pixel total signal (net counts of all elements): fractions of near-empty pixels are noise
    std::vector<float> totSignal;
    float signalThr = 0;
    if ((m_mode == WtPct || m_mode == AtPct) && !els.empty()) {
        totSignal.assign(npx, 0.f);
        for (Tile* t : els)
            for (size_t i = 0; i < npx; ++i) totSignal[i] += std::max(0.f, t->shown->px[i]);
        std::vector<float> nz;
        nz.reserve(npx / 4);
        for (size_t i = 0; i < npx; i += 4) if (totSignal[i] > 0) nz.push_back(totSignal[i]);
        if (!nz.empty()) {
            auto mid = nz.begin() + long(nz.size() / 2);
            std::nth_element(nz.begin(), mid, nz.end());
            signalThr = 0.15f * *mid;
        }
    }
    if ((m_mode == WtPct || m_mode == AtPct) && !els.empty()) {
        // per-element sensitivity × absorption factor from the whole-map quantification
        for (Tile* t : els) {
            bool fam = m_qs.fit;
            t->sensitivity = EdsQuant::sensitivity(t->z, fam ? t->line.left(1) : t->line, m_qs, fam);
            for (auto& r : m_qWhole.results) if (r.z == t->z) t->sensitivity *= r.absorptionFactor;
        }
#pragma omp parallel for
        for (long long i = 0; i < (long long)npx; ++i) {
            double tot = 0;
            double c[128];
            int n = int(std::min<size_t>(els.size(), 128));
            for (int k = 0; k < n; ++k) {
                double s = els[size_t(k)]->sensitivity;
                c[k] = s > 0 ? std::max(0.f, els[size_t(k)]->shown->px[size_t(i)]) / s : 0;
                if (m_mode == AtPct) c[k] /= std::max(1.0, Xray::atomicWeight(els[size_t(k)]->z));
                tot += c[k];
            }
            for (int k = 0; k < n; ++k) els[size_t(k)]->shown->px[size_t(i)] = tot > 0 ? float(100.0 * c[k] / tot) : 0.f;
        }
    }
    if (m_qs.postFilter)
        for (Tile* t : els) {
            ImagePtr f;
            if (m_qs.postType == 0) f = Proc::gaussian(*t->shown, m_qs.postSigma);
            else if (m_qs.postType == 1) f = Proc::meanFilter(*t->shown, std::max(1, int(std::lround(m_qs.postSigma))));
            else f = Proc::radialWiener(*t->shown);
            f->title = t->shown->title;
            f->properties = t->shown->properties;
            f->properties.append({"Post-filter", QStringList{"Gaussian", "Average", "Radial Wiener"}[m_qs.postType] + (m_qs.postType == 2 ? QString() : QString(" σ %1 px").arg(m_qs.postSigma))});
            f->meta = t->shown->meta;
            t->shown = f;
        }
    for (Tile* t : els) {
        if (!t->levelsSet) {
            if (m_mode == WtPct || m_mode == AtPct) {
                // levels from pixels with real signal only (vacuum / holes would stretch the range to 0–100 %)
                ImageData sig;
                sig.width = 1;
                for (size_t i = 0; i < npx; ++i)
                    if (totSignal.empty() || totSignal[i] >= signalThr) sig.px.push_back(t->shown->px[i]);
                sig.height = int(sig.px.size());
                auto lv = sig.px.size() > 100 ? Proc::autoLevels(sig, 1.0, 99.5) : Proc::autoLevels(*t->shown, 0.5, 99.5);
                t->disp.vmin = std::max(0.0, lv.first);
                t->disp.vmax = std::max(lv.second, t->disp.vmin + 0.5);
            } else {
                auto lv = Proc::autoLevels(*t->shown, 0.5, 99.7);
                t->disp.vmin = std::max(0.0, lv.first);
                t->disp.vmax = lv.second;
            }
            t->disp.gamma = 1.0;
            t->levelsSet = true;
        }
    }
    refreshTiles();
    renderMix();
    updateQuantTable();
    updateProfile();
    emit selectionChanged();
}

void SpectrumImageTab::refreshTiles() {
    QSignalBlocker b(m_browser);
    m_browser->clear();
    for (int i = 0; i < int(m_tiles.size()); ++i) {
        const Tile& t = m_tiles[size_t(i)];
        QPixmap pm = tilePixmap(t.shown ? tintedImage(*t.shown, t.disp, t.color, !t.isElement) : QImage(), t.color, t.isElement, t.inMix);
        QString label = t.isElement ? QString("%1  %2").arg(Xray::symbol(t.z), Xray::pretty(t.line)) : (t.raw ? t.raw->title : QString("image"));
        auto* it = new QListWidgetItem(QIcon(pm), label);
        it->setData(Qt::UserRole, i);
        it->setToolTip(t.isElement ? QString("%1 — %2 at %3 keV").arg(Xray::name(t.z), Xray::pretty(t.line)).arg(t.energy, 0, 'f', 3) : label);
        m_browser->addItem(it);
    }
    if (m_sel >= 0 && m_sel < m_browser->count()) m_browser->setCurrentRow(m_sel);
}

void SpectrumImageTab::selectTile(int idx) {
    m_sel = idx;
    emit selectionChanged();
}

ImagePtr SpectrumImageTab::selectedImage() const {
    if (m_sel < 0 || m_sel >= int(m_tiles.size())) return nullptr;
    return m_tiles[size_t(m_sel)].shown;
}

DisplayParams SpectrumImageTab::selectedDisplay() const {
    if (m_sel < 0 || m_sel >= int(m_tiles.size())) return {};
    return m_tiles[size_t(m_sel)].disp;
}

void SpectrumImageTab::setSelectedDisplay(const DisplayParams& d) {
    if (m_sel < 0 || m_sel >= int(m_tiles.size())) return;
    Tile& t = m_tiles[size_t(m_sel)];
    t.disp.vmin = d.vmin;
    t.disp.vmax = d.vmax;
    t.disp.gamma = d.gamma;
    if (auto* it = m_browser->item(m_sel); it && t.shown) {
        QSignalBlocker b(m_browser);
        it->setIcon(QIcon(tilePixmap(tintedImage(*t.shown, t.disp, t.color, !t.isElement), t.color, t.isElement, t.inMix)));
    }
    renderMix();
}

QList<QPair<QString, QString>> SpectrumImageTab::properties() const {
    QList<QPair<QString, QString>> p;
    if (auto img = selectedImage()) p = img->properties;
    p += m_eds->properties;
    return p;
}

QString SpectrumImageTab::tileName(int i) const {
    if (i < 0 || i >= int(m_tiles.size())) return {};
    const Tile& t = m_tiles[size_t(i)];
    if (!t.isElement) return t.raw ? t.raw->title : QString("Image %1").arg(i + 1);
    return QString("%1 %2").arg(Xray::symbol(t.z), Xray::pretty(t.line));
}

void SpectrumImageTab::setSplit(bool on) {
    {
        const QSignalBlocker b(m_splitBtn);
        m_splitBtn->setChecked(on);
    }
    if (on && ((m_right < 0 && !m_rightExt.image) || m_right >= int(m_tiles.size()))) {  // first element map, else the first image
        m_right = 0;
        for (int i = 0; i < int(m_tiles.size()); ++i) if (m_tiles[size_t(i)].isElement) { m_right = i; break; }
    }
    m_panel2->setVisible(on);
    if (on) {
        m_viewSplit->setSizes({1000, 1000});
        updateRight();
        m_view2->setRoi(QRectF(m_view->roi()));
        QTimer::singleShot(0, this, [this] { m_view->zoomFit(); m_view2->zoomFit(); });
    }
}

void SpectrumImageTab::showRightExt(int k) {
    const auto ext = extSources(this);
    if (k < 0 || k >= ext.size()) return;
    m_rightExt = {ext[k].title, ext[k].image, ext[k].display};
    m_right = -1;
    updateRight();
}

void SpectrumImageTab::showRight(int tile) {
    m_right = tile;
    updateRight();
}

void SpectrumImageTab::updateRight() {
    if (!m_rightCombo) return;
    {   // list follows the tiles (elements added / removed)
        const QSignalBlocker b(m_rightCombo);
        m_rightCombo->clear();
        for (int i = 0; i < int(m_tiles.size()); ++i) m_rightCombo->addItem(tileName(i), i);
        const auto ext = extSources(this);
        if (!ext.isEmpty()) m_rightCombo->insertSeparator(m_rightCombo->count());
        for (int k = 0; k < ext.size(); ++k) m_rightCombo->addItem("Tab › " + ext[k].title, -k - 2);
        if (m_right >= 0) m_rightCombo->setCurrentIndex(m_rightCombo->findData(m_right));
        else m_rightCombo->setCurrentIndex(std::max(0, m_rightCombo->findText("Tab › " + m_rightExt.title)));
    }
    if (m_right == -1 && m_splitBtn->isChecked() && m_rightExt.image) {  // another tab's image
        if (ImagePtr im = m_rightExt.image()) {
            m_view2->setRgbOverride(QImage());
            m_view2->setLegend({});
            m_view2->setImage(im, m_rightExt.display ? m_rightExt.display() : DisplayParams{}, false);
        }
        return;
    }
    if (!m_splitBtn->isChecked() || m_right < 0 || m_right >= int(m_tiles.size())) return;
    const Tile& t = m_tiles[size_t(m_right)];
    if (!t.shown) return;
    const bool first = !m_view2->image();
    m_view2->setImage(t.shown, t.disp, !first);
    m_view2->setRgbOverride(tintedImage(*t.shown, t.disp, t.color, !t.isElement));  // same colours as its tile
    m_view2->setLegend(t.isElement ? QList<QPair<QString, QColor>>{{QString("%1 — %2").arg(tileName(m_right), modeUnit()), t.color}}
                                   : QList<QPair<QString, QColor>>{});
}

void SpectrumImageTab::renderMix() {
    updateRight();
    const int W = m_eds->width, H = m_eds->height;
    if (W <= 0) return;
    std::vector<float> acc(size_t(W) * H * 3, 0.f), vsum(size_t(W) * H, 0.f), vmax(size_t(W) * H, 0.f);
    QList<QPair<QString, QColor>> legend;
    ImagePtr calib;
    for (const Tile& t : m_tiles) {
        if (!t.inMix || !t.shown || t.shown->width != W || t.shown->height != H) continue;
        if (!calib) calib = t.shown;
        const double lo = t.disp.vmin, k = 1.0 / std::max(1e-30, t.disp.vmax - t.disp.vmin), ig = 1.0 / std::max(0.05, t.disp.gamma);
        const QColor c = t.isElement ? t.color : QColor(255, 255, 255);
        const float cr = c.redF(), cg = c.greenF(), cb = c.blueF();
#pragma omp parallel for
        for (long long i = 0; i < (long long)W * H; ++i) {
            float v = float(std::pow(std::clamp((t.shown->px[size_t(i)] - lo) * k, 0.0, 1.0), ig));
            float v2 = v * v;  // emphasise the locally dominant element
            acc[size_t(i) * 3] += v2 * cr;
            acc[size_t(i) * 3 + 1] += v2 * cg;
            acc[size_t(i) * 3 + 2] += v2 * cb;
            vsum[size_t(i)] += v2;
            vmax[size_t(i)] = std::max(vmax[size_t(i)], v);
        }
        legend.append({t.isElement ? Xray::symbol(t.z) : t.raw->title, c});
    }
    QImage q(W, H, QImage::Format_RGB32);
    for (int y = 0; y < H; ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(q.scanLine(y));
        for (int x = 0; x < W; ++x) {
            size_t p = size_t(y) * W + x, i = p * 3;
            float k = vsum[p] > 0 ? vmax[p] / vsum[p] : 0.f;
            line[x] = qRgb(int(255 * std::min(1.f, acc[i] * k)), int(255 * std::min(1.f, acc[i + 1] * k)), int(255 * std::min(1.f, acc[i + 2] * k)));
        }
    }
    if (!calib) {
        calib = std::make_shared<ImageData>();
        calib->width = W;
        calib->height = H;
        calib->px.assign(size_t(W) * H, 0.f);
        calib->scaleX = m_eds->scaleX;
        calib->scaleY = m_eds->scaleY;
    }
    m_lastMix = q;
    m_lastLegend = legend;
    bool first = !m_view->image();
    m_view->setImage(calib, DisplayParams{}, !first);
    m_view->setRgbOverride(q);
    m_view->setLegend(legend);
    updateProfile();  // the profile follows the elements in the mix
}

// ---------------------------------------------------------------- spectra
void SpectrumImageTab::computeAreaSpectrum() {
    if (m_areaRoi.isNull()) {
        m_area.clear();
        updateSpectrumPlot();
        updateQuantTable();
        return;
    }
    if (m_areaWatcher.isRunning()) {
        m_areaPending = true;
        return;
    }
    EdsPtr eds = m_eds;
    QRect roi = m_areaRoi;
    int f0 = m_f0->value() - 1, f1 = m_f1->value() - 1;
    m_areaWatcher.setFuture(QtConcurrent::run([eds, roi, f0, f1] { return SI::spectrum(*eds, f0, f1, roi); }));
}

void SpectrumImageTab::updateSpectrumPlot() {
    std::vector<XYPlot::Series> s;
    auto axis = [&](const std::vector<double>& c) {
        std::vector<double> x(c.size());
        for (size_t i = 0; i < x.size(); ++i) x[i] = m_eds->offset + m_eds->dispersion * double(i);
        return x;
    };
    bool hadData = !m_spec->series().empty();
    if (!m_sum.empty()) {
        if (!m_area.empty()) {
            // scale the full spectrum to the area's total for shape comparison
            double ta = 0, tf = 0;
            for (double v : m_area) ta += v;
            for (double v : m_sum) tf += v;
            std::vector<double> scaled = m_sum;
            if (tf > 0) for (auto& v : scaled) v *= ta / tf;
            s.push_back({axis(m_area), m_area, QColor(40, 220, 90), "Spectrum from area", true});
            s.push_back({axis(scaled), scaled, QColor(140, 150, 170, 200), "Whole map (scaled)", false});
        } else {
            s.push_back({axis(m_sum), m_sum, Theme::accent(), "Whole map", true});
        }
    }
    m_spec->setSeries(std::move(s));
    updateQuantTable();
    if (!hadData) m_spec->setXRange(0, std::min(20.0, m_eds->offset + m_eds->dispersion * m_eds->channels));
    std::vector<std::pair<int, QColor>> els;
    for (auto& t : m_tiles) if (t.isElement) els.push_back({t.z, t.color});
    m_spec->setMarkers(elementMarkers(els));
}

void SpectrumImageTab::quantWhole() {
    std::vector<int> zs;
    std::vector<QString> lines;
    for (auto& t : m_tiles) if (t.isElement) { zs.push_back(t.z); lines.push_back(t.line); }
    m_qWhole = m_sum.empty() ? EdsQuant::Output{} : EdsQuant::quantify(m_sum, m_eds->dispersion, m_eds->offset, zs, m_qs, lines);
}

void SpectrumImageTab::setQuantSettings(const EdsQuant::Settings& s) {
    bool remap = std::fabs(s.window - m_qs.window) > 1e-9;
    m_qs = s;
    if (remap) { scheduleMaps(); return; }
    quantWhole();
    for (auto& t : m_tiles) if (t.isElement) t.levelsSet = m_mode == Counts;
    applyMode();
    updateSpectrumPlot();
}

void SpectrumImageTab::updateQuantTable() {
    const std::vector<double>& spec = m_area.empty() ? m_sum : m_area;
    std::vector<const Tile*> els;
    std::vector<int> zs;
    std::vector<QString> lines;
    for (auto& t : m_tiles) if (t.isElement) { els.push_back(&t); zs.push_back(t.z); lines.push_back(t.line); }
    const bool firstFill = m_quant->rowCount() == 0;
    m_quant->setRowCount(int(els.size()));
    if (spec.empty()) return;
    EdsQuant::Output q = m_area.empty() ? m_qWhole : EdsQuant::quantify(spec, m_eds->dispersion, m_eds->offset, zs, m_qs, lines);
    const auto ovl = EdsQuant::overlaps(zs, lines, spectrumMaxKeV());
    for (size_t k = 0; k < els.size(); ++k) {
        const EdsQuant::Result* r = nullptr;
        for (auto& x : q.results) if (x.z == els[k]->z) r = &x;
        auto cell = [&](int col, const QString& v, QColor fg = Theme::text()) {
            auto* it = new QTableWidgetItem(v);
            it->setForeground(fg);
            it->setTextAlignment(col <= 1 ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignRight | Qt::AlignVCenter);
            m_quant->setItem(int(k), col, it);
        };
        cell(0, Xray::symbol(els[k]->z), els[k]->color);
        QString line = r && r->line.size() == 1 ? r->line + " family" : Xray::pretty(els[k]->line);
        QStringList hit;
        for (const auto& o : ovl) if (o.z == els[k]->z) hit << EdsQuant::describe(o);
        cell(1, QString("%1  %2 keV%3").arg(line).arg(els[k]->energy, 0, 'f', 3).arg(hit.isEmpty() ? QString() : QString("  ⚠")),
             hit.isEmpty() ? Theme::text() : QColor(255, 179, 71));
        if (!hit.isEmpty())
            m_quant->item(int(k), 1)->setToolTip("Possible X-ray line overlap:\n" + hit.join("\n") +
                                                 "\nRight-click the element in the periodic table to choose another line, or use the optimized fit.");
        cell(2, r ? QString::number(r->net, 'f', 0) : "—");
        cell(3, r ? QString::number(r->wt, 'f', 2) : "—");
        cell(4, r ? QString::number(r->at, 'f', 2) : "—");
        cell(5, r ? QString::number(r->atErr, 'f', 2) : "—");
    }
    double total = 0;
    for (double v : spec) total += v;
    QStringList how{EdsQuant::bgModelNames()[m_qs.bgModel] + (m_qs.bgModel == 0 ? QString(" (order %1)").arg(m_qs.bgOrder) : QString()),
                    m_qs.fit ? "optimized fit" : QString("windows %1×FWHM").arg(m_qs.window),
                    EdsQuant::xsModelNames()[m_qs.xsModel],
                    m_qs.absorption ? QString("absorption corr. %1 nm, ρ %2 g/cm³").arg(m_qs.thicknessNm).arg(q.density, 0, 'f', 2) : "no absorption corr."};
    if (firstFill) Theme::autofitColumns(m_quant);  // after that, keep the user's column widths
    m_quantNote->setText(EdsQuant::noteHtml(QString("%1 — %2 counts · %3. ± = 2σ counting error. Standardless, semi-quantitative.")
                             .arg(m_area.empty() ? "Whole map" : QString("Area %1 × %2 px").arg(m_areaRoi.width()).arg(m_areaRoi.height()))
                             .arg(total, 0, 'f', 0).arg(how.join(" · ")), ovl, m_qs.fit));
    // background / fit curves on the spectrum
    std::vector<XYPlot::Series> ser = m_spec->series();
    ser.erase(std::remove_if(ser.begin(), ser.end(), [](const XYPlot::Series& x) { return x.label == "Background" || x.label == "Fit"; }), ser.end());
    std::vector<double> xs(spec.size());
    for (size_t i = 0; i < xs.size(); ++i) xs[i] = m_eds->offset + m_eds->dispersion * double(i);
    if (!q.background.empty()) ser.push_back({xs, q.background, QColor(255, 197, 51), "Background", false});
    if (!q.fit.empty()) ser.push_back({xs, q.fit, QColor(255, 110, 60), "Fit", false});
    m_spec->setSeries(std::move(ser));
}

void SpectrumImageTab::updateProfile() {
    QLineF l = m_view->lineSel();
    if (l.isNull() || l.length() < 1) {
        m_profile->setSeries({});
        return;
    }
    std::vector<XYPlot::Series> s;
    double len = l.length();
    QString unit = "px";
    double f = 1;
    if (m_eds->scaleX > 0) {
        auto sc = Units::length(std::hypot(l.dx() * m_eds->scaleX, l.dy() * m_eds->scaleY));
        unit = sc.unit;
        f = sc.value / len;
    }
    // Only the elements currently switched on in the colour mix.
    for (const Tile& t : m_tiles) {
        if (!t.isElement || !t.inMix || !t.shown) continue;
        auto y = Proc::lineProfile(*t.shown, l.x1(), l.y1(), l.x2(), l.y2(), m_profWidth->value());
        std::vector<double> x(y.size());
        for (size_t i = 0; i < x.size(); ++i) x[i] = len * double(i) / std::max<size_t>(1, x.size() - 1) * f;
        s.push_back({std::move(x), std::move(y), t.color, Xray::symbol(t.z), false});
    }
    m_profile->setLabels("Position (" + unit + ")", modeUnit());
    m_profile->setSeries(std::move(s), true);
}

// ---------------------------------------------------------------- export
void SpectrumImageTab::exportMenu() {
    QMenu m;
    m.addAction("Colour mix as PNG (native resolution, scale bar, legend)…", this, [this] {
        QString path = QFileDialog::getSaveFileName(this, "Export colour mix", "colormix.png", "PNG (*.png)");
        if (path.isEmpty()) return;
        const int W = m_eds->width, H = m_eds->height;
        // compose at native resolution, upscale small maps for legibility
        int scale = std::max(1, 1024 / std::max(W, H));
        QImage base(W, H, QImage::Format_RGB32);
        base.fill(Qt::black);
        std::vector<float> acc(size_t(W) * H * 3, 0.f), vsum(size_t(W) * H, 0.f), vmax(size_t(W) * H, 0.f);
        QStringList names;
        QList<QColor> cols;
        for (const Tile& t : m_tiles) {
            if (!t.inMix || !t.shown) continue;
            const double lo = t.disp.vmin, k = 1.0 / std::max(1e-30, t.disp.vmax - t.disp.vmin), ig = 1.0 / std::max(0.05, t.disp.gamma);
            QColor c = t.isElement ? t.color : QColor(Qt::white);
            for (size_t i = 0; i < size_t(W) * H; ++i) {
                float v = float(std::pow(std::clamp((t.shown->px[i] - lo) * k, 0.0, 1.0), ig));
                float v2 = v * v;
                acc[i * 3] += v2 * c.redF();
                acc[i * 3 + 1] += v2 * c.greenF();
                acc[i * 3 + 2] += v2 * c.blueF();
                vsum[i] += v2;
                vmax[i] = std::max(vmax[i], v);
            }
            names << (t.isElement ? Xray::symbol(t.z) : t.raw->title);
            cols << c;
        }
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                size_t p = size_t(y) * W + x, i = p * 3;
                float kk = vsum[p] > 0 ? vmax[p] / vsum[p] : 0.f;
                base.setPixel(x, y, qRgb(int(255 * std::min(1.f, acc[i] * kk)), int(255 * std::min(1.f, acc[i + 1] * kk)), int(255 * std::min(1.f, acc[i + 2] * kk))));
            }
        QImage out = base.scaled(W * scale, H * scale, Qt::IgnoreAspectRatio, Qt::FastTransformation);
        QPainter p(&out);
        ImageData cal;
        cal.width = W;
        cal.height = H;
        cal.scaleX = m_eds->scaleX;
        cal.scaleY = m_eds->scaleY;
        Render::scaleBar(p, QRectF(0, 0, out.width(), out.height()), cal, scale, ImageView::s_scaleSize, ImageView::s_scaleCorner, ImageView::s_scaleFrac, ImageView::s_scaleText);
        QFont f("Roboto Condensed");
        f.setPixelSize(std::max(14, out.height() / 30));
        f.setBold(true);
        p.setFont(f);
        QFontMetrics fm(f);
        int x = 8;
        for (int i = 0; i < names.size(); ++i) {
            int w = fm.horizontalAdvance(names[i]) + 12;
            QRect chip(x, 8, w, fm.height() + 4);
            p.setPen(QPen(QColor(255, 255, 255, 200), 1));
            p.setBrush(cols[i]);
            p.drawRoundedRect(chip, 4, 4);
            p.setPen(cols[i].lightness() > 150 ? Qt::black : Qt::white);
            p.drawText(chip, Qt::AlignCenter, names[i]);
            x += w + 4;
        }
        p.end();
        out.save(path);
        emit status("Saved " + path);
    });
    m.addAction("Selected map as 32-bit TIFF…", this, [this] {
        auto img = selectedImage();
        if (!img) return;
        QString path = QFileDialog::getSaveFileName(this, "Export map", img->title.section(' ', 0, 0) + ".tif", "TIFF (*.tif)");
        if (path.isEmpty()) return;
        QString err;
        Export::tiffFloat(path, *img, &err);
    });
    m.addAction("Spectrum as CSV…", this, [this] {
        QString path = QFileDialog::getSaveFileName(this, "Export spectrum", m_area.empty() ? "spectrum_whole.csv" : "spectrum_area.csv", "CSV (*.csv)");
        if (path.isEmpty()) return;
        SpectrumData sd;
        sd.counts = m_area.empty() ? m_sum : m_area;
        sd.dispersion = m_eds->dispersion;
        sd.offset = m_eds->offset;
        QString err;
        Export::spectrumCsv(path, sd, &err);
    });
    m.addAction("Quantification table as CSV…", this, [this] {
        QString path = QFileDialog::getSaveFileName(this, "Export quantification", "quantification.csv", "CSV (*.csv)");
        if (path.isEmpty()) return;
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return;
        QTextStream o(&f);
        o << "element,line,net_counts,wt_pct,at_pct,at_pct_2sigma\n";
        for (int r = 0; r < m_quant->rowCount(); ++r) {
            QStringList row;
            for (int c = 0; c < 6; ++c) row << (m_quant->item(r, c) ? m_quant->item(r, c)->text().section("  ", 0, 0) : QString());
            o << row.join(",") << "\n";
        }
    });
    m.addAction("Composition profile as CSV…", this, [this] {
        const auto& s = m_profile->series();
        if (s.empty()) return;
        QString path = QFileDialog::getSaveFileName(this, "Export profile", "profile.csv", "CSV (*.csv)");
        if (path.isEmpty()) return;
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return;
        QTextStream o(&f);
        o << "position";
        for (auto& x : s) o << "," << x.label;
        o << "\n";
        for (size_t i = 0; i < s[0].x.size(); ++i) {
            o << s[0].x[i];
            for (auto& x : s) o << "," << (i < x.y.size() ? x.y[i] : 0);
            o << "\n";
        }
    });
    m.exec(QCursor::pos());
}

QList<Figure::Panel> SpectrumImageTab::figurePanels() const {
    QList<Figure::Panel> out;
    Figure::Panel mix;
    mix.image = m_lastMix;
    mix.scaleX = m_eds->scaleX;
    mix.title = "EDX colour mix";
    mix.chips = m_lastLegend;
    out << mix;
    for (const Tile& t : m_tiles) {
        if (!t.isElement || !t.shown || !t.inMix) continue;
        Figure::Panel p;
        p.image = tintedImage(*t.shown, t.disp, t.color, false);
        p.scaleX = m_eds->scaleX;
        p.title = QString("%1 %2").arg(Xray::symbol(t.z), Xray::pretty(t.line));
        p.cb.kind = Figure::ColorBar::Lut;
        p.cb.ramp = t.color;
        p.cb.vmin = t.disp.vmin;
        p.cb.vmax = t.disp.vmax;
        p.cb.label = modeUnit();
        out << p;
    }
    return out;
}

QList<ImagePtr> SpectrumImageTab::rawImages() const {
    QList<ImagePtr> r;
    for (const Tile& t : m_tiles) if (t.isElement && t.shown) r << t.shown;
    return r;
}

SpectrumPtr SpectrumImageTab::currentSpectrum() const {
    auto sp = std::make_shared<SpectrumData>();
    sp->counts = m_area.empty() ? m_sum : m_area;
    sp->dispersion = m_eds->dispersion;
    sp->offset = m_eds->offset;
    sp->title = m_area.empty() ? "EDX spectrum (whole map)" : QString("EDX spectrum (area %1x%2 px)").arg(m_areaRoi.width()).arg(m_areaRoi.height());
    sp->source = m_source;
    sp->meta = m_eds->meta;
    return sp;
}

QList<Figure::SpectrumMarker> SpectrumImageTab::markers() const {
    QList<Figure::SpectrumMarker> m;
    for (const Tile& t : m_tiles)
        if (t.isElement)
            for (auto& l : Xray::lines(t.z, 0.1))
                if (l.energy > 0.1 && l.energy < 20) m << Figure::SpectrumMarker{l.energy, Xray::symbol(t.z) + "-" + Xray::pretty(l.name), t.color};
    return m;
}
