#pragma once
// In situ TEM (heating) data: movie frame sources, heating-controller logs, synchronisation,
// drift estimation / correction and the data label drawn on frames (screen and export alike).
//
// Movie sources: Velox .emd image series (per-frame camera TimeStamp), Gatan .dm3/.dm4 3-D stacks
// (frames read lazily), and folders of single-frame DM files (e.g. GMS In-Situ captures).
// Logs: Protochips AXON / Fusion CSV ("Time, Notes, Channel A Temperature, … Current, Resistance,
// Voltage, Power"; header notes give the start date/time and the chip calibration file).
#include "core/ImageData.h"
#include <QColor>
#include <QDateTime>
#include <QPointF>
#include <QRect>
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class QPainter;
class VeloxEmd;
namespace GatanDM { struct Stack; }

namespace InSitu {

// ---------------------------------------------------------------- heating log
struct Channel {
    QString key;   // "T", "I", "R", "V", "P"
    QString name;  // "Temperature"
    QString unit;  // "°C", "A", "Ω", "V", "W"
    QColor color;
    std::vector<double> v;
};

// One channel of a hand-made log: a formula of t (and of the channels defined before it).
struct ExprChannel {
    QString name;    // "Temperature"
    QString key;     // symbol used in later formulas and in the label, e.g. "T", "dose"
    QString unit;    // "°C", "dpa", …
    QString expr;    // "min(25 + 2*t, 1200)"
};
struct ExprLogDef {
    std::vector<ExprChannel> channels;
    double t0 = 0, t1 = 600, dt = 0.1;  // sampled range on the log timeline (s)
    QString toJson() const;
    static bool fromJson(const QString& json, ExprLogDef& out);
};

struct HeatLog {
    QString path, source, calibration;
    bool fromExpressions = false;
    ExprLogDef expressions;  // when fromExpressions
    QDateTime start;           // wall clock of the first sample (controller PC)
    std::vector<double> t;     // s since start
    std::vector<Channel> ch;   // in file order
    int index(const QString& key) const;
    double at(int channel, double s) const;  // linear interpolation; holds the first / last value outside the log
    double duration() const { return t.empty() ? 0 : t.back(); }
};
// AXON / Fusion CSV, or a plain CSV ("Time (s), Temperature (°C), …" — time unit s, ms, min or h in brackets).
std::unique_ptr<HeatLog> loadAxon(const QString& path, QString* err);
// Hand-made log from formulas, sampled every dt over [t0, t1].
std::unique_ptr<HeatLog> buildFromExpressions(const ExprLogDef& def, QString* err);
// CSV logs next to / below a movie (e.g. "AXON Data/Raw/*.csv"), best first.
QStringList findLogs(const QString& moviePath);
// "1.23 mA", "3.31 kΩ", "1200 °C" …
QString formatValue(const Channel& c, double v, int decimals = -1);

// ---------------------------------------------------------------- movie
class Movie {
public:
    ~Movie();
    // `series`: a Velox image series index; the movie then holds that series and every other series
    // of the same scan (same size and frame count). -1 = the longest series.
    static std::unique_ptr<Movie> open(const QString& path, QString* err, int series = -1);
    // Velox: one image-series index per group of simultaneous series (STEM detectors of one scan;
    // a TEM camera movie of another size or length is its own group), longest first, ≥ minFrames.
    static std::vector<int> seriesGroups(const QString& path, int minFrames = 2);
    static bool isMovieFile(const QString& path, int* frames = nullptr);  // ≥ 2 frames

    QString path, name, kind;  // kind: "Velox movie", "DM stack", "DM frame folder"
    int width = 0, height = 0, frames = 0;
    double scaleX = 0;  // m (or 1/m) per pixel
    bool reciprocal = false;
    QDateTime start;    // wall clock of frame 0 if known (acquisition PC)
    QList<QPair<QString, QString>> properties;
    std::vector<double> times;  // s since frame 0 (provisional until loadTimes())
    bool timesExact = false;    // per-frame time stamps were read
    int dropped = 0;            // missing frames (frame-ID gaps)
    double duration() const { return times.empty() ? 0 : times.back(); }
    double fps() const { return duration() > 0 ? (frames - 1) / duration() : 0; }

    // Read per-frame time stamps (Velox: ~4 ms / frame). progress(done, total) → false cancels.
    bool loadTimes(const std::function<bool(int, int)>& progress);
    // Simultaneous detectors of one scan (Velox STEM movies: e.g. BF + DF4 + HAADF). Every listed
    // series has the same size and frame count, so time stamps, sync and drift are shared. One entry
    // ("") for DM data. `detector` selects the series frame() reads; jobs pass an explicit index.
    QStringList detectors;   // detector / camera name of each series (BF, DF4, HAADF, BM-Ceta, OneView …)
    std::atomic<int> detector{0};
    int groups = 1;          // groups of series in the file (several → one in situ tab each)
    QString detectorName(int d = -1) const;
    ImagePtr frame(int k, int det = -1) const;  // thread-safe
    int frameAt(double t) const;  // nearest frame to movie time t

private:
    Movie() = default;
    std::shared_ptr<VeloxEmd> m_emd;
    int m_sig = -1;          // series used for the time stamps
    std::vector<int> m_sigs; // series of each detector
    std::unique_ptr<GatanDM::Stack> m_dm;
    QStringList m_files;  // frame folder
};

// ---------------------------------------------------------------- synchronisation
// Log time (s since the log start) of movie time t: the video start/end may be shifted by hand
// (physical notes: "video started 10 s after the log"); a changed end stretches the time axis.
struct Sync {
    double start = 0, end = 0;  // log time at movie t = 0 and at t = duration
    double logTime(double t, double duration) const { return duration > 0 ? start + t * (end - start) / duration : start + t; }
    double movieTime(double logT, double duration) const { return end != start && duration > 0 ? (logT - start) * duration / (end - start) : logT - start; }
};
// Start offset from the two clocks (movie PC vs controller PC), NaN if either is unknown.
double clockOffset(const Movie& m, const HeatLog& log);

// ---------------------------------------------------------------- drift
struct DriftOptions {
    int step = 2;          // estimate every n-th frame, interpolate between
    QRect roi;             // region to track (full-resolution px), null = whole frame
    int smooth = 0;        // moving-average half width in frames (0 = none)
    int maxSize = 512;     // correlation size (frames are binned down to this)
    int detector = -1;     // detector series to track (-1 = the movie's current one)
    std::function<ImagePtr(const ImagePtr&)> pre;  // optional filtering of every frame before tracking
};
// Content displacement of every frame relative to frame f0 (px, full resolution; frames outside
// [f0, f1] keep the end values). Phase correlation against a key frame that is renewed when the
// structure has changed too much (keeps errors from accumulating frame by frame).
bool estimateDrift(const Movie& m, int f0, int f1, const DriftOptions& o, std::vector<QPointF>& shifts,
                   const std::function<bool(int, int)>& progress, QString* err);
// Region valid in every frame of [f0, f1] after correction (in frame pixel coordinates).
QRect commonCrop(const std::vector<QPointF>& shifts, int width, int height, int f0, int f1);
// Corrected frame: out(x, y) = frame(crop.x + x + s.x, crop.y + y + s.y), bilinear.
ImagePtr applyDrift(const ImageData& frame, QPointF shift, const QRect& crop);

// ---------------------------------------------------------------- label
struct Label {
    bool show = true;
    QStringList channels{"T"};  // keys of the log channels shown (any log: AXON T/R/I/V/P or your own symbols)
    int time = 1;            // 0 none, 1 heating-log time, 2 video time
    int timeUnit = 0;        // 0 s, 1 min, 2 h
    bool frame = false;
    int decimals = 0;        // temperature decimals
    int corner = 2;          // as Render::scaleBar: 0 BL, 1 BR, 2 TL, 3 TR, 4 BC, 5 TC, 6 custom
    QPointF custom{0.03, 0.03};  // top-left of the label block, fraction of the image
    double size = 0.045;     // text height, fraction of the image height
    QColor color = Qt::white;
    bool box = true;         // dark background box
};
QStringList labelLines(const Label& l, const HeatLog* log, double logT, double movieT, int frame, int frames);
// Draws the label into `area` (image rectangle in the painter's coordinates). Returns its box.
QRectF drawLabel(QPainter& p, const QRectF& area, const Label& l, const QStringList& lines);

}  // namespace InSitu
