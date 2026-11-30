#pragma once
// Crystallography core for electron-diffraction indexing: CIF parsing, unit-cell
// expansion, kinematic structure factors, ring (polycrystal) and spot (single-
// crystal zone-axis) indexing.
//
// Units: lengths in Å, reciprocal lengths in 1/Å (no 2π: |g| = 1/d).
// Intensities are kinematic |F|² with screened-Coulomb (Lenz–Wentzel) electron
// scattering factors and a Debye–Waller factor. That is fine for ranking and
// for drawing; real SAED intensities are dynamical anyway. Positions and
// systematic absences are exact (they follow from the lattice and symmetry).
#include <QString>
#include <QStringList>
#include <array>
#include <optional>
#include <vector>

namespace Cryst {

struct V3 {
    double x = 0, y = 0, z = 0;
    V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(double k) const { return {x * k, y * k, z * k}; }
};
double dot(const V3& a, const V3& b);
V3 cross(const V3& a, const V3& b);
double norm(const V3& a);

struct SymOp {
    double R[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    double t[3] = {0, 0, 0};
};

struct Site {
    QString label, element;
    int Z = 0;
    double x = 0, y = 0, z = 0;
    double occ = 1.0;
    double B = 0.5;  // Debye–Waller B (Å²)
};

struct Crystal {
    QString name, formula, spaceGroup, source;  // source: file path or "COD 1234567"
    double a = 0, b = 0, c = 0, alpha = 90, beta = 90, gamma = 90;  // Å, degrees
    std::vector<SymOp> ops;
    std::vector<Site> asym;  // as given in the CIF
    std::vector<Site> cell;  // full unit cell after applying the symmetry operators
    QStringList warnings;
    // derived by finalize()
    V3 A[3];      // direct basis vectors a, b, c (Cartesian, Å)
    V3 Bs[3];     // reciprocal basis a*, b*, c* (Cartesian, 1/Å)
    double volume = 0;

    bool finalize(QString* err);  // build bases and expand the cell
    V3 gvec(int h, int k, int l) const { return Bs[0] * h + Bs[1] * k + Bs[2] * l; }
    V3 rvec(int u, int v, int w) const { return A[0] * u + A[1] * v + A[2] * w; }
    QString summary() const;  // "Al  Fm-3m  a=4.049 Å"
};

std::optional<Crystal> parseCif(const QString& text, QString* err);
std::optional<Crystal> loadCif(const QString& path, QString* err);

// Electron scattering factor (Å) at s = sinθ/λ = 1/(2d) (1/Å); screened Coulomb model.
double scatteringFactor(int Z, double s);

struct Reflection {
    int h = 0, k = 0, l = 0;
    double g = 0;  // |g| = 1/d (1/Å)
    double I = 0;  // |F|² relative to the strongest reflection (0..1)
    V3 gc;         // Cartesian reciprocal vector
};
// All allowed reflections with 0 < |g| ≤ gmax (kinematically extinct ones removed).
std::vector<Reflection> reflections(const Crystal& c, double gmax);

// Reflections grouped into rings (same d); `label` lists symmetry-distinct members ("111", "333/511").
struct Family {
    double g = 0, I = 0;  // I summed over the ring (multiplicity × |F|²), relative
    int mult = 0;
    int h = 0, k = 0, l = 0;  // representative
    QString label;
};
std::vector<Family> families(const std::vector<Reflection>& refl);

QString hklString(int h, int k, int l, bool brackets = false);  // "1-11" or "(1 -1 1)"
QString uvwString(int u, int v, int w);                         // "[1 -1 0]"

// ---------------------------------------------------------------- ring indexing
struct RingMatch {
    int ring = -1;      // index of the measured ring
    int family = -1;    // index into families, -1 = unmatched
    double gMeas = 0, gCalc = 0, errPct = 0;
};
struct RingSolution {
    int phase = -1;
    double scale = 1;  // measured/calculated (calibration correction)
    int matched = 0;
    double rmsPct = 0;
    std::vector<RingMatch> matches;
};
// gMeas: measured ring radii in 1/Å. tolPct: matching tolerance; scaleTolPct: allowed calibration error.
RingSolution indexRings(const std::vector<Family>& fam, const std::vector<double>& gMeas, double tolPct, double scaleTolPct);

// ---------------------------------------------------------------- unknown / multiphase
// Ring positions (|g|, 1/Å) allowed by the lattice centring alone (first letter of the H-M symbol),
// for fast screening of database candidates from cell + space group metadata (no atoms needed).
// More permissive than a full structure (no glide/screw absences) — screening only.
std::vector<double> latticeRingG(double a, double b, double c, double alpha, double beta, double gamma, const QString& spaceGroup, double gmax);

// How well calculated ring positions explain the measured ones. Matches in dense regions of the
// calculated list are worth less (they could be chance), so big cells do not win by default.
struct ScreenScore {
    int matched = 0;
    double score = 0;   // Σ over matched rings of (1 − chance probability)
    double rmsPct = 0;
    double scale = 1;
    std::vector<int> rings;  // matched measured rings
};
ScreenScore screenRings(const std::vector<double>& calcG, const std::vector<double>& gMeas, double tolPct, double scaleTolPct);

// Fraction of the expected ring intensity (inside the measured g range) that is actually observed:
// a real phase must show its strong rings, not only weak ones.
double intensityCoverage(const std::vector<Family>& fam, const RingSolution& s, double gLo, double gHi);

// Several phases at once: greedily add the phase that explains the most (informative) unexplained
// rings while showing its strong rings; all phases share one calibration.
struct PhaseAssignment {
    int phase = -1;
    RingSolution sol;           // its matches against all rings (at the common scale)
    std::vector<int> newRings;  // rings it was the first to explain
    double coverage = 0;
    std::vector<int> alternatives;  // phases that explain the same rings about as well (e.g. isostructural)
};
struct MultiRingResult {
    std::vector<PhaseAssignment> phases;
    std::vector<int> unexplained;
    double scale = 1;
};
MultiRingResult indexRingsMulti(const std::vector<const std::vector<Family>*>& fams, const std::vector<double>& gMeas, double tolPct,
                                double scaleTolPct, int maxPhases = 6);

// ---------------------------------------------------------------- spot indexing
struct V2 {
    double x = 0, y = 0;
};
struct SpotSolution {
    int phase = -1;
    int uvw[3] = {0, 0, 0};
    int h1[3] = {0, 0, 0}, h2[3] = {0, 0, 0};  // indices assigned to the two reference spots
    int ref1 = 0, ref2 = 1;                    // which measured spots were the references
    double R[3][3] = {};                       // crystal Cartesian → detector (x right, y up, z out of screen)
    double scale = 1;                          // measured/calculated |g|
    int matched = 0, total = 0;
    double rmsPct = 0;
    std::vector<std::array<int, 3>> spotHkl;  // assigned indices per measured spot (000 = unmatched)
};
// spots: measured g vectors relative to the centre, detector frame (x right, y UP), 1/Å.
std::vector<SpotSolution> indexSpots(const Crystal& c, const std::vector<Reflection>& refl, const std::vector<V2>& spots,
                                     double lenTolPct, double angTolDeg, double scaleTolPct, int maxSolutions = 40);

struct SimSpot {
    V2 p;  // detector frame (x right, y up), 1/Å, already scaled
    double I = 0;
    int h = 0, k = 0, l = 0;
};
// Zero-order Laue zone pattern for a solution.
std::vector<SimSpot> simulateZone(const std::vector<Reflection>& refl, const SpotSolution& s);

}  // namespace Cryst
