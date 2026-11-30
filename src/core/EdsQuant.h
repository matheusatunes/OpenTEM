#pragma once
#include <QString>
#include <QStringList>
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

Output quantify(const std::vector<double>& counts, double dispersion, double offset, const std::vector<int>& elements, const Settings& s);
// Relative sensitivity (intensity per mass fraction) of the main line/family of Z.
double sensitivity(int z, const QString& line, const Settings& s, bool wholeFamily);
double massAbsorption(int z, double energyKeV);  // cm²/g
double elementDensity(int z);
}
