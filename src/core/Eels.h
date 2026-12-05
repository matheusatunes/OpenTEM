#pragma once
// Electron energy-loss spectroscopy (EELS) and energy-filtered TEM (EFTEM) analysis.
//
//  * spectrum images (Gatan dual EELS: low loss + high loss on the same pixel grid) and single spectra
//  * zero-loss-peak (ZLP) position, width and per-pixel alignment (both spectra shifted together)
//  * relative thickness t/λ by the log-ratio method, absolute thickness with the inelastic mean free
//    path of Malis et al. (1988, Z_eff of an element, alloy or compound) or Iakoubovskii et al. (2008,
//    density, with the collection-angle correction)
//  * Fourier-log (low loss → single-scattering distribution) and Fourier-ratio (core loss ÷ low loss)
//    deconvolution of plural scattering (Egerton, EELS in the Electron Microscope, 3rd ed., 2011)
//  * power-law background (log-log least squares or Egerton's two-area method), edge integrals,
//    jump-ratio maps, an edge list (K, L2,3, M4,5 from the X-ray absorption-edge table)
//  * EFTEM: jump ratio, three-window elemental map and log-ratio thickness from filtered images
// Energies are in eV throughout. The conventions follow exSpy/HyperSpy where both exist, so results
// can be compared (docs/EELS.md).
#include "core/ImageData.h"
#include <QRect>
#include <QString>
#include <functional>
#include <vector>

namespace Eels {

// ---------------------------------------------------------------- data
struct Data {
    QString name;
    int w = 1, h = 1, n = 0;   // pixels × channels (a single spectrum is 1 × 1)
    std::vector<float> d;      // [c][y][x]: channel slowest (as Gatan stores it)
    double e0 = 0, de = 1;     // eV of channel 0, eV per channel
    double exposure = 0;       // s per pixel (0 = unknown)
    bool lowLoss = false;      // contains the zero-loss peak
    double scaleX = 0;         // m per pixel (0 = uncalibrated)
    QString source;            // file name
    std::shared_ptr<const nlohmann::json> meta;  // the DM image tags (microscope, spectrometer)
    QList<QPair<QString, QString>> properties;
    double energy(int c) const { return e0 + de * c; }
    int channel(double e) const;                 // nearest channel, clamped
    double channelF(double e) const { return (e - e0) / de; }
    size_t pixels() const { return size_t(w) * size_t(h); }
    float at(int x, int y, int c) const { return d[size_t(c) * pixels() + size_t(y) * w + x]; }
    std::vector<double> spectrum(int x, int y) const;
    std::vector<double> sum(const QRect& r = QRect()) const;  // r null = all pixels
    std::vector<double> axis() const;
};
using DataPtr = std::shared_ptr<Data>;

struct Microscope {
    double e0keV = 300;  // beam energy
    double alpha = 0;    // convergence semi-angle (mrad)
    double beta = 0;     // collection semi-angle (mrad)
    bool known = false;  // read from the file
};
Microscope microscopeFrom(const nlohmann::json* tags);
double elementPrior(int z);  // how often an element turns up in TEM specimens (1 common … 0.1 rare / radioactive)  // Gatan tags: Microscope Info / EELS / Experimental Conditions

// ---------------------------------------------------------------- zero-loss peak
// Energy of the ZLP maximum (parabolic sub-channel). Searched in [-search, +search] eV around 0 if that
// range lies in the spectrum, else over the whole spectrum.
double zlpPosition(const double* s, int n, double e0, double de, double search = 50);
double zlpFwhm(const double* s, int n, double e0, double de);  // eV (half-maximum crossings, interpolated)
std::vector<float> zlpMap(const Data& ll, double search = 50);  // per pixel
// Shift every pixel's spectrum by -(zlp - target) (linear interpolation; channels shifted in from
// outside the range repeat the edge value). Applied to the low loss and to the high loss of the same scan.
void shiftSpectra(Data& d, const std::vector<float>& zlp, double target = 0);

// ---------------------------------------------------------------- thickness
// Elastic-scattering threshold: the first point after the ZLP where the smoothed spectrum stops falling
// (|slope| ≤ the smallest |slope| in [start, start + window] eV; exSpy's estimate_elastic_scattering_threshold).
double elasticThreshold(const double* s, int n, double e0, double de, double window = 10, double start = 1);
struct LogRatio {
    std::vector<float> tOverLambda, I0, It, threshold;  // per pixel (threshold in eV)
};
LogRatio logRatio(const Data& ll, double window = 10, double start = 1);
double logRatioSpectrum(const std::vector<double>& s, double e0, double de, double* I0 = nullptr, double* It = nullptr, double* thr = nullptr);

// Inelastic mean free paths (nm). E0 in keV, angles in mrad, density in g/cm³.
double relativisticF(double e0keV);
double mfpMalis(double e0keV, double betaMrad, double zeff);           // Malis, Cheng & Egerton (1988)
double mfpIakoubovskii(double density, double e0keV);                  // Iakoubovskii et al. (2008), large β
double iakoubovskiiAngularCorrection(double density, double e0keV, double alpha, double beta);  // multiply t/λ

// Compositions for Z_eff and density estimates.
struct Composition {
    std::vector<std::pair<int, double>> atomic;  // Z, atomic fraction (sums to 1)
    QString error;
    bool ok() const { return !atomic.empty() && error.isEmpty(); }
    QString describe() const;                    // "Ti 33.3 · O 66.7 at%"
};
// "TiO2", "Al2O3", "Ti-6Al-4V" (balance first, wt%), "Fe 70 Cr 18 Ni 12" (numbers = wt% or at% by flag).
Composition parseComposition(const QString& text, bool numbersAreWeight = true);
double zeffMalis(const Composition& c);       // Σ f Z^1.3 / Σ f Z^0.3 (atomic fractions)
double densityMixture(const Composition& c);  // 1/ρ = Σ w/ρ_i — alloys only (0 if an element has no solid density)
double elementDensity(int z);                 // g/cm³ at room temperature (0 for gases)
struct Material { const char* name; const char* formula; double density; };
const std::vector<Material>& materials();     // common TEM materials with known densities

// ---------------------------------------------------------------- background and edges
struct PowerLaw {
    double A = 0, r = 0;
    bool ok = false;
    double at(double e) const { return e > 0 ? A * std::pow(e, -r) : 0; }  // counts per channel
};
enum class BgMethod { LogLeastSquares = 0, TwoArea = 1 };
PowerLaw fitPowerLaw(const double* s, double e0, double de, int n, double a, double b, BgMethod m);

struct Edge {
    int z = 0;
    QString shell;        // "K", "L1", "L2,3", "M2,3", "M4,5", "N4,5", …
    double onset = 0;     // eV (Gatan EELS Atlas, via exSpy)
    bool major = true;    // relevance in the atlas
    char shape = '?';     // A abrupt, W white line, D delayed maximum, V very delayed, B broad threshold peak
    QString label() const;
    bool delayed() const { return shape == 'D' || shape == 'V' || shape == 'B'; }
};
std::vector<Edge> edgesOf(int z, bool withMinor = false);                      // every tabulated EELS edge of an element
std::vector<Edge> edgesIn(double eMin, double eMax, bool withMinor = false);   // every element's edges in a range

// Automatic edge search: rises of ln I against ln E above the smooth power-law trend, at `sensitivity` × the local
// noise of that slope, each matched to tabulated onsets. Ranking favours the major edges, elements whose other edges
// in the range are also found (and penalises missing ones), and elements common in TEM specimens.
struct EdgeCandidate {
    double energy = 0;        // where the rise starts (eV)
    double peak = 0;          // steepest point of the rise (eV)
    double width = 0;         // FWHM of the slope peak (eV): sharp edges rise within a few eV, delayed ones slowly
    double significance = 0;  // × counting noise of the slope
    double jump = 0;          // mean after the rise / extrapolated power-law background
    std::vector<std::pair<Edge, double>> matches;  // best first, scores normalised to the best = 1 … relative
    double best = 0;          // absolute score of the best match (0 = nothing tabulated fits → fine structure?)
};
std::vector<EdgeCandidate> findEdges(const std::vector<double>& s, double e0, double de, double sensitivity = 6);
struct EdgeWindows {
    double bg0 = 0, bg1 = 0;    // background fit window
    double sig0 = 0, sig1 = 0;  // integration window
};
// Background window kept clear of `below` (onsets of other edges in the spectrum): it starts at least halfway
// between the nearest lower edge and this one.
EdgeWindows defaultWindows(const Edge& e, double eMin, double eMax, const std::vector<double>& below = {});

struct EdgeResult {
    std::vector<float> signal;  // background-subtracted integral (counts)
    std::vector<float> jump;    // mean(post window) / mean(pre-edge window)
    std::vector<float> r;       // power-law exponent of the background
};
// Per pixel. `progress(done, total)` may cancel (returns false).
EdgeResult edgeMap(const Data& hl, const EdgeWindows& w, BgMethod m, const std::function<bool(int, int)>& progress = {});
// One spectrum: background curve over [bg0, end] and the integral.
double edgeSpectrum(const std::vector<double>& s, double e0, double de, const EdgeWindows& w, BgMethod m,
                    std::vector<double>* background = nullptr, PowerLaw* fit = nullptr);

// ---------------------------------------------------------------- deconvolution
// Fourier-log: single-scattering distribution (ZLP removed, broadened by the ZLP shape) of a low-loss
// spectrum. The ZLP is the spectrum up to the elastic threshold. addZlp puts the ZLP back.
std::vector<double> fourierLog(const std::vector<double>& s, double e0, double de, bool addZlp = false, double* I0 = nullptr);
// Fourier-ratio: core-loss spectrum (ideally background-subtracted) deconvolved by the low-loss spectrum
// of the same pixel, reconvolved with a Gaussian of the ZLP width. Both on the same eV/channel.
std::vector<double> fourierRatio(const std::vector<double>& core, double e0core, const std::vector<double>& ll,
                                 double e0ll, double de);
// Whole spectrum images (multi-threaded). Fourier-ratio needs the low loss of the same scan.
DataPtr fourierLogSI(const Data& ll, const std::function<bool(int, int)>& progress = {});
DataPtr fourierRatioSI(const Data& hl, const Data& ll, const std::function<bool(int, int)>& progress = {});

// ---------------------------------------------------------------- EFTEM
// Energy-filtered images of the same area. Energies are window centres (eV), equal slit widths.
ImagePtr eftemJumpRatio(const ImageData& post, const ImageData& pre);
ImagePtr eftemThreeWindow(const ImageData& pre1, double e1, const ImageData& pre2, double e2, const ImageData& post, double e3,
                          ImagePtr* rMap = nullptr);
ImagePtr eftemLogRatio(const ImageData& unfiltered, const ImageData& zeroLoss);  // t/λ
double imageEnergyLoss(const ImageData& img, bool* found = nullptr);  // "Energy loss (eV)" from the DM tags

// Spectrum image ↔ EFTEM: integral image of an energy window (used to test the EFTEM methods).
ImagePtr windowImage(const Data& d, double a, double b);
ImagePtr mapImage(const Data& d, const std::vector<float>& v, const QString& title);

}  // namespace Eels
