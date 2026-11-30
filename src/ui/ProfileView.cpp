#include "ProfileView.h"
#include "SpectrumView.h"
#include "core/Processing.h"
#include "core/Units.h"
#include "io/Export.h"
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cmath>

ProfileView::ProfileView(QWidget* parent) : QWidget(parent) {
    m_plot = new XYPlot(this);
    m_plot->setFilled(false);
    m_plot->setLabels("Distance", "Intensity");
    m_plot->enableDataExport("line_profile", [this] {
        QStringList info;
        if (m_img) info << "Source: " + m_img->title + (m_img->source.isEmpty() ? QString() : "  (" + m_img->source + ")");
        if (!m_line.isNull()) {
            info << QString("Line (px): (%1, %2) → (%3, %4)").arg(m_line.x1(), 0, 'f', 1).arg(m_line.y1(), 0, 'f', 1).arg(m_line.x2(), 0, 'f', 1).arg(m_line.y2(), 0, 'f', 1);
            info << QString("Integration width: %1 px").arg(m_width->value());
        }
        if (!m_info->text().isEmpty()) info << m_info->text();
        return info;
    });
    m_width = new QSpinBox(this);
    m_width->setRange(1, 200);
    m_width->setValue(1);
    m_width->setSuffix(" px wide");
    m_info = new QLabel(this);
    auto* exp = new QPushButton("Export CSV…", this);
    auto* bar = new QHBoxLayout;
    bar->addWidget(m_info, 1);
    bar->addWidget(new QLabel("Integration:"));
    bar->addWidget(m_width);
    bar->addWidget(exp);
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(6, 4, 6, 4);
    l->addLayout(bar);
    l->addWidget(m_plot, 1);
    connect(m_width, &QSpinBox::valueChanged, this, &ProfileView::recompute);
    connect(exp, &QPushButton::clicked, this, &ProfileView::exportCsv);
}

void ProfileView::setSource(ImagePtr img, const QLineF& line) {
    m_img = std::move(img);
    m_line = line;
    recompute();
}

void ProfileView::recompute() {
    if (!m_img || m_line.isNull() || m_line.length() < 1) {
        m_plot->setData({}, {});
        m_info->setText("Draw a line on the image with the Line tool (L).");
        return;
    }
    auto y = Proc::lineProfile(*m_img, m_line.x1(), m_line.y1(), m_line.x2(), m_line.y2(), m_width->value());
    double lenPx = m_line.length();
    double lenPhys = 0;
    m_unit = "px";
    double factor = 1;
    if (m_img->calibrated()) {
        double sx = m_img->scaleX, sy = m_img->scaleY > 0 ? m_img->scaleY : sx;
        lenPhys = std::hypot(m_line.dx() * sx, m_line.dy() * sy);
        auto s = m_img->reciprocal ? Units::reciprocal(lenPhys) : Units::length(lenPhys);
        m_unit = s.unit;
        factor = s.value / lenPx;
    }
    std::vector<double> x(y.size());
    for (size_t i = 0; i < x.size(); ++i) x[i] = lenPx * i / std::max<size_t>(1, x.size() - 1) * factor;
    m_plot->setLabels("Distance (" + m_unit + ")", "Intensity");
    m_plot->setData(std::move(x), std::move(y));
    m_info->setText(QString("Length %1 %2  ·  %3 points").arg(lenPx * factor, 0, 'g', 5).arg(m_unit).arg(m_plot->xs().size()));
}

void ProfileView::exportCsv() {
    if (m_plot->xs().empty()) return;
    QString path = QFileDialog::getSaveFileName(this, "Export line profile", "profile.csv", "CSV (*.csv)");
    if (path.isEmpty()) return;
    QString err;
    if (!Export::profileCsv(path, m_plot->xs(), m_plot->ys(), m_unit, &err)) QMessageBox::warning(this, "Export", err);
}

void ProfileView::setCurve(std::vector<double> x, std::vector<double> y, const QString& unit, const QString& info) {
    m_img.reset();
    m_line = QLineF();
    m_unit = unit;
    m_plot->setLabels("Distance (" + unit + ")", "Mean intensity");
    m_plot->setData(std::move(x), std::move(y));
    m_info->setText(info);
}
