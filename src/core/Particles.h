#pragma once
// Bubble / void, precipitate and grain-size analysis (port of the user's BubbleScope, Python → C++).
// No GUI and no Qt widgets: everything works on plain row-major buffers so it can be scripted and tested.
// All heavy steps are O(N) or O(N·r) and OpenMP-parallel; they run only on the bounding box of the region.
#include <QPolygonF>
#include <QRect>
#include <QString>
#include <cstdint>
#include <vector>

namespace Part {

enum class Mode { Bubbles = 0, Precipitates = 1, Grains = 2 };
enum class Polarity { Bright = 0, Dark = 1, Either = 2 };
enum class Thr { Otsu = 0, Yen, Li, Triangle, Mean, Percentile };
enum class Boundary { Sobel = 0, Direct, Tophat, Frangi };
enum class Lines { Circles = 0, HV, H, V };
enum class Shape3D { Prolate = 0, Sphere, Oblate };

QStringList modeNames();
QStringList thrNames();
QStringList boundaryNames();
QStringList lineNames();
QStringList shapeNames();

// Detection settings of one mode (bubbles and precipitates keep separate sets, like BubbleScope).
struct Detect {
    Polarity polarity = Polarity::Bright;
    double sigmaBg = 12, sigmaSmooth = 1;
    Thr thr = Thr::Otsu;
    double thrPct = 97, thrOffset = 0;
    bool fillHoles = true;
    int closeR = 1, openR = 0;
    bool split = true;
    int splitMinDist = 4;
    bool excludeBorder = true;
    int minAreaPx = 6;
    double minDnm = 0, maxDnm = 0;     // 0 = no limit
    double minCirc = 0.35, minSolidity = 0.5, maxAspect = 0;
};

struct Params {
    Mode mode = Mode::Bubbles;
    Detect bub;                        // bubbles / voids
    Detect pre = precipDefaults();     // precipitates
    double aspectCut = 2.0;
    Shape3D shape = Shape3D::Prolate;
    bool thickCorr = true;
    // grains
    Boundary gMethod = Boundary::Sobel;
    bool gDark = true;
    double gSmooth = 1.5;
    int gScale = 4;
    Thr gThr = Thr::Otsu;
    double gThrPct = 90, gThrOffset = -0.4;
    int gClose = 1;
    bool gSkeleton = true;
    int gMinAreaPx = 60;
    Lines lines = Lines::Circles;
    int nLines = 10;
    double thicknessNm = 0;            // foil thickness (0 = unknown)

    const Detect& det() const { return mode == Mode::Precipitates ? pre : bub; }
    Detect& det() { return mode == Mode::Precipitates ? pre : bub; }
    static Detect precipDefaults();
};

// Region of interest → mask (1 inside). Empty polygon and null rect = whole image.
std::vector<uint8_t> regionMask(int w, int h, const QRect& rect, const QPolygonF& poly);

struct Seg {
    int w = 0, h = 0;
    std::vector<int32_t> labels;       // object / grain id per pixel (0 = none)
    std::vector<float> signal;         // processed signal (σ units) or boundary ridge
    std::vector<uint8_t> binary;       // binary mask, or detected boundaries (grains)
    double threshold = 0;
    double ms = 0;                     // wall time of segment()
};

// Full segmentation for the current mode (shape filters applied for bubbles / precipitates).
Seg segment(const std::vector<float>& img, int w, int h, const std::vector<uint8_t>& mask, const Params& p, double nmPerPx);

struct Obj {
    int id = 0;
    double x = 0, y = 0;               // centroid, px
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // bounding box (inclusive)
    double areaPx = 0, areaNm2 = 0;
    double dEq = 0, dMaj = 0, dMin = 0, dMeanAxis = 0;  // nm
    double circ = 0, aspect = 0, solidity = 0;
    double orient = 0;                 // rad, skimage convention (from the row axis)
    bool interior = true;              // grains: not cut by the region edge
    bool elongated = false;            // precipitates
};
// Measure every labelled object. Grains skip the convex hull (solidity) and flag edge grains.
std::vector<Obj> measure(const std::vector<int32_t>& lab, int w, int h, double nmPerPx,
                         const std::vector<uint8_t>& mask, bool grains);

// ---- statistics
struct Summary {
    int n = 0;
    double mean = 0, median = 0, sd = 0, dmin = 0, dmax = 0, sauter = 0;
    double roiAreaNm2 = 0, arealPerUm2 = 0;
    double numberPerM3 = 0, swellingPct = 0;     // with a thickness (bubbles)
    double lnMu = 0, lnSigma = 0;                // log-normal fit (MLE, loc = 0)
    bool lognormal = false;
};
Summary summarise(const std::vector<double>& d, double roiAreaNm2, double thicknessNm);

struct SizeStat { int n = 0; double mean = 0, median = 0, sd = 0, min = 0, max = 0; };
SizeStat sizeStat(std::vector<double> v);

struct PrecipReport {
    int n = 0, nEq = 0, nEl = 0;
    SizeStat length, width, ecd, aspect, ecdEq, lengthEl, widthEl;
    int nOriented = 0;
    double alignR = 0, meanAngleDeg = 0;
    QString alignNote;
    double arealPerUm2 = 0, tEff = 0, numberPerM3 = 0, volFracPct = 0;
    bool haveThickness = false;
};
PrecipReport precipReport(std::vector<Obj>& objs, double roiAreaNm2, const Params& p);

struct Astm {
    int nInterior = 0, nBoundary = 0;
    double nEff = 0, areaMm2 = 0;
    bool plan = false;
    double NA = 0, meanAreaUm2 = 0, meanDiamUm = 0, meanEcdUm = 0, Gplan = 0;
    bool inter = false;
    int nIntercepts = 0, nLines = 0;
    double lineLenUm = 0, meanInterceptUm = 0, Ginter = 0;
    bool ci = false;
    double ci95Um = 0, sdUm = 0, pctRA = 0;
    QString sizeClass;
};
Astm astm(const std::vector<int32_t>& lab, int w, int h, const std::vector<uint8_t>& mask, double nmPerPx, Lines pattern, int nLines);
// Test lines as polylines (image px) for drawing.
std::vector<QPolygonF> testLines(const std::vector<uint8_t>& mask, int w, int h, Lines pattern, int nLines);

double studentT975(int df);  // two-sided 95 % quantile of Student's t

// ---- building blocks (exposed for tests)
void gaussian(const float* in, float* out, int w, int h, double sigma);  // reflect border, truncate 4σ
double threshold(const std::vector<float>& sig, const std::vector<uint8_t>& mask, Thr method, double pct);

}  // namespace Part
