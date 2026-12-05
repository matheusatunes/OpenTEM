#include "SpectrumView.h"
#ifdef BV_HAVE_SVG
#include <QSvgGenerator>
#endif
#include "Theme.h"
#include "core/Units.h"
#include "core/Xray.h"
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QPageSize>
#include <QPdfWriter>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QTextStream>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QTableWidget>
#include <QHeaderView>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>

XYPlot::XYPlot(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumHeight(140);
}

static const std::vector<double> kEmpty;
const std::vector<double>& XYPlot::xs() const { return m_series.empty() ? kEmpty : m_series.front().x; }
const std::vector<double>& XYPlot::ys() const { return m_series.empty() ? kEmpty : m_series.front().y; }

void XYPlot::setData(std::vector<double> x, std::vector<double> y, bool reset) {
    m_series.clear();
    if (!x.empty()) m_series.push_back({std::move(x), std::move(y), Theme::accent(), QString(), m_filled});
    if (reset) resetView();
    update();
}

void XYPlot::setSeries(std::vector<Series> s, bool reset) {
    m_series = std::move(s);
    if (reset) resetView();
    update();
}

void XYPlot::setXRange(double a, double b) {
    m_x0 = std::min(a, b);
    m_x1 = std::max(a, b);
    if (m_x1 <= m_x0) m_x1 = m_x0 + 1;
    update();
}

void XYPlot::resetView() {
    double a = 1e300, b = -1e300;
    for (auto& s : m_series)
        if (!s.x.empty()) { a = std::min(a, s.x.front()); b = std::max(b, s.x.back()); }
    if (a > b) { m_x0 = 0; m_x1 = 1; }
    else { m_x0 = a; m_x1 = b > a ? b : a + 1; }
    update();
}

QRectF XYPlot::plotRect() const { return QRectF(64, 14, width() - 80, height() - 52); }
double XYPlot::tx(double x) const { QRectF r = plotRect(); return r.left() + (x - m_x0) / (m_x1 - m_x0) * r.width(); }
double XYPlot::ty(double y, double y0, double y1) const {
    QRectF r = plotRect();
    if (m_logY) y = std::log10(std::max(y, 0.5));
    return r.bottom() - (y - y0) / (y1 - y0) * r.height();
}

static std::vector<double> niceTicks(double a, double b, int target) {
    std::vector<double> t;
    if (b <= a) return t;
    double step = Units::niceNumber((b - a) / target);
    if (step <= 0) return t;
    for (double v = std::ceil(a / step) * step; v <= b + step * 1e-9; v += step) t.push_back(std::fabs(v) < step * 1e-9 ? 0 : v);
    return t;
}

void XYPlot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    // colours: dark (screen) or paper (white background, for exported figures)
    const QColor cBg = m_light ? QColor(Qt::white) : Theme::canvas();
    // screen: light grey-blue frame, soft grid, bright tick labels, white titles (readable on the dark canvas)
    const bool paper = m_light || Theme::isLight();  // exported figure or light theme: dark ink
    const QColor cAxis = paper ? QColor(40, 40, 40) : Theme::c("#9aa8bd");
    const QColor cGrid = paper ? QColor(0, 0, 0, 28) : Theme::c("#9aa8bd", 40);
    const QColor cDim = paper ? QColor(60, 60, 60) : Theme::c("#c4cedc");
    const QColor cText = paper ? QColor(Qt::black) : Theme::c("#ecf1f8");
    p.fillRect(rect(), cBg);
    QRectF r = plotRect();
    QFont small = font();
    small.setPointSizeF(font().pointSizeF() * 0.92);
    p.setFont(small);
    double ymin = 0, ymax = 1;
    bool any = false;
    for (auto& s : m_series)
        for (size_t i = 0; i < s.x.size() && i < s.y.size(); ++i) {
            if (s.x[i] < m_x0 || s.x[i] > m_x1) continue;
            double v = s.y[i];
            if (!std::isfinite(v)) continue;
            if (!any) { ymin = ymax = v; any = true; }
            ymin = std::min(ymin, v);
            ymax = std::max(ymax, v);
        }
    double y0, y1;
    if (m_fixY) { y0 = m_fy0; y1 = m_fy1; }
    else if (m_logY) { y0 = 0; y1 = std::log10(std::max(1.0, ymax)) * 1.08 + 0.1; }
    else {
        bool counts = ymin >= 0;
        y0 = counts ? 0 : ymin - 0.05 * (ymax - ymin);
        y1 = ymax + 0.12 * (ymax - (counts ? 0 : ymin));
        if (y1 <= y0) y1 = y0 + 1;
    }
    p.setPen(QPen(cAxis, 1));
    p.drawRect(r);
    for (double v : niceTicks(m_x0, m_x1, 10)) {
        double x = tx(v);
        p.setPen(QPen(cGrid, 1));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        p.setPen(cDim);
        p.drawText(QRectF(x - 40, r.bottom() + 3, 80, 16), Qt::AlignHCenter | Qt::AlignTop, QString::number(v, 'g', 6));
    }
    if (m_logY && !m_fixY) {
        for (int e = 0; e <= int(y1); ++e) {
            double y = r.bottom() - (e - y0) / (y1 - y0) * r.height();
            p.setPen(QPen(cGrid, 1));
            p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
            p.setPen(cDim);
            p.drawText(QRectF(0, y - 8, r.left() - 6, 16), Qt::AlignRight | Qt::AlignVCenter, QString("1e%1").arg(e));
        }
    } else {
        for (double v : niceTicks(y0, y1, 5)) {
            double y = ty(v, y0, y1);
            p.setPen(QPen(cGrid, 1));
            p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
            p.setPen(cDim);
            p.drawText(QRectF(0, y - 8, r.left() - 6, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(v, 'g', 5));
        }
    }
    p.setPen(cText);
    p.drawText(QRectF(r.left(), height() - 18, r.width(), 16), Qt::AlignHCenter, m_xLabel);
    p.save();
    p.translate(12, r.center().y());
    p.rotate(-90);
    p.drawText(QRectF(-r.height() / 2, -8, r.height(), 16), Qt::AlignHCenter, m_yLabel);
    p.restore();

    p.setClipRect(r);
    for (const Band& b : m_bands) {  // shaded windows (behind everything)
        const double xa = tx(std::min(b.a, b.b)), xb = tx(std::max(b.a, b.b));
        if (xb < r.left() || xa > r.right()) continue;
        QColor c = b.color;
        c.setAlpha(m_light ? 45 : 55);
        p.fillRect(QRectF(QPointF(xa, r.top()), QPointF(xb, r.bottom())), c);
        if (!b.label.isEmpty()) {
            p.setPen(m_light ? b.color.darker(160) : b.color.lighter(130));
            p.drawText(QRectF(xa + 2, r.top() + 3, std::max(30.0, xb - xa), 14), Qt::AlignLeft | Qt::AlignTop, b.label);
        }
    }
    // element markers (behind data)
    std::vector<QRectF> usedLabels;
    for (const Marker& m : m_markers) {
        if (m.x < m_x0 || m.x > m_x1) continue;
        double x = tx(m.x);
        double h = r.height() * (0.25 + 0.6 * std::clamp(m.weight, 0.0, 1.0));
        const QColor mc = m_light ? m.color.darker(165) : m.color;  // stronger colours on white paper
        QColor c = mc;
        c.setAlpha(m_light ? 220 : 170);
        p.setPen(QPen(c, 1.2, Qt::DashLine));
        p.drawLine(QPointF(x, r.bottom()), QPointF(x, r.bottom() - h));
        QFontMetricsF fm(small);
        double tw = fm.horizontalAdvance(m.label) + 4;
        QRectF lr(x - tw / 2, r.bottom() - h - 16, tw, 14);
        for (int tries = 0; tries < 8; ++tries) {  // avoid overlapping labels
            bool clash = false;
            for (auto& u : usedLabels) if (u.intersects(lr)) { clash = true; break; }
            if (!clash) break;
            lr.translate(0, -14);
        }
        usedLabels.push_back(lr);
        p.setPen(mc);
        p.drawText(lr, Qt::AlignCenter, m.label);
    }
    for (const Series& s : m_series) {
        if (s.x.empty()) continue;
        QPainterPath path;
        bool started = false;
        double firstX = 0, lastX = 0;
        size_t n = std::min(s.x.size(), s.y.size());
        for (size_t i = 0; i < n; ++i) {
            if (s.x[i] < m_x0 - (m_x1 - m_x0) * 0.01 || s.x[i] > m_x1 + (m_x1 - m_x0) * 0.01) continue;
            QPointF q(tx(s.x[i]), ty(s.y[i], y0, y1));
            if (!started) { path.moveTo(q); firstX = q.x(); started = true; }
            else path.lineTo(q);
            lastX = q.x();
        }
        if (!started) continue;
        if (s.filled) {
            QPainterPath fill = path;
            fill.lineTo(lastX, r.bottom());
            fill.lineTo(firstX, r.bottom());
            fill.closeSubpath();
            QColor c1 = s.color, c2 = s.color;
            c1.setAlpha(110);
            c2.setAlpha(25);
            QLinearGradient g(r.topLeft(), r.bottomLeft());
            g.setColorAt(0, c1);
            g.setColorAt(1, c2);
            p.fillPath(fill, g);
        }
        p.setPen(QPen(m_light ? s.color.darker(150) : s.color, m_light ? 1.6 : 1.4));
        p.drawPath(path);
    }
    p.setClipping(false);
    // legend
    int nl = 0;
    for (auto& s : m_series) nl += !s.label.isEmpty();
    if (nl > 0) {
        QFontMetricsF fm(small);
        double lw = 0;
        for (auto& s : m_series) lw = std::max(lw, fm.horizontalAdvance(s.label));
        QRectF box(r.right() - lw - 34, r.top() + 22, lw + 28, nl * 17 + 8);
        p.setPen(QPen(cAxis, 1));
        p.setBrush(m_light ? QColor(255, 255, 255, 235) : QColor(22, 29, 38, 220));
        p.drawRoundedRect(box, 4, 4);
        int k = 0;
        for (auto& s : m_series) {
            if (s.label.isEmpty()) continue;
            QRectF sw(box.left() + 6, box.top() + 6 + k * 17, 12, 12);
            p.fillRect(sw, m_light ? s.color.darker(150) : s.color);
            p.setPen(cText);
            p.drawText(QRectF(sw.right() + 6, sw.top() - 2, lw + 4, 16), Qt::AlignLeft | Qt::AlignVCenter, s.label);
            ++k;
        }
    }
    // cursor readout
    if (m_cursorX >= r.left() && m_cursorX <= r.right() && !m_series.empty() && !m_series.front().x.empty()) {
        const auto& X = m_series.front().x;
        const auto& Y = m_series.front().y;
        double xv = m_x0 + (m_cursorX - r.left()) / r.width() * (m_x1 - m_x0);
        auto it = std::lower_bound(X.begin(), X.end(), xv);
        size_t i = size_t(std::clamp<long>(long(it - X.begin()), 0L, long(X.size()) - 1));
        p.setPen(QPen(Theme::roi(), 1, Qt::DashLine));
        p.drawLine(QPointF(m_cursorX, r.top()), QPointF(m_cursorX, r.bottom()));
        p.setPen(Theme::roi());
        QString txt = QString("%1 = %2").arg(m_xLabel.section(' ', 0, 0)).arg(X[i], 0, 'g', 5);
        for (auto& s : m_series)
            if (i < s.y.size()) txt += QString("    %1 %2").arg(s.label.isEmpty() ? m_yLabel.section(' ', 0, 0) : s.label).arg(s.y[i], 0, 'g', 5);
        p.drawText(QRectF(r.left() + 6, r.top() + 2, r.width() - 12, 16), Qt::AlignLeft, txt);
    }
}

void XYPlot::wheelEvent(QWheelEvent* e) {
    QRectF r = plotRect();
    double xv = m_x0 + (e->position().x() - r.left()) / r.width() * (m_x1 - m_x0);
    double f = std::pow(0.85, e->angleDelta().y() / 120.0);
    m_x0 = xv - (xv - m_x0) * f;
    m_x1 = xv + (m_x1 - xv) * f;
    update();
}

void XYPlot::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;  // right button: context menu
    m_dragging = true;
    m_pressX = e->position().x();
    m_pressX0 = m_x0;
    m_pressX1 = m_x1;
    setCursor(Qt::ClosedHandCursor);
}

void XYPlot::mouseMoveEvent(QMouseEvent* e) {
    m_cursorX = e->position().x();
    if (m_dragging) {
        double d = (e->position().x() - m_pressX) / plotRect().width() * (m_pressX1 - m_pressX0);
        m_x0 = m_pressX0 - d;
        m_x1 = m_pressX1 - d;
    }
    update();
}

void XYPlot::mouseReleaseEvent(QMouseEvent* e) {
    if (m_dragging && std::fabs(e->position().x() - m_pressX) < 3) {  // a click, not a pan
        m_x0 = m_pressX0;
        m_x1 = m_pressX1;
        const QRectF pr = plotRect();
        if (pr.width() > 0 && pr.contains(e->position())) emit clicked(m_x0 + (e->position().x() - pr.left()) / pr.width() * (m_x1 - m_x0));
    }
    m_dragging = false;
    setCursor(Qt::ArrowCursor);
}

void XYPlot::mouseDoubleClickEvent(QMouseEvent*) { resetView(); }

void XYPlot::enableDataExport(const QString& baseName, std::function<QStringList()> info) {
    m_exportName = baseName;
    m_exportInfo = std::move(info);
}

void XYPlot::contextMenuEvent(QContextMenuEvent* e) {
    QMenu m(this);
    bool has = false;
    for (const auto& s : m_series) has |= !s.x.empty();
    if (!m_exportName.isEmpty()) {
        auto* csv = m.addAction("Export data as CSV…");
        auto* txt = m.addAction("Export data as TXT (with header)…");
        csv->setEnabled(has);
        txt->setEnabled(has);
        auto save = [this](bool isTxt) {
            QString path = QFileDialog::getSaveFileName(this, "Export plot data", m_exportName + (isTxt ? ".txt" : ".csv"),
                                                        isTxt ? "Text (*.txt)" : "CSV (*.csv)");
            if (path.isEmpty()) return;
            QString err;
            if (!writeData(path, isTxt, &err)) QMessageBox::warning(this, "Export", err);
        };
        connect(csv, &QAction::triggered, this, [save] { save(false); });
        connect(txt, &QAction::triggered, this, [save] { save(true); });
        m.addSeparator();
    }
    auto saveImg = [this](bool light) {
        QString path = QFileDialog::getSaveFileName(this, "Export plot image", (m_exportName.isEmpty() ? QString("plot") : m_exportName) + ".png",
                                                    "PNG image (*.png);;SVG vector (*.svg);;PDF vector (*.pdf)");
        if (path.isEmpty()) return;
        QString err;
        if (!exportImage(path, light, 3.0, &err)) QMessageBox::warning(this, "Export", err);
    };
    auto* il = m.addAction("Export image — white background (for papers)…");
    auto* id = m.addAction("Export image — dark, as on screen…");
    il->setEnabled(has);
    id->setEnabled(has);
    connect(il, &QAction::triggered, this, [saveImg] { saveImg(true); });
    connect(id, &QAction::triggered, this, [saveImg] { saveImg(false); });
    m.addSeparator();
    m.addAction("Reset view", this, &XYPlot::resetView);
    m.exec(e->globalPos());
}

bool XYPlot::exportImage(const QString& path, bool light, double scale, QString* err) {
    const QString ext = QFileInfo(path).suffix().toLower();
    m_light = light;
    bool ok = true;
    if (ext == "svg") {
#ifdef BV_HAVE_SVG
        QSvgGenerator g;
        g.setFileName(path);
        g.setSize(size());
        g.setViewBox(QRect(QPoint(0, 0), size()));
        g.setTitle("OpenTEM plot");
        QPainter p(&g);
        render(&p);
#else
        ok = false;
        if (err) *err = "SVG export is not available in this build (install Qt SVG).";
#endif
    } else if (ext == "pdf") {
        QPdfWriter w(path);
        w.setPageSize(QPageSize(QSizeF(width(), height()), QPageSize::Point));
        w.setPageMargins(QMarginsF(0, 0, 0, 0));
        w.setResolution(72);
        QPainter p(&w);
        render(&p);
    } else {
        QImage img(size() * scale, QImage::Format_ARGB32);
        img.setDevicePixelRatio(scale);
        img.fill(Qt::transparent);
        render(&img);
        ok = img.save(path);
        if (!ok && err) *err = "Could not write " + path;
    }
    m_light = false;
    update();
    return ok;
}

// Columns: x, then one per series. Series sharing the same x grid share one x column;
// otherwise every series gets its own x/y pair (shorter columns are left blank).
bool XYPlot::writeData(const QString& path, bool txt, QString* err) const {
    std::vector<const Series*> ss;
    for (const auto& s : m_series)
        if (!s.x.empty()) ss.push_back(&s);
    if (ss.empty()) { if (err) *err = "Nothing to export."; return false; }
    bool shared = true;
    for (auto* s : ss) shared &= s->x == ss[0]->x;
    const QString sep = txt ? "\t" : ",";
    auto field = [&](QString f) {
        if (!txt && (f.contains(',') || f.contains('"'))) f = '"' + f.replace("\"", "\"\"") + '"';
        return f;
    };
    const QString yq = m_yLabel.isEmpty() ? QString("y") : m_yLabel;
    auto yName = [&](const Series* s) {
        if (s->label.isEmpty()) return yq;
        return ss.size() == 1 && !m_yLabel.isEmpty() ? s->label + " — " + yq : s->label;
    };
    QStringList head;
    if (shared) {
        head << field(m_xLabel.isEmpty() ? "x" : m_xLabel);
        for (auto* s : ss) head << field(yName(s));
    } else {
        for (auto* s : ss) head << field((s->label.isEmpty() ? QString() : s->label + " ") + (m_xLabel.isEmpty() ? "x" : m_xLabel)) << field(yName(s));
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        if (err) *err = f.errorString();
        return false;
    }
    QTextStream o(&f);
    auto num = [](double v) { return std::isfinite(v) ? QString::number(v, 'g', 10) : QString("NaN"); };
    if (txt) {
        o << "# OpenTEM plot data\n";
        o << "# Exported: " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
        if (m_exportInfo)
            for (const QString& l : m_exportInfo()) o << "# " << l << "\n";
        o << "# X: " << (m_xLabel.isEmpty() ? "x" : m_xLabel) << "\n";
        o << "# Y: " << yq << "\n";
        o << "# Series: " << ss.size() << ", points: " << ss[0]->x.size() << "\n";
        o << "# Columns (tab-separated):\n";
    }
    o << head.join(sep) << "\n";
    size_t rows = 0;
    for (auto* s : ss) rows = std::max(rows, std::min(s->x.size(), s->y.size()));
    for (size_t i = 0; i < rows; ++i) {
        QStringList row;
        if (shared) {
            row << num(ss[0]->x[i]);
            for (auto* s : ss) row << (i < s->y.size() ? num(s->y[i]) : QString());
        } else {
            for (auto* s : ss) {
                bool ok = i < s->x.size() && i < s->y.size();
                row << (ok ? num(s->x[i]) : QString()) << (ok ? num(s->y[i]) : QString());
            }
        }
        o << row.join(sep) << "\n";
    }
    o.flush();
    if (f.error() != QFile::NoError) { if (err) *err = f.errorString(); return false; }
    return true;
}
void XYPlot::leaveEvent(QEvent*) { m_cursorX = -1; update(); }

std::vector<XYPlot::Marker> elementMarkers(const std::vector<std::pair<int, QColor>>& els, double minW) {
    std::vector<XYPlot::Marker> m;
    for (auto& [z, c] : els)
        for (auto& l : Xray::lines(z, minW))
            if (l.energy > 0.1 && l.energy < 20.5) m.push_back({l.energy, Xray::symbol(z) + "-" + Xray::pretty(l.name), c, l.weight});
    return m;
}

// ---------------------------------------------------------------------------
SpectrumView::SpectrumView(QWidget* parent) : QWidget(parent) {
    m_plot = new XYPlot(this);
    m_plot->setLabels("Energy (keV)", "Counts");
    m_log = new QCheckBox("Log scale", this);
    auto* reset = new QPushButton("Reset view", this);
    auto* bar = new QHBoxLayout;
    bar->addWidget(new QLabel(Theme::css("<span style='color:#8a98ad'>Wheel: zoom · drag: pan · double-click: reset</span>")));
    bar->addStretch();
    bar->addWidget(m_log);
    bar->addWidget(reset);
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(8, 8, 8, 8);
    l->addLayout(bar);
    l->addWidget(m_plot, 1);
    m_table = new QTableWidget(0, 6);
    m_table->setHorizontalHeaderLabels({"Element", "Line", "Net counts", "wt%", "at%", "± at%"});
    m_table->verticalHeader()->hide();
    Theme::makeColumnsResizable(m_table);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setMaximumHeight(190);
    m_table->hide();
    m_note = new QLabel;
    m_note->setWordWrap(true);
    m_note->setStyleSheet(Theme::css("color:#8a98ad; font-size:8.5pt;"));
    m_note->hide();
    l->addWidget(m_table);
    l->addWidget(m_note);
    connect(m_log, &QCheckBox::toggled, m_plot, &XYPlot::setLogY);
    connect(reset, &QPushButton::clicked, this, [this] { m_plot->setXRange(0, 20); });
}

void SpectrumView::setSpectrum(SpectrumPtr s) {
    m_spec = std::move(s);
    if (!m_spec) return;
    std::vector<double> x(m_spec->counts.size());
    for (size_t i = 0; i < x.size(); ++i) x[i] = m_spec->energy(int(i));
    m_plot->setData(std::move(x), m_spec->counts);
    m_plot->setXRange(0, 20);
    if (m_spec->meta) {
        auto& m = *m_spec->meta;
        auto num = [&](std::initializer_list<const char*> keys, double def) {
            const nlohmann::json* cur = &m;
            for (const char* k : keys) { if (!cur->is_object() || !cur->contains(k)) return def; cur = &(*cur)[k]; }
            try { return cur->is_string() ? std::stod(cur->get<std::string>()) : cur->get<double>(); } catch (...) { return def; }
        };
        m_qsDefault.e0 = num({"Optics", "AccelerationVoltage"}, 200000) / 1000.0;
        m_qsDefault.tiltA = num({"Stage", "AlphaTilt"}, 0) * 180 / M_PI;
        m_qsDefault.tiltB = num({"Stage", "BetaTilt"}, 0) * 180 / M_PI;
        m_qs = m_qsDefault;
    }
    updateQuant();
}

void SpectrumView::setElement(int z, bool on) {
    if (on) m_elements.insert(z); else { m_elements.erase(z); m_lines.erase(z); }
    updateMarkers();
    emit elementsChanged();
}

void SpectrumView::setElementLine(int z, const QString& line) {
    if (line.isEmpty() || line == Xray::mainLine(z).name) m_lines.erase(z); else m_lines[z] = line;
    updateQuant();
    emit elementsChanged();
}

double SpectrumView::spectrumMaxKeV() const {
    return m_spec ? m_spec->energy(int(m_spec->counts.size()) - 1) : 20.0;
}

void SpectrumView::clearElements() {
    m_elements.clear();
    m_lines.clear();
    updateMarkers();
    emit elementsChanged();
}

QStringList SpectrumView::autoIdentify() {
    QStringList out;
    if (!m_spec) return out;
    for (int z : Xray::autoIdentify(m_spec->counts, m_spec->dispersion, m_spec->offset)) {
        m_elements.insert(z);
        out << Xray::symbol(z);
    }
    updateMarkers();
    emit elementsChanged();
    return out;
}

void SpectrumView::updateQuant() {
    std::vector<XYPlot::Series> ser = m_plot->series();
    ser.erase(std::remove_if(ser.begin(), ser.end(), [](const XYPlot::Series& x) { return x.label == "Background" || x.label == "Fit"; }), ser.end());
    if (!m_spec || m_elements.empty()) {
        m_table->hide();
        m_note->hide();
        m_plot->setSeries(std::move(ser));
        return;
    }
    std::vector<int> zs(m_elements.begin(), m_elements.end());
    std::vector<QString> lines;
    for (int z : zs) { auto it = m_lines.find(z); lines.push_back(it == m_lines.end() ? QString() : it->second); }
    auto q = EdsQuant::quantify(m_spec->counts, m_spec->dispersion, m_spec->offset, zs, m_qs, lines);
    const auto ovl = EdsQuant::overlaps(zs, lines, spectrumMaxKeV());
    const bool firstFill = m_table->rowCount() == 0;
    m_table->setRowCount(int(q.results.size()));
    int k = 0;
    for (auto& r : q.results) {
        QColor c = Xray::colorFor(int(std::distance(m_elements.begin(), m_elements.find(r.z))));
        QStringList vals{Xray::symbol(r.z), (r.line.size() == 1 ? r.line + " family" : Xray::pretty(r.line)) + QString("  %1 keV").arg(r.energy, 0, 'f', 3),
                         QString::number(r.net, 'f', 0), QString::number(r.wt, 'f', 2), QString::number(r.at, 'f', 2), QString::number(r.atErr, 'f', 2)};
        QStringList hit;
        for (const auto& o : ovl) if (o.z == r.z) hit << EdsQuant::describe(o);
        if (!hit.isEmpty()) vals[1] += "  ⚠";
        for (int col = 0; col < 6; ++col) {
            auto* it = new QTableWidgetItem(vals[col]);
            if (col == 0) it->setForeground(c);
            if (col == 1 && !hit.isEmpty()) {
                it->setForeground(QColor(255, 179, 71));
                it->setToolTip("Possible X-ray line overlap:\n" + hit.join("\n") +
                               "\nRight-click the element in the periodic table to choose another line, or use the optimized fit.");
            }
            it->setTextAlignment(col <= 1 ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignRight | Qt::AlignVCenter);
            m_table->setItem(k, col, it);
        }
        ++k;
    }
    if (firstFill) Theme::autofitColumns(m_table);
    m_table->show();
    m_note->setTextFormat(Qt::RichText);
    m_note->setText(EdsQuant::noteHtml(QString("%1 · %2 · %3 · %4. ± = 2σ counting error. Standardless, semi-quantitative.")
                        .arg(EdsQuant::bgModelNames()[m_qs.bgModel], m_qs.fit ? QString("optimized fit") : QString("windows %1×FWHM").arg(m_qs.window),
                             EdsQuant::xsModelNames()[m_qs.xsModel],
                             m_qs.absorption ? QString("absorption corr. %1 nm, ρ %2 g/cm³").arg(m_qs.thicknessNm).arg(q.density, 0, 'f', 2) : QString("no absorption corr.")),
                    ovl, m_qs.fit));
    m_note->show();
    std::vector<double> xs(m_spec->counts.size());
    for (size_t i = 0; i < xs.size(); ++i) xs[i] = m_spec->energy(int(i));
    if (!q.background.empty()) ser.push_back({xs, q.background, QColor(255, 197, 51), "Background", false});
    if (!q.fit.empty()) ser.push_back({xs, q.fit, QColor(255, 110, 60), "Fit", false});
    m_plot->setSeries(std::move(ser));
}

void SpectrumView::updateMarkers() {
    std::vector<std::pair<int, QColor>> els;
    int k = 0;
    for (int z : m_elements) els.push_back({z, Xray::colorFor(k++)});
    m_plot->setMarkers(elementMarkers(els));
    updateQuant();
}
