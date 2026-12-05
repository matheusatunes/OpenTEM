#include "MainWindow.h"
#include <QProcess>
#include "DisplayPanel.h"
#include "ExperimentsPanel.h"
#include "ImageView.h"
#include "ProcessingPanel.h"
#include "ProfileView.h"
#include "SignalTab.h"
#include "SpectrumImageTab.h"
#include "DpcTab.h"
#include "EelsTab.h"
#include "EftemDialog.h"
#include "ExportDialog.h"
#include "core/Colormaps.h"
#include "io/Figure.h"
#include "PeriodicTable.h"
#include "QuantPanel.h"
#include "core/Xray.h"
#include "SpectrumView.h"
#include "Theme.h"
#include "core/Processing.h"
#include "core/Units.h"
#include "io/Export.h"
#include <QAction>
#include <QActionGroup>
#include <QUrl>
#include <QDesktopServices>
#include <QScreen>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QFrame>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <functional>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QScrollArea>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QPointer>
#include <QTabWidget>
#include "TileTabs.h"
#include "SaedTab.h"
#include "ParticleTab.h"
#include "io/SiPresets.h"
#include "io/GatanDM.h"
#include "InSituTab.h"
#include "FourDTab.h"
#include "core/FourD.h"
#include "core/InSitu.h"
#include <QProgressBar>
#include <QInputDialog>
#include <QListWidget>
#include <QTextBrowser>
#include "StatusLight.h"
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <QLineEdit>
#include <QPushButton>
#include <nlohmann/json.hpp>
#include <QPainterPath>
#include <QConicalGradient>
#include <cmath>
#include <QRegularExpression>

static QIcon glyph(const QString& text, QColor c = Theme::text()) {
    // Small text/symbol icons drawn at runtime (no external icon set needed).
    QPixmap pm(40, 40);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QFont f("Inter");
    f.setPixelSize(text.size() > 2 ? 15 : 26);
    f.setBold(true);
    p.setFont(f);
    p.setPen(c);
    p.drawText(pm.rect(), Qt::AlignCenter, text);
    return QIcon(pm);
}

static QIcon toolIcon(int kind) {
    QPixmap pm(40, 40);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPen pen(Theme::text(), 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    switch (kind) {
        case 0: {  // pan: four-way arrows
            p.drawLine(20, 6, 20, 34);
            p.drawLine(6, 20, 34, 20);
            for (auto [x, y, dx, dy] : {std::tuple{20, 6, 1, 1}, {20, 34, 1, -1}}) {
                p.drawLine(x, y, x - 5 * dx, y + 5 * dy);
                p.drawLine(x, y, x + 5 * dx, y + 5 * dy);
            }
            p.drawLine(6, 20, 11, 15); p.drawLine(6, 20, 11, 25);
            p.drawLine(34, 20, 29, 15); p.drawLine(34, 20, 29, 25);
            break;
        }
        case 1:  // rectangle
            p.setPen(QPen(Theme::roi(), 3));
            p.setBrush(QColor(255, 197, 51, 50));
            p.drawRect(8, 10, 24, 20);
            break;
        case 2:  // line
            p.setPen(QPen(Theme::accent(), 3, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(8, 32, 32, 8);
            p.setBrush(Theme::accent());
            p.drawEllipse(QPointF(8, 32), 3.5, 3.5);
            p.drawEllipse(QPointF(32, 8), 3.5, 3.5);
            break;
        case 3:  // fit
            p.drawRect(9, 9, 22, 22);
            p.drawLine(4, 4, 11, 11); p.drawLine(36, 4, 29, 11); p.drawLine(4, 36, 11, 29); p.drawLine(36, 36, 29, 29);
            break;
        case 4: {  // scale bar
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::text());
            p.drawRect(6, 24, 28, 5);
            QFont f("Roboto Condensed");
            f.setPixelSize(13);
            f.setBold(true);
            p.setFont(f);
            p.setPen(Theme::text());
            p.drawText(QRect(4, 4, 32, 18), Qt::AlignLeft | Qt::AlignVCenter, "nm");
            break;
        }
        case 5:  // export
            p.drawLine(20, 6, 20, 26);
            p.drawLine(20, 26, 13, 19); p.drawLine(20, 26, 27, 19);
            p.drawLine(7, 28, 7, 34); p.drawLine(7, 34, 33, 34); p.drawLine(33, 34, 33, 28);
            break;
    }
    return QIcon(pm);
}

// Toolbar / menu icons of the analysis modules (drawn in the running theme's colours).
static QIcon moduleIcon(int kind) {
    QPixmap pm(40, 40);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink = Theme::text(), acc = Theme::accent(), acc2 = Theme::accent2();
    switch (kind) {
        case 0: {  // SAED: direct beam, a ring and a hexagonal spot net
            p.setPen(QPen(Theme::textDim(), 1.6));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(QPointF(20, 20), 16, 16);
            p.setPen(Qt::NoPen);
            p.setBrush(acc);
            for (int k = 0; k < 6; ++k) {
                const double a = k * M_PI / 3 + M_PI / 6;
                p.drawEllipse(QPointF(20 + 9.5 * std::cos(a), 20 + 9.5 * std::sin(a)), 2.6, 2.6);
            }
            p.setBrush(ink);
            p.drawEllipse(QPointF(20, 20), 4.2, 4.2);
            break;
        }
        case 1: {  // DPC: field-direction colour wheel with an arrow
            QConicalGradient g(20, 20, 0);
            for (int k = 0; k <= 6; ++k) g.setColorAt(k / 6.0, QColor::fromHsvF(std::fmod(k / 6.0, 1.0), 0.85, 0.95));
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawEllipse(QPointF(20, 20), 16, 16);
            p.setBrush(Theme::bg());
            p.drawEllipse(QPointF(20, 20), 7, 7);
            p.setPen(QPen(ink, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(QPointF(13, 27), QPointF(27, 13));
            p.drawLine(QPointF(27, 13), QPointF(19, 14));
            p.drawLine(QPointF(27, 13), QPointF(26, 21));
            break;
        }
        case 2: {  // particles: bubbles of several sizes
            p.setPen(QPen(Theme::roi(), 2.4));
            p.setBrush(QColor(255, 197, 51, 45));
            p.drawEllipse(QPointF(14, 15), 9, 9);
            p.drawEllipse(QPointF(28.5, 26), 7, 7);
            p.drawEllipse(QPointF(12, 31), 4, 4);
            p.drawEllipse(QPointF(30, 9), 3.2, 3.2);
            break;
        }
        case 3: {  // EDX: spectrum with peaks
            QPainterPath path;
            path.moveTo(4, 34);
            const double pk[][3] = {{11, 22, 2.2}, {19, 9, 1.8}, {28, 18, 2.0}, {34, 27, 1.6}};
            for (double x = 4; x <= 36; x += 0.5) {
                double y = 34 - 2 * std::exp(-(x - 4) / 12);
                for (const auto& q : pk) y -= (34 - q[1]) * std::exp(-0.5 * std::pow((x - q[0]) / q[2], 2));
                path.lineTo(x, y);
            }
            path.lineTo(36, 34);
            path.closeSubpath();
            QColor f = acc2;
            f.setAlpha(90);
            p.setPen(QPen(acc2, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(f);
            p.drawPath(path);
            p.setPen(QPen(ink, 2));
            p.drawLine(3, 35, 37, 35);
            break;
        }
        case 4: {  // 4D-STEM: scan grid, each position holding a diffraction pattern
            p.setPen(QPen(Theme::textDim(), 1.4));
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) {
                    const QRectF r(4 + i * 11, 4 + j * 11, 10, 10);
                    p.setBrush(i == 1 && j == 1 ? acc : Theme::panel());
                    p.drawRoundedRect(r, 2, 2);
                    p.save();
                    p.setPen(Qt::NoPen);
                    p.setBrush(i == 1 && j == 1 ? Theme::bg() : acc);
                    p.drawEllipse(r.center(), 1.9, 1.9);
                    p.restore();
                }
            break;
        }
        case 5: {  // in situ heating: thermometer with a flame
            p.setPen(QPen(ink, 2.4));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(10, 4, 8, 24), 4, 4);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0xff, 0x4d, 0x3d));
            p.drawEllipse(QPointF(14, 31), 6, 6);
            p.drawRect(QRectF(12.5, 13, 3, 16));
            QPainterPath fl;
            fl.moveTo(29, 36);
            fl.cubicTo(21, 34, 22, 25, 27, 20);
            fl.cubicTo(27, 25, 30, 26, 31, 22);
            fl.cubicTo(36, 27, 37, 34, 29, 36);
            p.setBrush(acc);
            p.drawPath(fl);
            break;
        }
        case 6: {  // EELS: zero-loss peak, plasmon and an edge with a shaded window
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(90, 200, 255, 70));
            p.drawRect(QRectF(24, 6, 10, 30));
            QPainterPath s;
            s.moveTo(3, 35);
            s.lineTo(6, 34); s.lineTo(8, 5); s.lineTo(10, 34); s.lineTo(13, 28); s.lineTo(16, 32);
            s.lineTo(24, 33); s.lineTo(25, 20); s.lineTo(30, 25); s.lineTo(37, 29);
            p.setPen(QPen(acc, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(s);
            p.setPen(QPen(ink, 1.6));
            p.drawLine(QPointF(3, 36), QPointF(37, 36));
            break;
        }
    }
    return QIcon(pm);
}

static QIcon fileIcon(bool folder) {
    QPixmap pm(40, 40);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(Theme::text(), 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (folder) {
        QPainterPath path;
        path.moveTo(5, 12); path.lineTo(15, 12); path.lineTo(18, 15); path.lineTo(35, 15);
        path.lineTo(35, 32); path.lineTo(5, 32); path.closeSubpath();
        p.setBrush(Theme::c("#3fd3ff", 60));
        p.drawPath(path);
    } else {
        QPainterPath path;
        path.moveTo(10, 5); path.lineTo(24, 5); path.lineTo(31, 12); path.lineTo(31, 35); path.lineTo(10, 35); path.closeSubpath();
        p.setBrush(Theme::c("#3fd3ff", 60));
        p.drawPath(path);
        p.drawLine(24, 5, 24, 12); p.drawLine(24, 12, 31, 12);
    }
    return QIcon(pm);
}

static constexpr int kDockStateVersion = 2;  // 2: Settings on the left, Experiments on the right

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("OpenTEM");
    // images of the open tabs, offered as the second half of split views (side view, EELS / EDX right panel)
    extSourceProvider() = [this](const QWidget* exclude) {
        QList<ExtSource> out;
        auto addWorkspace = [&](const QString& name, auto* t) {
            QPointer<QWidget> p(t);
            using T = std::remove_pointer_t<decltype(t)>;
            ImagePtr im = t->selectedImage();
            if (!im) return;
            out.push_back({name + " — " + im->title,
                           [p] { auto* w = qobject_cast<T*>(p.data()); return w ? w->selectedImage() : ImagePtr(); },
                           [p] { auto* w = qobject_cast<T*>(p.data()); return w ? w->selectedDisplay() : DisplayParams{}; }, {}});
        };
        for (auto it = m_experiments.begin(); it != m_experiments.end(); ++it) {
            const QString pre = it.key() == m_currentPath ? QString() : QFileInfo(it.key()).completeBaseName() + " › ";
            TileTabs* tabs = it->tabs;
            for (int i = 0; i < tabs->count(); ++i) {
                QWidget* w = tabs->widget(i);
                if (w == exclude) continue;
                const QString name = pre + tabs->tabBar()->tabText(i);
                if (auto* st = qobject_cast<SignalTab*>(w)) {
                    if (!st->isImage() || !st->image()) continue;
                    QPointer<SignalTab> p(st);
                    out.push_back({name, [p] { return p ? p->image() : ImagePtr(); }, [p] { return p ? p->display() : DisplayParams{}; }, st});
                } else if (auto* e = qobject_cast<EelsTab*>(w)) addWorkspace(name, e);
                else if (auto* s = qobject_cast<SpectrumImageTab*>(w)) addWorkspace(name, s);
                else if (auto* f = qobject_cast<FourDTab*>(w)) addWorkspace(name, f);
                else if (auto* d = qobject_cast<DpcTab*>(w)) addWorkspace(name, d);
                else if (auto* pt = qobject_cast<ParticleTab*>(w)) addWorkspace(name, pt);
            }
        }
        return out;
    };
    setWindowIcon(QIcon(":/icon.png"));
    m_stack = new QStackedWidget(this);
    m_welcome = new QWidget;
    {
        auto* l = new QVBoxLayout(m_welcome);
        // OpenTEM and X-MAT logos side by side, with a thin divider
        const qreal dpr = qApp->devicePixelRatio();
        auto logoLabel = [dpr](const QString& res, int px) {
            auto* l = new QLabel;
            QPixmap pm = QPixmap(res).scaled(int(px * dpr), int(px * dpr), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            pm.setDevicePixelRatio(dpr);
            l->setPixmap(pm);
            l->setAlignment(Qt::AlignCenter);
            return l;
        };
        auto* logos = new QWidget;
        auto* ll = new QHBoxLayout(logos);
        ll->setSpacing(34);
        ll->addStretch();
        ll->addWidget(logoLabel(":/icon.png", 180));
        auto* div = new QFrame;
        div->setFixedSize(2, 150);
        div->setStyleSheet(Theme::css("background:#334052;"));
        ll->addWidget(div);
        auto* xmat = logoLabel(":/xmat.png", 170);
        xmat->setToolTip("[X-MAT], Montanuniversität Leoben");
        ll->addWidget(xmat);
        ll->addStretch();
        QWidget* logo = logos;
        auto* t = new QLabel(Theme::css("<div style='font-size:26pt; font-weight:600; color:#d8e0ec'>OpenTEM</div>"
                             "<div style='color:#8a98ad; font-size:11pt'>Fast viewer for TEM / STEM / EDX / SAED / in situ data (.emd, .dm3, .dm4)</div>"
                             "<div style='color:#8a98ad; margin-top:14px'>Pick an experiment on the right, or press <b>Ctrl+O</b>.</div>"
                             "<div style='color:#8a98ad; margin-top:22px; font-size:9pt'>Made at [X-MAT] · Montanuniversität Leoben</div>"));
        t->setAlignment(Qt::AlignCenter);
        l->addStretch();
        l->addWidget(logo);
        l->addWidget(t);
        l->addStretch();
    }
    m_stack->addWidget(m_welcome);
    setCentralWidget(m_stack);

    m_cursorLabel = new QLabel;
    m_fileLabel = new QLabel;
    statusBar()->addWidget(m_cursorLabel, 1);
    statusBar()->addPermanentWidget(m_fileLabel);
    m_loadBar = new QProgressBar;
    m_loadBar->setRange(0, 0);  // busy indicator while a file is being opened
    m_loadBar->setMaximumWidth(160);
    m_loadBar->setMaximumHeight(14);
    m_loadBar->setTextVisible(false);
    m_loadBar->setVisible(false);
    statusBar()->addPermanentWidget(m_loadBar);

    buildDocks();
    buildActions();

    connect(&m_loader, &QFutureWatcher<std::shared_ptr<Loaded>>::finished, this, &MainWindow::finishOpen);
    connect(&m_loader, &QFutureWatcher<std::shared_ptr<Loaded>>::finished, this, [this] {
        if (!m_openQueue.isEmpty()) { const QString next = m_openQueue.takeFirst(); QMetaObject::invokeMethod(this, [this, next] { openFile(next); }, Qt::QueuedConnection); }
    });

    QSettings s;
    restoreGeometry(s.value("geometry").toByteArray());
    if (!restoreState(s.value("state").toByteArray(), kDockStateVersion))  // older layouts (experiments on the left) are dropped once
        resizeDocks({m_settingsDock, m_expDock}, {380, 270}, Qt::Horizontal);
    m_profileDock->hide();
    resize(s.contains("geometry") ? size() : QSize(1600, 980));
}

MainWindow::~MainWindow() = default;

void MainWindow::closeEvent(QCloseEvent* e) {
    QSettings s;
    s.setValue("geometry", saveGeometry());
    s.setValue("state", saveState(kDockStateVersion));
    if (!m_expPanel->folder().isEmpty()) s.setValue("lastFolder", m_expPanel->folder());
    e->accept();
}

// ---------------------------------------------------------------- docks
void MainWindow::buildDocks() {
    setDockNestingEnabled(true);
    // experiments
    m_expPanel = new ExperimentsPanel;
    auto* dl = m_expDock = new QDockWidget("Experiments", this);
    dl->setObjectName("experiments");
    dl->setWidget(m_expPanel);
    dl->setMinimumWidth(170);
    addDockWidget(Qt::RightDockWidgetArea, dl);
    connect(m_expPanel, &ExperimentsPanel::openRequested, this, &MainWindow::openFile);
    connect(m_expPanel, &ExperimentsPanel::chooseFolderRequested, this, &MainWindow::chooseFolder);

    // right panel with sections
    m_display = new DisplayPanel;
    m_props = new QTreeWidget;
    m_props->setColumnCount(2);
    m_props->setHeaderLabels({"Property", "Value"});
    m_props->setRootIsDecorated(true);
    m_props->setIndentation(10);
    m_props->setAlternatingRowColors(true);
    m_props->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_props->setMinimumHeight(260);
    m_procPanel = new ProcessingPanel;
    auto* right = new QWidget;
    auto* rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->setSpacing(2);
    rl->addWidget(new Section("Display Settings", m_display));
    rl->addWidget(new Section("Object Properties", m_props));
    rl->addWidget(new Section("Processing Settings", m_procPanel));
    m_ptable = new PeriodicTable;
    m_ptable->setLineChoice(true);
    m_ptableSection = new Section("Periodic Table (Spectrum Imaging)", m_ptable);
    rl->insertWidget(2, m_ptableSection);
    m_ptableSection->hide();
    m_quantPanel = new QuantPanel;
    m_quantSection = new Section("EDX Quantification", m_quantPanel);
    rl->insertWidget(3, m_quantSection);
    m_quantSection->hide();
    connect(m_quantPanel, &QuantPanel::changed, this, [this](const EdsQuant::Settings& s) {
        if (auto* si = currentSi()) { si->setQuantSettings(s); m_ptable->setLimits(s.e0, si->spectrumMaxKeV()); }
        else if (auto* t = currentTab(); t && t->spectrumView()) {
            t->spectrumView()->setQuantSettings(s);
            m_ptable->setLimits(s.e0, t->spectrumView()->spectrumMaxKeV());
        }
    });
    auto curSpec = [this]() -> SpectrumView* { auto* t = currentTab(); return t ? t->spectrumView() : nullptr; };
    connect(m_ptable, &PeriodicTable::toggled, this, [this, curSpec](int z, bool on) {
        if (auto* si = currentSi()) si->setElement(z, on);
        else if (auto* sv = curSpec()) sv->setElement(z, on);
    });
    connect(m_ptable, &PeriodicTable::lineChosen, this, [this, curSpec](int z, const QString& line) {
        if (auto* si = currentSi()) si->setElementLine(z, line);
        else if (auto* sv = curSpec()) sv->setElementLine(z, line);
    });
    connect(m_ptable, &PeriodicTable::autoIdRequested, this, [this, curSpec] {
        if (auto* si = currentSi()) si->autoIdentify();
        else if (auto* sv = curSpec()) {
            QStringList found = sv->autoIdentify();
            statusBar()->showMessage("Auto ID: " + (found.isEmpty() ? QString("no clear peaks found") : found.join(", ")) + "  — check the markers against the spectrum.", 6000);
        }
    });
    connect(m_ptable, &PeriodicTable::clearRequested, this, [this, curSpec] {
        if (auto* si = currentSi()) si->clearElements();
        else if (auto* sv = curSpec()) sv->clearElements();
    });
    rl->addStretch();
    auto* scroll = new QScrollArea;
    scroll->setWidget(right);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* dr = m_settingsDock = new QDockWidget("Settings", this);
    dr->setObjectName("settings");
    dr->setWidget(scroll);
    dr->setMinimumWidth(320);
    addDockWidget(Qt::LeftDockWidgetArea, dr);

    connect(m_display, &DisplayPanel::displayChanged, this, [this](const DisplayParams& d) {
        if (auto* t = currentTab(); t && t->isImage()) t->setDisplay(d);
        else if (auto* si = currentSi()) si->setSelectedDisplay(d);
        else if (auto* dt = currentDpc()) dt->setSelectedDisplay(d);
        else if (auto* sd = currentSaed()) sd->setSelectedDisplay(d);
        else if (auto* fd = currentFourD()) fd->setSelectedDisplay(d);
        else if (auto* pt = currentParticles()) pt->setSelectedDisplay(d);
        else if (auto* et = currentEels()) et->setSelectedDisplay(d);
    });
    connect(m_procPanel, &ProcessingPanel::paramsChanged, this, [this](const QVariantMap& p) {
        if (auto* t = currentTab(); t && t->isDerived()) t->setParams(p);
    });

    // line profile (bottom)
    m_profile = new ProfileView;
    m_profileDock = new QDockWidget("Line Profile", this);
    m_profileDock->setObjectName("profile");
    m_profileDock->setWidget(m_profile);
    addDockWidget(Qt::BottomDockWidgetArea, m_profileDock);
}

// ---------------------------------------------------------------- actions
void MainWindow::buildActions() {
    ImageView::loadScaleBarSettings();
    auto* file = menuBar()->addMenu("&File");
    auto* view = menuBar()->addMenu("&View");
    auto* proc = menuBar()->addMenu("&Processing");
    auto* analysis = menuBar()->addMenu("&Analysis");
    auto* modules = menuBar()->addMenu("&Modules");
    auto* eds = menuBar()->addMenu("&EDX");
    auto* help = menuBar()->addMenu("&Help");
    buildEdsMenu(eds);

    auto* aOpen = file->addAction(fileIcon(false), "Open file…", QKeySequence::Open, this, &MainWindow::openFileDialog);
    auto* aFolder = file->addAction("Open folder…", QKeySequence("Ctrl+Shift+O"), this, &MainWindow::chooseFolder);
    file->addSeparator();
    auto* aExport = file->addAction(toolIcon(5), "Export…  (PNG, TIFF, SVG, PDF, raw data)", QKeySequence("Ctrl+E"), this, &MainWindow::openExportDialog);
    file->addAction("Batch export…  (many files at once)", QKeySequence("Ctrl+Shift+B"), this, &MainWindow::openBatchExport);
    file->addSeparator();
    auto* aPng = file->addAction("Quick export: PNG with scale bar…", this, [this] { exportPng(true); });
    auto* aPng2 = file->addAction("Export image (PNG, no scale bar)…", this, [this] { exportPng(false); });
    auto* aTif = file->addAction("Export raw data (32-bit TIFF)…", QKeySequence("Ctrl+Shift+E"), this, &MainWindow::exportTiff);
    file->addAction("Export spectrum (CSV)…", this, &MainWindow::exportSpectrum);
    auto* aCopy = file->addAction("Copy view to clipboard", QKeySequence::Copy, this, &MainWindow::copyView);
    file->addSeparator();
    file->addAction("Close tab", QKeySequence("Ctrl+W"), this, [this] {
        if (auto* ex = currentExperiment(); ex && ex->tabs->currentIndex() >= 0) closeTab(ex->tabs, ex->tabs->currentIndex());
    });
    file->addAction("Close experiment", QKeySequence("Ctrl+Shift+W"), this, [this] { if (!m_currentPath.isEmpty()) closeExperiment(m_currentPath); });
    file->addAction("Quit", QKeySequence::Quit, this, &QWidget::close);
    m_imageOnly << aPng << aPng2 << aTif << aCopy;

    // window layouts (View menu): tile the experiment's tabs
    {
        QSettings st;
        m_layout = std::clamp(st.value("windowLayout", 0).toInt(), 0, int(windowLayouts().size()) - 1);
        auto* grp = new QActionGroup(this);
        const auto& L = windowLayouts();
        for (int i = 0; i < int(L.size()); ++i) {
            auto* a = view->addAction(layoutIcon(L[i].cells), L[i].name);
            a->setShortcut(QKeySequence(QString("Ctrl+Alt+%1").arg((i + 1) % 10)));
            a->setCheckable(true);
            a->setChecked(i == m_layout);
            a->setToolTip(QString("%1 tab(s) side by side").arg(L[i].cells.size()));
            grp->addAction(a);
            // queued: re-tile after the menu has closed and released the pointer
            connect(a, &QAction::triggered, this, [this, i] {
                QMetaObject::invokeMethod(this, [this, i] { setWindowLayout(i); }, Qt::QueuedConnection);
            });
        }
        // panels (docks): every one can be shown again after closing it
        view->addSection("Panels");
        auto* aExp = m_expDock->toggleViewAction();
        aExp->setText("Experiments");
        aExp->setShortcut(QKeySequence("Ctrl+1"));
        view->addAction(aExp);
        auto* aSet = m_settingsDock->toggleViewAction();
        aSet->setText("Settings (histogram, display, properties, periodic table, quantification)");
        aSet->setShortcut(QKeySequence("Ctrl+2"));
        view->addAction(aSet);
        auto* aProf = m_profileDock->toggleViewAction();
        aProf->setText("Line Profile");
        aProf->setShortcut(QKeySequence("Ctrl+3"));
        view->addAction(aProf);
        view->addAction("Reset panel layout", this, &MainWindow::resetPanels);
        view->addSeparator();
    }

    // tools
    m_toolGroup = new QActionGroup(this);
    auto* aPan = new QAction(toolIcon(0), "Pan / zoom (H)", m_toolGroup);
    auto* aRect = new QAction(toolIcon(1), "Rectangle selection (R) — for crop, FFT region, statistics", m_toolGroup);
    auto* aLine = new QAction(toolIcon(2), "Line (L) — measure distance and line profile", m_toolGroup);
    aPan->setShortcut(QKeySequence("H"));
    aRect->setShortcut(QKeySequence("R"));
    aLine->setShortcut(QKeySequence("L"));
    for (auto* a : {aPan, aRect, aLine}) a->setCheckable(true);
    aPan->setChecked(true);
    connect(aPan, &QAction::triggered, this, [this] { setTool(0); });
    connect(aRect, &QAction::triggered, this, [this] { setTool(1); });
    connect(aLine, &QAction::triggered, this, [this] { setTool(2); });
    view->addActions({aPan, aRect, aLine});
    view->addSeparator();
    auto* aFit = view->addAction(toolIcon(3), "Fit to window (F)", QKeySequence("F"), this, [this] { if (auto* t = currentTab(); t && t->view()) t->view()->zoomFit(); });
    view->addAction("Actual pixels (1:1)", QKeySequence("1"), this, [this] { if (auto* t = currentTab(); t && t->view()) t->view()->zoomTo(1.0 / devicePixelRatioF()); });
    m_scaleBarAct = view->addAction(toolIcon(4), "Show scale bar (S)");
    m_scaleBarAct->setShortcut(QKeySequence("S"));
    m_scaleBarAct->setCheckable(true);
    m_scaleBarAct->setChecked(true);
    connect(m_scaleBarAct, &QAction::toggled, this, [this](bool on) {
        for (ImageView* v : allViews()) v->setScaleBarVisible(on);
    });
    {
        auto* sbPos = view->addMenu("Scale bar (position, size, text)");
        auto* grp = new QActionGroup(sbPos);
        const QStringList names = Render::scaleBarPositionNames();
        QList<QAction*> acts;
        for (int k = 0; k < names.size(); ++k) {
            auto* a = sbPos->addAction(names[k]);
            a->setCheckable(true);
            grp->addAction(a);
            acts << a;
            connect(a, &QAction::triggered, this, [k] { ImageView::s_scaleCorner = k; ImageView::saveScaleBarSettings(); ImageView::updateAll(); });
        }
        sbPos->addSeparator();
        auto* sizeGrp = new QActionGroup(sbPos);
        QList<QPair<QAction*, double>> sizeActs;
        for (auto [n, v] : {std::pair<const char*, double>{"Small", 0.75}, {"Medium", 1.0}, {"Large", 1.4}}) {
            auto* a = sbPos->addAction(n);
            a->setCheckable(true);
            sizeGrp->addAction(a);
            sizeActs << qMakePair(a, v);
            const double vv = v;
            connect(a, &QAction::triggered, this, [vv] { ImageView::s_scaleSize = vv; ImageView::saveScaleBarSettings(); ImageView::updateAll(); });
        }
        auto* textMenu = sbPos->addMenu("Text size");
        auto* textGrp = new QActionGroup(textMenu);
        QList<QPair<QAction*, double>> textActs;
        for (const auto& tv : Render::scaleBarTextSizes()) {
            auto* a = textMenu->addAction(tv.first);
            a->setCheckable(true);
            textGrp->addAction(a);
            textActs << qMakePair(a, tv.second);
            const double vv = tv.second;
            connect(a, &QAction::triggered, this, [vv] { ImageView::s_scaleText = vv; ImageView::saveScaleBarSettings(); ImageView::updateAll(); });
        }
        // reflect changes made elsewhere (right-click menu, dragging) when the menu opens
        connect(sbPos, &QMenu::aboutToShow, this, [acts, sizeActs, textActs] {
            for (int k = 0; k < acts.size(); ++k) acts[k]->setChecked(ImageView::s_scaleCorner == k);
            for (auto& [a, v] : sizeActs) a->setChecked(std::fabs(ImageView::s_scaleSize - v) < 1e-6);
            for (auto& [a, v] : textActs) a->setChecked(std::fabs(ImageView::s_scaleText - v) < 1e-6);
        });
    }
    view->addAction("Home zoom — fit every view (Home)", QKeySequence(Qt::Key_Home), this, &MainWindow::homeZoom);
    view->addAction("Side view: FFT / filter next to the image", QKeySequence("Ctrl+Shift+V"), this, [this] {
        auto* t = currentTab();
        if (!t || !t->isImage()) { statusBar()->showMessage("Side view works on image tabs. Workspaces (EELS, EDX, in situ) have a 'Two maps' / 'Two views' button.", 6000); return; }
        QMetaObject::invokeMethod(t, [t] { if (t->hasSideView()) t->stopSideView(); else t->startSideView(); }, Qt::QueuedConnection);
    });
    auto* aAuto = view->addAction("Auto contrast (A)", QKeySequence("A"), this, [this] { m_display->autoLevels(); });
    view->addAction("Clear selections (Esc)", this, [this] { if (auto* t = currentTab(); t && t->view()) t->view()->clearSelections(); });
    view->addAction("Properties… (full metadata)", QKeySequence("Alt+Return"), this, &MainWindow::showProperties);
    view->addSeparator();
    {
        auto* themeMenu = view->addMenu("Theme");
        auto* grp = new QActionGroup(themeMenu);
        for (const auto& [key, label] : Theme::available()) {
            auto* a = themeMenu->addAction(label);
            a->setCheckable(true);
            a->setChecked(Theme::themeName() == key);
            grp->addAction(a);
            const QString k = key;
            connect(a, &QAction::triggered, this, [this, k, label] {
                if (Theme::themeName() == k) return;
                Theme::saveThemeName(k);
                // Restyling live re-polishes the OpenGL image views (crashed X on NVIDIA before) — restart instead.
                const auto r = QMessageBox::question(this, "Theme",
                    QString("Switch to the “%1” theme now? OpenTEM restarts and reopens the open files.\n"
                            "(Choose No to switch at the next start.)").arg(label), QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
                if (r != QMessageBox::Yes) return;
                QStringList files;
                for (auto it = m_experiments.cbegin(); it != m_experiments.cend(); ++it)
                    if (QFileInfo::exists(it.key())) files << it.key();
                if (m_experiments.contains(m_currentPath) && QFileInfo::exists(m_currentPath)) { files.removeAll(m_currentPath); files << m_currentPath; }
                if (QProcess::startDetached(QCoreApplication::applicationFilePath(), files)) QMetaObject::invokeMethod(this, &QWidget::close, Qt::QueuedConnection);
                else QMessageBox::warning(this, "Theme", "Could not restart — the theme changes at the next start.");
            });
        }
    }
    m_imageOnly << aFit << aAuto;

    // processing menu from the registry
    QMap<QString, QMenu*> sub;
    for (const QString& name : {"FFT", "Filters", "Denoise", "Contrast", "Edges && Features", "Morphology", "Threshold", "Geometry", "Math"}) sub[name] = proc->addMenu(name);
    for (const Ops::Def& d : Ops::all()) {
        auto* a = sub[d.menu]->addAction(d.name + (d.params.isEmpty() ? "" : "…"), this, [this, id = d.id] { applyOp(id); });
        if (!d.shortcut.isEmpty()) a->setShortcut(QKeySequence(d.shortcut));
        if (d.needsRoi) a->setToolTip("Draw a rectangle first (R)");
        m_imageOnly << a;
    }
    sub["Math"]->addSeparator();
    m_imageOnly << sub["Math"]->addAction("Image arithmetic (A ± B, A × B, A ÷ B)…", this, &MainWindow::imageArithmetic);
    proc->addSeparator();
    proc->addAction(new QAction("Tip: processed images keep their settings — edit them live in Processing Settings", proc));
    proc->actions().last()->setEnabled(false);

    analysis->addAction(aLine);
    analysis->addAction("Line profile panel", this, [this] { m_profileDock->show(); m_profileDock->raise(); });
    analysis->addAction(aRect);
    analysis->addAction("Index diffraction pattern (SAED)…", QKeySequence("Ctrl+Shift+I"), this, [this] {
        auto* ex = currentExperiment();
        SignalTab* t = currentTab();
        if (!ex || !t || !t->isImage() || !t->image()) {
            statusBar()->showMessage("Select a diffraction pattern (or an FFT) tab first.", 4000);
            return;
        }
        // a live crop beside the image wins: index the cropped region
        addSaedTab(*ex, t->cropImage() ? std::make_shared<ImageData>(*t->cropImage()) : t->image(), true);
    });
    analysis->addAction("Radial profile (rotational average)", QKeySequence("Ctrl+Shift+R"), this, [this] {
        SignalTab* t = currentTab();
        if (!t || !t->isImage()) return;
        const ImageData& im = *t->image();
        QRect roi = t->view()->roi();
        double cx = roi.isNull() ? im.width / 2.0 : roi.center().x() + 0.5, cy = roi.isNull() ? im.height / 2.0 : roi.center().y() + 0.5;
        if (im.reciprocal && roi.isNull()) { cx = im.width / 2; cy = im.height / 2; }
        auto y = Proc::radialProfile(im, cx, cy);
        std::vector<double> x(y.size());
        QString unit = "px";
        double f = 1;
        if (im.calibrated()) {
            auto sc = im.reciprocal ? Units::reciprocal(im.scaleX * y.size()) : Units::length(im.scaleX * y.size());
            unit = sc.unit;
            f = sc.value / y.size();
        }
        for (size_t i = 0; i < x.size(); ++i) x[i] = i * f;
        m_profile->setCurve(std::move(x), std::move(y), unit,
                            QString("Radial profile of %1 around (%2, %3) px — draw a rectangle to choose the centre").arg(t->title()).arg(cx, 0, 'f', 1).arg(cy, 0, 'f', 1));
        m_profileDock->show();
        m_profileDock->raise();
    });
    analysis->addAction("Statistics of selection → Object Properties", this, [this] { refreshProperties(); });

    buildModulesMenu(modules);
    help->addAction("User manual (PDF)", this, [this] {
        // installed next to the binary (Linux), in the bundle's Resources (macOS), or in the source tree
        const QString dir = QCoreApplication::applicationDirPath();
        for (const QString& f : {dir + "/OpenTEM-Manual.pdf", dir + "/../Resources/OpenTEM-Manual.pdf",
                                 dir + "/../docs/manual/OpenTEM-Manual.pdf"})
            if (QFileInfo::exists(f)) { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(f).absoluteFilePath())); return; }
        QMessageBox::information(this, "User manual", "The manual (OpenTEM-Manual.pdf) is not installed next to the program.\n"
                                                      "Re-run packaging/install.sh, or open docs/manual/OpenTEM-Manual.pdf in the source folder.");
    });
    help->addAction("Keyboard shortcuts", QKeySequence::HelpContents, this, &MainWindow::showShortcuts);
    help->addAction("About OpenTEM", this, &MainWindow::about);

    // toolbar
    auto* tb = addToolBar("Main");
    tb->setObjectName("maintoolbar");
    tb->setIconSize(QSize(22, 22));
    tb->setMovable(false);
    tb->addAction(aOpen);
    aOpen->setIcon(fileIcon(false));
    aFolder->setIcon(fileIcon(true));
    tb->addAction(aFolder);
    tb->addSeparator();
    tb->addActions({aPan, aRect, aLine});
    tb->addSeparator();
    tb->addAction(aFit);
    tb->addAction(m_scaleBarAct);
    tb->addSeparator();
    auto* aFft = new QAction(glyph("FFT", Theme::accent()), "FFT of image or selection (Ctrl+F)", this);
    connect(aFft, &QAction::triggered, this, [this] { applyOp("fft"); });
    auto* aCrop = new QAction(glyph("✂", Theme::roi()), "Crop to selection (Ctrl+K)", this);
    connect(aCrop, &QAction::triggered, this, [this] { applyOp("crop"); });
    auto* aGauss = new QAction(glyph("σ", Theme::accent2()), "Gaussian blur (Ctrl+G)", this);
    connect(aGauss, &QAction::triggered, this, [this] { applyOp("gaussian"); });
    tb->addActions({aFft, aCrop, aGauss});
    tb->addSeparator();
    tb->addAction(aExport);
    m_imageOnly << aFft << aCrop << aGauss;
    // analysis modules (same actions as the Modules menu)
    tb->addSeparator();
    const QStringList modTips = {"SAED indexing of the current diffraction pattern (Ctrl+Shift+I)", "DPC analysis of the current DPC dataset",
                                 "Bubbles, voids, precipitates & grains on the current image (Ctrl+Alt+B)",
                                 "EDX spectrum-image analysis of the current dataset", "4D-STEM / SPED — open a dataset…",
                                 "In situ TEM heating — current movie (Ctrl+Shift+H)",
                                 "EELS analysis of the current spectrum image or spectra (EFTEM maps: Modules menu)"};
    for (int k = 0; k < m_moduleActs.size(); ++k) {
        tb->addAction(m_moduleActs[k]);
        if (auto* w = tb->widgetForAction(m_moduleActs[k])) w->setToolTip(modTips[k]);
    }
    // X-MAT logo at the far right: opens the group's website
    auto* spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(spacer);
    auto* aXmat = new QAction(QIcon(":/xmat.png"), "[X-MAT] website — x-mat.unileoben.ac.at", this);
    connect(aXmat, &QAction::triggered, this, [] { QDesktopServices::openUrl(QUrl("https://x-mat.unileoben.ac.at")); });
    tb->addAction(aXmat);
}

QList<ImageView*> MainWindow::allViews() const {
    QList<ImageView*> out;
    for (auto& ex : m_experiments)
        for (int i = 0; i < ex.tabs->count(); ++i) {
            if (auto* st = qobject_cast<SignalTab*>(ex.tabs->widget(i)); st && st->view()) out << st->view();
            if (auto* si = qobject_cast<SpectrumImageTab*>(ex.tabs->widget(i))) out << si->view() << si->view2();
            if (auto* dt = qobject_cast<DpcTab*>(ex.tabs->widget(i))) out += dt->views();
            if (auto* sd = qobject_cast<SaedTab*>(ex.tabs->widget(i))) out += sd->views();
            if (auto* is = qobject_cast<InSituTab*>(ex.tabs->widget(i))) out += is->views();
            if (auto* pt = qobject_cast<ParticleTab*>(ex.tabs->widget(i))) out += pt->views();
            if (auto* et = qobject_cast<EelsTab*>(ex.tabs->widget(i))) out += et->views();
        }
    return out;
}

DpcTab* MainWindow::currentDpc() const {
    auto it = m_experiments.find(m_currentPath);
    if (it == m_experiments.end()) return nullptr;
    return qobject_cast<DpcTab*>(it->tabs->currentWidget());
}

SaedTab* MainWindow::currentSaed() const {
    auto it = m_experiments.find(m_currentPath);
    if (it == m_experiments.end()) return nullptr;
    return qobject_cast<SaedTab*>(it->tabs->currentWidget());
}

FourDTab* MainWindow::currentFourD() const {
    auto it = m_experiments.find(m_currentPath);
    if (it == m_experiments.end()) return nullptr;
    return qobject_cast<FourDTab*>(it->tabs->currentWidget());
}

void MainWindow::openFourD(const QString& path) {
    if (m_experiments.contains(path)) {
        showExperiment(path);
        return;
    }
    QString err;
    auto ds = FourD::Dataset::open(path, &err);
    if (!ds) {
        QMessageBox::warning(this, "4D-STEM", QFileInfo(path).fileName() + ":\n" + err);
        return;
    }
    Experiment ex;
    ex.tabs = new TileTabs;
    ex.tabs->setDocumentMode(true);
    ex.tabs->setMovable(true);
    ex.tabs->setTabsClosable(true);
    TileTabs* tw = ex.tabs;
    connect(tw, &TileTabs::tabCloseRequested, this, [this, tw](int i) { closeTab(tw, i); });
    m_experiments.insert(path, std::move(ex));
    Experiment& e = m_experiments[path];
    auto* t = new FourDTab(std::shared_ptr<FourD::Dataset>(ds.release()));
    const int i = e.tabs->addTab(t, t->title());
    e.tabs->setTabToolTip(i, "4D-STEM / SPED: virtual bright / dark field, Bragg peaks, strain maps, phase and orientation maps");
    for (ImageView* v : t->views()) {
        wireView(v, e.tabs);
        v->setScaleBarVisible(m_scaleBarAct->isChecked());
    }
    t->fixSyncGroups();  // map panels zoom together; the pattern view keeps its own zoom
    e.tabs->setCells(windowLayouts()[size_t(m_layout)].cells);
    connect(e.tabs, &TileTabs::currentChanged, this, &MainWindow::onCurrentTabChanged);
    m_stack->addWidget(e.tabs);
    showExperiment(path);
}

void MainWindow::addParticleTab(Experiment& ex, ImagePtr img) {
    auto* pt = new ParticleTab(img);
    const int i = ex.tabs->addTab(pt, pt->title());
    ex.tabs->setTabToolTip(i, "Bubble / void, precipitate and grain-size analysis of " + img->title);
    for (ImageView* v : pt->views()) {
        wireView(v, ex.tabs);
        v->setScaleBarVisible(m_scaleBarAct->isChecked());
    }
    ex.tabs->setCurrentIndex(i);
}

void MainWindow::openParticleImage(const QString& path) {
    if (auto it = m_experiments.find(path); it != m_experiments.end()) {
        showExperiment(path);
        return;
    }
    QString err;
    ImagePtr img = ParticleTab::loadImageFile(path, &err);
    if (!img) { QMessageBox::warning(this, "Particle analysis", QFileInfo(path).fileName() + ":\n" + err); return; }
    Experiment ex;
    ex.tabs = new TileTabs;
    ex.tabs->setDocumentMode(true);
    ex.tabs->setMovable(true);
    ex.tabs->setTabsClosable(true);
    TileTabs* tw = ex.tabs;
    connect(tw, &TileTabs::tabCloseRequested, this, [this, tw](int i) { closeTab(tw, i); });
    m_experiments.insert(path, std::move(ex));
    Experiment& e = m_experiments[path];
    addParticleTab(e, img);
    e.tabs->setCells(windowLayouts()[size_t(m_layout)].cells);
    connect(e.tabs, &TileTabs::currentChanged, this, &MainWindow::onCurrentTabChanged);
    m_stack->addWidget(e.tabs);
    m_expPanel->addFile(path);
    showExperiment(path);
}

ParticleTab* MainWindow::currentParticles() const {
    auto it = m_experiments.find(m_currentPath);
    if (it == m_experiments.end()) return nullptr;
    return qobject_cast<ParticleTab*>(it->tabs->currentWidget());
}

EelsTab* MainWindow::currentEels() const {
    auto it = m_experiments.find(m_currentPath);
    if (it == m_experiments.end()) return nullptr;
    return qobject_cast<EelsTab*>(it->tabs->currentWidget());
}

void MainWindow::addEelsTab(Experiment& ex, QList<Eels::DataPtr> data, const QString& source, bool activate) {
    auto* t = new EelsTab(std::move(data), source);
    const int i = ex.tabs->insertTab(0, t, t->title());
    ex.tabs->setTabToolTip(i, "EELS: zero-loss alignment, thickness (log-ratio), Fourier-log / Fourier-ratio deconvolution, edge maps");
    for (ImageView* v : t->views()) {
        wireView(v, ex.tabs);
        v->setScaleBarVisible(m_scaleBarAct ? m_scaleBarAct->isChecked() : true);
        v->setPickMode(true);
    }
    TileTabs* tw = ex.tabs;
    connect(t, &EelsTab::openImageRequested, this, [this, tw](ImagePtr img) {
        for (auto it = m_experiments.begin(); it != m_experiments.end(); ++it)
            if (it->tabs == tw) {
                auto copy = std::make_shared<ImageData>(*img);
                addTab(*it, new SignalTab(copy, 4), true);
                break;
            }
    });
    if (activate) ex.tabs->setCurrentIndex(i);
}

void MainWindow::openEftemDialog() {
    // every open image of every file, the current file first
    QList<QPair<QString, ImagePtr>> imgs;
    auto collect = [&](const QString& path, const Experiment& ex) {
        for (int i = 0; i < ex.tabs->count(); ++i)
            if (auto* st = qobject_cast<SignalTab*>(ex.tabs->widget(i)); st && st->isImage() && st->rawImage() && !st->rawImage()->isComplex()) {
                bool found = false;
                const double e = Eels::imageEnergyLoss(*st->rawImage(), &found);
                imgs << QPair<QString, ImagePtr>{QString("%1 — %2%3").arg(QFileInfo(path).fileName(), st->rawImage()->title,
                                                                         found ? QString("  [%1 eV]").arg(e, 0, 'f', 1) : QString()), st->rawImage()};
            }
    };
    if (auto it = m_experiments.find(m_currentPath); it != m_experiments.end()) collect(it.key(), *it);
    for (auto it = m_experiments.begin(); it != m_experiments.end(); ++it)
        if (it.key() != m_currentPath) collect(it.key(), *it);
    if (imgs.size() < 2) {
        QMessageBox::information(this, "EFTEM maps", "Open the energy-filtered images first (at least two: e.g. pre-edge and post-edge, "
                                                     "or unfiltered and zero-loss). They can come from different files.");
        return;
    }
    EftemDialog dlg(imgs, this);
    if (dlg.exec() != QDialog::Accepted) return;
    Experiment* ex = currentExperiment();
    if (!ex) return;
    for (auto& r : dlg.results()) addTab(*ex, new SignalTab(r, 4), true);
}

InSituTab* MainWindow::currentInSitu() const {
    auto it = m_experiments.find(m_currentPath);
    if (it == m_experiments.end()) return nullptr;
    return qobject_cast<InSituTab*>(it->tabs->currentWidget());
}

void MainWindow::addInSituTab(Experiment& ex, std::shared_ptr<InSitu::Movie> movie, bool activate) {
    auto* t = new InSituTab(std::move(movie));
    int i = ex.tabs->insertTab(0, t, t->title());
    ex.tabs->setTabToolTip(i, "In situ TEM: movie playback, heating log (AXON) sync, T/R/I/V/P plots, drift correction, labelled video export");
    for (ImageView* v : t->views()) {
        wireView(v, ex.tabs);
        v->setScaleBarVisible(m_scaleBarAct->isChecked());
    }
    if (activate) ex.tabs->setCurrentIndex(i);
}

void MainWindow::openInSitu(const QString& path) {
    QFileInfo fi(path);
    if (!fi.isDir()) {
        // a file: open it normally (movies get the in situ tab automatically), or add the tab to it
        auto it = m_experiments.find(path);
        if (it == m_experiments.end()) {
            openPath(path);
            return;
        }
        for (int i = 0; i < it->tabs->count(); ++i)
            if (qobject_cast<InSituTab*>(it->tabs->widget(i))) {
                showExperiment(path);
                it->tabs->setCurrentIndex(i);
                return;
            }
        QString err;
        auto mv = InSitu::Movie::open(path, &err);
        if (!mv || mv->frames < 2) {
            QMessageBox::information(this, "In situ TEM", fi.fileName() + " is not an image series (movie)." + (err.isEmpty() ? "" : "\n" + err));
            return;
        }
        addInSituTab(*it, std::shared_ptr<InSitu::Movie>(mv.release()), true);
        showExperiment(path);
        return;
    }
    // folder of single-frame DM files (e.g. GMS In-Situ capture)
    if (m_experiments.contains(path)) {
        showExperiment(path);
        return;
    }
    QString err;
    auto mv = InSitu::Movie::open(path, &err);
    if (!mv) {
        QMessageBox::warning(this, "In situ TEM", err);
        return;
    }
    Experiment ex;
    ex.tabs = new TileTabs;
    ex.tabs->setDocumentMode(true);
    ex.tabs->setMovable(true);
    ex.tabs->setTabsClosable(true);
    TileTabs* tw = ex.tabs;
    connect(tw, &TileTabs::tabCloseRequested, this, [this, tw](int i) { closeTab(tw, i); });
    m_experiments.insert(path, std::move(ex));
    Experiment& e = m_experiments[path];
    addInSituTab(e, std::shared_ptr<InSitu::Movie>(mv.release()), true);
    e.tabs->setCells(windowLayouts()[size_t(m_layout)].cells);
    connect(e.tabs, &TileTabs::currentChanged, this, &MainWindow::onCurrentTabChanged);
    m_stack->addWidget(e.tabs);
    showExperiment(path);
}

void MainWindow::buildModulesMenu(QMenu* mod) {
    mod->setToolTipsVisible(true);
    auto* aSaed = mod->addAction("SAED indexing — current diffraction pattern", this, [this] {
        for (QAction* a : findChildren<QAction*>()) if (a->text().startsWith("Index diffraction pattern")) { a->trigger(); return; }
    });
    aSaed->setIcon(moduleIcon(0));
    aSaed->setToolTip("Crystallographic indexing of spot and ring patterns (also Analysis › Index diffraction pattern, Ctrl+Shift+I)");
    auto* aDpc = mod->addAction(moduleIcon(1), "DPC analysis — current DPC image", this, [this] {
        auto* ex = currentExperiment();
        if (!ex) { statusBar()->showMessage("Open a DPC dataset first.", 4000); return; }
        for (int i = 0; i < ex->tabs->count(); ++i)
            if (qobject_cast<DpcTab*>(ex->tabs->widget(i))) { ex->tabs->setCurrentIndex(i); return; }
        SignalTab* t = currentTab();
        ImagePtr img = t && t->isImage() ? t->rawImage() : nullptr;
        if (!img || !img->isComplex()) {
            for (int i = 0; i < ex->tabs->count() && !(img && img->isComplex()); ++i)
                if (auto* st = qobject_cast<SignalTab*>(ex->tabs->widget(i)); st && st->rawImage() && st->rawImage()->isComplex()) img = st->rawImage();
        }
        if (!img || !img->isComplex()) { statusBar()->showMessage("This dataset has no DPC (vector) image.", 5000); return; }
        auto* dt = new DpcTab(img, QFileInfo(m_currentPath).fileName());
        int di = ex->tabs->insertTab(0, dt, "DPC analysis");
        for (ImageView* v : dt->views()) { wireView(v, ex->tabs); v->setScaleBarVisible(m_scaleBarAct->isChecked()); }
        ex->tabs->setCurrentIndex(di);
    });
    mod->addSeparator();
    auto* aEels = mod->addAction(moduleIcon(6), "EELS analysis — current spectrum image or spectra", this, [this] {
        auto* ex = currentExperiment();
        if (!ex) { statusBar()->showMessage("Open a Gatan .dm3 / .dm4 file with EELS data first.", 5000); return; }
        for (int i = 0; i < ex->tabs->count(); ++i)
            if (qobject_cast<EelsTab*>(ex->tabs->widget(i))) { ex->tabs->setCurrentIndex(i); return; }
        statusBar()->showMessage("This file has no EELS data (energy-loss spectrum image or spectrum in eV).", 6000);
    });
    aEels->setToolTip("Zero-loss alignment, thickness from the log-ratio (element, alloy or compound), Fourier-log / Fourier-ratio, edge maps");
    auto* aEftem = mod->addAction(moduleIcon(6), "EFTEM maps from filtered images…", this, [this] {
        QMetaObject::invokeMethod(this, [this] { openEftemDialog(); }, Qt::QueuedConnection);
    });
    aEftem->setToolTip("Jump ratio, three-window elemental map and log-ratio thickness from open energy-filtered images");
    mod->addSeparator();
    auto* aPart = mod->addAction("Bubbles, voids, precipitates && grains — current image", QKeySequence("Ctrl+Alt+B"), this, [this] {
        SignalTab* t = currentTab();
        if (!currentExperiment() || !t || !t->isImage() || !t->image()) {
            statusBar()->showMessage("Select an image tab first — or use “Bubbles, voids… — open PNG / JPG / TIF image…”.", 6000);
            return;
        }
        ImagePtr img = t->cropImage() ? std::make_shared<ImageData>(*t->cropImage()) : t->image();  // freeze a live crop
        if (img->isComplex() || img->reciprocal) { statusBar()->showMessage("Particle analysis needs a real-space image (not an FFT, diffraction pattern or DPC vector image).", 6000); return; }
        // queued: never create GL views inside a menu handler (NVIDIA crash)
        QMetaObject::invokeMethod(this, [this, img] { if (auto* e = currentExperiment()) addParticleTab(*e, img); }, Qt::QueuedConnection);
    });
    aPart->setIcon(moduleIcon(2));
    aPart->setToolTip("Bubble / void size distributions, precipitate size–shape–alignment and ASTM E112 grain size on the selected image (or its crop)");
    auto* aPartF = mod->addAction("Bubbles, voids, precipitates && grains — open PNG / JPG / TIF image…", this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, "Image for particle / grain analysis",
                                                       QSettings().value("particles/openDir", QDir::homePath()).toString(),
                                                       "Images (*.png *.PNG *.jpg *.JPG *.jpeg *.JPEG *.tif *.TIF *.tiff *.TIFF *.bmp *.BMP)");
        if (f.isEmpty()) return;
        QSettings().setValue("particles/openDir", QFileInfo(f).absolutePath());
        QMetaObject::invokeMethod(this, [this, f] { openParticleImage(f); }, Qt::QueuedConnection);
    });
    aPartF->setToolTip("Exported micrographs with a burnt-in scale bar (calibrate by clicking both ends of the bar)");
    {   // controls of the open particle tab, also reachable from the menu bar
        auto* pm = mod->addMenu("Particle analysis — current tab");
        auto withTab = [this](auto f) {
            return [this, f] {
                if (ParticleTab* pt = currentParticles()) f(pt);
                else statusBar()->showMessage("Open a particle analysis tab first (Modules › Bubbles, voids…).", 5000);
            };
        };
        pm->addAction("Run detection   (Ctrl+R in the tab)", this, withTab([](ParticleTab* t) { t->runDetection(); }));
        pm->addSeparator();
        auto* grp = new QActionGroup(pm);
        const QStringList shows = {"Show: original image", "Show: processed signal", "Show: binary mask / boundaries"};
        QList<QAction*> showActs;
        for (int i = 0; i < 3; ++i) {
            auto* a2 = pm->addAction(shows[i], QKeySequence(QString("Alt+%1").arg(i + 1)), this, withTab([i](ParticleTab* t) { t->setShow(i); }));
            a2->setCheckable(true);
            grp->addAction(a2);
            showActs << a2;
        }
        connect(pm, &QMenu::aboutToShow, this, [this, showActs] {
            if (ParticleTab* pt = currentParticles()) showActs[pt->showIndex()]->setChecked(true);
        });
        pm->addSeparator();
        pm->addAction("Threshold offset + one step (stricter)", QKeySequence("Alt+Up"), this, withTab([](ParticleTab* t) { t->nudgeOffset(+1); }));
        pm->addAction("Threshold offset − one step (more objects)", QKeySequence("Alt+Down"), this, withTab([](ParticleTab* t) { t->nudgeOffset(-1); }));
        pm->addAction("Threshold offset reset to 0", QKeySequence("Alt+0"), this, withTab([](ParticleTab* t) { t->resetOffset(); }));
    }
    auto* aEdx = mod->addAction(moduleIcon(3), "EDX spectrum-image analysis — current dataset", this, [this] {
        auto* ex = currentExperiment();
        if (ex)
            for (int i = 0; i < ex->tabs->count(); ++i)
                if (qobject_cast<SpectrumImageTab*>(ex->tabs->widget(i))) { ex->tabs->setCurrentIndex(i); return; }
        statusBar()->showMessage("The current dataset has no EDX spectrum image.", 5000);
    });
    auto* a4d = mod->addAction("4D-STEM / SPED — open dataset…", this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, "4D-STEM dataset", m_currentPath.isEmpty() ? QDir::homePath() : QFileInfo(m_currentPath).absolutePath(),
                                                       "4D-STEM / SPED (*.blo *.BLO *.mib *.MIB *.h5 *.hdf5)");
        if (!f.isEmpty()) QMetaObject::invokeMethod(this, [this, f] { openPath(f); }, Qt::QueuedConnection);
    });
    a4d->setIcon(moduleIcon(4));
    a4d->setToolTip("Virtual bright / annular / dark field, Bragg peaks, strain maps, phase and orientation maps (NanoMegas .blo, Merlin .mib, Dectris ARINA .h5)");
    mod->addSeparator();
    auto* aIs = mod->addAction("In situ TEM — heating (current movie)", QKeySequence("Ctrl+Shift+H"), this, [this] {
        if (!m_currentPath.isEmpty()) {
            openInSitu(m_currentPath);
            return;
        }
        const QString f = QFileDialog::getOpenFileName(this, "In situ movie", QDir::homePath(), "Movies (*.emd *.EMD *.dm3 *.DM3 *.dm4 *.DM4)");
        if (!f.isEmpty()) openInSitu(f);
    });
    aIs->setIcon(moduleIcon(5));
    aIs->setToolTip("Movie playback with the heating log (AXON): sync offsets, T/R/I/V/P plots, drift correction, labelled video export");
    aDpc->setToolTip("Field direction / strength maps, colour wheel and direction segmentation of the current DPC dataset");
    aEdx->setToolTip("Element maps, area spectra and quantification of the current EDX spectrum image");
    m_moduleActs = {aSaed, aDpc, aPart, aEdx, a4d, aIs, aEels};
    mod->addAction("In situ TEM — open movie file…", this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, "In situ movie", m_currentPath.isEmpty() ? QDir::homePath() : QFileInfo(m_currentPath).absolutePath(),
                                                       "Movies (*.emd *.EMD *.dm3 *.DM3 *.dm4 *.DM4)");
        if (!f.isEmpty()) QMetaObject::invokeMethod(this, [this, f] { openInSitu(f); }, Qt::QueuedConnection);
    });
    mod->addAction("In situ TEM — open folder of DM frames…", this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, "Folder with .dm3 / .dm4 frames (e.g. GMS In-Situ capture)",
                                                            m_currentPath.isEmpty() ? QDir::homePath() : QFileInfo(m_currentPath).absolutePath());
        if (!d.isEmpty()) QMetaObject::invokeMethod(this, [this, d] { openInSitu(d); }, Qt::QueuedConnection);
    });
}

void MainWindow::addSaedTab(Experiment& ex, ImagePtr img, bool activate) {
    auto* st = new SaedTab(img);
    int i = ex.tabs->addTab(st, "SAED: " + img->title);
    ex.tabs->setTabToolTip(i, "Crystallographic indexing of " + img->title + " — spot (zone axis) and ring patterns, CIF / COD phases");
    for (ImageView* v : st->views()) {
        wireView(v, ex.tabs);
        v->setScaleBarVisible(m_scaleBarAct->isChecked());
    }
    // indexing status LED on the tab itself (visible in tiled layouts too)
    TileTabs* tw = ex.tabs;
    // "From EDX" in the phase finder: elements selected in this experiment's EDX analysis
    st->setElementSuggestion([tw] {
        std::set<int> zs;
        for (int i = 0; i < tw->count(); ++i) {
            if (auto* si = qobject_cast<SpectrumImageTab*>(tw->widget(i))) { auto e = si->elements(); zs.insert(e.begin(), e.end()); }
            if (auto* t = qobject_cast<SignalTab*>(tw->widget(i)); t && t->spectrumView()) { auto e = t->spectrumView()->elements(); zs.insert(e.begin(), e.end()); }
        }
        QStringList out;
        for (int z : zs) out << Xray::symbol(z);
        return out;
    });
    tw->setTabIcon(i, StatusLight::ledIcon(StatusLight::Idle));
    connect(st, &SaedTab::indexStatusChanged, tw, [tw, st](int state) {
        tw->setTabIcon(tw->indexOf(st), StatusLight::ledIcon(StatusLight::State(state)));
    });
    if (activate) ex.tabs->setCurrentIndex(i);
}

SpectrumImageTab* MainWindow::currentSi() const {
    auto it = m_experiments.find(m_currentPath);
    if (it == m_experiments.end()) return nullptr;
    return qobject_cast<SpectrumImageTab*>(it->tabs->currentWidget());
}

void MainWindow::addSiTab(Experiment& ex, SpectrumImageTab* tab) {
    tab->setLetter("SI");
    int i = ex.tabs->insertTab(0, tab, "EDX: " + tab->title());
    ex.tabs->setTabToolTip(i, "EDX spectrum image — element maps, spectra and quantification");
    int t = 0;
    auto acts = m_toolGroup->actions();
    for (int k = 0; k < acts.size(); ++k) if (acts[k]->isChecked()) t = k;
    for (ImageView* v : {tab->view(), tab->view2()}) {
        v->setTool(ImageView::Tool(t));
        v->setScaleBarVisible(m_scaleBarAct->isChecked());
        wireView(v, ex.tabs);
    }
    TileTabs* tw = ex.tabs;
    connect(tab, &SpectrumImageTab::status, this, [this](const QString& m) { statusBar()->showMessage(m, 6000); });
    connect(tab, &SpectrumImageTab::openAsImage, this, [this, tw](ImagePtr img, int cmap) {
        for (auto it = m_experiments.begin(); it != m_experiments.end(); ++it)
            if (it->tabs == tw) { addTab(*it, new SignalTab(img, cmap), true); break; }
    });
    ex.tabs->setCurrentIndex(i);
}

void MainWindow::setTool(int t) {
    for (ImageView* v : allViews()) v->setTool(ImageView::Tool(t));
    // The global Line Profile dock only serves plain image tabs; the EDX workspace has
    // its own intensity profile, so don't pop up an empty second one there.
    if (t == 2 && currentTab() && currentTab()->isImage()) m_profileDock->show();
}

// ---------------------------------------------------------------- opening
void MainWindow::chooseFolder() {
    QString start = m_expPanel->folder().isEmpty() ? QDir::homePath() : m_expPanel->folder();
    QString d = QFileDialog::getExistingDirectory(this, "Open folder with .emd / .dm3 / .dm4 files", start);
    if (!d.isEmpty()) openPath(d);
}

void MainWindow::openFileDialog() {
    QString start = m_expPanel->folder().isEmpty() ? QDir::homePath() : m_expPanel->folder();
    QString f = QFileDialog::getOpenFileName(this, "Open microscopy file", start,
                                             "All supported (*.emd *.EMD *.dm3 *.DM3 *.dm4 *.DM4 *.blo *.BLO *.mib *.MIB *.h5 *.hdf5);;Velox EMD (*.emd *.EMD);;"
                                             "Gatan DigitalMicrograph (*.dm3 *.DM3 *.dm4 *.DM4);;4D-STEM / SPED (*.blo *.BLO *.mib *.MIB *.h5 *.hdf5);;All files (*)");
    if (!f.isEmpty()) openPath(f);
}

void MainWindow::openPath(const QString& path) {
    QFileInfo fi(path);
    if (fi.isDir()) {
        m_expPanel->setFolder(fi.absoluteFilePath());
        QSettings().setValue("lastFolder", fi.absoluteFilePath());
        return;
    }
    m_expPanel->addFile(fi.absoluteFilePath());  // list only this file, not its whole folder
    openFile(fi.absoluteFilePath());
}

void MainWindow::openFile(const QString& path) {
    if (m_experiments.contains(path)) {
        showExperiment(path);
        return;
    }
    if (FourD::Dataset::isFourDFile(path)) {  // memory-mapped: opens instantly, the workspace reads it in the background
        // queued: never create GL views inside a menu / mouse handler (NVIDIA crash)
        QMetaObject::invokeMethod(this, [this, path] { openFourD(path); }, Qt::QueuedConnection);
        return;
    }
    if (m_loader.isRunning()) {  // open it right after the current one (e.g. several files on the command line)
        if (path != m_loadingPath && !m_openQueue.contains(path)) m_openQueue << path;
        statusBar()->showMessage("Still loading " + QFileInfo(m_loadingPath).fileName() + " — " + QFileInfo(path).fileName() + " is next", 3000);
        return;
    }
    m_loadingPath = path;
    statusBar()->showMessage("Loading " + QFileInfo(path).fileName() + " …");
    if (m_loadBar) m_loadBar->setVisible(true);
    QApplication::setOverrideCursor(Qt::BusyCursor);
    m_loader.setFuture(QtConcurrent::run([path]() {
        auto L = std::make_shared<Loaded>();
        QString err;
        if (GatanDM::isDmFile(path)) {  // Gatan DigitalMicrograph
            auto dm = GatanDM::open(path, &err);
            if (!dm) {
                L->error = err;
                return L;
            }
            L->dm = true;
            int i = 0;
            for (const auto& img : dm->images) L->images.push_back({i++, img});
            L->spectra = dm->spectra;
            L->notes = dm->notes;
            L->movieFrames = dm->movieFrames;
            L->eels = dm->eels;
            return L;
        }
        L->emd = VeloxEmd::open(path, &err);
        if (!L->emd) {
            L->error = err;
            return L;
        }
        const auto& sigs = L->emd->signalList();
        for (int i = 0; i < int(sigs.size()); ++i) {
            if (sigs[size_t(i)].kind != VeloxEmd::Signal::Image) continue;
            int frame = (sigs[size_t(i)].frames > 1 && sigs[size_t(i)].frames <= 100) ? -1 : 0;  // long movies: first frame, not a 34 GB average
            if (auto img = L->emd->loadImage(i, frame)) L->images.push_back({i, img});
        }
        for (const auto& sg : sigs)
            if (sg.kind == VeloxEmd::Signal::Image && sg.frames > 100) L->movieFrames = std::max(L->movieFrames, sg.frames);
        L->sum = L->emd->sumOfSpectra();
        if (L->emd->hasSpectrumImage()) {
            L->eds = L->emd->loadEdsStreams();
            L->mapElements = L->emd->savedMapElements();
        }
        return L;
    }));
}

void MainWindow::finishOpen() {
    QApplication::restoreOverrideCursor();
    if (m_loadBar) m_loadBar->setVisible(false);
    auto L = m_loader.result();
    QString path = m_loadingPath;
    if (!L || (!L->emd && !L->dm)) {
        statusBar()->clearMessage();
        QMessageBox::warning(this, "Open", QFileInfo(path).fileName() + ":\n" + (L ? L->error : QString("Unknown error")));
        return;
    }
    Experiment ex;
    ex.tabs = new TileTabs;
    ex.tabs->setDocumentMode(true);
    ex.tabs->setMovable(true);
    ex.tabs->setTabsClosable(true);
    {
        TileTabs* tw = ex.tabs;
        connect(tw, &TileTabs::tabCloseRequested, this, [this, tw](int i) { closeTab(tw, i); });
    }
    ex.emd = std::move(L->emd);
    VeloxEmd* emd = ex.emd.get();
    m_experiments.insert(path, std::move(ex));
    Experiment& e = m_experiments[path];
    QList<ImagePtr> refs;
    for (auto& [idx, img] : L->images) {
        bool elementMap = L->eds && img->title.size() <= 2 && L->mapElements.contains(img->title);
        if (elementMap) continue;  // recomputed live in the EDX workspace
        if (L->eds && img->width == L->eds->width && img->height == L->eds->height) refs << img;
        addTab(e, new SignalTab(emd, idx, img), false);
    }
    if (L->sum) {
        auto* st = new SignalTab(L->sum);
        for (const QString& el : L->mapElements) if (int z = Xray::zOf(el)) st->spectrumView()->setElement(z, true);
        addTab(e, st, false);
    }
    for (auto& [idx, img] : L->images)
        if (img->isComplex()) {
            auto* dt = new DpcTab(img, QFileInfo(path).fileName());
            int di = e.tabs->insertTab(0, dt, "DPC analysis");
            e.tabs->setTabToolTip(di, "Magnitude, angle, colour wheel, arrows and phase segmentation of " + img->title);
            for (ImageView* v : dt->views()) {
                wireView(v, e.tabs);
                v->setScaleBarVisible(m_scaleBarAct->isChecked());
            }
            e.tabs->setCurrentIndex(di);
            break;
        }
    // diffraction patterns (reciprocal-space calibration): crystallographic indexing workspace
    for (auto& [idx, img] : L->images)
        if (img->reciprocal && !img->isComplex() && img->width >= 64) addSaedTab(e, img, false);
    // long image series (movie): in situ workspace, shown first
    // one tab per group of simultaneous series: the STEM detectors of one scan share a tab (detector
    // selector); a TEM camera movie of another size / length gets its own. DM data: one movie.
    if (L->movieFrames > 0) {
        std::vector<int> groups = L->dm ? std::vector<int>{-1} : InSitu::Movie::seriesGroups(path, 101);
        if (groups.empty()) groups.push_back(-1);
        for (int gi = int(groups.size()) - 1; gi >= 0; --gi) {  // inserted at 0: longest ends up first
            QString err;
            if (auto mv = InSitu::Movie::open(path, &err, groups[size_t(gi)])) addInSituTab(e, std::shared_ptr<InSitu::Movie>(mv.release()), gi == 0);
            else statusBar()->showMessage("In situ workspace: " + err, 6000);
        }
    }
    if (L->eds) {
        auto* si = new SpectrumImageTab(L->eds, refs, L->mapElements, QFileInfo(path).fileName());
        addSiTab(e, si);
        const QString preset = QSettings().value("eds/autoPreset").toString();
        if (!preset.isEmpty() && SiPresets::exists(preset))
            QMetaObject::invokeMethod(this, [this, si, preset] { applySiPreset(si, preset); }, Qt::QueuedConnection);
    }
    int nSI = 0;
    if (emd)
        for (const auto& s : emd->signalList()) nSI += s.kind == VeloxEmd::Signal::SpectrumImage;
    for (const auto& sp : L->spectra) addTab(e, new SignalTab(sp), false);  // DM spectra
    if (!L->eels.isEmpty()) addEelsTab(e, L->eels, QFileInfo(path).fileName(), true);  // EELS workspace first
    if (!L->notes.isEmpty()) statusBar()->showMessage(L->notes.join("  "), 8000);
    e.tabs->setCells(windowLayouts()[size_t(m_layout)].cells);
    connect(e.tabs, &TileTabs::currentChanged, this, &MainWindow::onCurrentTabChanged);
    m_stack->addWidget(e.tabs);
    showExperiment(path);
    statusBar()->showMessage(QString("Opened %1 — %2 images%3%4").arg(QFileInfo(path).fileName()).arg(L->images.size())
                                 .arg(L->sum ? ", EDX sum spectrum" : "")
                                 .arg(L->eds ? QString(", EDX spectrum image %1×%2, %3 frames, %4 MB in memory").arg(L->eds->width).arg(L->eds->height).arg(L->eds->frames).arg(L->eds->bytes() / 1048576) : QString()), 8000);
    Q_UNUSED(nSI);
}

void MainWindow::showExperiment(const QString& path) {
    auto it = m_experiments.find(path);
    if (it == m_experiments.end()) return;
    m_currentPath = path;
    m_stack->setCurrentWidget(it->tabs);
    m_expPanel->selectFile(path);
    QFileInfo fi(path);
    setWindowTitle(fi.fileName() + " — OpenTEM");
    double mb = fi.size() / 1048576.0;
    m_fileLabel->setText(QString("%1   ·   %2").arg(fi.fileName(), mb > 1024 ? QString("%1 GB").arg(mb / 1024, 0, 'f', 2) : QString("%1 MB").arg(mb, 0, 'f', 1)));
    onCurrentTabChanged();
}

void MainWindow::addTab(Experiment& ex, SignalTab* tab, bool activate) {
    QString letter;
    int n = ex.nextLetter++;
    do { letter.prepend(QChar('A' + n % 26)); n = n / 26 - 1; } while (n >= 0);
    tab->setLetter(letter);
    int i = ex.tabs->addTab(tab, tab->title());
    ex.tabs->setTabToolTip(i, tab->title());
    if (tab->view()) {
        wireView(tab->view(), ex.tabs);
        tab->view()->setScaleBarVisible(m_scaleBarAct ? m_scaleBarAct->isChecked() : true);
        int t = 0;
        if (m_toolGroup) {
            auto acts = m_toolGroup->actions();
            for (int k = 0; k < acts.size(); ++k) if (acts[k]->isChecked()) t = k;
        }
        tab->view()->setTool(ImageView::Tool(t));
    }
    {
        TileTabs* tw = ex.tabs;
        connect(tab, &SignalTab::openImage, this, [this, tw](ImagePtr img, int cmap) {
            for (auto it = m_experiments.begin(); it != m_experiments.end(); ++it)
                if (it->tabs == tw) { addTab(*it, new SignalTab(img, cmap), true); break; }
        });
        if (tab->view()) {
            tab->view()->setOfferSideView(true);
            connect(tab->view(), &ImageView::sideViewRequested, this, [tab] {
                QMetaObject::invokeMethod(tab, [tab] { tab->startSideView(); }, Qt::QueuedConnection);  // GL widgets: not inside the menu
            });
        }
        connect(tab, &SignalTab::processRequested, this, [this](const QString& op) { applyOp(op); });
        if (qEnvironmentVariableIsSet("BV_SIDE") && tab->view())  // screenshot hook: side view with this operation on every image tab
            QTimer::singleShot(200, tab, [tab] { tab->startSideView(qEnvironmentVariable("BV_SIDE")); });
        connect(tab, &SignalTab::cropViewCreated, this, [this](ImageView* v) {
            v->setScaleBarVisible(m_scaleBarAct->isChecked());
            connect(v, &ImageView::copyRequested, this, &MainWindow::copyView);
            connect(v, &ImageView::exportRequested, this, &MainWindow::openExportDialog);
            connect(v, &ImageView::propertiesRequested, this, &MainWindow::showProperties);
            connect(v, &ImageView::saedRequested, this, [this, v] {
                auto* ex = currentExperiment();
                if (ex && v->image()) addSaedTab(*ex, std::make_shared<ImageData>(*v->image()), true);  // freeze the live crop
            });
        });
    }
    connect(tab, &SignalTab::titleChanged, this, [ex = ex.tabs, tab] {
        int k = ex->indexOf(tab);
        if (k >= 0) { ex->setTabText(k, tab->title()); ex->setTabToolTip(k, tab->title()); }
    });
    if (activate) ex.tabs->setCurrentIndex(i);
}

SignalTab* MainWindow::currentTab() const {
    auto it = m_experiments.find(m_currentPath);
    if (it == m_experiments.end()) return nullptr;
    return qobject_cast<SignalTab*>(it->tabs->currentWidget());
}

MainWindow::Experiment* MainWindow::currentExperiment() {
    auto it = m_experiments.find(m_currentPath);
    return it == m_experiments.end() ? nullptr : &*it;
}

void MainWindow::onCurrentTabChanged() {
    for (auto& c : m_tabConns) disconnect(c);
    SignalTab* t = currentTab();
    m_connectedTab = t;
    bool img = t && t->isImage();
    for (QAction* a : m_imageOnly) a->setEnabled(img);
    SpectrumImageTab* si = currentSi();
    // EDX tab: park the global Line Profile dock (it has its own), bring it back after.
    if (si && m_profileDock->isVisible()) {
        m_profileDock->hide();
        m_profileParked = true;
    } else if (!si && m_profileParked) {
        m_profileParked = false;
        if (img) m_profileDock->show();
    }
    m_ptableSection->setVisible(si != nullptr);
    m_quantSection->setVisible(si != nullptr);
    if (si) {
        m_quantPanel->setShowPostFilter(true);
        m_quantPanel->setSettings(si->quantSettings(), si->quantDefaults());
    }
    if (SaedTab* sd = currentSaed()) {
        m_display->setTarget(sd->selectedImage(), sd->selectedDisplay());
        m_procPanel->showOp(nullptr, {}, {});
        m_tabConns[1] = connect(sd->view(), &ImageView::cursorInfo, m_cursorLabel, &QLabel::setText);
        refreshProperties();
        return;
    }
    if (ParticleTab* pt = currentParticles()) {
        m_display->setTarget(pt->selectedImage(), pt->selectedDisplay());
        m_procPanel->showOp(nullptr, {}, {});
        m_tabConns[0] = connect(pt, &ParticleTab::selectionChanged, this, [this, pt] {
            m_display->setTarget(pt->selectedImage(), pt->selectedDisplay());
            refreshProperties();
        });
        m_tabConns[1] = connect(pt, &ParticleTab::cursorInfo, m_cursorLabel, &QLabel::setText);
        refreshProperties();
        return;
    }
    if (FourDTab* fd = currentFourD()) {
        m_display->setTarget(fd->selectedImage(), fd->selectedDisplay());
        m_procPanel->showOp(nullptr, {}, {});
        m_tabConns[0] = connect(fd, &FourDTab::selectionChanged, this, [this, fd] {
            m_display->setTarget(fd->selectedImage(), fd->selectedDisplay());
            refreshProperties();
        });
        m_tabConns[1] = connect(fd, &FourDTab::cursorInfo, m_cursorLabel, &QLabel::setText);
        refreshProperties();
        return;
    }
    if (EelsTab* et = currentEels()) {
        m_display->setTarget(et->selectedImage(), et->selectedDisplay());
        m_procPanel->showOp(nullptr, {}, {});
        m_tabConns[0] = connect(et, &EelsTab::selectionChanged, this, [this, et] {
            m_display->setTarget(et->selectedImage(), et->selectedDisplay());
            refreshProperties();
        });
        m_tabConns[1] = connect(et, &EelsTab::cursorInfo, m_cursorLabel, &QLabel::setText);
        refreshProperties();
        return;
    }
    if (DpcTab* dt = currentDpc()) {
        m_display->setTarget(dt->selectedImage(), dt->selectedDisplay());
        m_procPanel->showOp(nullptr, {}, {});
        m_tabConns[0] = connect(dt, &DpcTab::selectionChanged, this, [this, dt] {
            m_display->setTarget(dt->selectedImage(), dt->selectedDisplay());
            refreshProperties();
        });
        for (int k = 0; k < 4 && k < dt->views().size(); ++k)
            if (k + 1 < 6) m_tabConns[k + 1] = connect(dt->views()[k], &ImageView::cursorInfo, m_cursorLabel, &QLabel::setText);
        refreshProperties();
        return;
    }
    if (si) {
        m_ptable->setSelected(si->elements());
        m_ptable->setLines(si->elementLines());
        m_ptable->setLimits(si->quantSettings().e0, si->spectrumMaxKeV());
        m_display->setTarget(si->selectedImage(), si->selectedDisplay());
        m_procPanel->showOp(nullptr, {}, {});
        m_tabConns[0] = connect(si, &SpectrumImageTab::selectionChanged, this, [this, si] {
            m_display->setTarget(si->selectedImage(), si->selectedDisplay());
            refreshProperties();
        });
        m_tabConns[1] = connect(si->view(), &ImageView::cursorInfo, m_cursorLabel, &QLabel::setText);
        m_tabConns[2] = connect(si, &SpectrumImageTab::elementsChanged, this, [this, si] {
            m_ptable->setSelected(si->elements());
            m_ptable->setLines(si->elementLines());
        });
        refreshProperties();
        return;
    }
    if (!t) {
        m_display->setTarget(nullptr, {});
        m_procPanel->showOp(nullptr, {}, {});
        m_props->clear();
        return;
    }
    if (img) {
        m_display->setTarget(t->image(), t->display());
        m_display->setFftRegion(t->view()->roi());
        m_tabConns[0] = connect(t, &SignalTab::imageReplaced, this, [this, t] {
            m_display->setTarget(t->image(), t->display());
            refreshProperties();
            if (m_profileDock->isVisible()) m_profile->setSource(t->image(), t->view()->lineSel());
        });
        m_tabConns[1] = connect(t->view(), &ImageView::cursorInfo, m_cursorLabel, &QLabel::setText);
        m_tabConns[2] = connect(t->view(), &ImageView::roiChanged, this, [this](const QRect& r) {
            m_display->setFftRegion(r);
            refreshProperties();
        });
        m_tabConns[3] = connect(t->view(), &ImageView::lineChanged, this, [this, t](const QLineF& l) {
            if (!l.isNull()) m_profileDock->show();
            m_profile->setSource(t->image(), l);
        });
        m_profile->setSource(t->image(), t->view()->lineSel());
    } else {
        m_display->setTarget(nullptr, {});
        if (auto* sv = t->spectrumView()) {
            m_ptableSection->show();
            m_quantSection->show();
            m_quantPanel->setShowPostFilter(false);
            m_quantPanel->setSettings(sv->quantSettings(), sv->quantDefaults());
            m_ptable->setSelected(sv->elements());
            m_ptable->setLines(sv->elementLines());
            m_ptable->setLimits(sv->quantSettings().e0, sv->spectrumMaxKeV());
            m_tabConns[4] = connect(sv, &SpectrumView::elementsChanged, this, [this, sv] {
                m_ptable->setSelected(sv->elements());
                m_ptable->setLines(sv->elementLines());
            });
        }
    }
    const Ops::Def* d = t->isDerived() ? Ops::find(t->opId()) : nullptr;
    m_procPanel->showOp(d, t->params(), t->sourceTitle());
    refreshProperties();
}

void MainWindow::refreshProperties() {
    m_props->clear();
    SignalTab* t = currentTab();
    if (!t) {
        QList<QPair<QString, QString>> pl;
        if (auto* si = currentSi()) pl = si->properties();
        else if (auto* dt = currentDpc()) pl = dt->properties();
        else if (auto* sd = currentSaed()) pl = sd->properties();
        else if (auto* fd = currentFourD()) pl = fd->properties();
        else if (auto* pt = currentParticles()) pl = pt->properties();
        else if (auto* et = currentEels()) pl = et->properties();
        if (!pl.isEmpty()) {
            QTreeWidgetItem* parent = nullptr;
            for (auto& [k, v] : pl) {
                if (k.startsWith("§")) {
                    parent = new QTreeWidgetItem(m_props, {k.mid(1)});
                    QFont f = parent->font(0);
                    f.setBold(true);
                    parent->setFont(0, f);
                    parent->setForeground(0, Theme::accent());
                    parent->setFirstColumnSpanned(true);
                    parent->setExpanded(true);
                } else {
                    parent ? new QTreeWidgetItem(parent, {k, v}) : new QTreeWidgetItem(m_props, {k, v});
                }
            }
        }
        return;
    }
    QList<QPair<QString, QString>> props = t->isImage() && t->image() ? t->image()->properties : t->spectrum() ? t->spectrum()->properties : QList<QPair<QString, QString>>{};
    QTreeWidgetItem* parent = nullptr;
    auto addSection = [&](const QString& name) {
        parent = new QTreeWidgetItem(m_props, {name});
        QFont f = parent->font(0);
        f.setBold(true);
        parent->setFont(0, f);
        parent->setForeground(0, Theme::accent());
        parent->setFirstColumnSpanned(true);
        parent->setExpanded(true);
    };
    auto addRow = [&](const QString& k, const QString& v) {
        auto* it = parent ? new QTreeWidgetItem(parent, {k, v}) : new QTreeWidgetItem(m_props, {k, v});
        it->setToolTip(1, v);
    };
    if (t->isImage() && t->image()) {
        const ImageData& im = *t->image();
        bool hasImageSection = !props.isEmpty() && props.first().first.startsWith("§");
        if (!hasImageSection) {
            addSection("Image");
            addRow("Image size", QString("%1 × %2").arg(im.width).arg(im.height));
            if (im.calibrated())
                addRow("Pixel size", im.reciprocal ? Units::formatReciprocal(im.scaleX, 4) : Units::formatLength(im.scaleX, 4));
        }
    }
    bool statsDone = false;
    for (int i = 0; i < props.size(); ++i) {
        const auto& [k, v] = props[i];
        if (k.startsWith("§")) {
            // statistics go after the first (image) section
            if (parent && !statsDone && t->isImage()) {
                statsDone = true;
            }
            addSection(k.mid(1));
            if (i == 0 && t->isImage() && t->image() && t->image()->properties.size() > 0 && !t->image()->properties.value(1).first.isEmpty()) {
            }
            continue;
        }
        addRow(k, v);
        // after the first section's rows, insert statistics
        bool nextIsSection = i + 1 >= props.size() || props[i + 1].first.startsWith("§");
        if (nextIsSection && !statsDone && t->isImage() && t->image()) {
            statsDone = true;
            const ImageData& im = *t->image();
            auto s = Proc::stats(im);
            addSection("Statistics");
            addRow("Minimum", QString::number(s.min, 'g', 6));
            addRow("Maximum", QString::number(s.max, 'g', 6));
            addRow("Mean", QString::number(s.mean, 'g', 6));
            addRow("Standard deviation", QString::number(s.stddev, 'g', 6));
            QRect roi = t->view()->roi();
            if (!roi.isNull()) {
                auto r = Proc::stats(im, roi);
                addSection(QString("Selection %1 × %2 px").arg(roi.width()).arg(roi.height()));
                addRow("Origin (x, y)", QString("%1, %2").arg(roi.x()).arg(roi.y()));
                if (im.calibrated() && !im.reciprocal)
                    addRow("Size", Units::formatLength(roi.width() * im.scaleX, 4) + " × " + Units::formatLength(roi.height() * im.scaleY, 4));
                addRow("Minimum", QString::number(r.min, 'g', 6));
                addRow("Maximum", QString::number(r.max, 'g', 6));
                addRow("Mean", QString::number(r.mean, 'g', 6));
                addRow("Standard deviation", QString::number(r.stddev, 'g', 6));
            }
        }
    }
    m_props->resizeColumnToContents(0);
}

// ---------------------------------------------------------------- processing
void MainWindow::applyOp(const QString& opId) {
    SignalTab* t = currentTab();
    Experiment* ex = currentExperiment();
    if (!t || !ex || !t->isImage() || !t->image()) return;
    const Ops::Def* d = Ops::find(opId);
    if (!d) return;
    QRect roi = d->usesRoi ? t->view()->roi() : QRect();
    if (opId == "crop") {
        if (roi.isNull()) {
            statusBar()->showMessage("Draw a rectangle (R) first — the crop then follows it live.", 5000);
            setTool(1);
            m_toolGroup->actions()[1]->setChecked(true);
            return;
        }
        t->startLiveCrop();
        statusBar()->showMessage("Live crop: move or resize the rectangle (drag its handles) and the crop updates. 'Open as tab' freezes it.", 6000);
        return;
    }
    if (d->needsRoi && roi.isNull()) {
        statusBar()->showMessage("Draw a rectangle first: press R, then drag on the image.", 5000);
        setTool(1);
        m_toolGroup->actions()[1]->setChecked(true);
        return;
    }
    ImagePtr input = t->image();
    // keep the parent title for descriptive names
    auto in = std::make_shared<ImageData>(*input);
    in->title = t->letter() + ": " + input->title;
    auto* nt = new SignalTab(opId, Ops::defaults(*d), in, roi, opId == "fft" ? 0 : t->display().colormap);
    addTab(*ex, nt, true);
}

void MainWindow::imageArithmetic() {
    SignalTab* a = currentTab();
    Experiment* ex = currentExperiment();
    if (!a || !ex || !a->isImage()) return;
    QDialog dlg(this);
    dlg.setWindowTitle("Image arithmetic");
    auto* f = new QFormLayout(&dlg);
    auto* op = new QComboBox;
    op->addItems({"A + B", "A − B", "A × B", "A ÷ B", "(A + B) / 2"});
    auto* bBox = new QComboBox;
    QList<SignalTab*> cands;
    for (int i = 0; i < ex->tabs->count(); ++i) {
        auto* t = qobject_cast<SignalTab*>(ex->tabs->widget(i));
        if (t && t->isImage() && t->image() && t->image()->width == a->image()->width && t->image()->height == a->image()->height) {
            cands << t;
            bBox->addItem(t->title());
        }
    }
    f->addRow("A", new QLabel(a->title()));
    f->addRow("Operation", op);
    f->addRow("B", bBox);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted || bBox->currentIndex() < 0) return;
    SignalTab* b = cands[bBox->currentIndex()];
    auto r = Proc::arithmetic(*a->image(), *b->image(), Proc::MathOp(op->currentIndex()));
    if (!r) return;
    QString sym = QStringList{"+", "−", "×", "÷", "avg"}[op->currentIndex()];
    r->title = QString("%1 %2 %3").arg(a->letter(), sym, b->letter());
    r->properties = {{"§Processed image", ""}, {"Operation", a->title() + "  " + sym + "  " + b->title()}};
    addTab(*ex, new SignalTab(r, a->display().colormap), true);
}

// ---------------------------------------------------------------- export
static QString suggestName(SignalTab* t, const QString& ext) {
    QString base = t->image() ? QFileInfo(t->image()->source).completeBaseName() : "image";
    QString title = t->title();
    title.replace(QRegularExpression("[^A-Za-z0-9._ -]+"), "_");
    return base + " - " + title + "." + ext;
}

void MainWindow::exportPng(bool withScaleBar) {
    if (auto* si = currentSi()) { si->exportMenu(); return; }
    SignalTab* t = currentTab();
    if (!t || !t->isImage()) return;
    QString dir = m_expPanel->folder().isEmpty() ? QDir::homePath() : m_expPanel->folder();
    QString path = QFileDialog::getSaveFileName(this, "Export image", dir + "/" + suggestName(t, "png"), "PNG (*.png);;TIFF 8-bit RGB (*.tif)");
    if (path.isEmpty()) return;
    QString err;
    ImagePtr img = t->display().colorWheel ? t->rawImage() : t->image();
    if (!Export::png(path, *img, t->display(), withScaleBar, &err, ImageView::s_scaleSize, ImageView::s_scaleCorner, ImageView::s_scaleFrac, ImageView::s_scaleText))
        QMessageBox::warning(this, "Export", err);
    else statusBar()->showMessage("Saved " + path, 4000);
}

void MainWindow::exportTiff() {
    SignalTab* t = currentTab();
    if (!t || !t->isImage()) return;
    QString dir = m_expPanel->folder().isEmpty() ? QDir::homePath() : m_expPanel->folder();
    QString path = QFileDialog::getSaveFileName(this, "Export raw data", dir + "/" + suggestName(t, "tif"), "32-bit float TIFF (*.tif *.tiff)");
    if (path.isEmpty()) return;
    QString err;
    if (!Export::tiffFloat(path, *t->image(), &err)) QMessageBox::warning(this, "Export", err);
    else statusBar()->showMessage("Saved " + path + " (calibrated for ImageJ/Fiji)", 4000);
}

void MainWindow::exportSpectrum() {
    SignalTab* t = currentTab();
    if (!t || !t->spectrum()) {
        statusBar()->showMessage("Select a spectrum tab first.", 3000);
        return;
    }
    QString dir = m_expPanel->folder().isEmpty() ? QDir::homePath() : m_expPanel->folder();
    QString path = QFileDialog::getSaveFileName(this, "Export spectrum", dir + "/spectrum.csv", "CSV (*.csv)");
    if (path.isEmpty()) return;
    QString err;
    if (!Export::spectrumCsv(path, *t->spectrum(), &err)) QMessageBox::warning(this, "Export", err);
}

void MainWindow::copyView() {
    if (auto* sd = currentSaed()) {
        QApplication::clipboard()->setImage(sd->renderLabelled());
        statusBar()->showMessage("Labelled diffraction pattern copied to clipboard.", 3000);
        return;
    }
    if (auto* si = currentSi()) {
        QApplication::clipboard()->setImage(si->view()->grabView());
        statusBar()->showMessage("Colour mix copied to clipboard.", 3000);
        return;
    }
    SignalTab* t = currentTab();
    if (!t || !t->isImage()) return;
    QImage q = Render::toQImage(t->display().colorWheel ? *t->rawImage() : *t->image(), t->display());
    if (m_scaleBarAct->isChecked()) {
        QPainter p(&q);
        Render::scaleBar(p, QRectF(0, 0, q.width(), q.height()), *t->image(), 1.0, ImageView::s_scaleSize, ImageView::s_scaleCorner, ImageView::s_scaleFrac, ImageView::s_scaleText);
    }
    QApplication::clipboard()->setImage(q);
    statusBar()->showMessage("Image copied to clipboard (full resolution).", 3000);
}

// ---------------------------------------------------------------- help
void MainWindow::showShortcuts() {
    QMessageBox::information(this, "Keyboard shortcuts",
        "<table cellpadding=3>"
        "<tr><td><b>Ctrl+O</b></td><td>Open file</td></tr>"
        "<tr><td><b>Ctrl+Shift+O</b></td><td>Open folder</td></tr>"
        "<tr><td><b>H / R / L</b></td><td>Pan · Rectangle · Line tool</td></tr>"
        "<tr><td><b>Wheel</b></td><td>Zoom at cursor</td></tr>"
        "<tr><td><b>Right / middle drag</b></td><td>Pan with any tool</td></tr>"
        "<tr><td><b>F, double-click</b></td><td>Fit to window</td></tr>"
        "<tr><td><b>1</b></td><td>Actual pixels</td></tr>"
        "<tr><td><b>A</b></td><td>Auto contrast</td></tr>"
        "<tr><td><b>S</b></td><td>Toggle scale bar</td></tr>"
        "<tr><td><b>Shift + drag</b></td><td>Square selection / 45° line</td></tr>"
        "<tr><td><b>Esc</b></td><td>Clear selections</td></tr>"
        "<tr><td><b>Ctrl+F</b></td><td>FFT (of selection if any)</td></tr>"
        "<tr><td><b>Ctrl+K</b></td><td>Crop to selection</td></tr>"
        "<tr><td><b>Ctrl+G / Ctrl+M</b></td><td>Gaussian / median filter</td></tr>"
        "<tr><td><b>Ctrl+E</b></td><td>Export PNG with scale bar</td></tr>"
        "<tr><td><b>Ctrl+C</b></td><td>Copy image</td></tr>"
        "<tr><td><b>Ctrl+W</b></td><td>Close processed tab</td></tr>"
        "</table>");
}

void MainWindow::about() {
    // The share banner, scaled to the screen, with version / licence text underneath.
    QDialog dlg(this);
    dlg.setWindowTitle("About OpenTEM");
    auto* l = new QVBoxLayout(&dlg);
    l->setContentsMargins(0, 0, 0, 12);
    QPixmap banner(":/banner.png");
    const QRect scr = screen() ? screen()->availableGeometry() : QRect(0, 0, 1600, 1000);
    const int w = std::min({1280, int(scr.width() * 0.8), int(scr.height() * 0.75 * 16 / 9)});
    auto* img = new QLabel;
    img->setPixmap(banner.scaledToWidth(int(w * devicePixelRatioF()), Qt::SmoothTransformation));
    QPixmap px = img->pixmap();
    px.setDevicePixelRatio(devicePixelRatioF());
    img->setPixmap(px);
    l->addWidget(img);
    auto* txt = new QLabel(QString(Theme::css("<p style='margin:0'><b>OpenTEM %1</b> &nbsp;·&nbsp; Qt %2 · HDF5 · FFTW · OpenMP &nbsp;·&nbsp; "
                                   "crystal structures from CIF files and the Crystallography Open Database (COD)</p>"
                                   "<p style='margin:4px 0 0 0'>Workspaces: TEM / STEM images, EDX spectrum imaging, DPC, SAED indexing, in situ TEM, "
                                   "4D-STEM / SPED, and bubbles · voids · precipitates · grains (ASTM E112). Nine themes (View › Theme). "
                                   "<b>Help › User manual</b> explains every module.</p>"
                                   "<p style='margin:4px 0 0 0'><b>Copyleft:</b> GNU GPL v3 or later — use, study, share and modify; derivatives stay GPL. "
                                   "Made at [X-MAT], Montanuniversität Leoben.</p>"
                                   "<p style='margin:4px 0 0 0'><b>Authors:</b> Matheus A. Tunes · Martin Hasenburger · Claude Opus 5.5 (Anthropic)</p>"
                                   "<p style='margin:4px 0 0 0;font-size:small'>Velox, Talos and Ceta are trademarks of Thermo Fisher Scientific; Gatan and DigitalMicrograph are trademarks of Gatan, Inc.; NanoMegas, Quantum Detectors (Merlin) and Dectris (ARINA) are names of their respective owners. They are named only to describe file compatibility. OpenTEM is not affiliated with or endorsed by any electron-microscopy company.</p>"))
                               .arg(BV_VERSION, qVersion()));
    txt->setWordWrap(true);
    txt->setContentsMargins(16, 0, 16, 0);
    txt->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->addWidget(txt);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
    bb->setContentsMargins(0, 0, 12, 0);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    l->addWidget(bb);
    dlg.setFixedWidth(w);
    dlg.exec();
}

// ---------------------------------------------------------------- tabs, views, properties
// Tiled window layouts. Cells are in grid units: QRect(column, row, columnSpan, rowSpan).
const std::vector<MainWindow::WindowLayout>& MainWindow::windowLayouts() {
    static const std::vector<WindowLayout> L = {
        {"Single", {{0, 0, 1, 1}}},
        {"Two, horizontal", {{0, 0, 1, 1}, {1, 0, 1, 1}}},
        {"Two, vertical", {{0, 0, 1, 1}, {0, 1, 1, 1}}},
        {"Three, left", {{0, 0, 1, 2}, {1, 0, 1, 1}, {1, 1, 1, 1}}},
        {"Three, bottom", {{0, 0, 1, 1}, {1, 0, 1, 1}, {0, 1, 2, 1}}},
        {"Three, top", {{0, 0, 2, 1}, {0, 1, 1, 1}, {1, 1, 1, 1}}},
        {"Four", {{0, 0, 1, 1}, {1, 0, 1, 1}, {0, 1, 1, 1}, {1, 1, 1, 1}}},
        {"Five, left", {{0, 0, 2, 2}, {2, 0, 1, 1}, {3, 0, 1, 1}, {2, 1, 1, 1}, {3, 1, 1, 1}}},
        {"Six", {{0, 0, 1, 1}, {1, 0, 1, 1}, {2, 0, 1, 1}, {0, 1, 1, 1}, {1, 1, 1, 1}, {2, 1, 1, 1}}},
        {"Six, 2 bottom", {{0, 0, 1, 1}, {1, 0, 1, 1}, {2, 0, 1, 1}, {3, 0, 1, 1}, {0, 1, 2, 1}, {2, 1, 2, 1}}},
    };
    return L;
}

// Little diagram of a layout for the menu.
QIcon MainWindow::layoutIcon(const QList<QRect>& cells) {
    int cols = 1, rows = 1;
    for (const QRect& c : cells) { cols = std::max(cols, c.x() + c.width()); rows = std::max(rows, c.y() + c.height()); }
    QIcon icon;
    for (int s : {16, 24, 32, 48}) {
        QPixmap pm(s * 4 / 3, s);
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            const QRectF box(1, s * 0.12, pm.width() - 2, s * 0.76);
            const double cw = box.width() / cols, rh = box.height() / rows;
            p.setPen(QPen(Theme::text(), std::max(1.0, s / 24.0)));
            for (int i = 0; i < int(cells.size()); ++i) {
                const QRect& c = cells[i];
                QRectF r(box.left() + c.x() * cw, box.top() + c.y() * rh, c.width() * cw, c.height() * rh);
                p.setBrush(i == 0 ? Theme::c("#3fd3ff", 110) : Theme::line());
                p.drawRect(r.adjusted(0.5, 0.5, -0.5, -0.5));
            }
        }
        icon.addPixmap(pm);
    }
    return icon;
}

// ---------------------------------------------------------------- EDX settings presets
void MainWindow::applySiPreset(SpectrumImageTab* si, const QString& name) {
    const QJsonObject o = SiPresets::load(name);
    if (!si || o.isEmpty()) return;
    si->applyPreset(o);
    if (si == currentSi()) onCurrentTabChanged();  // quantification panel, periodic table, display
    statusBar()->showMessage("EDX settings \"" + name + "\" applied to " + si->title(), 4000);
}

void MainWindow::buildEdsMenu(QMenu* eds) {
    eds->setToolTipsVisible(true);
    auto* save = eds->addAction("Save EDX settings as preset…", QKeySequence("Ctrl+Alt+S"), this, [this] {
        auto* si = currentSi();
        if (!si) { statusBar()->showMessage("Open an EDX spectrum image (SI) tab first.", 4000); return; }
        bool ok = false;
        QString name = QInputDialog::getText(this, "Save EDX settings", "Preset name (e.g. \"Battery black mass – at%\", \"Ni superalloy\"):",
                                             QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (SiPresets::exists(name) &&
            QMessageBox::question(this, "Save EDX settings", "Replace the existing preset \"" + name + "\"?") != QMessageBox::Yes)
            return;
        QString err;
        if (!SiPresets::save(name, si->presetSettings(), &err)) QMessageBox::warning(this, "Save EDX settings", err);
        else statusBar()->showMessage("EDX settings saved as \"" + name + "\"", 4000);
    });
    save->setToolTip("Elements and lines, colours / palette, colour mix, map quantity, filters and the quantification model");
    auto* apply = eds->addMenu("Apply EDX settings");
    auto* applyAll = eds->addMenu("Apply EDX settings to all open SI datasets");
    auto* autoM = eds->addMenu("Apply automatically to newly opened SI datasets");
    eds->addSeparator();
    eds->addAction("Manage EDX settings presets…", this, &MainWindow::manageSiPresets);
    eds->addAction("Import preset file…", this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, "Import EDX settings preset", QDir::homePath(), "Preset (*.json)");
        if (f.isEmpty()) return;
        QString err;
        const QString n = SiPresets::importFrom(f, &err);
        if (n.isEmpty()) QMessageBox::warning(this, "Import preset", err);
        else statusBar()->showMessage("Imported EDX settings \"" + n + "\"", 4000);
    });
    // the preset lists are rebuilt each time the menu opens
    connect(eds, &QMenu::aboutToShow, this, [this, save, apply, applyAll, autoM] {
        const bool haveSi = currentSi() != nullptr;
        save->setEnabled(haveSi);
        const QStringList names = SiPresets::names();
        for (QMenu* m : {apply, applyAll, autoM}) m->clear();
        if (names.isEmpty()) {
            for (QMenu* m : {apply, applyAll}) m->addAction("(no presets yet — save one first)")->setEnabled(false);
        }
        int nSi = 0;
        for (auto& ex : m_experiments)
            for (int i = 0; i < ex.tabs->count(); ++i) nSi += qobject_cast<SpectrumImageTab*>(ex.tabs->widget(i)) != nullptr;
        for (const QString& n : names) {
            const QString tip = SiPresets::summary(SiPresets::load(n));
            auto* a = apply->addAction(n, this, [this, n] { applySiPreset(currentSi(), n); });
            a->setEnabled(haveSi);
            a->setToolTip(tip);
            auto* b = applyAll->addAction(n + QString("  (%1 dataset%2)").arg(nSi).arg(nSi == 1 ? "" : "s"), this, [this, n] {
                int k = 0;
                for (auto& ex : m_experiments)
                    for (int i = 0; i < ex.tabs->count(); ++i)
                        if (auto* si = qobject_cast<SpectrumImageTab*>(ex.tabs->widget(i))) { applySiPreset(si, n); ++k; }
                statusBar()->showMessage(QString("EDX settings \"%1\" applied to %2 SI dataset(s)").arg(n).arg(k), 5000);
            });
            b->setEnabled(nSi > 0);
            b->setToolTip(tip);
        }
        const QString cur = QSettings().value("eds/autoPreset").toString();
        auto* grp = new QActionGroup(autoM);
        auto* none = autoM->addAction("None (open with the elements stored in the file)");
        none->setCheckable(true);
        none->setChecked(cur.isEmpty() || !names.contains(cur));
        grp->addAction(none);
        connect(none, &QAction::triggered, this, [] { QSettings().remove("eds/autoPreset"); });
        for (const QString& n : names) {
            auto* a = autoM->addAction(n);
            a->setCheckable(true);
            a->setChecked(n == cur);
            a->setToolTip(SiPresets::summary(SiPresets::load(n)));
            grp->addAction(a);
            connect(a, &QAction::triggered, this, [n] { QSettings().setValue("eds/autoPreset", n); });
        }
    });
}

void MainWindow::manageSiPresets() {
    QDialog dlg(this);
    dlg.setWindowTitle("EDX settings presets");
    dlg.resize(760, 440);
    auto* l = new QHBoxLayout(&dlg);
    auto* list = new QListWidget;
    list->setMinimumWidth(240);
    auto* right = new QVBoxLayout;
    auto* info = new QTextBrowser;
    info->setOpenExternalLinks(false);
    right->addWidget(info, 1);
    auto* bh = new QHBoxLayout;
    auto* applyB = new QPushButton("Apply to current SI");
    applyB->setStyleSheet(Theme::css("font-weight:600;"));
    auto* renB = new QPushButton("Rename…");
    auto* delB = new QPushButton("Delete");
    auto* expB = new QPushButton("Export…");
    auto* folderB = new QPushButton("Open folder");
    for (auto* b : {applyB, renB, delB, expB, folderB}) bh->addWidget(b);
    right->addLayout(bh);
    auto* close = new QDialogButtonBox(QDialogButtonBox::Close);
    right->addWidget(close);
    l->addWidget(list);
    l->addLayout(right, 1);
    auto fill = [list](const QString& select = QString()) {
        list->clear();
        for (const QString& n : SiPresets::names()) list->addItem(n);
        const auto found = list->findItems(select, Qt::MatchExactly);
        list->setCurrentRow(found.isEmpty() ? 0 : list->row(found.first()));
    };
    connect(list, &QListWidget::currentTextChanged, &dlg, [info](const QString& n) {
        info->setHtml(n.isEmpty() ? "<i>No presets yet. Open an SI dataset, set it up, then EDX › Save EDX settings as preset…</i>"
                                  : "<h3>" + n.toHtmlEscaped() + "</h3>" + SiPresets::summary(SiPresets::load(n)) +
                                        Theme::css("<p style='color:#8a98ad'>Acquisition values (voltage, tilt, take-off angle) always come from each dataset.</p>"));
    });
    fill();
    if (list->count() == 0) info->setHtml("<i>No presets yet. Open an SI dataset, set it up, then EDX › Save EDX settings as preset…</i>");
    connect(applyB, &QPushButton::clicked, &dlg, [this, list] {
        if (auto* it = list->currentItem()) applySiPreset(currentSi(), it->text());
    });
    applyB->setEnabled(currentSi() != nullptr);
    connect(renB, &QPushButton::clicked, &dlg, [&dlg, list, fill] {
        auto* it = list->currentItem();
        if (!it) return;
        bool ok = false;
        const QString n = QInputDialog::getText(&dlg, "Rename preset", "New name:", QLineEdit::Normal, it->text(), &ok).trimmed();
        if (!ok || n.isEmpty() || n == it->text()) return;
        QString err;
        if (!SiPresets::rename(it->text(), n, &err)) QMessageBox::warning(&dlg, "Rename", err);
        else {
            if (QSettings().value("eds/autoPreset").toString() == it->text()) QSettings().setValue("eds/autoPreset", n);
            fill(n);
        }
    });
    connect(delB, &QPushButton::clicked, &dlg, [&dlg, list, fill] {
        auto* it = list->currentItem();
        if (!it || QMessageBox::question(&dlg, "Delete preset", "Delete the preset \"" + it->text() + "\"?") != QMessageBox::Yes) return;
        SiPresets::remove(it->text());
        fill();
    });
    connect(expB, &QPushButton::clicked, &dlg, [&dlg, list] {
        auto* it = list->currentItem();
        if (!it) return;
        const QString f = QFileDialog::getSaveFileName(&dlg, "Export preset", QDir::homePath() + "/" + it->text() + ".json", "Preset (*.json)");
        QString err;
        if (!f.isEmpty() && !SiPresets::exportTo(it->text(), f, &err)) QMessageBox::warning(&dlg, "Export", err);
    });
    connect(folderB, &QPushButton::clicked, &dlg, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(SiPresets::dir())); });
    connect(close, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    dlg.exec();
}

void MainWindow::resetPanels() {
    // all panels docked at their default places and visible (Line Profile only when needed)
    for (auto [dock, area] : {std::pair{m_expDock, Qt::RightDockWidgetArea}, {m_settingsDock, Qt::LeftDockWidgetArea},
                              {m_profileDock, Qt::BottomDockWidgetArea}}) {
        if (!dock) continue;
        dock->setFloating(false);
        addDockWidget(area, dock);
        dock->setVisible(dock != m_profileDock);
    }
    resizeDocks({m_settingsDock, m_expDock}, {380, 270}, Qt::Horizontal);
    statusBar()->showMessage("Panels reset to the default layout.", 3000);
}

void MainWindow::setWindowLayout(int index) {
    m_layout = index;
    QSettings().setValue("windowLayout", index);
    for (auto& ex : m_experiments) ex.tabs->setCells(windowLayouts()[size_t(index)].cells);
}

void MainWindow::homeZoom() {
    // Fit every image view on screen (all tiles, all DPC panels, crop views) and drop user zoom.
    auto* ex = currentExperiment();
    if (!ex) return;
    for (QWidget* page : ex->tabs->visiblePages())
        for (ImageView* v : page->findChildren<ImageView*>())
            if (v->isVisible()) v->zoomFit();
}

void MainWindow::wireView(ImageView* v, TileTabs* group) {
    v->setSyncGroup(group);
    connect(v, &ImageView::copyRequested, this, &MainWindow::copyView);
    connect(v, &ImageView::exportRequested, this, &MainWindow::openExportDialog);
    connect(v, &ImageView::propertiesRequested, this, &MainWindow::showProperties);
    connect(v, &ImageView::saedRequested, this, [this, v] {
        auto* ex = currentExperiment();
        if (ex && v->image()) addSaedTab(*ex, v->image(), true);
    });
}

void MainWindow::closeTab(TileTabs* tabs, int index) {
    QWidget* w = tabs->widget(index);
    if (!w) return;
    tabs->removeTab(index);
    w->deleteLater();
    if (tabs->count() == 0) {
        for (auto it = m_experiments.begin(); it != m_experiments.end(); ++it)
            if (it->tabs == tabs) { closeExperiment(it.key()); return; }
    }
}

void MainWindow::closeExperiment(const QString& path) {
    auto it = m_experiments.find(path);
    if (it == m_experiments.end()) return;
    for (auto& c : m_tabConns) disconnect(c);
    TileTabs* tabs = it->tabs;
    m_stack->removeWidget(tabs);
    tabs->deleteLater();
    m_experiments.erase(it);
    if (m_currentPath == path) {
        m_currentPath.clear();
        m_stack->setCurrentWidget(m_welcome);
        setWindowTitle("OpenTEM");
        m_fileLabel->clear();
        m_display->setTarget(nullptr, {});
        m_procPanel->showOp(nullptr, {}, {});
        m_props->clear();
        m_ptableSection->hide();
        m_quantSection->hide();
        for (QAction* a : m_imageOnly) a->setEnabled(false);
    }
    statusBar()->showMessage("Closed " + QFileInfo(path).fileName(), 3000);
}

static void addJson(QTreeWidgetItem* parent, QTreeWidget* tree, const QString& key, const nlohmann::json& j) {
    auto* it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
    it->setText(0, key);
    if (j.is_object()) {
        for (auto& [k, v] : j.items()) addJson(it, tree, QString::fromStdString(k), v);
    } else if (j.is_array()) {
        int i = 0;
        for (auto& v : j) addJson(it, tree, QString("[%1]").arg(i++), v);
    } else {
        QString v = j.is_string() ? QString::fromStdString(j.get<std::string>()) : QString::fromStdString(j.dump());
        it->setText(1, v);
        it->setToolTip(1, v);
    }
}

void MainWindow::showProperties() {
    QString title;
    QList<QPair<QString, QString>> summary;
    std::shared_ptr<const nlohmann::json> meta;
    if (auto* fd = currentFourD()) {
        title = "4D-STEM";
        summary = fd->properties();
    } else if (auto* dt = currentDpc()) {
        title = "DPC analysis";
        summary = dt->properties();
        if (auto img = dt->selectedImage()) meta = img->meta;
    } else if (auto* si = currentSi()) {
        title = "EDX spectrum image";
        summary = si->properties();
        if (auto img = si->selectedImage(); img && img->meta) meta = img->meta;
    } else if (SignalTab* t = currentTab()) {
        title = t->title();
        if (t->isImage() && t->image()) { summary = t->image()->properties; meta = t->image()->meta; }
        else if (t->spectrum()) { summary = t->spectrum()->properties; meta = t->spectrum()->meta; }
    } else {
        statusBar()->showMessage("Nothing selected.", 2000);
        return;
    }
    QDialog dlg(this);
    dlg.setWindowTitle("Properties — " + title);
    dlg.resize(760, 820);
    auto* filter = new QLineEdit;
    filter->setPlaceholderText("Search keys or values (e.g. Voltage, Dwell, Detector, Stage)…");
    filter->setClearButtonEnabled(true);
    auto* tree = new QTreeWidget;
    tree->setColumnCount(2);
    tree->setHeaderLabels({"Property", "Value"});
    tree->setAlternatingRowColors(true);
    tree->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    tree->setColumnWidth(0, 300);
    // summary first
    auto* sumRoot = new QTreeWidgetItem(tree, {"Summary"});
    QTreeWidgetItem* sec = sumRoot;
    for (auto& [k, v] : summary) {
        if (k.startsWith("§")) { sec = new QTreeWidgetItem(sumRoot, {k.mid(1)}); continue; }
        new QTreeWidgetItem(sec, {k, v});
    }
    if (meta) addJson(nullptr, tree, "Original metadata (Velox)", *meta);
    else new QTreeWidgetItem(tree, {"Original metadata", "— (processed image without file metadata)"});
    tree->expandToDepth(1);
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        QFont f = tree->topLevelItem(i)->font(0);
        f.setBold(true);
        tree->topLevelItem(i)->setFont(0, f);
        tree->topLevelItem(i)->setForeground(0, Theme::accent());
    }
    connect(filter, &QLineEdit::textChanged, tree, [tree](const QString& t) {
        std::function<bool(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
            bool any = t.isEmpty() || it->text(0).contains(t, Qt::CaseInsensitive) || it->text(1).contains(t, Qt::CaseInsensitive);
            bool child = false;
            for (int i = 0; i < it->childCount(); ++i) child |= walk(it->child(i));
            it->setHidden(!(any || child));
            if (!t.isEmpty() && child) it->setExpanded(true);
            return any || child;
        };
        for (int i = 0; i < tree->topLevelItemCount(); ++i) walk(tree->topLevelItem(i));
    });
    auto* expand = new QPushButton("Expand all");
    auto* collapse = new QPushButton("Collapse");
    auto* copy = new QPushButton("Copy as JSON");
    auto* close = new QPushButton("Close");
    connect(expand, &QPushButton::clicked, tree, &QTreeWidget::expandAll);
    connect(collapse, &QPushButton::clicked, tree, [tree] { tree->collapseAll(); tree->expandToDepth(0); });
    connect(copy, &QPushButton::clicked, &dlg, [meta, this] {
        if (meta) QApplication::clipboard()->setText(QString::fromStdString(meta->dump(2)));
        statusBar()->showMessage("Metadata copied as JSON.", 3000);
    });
    connect(close, &QPushButton::clicked, &dlg, &QDialog::accept);
    auto* btns = new QHBoxLayout;
    btns->addWidget(expand);
    btns->addWidget(collapse);
    btns->addStretch();
    btns->addWidget(copy);
    btns->addWidget(close);
    auto* l = new QVBoxLayout(&dlg);
    l->addWidget(filter);
    l->addWidget(tree, 1);
    l->addLayout(btns);
    dlg.exec();
}

// ---------------------------------------------------------------- export dialog
static Figure::Panel panelForTab(SignalTab* t) {
    Figure::Panel p;
    if (!t || !t->isImage() || !t->image()) return p;
    const ImageData& im = *t->image();
    const DisplayParams& d = t->display();
    p.scaleX = im.scaleX;
    p.reciprocal = im.reciprocal;
    p.title = im.title;
    auto propOf = [&](const QString& k) { for (auto& [a, b] : im.properties) if (a == k) return b; return QString(); };
    p.dataBar = QStringList{im.title, propOf("High tension"), propOf("Magnification"), propOf("Field of view"), propOf("Acquisition start")}
                    .filter(QRegularExpression(".+")).join("   ·   ");
    if (d.colorWheel && t->rawImage() && t->rawImage()->isComplex()) {
        p.image = Proc::colorWheel(*t->rawImage(), 0);
        p.cb.kind = Figure::ColorBar::Wheel;
        p.cb.label = "hue = direction\nbrightness = |DPC|";
        p.inset = true;
    } else {
        p.image = Render::toQImage(im, d);
        p.cb = {Figure::ColorBar::Lut, d.colormap, d.vmin, d.vmax, im.reciprocal ? "log |FFT|²" : "Intensity"};
    }
    return p;
}

ExportSource MainWindow::buildExportSource() {
    ExportSource src;
    src.folder = m_expPanel->folder().isEmpty() ? QDir::homePath() : m_expPanel->folder();
    src.baseName = QFileInfo(m_currentPath).completeBaseName();
    Experiment* ex = currentExperiment();
    if (!ex) return src;
    if (auto* fd = currentFourD()) {
        src.current = fd->figurePanels();
        src.rawCurrent = fd->rawImages();
        src.baseName += " - 4D-STEM";
    } else if (auto* dt = currentDpc()) {
        src.current = dt->figurePanels();
        src.rawCurrent = dt->rawImages();
        src.baseName += " - DPC analysis";
    } else if (auto* si = currentSi()) {
        src.current = si->figurePanels();
        src.rawCurrent = si->rawImages();
        src.spectra << si->currentSpectrum();
        src.markers = si->markers();
        src.baseName += " - EDX";
    } else if (SignalTab* t = currentTab()) {
        if (t->isImage()) {
            src.current << panelForTab(t);
            src.rawCurrent << t->image();
            if (ImageView* cv = t->cropView(); cv && cv->image()) {
                Figure::Panel cp = src.current.first();
                const ImageData& ci = *cv->image();
                cp.title = ci.title;
                cp.image = ci.isComplex() ? Proc::colorWheel(ci, 0) : Render::toQImage(ci, t->display());
                src.current << cp;
                src.rawCurrent << cv->image();
            }
            src.baseName += " - " + Figure::safeName(t->image()->title);
        } else if (t->spectrum()) {
            src.spectra << t->spectrum();
            if (auto* sv = t->spectrumView()) {
                int k = 0;
                for (int z : sv->elements()) {
                    QColor c = Xray::colorFor(k++);
                    for (auto& l : Xray::lines(z, 0.1))
                        if (l.energy > 0.1 && l.energy < 20) src.markers << Figure::SpectrumMarker{l.energy, Xray::symbol(z) + "-" + Xray::pretty(l.name), c};
                }
            }
        }
    }
    for (int i = 0; i < ex->tabs->count(); ++i)
        if (auto* t = qobject_cast<SignalTab*>(ex->tabs->widget(i)); t && t->isImage() && t->image()) {
            src.allFile << panelForTab(t);
            src.rawAll << t->image();
        }
    return src;
}

void MainWindow::openExportDialog() {
    if (m_currentPath.isEmpty()) {
        statusBar()->showMessage("Open a file first.", 3000);
        return;
    }
    ExportDialog dlg(buildExportSource(), this);
    dlg.exec();
}

void MainWindow::openBatchExport() {
    QString dir = m_expPanel->folder();
    if (dir.isEmpty()) {
        dir = QFileDialog::getExistingDirectory(this, "Folder with .emd / .dm3 / .dm4 files", QDir::homePath());
        if (dir.isEmpty()) return;
    }
    QStringList files;
    for (const QFileInfo& fi : QDir(dir).entryInfoList({"*.emd", "*.EMD", "*.dm3", "*.DM3", "*.dm4", "*.DM4"}, QDir::Files, QDir::Name))
        if (!fi.fileName().startsWith("._")) files << fi.absoluteFilePath();  // skip macOS sidecar files
    ExportDialog dlg(files, dir, this);
    dlg.exec();
}
