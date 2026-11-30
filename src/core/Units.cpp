#include "Units.h"
#include <cmath>

namespace Units {

Scaled length(double m) {
    double a = std::fabs(m);
    if (a == 0) return {0, "nm", 1e9};
    if (a < 1e-9) return {m * 1e12, "pm", 1e12};
    if (a < 1e-6) return {m * 1e9, "nm", 1e9};
    if (a < 1e-3) return {m * 1e6, QString::fromUtf8("µm"), 1e6};
    if (a < 1) return {m * 1e3, "mm", 1e3};
    return {m, "m", 1};
}

Scaled reciprocal(double pm) {
    // Prefer 1/nm, the usual unit for FFTs / diffraction
    double a = std::fabs(pm);
    if (a == 0) return {0, "1/nm", 1e-9};
    if (a >= 1e9 * 0.1 || a < 1e6) return {pm * 1e-9, "1/nm", 1e-9};
    return {pm * 1e-6, QString::fromUtf8("1/µm"), 1e-6};
}

QString formatLength(double m, int precision) {
    auto s = length(m);
    return QString::number(s.value, 'g', precision) + " " + s.unit;
}

QString formatReciprocal(double pm, int precision) {
    auto s = reciprocal(pm);
    return QString::number(s.value, 'g', precision) + " " + s.unit;
}

QString formatTime(double s) {
    if (s <= 0) return "0 s";
    if (s < 1e-6) return QString::number(s * 1e9, 'g', 3) + " ns";
    if (s < 1e-3) return QString::number(s * 1e6, 'g', 3) + QString::fromUtf8(" µs");
    if (s < 1) return QString::number(s * 1e3, 'g', 3) + " ms";
    return QString::number(s, 'g', 4) + " s";
}

double niceNumber(double target) {
    if (target <= 0) return 0;
    double e = std::floor(std::log10(target));
    double base = std::pow(10.0, e);
    double f = target / base;
    double n = f >= 5 ? 5 : f >= 2 ? 2 : 1;
    return n * base;
}

}  // namespace Units
