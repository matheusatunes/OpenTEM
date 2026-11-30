#include "ExportDialog.h"
#include "Theme.h"
#include "ImageView.h"
#include "io/GatanDM.h"
#include "core/Colormaps.h"
#include "core/Dpc.h"
#include "core/Processing.h"
#include "core/Xray.h"
#include "io/Export.h"
#include "io/VeloxEmd.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>
#include <QApplication>
#include <QtConcurrent>
#include <atomic>
#include <functional>
#include <memory>
#include <QScrollArea>
#include <QDesktopServices>
#include <QUrl>
#include <QPainter>
#include <QRegularExpression>

// ============================================================ options
ExportOptions::ExportOptions(QWidget* parent) : QWidget(parent) {
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    auto box = [&](const QString& t) {
        auto* g = new QGroupBox(t);
        g->setStyleSheet(Theme::css("QGroupBox { color:#3fd3ff; font-weight:600; border:1px solid #334052; border-radius:6px; margin-top:10px; padding-top:6px; }"
                         "QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; }"));
        l->addWidget(g);
        return g;
    };
    {
        auto* g = box("Figure / image formats");
        auto* h = new QGridLayout(g);
        const char* names[] = {"PNG", "JPEG", "TIFF (8-bit RGB)", "SVG (vector)", "PDF (vector)"};
        for (int i = 0; i < 5; ++i) {
            m_fmt[i] = new QCheckBox(names[i]);
            h->addWidget(m_fmt[i], i / 3, i % 3);
        }
        m_fmt[0]->setChecked(true);
        if (!Figure::hasSvg()) {
            m_fmt[3]->setEnabled(false);
            m_fmt[3]->setToolTip("Install the Qt SVG module (sudo apt install qt6-svg-dev) and rebuild");
        }
    }
    {
        auto* g = box("Raw data");
        auto* h = new QGridLayout(g);
        m_t32 = new QCheckBox("32-bit float TIFF (calibrated)");
        m_t16 = new QCheckBox("16-bit TIFF (rescaled)");
        m_csv = new QCheckBox("CSV matrix");
        m_npy = new QCheckBox("NumPy .npy");
        m_json = new QCheckBox("Metadata JSON");
        m_specCsv = new QCheckBox("Spectra as CSV");
        m_specPlot = new QCheckBox("Spectra as plots (figure formats)");
        m_specCsv->setChecked(true);
        m_specPlot->setChecked(true);
        h->addWidget(m_t32, 0, 0);
        h->addWidget(m_t16, 0, 1);
        h->addWidget(m_csv, 1, 0);
        h->addWidget(m_npy, 1, 1);
        h->addWidget(m_json, 2, 0);
        h->addWidget(m_specCsv, 3, 0);
        h->addWidget(m_specPlot, 3, 1);
    }
    {
        auto* g = box("Appearance");
        auto* f = new QFormLayout(g);
        m_content = new QComboBox;
        m_content->addItems({"Annotated figure (titles, colour bar, scale bar)", "Image only (native pixels, optional scale bar)"});
        f->addRow("Content", m_content);
        auto* row = new QHBoxLayout;
        m_titles = new QCheckBox("Titles");
        m_sb = new QCheckBox("Scale bar");
        m_cb = new QCheckBox("Colour bar");
        m_db = new QCheckBox("Data bar");
        m_chips = new QCheckBox("Legends");
        for (auto* c : {m_titles, m_sb, m_cb, m_chips}) c->setChecked(true);
        for (auto* c : {m_titles, m_sb, m_cb, m_db, m_chips}) row->addWidget(c);
        f->addRow(row);
        m_corner = new QComboBox;
        m_corner->addItems(Render::scaleBarPositionNames());
        m_corner->setItemText(Render::SbCustom, "Custom (as placed on screen)");
        m_corner->setCurrentIndex(ImageView::s_scaleCorner);  // start from the on-screen choice
        m_sbSize = new QComboBox;
        m_sbSize->addItems({"Small", "Medium", "Large"});
        m_sbSize->setCurrentIndex(1);
        m_sbSize->setToolTip("Scale bar length");
        m_sbText = new QComboBox;
        int ti = 2;
        const auto sizes = Render::scaleBarTextSizes();
        for (int i = 0; i < sizes.size(); ++i) {
            m_sbText->addItem("Text: " + sizes[i].first, sizes[i].second);
            if (std::fabs(sizes[i].second - ImageView::s_scaleText) < 1e-6) ti = i;
        }
        m_sbText->setCurrentIndex(ti);  // start from the on-screen choice
        m_sbText->setToolTip("Scale bar label size (independent of the bar length)");
        auto* sbr = new QHBoxLayout;
        sbr->addWidget(m_corner);
        sbr->addWidget(m_sbSize);
        sbr->addWidget(m_sbText);
        f->addRow("Scale bar", sbr);
        m_bg = new QComboBox;
        m_bg->addItems({"White", "Black", "Transparent", "Dark (app)"});
        f->addRow("Background", m_bg);
        m_scale = new QComboBox;
        m_scale->addItems({"1×", "2×", "3×", "4×"});
        m_scale->setToolTip("Pixel multiplier for PNG/JPEG/TIFF (sharper text, larger files)");
        f->addRow("Raster resolution", m_scale);
        m_font = new QSpinBox;
        m_font->setRange(0, 200);
        m_font->setSpecialValueText("auto");
        m_font->setSuffix(" px");
        f->addRow("Font size", m_font);
        m_cols = new QSpinBox;
        m_cols->setRange(0, 8);
        m_cols->setSpecialValueText("auto");
        f->addRow("Columns (multi-panel)", m_cols);
        m_panelW = new QSpinBox;
        m_panelW->setRange(0, 8192);
        m_panelW->setSingleStep(128);
        m_panelW->setSpecialValueText("native");
        m_panelW->setSuffix(" px");
        f->addRow("Panel width", m_panelW);
        m_jpegQ = new QSpinBox;
        m_jpegQ->setRange(50, 100);
        m_jpegQ->setValue(95);
        f->addRow("JPEG quality", m_jpegQ);
    }
    l->addStretch();
    for (auto* c : findChildren<QCheckBox*>()) connect(c, &QCheckBox::toggled, this, &ExportOptions::changed);
    for (auto* c : findChildren<QComboBox*>()) connect(c, &QComboBox::currentIndexChanged, this, &ExportOptions::changed);
    for (auto* c : findChildren<QSpinBox*>()) connect(c, &QSpinBox::valueChanged, this, &ExportOptions::changed);
}

ExportSettings ExportOptions::settings() const {
    ExportSettings s;
    const char* ext[] = {"png", "jpg", "tif", "svg", "pdf"};
    for (int i = 0; i < 5; ++i)
        if (m_fmt[i]->isChecked() && m_fmt[i]->isEnabled()) s.figFormats << ext[i];
    s.tiff32 = m_t32->isChecked();
    s.tiff16 = m_t16->isChecked();
    s.csv = m_csv->isChecked();
    s.npy = m_npy->isChecked();
    s.json = m_json->isChecked();
    s.spectrumCsv = m_specCsv->isChecked();
    s.spectrumPlot = m_specPlot->isChecked();
    auto& o = s.fig;
    o.plain = m_content->currentIndex() == 1;
    o.titles = m_titles->isChecked();
    o.scaleBar = m_sb->isChecked();
    o.colorBar = m_cb->isChecked();
    o.dataBar = m_db->isChecked();
    o.chips = m_chips->isChecked();
    o.sbCorner = m_corner->currentIndex();
    o.sbFrac = ImageView::s_scaleFrac;
    o.sbSize = QList<double>{0.75, 1.0, 1.4}[m_sbSize->currentIndex()];
    o.sbText = m_sbText ? m_sbText->currentData().toDouble() : 1.0;
    o.background = QList<QColor>{Qt::white, Qt::black, QColor(0, 0, 0, 0), Theme::canvas()}[m_bg->currentIndex()];
    o.rasterScale = m_scale->currentIndex() + 1;
    o.fontPx = m_font->value();
    o.columns = m_cols->value();
    o.panelWidth = m_panelW->value();
    o.jpegQuality = m_jpegQ->value();
    return s;
}

// ============================================================ helpers
static QString uniquePath(const QString& base, const QString& ext) {
    QString p = base + "." + ext;
    int k = 2;
    while (QFileInfo::exists(p)) p = QString("%1 (%2).%3").arg(base).arg(k++).arg(ext);
    return p;
}

// Progress hooks for a running export: `begin` is called before each file (name), `abort` is polled.
namespace {
struct Progress {
    std::function<void(const QString&)> begin;
    std::function<bool()> abort;
    bool cancelled() const { return abort && abort(); }
    void step(const QString& name) const { if (begin) begin(name); }
};
}  // namespace

static int rawOutputs(const ExportSettings& s) { return int(s.tiff32) + int(s.tiff16) + int(s.csv) + int(s.npy) + int(s.json); }

// Write one set of panels in every selected format (+ raw data of `raw`).
static QStringList writeAll(const QString& base, const QList<Figure::Panel>& panels, const QList<ImagePtr>& raw, const ExportSettings& s, QStringList* errors,
                            const Progress& pr = {}) {
    QStringList written;
    QString err;
    for (const QString& f : s.figFormats) {
        if (pr.cancelled()) return written;
        QString p = uniquePath(base, f);
        pr.step(QFileInfo(p).fileName());
        if (Figure::save(p, f, panels, s.fig, &err)) written << p;
        else *errors << err;
    }
    for (int i = 0; i < raw.size(); ++i) {
        const ImagePtr& im = raw[i];
        if (!im) continue;
        QString b = raw.size() > 1 ? base + " - " + Figure::safeName(im->title.section(" — ", -1)) : base;
        auto one = [&](bool on, const QString& path, auto&& write) {
            if (!on || pr.cancelled()) return;
            pr.step(QFileInfo(path).fileName());
            if (write(path)) written << path;
            else *errors << err;
        };
        one(s.tiff32, uniquePath(b + " (float32)", "tif"), [&](const QString& q) { return Export::tiffFloat(q, *im, &err); });
        one(s.tiff16, uniquePath(b + " (16bit)", "tif"), [&](const QString& q) { return Figure::writeTiff16(q, *im, true, &err); });
        one(s.csv, uniquePath(b, "csv"), [&](const QString& q) { return Figure::writeCsv(q, *im, &err); });
        one(s.npy, uniquePath(b, "npy"), [&](const QString& q) { return Figure::writeNpy(q, *im, &err); });
        one(s.json, uniquePath(b + " (metadata)", "json"), [&](const QString& q) { return Figure::writeMetadataJson(q, *im, &err); });
    }
    return written;
}

static QStringList writeSpectrum(const QString& base, const SpectrumData& sp, const QList<Figure::SpectrumMarker>& markers, const ExportSettings& s, QStringList* errors,
                                 const Progress& pr = {}) {
    QStringList written;
    QString err;
    if (s.spectrumCsv && !pr.cancelled()) {
        QString p = uniquePath(base, "csv");
        pr.step(QFileInfo(p).fileName());
        if (Export::spectrumCsv(p, sp, &err)) written << p; else *errors << err;
    }
    if (s.spectrumPlot)
        for (const QString& f : s.figFormats) {
            if (pr.cancelled()) break;
            QString p = uniquePath(base, f);
            pr.step(QFileInfo(p).fileName());
            if (Figure::saveSpectrum(p, f, sp, markers, s.fig, &err)) written << p;
            else *errors << err;
        }
    return written;
}

// ============================================================ dialog
ExportDialog::ExportDialog(const ExportSource& src, QWidget* parent) : QDialog(parent), m_src(src) {
    setWindowTitle("Export");
    auto* top = new QWidget;
    auto* f = new QFormLayout(top);
    f->setContentsMargins(0, 0, 0, 0);
    m_scope = new QComboBox;
    m_scope->addItem(QString("Current view (%1 panel%2)").arg(src.current.size()).arg(src.current.size() == 1 ? "" : "s"));
    if (src.allFile.size() > 1) {
        m_scope->addItem(QString("All %1 images of this file — one figure").arg(src.allFile.size()));
        m_scope->addItem(QString("All %1 images of this file — separate files").arg(src.allFile.size()));
    }
    f->addRow("Export", m_scope);
    buildCommon(top, false);
    connect(m_scope, &QComboBox::currentIndexChanged, this, &ExportDialog::updatePreview);
    updatePreview();
}

ExportDialog::ExportDialog(const QStringList& files, const QString& folder, QWidget* parent) : QDialog(parent), m_batch(true) {
    setWindowTitle("Batch export");
    m_src.folder = folder;
    auto* top = new QWidget;
    auto* v = new QVBoxLayout(top);
    v->setContentsMargins(0, 0, 0, 0);
    auto* hdr = new QHBoxLayout;
    hdr->addWidget(new QLabel("<b>Files</b>"), 1);
    auto* all = new QPushButton("All");
    auto* none = new QPushButton("None");
    auto* add = new QPushButton("Add files…");
    for (auto* b : {all, none, add}) hdr->addWidget(b);
    v->addLayout(hdr);
    m_files = new QListWidget;
    m_files->setMinimumHeight(150);
    for (const QString& fpath : files) {
        auto* it = new QListWidgetItem(QFileInfo(fpath).fileName());
        it->setData(Qt::UserRole, fpath);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Checked);
        m_files->addItem(it);
    }
    v->addWidget(m_files);
    connect(all, &QPushButton::clicked, this, [this] { for (int i = 0; i < m_files->count(); ++i) m_files->item(i)->setCheckState(Qt::Checked); });
    connect(none, &QPushButton::clicked, this, [this] { for (int i = 0; i < m_files->count(); ++i) m_files->item(i)->setCheckState(Qt::Unchecked); });
    connect(add, &QPushButton::clicked, this, [this] {
        for (const QString& p : QFileDialog::getOpenFileNames(this, "Add files", m_src.folder, "Microscopy files (*.emd *.EMD *.dm3 *.DM3 *.dm4 *.DM4)")) {
            auto* it = new QListWidgetItem(QFileInfo(p).fileName());
            it->setData(Qt::UserRole, p);
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(Qt::Checked);
            m_files->addItem(it);
        }
    });
    auto* f = new QFormLayout;
    m_filter = new QLineEdit;
    m_filter->setPlaceholderText("all signals — or e.g.  HAADF, iDPC, DF4");
    f->addRow("Signals", m_filter);
    m_bImages = new QCheckBox("Images (HAADF, BF, DF, iDPC …)");
    m_bImages->setChecked(true);
    m_bDpc = new QCheckBox("DPC: magnitude, angle and colour-wheel panels");
    m_bDpc->setChecked(true);
    m_bMaps = new QCheckBox("EDX element maps saved by Velox");
    m_bMaps->setChecked(true);
    m_bSpectrum = new QCheckBox("EDX sum spectrum (with element markers)");
    m_bSpectrum->setChecked(true);
    m_bCombined = new QCheckBox("Also one combined figure per file");
    m_bSubdir = new QCheckBox("One sub-folder per file");
    m_bSubdir->setChecked(true);
    m_bCmap = new QComboBox;
    m_bCmap->addItems(Colormaps::names());
    auto* inc = new QGridLayout;
    inc->addWidget(m_bImages, 0, 0);
    inc->addWidget(m_bDpc, 0, 1);
    inc->addWidget(m_bMaps, 1, 0);
    inc->addWidget(m_bSpectrum, 1, 1);
    inc->addWidget(m_bCombined, 2, 0);
    inc->addWidget(m_bSubdir, 2, 1);
    f->addRow("Include", inc);
    f->addRow("Colour map (images)", m_bCmap);
    v->addLayout(f);
    buildCommon(top, true);
}

ExportDialog::~ExportDialog() {
    m_abort = true;
    m_watcher.waitForFinished();
}

void ExportDialog::buildCommon(QWidget* top, bool batch) {
    resize(batch ? 1100 : 1180, 860);
    m_opts = new ExportOptions;
    m_outDir = new QLineEdit(m_src.folder.isEmpty() ? QDir::homePath() : m_src.folder + (batch ? "/export" : ""));
    auto* browse = new QPushButton("…");
    browse->setFixedWidth(32);
    m_pattern = new QLineEdit(batch ? "{file} - {signal}" : m_src.baseName);
    m_pattern->setToolTip(batch ? "Placeholders: {file} {signal} {date}" : "Base file name (extension added per format)");
    auto* out = new QFormLayout;
    auto* od = new QHBoxLayout;
    od->addWidget(m_outDir);
    od->addWidget(browse);
    out->addRow("Output folder", od);
    out->addRow(batch ? "File names" : "File name", m_pattern);
    connect(browse, &QPushButton::clicked, this, [this] {
        QString d = QFileDialog::getExistingDirectory(this, "Output folder", m_outDir->text());
        if (!d.isEmpty()) m_outDir->setText(d);
    });
    m_preview = new QLabel;
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setMinimumSize(420, 320);
    m_preview->setStyleSheet(Theme::css("background:#161d26; border:1px solid #334052; border-radius:6px; color:#8a98ad;"));
    if (batch) m_preview->setText("Preview is shown for single exports.\nBatch export renders each file with the same settings.");
    m_sizeInfo = new QLabel;
    m_sizeInfo->setWordWrap(true);
    m_sizeInfo->setStyleSheet(Theme::css("color:#8a98ad;"));
    m_progress = new QProgressBar;
    m_progress->setValue(0);
    m_progress->setTextVisible(true);
    m_progress->setFormat("Ready");
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumHeight(130);
    m_go = new QPushButton(batch ? "Start batch export" : "Export");
    m_go->setDefault(true);
    m_go->setStyleSheet(Theme::css("background:#1f6f93; color:white; font-weight:600; padding:6px 18px;"));
    m_cancel = new QPushButton("Close");
    auto* left = new QWidget;
    auto* ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->addWidget(top);
    auto* optScroll = new QScrollArea;
    optScroll->setWidget(m_opts);
    optScroll->setWidgetResizable(true);
    optScroll->setFrameShape(QFrame::NoFrame);
    ll->addWidget(optScroll, 1);
    auto* right = new QWidget;
    auto* rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(new QLabel("<b>Preview</b>"));
    rl->addWidget(m_preview, 1);
    rl->addLayout(out);
    rl->addWidget(m_sizeInfo);
    rl->addWidget(m_progress);
    rl->addWidget(m_log);
    auto* btns = new QHBoxLayout;
    auto* openDir = new QPushButton("Open output folder");
    btns->addWidget(openDir);
    btns->addStretch();
    btns->addWidget(m_cancel);
    btns->addWidget(m_go);
    rl->addLayout(btns);
    auto* split = new QSplitter;
    split->addWidget(left);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    auto* l = new QVBoxLayout(this);
    l->addWidget(split);
    connect(m_opts, &ExportOptions::changed, this, &ExportDialog::updatePreview);
    connect(m_go, &QPushButton::clicked, this, [this] { m_batch ? runBatch() : runCurrent(); });
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        if (m_watcher.isRunning()) { m_abort = true; log("Cancelling…"); }
        else reject();
    });
    connect(openDir, &QPushButton::clicked, this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(m_outDir->text())); });
    connect(&m_watcher, &QFutureWatcher<void>::finished, this, [this] {
        m_go->setEnabled(true);
        m_cancel->setText("Close");
    });
}

void ExportDialog::log(const QString& s) { m_log->appendPlainText(s); }

void ExportDialog::reject() {
    // closing while an export runs: stop after the current file, then close (never destroy a running job)
    if (m_watcher.isRunning()) {
        m_abort = true;
        log("Cancelling — finishing the current file …");
        QApplication::setOverrideCursor(Qt::WaitCursor);
        m_watcher.waitForFinished();
        QApplication::restoreOverrideCursor();
    }
    QDialog::reject();
}

void ExportDialog::updatePreview() {
    if (m_batch) return;
    ExportSettings s = m_opts->settings();
    QList<Figure::Panel> panels = (m_scope && m_scope->currentIndex() == 1) ? m_src.allFile : m_src.current;
    if (m_scope && m_scope->currentIndex() == 2 && !m_src.allFile.isEmpty()) panels = {m_src.allFile.first()};
    if (panels.isEmpty()) {
        m_preview->setText(m_src.spectra.isEmpty() ? "Nothing to preview" : "Spectrum export (plot + CSV)");
        return;
    }
    QSizeF sz = Figure::size(panels, s.fig);
    double k = std::min(m_preview->width() / sz.width(), m_preview->height() / sz.height()) * 0.96;
    if (k <= 0) return;
    // render at preview size by scaling the painter (cheap even for large figures)
    QImage img(int(sz.width() * k), int(sz.height() * k), QImage::Format_ARGB32_Premultiplied);
    img.fill(Theme::canvas());
    {
        QPainter p(&img);
        p.scale(k, k);
        Figure::paint(p, panels, s.fig);
    }
    m_preview->setPixmap(QPixmap::fromImage(img));
    m_preview->setToolTip(QString("Output size: %1 × %2 px at 1×").arg(int(sz.width())).arg(int(sz.height())));
    // size of the raster output (PNG/JPEG/TIFF): big figures take a while and need a lot of memory
    const double sc = std::max(0.25, s.fig.rasterScale);
    const double w = sz.width() * sc, h = sz.height() * sc, mb = w * h * 4 / 1048576.0;
    const bool raster = s.figFormats.contains("png") || s.figFormats.contains("jpg") || s.figFormats.contains("tif");
    QString t = QString("Figure: %1 × %2 px%3").arg(int(w)).arg(int(h)).arg(raster ? QString(" (raster ×%1, ≈ %2 MB in memory)").arg(sc, 0, 'g', 3).arg(mb, 0, 'f', 0) : QString());
    if (raster && mb > 400) t += "  — very large: export will take a while (lower the raster scale or panel width if not needed)";
    m_sizeInfo->setText(t);
    m_sizeInfo->setStyleSheet(Theme::css(raster && mb > 400 ? "color:#ffb84d;" : "color:#8a98ad;"));
}

void ExportDialog::runCurrent() {
    if (m_watcher.isRunning()) return;
    const ExportSettings s = m_opts->settings();
    QDir().mkpath(m_outDir->text());
    const QString base = m_outDir->text() + "/" + Figure::safeName(m_pattern->text().isEmpty() ? "export" : m_pattern->text());
    // what will be written (same order as below), to size the progress bar
    struct Job {
        QString base;
        QList<Figure::Panel> panels;
        QList<ImagePtr> raw;
    };
    QList<Job> jobs;
    const int scope = m_scope ? m_scope->currentIndex() : 0;
    if (scope == 0) jobs << Job{base, m_src.current, m_src.rawCurrent};
    else if (scope == 1) jobs << Job{base, m_src.allFile, m_src.rawAll};
    else
        for (int i = 0; i < m_src.allFile.size(); ++i) {
            QList<ImagePtr> raw;
            if (i < m_src.rawAll.size()) raw << m_src.rawAll[i];
            jobs << Job{base + " - " + Figure::safeName(m_src.allFile[i].title), {m_src.allFile[i]}, raw};
        }
    int total = 0;
    for (const Job& j : jobs) {
        if (!j.panels.isEmpty()) total += s.figFormats.size();
        for (const auto& r : j.raw) total += r ? rawOutputs(s) : 0;
    }
    const auto spectra = m_src.spectra;
    const auto markers = m_src.markers;
    for (const auto& sp : spectra) if (sp) total += int(s.spectrumCsv) + (s.spectrumPlot ? int(s.figFormats.size()) : 0);
    if (total == 0) { log("Nothing selected to export."); return; }

    m_abort = false;
    m_go->setEnabled(false);
    m_cancel->setText("Cancel");
    m_progress->setRange(0, total);
    m_progress->setValue(0);
    m_progress->setFormat(QString("0 / %1").arg(total));
    log(QString("Exporting %1 file(s) …").arg(total));
    auto counter = std::make_shared<std::atomic<int>>(0);
    Progress pr;
    pr.abort = [this] { return m_abort.load(); };
    pr.begin = [this, counter, total](const QString& name) {
        const int k = (*counter)++;
        QMetaObject::invokeMethod(this, [this, k, total, name] {
            m_progress->setRange(0, total);
            m_progress->setValue(k);
            m_progress->setFormat(QString("%1 / %2 — writing %3 …").arg(k + 1).arg(total).arg(name));
        });
    };
    m_watcher.setFuture(QtConcurrent::run([=, this]() {
        QStringList errors, written;
        for (const Job& j : jobs) {
            if (m_abort) break;
            if (!j.panels.isEmpty() || !j.raw.isEmpty()) written += writeAll(j.base, j.panels, j.raw, s, &errors, pr);
        }
        for (const auto& sp : spectra)
            if (sp && !m_abort) written += writeSpectrum(base + " - " + Figure::safeName(sp->title), *sp, markers, s, &errors, pr);
        const bool cancelled = m_abort.load();
        QMetaObject::invokeMethod(this, [this, written, errors, cancelled, total] {
            for (const QString& w : written) log("✔ " + w);
            for (const QString& e : errors) log("✖ " + e);
            log(QString("%1: %2 file(s) written%3.").arg(cancelled ? "Cancelled" : "Done").arg(written.size())
                    .arg(errors.isEmpty() ? "" : QString(", %1 error(s)").arg(errors.size())));
            m_progress->setRange(0, total);
            m_progress->setValue(cancelled ? int(written.size()) : total);
            m_progress->setFormat(cancelled ? QString("Cancelled — %1 file(s) written").arg(written.size()) : QString("Done — %1 file(s)").arg(written.size()));
        });
    }));
}

void ExportDialog::runBatch() {
    QStringList files;
    for (int i = 0; i < m_files->count(); ++i)
        if (m_files->item(i)->checkState() == Qt::Checked) files << m_files->item(i)->data(Qt::UserRole).toString();
    if (files.isEmpty()) { log("No files selected."); return; }
    ExportSettings s = m_opts->settings();
    const QString outDir = m_outDir->text(), pattern = m_pattern->text().isEmpty() ? "{file} - {signal}" : m_pattern->text();
    QStringList filters;
    for (const QString& t : m_filter->text().split(',', Qt::SkipEmptyParts)) filters << t.trimmed();
    const bool incImages = m_bImages->isChecked(), incDpc = m_bDpc->isChecked(), incMaps = m_bMaps->isChecked(), incSpec = m_bSpectrum->isChecked(),
               combined = m_bCombined->isChecked(), subdir = m_bSubdir->isChecked();
    const int cmap = m_bCmap->currentIndex();
    const int rdbu = Colormaps::indexOf("RdBu (diverging)");
    m_abort = false;
    m_go->setEnabled(false);
    m_cancel->setText("Cancel");
    m_progress->setRange(0, files.size());
    m_progress->setValue(0);
    log(QString("Batch export of %1 file(s) → %2").arg(files.size()).arg(outDir));
    auto post = [this](const QString& msg, int prog) {
        QMetaObject::invokeMethod(this, [this, msg, prog] {
            if (!msg.isEmpty()) log(msg);
            if (prog >= 0) m_progress->setValue(prog);
        });
    };
    m_watcher.setFuture(QtConcurrent::run([=, this]() {
        int done = 0, nWritten = 0, nErr = 0;
        for (const QString& path : files) {
            if (m_abort) { post("Cancelled.", -1); break; }
            const QString fname = QFileInfo(path).completeBaseName();
            QString err;
            QString dir = subdir ? outDir + "/" + Figure::safeName(fname) : outDir;
            auto nameFor = [&](const QString& signal) {
                QString n = pattern;
                n.replace("{file}", fname).replace("{signal}", signal).replace("{date}", QDate::currentDate().toString("yyyy-MM-dd"));
                return dir + "/" + Figure::safeName(n);
            };
            if (GatanDM::isDmFile(path)) {  // Gatan DigitalMicrograph: plain images (+ spectra)
                auto dm = GatanDM::open(path, &err);
                if (!dm) { post("✖ " + fname + ": " + err, ++done); ++nErr; continue; }
                QDir().mkpath(dir);
                QStringList errors;
                QList<Figure::Panel> all;
                for (const auto& img : dm->images) {
                    if (m_abort || !incImages) break;
                    if (!filters.isEmpty()) {
                        bool match = false;
                        for (const QString& f : filters) match |= img->title.contains(f, Qt::CaseInsensitive);
                        if (!match) continue;
                    }
                    auto propOf = [&](const QString& k) { for (auto& [a, b] : img->properties) if (a == k) return b; return QString(); };
                    DisplayParams d;
                    d.colormap = cmap;
                    auto lv = Proc::autoLevels(*img, 0.1, 99.9);
                    d.vmin = lv.first;
                    d.vmax = lv.second;
                    Figure::Panel p;
                    p.image = img->isComplex() ? Proc::colorWheel(*img, 0) : Render::toQImage(*img, d);
                    p.scaleX = img->scaleX;
                    p.reciprocal = img->reciprocal;
                    p.title = img->title;
                    p.cb = {Figure::ColorBar::Lut, d.colormap, d.vmin, d.vmax, "Intensity"};
                    p.dataBar = QStringList{img->title, propOf("High tension"), propOf("Magnification (indicated)"), propOf("Acquired")}
                                    .filter(QRegularExpression(".+")).join("   ·   ");
                    nWritten += writeAll(nameFor(Figure::safeName(img->title)), {p}, {img}, s, &errors).size();
                    all << p;
                }
                if (combined && all.size() > 1) nWritten += writeAll(nameFor("all panels"), all, {}, s, &errors).size();
                if (incSpec)
                    for (const auto& sp : dm->spectra) nWritten += writeSpectrum(nameFor(Figure::safeName(sp->title)), *sp, {}, s, &errors).size();
                nErr += errors.size();
                post(QString("%1 %2  (%3 error%4)").arg(errors.isEmpty() ? "✔" : "⚠").arg(fname).arg(errors.size()).arg(errors.size() == 1 ? "" : "s"), ++done);
                for (const QString& e : errors) post("   ✖ " + e, -1);
                continue;
            }
            auto emd = VeloxEmd::open(path, &err);
            if (!emd) { post("✖ " + fname + ": " + err, ++done); ++nErr; continue; }
            QDir().mkpath(dir);
            QList<Figure::Panel> all;
            QList<ImagePtr> allRaw;
            QStringList errors;
            QStringList mapEls = emd->savedMapElements();
            const auto& sigs = emd->signalList();
            for (int i = 0; i < int(sigs.size()) && !m_abort; ++i) {
                const auto& sg = sigs[size_t(i)];
                if (sg.kind != VeloxEmd::Signal::Image) continue;
                bool isMap = mapEls.contains(sg.title);
                if (isMap ? !incMaps : !incImages) continue;
                if (!filters.isEmpty()) {
                    bool match = false;
                    for (const QString& f : filters) match |= sg.title.compare(f, Qt::CaseInsensitive) == 0 || sg.title.contains(f, Qt::CaseInsensitive);
                    if (!match) continue;
                }
                ImagePtr img = emd->loadImage(i, (sg.frames > 1 && sg.frames <= 100) ? -1 : 0);
                if (!img) continue;
                auto propOf = [&](const QString& k) { for (auto& [a, b] : img->properties) if (a == k) return b; return QString(); };
                QString dataBar = QStringList{img->title, propOf("High tension"), propOf("Magnification"), propOf("Field of view"), propOf("Acquisition start")}.filter(QRegularExpression(".+")).join("   ·   ");
                if (img->isComplex()) {
                    // colour-wheel DPC image (+ optional analysis panels)
                    Figure::Panel p;
                    p.image = Proc::colorWheel(*img, 0);
                    p.scaleX = img->scaleX;
                    p.title = img->title;
                    p.cb.kind = Figure::ColorBar::Wheel;
                    p.cb.label = "hue = direction\nbrightness = |DPC|";
                    p.inset = true;
                    p.dataBar = dataBar;
                    QList<Figure::Panel> set{p};
                    QList<ImagePtr> raw;
                    if (incDpc) {
                        auto f = Dpc::compute(*img, 0, false);
                        DisplayParams dm;
                        dm.colormap = Colormaps::indexOf("Inferno");
                        auto lv = Proc::autoLevels(*f.mag, 0.1, 99.9);
                        dm.vmin = lv.first;
                        dm.vmax = lv.second;
                        Figure::Panel pm;
                        pm.image = Render::toQImage(*f.mag, dm);
                        pm.scaleX = img->scaleX;
                        pm.title = img->title + " — magnitude";
                        pm.cb = {Figure::ColorBar::Lut, dm.colormap, dm.vmin, dm.vmax, "|DPC| (a.u.)"};
                        pm.dataBar = dataBar;
                        DisplayParams da;
                        da.colormap = Colormaps::indexOf("HSV (cyclic)");
                        da.vmin = -180;
                        da.vmax = 180;
                        Figure::Panel pa;
                        pa.image = Render::toQImage(*f.angle, da);
                        pa.scaleX = img->scaleX;
                        pa.title = img->title + " — angle";
                        pa.cb.kind = Figure::ColorBar::Cyclic;
                        pa.cb.label = "Direction (°)";
                        pa.dataBar = dataBar;
                        set = {pm, pa, p};
                        raw = {f.mag, f.angle};
                    }
                    auto w = writeAll(nameFor(Figure::safeName(img->title)), set, raw, s, &errors);
                    nWritten += w.size();
                    all += set;
                    allRaw += raw;
                    continue;
                }
                DisplayParams d;
                bool diverging = img->title.contains("iDPC", Qt::CaseInsensitive) || img->title.contains("dDPC", Qt::CaseInsensitive) ||
                                 img->title == "A-C" || img->title == "B-D" || img->title.contains(" - ");
                d.colormap = diverging && cmap == 0 ? rdbu : cmap;
                auto lv = Proc::autoLevels(*img, isMap ? 0.5 : 0.1, isMap ? 99.7 : 99.9);
                d.vmin = lv.first;
                d.vmax = lv.second;
                Figure::Panel p;
                p.image = Render::toQImage(*img, d);
                p.scaleX = img->scaleX;
                p.reciprocal = img->reciprocal;
                p.title = img->title;
                p.cb = {Figure::ColorBar::Lut, d.colormap, d.vmin, d.vmax, isMap ? "Counts" : "Intensity"};
                p.dataBar = dataBar;
                auto w = writeAll(nameFor(Figure::safeName(img->title)), {p}, {img}, s, &errors);
                nWritten += w.size();
                all << p;
                allRaw << img;
            }
            if (combined && all.size() > 1) nWritten += writeAll(nameFor("all panels"), all, {}, s, &errors).size();
            if (incSpec && !m_abort)
                if (auto sp = emd->sumOfSpectra()) {
                    sp->source = fname;
                    QList<Figure::SpectrumMarker> mk;
                    int k = 0;
                    for (const QString& e : mapEls) {
                        int z = Xray::zOf(e);
                        QColor c = Xray::colorFor(k++);
                        for (auto& l : Xray::lines(z, 0.1))
                            if (l.energy > 0.1 && l.energy < 20) mk << Figure::SpectrumMarker{l.energy, e + "-" + Xray::pretty(l.name), c};
                    }
                    nWritten += writeSpectrum(nameFor("EDX sum spectrum"), *sp, mk, s, &errors).size();
                }
            nErr += errors.size();
            post(QString("%1 %2  (%3 error%4)").arg(errors.isEmpty() ? "✔" : "⚠").arg(fname).arg(errors.size()).arg(errors.size() == 1 ? "" : "s"), ++done);
            for (const QString& e : errors) post("   ✖ " + e, -1);
        }
        post(QString("Batch finished: %1 file(s) written, %2 error(s).").arg(nWritten).arg(nErr), -1);
    }));
}
