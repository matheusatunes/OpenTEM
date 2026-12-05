#include "SignalTab.h"
#include "Theme.h"
#include "ImageView.h"
#include "ProcessingPanel.h"
#include "SpectrumView.h"
#include "core/Processing.h"
#include "core/Colormaps.h"
#include "io/VeloxEmd.h"
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QSignalBlocker>
#include <QSplitter>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrent>

SignalTab::SignalTab(VeloxEmd* emd, int sig, ImagePtr first, QWidget* parent) : QWidget(parent), m_emd(emd), m_sig(sig) {
    buildImageUi();
    // no VeloxEmd behind the image (e.g. a Gatan .dm3/.dm4 file): single frame, complex if the data is
    const int frames = emd ? emd->signalList()[size_t(sig)].frames : 1;
    const bool complex = emd ? emd->signalList()[size_t(sig)].complex : (first && first->isComplex());
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(8, 2, 8, 2);
    if (frames > 1) {
        m_avg = new QCheckBox("Average all frames");
        m_avg->setChecked(frames <= 100);  // averaging a long movie would read the whole file
        m_frame = new QSlider(Qt::Horizontal);
        m_frame->setRange(0, frames - 1);
        m_frame->setEnabled(frames > 100);
        m_frameLabel = new QLabel(QString("%1 frames").arg(frames));
        bar->addWidget(m_avg);
        bar->addWidget(m_frame, 1);
        bar->addWidget(m_frameLabel);
        connect(m_avg, &QCheckBox::toggled, this, [this](bool a) { m_frame->setEnabled(!a); loadFrame(); });
        connect(m_frame, &QSlider::valueChanged, this, [this] { loadFrame(); });
    }
    if (complex) {
        m_complexMode = new QComboBox;
        m_complexMode->addItems({"Colour wheel", "Magnitude", "Direction (phase)", "Real (x)", "Imaginary (y)"});
        bar->addWidget(new QLabel("Display:"));
        bar->addWidget(m_complexMode);
        bar->addStretch();
        connect(m_complexMode, &QComboBox::currentIndexChanged, this, [this] { setRaw(m_raw, true, true); emit imageReplaced(); });
    }
    if (bar->count() > 0) static_cast<QVBoxLayout*>(layout())->insertLayout(0, bar);
    else delete bar;
    const QString t = emd ? emd->signalList()[size_t(sig)].title : (first ? first->title : QString());
    if (t.contains("iDPC", Qt::CaseInsensitive) || t.contains("dDPC", Qt::CaseInsensitive) || t == "A-C" || t == "B-D" || t == "A - C" || t == "B - D")
        m_disp.colormap = Colormaps::indexOf("RdBu (diverging)");
    setRaw(std::move(first), true, false);
}

SignalTab::SignalTab(const QString& opId, const QVariantMap& params, ImagePtr input, const QRect& roi, int colormap, QWidget* parent)
    : QWidget(parent), m_opId(opId), m_params(params), m_input(std::move(input)), m_roi(roi) {
    buildImageUi();
    m_disp.colormap = colormap;
    m_busy = new QLabel("Processing…", this);
    m_busy->setStyleSheet(Theme::css("background: rgba(23,74,98,220); color: white; padding: 4px 10px; border-radius: 6px;"));
    m_busy->hide();
    connect(&m_watcher, &QFutureWatcher<ImagePtr>::finished, this, [this] {
        ImagePtr r = m_watcher.result();
        bool first = !m_raw;
        if (r) {
            const Ops::Def* d = Ops::find(m_opId);
            r->title = d ? Ops::describe(*d, m_params) : m_opId;
            r->source = m_input->source;
            r->properties = {{"§Processed image", ""}, {"Operation", r->title}, {"Source", m_input->title + " — " + m_input->source}};
            setRaw(r, first || (d && d->id == "fft"), !first);
            emit imageReplaced();
            emit titleChanged();
        }
        if (m_pending) {
            m_pending = false;
            recompute();
        } else {
            m_busy->hide();
        }
    });
    recompute();
}

SignalTab::SignalTab(ImagePtr fixed, int colormap, QWidget* parent) : QWidget(parent) {
    buildImageUi();
    m_disp.colormap = colormap;
    setRaw(std::move(fixed), true, false);
}

SignalTab::SignalTab(SpectrumPtr spec, QWidget* parent) : QWidget(parent), m_spectrum(std::move(spec)) {
    m_spec = new SpectrumView(this);
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->addWidget(m_spec);
    m_spec->setSpectrum(m_spectrum);
}

void SignalTab::buildImageUi() {
    m_view = new ImageView(this);
    m_split = new QSplitter(Qt::Horizontal, this);
    m_split->addWidget(m_view);
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    l->addWidget(m_split, 1);
}

void SignalTab::startLiveCrop() {
    if (!m_view) return;
    if (!m_cropPanel) {
        m_cropPanel = new QWidget;
        auto* v = new QVBoxLayout(m_cropPanel);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(0);
        auto* hdr = new QHBoxLayout;
        hdr->setContentsMargins(6, 3, 6, 3);
        m_cropTitle = new QLabel;
        m_cropTitle->setStyleSheet(Theme::css("color:white; background:#1f6f93; padding:3px 8px; border-radius:4px; font-weight:600;"));
        auto* toTab = new QPushButton("Open as tab");
        toTab->setToolTip("Freeze this crop into its own tab (for processing and export)");
        auto* close = new QPushButton("✕");
        close->setFixedWidth(28);
        hdr->addWidget(m_cropTitle);
        hdr->addStretch();
        hdr->addWidget(toTab);
        hdr->addWidget(close);
        v->addLayout(hdr);
        m_cropView = new ImageView;
        v->addWidget(m_cropView, 1);
        m_split->addWidget(m_cropPanel);
        m_split->setSizes({m_split->width() / 2, m_split->width() / 2});
        ++m_cropNo;
        connect(m_view, &ImageView::roiChanged, this, &SignalTab::updateCrop);
        connect(close, &QPushButton::clicked, this, &SignalTab::stopLiveCrop);
        connect(toTab, &QPushButton::clicked, this, [this] {
            if (!m_crop) return;
            auto img = std::make_shared<ImageData>(*m_crop);
            emit openImage(img, m_disp.colormap);
        });
        emit cropViewCreated(m_cropView);
    }
    m_view->setRoiLabel(QString("Crop#%1").arg(m_cropNo));
    updateCrop();
}

void SignalTab::stopLiveCrop() {
    if (!m_cropPanel) return;
    disconnect(m_view, &ImageView::roiChanged, this, &SignalTab::updateCrop);
    m_view->setRoiLabel(QString());
    m_cropPanel->deleteLater();
    m_cropPanel = nullptr;
    m_cropView = nullptr;
    m_crop.reset();
}

void SignalTab::updateCrop() {
    if (!m_cropView || !m_shown) return;
    QRect r = m_view->roi();
    if (r.isNull()) return;
    ImagePtr src = m_disp.colorWheel && m_raw ? m_raw : m_shown;
    auto c = Proc::crop(*src, r);
    if (!c) return;
    c->title = QString("Crop#%1(%2)").arg(m_cropNo).arg(m_shown->title);
    c->properties = m_shown->properties;
    c->properties.prepend({"Crop origin (x, y)", QString("%1, %2").arg(r.x()).arg(r.y())});
    c->meta = m_shown->meta;
    bool sizeChanged = !m_crop || m_crop->width != c->width || m_crop->height != c->height;
    m_crop = c;
    m_cropView->setImage(c, m_disp, !sizeChanged);
    m_cropTitle->setText(QString("%1: %2   %3 × %4 px").arg(m_letter, c->title).arg(c->width).arg(c->height));
}

// ---------------------------------------------------------------- side view
void SignalTab::startSideView(const QString& opId) {
    if (!m_view) return;
    if (!m_sidePanel) {
        m_sidePanel = new QWidget;
        auto* v = new QVBoxLayout(m_sidePanel);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(0);
        auto* hdr = new QHBoxLayout;
        hdr->setContentsMargins(6, 3, 6, 3);
        auto* pc = new PopupCombo;
        m_sideCombo = pc;
        m_sideCombo->setObjectName("sideCombo");
        m_sideCombo->setMaxVisibleItems(30);
        m_sideCombo->setToolTip("Right half: another open tab (any image or map, in any experiment), or an operation run live on this\n"
                                "image (default settings; FFTs use the rectangle selection if there is one).\n"
                                "'Open as tab' makes the operation a processed tab whose settings you can change.");
        pc->beforePopup = [this] { fillSideCombo(); };
        fillSideCombo();
        m_sideInfo = new QLabel;
        m_sideInfo->setStyleSheet(Theme::css("color:#8a98ad;"));
        auto* toTab = m_sideToTab = new QPushButton("Open as tab");
        toTab->setToolTip("Open this operation as a processed tab (its settings can then be changed in Processing Settings)");
        auto* close = new QPushButton("✕");
        close->setFixedWidth(28);
        close->setToolTip("Close the side view");
        hdr->addWidget(m_sideCombo, 1);
        hdr->addWidget(m_sideInfo);
        hdr->addWidget(toTab);
        hdr->addWidget(close);
        v->addLayout(hdr);
        m_sideView = new ImageView;
        v->addWidget(m_sideView, 1);
        m_split->addWidget(m_sidePanel);
        m_split->setSizes(QList<int>(m_split->count(), 1000));
        m_sideW = new QFutureWatcher<ImagePtr>(this);
        connect(m_sideW, &QFutureWatcher<ImagePtr>::finished, this, [this] {
            ImagePtr r = m_sideW->result();
            if (m_sideView && r) {
                const Ops::Def* d = Ops::find(m_sideOp);
                r->title = d ? Ops::describe(*d, Ops::defaults(*d)) : m_sideOp;
                if (r->properties.isEmpty()) r->properties = {{"§Side view", ""}, {"Operation", r->title}, {"Source", m_shown ? m_shown->title : QString()}};
                DisplayParams dp;
                dp.colormap = m_disp.colormap;
                const bool fft = m_sideOp == "fft" || m_sideOp == "autocorr";
                if (r->isComplex()) {  // e.g. gradient direction: colour wheel
                    dp.colorWheel = true;
                    const auto lv = Proc::autoLevels(*Proc::complexPart(*r, 0), 0.1, 99.9);
                    dp.vmin = lv.first; dp.vmax = lv.second;
                } else {
                    const auto lv = fft ? Proc::autoLevels(*r, 30.0, 99.98) : Proc::autoLevels(*r, 0.1, 99.9);
                    dp.vmin = lv.first; dp.vmax = lv.second;
                }
                const bool keep = m_side && m_side->width == r->width && m_side->height == r->height;
                m_side = r;
                // same geometry: zoom and pan with the image; an FFT is a different space, it keeps its own view
                m_sideView->setSyncGroup(fft || r->width != m_shown->width || r->height != m_shown->height ? nullptr : m_view->syncGroup());
                m_sideView->setImage(r, dp, keep);
                m_sideInfo->setText(fft && !m_view->roi().isNull() ? QString("of the selection %1 × %2 px").arg(m_view->roi().width()).arg(m_view->roi().height()) : QString());
            } else if (m_sideInfo) {
                m_sideInfo->setText("cannot run on this image");
            }
            if (m_sidePending) { m_sidePending = false; updateSide(); }
        });
        connect(m_sideCombo, &QComboBox::activated, this, [this](int i) {
            const QString key = m_sideCombo->itemData(i).toString();
            if (key == "none") return;
            if (key.startsWith("tab:")) {
                const int k = key.mid(4).toInt();
                if (k >= 0 && k < m_ext.size()) showSideExt(m_ext[k]);
                return;
            }
            disconnect(m_sideExtConn);
            m_sideExt = ExtSource{};
            m_sideOp = key.mid(3);
            m_side.reset();
            updateSide();
        });
        connect(this, &SignalTab::imageReplaced, this, &SignalTab::updateSide);
        connect(m_view, &ImageView::roiChanged, this, [this] { if (const Ops::Def* d = Ops::find(m_sideOp); d && d->usesRoi) updateSide(); });
        connect(close, &QPushButton::clicked, this, &SignalTab::stopSideView);
        connect(toTab, &QPushButton::clicked, this, [this] { if (!m_sideOp.isEmpty()) emit processRequested(m_sideOp); });
        emit cropViewCreated(m_sideView);  // wiring (copy, export, properties) as for the crop view
    }
    if (opId.startsWith("tab=")) {  // a tab by title (test hook BV_SIDE="tab=B: BF")
        fillSideCombo();
        for (const ExtSource& e : m_ext)
            if (e.title == opId.mid(4) || e.title.endsWith("› " + opId.mid(4))) { showSideExt(e); return; }
    }
    m_sideOp = opId;
    m_sideCombo->setCurrentIndex(std::max(0, m_sideCombo->findData("op:" + opId)));
    m_sideOp = m_sideCombo->currentData().toString().mid(3);
    m_side.reset();
    updateSide();
}

void SignalTab::fillSideCombo() {
    if (!m_sideCombo) return;
    const QSignalBlocker b(m_sideCombo);
    const QString cur = m_sideOp.isEmpty() ? QString() : "op:" + m_sideOp;
    m_ext = extSources(this);
    m_sideCombo->clear();
    int sel = -1;
    for (int k = 0; k < m_ext.size(); ++k) {
        m_sideCombo->addItem("Tab › " + m_ext[k].title, QString("tab:%1").arg(k));
        if (cur.isEmpty() && m_sideExt.title == m_ext[k].title) sel = m_sideCombo->count() - 1;
    }
    if (!m_ext.isEmpty()) m_sideCombo->insertSeparator(m_sideCombo->count());
    for (const Ops::Def& d : Ops::all())
        if (!d.needsRoi && d.id != "crop") {
            m_sideCombo->addItem(QString("%1 › %2").arg(QString(d.menu).replace("&&", "&"), d.name), "op:" + d.id);
            if ("op:" + d.id == cur) sel = m_sideCombo->count() - 1;
        }
    if (sel < 0 && m_sideOp.isEmpty() && !m_sideExt.title.isEmpty()) {  // the tab shown is closed: keep its name visible
        m_sideCombo->insertItem(0, "Tab › " + m_sideExt.title + " (closed)", "none");
        sel = 0;
    }
    m_sideCombo->setCurrentIndex(std::max(0, sel));
}

void SignalTab::showSideExt(const ExtSource& e) {
    disconnect(m_sideExtConn);
    m_sideOp.clear();
    m_sideExt = e;
    if (auto* st = qobject_cast<SignalTab*>(e.live.data()))  // follows that tab's frames / recomputations
        m_sideExtConn = connect(st, &SignalTab::imageReplaced, this, [this] { if (m_sideOp.isEmpty()) showSideExt(m_sideExt); });
    if (m_sideToTab) m_sideToTab->setEnabled(false);  // already a tab
    ImagePtr img = e.image ? e.image() : nullptr;
    if (!img || !m_sideView) { if (m_sideInfo) m_sideInfo->setText("nothing to show"); return; }
    const bool keep = m_side && m_side->width == img->width && m_side->height == img->height;
    m_side = img;
    // the same field of view is assumed for linked zoom: images of the same size (e.g. HAADF + BF of one scan) follow each other
    m_sideView->setSyncGroup(m_shown && img->width == m_shown->width && img->height == m_shown->height ? m_view->syncGroup() : nullptr);
    m_sideView->setImage(img, e.display ? e.display() : DisplayParams{}, keep);
    m_sideInfo->setText(m_shown && (img->width != m_shown->width || img->height != m_shown->height)
                            ? QString("%1 × %2 px (own zoom)").arg(img->width).arg(img->height) : QString());
    fillSideCombo();
}

void SignalTab::stopSideView() {
    if (!m_sidePanel) return;
    disconnect(this, &SignalTab::imageReplaced, this, &SignalTab::updateSide);
    m_sidePanel->deleteLater();
    m_sidePanel = nullptr;
    m_sideView = nullptr;
    m_sideCombo = nullptr;
    m_sideInfo = nullptr;
    m_sideToTab = nullptr;
    m_side.reset();
    // m_sideW stays (a running job finishes into a null view and is ignored)
}

void SignalTab::updateSide() {
    if (!m_sideView || !m_shown || m_sideOp.isEmpty()) return;
    if (m_sideW->isRunning()) { m_sidePending = true; return; }
    const Ops::Def* d = Ops::find(m_sideOp);
    if (!d) return;
    if (m_sideToTab) m_sideToTab->setEnabled(true);
    m_sideInfo->setText("computing…");
    auto fn = d->run;
    const QVariantMap p = Ops::defaults(*d);
    const QRect roi = d->usesRoi ? m_view->roi() : QRect();
    ImagePtr in = m_shown;
    m_sideW->setFuture(QtConcurrent::run([fn, in, p, roi]() -> ImagePtr { return fn(*in, p, roi); }));
}

QString SignalTab::title() const {
    QString t = m_spectrum ? m_spectrum->title : m_shown ? m_shown->title : m_input ? m_input->title : QString("…");
    return m_letter.isEmpty() ? t : m_letter + ": " + t;
}

void SignalTab::setDisplay(const DisplayParams& d) {
    m_disp = d;
    if (m_view) m_view->setDisplay(d);
    if (m_cropView) m_cropView->setDisplay(d);
}

void SignalTab::setRaw(ImagePtr img, bool autoLevels, bool keepView) {
    if (!img) return;
    m_raw = img;
    m_disp.colorWheel = false;
    if (img->isComplex()) {
        int mode = m_complexMode ? m_complexMode->currentIndex() : 0;
        if (mode == 0) {
            m_shown = Proc::complexPart(*img, 0);  // magnitude for histogram/processing
            m_disp.colorWheel = true;
        } else {
            static const int map[] = {0, 0, 1, 2, 3};
            m_shown = Proc::complexPart(*img, map[mode]);
        }
        m_shown->title = img->title;
        m_shown->source = img->source;
        m_shown->properties = img->properties;
        m_shown->scaleX = img->scaleX;
        m_shown->scaleY = img->scaleY;
    } else {
        m_shown = img;
    }
    if (autoLevels) {
        bool fft = m_opId == "fft";
        auto lv = fft ? Proc::autoLevels(*m_shown, 30.0, 99.98) : Proc::autoLevels(*m_shown, 0.1, 99.9);
        m_disp.vmin = lv.first;
        m_disp.vmax = lv.second;
        m_disp.gamma = 1.0;
    }
    // The view needs the complex data for colour-wheel rendering.
    m_view->setImage(m_disp.colorWheel ? m_raw : m_shown, m_disp, keepView);
}

void SignalTab::loadFrame() {
    if (!m_emd) return;
    int frame = (m_avg && m_avg->isChecked()) ? -1 : (m_frame ? m_frame->value() : 0);
    if (m_frameLabel && m_frame)
        m_frameLabel->setText(frame < 0 ? QString("%1 frames").arg(m_frame->maximum() + 1) : QString("frame %1 / %2").arg(frame + 1).arg(m_frame->maximum() + 1));
    ImagePtr img = m_emd->loadImage(m_sig, frame);
    if (img) {
        setRaw(img, false, true);
        emit imageReplaced();
    }
}

void SignalTab::setParams(const QVariantMap& p) {
    m_params = p;
    recompute();
}

void SignalTab::recompute() {
    if (m_watcher.isRunning()) {
        m_pending = true;
        return;
    }
    const Ops::Def* d = Ops::find(m_opId);
    if (!d || !m_input) return;
    m_busy->move(12, 12);
    m_busy->show();
    m_busy->raise();
    ImagePtr in = m_input;
    QVariantMap p = m_params;
    QRect roi = m_roi;
    auto fn = d->run;
    m_watcher.setFuture(QtConcurrent::run([fn, in, p, roi]() -> ImagePtr { return fn(*in, p, roi); }));
}
