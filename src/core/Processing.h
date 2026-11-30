#pragma once
#include "ImageData.h"
#include <QPointF>
#include <QRect>
#include <QVariantMap>
#include <functional>

namespace Proc {

void init();  // set up FFTW threads

ImageStats stats(const ImageData& img, const QRect& roi = QRect());
// Histogram of `bins` bins between lo and hi.
std::vector<double> histogram(const ImageData& img, double lo, double hi, int bins);
// Percentile-based display limits (e.g. 0.1 % / 99.9 %).
QPair<double, double> autoLevels(const ImageData& img, double lowPct = 0.1, double highPct = 99.9);

// --- Operations. Each returns a new image; the input is never modified.
ImagePtr crop(const ImageData& in, const QRect& r);
ImagePtr fftPower(const ImageData& in, const QRect& roi, bool hann, bool logScale);
ImagePtr gaussian(const ImageData& in, double sigma);
ImagePtr median(const ImageData& in, int radius);
ImagePtr meanFilter(const ImageData& in, int radius);
ImagePtr unsharp(const ImageData& in, double sigma, double amount);
ImagePtr backgroundSubtract(const ImageData& in, double sigma);
ImagePtr fftBandpass(const ImageData& in, double lowCutPx, double highCutPx, int order);
ImagePtr sobel(const ImageData& in);
ImagePtr laplacian(const ImageData& in, double sigma);
ImagePtr rotate90(const ImageData& in, bool clockwise);
ImagePtr rotate180(const ImageData& in);
ImagePtr flip(const ImageData& in, bool horizontal);
ImagePtr bin(const ImageData& in, int factor);
ImagePtr invert(const ImageData& in);
ImagePtr normalize(const ImageData& in);
ImagePtr logImage(const ImageData& in);
ImagePtr complexPart(const ImageData& in, int which);  // 0 magnitude, 1 phase, 2 real, 3 imag
enum class MathOp { Add, Subtract, Multiply, Divide, Average };
ImagePtr arithmetic(const ImageData& a, const ImageData& b, MathOp op);

// ---- extra tools
ImagePtr nonLocalMeans(const ImageData& in, double strength, int patchRadius, int searchRadius);
ImagePtr bilateral(const ImageData& in, double sigmaSpace, double sigmaRange);
ImagePtr anisotropicDiffusion(const ImageData& in, int iterations, double kappa);
ImagePtr wiener(const ImageData& in, int radius);
ImagePtr removeOutliers(const ImageData& in, double threshold, int radius);
ImagePtr clahe(const ImageData& in, int tiles, double clipLimit);
ImagePtr equalize(const ImageData& in);
ImagePtr scanLineCorrection(const ImageData& in, bool rows);
enum class Morph { Erode, Dilate, Open, Close, TopHatWhite, TopHatBlack };
ImagePtr morphology(const ImageData& in, Morph op, int radius);
ImagePtr localStd(const ImageData& in, int radius);
ImagePtr thresholdPercentile(const ImageData& in, double pct);
ImagePtr thresholdOtsu(const ImageData& in);
ImagePtr braggFilter(const ImageData& in, double peakSigma, double maskRadius, double minFreqPx, bool removePeaks);
ImagePtr autocorrelation(const ImageData& in);
// Fourier Wiener filter using the radially averaged power spectrum (noise floor from high k).
ImagePtr radialWiener(const ImageData& in);
// Rotate by any angle (counter-clockwise for positive degrees). mode 0: crop to the largest
// centred rectangle with the original aspect ratio (no empty corners); 1: keep the size,
// fill the corners; 2: expand the canvas to hold the whole image. Pixel size is unchanged.
ImagePtr rotateFree(const ImageData& in, double degrees, int mode = 0);
ImagePtr resize(const ImageData& in, double factor);
ImagePtr scaleOffset(const ImageData& in, double mul, double add);
ImagePtr sqrtImage(const ImageData& in);
ImagePtr squareImage(const ImageData& in);
ImagePtr absImage(const ImageData& in);
ImagePtr gradientDirection(const ImageData& in, double sigma);
// Rotational average around (cx, cy) in pixels; returns mean per integer radius.
std::vector<double> radialProfile(const ImageData& img, double cx, double cy);

// Centre of inversion symmetry (Friedel centre of a diffraction pattern): the peak of
// the autoconvolution f*f sits at twice the centre. `f` is row-major w×h, non-negative.
QPointF symmetryCentre(const std::vector<float>& f, int w, int h);

// Line profile from p0 to p1 (pixel coords) averaged over `width` pixels.
std::vector<double> lineProfile(const ImageData& img, double x0, double y0, double x1, double y1, int width);

// DPC colour-wheel rendering (hue = direction, value = magnitude).
QImage colorWheel(const ImageData& cplx, double magClip);

}  // namespace Proc
