#pragma once
#include <QString>
#include <QStringList>
#include <QList>
#include <QPair>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <vector>
#include <cstdint>

// A 2-D image held as float32 (or two float planes for complex data).
// Calibration is stored in metres per pixel (or 1/m for reciprocal space).
struct ImageData {
    int width = 0;
    int height = 0;
    std::vector<float> px;      // real part / intensity, row-major
    std::vector<float> im;      // imaginary part (complex images only)
    double scaleX = 0.0;        // physical size of one pixel along x (SI units)
    double scaleY = 0.0;
    bool reciprocal = false;    // true for FFTs: unit is 1/m
    QString title;
    QString source;             // file name it came from
    QList<QPair<QString, QString>> properties;  // shown in Object Properties
    std::shared_ptr<const nlohmann::json> meta;  // full original metadata (Properties… dialog)

    bool isComplex() const { return !im.empty(); }
    bool valid() const { return width > 0 && height > 0 && px.size() == size_t(width) * height; }
    size_t count() const { return size_t(width) * height; }
    float at(int x, int y) const { return px[size_t(y) * width + x]; }
    bool calibrated() const { return scaleX > 0; }
};
using ImagePtr = std::shared_ptr<ImageData>;
using MetaPtr = std::shared_ptr<const nlohmann::json>;

struct SpectrumData {
    std::vector<double> counts;
    double dispersion = 1.0;    // keV per channel
    double offset = 0.0;        // keV
    QString title;
    QString source;
    QList<QPair<QString, QString>> properties;
    std::shared_ptr<const nlohmann::json> meta;
    double energy(int ch) const { return offset + dispersion * ch; }
};
using SpectrumPtr = std::shared_ptr<SpectrumData>;

struct ImageStats {
    double min = 0, max = 0, mean = 0, stddev = 0;
};
