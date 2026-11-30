#pragma once
#include "ImageData.h"
#include <QRect>
#include <cstdint>
#include <memory>
#include <vector>

// EDX spectrum image kept in Velox's own compact event-stream form
// (uint16 channel per X-ray, 65535 = next pixel). Maps and area spectra are
// computed on demand by scanning the streams in parallel, one frame per task.
struct EdsStreams {
    int width = 0, height = 0, channels = 4096, frames = 0;
    double dispersion = 0.005, offset = 0.0;  // keV
    double scaleX = 0, scaleY = 0;            // m per pixel
    double e0 = 200.0;                        // accelerating voltage, kV
    std::vector<std::vector<uint16_t>> data;  // one stream per detector segment
    std::vector<std::vector<uint64_t>> frameStart;
    QStringList detectors;
    QList<QPair<QString, QString>> properties;
    std::shared_ptr<const nlohmann::json> meta;
    size_t bytes() const;
};
using EdsPtr = std::shared_ptr<EdsStreams>;

namespace SI {
// Sum spectrum over frames [f0, f1] (inclusive), optionally restricted to a ROI.
std::vector<double> spectrum(const EdsStreams& s, int f0, int f1, const QRect& roi = QRect());
// Counts maps: `lut` maps channel -> map index (-1 = none). Returns nMaps images.
std::vector<std::vector<float>> maps(const EdsStreams& s, const std::vector<int8_t>& lut, int nMaps, int f0, int f1);
// Per-pixel total counts (all channels).
std::vector<float> totalCounts(const EdsStreams& s, int f0, int f1);
}
