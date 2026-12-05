#include "InSituTab.h"
#include "ImageView.h"
#include "ProcessingPanel.h"
#include "SpectrumView.h"
#include "Theme.h"
#include "core/Colormaps.h"
#include "core/Expr.h"
#include "core/Processing.h"
#include "core/Units.h"
#include "io/Export.h"
#include "io/Figure.h"
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QMenu>
#include <QTableWidget>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QPointer>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <cmath>
#include <cstdio>

using namespace InSitu;

namespace {

QString ffmpegPath() {
    QString p = QStandardPaths::findExecutable("ffmpeg");
    if (p.isEmpty())
        for (const char* c : {"/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg", "/usr/bin/ffmpeg"})
            if (QFileInfo::exists(c)) return c;
    return p;
}

QIcon colorIcon(const QColor& c) {
    QPixmap pm(14, 14);
    pm.fill(c);
    return QIcon(pm);
}

// formats offered for export: label, extension, ffmpeg codec arguments
struct Fmt { const char* label; const char* ext; };
const Fmt kFormats[] = {{"MP4 (H.264) — PowerPoint, web", "mp4"},
                        {"WebM (VP9)", "webm"},
                        {"Animated GIF", "gif"},
                        {"AVI (Motion JPEG) — older software", "avi"},
                        {"PNG frames (folder)", ""}};
}  // namespace

InSituTab::InSituTab(std::shared_ptr<Movie> movie, QWidget* parent) : QWidget(parent), m_movie(std::move(movie)) {
    m_loadW = new QFutureWatcher<ImagePtr>(this);
    connect(m_loadW, &QFutureWatcher<ImagePtr>::finished, this, [this] {
        ImagePtr img = m_loadW->result();
        const int k = m_loading;
        m_loading = -1;
        if (m_loadingGen != m_gen) {  // detector / drift / filters changed while loading
            img.reset();
            if (m_pending < 0) m_pending = m_cur;
        }
        if (img) {
            m_cache[k] = img;
            m_cacheOrder.push_back(k);
            while (m_cacheOrder.size() > 24) {
                m_cache.erase(m_cacheOrder.front());
                m_cacheOrder.pop_front();
            }
            if (k == m_cur) present(img);
        }
        if (m_pending >= 0) {
            const int p = m_pending;
            m_pending = -1;
            request(p);
        }
    });
    m_loadW2 = new QFutureWatcher<ImagePtr>(this);
    connect(m_loadW2, &QFutureWatcher<ImagePtr>::finished, this, [this] {
        ImagePtr img = m_loadW2->result();
        const int k = m_loading2;
        m_loading2 = -1;
        if (m_loadingGen2 != m_gen) {
            img.reset();
            if (m_pending2 < 0) m_pending2 = m_cur;
        }
        if (img) {
            m_cache2[k] = img;
            m_cacheOrder2.push_back(k);
            while (m_cacheOrder2.size() > 12) {
                m_cache2.erase(m_cacheOrder2.front());
                m_cacheOrder2.pop_front();
            }
            if (k == m_cur) present2(img);
        }
        if (m_pending2 >= 0) {
            const int p = m_pending2;
            m_pending2 = -1;
            request2(p);
        }
    });
    m_timer = new QTimer(this);
    buildUi();
    restoreState();
    restoreFilters();
    if (qEnvironmentVariableIsSet("BV_SPLIT"))  // screenshot hook: BV_SPLIT=<right choice: 2·detector + 1 without filters>
        QTimer::singleShot(0, this, [this] { setSplit(true, qEnvironmentVariableIntValue("BV_SPLIT")); });
    if (m_detCombo) {
        const QString det = QSettings().value("insitu/files/" + QString(m_movie->path).replace('/', '|') + "/detector").toString();
        const int i = m_movie->detectors.indexOf(det);
        if (i >= 0 && i != m_movie->detector) setDetector(i);
    }
    if (!m_log) {
        const QStringList logs = findLogs(m_movie->path);
        if (!logs.isEmpty()) loadLog(logs.first());
    }
    rebuildChannels();
    if (m_syncLabel) m_syncLabel();
    refreshInfo();
    refreshPlots(true);
    refreshExportInfo();
    showFrame(0);
    startTimes();
}

InSituTab::~InSituTab() {
    m_abort = true;
    m_timer->stop();
    m_job.waitForFinished();
    m_loadW->waitForFinished();
    saveState();
}

QList<ImageView*> InSituTab::views() const { return {m_view, m_view2}; }
QString InSituTab::title() const {
    // several groups of series in one file (e.g. a STEM scan and a camera movie): name the detectors
    if (m_movie->groups > 1 && !m_movie->detectors.join("").isEmpty()) return "In situ: " + m_movie->detectors.join(" / ");
    return "In situ: " + m_movie->name;
}

// ---------------------------------------------------------------- UI
void InSituTab::buildUi() {
    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto* split = new QSplitter(Qt::Horizontal);
    root->addWidget(split);

    auto* left = new QWidget;
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(4, 4, 4, 4);
    lv->setSpacing(4);

    // progress row (long jobs)
    m_progBox = new QWidget;
    auto* pb = new QHBoxLayout(m_progBox);
    pb->setContentsMargins(0, 0, 0, 0);
    m_progLabel = new QLabel;
    m_prog = new QProgressBar;
    m_prog->setTextVisible(true);
    m_cancel = new QPushButton("Cancel");
    connect(m_cancel, &QPushButton::clicked, this, [this] { m_abort = true; });
    pb->addWidget(m_progLabel);
    pb->addWidget(m_prog, 1);
    pb->addWidget(m_cancel);
    m_progBox->setVisible(false);
    lv->addWidget(m_progBox);

    auto* vsplit = new QSplitter(Qt::Vertical);
    m_view = new ImageView;
    m_view->setMinimumSize(300, 300);
    m_view->setOverlay([this](QPainter& p, const QTransform& tr, const QRectF&) {
        if (!m_shownRaw || !m_labShow || !m_labShow->isChecked()) return;
        const QSizeF sz = (m_driftApply->isChecked() && !m_crop.isNull() && !m_shifts.empty()) ? QSizeF(m_crop.size()) : QSizeF(m_movie->width, m_movie->height);
        const QRectF area = tr.mapRect(QRectF(QPointF(0, 0), sz));
        drawLabel(p, area, m_label, labelFor(m_cur));
    });
    connect(m_view, &ImageView::clicked, this, [this](const QPointF& pos, Qt::KeyboardModifiers) {
        if (!m_labPick || !m_labPick->isChecked()) return;
        const QSizeF sz = (m_driftApply->isChecked() && !m_crop.isNull() && !m_shifts.empty()) ? QSizeF(m_crop.size()) : QSizeF(m_movie->width, m_movie->height);
        m_labPick->setChecked(false);
        m_labX->setValue(100.0 * pos.x() / sz.width());
        m_labY->setValue(100.0 * pos.y() / sz.height());
        m_labPos->setCurrentIndex(6);
    });
    // split: second view (another detector, or the same without filters), frame-locked, zoom/pan shared
    m_panel2 = new QWidget;
    {
        auto* v2 = new QVBoxLayout(m_panel2);
        v2->setContentsMargins(0, 0, 0, 0);
        v2->setSpacing(2);
        auto* h2 = new QHBoxLayout;
        h2->setContentsMargins(6, 2, 6, 0);
        h2->addWidget(new QLabel("Right:"));
        m_rightCombo = new QComboBox;
        m_rightCombo->setObjectName("rightCombo");
        for (int d = 0; d < std::max<int>(1, int(m_movie->detectors.size())); ++d) {
            const QString n = m_movie->detectors.size() > 1 ? m_movie->detectorName(d) : QString("This movie");
            m_rightCombo->addItem(m_movie->detectors.size() > 1 ? n : n + " (with filters)", 2 * d);
            m_rightCombo->addItem(n + " — without filters", 2 * d + 1);
        }
        m_rightCombo->setToolTip("What the right view shows at the same frame: another detector of the scan, or the raw frames\n"
                                 "(no filters) next to the filtered ones. Drift correction applies to both.");
        h2->addWidget(m_rightCombo, 1);
        v2->addLayout(h2);
        m_view2 = new ImageView;
        m_view2->setMinimumSize(200, 200);
        v2->addWidget(m_view2, 1);
        connect(m_rightCombo, &QComboBox::activated, this, [this](int i) { setSplit(true, m_rightCombo->itemData(i).toInt()); });
    }
    m_viewSplit = new QSplitter(Qt::Horizontal);
    m_viewSplit->addWidget(m_view);
    m_viewSplit->addWidget(m_panel2);
    m_panel2->hide();
    vsplit->addWidget(m_viewSplit);

    // plots: one per log channel, toggled by the buttons
    auto* plotBox = new QWidget;
    auto* pv = new QVBoxLayout(plotBox);
    pv->setContentsMargins(0, 0, 0, 0);
    pv->setSpacing(2);
    m_chRow = new QHBoxLayout;
    m_chRow->addWidget(new QLabel("Log:"));
    m_chRow->addStretch();
    pv->addLayout(m_chRow);
    m_plotLayout = new QVBoxLayout;
    m_plotLayout->setSpacing(2);
    pv->addLayout(m_plotLayout, 1);
    vsplit->addWidget(plotBox);
    vsplit->setStretchFactor(0, 3);
    vsplit->setStretchFactor(1, 1);
    lv->addWidget(vsplit, 1);

    // transport
    auto* tr = new QHBoxLayout;
    auto tb = [&](const QString& t, const QString& tip, auto fn) {
        auto* b = new QToolButton;
        b->setText(t);
        b->setToolTip(tip);
        connect(b, &QToolButton::clicked, this, fn);
        tr->addWidget(b);
        return b;
    };
    tb("⏮", "First frame", [this] { showFrame(0); });
    tb("◀", "Previous frame (,)", [this] { showFrame(m_cur - 1); });
    m_playBtn = tb("▶", "Play / pause (Space)", [this] {
        if (m_timer->isActive()) {
            m_timer->stop();
            m_playBtn->setText("▶");
        } else {
            if (m_cur >= m_movie->frames - 1) showFrame(0);
            m_timer->start();
            m_playBtn->setText("⏸");
        }
    });
    m_playBtn->setShortcut(QKeySequence(Qt::Key_Space));
    tb("▶|", "Next frame (.)", [this] { showFrame(m_cur + 1); });
    tb("⏭", "Last frame", [this] { showFrame(m_movie->frames - 1); });
    m_slider = new QSlider(Qt::Horizontal);
    m_slider->setRange(0, m_movie->frames - 1);
    connect(m_slider, &QSlider::valueChanged, this, [this](int v) { if (v != m_cur) showFrame(v); });
    tr->addWidget(m_slider, 1);
    m_frameSpin = new QSpinBox;
    m_frameSpin->setRange(1, m_movie->frames);
    connect(m_frameSpin, &QSpinBox::valueChanged, this, [this](int v) { if (v - 1 != m_cur) showFrame(v - 1); });
    tr->addWidget(m_frameSpin);
    tr->addWidget(new QLabel("Speed:"));
    m_speed = new QComboBox;
    for (const char* s : {"0.5× real time", "1× real time", "2×", "5×", "10×", "20×", "50×"}) m_speed->addItem(s);
    m_speed->setCurrentIndex(2);
    m_speed->setToolTip("Playback speed relative to real (acquisition) time; frames are skipped when the display can't keep up");
    tr->addWidget(m_speed);
    m_splitBtn = new QPushButton("Two views");
    m_splitBtn->setCheckable(true);
    m_splitBtn->setObjectName("splitBtn");
    m_splitBtn->setToolTip("Split the view in two, locked to the same frame: another detector of the scan (e.g. BF next to DF4),\n"
                           "or the frames without filters next to the filtered ones. Both zoom and pan together.");
    connect(m_splitBtn, &QPushButton::toggled, this, [this](bool on) {
        if (on && m_movie->detectors.size() > 1 && m_right / 2 == m_movie->detector) m_right = 2 * ((m_movie->detector + 1) % int(m_movie->detectors.size()));
        QMetaObject::invokeMethod(this, [this, on] { setSplit(on); }, Qt::QueuedConnection);  // GL show/hide outside the click
    });
    tr->addWidget(m_splitBtn);
    lv->addLayout(tr);
    m_frameInfo = new QLabel;
    m_frameInfo->setTextFormat(Qt::RichText);
    lv->addWidget(m_frameInfo);

    // playback: advance by real time × speed, never faster than ~25 displayed frames/s
    m_timer->setInterval(40);
    auto* clock = new QElapsedTimer;
    connect(m_timer, &QTimer::timeout, this, [this, clock] {
        static const double speeds[] = {0.5, 1, 2, 5, 10, 20, 50};
        const double sp = speeds[std::clamp(m_speed->currentIndex(), 0, 6)];
        if (!clock->isValid()) clock->start();
        const double dt = std::min(0.5, clock->restart() / 1000.0);
        if (m_loading >= 0) return;  // still decoding the previous frame
        const double t = m_movie->times[size_t(m_cur)] + dt * sp;
        int k = std::max(m_cur + 1, m_movie->frameAt(t));
        if (k >= m_movie->frames) {
            m_timer->stop();
            m_playBtn->setText("▶");
            k = m_movie->frames - 1;
        }
        showFrame(k);
    });

    split->addWidget(left);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(buildSide());
    scroll->setMinimumWidth(340);
    split->addWidget(scroll);
    split->setStretchFactor(0, 1);
    split->setSizes({1100, 380});
}

QWidget* InSituTab::buildSide() {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(6, 6, 6, 6);

    // ---- data
    auto* gData = new QGroupBox("Data");
    auto* dl = new QVBoxLayout(gData);
    m_movieInfo = new QLabel;
    m_movieInfo->setWordWrap(true);
    m_movieInfo->setTextFormat(Qt::RichText);
    dl->addWidget(m_movieInfo);
    if (m_movie->detectors.size() > 1) {
        auto* row = new QHBoxLayout;
        row->addWidget(new QLabel("Detector"));
        m_detCombo = new QComboBox;
        m_detCombo->setObjectName("detCombo");
        m_detCombo->addItems(m_movie->detectors);
        m_detCombo->setCurrentIndex(m_movie->detector);
        m_detCombo->setToolTip("Signals recorded simultaneously in this scan (e.g. BF and DF/HAADF). They share the frame times, "
                               "the log synchronisation and the drift correction; each keeps its own contrast.");
        connect(m_detCombo, &QComboBox::currentIndexChanged, this, [this](int i) { setDetector(i); });
        row->addWidget(m_detCombo, 1);
        dl->addLayout(row);
    }
    m_logInfo = new QLabel;
    m_logInfo->setWordWrap(true);
    m_logInfo->setTextFormat(Qt::RichText);
    dl->addWidget(m_logInfo);
    auto* loadBtn = new QPushButton("Import log (AXON or CSV)…");
    loadBtn->setToolTip("Protochips AXON / Fusion export, or any CSV: first column time (\"Time (s)\", \"Time (min)\" …), then e.g. \"Temperature (°C)\", \"Dose (dpa)\"");
    connect(loadBtn, &QPushButton::clicked, this, [this] {
        const QString start = m_log ? QFileInfo(m_log->path).absolutePath() : QFileInfo(m_movie->path).absolutePath();
        const QString f = QFileDialog::getOpenFileName(this, "Heating log", start, "AXON / Fusion or plain CSV log (*.csv *.CSV *.txt);;All files (*)");
        if (f.isEmpty()) return;
        QString err;
        if (!loadLog(f, &err)) QMessageBox::warning(this, "Heating log", err);
    });
    dl->addWidget(loadBtn);
    auto* exprBtn = new QPushButton("Build log from expressions / hand-written points…");
    exprBtn->setToolTip(exprTutorialHtml());
    connect(exprBtn, &QPushButton::clicked, this, [this] { openExpressionEditor(); });
    dl->addWidget(exprBtn);
    v->addWidget(gData);

    // ---- synchronisation
    auto* gSync = new QGroupBox("Synchronisation (video ↔ heating log)");
    auto* sf = new QFormLayout(gSync);
    m_syncStart = new QDoubleSpinBox;
    m_syncEnd = new QDoubleSpinBox;
    for (auto* s : {m_syncStart, m_syncEnd}) {
        s->setRange(-1e6, 1e6);
        s->setDecimals(2);
        s->setSuffix(" s");
        s->setSingleStep(0.5);
        s->setKeyboardTracking(false);
    }
    m_syncStart->setToolTip("Heating-log time at the first video frame. Negative: the video started before the log.\n"
                            "E.g. your notes say the video started 10 s after the log → 10 s.");
    m_syncEnd->setToolTip("Heating-log time at the last video frame. Differs from start + video duration only if the two\n"
                          "clocks ran at different rates (or the DM frame interval was unknown): changing it stretches the time axis.");
    sf->addRow("Video starts at log time", m_syncStart);
    sf->addRow("Video ends at log time", m_syncEnd);
    m_keepDuration = new QCheckBox("Keep the video duration (shift only)");
    m_keepDuration->setChecked(true);
    sf->addRow(m_keepDuration);
    connect(m_syncStart, &QDoubleSpinBox::valueChanged, this, [this] { applySync(true); });
    connect(m_syncEnd, &QDoubleSpinBox::valueChanged, this, [this] { applySync(false); });
    auto* sb = new QHBoxLayout;
    auto* fromClock = new QPushButton("From clocks");
    fromClock->setToolTip("Offset from the acquisition PC clock (video) and the heating-controller clock (log start)");
    connect(fromClock, &QPushButton::clicked, this, [this] {
        if (!m_log) return;
        const double off = clockOffset(*m_movie, *m_log);
        if (!std::isfinite(off)) {
            QMessageBox::information(this, "Synchronisation", "The video or the log has no start time: set the offset by hand.");
            return;
        }
        const QSignalBlocker b1(m_syncStart), b2(m_syncEnd);
        m_syncStart->setValue(off);
        m_syncEnd->setValue(off + m_movie->duration());
        applySync(true);
    });
    auto* zero = new QPushButton("Start = log start");
    connect(zero, &QPushButton::clicked, this, [this] { m_syncStart->setValue(0); });
    auto* here = new QPushButton("This frame = …");
    here->setToolTip("Enter the log time (from your notes) of the frame shown now: shifts the video so they match");
    connect(here, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const double now = logTimeOf(m_cur);
        const double t = QInputDialog::getDouble(this, "Synchronisation", QString("Heating-log time of frame %1 (s):").arg(m_cur + 1), now, -1e6, 1e6, 2, &ok);
        if (ok) m_syncStart->setValue(m_syncStart->value() + (t - now));
    });
    sb->addWidget(fromClock);
    sb->addWidget(zero);
    sb->addWidget(here);
    sf->addRow(sb);
    m_syncInfo = new QLabel;
    m_syncInfo->setWordWrap(true);
    m_syncInfo->setTextFormat(Qt::RichText);
    sf->addRow(m_syncInfo);
    v->addWidget(gSync);

    // ---- display
    auto* gDisp = new QGroupBox("Display");
    auto* df = new QFormLayout(gDisp);
    m_contrast = new QComboBox;
    m_contrast->addItems({"Fixed (from a reference frame)", "Auto for every frame"});
    m_contrast->setToolTip("Fixed keeps brightness changes visible (e.g. a phase transformation); auto re-stretches each frame");
    df->addRow("Contrast", m_contrast);
    auto* refBtn = new QPushButton("Set contrast from this frame");
    connect(refBtn, &QPushButton::clicked, this, [this] { m_levelsSet = false; if (m_shownRaw) present(m_shownRaw); });
    df->addRow(refBtn);
    m_cmap = new QComboBox;
    m_cmap->addItems(Colormaps::names());
    df->addRow("Colour map", m_cmap);
    connect(m_contrast, &QComboBox::currentIndexChanged, this, [this] { m_levels2.clear(); if (m_shownRaw) present(m_shownRaw); if (m_split) request2(m_cur); });
    connect(m_cmap, &QComboBox::currentIndexChanged, this, [this] { if (m_shownRaw) present(m_shownRaw); if (m_split) request2(m_cur); });
    v->addWidget(gDisp);

    // ---- filters
    auto* gFil = new QGroupBox("Filters (screen and export)");
    auto* fv = new QVBoxLayout(gFil);
    m_filterList = new QListWidget;
    m_filterList->setObjectName("filterList");
    m_filterList->setMaximumHeight(96);
    m_filterList->setToolTip("Applied to every frame, top to bottom, after the drift correction. Untick to switch one off.");
    fv->addWidget(m_filterList);
    auto* fb = new QHBoxLayout;
    auto* addBtn = new QToolButton;
    addBtn->setText("Add filter ▾");
    addBtn->setPopupMode(QToolButton::InstantPopup);
    auto* addMenu = new QMenu(addBtn);
    {
        // size-preserving single-image operations of the Processing menu (no geometry, no FFT display)
        static const QStringList skip = {"fft", "autocorr", "graddir", "crop"};
        std::map<QString, QMenu*> sub;
        for (const QString& m : {"Filters", "Denoise", "Contrast", "FFT", "Edges && Features", "Morphology", "Threshold", "Math"}) sub[m] = addMenu->addMenu(m);
        for (const Ops::Def& d : Ops::all()) {
            if (skip.contains(d.id) || d.usesRoi || !sub.count(d.menu)) continue;
            const QString id = d.id;
            sub[d.menu]->addAction(d.name, this, [this, id] { addFilter(id); });
        }
        for (auto& [k, m] : sub) if (m->isEmpty()) m->menuAction()->setVisible(false);
    }
    addBtn->setMenu(addMenu);
    fb->addWidget(addBtn);
    auto mk = [&](const QString& txt, const QString& tip, std::function<void()> f) {
        auto* b = new QToolButton;
        b->setText(txt);
        b->setToolTip(tip);
        connect(b, &QToolButton::clicked, this, f);
        fb->addWidget(b);
    };
    mk("▲", "Move up (filters run top to bottom)", [this] {
        const int r = m_filterList->currentRow();
        if (r <= 0) return;
        std::swap(m_filters[size_t(r)], m_filters[size_t(r - 1)]);
        rebuildFilterList();
        m_filterList->setCurrentRow(r - 1);
        filtersChanged();
    });
    mk("▼", "Move down", [this] {
        const int r = m_filterList->currentRow();
        if (r < 0 || r + 1 >= int(m_filters.size())) return;
        std::swap(m_filters[size_t(r)], m_filters[size_t(r + 1)]);
        rebuildFilterList();
        m_filterList->setCurrentRow(r + 1);
        filtersChanged();
    });
    mk("✕", "Remove the selected filter", [this] {
        const int r = m_filterList->currentRow();
        if (r < 0) return;
        m_filters.erase(m_filters.begin() + r);
        rebuildFilterList();
        m_filterList->setCurrentRow(std::min(r, int(m_filters.size()) - 1));
        filtersChanged();
    });
    mk("Clear", "Remove all filters", [this] {
        if (m_filters.empty()) return;
        m_filters.clear();
        rebuildFilterList();
        filtersChanged();
    });
    fb->addStretch();
    fv->addLayout(fb);
    m_filterPanel = new ProcessingPanel;
    m_filterPanel->setVisible(false);  // parameters of the selected filter
    fv->addWidget(m_filterPanel);
    m_filterDrift = new QCheckBox("Also use the filters for drift tracking");
    m_filterDrift->setToolTip("Track on filtered frames (e.g. a Gaussian or non-local means on a noisy DF/HAADF signal); the correction is applied to the frames as usual");
    fv->addWidget(m_filterDrift);
    m_filterTimer = new QTimer(this);
    m_filterTimer->setSingleShot(true);
    m_filterTimer->setInterval(150);
    connect(m_filterTimer, &QTimer::timeout, this, [this] { filtersChanged(); });
    connect(m_filterList, &QListWidget::currentRowChanged, this, [this](int r) {
        m_filterPanel->setVisible(r >= 0 && r < int(m_filters.size()));
        if (r < 0 || r >= int(m_filters.size())) return;
        m_filterPanel->showOp(Ops::find(m_filters[size_t(r)].id), m_filters[size_t(r)].params, QString("in situ frames, step %1").arg(r + 1));
    });
    connect(m_filterList, &QListWidget::itemChanged, this, [this](QListWidgetItem* it) {
        const int r = m_filterList->row(it);
        if (r < 0 || r >= int(m_filters.size())) return;
        const bool on = it->checkState() == Qt::Checked;
        if (m_filters[size_t(r)].on == on) return;
        m_filters[size_t(r)].on = on;
        filtersChanged();
    });
    connect(m_filterPanel, &ProcessingPanel::paramsChanged, this, [this](const QVariantMap& p) {
        const int r = m_filterList->currentRow();
        if (r < 0 || r >= int(m_filters.size())) return;
        m_filters[size_t(r)].params = p;
        if (auto* it = m_filterList->item(r)) {
            const QSignalBlocker b(m_filterList);
            if (const Ops::Def* d = Ops::find(m_filters[size_t(r)].id)) it->setText(Ops::describe(*d, p));
        }
        m_filterTimer->start();  // live, but not on every spin-box step
    });
    v->addWidget(gFil);

    // ---- drift
    auto* gDrift = new QGroupBox("Drift correction");
    auto* rf = new QFormLayout(gDrift);
    m_driftStep = new QSpinBox;
    m_driftStep->setRange(1, 100);
    m_driftStep->setValue(m_movie->frames > 1500 ? 3 : 1);
    m_driftStep->setToolTip("Measure every n-th frame and interpolate in between (faster for long movies)");
    rf->addRow("Measure every", m_driftStep);
    m_driftStep->setSuffix(" frame(s)");
    m_driftSmooth = new QSpinBox;
    m_driftSmooth->setRange(0, 200);
    m_driftSmooth->setSuffix(" frames");
    m_driftSmooth->setToolTip("Moving-average half width: removes jitter, keeps slow drift and jumps (0 = off)");
    rf->addRow("Smoothing ±", m_driftSmooth);
    m_driftRoi = new QCheckBox("Track the selected rectangle only");
    m_driftRoi->setToolTip("Draw a rectangle on a stable feature first (rectangle tool); otherwise the whole frame is used");
    rf->addRow(m_driftRoi);
    m_driftBtn = new QPushButton("Estimate drift (export range)");
    connect(m_driftBtn, &QPushButton::clicked, this, [this] { estimateDrift(); });
    rf->addRow(m_driftBtn);
    m_driftApply = new QCheckBox("Apply correction (crops to the area common to all frames)");
    m_driftApply->setEnabled(false);
    connect(m_driftApply, &QCheckBox::toggled, this, [this] { m_firstShown = false; invalidateFrames(); refreshExportInfo(); });
    rf->addRow(m_driftApply);
    m_driftInfo = new QLabel("Not estimated.");
    m_driftInfo->setWordWrap(true);
    rf->addRow(m_driftInfo);
    v->addWidget(gDrift);

    // ---- label
    auto* gLab = new QGroupBox("Data label (screen and export)");
    auto* lf = new QFormLayout(gLab);
    m_labShow = new QCheckBox("Show label");
    m_labShow->setChecked(true);
    lf->addRow(m_labShow);
    m_labChGrid = new QGridLayout;
    lf->addRow(m_labChGrid);
    m_labTime = new QComboBox;
    m_labTime->addItems({"No time", "Time on the heating log", "Video time"});
    m_labTime->setCurrentIndex(m_label.time);
    m_labUnit = new QComboBox;
    m_labUnit->setObjectName("labUnit");
    m_labUnit->addItems({"seconds", "minutes", "hours"});
    m_label.timeUnit = std::clamp(QSettings().value("insitu/timeUnit", 0).toInt(), 0, 2);
    m_labUnit->setCurrentIndex(m_label.timeUnit);
    m_labUnit->setToolTip("Time unit everywhere in the in situ workspace: label (screen and exported video), plots and readouts");
    auto* tr = new QHBoxLayout;
    tr->addWidget(m_labTime, 1);
    tr->addWidget(m_labUnit);
    lf->addRow("Time", tr);
    m_labFrame = new QCheckBox("Frame number");
    lf->addRow(m_labFrame);
    m_labDec = new QSpinBox;
    m_labDec->setRange(0, 2);
    lf->addRow("Temperature decimals", m_labDec);
    m_labPos = new QComboBox;
    m_labPos->addItems({"Bottom left", "Bottom right", "Top left", "Top right", "Bottom centre", "Top centre", "Custom (X, Y)"});
    m_labPos->setCurrentIndex(m_label.corner);
    lf->addRow("Position", m_labPos);
    auto* xy = new QHBoxLayout;
    m_labX = new QDoubleSpinBox;
    m_labY = new QDoubleSpinBox;
    for (auto* s : {m_labX, m_labY}) {
        s->setRange(0, 100);
        s->setDecimals(1);
        s->setSuffix(" %");
    }
    m_labX->setValue(100 * m_label.custom.x());
    m_labY->setValue(100 * m_label.custom.y());
    m_labPick = new QToolButton;
    m_labPick->setText("Place…");
    m_labPick->setCheckable(true);
    m_labPick->setToolTip("Click on the image to put the label's top-left corner there");
    connect(m_labPick, &QToolButton::toggled, this, [this](bool on) { m_view->setPickMode(on); });
    xy->addWidget(new QLabel("X"));
    xy->addWidget(m_labX);
    xy->addWidget(new QLabel("Y"));
    xy->addWidget(m_labY);
    xy->addWidget(m_labPick);
    lf->addRow(xy);
    m_labSize = new QDoubleSpinBox;
    m_labSize->setRange(1, 20);
    m_labSize->setDecimals(1);
    m_labSize->setSingleStep(0.5);
    m_labSize->setSuffix(" % of image height");
    m_labSize->setValue(100 * m_label.size);
    lf->addRow("Text size", m_labSize);
    auto* cRow = new QHBoxLayout;
    m_labColor = new QToolButton;
    m_labColor->setText("Colour…");
    m_labColor->setIcon(colorIcon(m_label.color));
    connect(m_labColor, &QToolButton::clicked, this, [this] {
        const QColor c = QColorDialog::getColor(m_label.color, this, "Label colour");
        if (!c.isValid()) return;
        m_label.color = c;
        m_labColor->setIcon(colorIcon(c));
        m_view->update();
    });
    m_labBox = new QCheckBox("Dark box behind");
    m_labBox->setChecked(m_label.box);
    cRow->addWidget(m_labColor);
    cRow->addWidget(m_labBox);
    cRow->addStretch();
    lf->addRow(cRow);
    auto syncLabel = [this] {
        m_label.show = m_labShow->isChecked();
        m_label.channels.clear();
        for (auto* c : m_labCh) if (c->isChecked()) m_label.channels << c->property("key").toString();
        m_label.time = m_labTime->currentIndex();
        m_label.timeUnit = m_labUnit->currentIndex();
        m_label.frame = m_labFrame->isChecked();
        m_label.decimals = m_labDec->value();
        m_label.corner = m_labPos->currentIndex();
        m_label.custom = QPointF(m_labX->value() / 100.0, m_labY->value() / 100.0);
        m_label.size = m_labSize->value() / 100.0;
        m_label.box = m_labBox->isChecked();
        m_labX->setEnabled(m_label.corner == 6);
        m_labY->setEnabled(m_label.corner == 6);
        m_view->update();
    };
    for (auto* c : {m_labShow, m_labFrame, m_labBox}) connect(c, &QCheckBox::toggled, this, syncLabel);
    m_syncLabel = syncLabel;
    for (auto* c : {m_labTime, m_labUnit, m_labPos}) connect(c, &QComboBox::currentIndexChanged, this, syncLabel);
    connect(m_labUnit, &QComboBox::currentIndexChanged, this, [this](int u) {
        QSettings().setValue("insitu/timeUnit", u);
        refreshPlots(true);
        refreshInfo();
        showFrame(m_cur);
    });
    connect(m_labDec, &QSpinBox::valueChanged, this, syncLabel);
    for (auto* s : {m_labX, m_labY, m_labSize}) connect(s, &QDoubleSpinBox::valueChanged, this, syncLabel);
    m_labX->setEnabled(false);
    m_labY->setEnabled(false);
    v->addWidget(gLab);

    // ---- export
    auto* gExp = new QGroupBox("Export video");
    auto* ef = new QFormLayout(gExp);
    m_expFormat = new QComboBox;
    for (const Fmt& f : kFormats) m_expFormat->addItem(f.label);
    ef->addRow("Format", m_expFormat);
    if (m_movie->detectors.size() > 1) {
        m_expDet = new QComboBox;
        m_expDet->setObjectName("expDet");
        m_expDet->addItems({"Shown detector", "All detectors side by side"});
        m_expDet->setToolTip("Side by side: one panel per detector, same frames, drift correction and label; each panel keeps its own contrast");
        connect(m_expDet, &QComboBox::currentIndexChanged, this, [this] { refreshExportInfo(); });
        ef->addRow("Detectors", m_expDet);
    }
    auto* range = new QHBoxLayout;
    m_expFrom = new QSpinBox;
    m_expTo = new QSpinBox;
    for (auto* s : {m_expFrom, m_expTo}) s->setRange(1, m_movie->frames);
    m_expTo->setValue(m_movie->frames);
    auto* fromHere = new QToolButton;
    fromHere->setText("⇤ here");
    fromHere->setToolTip("Start the export at the current frame");
    connect(fromHere, &QToolButton::clicked, this, [this] { m_expFrom->setValue(m_cur + 1); });
    auto* toHere = new QToolButton;
    toHere->setText("here ⇥");
    toHere->setToolTip("End the export at the current frame");
    connect(toHere, &QToolButton::clicked, this, [this] { m_expTo->setValue(m_cur + 1); });
    range->addWidget(m_expFrom);
    range->addWidget(fromHere);
    range->addWidget(new QLabel("to"));
    range->addWidget(m_expTo);
    range->addWidget(toHere);
    ef->addRow("Frames", range);
    m_expStep = new QSpinBox;
    m_expStep->setRange(1, 1000);
    m_expStep->setPrefix("every ");
    m_expStep->setSuffix(" frame(s)");
    ef->addRow("Use", m_expStep);
    m_expFps = new QDoubleSpinBox;
    m_expFps->setRange(1, 120);
    m_expFps->setDecimals(1);
    m_expFps->setValue(25);
    m_expFps->setSuffix(" frames/s");
    ef->addRow("Output frame rate", m_expFps);
    m_expRes = new QComboBox;
    m_expRes->addItems({"100 % (full)", "75 %", "50 %", "25 %", "Width in pixels:"});
    m_expRes->setCurrentIndex(m_movie->width > 1500 ? 2 : 0);
    m_expWidth = new QSpinBox;
    m_expWidth->setRange(64, 8192);
    m_expWidth->setValue(1080);
    m_expWidth->setSuffix(" px");
    m_expWidth->setEnabled(false);
    auto* res = new QHBoxLayout;
    res->addWidget(m_expRes);
    res->addWidget(m_expWidth);
    ef->addRow("Resolution", res);
    m_expQuality = new QSpinBox;
    m_expQuality->setRange(0, 51);
    m_expQuality->setValue(20);
    m_expQuality->setToolTip("H.264 / VP9 constant-quality factor: lower = better quality and larger files (18–23 typical)");
    ef->addRow("Quality (CRF)", m_expQuality);
    m_expLabel = new QCheckBox("Burn in the data label");
    m_expLabel->setChecked(true);
    m_expScaleBar = new QCheckBox("Burn in the scale bar (View › Scale bar settings)");
    m_expScaleBar->setChecked(true);
    ef->addRow(m_expLabel);
    ef->addRow(m_expScaleBar);
    m_expInfo = new QLabel;
    m_expInfo->setWordWrap(true);
    m_expInfo->setTextFormat(Qt::RichText);
    ef->addRow(m_expInfo);
    m_expBtn = new QPushButton("Export…");
    connect(m_expBtn, &QPushButton::clicked, this, [this] { exportVideo(); });
    ef->addRow(m_expBtn);
    for (auto* s : {m_expFrom, m_expTo, m_expStep, m_expWidth, m_expQuality}) connect(s, &QSpinBox::valueChanged, this, [this] { refreshExportInfo(); });
    connect(m_expFps, &QDoubleSpinBox::valueChanged, this, [this] { refreshExportInfo(); });
    connect(m_expRes, &QComboBox::currentIndexChanged, this, [this](int i) { m_expWidth->setEnabled(i == 4); refreshExportInfo(); });
    connect(m_expFormat, &QComboBox::currentIndexChanged, this, [this](int i) { m_expQuality->setEnabled(i <= 1); refreshExportInfo(); });
    v->addWidget(gExp);
    v->addStretch();
    // names for the off-screen tests (--insituui)
    m_expFrom->setObjectName("expFrom"); m_expTo->setObjectName("expTo"); m_expStep->setObjectName("expStep");
    m_expFps->setObjectName("expFps"); m_expRes->setObjectName("expRes"); m_expWidth->setObjectName("expWidth");
    m_expFormat->setObjectName("expFormat"); m_syncStart->setObjectName("syncStart"); m_driftStep->setObjectName("driftStep");
    m_labPos->setObjectName("labPos"); m_labSize->setObjectName("labSize");
    m_driftBtn->setObjectName("driftBtn"); m_expBtn->setObjectName("expBtn"); m_driftApply->setObjectName("driftApply");
    m_driftInfo->setObjectName("driftInfo"); m_frameInfo->setObjectName("frameInfo"); m_expInfo->setObjectName("expInfo"); m_syncInfo->setObjectName("syncInfo"); m_movieInfo->setObjectName("movieInfo");
    return w;
}

// ---------------------------------------------------------------- state
void InSituTab::saveState() const {
    QSettings s;
    const QString k = "insitu/files/" + QString(m_movie->path).replace('/', '|');
    s.setValue(k + "/log", m_log ? m_log->path : QString());
    s.setValue(k + "/expr", m_log && m_log->fromExpressions ? m_log->expressions.toJson() : QString());
    s.setValue(k + "/start", m_sync.start);
    s.setValue(k + "/end", m_sync.end);
    s.setValue(k + "/set", true);
}

void InSituTab::restoreState() {
    QSettings s;
    const QString k = "insitu/files/" + QString(m_movie->path).replace('/', '|');
    if (!s.value(k + "/set").toBool()) return;
    const QString log = s.value(k + "/log").toString();
    const QString expr = s.value(k + "/expr").toString();
    ExprLogDef def;
    QString err;
    if (!expr.isEmpty() && ExprLogDef::fromJson(expr, def)) {
        if (auto l = buildFromExpressions(def, &err)) m_log = std::shared_ptr<HeatLog>(l.release());
    } else if (!log.isEmpty() && QFileInfo::exists(log)) {
        if (auto l = loadAxon(log, &err)) m_log = std::shared_ptr<HeatLog>(l.release());
    }
    m_sync.start = s.value(k + "/start").toDouble();
    m_sync.end = s.value(k + "/end").toDouble();
    const QSignalBlocker b1(m_syncStart), b2(m_syncEnd);
    m_syncStart->setValue(m_sync.start);
    m_syncEnd->setValue(m_sync.end);
}

bool InSituTab::loadLog(const QString& path, QString* err) {
    QString e;
    auto l = loadAxon(path, &e);
    if (!l) {
        if (err) *err = e;
        return false;
    }
    setLog(std::shared_ptr<HeatLog>(l.release()), true);
    return true;
}

void InSituTab::setLog(std::shared_ptr<HeatLog> log, bool resetSync) {
    m_log = std::move(log);
    if (resetSync) {
        const double off = clockOffset(*m_movie, *m_log);  // NaN for hand-made logs: video start = log start
        const QSignalBlocker b1(m_syncStart), b2(m_syncEnd);
        m_sync.start = std::isfinite(off) ? off : 0.0;
        m_sync.end = m_sync.start + m_movie->duration();
        m_syncStart->setValue(m_sync.start);
        m_syncEnd->setValue(m_sync.end);
    }
    rebuildChannels();
    refreshInfo();
    refreshPlots(true);
    refreshExportInfo();
    saveState();
    if (m_syncLabel) m_syncLabel();
    showFrame(m_cur);
}

void InSituTab::applySync(bool fromStart) {
    const double dur = m_movie->duration();
    if (fromStart && m_keepDuration->isChecked()) {
        const double len = m_sync.end - m_sync.start;
        const QSignalBlocker b(m_syncEnd);
        m_syncEnd->setValue(m_syncStart->value() + (len != 0 ? len : dur));
    } else if (!fromStart && m_keepDuration->isChecked()) {
        const QSignalBlocker b(m_syncStart);
        m_syncStart->setValue(m_syncEnd->value() - (m_sync.end - m_sync.start));
    }
    m_sync.start = m_syncStart->value();
    m_sync.end = m_syncEnd->value();
    saveState();
    refreshInfo();
    refreshPlots(false);
    m_view->update();
}

double InSituTab::logTimeOf(int frame) const {
    frame = std::clamp(frame, 0, m_movie->frames - 1);
    return m_sync.logTime(m_movie->times[size_t(frame)], m_movie->duration());
}

int InSituTab::frameOfLogTime(double logT) const { return m_movie->frameAt(m_sync.movieTime(logT, m_movie->duration())); }

QStringList InSituTab::labelFor(int frame) const {
    return labelLines(m_label, m_log.get(), logTimeOf(frame), m_movie->times[size_t(std::clamp(frame, 0, m_movie->frames - 1))], frame, m_movie->frames);
}

// ---------------------------------------------------------------- info / plots
QString InSituTab::fmtT(double s) const {
    if (!std::isfinite(s)) return "—";
    const int u = std::clamp(m_label.timeUnit, 0, 2);
    return QString("%1 %2").arg(s / tDiv(), 0, 'f', u == 0 ? 1 : u == 1 ? 2 : 3).arg(tUnit()).replace('-', "−");
}

void InSituTab::refreshInfo() {
    const Movie& m = *m_movie;
    QString px = m.scaleX > 0 ? (m.reciprocal ? Units::formatReciprocal(m.scaleX) : Units::formatLength(m.scaleX, 4)) : "uncalibrated";
    m_movieInfo->setText(QString("<b>%1</b><br>%2 · %3 × %4 px · %5/px<br>%6 frames · %7 · %8 frames/s%9%10")
                             .arg(m.name.toHtmlEscaped(), m.kind)
                             .arg(m.width).arg(m.height).arg(px)
                             .arg(m.frames).arg(fmtT(m.duration()))
                             .arg(m.fps(), 0, 'f', 2)
                             .arg(m.timesExact ? "" : " <span style='color:#ffb84d'>(provisional times)</span>")
                             .arg(m.dropped > 0 ? QString(" · <span style='color:#ffb84d'>%1 dropped frames</span>").arg(m.dropped) : QString())
                         + (m.detectors.size() > 1 ? QString("<br>%1 detectors: %2 · showing <b>%3</b>").arg(m.detectors.size()).arg(m.detectors.join(", ").toHtmlEscaped(), m.detectorName().toHtmlEscaped())
                            : !m.detectorName().isEmpty() ? "<br>Detector / camera: " + m.detectorName().toHtmlEscaped() : QString()));
    if (!m_log) {
        m_logInfo->setText("<span style='color:#ffb84d'>No log.</span> Import the AXON CSV (<i>AXON Data/Raw/*.csv</i>) or a CSV, or build one from expressions.");
        m_syncInfo->setText("");
        return;
    }
    QStringList chs;
    for (auto& c : m_log->ch) chs << c.name;
    m_logInfo->setText(QString("<b>%1</b><br>%2 · %3 samples · %4<br>start %5%6<br>%7")
                           .arg(m_log->fromExpressions ? QString("Hand-made log (expressions)") : QFileInfo(m_log->path).fileName().toHtmlEscaped(), m_log->source)
                           .arg(m_log->t.size()).arg(fmtT(m_log->duration()))
                           .arg(m_log->start.isValid() ? m_log->start.toString("yyyy-MM-dd hh:mm:ss.zzz") : QString("unknown"))
                           .arg(m_log->calibration.isEmpty() ? QString() : " · chip " + m_log->calibration.toHtmlEscaped())
                           .arg(chs.join(", ")));
    const double off = clockOffset(m, *m_log);
    const int iT = m_log->index("T");
    auto Tat = [&](double lt) { return iT >= 0 ? formatValue(m_log->ch[size_t(iT)], m_log->at(iT, lt)) : QString("—"); };
    QString t = QString("Video covers log %1 → %2 (%3 → %4).").arg(fmtT(m_sync.start), fmtT(m_sync.end), Tat(m_sync.start), Tat(m_sync.end));
    if (std::isfinite(off)) t += QString("<br>Clocks suggest a start at %1 s (%2 s from the current setting).").arg(off, 0, 'f', 2).arg(m_sync.start - off, 0, 'f', 2);
    if (m_sync.start < 0 || m_sync.end > m_log->duration())
        t += Theme::css("<br><span style='color:#8a98ad'>Outside the log the first / last logged values are shown.</span>");
    m_syncInfo->setText(t);
}

void InSituTab::rebuildChannels() {
    // plot toggle buttons + plots, and label check boxes: one per channel of the current log
    for (auto* b : m_chBtn) b->deleteLater();
    for (auto* p : m_plots) p->deleteLater();
    for (auto* c : m_labCh) c->deleteLater();
    m_chBtn.clear();
    m_plots.clear();
    m_labCh.clear();
    if (!m_log) return;
    const bool axonDefaults = m_log->index("T") >= 0;
    QStringList keep;  // label keys that still exist
    for (const auto& ch : m_log->ch) if (m_label.channels.contains(ch.key)) keep << ch.key;
    if (keep.isEmpty() && !m_log->ch.empty()) keep << (axonDefaults ? QString("T") : m_log->ch.back().key);  // e.g. the dose, derived last
    m_label.channels = keep;
    for (size_t i = 0; i < m_log->ch.size(); ++i) {
        const Channel& ch = m_log->ch[i];
        auto* b = new QToolButton;
        b->setText(ch.name);
        b->setCheckable(true);
        b->setIcon(colorIcon(ch.color));
        const bool def = axonDefaults ? (ch.key == "T" || ch.key == "R") : true;
        b->setChecked(QSettings().value("insitu/plot/" + ch.name, def).toBool());
        b->setToolTip("Show / hide the " + ch.name.toLower() + " plot");
        m_chRow->insertWidget(m_chRow->count() - 1, b);
        auto* p = new XYPlot;
        p->setMinimumHeight(90);
        p->setVisible(b->isChecked());
        p->enableDataExport(m_movie->name + " " + ch.name, [this] { return QStringList{"Log: " + (m_log && !m_log->path.isEmpty() ? m_log->path : QString("expressions"))}; });
        const QString name = ch.name;
        connect(b, &QToolButton::toggled, this, [p, name](bool on) {
            QSettings().setValue("insitu/plot/" + name, on);
            p->setVisible(on);
        });
        connect(p, &XYPlot::clicked, this, [this](double x) { x *= tDiv(); showFrame(m_log ? frameOfLogTime(x) : m_movie->frameAt(x)); });
        m_plotLayout->addWidget(p, 1);
        m_chBtn.push_back(b);
        m_plots.push_back(p);
        auto* c = new QCheckBox(QString("%1 (%2)").arg(ch.name, ch.key));
        c->setProperty("key", ch.key);
        c->setObjectName("lab" + ch.key);
        c->setChecked(m_label.channels.contains(ch.key));
        connect(c, &QCheckBox::toggled, this, [this] { if (m_syncLabel) m_syncLabel(); });
        m_labChGrid->addWidget(c, int(i) / 2, int(i) % 2);
        m_labCh.push_back(c);
    }
}

static QString plotUnit(const Channel& ch) { return ch.unit == "W" ? "mW" : ch.unit == "A" ? "mA" : ch.unit == "Ω" ? "kΩ" : ch.unit; }
static double plotScale(const Channel& ch) { return ch.unit == "W" || ch.unit == "A" ? 1e3 : ch.unit == "Ω" ? 1e-3 : 1.0; }

void InSituTab::refreshPlots(bool resetView) {
    if (!m_log) return;
    for (size_t i = 0; i < m_plots.size() && i < m_log->ch.size(); ++i) {
        XYPlot* p = m_plots[i];
        const Channel& ch = m_log->ch[i];
        XYPlot::Series s;
        s.x = m_log->t;
        for (auto& x : s.x) x /= tDiv();
        s.y = ch.v;
        const double k = plotScale(ch);
        if (k != 1.0) for (auto& y : s.y) y *= k;
        s.color = ch.color;
        s.label = ch.name;
        p->setSeries({s}, resetView);
        const QString unit = plotUnit(ch);
        p->setLabels(QString("Log time (%1)").arg(tUnit()), unit.isEmpty() ? ch.name : QString("%1 (%2)").arg(ch.name, unit));
        if (resetView) {
            const double a = std::min(m_sync.start, m_log->t.front()), b = std::max(m_sync.end, m_log->t.back());
            p->setXRange((a - 0.02 * (b - a)) / tDiv(), (b + 0.02 * (b - a)) / tDiv());
        }
    }
    updateMarkers();
}

void InSituTab::updateMarkers() {
    if (!m_log) return;
    const std::vector<XYPlot::Marker> mk = {{m_sync.start / tDiv(), "video start", QColor(160, 170, 190), 1.0},
                                            {m_sync.end / tDiv(), "video end", QColor(160, 170, 190), 1.0},
                                            {logTimeOf(m_cur) / tDiv(), "", Theme::accent(), 1.0}};
    for (auto* p : m_plots) p->setMarkers(mk);
}

void InSituTab::setDetector(int d) {
    if (d < 0 || d >= int(m_movie->detectors.size()) || d == m_movie->detector) return;
    if (m_framesJob) {  // drift / export jobs read the current detector's frames
        const QSignalBlocker b(m_detCombo);
        m_detCombo->setCurrentIndex(m_movie->detector);
        return;
    }
    if (m_levelsSet) m_levels[m_movie->detector] = {m_vmin, m_vmax};
    m_movie->detector = d;
    auto it = m_levels.find(d);
    m_levelsSet = it != m_levels.end();
    if (m_levelsSet) { m_vmin = it->second.first; m_vmax = it->second.second; }
    if (m_detCombo && m_detCombo->currentIndex() != d) {
        const QSignalBlocker b(m_detCombo);
        m_detCombo->setCurrentIndex(d);
    }
    QSettings().setValue("insitu/files/" + QString(m_movie->path).replace('/', '|') + "/detector", m_movie->detectorName());
    refreshInfo();
    invalidateFrames();
}

void InSituTab::refreshExportInfo() {
    if (!m_expInfo) return;
    const int f0 = m_expFrom->value() - 1, f1 = std::max(f0, m_expTo->value() - 1), step = m_expStep->value();
    const int n = (f1 - f0) / step + 1;
    const double real = m_movie->times[size_t(f1)] - m_movie->times[size_t(f0)];
    const double dur = n / m_expFps->value();
    const bool drift = m_driftApply->isChecked() && !m_crop.isNull() && !m_shifts.empty();
    const int bw = drift ? m_crop.width() : m_movie->width, bh = drift ? m_crop.height() : m_movie->height;
    static const double sc[] = {1, 0.75, 0.5, 0.25};
    double f = m_expRes->currentIndex() < 4 ? sc[m_expRes->currentIndex()] : double(m_expWidth->value()) / bw;
    const int ow = std::max(2, int(std::round(bw * f / 2)) * 2), oh = std::max(2, int(std::round(bh * f / 2)) * 2);
    const int panels = m_expDet && m_expDet->currentIndex() == 1 ? int(m_movie->detectors.size()) : 1;
    QString t = QString("%1 frames → %2 s of video at %3 × %4 px").arg(n).arg(dur, 0, 'f', 1).arg(ow * panels).arg(oh);
    if (panels > 1) t += QString(" (%1 panels: %2)").arg(panels).arg(m_movie->detectors.join(" | ").toHtmlEscaped());
    else if (m_movie->detectors.size() > 1) t += " · " + m_movie->detectorName().toHtmlEscaped();
    if (real > 0 && dur > 0) t += QString("<br>%1× real time (%2 of acquisition)").arg(real / dur, 0, 'f', real / dur < 10 ? 2 : 1).arg(fmtT(real));
    if (m_log) {
        const int iT = m_log->index("T");
        if (iT >= 0)
            t += QString("<br>%1 → %2").arg(formatValue(m_log->ch[size_t(iT)], m_log->at(iT, logTimeOf(f0))), formatValue(m_log->ch[size_t(iT)], m_log->at(iT, logTimeOf(f1))));
    }
    if (drift) t += "<br>Drift-corrected and cropped.";
    if (!filterSummary().isEmpty()) t += "<br>Filters: " + filterSummary().toHtmlEscaped();
    if (m_expFormat->currentIndex() < 4 && ffmpegPath().isEmpty())
        t += "<br><span style='color:#ff6b6b'>ffmpeg not found — install it (Linux: <i>sudo apt install ffmpeg</i>, macOS: <i>brew install ffmpeg</i>) or export PNG frames.</span>";
    m_expInfo->setText(t);
}

// ---------------------------------------------------------------- frames
void InSituTab::showFrame(int k) {
    k = std::clamp(k, 0, m_movie->frames - 1);
    m_cur = k;
    {
        const QSignalBlocker b1(m_slider), b2(m_frameSpin);
        m_slider->setValue(k);
        m_frameSpin->setValue(k + 1);
    }
    QString t = QString("Frame <b>%1</b> / %2 · video %3").arg(k + 1).arg(m_movie->frames).arg(fmtT(m_movie->times[size_t(k)]));
    if (m_log) {
        const double lt = logTimeOf(k);
        t += QString(" · log %1").arg(fmtT(lt));
        for (size_t c = 0; c < m_log->ch.size(); ++c)
            t += QString(" · <span style='color:%1'>%2</span>").arg(m_log->ch[c].color.name(), formatValue(m_log->ch[c], m_log->at(int(c), lt), 1));
    }
    m_frameInfo->setText(t);
    updateMarkers();
    request(k);
}

void InSituTab::request(int k) {
    auto it = m_cache.find(k);
    if (it != m_cache.end()) {
        present(it->second);
        return;
    }
    if (m_loading >= 0) {
        m_pending = k;
        return;
    }
    m_loading = k;
    m_loadingGen = m_gen;
    auto mv = m_movie;
    const int det = m_movie->detector;
    const bool drift = m_driftApply->isChecked() && !m_crop.isNull() && size_t(k) < m_shifts.size();
    const QPointF sh = drift ? m_shifts[size_t(k)] : QPointF();
    const QRect crop = m_crop;
    const std::vector<Filter> filters = m_filters;
    m_loadW->setFuture(QtConcurrent::run([mv, k, det, drift, sh, crop, filters] {
        ImagePtr img = mv->frame(k, det);
        if (img && drift) img = applyDrift(*img, sh, crop);
        return img ? applyFilters(img, filters) : img;
    }));
    if (m_split) request2(k);
}

void InSituTab::request2(int k) {
    auto it = m_cache2.find(k);
    if (it != m_cache2.end()) {
        present2(it->second);
        return;
    }
    if (m_loading2 >= 0) {
        m_pending2 = k;
        return;
    }
    m_loading2 = k;
    m_loadingGen2 = m_gen;
    auto mv = m_movie;
    const int det = std::clamp(m_right / 2, 0, std::max(0, int(m_movie->detectors.size()) - 1));
    const bool raw = m_right % 2 == 1;
    const bool drift = m_driftApply->isChecked() && !m_crop.isNull() && size_t(k) < m_shifts.size();
    const QPointF sh = drift ? m_shifts[size_t(k)] : QPointF();
    const QRect crop = m_crop;
    const std::vector<Filter> filters = raw ? std::vector<Filter>{} : m_filters;
    m_loadW2->setFuture(QtConcurrent::run([mv, k, det, drift, sh, crop, filters] {
        ImagePtr img = mv->frame(k, det);
        if (img && drift) img = applyDrift(*img, sh, crop);
        return img ? applyFilters(img, filters) : img;
    }));
}

void InSituTab::present2(ImagePtr img) {
    if (!img || !m_view2) return;
    DisplayParams d;
    d.colormap = m_cmap->currentIndex();
    auto lv = m_levels2.find(m_right);
    if (m_contrast->currentIndex() == 1 || lv == m_levels2.end()) {  // fixed: from the first frame shown on the right
        const auto a = Proc::autoLevels(*img, 0.2, 99.8);
        d.vmin = a.first;
        d.vmax = a.second;
        if (m_contrast->currentIndex() == 0) m_levels2[m_right] = a;
    } else {
        d.vmin = lv->second.first;
        d.vmax = lv->second.second;
    }
    const bool keep = m_view2->image() && m_view2->image()->width == img->width && m_view2->image()->height == img->height;
    m_view2->setImage(img, d, keep);
    m_view2->setLegend({{m_rightCombo->currentText(), Theme::accent()}});
}

void InSituTab::setSplit(bool on, int right) {
    if (right >= 0 && right != m_right) {
        m_right = right;
        ++m_gen;  // drop the right panel's frames in flight
        m_cache2.clear();
        m_cacheOrder2.clear();
        m_cache.clear();  // the left loader checks the generation too
        m_cacheOrder.clear();
    }
    {
        const QSignalBlocker b(m_rightCombo);
        m_rightCombo->setCurrentIndex(std::max(0, m_rightCombo->findData(m_right)));
    }
    if (m_splitBtn) {
        const QSignalBlocker b(m_splitBtn);
        m_splitBtn->setChecked(on);
    }
    const bool was = m_split;
    m_split = on;
    m_panel2->setVisible(on);
    if (on) {
        if (!was) m_viewSplit->setSizes({1000, 1000});
        showFrame(m_cur);
        if (!was) QTimer::singleShot(0, this, [this] { m_view->zoomFit(); m_view2->zoomFit(); });
    }
}

ImagePtr InSituTab::applyFilters(ImagePtr img, const std::vector<Filter>& f) {
    for (const Filter& x : f) {
        if (!img || !x.on) continue;
        const Ops::Def* d = Ops::find(x.id);
        if (!d) continue;
        ImagePtr out = d->run(*img, x.params, QRect());
        if (!out || out->isComplex()) continue;  // keep the input if an op cannot run
        if (out->scaleX <= 0) { out->scaleX = img->scaleX; out->scaleY = img->scaleY; out->reciprocal = img->reciprocal; }
        if (out->properties.isEmpty()) out->properties = img->properties;
        out->title = img->title;
        img = out;
    }
    return img;
}

void InSituTab::addFilter(const QString& id, const QVariantMap& params) {
    const Ops::Def* d = Ops::find(id);
    if (!d) return;
    QVariantMap p = Ops::defaults(*d);
    for (auto it = params.begin(); it != params.end(); ++it) p[it.key()] = it.value();
    m_filters.push_back({id, p, true});
    rebuildFilterList();
    m_filterList->setCurrentRow(int(m_filters.size()) - 1);
    filtersChanged();
}

void InSituTab::rebuildFilterList() {
    const QSignalBlocker b(m_filterList);
    m_filterList->clear();
    for (const Filter& f : m_filters) {
        const Ops::Def* d = Ops::find(f.id);
        auto* it = new QListWidgetItem(d ? Ops::describe(*d, f.params) : f.id);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(f.on ? Qt::Checked : Qt::Unchecked);
        m_filterList->addItem(it);
    }
    if (m_filters.empty()) m_filterPanel->setVisible(false);
}

QString InSituTab::filterSummary() const {
    QStringList s;
    for (const Filter& f : m_filters)
        if (f.on)
            if (const Ops::Def* d = Ops::find(f.id)) s << Ops::describe(*d, f.params);
    return s.join(" → ");
}

void InSituTab::filtersChanged() {
    // a filter changes the value range (normalise, edges, threshold …): new contrast reference
    m_levelsSet = false;
    m_levels.clear();
    saveFilters();
    refreshExportInfo();
    invalidateFrames();
}

void InSituTab::saveFilters() const {
    QJsonArray a;
    for (const Filter& f : m_filters) a.append(QJsonObject{{"id", f.id}, {"on", f.on}, {"params", QJsonObject::fromVariantMap(f.params)}});
    QSettings().setValue("insitu/files/" + QString(m_movie->path).replace('/', '|') + "/filters", QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact)));
}

void InSituTab::restoreFilters() {
    const QString js = QSettings().value("insitu/files/" + QString(m_movie->path).replace('/', '|') + "/filters").toString();
    if (js.isEmpty()) return;
    for (const auto& v : QJsonDocument::fromJson(js.toUtf8()).array()) {
        const QJsonObject o = v.toObject();
        const Ops::Def* d = Ops::find(o.value("id").toString());
        if (!d) continue;
        QVariantMap p = Ops::defaults(*d);
        const QVariantMap saved = o.value("params").toObject().toVariantMap();
        for (auto it = saved.begin(); it != saved.end(); ++it) p[it.key()] = it.value();
        m_filters.push_back({d->id, p, o.value("on").toBool(true)});
    }
    rebuildFilterList();
}

void InSituTab::invalidateFrames() {
    ++m_gen;
    m_cache.clear();
    m_cacheOrder.clear();
    m_cache2.clear();
    m_cacheOrder2.clear();
    m_levels2.clear();
    showFrame(m_cur);
}

void InSituTab::present(ImagePtr img) {
    if (!img) return;
    m_shownRaw = img;
    DisplayParams d;
    d.colormap = m_cmap->currentIndex();
    if (m_contrast->currentIndex() == 1 || !m_levelsSet) {
        auto lv = Proc::autoLevels(*img, 0.2, 99.8);
        d.vmin = lv.first;
        d.vmax = lv.second;
        if (m_contrast->currentIndex() == 0) {
            m_vmin = d.vmin;
            m_vmax = d.vmax;
            m_levelsSet = true;
        }
    } else {
        d.vmin = m_vmin;
        d.vmax = m_vmax;
    }
    const QSize sz(img->width, img->height);
    const bool keep = m_firstShown && sz == m_lastSize;
    m_view->setImage(img, d, keep);
    m_firstShown = true;
    m_lastSize = sz;
}

// ---------------------------------------------------------------- long jobs
void InSituTab::setBusy(const QString& what, bool busy) {
    m_busy = busy;
    m_progBox->setVisible(busy);
    m_progLabel->setText(what);
    m_prog->setRange(0, 0);
    m_driftBtn->setEnabled(!busy);
    m_expBtn->setEnabled(!busy);
    m_framesJob = busy && what != "Reading frame time stamps";  // time stamps: metadata only, any detector
    if (m_detCombo) m_detCombo->setEnabled(!m_framesJob);
    if (busy) m_abort = false;
}

void InSituTab::setProgress(int done, int total, const QString& text) {
    m_prog->setRange(0, std::max(1, total));
    m_prog->setValue(done);
    if (!text.isEmpty()) m_prog->setFormat(text);
}

void InSituTab::startTimes() {
    if (m_movie->timesExact) return;
    setBusy("Reading frame time stamps", true);
    auto mv = m_movie;
    const double provisional = m_movie->duration();
    QPointer<InSituTab> self(this);
    m_job = QtConcurrent::run([this, mv, self, provisional] {
        QElapsedTimer tm;
        tm.start();
        mv->loadTimes([&](int d, int n) {
            if (m_abort) return false;
            const double eta = d > 0 ? tm.elapsed() / 1000.0 * (n - d) / d : 0;
            QMetaObject::invokeMethod(this, [this, d, n, eta] { setProgress(d, n, QString("%p %  ·  frame %1 / %2  ·  %3 s left").arg(d).arg(n).arg(eta, 0, 'f', 0)); }, Qt::QueuedConnection);
            return true;
        });
        QMetaObject::invokeMethod(this, [this, provisional] {
            setBusy("", false);
            // the video end was derived from the provisional duration: follow the exact one
            if (std::fabs((m_sync.end - m_sync.start) - provisional) < 1e-6) {
                const QSignalBlocker b(m_syncEnd);
                m_sync.end = m_sync.start + m_movie->duration();
                m_syncEnd->setValue(m_sync.end);
                saveState();
            }
            emit timesLoaded();
            refreshInfo();
            refreshPlots(false);
            refreshExportInfo();
            showFrame(m_cur);
        }, Qt::QueuedConnection);
    });
}

void InSituTab::estimateDrift() {
    if (m_busy) return;
    DriftOptions o;
    o.step = m_driftStep->value();
    o.smooth = m_driftSmooth->value();
    o.detector = m_movie->detector;
    if (m_filterDrift->isChecked() && !m_filters.empty()) {
        const std::vector<Filter> fl = m_filters;
        o.pre = [fl](const ImagePtr& im) { return applyFilters(im, fl); };
    }
    if (m_driftRoi->isChecked()) {
        o.roi = m_view->roi();
        if (o.roi.isNull()) {
            QMessageBox::information(this, "Drift correction", "Draw a rectangle on a stable feature first (rectangle tool), or untick “Track the selected rectangle”.");
            return;
        }
        // the view may show the cropped, corrected frame: map back to raw frame pixels
        if (m_driftApply->isChecked() && !m_crop.isNull()) o.roi.translate(m_crop.topLeft());
    }
    const int f0 = m_expFrom->value() - 1, f1 = std::max(f0, m_expTo->value() - 1);
    setBusy("Estimating drift", true);
    auto mv = m_movie;
    m_job = QtConcurrent::run([this, mv, o, f0, f1] {
        std::vector<QPointF> sh;
        QString err;
        QElapsedTimer tm;
        tm.start();
        const bool ok = InSitu::estimateDrift(*mv, f0, f1, o, sh, [&](int d, int n) {
            if (m_abort) return false;
            if (d % 5 == 0 || d == n) {
                const double eta = tm.elapsed() / 1000.0 * (n - d) / std::max(1, d);
                QMetaObject::invokeMethod(this, [this, d, n, eta] { setProgress(d, n, QString("%p %  ·  %1 / %2 measured  ·  %3 s left").arg(d).arg(n).arg(eta, 0, 'f', 0)); }, Qt::QueuedConnection);
            }
            return true;
        }, &err);
        QMetaObject::invokeMethod(this, [this, ok, sh = std::move(sh), err, f0, f1]() mutable {
            setBusy("", false);
            if (!ok) {
                m_driftInfo->setText("<span style='color:#ff6b6b'>" + err.toHtmlEscaped() + "</span>");
                emit driftFinished();
                return;
            }
            m_shifts = std::move(sh);
            m_crop = commonCrop(m_shifts, m_movie->width, m_movie->height, f0, f1);
            double maxd = 0;
            for (int k = f0; k <= f1; ++k) maxd = std::max(maxd, std::hypot(m_shifts[size_t(k)].x(), m_shifts[size_t(k)].y()));
            if (m_crop.isNull()) {
                m_driftInfo->setText(QString("<span style='color:#ff6b6b'>Drift of up to %1 px leaves no common area.</span> Shorten the range or track a region.").arg(maxd, 0, 'f', 0));
                m_driftApply->setEnabled(false);
                m_driftApply->setChecked(false);
                emit driftFinished();
                return;
            }
            m_driftInfo->setText(QString("Frames %1–%2: drift up to %3 px. Common area %4 × %5 px (%6 % of the frame).")
                                     .arg(f0 + 1).arg(f1 + 1).arg(maxd, 0, 'f', 1).arg(m_crop.width()).arg(m_crop.height())
                                     .arg(100.0 * m_crop.width() * m_crop.height() / (double(m_movie->width) * m_movie->height), 0, 'f', 0)
                                 + (m_movie->detectors.size() > 1 ? QString(" Measured on %1, applied to all detectors.").arg(m_movie->detectorName().toHtmlEscaped()) : QString()));
            m_driftApply->setEnabled(true);
            emit driftFinished();
            if (m_driftApply->isChecked()) {
                m_firstShown = false;
                invalidateFrames();
            } else {
                m_driftApply->setChecked(true);
            }
            refreshExportInfo();
        }, Qt::QueuedConnection);
    });
}

void InSituTab::exportVideo() {
    if (m_busy) return;
    const int fmt = m_expFormat->currentIndex();
    const bool frames = fmt == 4;
    const QString ff = ffmpegPath();
    if (!frames && ff.isEmpty()) {
        QMessageBox::warning(this, "Export", "ffmpeg is needed for video files.\nLinux: sudo apt install ffmpeg\nmacOS: brew install ffmpeg\n\nPNG frames work without it.");
        return;
    }
    const bool allDet = m_expDet && m_expDet->currentIndex() == 1;
    const QString detTag = m_movie->detectors.size() < 2 ? QString() : "_" + Figure::safeName(allDet ? m_movie->detectors.join("-") : m_movie->detectorName());
    const QString base = QFileInfo(m_movie->path).absolutePath() + "/" + m_movie->name + detTag;
    QString out;
    const bool test = qEnvironmentVariableIsSet("BV_EXPORT_PATH");  // off-screen tests: no dialogs
    if (test) {
        out = qEnvironmentVariable("BV_EXPORT_PATH");
    } else if (frames) {
        out = QFileDialog::getExistingDirectory(this, "Folder for the PNG frames", QFileInfo(m_movie->path).absolutePath());
    } else {
        const QString ext = kFormats[fmt].ext;
        out = QFileDialog::getSaveFileName(this, "Export video", base + "." + ext, QString("%1 (*.%2)").arg(kFormats[fmt].label, ext));
        if (!out.isEmpty() && !out.endsWith("." + ext, Qt::CaseInsensitive)) out += "." + ext;
    }
    if (out.isEmpty()) return;

    struct Job {
        std::shared_ptr<Movie> mv;
        std::shared_ptr<HeatLog> log;
        Sync sync;
        Label label;
        std::vector<QPointF> shifts;
        QRect crop;
        bool drift, fixedLevels, burnLabel, scaleBar;
        double vmin, vmax, fps;
        int cmap, f0, f1, step, fmt, quality, resIndex, width;
        QString out, ff, tag;
        std::vector<int> dets;                          // one panel per detector
        std::vector<std::pair<double, double>> levels;  // fixed levels per panel (if known)
        std::vector<bool> haveLevels;
        std::vector<Filter> filters;
    } j;
    j.mv = m_movie;
    j.log = m_log;
    j.sync = m_sync;
    j.label = m_label;
    j.drift = m_driftApply->isChecked() && !m_crop.isNull() && !m_shifts.empty();
    if (j.drift) {
        j.shifts = m_shifts;
        j.crop = m_crop;
    }
    j.fixedLevels = m_contrast->currentIndex() == 0 && m_levelsSet;
    j.vmin = m_vmin;
    j.vmax = m_vmax;
    if (m_expDet && m_expDet->currentIndex() == 1)
        for (int d = 0; d < int(m_movie->detectors.size()); ++d) j.dets.push_back(d);
    else
        j.dets.push_back(m_movie->detector);
    for (int d : j.dets) {
        auto it = m_levels.find(d);
        const bool cur = d == m_movie->detector && m_levelsSet;
        j.haveLevels.push_back(cur || it != m_levels.end());
        j.levels.push_back(cur ? std::make_pair(m_vmin, m_vmax) : it != m_levels.end() ? it->second : std::make_pair(0.0, 0.0));
    }
    j.cmap = m_cmap->currentIndex();
    j.f0 = m_expFrom->value() - 1;
    j.f1 = std::max(j.f0, m_expTo->value() - 1);
    j.step = m_expStep->value();
    j.fps = m_expFps->value();
    j.fmt = fmt;
    j.quality = m_expQuality->value();
    j.resIndex = m_expRes->currentIndex();
    j.width = m_expWidth->value();
    j.burnLabel = m_expLabel->isChecked() && m_label.show;
    j.scaleBar = m_expScaleBar->isChecked();
    j.out = out;
    j.tag = detTag;
    j.filters = m_filters;
    j.ff = ff;
    const double sbSize = ImageView::s_scaleSize, sbText = ImageView::s_scaleText;
    const int sbCorner = ImageView::s_scaleCorner;
    const QPointF sbFrac = ImageView::s_scaleFrac;

    setBusy("Exporting", true);
    m_job = QtConcurrent::run([this, j, sbSize, sbText, sbCorner, sbFrac]() mutable {
        const int bw = j.drift ? j.crop.width() : j.mv->width, bh = j.drift ? j.crop.height() : j.mv->height;
        static const double sc[] = {1, 0.75, 0.5, 0.25};
        const double f = j.resIndex < 4 ? sc[j.resIndex] : double(j.width) / bw;
        const int pw = std::max(2, int(std::round(bw * f / 2)) * 2), oh = std::max(2, int(std::round(bh * f / 2)) * 2);
        const int np = int(j.dets.size()), ow = pw * np;
        // fixed contrast for detectors never shown: from the first exported frame of that detector
        if (j.fixedLevels)
            for (int i = 0; i < np; ++i)
                if (!j.haveLevels[size_t(i)]) {
                    ImagePtr ref = j.mv->frame(j.f0, j.dets[size_t(i)]);
                    if (ref && j.drift) ref = applyDrift(*ref, j.shifts[size_t(j.f0)], j.crop);
                    if (ref) ref = applyFilters(ref, j.filters);
                    if (ref) j.levels[size_t(i)] = Proc::autoLevels(*ref, 0.2, 99.8);
                    j.haveLevels[size_t(i)] = bool(ref);
                }
        QProcess proc;
        if (j.fmt != 4) {
            QStringList a = {"-y", "-hide_banner", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24",
                             "-s", QString("%1x%2").arg(ow).arg(oh), "-r", QString::number(j.fps), "-i", "-"};
            if (j.fmt == 0) a << "-c:v" << "libx264" << "-preset" << "medium" << "-crf" << QString::number(j.quality) << "-pix_fmt" << "yuv420p" << "-movflags" << "+faststart";
            else if (j.fmt == 1) a << "-c:v" << "libvpx-vp9" << "-crf" << QString::number(std::max(15, j.quality + 10)) << "-b:v" << "0" << "-row-mt" << "1";
            else if (j.fmt == 2) a << "-filter_complex" << "[0:v]split[a][b];[a]palettegen=stats_mode=diff[p];[b][p]paletteuse=dither=bayer:bayer_scale=3" << "-loop" << "0";
            else a << "-c:v" << "mjpeg" << "-q:v" << "3";
            a << j.out;
            proc.start(j.ff, a);
            if (!proc.waitForStarted(10000)) {
                QMetaObject::invokeMethod(this, [this] { setBusy("", false); QMessageBox::warning(this, "Export", "Could not start ffmpeg."); }, Qt::QueuedConnection);
                return;
            }
        }
        QElapsedTimer tm;
        tm.start();
        const int n = (j.f1 - j.f0) / j.step + 1;
        int done = 0;
        QString error;
        for (int k = j.f0; k <= j.f1 && !m_abort; k += j.step, ++done) {
            QImage q(ow, oh, QImage::Format_RGB888);
            q.fill(Qt::black);
            QPainter p(&q);
            p.setRenderHint(QPainter::Antialiasing);
            bool readOk = true;
            for (int i = 0; i < np; ++i) {
                ImagePtr img = j.mv->frame(k, j.dets[size_t(i)]);
                if (!img) { readOk = false; break; }
                if (j.drift) img = applyDrift(*img, j.shifts[size_t(k)], j.crop);
                img = applyFilters(img, j.filters);
                if (!img) { readOk = false; break; }
                DisplayParams d;
                d.colormap = j.cmap;
                if (j.fixedLevels && j.haveLevels[size_t(i)]) { d.vmin = j.levels[size_t(i)].first; d.vmax = j.levels[size_t(i)].second; }
                else { auto lv = Proc::autoLevels(*img, 0.2, 99.8); d.vmin = lv.first; d.vmax = lv.second; }
                const QRectF area(i * pw, 0, pw, oh);
                p.drawImage(area.topLeft(), Render::toQImage(*img, d).scaled(pw, oh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
                if (j.scaleBar && img->scaleX > 0) Render::scaleBar(p, area, *img, double(pw) / img->width, sbSize, sbCorner, sbFrac, sbText);
                if (np > 1) {  // detector name in a corner free of the data label and the scale bar
                    QFont fn = p.font();
                    fn.setPixelSize(std::max(10, oh / 28));
                    fn.setBold(true);
                    p.setFont(fn);
                    const QString name = j.mv->detectorName(j.dets[size_t(i)]);
                    QRectF tr = p.fontMetrics().boundingRect(name);
                    tr.adjust(-6, -3, 6, 3);
                    int corner = 3;  // TR, TL, BR, BL: first one not taken
                    for (int c : {3, 2, 1, 0})
                        if (!(j.burnLabel && j.label.corner == c) && !(j.scaleBar && sbCorner == c)) { corner = c; break; }
                    const double mg = oh / 60.0;
                    if (corner == 3) tr.moveTopRight(area.topRight() + QPointF(-mg, mg));
                    else if (corner == 2) tr.moveTopLeft(area.topLeft() + QPointF(mg, mg));
                    else if (corner == 1) tr.moveBottomRight(area.bottomRight() + QPointF(-mg, -mg));
                    else tr.moveBottomLeft(area.bottomLeft() + QPointF(mg, -mg));
                    p.fillRect(tr, QColor(0, 0, 0, 150));
                    p.setPen(Qt::white);
                    p.drawText(tr, Qt::AlignCenter, name);
                }
                if (i > 0) p.fillRect(QRectF(i * pw - 1, 0, 2, oh), Qt::black);
            }
            if (!readOk) { p.end(); error = QString("Could not read frame %1.").arg(k + 1); break; }
            {
                const QRectF area(0, 0, pw, oh);
                if (j.burnLabel) {
                    const double movieT = j.mv->times[size_t(k)];
                    drawLabel(p, area, j.label, labelLines(j.label, j.log.get(), j.sync.logTime(movieT, j.mv->duration()), movieT, k, j.mv->frames));
                }
            }
            p.end();
            if (j.fmt == 4) {
                if (!q.save(QString("%1/%2_%3.png").arg(j.out, Figure::safeName(j.mv->name) + j.tag).arg(done + 1, 5, 10, QChar('0')))) { error = "Could not write the PNG frames."; break; }
            } else {
                for (int y = 0; y < oh; ++y) proc.write(reinterpret_cast<const char*>(q.constScanLine(y)), qint64(ow) * 3);
                while (proc.bytesToWrite() > 64 * 1024 * 1024) proc.waitForBytesWritten(1000);
                if (proc.state() != QProcess::Running) { error = "ffmpeg stopped: " + QString::fromLocal8Bit(proc.readAllStandardError()).trimmed(); break; }
            }
            if (done % 3 == 0 || done == n - 1) {
                const double eta = tm.elapsed() / 1000.0 * (n - done - 1) / std::max(1, done + 1);
                QMetaObject::invokeMethod(this, [this, done, n, eta] { setProgress(done + 1, n, QString("%p %  ·  frame %1 / %2  ·  %3 s left").arg(done + 1).arg(n).arg(eta, 0, 'f', 0)); }, Qt::QueuedConnection);
            }
        }
        if (j.fmt != 4) {
            proc.closeWriteChannel();
            if (m_abort) proc.kill();
            proc.waitForFinished(-1);
            if (error.isEmpty() && !m_abort && (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0))
                error = "ffmpeg failed: " + QString::fromLocal8Bit(proc.readAllStandardError()).trimmed();
            if (m_abort) QFile::remove(j.out);
        }
        const bool cancelled = m_abort;
        const double secs = tm.elapsed() / 1000.0;
        QMetaObject::invokeMethod(this, [this, error, cancelled, secs, j, done] {
            setBusy("", false);
            if (qEnvironmentVariableIsSet("BV_EXPORT_PATH")) { std::printf("export: %s (%d frames, %.1f s)\n", error.isEmpty() ? "ok" : qPrintable(error), done, secs); std::fflush(stdout); emit exportFinished(); return; }
            if (cancelled) return;
            if (!error.isEmpty()) QMessageBox::warning(this, "Export", error);
            else QMessageBox::information(this, "Export", QString("Wrote %1 frames in %2 s:\n%3").arg(done).arg(secs, 0, 'f', 0).arg(j.out));
        }, Qt::QueuedConnection);
    });
}

// ---------------------------------------------------------------- hand-made logs
void InSituTab::openExpressionEditor() {
    QDialog dlg(this);
    dlg.setWindowTitle("Log from expressions");
    dlg.resize(1000, 720);
    auto* v = new QVBoxLayout(&dlg);
    auto* help = new QLabel(exprHelpHtml());
    help->setWordWrap(true);
    help->setTextFormat(Qt::RichText);
    help->setStyleSheet(Theme::css("QLabel { background: rgba(255,255,255,0.04); padding: 8px; border-radius: 6px; }"));
    v->addWidget(help);

    auto* table = new QTableWidget(0, 4);
    table->setHorizontalHeaderLabels({"Name", "Symbol", "Unit", "Expression of t (s)"});
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    table->setColumnWidth(0, 150);
    table->setColumnWidth(1, 80);
    table->setColumnWidth(2, 80);
    table->verticalHeader()->setVisible(false);
    const QString tutorial = exprTutorialHtml();
    table->horizontalHeaderItem(3)->setToolTip(tutorial);
    table->horizontalHeaderItem(0)->setToolTip("Name shown on the plot axis and button, e.g. Temperature, Dose");
    table->horizontalHeaderItem(1)->setToolTip("Short symbol: used in the video label and by the rows below (letters, digits, _), e.g. T, dose, flux");
    table->horizontalHeaderItem(2)->setToolTip("Unit shown in the label and on the plot, e.g. °C, dpa, ions/cm²");
    auto addRow = [table, tutorial](const ExprChannel& c) {
        const int r = table->rowCount();
        table->insertRow(r);
        table->setItem(r, 0, new QTableWidgetItem(c.name));
        table->setItem(r, 1, new QTableWidgetItem(c.key));
        table->setItem(r, 2, new QTableWidgetItem(c.unit));
        auto* e = new QTableWidgetItem(c.expr);
        e->setToolTip(tutorial);
        table->setItem(r, 3, e);
    };
    v->addWidget(table, 1);

    auto* rangeRow = new QHBoxLayout;
    auto* t0 = new QDoubleSpinBox;
    auto* t1 = new QDoubleSpinBox;
    auto* dt = new QDoubleSpinBox;
    for (auto* sp : {t0, t1}) {
        sp->setRange(-1e7, 1e7);
        sp->setDecimals(1);
        sp->setSuffix(" s");
    }
    dt->setRange(0.001, 3600);
    dt->setDecimals(3);
    dt->setSuffix(" s");
    rangeRow->addWidget(new QLabel("Log from"));
    rangeRow->addWidget(t0);
    rangeRow->addWidget(new QLabel("to"));
    rangeRow->addWidget(t1);
    rangeRow->addWidget(new QLabel("every"));
    rangeRow->addWidget(dt);
    auto* fit = new QPushButton("Fit the video");
    fit->setToolTip("Range = the video on the log timeline (with the current synchronisation)");
    rangeRow->addWidget(fit);
    rangeRow->addStretch();
    v->addLayout(rangeRow);

    auto* preview = new XYPlot;
    preview->setMinimumHeight(170);
    v->addWidget(preview, 1);
    auto* status = new QLabel;
    status->setWordWrap(true);
    status->setTextFormat(Qt::RichText);
    v->addWidget(status);

    auto* btnRow = new QHBoxLayout;
    auto* add = new QPushButton("Add channel");
    auto* del = new QPushButton("Remove channel");
    auto* presets = new QPushButton("Examples ▾");
    auto* loadB = new QPushButton("Open…");
    auto* saveB = new QPushButton("Save…");
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bb->button(QDialogButtonBox::Ok)->setText("Use this log");
    for (auto* b : {add, del, presets, loadB, saveB}) btnRow->addWidget(b);
    btnRow->addStretch();
    btnRow->addWidget(bb);
    v->addLayout(btnRow);

    auto current = [&]() {
        ExprLogDef d;
        d.t0 = t0->value();
        d.t1 = t1->value();
        d.dt = dt->value();
        for (int r = 0; r < table->rowCount(); ++r) {
            auto txt = [&](int c) { return table->item(r, c) ? table->item(r, c)->text().trimmed() : QString(); };
            if (txt(1).isEmpty() && txt(3).isEmpty()) continue;
            d.channels.push_back({txt(0), txt(1), txt(2), txt(3)});
        }
        return d;
    };
    auto load = [&](const ExprLogDef& d) {
        table->setRowCount(0);
        for (const auto& c : d.channels) addRow(c);
        const QSignalBlocker b0(t0), b1(t1), b2(dt);
        t0->setValue(d.t0);
        t1->setValue(d.t1);
        dt->setValue(d.dt);
    };
    std::shared_ptr<HeatLog> built;
    auto update = [&]() {
        QString err;
        auto l = buildFromExpressions(current(), &err);
        bb->button(QDialogButtonBox::Ok)->setEnabled(bool(l));
        if (!l) {
            status->setText("<span style='color:#ff6b6b'>" + err.toHtmlEscaped() + "</span>");
            preview->setSeries({}, true);
            built.reset();
            return;
        }
        built = std::shared_ptr<HeatLog>(l.release());
        std::vector<XYPlot::Series> ser;
        int row = std::max(0, table->currentRow());
        for (size_t i = 0; i < built->ch.size(); ++i) {
            if (int(i) != row && built->ch.size() > 1) continue;  // the selected channel
            ser.push_back({built->t, built->ch[i].v, built->ch[i].color, built->ch[i].name, false});
            preview->setLabels("Log time (s)", built->ch[i].unit.isEmpty() ? built->ch[i].name : QString("%1 (%2)").arg(built->ch[i].name, built->ch[i].unit));
        }
        preview->setSeries(ser, true);
        QStringList summary;
        for (const auto& c : built->ch) {
            double mn = 1e300, mx = -1e300;
            for (double x : c.v) if (std::isfinite(x)) { mn = std::min(mn, x); mx = std::max(mx, x); }
            summary << QString("%1: %2 … %3").arg(c.key, formatValue(c, mn), formatValue(c, mx));
        }
        status->setText(QString("<span style='color:#57e08a'>OK</span> — %1 samples. %2").arg(built->t.size()).arg(summary.join(" · ").toHtmlEscaped()));
    };

    // defaults: last definition used, or a 2 °C/s ramp over the video
    ExprLogDef def;
    if (m_log && m_log->fromExpressions) def = m_log->expressions;
    else if (!ExprLogDef::fromJson(QSettings().value("insitu/lastExpr").toString(), def)) {
        def.channels = {{"Temperature", "T", "°C", "min(25 + 2*t, 1200)"}};
    }
    if (!(m_log && m_log->fromExpressions)) {
        def.t0 = std::min(0.0, m_sync.start);
        def.t1 = std::max(m_movie->duration(), m_sync.end);
        def.dt = std::max(0.05, std::round(10 * (def.t1 - def.t0) / 20000) / 10);
    }
    load(def);

    connect(fit, &QPushButton::clicked, &dlg, [&] {
        t0->setValue(std::floor(m_sync.start));
        t1->setValue(std::ceil(m_sync.end));
    });
    connect(add, &QPushButton::clicked, &dlg, [&] {
        addRow({"Dose", "dose", "dpa", "1e-3 * t"});
        table->setCurrentCell(table->rowCount() - 1, 3);
        update();
    });
    connect(del, &QPushButton::clicked, &dlg, [&] {
        if (table->currentRow() >= 0) table->removeRow(table->currentRow());
        update();
    });
    auto* menu = new QMenu(presets);
    auto preset = [&](const QString& title, std::vector<ExprChannel> ch) {
        menu->addAction(title, &dlg, [&, ch] {
            ExprLogDef d = current();
            d.channels = ch;
            load(d);
            update();
        });
    };
    preset("Linear ramp: 25 → 1200 °C at 2 °C/s", {{"Temperature", "T", "°C", "min(25 + 2*t, 1200)"}});
    preset("Ramp, hold 10 min, cool (rates in °C/min)",
           {{"Heating rate", "rate", "°C/min", "60"}, {"Hold temperature", "Th", "°C", "800"},
            {"Temperature", "T", "°C", "if(t < (Th-25)/rate*60, 25 + rate*t/60, if(t < (Th-25)/rate*60 + 600, Th, max(25, Th - rate*(t - (Th-25)/rate*60 - 600)/60)))"}});
    preset("Hand-written points (time s, °C)", {{"Temperature", "T", "°C", "interp(t, 0, 25, 60, 150, 300, 600, 420, 600, 600, 900)"}});
    preset("Step-wise setpoints (time s, °C)", {{"Temperature", "T", "°C", "steps(t, 0, 25, 120, 300, 240, 500, 360, 700)"}});
    preset("Irradiation: constant flux → fluence and dose",
           {{"Ion flux", "flux", "ions/cm²/s", "1e12"},
            {"Fluence", "fluence", "ions/cm²", "flux * max(t, 0)"},
            {"Dose", "dpa", "dpa", "fluence * 1e-15"}});
    preset("Irradiation with beam on / off times", {{"Ion flux", "flux", "ions/cm²/s", "if((t >= 0 && t < 300) || (t >= 400 && t < 700), 1e12, 0)"},
                                                     {"Fluence", "fluence", "ions/cm²", "1e12 * (clamp(t, 0, 300) + clamp(t - 400, 0, 300))"},
                                                     {"Dose", "dpa", "dpa", "fluence * 1e-15"}});
    presets->setMenu(menu);
    presets->setToolTip("Complete recipes to start from: ramps, hand-written points, set-points, irradiation dose");
    help->setToolTip(tutorial);
    help->setText(exprHelpHtml() + "<br><i>Hover over the Expression column for a step-by-step guide.</i>");
    connect(loadB, &QPushButton::clicked, &dlg, [&] {
        const QString f = QFileDialog::getOpenFileName(&dlg, "Open log definition", QFileInfo(m_movie->path).absolutePath(), "OpenTEM log definition (*.bvlog *.json)");
        if (f.isEmpty()) return;
        QFile fl(f);
        ExprLogDef d;
        if (fl.open(QIODevice::ReadOnly) && ExprLogDef::fromJson(QString::fromUtf8(fl.readAll()), d)) {
            load(d);
            update();
        } else {
            QMessageBox::warning(&dlg, "Open", "Not an OpenTEM log definition.");
        }
    });
    connect(saveB, &QPushButton::clicked, &dlg, [&] {
        QString f = QFileDialog::getSaveFileName(&dlg, "Save log definition", QFileInfo(m_movie->path).absolutePath() + "/" + m_movie->name + ".bvlog",
                                                 "OpenTEM log definition (*.bvlog)");
        if (f.isEmpty()) return;
        if (!f.endsWith(".bvlog")) f += ".bvlog";
        QFile fl(f);
        if (fl.open(QIODevice::WriteOnly)) fl.write(current().toJson().toUtf8());
    });
    connect(table, &QTableWidget::itemChanged, &dlg, [&](QTableWidgetItem* it) {
        if (it && it->column() == 3 && it->toolTip().isEmpty()) it->setToolTip(tutorial);
        update();
    });
    connect(table, &QTableWidget::currentCellChanged, &dlg, [&] { update(); });
    for (auto* sp : {t0, t1, dt}) connect(sp, &QDoubleSpinBox::valueChanged, &dlg, [&] { update(); });
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    update();
    if (dlg.exec() != QDialog::Accepted || !built) return;
    QSettings().setValue("insitu/lastExpr", current().toJson());
    const bool hadExpr = m_log && m_log->fromExpressions;
    setLog(built, !hadExpr);  // keep a hand-set synchronisation when editing an expression log
}
