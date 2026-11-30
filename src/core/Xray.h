#pragma once
#include <QColor>
#include <QString>
#include <vector>

namespace Xray {
struct Line { QString name; double energy; double weight; };  // energy in keV
int maxZ();
QString symbol(int z);
QString name(int z);
int zOf(const QString& symbol);
std::vector<Line> lines(int z, double minWeight = 0.0);
// Line used for mapping (Kα if ≤ 12 keV, else Lα, else Mα).
Line mainLine(int z);
// Pretty line label, e.g. "Ka" -> "Kα"
QString pretty(const QString& line);
// Detector resolution (FWHM, keV) at energy E (Mn Kα reference 130 eV).
double fwhm(double e);
// Periodic-table grid position (row, column) for display, row 8/9 = lanthanides/actinides.
QPair<int, int> gridPos(int z);
// Distinct colour for the n-th selected element.
QColor colorFor(int index);
double atomicWeight(int z);
// Ionisation edge (keV) for the shell of a line (K, L3, M5).
double edgeEnergy(int z, const QString& line);
// Relative sensitivity S (X-ray intensity per unit mass fraction) for a thin
// film: Bethe cross-section × fluorescence yield × line fraction × detector
// efficiency / atomic weight. Mass fractions ∝ I / S (Cliff–Lorimer, standardless).
double sensitivity(int z, const QString& line, double e0keV);
// Peak search + line matching on a spectrum. Returns atomic numbers.
std::vector<int> autoIdentify(const std::vector<double>& counts, double dispersion, double offset);
}
