#pragma once
#include <QString>
#include <QStringList>
#include "Xray.h"
#include <vector>

// Standardless thin-film EDX quantification (Cliff–Lorimer with theoretical k-factors).
namespace EdsQuant {

struct Settings {
    double e0 = 200.0;             // kV
    double tiltA = 0, tiltB = 0;   // degrees (shown; take-off angle is used for absorption)
    double takeoff = 22.0;         // degrees
    int bgModel = 0;               // 0 multi-polynomial, 1 side windows (linear)
    bool bgAutoWindows = true;     // exclude peak regions automatically
    int bgOrder = 2;               // 1 linear … 4 quartic
    bool absorption = false;
    double thicknessNm = 50;
    bool useDensity = false;       // otherwise estimated from composition
    double density = 3.0;          // g/cm³
    int xsModel = 0;               // 0 Bethe–Powell relativistic, 1 Bethe–Powell, 2 Bethe
    bool fit = false;              // optimised spectrum fit (overlap deconvolution)
    double window = 1.2;           // × FWHM
    // map post-filter
    bool postFilter = false;
    int postType = 0;              // 0 Gaussian, 1 Average, 2 Radial Wiener
    double postSigma = 1.0;
};
QStringList xsModelNames();
QStringList bgModelNames();

struct Result {
    int z = 0;
    QString line;         // quantified line/family (e.g. "Ka" or "K")
    double energy = 0;    // keV
    double net = 0, sigma = 0;  // counts and 1σ
    double wt = 0, at = 0, atErr = 0;
    double absorptionFactor = 1;
};

struct Output {
    std::vector<Result> results;
    std::vector<double> background;  // per channel
    std::vector<double> fit;         // background + fitted peaks (fit mode)
    double density = 0;              // g/cm³ used for absorption
};

// lineNames (optional, same order as elements): the line to quantify each element with, e.g. "La"; empty = Xray::mainLine.
Output quantify(const std::vector<double>& counts, double dispersion, double offset, const std::vector<int>& elements, const Settings& s,
                const std::vector<QString>& lineNames = {});
// The line used for z: the named one if z has it, else the automatic main line.
Xray::Line lineFor(int z, const QString& name);
// Lines that can be quantified at beam energy e0 within a spectrum ending at maxKeV (lines with weight >= minWeight,
// family order K, L, M, by energy).
std::vector<Xray::Line> choosableLines(int z, double e0, double maxKeV, double minWeight = 0.1);

// X-ray line overlaps: a line of another element closer than tol × detector FWHM to the quantified line.
struct Overlap {
    int z = 0; Xray::Line line;            // quantified element and line
    int zOther = 0; Xray::Line other;      // interfering element and line
    double sepFwhm = 0;                    // |ΔE| / FWHM
};
// Interferences of line l of z with every line (weight >= minWeight, energy <= maxKeV) of the elements in others.
std::vector<Overlap> interferences(int z, const Xray::Line& l, const std::vector<int>& others, double maxKeV, double tol = 1.0,
                                   double minWeight = 0.05);
// All overlaps among the selected elements and their quantified lines.
std::vector<Overlap> overlaps(const std::vector<int>& elements, const std::vector<QString>& lineNames, double maxKeV, double tol = 1.0);
// "Ti Kβ 4.932 keV ↔ V Kα 4.952 keV (0.15 FWHM)"
QString describe(const Overlap& o);
// Text for under a quantification table ("" when there is no overlap); fit = optimized-fit mode is on.
QString overlapNote(const std::vector<Overlap>& ovl, bool fit);
// plain note + overlap warning in orange, as rich text for a QLabel
QString noteHtml(const QString& note, const std::vector<Overlap>& ovl, bool fit);
// Relative sensitivity (intensity per mass fraction) of the main line/family of Z.
double sensitivity(int z, const QString& line, const Settings& s, bool wholeFamily);
double massAbsorption(int z, double energyKeV);  // cm²/g
double elementDensity(int z);
}
