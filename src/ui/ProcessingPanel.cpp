#include "ProcessingPanel.h"
#include "Theme.h"
#include "core/Processing.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cmath>

namespace Ops {

static QList<Def> build() {
    QList<Def> l;
    using P = Param;
    auto D = [](const QVariantMap& p, const char* k) { return p.value(k).toDouble(); };
    auto I = [](const QVariantMap& p, const char* k) { return p.value(k).toInt(); };
    auto B = [](const QVariantMap& p, const char* k) { return p.value(k).toBool(); };

    // ---- FFT
    l.append({"fft", "FFT (power spectrum)", "FFT",
              {P{"hann", "Hann window", P::Bool, 0, 1, 1}, P{"log", "Logarithmic", P::Bool, 0, 1, 1}},
              true, false, "Ctrl+F",
              [=](const ImageData& in, const QVariantMap& p, const QRect& roi) { return Proc::fftPower(in, roi, B(p, "hann"), B(p, "log")); }});
    l.append({"lowpass", "Low-pass filter (FFT)", "FFT",
              {P{"cut", "Remove details below", P::Double, 1, 200, 3, 0.5, 1, " px"}, P{"order", "Sharpness (order)", P::Int, 1, 8, 2, 1, 0}},
              false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::fftBandpass(in, 0, D(p, "cut"), I(p, "order")); }});
    l.append({"highpass", "High-pass filter (FFT)", "FFT",
              {P{"cut", "Remove structures above", P::Double, 2, 4000, 100, 5, 0, " px"}, P{"order", "Sharpness (order)", P::Int, 1, 8, 2, 1, 0}},
              false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::fftBandpass(in, D(p, "cut"), 0, I(p, "order")); }});
    l.append({"bandpass", "Band-pass filter (FFT)", "FFT",
              {P{"large", "Remove structures above", P::Double, 2, 4000, 100, 5, 0, " px"},
               P{"small", "Remove details below", P::Double, 0, 200, 2, 0.5, 1, " px"},
               P{"order", "Sharpness (order)", P::Int, 1, 8, 2, 1, 0}},
              false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::fftBandpass(in, D(p, "large"), D(p, "small"), I(p, "order")); }});
    // ---- Filters
    l.append({"gaussian", "Gaussian blur", "Filters", {P{"sigma", "Sigma", P::Double, 0.3, 50, 1.5, 0.1, 2, " px"}}, false, false, "Ctrl+G",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::gaussian(in, D(p, "sigma")); }});
    l.append({"median", "Median filter", "Filters", {P{"radius", "Radius", P::Int, 1, 10, 1, 1, 0, " px"}}, false, false, "Ctrl+M",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::median(in, I(p, "radius")); }});
    l.append({"mean", "Mean (box) filter", "Filters", {P{"radius", "Radius", P::Int, 1, 25, 1, 1, 0, " px"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::meanFilter(in, I(p, "radius")); }});
    l.append({"unsharp", "Unsharp mask (sharpen)", "Filters",
              {P{"sigma", "Sigma", P::Double, 0.5, 30, 2, 0.1, 1, " px"}, P{"amount", "Amount", P::Double, 0, 5, 1, 0.1, 2}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::unsharp(in, D(p, "sigma"), D(p, "amount")); }});
    l.append({"background", "Background subtraction", "Filters", {P{"sigma", "Background scale", P::Double, 3, 1000, 50, 1, 0, " px"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::backgroundSubtract(in, D(p, "sigma")); }});
    l.append({"sobel", "Edge detection (Sobel)", "Filters", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::sobel(in); }});
    l.append({"laplacian", "Laplacian of Gaussian", "Filters", {P{"sigma", "Sigma", P::Double, 0, 20, 1, 0.1, 1, " px"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::laplacian(in, D(p, "sigma")); }});
    // ---- Geometry
    l.append({"crop", "Crop to selection", "Geometry", {}, true, true, "Ctrl+K",
              [=](const ImageData& in, const QVariantMap&, const QRect& roi) { return Proc::crop(in, roi); }});
    l.append({"rot90cw", "Rotate 90° clockwise", "Geometry", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::rotate90(in, true); }});
    l.append({"rot90ccw", "Rotate 90° counter-clockwise", "Geometry", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::rotate90(in, false); }});
    l.append({"rot180", "Rotate 180°", "Geometry", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::rotate180(in); }});
    l.append({"fliph", "Flip horizontally", "Geometry", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::flip(in, true); }});
    l.append({"flipv", "Flip vertically", "Geometry", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::flip(in, false); }});
    l.append({"bin", "Bin (downsample)", "Geometry", {P{"factor", "Factor", P::Int, 2, 16, 2, 1, 0, " ×"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::bin(in, I(p, "factor")); }});
    // ---- Math
    l.append({"invert", "Invert contrast", "Math", {}, false, false, "Ctrl+I",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::invert(in); }});
    l.append({"normalize", "Normalise to 0–1", "Math", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::normalize(in); }});
    l.append({"log", "Logarithm", "Math", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::logImage(in); }});

    // ---- Denoise
    l.append({"nlm", "Non-local means", "Denoise",
              {P{"h", "Strength", P::Double, 0.2, 5, 1.0, 0.1, 2, " σ"}, P{"patch", "Patch radius", P::Int, 1, 4, 2, 1, 0, " px"},
               P{"search", "Search radius", P::Int, 2, 12, 5, 1, 0, " px"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::nonLocalMeans(in, D(p, "h"), I(p, "patch"), I(p, "search")); }});
    l.append({"bilateral", "Bilateral (edge-preserving)", "Denoise",
              {P{"ss", "Spatial sigma", P::Double, 0.5, 8, 2, 0.1, 1, " px"}, P{"sr", "Range sigma", P::Double, 0.05, 3, 0.5, 0.05, 2, " × std"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::bilateral(in, D(p, "ss"), D(p, "sr")); }});
    l.append({"diffusion", "Anisotropic diffusion (Perona–Malik)", "Denoise",
              {P{"iter", "Iterations", P::Int, 1, 200, 15, 1, 0}, P{"kappa", "Edge threshold", P::Double, 0.1, 10, 1.0, 0.1, 2, " × noise"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::anisotropicDiffusion(in, I(p, "iter"), D(p, "kappa")); }});
    l.append({"wiener", "Adaptive Wiener filter", "Denoise", {P{"radius", "Window radius", P::Int, 1, 15, 2, 1, 0, " px"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::wiener(in, I(p, "radius")); }});
    l.append({"radialwiener", "Radial Wiener filter (FFT)", "Denoise", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::radialWiener(in); }});
    l.append({"outliers", "Remove hot / dead pixels", "Denoise",
              {P{"thr", "Threshold", P::Double, 2, 30, 6, 0.5, 1, " σ"}, P{"radius", "Median radius", P::Int, 1, 4, 1, 1, 0, " px"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::removeOutliers(in, D(p, "thr"), I(p, "radius")); }});
    l.append({"scanrows", "Scan-line (row) noise correction", "Denoise", {P{"rows", "Correct rows (off = columns)", P::Bool, 0, 1, 1}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::scanLineCorrection(in, B(p, "rows")); }});
    // ---- Contrast
    l.append({"clahe", "CLAHE (adaptive histogram equalisation)", "Contrast",
              {P{"tiles", "Tiles across", P::Int, 1, 32, 8, 1, 0}, P{"clip", "Clip limit", P::Double, 1, 20, 2.5, 0.1, 1}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::clahe(in, I(p, "tiles"), D(p, "clip")); }});
    l.append({"equalize", "Histogram equalisation", "Contrast", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::equalize(in); }});
    // ---- Edges & features
    l.append({"localstd", "Local variance map (std)", "Edges && Features", {P{"radius", "Window radius", P::Int, 1, 30, 3, 1, 0, " px"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::localStd(in, I(p, "radius")); }});
    l.append({"graddir", "Gradient (direction as colour wheel)", "Edges && Features", {P{"sigma", "Smoothing", P::Double, 0, 20, 1.5, 0.1, 1, " px"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::gradientDirection(in, D(p, "sigma")); }});
    // ---- Morphology
    auto morph = [&](const char* id, const char* name, Proc::Morph m) {
        l.append({id, name, "Morphology", {P{"radius", "Radius", P::Int, 1, 50, 3, 1, 0, " px"}}, false, false, "",
                  [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::morphology(in, m, I(p, "radius")); }});
    };
    morph("erode", "Erode (minimum)", Proc::Morph::Erode);
    morph("dilate", "Dilate (maximum)", Proc::Morph::Dilate);
    morph("open", "Opening", Proc::Morph::Open);
    morph("close", "Closing", Proc::Morph::Close);
    morph("tophatw", "White top-hat (bright features)", Proc::Morph::TopHatWhite);
    morph("tophatb", "Black top-hat (dark features)", Proc::Morph::TopHatBlack);
    // ---- Threshold
    l.append({"otsu", "Threshold — automatic (Otsu)", "Threshold", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::thresholdOtsu(in); }});
    l.append({"thrpct", "Threshold — by percentile", "Threshold", {P{"pct", "Keep pixels brighter than", P::Double, 0.1, 99.9, 90, 0.5, 1, " %"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::thresholdPercentile(in, D(p, "pct")); }});
    // ---- FFT extras
    l.append({"bragg", "Bragg (lattice) filter — keep periodic", "FFT",
              {P{"k", "Peak threshold", P::Double, 1, 15, 4, 0.5, 1, " σ"}, P{"rad", "Mask radius", P::Double, 1, 40, 4, 0.5, 1, " px"},
               P{"minf", "Ignore near centre", P::Double, 1, 100, 6, 1, 0, " px"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::braggFilter(in, D(p, "k"), D(p, "rad"), D(p, "minf"), false); }});
    l.append({"notch", "Periodic-noise removal — remove peaks", "FFT",
              {P{"k", "Peak threshold", P::Double, 1, 15, 6, 0.5, 1, " σ"}, P{"rad", "Mask radius", P::Double, 1, 40, 3, 0.5, 1, " px"},
               P{"minf", "Ignore near centre", P::Double, 1, 100, 10, 1, 0, " px"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::braggFilter(in, D(p, "k"), D(p, "rad"), D(p, "minf"), true); }});
    l.append({"autocorr", "Autocorrelation", "FFT", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::autocorrelation(in); }});
    // ---- Geometry extras
    l.append({"rotate", "Rotate by angle", "Geometry",
              {P{"deg", "Angle", P::Double, -180, 180, 0, 0.5, 2, "°"},
               P{"mode", "Corners", P::Choice, 0, 2, 0, 1, 0, "",
                 {"Crop — keep aspect ratio, no empty corners", "Keep size — fill corners", "Expand — whole image, fill corners"}}},
              false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::rotateFree(in, D(p, "deg"), p.value("mode").toInt()); }});
    l.append({"resize", "Resize (bilinear)", "Geometry", {P{"f", "Scale factor", P::Double, 0.05, 8, 2, 0.05, 2, " ×"}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::resize(in, D(p, "f")); }});
    // ---- Math extras
    l.append({"scaleoffset", "Multiply and add constant", "Math",
              {P{"mul", "Multiply by", P::Double, -1e6, 1e6, 1, 0.1, 4}, P{"add", "Then add", P::Double, -1e9, 1e9, 0, 1, 3}}, false, false, "",
              [=](const ImageData& in, const QVariantMap& p, const QRect&) { return Proc::scaleOffset(in, D(p, "mul"), D(p, "add")); }});
    l.append({"sqrt", "Square root", "Math", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::sqrtImage(in); }});
    l.append({"square", "Square", "Math", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::squareImage(in); }});
    l.append({"abs", "Absolute value", "Math", {}, false, false, "",
              [=](const ImageData& in, const QVariantMap&, const QRect&) { return Proc::absImage(in); }});
    return l;
}

const QList<Def>& all() {
    static const QList<Def> d = build();
    return d;
}

const Def* find(const QString& id) {
    for (const Def& d : all())
        if (d.id == id) return &d;
    return nullptr;
}

QVariantMap defaults(const Def& d) {
    QVariantMap m;
    for (const Param& p : d.params) {
        if (p.type == Param::Bool) m[p.key] = p.def != 0;
        else if (p.type == Param::Int || p.type == Param::Choice) m[p.key] = int(p.def);
        else m[p.key] = p.def;
    }
    return m;
}

QString describe(const Def& d, const QVariantMap& p) {
    QStringList parts;
    for (const Param& q : d.params) {
        if (q.type == Param::Bool) continue;
        if (q.type == Param::Choice) {
            parts << q.choices.value(p.value(q.key).toInt()).toLower();
            continue;
        }
        parts << QString("%1 %2%3").arg(q.label.section(' ', 0, 0).toLower()).arg(p.value(q.key).toDouble(), 0, 'g', 4).arg(q.suffix);
    }
    QString name = d.name.section(" (", 0, 0);
    return parts.isEmpty() ? name : name + " (" + parts.join(", ") + ")";
}

}  // namespace Ops

// ---------------------------------------------------------------------------
ProcessingPanel::ProcessingPanel(QWidget* parent) : QWidget(parent) {
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(8, 6, 8, 8);
    m_title = new QLabel(this);
    m_title->setWordWrap(true);
    l->addWidget(m_title);
    m_body = new QWidget(this);
    m_form = new QFormLayout(m_body);
    m_form->setContentsMargins(0, 4, 0, 0);
    l->addWidget(m_body);
    showOp(nullptr, {}, {});
}

void ProcessingPanel::showOp(const Ops::Def* def, const QVariantMap& params, const QString& src) {
    while (m_form->rowCount() > 0) m_form->removeRow(0);
    m_params = params;
    if (!def) {
        m_title->setText(Theme::css("<i style='color:#8a98ad'>Select a processed image to edit its settings.<br>"
                         "Use the <b>Processing</b> menu to create one.</i>"));
        return;
    }
    m_title->setText(QString(Theme::css("<b>%1</b><br><span style='color:#8a98ad'>source: %2</span>")).arg(def->name, src));
    if (def->params.isEmpty()) {
        m_form->addRow(new QLabel(Theme::css("<i style='color:#8a98ad'>No adjustable parameters.</i>")));
        return;
    }
    for (const Ops::Param& p : def->params) {
        const QString key = p.key;
        if (p.type == Ops::Param::Bool) {
            auto* cb = new QCheckBox(p.label);
            cb->setChecked(params.value(key).toBool());
            connect(cb, &QCheckBox::toggled, this, [this, key](bool v) { m_params[key] = v; emit paramsChanged(m_params); });
            m_form->addRow(cb);
            continue;
        }
        if (p.type == Ops::Param::Choice) {
            auto* cb = new QComboBox;
            cb->addItems(p.choices);
            cb->setCurrentIndex(params.value(key).toInt());
            connect(cb, &QComboBox::currentIndexChanged, this, [this, key](int v) { m_params[key] = v; emit paramsChanged(m_params); });
            m_form->addRow(p.label, cb);
            continue;
        }
        // spin box + slider; slider is logarithmic for wide ranges
        auto* row = new QWidget;
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto* slider = new QSlider(Qt::Horizontal);
        slider->setRange(0, 1000);
        bool logScale = p.min > 0 && p.max / p.min > 50;
        auto toSlider = [p, logScale](double v) {
            double t = logScale ? std::log(v / p.min) / std::log(p.max / p.min) : (v - p.min) / (p.max - p.min);
            return int(std::lround(std::clamp(t, 0.0, 1.0) * 1000));
        };
        auto fromSlider = [p, logScale](int s) {
            double t = s / 1000.0;
            return logScale ? p.min * std::pow(p.max / p.min, t) : p.min + t * (p.max - p.min);
        };
        QAbstractSpinBox* spinW;
        if (p.type == Ops::Param::Int) {
            auto* sb = new QSpinBox;
            sb->setRange(int(p.min), int(p.max));
            sb->setValue(params.value(key).toInt());
            sb->setSuffix(p.suffix);
            spinW = sb;
            slider->setValue(toSlider(sb->value()));
            connect(sb, &QSpinBox::valueChanged, this, [=](int v) {
                QSignalBlocker b(slider);
                slider->setValue(toSlider(v));
                m_params[key] = v;
                emit paramsChanged(m_params);
            });
            connect(slider, &QSlider::valueChanged, sb, [=](int s) { sb->setValue(int(std::lround(fromSlider(s)))); });
        } else {
            auto* sb = new QDoubleSpinBox;
            sb->setRange(p.min, p.max);
            sb->setDecimals(p.decimals);
            sb->setSingleStep(p.step);
            sb->setValue(params.value(key).toDouble());
            sb->setSuffix(p.suffix);
            sb->setKeyboardTracking(false);
            spinW = sb;
            slider->setValue(toSlider(sb->value()));
            connect(sb, &QDoubleSpinBox::valueChanged, this, [=](double v) {
                QSignalBlocker b(slider);
                slider->setValue(toSlider(v));
                m_params[key] = v;
                emit paramsChanged(m_params);
            });
            connect(slider, &QSlider::valueChanged, sb, [=](int s) { sb->setValue(fromSlider(s)); });
        }
        spinW->setMinimumWidth(90);
        h->addWidget(slider, 1);
        h->addWidget(spinW);
        m_form->addRow(p.label, row);
    }
}
