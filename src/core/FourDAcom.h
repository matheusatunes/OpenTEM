#pragma once
// Automated crystal orientation and phase mapping for (precession) 4D-STEM: every pattern's Bragg
// peaks are compared with simulated zero-order zone patterns (kinematic, precession-broadened
// excitation) of each candidate phase over all beam directions of its fundamental zone, with the
// in-plane rotation searched at every direction (template matching in polar coordinates).
//
// Score = normalised correlation (0…1) of √intensities. Phase reliability = 1 − (best score of
// another phase) / (best score). The Laue group of each phase is found from its structure factors,
// so the beam directions only need to cover one fundamental zone.
#include "core/Crystal.h"
#include "core/FourD.h"
#include <QColor>
#include <array>
#include <cstdint>

namespace Acom {

struct Phase {
    QString name;  // display label
    QString id;    // caller's identifier (library key / file)
    Cryst::Crystal crystal;
    std::vector<Cryst::Reflection> refl;
    std::vector<std::array<double, 9>> laue;  // Cartesian rotation matrices (incl. improper ones)
    QColor color;
    bool cubic = false, hexagonal = false;
    // Optional orientation constraint (e.g. precipitates with known orientation relationships to the matrix):
    // only beam directions within zoneTolDeg of these zone axes [uvw] (and their symmetry equivalents) get templates,
    // sampled 3× finer than the template step. Empty = the whole fundamental zone.
    std::vector<std::array<int, 3>> zones;
    double zoneTolDeg = 3.0;
};
// Reflections up to gmax and the Laue group (from |F|²).
void preparePhase(Phase& ph, double gmax);

struct TSpot {
    float r = 0, a = 0, w = 0;  // |g| (1/Å), azimuth (rad), weight
    uint32_t q = 0;             // templates: index of r in Bank::radii (score upper bound)
};
struct Template {
    int phase = 0;
    Cryst::V3 dir, e1, e2;  // beam direction and in-plane axes (crystal Cartesian)
    std::vector<TSpot> spots;  // sorted by r
    float norm = 1;
};
struct BankParams {
    double stepDeg = 1.5;        // angular spacing of beam directions
    double gmax = 1.4;           // 1/Å
    double precessionDeg = 1.0;
    double excitation = 0.012;   // 1/Å (≈ 1/thickness)
    double wavelength = 0.02508; // Å
    double minRelI = 0.002;      // kinematic |F|² relative to the strongest
    int maxSpots = 60;           // strongest spots kept per template (measured patterns have ≤ ~60 peaks; big cells have hundreds)
};
struct Bank {
    std::vector<Phase> phases;
    std::vector<Template> t;
    std::vector<int> perPhase;   // template count per phase
    std::vector<float> radii;    // distinct template spot radii (0.0005 1/Å grid), for the score upper bound
    std::vector<std::vector<int>> nbr;  // templates of the same phase within 2.2 × step (local search)
    std::vector<int> coarse;            // templates covering every phase at ≈ 3 × step (fast screening)
    BankParams p;
};
Bank buildBank(std::vector<Phase> phases, const BankParams& p, FourD::Job* job = nullptr);
// Spots of a single template direction (also used to draw the simulated pattern).
Template makeTemplate(const Phase& ph, int phaseIndex, const Cryst::V3& dir, const BankParams& p);

// Measured peaks → polar spots (1/Å, y up), excluding the direct beam; weights √I.
std::vector<TSpot> toSpots(const FourD::Peak* pk, int n, double cx, double cy, double cal, double gmax, double minR = 0.1);

struct MatchParams {
    double tolG = 0.015;     // positional tolerance (1/Å) …
    double tolRel = 0.02;    // … plus this fraction of |g| (lens distortion, calibration error)
    double angStepDeg = 1.0;
    bool prune = false;      // full search: skip templates whose rotation-free upper bound cannot win (exact, but the bound is loose)
    bool fast = true;        // matchAll: neighbour-guided local search, full search where the score drops (≈ 5–10× faster)
    double otherFloor = 0.5; // other phases are searched only while they could reach this fraction of the best score:
                             // phase + orientation stay exact, reliability is exact up to 1 − otherFloor (a lower limit above)
    // Matrix mode (precipitates embedded in a matrix, e.g. Al alloys): ≥ 0 = index of the matrix phase.
    // Per pattern: the matrix orientation is found first, measured spots on matrix positions are removed, the other
    // phases are scored on the remaining spots only (template spots on matrix positions do not count), and the pattern
    // is a precipitate only if that score reaches precipMin; otherwise it is matrix. Full search (no neighbour seeding).
    int matrixPhase = -1;
    double precipMin = 0.10;  // on Thronsen 2024 dataset A: 0 → 97.36 %, 0.1 → 97.32 %, 0.2 → 93.4 % (the ≥ 2 residual spots rule does most of the work)
};
struct Match {
    int tmpl = -1, phase = -1;
    float angle = 0;   // in-plane rotation (deg): detector azimuth = template azimuth + angle
    float score = 0;
    float other = 0;   // best score of any other phase
    float reliability() const { return score > 0 ? 1.f - other / score : 0.f; }
};
// Matrix mode for one pattern (mp.matrixPhase ≥ 0). Match::other = best score of the other precipitate phases,
// or, for a matrix result, the best precipitate score (below precipMin).
Match matchWithMatrix(const Bank& bank, const std::vector<TSpot>& spots, const MatchParams& mp, int matrixSeed = -1);
// seed: template to evaluate first (e.g. the neighbouring pattern's), speeds up the pruned search.
Match matchSpots(const Bank& bank, const std::vector<TSpot>& spots, const MatchParams& mp, int onlyPhase = -1, int seed = -1);
// Every pattern: direct beam near (cx, cy) (within beamRadius px), then matchSpots.
std::vector<Match> matchAll(const Bank& bank, const FourD::PeakList& pl, double cx, double cy, double beamRadius, double cal,
                            const MatchParams& mp, FourD::Job* job, int scanW = 0,  // scanW > 0: rows in parallel, seeded along each row
                            const std::vector<uint8_t>* mask = nullptr);           // only positions with mask ≠ 0
// Removes isolated mislabels: each position takes the phase that is most frequent in its 3 × 3 neighbourhood when that
// phase occurs more often than its own (positions outside mask are ignored); it then copies the best-scoring
// neighbour of that phase (template, angle, score). Unindexed (phase −1) counts as a phase.
void majorityFilter(std::vector<Match>& m, int W, int H, const std::vector<uint8_t>* mask = nullptr);
// Best calibration (1/Å per px) for a pattern: scans cal0 × [1 − range, 1 + range].
double calibrate(const Bank& bank, const std::vector<FourD::Peak>& peaks, double cx, double cy, double cal0, double range,
                 const MatchParams& mp, Match* best = nullptr);

// Simulated spots of a match in DP pixels (x right, y down) for overlays.
struct DrawSpot {
    double x, y, w;
    int h, k, l;
};
std::vector<DrawSpot> simulate(const Bank& bank, const Match& m, double cx, double cy, double cal);
QString zoneString(const Cryst::Crystal& c, const Cryst::V3& dir);  // "[1 1 0]" or "≈[3 1 0]"
QColor ipfColor(const Phase& ph, const Cryst::V3& dir);             // IPF-Z colour (beam direction)
QImage ipfLegend(const Phase& ph, int size);

}  // namespace Acom
