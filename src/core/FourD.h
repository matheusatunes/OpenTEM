#pragma once
// 4D-STEM / scanning (precession) electron diffraction core: dataset access, virtual detectors,
// Bragg-peak finding, lattice fitting and strain.
//
// Datasets are memory-mapped (a 17 GB SPED scan is not copied into RAM; the OS page cache keeps
// what fits). Formats: NanoMegas / ASTAR block files (.blo, 8- or 16-bit frames); Dectris ARINA NeXus
// (*_master.h5, bitshuffle-LZ4); Quantum Detectors Merlin (.mib, U08 / U16 / U32 frames, big-endian).
//
// Diffraction-pattern (DP) coordinates are pixels, x right / y DOWN (image rows). Strain and
// rotation are reported in a right-handed frame x right / y UP on the DP (rotation positive
// counter-clockwise), optionally rotated by a user angle.
#include "core/ImageData.h"
#include <QFile>
#include <QImage>
#include <QRect>
#include <QString>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace FourD {

// Progress / cancellation shared between a worker and the UI.
struct Job {
    std::atomic<double> progress{0};
    std::atomic<bool> cancel{false};
};

class Dataset {
public:
    static bool isFourDFile(const QString& path);  // by extension / magic
    static std::unique_ptr<Dataset> open(const QString& path, QString* err);
    ~Dataset();

    QString path, format;
    int scanW = 0, scanH = 0, frames = 0;  // scan positions in use: frames = scanW*scanH
    int headerW = 0, headerH = 0;          // scan size written in the file
    int framesInFile = 0;                  // complete patterns stored
    int rowStride = 0;                     // patterns per scan row in the file (> scanW: repeated / extra columns are skipped)
    int dpW = 0, dpH = 0, bytesPerPixel = 2;
    double scanStepNm = 0;    // real-space step (nm)
    double dpCal = 0;         // reciprocal calibration, 1/Å per DP pixel (0 = unknown)
    double energyKeV = 0, precessionDeg = 0, precessionHz = 0, exposureMs = 0;
    QString notes;            // acquisition notes as stored in the file
    QList<QPair<QString, QString>> properties;
    ImagePtr storedVbf;       // navigation (VBF) image written by the acquisition software, if any

    // Scan layout: width, height and patterns per file row (e.g. every line recorded twice → stride = 2 × width).
    bool setLayout(int w, int h, int stride, QString* err = nullptr);
    int frameOf(int pos) const { return (pos / scanW) * rowStride + pos % scanW; }
    const uchar* framePtr(int pos) const { return m_data + qint64(frameOf(pos)) * m_stride; }  // directly usable files only
    // true when frames are not usable in place (compressed, or big-endian) and go through decodeFrame()
    bool compressed() const { return m_codec != Codec::Raw; }
    void decodeFrame(int pos, uint16_t* out) const;  // decoded files (16-bit)
    QString accessNote;                              // how frames are read, for the info line (e.g. "compressed (decoded on the fly)")
    void frameFloat(int pos, float* out) const;  // raw counts as float
    std::vector<uint8_t> detectorMask;           // pixels excluded by the detector (may be empty)
    double wavelengthA() const;                // electron wavelength (Å)

    static bool isArinaCandidate(const QString& path);
    static std::unique_ptr<Dataset> openArina(const QString& path, QString* err);
    static bool isMibCandidate(const QString& path);
    static std::unique_ptr<Dataset> openMib(const QString& path, QString* err);

private:
    enum class Codec { Raw, Bslz4, U16BE, U32BE };
    Codec m_codec = Codec::Raw;
    void decodeMib(int pos, uint16_t* out) const;
    std::vector<std::unique_ptr<QFile>> m_files;  // compressed (ARINA) data files
    std::vector<uchar*> m_maps;
    std::vector<const uchar*> m_chunkPtr;         // per frame: compressed chunk
    std::vector<uint32_t> m_chunkLen;
    QFile m_file;
    uchar* m_map = nullptr;
    const uchar* m_data = nullptr;
    qint64 m_stride = 0;
};

// bitshuffle + LZ4 chunk (HDF5 filter 32008) → raw bytes; false if it does not decode to exactly outBytes.
bool bslz4Decode(const uint8_t* chunk, size_t n, uint8_t* out, size_t outBytes, size_t elemSize);

// Navigation image stored in the file (or a null image), for file-browser thumbnails.
QImage readThumbnail(const QString& path);

// Repeated scan lines: if the patterns half a row apart are as similar as neighbours (each line recorded twice),
// returns the true line width (scanW / 2), else 0. Samples a few hundred patterns.
int detectRepeatedLines(const Dataset& ds);

// ---------------------------------------------------------------- statistics / bad pixels
struct BadFix {
    int idx;                 // pixel to replace
    std::vector<int> nbrs;   // good neighbours whose mean replaces it
};
struct Stats {
    std::vector<float> mean, max;   // DP-sized
    std::vector<float> total;       // per scan position (sum of the pattern)
    std::vector<uint8_t> bad;       // DP-sized: 1 = dead / hot / chip-gap pixel
    std::vector<BadFix> fixes;
    double cx = 0, cy = 0;          // direct beam in the mean pattern (px)
    double bfRadius = 0;            // radius of the central disk (px)
};
Stats computeStats(const Dataset& ds, Job* job);
// Bad pixels from a mean pattern: rows/columns that differ from their neighbours (chip edges) and isolated dead/hot pixels.
void findBadPixels(const std::vector<float>& mean, int w, int h, std::vector<uint8_t>& bad, std::vector<BadFix>& fixes);
void applyFixes(float* dp, const std::vector<BadFix>& fixes);
// Mean pattern of a set of scan positions (bad pixels fixed).
std::vector<float> meanPattern(const Dataset& ds, const std::vector<int>& positions, const std::vector<BadFix>& fixes, Job* job = nullptr);
// Direct beam position + central disk radius on a pattern (search near the guess, radius ≤ rMax).
void findCentralDisk(const std::vector<float>& dp, int w, int h, double* cx, double* cy, double* radius);

// ---------------------------------------------------------------- virtual detectors
struct Shape {
    double cx = 0, cy = 0, rIn = 0, rOut = 10;  // disk if rIn <= 0, else annulus
};
std::vector<int> maskPixels(int w, int h, const std::vector<Shape>& shapes, const std::vector<uint8_t>& bad);
// Sum of the masked pixels for every scan position.
std::vector<float> virtualImage(const Dataset& ds, const std::vector<int>& pixels, Job* job);
// Patterns with much lower total intensity than their neighbours (detector read-out drop-outs): fraction of positions.
double dropoutFraction(const std::vector<float>& total);
// Drop-out positions: total intensity below 70 % of the median of the 5×5 neighbourhood.
std::vector<uint8_t> dropoutMask(const std::vector<float>& total, int W, int H);
// Replace masked pixels by the median of their unmasked neighbours (3×3, growing if needed).
void fillMasked(std::vector<float>& img, const std::vector<uint8_t>& mask, int W, int H);
// Centre of mass of the masked pixels (x, y in DP px) for every scan position.
void comImages(const Dataset& ds, const std::vector<int>& pixels, std::vector<float>& comX, std::vector<float>& comY, Job* job);

// ---------------------------------------------------------------- Bragg peaks
struct Peak {
    float x = 0, y = 0, I = 0;  // DP px (full resolution), integrated background-subtracted intensity
};
struct PeakParams {
    int bin = 2;               // detection on a binned pattern
    double sigma = 1.0;        // Gaussian smoothing (binned px)
    double bgRadius = 7;       // local background box half-size (binned px)
    double threshold = 6;      // significance above background (Poisson σ)
    int minSep = 4;            // minimum peak separation (binned px)
    int maxPeaks = 60;
    double intRadius = 3.5;    // integration / centroid radius (full px)
    double countScale = 1;     // patterns averaged (mean patterns are less noisy)
    double minI = 0;           // discard integrated intensities below this
};
std::vector<Peak> findPeaks(const float* dp, int w, int h, const PeakParams& p);

struct PeakList {
    std::vector<uint32_t> start;  // frames + 1
    std::vector<Peak> peaks;
    int count(int f) const { return int(start[size_t(f) + 1] - start[size_t(f)]); }
    const Peak* at(int f) const { return peaks.data() + start[size_t(f)]; }
    bool empty() const { return start.empty(); }
};
// mask (optional, one byte per scan position): only positions with mask ≠ 0 are processed (others get no peaks / no fit).
PeakList findPeaksAll(const Dataset& ds, const std::vector<BadFix>& fixes, const PeakParams& p, Job* job,
                      const std::vector<uint8_t>* mask = nullptr);
// Direct beam of one pattern: strongest peak within `radius` of the guess (or the guess).
void directBeam(const Peak* pk, int n, double gx, double gy, double radius, double* cx, double* cy);

// ---------------------------------------------------------------- lattice and strain
struct Lattice {
    double ox = 0, oy = 0;      // origin (direct beam), px
    double g1x = 0, g1y = 0;    // basis vectors, px
    double g2x = 0, g2y = 0;
    bool valid() const { return std::abs(g1x * g2y - g1y * g2x) > 1e-6; }
};
// Two shortest lattice vectors that index the strong peaks of a (mean) pattern.
bool findLattice(const std::vector<Peak>& peaks, double cx, double cy, Lattice* out, int* indexed = nullptr);
// Least-squares refinement of a lattice against peaks (returns matched count, rms in px).
int refineLattice(const Peak* pk, int n, Lattice& L, double tolFrac, double* rms, int maxIter = 3);

struct LatticeFit {
    float ox = 0, oy = 0, g1x = 0, g1y = 0, g2x = 0, g2y = 0;
    uint16_t n = 0;   // matched peaks (0 = no fit)
    float rms = 0;    // px
};
std::vector<LatticeFit> fitLatticeAll(const PeakList& pl, const Lattice& ref, double tolFrac, int minPeaks, Job* job,
                                      const std::vector<uint8_t>* mask = nullptr);
// Median lattice over the scan positions in `region` (whole scan if empty).
Lattice medianLattice(const std::vector<LatticeFit>& fits, int scanW, int scanH, const QRect& region);

struct StrainMaps {
    std::vector<float> exx, eyy, exy, rot;  // strain (fraction) and rotation (degrees, CCW)
    std::vector<float> dil;                  // (exx + eyy) / 2
    std::vector<uint8_t> valid;
};
// axisDeg: angle of the strain x axis from the DP x axis (CCW, y up).
StrainMaps strain(const std::vector<LatticeFit>& fits, const Lattice& ref, double axisDeg);
// Angle (deg, CCW, y up) of a DP vector given in px (y down).
double vecAngleDeg(double dx, double dy);

}  // namespace FourD
