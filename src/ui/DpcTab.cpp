#include "DpcTab.h"
#include "ImageView.h"
#include "Theme.h"
#include "core/Colormaps.h"
#include "core/Processing.h"
#include "core/Units.h"
#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>
#include <cmath>

// ============================================================ AngleBar
AngleBar::AngleBar(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(46);
    setCursor(Qt::CrossCursor);
    setToolTip("Click and drag to set the active segment's angle range");
}
double AngleBar::xToAngle(double x) const {
    double lo = m_use360 ? 0 : -180;
    return lo + std::clamp((x - 6) / (width() - 12), 0.0, 1.0) * 360.0;
}
double AngleBar::angleToX(double a) const {
    double lo = m_use360 ? 0 : -180;
    return 6 + (a - lo) / 360.0 * (width() - 12);
}
void AngleBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF bar(6, 4, width() - 12, 22);
    QImage g(256, 1, QImage::Format_RGB32);
    for (int i = 0; i < 256; ++i) g.setPixel(i, 0, Dpc::hueColor((m_use360 ? 0 : -180) + i / 255.0 * 360, m_use360).rgb());
    p.drawImage(bar, g);
    for (size_t i = 0; i < m_segs.size(); ++i) {
        const auto& s = m_segs[i];
        double x0 = angleToX(std::min(s.lo, s.hi)), x1 = angleToX(std::max(s.lo, s.hi));
        QColor c = s.color;
        c.setAlpha(90);
        p.fillRect(QRectF(x0, bar.top(), x1 - x0, bar.height()), c);
        bool act = int(i) == m_active;
        p.setPen(QPen(s.color, act ? 2.5 : 1.2, act ? Qt::SolidLine : Qt::DashLine));
        p.drawLine(QPointF(x0, bar.top() - 2), QPointF(x0, bar.bottom() + 2));
        p.drawLine(QPointF(x1, bar.top() - 2), QPointF(x1, bar.bottom() + 2));
        if (act) {
            p.setBrush(s.color);
            p.setPen(Qt::NoPen);
            double m = (x0 + x1) / 2;
            p.drawPolygon(QPolygonF({QPointF(m - 5, bar.top()), QPointF(m + 5, bar.top()), QPointF(m, bar.top() + 7)}));
        }
    }
    p.setPen(QPen(Theme::line(), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(bar);
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    p.setFont(f);
    p.setPen(Theme::textDim());
    for (int k = 0; k <= 4; ++k) {
        double a = (m_use360 ? 0 : -180) + k * 90;
        double x = angleToX(a);
        p.drawText(QRectF(x - 24, bar.bottom() + 2, 48, 14), Qt::AlignHCenter, QString("%1°").arg(a));
    }
}
void AngleBar::mousePressEvent(QMouseEvent* e) {
    m_dragging = true;
    m_dragStart = xToAngle(e->position().x());
    emit dragged(m_dragStart, m_dragStart);
}
void AngleBar::mouseMoveEvent(QMouseEvent* e) {
    if (!m_dragging) return;
    double a = xToAngle(e->position().x());
    emit dragged(std::round(std::min(a, m_dragStart) * 10) / 10, std::round(std::max(a, m_dragStart) * 10) / 10);
}
void AngleBar::mouseReleaseEvent(QMouseEvent*) {
    m_dragging = false;
    emit released();
}

// ============================================================ DpcTab
static const QColor kSegColors[] = {QColor("#e6194b"), QColor("#4363d8"), QColor("#3cb44b"), QColor("#f58231"),
                                    QColor("#911eb4"), QColor("#42d4f4"), QColor("#f032e6"), QColor("#bfef45")};

DpcTab::DpcTab(ImagePtr c, const QString& source, QWidget* parent) : QWidget(parent), m_src(std::move(c)), m_source(source) {
    m_dispMag.colormap = Colormaps::indexOf("Inferno");
    m_dispAng.colormap = Colormaps::indexOf("HSV (cyclic)");
    m_segs.push_back({-30, 30, kSegColors[0]});
    buildUi();
    recompute();
}

QList<ImageView*> DpcTab::views() const {
    QList<ImageView*> v;
    for (auto* x : m_views) v << x;
    return v;
}

void DpcTab::buildUi() {
    // ---- panels
    auto* panelArea = new QWidget;
    m_grid = new QGridLayout(panelArea);
    m_grid->setContentsMargins(4, 4, 4, 4);
    m_grid->setSpacing(6);
    const char* names[] = {"Magnitude", "Angle", "Magnitude + angle", "Segmentation"};
    for (int i = 0; i < 4; ++i) {
        m_boxes[i] = new QWidget;
        auto* l = new QVBoxLayout(m_boxes[i]);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(2);
        m_titles[i] = new QLabel(QString("<b>%1</b>").arg(names[i]));
        m_titles[i]->setStyleSheet(Theme::css("color:#d8e0ec; padding:2px 4px;"));
        m_views[i] = new ImageView;
        l->addWidget(m_titles[i]);
        l->addWidget(m_views[i], 1);
        connect(m_views[i], &ImageView::activated, this, [this, i] {
            if (i == Mag || i == Ang) { m_focus = i; emit selectionChanged(); }
        });
    }
    // ---- controls
    auto* ctrl = new QWidget;
    auto* cl = new QVBoxLayout(ctrl);
    cl->setContentsMargins(6, 6, 6, 6);
    auto group = [&](const QString& t) {
        auto* g = new QGroupBox(t);
        g->setStyleSheet(Theme::css("QGroupBox { color:#3fd3ff; font-weight:600; border:1px solid #334052; border-radius:6px; margin-top:10px; padding-top:6px; }"
                         "QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; }"));
        cl->addWidget(g);
        return g;
    };
    // Display
    {
        auto* g = group("Display");
        auto* f = new QFormLayout(g);
        m_sigma = new QDoubleSpinBox;
        m_sigma->setRange(0, 15);
        m_sigma->setSingleStep(0.5);
        m_sigma->setSuffix(" px");
        m_sigma->setKeyboardTracking(false);
        m_sigma->setToolTip("Gaussian blur of magnitude and (circularly) of direction");
        f->addRow("Gaussian blur σ", m_sigma);
        m_range = new QButtonGroup(this);
        auto* r1 = new QRadioButton("−180° to +180°");
        auto* r2 = new QRadioButton("0° to 360°");
        r1->setChecked(true);
        m_range->addButton(r1, 0);
        m_range->addButton(r2, 1);
        auto* rr = new QHBoxLayout;
        rr->addWidget(r1);
        rr->addWidget(r2);
        f->addRow("Angle range", rr);
        connect(m_sigma, &QDoubleSpinBox::valueChanged, this, [this] { m_timer.start(); });
        connect(m_range, &QButtonGroup::idClicked, this, [this] {
            bool u = m_range->checkedId() == 1;
            m_dispAng.vmin = u ? 0 : -180;
            m_dispAng.vmax = u ? 360 : 180;
            m_bar->setRange(u);
            m_timer.start();
        });
    }
    // Vector field
    {
        auto* g = group("Vector field (magnitude + direction)");
        auto* v = new QVBoxLayout(g);
        const char* labels[] = {"Magnitude", "Angle", "Magnitude + angle together (hue = angle, brightness = magnitude)", "Segmentation"};
        for (int i = 0; i < 4; ++i) {
            m_show[i] = new QCheckBox(labels[i]);
            m_show[i]->setChecked(i < 3);
            if (i < 3) v->addWidget(m_show[i]);
            connect(m_show[i], &QCheckBox::toggled, this, &DpcTab::refreshPanels);
        }
        m_bright = new QCheckBox("Brightness ∝ magnitude");
        m_bright->setChecked(true);
        m_bright->setStyleSheet(Theme::css("margin-left:18px;"));
        v->addWidget(m_bright);
        m_arrowsOn = new QCheckBox("Draw arrows");
        v->addWidget(m_arrowsOn);
        auto* f = new QFormLayout;
        m_arrowsWhere = new QComboBox;
        m_arrowsWhere->addItems({"Combined panel", "Magnitude panel", "Angle panel", "All"});
        f->addRow("Arrows on", m_arrowsWhere);
        m_step = new QSpinBox;
        m_step->setRange(4, 512);
        m_step->setSingleStep(4);
        m_step->setValue(32);
        m_step->setSuffix(" px");
        f->addRow("One arrow every", m_step);
        m_len = new QDoubleSpinBox;
        m_len->setRange(0.2, 3);
        m_len->setSingleStep(0.1);
        m_len->setValue(1.0);
        f->addRow("Arrow length", m_len);
        m_thick = new QDoubleSpinBox;
        m_thick->setRange(0.3, 4);
        m_thick->setSingleStep(0.1);
        m_thick->setValue(1.0);
        f->addRow("Arrow thickness", m_thick);
        m_style = new QComboBox;
        m_style->addItems(Dpc::arrowStyleNames());
        f->addRow("Arrow style", m_style);
        v->addLayout(f);
        auto* h = new QHBoxLayout;
        m_prop = new QCheckBox("Length ∝ magnitude");
        m_prop->setChecked(true);
        m_colorBtn = new QPushButton;
        m_colorBtn->setFixedSize(34, 22);
        m_colorBtn->setStyleSheet(Theme::css("background:white; border:1px solid #8a98ad; border-radius:4px;"));
        h->addWidget(m_prop);
        h->addStretch();
        h->addWidget(new QLabel("Colour"));
        h->addWidget(m_colorBtn);
        v->addLayout(h);
        m_flip = new QCheckBox("Flip y direction (if arrows disagree with Velox)");
        v->addWidget(m_flip);
        for (auto* cb : {m_bright, m_arrowsOn, m_prop, m_flip}) connect(cb, &QCheckBox::toggled, this, [this] { updateArrows(); refreshPanels(); });
        connect(m_arrowsWhere, &QComboBox::currentIndexChanged, this, &DpcTab::refreshPanels);
        connect(m_step, &QSpinBox::valueChanged, this, [this] { updateArrows(); refreshPanels(); });
        for (auto* sb : {m_len, m_thick}) connect(sb, &QDoubleSpinBox::valueChanged, this, &DpcTab::refreshPanels);
        connect(m_style, &QComboBox::currentIndexChanged, this, &DpcTab::refreshPanels);
        connect(m_colorBtn, &QPushButton::clicked, this, [this] {
            QColor c = QColorDialog::getColor(m_arrowColor, this, "Arrow colour");
            if (!c.isValid()) return;
            m_arrowColor = c;
            m_colorBtn->setStyleSheet(Theme::css(QString("background:%1; border:1px solid #8a98ad; border-radius:4px;").arg(c.name())));
            refreshPanels();
        });
    }
    // Segmentation
    {
        auto* g = group("Phase segmentation");
        auto* v = new QVBoxLayout(g);
        m_segOn = new QCheckBox("Enable segmentation (adds the Segmentation panel)");
        v->addWidget(m_segOn);
        auto* f = new QFormLayout;
        m_opacity = new QDoubleSpinBox;
        m_opacity->setRange(0, 1);
        m_opacity->setSingleStep(0.05);
        m_opacity->setValue(1.0);
        f->addRow("Overlay opacity", m_opacity);
        m_paint = new QComboBox;
        m_paint->addItems({"Pixel hue (direction colour)", "Segment colour"});
        f->addRow("Paint with", m_paint);
        v->addLayout(f);
        m_picker = new QCheckBox("Rectangle on angle map → new segment (2nd–98th percentile)");
        m_picker->setToolTip("Press R and drag a rectangle on the Angle panel");
        v->addWidget(m_picker);
        v->addWidget(new QLabel(Theme::css("<span style='color:#8a98ad'>Or click & drag on the hue scale:</span>")));
        m_bar = new AngleBar;
        v->addWidget(m_bar);
        m_segBox = new QWidget;
        m_segList = new QVBoxLayout(m_segBox);
        m_segList->setContentsMargins(0, 0, 0, 0);
        m_segList->setSpacing(2);
        v->addWidget(m_segBox);
        auto* add = new QPushButton("+ Add interval");
        v->addWidget(add);
        connect(m_segOn, &QCheckBox::toggled, this, &DpcTab::refreshPanels);
        connect(m_opacity, &QDoubleSpinBox::valueChanged, this, &DpcTab::refreshPanels);
        connect(m_paint, &QComboBox::currentIndexChanged, this, &DpcTab::refreshPanels);
        connect(add, &QPushButton::clicked, this, [this] {
            m_segs.push_back({-30, 30, kSegColors[m_segs.size() % 8]});
            m_active = int(m_segs.size()) - 1;
            rebuildSegmentRows();
            refreshPanels();
        });
        connect(m_bar, &AngleBar::dragged, this, [this](double lo, double hi) {
            if (m_active < 0 || m_active >= int(m_segs.size())) return;
            m_segs[size_t(m_active)].lo = lo;
            m_segs[size_t(m_active)].hi = hi;
            m_bar->setSegments(segments(), m_active);
        });
        // Queued: let the mouse release (and its implicit pointer grab) finish before
        // showing a GL panel / re-laying out the grid. Doing that synchronously inside
        // the release handler crashed the NVIDIA X driver (Xorg SIGSEGV in nvidia_drv.so).
        connect(m_bar, &AngleBar::released, this, [this] {
            rebuildSegmentRows();
            { QSignalBlocker b(m_segOn); m_segOn->setChecked(true); }
            refreshPanels();
        }, Qt::QueuedConnection);
        connect(m_views[Ang], &ImageView::roiCommitted, this, [this](const QRect& r) {
            if (!m_picker->isChecked() || !m_f.angle) return;
            auto pr = Dpc::anglePercentiles(*m_f.angle, r);
            m_segs.push_back({std::round(pr.first * 10) / 10, std::round(pr.second * 10) / 10, kSegColors[m_segs.size() % 8]});
            m_active = int(m_segs.size()) - 1;
            m_views[Ang]->clearSelections();
            rebuildSegmentRows();
            { QSignalBlocker b(m_segOn); m_segOn->setChecked(true); }
            refreshPanels();
        }, Qt::QueuedConnection);
        connect(m_picker, &QCheckBox::toggled, this, [this](bool on) { if (on) m_views[Ang]->setTool(ImageView::Rect); });
    }
    cl->addStretch();
    auto* scroll = new QScrollArea;
    scroll->setWidget(ctrl);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumWidth(360);
    scroll->setMaximumWidth(460);

    auto* split = new QSplitter(Qt::Horizontal);
    split->addWidget(panelArea);
    split->addWidget(scroll);
    split->setStretchFactor(0, 1);
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->addWidget(split);

    m_timer.setSingleShot(true);
    m_timer.setInterval(120);
    connect(&m_timer, &QTimer::timeout, this, &DpcTab::recompute);
    // test / screenshot hooks: DPC_SEG="lo,hi;lo,hi…" (degrees) switches segmentation on with these segments,
    // DPC_PAINT=1 paints segment colours (0 = pixel hue), DPC_OPACITY=0…1, DPC_BLUR=σ px
    if (qEnvironmentVariableIsSet("DPC_SEG")) {
        m_segs.clear();
        for (const QString& e : qEnvironmentVariable("DPC_SEG").split(';', Qt::SkipEmptyParts)) {
            const QStringList v = e.split(',');
            if (v.size() == 2) m_segs.push_back({v[0].toDouble(), v[1].toDouble(), kSegColors[m_segs.size() % 8]});
        }
        if (m_segs.empty()) m_segs.push_back({-30, 30, kSegColors[0]});
        m_active = 0;
        m_segOn->setChecked(true);
    }
    if (qEnvironmentVariableIsSet("DPC_PAINT")) m_paint->setCurrentIndex(qEnvironmentVariable("DPC_PAINT").toInt());
    if (qEnvironmentVariableIsSet("DPC_OPACITY")) m_opacity->setValue(qEnvironmentVariable("DPC_OPACITY").toDouble());
    if (qEnvironmentVariableIsSet("DPC_BLUR")) m_sigma->setValue(qEnvironmentVariable("DPC_BLUR").toDouble());
    rebuildSegmentRows();
}

std::vector<Dpc::Segment> DpcTab::segments() const {
    std::vector<Dpc::Segment> s;
    for (auto& r : m_segs) s.push_back({r.lo, r.hi, r.color});
    return s;
}

void DpcTab::rebuildSegmentRows() {
    while (auto* it = m_segList->takeAt(0)) {
        if (it->widget()) it->widget()->deleteLater();
        delete it;
    }
    for (int i = 0; i < int(m_segs.size()); ++i) {
        auto* row = new QWidget;
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto* act = new QRadioButton;
        act->setChecked(i == m_active);
        act->setToolTip("Active segment (edited by the hue scale)");
        auto* lo = new QDoubleSpinBox;
        auto* hi = new QDoubleSpinBox;
        for (auto* sb : {lo, hi}) { sb->setRange(-360, 360); sb->setDecimals(1); sb->setSuffix("°"); sb->setKeyboardTracking(false); sb->setMaximumWidth(78); }
        lo->setValue(m_segs[size_t(i)].lo);
        hi->setValue(m_segs[size_t(i)].hi);
        auto* col = new QPushButton;
        col->setFixedSize(26, 20);
        col->setStyleSheet(Theme::css(QString("background:%1; border:1px solid #8a98ad; border-radius:3px;").arg(m_segs[size_t(i)].color.name())));
        auto* frac = new QLabel(i < int(m_areaFrac.size()) ? QString("%1 %").arg(m_areaFrac[size_t(i)] * 100, 0, 'f', 1) : QString());
        frac->setMinimumWidth(48);
        frac->setStyleSheet(Theme::css("color:#3fd3ff;"));
        frac->setToolTip("Area fraction of the image in this segment");
        auto* del = new QPushButton("✕");
        del->setFixedWidth(26);
        h->addWidget(act);
        h->addWidget(new QLabel("Min"));
        h->addWidget(lo);
        h->addWidget(new QLabel("Max"));
        h->addWidget(hi);
        h->addWidget(col);
        h->addWidget(frac);
        h->addWidget(del);
        m_segList->addWidget(row);
        connect(act, &QRadioButton::toggled, this, [this, i](bool on) { if (on) { m_active = i; m_bar->setSegments(segments(), m_active); } });
        connect(lo, &QDoubleSpinBox::valueChanged, this, [this, i](double v) { m_segs[size_t(i)].lo = v; refreshPanels(); });
        connect(hi, &QDoubleSpinBox::valueChanged, this, [this, i](double v) { m_segs[size_t(i)].hi = v; refreshPanels(); });
        connect(col, &QPushButton::clicked, this, [this, i] {
            QColor c = QColorDialog::getColor(m_segs[size_t(i)].color, this, "Segment colour");
            if (!c.isValid()) return;
            m_segs[size_t(i)].color = c;
            rebuildSegmentRows();
            refreshPanels();
        });
        connect(del, &QPushButton::clicked, this, [this, i] {
            m_segs.erase(m_segs.begin() + i);
            m_active = std::clamp(m_active, 0, std::max(0, int(m_segs.size()) - 1));
            QMetaObject::invokeMethod(this, [this] { rebuildSegmentRows(); refreshPanels(); }, Qt::QueuedConnection);
        });
    }
    m_bar->setSegments(segments(), m_active);
}

void DpcTab::recompute() {
    bool use360 = m_range->checkedId() == 1;
    m_f = Dpc::compute(*m_src, m_sigma->value(), use360);
    m_f.mag->source = m_f.angle->source = m_source;
    auto lv = Proc::autoLevels(*m_f.mag, 0.1, 99.9);
    m_dispMag.vmin = lv.first;
    m_dispMag.vmax = lv.second;
    m_dispAng.vmin = use360 ? 0 : -180;
    m_dispAng.vmax = use360 ? 360 : 180;
    updateArrows();
    refreshPanels();
    emit selectionChanged();
}

void DpcTab::updateArrows() {
    if (!m_f.mag) return;
    m_arrows = Dpc::arrowField(*m_f.mag, *m_f.angle, m_step->value(), !m_prop->isChecked(), m_flip->isChecked(), &m_arrowRef);
}

bool DpcTab::arrowsOn(int panel) const {
    if (!m_arrowsOn->isChecked()) return false;
    int w = m_arrowsWhere->currentIndex();  // 0 combined, 1 mag, 2 angle, 3 all
    if (w == 3) return panel != Seg;
    return (w == 0 && panel == Combo) || (w == 1 && panel == Mag) || (w == 2 && panel == Ang);
}

void DpcTab::refreshPanels() {
    if (!m_f.mag) return;
    const bool use360 = m_range->checkedId() == 1;
    // panels implied by arrows
    bool show[4];
    for (int i = 0; i < 3; ++i) show[i] = m_show[i]->isChecked() || arrowsOn(i);
    show[Seg] = m_segOn->isChecked() && !m_segs.empty();
    // Layout. Only touch it when the set of visible panels changes: re-laying out
    // resizes every GL view (FBO re-allocation), which must not happen on every tweak.
    int mask = 0;
    for (int i = 0; i < 4; ++i) mask |= show[i] << i;
    if (mask != m_layoutMask) {
        m_layoutMask = mask;
        while (auto* it = m_grid->takeAt(0)) delete it;
        for (int c = 0; c < m_grid->columnCount(); ++c) m_grid->setColumnStretch(c, 0);
        for (int r = 0; r < m_grid->rowCount(); ++r) m_grid->setRowStretch(r, 0);
        int usedCols = 1, usedRows = 1;
        if (show[Seg]) {
            // Segmentation sits beside Magnitude and Angle; the combined view goes below.
            int top[3] = {Mag, Ang, Seg};
            int k = 0;
            for (int i : top)
                if (show[i]) m_grid->addWidget(m_boxes[i], 0, k++);
            if (show[Combo]) m_grid->addWidget(m_boxes[Combo], 1, 0, 1, k);
            usedCols = std::max(1, k);
            usedRows = show[Combo] ? 2 : 1;
        } else {
            int n = 0;
            for (int i = 0; i < 4; ++i) n += show[i];
            int cols = n <= 1 ? 1 : n == 3 ? 3 : 2;
            int k = 0;
            for (int i = 0; i < 4; ++i)
                if (show[i]) { m_grid->addWidget(m_boxes[i], k / cols, k % cols); ++k; }
            usedCols = cols;
            usedRows = std::max(1, (n + cols - 1) / cols);
        }
        // QGridLayout never shrinks its column/row count, so stretch only the cells in use.
        for (int c = 0; c < usedCols; ++c) m_grid->setColumnStretch(c, 1);
        for (int r = 0; r < usedRows; ++r) m_grid->setRowStretch(r, 1);
        for (int i = 0; i < 4; ++i) m_boxes[i]->setVisible(show[i]);
    }
    Dpc::ArrowParams ap;
    ap.step = m_step->value();
    ap.length = m_len->value();
    ap.thickness = m_thick->value();
    ap.proportional = m_prop->isChecked();
    ap.color = m_arrowColor;
    ap.style = Dpc::ArrowStyle(m_style->currentIndex());
    auto arrows = m_arrows;
    double ref = m_arrowRef;
    for (int i = 0; i < 4; ++i) {
        ImageView* v = m_views[i];
        bool wheel = i == Combo;
        bool arr = arrowsOn(i);
        const bool bright = m_bright->isChecked(), flip = m_flip->isChecked();
        v->setOverlay([arr, arrows, ref, ap, wheel, bright, flip](QPainter& p, const QTransform& T, const QRectF& vis) {
            if (arr) Dpc::drawArrows(p, arrows, ref, ap, T);
            if (wheel) {
                double d = std::min(vis.width(), vis.height()) * 0.24;
                QRectF r(vis.right() - d - 8, vis.bottom() - d - 8, d, d);
                Dpc::drawColorWheel(p, r, bright, flip, std::max(9.0, d * 0.09));
            }
        });
    }
    m_views[Mag]->setImage(m_f.mag, m_dispMag, true);
    m_views[Ang]->setImage(m_f.angle, m_dispAng, true);
    m_views[Combo]->setImage(m_f.mag, m_dispMag, true);
    m_views[Combo]->setRgbOverride(Dpc::directionRgb(*m_f.mag, *m_f.angle, m_bright->isChecked(), m_flip->isChecked()));
    if (show[Seg]) {
        m_views[Seg]->setImage(m_f.angle, m_dispAng, true);
        m_views[Seg]->setRgbOverride(Dpc::segmentation(*m_f.mag, *m_f.angle, segments(), m_opacity->value(), m_paint->currentIndex() == 1, use360, &m_areaFrac));
        QList<QPair<QString, QColor>> chips;
        for (size_t s = 0; s < m_segs.size(); ++s)
            chips.append({QString("%1°…%2°  %3 %").arg(m_segs[s].lo).arg(m_segs[s].hi).arg(s < m_areaFrac.size() ? m_areaFrac[s] * 100 : 0, 0, 'f', 1),
                          m_paint->currentIndex() == 1 ? m_segs[s].color : Dpc::hueColor((m_segs[s].lo + m_segs[s].hi) / 2, use360)});
        m_views[Seg]->setLegend(chips);
        // refresh area fractions in the rows without rebuilding them
        for (int i = 0; i < m_segList->count() && i < int(m_areaFrac.size()); ++i)
            if (auto* w = m_segList->itemAt(i)->widget())
                if (auto labels = w->findChildren<QLabel*>(); labels.size() >= 3)
                    labels[2]->setText(QString("%1 %").arg(m_areaFrac[size_t(i)] * 100, 0, 'f', 1));
    }
    m_bar->setRange(use360);
}

ImagePtr DpcTab::selectedImage() const { return m_focus == Ang ? m_f.angle : m_f.mag; }
DisplayParams DpcTab::selectedDisplay() const { return m_focus == Ang ? m_dispAng : m_dispMag; }
void DpcTab::setSelectedDisplay(const DisplayParams& d) {
    if (m_focus == Ang) {
        m_dispAng = d;
        m_views[Ang]->setDisplay(d);
    } else {
        m_dispMag = d;
        m_views[Mag]->setDisplay(d);
    }
}

QList<QPair<QString, QString>> DpcTab::properties() const {
    QList<QPair<QString, QString>> p{{"§DPC analysis", ""},
                                     {"Signal", m_src->title},
                                     {"Image size", QString("%1 × %2").arg(m_src->width).arg(m_src->height)},
                                     {"Gaussian blur σ", QString("%1 px").arg(m_sigma->value())},
                                     {"Arrows", QString("%1 (one per %2 px)").arg(m_arrows.size()).arg(m_step->value())}};
    if (m_src->calibrated()) p.append({"Pixel size", Units::formatLength(m_src->scaleX, 4)});
    for (size_t s = 0; s < m_segs.size(); ++s)
        p.append({QString("Segment %1").arg(s + 1), QString("%1° … %2°  →  %3 % of area").arg(m_segs[s].lo).arg(m_segs[s].hi).arg(s < m_areaFrac.size() ? m_areaFrac[s] * 100 : 0, 0, 'f', 2)});
    p += m_src->properties;
    return p;
}

QList<Figure::Panel> DpcTab::figurePanels() const {
    QList<Figure::Panel> out;
    if (!m_f.mag) return out;
    const bool use360 = m_range->checkedId() == 1;
    Dpc::ArrowParams ap;
    ap.step = m_step->value();
    ap.length = m_len->value();
    ap.thickness = m_thick->value();
    ap.proportional = m_prop->isChecked();
    ap.color = m_arrowColor;
    ap.style = Dpc::ArrowStyle(m_style->currentIndex());
    auto arrows = m_arrows;
    double ref = m_arrowRef;
    auto base = [&](const QString& t) {
        Figure::Panel p;
        p.scaleX = m_src->scaleX;
        p.title = m_src->title + " — " + t;
        return p;
    };
    for (int i = 0; i < 4; ++i) {
        if (!m_boxes[i]->isVisible()) continue;
        Figure::Panel p;
        if (i == Mag) {
            p = base("magnitude");
            p.image = Render::toQImage(*m_f.mag, m_dispMag);
            p.cb.kind = Figure::ColorBar::Lut;
            p.cb.colormap = m_dispMag.colormap;
            p.cb.vmin = m_dispMag.vmin;
            p.cb.vmax = m_dispMag.vmax;
            p.cb.label = "|DPC| (a.u.)";
        } else if (i == Ang) {
            p = base("angle");
            p.image = Render::toQImage(*m_f.angle, m_dispAng);
            p.cb.kind = Figure::ColorBar::Cyclic;
            p.cb.use360 = use360;
            p.cb.label = "Direction (°)";
        } else if (i == Combo) {
            p = base("magnitude + angle");
            p.image = Dpc::directionRgb(*m_f.mag, *m_f.angle, m_bright->isChecked(), m_flip->isChecked());
            p.cb.kind = Figure::ColorBar::Wheel;
            p.cb.wheelBright = m_bright->isChecked();
            p.cb.wheelFlip = m_flip->isChecked();
            p.cb.label = m_bright->isChecked() ? "hue = direction\nbrightness = |DPC|" : "hue = direction";
            p.inset = true;
        } else {
            p = base("segmentation");
            p.image = Dpc::segmentation(*m_f.mag, *m_f.angle, segments(), m_opacity->value(), m_paint->currentIndex() == 1, use360);
            for (size_t s = 0; s < m_segs.size(); ++s)
                p.chips.append({QString("%1°…%2°  %3 %").arg(m_segs[s].lo).arg(m_segs[s].hi).arg(s < m_areaFrac.size() ? m_areaFrac[s] * 100 : 0, 0, 'f', 1),
                                m_paint->currentIndex() == 1 ? m_segs[s].color : Dpc::hueColor((m_segs[s].lo + m_segs[s].hi) / 2, use360)});
            p.cb.kind = Figure::ColorBar::Cyclic;
            p.cb.use360 = use360;
            p.cb.label = "Direction (°)";
        }
        if (arrowsOn(i)) p.overlay = [arrows, ref, ap](QPainter& pp, const QTransform& T) { Dpc::drawArrows(pp, arrows, ref, ap, T); };
        out << p;
    }
    return out;
}

QList<ImagePtr> DpcTab::rawImages() const { return {m_f.mag, m_f.angle}; }
