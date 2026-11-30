#include "ParticleTab.h"
#include "Theme.h"
#include "ImageView.h"
#include "core/Processing.h"
#include "io/GatanDM.h"
#include "io/VeloxEmd.h"
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextStream>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <map>
#include <algorithm>
#include <cmath>
#include <tiffio.h>
#ifdef BV_HAVE_SVG
#include <QSvgGenerator>
#endif

namespace {
constexpr double kPi = 3.14159265358979323846;
const QStringList kSizeCols = {"Equivalent circle diameter", "Mean of major/minor axes", "Major axis (length)", "Minor axis (width)"};
const QStringList kUnits = {"nm", "µm", "Å"};
const double kUnitF[] = {1.0, 1e-3, 10.0};

QString num(double v, int prec = 4) {
    if (!std::isfinite(v)) return "–";
    return QString::number(v, 'g', prec);
}

QDoubleSpinBox* dspin(double lo, double hi, double step, int dec, const QString& tip = {}) {
    auto* s = new QDoubleSpinBox;
    s->setRange(lo, hi);
    s->setSingleStep(step);
    s->setDecimals(dec);
    s->setKeyboardTracking(false);
    s->setToolTip(tip);
    return s;
}
QSpinBox* ispin(int lo, int hi, const QString& tip = {}) {
    auto* s = new QSpinBox;
    s->setRange(lo, hi);
    s->setKeyboardTracking(false);
    s->setToolTip(tip);
    return s;
}
QComboBox* combo(const QStringList& items, const QString& tip = {}) {
    auto* c = new QComboBox;
    c->addItems(items);
    c->setToolTip(tip);
    return c;
}
QCheckBox* check(const QString& t, const QString& tip = {}) {
    auto* c = new QCheckBox(t);
    c->setToolTip(tip);
    return c;
}

// Single-channel TIFF (8/16/32-bit int or float) through libtiff; QImage handles the rest.
ImagePtr readTiff(const QString& path) {
    TIFFSetWarningHandler(nullptr);
    TIFF* t = TIFFOpen(QFile::encodeName(path).constData(), "r");
    if (!t) return nullptr;
    uint32_t w = 0, h = 0;
    uint16_t bps = 0, spp = 1, fmt = SAMPLEFORMAT_UINT;
    TIFFGetField(t, TIFFTAG_IMAGEWIDTH, &w);
    TIFFGetField(t, TIFFTAG_IMAGELENGTH, &h);
    TIFFGetFieldDefaulted(t, TIFFTAG_BITSPERSAMPLE, &bps);
    TIFFGetFieldDefaulted(t, TIFFTAG_SAMPLESPERPIXEL, &spp);
    TIFFGetFieldDefaulted(t, TIFFTAG_SAMPLEFORMAT, &fmt);
    if (spp != 1 || TIFFIsTiled(t) || !(bps == 8 || bps == 16 || bps == 32) || !w || !h) { TIFFClose(t); return nullptr; }
    auto img = std::make_shared<ImageData>();
    img->width = int(w);
    img->height = int(h);
    img->px.resize(size_t(w) * h);
    std::vector<uint8_t> line(size_t(TIFFScanlineSize(t)));
    for (uint32_t y = 0; y < h; ++y) {
        if (TIFFReadScanline(t, line.data(), y) < 0) { TIFFClose(t); return nullptr; }
        float* o = &img->px[size_t(y) * w];
        for (uint32_t x = 0; x < w; ++x) {
            if (bps == 8) o[x] = fmt == SAMPLEFORMAT_INT ? float(reinterpret_cast<int8_t*>(line.data())[x]) : float(line[x]);
            else if (bps == 16) o[x] = fmt == SAMPLEFORMAT_INT ? float(reinterpret_cast<int16_t*>(line.data())[x]) : float(reinterpret_cast<uint16_t*>(line.data())[x]);
            else if (fmt == SAMPLEFORMAT_IEEEFP) o[x] = reinterpret_cast<float*>(line.data())[x];
            else if (fmt == SAMPLEFORMAT_INT) o[x] = float(reinterpret_cast<int32_t*>(line.data())[x]);
            else o[x] = float(reinterpret_cast<uint32_t*>(line.data())[x]);
        }
    }
    TIFFClose(t);
    return img;
}
}  // namespace

// =============================================================================================
//  Histogram figure
// =============================================================================================
ParticleHist::ParticleHist(QWidget* parent) : QWidget(parent) {
    setMinimumSize(320, 240);
    if (!QFontDatabase::families().contains(m_s.font)) m_s.font = QApplication::font().family();
}

void ParticleHist::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Theme::canvas());
    const double s = std::min(width() / 640.0, height() / 480.0);
    p.translate((width() - 640 * s) / 2, (height() - 480 * s) / 2);
    p.scale(s, s);
    paintFigure(p);
}

void ParticleHist::paintFigure(QPainter& p) const {
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.fillRect(QRectF(0, 0, 640, 480), Qt::white);
    QFont f(m_s.font);
    f.setPixelSize(std::max(6, int(std::lround(m_s.size * 100.0 / 72.0))));
    QFont fl = f;
    fl.setBold(m_s.bold);
    QFont ft = f;
    ft.setPixelSize(std::max(6, int(std::lround(f.pixelSize() * 0.86))));
    const QFontMetricsF fm(f), fmt(ft);
    const double lw = m_s.lineWidth;
    std::vector<double> d;
    for (double v : m_d.d) if (v > 0 && std::isfinite(v)) d.push_back(v);
    if (d.size() < 2) {
        p.setFont(fl);
        p.setPen(QColor(90, 90, 90));
        p.drawText(QRectF(0, 0, 640, 480), Qt::AlignCenter, d.empty() ? m_d.empty : "Only one object measured");
        return;
    }
    std::sort(d.begin(), d.end());
    const double n = double(d.size());
    const bool lg = m_d.logX;
    auto tx = [&](double v) { return lg ? std::log10(v) : v; };
    // bins
    double lo = tx(d.front()), hi = tx(d.back());
    if (!(hi > lo)) { lo -= 0.5; hi += 0.5; }
    int nb = 20;
    double bw = (hi - lo) / nb;
    if (m_d.binMode == 1) nb = std::clamp(int(m_d.binValue), 1, 500), bw = (hi - lo) / nb;
    else if (m_d.binMode == 2 && !lg && m_d.binValue > 0) {
        bw = m_d.binValue;
        lo = std::floor(lo / bw) * bw;
        nb = std::clamp(int(std::ceil((hi - lo) / bw - 1e-9)), 1, 1000);
    } else if (m_d.binMode == 0) {
        std::vector<double> t(d.size());
        for (size_t i = 0; i < d.size(); ++i) t[i] = tx(d[i]);
        const double q1 = t[size_t(0.25 * (n - 1))], q3 = t[size_t(0.75 * (n - 1))];
        const double fd = 2 * (q3 - q1) / std::cbrt(n);
        nb = fd > 0 ? std::clamp(int(std::ceil((hi - lo) / fd)), 5, 100) : 10;
        bw = (hi - lo) / nb;
    }
    std::vector<double> cnt(size_t(nb), 0.0);
    for (double v : d) cnt[size_t(std::clamp(int((tx(v) - lo) / bw), 0, nb - 1))] += 1;
    const double yk = m_d.percent ? 100.0 / n : 1.0;
    double ymax = 0;
    for (double c : cnt) ymax = std::max(ymax, c * yk);
    // fitted curve (expected count per bin)
    std::vector<QPointF> curve;
    if (m_d.fit && m_d.haveFit && m_d.lnSigma > 0) {
        for (int k = 0; k <= 300; ++k) {
            const double t = lo + (hi - lo) * k / 300.0;
            const double x = lg ? std::pow(10, t) : t;
            if (x <= 0) continue;
            const double z = (std::log(x) - m_d.lnMu) / m_d.lnSigma;
            const double pdf = std::exp(-0.5 * z * z) / (x * m_d.lnSigma * std::sqrt(2 * kPi));
            const double binW = lg ? x * std::log(10.0) * bw : bw;  // dN/dx × bin width in x
            const double y = n * pdf * binW * yk;
            curve.push_back({t, y});
            ymax = std::max(ymax, y);
        }
    }
    ymax *= 1.08;
    if (ymax <= 0) ymax = 1;
    // nice ticks
    auto nice = [](double range, int target) {
        const double raw = range / target, mag = std::pow(10, std::floor(std::log10(raw))), r = raw / mag;
        return (r < 1.5 ? 1 : r < 3 ? 2 : r < 7 ? 5 : 10) * mag;
    };
    const double ystep = nice(ymax, 5);
    // layout
    const QString yLabel = m_d.percent ? "Frequency (%)" : "Count";
    const double yTickW = fmt.horizontalAdvance(QString::number(std::floor(ymax / ystep) * ystep));
    const QRectF plot(28 + fm.height() + yTickW, 18, 640 - (28 + fm.height() + yTickW) - 20, 480 - 18 - (26 + fm.height() + fmt.height()));
    auto X = [&](double t) { return plot.left() + (t - lo) / (hi - lo) * plot.width(); };
    auto Y = [&](double y) { return plot.bottom() - y / ymax * plot.height(); };
    // bars
    p.setPen(QPen(QColor(0x2a, 0x4d, 0x74), std::max(0.6, lw * 0.5)));
    p.setBrush(QColor(0x4c, 0x78, 0xa8, 200));
    for (int k = 0; k < nb; ++k)
        if (cnt[size_t(k)] > 0) p.drawRect(QRectF(QPointF(X(lo + k * bw), Y(cnt[size_t(k)] * yk)), QPointF(X(lo + (k + 1) * bw), Y(0))));
    p.setBrush(Qt::NoBrush);
    if (!curve.empty()) {
        QPainterPath path;
        for (size_t i = 0; i < curve.size(); ++i) {
            const QPointF q(X(curve[i].x()), Y(curve[i].y()));
            i ? path.lineTo(q) : path.moveTo(q);
        }
        p.setPen(QPen(QColor(0xd6, 0x27, 0x28), lw));
        p.drawPath(path);
    }
    if (m_d.lines) {
        double mean = 0;
        for (double v : d) mean += v;
        mean /= n;
        const double med = d.size() % 2 ? d[d.size() / 2] : 0.5 * (d[d.size() / 2 - 1] + d[d.size() / 2]);
        p.setPen(QPen(QColor(20, 20, 20), lw));
        p.drawLine(QPointF(X(tx(mean)), plot.top()), QPointF(X(tx(mean)), plot.bottom()));
        QPen dp(QColor(20, 20, 20), lw, Qt::DashLine);
        p.setPen(dp);
        p.drawLine(QPointF(X(tx(med)), plot.top()), QPointF(X(tx(med)), plot.bottom()));
    }
    // axes
    p.setPen(QPen(Qt::black, std::max(0.8, lw * 0.6)));
    p.drawRect(plot);
    p.setFont(ft);
    for (double y = 0; y <= ymax + 1e-9; y += ystep) {
        const double yy = Y(y);
        p.drawLine(QPointF(plot.left() - 5, yy), QPointF(plot.left(), yy));
        p.drawText(QRectF(plot.left() - 8 - yTickW - 4, yy - fmt.height() / 2, yTickW + 2, fmt.height()), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(y, 'g', 6));
    }
    if (lg) {
        for (int e = int(std::floor(lo)); e <= int(std::ceil(hi)); ++e)
            for (int m = 1; m <= 9; ++m) {
                const double t = e + std::log10(double(m));
                if (t < lo - 1e-9 || t > hi + 1e-9) continue;
                const double xx = X(t);
                p.drawLine(QPointF(xx, plot.bottom()), QPointF(xx, plot.bottom() + (m == 1 ? 6 : 3)));
                if (m == 1 || ((hi - lo) < 1.2 && (m == 2 || m == 5)))
                    p.drawText(QRectF(xx - 40, plot.bottom() + 7, 80, fmt.height()), Qt::AlignHCenter | Qt::AlignTop, QString::number(std::pow(10, t), 'g', 4));
            }
    } else {
        const double xs = nice(hi - lo, 6);
        for (double x = std::ceil(lo / xs) * xs; x <= hi + 1e-9 * xs; x += xs) {
            const double xx = X(x);
            p.drawLine(QPointF(xx, plot.bottom()), QPointF(xx, plot.bottom() + 5));
            p.drawText(QRectF(xx - 40, plot.bottom() + 7, 80, fmt.height()), Qt::AlignHCenter | Qt::AlignTop, QString::number(x, 'g', 6));
        }
    }
    p.setFont(fl);
    p.drawText(QRectF(plot.left(), 480 - fm.height() - 6, plot.width(), fm.height()), Qt::AlignCenter, m_d.xLabel + " (" + m_d.unit + ")");
    p.save();
    p.translate(8 + fm.height() / 2, plot.center().y());
    p.rotate(-90);
    p.drawText(QRectF(-plot.height() / 2, -fm.height() / 2, plot.height(), fm.height()), Qt::AlignCenter, yLabel);
    p.restore();
    // statistics box
    if (m_d.statsBox && !m_d.stats.isEmpty()) {
        double bwid = 0;
        for (const QString& s : m_d.stats) bwid = std::max(bwid, fmt.horizontalAdvance(s));
        const QRectF box(plot.right() - bwid - 22, plot.top() + 8, bwid + 14, m_d.stats.size() * fmt.height() + 10);
        p.setPen(QPen(QColor(120, 120, 120), 0.8));
        p.setBrush(QColor(255, 255, 255, 225));
        p.drawRoundedRect(box, 4, 4);
        p.setPen(Qt::black);
        p.setFont(ft);
        for (int i = 0; i < m_d.stats.size(); ++i)
            p.drawText(QRectF(box.left() + 7, box.top() + 5 + i * fmt.height(), bwid + 2, fmt.height()), Qt::AlignLeft | Qt::AlignVCenter, m_d.stats[i]);
    }
}

bool ParticleHist::exportTo(const QString& path, QString* err) const {
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == "pdf") {
        QPdfWriter w(path);
        w.setResolution(300);
        w.setPageSize(QPageSize(QSizeF(6.4, 4.8), QPageSize::Inch));
        w.setPageMargins(QMarginsF(0, 0, 0, 0));
        QPainter p(&w);
        p.scale(3.0, 3.0);
        paintFigure(p);
        return true;
    }
#ifdef BV_HAVE_SVG
    if (ext == "svg") {
        QSvgGenerator g;
        g.setFileName(path);
        g.setSize(QSize(640, 480));
        g.setViewBox(QRect(0, 0, 640, 480));
        g.setResolution(100);
        QPainter p(&g);
        paintFigure(p);
        return true;
    }
#endif
    QImage im(1920, 1440, QImage::Format_ARGB32);
    im.setDotsPerMeterX(11811);
    im.setDotsPerMeterY(11811);
    QPainter p(&im);
    p.scale(3.0, 3.0);
    paintFigure(p);
    p.end();
    if (!im.save(path)) { if (err) *err = "Could not write " + path; return false; }
    return true;
}

// =============================================================================================
//  Workspace
// =============================================================================================
ImagePtr ParticleTab::loadImageFile(const QString& path, QString* err) {
    const QString ext = QFileInfo(path).suffix().toLower();
    if (GatanDM::isDmFile(path)) {
        auto dm = GatanDM::open(path, err);
        if (!dm || dm->images.isEmpty()) return nullptr;
        return dm->images.first();
    }
    if (ext == "emd") {
        auto emd = VeloxEmd::open(path, err);
        if (!emd) return nullptr;
        for (int i = 0; i < int(emd->signalList().size()); ++i)
            if (emd->signalList()[size_t(i)].kind == VeloxEmd::Signal::Image)
                if (auto im = emd->loadImage(i, 0)) return im;
        if (err) *err = "No image in this file";
        return nullptr;
    }
    ImagePtr img;
    if (ext == "tif" || ext == "tiff") img = readTiff(path);
    if (!img) {
        QImage q(path);
        if (q.isNull()) { if (err) *err = "Cannot read " + QFileInfo(path).fileName(); return nullptr; }
        img = std::make_shared<ImageData>();
        img->width = q.width();
        img->height = q.height();
        img->px.resize(img->count());
        if (q.format() == QImage::Format_Grayscale16) {
            for (int y = 0; y < q.height(); ++y) {
                auto* s = reinterpret_cast<const quint16*>(q.constScanLine(y));
                for (int x = 0; x < q.width(); ++x) img->px[size_t(y) * q.width() + x] = s[x];
            }
        } else {
            q = q.convertToFormat(QImage::Format_RGB32);
            for (int y = 0; y < q.height(); ++y) {
                auto* s = reinterpret_cast<const QRgb*>(q.constScanLine(y));
                for (int x = 0; x < q.width(); ++x)  // same luminance weights as BubbleScope
                    img->px[size_t(y) * q.width() + x] = float(0.2125 * qRed(s[x]) + 0.7154 * qGreen(s[x]) + 0.0721 * qBlue(s[x]));
            }
        }
    }
    img->title = QFileInfo(path).completeBaseName();
    img->source = QFileInfo(path).fileName();
    img->properties << qMakePair(QString("File"), QFileInfo(path).fileName()) << qMakePair(QString("Calibration"), QString("none (measure the scale bar)"));
    return img;
}

ParticleTab::ParticleTab(ImagePtr img, QWidget* parent) : QWidget(parent), m_img(std::move(img)) {
    m_pix = std::make_shared<const std::vector<float>>(m_img->px);
    if (m_img->calibrated() && !m_img->reciprocal) {
        m_nmPx = m_img->scaleX * 1e9;
        m_calSource = "from the file";
    } else {
        m_nmPx = 1.0;
        m_calSource = "not calibrated — measure the scale bar";
    }
    const auto lv = Proc::autoLevels(*m_img, 0.1, 99.9);
    m_disp.vmin = lv.first;
    m_disp.vmax = lv.second;
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(60);
    connect(&m_debounce, &QTimer::timeout, this, &ParticleTab::startRun);
    connect(&m_watch, &QFutureWatcher<Part::Seg>::finished, this, [this] {
        Part::Seg s = m_watch.result();
        if (m_pending) { m_pending = false; startRun(); }
        else applySeg(std::move(s));
    });
    loadSettings();
    buildUi();
    rebuildMask();
    loadWidgets();
    refreshResults();
    updateHint();
}

ParticleTab::~ParticleTab() {
    m_watch.waitForFinished();
}

QList<ImageView*> ParticleTab::views() const { return {m_view}; }

ImagePtr ParticleTab::selectedImage() const {
    if (m_base == 1 && m_sigImg) return m_sigImg;
    if (m_base == 2 && m_binImg) return m_binImg;
    return m_img;
}
DisplayParams ParticleTab::selectedDisplay() const { return m_base == 1 && m_sigImg ? m_dispSig : m_base == 2 && m_binImg ? m_dispBin : m_disp; }
void ParticleTab::setSelectedDisplay(const DisplayParams& d) {
    (m_base == 1 && m_sigImg ? m_dispSig : m_base == 2 && m_binImg ? m_dispBin : m_disp) = d;
    m_view->setDisplay(d);
}

QList<QPair<QString, QString>> ParticleTab::properties() const {
    QList<QPair<QString, QString>> p = m_img->properties;
    p.prepend({"Analysis", Part::modeNames()[int(m_p.mode)] + QString(" — %1 objects").arg(m_objs.size())});
    p.insert(1, {"Scale", QString("%1 nm/px (%2)").arg(m_nmPx, 0, 'g', 6).arg(m_calSource)});
    return p;
}

// ---------------------------------------------------------------------------------------------
//  UI
// ---------------------------------------------------------------------------------------------
void ParticleTab::buildUi() {
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto* split = new QSplitter(Qt::Horizontal);
    lay->addWidget(split);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(buildControls());
    scroll->setMinimumWidth(400);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    split->addWidget(scroll);

    auto* mid = new QWidget;
    auto* ml = new QVBoxLayout(mid);
    ml->setContentsMargins(0, 0, 0, 0);
    ml->setSpacing(0);
    m_banner = new QLabel;
    m_banner->setWordWrap(true);
    m_banner->setStyleSheet(Theme::css("QLabel{background:#3a3210;color:#ffe680;padding:4px 8px;}"));
    ml->addWidget(m_banner);
    {   // always-visible tuning bar: what is shown + the threshold offset of the active mode + Run
        auto* bar = new QWidget;
        bar->setObjectName("tuneBar");
        auto* bl = new QHBoxLayout(bar);
        bl->setContentsMargins(8, 4, 8, 4);
        bl->setSpacing(6);
        bl->addWidget(new QLabel("Show"));
        m_show = combo({"Original image", "Processed signal", "Binary mask / boundaries"}, "Processed signal / binary mask: watch them while moving the offset");
        bl->addWidget(m_show);
        bl->addSpacing(14);
        m_qOffLbl = new QLabel("Threshold offset (σ)");
        bl->addWidget(m_qOffLbl);
        m_qSlider = new QSlider(Qt::Horizontal);
        m_qSlider->setRange(-300, 300);
        m_qSlider->setMinimumWidth(160);
        bl->addWidget(m_qSlider, 1);
        m_qOff = dspin(-10, 10, 0.05, 3, "Same control as Offset (σ) in section 4 of the panel.\nBubbles / precipitates: higher = stricter = fewer, smaller objects.\nGrains: lower = more boundary.");
        bl->addWidget(m_qOff);
        auto* runQ = new QPushButton("Run (Ctrl+R)");
        bl->addWidget(runQ);
        ml->addWidget(bar);
        connect(runQ, &QPushButton::clicked, this, [this] { m_tuning = true; startRun(); });
        connect(m_show, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i) { m_base = i; refreshDisplay(); emit selectionChanged(); });
        auto active = [this] { return m_p.mode == Part::Mode::Grains ? m_gOff : m_off; };
        connect(m_qOff, &QDoubleSpinBox::valueChanged, this, [this, active](double v) {
            { QSignalBlocker b(m_qSlider); m_qSlider->setValue(int(std::lround(v * 100))); }
            if (std::abs(active()->value() - v) > 1e-9) active()->setValue(v);
        });
        connect(m_qSlider, &QSlider::valueChanged, this, [this](int k) { m_qOff->setValue(k / 100.0); });
        for (QDoubleSpinBox* src : {m_off, m_gOff})
            connect(src, &QDoubleSpinBox::valueChanged, this, [this, src, active](double v) { if (src == active()) { QSignalBlocker b(m_qOff); m_qOff->setValue(v); QSignalBlocker b2(m_qSlider); m_qSlider->setValue(int(std::lround(v * 100))); } });
        connect(m_offStep, &QDoubleSpinBox::valueChanged, m_qOff, &QDoubleSpinBox::setSingleStep);
        m_qOff->setSingleStep(m_offStep->value());
    }
    m_view = new ImageView;
    m_view->setOfferSaed(false);
    m_view->setImage(m_img, m_disp);
    m_view->setOverlay([this](QPainter& p, const QTransform& T, const QRectF& vis) { drawOverlay(p, T, vis); });
    ml->addWidget(m_view, 1);
    split->addWidget(mid);
    split->addWidget(buildResults());
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setStretchFactor(2, 0);
    split->setSizes({410, 860, 520});

    connect(m_view, &ImageView::clicked, this, &ParticleTab::onClick);
    connect(m_view, &ImageView::cursorInfo, this, &ParticleTab::cursorInfo);
    connect(m_view, &ImageView::activated, this, &ParticleTab::selectionChanged);
    connect(m_view, &ImageView::roiCommitted, this, [this](const QRect& r) {
        if (m_view->tool() != ImageView::Rect || r.width() < 3 || r.height() < 3) return;
        m_rect = r;
        m_poly.clear();
        rebuildMask();
        paramChanged();
    });
    auto* sc = new QShortcut(QKeySequence::Undo, this);
    sc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(sc, &QShortcut::activated, this, &ParticleTab::undo);
    auto* sr = new QShortcut(QKeySequence("Ctrl+R"), this);
    sr->setContext(Qt::WidgetWithChildrenShortcut);
    connect(sr, &QShortcut::activated, this, [this] { m_tuning = true; startRun(); });
    auto* esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    esc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QShortcut::activated, this, [this] { m_tools->button(0)->setChecked(true); setPick(PickNone); m_view->setTool(ImageView::Pan); });
}

QWidget* ParticleTab::buildControls() {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(6);
    m_hint = new QLabel;
    m_hint->setWordWrap(true);
    m_hint->setStyleSheet(Theme::css("QLabel{background:#173a5e;color:#d8ecff;border-radius:4px;padding:6px;}"));
    v->addWidget(m_hint);

    auto form = [](QGroupBox* g) {
        auto* f = new QFormLayout(g);
        f->setContentsMargins(6, 4, 6, 6);
        f->setHorizontalSpacing(8);
        f->setVerticalSpacing(4);
        f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        return f;
    };
    auto changed = [this] { paramChanged(); };

    // 1. what
    auto* g1 = new QGroupBox("1 · What are you measuring?");
    auto* f1 = form(g1);
    m_mode = combo(Part::modeNames(), "Bubbles / voids: compact round features (circularity filter).\n"
                                       "Precipitates: round or elongated particles — shape is measured, not filtered.\n"
                                       "Grains: boundaries are detected, grains are the regions between them (ASTM E112).");
    f1->addRow(m_mode);
    v->addWidget(g1);
    connect(m_mode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { if (!m_loading) modeChanged(); });

    // 2. calibration
    auto* g2 = new QGroupBox("2 · Calibration");
    auto* f2 = form(g2);
    m_scale = dspin(1e-6, 1e6, 0.001, 6, "Pixel size. Read from .emd / .dm files; for PNG / JPG / TIF measure the burnt-in scale bar.");
    m_scale->setSuffix(" nm/px");
    m_scale->setValue(m_nmPx);
    f2->addRow("Scale", m_scale);
    m_calLbl = new QLabel;
    m_calLbl->setWordWrap(true);
    f2->addRow(m_calLbl);
    connect(m_scale, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (m_loading || std::abs(v - m_nmPx) < 1e-12) return;
        m_nmPx = v;
        m_calSource = "typed in";
        updateCalLabel();
        if (m_tuning) { if (m_p.mode == Part::Mode::Grains) remeasure(); else paramChanged(); }
    });
    v->addWidget(g2);

    // 3. tools (region, scale bar, edits)
    auto* g3 = new QGroupBox("3 · Region and mouse tools");
    auto* t3 = new QVBoxLayout(g3);
    t3->setContentsMargins(6, 4, 6, 6);
    m_tools = new QButtonGroup(this);
    m_tools->setExclusive(true);
    auto tool = [&](int id, const QString& text, const QString& tip) {
        auto* b = new QPushButton(text);
        b->setCheckable(true);
        b->setToolTip(tip);
        m_tools->addButton(b, id);
        return b;
    };
    auto* row1 = new QHBoxLayout;
    row1->addWidget(tool(0, "Navigate", "Wheel zooms, drag pans (Esc)"));
    row1->addWidget(tool(1, "Rectangle", "Drag a rectangular region of interest"));
    m_polyBtn = tool(2, "Polygon", "Click the corners; click the first point again (or press Polygon again) to close");
    row1->addWidget(m_polyBtn);
    t3->addLayout(row1);
    auto* row2 = new QHBoxLayout;
    auto* whole = new QPushButton("Whole image");
    whole->setToolTip("Use the whole frame as the region");
    row2->addWidget(whole);
    row2->addWidget(tool(5, "Scale bar…", "Click both ends of the burnt-in scale bar, then type its length"));
    t3->addLayout(row2);
    auto* row3 = new QHBoxLayout;
    row3->addWidget(tool(3, "Delete object", "Click an object to remove a false positive (Ctrl+Z undoes)"));
    row3->addWidget(tool(4, "Add object", "Click the centre, then the edge of a missed bubble / particle"));
    t3->addLayout(row3);
    auto* row4 = new QHBoxLayout;
    auto* undoBtn = new QPushButton("Undo (Ctrl+Z)");
    row4->addWidget(undoBtn);
    m_editLbl = new QLabel("0 manual edits");
    row4->addWidget(m_editLbl, 1);
    t3->addLayout(row4);
    m_tools->button(0)->setChecked(true);
    v->addWidget(g3);
    connect(undoBtn, &QPushButton::clicked, this, &ParticleTab::undo);
    connect(whole, &QPushButton::clicked, this, [this] {
        m_rect = {};
        m_poly.clear();
        m_polyDraft.clear();
        m_view->clearSelections();
        rebuildMask();
        paramChanged();
    });
    connect(m_tools, &QButtonGroup::idClicked, this, [this](int id) {
        if (id == 2 && m_pick == PickPoly && m_polyDraft.size() >= 3) { finishPolygon(); return; }
        m_view->setTool(id == 1 ? ImageView::Rect : ImageView::Pan);
        setPick(id == 2 ? PickPoly : id == 3 ? PickDelete : id == 4 ? PickAdd : id == 5 ? PickScale : PickNone);
    });

    // 4. detection (bubbles / precipitates)
    m_gDetect = new QGroupBox("4 · Detection");
    auto* f4 = form(m_gDetect);
    m_pol = combo({"Bright", "Dark", "Either (double-counts rim + core)"}, "Contrast of the objects. Bright Fresnel contrast (under-focus bubbles) = Bright.\n"
                                                                     "Either detects both polarities and can count a bubble with a bright rim and dark core twice.");
    f4->addRow("Objects appear", m_pol);
    m_sigBg = dspin(0, 500, 1, 1, "Removes thickness / illumination gradients and bend contours (Gaussian background subtraction).\n"
                                  "About 3–5 × the largest object radius. 0 = off.");
    m_sigBg->setSuffix(" px");
    f4->addRow("Background σ", m_sigBg);
    m_sigSm = dspin(0, 20, 0.25, 2, "Noise smoothing; ~1 px removes shot noise. Raise it if speckle is detected.");
    m_sigSm->setSuffix(" px");
    f4->addRow("Smoothing σ", m_sigSm);
    m_thr = combo(Part::thrNames(), "Automatic threshold on the processed signal. Otsu is a good start;\n"
                                    "Manual (percentile) gives full control when the area fraction is very small.");
    f4->addRow("Threshold", m_thr);
    m_pct = dspin(50, 99.999, 0.1, 3, "Percentile of the signal used as the threshold (Manual)");
    m_pct->setSuffix(" %");
    f4->addRow("Percentile", m_pct);
    auto* offRow = new QWidget;
    auto* ol = new QHBoxLayout(offRow);
    ol->setContentsMargins(0, 0, 0, 0);
    m_offSlider = new QSlider(Qt::Horizontal);
    m_offSlider->setRange(-300, 300);
    m_offSlider->setToolTip("Coarse threshold offset (σ). More positive = stricter = fewer, smaller objects.");
    m_off = dspin(-10, 10, 0.05, 3, "Threshold offset in units of the noise σ (the main knob).\nArrows / wheel step by the amount on the right; hold to repeat.");
    m_offStep = dspin(0.001, 1, 0.01, 3, "Arrow step of the offset (0.01–0.05 σ for final tuning)");
    m_offStep->setValue(0.05);
    ol->addWidget(m_offSlider, 1);
    ol->addWidget(m_off);
    f4->addRow("Offset (σ)", offRow);
    auto* stepRow = new QWidget;
    auto* sl = new QHBoxLayout(stepRow);
    sl->setContentsMargins(0, 0, 0, 0);
    sl->addWidget(new QLabel("arrow step"));
    sl->addWidget(m_offStep);
    auto* zero = new QPushButton("Reset to 0");
    sl->addWidget(zero);
    f4->addRow("", stepRow);
    m_fill = check("Fill holes", "Fill closed rims (Fresnel rings) so each bubble is solid");
    m_close = ispin(0, 20, "Closing radius: bridges a broken rim so it can be filled");
    m_open = ispin(0, 20, "Opening radius: removes thin spurs and single-pixel noise");
    auto* morphRow = new QWidget;
    auto* mr = new QHBoxLayout(morphRow);
    mr->setContentsMargins(0, 0, 0, 0);
    mr->addWidget(m_fill);
    mr->addWidget(new QLabel("close"));
    mr->addWidget(m_close);
    mr->addWidget(new QLabel("open"));
    mr->addWidget(m_open);
    f4->addRow(morphRow);
    m_split = check("Split touching objects", "Watershed on the distance transform separates overlapping bubbles.\n"
                                              "Leave OFF for rods: it cuts one elongated particle into pieces.");
    m_splitDist = ispin(1, 100, "Closest distance two object centres may have");
    auto* splitRow = new QWidget;
    auto* spl = new QHBoxLayout(splitRow);
    spl->setContentsMargins(0, 0, 0, 0);
    spl->addWidget(m_split);
    spl->addWidget(new QLabel("min. sep."));
    spl->addWidget(m_splitDist);
    f4->addRow(splitRow);
    m_border = check("Discard objects touching the region edge", "Cut objects have an underestimated size — keep this on for quantitative work");
    f4->addRow(m_border);
    v->addWidget(m_gDetect);
    for (auto* s : {m_sigBg, m_sigSm, m_pct, m_off}) connect(s, &QDoubleSpinBox::valueChanged, this, changed);
    for (auto* s : {m_close, m_open, m_splitDist}) connect(s, &QSpinBox::valueChanged, this, changed);
    for (auto* c : {m_pol, m_thr}) connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
    for (auto* c : {m_fill, m_split, m_border}) connect(c, &QCheckBox::toggled, this, changed);
    connect(m_offStep, &QDoubleSpinBox::valueChanged, this, [this](double s) { m_off->setSingleStep(s); m_gOff->setSingleStep(s); });
    connect(m_offSlider, &QSlider::valueChanged, this, [this](int k) { if (!m_loading) m_off->setValue(k / 100.0); });
    connect(m_off, &QDoubleSpinBox::valueChanged, this, [this](double x) { QSignalBlocker b(m_offSlider); m_offSlider->setValue(int(std::lround(x * 100))); });
    connect(zero, &QPushButton::clicked, this, [this] { m_off->setValue(0); });

    // 4g. grain boundaries
    m_gGrain = new QGroupBox("4 · Grain-boundary detection");
    auto* fg = form(m_gGrain);
    m_gMethod = combo(Part::boundaryNames(), "Gradient (Sobel): diffraction / orientation contrast, grains differ in grey level.\n"
                                             "Direct threshold: etched micrographs with dark boundary grooves.\n"
                                             "Tophat / Frangi: thin boundary lines on a uniform background.");
    fg->addRow("Detector", m_gMethod);
    m_gPol = combo({"Dark boundaries", "Bright boundaries"});
    fg->addRow("Boundaries", m_gPol);
    m_gSmooth = dspin(0, 20, 0.25, 2, "Gaussian smoothing before boundary detection");
    m_gSmooth->setSuffix(" px");
    fg->addRow("Smoothing σ", m_gSmooth);
    m_gScale = ispin(1, 30, "Line width scale (tophat disk radius, Frangi σ range, direct background)");
    m_gScale->setSuffix(" px");
    fg->addRow("Line scale", m_gScale);
    m_gThr = combo(Part::thrNames());
    fg->addRow("Threshold", m_gThr);
    m_gPct = dspin(50, 99.999, 0.1, 3);
    m_gPct->setSuffix(" %");
    fg->addRow("Percentile", m_gPct);
    auto* goRow = new QWidget;
    auto* gol = new QHBoxLayout(goRow);
    gol->setContentsMargins(0, 0, 0, 0);
    m_gOffSlider = new QSlider(Qt::Horizontal);
    m_gOffSlider->setRange(-300, 300);
    m_gOff = dspin(-10, 10, 0.05, 3, "Boundary threshold offset (σ). REVERSED sense: lower = more boundary.\n"
                                     "Too high and neighbouring grains merge; too low and grains shatter.");
    m_gOffStep = m_offStep;
    gol->addWidget(m_gOffSlider, 1);
    gol->addWidget(m_gOff);
    fg->addRow("Offset (σ)", goRow);
    m_gClose = ispin(0, 20, "Closes gaps in the boundary network");
    m_gSkel = check("Thin to 1 px", "Skeletonise the boundaries before seeding the grains");
    m_gMinArea = ispin(4, 1000000, "Interior regions smaller than this do not seed a grain (raise it if grains shatter)");
    m_gMinArea->setSuffix(" px");
    auto* gr = new QWidget;
    auto* grl = new QHBoxLayout(gr);
    grl->setContentsMargins(0, 0, 0, 0);
    grl->addWidget(new QLabel("close"));
    grl->addWidget(m_gClose);
    grl->addWidget(m_gSkel);
    fg->addRow(gr);
    fg->addRow("Min. seed area", m_gMinArea);
    v->addWidget(m_gGrain);
    for (auto* s : {m_gSmooth, m_gPct, m_gOff}) connect(s, &QDoubleSpinBox::valueChanged, this, changed);
    for (auto* s : {m_gScale, m_gClose, m_gMinArea}) connect(s, &QSpinBox::valueChanged, this, changed);
    for (auto* c : {m_gMethod, m_gPol, m_gThr}) connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
    connect(m_gSkel, &QCheckBox::toggled, this, changed);
    connect(m_gOffSlider, &QSlider::valueChanged, this, [this](int k) { if (!m_loading) m_gOff->setValue(k / 100.0); });
    connect(m_gOff, &QDoubleSpinBox::valueChanged, this, [this](double x) { QSignalBlocker b(m_gOffSlider); m_gOffSlider->setValue(int(std::lround(x * 100))); });

    // 5. filters
    m_gFilter = new QGroupBox("5 · Filters");
    auto* f5 = form(m_gFilter);
    m_minArea = ispin(1, 1000000, "Main noise rejector: objects smaller than this are ignored. Keep ≥ 6 px so a diameter means something.\n"
                                  "A histogram peak jammed against the left edge means this cut-off is truncating the distribution.");
    m_minArea->setSuffix(" px");
    m_minAreaLbl = new QLabel;
    auto* ma = new QWidget;
    auto* mal = new QHBoxLayout(ma);
    mal->setContentsMargins(0, 0, 0, 0);
    mal->addWidget(m_minArea);
    mal->addWidget(m_minAreaLbl, 1);
    f5->addRow("Min. area", ma);
    m_minD = dspin(0, 1e6, 0.1, 3, "0 = no limit");
    m_minD->setSuffix(" nm");
    m_maxD = dspin(0, 1e6, 1, 3, "0 = no limit");
    m_maxD->setSuffix(" nm");
    auto* dr = new QWidget;
    auto* drl = new QHBoxLayout(dr);
    drl->setContentsMargins(0, 0, 0, 0);
    drl->addWidget(m_minD);
    drl->addWidget(new QLabel("to"));
    drl->addWidget(m_maxD);
    f5->addRow("Diameter", dr);
    m_minCirc = dspin(0, 1, 0.05, 2, "4πA/P². Rejects elongated artefacts (dislocation lines, boundary contrast). 1 = perfect circle.");
    m_rowCirc = m_minCirc;
    f5->addRow("Min. circularity", m_minCirc);
    m_minSol = dspin(0, 1, 0.05, 2, "Area / convex-hull area. Rejects ragged noise.");
    f5->addRow("Min. solidity", m_minSol);
    m_maxAsp = dspin(0, 100, 0.5, 2, "Maximum aspect ratio (0 = no limit)");
    m_rowAsp = m_maxAsp;
    f5->addRow("Max. aspect", m_maxAsp);
    v->addWidget(m_gFilter);
    connect(m_minArea, &QSpinBox::valueChanged, this, changed);
    for (auto* s : {m_minD, m_maxD, m_minCirc, m_minSol, m_maxAsp}) connect(s, &QDoubleSpinBox::valueChanged, this, changed);

    // precipitates
    m_gPrecip = new QGroupBox("Precipitate shape");
    auto* fp = form(m_gPrecip);
    m_aspCut = dspin(1, 50, 0.1, 2, "Particles with aspect ratio ≥ this are 'elongated'; both classes are reported");
    fp->addRow("Elongated if aspect ≥", m_aspCut);
    m_shape = combo(Part::shapeNames(), "3-D model for the volume fraction: a projected rod is not a projected sphere.\nState the model when you report the number.");
    fp->addRow("3-D model", m_shape);
    m_thickCorr = check("Thickness correction N_A / (t + d)", "A particle is seen when its centre lies within the foil or within one radius of\n"
                                                              "either surface: the sampled thickness is t + d. Off overestimates N_v.");
    fp->addRow(m_thickCorr);
    m_colourClass = check("Colour outlines by shape class", "Equiaxed cyan, elongated magenta: the quickest check of the aspect cut");
    m_colourClass->setChecked(true);  // BubbleScope default
    fp->addRow(m_colourClass);
    v->addWidget(m_gPrecip);
    connect(m_aspCut, &QDoubleSpinBox::valueChanged, this, [this] { readWidgets(); if (m_tuning) remeasure(); });
    connect(m_shape, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { readWidgets(); if (m_tuning) remeasure(); });
    connect(m_thickCorr, &QCheckBox::toggled, this, [this] { readWidgets(); if (m_tuning) remeasure(); });
    connect(m_colourClass, &QCheckBox::toggled, this, [this] { rebuildOutlines(); m_view->update(); });

    // ASTM
    m_gAstm = new QGroupBox("ASTM E112");
    auto* fa = form(m_gAstm);
    m_lines = combo(Part::lineNames(), "Test-line pattern for the intercept (Heyn) method. The E112 circular grid has no ends\n"
                                       "and is insensitive to elongated structures.");
    fa->addRow("Test lines", m_lines);
    m_nLines = ispin(1, 100, "Number of circles / lines");
    fa->addRow("Number", m_nLines);
    m_showLines = check("Draw the test lines on the image");
    fa->addRow(m_showLines);
    v->addWidget(m_gAstm);
    connect(m_lines, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { readWidgets(); if (m_tuning) remeasure(); });
    connect(m_nLines, &QSpinBox::valueChanged, this, [this] { readWidgets(); if (m_tuning) remeasure(); });
    connect(m_showLines, &QCheckBox::toggled, this, [this] { if (m_view) m_view->update(); });

    // 6. results / display
    auto* g6 = new QGroupBox("6 · Results and display");
    auto* f6 = form(g6);
    m_thick = dspin(0, 1e6, 5, 1, "Foil thickness. Gives number density (m⁻³) and swelling ΔV/V (bubbles) or volume fraction (precipitates).\n"
                                  "Assumes spherical bubbles and no overlap in projection. 0 = unknown.");
    m_thick->setSuffix(" nm");
    f6->addRow("Foil thickness", m_thick);
    m_sizeCol = combo(kSizeCols, "Size used for the histogram and the statistics");
    f6->addRow("Size", m_sizeCol);
    m_unit = combo(kUnits);
    f6->addRow("Units", m_unit);
    m_outline = check("Outlines");
    m_outline->setChecked(true);
    f6->addRow(m_outline);
    v->addWidget(g6);
    connect(m_thick, &QDoubleSpinBox::valueChanged, this, [this] { readWidgets(); if (m_tuning) remeasure(); });
    for (auto* c : {m_sizeCol, m_unit}) connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { if (!m_loading) refreshResults(); });
    connect(m_outline, &QCheckBox::toggled, this, [this] { m_view->update(); });

    // run
    auto* runRow = new QHBoxLayout;
    m_run = new QPushButton("Run detection  (Ctrl+R)");
    m_run->setStyleSheet(Theme::css("QPushButton{font-weight:bold;padding:6px;}"));
    m_live = check("Live update", "After the first run, results follow every setting change");
    m_live->setChecked(true);
    runRow->addWidget(m_run, 1);
    runRow->addWidget(m_live);
    v->addLayout(runRow);
    connect(m_run, &QPushButton::clicked, this, [this] { m_tuning = true; startRun(); });

    // export
    auto* g7 = new QGroupBox("Export");
    auto* gl = new QGridLayout(g7);
    gl->setContentsMargins(6, 4, 6, 6);
    auto* bCsv = new QPushButton("Measurements (CSV)");
    auto* bTxt = new QPushButton("Summary (TXT)");
    auto* bHist = new QPushButton("Histogram (PNG/SVG/PDF)");
    auto* bImg = new QPushButton("Annotated image (PNG)");
    auto* bSave = new QPushButton("Save settings…");
    auto* bLoad = new QPushButton("Load settings…");
    gl->addWidget(bCsv, 0, 0);
    gl->addWidget(bTxt, 0, 1);
    gl->addWidget(bHist, 1, 0);
    gl->addWidget(bImg, 1, 1);
    gl->addWidget(bSave, 2, 0);
    gl->addWidget(bLoad, 2, 1);
    v->addWidget(g7);
    v->addStretch(1);
    auto base = [this](const QString& suf) {
        const QString dir = QSettings().value("particles/exportDir", QDir::homePath()).toString();
        QString t = m_img->title;
        t.replace(QRegularExpression("[^A-Za-z0-9_.-]+"), "_");
        return dir + "/" + t + suf;
    };
    auto remember = [](const QString& f) { QSettings().setValue("particles/exportDir", QFileInfo(f).absolutePath()); };
    connect(bCsv, &QPushButton::clicked, this, [=, this] {
        const QString f = QFileDialog::getSaveFileName(this, "Export measurements", base("_objects.csv"), "CSV (*.csv)");
        if (f.isEmpty()) return;
        remember(f);
        QString e;
        if (!exportCsv(f, &e)) QMessageBox::warning(this, "Export", e);
    });
    connect(bTxt, &QPushButton::clicked, this, [=, this] {
        const QString f = QFileDialog::getSaveFileName(this, "Export summary", base("_summary.txt"), "Text (*.txt)");
        if (f.isEmpty()) return;
        remember(f);
        QString e;
        if (!exportSummary(f, &e)) QMessageBox::warning(this, "Export", e);
    });
    connect(bHist, &QPushButton::clicked, this, [=, this] {
        QString filt = "PNG 300 dpi (*.png);;PDF (*.pdf)";
#ifdef BV_HAVE_SVG
        filt += ";;SVG (*.svg)";
#endif
        const QString f = QFileDialog::getSaveFileName(this, "Save histogram", base("_histogram.png"), filt);
        if (f.isEmpty()) return;
        remember(f);
        QString e;
        if (!exportHistogram(f, &e)) QMessageBox::warning(this, "Export", e);
    });
    connect(bImg, &QPushButton::clicked, this, [=, this] {
        const QString f = QFileDialog::getSaveFileName(this, "Save annotated image", base("_annotated.png"), "PNG (*.png)");
        if (f.isEmpty()) return;
        remember(f);
        if (!renderAnnotated().save(f)) QMessageBox::warning(this, "Export", "Could not write " + f);
    });
    connect(bSave, &QPushButton::clicked, this, [=, this] {
        const QString f = QFileDialog::getSaveFileName(this, "Save settings", base("_settings.json"), "Settings (*.json)");
        if (f.isEmpty()) return;
        remember(f);
        QFile fl(f);
        if (!fl.open(QIODevice::WriteOnly)) { QMessageBox::warning(this, "Settings", "Could not write " + f); return; }
        fl.write(QJsonDocument(params()).toJson());
    });
    connect(bLoad, &QPushButton::clicked, this, [=, this] {
        const QString f = QFileDialog::getOpenFileName(this, "Load settings", QSettings().value("particles/exportDir", QDir::homePath()).toString(), "Settings (*.json)");
        if (f.isEmpty()) return;
        QFile fl(f);
        if (!fl.open(QIODevice::ReadOnly)) return;
        setParams(QJsonDocument::fromJson(fl.readAll()).object());
        paramChanged();
    });
    return w;
}

QWidget* ParticleTab::buildResults() {
    auto* tabs = new QTabWidget;
    auto* hw = new QWidget;
    auto* hl = new QVBoxLayout(hw);
    hl->setContentsMargins(4, 4, 4, 4);
    m_hist = new ParticleHist;
    hl->addWidget(m_hist, 1);
    auto* opt = new QGridLayout;
    m_bins = combo({"Auto (Freedman–Diaconis)", "Number of bins", "Bin width"});
    m_binVal = dspin(0.001, 1e6, 1, 3);
    m_binVal->setValue(20);
    m_yMode = combo({"Counts", "Frequency (%)"});
    m_logX = check("Log x");
    m_fit = check("Log-normal fit");
    m_fit->setChecked(true);
    m_meanLines = check("Mean / median lines");
    m_meanLines->setChecked(true);
    m_statsBox = check("Statistics box");
    m_statsBox->setChecked(true);
    m_font = new QFontComboBox;
    m_font->setCurrentFont(QFont(m_hist->style().font));
    m_fontSize = dspin(6, 40, 1, 0);
    m_fontSize->setValue(m_hist->style().size);
    m_fontSize->setSuffix(" pt");
    m_bold = check("Bold labels");
    m_bold->setChecked(m_hist->style().bold);
    m_lw = dspin(0.5, 6, 0.1, 1);
    m_lw->setValue(m_hist->style().lineWidth);
    opt->addWidget(new QLabel("Bins"), 0, 0);
    opt->addWidget(m_bins, 0, 1);
    opt->addWidget(m_binVal, 0, 2);
    opt->addWidget(m_yMode, 0, 3);
    opt->addWidget(m_logX, 1, 0);
    opt->addWidget(m_fit, 1, 1);
    opt->addWidget(m_meanLines, 1, 2);
    opt->addWidget(m_statsBox, 1, 3);
    opt->addWidget(new QLabel("Font"), 2, 0);
    opt->addWidget(m_font, 2, 1);
    opt->addWidget(m_fontSize, 2, 2);
    opt->addWidget(m_bold, 2, 3);
    opt->addWidget(new QLabel("Line width"), 3, 0);
    opt->addWidget(m_lw, 3, 1);
    hl->addLayout(opt);
    tabs->addTab(hw, "Histogram");
    auto upd = [this] { if (!m_loading) refreshResults(); };
    for (auto* c : {m_bins, m_yMode}) connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, upd);
    connect(m_binVal, &QDoubleSpinBox::valueChanged, this, upd);
    for (auto* c : {m_logX, m_fit, m_meanLines, m_statsBox}) connect(c, &QCheckBox::toggled, this, upd);
    auto sty = [this] {
        ParticleHist::Style s;
        s.font = m_font->currentFont().family();
        s.size = m_fontSize->value();
        s.bold = m_bold->isChecked();
        s.lineWidth = m_lw->value();
        m_hist->setStyle(s);
        QSettings st;
        st.setValue("particles/font", s.font);
        st.setValue("particles/fontSize", s.size);
        st.setValue("particles/bold", s.bold);
        st.setValue("particles/lineWidth", s.lineWidth);
    };
    {
        QSettings st;
        if (st.contains("particles/font")) {
            QSignalBlocker b1(m_font), b2(m_fontSize), b3(m_bold), b4(m_lw);
            m_font->setCurrentFont(QFont(st.value("particles/font").toString()));
            m_fontSize->setValue(st.value("particles/fontSize").toDouble());
            m_bold->setChecked(st.value("particles/bold").toBool());
            m_lw->setValue(st.value("particles/lineWidth").toDouble());
        }
        ParticleHist::Style s;
        s.font = m_font->currentFont().family();
        s.size = m_fontSize->value();
        s.bold = m_bold->isChecked();
        s.lineWidth = m_lw->value();
        m_hist->setStyle(s);
    }
    connect(m_font, &QFontComboBox::currentFontChanged, this, sty);
    connect(m_fontSize, &QDoubleSpinBox::valueChanged, this, sty);
    connect(m_bold, &QCheckBox::toggled, this, sty);
    connect(m_lw, &QDoubleSpinBox::valueChanged, this, sty);

    auto* rw = new QWidget;
    auto* rl = new QVBoxLayout(rw);
    rl->setContentsMargins(4, 4, 4, 4);
    m_summary = new QPlainTextEdit;
    m_summary->setReadOnly(true);
    QFont mono("monospace");
    mono.setStyleHint(QFont::Monospace);
    m_summary->setFont(mono);
    rl->addWidget(m_summary, 1);
    m_table = new QTableWidget;
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->verticalHeader()->setVisible(false);
    rl->addWidget(m_table, 2);
    tabs->addTab(rw, "Results");
    tabs->setMinimumWidth(380);
    return tabs;
}

// ---------------------------------------------------------------------------------------------
//  parameters
// ---------------------------------------------------------------------------------------------
QJsonObject ParticleTab::params() const {
    auto det = [](const Part::Detect& d) {
        QJsonObject o;
        o["polarity"] = int(d.polarity);
        o["sigma_bg"] = d.sigmaBg;
        o["sigma_smooth"] = d.sigmaSmooth;
        o["thr_method"] = Part::thrNames()[int(d.thr)];
        o["thr_percentile"] = d.thrPct;
        o["thr_offset"] = d.thrOffset;
        o["fill_holes"] = d.fillHoles;
        o["close_radius"] = d.closeR;
        o["open_radius"] = d.openR;
        o["split"] = d.split;
        o["split_min_dist"] = d.splitMinDist;
        o["exclude_border"] = d.excludeBorder;
        o["min_area_px"] = d.minAreaPx;
        o["min_d_nm"] = d.minDnm;
        o["max_d_nm"] = d.maxDnm;
        o["min_circularity"] = d.minCirc;
        o["min_solidity"] = d.minSolidity;
        o["max_aspect"] = d.maxAspect;
        return o;
    };
    QJsonObject o;
    o["program"] = "OpenTEM particle analysis";
    o["mode"] = Part::modeNames()[int(m_p.mode)];
    o["bubbles"] = det(m_p.bub);
    o["precipitates"] = det(m_p.pre);
    o["aspect_cut"] = m_p.aspectCut;
    o["shape_model"] = Part::shapeNames()[int(m_p.shape)];
    o["thickness_correction"] = m_p.thickCorr;
    QJsonObject g;
    g["method"] = Part::boundaryNames()[int(m_p.gMethod)];
    g["dark"] = m_p.gDark;
    g["smooth"] = m_p.gSmooth;
    g["scale"] = m_p.gScale;
    g["thr_method"] = Part::thrNames()[int(m_p.gThr)];
    g["thr_percentile"] = m_p.gThrPct;
    g["thr_offset"] = m_p.gThrOffset;
    g["close"] = m_p.gClose;
    g["skeleton"] = m_p.gSkeleton;
    g["min_area_px"] = m_p.gMinAreaPx;
    g["line_pattern"] = Part::lineNames()[int(m_p.lines)];
    g["n_lines"] = m_p.nLines;
    o["grains"] = g;
    o["thickness_nm"] = m_p.thicknessNm;
    return o;
}

void ParticleTab::setParams(const QJsonObject& o) {
    auto idx = [](const QStringList& l, const QJsonValue& v, int def) { const int i = l.indexOf(v.toString()); return i >= 0 ? i : def; };
    auto det = [&](const QJsonObject& j, Part::Detect& d) {
        if (j.isEmpty()) return;
        d.polarity = Part::Polarity(std::clamp(j["polarity"].toInt(int(d.polarity)), 0, 2));
        d.sigmaBg = j["sigma_bg"].toDouble(d.sigmaBg);
        d.sigmaSmooth = j["sigma_smooth"].toDouble(d.sigmaSmooth);
        d.thr = Part::Thr(idx(Part::thrNames(), j["thr_method"], int(d.thr)));
        d.thrPct = j["thr_percentile"].toDouble(d.thrPct);
        d.thrOffset = j["thr_offset"].toDouble(d.thrOffset);
        d.fillHoles = j["fill_holes"].toBool(d.fillHoles);
        d.closeR = j["close_radius"].toInt(d.closeR);
        d.openR = j["open_radius"].toInt(d.openR);
        d.split = j["split"].toBool(d.split);
        d.splitMinDist = j["split_min_dist"].toInt(d.splitMinDist);
        d.excludeBorder = j["exclude_border"].toBool(d.excludeBorder);
        d.minAreaPx = j["min_area_px"].toInt(d.minAreaPx);
        d.minDnm = j["min_d_nm"].toDouble(d.minDnm);
        d.maxDnm = j["max_d_nm"].toDouble(d.maxDnm);
        d.minCirc = j["min_circularity"].toDouble(d.minCirc);
        d.minSolidity = j["min_solidity"].toDouble(d.minSolidity);
        d.maxAspect = j["max_aspect"].toDouble(d.maxAspect);
    };
    if (o.contains("mode")) m_p.mode = Part::Mode(idx(Part::modeNames(), o["mode"], int(m_p.mode)));
    det(o["bubbles"].toObject(), m_p.bub);
    det(o["precipitates"].toObject(), m_p.pre);
    m_p.aspectCut = o["aspect_cut"].toDouble(m_p.aspectCut);
    m_p.shape = Part::Shape3D(idx(Part::shapeNames(), o["shape_model"], int(m_p.shape)));
    m_p.thickCorr = o["thickness_correction"].toBool(m_p.thickCorr);
    const QJsonObject g = o["grains"].toObject();
    if (!g.isEmpty()) {
        m_p.gMethod = Part::Boundary(idx(Part::boundaryNames(), g["method"], int(m_p.gMethod)));
        m_p.gDark = g["dark"].toBool(m_p.gDark);
        m_p.gSmooth = g["smooth"].toDouble(m_p.gSmooth);
        m_p.gScale = g["scale"].toInt(m_p.gScale);
        m_p.gThr = Part::Thr(idx(Part::thrNames(), g["thr_method"], int(m_p.gThr)));
        m_p.gThrPct = g["thr_percentile"].toDouble(m_p.gThrPct);
        m_p.gThrOffset = g["thr_offset"].toDouble(m_p.gThrOffset);
        m_p.gClose = g["close"].toInt(m_p.gClose);
        m_p.gSkeleton = g["skeleton"].toBool(m_p.gSkeleton);
        m_p.gMinAreaPx = g["min_area_px"].toInt(m_p.gMinAreaPx);
        m_p.lines = Part::Lines(idx(Part::lineNames(), g["line_pattern"], int(m_p.lines)));
        m_p.nLines = g["n_lines"].toInt(m_p.nLines);
    }
    m_p.thicknessNm = o["thickness_nm"].toDouble(m_p.thicknessNm);
    if (m_mode) loadWidgets();
}

void ParticleTab::loadSettings() {
    const QByteArray js = QSettings().value("particles/params").toByteArray();
    if (!js.isEmpty()) setParams(QJsonDocument::fromJson(js).object());
}
void ParticleTab::saveSettings() { QSettings().setValue("particles/params", QJsonDocument(params()).toJson(QJsonDocument::Compact)); }

void ParticleTab::loadWidgets() {
    m_loading = true;
    const auto& d = m_p.det();
    m_mode->setCurrentIndex(int(m_p.mode));
    m_pol->setCurrentIndex(int(d.polarity));
    m_sigBg->setValue(d.sigmaBg);
    m_sigSm->setValue(d.sigmaSmooth);
    m_thr->setCurrentIndex(int(d.thr));
    m_pct->setValue(d.thrPct);
    m_off->setValue(d.thrOffset);
    m_offSlider->setValue(int(std::lround(d.thrOffset * 100)));
    m_fill->setChecked(d.fillHoles);
    m_close->setValue(d.closeR);
    m_open->setValue(d.openR);
    m_split->setChecked(d.split);
    m_splitDist->setValue(d.splitMinDist);
    m_border->setChecked(d.excludeBorder);
    m_minArea->setValue(d.minAreaPx);
    m_minD->setValue(d.minDnm);
    m_maxD->setValue(d.maxDnm);
    m_minCirc->setValue(d.minCirc);
    m_minSol->setValue(d.minSolidity);
    m_maxAsp->setValue(d.maxAspect);
    m_aspCut->setValue(m_p.aspectCut);
    m_shape->setCurrentIndex(int(m_p.shape));
    m_thickCorr->setChecked(m_p.thickCorr);
    m_gMethod->setCurrentIndex(int(m_p.gMethod));
    m_gPol->setCurrentIndex(m_p.gDark ? 0 : 1);
    m_gSmooth->setValue(m_p.gSmooth);
    m_gScale->setValue(m_p.gScale);
    m_gThr->setCurrentIndex(int(m_p.gThr));
    m_gPct->setValue(m_p.gThrPct);
    m_gOff->setValue(m_p.gThrOffset);
    m_gOffSlider->setValue(int(std::lround(m_p.gThrOffset * 100)));
    m_gClose->setValue(m_p.gClose);
    m_gSkel->setChecked(m_p.gSkeleton);
    m_gMinArea->setValue(m_p.gMinAreaPx);
    m_lines->setCurrentIndex(int(m_p.lines));
    m_nLines->setValue(m_p.nLines);
    m_thick->setValue(m_p.thicknessNm);
    m_loading = false;
    const bool grains = m_p.mode == Part::Mode::Grains, prec = m_p.mode == Part::Mode::Precipitates;
    m_gDetect->setVisible(!grains);
    m_gFilter->setVisible(!grains);
    m_gGrain->setVisible(grains);
    m_gAstm->setVisible(grains);
    m_gPrecip->setVisible(prec);
    // no circularity filter for precipitates: low circularity means a rod, which is what is measured
    if (auto* f = qobject_cast<QFormLayout*>(m_gFilter->layout()))
        f->setRowVisible(m_rowCirc, !prec);
    m_pct->setEnabled(d.thr == Part::Thr::Percentile);
    m_gPct->setEnabled(m_p.gThr == Part::Thr::Percentile);
    m_splitDist->setEnabled(d.split);
    if (m_qOff) {
        const double v = grains ? m_p.gThrOffset : d.thrOffset;
        QSignalBlocker b(m_qOff), b2(m_qSlider);
        m_qOff->setValue(v);
        m_qSlider->setValue(int(std::lround(v * 100)));
        m_qOffLbl->setText(grains ? "Boundary offset (σ)" : "Threshold offset (σ)");
    }
    m_pol->setItemText(0, prec ? "Bright" : "Bright");
    // the tools that make no sense for grains (every pixel belongs to a grain)
    m_tools->button(3)->setEnabled(!grains);
    m_tools->button(4)->setEnabled(!grains);
    updateCalLabel();
}

void ParticleTab::readWidgets() {
    if (m_loading) return;
    auto& d = m_p.det();
    d.polarity = Part::Polarity(m_pol->currentIndex());
    d.sigmaBg = m_sigBg->value();
    d.sigmaSmooth = m_sigSm->value();
    d.thr = Part::Thr(m_thr->currentIndex());
    d.thrPct = m_pct->value();
    d.thrOffset = m_off->value();
    d.fillHoles = m_fill->isChecked();
    d.closeR = m_close->value();
    d.openR = m_open->value();
    d.split = m_split->isChecked();
    d.splitMinDist = m_splitDist->value();
    d.excludeBorder = m_border->isChecked();
    d.minAreaPx = m_minArea->value();
    d.minDnm = m_minD->value();
    d.maxDnm = m_maxD->value();
    d.minCirc = m_minCirc->value();
    d.minSolidity = m_minSol->value();
    d.maxAspect = m_maxAsp->value();
    m_p.aspectCut = m_aspCut->value();
    m_p.shape = Part::Shape3D(m_shape->currentIndex());
    m_p.thickCorr = m_thickCorr->isChecked();
    m_p.gMethod = Part::Boundary(m_gMethod->currentIndex());
    m_p.gDark = m_gPol->currentIndex() == 0;
    m_p.gSmooth = m_gSmooth->value();
    m_p.gScale = m_gScale->value();
    m_p.gThr = Part::Thr(m_gThr->currentIndex());
    m_p.gThrPct = m_gPct->value();
    m_p.gThrOffset = m_gOff->value();
    m_p.gClose = m_gClose->value();
    m_p.gSkeleton = m_gSkel->isChecked();
    m_p.gMinAreaPx = m_gMinArea->value();
    m_p.lines = Part::Lines(m_lines->currentIndex());
    m_p.nLines = m_nLines->value();
    m_p.thicknessNm = m_thick->value();
    m_pct->setEnabled(d.thr == Part::Thr::Percentile);
    m_gPct->setEnabled(m_p.gThr == Part::Thr::Percentile);
    m_splitDist->setEnabled(d.split);
    updateCalLabel();
    saveSettings();
}

void ParticleTab::modeChanged() {
    m_p.mode = Part::Mode(m_mode->currentIndex());
    loadWidgets();
    saveSettings();
    m_lab.clear();
    m_objs.clear();
    m_outlines.clear();
    m_seg = {};
    m_undo.clear();
    m_edits = 0;
    if (m_tools->checkedId() == 3 || m_tools->checkedId() == 4) { m_tools->button(0)->setChecked(true); setPick(PickNone); }
    refreshDisplay();
    refreshResults();
    updateHint();
    if (m_tuning && m_live->isChecked()) startRun();
}

void ParticleTab::paramChanged() {
    if (m_loading) return;
    readWidgets();
    updateHint();
    if (m_tuning && m_live->isChecked()) m_debounce.start();
}

void ParticleTab::updateCalLabel() {
    m_calLbl->setText(QString("%1 nm/px — %2.  Field of view %3 × %4 nm.")
                          .arg(m_nmPx, 0, 'g', 6).arg(m_calSource)
                          .arg(m_img->width * m_nmPx, 0, 'g', 4).arg(m_img->height * m_nmPx, 0, 'g', 4));
    if (m_minAreaLbl) m_minAreaLbl->setText(QString("= %1 nm across").arg(2 * std::sqrt(m_p.det().minAreaPx / kPi) * m_nmPx, 0, 'g', 3));
}

void ParticleTab::updateHint() {
    QString step, banner;
    const bool cal = m_calSource != "not calibrated — measure the scale bar";
    if (!cal) step = "<b>Step 2 — calibrate.</b> This image has no pixel size: press <i>Scale bar…</i> and click both ends of the burnt-in bar, or type the nm/px.";
    else if (!m_tuning) step = "<b>Step 3–4.</b> Choose a region (Rectangle / Polygon, or the whole image), set the detection, then press <b>Run detection</b>.";
    else if (m_p.mode == Part::Mode::Grains) step = "<b>Tuning.</b> Use <b>Show</b> and the <b>boundary offset</b> above the image until each grain is enclosed. Compare planimetric and intercept G.";
    else step = "<b>Tuning.</b> Results follow your settings. Use <b>Show</b> and the <b>threshold offset</b> above the image until the outlines sit on the edges; then delete / add by hand.";
    m_hint->setText(step);
    switch (m_pick) {
        case PickPoly: banner = m_polyDraft.isEmpty() ? "Polygon: click the corners of the region." : QString("Polygon: %1 corners — click the first point again, or press Polygon, to close. Esc cancels.").arg(m_polyDraft.size()); break;
        case PickScale: banner = m_haveFirst ? "Scale bar: click the other end of the bar." : "Scale bar: click one end of the burnt-in scale bar."; break;
        case PickDelete: banner = "Delete: click an object to remove it (Ctrl+Z undoes)."; break;
        case PickAdd: banner = m_haveFirst ? "Add: click the edge of the object (sets the radius)." : "Add: click the centre of a missed object."; break;
        default:
            if (m_view && m_view->tool() == ImageView::Rect) banner = "Rectangle: drag the region of interest; drag its handles to adjust.";
    }
    m_banner->setText(banner);
    m_banner->setVisible(!banner.isEmpty());
}

void ParticleTab::setPick(Pick p) {
    m_pick = p;
    m_haveFirst = false;
    if (p != PickPoly) m_polyDraft.clear();
    m_view->setPickMode(p != PickNone);
    updateHint();
    m_view->update();
}

void ParticleTab::setRegion(const QRect& r, const QPolygonF& poly) {
    m_rect = r;
    m_poly = poly;
    if (r.isValid() && poly.isEmpty()) m_view->setRoi(QRectF(r));
    rebuildMask();
}

void ParticleTab::setScale(double nmPerPx) {
    m_nmPx = nmPerPx;
    m_calSource = "set";
    QSignalBlocker b(m_scale);
    m_scale->setValue(nmPerPx);
    updateCalLabel();
    updateHint();
}

void ParticleTab::rebuildMask() {
    m_mask = Part::regionMask(m_img->width, m_img->height, m_rect, m_poly);
    double a = 0;
    for (auto v : m_mask) a += v;
    m_maskArea = a;
    m_view->update();
}

double ParticleTab::roiAreaNm2() const { return m_maskArea * m_nmPx * m_nmPx; }

// ---------------------------------------------------------------------------------------------
//  mouse
// ---------------------------------------------------------------------------------------------
void ParticleTab::onClick(const QPointF& pos, Qt::KeyboardModifiers) {
    switch (m_pick) {
        case PickPoly: {
            const double tol = 8.0 / std::max(1e-6, m_view->screenScale());
            if (m_polyDraft.size() >= 3 && QLineF(pos, m_polyDraft.first()).length() <= tol) { finishPolygon(); return; }
            m_polyDraft << pos;
            break;
        }
        case PickScale: {
            if (!m_haveFirst) { m_first = pos; m_haveFirst = true; break; }
            QPointF b = pos;
            if (std::abs(b.y() - m_first.y()) < 0.05 * std::abs(b.x() - m_first.x())) b.setY(m_first.y());  // nearly horizontal → horizontal
            const double px = QLineF(m_first, b).length();
            m_haveFirst = false;
            if (px < 2) break;
            QDialog dlg(this);
            dlg.setWindowTitle("Scale bar length");
            auto* f = new QFormLayout(&dlg);
            auto* len = dspin(0.0001, 1e6, 1, 4);
            len->setValue(QSettings().value("particles/barLength", 50.0).toDouble());
            auto* unit = combo(kUnits);
            unit->setCurrentIndex(QSettings().value("particles/barUnit", 0).toInt());
            auto* prev = new QLabel;
            f->addRow(new QLabel(QString("Measured bar: %1 px").arg(px, 0, 'f', 1)));
            auto* row = new QWidget;
            auto* rl = new QHBoxLayout(row);
            rl->setContentsMargins(0, 0, 0, 0);
            rl->addWidget(len, 1);
            rl->addWidget(unit);
            f->addRow("Length", row);
            f->addRow(prev);
            auto upd = [&] {
                const double nm = len->value() / kUnitF[unit->currentIndex()];
                prev->setText(QString("→ %1 nm/px, field of view %2 × %3 nm").arg(nm / px, 0, 'g', 5).arg(m_img->width * nm / px, 0, 'g', 4).arg(m_img->height * nm / px, 0, 'g', 4));
            };
            connect(len, &QDoubleSpinBox::valueChanged, &dlg, upd);
            connect(unit, qOverload<int>(&QComboBox::currentIndexChanged), &dlg, upd);
            upd();
            auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            f->addRow(bb);
            connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
            connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
            if (dlg.exec() == QDialog::Accepted) {
                QSettings().setValue("particles/barLength", len->value());
                QSettings().setValue("particles/barUnit", unit->currentIndex());
                setScale(len->value() / kUnitF[unit->currentIndex()] / px);
                m_calSource = QString("measured on the scale bar (%1 px = %2 %3)").arg(px, 0, 'f', 1).arg(len->value()).arg(unit->currentText());
                updateCalLabel();
                if (m_tuning) paramChanged();
            }
            m_tools->button(0)->setChecked(true);
            setPick(PickNone);
            return;
        }
        case PickDelete: deleteAt(pos); break;
        case PickAdd: {
            if (!m_haveFirst) { m_first = pos; m_haveFirst = true; break; }
            m_haveFirst = false;
            addAt(m_first, QLineF(m_first, pos).length());
            break;
        }
        default: break;
    }
    updateHint();
    m_view->update();
}

void ParticleTab::finishPolygon() {
    if (m_polyDraft.size() >= 3) {
        m_poly = m_polyDraft;
        m_rect = {};
        m_view->clearSelections();
        rebuildMask();
        paramChanged();
    }
    m_polyDraft.clear();
    m_tools->button(0)->setChecked(true);
    setPick(PickNone);
}

void ParticleTab::deleteAt(const QPointF& pos) {
    if (m_lab.empty()) return;
    const int w = m_img->width, h = m_img->height;
    const int cx = int(std::lround(pos.x())), cy = int(std::lround(pos.y()));
    if (cx < 0 || cy < 0 || cx >= w || cy >= h) return;
    int id = m_lab[size_t(cy) * w + cx];
    if (!id) {  // most common label in a small neighbourhood
        std::map<int, int> c;
        for (int y = std::max(0, cy - 6); y <= std::min(h - 1, cy + 6); ++y)
            for (int x = std::max(0, cx - 6); x <= std::min(w - 1, cx + 6); ++x)
                if (int v = m_lab[size_t(y) * w + x]) ++c[v];
        int best = 0;
        for (auto [k, n] : c) if (n > best) { best = n; id = k; }
    }
    if (!id) { emit cursorInfo("No object under the cursor"); return; }
    Edit e{false, id, {}};
    for (const auto& o : m_objs)
        if (o.id == id) {
            for (int y = o.y0; y <= o.y1; ++y)
                for (int x = o.x0; x <= o.x1; ++x)
                    if (m_lab[size_t(y) * w + x] == id) { e.px.push_back(y * w + x); m_lab[size_t(y) * w + x] = 0; }
            break;
        }
    if (e.px.empty()) return;
    m_undo.push_back(std::move(e));
    ++m_edits;
    remeasure();
}

void ParticleTab::addAt(const QPointF& c, double r) {
    if (m_lab.empty()) { emit cursorInfo("Run a detection first, then add objects by hand"); return; }
    const int w = m_img->width, h = m_img->height;
    if (r < 1) r = std::sqrt(std::max(3, m_p.det().minAreaPx) / kPi);
    int id = 0;
    for (int32_t v : m_lab) id = std::max(id, int(v));
    ++id;
    Edit e{true, id, {}};
    for (int y = std::max(0, int(c.y() - r) - 1); y <= std::min(h - 1, int(c.y() + r) + 1); ++y)
        for (int x = std::max(0, int(c.x() - r) - 1); x <= std::min(w - 1, int(c.x() + r) + 1); ++x)
            if ((x - c.x()) * (x - c.x()) + (y - c.y()) * (y - c.y()) < r * r && !m_lab[size_t(y) * w + x]) {
                m_lab[size_t(y) * w + x] = id;
                e.px.push_back(y * w + x);
            }
    if (e.px.size() < 2) {
        for (int i : e.px) m_lab[size_t(i)] = 0;
        emit cursorInfo("That area already belongs to another object");
        return;
    }
    m_undo.push_back(std::move(e));
    ++m_edits;
    remeasure();
}

void ParticleTab::undo() {
    if (m_undo.empty()) return;
    const Edit e = std::move(m_undo.back());
    m_undo.pop_back();
    for (int i : e.px) m_lab[size_t(i)] = e.add ? 0 : e.id;
    --m_edits;
    remeasure();
}

// ---------------------------------------------------------------------------------------------
//  running
// ---------------------------------------------------------------------------------------------
void ParticleTab::startRun() {
    readWidgets();
    if (m_watch.isRunning()) { m_pending = true; return; }
    m_run->setText("Running…");
    auto pix = m_pix;
    const int w = m_img->width, h = m_img->height;
    const auto mask = m_mask;
    const Part::Params p = m_p;
    const double nm = m_nmPx;
    m_watch.setFuture(QtConcurrent::run([pix, w, h, mask, p, nm] { return Part::segment(*pix, w, h, mask, p, nm); }));
}

void ParticleTab::runNow() {
    m_tuning = true;
    readWidgets();
    m_watch.waitForFinished();
    applySeg(Part::segment(*m_pix, m_img->width, m_img->height, m_mask, m_p, m_nmPx));
}

void ParticleTab::applySeg(Part::Seg s) {
    m_seg = std::move(s);
    m_lab = m_seg.labels;
    m_undo.clear();
    m_edits = 0;
    m_sigImg.reset();
    m_binImg.reset();
    m_run->setText(QString("Run detection  (Ctrl+R)   ·   %1 ms").arg(m_seg.ms, 0, 'f', 0));
    updateHint();
    remeasure();
    if (m_base != 0) refreshDisplay();  // the original image is already on screen: no texture re-upload per live update
}

void ParticleTab::remeasure() {
    const int w = m_img->width, h = m_img->height;
    const bool grains = m_p.mode == Part::Mode::Grains;
    m_objs = Part::measure(m_lab, w, h, m_nmPx, m_mask, grains);
    if (m_p.mode == Part::Mode::Precipitates) m_prec = Part::precipReport(m_objs, roiAreaNm2(), m_p);
    if (grains) {
        m_astm = Part::astm(m_lab, w, h, m_mask, m_nmPx, m_p.lines, m_p.nLines);
        m_testLines = Part::testLines(m_mask, w, h, m_p.lines, m_p.nLines);
    }
    m_editLbl->setText(QString("%1 manual edit%2").arg(m_edits).arg(m_edits == 1 ? "" : "s"));
    rebuildOutlines();
    refreshResults();
    m_view->update();
    emit selectionChanged();  // main window refreshes Object Properties (object count)
}

// Crack edges between each object and its surroundings, merged into straight runs (vector outlines: crisp at any zoom).
void ParticleTab::rebuildOutlines() {
    const int w = m_img->width, h = m_img->height;
    const bool prec = m_p.mode == Part::Mode::Precipitates, grains = m_p.mode == Part::Mode::Grains;
    const bool byClass = prec && m_colourClass->isChecked();
    m_outlines.assign(m_objs.size(), {});
    const auto& L = m_lab;
#pragma omp parallel for schedule(dynamic, 8)
    for (long k = 0; k < long(m_objs.size()); ++k) {
        const auto& o = m_objs[size_t(k)];
        Outline ol;
        ol.bb = QRectF(o.x0, o.y0, o.x1 - o.x0 + 1, o.y1 - o.y0 + 1);
        ol.color = grains ? (o.interior ? QColor(255, 70, 60) : QColor(255, 150, 120))
                          : byClass ? (o.elongated ? QColor(244, 114, 182) : QColor(34, 211, 238)) : QColor(255, 212, 0);
        auto in = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && L[size_t(y) * w + x] == o.id; };
        // horizontal edges on the line y (between rows y-1 and y)
        for (int y = o.y0; y <= o.y1 + 1; ++y) {
            int start = -1;
            for (int x = o.x0; x <= o.x1 + 1; ++x) {
                const bool e = x <= o.x1 && in(x, y) != in(x, y - 1);
                if (e && start < 0) start = x;
                if (!e && start >= 0) { ol.lines.emplace_back(start, y, x, y); start = -1; }
            }
        }
        for (int x = o.x0; x <= o.x1 + 1; ++x) {
            int start = -1;
            for (int y = o.y0; y <= o.y1 + 1; ++y) {
                const bool e = y <= o.y1 && in(x, y) != in(x - 1, y);
                if (e && start < 0) start = y;
                if (!e && start >= 0) { ol.lines.emplace_back(x, start, x, y); start = -1; }
            }
        }
        m_outlines[size_t(k)] = std::move(ol);
    }
}

void ParticleTab::refreshDisplay() {
    const int w = m_img->width, h = m_img->height;
    auto mk = [&](const auto& src) {
        auto im = std::make_shared<ImageData>();
        im->width = w;
        im->height = h;
        im->scaleX = m_img->scaleX;
        im->scaleY = m_img->scaleY;
        im->px.assign(src.begin(), src.end());
        return im;
    };
    if (m_base == 1 && !m_seg.signal.empty() && !m_sigImg) {
        m_sigImg = mk(m_seg.signal);
        m_sigImg->title = m_img->title + (m_p.mode == Part::Mode::Grains ? " — boundary signal" : " — processed signal");
        const auto lv = Proc::autoLevels(*m_sigImg, 0.5, 99.5);
        m_dispSig = m_disp;
        m_dispSig.vmin = lv.first;
        m_dispSig.vmax = lv.second;
        m_dispSig.gamma = 1;
    }
    if (m_base == 2 && !m_seg.binary.empty() && !m_binImg) {
        m_binImg = mk(m_seg.binary);
        m_binImg->title = m_img->title + " — binary";
        m_dispBin = m_disp;
        m_dispBin.vmin = 0;
        m_dispBin.vmax = 1;
        m_dispBin.gamma = 1;
    }
    m_view->setImage(selectedImage(), selectedDisplay(), true);
}

// ---------------------------------------------------------------------------------------------
//  results
// ---------------------------------------------------------------------------------------------
double ParticleTab::unitFactor() const { return kUnitF[std::clamp(m_unit ? m_unit->currentIndex() : 0, 0, 2)]; }
QString ParticleTab::unitName() const { return kUnits[std::clamp(m_unit ? m_unit->currentIndex() : 0, 0, 2)]; }

std::vector<double> ParticleTab::sizes(QString* label) const {
    const int c = m_sizeCol ? m_sizeCol->currentIndex() : 0;
    if (label) *label = m_p.mode == Part::Mode::Grains && c == 0 ? "Grain size (ECD)" : kSizeCols[c];
    std::vector<double> d;
    for (const auto& o : m_objs) {
        if (m_p.mode == Part::Mode::Grains && !o.interior) continue;  // clipped grains count for N_A, not for the distribution
        d.push_back(c == 0 ? o.dEq : c == 1 ? o.dMeanAxis : c == 2 ? o.dMaj : o.dMin);
    }
    return d;
}

void ParticleTab::refreshResults() {
    if (!m_hist) return;
    QString xl;
    auto d = sizes(&xl);
    const double k = unitFactor();
    const QString u = unitName();
    m_sum = Part::summarise(d, roiAreaNm2(), m_p.mode == Part::Mode::Bubbles ? m_p.thicknessNm : 0);
    ParticleHist::Data hd;
    for (double v : d) hd.d.push_back(v * k);
    hd.xLabel = xl;
    hd.unit = u;
    hd.binMode = m_bins->currentIndex();
    hd.binValue = m_binVal->value();
    hd.percent = m_yMode->currentIndex() == 1;
    hd.logX = m_logX->isChecked();
    hd.fit = m_fit->isChecked();
    hd.lines = m_meanLines->isChecked();
    hd.statsBox = m_statsBox->isChecked();
    hd.haveFit = m_sum.lognormal;
    hd.lnMu = m_sum.lnMu + std::log(k);
    hd.lnSigma = m_sum.lnSigma;
    hd.empty = m_tuning ? "No objects found — lower the threshold offset or the min. area" : "Press Run detection";
    if (m_sum.n) {
        hd.stats << QString("N = %1").arg(m_sum.n)
                 << QString("mean = %1 ± %2 %3").arg(num(m_sum.mean * k, 3), num(m_sum.sd * k, 2), u)
                 << QString("median = %1 %2").arg(num(m_sum.median * k, 3), u);
        if (m_p.mode == Part::Mode::Grains) {
            if (m_astm.plan) hd.stats << QString("G (planimetric) = %1").arg(m_astm.Gplan, 0, 'f', 2);
            if (m_astm.inter) hd.stats << QString("G (intercept) = %1").arg(m_astm.Ginter, 0, 'f', 2);
        } else {
            hd.stats << QString("D₃₂ = %1 %2").arg(num(m_sum.sauter * k, 3), u);
            if (m_sum.lognormal && hd.fit) hd.stats << QString("log-normal: median %1 %2, σ = %3").arg(num(std::exp(m_sum.lnMu) * k, 3), u, num(m_sum.lnSigma, 3));
            if (m_p.mode == Part::Mode::Bubbles && m_sum.numberPerM3 > 0)
                hd.stats << QString("N_v = %1 m⁻³").arg(num(m_sum.numberPerM3, 3)) << QString("ΔV/V = %1 %").arg(num(m_sum.swellingPct, 3));
            if (m_p.mode == Part::Mode::Precipitates) {
                hd.stats << QString("equiaxed %1 · elongated %2").arg(m_prec.nEq).arg(m_prec.nEl);
                if (m_prec.haveThickness) hd.stats << QString("N_v = %1 m⁻³").arg(num(m_prec.numberPerM3, 3)) << QString("f_v = %1 %").arg(num(m_prec.volFracPct, 3));
            }
        }
    }
    m_hist->setData(std::move(hd));
    m_summary->setPlainText(summaryText());
    // table
    const bool grains = m_p.mode == Part::Mode::Grains, prec = m_p.mode == Part::Mode::Precipitates;
    QStringList hdr = {"id", "x (px)", "y (px)", "area (" + u + "²)", "ECD (" + u + ")", "major (" + u + ")", "minor (" + u + ")", "aspect", "circ.", grains ? "edge" : prec ? "class" : "solidity"};
    const int maxRows = 3000;
    const int rows = std::min<int>(int(m_objs.size()), maxRows);
    m_table->setUpdatesEnabled(false);
    m_table->clear();
    m_table->setColumnCount(hdr.size());
    m_table->setHorizontalHeaderLabels(hdr);
    m_table->setRowCount(rows);
    for (int r = 0; r < rows; ++r) {
        const auto& o = m_objs[size_t(r)];
        const QStringList c = {QString::number(o.id), QString::number(o.x, 'f', 1), QString::number(o.y, 'f', 1), num(o.areaNm2 * k * k, 4), num(o.dEq * k, 4),
                               num(o.dMaj * k, 4), num(o.dMin * k, 4), num(o.aspect, 3), num(o.circ, 3),
                               grains ? (o.interior ? "" : "edge") : prec ? (o.elongated ? "elongated" : "equiaxed") : num(o.solidity, 3)};
        for (int j = 0; j < c.size(); ++j) m_table->setItem(r, j, new QTableWidgetItem(c[j]));
    }
    m_table->resizeColumnsToContents();
    m_table->setUpdatesEnabled(true);
    m_table->setToolTip(int(m_objs.size()) > maxRows ? QString("First %1 of %2 objects; the CSV export has all of them.").arg(maxRows).arg(m_objs.size())
                                                     : QString());
}

QString ParticleTab::summaryText() const {
    QStringList L;
    const double k = unitFactor();
    const QString u = unitName();
    L << QString("OpenTEM — %1").arg(Part::modeNames()[int(m_p.mode)]);
    L << QString("Image        : %1 (%2)").arg(m_img->title, m_img->source);
    L << QString("Size         : %1 × %2 px").arg(m_img->width).arg(m_img->height);
    L << QString("Calibration  : %1 nm/px (%2)").arg(m_nmPx, 0, 'g', 6).arg(m_calSource);
    L << QString("Region       : %1, %2 px = %3 µm²").arg(!m_poly.isEmpty() ? QString("polygon, %1 corners").arg(m_poly.size()) : m_rect.isValid() ? QString("rectangle %1,%2 %3×%4").arg(m_rect.x()).arg(m_rect.y()).arg(m_rect.width()).arg(m_rect.height()) : QString("whole image"))
                                                 .arg(m_maskArea, 0, 'f', 0).arg(roiAreaNm2() * 1e-6, 0, 'g', 5);
    if (!m_tuning) { L << "" << "Not measured yet — press Run detection."; return L.join('\n'); }
    L << QString("Detection    : %1 ms, threshold %2 σ, %3 manual edit(s)").arg(m_seg.ms, 0, 'f', 0).arg(m_seg.threshold, 0, 'g', 4).arg(m_edits);
    L << "";
    const auto& s = m_sum;
    QString xl;
    sizes(&xl);
    L << QString("Size measure : %1").arg(xl);
    L << QString("N            : %1%2").arg(s.n).arg(m_p.mode == Part::Mode::Grains ? " (interior grains)" : "");
    if (s.n) {
        L << QString("Mean ± SD    : %1 ± %2 %3").arg(num(s.mean * k, 5), num(s.sd * k, 4), u);
        L << QString("Median       : %1 %2").arg(num(s.median * k, 5), u);
        L << QString("Range        : %1 – %2 %3").arg(num(s.dmin * k, 4), num(s.dmax * k, 4), u);
        L << QString("Sauter D32   : %1 %2").arg(num(s.sauter * k, 5), u);
        if (s.lognormal) L << QString("Log-normal   : median %1 %2, σ_ln %3 (MLE, loc = 0)").arg(num(std::exp(s.lnMu) * k, 5), u, num(s.lnSigma, 4));
        L << QString("Areal density: %1 /µm²").arg(num(s.arealPerUm2, 5));
    }
    if (m_p.mode == Part::Mode::Bubbles && m_p.thicknessNm > 0 && s.n) {
        L << QString("Thickness    : %1 nm").arg(m_p.thicknessNm);
        L << QString("Number dens. : %1 bubbles/m³").arg(num(s.numberPerM3, 5));
        L << QString("Swelling ΔV/V: %1 %  (spheres, no overlap in projection)").arg(num(s.swellingPct, 4));
    }
    if (m_p.mode == Part::Mode::Precipitates) {
        const auto& r = m_prec;
        L << "" << QString("Shape classes: %1 equiaxed, %2 elongated (aspect ≥ %3)").arg(r.nEq).arg(r.nEl).arg(m_p.aspectCut);
        auto ss = [&](const char* name, const Part::SizeStat& z, bool len) {
            if (z.n) L << QString("%1: n %2, mean %3 ± %4, median %5%6").arg(name).arg(z.n).arg(num(z.mean * (len ? k : 1), 4), num(z.sd * (len ? k : 1), 3), num(z.median * (len ? k : 1), 4), len ? " " + u : QString());
        };
        ss("Length (all)      ", r.length, true);
        ss("Width (all)       ", r.width, true);
        ss("ECD (all)         ", r.ecd, true);
        ss("Aspect ratio      ", r.aspect, false);
        ss("ECD equiaxed      ", r.ecdEq, true);
        ss("Length elongated  ", r.lengthEl, true);
        ss("Width elongated   ", r.widthEl, true);
        if (r.nOriented >= 2) L << QString("Alignment R  : %1 (%2), mean axis %3° from horizontal").arg(r.alignR, 0, 'f', 3).arg(r.alignNote).arg(r.meanAngleDeg, 0, 'f', 1);
        if (r.haveThickness) {
            L << QString("Thickness    : %1 nm, effective %2 nm (%3)").arg(m_p.thicknessNm).arg(r.tEff, 0, 'g', 5).arg(m_p.thickCorr ? "t + d corrected" : "uncorrected");
            L << QString("Number dens. : %1 /m³").arg(num(r.numberPerM3, 5));
            L << QString("Volume frac. : %1 % (%2)").arg(num(r.volFracPct, 4), Part::shapeNames()[int(m_p.shape)]);
        }
    }
    if (m_p.mode == Part::Mode::Grains) {
        const auto& a = m_astm;
        L << "" << "ASTM E112";
        L << QString("Grains       : %1 interior + %2 cut by the edge → N_eff %3 (Jeffries)").arg(a.nInterior).arg(a.nBoundary).arg(a.nEff);
        if (a.plan) {
            L << QString("Planimetric  : N_A %1 /mm², mean area %2 µm², mean ECD %3 µm (area-based) → G = %4")
                     .arg(num(a.NA, 5), num(a.meanAreaUm2, 4), num(a.meanEcdUm, 4)).arg(a.Gplan, 0, 'f', 2);
        }
        if (a.inter) {
            L << QString("Intercept    : %1 intercepts on %2 lines (%3), total %4 µm, mean intercept %5 µm → G = %6")
                     .arg(a.nIntercepts).arg(a.nLines).arg(Part::lineNames()[int(m_p.lines)]).arg(num(a.lineLenUm, 4), num(a.meanInterceptUm, 4)).arg(a.Ginter, 0, 'f', 2);
            if (a.ci) L << QString("               95 % CI ± %1 µm, %RA %2 %").arg(num(a.ci95Um, 3)).arg(a.pctRA, 0, 'f', 1);
        }
        if (a.plan && a.inter) L << QString("ΔG           : %1 %2").arg(std::abs(a.Gplan - a.Ginter), 0, 'f', 2).arg(std::abs(a.Gplan - a.Ginter) >= 1 ? "— a whole G apart: check the segmentation" : "(a few tenths is normal)");
        L << QString("Size class   : %1").arg(a.sizeClass);
        if (a.inter && a.nIntercepts < 50) L << "WARNING: fewer than 50 intercepts — use more lines or a larger region.";
        if (a.ci && a.pctRA > 10) L << "WARNING: %RA worse than 10 % — measure more fields.";
        if ((a.plan && (a.Gplan < -3 || a.Gplan > 14)) || (a.inter && (a.Ginter < -3 || a.Ginter > 14)))
            L << "NOTE: G outside −3 … 14 is extrapolation beyond the E112 tables; report the measured size as the primary result.";
    }
    L << "" << "Parameters:" << QString::fromUtf8(QJsonDocument(params()).toJson(QJsonDocument::Indented)).trimmed();
    return L.join('\n');
}

bool ParticleTab::exportCsv(const QString& path, QString* err) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) { if (err) *err = "Could not write " + path; return false; }
    QTextStream t(&f);
    t << "# OpenTEM " << Part::modeNames()[int(m_p.mode)] << "\n";
    t << "# image: " << m_img->title << " (" << m_img->source << ")\n";
    t << "# nm_per_px: " << QString::number(m_nmPx, 'g', 8) << " (" << m_calSource << ")\n";
    t << "# roi_area_px: " << m_maskArea << "  roi_area_nm2: " << QString::number(roiAreaNm2(), 'g', 8) << "\n";
    t << "# manual_edits: " << m_edits << "\n";
    t << "id,x_px,y_px,area_px,area_nm2,d_eq_nm,d_major_nm,d_minor_nm,d_mean_axis_nm,circularity,aspect_ratio,solidity,orientation_deg";
    t << (m_p.mode == Part::Mode::Grains ? ",interior" : m_p.mode == Part::Mode::Precipitates ? ",shape_class" : "") << "\n";
    for (const auto& o : m_objs) {
        t << o.id << ',' << QString::number(o.x, 'f', 2) << ',' << QString::number(o.y, 'f', 2) << ',' << o.areaPx << ','
          << QString::number(o.areaNm2, 'g', 8) << ',' << QString::number(o.dEq, 'g', 8) << ',' << QString::number(o.dMaj, 'g', 8) << ','
          << QString::number(o.dMin, 'g', 8) << ',' << QString::number(o.dMeanAxis, 'g', 8) << ',' << QString::number(o.circ, 'g', 6) << ','
          << QString::number(o.aspect, 'g', 6) << ',' << QString::number(o.solidity, 'g', 6) << ','
          << QString::number(std::fmod(o.orient * 180 / kPi + 90 + 360, 180) - 90, 'f', 2);
        if (m_p.mode == Part::Mode::Grains) t << ',' << (o.interior ? 1 : 0);
        if (m_p.mode == Part::Mode::Precipitates) t << ',' << (o.elongated ? "elongated" : "equiaxed");
        t << "\n";
    }
    return true;
}

bool ParticleTab::exportSummary(const QString& path, QString* err) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) { if (err) *err = "Could not write " + path; return false; }
    f.write(summaryText().toUtf8());
    f.write("\n");
    return true;
}

bool ParticleTab::exportHistogram(const QString& path, QString* err) const { return m_hist->exportTo(path, err); }

QImage ParticleTab::renderAnnotated(int maxWidth) const {
    QImage base = Render::toQImage(*m_img, m_disp).convertToFormat(QImage::Format_RGB32);
    const double s = maxWidth > 0 && base.width() > maxWidth ? double(maxWidth) / base.width() : 1.0;
    if (s < 1) base = base.scaledToWidth(maxWidth, Qt::SmoothTransformation);
    QPainter p(&base);
    drawOverlay(p, QTransform::fromScale(s, s), QRectF(0, 0, base.width(), base.height()));
    p.end();
    return base;
}

void ParticleTab::drawOverlay(QPainter& p, const QTransform& T, const QRectF& vis) const {
    const QRectF visImg = T.inverted().mapRect(vis);
    const double z = T.m11();
    p.save();
    if (m_outline && m_outline->isChecked()) {
        p.setRenderHint(QPainter::Antialiasing, z > 2);
        const double pw = std::clamp(1.2, 1.0, 2.0);
        for (const auto& o : m_outlines) {
            if (!o.bb.intersects(visImg)) continue;
            if (o.bb.width() * z < 1.5 && o.bb.height() * z < 1.5) {  // sub-pixel on screen: a dot
                p.setPen(QPen(o.color, 2));
                p.drawPoint(T.map(o.bb.center()));
                continue;
            }
            QPen pen(o.color, pw);
            pen.setCosmetic(true);
            p.setPen(pen);
            std::vector<QLineF> sl;
            sl.reserve(o.lines.size());
            for (const auto& l : o.lines) sl.push_back(T.map(l));
            p.drawLines(sl.data(), int(sl.size()));
        }
    }
    p.setRenderHint(QPainter::Antialiasing, true);
    if (m_p.mode == Part::Mode::Grains && m_showLines && m_showLines->isChecked()) {
        QPen pen(QColor(80, 200, 255, 200), 1.2);
        pen.setCosmetic(true);
        p.setPen(pen);
        for (const auto& l : m_testLines) {
            QPolygonF q = T.map(l);
            if (m_p.lines == Part::Lines::Circles && !q.isEmpty()) q << q.first();
            p.drawPolyline(q);
        }
    }
    // region outline (the rectangle is drawn by the view itself)
    if (!m_poly.isEmpty()) {
        QPen pen(QColor(120, 255, 140), 1.6, Qt::DashLine);
        pen.setCosmetic(true);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(T.map(m_poly));
    }
    if (!m_polyDraft.isEmpty()) {
        QPen pen(QColor(120, 255, 140), 1.6);
        pen.setCosmetic(true);
        p.setPen(pen);
        p.drawPolyline(T.map(m_polyDraft));
        p.setBrush(QColor(120, 255, 140));
        for (const auto& q : m_polyDraft) p.drawEllipse(T.map(q), 3, 3);
        p.setBrush(Qt::NoBrush);
    }
    if (m_haveFirst) {
        p.setPen(QPen(QColor(255, 80, 200), 2));
        const QPointF c = T.map(m_first);
        p.drawLine(c + QPointF(-7, 0), c + QPointF(7, 0));
        p.drawLine(c + QPointF(0, -7), c + QPointF(0, 7));
    }
    p.restore();
}

void ParticleTab::setShow(int i) { m_show->setCurrentIndex(std::clamp(i, 0, 2)); }
int ParticleTab::showIndex() const { return m_show->currentIndex(); }
void ParticleTab::nudgeOffset(int dir) { m_qOff->setValue(m_qOff->value() + dir * m_offStep->value()); }
void ParticleTab::resetOffset() { m_qOff->setValue(0); }
void ParticleTab::runDetection() { m_tuning = true; startRun(); }
