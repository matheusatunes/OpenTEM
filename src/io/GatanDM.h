#pragma once
// Reader for Gatan DigitalMicrograph files (.dm3 / .dm4): images (2-D), spectra (1-D),
// stacks / spectrum images (3-D), calibrations, and the full tag tree as metadata.
//
// Format (reverse-engineered, as used by HyperSpy/RosettaSciIO, OpenNCEM, ImageJ): big-endian
// header {version, file size, byte order}, then a tree of tag groups / data tags. DM4 uses 8-byte
// sizes and counts where DM3 uses 4 bytes. Images live in /ImageList/[i]/ImageData
// {Data, DataType, Dimensions, Calibrations}; entry 0 is usually an RGB thumbnail.
#include "core/ImageData.h"
#include "core/Eels.h"
#include <QImage>
#include <QString>
#include <QStringList>
#include <memory>

namespace GatanDM {

struct File {
    QList<ImagePtr> images;       // calibrated images (thumbnails skipped)
    QList<SpectrumPtr> spectra;   // 1-D data, and the total spectrum of spectrum images
    QStringList notes;            // e.g. "3-D stack of 40 frames: shown as average and first frame"
    int movieFrames = 0;          // > 0: a long stack (movie); only its first frame was read
    std::shared_ptr<const nlohmann::json> tags;  // the whole tag tree
    QList<Eels::DataPtr> eels;    // EELS spectrum images and spectra (eV axis), full data for the EELS workspace
};

bool isDmFile(const QString& path);                         // by extension
std::unique_ptr<File> open(const QString& path, QString* err);
QImage readThumbnail(const QString& path);                   // the embedded RGB preview (fast)

// Lazy access to an image stack (the largest image of the file; 2-D files are a 1-frame stack).
// Frames are contiguous (x fastest, then y, then frame), so one frame is one seek + read.
struct Stack {
    QString path, name, acquired;
    int width = 0, height = 0, frames = 0;
    int dataType = 0, elemType = 0;
    qint64 offset = 0;
    bool little = true;
    double scaleX = 0;        // SI (m or 1/m)
    bool reciprocal = false;
    double frameTime = 0;     // s per frame if the file says (time-axis calibration or exposure), else 0
    QList<QPair<QString, QString>> properties;
    std::shared_ptr<const nlohmann::json> meta;
};
std::unique_ptr<Stack> openStack(const QString& path, QString* err);
bool readStackFrame(const Stack& s, int k, std::vector<float>& out, QString* err = nullptr);

}  // namespace GatanDM
