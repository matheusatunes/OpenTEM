#include "FourDTab.h"
#include "ImageView.h"
#include "Theme.h"
#include "core/Colormaps.h"
#include "core/Processing.h"
#include "io/CifLibrary.h"
#include "io/PhaseLabel.h"
#include "core/Palettes.h"
#include "ui/PaletteMenu.h"
#include <QColorDialog>
#include <QRegularExpression>
#include <QUrl>
#include <QDesktopServices>
#include <QInputDialog>
#include <QStyledItemDelegate>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QTextStream>
#include <QThread>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <cmath>

namespace {
// Map panel frame. The active-panel highlight is painted here (update() only): changing a style sheet
// re-polishes and can re-lay out the GL view inside it, which on the NVIDIA X driver crashed the X server
// when done from a mouse handler.
class PanelFrame : public QFrame {
public:
    bool active = false;
    void setActive(bool on) {
        if (on == active) return;
        active = on;
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override {
        if (!active) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(Theme::accent(), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75), 4, 4);
    }
};

QDoubleSpinBox* dspin(double lo, double hi, double v, int dec, double step, const QString& suffix = QString()) {
    auto* s = new QDoubleSpinBox;
    s->setRange(lo, hi);
    s->setDecimals(dec);
    s->setSingleStep(step);
    s->setValue(v);
    if (!suffix.isEmpty()) s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    s->setMinimumWidth(56);
    s->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);  // never wider than the panel
    return s;
}
QSpinBox* ispin(int lo, int hi, int v, const QString& suffix = QString()) {
    auto* s = new QSpinBox;
    s->setRange(lo, hi);
    s->setValue(v);
    if (!suffix.isEmpty()) s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    s->setMinimumWidth(48);
    s->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    return s;
}
QLabel* hint(const QString& t) {
    auto* l = new QLabel(t);
    l->setWordWrap(true);
    l->setStyleSheet(Theme::css("color:#8a98ad; font-size:9pt"));
    return l;
}
const QColor kPhaseColors[] = {QColor(230, 80, 60),  QColor(60, 160, 240), QColor(90, 205, 90),  QColor(240, 195, 40),
                               QColor(190, 95, 230), QColor(40, 210, 200), QColor(240, 130, 190), QColor(160, 160, 160)};
double median(std::vector<float> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}
// Vertical colour bar with values at the right edge of `vis` (on a dark plate).
void drawColourBar(QPainter& p, const QRectF& vis, const DisplayParams& d, const QString& unit, bool diverging) {
    if (vis.width() < 80 || vis.height() < 80) return;
    const unsigned char* lut = Colormaps::table(d.colormap);
    QFont f("Roboto Condensed");
    f.setPixelSize(std::max(9, int(std::min(vis.width(), vis.height()) * 0.032)));
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setFont(f);
    const QFontMetricsF fm(f);
    auto txt = [](double v) {
        const double a = std::abs(v);
        return QString::number(v, 'f', a >= 100 ? 0 : a >= 10 ? 1 : a >= 1 ? 2 : 3);
    };
    const QString hi = txt(d.vmax), lo = txt(d.vmin), mid = txt(0.5 * (d.vmin + d.vmax));
    const double barW = std::max(10.0, f.pixelSize() * 0.9), barH = vis.height() * 0.42;
    const double labW = std::max({fm.horizontalAdvance(hi), fm.horizontalAdvance(lo), fm.horizontalAdvance(mid), fm.horizontalAdvance(unit)});
    const double margin = f.pixelSize() * 0.7;
    const QRectF bar(vis.right() - margin - labW - 6 - barW, vis.top() + margin + fm.height() * 1.2, barW, barH);
    const QRectF plate = QRectF(bar.left() - 6, bar.top() - fm.height() * 1.2 - 4, barW + labW + 18, barH + fm.height() * 1.2 + fm.height() * 0.5 + 10);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 150));
    p.drawRoundedRect(plate, 4, 4);
    for (int y = 0; y < int(barH); ++y) {
        const double t = 1.0 - (y + 0.5) / barH;  // top = vmax
        const double g = std::pow(std::clamp(t, 0.0, 1.0), d.gamma > 0 ? d.gamma : 1.0);
        const int k = std::clamp(int(g * 255), 0, 255);
        p.setPen(QColor(lut[3 * k], lut[3 * k + 1], lut[3 * k + 2]));
        p.drawLine(QPointF(bar.left(), bar.top() + y), QPointF(bar.right(), bar.top() + y));
    }
    p.setPen(QColor(230, 230, 230));
    p.setBrush(Qt::NoBrush);
    p.drawRect(bar);
    const double tx = bar.right() + 5;
    p.drawText(QPointF(tx, bar.top() + fm.ascent() * 0.8), hi);
    p.drawText(QPointF(tx, bar.bottom()), lo);
    p.drawText(QPointF(tx, bar.center().y() + fm.ascent() * 0.4), diverging ? txt(0.5 * (d.vmin + d.vmax)) : mid);
    p.drawText(QPointF(bar.left(), bar.top() - 5), unit);
    p.restore();
}

// ---- shared legend style (screen overlays and saved maps)
QFont legendFont(const QRectF& area) {
    QFont f("Roboto Condensed");
    f.setPixelSize(std::max(11, int(std::min(area.width(), area.height()) * 0.028)));
    return f;
}
void drawPlate(QPainter& p, const QRectF& r) {
    p.setPen(QPen(QColor(255, 255, 255, 40), 1));
    p.setBrush(QColor(14, 20, 28, 215));
    p.drawRoundedRect(r, 6, 6);
}
void drawSwatch(QPainter& p, const QRectF& r, const QColor& c, bool hollow) {
    p.setBrush(c);
    p.setPen(hollow ? QPen(QColor(150, 166, 190), 1, Qt::DashLine) : QPen(QColor(255, 255, 255, 110), 1));
    p.drawRoundedRect(r, 3, 3);
}
QString pctText(double v) { return QString::number(v, 'f', 1) + " %"; }
// Analysed region: dim everything outside it and outline it.
void dimOutside(QPainter& p, const QTransform& T, const QRectF& vis, const QRect& roi) {
    if (roi.isEmpty()) return;
    const QRectF r = T.mapRect(QRectF(roi));
    QPainterPath path;
    path.addRect(vis);
    QPainterPath inner;
    inner.addRect(r);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(8, 12, 18, 175));
    p.drawPath(path.subtracted(inner));
    p.setPen(QPen(Theme::accent(), 1.5, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r);
    p.restore();
}
// "PHASES" header, then swatch · label · right-aligned area fraction; top-right of `area`.
void drawPhaseLegend(QPainter& p, const QRectF& area, const std::vector<FourDTab::LegendRow>& rows) {
    if (rows.empty()) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    QFont f = legendFont(area), ft = f, fh = f;
    f.setWeight(QFont::Medium);
    ft.setPixelSize(std::max(9, int(f.pixelSize() * 0.78)));
    ft.setCapitalization(QFont::AllUppercase);
    ft.setLetterSpacing(QFont::PercentageSpacing, 112);
    fh.setItalic(true);
    const QFontMetricsF fm(f), fmt(ft);
    double lw = 0, pw = 0;
    for (const auto& r : rows) lw = std::max(lw, fm.horizontalAdvance(r.label)), pw = std::max(pw, fm.horizontalAdvance(pctText(r.pct)));
    const double sw = f.pixelSize() * 0.9, pad = f.pixelSize() * 0.65, lh = fm.height() * 1.3, margin = f.pixelSize() * 0.6;
    const double W = pad + sw + pad * 0.7 + lw + pad * 1.6 + pw + pad, H = pad + fmt.height() * 1.35 + rows.size() * lh + pad * 0.4;
    const QRectF box(area.right() - W - margin, area.top() + margin, W, H);
    drawPlate(p, box);
    p.setFont(ft);
    p.setPen(QColor(150, 166, 190));
    p.drawText(QPointF(box.left() + pad, box.top() + pad + fmt.ascent()), "Phases");
    double y = box.top() + pad + fmt.height() * 1.35;
    for (const auto& r : rows) {
        drawSwatch(p, QRectF(box.left() + pad, y + (lh - sw) / 2, sw, sw), r.color, r.hollow);
        const double base = y + (lh + fm.ascent() - fm.descent()) / 2;
        p.setFont(r.hollow ? fh : f);
        p.setPen(r.hollow ? QColor(150, 166, 190) : QColor(232, 238, 246));
        p.drawText(QPointF(box.left() + pad + sw + pad * 0.7, base), r.label);
        p.setPen(QColor(170, 184, 204));
        const QString t = pctText(r.pct);
        p.drawText(QPointF(box.right() - pad - fm.horizontalAdvance(t), base), t);
        y += lh;
    }
    p.restore();
}
// Titled plate with the IPF colour key, top-right.
void drawIpfLegend(QPainter& p, const QRectF& area, const QImage& key, const QString& title) {
    if (key.isNull()) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    QFont ft = legendFont(area);
    ft.setPixelSize(std::max(9, int(ft.pixelSize() * 0.78)));
    ft.setCapitalization(QFont::AllUppercase);
    ft.setLetterSpacing(QFont::PercentageSpacing, 112);
    QFont fl = legendFont(area);
    fl.setWeight(QFont::Medium);
    const QFontMetricsF fmt(ft), fml(fl);
    const double pad = fl.pixelSize() * 0.65, margin = fl.pixelSize() * 0.6;
    const double W = std::max<double>({double(key.width()), fmt.horizontalAdvance("Beam direction"), fml.horizontalAdvance(title)}) + 2 * pad;
    const QRectF box(area.right() - W - margin, area.top() + margin, W, pad + fmt.height() + fml.height() * 1.15 + key.height() + pad);
    drawPlate(p, box);
    p.setFont(ft);
    p.setPen(QColor(150, 166, 190));
    p.drawText(QPointF(box.left() + pad, box.top() + pad + fmt.ascent()), "Beam direction");
    p.setFont(fl);
    p.setPen(QColor(232, 238, 246));
    p.drawText(QPointF(box.left() + pad, box.top() + pad + fmt.height() + fml.ascent()), title);
    p.drawImage(QPointF(box.left() + (box.width() - key.width()) / 2, box.top() + pad + fmt.height() + fml.height() * 1.15), key);
    p.restore();
}
// Phase found on a pattern: swatch · label · zone · score, top-left.
void drawMatchLabel(QPainter& p, const QRectF& area, const QColor& c, const QString& label, const QString& rest) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    QFont f = legendFont(area), fr = f;
    f.setWeight(QFont::Medium);
    const QFontMetricsF fm(f), fr2(fr);
    const double sw = f.pixelSize() * 0.9, pad = f.pixelSize() * 0.6, margin = f.pixelSize() * 0.6;
    const double W = pad + sw + pad * 0.7 + fm.horizontalAdvance(label) + pad + fr2.horizontalAdvance(rest) + pad;
    const QRectF box(area.left() + margin, area.top() + margin, W, fm.height() + 2 * pad * 0.8);
    drawPlate(p, box);
    drawSwatch(p, QRectF(box.left() + pad, box.center().y() - sw / 2, sw, sw), c, false);
    const double base = box.center().y() + (fm.ascent() - fm.descent()) / 2;
    p.setFont(f);
    p.setPen(QColor(232, 238, 246));
    const double x = box.left() + pad + sw + pad * 0.7;
    p.drawText(QPointF(x, base), label);
    p.setFont(fr);
    p.setPen(QColor(170, 184, 204));
    p.drawText(QPointF(x + fm.horizontalAdvance(label) + pad, base), rest);
    p.restore();
}

// Phase list rows: check box · colour swatch · label (line 1) · space group, cell, source (line 2, grey).
class PhaseDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex&) const override {
        return {200, int(QFontMetrics(o.font).height() * 2.6)};
    }
    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& idx) const override {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, idx);
        const QWidget* w = opt.widget;
        QStyle* st = w ? w->style() : QApplication::style();
        const QString label = opt.text;
        opt.text.clear();
        opt.icon = QIcon();
        st->drawControl(QStyle::CE_ItemViewItem, &opt, p, w);  // background, selection, check box
        const QRect cr = st->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &opt, w);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QFontMetrics fm(opt.font);
        const int line = fm.height();
        const double sw = line * 0.8;
        const double x0 = cr.right() + 8;
        const double top = opt.rect.top() + (opt.rect.height() - 2.15 * line) / 2;
        drawSwatch(*p, QRectF(x0, top + (line - sw) / 2, sw, sw), idx.data(Qt::UserRole + 2).value<QColor>(), false);
        QFont fb = opt.font;
        fb.setWeight(QFont::DemiBold);
        p->setFont(fb);
        p->setPen(opt.palette.color(QPalette::Text));
        const double tx = x0 + sw + 7;
        p->drawText(QRectF(tx, top, opt.rect.right() - tx - 4, line), Qt::AlignVCenter | Qt::AlignLeft, label);
        QFont fs = opt.font;
        fs.setPointSizeF(std::max(7.0, fs.pointSizeF() * 0.85));
        p->setFont(fs);
        p->setPen(QColor(138, 152, 173));
        const QString sub = QFontMetrics(fs).elidedText(idx.data(Qt::UserRole + 1).toString(), Qt::ElideRight, int(opt.rect.right() - tx - 4));
        p->drawText(QRectF(tx, top + line * 1.1, opt.rect.right() - tx - 4, line), Qt::AlignVCenter | Qt::AlignLeft, sub);
        p->restore();
    }
};

QString safe(QString s) {
    s.replace(QChar(0x03B5), "e");  // ε
    s.replace(QRegularExpression("[^A-Za-z0-9_.+-]+"), "_");
    return s;
}
}  // namespace

// ================================================================= construction
FourDTab::FourDTab(std::shared_ptr<FourD::Dataset> ds, QWidget* parent) : QWidget(parent), m_ds(std::move(ds)) {
    m_watch = new QFutureWatcher<void>(this);
    connect(m_watch, &QFutureWatcher<void>::finished, this, [this] {
        m_progTimer.stop();
        auto done = std::move(m_jobDone);
        m_jobDone = nullptr;
        const bool cancelled = m_job && m_job->cancel;
        setBusy(false);
        if (!cancelled && done) done();
    });
    m_vWatch = new QFutureWatcher<void>(this);
    connect(m_vWatch, &QFutureWatcher<void>::finished, this, [this] {
        m_vRunning = false;
        if (m_vJob && !m_vJob->cancel && m_vOut) {
            m_vimg = *m_vOut;
            if (m_fixDrop->isChecked() && m_dropFrac > 0) FourD::fillMasked(m_vimg, m_dropout, m_ds->scanW, m_ds->scanH);
            QString name, detail;
            virtualName(&name, &detail);
            const bool select = m_maps.empty() || m_maps[size_t(m_mapIdx)].name.startsWith("Virtual") || m_maps[size_t(m_mapIdx)].name == "Total intensity";
            Map vm = grayMap(name, m_vimg, "counts", 0.3, 99.7);
            vm.detail = detail;
            vm.img->title = detail.isEmpty() ? name : name + " — " + detail;
            setMap(vm, select);
        }
        if (m_vPending) {
            m_vPending = false;
            requestVirtual();
        }
    });
    m_vTimer.setSingleShot(true);
    m_vTimer.setInterval(120);
    connect(&m_vTimer, &QTimer::timeout, this, &FourDTab::requestVirtual);
    m_panelTimer.setSingleShot(true);
    m_panelTimer.setInterval(150);  // well after the popup has closed and released the pointer grab
    connect(&m_panelTimer, &QTimer::timeout, this, [this] { setPanelCount(m_pendingPanels); });
    m_progTimer.setInterval(100);
    connect(&m_progTimer, &QTimer::timeout, this, [this] {
        if (m_job) m_progress->setValue(int(1000 * m_job->progress));
    });
    m_dpDisp.gamma = 0.4;

    // each scan line recorded twice (seen in ScanDpa exports): use the first copy
    m_repeatedW = FourD::detectRepeatedLines(*m_ds);
    if (m_repeatedW) m_ds->setLayout(m_repeatedW, m_ds->scanH, m_ds->scanW);
    buildUi();
    startStats();
}

FourDTab::~FourDTab() {
    if (m_job) m_job->cancel = true;
    if (m_vJob) m_vJob->cancel = true;
    m_watch->waitForFinished();
    m_vWatch->waitForFinished();
}

QList<ImageView*> FourDTab::views() const {
    QList<ImageView*> v;
    for (const auto& p : m_panels) v << p.view;
    v << m_dp;
    return v;
}

void FourDTab::fixSyncGroups() {
    for (auto& p : m_panels) p.view->setSyncGroup(m_mapSync);
    m_dp->setSyncGroup(nullptr);
}

void FourDTab::buildUi() {
    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto* split = new QSplitter(Qt::Horizontal);
    root->addWidget(split, 1);

    // real space
    auto* left = new QWidget;
    auto* ll = new QVBoxLayout(left);
    ll->setContentsMargins(4, 4, 4, 4);
    auto* lh = new QHBoxLayout;
    lh->addWidget(new QLabel("Maps:"));
    m_layoutCombo = new QComboBox;
    m_layoutCombo->addItems({"1 map", "2 maps", "3 maps", "4 maps (2×2)", "6 maps (3×2)"});
    m_layoutCombo->setToolTip("Show several maps side by side (each panel has its own map list). Panels zoom and pan together;\n"
                              "click a position in any panel. The active panel (highlighted) is the one Display Settings and Save act on.");
    lh->addWidget(m_layoutCombo);
    lh->addStretch();
    m_regionTool = new QCheckBox("Draw region");
    m_regionTool->setToolTip("Drag a rectangle on the map: mean pattern of the region, strain reference region.\n"
                             "Untick to click positions again.");
    lh->addWidget(m_regionTool);
    m_regionOnly = new QCheckBox("Analyse region only");
    m_regionOnly->setToolTip("Strain and phase / orientation maps are computed only inside the drawn region\n"
                             "(faster; phase fractions refer to the region). Outside is dimmed.");
    lh->addWidget(m_regionOnly);
    ll->addLayout(lh);
    m_mapSync = new QObject(this);
    auto* gridHost = new QWidget;
    m_grid = new QGridLayout(gridHost);
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setSpacing(4);
    for (int i = 0; i < kMaxPanels; ++i) {
        Panel& P = m_panels[i];
        P.box = new PanelFrame;
        P.box->setObjectName("mapPanel");
        auto* bl = new QVBoxLayout(P.box);
        bl->setContentsMargins(3, 3, 3, 3);
        bl->setSpacing(2);
        auto* hr = new QHBoxLayout;
        P.combo = new QComboBox;
        P.combo->setMinimumContentsLength(14);
        P.combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        P.combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        P.detail = new QLabel;
        P.detail->setStyleSheet(Theme::css("color:#8a98ad; font-size:9pt"));
        P.detail->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        hr->addWidget(P.combo, 2);
        hr->addWidget(P.detail, 1);
        bl->addLayout(hr);
        P.view = new ImageView;
        P.view->setOfferSaed(false);
        P.view->setPickMode(true);
        P.view->setSyncGroup(m_mapSync);
        bl->addWidget(P.view, 1);
        P.box->setVisible(i == 0);
        if (i == 0) m_grid->addWidget(P.box, 0, 0);
        connect(P.combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, i](int k) {
            if (k < 0 || k >= int(m_maps.size()) || k == m_panels[i].map) return;
            m_panels[i].map = k;
            if (i == m_active) m_mapIdx = k;
            renderPanel(i);
            if (i == m_active) {
                updateInfo();
                emit selectionChanged();
            }
        });
        // queued: never touch other GL views / layouts inside a mouse handler (NVIDIA X crash)
        connect(P.view, &ImageView::clicked, this, [this, i](const QPointF& p, Qt::KeyboardModifiers) {
            const int x = int(std::floor(p.x())), y = int(std::floor(p.y()));
            QMetaObject::invokeMethod(this, [this, i, x, y] {
                setActivePanel(i);
                selectPosition(x, y);
            }, Qt::QueuedConnection);
        });
        connect(P.view, &ImageView::activated, this, [this, i] {
            QMetaObject::invokeMethod(this, [this, i] {
                const bool changed = m_focusDp || i != m_active;
                m_focusDp = false;
                setActivePanel(i);
                if (changed) emit selectionChanged();
            }, Qt::QueuedConnection);
        });
        connect(P.view, &ImageView::roiCommitted, this, [this](const QRect& r) {
            m_region = r.intersected(QRect(0, 0, m_ds->scanW, m_ds->scanH));
            m_regionMean.clear();
            if (m_region.isEmpty()) return;
            if (m_refRegion) m_refRegion->setChecked(true);
            for (const auto& q : m_panels) q.view->setRoi(QRectF(m_region));  // same rectangle on every panel
            if (m_dpShow->currentIndex() == ShowRegion) refreshDp();
            else m_dpShow->setCurrentIndex(ShowRegion);
            if (!m_fits.empty()) updateStrainMaps();
        });
    }
    m_real = m_panels[0].view;
    for (auto& p : m_panels) connect(p.view, &ImageView::cursorInfo, this, &FourDTab::cursorInfo);
    ll->addWidget(gridHost, 1);
    ll->addWidget(hint("Click a position to see its pattern. Right-click for copy / export."));
    split->addWidget(left);

    // diffraction
    auto* mid = new QWidget;
    auto* ml = new QVBoxLayout(mid);
    ml->setContentsMargins(4, 4, 4, 4);
    auto* mh = new QHBoxLayout;
    m_dpTitle = new QLabel("<b>Diffraction</b>");
    mh->addWidget(m_dpTitle);
    mh->addStretch();
    mh->addWidget(new QLabel("Show:"));
    m_dpShow = new QComboBox;
    m_dpShow->addItems({"Mean pattern", "Maximum pattern", "Pattern at selected position", "Mean of drawn region"});
    mh->addWidget(m_dpShow);
    ml->addLayout(mh);
    auto* oh = new QHBoxLayout;
    m_ovDetector = new QCheckBox("Detector");
    m_ovPeaks = new QCheckBox("Peaks");
    m_ovLattice = new QCheckBox("Lattice");
    m_ovSim = new QCheckBox("Simulated");
    m_ovDetector->setChecked(true);
    m_ovPeaks->setChecked(false);
    m_ovLattice->setChecked(true);
    m_ovSim->setChecked(true);
    m_ovSim->setToolTip("Simulated pattern of the phase / orientation found (selected position or mean pattern)");
    for (auto* c : {m_ovDetector, m_ovPeaks, m_ovLattice, m_ovSim}) {
        oh->addWidget(c);
        connect(c, &QCheckBox::toggled, this, &FourDTab::updateDpOverlay);
    }
    oh->addStretch();
    ml->addLayout(oh);
    m_dp = new ImageView;
    m_dp->setPickMode(true);
    connect(m_dp, &ImageView::cursorInfo, this, &FourDTab::cursorInfo);
    ml->addWidget(m_dp, 1);
    m_info = new QLabel;
    m_info->setWordWrap(true);
    m_info->setTextFormat(Qt::RichText);
    m_info->setMinimumHeight(48);
    ml->addWidget(m_info);
    split->addWidget(mid);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 1);

    // controls
    auto* panel = new QWidget;
    auto* pl = new QVBoxLayout(panel);
    pl->setContentsMargins(4, 4, 4, 4);
    pl->addWidget(buildDatasetBox());
    pl->addWidget(buildDetectorBox());
    pl->addWidget(buildPeaksBox());
    pl->addWidget(buildStrainBox());
    pl->addWidget(buildPhaseBox());
    pl->addWidget(buildExportBox());
    pl->addStretch();
    auto* scroll = new QScrollArea;
    scroll->setWidget(panel);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);  // the panel follows the width; nothing is cut off
    scroll->setMinimumWidth(410);
    scroll->setMaximumWidth(460);
    auto* right = new QWidget;
    auto* rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(scroll, 1);
    auto* prow = new QHBoxLayout;
    m_jobLabel = new QLabel;
    m_jobLabel->setStyleSheet(Theme::css("color:#8a98ad; font-size:9pt"));
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->setMaximumHeight(10);
    m_cancel = new QPushButton("Cancel");
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        if (m_job) m_job->cancel = true;
    });
    auto* pcol = new QVBoxLayout;
    pcol->addWidget(m_jobLabel);
    pcol->addWidget(m_progress);
    prow->addLayout(pcol, 1);
    prow->addWidget(m_cancel);
    rl->addLayout(prow);
    root->addWidget(right);
    m_progress->hide();
    m_cancel->hide();

    // signals
    connect(m_layoutCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int k) {
        static const int counts[] = {1, 2, 3, 4, 6};
        const int n = counts[std::clamp(k, 0, 4)];
        // Never show / re-layout GL views inside a menu handler (NVIDIA X crash). A queued call is not
        // enough here: it can still run while the combo popup is closing and the pointer grab is held.
        m_pendingPanels = n;
        m_panelTimer.start();
    });
    connect(m_dpShow, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        if (m_dpShow->currentIndex() != ShowMean) m_showMeanMatch = false;
        refreshDp();
    });
    connect(m_regionTool, &QCheckBox::toggled, this, [this](bool on) {
        for (auto& p : m_panels) {
            p.view->setTool(on ? ImageView::Rect : ImageView::Pan);
            p.view->setPickMode(!on);
        }
    });
    connect(m_dp, &ImageView::clicked, this, &FourDTab::onDpClicked);
    connect(m_dp, &ImageView::activated, this, [this] {
        m_focusDp = true;
        emit selectionChanged();
    });
    m_jobWidgets << m_layW << m_layH << m_layS;
}

QWidget* FourDTab::buildDatasetBox() {
    auto* box = new QGroupBox("Dataset");
    auto* l = new QVBoxLayout(box);
    m_dsInfo = new QLabel;
    m_dsInfo->setWordWrap(true);
    l->addWidget(m_dsInfo);
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel("Scan"));
    m_layW = ispin(1, 65535, m_ds->scanW);
    m_layH = ispin(1, 65535, m_ds->scanH);
    m_layS = ispin(1, 65535, m_ds->rowStride);
    m_layS->setToolTip("Patterns per scan row in the file. Larger than the width: extra patterns of each row are skipped "
                       "(e.g. every line recorded twice → stride = 2 × width).");
    row->addWidget(m_layW, 1);
    row->addWidget(new QLabel("×"));
    row->addWidget(m_layH, 1);
    l->addLayout(row);
    auto* row2 = new QHBoxLayout;
    row2->addWidget(new QLabel("Row stride"));
    row2->addWidget(m_layS, 1);
    auto* apply = new QPushButton("Apply");
    row2->addWidget(apply);
    l->addLayout(row2);
    m_jobWidgets << apply;
    connect(apply, &QPushButton::clicked, this, [this] { applyLayout(m_layW->value(), m_layH->value(), m_layS->value()); });
    m_layoutNote = hint(QString());
    if (m_repeatedW)
        m_layoutNote->setText(QString("<span style='color:#f0c040'>Each scan line appears to be recorded twice in the file (patterns half a row "
                                      "apart are identical): using the first copy, %1 × %2 positions. File layout: %3 × %4.</span>")
                                  .arg(m_ds->scanW).arg(m_ds->scanH).arg(m_ds->headerW).arg(m_ds->headerH));
    m_layoutNote->setVisible(m_repeatedW);
    l->addWidget(m_layoutNote);
    auto* cr = new QHBoxLayout;
    cr->addWidget(new QLabel("Calibration"));
    const double fileCal = m_ds->dpCal;
    const QString calKey = "fourd/cal/" + QFileInfo(m_ds->path).fileName() + "_" + QString::number(QFileInfo(m_ds->path).size());
    const double saved = QSettings().value(calKey, 0.0).toDouble();
    if (saved > 0) m_ds->dpCal = saved;
    else if (m_ds->dpCal <= 0) m_ds->dpCal = 0.01;  // placeholder: the file has none
    m_cal = dspin(1e-5, 1, m_ds->dpCal, 6, 0.0001, " 1/Å per px");
    m_cal->setToolTip(QString("Reciprocal pixel size. From the file: %1. Refine it with a known phase "
                              "(Phase & orientation › Index mean pattern); the value is remembered for this file.")
                          .arg(fileCal > 0 ? QString("%1 1/Å per px").arg(fileCal) : QString("not stored")));
    cr->addWidget(m_cal, 1);
    l->addLayout(cr);
    QString calText;
    if (saved > 0) calText = fileCal > 0 ? QString("Saved calibration for this file (%1 % from the file value %2).").arg(QString::asprintf("%+.1f", 100 * (saved / fileCal - 1))).arg(fileCal)
                                         : QString("Saved calibration for this file.");
    else if (fileCal <= 0) calText = "<span style='color:#f0c040'>The file has no reciprocal calibration: 0.01 is a placeholder. Enter yours "
                                     "(d-spacings, phase matching and the pattern scale bar depend on it).</span>";
    auto* calNote = hint(calText);
    calNote->setVisible(!calText.isEmpty());
    l->addWidget(calNote);
    // scan step (real-space pixel size)
    auto* sr = new QHBoxLayout;
    sr->addWidget(new QLabel("Scan step"));
    const QString stepKey = "fourd/step/" + QFileInfo(m_ds->path).fileName() + "_" + QString::number(QFileInfo(m_ds->path).size());
    const double fileStep = m_ds->scanStepNm;
    const double savedStep = QSettings().value(stepKey, 0.0).toDouble();
    if (savedStep > 0) m_ds->scanStepNm = savedStep;
    auto* step = dspin(0, 100000, m_ds->scanStepNm, 3, 0.1, " nm");
    step->setSpecialValueText("unknown");
    step->setToolTip(QString("Distance between scan positions (map pixel size). From the file: %1. Remembered for this file.")
                         .arg(fileStep > 0 ? QString("%1 nm").arg(fileStep) : QString("not stored")));
    sr->addWidget(step, 1);
    l->addLayout(sr);
    if (fileStep <= 0 && savedStep <= 0)
        l->addWidget(hint("<span style='color:#f0c040'>The file has no scan step: enter it to get scale bars and distances on the maps.</span>"));
    connect(step, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, stepKey](double v) {
        m_ds->scanStepNm = v;
        QSettings().setValue(stepKey, v);
        for (auto& m : m_maps)
            if (m.img) m.img->scaleX = m.img->scaleY = v * 1e-9;
        showCurrentMap();
    });
    // beam energy and precession angle (template simulation); files such as Merlin .mib store neither
    {
        const QString base = QFileInfo(m_ds->path).fileName() + "_" + QString::number(QFileInfo(m_ds->path).size());
        const QString kvKey = "fourd/kv/" + base, precKey = "fourd/prec/" + base;
        const double fileKv = m_ds->energyKeV, filePrec = m_ds->precessionDeg;
        if (QSettings().contains(kvKey)) m_ds->energyKeV = QSettings().value(kvKey).toDouble();
        if (QSettings().contains(precKey)) m_ds->precessionDeg = QSettings().value(precKey).toDouble();
        auto* er = new QHBoxLayout;
        er->addWidget(new QLabel("Beam energy"));
        auto* kv = dspin(20, 1000, m_ds->energyKeV > 0 ? m_ds->energyKeV : 200, 0, 10, " kV");
        kv->setToolTip(QString("Electron energy for the simulated patterns (wavelength). From the file: %1. Remembered for this file.")
                           .arg(fileKv > 0 ? QString("%1 kV").arg(fileKv) : QString("not stored (200 kV assumed)")));
        er->addWidget(kv, 1);
        er->addWidget(new QLabel("Precession"));
        auto* prec = dspin(0, 5, m_ds->precessionDeg, 2, 0.1, "°");
        prec->setSpecialValueText("off");
        prec->setToolTip(QString("Precession angle: reflections are excited up to |g|·tan(angle) away from the Ewald sphere, so precessed\n"
                                 "patterns have more spots. From the file: %1. Remembered for this file.")
                             .arg(filePrec > 0 ? QString("%1°").arg(filePrec) : QString("not stored")));
        er->addWidget(prec, 1);
        l->addLayout(er);
        if (fileKv <= 0 && filePrec <= 0 && !QSettings().contains(precKey))
            l->addWidget(hint("<span style='color:#f0c040'>The file has no beam energy or precession angle: check both before phase "
                              "matching.</span>"));
        connect(kv, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, kvKey](double v) {
            m_ds->energyKeV = v;
            QSettings().setValue(kvKey, v);
        });
        connect(prec, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, precKey](double v) {
            m_ds->precessionDeg = v;
            QSettings().setValue(precKey, v);
        });
    }
    connect(m_cal, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, calKey](double v) {
        m_ds->dpCal = v;
        QSettings().setValue(calKey, v);
        refreshDp();
        updateLatticeLabel();
    });
    return box;
}

QWidget* FourDTab::buildDetectorBox() {
    auto* box = new QGroupBox("Virtual detector");
    auto* l = new QVBoxLayout(box);
    auto* f = new QFormLayout;
    m_detMode = new QComboBox;
    m_detMode->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_detMode->addItems({"Bright field (central disk)", "Annular dark field", "Dark field (selected spots)"});
    f->addRow("Detector", m_detMode);
    auto* c = new QHBoxLayout;
    m_detX = dspin(0, 4096, 0, 1, 0.5);
    m_detY = dspin(0, 4096, 0, 1, 0.5);
    c->addWidget(new QLabel("x"));
    c->addWidget(m_detX);
    c->addWidget(new QLabel("y"));
    c->addWidget(m_detY);
    f->addRow("Centre (px)", c);
    auto* r = new QHBoxLayout;
    m_detRin = dspin(0, 4096, 0, 1, 1);
    m_detRout = dspin(0.5, 4096, 10, 1, 1);
    r->addWidget(new QLabel("inner"));
    r->addWidget(m_detRin);
    r->addWidget(new QLabel("outer"));
    r->addWidget(m_detRout);
    f->addRow("Radius (px)", r);
    l->addLayout(f);
    auto* b = new QHBoxLayout;
    auto* centre = new QPushButton("Centre on beam");
    auto* clear = new QPushButton("Clear DF spots");
    b->addWidget(centre);
    b->addWidget(clear);
    l->addLayout(b);
    m_fixDrop = new QCheckBox("Repair drop-out patterns");
    m_fixDrop->setToolTip("Scan positions whose total intensity is far below their neighbours (detector read-out drop-outs) "
                          "are replaced by the median of their neighbours in virtual images.");
    m_fixDrop->setChecked(true);
    l->addWidget(m_fixDrop);
    m_detHint = hint("Click the pattern to move the detector (snaps to spots). Dark field: Shift+click adds a spot, "
                     "Ctrl+click removes the nearest. The image updates live.");
    l->addWidget(m_detHint);
    connect(m_detMode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int m) {
        if (!m_hasStats) return;
        m_syncing = true;
        const double rb = m_st.bfRadius;
        if (m == DetBF) {
            m_detX->setValue(m_st.cx), m_detY->setValue(m_st.cy);
            m_detRin->setValue(0), m_detRout->setValue(std::round(rb * 1.15 * 10) / 10);
        } else if (m == DetADF) {
            m_detX->setValue(m_st.cx), m_detY->setValue(m_st.cy);
            m_detRin->setValue(std::round(rb * 2.5)), m_detRout->setValue(std::floor(0.45 * std::min(m_ds->dpW, m_ds->dpH)));
        } else {
            m_detRin->setValue(0), m_detRout->setValue(std::max(3.0, std::round(rb * 0.6)));
        }
        m_syncing = false;
        detectorChanged();
    });
    for (auto* s : {m_detX, m_detY, m_detRin, m_detRout})
        connect(s, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] {
            if (m_syncing) return;
            if (m_detMode->currentIndex() == DetDF && !m_dfSpots.empty()) {
                m_dfSpots.back().cx = m_detX->value();
                m_dfSpots.back().cy = m_detY->value();
            }
            detectorChanged();
        });
    connect(centre, &QPushButton::clicked, this, [this] {
        m_syncing = true;
        m_detX->setValue(m_st.cx);
        m_detY->setValue(m_st.cy);
        m_syncing = false;
        detectorChanged();
    });
    connect(clear, &QPushButton::clicked, this, [this] {
        m_dfSpots.clear();
        detectorChanged();
    });
    connect(m_fixDrop, &QCheckBox::toggled, this, [this] {
        requestVirtual();
        if (!m_st.total.empty()) {
            auto t = m_st.total;
            if (m_fixDrop->isChecked()) FourD::fillMasked(t, m_dropout, m_ds->scanW, m_ds->scanH);
            setMap(grayMap("Total intensity", t, "counts"));
        }
    });
    return box;
}

QWidget* FourDTab::buildPeaksBox() {
    auto* box = new QGroupBox("Bragg peaks");
    auto* l = new QVBoxLayout(box);
    auto* f = new QFormLayout;
    m_pkThr = dspin(1, 200, 6, 1, 0.5, " σ");
    m_pkThr->setToolTip("Detection threshold: significance above the local background (Poisson σ)");
    m_pkSep = ispin(1, 50, 4, " px");
    m_pkSep->setToolTip("Minimum separation of peaks (on the 2× binned pattern)");
    m_pkMax = ispin(4, 500, 60);
    m_pkSigma = dspin(0.3, 5, 1.0, 1, 0.1, " px");
    m_pkSigma->setToolTip("Gaussian smoothing before detection (binned pixels)");
    f->addRow("Threshold", m_pkThr);
    f->addRow("Min. separation", m_pkSep);
    f->addRow("Max. peaks / pattern", m_pkMax);
    f->addRow("Smoothing", m_pkSigma);
    l->addLayout(f);
    for (auto* s : {m_pkThr, m_pkSigma}) connect(s, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] {
            refreshMeanPeaks();
            refreshDp();
        });
    for (auto* s : {m_pkSep, m_pkMax}) connect(s, qOverload<int>(&QSpinBox::valueChanged), this, [this] {
            refreshMeanPeaks();
            refreshDp();
        });
    auto* run = new QPushButton("Find peaks in all patterns");
    connect(run, &QPushButton::clicked, this, &FourDTab::findAllPeaks);
    l->addWidget(run);
    m_jobWidgets << run;
    m_pkInfo = hint("Tick Peaks above the pattern to check the settings on the shown pattern first.");
    l->addWidget(m_pkInfo);
    return box;
}

QWidget* FourDTab::buildStrainBox() {
    auto* box = new QGroupBox("Strain");
    auto* l = new QVBoxLayout(box);
    auto* b = new QHBoxLayout;
    auto* autoL = new QPushButton("Auto lattice");
    autoL->setToolTip("Two shortest lattice vectors that index the strong spots of the mean pattern");
    auto* pg1 = new QPushButton("Pick g1");
    auto* pg2 = new QPushButton("Pick g2");
    pg1->setToolTip("Then click a spot on the pattern");
    pg2->setToolTip("Then click a spot on the pattern");
    b->addWidget(autoL);
    b->addWidget(pg1);
    b->addWidget(pg2);
    l->addLayout(b);
    m_latInfo = new QLabel;
    m_latInfo->setWordWrap(true);
    l->addWidget(m_latInfo);
    auto* f = new QFormLayout;
    auto* rr = new QHBoxLayout;
    m_refWhole = new QRadioButton("whole scan");
    m_refRegion = new QRadioButton("drawn region");
    m_refWhole->setChecked(true);
    rr->addWidget(m_refWhole);
    rr->addWidget(m_refRegion);
    f->addRow("Reference", rr);
    auto* ax = new QHBoxLayout;
    m_axisG1 = new QCheckBox("x ∥ g1");
    m_axisDeg = dspin(-180, 180, 0, 1, 5, "°");
    m_axisDeg->setToolTip("Angle of the strain x axis from the pattern x axis (counter-clockwise)");
    ax->addWidget(m_axisDeg);
    ax->addWidget(m_axisG1);
    f->addRow("x axis", ax);
    m_fitTol = dspin(0.05, 0.45, 0.2, 2, 0.05);
    m_fitTol->setToolTip("A peak is assigned to a lattice point within this fraction of the shortest lattice vector");
    f->addRow("Fit tolerance", m_fitTol);
    auto* rg = new QHBoxLayout;
    m_strainRange = dspin(0.05, 50, 2, 2, 0.25, " %");
    m_rotRange = dspin(0.05, 90, 2, 2, 0.25, " °");
    rg->addWidget(m_strainRange);
    rg->addWidget(m_rotRange);
    f->addRow("Colour range ±", rg);
    l->addLayout(f);
    auto* run = new QPushButton("Compute strain maps");
    l->addWidget(run);
    m_strainInfo = hint("ε and rotation relative to the reference lattice (median over the reference), x right / y up on the pattern; "
                        "rotation counter-clockwise. Peaks are found first if needed.");
    l->addWidget(m_strainInfo);
    m_jobWidgets << run << autoL;
    connect(autoL, &QPushButton::clicked, this, [this] {
        autoLattice();
        m_dpShow->setCurrentIndex(ShowMean);
    });
    connect(pg1, &QPushButton::clicked, this, [this] {
        m_click = ClickG1;
        m_ovLattice->setChecked(true);
        m_detHint->setText("<b>Click the spot for g1.</b>");
    });
    connect(pg2, &QPushButton::clicked, this, [this] {
        m_click = ClickG2;
        m_ovLattice->setChecked(true);
        m_detHint->setText("<b>Click the spot for g2.</b>");
    });
    connect(run, &QPushButton::clicked, this, &FourDTab::computeStrain);
    for (auto* s : {m_axisDeg, m_strainRange, m_rotRange})
        connect(s, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] {
            if (!m_fits.empty()) updateStrainMaps();
        });
    connect(m_axisG1, &QCheckBox::toggled, this, [this](bool on) {
        m_axisDeg->setEnabled(!on);
        if (!m_fits.empty()) updateStrainMaps();
    });
    connect(m_refWhole, &QRadioButton::toggled, this, [this] {
        if (!m_fits.empty()) updateStrainMaps();
    });
    return box;
}

QWidget* FourDTab::buildPhaseBox() {
    auto* box = new QGroupBox("Phase && orientation");
    auto* l = new QVBoxLayout(box);
    m_phaseList = new QListWidget;
    m_phaseList->setItemDelegate(new PhaseDelegate(m_phaseList));
    m_phaseList->setMinimumHeight(110);
    m_phaseList->setMaximumHeight(210);
    m_phaseList->setContextMenuPolicy(Qt::CustomContextMenu);
    m_phaseList->setToolTip("Double-click to rename; right-click for colour, rename, reset or remove");
    connect(m_phaseList, &QListWidget::itemChanged, this, [this](QListWidgetItem* it) {
        const int r = m_phaseList->row(it);
        if (r >= 0 && r < int(m_phases.size())) m_phases[size_t(r)].checked = it->checkState() == Qt::Checked;
    });
    connect(m_phaseList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
        const int r = m_phaseList->row(it);
        if (r < 0 || r >= int(m_phases.size())) return;
        bool ok = false;
        const QString t = QInputDialog::getText(this, "Phase label", "Label (digits in formulas become subscripts, e.g. MgZn2 → MgZn₂):",
                                                QLineEdit::Normal, m_phases[size_t(r)].phase.name, &ok);
        if (ok && !t.trimmed().isEmpty()) {
            m_phases[size_t(r)].phase.name = PhaseLabel::subscriptFormulas(t.trimmed());
            applyPhaseMeta(r);
        }
    });
    connect(m_phaseList, &QListWidget::customContextMenuRequested, this, &FourDTab::phaseMenu);
    l->addWidget(m_phaseList);
    auto* b = new QHBoxLayout;
    auto* lib = new QPushButton("Library…");
    auto* pack = new QPushButton("Pack…");
    auto* file = new QPushButton("CIF…");
    auto* rem = new QPushButton("Remove");
    for (auto* w : {lib, pack, file, rem}) b->addWidget(w);
    l->addLayout(b);
    m_paletteBtn = new QPushButton("Colours ▾");
    m_paletteBtn->setToolTip("Phase colours from your palettes (the same collections as the EDX maps, incl. your own palette files)");
    connect(m_paletteBtn, &QPushButton::clicked, this, &FourDTab::phasePaletteMenu);
    l->addWidget(m_paletteBtn);
    m_phasePalette = QSettings().value("fourd/palette").toString();
    if (!m_phasePalette.isEmpty() && !Palettes::find(m_phasePalette)) m_phasePalette.clear();
    auto* f = new QFormLayout;
    m_tplStep = dspin(0.5, 5, 1.5, 1, 0.25, "°");
    m_tplStep->setToolTip("Angular spacing of the simulated beam directions (one fundamental zone per phase)");
    m_gmax = dspin(0.3, 3, 1.4, 2, 0.1, " 1/Å");
    m_gmax->setToolTip("Reflections and peaks up to this |g| are compared");
    m_tolRel = dspin(0.2, 10, 2, 1, 0.5, " %");
    m_tolRel->setToolTip("Position tolerance: 0.015 1/Å plus this fraction of |g| (lens distortion, calibration)");
    m_calRange = dspin(0, 40, 25, 1, 1, " %");
    m_calRange->setToolTip("Index mean pattern: search the calibration within ± this range and adopt the best.\n"
                           "Use a wide range with the matrix phase only; with several phases a free scale can make a wrong phase fit.");
    m_minScore = dspin(0, 1, 0.15, 2, 0.05);
    m_minScore->setToolTip("Patterns with a lower match score are shown as not indexed (black).\n"
                           "With a matrix phase it is also the score a precipitate needs on the spots that remain after\n"
                           "removing the matrix pattern; below it the pattern counts as matrix (≈ 0.10 for precipitates in Al).");
    if (qEnvironmentVariableIsSet("FD_MINSCORE")) m_minScore->setValue(qEnvironmentVariable("FD_MINSCORE").toDouble());  // tests
    f->addRow("Template step", m_tplStep);
    f->addRow("g max", m_gmax);
    f->addRow("Tolerance", m_tolRel);
    f->addRow("Calibration search ±", m_calRange);
    f->addRow("Min. score", m_minScore);
    l->addLayout(f);
    m_fastMatch = new QCheckBox("Fast (neighbour-guided)");
    m_fastMatch->setChecked(true);
    m_fastMatch->setToolTip("Each pattern starts from its neighbour's orientation and searches nearby orientations; other phases are\n"
                            "screened on a coarse grid. Where the score drops (grain or phase boundary) the full search is used.\n"
                            "≈ 5× faster; on the 7075 test set 99.8 % of patterns got the same phase as the full search.\n"
                            "Untick for the exhaustive search of every pattern.");
    l->addWidget(m_fastMatch);
    m_cleanMap = new QCheckBox("Clean isolated pixels (3 × 3 majority)");
    m_cleanMap->setChecked(QSettings().value("fourd/cleanMap", false).toBool());
    m_cleanMap->setToolTip("Each pattern takes the phase that is most frequent among its 8 neighbours when that phase occurs more\n"
                           "often than its own (orientation and score from the best such neighbour). Removes single-pixel noise\n"
                           "inside particles and the matrix; thin features one pixel wide can be lost.\n"
                           "Thronsen et al. 2024 data set A: 97.3 → 98.4 % against their ground truth.");
    connect(m_cleanMap, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue("fourd/cleanMap", on);
        if (!m_matchesRaw.empty()) {
            applyCleanup();
            buildPhaseMaps();
            updateRealOverlay();
            updateInfo();
        }
    });
    l->addWidget(m_cleanMap);
    auto* idx = new QPushButton("Index mean pattern");
    idx->setToolTip("Match the mean pattern (or the region mean) against the ticked phases; refines the calibration");
    auto* run = new QPushButton("Compute phase && orientation maps");
    l->addWidget(idx);
    l->addWidget(run);
    m_phaseInfo = hint("Template matching of every pattern's peaks against kinematic zone patterns (precession-broadened) "
                       "of the ticked phases, all orientations. Isostructural phases with similar cells cannot be told apart "
                       "by geometry alone. Precipitates in a matrix: right-click the matrix phase › Matrix phase, and give the "
                       "precipitates their zone axes (right-click › Allowed zone axes…) from the orientation relationship.");
    l->addWidget(m_phaseInfo);
    m_jobWidgets << idx << run << lib << pack << file << rem;
    connect(lib, &QPushButton::clicked, this, &FourDTab::addFromLibrary);
    connect(pack, &QPushButton::clicked, this, &FourDTab::addPack);
    connect(file, &QPushButton::clicked, this, &FourDTab::addCifFile);
    connect(rem, &QPushButton::clicked, this, [this] {
        const int r = m_phaseList->currentRow();
        if (r < 0 || r >= int(m_phases.size())) return;
        m_phases.erase(m_phases.begin() + r);
        refreshPhaseList();
    });
    connect(idx, &QPushButton::clicked, this, &FourDTab::indexMeanPattern);
    connect(run, &QPushButton::clicked, this, &FourDTab::computePhases);
    connect(m_minScore, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] {
        if (!m_matches.empty()) buildPhaseMaps();
    });
    return box;
}

QWidget* FourDTab::buildExportBox() {
    auto* box = new QGroupBox("Save");
    auto* l = new QHBoxLayout(box);
    auto* cur = new QPushButton("Current map…");
    auto* all = new QPushButton("All maps…");
    cur->setToolTip("PNG as displayed (with scale bar) + 32-bit TIFF of the values");
    all->setToolTip("Every map as PNG + TIFF, and a CSV table with one row per scan position");
    l->addWidget(cur);
    l->addWidget(all);
    connect(cur, &QPushButton::clicked, this, &FourDTab::saveCurrentMap);
    connect(all, &QPushButton::clicked, this, &FourDTab::saveAllMaps);
    return box;
}

// ================================================================= jobs
void FourDTab::runJob(const QString& what, std::function<void(FourD::Job&)> work, std::function<void()> done) {
    if (m_busy) return;
    m_job = std::make_shared<FourD::Job>();
    m_jobDone = std::move(done);
    m_jobLabel->setText(what);
    setBusy(true);
    auto job = m_job;
    m_watch->setFuture(QtConcurrent::run([job, work] { work(*job); }));
    m_progTimer.start();
}

void FourDTab::setBusy(bool b) {
    m_busy = b;
    m_progress->setValue(0);
    m_progress->setVisible(b);
    m_cancel->setVisible(b);
    if (!b) m_jobLabel->clear();
    for (QWidget* w : m_jobWidgets)
        if (w) w->setEnabled(!b);
}

void FourDTab::waitIdle() {
    while (m_busy || m_vRunning || m_vTimer.isActive()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(10);
    }
    QCoreApplication::processEvents();
}

void FourDTab::startStats() {
    auto res = std::make_shared<FourD::Stats>();
    auto ds = m_ds;
    m_hasStats = false;
    runJob(QString("Reading %1 patterns (mean / maximum pattern)…").arg(m_ds->frames), [ds, res](FourD::Job& j) { *res = FourD::computeStats(*ds, &j); },
           [this, res] {
               m_st = std::move(*res);
               m_hasStats = true;
               onStatsReady();
           });
}

void FourDTab::applyLayout(int w, int h, int stride) {
    // a live virtual image may still be reading with the old layout
    m_vTimer.stop();
    m_vPending = false;
    if (m_vJob) m_vJob->cancel = true;
    m_vWatch->waitForFinished();
    QString err;
    if (!m_ds->setLayout(w, h, stride, &err)) {
        QMessageBox::warning(this, "Scan layout", err);
        return;
    }
    m_layoutNote->setText(QString("Using %1 × %2 positions, row stride %3 (file: %4 × %5).").arg(w).arg(h).arg(stride).arg(m_ds->headerW).arg(m_ds->headerH));
    m_layoutNote->show();
    m_peaks = FourD::PeakList();
    m_fits.clear();
    m_matches.clear();
    m_matchesRaw.clear();
    m_maps.clear();
    m_mapIdx = 0;
    for (auto& p : m_panels) p.map = -1;
    m_selX = m_selY = -1;
    m_region = QRect();
    m_regionMean.clear();
    refreshMapCombo();
    startStats();
}

void FourDTab::onStatsReady() {
    const int W = m_ds->scanW, H = m_ds->scanH;
    m_dropout = FourD::dropoutMask(m_st.total, W, H);
    size_t nd = 0;
    for (auto v : m_dropout) nd += v;
    m_dropFrac = double(nd) / std::max<size_t>(1, m_dropout.size());
    int nbad = 0;
    for (auto b : m_st.bad) nbad += b != 0;
    QString info = QString("%1 × %2 positions%3 · patterns %4 × %5 px (%6-bit)")
                       .arg(W).arg(H).arg(m_ds->scanStepNm > 0 ? QString(", step %1 nm").arg(m_ds->scanStepNm, 0, 'g', 4) : QString())
                       .arg(m_ds->dpW).arg(m_ds->dpH).arg(8 * m_ds->bytesPerPixel);
    if (!m_ds->accessNote.isEmpty()) info += " · " + m_ds->accessNote;
    if (m_ds->energyKeV > 0) info += QString(" · %1 kV").arg(m_ds->energyKeV);
    if (m_ds->precessionDeg > 0) info += QString(" · precession %1°").arg(m_ds->precessionDeg);
    info += QString("<br>Direct beam (%1, %2), disk radius %3 px · %4 bad detector pixels repaired")
                .arg(m_st.cx, 0, 'f', 1).arg(m_st.cy, 0, 'f', 1).arg(m_st.bfRadius, 0, 'f', 1).arg(nbad);
    if (m_dropFrac > 0) info += QString(" · %1 % drop-out patterns").arg(100 * m_dropFrac, 0, 'f', 1);
    m_dsInfo->setText(info);
    m_selX = W / 2, m_selY = H / 2;
    {
        auto t = m_st.total;
        if (m_fixDrop->isChecked()) FourD::fillMasked(t, m_dropout, W, H);
        setMap(grayMap("Total intensity", t, "counts"), m_maps.empty());
    }
    // detector defaults: bright field
    m_syncing = true;
    m_detX->setValue(m_st.cx);
    m_detY->setValue(m_st.cy);
    m_detRin->setValue(0);
    m_detRout->setValue(std::round(m_st.bfRadius * 1.15 * 10) / 10);
    m_syncing = false;
    // display levels of patterns from the mean pattern
    {
        ImageData tmp;
        tmp.width = m_ds->dpW;
        tmp.height = m_ds->dpH;
        tmp.px = m_st.mean;
        auto lv = Proc::autoLevels(tmp, 1.0, 99.7);
        m_dpDisp.vmin = lv.first;
        m_dpDisp.vmax = lv.second;
        m_dpDisp.gamma = 0.5;
    }
    refreshMeanPeaks();
    autoLattice();
    refreshDp();
    requestVirtual();
}

// ================================================================= virtual detector
void FourDTab::virtualName(QString* name, QString* detail) const {
    detail->clear();
    const auto sh = shapes();
    if (sh.empty()) {
        *name = "Virtual detector";
        return;
    }
    if (sh.size() == 1 && sh[0].rIn > 0) {
        *name = "Virtual annular dark field";
        *detail = QString("%1–%2 px").arg(sh[0].rIn, 0, 'f', 0).arg(sh[0].rOut, 0, 'f', 0);
        if (m_ds->dpCal > 0)
            *detail = QString("%1–%2 1/Å").arg(sh[0].rIn * m_ds->dpCal, 0, 'f', 2).arg(sh[0].rOut * m_ds->dpCal, 0, 'f', 2);
        return;
    }
    // disks: bright field if one is on the direct beam, dark field if all are off it
    QStringList spots;
    bool onBeam = false;
    for (const auto& s : sh) {
        const double r = std::hypot(s.cx - m_st.cx, s.cy - m_st.cy);
        if (r <= m_st.bfRadius) {
            onBeam = true;
            continue;
        }
        const double g = r * m_ds->dpCal;
        spots << (g > 0 ? QString("d = %1 Å").arg(1 / g, 0, 'f', 3) : QString("%1 px from the beam").arg(r, 0, 'f', 0));
    }
    if (onBeam && spots.isEmpty()) *name = "Virtual bright field";
    else if (!onBeam) {
        *name = "Virtual dark field";
        *detail = (spots.size() == 1 ? "spot " : QString("%1 spots: ").arg(spots.size())) + spots.join(", ");
    } else {
        *name = "Virtual bright + dark field";
        *detail = "beam + " + spots.join(", ");
    }
}

std::vector<FourD::Shape> FourDTab::shapes() const {
    const int m = m_detMode->currentIndex();
    if (m == DetDF && !m_dfSpots.empty()) {
        std::vector<FourD::Shape> s = m_dfSpots;
        for (auto& d : s) d.rIn = 0, d.rOut = m_detRout->value();
        return s;
    }
    return {{m_detX->value(), m_detY->value(), m == DetADF ? m_detRin->value() : 0.0, m_detRout->value()}};
}

void FourDTab::detectorChanged() {
    updateDpOverlay();
    m_vTimer.start();
}

void FourDTab::syncDetectorSpins() {
    m_syncing = true;
    if (m_detMode->currentIndex() == DetDF && !m_dfSpots.empty()) {
        m_detX->setValue(m_dfSpots.back().cx);
        m_detY->setValue(m_dfSpots.back().cy);
    }
    m_syncing = false;
}

void FourDTab::requestVirtual() {
    if (!m_hasStats) return;
    if (m_vRunning) {
        m_vPending = true;
        if (m_vJob) m_vJob->cancel = true;
        return;
    }
    auto px = FourD::maskPixels(m_ds->dpW, m_ds->dpH, shapes(), m_st.bad);
    auto job = m_vJob = std::make_shared<FourD::Job>();
    auto ds = m_ds;
    auto out = m_vOut = std::make_shared<std::vector<float>>();
    m_vRunning = true;
    m_vWatch->setFuture(QtConcurrent::run([ds, px, job, out] { *out = FourD::virtualImage(*ds, px, job.get()); }));
}

// ================================================================= diffraction view
FourD::PeakParams FourDTab::peakParams(double countScale) const {
    FourD::PeakParams p;
    p.threshold = m_pkThr->value();
    p.minSep = m_pkSep->value();
    p.maxPeaks = m_pkMax->value();
    p.sigma = m_pkSigma->value();
    p.countScale = std::max(1.0, countScale);
    return p;
}

void FourDTab::refreshMeanPeaks() {
    if (!m_hasStats) return;
    auto p = peakParams(m_ds->frames);
    p.maxPeaks = std::max(p.maxPeaks, 120);
    m_meanPeaks = FourD::findPeaks(m_st.mean.data(), m_ds->dpW, m_ds->dpH, p);
}

std::vector<float> FourDTab::currentPattern(int* n) const {
    *n = 1;
    if (!m_hasStats) return {};
    switch (m_dpShow->currentIndex()) {
    case ShowMean:
        *n = m_ds->frames;
        return m_st.mean;
    case ShowMax:
        return m_st.max;
    case ShowRegion:
        if (!m_regionMean.empty()) {
            *n = m_regionN;
            return m_regionMean;
        }
        [[fallthrough]];
    case ShowSelected:
    default: {
        if (m_selX < 0) return m_st.mean;
        std::vector<float> f(size_t(m_ds->dpW) * m_ds->dpH);
        m_ds->frameFloat(m_selY * m_ds->scanW + m_selX, f.data());
        FourD::applyFixes(f.data(), m_st.fixes);
        return f;
    }
    }
}

void FourDTab::refreshDp() {
    if (!m_hasStats) return;
    if (m_dpShow->currentIndex() == ShowRegion && m_regionMean.empty() && !m_region.isEmpty()) {
        std::vector<int> pos;
        for (int y = m_region.top(); y <= m_region.bottom(); ++y)
            for (int x = m_region.left(); x <= m_region.right(); ++x) pos.push_back(y * m_ds->scanW + x);
        QApplication::setOverrideCursor(Qt::BusyCursor);
        m_regionMean = FourD::meanPattern(*m_ds, pos, m_st.fixes);
        m_regionN = int(pos.size());
        QApplication::restoreOverrideCursor();
    }
    int n = 1;
    std::vector<float> pat = currentPattern(&n);
    if (pat.empty()) return;
    auto img = std::make_shared<ImageData>();
    img->width = m_ds->dpW;
    img->height = m_ds->dpH;
    img->px = pat;
    img->scaleX = img->scaleY = m_ds->dpCal * 1e10;  // 1/m per pixel
    img->reciprocal = true;
    img->source = QFileInfo(m_ds->path).fileName();
    QString what;
    switch (m_dpShow->currentIndex()) {
    case ShowMean: what = "Mean pattern"; break;
    case ShowMax: what = "Maximum pattern"; break;
    case ShowRegion:
        what = m_regionMean.empty() ? QString("Pattern (%1, %2) — draw a region first").arg(m_selX).arg(m_selY)
                                    : QString("Mean of region %1×%2 at (%3, %4)").arg(m_region.width()).arg(m_region.height()).arg(m_region.x()).arg(m_region.y());
        break;
    default: what = QString("Pattern at (%1, %2)").arg(m_selX).arg(m_selY);
    }
    img->title = what;
    img->properties = {{"Pattern", what}, {"Calibration", QString("%1 1/Å per px").arg(m_ds->dpCal)}};
    m_dpImg = img;
    if (!m_dpUserLevels) {
        auto lv = Proc::autoLevels(*img, 0.5, 99.0);
        m_dpDisp.vmin = lv.first;
        m_dpDisp.vmax = lv.second > lv.first ? lv.second : lv.first + 1;
        m_dpDisp.gamma = 0.5;
    }
    m_dp->setImage(img, m_dpDisp, true);
    m_dpTitle->setText("<b>" + what + "</b>");
    m_dpPeaks = FourD::findPeaks(pat.data(), m_ds->dpW, m_ds->dpH, peakParams(n));
    updateDpOverlay();
    updateInfo();
    if (m_focusDp) emit selectionChanged();
}

void FourDTab::updateDpOverlay() {
    if (!m_dp) return;
    const auto sh = (m_ovDetector->isChecked() && m_hasStats) ? shapes() : std::vector<FourD::Shape>();
    const bool dfMode = m_detMode->currentIndex() == DetDF;
    const auto peaks = m_ovPeaks->isChecked() ? m_dpPeaks : std::vector<FourD::Peak>();
    // lattice: fit at the selected position if available, else the reference
    FourD::Lattice L;
    bool showL = m_ovLattice->isChecked() && m_ref.valid();
    if (showL) {
        L = m_ref;
        const int pos = m_selY * m_ds->scanW + m_selX;
        if (m_dpShow->currentIndex() == ShowSelected && pos >= 0 && pos < int(m_fits.size()) && m_fits[size_t(pos)].n > 0) {
            const auto& f = m_fits[size_t(pos)];
            L = {f.ox, f.oy, f.g1x, f.g1y, f.g2x, f.g2y};
        }
    }
    std::vector<Acom::DrawSpot> sim;
    QString simLabel, simRest;
    QColor simColor;
    if (m_ovSim->isChecked() && m_bank) {
        Acom::Match m;
        double cx = m_st.cx, cy = m_st.cy, cal = m_matchCal > 0 ? m_matchCal : m_ds->dpCal;
        const int pos = m_selY * m_ds->scanW + m_selX;
        if (m_dpShow->currentIndex() == ShowSelected && pos >= 0 && pos < int(m_matches.size())) {
            m = m_matches[size_t(pos)];
            if (!m_peaks.empty()) FourD::directBeam(m_peaks.at(pos), m_peaks.count(pos), m_st.cx, m_st.cy, std::max(6.0, 1.5 * m_st.bfRadius), &cx, &cy);
        } else if (m_dpShow->currentIndex() != ShowSelected && m_showMeanMatch) {
            m = m_meanMatch;
            cal = m_ds->dpCal;
            FourD::directBeam(m_meanPeaks.data(), int(m_meanPeaks.size()), m_st.cx, m_st.cy, 15, &cx, &cy);
        }
        if (m.tmpl >= 0 && m.tmpl < int(m_bank->t.size())) {
            sim = Acom::simulate(*m_bank, m, cx, cy, cal);
            const auto& ph = m_bank->phases[size_t(m.phase)];
            simLabel = ph.name;
            simColor = ph.color;
            simRest = Acom::zoneString(ph.crystal, m_bank->t[size_t(m.tmpl)].dir) + QString("  ·  score %1").arg(m.score, 0, 'f', 2);
        }
    }
    const int dpW = m_ds->dpW, dpH = m_ds->dpH;
    m_dpOv = [sh, dfMode, peaks, L, showL, sim, simLabel, simRest, simColor, dpW, dpH](QPainter& p, const QTransform& T, const QRectF& vis) {
        p.setRenderHint(QPainter::Antialiasing);
        auto P = [&](double x, double y) { return T.map(QPointF(x + 0.5, y + 0.5)); };
        const double z = T.m11();
        if (!sim.empty()) {
            QPen pen(QColor(255, 215, 0, 220), 1.4);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            for (const auto& s : sim) {
                const double r = (1.5 + 4.5 * std::min(1.0, s.w)) * std::max(1.0, 0.7 * z);
                p.drawEllipse(P(s.x, s.y), r, r);
            }
            drawMatchLabel(p, vis, simColor, simLabel, simRest);
        }
        if (showL) {
            p.setPen(QPen(QColor(80, 230, 120, 200), 1.2));
            const double gm = std::min(std::hypot(L.g1x, L.g1y), std::hypot(L.g2x, L.g2y));
            const int H = gm > 0 ? int(std::ceil(std::hypot(dpW, dpH) / gm)) : 0;
            for (int h = -H; h <= H; ++h)
                for (int k = -H; k <= H; ++k) {
                    const double x = L.ox + h * L.g1x + k * L.g2x, y = L.oy + h * L.g1y + k * L.g2y;
                    if (x < 0 || y < 0 || x >= dpW || y >= dpH) continue;
                    if (std::hypot(h * L.g1x + k * L.g2x, h * L.g1y + k * L.g2y) > 0.4 * std::min(dpW, dpH)) continue;
                    const QPointF q = P(x, y);
                    p.drawLine(q + QPointF(-4, 0), q + QPointF(4, 0));
                    p.drawLine(q + QPointF(0, -4), q + QPointF(0, 4));
                }
            auto arrow = [&](double gx, double gy, QColor c, const QString& t) {
                p.setPen(QPen(c, 2));
                const QPointF a = P(L.ox, L.oy), b = P(L.ox + gx, L.oy + gy);
                p.drawLine(a, b);
                p.drawText(b + QPointF(5, -5), t);
            };
            arrow(L.g1x, L.g1y, QColor(80, 230, 120), "g1");
            arrow(L.g2x, L.g2y, QColor(90, 170, 255), "g2");
        }
        if (!peaks.empty()) {
            p.setPen(QPen(QColor(255, 70, 70), 1.2));
            p.setBrush(Qt::NoBrush);
            const double r = std::max(4.0, 3.5 * z);
            for (const auto& q : peaks) p.drawEllipse(P(q.x, q.y), r, r);
        }
        if (!sh.empty()) {
            QPen pen(dfMode ? QColor(80, 220, 255) : QColor(255, 235, 60), 1.6, Qt::DashLine);
            p.setPen(pen);
            p.setBrush(QColor(255, 235, 60, 25));
            for (const auto& s : sh) {
                const QPointF c = P(s.cx - 0.5, s.cy - 0.5) + QPointF(0.5 * z, 0.5 * z);
                QPainterPath path;
                path.addEllipse(c, s.rOut * z, s.rOut * z);
                if (s.rIn > 0) path.addEllipse(c, s.rIn * z, s.rIn * z);
                p.drawPath(path);
            }
        }
    };
    m_dp->setOverlay(m_dpOv);
}

void FourDTab::onDpClicked(const QPointF& pos, Qt::KeyboardModifiers mods) {
    if (!m_hasStats) return;
    const double x = pos.x() - 0.5, y = pos.y() - 0.5;
    // nearest spot (mean-pattern peaks, then the shown pattern's)
    auto nearest = [&](double maxD, double* nx, double* ny) {
        double best = maxD;
        bool found = false;
        for (const auto* list : {&m_meanPeaks, &m_dpPeaks})
            for (const auto& q : *list) {
                const double d = std::hypot(q.x - x, q.y - y);
                if (d < best) best = d, *nx = q.x, *ny = q.y, found = true;
            }
        return found;
    };
    if (m_click == ClickG1 || m_click == ClickG2) {
        double nx = x, ny = y;
        nearest(15, &nx, &ny);
        if (!m_ref.valid()) {
            double ox, oy;
            FourD::directBeam(m_meanPeaks.data(), int(m_meanPeaks.size()), m_st.cx, m_st.cy, 20, &ox, &oy);
            m_ref = {ox, oy, 30, 0, 0, 30};
        }
        if (m_click == ClickG1) m_ref.g1x = nx - m_ref.ox, m_ref.g1y = ny - m_ref.oy;
        else m_ref.g2x = nx - m_ref.ox, m_ref.g2y = ny - m_ref.oy;
        if (m_ref.valid()) {
            FourD::Lattice r = m_ref;
            double rms;
            if (FourD::refineLattice(m_meanPeaks.data(), int(m_meanPeaks.size()), r, 0.15, &rms) >= 4) m_ref = r;
        }
        m_click = ClickDetector;
        m_detHint->setText("Click the pattern to move the detector (snaps to spots). Dark field: Shift+click adds a spot, "
                           "Ctrl+click removes the nearest. The image updates live.");
        updateLatticeLabel();
        if (m_ref.valid()) {
            // how much of the strong-spot intensity does the picked lattice explain?
            double all = 0, on = 0;
            const double det = m_ref.g1x * m_ref.g2y - m_ref.g1y * m_ref.g2x;
            const double tol = 0.15 * std::min(std::hypot(m_ref.g1x, m_ref.g1y), std::hypot(m_ref.g2x, m_ref.g2y));
            for (const auto& q : m_meanPeaks) {
                const double dx = q.x - m_ref.ox, dy = q.y - m_ref.oy;
                if (std::hypot(dx, dy) < 4) continue;
                const double h = std::round((m_ref.g2y * dx - m_ref.g2x * dy) / det), k = std::round((-m_ref.g1y * dx + m_ref.g1x * dy) / det);
                const double w = std::max(0.f, q.I);
                all += w;
                if (std::hypot(m_ref.ox + h * m_ref.g1x + k * m_ref.g2x - q.x, m_ref.oy + h * m_ref.g1y + k * m_ref.g2y - q.y) <= tol) on += w;
            }
            if (all > 0 && on / all < 0.6)
                m_latInfo->setText(m_latInfo->text() + QString("<br><span style='color:#f0a040'>This lattice explains only %1 % of the spot intensity of the "
                                                               "mean pattern: pick the bright matrix spots (or Auto lattice), otherwise strain maps are noisy.</span>")
                                                           .arg(100 * on / all, 0, 'f', 0));
        }
        updateDpOverlay();
        return;
    }
    double nx = x, ny = y;
    const int mode = m_detMode->currentIndex();
    nearest(mode == DetDF ? 10 : 8, &nx, &ny);
    if (mode == DetDF) {
        if (mods & Qt::ControlModifier) {
            int bi = -1;
            double bd = 1e9;
            for (int i = 0; i < int(m_dfSpots.size()); ++i) {
                const double d = std::hypot(m_dfSpots[size_t(i)].cx - x, m_dfSpots[size_t(i)].cy - y);
                if (d < bd) bd = d, bi = i;
            }
            if (bi >= 0) m_dfSpots.erase(m_dfSpots.begin() + bi);
        } else if ((mods & Qt::ShiftModifier) || m_dfSpots.empty()) {
            m_dfSpots.push_back({nx, ny, 0, m_detRout->value()});
        } else {
            m_dfSpots.back().cx = nx, m_dfSpots.back().cy = ny;
        }
        syncDetectorSpins();
    } else {
        m_syncing = true;
        m_detX->setValue(nx);
        m_detY->setValue(ny);
        m_syncing = false;
    }
    detectorChanged();
}

// ================================================================= maps
ImagePtr FourDTab::makeMapImage(const std::vector<float>& v, const QString& title) const {
    auto img = std::make_shared<ImageData>();
    img->width = m_ds->scanW;
    img->height = m_ds->scanH;
    img->px = v;
    img->px.resize(img->count(), 0.f);
    img->scaleX = img->scaleY = m_ds->scanStepNm * 1e-9;
    img->title = title;
    img->source = QFileInfo(m_ds->path).fileName();
    return img;
}

FourDTab::Map FourDTab::grayMap(const QString& name, const std::vector<float>& v, const QString& unit, double lo, double hi) const {
    Map m;
    m.name = name;
    m.unit = unit;
    m.img = makeMapImage(v, name);
    auto lv = Proc::autoLevels(*m.img, lo, hi);
    m.disp.vmin = lv.first;
    m.disp.vmax = lv.second > lv.first ? lv.second : lv.first + 1;
    m.kind = Gray;
    return m;
}

FourDTab::Map FourDTab::divergingMap(const QString& name, const std::vector<float>& v, const std::vector<uint8_t>& valid, double range,
                                     const QString& unit) const {
    std::vector<float> t(v);
    for (size_t i = 0; i < t.size(); ++i)
        if (i < valid.size() && !valid[i]) t[i] = 0;
    Map m;
    m.name = name;
    m.unit = unit;
    m.img = makeMapImage(t, name + " (" + unit + ")");
    m.disp.vmin = -range;
    m.disp.vmax = range;
    m.disp.colormap = std::max(0, Colormaps::indexOf("RdBu (diverging)"));
    m.kind = Diverging;
    return m;
}

void FourDTab::setMap(const Map& m, bool select) {
    int idx = -1;
    for (int i = 0; i < int(m_maps.size()); ++i)
        if (m_maps[size_t(i)].name == m.name) idx = i;
    if (idx >= 0) {
        // keep the user's display settings when a map is recomputed (except for categorical / diverging ranges)
        Map n = m;
        if (m.kind == Gray && m_maps[size_t(idx)].kind == Gray && !m.name.startsWith("Virtual")) n.disp = m_maps[size_t(idx)].disp;
        m_maps[size_t(idx)] = n;
    } else {
        m_maps.push_back(m);
        idx = int(m_maps.size()) - 1;
    }
    if (select) {
        m_mapIdx = idx;
        m_panels[m_active].map = idx;
    }
    for (int i = 0; i < kMaxPanels; ++i)
        if (m_panels[i].map < 0) m_panels[i].map = idx;  // empty panels show something
    refreshMapCombo();
    bool shown = false;
    for (int i = 0; i < m_nPanels; ++i)
        if (m_panels[i].map == idx) renderPanel(i), shown = true;
    if (shown && (select || idx == m_mapIdx)) {
        updateInfo();
        emit selectionChanged();
    }
}

void FourDTab::refreshMapCombo() {
    for (auto& p : m_panels) {
        QSignalBlocker b(p.combo);
        p.combo->clear();
        for (const auto& m : m_maps) p.combo->addItem(m.name);
        if (p.map >= 0 && p.map < int(m_maps.size())) p.combo->setCurrentIndex(p.map);
    }
}

void FourDTab::setActivePanel(int i) {
    if (i < 0 || i >= kMaxPanels) return;
    m_active = i;
    m_real = m_panels[i].view;
    if (m_panels[i].map >= 0) m_mapIdx = m_panels[i].map;
    for (int k = 0; k < kMaxPanels; ++k) static_cast<PanelFrame*>(m_panels[k].box)->setActive(k == i && m_nPanels > 1);
    m_realOv = m_panels[i].overlay;
    updateInfo();
}

void FourDTab::setPanelCount(int n) {
    n = std::clamp(n, 1, int(kMaxPanels));
    // new panels: maps not shown yet, in a useful order
    static const QStringList pref = {"Virtual bright field", "εxx", "εyy", "εxy", "Lattice rotation", "Phase", "Orientation (beam direction, IPF)",
                                     "Virtual annular dark field", "Virtual dark field", "Dilatation (εxx+εyy)/2", "Match score", "Total intensity"};
    for (int i = m_nPanels; i < n; ++i) {
        QSet<int> used;
        for (int k = 0; k < i; ++k) used.insert(m_panels[k].map);
        int pick = -1;
        for (const QString& nm : pref)
            for (int k = 0; k < int(m_maps.size()) && pick < 0; ++k)
                if (m_maps[size_t(k)].name == nm && !used.contains(k)) pick = k;
        for (int k = 0; k < int(m_maps.size()) && pick < 0; ++k)
            if (!used.contains(k)) pick = k;
        if (pick < 0) pick = m_mapIdx;
        m_panels[i].map = pick;
    }
    if (n == m_nPanels) return;
    m_nPanels = n;
    const int cols = n == 4 ? 2 : n == 6 ? 3 : n;
    // One re-layout, with painting off: only panels whose grid cell changes are moved, hidden panels
    // first, then the new ones are shown (GL views that were never shown initialise once here).
    QWidget* host = m_grid->parentWidget();
    host->setUpdatesEnabled(false);
    for (int i = n; i < kMaxPanels; ++i)
        if (m_panels[i].box->isVisibleTo(host)) {
            m_grid->removeWidget(m_panels[i].box);
            m_panels[i].box->hide();
        }
    for (int i = 0; i < n; ++i) {
        int idx = m_grid->indexOf(m_panels[i].box), r = -1, c = -1, rs, cs;
        if (idx >= 0) m_grid->getItemPosition(idx, &r, &c, &rs, &cs);
        if (r != i / cols || c != i % cols) {
            if (idx >= 0) m_grid->removeWidget(m_panels[i].box);
            m_grid->addWidget(m_panels[i].box, i / cols, i % cols);
        }
    }
    for (int i = 0; i < n; ++i) m_panels[i].box->show();
    host->setUpdatesEnabled(true);
    if (m_active >= n) m_active = 0;
    refreshMapCombo();
    for (int i = 0; i < n; ++i) renderPanel(i);
    setActivePanel(m_active);
    emit selectionChanged();
}

void FourDTab::renderPanel(int i) {
    Panel& P = m_panels[i];
    if (P.map < 0 || P.map >= int(m_maps.size())) return;
    const Map& m = m_maps[size_t(P.map)];
    P.view->setImage(m.img, m.disp, true);
    P.view->setRgbOverride(m.kind == Rgb ? m.rgb : QImage());
    P.view->setScaleBarPlate(m.kind != Gray);  // white bar on white strain colours: give it a dark plate
    P.view->setLegend(m.rows.empty() ? m.chips : QList<QPair<QString, QColor>>());  // phase maps: own legend (overlay)
    P.detail->setText(m.detail);
    P.detail->setToolTip(m.detail);
    if (!m_region.isEmpty()) P.view->setRoi(QRectF(m_region));
    panelOverlay(i);
}

QStringList FourDTab::mapNames() const {
    QStringList l;
    for (const auto& m : m_maps) l << m.name;
    return l;
}

void FourDTab::showMap(const QString& name) {
    for (int i = 0; i < int(m_maps.size()); ++i)
        if (m_maps[size_t(i)].name == name) {
            m_mapIdx = i;
            m_panels[m_active].map = i;
            refreshMapCombo();
            showCurrentMap();
        }
}

void FourDTab::showCurrentMap() {
    if (m_mapIdx < 0 || m_mapIdx >= int(m_maps.size())) return;
    m_panels[m_active].map = m_mapIdx;
    for (int i = 0; i < m_nPanels; ++i) renderPanel(i);
    m_realOv = m_panels[m_active].overlay;
    updateInfo();
    emit selectionChanged();
}

void FourDTab::updateRealOverlay() {
    for (int i = 0; i < m_nPanels; ++i) panelOverlay(i);
    m_realOv = m_panels[m_active].overlay;
}

void FourDTab::panelOverlay(int pi) {
    const int sx = m_selX, sy = m_selY;
    const int mapIdx = m_panels[pi].map;
    QImage legend;
    QString ipfTitle;
    std::vector<LegendRow> rows;
    if (mapIdx >= 0 && mapIdx < int(m_maps.size())) {
        const Map& m = m_maps[size_t(mapIdx)];
        rows = m.rows;
        if (m.legendPhase >= 0 && m_bank && m.legendPhase < int(m_bank->phases.size())) {
            legend = Acom::ipfLegend(m_bank->phases[size_t(m.legendPhase)], 120);
            ipfTitle = m_bank->phases[size_t(m.legendPhase)].name;
        }
    }
    QRect roi;
    if (mapIdx >= 0 && mapIdx < int(m_maps.size())) roi = m_maps[size_t(mapIdx)].roi;
    bool cbar = false, div = false;
    DisplayParams cbDisp;
    QString cbUnit;
    if (mapIdx >= 0 && mapIdx < int(m_maps.size()) && m_maps[size_t(mapIdx)].kind != Rgb) {
        const Map& m = m_maps[size_t(mapIdx)];
        cbar = true;
        div = m.kind == Diverging;
        cbDisp = m.disp;
        cbUnit = m.unit;
    }
    m_panels[pi].overlay = [sx, sy, legend, ipfTitle, rows, cbar, div, cbDisp, cbUnit, roi](QPainter& p, const QTransform& T, const QRectF& vis) {
        dimOutside(p, T, vis, roi);
        if (cbar) drawColourBar(p, vis, cbDisp, cbUnit, div);
        drawPhaseLegend(p, vis, rows);
        drawIpfLegend(p, vis, legend, ipfTitle);
        if (sx >= 0) {
            const QRectF r = T.mapRect(QRectF(sx, sy, 1, 1));
            const QPointF c = r.center();
            const double h = std::max(6.0, r.width() * 0.5 + 4);
            p.setPen(QPen(QColor(0, 0, 0, 160), 3));
            p.drawRect(QRectF(c.x() - h, c.y() - h, 2 * h, 2 * h));
            p.setPen(QPen(Theme::accent(), 1.5));
            p.drawRect(QRectF(c.x() - h, c.y() - h, 2 * h, 2 * h));
        }
    };
    m_panels[pi].view->setOverlay(m_panels[pi].overlay);
}

void FourDTab::selectPosition(int x, int y) {
    if (x < 0 || y < 0 || x >= m_ds->scanW || y >= m_ds->scanH) return;
    m_selX = x, m_selY = y;
    if (m_dpShow->currentIndex() != ShowSelected) m_dpShow->setCurrentIndex(ShowSelected);
    else refreshDp();
    updateRealOverlay();
}

void FourDTab::updateInfo() {
    if (!m_info || m_selX < 0) return;
    const int pos = m_selY * m_ds->scanW + m_selX;
    QStringList parts;
    parts << QString("<b>(%1, %2)</b> = %3 × %4 nm").arg(m_selX).arg(m_selY).arg(m_selX * m_ds->scanStepNm, 0, 'g', 4).arg(m_selY * m_ds->scanStepNm, 0, 'g', 4);
    if (m_mapIdx >= 0 && m_mapIdx < int(m_maps.size())) {
        const Map& m = m_maps[size_t(m_mapIdx)];
        if (m.img && pos < int(m.img->count()) && m.kind != Rgb)
            parts << QString("%1: %2 %3").arg(m.name).arg(m.img->px[size_t(pos)], 0, 'g', 5).arg(m.unit);
    }
    if (pos < int(m_fits.size()) && !m_strain.valid.empty()) {
        if (m_fits[size_t(pos)].n > 0 && m_strain.valid[size_t(pos)])
            parts << QString("ε<sub>xx</sub> %1 %, ε<sub>yy</sub> %2 %, ε<sub>xy</sub> %3 %, rot %4° (%5 spots)")
                         .arg(100 * m_strain.exx[size_t(pos)], 0, 'f', 2).arg(100 * m_strain.eyy[size_t(pos)], 0, 'f', 2)
                         .arg(100 * m_strain.exy[size_t(pos)], 0, 'f', 2).arg(m_strain.rot[size_t(pos)], 0, 'f', 2).arg(m_fits[size_t(pos)].n);
        else parts << "lattice not fitted here";
    }
    if (pos < int(m_matches.size()) && m_bank) {
        const auto& m = m_matches[size_t(pos)];
        if (m.tmpl >= 0) {
            const auto& ph = m_bank->phases[size_t(m.phase)];
            parts << QString("<span style='color:%1'>■</span> %2 %3, in-plane %4°, score %5, reliability %6 %")
                         .arg(ph.color.name()).arg(ph.name.toHtmlEscaped()).arg(Acom::zoneString(ph.crystal, m_bank->t[size_t(m.tmpl)].dir))
                         .arg(m.angle, 0, 'f', 1).arg(m.score, 0, 'f', 2).arg(100 * m.reliability(), 0, 'f', 0);
        }
    }
    m_info->setText(parts.join(" · "));
}

// ================================================================= peaks / lattice / strain
void FourDTab::findAllPeaks() { findAllPeaksThen(nullptr); }

std::vector<uint8_t> FourDTab::analysisMask(QRect* roi) const {
    *roi = QRect();
    if (!m_regionOnly->isChecked() || m_region.isEmpty()) return {};
    *roi = m_region;
    std::vector<uint8_t> m(size_t(m_ds->frames), 0);
    for (int y = m_region.top(); y <= m_region.bottom(); ++y)
        for (int x = m_region.left(); x <= m_region.right(); ++x) m[size_t(y) * m_ds->scanW + x] = 1;
    return m;
}

bool FourDTab::peaksCover(const std::vector<uint8_t>& mask) const {
    if (m_peaks.empty()) return false;
    if (m_peakMask.empty()) return true;  // all positions
    if (mask.empty()) return false;
    for (size_t i = 0; i < mask.size(); ++i)
        if (mask[i] && !m_peakMask[i]) return false;
    return true;
}

bool FourDTab::checkRegion() {
    if (m_regionOnly->isChecked() && m_region.isEmpty()) {
        QMessageBox::information(this, "Region", "Tick Draw region and drag a rectangle on the map first (or untick Analyse region only).");
        return false;
    }
    return true;
}

void FourDTab::findAllPeaksThen(std::function<void()> then) {
    if (!m_hasStats) return;
    auto res = std::make_shared<FourD::PeakList>();
    auto ds = m_ds;
    auto fixes = m_st.fixes;
    const auto pp = peakParams(1);
    QRect roi;
    auto mask = std::make_shared<std::vector<uint8_t>>(analysisMask(&roi));
    const int n = mask->empty() ? m_ds->frames : int(std::count(mask->begin(), mask->end(), 1));
    runJob(QString("Finding Bragg peaks in %1 patterns…").arg(n),
           [ds, fixes, pp, res, mask](FourD::Job& j) { *res = FourD::findPeaksAll(*ds, fixes, pp, &j, mask->empty() ? nullptr : mask.get()); },
           [this, res, then, mask, roi] {
               m_peaks = std::move(*res);
               m_peakMask = *mask;
               m_fits.clear();
               m_matches.clear();
               m_matchesRaw.clear();
    m_matchesRaw.clear();
               std::vector<float> cnt(size_t(m_ds->frames));
               for (int i = 0; i < m_ds->frames; ++i) cnt[size_t(i)] = float(m_peaks.count(i));
               {
                   Map pm = grayMap("Peaks per pattern", cnt, "peaks", 0, 100);
                   pm.roi = roi;
                   setMap(pm);
               }
               m_pkInfo->setText(QString("%1 peaks, %2 per pattern on average.").arg(m_peaks.peaks.size()).arg(double(m_peaks.peaks.size()) / m_ds->frames, 0, 'f', 1));
               if (then) QMetaObject::invokeMethod(this, then, Qt::QueuedConnection);
           });
}

void FourDTab::autoLattice() {
    if (!m_hasStats) return;
    FourD::Lattice L;
    int n = 0;
    if (FourD::findLattice(m_meanPeaks, m_st.cx, m_st.cy, &L, &n)) m_ref = L;
    updateLatticeLabel();
    updateDpOverlay();
}

void FourDTab::updateLatticeLabel() {
    if (!m_latInfo) return;
    if (!m_ref.valid()) {
        m_latInfo->setText("No reference lattice (Auto lattice, or pick g1 and g2).");
        return;
    }
    const double c = m_ds->dpCal;
    const double l1 = std::hypot(m_ref.g1x, m_ref.g1y), l2 = std::hypot(m_ref.g2x, m_ref.g2y);
    const double ang = std::acos(std::clamp((m_ref.g1x * m_ref.g2x + m_ref.g1y * m_ref.g2y) / (l1 * l2), -1.0, 1.0)) * 180 / M_PI;
    m_latInfo->setText(QString("<span style='color:#50e678'>g1</span> %1 px = %2 1/Å (d %3 Å) · <span style='color:#5aaaff'>g2</span> %4 px = %5 1/Å (d %6 Å) · %7°")
                           .arg(l1, 0, 'f', 1).arg(l1 * c, 0, 'f', 4).arg(1 / (l1 * c), 0, 'f', 4).arg(l2, 0, 'f', 1).arg(l2 * c, 0, 'f', 4)
                           .arg(1 / (l2 * c), 0, 'f', 4).arg(ang, 0, 'f', 1));
}

void FourDTab::computeStrain() {
    if (!m_hasStats) return;
    if (!m_ref.valid()) {
        QMessageBox::information(this, "Strain", "Define the reference lattice first (Auto lattice, or pick g1 and g2 on the pattern).");
        return;
    }
    if (!checkRegion()) return;
    QRect roi;
    auto mask = std::make_shared<std::vector<uint8_t>>(analysisMask(&roi));
    if (!peaksCover(*mask)) {
        findAllPeaksThen([this] { computeStrain(); });
        return;
    }
    auto res = std::make_shared<std::vector<FourD::LatticeFit>>();
    const auto ref = m_ref;
    const double tol = m_fitTol->value();
    auto peaks = std::make_shared<FourD::PeakList>(m_peaks);
    runJob(roi.isEmpty() ? "Fitting the lattice in every pattern…" : "Fitting the lattice in the region…",
           [peaks, ref, tol, res, mask](FourD::Job& j) { *res = FourD::fitLatticeAll(*peaks, ref, tol, 4, &j, mask->empty() ? nullptr : mask.get()); },
           [this, res, roi] {
               m_fits = std::move(*res);
               m_strainRoi = roi;
               updateStrainMaps();
               showMap("εxx");
           });
}

void FourDTab::updateStrainMaps() {
    if (m_fits.empty()) return;
    const int W = m_ds->scanW, H = m_ds->scanH;
    const QRect reg = (m_refRegion->isChecked() && !m_region.isEmpty()) ? m_region : QRect();
    m_refUsed = FourD::medianLattice(m_fits, W, H, reg);
    if (!m_refUsed.valid()) return;
    const double axis = m_axisG1->isChecked() ? FourD::vecAngleDeg(m_refUsed.g1x, m_refUsed.g1y) : m_axisDeg->value();
    m_strain = FourD::strain(m_fits, m_refUsed, axis);
    auto pct = [](std::vector<float> v) {
        for (auto& x : v) x *= 100;
        return v;
    };
    const double sr = m_strainRange->value(), rr = m_rotRange->value();
    auto roiMap = [this](Map m) {
        m.roi = m_strainRoi;
        return m;
    };
    setMap(roiMap(divergingMap("εxx", pct(m_strain.exx), m_strain.valid, sr, "%")));
    setMap(roiMap(divergingMap("εyy", pct(m_strain.eyy), m_strain.valid, sr, "%")));
    setMap(roiMap(divergingMap("εxy", pct(m_strain.exy), m_strain.valid, sr, "%")));
    setMap(roiMap(divergingMap("Dilatation (εxx+εyy)/2", pct(m_strain.dil), m_strain.valid, sr, "%")));
    setMap(roiMap(divergingMap("Lattice rotation", m_strain.rot, m_strain.valid, rr, "°")));
    std::vector<float> n(m_fits.size());
    int ok = 0;
    for (size_t i = 0; i < n.size(); ++i) n[i] = m_fits[i].n, ok += m_fits[i].n > 0;
    setMap(roiMap(grayMap("Lattice fit: matched spots", n, "spots", 0, 100)));
    const int total = m_strainRoi.isEmpty() ? int(m_fits.size()) : m_strainRoi.width() * m_strainRoi.height();
    auto sd = [&](const std::vector<float>& v) {
        double s = 0, s2 = 0;
        int k = 0;
        for (size_t i = 0; i < v.size(); ++i)
            if (m_strain.valid[i]) s += v[i], s2 += double(v[i]) * v[i], ++k;
        return k > 1 ? std::sqrt(std::max(0.0, s2 / k - (s / k) * (s / k))) : 0.0;
    };
    m_strainInfo->setText(QString("Fitted %1 of %2 patterns%9. Reference: %3 (axis %4°). Spread (σ): εxx %5 %, εyy %6 %, εxy %7 %, rotation %8°.")
                              .arg(ok).arg(total).arg(!reg.isEmpty() ? "median of the drawn region" : m_strainRoi.isEmpty() ? "median of the whole scan" : "median of the analysed region")
                              .arg(axis, 0, 'f', 1).arg(100 * sd(m_strain.exx), 0, 'f', 3).arg(100 * sd(m_strain.eyy), 0, 'f', 3)
                              .arg(100 * sd(m_strain.exy), 0, 'f', 3).arg(sd(m_strain.rot), 0, 'f', 3)
                              .arg(m_strainRoi.isEmpty() ? QString() : QString(" in the region %1×%2 at (%3, %4)").arg(m_strainRoi.width()).arg(m_strainRoi.height()).arg(m_strainRoi.x()).arg(m_strainRoi.y())));
    updateInfo();
}

// ================================================================= phases
bool FourDTab::addPhase(const Cryst::Crystal& c, const QString& key, const QString& label) {
    for (const auto& p : m_phases)
        if (p.key == key) return false;
    PhaseDef d;
    d.key = key;
    d.phase.crystal = c;
    d.phase.id = key;
    d.autoLabel = label.isEmpty() ? PhaseLabel::forPhase(c, key) : PhaseLabel::clean(label);
    // keep labels unique
    QString l = d.autoLabel;
    for (int n = 2;; ++n) {
        bool clash = false;
        for (const auto& p : m_phases) clash |= p.phase.name == l;
        if (!clash) break;
        l = d.autoLabel + QString(" (%1)").arg(n);
    }
    d.autoLabel = l;
    d.phase.name = l;
    QString src = QFileInfo(c.source).fileName();
    if (const auto* e = CifLibrary::instance().find(key)) src = e->source;
    d.subtitle = PhaseLabel::subtitle(c, src);
    d.phase.color = kPhaseColors[m_phases.size() % 8];
    m_phases.push_back(d);
    if (!m_phasePalette.isEmpty()) applyPhasePalette(m_phasePalette, false);  // recolour all from the palette
    else refreshPhaseList();
    return true;
}

void FourDTab::refreshPhaseList() {
    QSignalBlocker block(m_phaseList);
    const int cur = m_phaseList->currentRow();
    m_phaseList->clear();
    for (const auto& p : m_phases) {
        auto* it = new QListWidgetItem(p.phase.name);
        QString sub = p.subtitle;
        if (p.matrix) sub = "MATRIX · " + sub;
        if (!p.phase.zones.empty()) {
            QStringList z;
            for (const auto& a : p.phase.zones) z << QString("[%1 %2 %3]").arg(a[0]).arg(a[1]).arg(a[2]);
            sub = QString("zones %1 ±%2° · ").arg(z.join(" ")).arg(p.phase.zoneTolDeg) + sub;
        }
        it->setData(Qt::UserRole + 1, sub);
        it->setData(Qt::UserRole + 2, p.phase.color);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(p.checked ? Qt::Checked : Qt::Unchecked);
        it->setToolTip(QString(Theme::css("<b>%1</b><br>%2<br>%3<br><span style='color:#8a98ad'>CIF name: %4</span>"))
                           .arg(p.phase.name.toHtmlEscaped(), p.phase.crystal.formula.toHtmlEscaped(), p.subtitle.toHtmlEscaped(),
                                p.phase.crystal.name.toHtmlEscaped()));
        m_phaseList->addItem(it);
    }
    if (cur >= 0 && cur < m_phaseList->count()) m_phaseList->setCurrentRow(cur);
}

void FourDTab::applyPhaseMeta(int i) {
    if (i < 0 || i >= int(m_phases.size())) return;
    const PhaseDef& d = m_phases[size_t(i)];
    if (m_bank)
        for (auto& ph : m_bank->phases)
            if (ph.id == d.key) ph.name = d.phase.name, ph.color = d.phase.color;
    refreshPhaseList();
    if (!m_matches.empty()) buildPhaseMaps();
    updateDpOverlay();
    updateRealOverlay();
    updateInfo();
}

void FourDTab::phaseMenu(const QPoint& pos) {
    QListWidgetItem* it = m_phaseList->itemAt(pos);
    if (!it) return;
    const int r = m_phaseList->row(it);
    QMenu m(this);
    m.addAction("Rename…", this, [this, it] { emit m_phaseList->itemDoubleClicked(it); });
    m.addAction("Colour…", this, [this, r] {
        const QColor c = QColorDialog::getColor(m_phases[size_t(r)].phase.color, this, "Phase colour");
        if (c.isValid()) {
            m_phases[size_t(r)].phase.color = c;
            applyPhaseMeta(r);
        }
    });
    m.addAction("Reset label", this, [this, r] {
        m_phases[size_t(r)].phase.name = m_phases[size_t(r)].autoLabel;
        applyPhaseMeta(r);
    });
    m.addSeparator();
    auto* mat = m.addAction("Matrix phase");
    mat->setCheckable(true);
    mat->setChecked(m_phases[size_t(r)].matrix);
    mat->setToolTip("For precipitates embedded in this phase: its pattern is found first and its spots removed;\n"
                    "the other phases are matched to the spots that remain. Without enough remaining spots\n"
                    "the pattern is matrix. Needed when a precipitate's pattern contains the matrix spots\n"
                    "(e.g. θ′ or δ′ in Al), which otherwise out-score the matrix everywhere.");
    connect(mat, &QAction::toggled, this, [this, r](bool on) {
        for (size_t i = 0; i < m_phases.size(); ++i) m_phases[i].matrix = on && int(i) == r;
        refreshPhaseList();
    });
    m.addAction("Allowed zone axes…", this, [this, r] { editZones(r); });
    m.addAction("Duplicate (separate orientation variant)", this, [this, r] { duplicatePhase(r); })
        ->setToolTip("A second copy of this phase with its own label, colour and zone axes, e.g. θ′ face-on ([001])\n"
                     "and θ′ edge-on ([100]) as two entries, so the phase map shows them in different colours.");
    m.setToolTipsVisible(true);
    m.addSeparator();
    m.addAction("Remove", this, [this, r] {
        m_phases.erase(m_phases.begin() + r);
        refreshPhaseList();
    });
    m.exec(m_phaseList->viewport()->mapToGlobal(pos));
}

std::vector<Acom::Phase> FourDTab::checkedPhases() const {
    std::vector<Acom::Phase> out;
    for (const auto& p : m_phases)
        if (p.checked) out.push_back(p.phase);
    return out;
}

void FourDTab::addFromLibrary() {
    auto& lib = CifLibrary::instance();
    QDialog dlg(this);
    dlg.setWindowTitle("Phases from the CIF library");
    dlg.resize(560, 480);
    auto* l = new QVBoxLayout(&dlg);
    auto* search = new QLineEdit;
    search->setPlaceholderText("Search: name, formula (e.g. Al2Cu), elements (\"Al Mg\"), space group…");
    l->addWidget(search);
    auto* list = new QListWidget;
    l->addWidget(list, 1);
    auto fill = [&lib, list](const QString& q) {
        list->clear();
        const auto entries = q.trimmed().isEmpty() ? lib.entries() : lib.search(q);
        for (const auto& e : entries) {
            auto* it = new QListWidgetItem(QString("%1  —  %2, %3   [%4]").arg(e.name, e.formula, e.spaceGroup, e.source));
            it->setData(Qt::UserRole, e.key);
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(Qt::Unchecked);
            if (!e.tags.isEmpty()) it->setToolTip("Packs: " + e.tags.join(", "));
            list->addItem(it);
        }
    };
    fill(QString());
    connect(search, &QLineEdit::textChanged, &dlg, fill);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    l->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() != Qt::Checked) continue;
        const QString key = list->item(i)->data(Qt::UserRole).toString();
        QString err;
        if (auto c = lib.load(key, &err)) {
            lib.touch(key);
            addPhase(*c, key);
        }
    }
}

void FourDTab::addPack() {
    auto& lib = CifLibrary::instance();
    const auto packs = lib.packs();
    QMenu menu(this);
    for (const auto& p : packs) {
        QAction* a = menu.addAction(QString("%1 (%2 phases)").arg(p.name).arg(p.phases.size()));
        a->setToolTip(p.description);
        connect(a, &QAction::triggered, this, [this, p] {
            auto& lib = CifLibrary::instance();
            QStringList missing;
            const QStringList keys = lib.installPack(p, &missing);
            // choose which of the pack's phases to use
            QDialog dlg(this);
            dlg.setWindowTitle(p.name);
            dlg.resize(520, 520);
            auto* l = new QVBoxLayout(&dlg);
            l->addWidget(new QLabel("Tick the phases to map (fewer phases = faster, fewer look-alikes):"));
            auto* list = new QListWidget;
            l->addWidget(list, 1);
            for (int i = 0; i < p.phases.size(); ++i) {
                const auto& ph = p.phases[i];
                const QString key = i < keys.size() ? keys[i] : ph.key;
                auto* it = new QListWidgetItem(QString("%1   (%2)").arg(ph.label, ph.group));
                it->setData(Qt::UserRole, key);
                it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
                it->setCheckState(Qt::Unchecked);
                list->addItem(it);
            }
            auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            l->addWidget(bb);
            connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
            connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
            if (dlg.exec() != QDialog::Accepted) return;
            for (int i = 0; i < list->count(); ++i) {
                if (list->item(i)->checkState() != Qt::Checked) continue;
                const QString key = list->item(i)->data(Qt::UserRole).toString();
                if (auto c = lib.load(key)) addPhase(*c, key, i < p.phases.size() ? p.phases[i].label : QString());
            }
        });
    }
    if (packs.isEmpty()) menu.addAction("No packs")->setEnabled(false);
    menu.exec(QCursor::pos());
}

void FourDTab::addCifFile() {
    const QStringList files = QFileDialog::getOpenFileNames(this, "CIF files", QDir::homePath(), "CIF (*.cif *.CIF)");
    for (const QString& f : files) {
        QString err;
        auto c = Cryst::loadCif(f, &err);
        if (!c) {
            QMessageBox::warning(this, "CIF", QFileInfo(f).fileName() + ": " + err);
            continue;
        }
        QFile file(f);
        QString key = f;
        if (file.open(QIODevice::ReadOnly)) {
            const QString k = CifLibrary::instance().store(file.readAll(), *c, QFileInfo(f).fileName(), f);
            if (!k.isEmpty()) key = k;
        }
        addPhase(*c, key);
    }
}

Acom::BankParams FourDTab::bankParams() const {
    Acom::BankParams p;
    p.stepDeg = m_tplStep->value();
    p.gmax = m_gmax->value();
    p.precessionDeg = m_ds->precessionDeg;
    p.wavelength = m_ds->wavelengthA();
    return p;
}

Acom::MatchParams FourDTab::matchParams() const {
    Acom::MatchParams p;
    p.tolRel = m_tolRel->value() / 100;
    p.fast = m_fastMatch && m_fastMatch->isChecked();
    p.precipMin = m_minScore->value();  // matrix mode: a precipitate needs this score on the spots left after the matrix
    int k = 0;
    for (const auto& ph : m_phases) {
        if (!ph.checked) continue;
        if (ph.matrix) p.matrixPhase = k;
        ++k;
    }
    return p;
}

QString FourDTab::bankSignature() const {
    const auto bp = bankParams();
    QString sig;
    for (const auto& ph : m_phases) {
        if (!ph.checked) continue;
        sig += ph.key;
        for (const auto& z : ph.phase.zones) sig += QString("|%1,%2,%3").arg(z[0]).arg(z[1]).arg(z[2]);
        if (!ph.phase.zones.empty()) sig += QString("±%1").arg(ph.phase.zoneTolDeg);
        sig += ";";
    }
    return sig + QString("%1/%2/%3/%4").arg(bp.stepDeg).arg(bp.gmax).arg(bp.precessionDeg).arg(bp.wavelength);
}

void FourDTab::applyCleanup() {
    m_matches = m_matchesRaw;
    if (m_cleanMap && m_cleanMap->isChecked()) {
        std::vector<uint8_t> mask;
        if (!m_phaseRoi.isEmpty()) {
            mask.assign(size_t(m_ds->scanW) * m_ds->scanH, 0);
            for (int y = m_phaseRoi.top(); y <= m_phaseRoi.bottom(); ++y)
                for (int x = m_phaseRoi.left(); x <= m_phaseRoi.right(); ++x)
                    if (x >= 0 && y >= 0 && x < m_ds->scanW && y < m_ds->scanH) mask[size_t(y) * m_ds->scanW + x] = 1;
        }
        Acom::majorityFilter(m_matches, m_ds->scanW, m_ds->scanH, mask.empty() ? nullptr : &mask);
    }
}

void FourDTab::duplicatePhase(int r) {
    if (r < 0 || r >= int(m_phases.size())) return;
    PhaseDef d = m_phases[size_t(r)];
    for (int n = 2;; ++n) {  // unique key (bank / colour bookkeeping) and label
        const QString k = m_phases[size_t(r)].key + QString("#%1").arg(n);
        bool used = false;
        for (const auto& p : m_phases) used |= p.key == k;
        if (!used) {
            d.key = k;
            break;
        }
    }
    d.phase.id = d.key;
    d.matrix = false;
    QString l = d.phase.name + " (variant)";
    for (int n = 2;; ++n) {
        bool clash = false;
        for (const auto& p : m_phases) clash |= p.phase.name == l;
        if (!clash) break;
        l = d.phase.name + QString(" (variant %1)").arg(n);
    }
    d.phase.name = l;
    d.autoLabel = l;
    d.phase.color = kPhaseColors[m_phases.size() % 8];
    m_phases.insert(m_phases.begin() + r + 1, d);
    if (!m_phasePalette.isEmpty()) applyPhasePalette(m_phasePalette, false);
    else refreshPhaseList();
}

void FourDTab::editZones(int r) {
    if (r < 0 || r >= int(m_phases.size())) return;
    auto& ph = m_phases[size_t(r)].phase;
    QDialog dlg(this);
    dlg.setWindowTitle("Allowed zone axes — " + ph.name);
    auto* l = new QVBoxLayout(&dlg);
    auto* info = new QLabel("Only beam directions near these zone axes [uvw] (and their symmetry equivalents) are matched,\n"
                            "e.g. from the orientation relationship with the matrix. Separate axes with ';' — digits may be\n"
                            "written together (001; 100) or with spaces/commas (4 0 1; 1,0,-1). Empty = all orientations.");
    l->addWidget(info);
    auto* edit = new QLineEdit;
    QStringList cur;
    for (const auto& z : ph.zones) cur << QString("%1 %2 %3").arg(z[0]).arg(z[1]).arg(z[2]);
    edit->setText(cur.join("; "));
    edit->setPlaceholderText("e.g. 001; 100");
    l->addWidget(edit);
    auto* f = new QFormLayout;
    auto* tol = new QDoubleSpinBox;
    tol->setRange(0.5, 20);
    tol->setDecimals(1);
    tol->setSuffix("°");
    tol->setValue(ph.zoneTolDeg);
    f->addRow("Tolerance", tol);
    l->addLayout(f);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    l->addWidget(bb);
    if (dlg.exec() != QDialog::Accepted) return;
    std::vector<std::array<int, 3>> zones;
    QStringList bad;
    for (QString t : edit->text().split(';', Qt::SkipEmptyParts)) {
        t = t.trimmed();
        QStringList parts = t.split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts);
        if (parts.size() == 1) {  // "001", "-110": one digit per index
            parts.clear();
            const QString c = t;
            for (int i = 0; i < c.size(); ++i) {
                if (c[i] == '-' && i + 1 < c.size()) parts << c.mid(i, 2), ++i;
                else parts << QString(c[i]);
            }
        }
        bool ok0, ok1, ok2;
        if (parts.size() == 3) {
            const int u = parts[0].toInt(&ok0), v = parts[1].toInt(&ok1), w = parts[2].toInt(&ok2);
            if (ok0 && ok1 && ok2 && (u || v || w)) {
                zones.push_back({u, v, w});
                continue;
            }
        }
        bad << t;
    }
    if (!bad.isEmpty()) {
        QMessageBox::warning(this, "Zone axes", "Not understood: " + bad.join(", ") + "\nUse three indices per axis, e.g. 001 or 4 0 1.");
        return;
    }
    ph.zones = zones;
    ph.zoneTolDeg = tol->value();
    refreshPhaseList();
}

void FourDTab::phasePaletteMenu() {
    Palettes::reload();
    const auto all = Palettes::all();
    QMenu m(this);
    PaletteMenu::fill(m, all, m_phasePalette, [this](const QString& key) { applyPhasePalette(key, true); });
    m.addSeparator();
    m.addAction("OpenTEM default colours", this, [this] { applyPhasePalette(QString(), true); });
    m.addAction("Add your own palettes… (open the palette folder)", this, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(Palettes::userDir())); });
    m.exec(m_paletteBtn->mapToGlobal(QPoint(0, m_paletteBtn->height())));
}

void FourDTab::applyPhasePalette(const QString& key, bool remember) {
    m_phasePalette = Palettes::find(key) ? key : QString();
    if (remember) QSettings().setValue("fourd/palette", m_phasePalette);
    const Palettes::Palette* p = Palettes::find(m_phasePalette);
    const int n = int(m_phases.size());
    const QList<QColor> cols = p && n > 0 ? Palettes::pickForMaps(*p, n) : QList<QColor>();
    for (int i = 0; i < n; ++i) m_phases[size_t(i)].phase.color = i < cols.size() ? cols[i] : kPhaseColors[i % 8];
    m_paletteBtn->setToolTip("Phase colours: " + (p ? p->key() : QString("OpenTEM default")) +
                             (p && !p->description.isEmpty() ? "\n" + p->description : QString()));
    if (m_bank)
        for (auto& bp : m_bank->phases)
            for (const auto& d : m_phases)
                if (bp.id == d.key) bp.color = d.phase.color;
    refreshPhaseList();
    if (!m_matches.empty()) buildPhaseMaps();
    updateDpOverlay();
    updateRealOverlay();
    updateInfo();
}

void FourDTab::indexMeanPattern() {
    if (!m_hasStats) return;
    auto phases = checkedPhases();
    if (phases.empty()) {
        QMessageBox::information(this, "Phases", "Add (and tick) at least one phase: Library…, Pack… or CIF….");
        return;
    }
    // pattern: region mean if shown, else the mean pattern
    const bool region = m_dpShow->currentIndex() == ShowRegion && !m_regionMean.empty();
    std::vector<FourD::Peak> peaks = m_meanPeaks;
    if (region) {
        auto p = peakParams(m_regionN);
        p.maxPeaks = std::max(p.maxPeaks, 120);
        peaks = FourD::findPeaks(m_regionMean.data(), m_ds->dpW, m_ds->dpH, p);
    }
    double bx, by;
    FourD::directBeam(peaks.data(), int(peaks.size()), m_st.cx, m_st.cy, 15, &bx, &by);
    const auto bp = bankParams();
    const QString sig = bankSignature();
    auto old = (sig == m_bankSig) ? m_bank : nullptr;
    auto bank = std::make_shared<std::shared_ptr<Acom::Bank>>(old);
    auto match = std::make_shared<Acom::Match>();
    auto cal = std::make_shared<double>(m_ds->dpCal);
    const double range = m_calRange->value() / 100;
    const auto mp = matchParams();
    runJob("Indexing the mean pattern…", [phases, bp, bank, match, cal, peaks, bx, by, range, mp](FourD::Job& j) {
               if (!*bank) *bank = std::make_shared<Acom::Bank>(Acom::buildBank(phases, bp, &j));
               if (range > 0) *cal = Acom::calibrate(**bank, peaks, bx, by, *cal, range, mp, match.get());
               else *match = Acom::matchSpots(**bank, Acom::toSpots(peaks.data(), int(peaks.size()), bx, by, *cal, bp.gmax), mp);
           },
           [this, bank, match, cal, sig, region] {
               m_bank = *bank;
               m_bankSig = sig;
               m_meanMatch = *match;
               m_showMeanMatch = true;
               const double before = m_ds->dpCal;
               if (std::abs(*cal - before) > 1e-12) m_cal->setValue(*cal);  // updates m_ds->dpCal and the views
               if (m_meanMatch.tmpl >= 0) {
                   const auto& ph = m_bank->phases[size_t(m_meanMatch.phase)];
                   m_phaseInfo->setText(QString("%1: <b>%2 %3</b>, in-plane %4°, score %5 (next phase %6). Calibration %7 1/Å per px (%8 %).")
                                            .arg(region ? "Region mean" : "Mean pattern").arg(ph.name.toHtmlEscaped())
                                            .arg(Acom::zoneString(ph.crystal, m_bank->t[size_t(m_meanMatch.tmpl)].dir)).arg(m_meanMatch.angle, 0, 'f', 1)
                                            .arg(m_meanMatch.score, 0, 'f', 2).arg(m_meanMatch.other, 0, 'f', 2).arg(*cal, 0, 'g', 6)
                                            .arg(QString::asprintf("%+.1f", 100 * (*cal / before - 1))));
               } else {
                   m_phaseInfo->setText("No match.");
               }
               if (!region && m_dpShow->currentIndex() != ShowMean) m_dpShow->setCurrentIndex(ShowMean);
               m_ovSim->setChecked(true);
               updateDpOverlay();
           });
}

void FourDTab::computePhases() {
    if (!m_hasStats) return;
    auto phases = checkedPhases();
    if (phases.empty()) {
        QMessageBox::information(this, "Phases", "Add (and tick) at least one phase: Library…, Pack… or CIF….");
        return;
    }
    if (!checkRegion()) return;
    QRect roi;
    auto mask = std::make_shared<std::vector<uint8_t>>(analysisMask(&roi));
    if (!peaksCover(*mask)) {
        findAllPeaksThen([this] { computePhases(); });
        return;
    }
    const auto bp = bankParams();
    const QString sig = bankSignature();
    auto old = (sig == m_bankSig) ? m_bank : nullptr;
    auto bank = std::make_shared<std::shared_ptr<Acom::Bank>>(old);
    auto res = std::make_shared<std::vector<Acom::Match>>();
    auto peaks = std::make_shared<FourD::PeakList>(m_peaks);
    const double cx = m_st.cx, cy = m_st.cy, br = std::max(6.0, 1.5 * m_st.bfRadius), cal = m_ds->dpCal;
    const auto mp = matchParams();
    const int W = m_ds->scanW;
    runJob(QString("Matching %1 patterns against %2 phase(s)…").arg(m_ds->frames).arg(phases.size()),
           [phases, bp, bank, res, peaks, cx, cy, br, cal, mp, W, mask](FourD::Job& j) {
               if (!*bank) *bank = std::make_shared<Acom::Bank>(Acom::buildBank(phases, bp));
               *res = Acom::matchAll(**bank, *peaks, cx, cy, br, cal, mp, &j, W, mask->empty() ? nullptr : mask.get());
           },
           [this, bank, res, sig, cal, roi] {
               m_bank = *bank;
               m_bankSig = sig;
               m_matchesRaw = std::move(*res);
               m_phaseRoi = roi;
               applyCleanup();
               m_matchCal = cal;
               buildPhaseMaps();
               showMap("Phase");
           });
}

void FourDTab::buildPhaseMaps() {
    if (m_matches.empty() || !m_bank) return;
    const int W = m_ds->scanW, H = m_ds->scanH, N = W * H;
    const double minS = m_minScore->value();
    const auto& phases = m_bank->phases;
    QImage ph(W, H, QImage::Format_RGB32), ipf(W, H, QImage::Format_RGB32);
    std::vector<float> idx(static_cast<size_t>(N), -1.f), score(static_cast<size_t>(N)), rel(static_cast<size_t>(N)), ang(static_cast<size_t>(N));
    std::vector<int> cnt(phases.size(), 0), cubicCnt(phases.size(), 0);
    int unindexed = 0;
    const QRect roi = m_phaseRoi;
    const int Nr = roi.isEmpty() ? N : roi.width() * roi.height();  // fractions refer to the analysed region
    for (int i = 0; i < N && i < int(m_matches.size()); ++i) {
        const auto& m = m_matches[size_t(i)];
        const int x = i % W, y = i / W;
        if (!roi.isEmpty() && !roi.contains(x, y)) {
            ph.setPixel(x, y, qRgb(0, 0, 0));
            ipf.setPixel(x, y, qRgb(0, 0, 0));
            continue;
        }
        score[size_t(i)] = m.score;
        rel[size_t(i)] = 100 * m.reliability();
        ang[size_t(i)] = m.angle;
        if (m.tmpl < 0 || m.score < minS) {
            ph.setPixel(x, y, qRgb(0, 0, 0));
            ipf.setPixel(x, y, qRgb(0, 0, 0));
            ++unindexed;
            continue;
        }
        idx[size_t(i)] = float(m.phase);
        ++cnt[size_t(m.phase)];
        ph.setPixel(x, y, phases[size_t(m.phase)].color.rgb());
        ipf.setPixel(x, y, Acom::ipfColor(phases[size_t(m.phase)], m_bank->t[size_t(m.tmpl)].dir).rgb());
    }
    Map pm;
    pm.name = "Phase";
    pm.kind = Rgb;
    pm.rgb = ph;
    pm.img = makeMapImage(idx, "Phase index (−1 = not indexed)");
    pm.unit = "phase index";
    QStringList summary;
    for (size_t p = 0; p < phases.size(); ++p) {
        const QString t = QString("%1 %2 %").arg(phases[p].name).arg(100.0 * cnt[p] / Nr, 0, 'f', 1);
        pm.chips << qMakePair(t, phases[p].color);
        pm.rows.push_back({phases[p].name, phases[p].color, 100.0 * cnt[p] / Nr, false});
        summary << QString("<span style='color:%1'>■</span> %2").arg(phases[p].color.name(), t.toHtmlEscaped());
    }
    if (unindexed) {
        pm.chips << qMakePair(QString("not indexed %1 %").arg(100.0 * unindexed / Nr, 0, 'f', 1), QColor(0, 0, 0));
        pm.rows.push_back({"not indexed", QColor(0, 0, 0), 100.0 * unindexed / Nr, true});
        summary << QString("not indexed %1 %").arg(100.0 * unindexed / Nr, 0, 'f', 1);
    }
    pm.roi = roi;
    setMap(pm);
    Map om;
    om.name = "Orientation (beam direction, IPF)";
    om.kind = Rgb;
    om.rgb = ipf;
    om.img = makeMapImage(score, "Match score");
    om.unit = "score";
    int best = 0;
    for (size_t p = 0; p < phases.size(); ++p)
        if (cnt[p] > cnt[size_t(best)]) best = int(p);
    om.legendPhase = best;
    om.roi = roi;
    setMap(om);
    auto roiMap = [roi](Map m) {
        m.roi = roi;
        return m;
    };
    setMap(roiMap(grayMap("Match score", score, "", 0.5, 99.5)));
    setMap(roiMap(grayMap("Phase reliability", rel, "%", 0, 100)));
    setMap(roiMap(grayMap("In-plane rotation", ang, "°", 0, 100)));
    m_phaseInfo->setText(QString(roi.isEmpty() ? "Phase map: " : QString("Phase map of the region %1×%2 at (%3, %4): ").arg(roi.width()).arg(roi.height()).arg(roi.x()).arg(roi.y())) + summary.join(" · ") +
                         QString(". Calibration %1 1/Å per px. Orientation colours: beam direction in the crystal (IPF), legend for %2.")
                             .arg(m_matchCal, 0, 'g', 6).arg(phases[size_t(best)].name.toHtmlEscaped()));
    updateInfo();
}

// ================================================================= export
QImage FourDTab::renderMap(const Map& m) const {
    if (m.kind == Rgb) return m.rgb;
    return Render::toQImage(*m.img, m.disp);
}

// Map as saved: enlarged (nearest neighbour, ≥ 512 px) with scale bar, colour bar or legend.
static QImage renderAnnotated(const QImage& base, const ImageData& img, bool plate, bool cbar, bool div, const DisplayParams& d, const QString& unit,
                              const std::vector<FourDTab::LegendRow>& rows, const QImage& legend, const QString& ipfTitle, const QRect& roi) {
    const int s = std::max(1, int(std::ceil(512.0 / std::max(1, std::min(base.width(), base.height())))));
    QImage out = base.convertToFormat(QImage::Format_RGB32).scaled(base.width() * s, base.height() * s, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    QPainter p(&out);
    const QRectF area(0, 0, out.width(), out.height());
    dimOutside(p, QTransform::fromScale(s, s), area, roi);
    Render::scaleBar(p, area, img, s, 1.4, Render::SbBottomLeft, QPointF(0.04, 0.85), 1.0, plate);
    if (cbar) drawColourBar(p, area, d, unit, div);
    drawPhaseLegend(p, area, rows);
    drawIpfLegend(p, area, legend, ipfTitle);
    return out;
}

void FourDTab::saveCurrentMap() {
    if (m_mapIdx < 0 || m_mapIdx >= int(m_maps.size())) return;
    const Map& m = m_maps[size_t(m_mapIdx)];
    const QString base = QFileInfo(m_ds->path).completeBaseName();
    QString path = QFileDialog::getSaveFileName(this, "Save map", QFileInfo(m_ds->path).absolutePath() + "/" + safe(base + " - " + m.name) + ".png", "PNG (*.png)");
    if (path.isEmpty()) return;
    if (!path.endsWith(".png", Qt::CaseInsensitive)) path += ".png";
    QString err;
    QImage legend;
    QString ipfTitle;
    if (m.legendPhase >= 0 && m_bank && m.legendPhase < int(m_bank->phases.size())) {
        legend = Acom::ipfLegend(m_bank->phases[size_t(m.legendPhase)], 140);
        ipfTitle = m_bank->phases[size_t(m.legendPhase)].name;
    }
    bool ok = renderAnnotated(renderMap(m), *m.img, m.kind != Gray, m.kind != Rgb, m.kind == Diverging, m.disp, m.unit, m.rows, legend, ipfTitle, m.roi).save(path);
    if (!ok) err = "Could not write " + path;
    if (ok) ok = Export::tiffFloat(path.left(path.size() - 4) + ".tif", *m.img, &err);
    if (!ok) QMessageBox::warning(this, "Save map", err.isEmpty() ? "Could not write " + path : err);
}

bool FourDTab::saveAllMapsTo(const QString& dir, const QString& base, QString* err) const {
    QDir().mkpath(dir);
    for (const Map& m : m_maps) {
        const QString stem = dir + "/" + safe(base + " - " + m.name);
        QImage legend;
        QString ipfTitle;
        if (m.legendPhase >= 0 && m_bank && m.legendPhase < int(m_bank->phases.size())) {
            legend = Acom::ipfLegend(m_bank->phases[size_t(m.legendPhase)], 140);
            ipfTitle = m_bank->phases[size_t(m.legendPhase)].name;
        }
        bool ok = renderAnnotated(renderMap(m), *m.img, m.kind != Gray, m.kind != Rgb, m.kind == Diverging, m.disp, m.unit, m.rows, legend, ipfTitle, m.roi).save(stem + ".png");
        if (!ok && err) *err = "Could not write " + stem + ".png";
        if (ok) ok = Export::tiffFloat(stem + ".tif", *m.img, err);
        if (!ok) return false;
    }
    if (m_dpImg) Render::toQImage(*m_dpImg, m_dpDisp).save(dir + "/" + safe(base + " - " + m_dpImg->title) + ".png");
    // one row per scan position
    QFile f(dir + "/" + safe(base + " - 4D-STEM maps") + ".csv");
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (err) *err = "Cannot write " + f.fileName();
        return false;
    }
    QTextStream ts(&f);
    ts << "x,y,x_nm,y_nm";
    std::vector<const Map*> cols;
    for (const Map& m : m_maps)
        if (m.kind != Rgb) {
            cols.push_back(&m);
            ts << ",\"" << m.name << (m.unit.isEmpty() ? "" : " (" + m.unit + ")") << "\"";
        }
    const bool ph = !m_matches.empty() && m_bank;
    if (ph) ts << ",phase,zone_axis,in_plane_deg,score,reliability";
    ts << "\n";
    const int W = m_ds->scanW, H = m_ds->scanH;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int i = y * W + x;
            ts << x << "," << y << "," << x * m_ds->scanStepNm << "," << y * m_ds->scanStepNm;
            for (const Map* m : cols) ts << "," << m->img->px[size_t(i)];
            if (ph) {
                const auto& mt = m_matches[size_t(i)];
                if (mt.tmpl >= 0 && mt.score >= m_minScore->value()) {
                    const auto& p = m_bank->phases[size_t(mt.phase)];
                    ts << ",\"" << p.name << "\",\"" << Acom::zoneString(p.crystal, m_bank->t[size_t(mt.tmpl)].dir) << "\"," << mt.angle << "," << mt.score
                       << "," << mt.reliability();
                } else {
                    ts << ",,,,," ;
                }
            }
            ts << "\n";
        }
    return true;
}

void FourDTab::saveAllMaps() {
    const QString dir = QFileDialog::getExistingDirectory(this, "Folder for the maps", QFileInfo(m_ds->path).absolutePath());
    if (dir.isEmpty()) return;
    QString err;
    if (!saveAllMapsTo(dir, QFileInfo(m_ds->path).completeBaseName(), &err)) QMessageBox::warning(this, "Save maps", err);
}

// ================================================================= main-window interface
ImagePtr FourDTab::selectedImage() const {
    if (m_focusDp) return m_dpImg;
    if (m_mapIdx >= 0 && m_mapIdx < int(m_maps.size())) return m_maps[size_t(m_mapIdx)].img;
    return nullptr;
}

DisplayParams FourDTab::selectedDisplay() const {
    if (m_focusDp) return m_dpDisp;
    if (m_mapIdx >= 0 && m_mapIdx < int(m_maps.size())) return m_maps[size_t(m_mapIdx)].disp;
    return {};
}

void FourDTab::setSelectedDisplay(const DisplayParams& d) {
    if (m_focusDp) {
        m_dpDisp = d;
        m_dpUserLevels = true;
        m_dp->setDisplay(d);
        return;
    }
    if (m_mapIdx < 0 || m_mapIdx >= int(m_maps.size())) return;
    m_maps[size_t(m_mapIdx)].disp = d;
    m_real->setDisplay(d);
    updateRealOverlay();  // colour bar range
}

QList<QPair<QString, QString>> FourDTab::properties() const {
    auto p = m_ds->properties;
    p << qMakePair(QString("§Analysis"), QString());
    p << qMakePair(QString("Scan positions used"), QString("%1 × %2 (row stride %3)").arg(m_ds->scanW).arg(m_ds->scanH).arg(m_ds->rowStride));
    p << qMakePair(QString("Calibration in use"), QString("%1 1/Å per px").arg(m_ds->dpCal, 0, 'g', 6));
    if (m_hasStats) p << qMakePair(QString("Direct beam"), QString("(%1, %2) px, disk radius %3 px").arg(m_st.cx, 0, 'f', 2).arg(m_st.cy, 0, 'f', 2).arg(m_st.bfRadius, 0, 'f', 1));
    if (!m_peaks.empty()) p << qMakePair(QString("Bragg peaks"), QString("%1 (%2 per pattern)").arg(m_peaks.peaks.size()).arg(double(m_peaks.peaks.size()) / m_ds->frames, 0, 'f', 1));
    if (m_refUsed.valid() && !m_fits.empty()) {
        const double c = m_ds->dpCal;
        p << qMakePair(QString("Strain reference g1"), QString("%1 1/Å").arg(std::hypot(m_refUsed.g1x, m_refUsed.g1y) * c, 0, 'f', 4));
        p << qMakePair(QString("Strain reference g2"), QString("%1 1/Å").arg(std::hypot(m_refUsed.g2x, m_refUsed.g2y) * c, 0, 'f', 4));
    }
    if (m_bank)
        for (const auto& ph : m_bank->phases) p << qMakePair(QString("Phase"), ph.name + "  (" + PhaseLabel::spaceGroup(ph.crystal.spaceGroup) + ")");
    return p;
}

QList<Figure::Panel> FourDTab::figurePanels() const {
    QList<Figure::Panel> out;
    for (int i = 0; i < m_nPanels; ++i) {
        const int mi = m_panels[i].map;
        if (mi < 0 || mi >= int(m_maps.size())) continue;
        const Map& m = m_maps[size_t(mi)];
        Figure::Panel p;
        p.image = renderMap(m);
        p.scaleX = m.img->scaleX;
        p.title = m.name;
        if (m.kind != Rgb) {
            p.cb.kind = Figure::ColorBar::Lut;
            p.cb.colormap = m.disp.colormap;
            p.cb.vmin = m.disp.vmin;
            p.cb.vmax = m.disp.vmax;
            p.cb.label = m.unit;
        }
        p.chips = m.chips;
        out << p;
    }
    if (m_dpImg) {
        Figure::Panel p;
        p.image = Render::toQImage(*m_dpImg, m_dpDisp);
        p.scaleX = m_dpImg->scaleX;
        p.reciprocal = true;
        p.title = m_dpImg->title;
        auto ov = m_dpOv;
        if (ov) p.overlay = [ov, w = m_dpImg->width, h = m_dpImg->height](QPainter& pa, const QTransform& T) { ov(pa, T, T.mapRect(QRectF(0, 0, w, h))); };
        out << p;
    }
    return out;
}

QList<ImagePtr> FourDTab::rawImages() const {
    QList<ImagePtr> out;
    if (m_mapIdx >= 0 && m_mapIdx < int(m_maps.size())) out << m_maps[size_t(m_mapIdx)].img;
    if (m_dpImg) out << m_dpImg;
    return out;
}

// ================================================================= scripted test helpers
void FourDTab::testRunAll(const QStringList& cifs) {
    waitIdle();
    findAllPeaks();
    waitIdle();
    if (m_ref.valid()) computeStrain();  // (amorphous / no lattice: computeStrain would ask with a dialog)
    waitIdle();
    for (const QString& f : cifs)
        if (auto c = Cryst::loadCif(f, nullptr)) addPhase(*c, f);
    // test hooks (same syntax as --fourdtest): FD_MATRIX=i, FD_ZONES="1=4,0,1;2=0,0,1/1,0,0", FD_ZTOL, FD_CLEAN, FD_PALETTE=key
    if (qEnvironmentVariableIsSet("FD_DUP")) duplicatePhase(qEnvironmentVariable("FD_DUP").toInt());
    if (qEnvironmentVariableIsSet("FD_MATRIX")) {
        const int mi = qEnvironmentVariable("FD_MATRIX").toInt();
        for (size_t i = 0; i < m_phases.size(); ++i) m_phases[i].matrix = int(i) == mi;
    }
    for (const QString& e : qEnvironmentVariable("FD_ZONES").split(';', Qt::SkipEmptyParts)) {
        const QStringList kv = e.split('=');
        const int pi = kv[0].toInt();
        if (kv.size() != 2 || pi < 0 || pi >= int(m_phases.size())) continue;
        for (const QString& z : kv[1].split('/')) {
            const QStringList u = z.split(',');
            if (u.size() == 3) m_phases[size_t(pi)].phase.zones.push_back({u[0].toInt(), u[1].toInt(), u[2].toInt()});
        }
        if (qEnvironmentVariableIsSet("FD_ZTOL")) m_phases[size_t(pi)].phase.zoneTolDeg = qEnvironmentVariable("FD_ZTOL").toDouble();
    }
    if (qEnvironmentVariableIsSet("FD_CLEAN")) m_cleanMap->setChecked(true);
    {  // FD_LABELS="Al|T₁|…", FD_COLORS="#faf0e6|#228b22|…" (per phase, in list order)
        const QStringList labs = qEnvironmentVariable("FD_LABELS").split('|', Qt::SkipEmptyParts);
        const QStringList cols = qEnvironmentVariable("FD_COLORS").split('|', Qt::SkipEmptyParts);
        for (size_t i = 0; i < m_phases.size(); ++i) {
            if (int(i) < labs.size()) m_phases[i].phase.name = labs[int(i)];
            if (int(i) < cols.size()) m_phases[i].phase.color = QColor(cols[int(i)]);
        }
    }
    if (qEnvironmentVariableIsSet("FD_PALETTE")) applyPhasePalette(qEnvironmentVariable("FD_PALETTE"), false);
    refreshPhaseList();
    if (!m_phases.empty()) {
        indexMeanPattern();
        waitIdle();
        computePhases();
        waitIdle();
    }
    m_detMode->setCurrentIndex(DetADF);
    waitIdle();
    m_detMode->setCurrentIndex(DetBF);
    waitIdle();
    // bright-field disk moved onto a strong spot: must be named dark field
    for (const auto& q : m_meanPeaks)
        if (std::hypot(q.x - m_st.cx, q.y - m_st.cy) > 3 * m_st.bfRadius) {
            m_detX->setValue(q.x);
            m_detY->setValue(q.y);
            break;
        }
    waitIdle();
    m_detX->setValue(m_st.cx);
    m_detY->setValue(m_st.cy);
    waitIdle();
}

void FourDTab::testRegion(const QRect& r) {
    waitIdle();
    m_region = r;
    m_regionOnly->setChecked(true);
    m_peaks = FourD::PeakList();
    m_peakMask.clear();
    m_fits.clear();
    m_matches.clear();
    m_matchesRaw.clear();
    QElapsedTimer t;
    t.start();
    computeStrain();
    waitIdle();
    const qint64 ts = t.restart();
    computePhases();
    waitIdle();
    std::printf("region %d×%d at (%d,%d): peaks+strain %.2f s, phases %.2f s\n", r.width(), r.height(), r.x(), r.y(), ts / 1000.0, t.elapsed() / 1000.0);
    std::printf("  %s\n  %s\n", qPrintable(QString(m_strainInfo->text()).remove(QRegularExpression("<[^>]*>"))),
                qPrintable(QString(m_phaseInfo->text()).remove(QRegularExpression("<[^>]*>"))));
}

void FourDTab::testPanels(int n, const QString& png) {
    setPanelCount(n);
    const int cols = n == 4 ? 2 : n == 6 ? 3 : n, rows = (n + cols - 1) / cols;
    const int s = std::max(1, 360 / std::max(m_ds->scanW, m_ds->scanH)), tw = m_ds->scanW * s, th = m_ds->scanH * s;
    QImage out(cols * (tw + 8), rows * (th + 30), QImage::Format_RGB32);
    out.fill(QColor(24, 30, 38));
    QPainter p(&out);
    QStringList names;
    for (int i = 0; i < n; ++i) {
        const Map& m = m_maps[size_t(m_panels[i].map)];
        names << m.name;
        const QPointF o((i % cols) * (tw + 8), (i / cols) * (th + 30) + 26);
        p.setPen(QColor(220, 228, 240));
        p.drawText(o + QPointF(2, -8), m.name + (m.detail.isEmpty() ? "" : "  " + m.detail));
        QImage img = renderMap(m).convertToFormat(QImage::Format_RGB32).scaled(tw, th);
        QPainter q(&img);
        if (m_panels[i].overlay) m_panels[i].overlay(q, QTransform::fromScale(s, s), QRectF(0, 0, tw, th));
        q.end();
        p.drawImage(o, img);
    }
    p.end();
    out.save(png);
    std::printf("panels (%d): %s\n", n, qPrintable(names.join(" | ")));
}

void FourDTab::testSaveViews(const QString& prefix) {
    // the GL views are never shown off-screen: render what they would show
    if (m_dpImg) {
        // 4× (as the map), overlay drawn at that resolution: crisp spots and labels for figures
        const int k = 4;
        QImage img = Render::toQImage(*m_dpImg, m_dpDisp).convertToFormat(QImage::Format_RGB32)
                         .scaled(m_dpImg->width * k, m_dpImg->height * k, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        if (m_dpOv) m_dpOv(p, QTransform::fromScale(k, k), QRectF(0, 0, img.width(), img.height()));
        p.end();
        img.save(prefix + "_dp.png");
    }
    if (m_mapIdx >= 0 && m_mapIdx < int(m_maps.size())) {
        QImage img = renderMap(m_maps[size_t(m_mapIdx)]).convertToFormat(QImage::Format_RGB32).scaled(m_ds->scanW * 4, m_ds->scanH * 4);
        QPainter p(&img);
        if (m_realOv) m_realOv(p, QTransform::fromScale(4, 4), QRectF(0, 0, img.width(), img.height()));
        p.end();
        img.save(prefix + "_map.png");
    }
    if (m_info) {
        QFile f(prefix + "_info.txt");
        if (f.open(QIODevice::WriteOnly)) f.write(m_info->text().toUtf8() + "\n" + m_phaseInfo->text().toUtf8() + "\n" + m_strainInfo->text().toUtf8() + "\n" + m_dsInfo->text().toUtf8() + "\n");
    }
}
