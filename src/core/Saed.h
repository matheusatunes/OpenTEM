#pragma once
// Image-side helpers for selected-area electron diffraction (SAED) analysis.
#include "ImageData.h"
#include <QPointF>
#include <cmath>
#include <vector>

namespace Saed {

// Elliptical distortion of the pattern (projector-lens astigmatism): rings appear as ellipses with
// semi-axes R·s along `theta` and R/s across it (area-preserving, so the mean calibration is kept).
// toCircle maps an image offset from the centre to the undistorted (circular) frame; toImage inverts it.
struct Distortion {
    double s = 1.0;      // √(major/minor axis ratio); 1 = none
    double theta = 0.0;  // major-axis angle in image coordinates (rad, x → y)
    bool none() const { return std::fabs(s - 1) < 1e-6; }
    double ratio() const { return s * s; }
    QPointF toCircle(double dx, double dy) const {
        const double c = std::cos(theta), sn = std::sin(theta);
        const double u = (c * dx + sn * dy) / s, v = (-sn * dx + c * dy) * s;
        return {c * u - sn * v, sn * u + c * v};
    }
    QPointF toImage(double x, double y) const {
        const double c = std::cos(theta), sn = std::sin(theta);
        const double u = (c * x + sn * y) * s, v = (-sn * x + c * y) / s;
        return {c * u - sn * v, sn * u + c * v};
    }
    double radius(double dx, double dy) const {
        const QPointF q = toCircle(dx, dy);
        return std::hypot(q.x(), q.y());
    }
};

// Pattern centre from inversion (Friedel) symmetry: works with or without a beam stop,
// for spot and ring patterns. Coarse on a binned copy, then refined at full resolution.
QPointF findCentre(const ImageData& img);

// Spot patterns: refine the centre from Friedel pairs (g and −g) among detected spots.
// Returns the input if fewer than two pairs are found. `pairs` receives the count.
QPointF refineCentreFriedel(const std::vector<QPointF>& spots, QPointF c, int* pairs = nullptr);

// Ring patterns: refine the centre by maximising ring sharpness of the rotational average.
QPointF refineCentreRings(const ImageData& img, QPointF c, double rMin);

// Snap a clicked position to the nearby diffraction spot (background-subtracted centroid).
QPointF refineSpot(const ImageData& img, QPointF guess, int radius = 12);

// Automatic spot finding: background-subtracted local maxima, refined at full resolution.
// Excludes the region within rMin px of the centre and dark areas (beam stop).
// Returns positions (px): the innermost of the strongest candidates, nearest first, at most maxSpots.
std::vector<QPointF> findSpots(const ImageData& img, QPointF centre, double rMin, int maxSpots = 40);

// Fit centre + elliptical distortion together by maximising ring sharpness (binned copy).
// Returns the fitted sharpness gain (≥ 1; ~1 means no real distortion found).
double refineEllipse(const ImageData& img, QPointF& centre, Distortion& d, double rMin);

// Rings from a rotational average (sampled at unit spacing; caller converts to radius):
// peaks of the background-subtracted log profile above sigmaK·noise, plus "shoulders" (weak
// rings on the flank of strong ones, from the curvature). Strongest first up to maxRings, then
// sorted by radius. Indices below rMin (direct beam / beam stop) are ignored. `residual`
// receives the background-subtracted profile (for display).
std::vector<double> ringPeaks(const std::vector<double>& profile, double rMin, int maxRings = 30, double sigmaK = 3.5,
                              std::vector<double>* residual = nullptr);

// Radial profile with `binPx` bins along (distortion-corrected) radius: (radius px, value).
// stat 0 = mean; 1 = 90th percentile (makes spotty / textured rings of nanocrystals stand out).
std::vector<std::pair<double, double>> radialProfile(const ImageData& img, QPointF c, double binPx = 0.5, const Distortion& d = {}, int stat = 0);

// 1/Å per pixel (0 if the image is not calibrated in reciprocal units).
double pixelSizeInvA(const ImageData& img);

}  // namespace Saed
