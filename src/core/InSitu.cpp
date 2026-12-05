#include "InSitu.h"
#include "core/Expr.h"
#include "io/GatanDM.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include "io/VeloxEmd.h"
#include <QDir>
#include <QCollator>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <complex>
#include <fftw3.h>
#include <mutex>
#include <nlohmann/json.hpp>

namespace InSitu {


// ======================================================================= heating log
int HeatLog::index(const QString& key) const {
    for (size_t i = 0; i < ch.size(); ++i)
        if (ch[i].key == key) return int(i);
    return -1;
}

double HeatLog::at(int c, double s) const {
    if (c < 0 || c >= int(ch.size()) || t.size() < 2) return std::nan("");
    const auto& v = ch[size_t(c)].v;
    // outside the log: hold the first / last logged value (e.g. room temperature before the ramp)
    if (s <= t.front()) { for (double x : v) if (std::isfinite(x)) return x; return std::nan(""); }
    if (s >= t.back()) { for (auto it = v.rbegin(); it != v.rend(); ++it) if (std::isfinite(*it)) return *it; return std::nan(""); }
    auto it = std::upper_bound(t.begin(), t.end(), s);
    size_t i = size_t(std::max<std::ptrdiff_t>(1, it - t.begin()));
    if (i >= t.size()) return v.back();
    const double a = t[i - 1], b = t[i];
    const double f = b > a ? (s - a) / (b - a) : 0;
    const double y0 = v[i - 1], y1 = v[i];
    if (!std::isfinite(y0)) return y1;
    if (!std::isfinite(y1)) return y0;
    return y0 + f * (y1 - y0);
}

static Channel channelFor(const QString& header) {
    const QString h = header.toLower();
    Channel c;
    c.name = header.trimmed();
    if (h.contains("temp")) c = {"T", "Temperature", "°C", QColor(255, 120, 70), {}};
    else if (h.contains("resist")) c = {"R", "Resistance", "Ω", QColor(120, 200, 255), {}};
    else if (h.contains("current")) c = {"I", "Current", "A", QColor(120, 230, 140), {}};
    else if (h.contains("volt")) c = {"V", "Voltage", "V", QColor(240, 210, 90), {}};
    else if (h.contains("power")) c = {"P", "Power", "W", QColor(220, 140, 255), {}};
    else c.key = header.trimmed();
    return c;
}

std::unique_ptr<HeatLog> loadAxon(const QString& path, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (err) *err = f.errorString();
        return nullptr;
    }
    QTextStream in(&f);
    QString headLine = in.readLine();
    const QChar sep = headLine.count(';') > headLine.count(',') ? ';' : headLine.count('\t') > headLine.count(',') ? '\t' : ',';
    const QStringList head = headLine.split(sep);
    const QString h0 = head.value(0).trimmed();
    if (head.size() < 2 || !(h0.startsWith("Time", Qt::CaseInsensitive) || h0.startsWith("t ", Qt::CaseInsensitive) || h0 == "t")) {
        if (err) *err = "The first column should be the time (\"Time\", \"Time (s)\", \"t (min)\" …).";
        return nullptr;
    }
    auto log = std::make_unique<HeatLog>();
    log->path = path;
    const bool hasNotes = head.size() > 1 && head[1].trimmed().compare("Notes", Qt::CaseInsensitive) == 0;
    log->source = hasNotes ? "Protochips AXON / Fusion" : "CSV log";
    const int first = hasNotes ? 2 : 1;
    static const QRegularExpression unitRx("^(.*?)\\s*[\\(\\[]([^\\)\\]]*)[\\)\\]]\\s*$");
    for (int i = first; i < head.size(); ++i) {
        Channel c = channelFor(head[i]);
        if (!hasNotes) {  // "Dose (dpa)" → name Dose, unit dpa; symbol: known key or the name
            auto m = unitRx.match(head[i].trimmed());
            const QString nm = m.hasMatch() ? m.captured(1).trimmed() : head[i].trimmed();
            if (m.hasMatch()) c.unit = m.captured(2).trimmed();
            c.name = nm;
            if (c.key.isEmpty() || c.key == head[i].trimmed()) c.key = nm;
        }
        log->ch.push_back(c);
    }
    QString date, time;
    double timeScale = 1e-3;  // ms (default of the AXON export)
    if (!hasNotes) {
        const QString u = unitRx.match(h0).captured(2).trimmed().toLower();
        timeScale = u == "ms" ? 1e-3 : (u == "min" ? 60.0 : (u == "h" ? 3600.0 : 1.0));
    }
    while (!in.atEnd()) {
        const QString line = in.readLine();
        if (line.trimmed().isEmpty()) continue;
        const QStringList c = line.split(sep);
        if (c.size() < first + 1) continue;
        if (hasNotes) {
            const QString note = c[1].trimmed();
            if (!note.isEmpty()) {
                const QString val = note.section('=', 1).trimmed();
                if (note.startsWith("Date")) date = val;
                else if (note.startsWith("Time (")) time = val;
                else if (note.startsWith("Calibration")) log->calibration = QFileInfo(QString(val).replace('\\', '/')).fileName();
                else if (note.startsWith("Time units")) timeScale = val.startsWith("Milli", Qt::CaseInsensitive) ? 1e-3 : val.startsWith("Sec", Qt::CaseInsensitive) ? 1.0 : 1e-3;
                else if (note.contains("units")) {
                    const QString what = note.section(' ', 0, 0).toLower();
                    for (auto& ch : log->ch)
                        if (ch.name.toLower().startsWith(what)) {
                            if (val.startsWith("Degrees C")) ch.unit = "°C";
                            else if (val.startsWith("Kelvin")) ch.unit = "K";
                            else if (val == "Amps") ch.unit = "A";
                            else if (val == "Ohms") ch.unit = "Ω";
                            else if (val == "Volts") ch.unit = "V";
                            else if (val == "Watts") ch.unit = "W";
                        }
                }
                continue;  // header-note rows repeat the initial values
            }
        }
        bool ok = false;
        const double t = c[0].trimmed().toDouble(&ok);
        if (!ok) continue;
        log->t.push_back(t * timeScale);
        for (size_t i = 0; i < log->ch.size(); ++i) {
            const int col = first + int(i);
            bool okv = false;
            double v = col < c.size() ? c[col].trimmed().toDouble(&okv) : std::nan("");
            log->ch[i].v.push_back(okv ? v : std::nan(""));
        }
    }
    if (log->t.size() < 2) {
        if (err) *err = "The log has no data rows.";
        return nullptr;
    }
    const QDate d = QDate::fromString(date, "yyyy.MM.dd");
    QTime tm = QTime::fromString(time, "hh:mm:ss.zzz");
    if (!tm.isValid()) tm = QTime::fromString(time, "hh:mm:ss");
    if (d.isValid() && tm.isValid()) log->start = QDateTime(d, tm);  // local time of the controller PC
    return log;
}

QString ExprLogDef::toJson() const {
    QJsonArray a;
    for (const auto& c : channels) a.append(QJsonObject{{"name", c.name}, {"key", c.key}, {"unit", c.unit}, {"expr", c.expr}});
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"opentem_log", 1}, {"t0", t0}, {"t1", t1}, {"dt", dt}, {"channels", a}}).toJson(QJsonDocument::Compact));
}

bool ExprLogDef::fromJson(const QString& json, ExprLogDef& out) {
    const QJsonObject o = QJsonDocument::fromJson(json.toUtf8()).object();
    if (!o.contains("channels")) return false;
    out = ExprLogDef();
    out.t0 = o.value("t0").toDouble(0);
    out.t1 = o.value("t1").toDouble(600);
    out.dt = o.value("dt").toDouble(0.1);
    for (const auto& v : o.value("channels").toArray()) {
        const QJsonObject c = v.toObject();
        out.channels.push_back({c.value("name").toString(), c.value("key").toString(), c.value("unit").toString(), c.value("expr").toString()});
    }
    return true;
}

std::unique_ptr<HeatLog> buildFromExpressions(const ExprLogDef& def, QString* err) {
    if (def.channels.empty()) {
        if (err) *err = "Add at least one channel.";
        return nullptr;
    }
    if (!(def.t1 > def.t0) || !(def.dt > 0)) {
        if (err) *err = "The time range must be increasing and the step positive.";
        return nullptr;
    }
    const double n = (def.t1 - def.t0) / def.dt;
    if (n > 2e6) {
        if (err) *err = "Too many samples: increase the step.";
        return nullptr;
    }
    static const QRegularExpression ident("^[A-Za-z_][A-Za-z0-9_]*$");
    QStringList vars = {"t", "t_min", "t_h"};
    std::vector<std::unique_ptr<Expr>> ex;
    auto log = std::make_unique<HeatLog>();
    log->source = "Expressions";
    log->fromExpressions = true;
    log->expressions = def;
    static const QColor cycle[] = {QColor(255, 120, 70), QColor(120, 200, 255), QColor(120, 230, 140), QColor(240, 210, 90), QColor(220, 140, 255), QColor(255, 150, 200)};
    for (size_t i = 0; i < def.channels.size(); ++i) {
        const ExprChannel& c = def.channels[i];
        if (!ident.match(c.key).hasMatch()) {
            if (err) *err = QString("Channel %1: the symbol “%2” must be a name (letters, digits, _; e.g. T, dose).").arg(i + 1).arg(c.key);
            return nullptr;
        }
        if (vars.contains(c.key) || c.key == "pi" || c.key == "e") {
            if (err) *err = QString("Channel %1: the symbol “%2” is already used.").arg(i + 1).arg(c.key);
            return nullptr;
        }
        QString e;
        auto x = Expr::parse(c.expr, vars, &e);
        if (!x) {
            if (err) *err = QString("%1 (%2): %3").arg(c.name.isEmpty() ? c.key : c.name, c.key, e);
            return nullptr;
        }
        ex.push_back(std::move(x));
        vars << c.key;
        Channel ch = channelFor(c.name);
        ch.key = c.key;
        ch.name = c.name.isEmpty() ? c.key : c.name;
        ch.unit = c.unit;
        if (!ch.color.isValid() || ch.color == QColor()) ch.color = cycle[i % 6];
        log->ch.push_back(ch);
    }
    // samples on multiples of dt, so t = 0 (and every whole step) is hit exactly
    const long long k0 = (long long)std::ceil(def.t0 / def.dt - 1e-9), k1 = (long long)std::floor(def.t1 / def.dt + 1e-9);
    const size_t ns = size_t(std::max(2LL, k1 - k0 + 1));
    log->t.resize(ns);
    for (auto& c : log->ch) c.v.resize(ns);
    std::vector<double> vals(vars.size());
    for (size_t k = 0; k < ns; ++k) {
        const double t = double(k0 + (long long)k) * def.dt;
        log->t[k] = t;
        vals[0] = t;
        vals[1] = t / 60;
        vals[2] = t / 3600;
        for (size_t i = 0; i < ex.size(); ++i) {
            vals[3 + i] = ex[i]->eval(vals.data());
            log->ch[i].v[k] = vals[3 + i];
        }
    }
    return log;
}

QStringList findLogs(const QString& moviePath) {
    QFileInfo fi(moviePath);
    const QString dir = fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
    QStringList out;
    QDirIterator it(dir, {"*.csv", "*.CSV"}, QDir::Files, QDirIterator::Subdirectories);
    int seen = 0;
    while (it.hasNext() && seen < 400) {
        const QString p = it.next();
        ++seen;
        if (QFileInfo(p).fileName().startsWith("._")) continue;
        QFile f(p);
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QByteArray l = f.readLine(4096);
        if (l.contains("Temperature")) out << p;
    }
    std::stable_sort(out.begin(), out.end(), [](const QString& a, const QString& b) { return a.contains("/Raw/") > b.contains("/Raw/"); });
    return out;
}

QString formatValue(const Channel& c, double v, int decimals) {
    if (!std::isfinite(v)) return "—";
    if (c.unit == "°C" || c.unit == "K") return QString("%1 %2").arg(v, 0, 'f', std::max(0, decimals)).arg(c.unit);
    static const QStringList si = {"A", "V", "W", "Ω", "Hz", "Pa", "Gy", "s", "m"};
    if (!si.contains(c.unit)) {  // anything else (dpa, ions/cm², %, …): 4 significant digits
        const QString n = decimals >= 0 && std::fabs(v) < 1e6 ? QString::number(v, 'f', decimals) : QString::number(v, 'g', 4);
        return c.unit.isEmpty() ? n : QString("%1 %2").arg(n, c.unit);
    }
    struct P { double f; const char* p; };
    static const P pre[] = {{1e6, "M"}, {1e3, "k"}, {1, ""}, {1e-3, "m"}, {1e-6, "µ"}, {1e-9, "n"}};
    double a = std::fabs(v);
    for (const P& x : pre)
        if (a >= x.f * 0.9995 || x.f == 1e-9) {
            const double s = v / x.f;
            const int dec = std::fabs(s) >= 100 ? 1 : std::fabs(s) >= 10 ? 2 : 3;
            return QString("%1 %2%3").arg(s, 0, 'f', dec).arg(x.p).arg(c.unit);
        }
    return QString::number(v);
}

// ======================================================================= movie
Movie::~Movie() = default;

bool Movie::isMovieFile(const QString& path, int* frames) {
    QString err;
    if (QFileInfo(path).isDir()) {
        int n = 0;
        QDirIterator it(path, {"*.dm3", "*.dm4", "*.DM3", "*.DM4"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext() && n < 3) { it.next(); ++n; }
        if (frames) *frames = n;
        return n >= 2;
    }
    if (GatanDM::isDmFile(path)) {
        auto st = GatanDM::openStack(path, &err);
        if (frames) *frames = st ? st->frames : 0;
        return st && st->frames >= 2;
    }
    auto emd = VeloxEmd::open(path, &err);
    if (!emd) return false;
    int best = 0;
    for (const auto& s : emd->signalList())
        if (s.kind == VeloxEmd::Signal::Image) best = std::max(best, s.frames);
    if (frames) *frames = best;
    return best >= 2;
}

static QDateTime parseDmDate(const QString& s) {
    for (const char* f : {"M/d/yyyy h:mm:ss AP", "MM/dd/yyyy HH:mm:ss", "dd/MM/yyyy HH:mm:ss", "d.M.yyyy HH:mm:ss", "yyyy-MM-dd HH:mm:ss"}) {
        QDateTime d = QDateTime::fromString(s, f);
        if (d.isValid()) return d;
    }
    return {};
}

static QString dmCamera(const QList<QPair<QString, QString>>& props) {
    for (const auto& p : props)
        if (p.first == "Camera") return p.second;
    return QString();
}

static std::vector<int> groupsOf(const VeloxEmd& emd, int minFrames) {
    const auto& sl = emd.signalList();
    std::vector<int> idx, out;
    for (int i = 0; i < int(sl.size()); ++i)
        if (sl[size_t(i)].kind == VeloxEmd::Signal::Image && sl[size_t(i)].frames >= std::max(2, minFrames)) idx.push_back(i);
    std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return sl[size_t(a)].frames > sl[size_t(b)].frames; });
    for (int i : idx) {
        bool seen = false;
        for (int g : out) {
            const auto &a = sl[size_t(g)], &b = sl[size_t(i)];
            if (a.frames == b.frames && a.width == b.width && a.height == b.height) seen = true;
        }
        if (!seen) out.push_back(i);
    }
    return out;
}

std::vector<int> Movie::seriesGroups(const QString& path, int minFrames) {
    if (QFileInfo(path).isDir() || GatanDM::isDmFile(path)) return {};
    QString err;
    auto emd = VeloxEmd::open(path, &err);
    return emd ? groupsOf(*emd, minFrames) : std::vector<int>{};
}

std::unique_ptr<Movie> Movie::open(const QString& path, QString* err, int series) {
    std::unique_ptr<Movie> m(new Movie);
    m->path = path;
    QFileInfo fi(path);
    m->name = fi.isDir() ? fi.fileName() : fi.completeBaseName();
    if (fi.isDir()) {  // folder of single-frame DM files
        QDirIterator it(path, {"*.dm3", "*.dm4", "*.DM3", "*.DM4"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString p = it.next();
            if (!QFileInfo(p).fileName().startsWith("._")) m->m_files << p;
        }
        QCollator col;
        col.setNumericMode(true);
        std::sort(m->m_files.begin(), m->m_files.end(), [&](const QString& a, const QString& b) { return col.compare(a, b) < 0; });
        if (m->m_files.size() < 2) {
            if (err) *err = "The folder has fewer than two .dm3/.dm4 frames.";
            return nullptr;
        }
        auto st = GatanDM::openStack(m->m_files.first(), err);
        if (!st) return nullptr;
        m->kind = "DM frame folder";
        m->detectors << dmCamera(st->properties);
        m->width = st->width;
        m->height = st->height;
        m->frames = int(m->m_files.size());
        m->scaleX = st->scaleX;
        m->reciprocal = st->reciprocal;
        m->properties = st->properties;
        m->start = parseDmDate(st->acquired);
        // GMS In-Situ layout: …/Hour_hh/Minute_mm/Second_ss/<frame>.dm4 → time from the folder names
        static const QRegularExpression rx("Hour_(\\d+).*Minute_(\\d+).*Second_(\\d+)");
        std::vector<double> sec;
        for (const QString& p : m->m_files) {
            auto mm = rx.match(p);
            if (!mm.hasMatch()) { sec.clear(); break; }
            sec.push_back(mm.captured(1).toInt() * 3600.0 + mm.captured(2).toInt() * 60.0 + mm.captured(3).toInt());
        }
        m->times.resize(size_t(m->frames));
        if (!sec.empty()) {  // frames within one second spread evenly
            for (size_t i = 0; i < sec.size();) {
                size_t j = i;
                while (j < sec.size() && sec[j] == sec[i]) ++j;
                for (size_t k = i; k < j; ++k) m->times[k] = sec[k] - sec[0] + double(k - i) / double(j - i);
                i = j;
            }
            m->timesExact = true;
        } else {
            const double dt = st->frameTime > 0 ? st->frameTime : 1.0;
            for (int k = 0; k < m->frames; ++k) m->times[size_t(k)] = k * dt;
        }
        return m;
    }
    if (GatanDM::isDmFile(path)) {
        auto st = GatanDM::openStack(path, err);
        if (!st) return nullptr;
        m->kind = "DM stack";
        m->detectors << dmCamera(st->properties);
        m->width = st->width;
        m->height = st->height;
        m->frames = st->frames;
        m->scaleX = st->scaleX;
        m->reciprocal = st->reciprocal;
        m->properties = st->properties;
        m->start = parseDmDate(st->acquired);
        const double dt = st->frameTime > 0 ? st->frameTime : 1.0;
        m->times.resize(size_t(m->frames));
        for (int k = 0; k < m->frames; ++k) m->times[size_t(k)] = k * dt;
        m->timesExact = st->frameTime > 0;
        if (st->frameTime <= 0) m->properties.append({QString("Frame interval"), QString("unknown — 1 s assumed: set the video end in Synchronisation")});
        m->m_dm = std::move(st);
        return m;
    }
    std::shared_ptr<VeloxEmd> emd(VeloxEmd::open(path, err).release());
    if (!emd) return nullptr;
    int best = -1;
    for (int i = 0; i < int(emd->signalList().size()); ++i) {
        const auto& s = emd->signalList()[size_t(i)];
        if (s.kind == VeloxEmd::Signal::Image && (best < 0 || s.frames > emd->signalList()[size_t(best)].frames)) best = i;
    }
    if (series >= 0 && series < int(emd->signalList().size()) && emd->signalList()[size_t(series)].kind == VeloxEmd::Signal::Image) best = series;
    if (best < 0) {
        if (err) *err = "No image series in this file.";
        return nullptr;
    }
    const auto& s = emd->signalList()[size_t(best)];
    m->m_emd = emd;
    m->m_sig = best;
    // the other detectors of the same scan: image series with the same size and frame count
    for (int i = 0; i < int(emd->signalList().size()); ++i) {
        const auto& o = emd->signalList()[size_t(i)];
        if (o.kind != VeloxEmd::Signal::Image || o.frames != s.frames || o.width != s.width || o.height != s.height) continue;
        QString nm = o.title.trimmed();  // Velox label, else BinaryResult.Detector (BF, DF4, HAADF, BM-Ceta …)
        if (nm.isEmpty() || nm == "Image") {
            const QString d = QString::fromStdString(o.meta.value("BinaryResult", nlohmann::json::object()).value("Detector", ""));
            nm = d.isEmpty() ? QString("Series %1").arg(m->m_sigs.size() + 1) : d;
        }
        while (m->detectors.contains(nm)) nm += "′";
        m->m_sigs.push_back(i);
        m->detectors << nm;
    }
    m->detector = int(std::find(m->m_sigs.begin(), m->m_sigs.end(), best) - m->m_sigs.begin());
    m->groups = std::max<int>(1, int(groupsOf(*emd, 2).size()));
    m->kind = "Velox movie";
    m->width = s.width;
    m->height = s.height;
    m->frames = s.frames;
    if (auto f0 = emd->loadImage(best, 0)) {
        m->scaleX = f0->scaleX;
        m->reciprocal = f0->reciprocal;
        m->properties = f0->properties;
    }
    const QString dt = QString::fromStdString(s.meta.value("Acquisition", nlohmann::json::object()).value("AcquisitionStartDatetime", nlohmann::json::object()).value("DateTime", ""));
    if (!dt.isEmpty()) m->start = QDateTime::fromSecsSinceEpoch(dt.toLongLong());
    // provisional times from the first two frames (exact ones: loadTimes)
    auto stamp = [&](int k, long long* id) {
        auto j = emd->frameMetadata(best, k);
        double t = std::nan("");
        if (j.contains("CustomProperties"))
            for (auto it = j["CustomProperties"].begin(); it != j["CustomProperties"].end(); ++it) {
                const QString key = QString::fromStdString(it.key());
                const QString v = QString::fromStdString(it.value().value("value", ""));
                if (key.endsWith("].TimeStamp")) t = v.toDouble() / 1e6;
                if (id && key.endsWith("].FrameID")) *id = v.toLongLong();
            }
        return t;
    };
    double interval = 0;
    if (s.frames > 1) {
        const double a = stamp(0, nullptr), b = stamp(1, nullptr);
        if (std::isfinite(a) && std::isfinite(b) && b > a) interval = b - a;
    }
    if (interval <= 0) interval = std::max(0.01, std::stod(s.meta.value("Detectors", nlohmann::json::object()).value("Detector-1", nlohmann::json::object()).value("ExposureTime", "1")));
    m->times.resize(size_t(m->frames));
    for (int k = 0; k < m->frames; ++k) m->times[size_t(k)] = k * interval;
    return m;
}

bool Movie::loadTimes(const std::function<bool(int, int)>& progress) {
    if (!m_emd || timesExact) return true;
    std::vector<double> t(static_cast<size_t>(frames));
    long long id0 = 0, idLast = 0;
    double t0 = 0;
    for (int k = 0; k < frames; ++k) {
        auto j = m_emd->frameMetadata(m_sig, k);
        double ts = std::nan("");
        long long id = -1;
        if (j.contains("CustomProperties"))
            for (auto it = j["CustomProperties"].begin(); it != j["CustomProperties"].end(); ++it) {
                const QString key = QString::fromStdString(it.key());
                const QString v = QString::fromStdString(it.value().value("value", ""));
                if (key.endsWith("].TimeStamp")) ts = v.toDouble() / 1e6;
                else if (key.endsWith("].FrameID")) id = v.toLongLong();
            }
        if (!std::isfinite(ts)) return false;  // no per-frame stamps: keep the provisional times
        if (k == 0) { t0 = ts; id0 = id; }
        idLast = id;
        t[size_t(k)] = ts - t0;
        if (progress && (k % 25 == 0 || k == frames - 1) && !progress(k + 1, frames)) return false;
    }
    times = std::move(t);
    timesExact = true;
    if (id0 >= 0 && idLast >= id0) dropped = int(std::max<long long>(0, idLast - id0 - (frames - 1)));
    return true;
}

QString Movie::detectorName(int d) const {
    if (d < 0) d = detector;
    return d >= 0 && d < int(detectors.size()) ? detectors[d] : QString();
}

ImagePtr Movie::frame(int k, int det) const {
    k = std::clamp(k, 0, frames - 1);
    if (m_emd) {
        if (det < 0) det = detector;
        const int sig = det >= 0 && det < int(m_sigs.size()) ? m_sigs[size_t(det)] : m_sig;
        return m_emd->loadImage(sig, k);
    }
    std::vector<float> px;
    if (m_dm) {
        if (!GatanDM::readStackFrame(*m_dm, k, px)) return nullptr;
    } else {
        auto st = GatanDM::openStack(m_files[k], nullptr);
        if (!st || st->width != width || st->height != height || !GatanDM::readStackFrame(*st, 0, px)) return nullptr;
    }
    auto img = std::make_shared<ImageData>();
    img->width = width;
    img->height = height;
    img->px = std::move(px);
    img->scaleX = img->scaleY = scaleX;
    img->reciprocal = reciprocal;
    img->title = QString("%1 — frame %2").arg(name).arg(k + 1);
    img->properties = properties;
    return img;
}

int Movie::frameAt(double t) const {
    if (times.empty()) return 0;
    auto it = std::lower_bound(times.begin(), times.end(), t);
    if (it == times.end()) return frames - 1;
    int i = int(it - times.begin());
    if (i > 0 && t - times[size_t(i - 1)] < *it - t) --i;
    return i;
}

double clockOffset(const Movie& m, const HeatLog& log) {
    if (!m.start.isValid() || !log.start.isValid()) return std::nan("");
    return log.start.msecsTo(m.start) / 1000.0;
}

// ======================================================================= drift
namespace {
struct Correlator {
    int nx = 0, ny = 0, bin = 1;
    QRect r;
    float* buf = nullptr;
    fftwf_complex* spec = nullptr;
    fftwf_plan fwd = nullptr, inv = nullptr;
    std::vector<float> win;
    Correlator(const QRect& region, int maxSize) : r(region) {
        bin = std::max(1, int(std::ceil(std::max(r.width(), r.height()) / double(maxSize))));
        nx = r.width() / bin;
        ny = r.height() / bin;
        static std::mutex planLock;  // FFTW planning is not thread-safe
        std::lock_guard<std::mutex> l(planLock);
        buf = fftwf_alloc_real(size_t(nx) * ny);
        spec = fftwf_alloc_complex(size_t(ny) * (nx / 2 + 1));
        fwd = fftwf_plan_dft_r2c_2d(ny, nx, buf, spec, FFTW_ESTIMATE);
        inv = fftwf_plan_dft_c2r_2d(ny, nx, spec, buf, FFTW_ESTIMATE);
        win.resize(size_t(nx) * ny);
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x)
                win[size_t(y) * nx + x] = float((0.5 - 0.5 * std::cos(2 * M_PI * (x + 0.5) / nx)) * (0.5 - 0.5 * std::cos(2 * M_PI * (y + 0.5) / ny)));
    }
    ~Correlator() {
        fftwf_destroy_plan(fwd);
        fftwf_destroy_plan(inv);
        fftwf_free(buf);
        fftwf_free(spec);
    }
    size_t nspec() const { return size_t(ny) * (nx / 2 + 1); }
    std::vector<std::complex<float>> transform(const ImageData& im) {
        std::fill(buf, buf + size_t(nx) * ny, 0.f);
        for (int y = 0; y < ny * bin; ++y) {
            const float* row = im.px.data() + size_t(r.y() + y) * im.width + r.x();
            float* o = buf + size_t(y / bin) * nx;
            for (int x = 0; x < nx * bin; ++x) o[x / bin] += row[x];
        }
        double mean = 0;
        for (size_t i = 0; i < size_t(nx) * ny; ++i) mean += buf[i];
        mean /= double(nx) * ny;
        for (size_t i = 0; i < size_t(nx) * ny; ++i) buf[i] = float(buf[i] - mean) * win[i];
        fftwf_execute(fwd);
        auto* c = reinterpret_cast<std::complex<float>*>(spec);
        return {c, c + nspec()};
    }
    // displacement of `cur` relative to `ref` (binned px → full px) and the normalised peak height
    QPointF shift(const std::vector<std::complex<float>>& ref, const std::vector<std::complex<float>>& cur, double* peak) {
        auto* c = reinterpret_cast<std::complex<float>*>(spec);
        for (size_t i = 0; i < nspec(); ++i) {
            auto v = ref[i] * std::conj(cur[i]);
            const float a = std::abs(v);
            c[i] = a > 1e-20f ? v / a : std::complex<float>(0, 0);
        }
        fftwf_execute(inv);
        size_t bi = 0;
        for (size_t i = 1; i < size_t(nx) * ny; ++i)
            if (buf[i] > buf[bi]) bi = i;
        const int px = int(bi % nx), py = int(bi / nx);
        auto at = [&](int x, int y) { return buf[size_t((y + ny) % ny) * nx + size_t((x + nx) % nx)]; };
        auto sub = [](double a, double b, double c) { const double d = a - 2 * b + c; return std::fabs(d) > 1e-12 ? 0.5 * (a - c) / d : 0.0; };
        double fx = px + sub(at(px - 1, py), at(px, py), at(px + 1, py));
        double fy = py + sub(at(px, py - 1), at(px, py), at(px, py + 1));
        if (fx > nx / 2.0) fx -= nx;
        if (fy > ny / 2.0) fy -= ny;
        if (peak) *peak = buf[bi] / (double(nx) * ny);
        return QPointF(-fx * bin, -fy * bin);  // peak sits at minus the displacement
    }
};
}  // namespace

bool estimateDrift(const Movie& m, int f0, int f1, const DriftOptions& o, std::vector<QPointF>& shifts,
                   const std::function<bool(int, int)>& progress, QString* err) {
    f0 = std::clamp(f0, 0, m.frames - 1);
    f1 = std::clamp(f1, f0, m.frames - 1);
    QRect region = o.roi.isNull() ? QRect(0, 0, m.width, m.height) : o.roi.intersected(QRect(0, 0, m.width, m.height));
    if (region.width() < 32 || region.height() < 32) {
        if (err) *err = "The tracking region is too small (needs ≥ 32 × 32 px).";
        return false;
    }
    Correlator C(region, o.maxSize);
    const int step = std::max(1, o.step);
    std::vector<int> idx;
    for (int k = f0; k <= f1; k += step) idx.push_back(k);
    if (idx.back() != f1) idx.push_back(f1);
    std::vector<QPointF> s(idx.size());
    auto get = [&](int k) { ImagePtr im = m.frame(k, o.detector); return im && o.pre ? o.pre(im) : im; };
    auto first = get(f0);
    if (!first) {
        if (err) *err = "Could not read the first frame.";
        return false;
    }
    auto ref = C.transform(*first);
    QPointF refShift(0, 0);
    double refPeak = -1;
    auto prev = ref;
    QPointF prevShift(0, 0);
    for (size_t i = 1; i < idx.size(); ++i) {
        auto im = get(idx[i]);
        if (!im) {
            if (err) *err = QString("Could not read frame %1.").arg(idx[i] + 1);
            return false;
        }
        auto cur = C.transform(*im);
        double peak = 0;
        QPointF d = C.shift(ref, cur, &peak);
        if (refPeak < 0) refPeak = peak;
        if (peak < 0.5 * refPeak || peak < 0.03) {
            // structure changed too much since the key frame: measure against the previous sample
            // and make that the new key frame
            double p2 = 0;
            QPointF d2 = C.shift(prev, cur, &p2);
            s[i] = prevShift + d2;
            ref = prev;
            refShift = prevShift;
            refPeak = -1;
            // re-measure against the new key frame to set its reference quality
            double p3 = 0;
            C.shift(ref, cur, &p3);
            refPeak = p3;
        } else {
            s[i] = refShift + d;
        }
        prev = std::move(cur);
        prevShift = s[i];
        if (progress && !progress(int(i) + 1, int(idx.size()))) {
            if (err) *err = "Cancelled.";
            return false;
        }
    }
    // interpolate to every frame
    shifts.assign(size_t(m.frames), QPointF(0, 0));
    for (size_t i = 0; i + 1 < idx.size(); ++i)
        for (int k = idx[i]; k <= idx[i + 1]; ++k) {
            const double f = idx[i + 1] > idx[i] ? double(k - idx[i]) / (idx[i + 1] - idx[i]) : 0;
            shifts[size_t(k)] = s[i] + (s[i + 1] - s[i]) * f;
        }
    if (idx.size() == 1) shifts[size_t(f0)] = QPointF(0, 0);
    for (int k = 0; k < f0; ++k) shifts[size_t(k)] = shifts[size_t(f0)];
    for (int k = f1 + 1; k < m.frames; ++k) shifts[size_t(k)] = shifts[size_t(f1)];
    if (o.smooth > 0) {
        std::vector<QPointF> sm(shifts.size());
        for (int k = f0; k <= f1; ++k) {
            QPointF a(0, 0);
            int n = 0;
            for (int j = std::max(f0, k - o.smooth); j <= std::min(f1, k + o.smooth); ++j, ++n) a += shifts[size_t(j)];
            sm[size_t(k)] = a / n;
        }
        for (int k = f0; k <= f1; ++k) shifts[size_t(k)] = sm[size_t(k)];
    }
    return true;
}

QRect commonCrop(const std::vector<QPointF>& shifts, int width, int height, int f0, int f1) {
    if (shifts.empty()) return QRect(0, 0, width, height);
    double minx = 0, maxx = 0, miny = 0, maxy = 0;
    bool firstOne = true;
    for (int k = std::max(0, f0); k <= std::min<int>(f1, int(shifts.size()) - 1); ++k) {
        const QPointF s = shifts[size_t(k)];
        if (firstOne) { minx = maxx = s.x(); miny = maxy = s.y(); firstOne = false; }
        minx = std::min(minx, s.x()); maxx = std::max(maxx, s.x());
        miny = std::min(miny, s.y()); maxy = std::max(maxy, s.y());
    }
    const int x0 = int(std::ceil(-minx)), y0 = int(std::ceil(-miny));
    const int x1 = int(std::floor(width - 1 - maxx)), y1 = int(std::floor(height - 1 - maxy));
    if (x1 - x0 < 16 || y1 - y0 < 16) return QRect();
    return QRect(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}

ImagePtr applyDrift(const ImageData& im, QPointF s, const QRect& crop) {
    auto out = std::make_shared<ImageData>();
    out->width = crop.width();
    out->height = crop.height();
    out->scaleX = im.scaleX;
    out->scaleY = im.scaleY;
    out->reciprocal = im.reciprocal;
    out->title = im.title;
    out->properties = im.properties;
    out->meta = im.meta;
    out->px.resize(size_t(out->width) * out->height);
    const double fx = s.x() - std::floor(s.x()), fy = s.y() - std::floor(s.y());
    const int ix = int(std::floor(s.x())), iy = int(std::floor(s.y()));
    const float w00 = float((1 - fx) * (1 - fy)), w10 = float(fx * (1 - fy)), w01 = float((1 - fx) * fy), w11 = float(fx * fy);
#pragma omp parallel for
    for (int y = 0; y < out->height; ++y) {
        const int sy = std::clamp(crop.y() + y + iy, 0, im.height - 1), sy1 = std::min(sy + 1, im.height - 1);
        const float* r0 = im.px.data() + size_t(sy) * im.width;
        const float* r1 = im.px.data() + size_t(sy1) * im.width;
        float* o = out->px.data() + size_t(y) * out->width;
        for (int x = 0; x < out->width; ++x) {
            const int sx = std::clamp(crop.x() + x + ix, 0, im.width - 1), sx1 = std::min(sx + 1, im.width - 1);
            o[x] = w00 * r0[sx] + w10 * r0[sx1] + w01 * r1[sx] + w11 * r1[sx1];
        }
    }
    return out;
}

// ======================================================================= label
QStringList labelLines(const Label& l, const HeatLog* log, double logT, double movieT, int frame, int frames) {
    QStringList out;
    if (log)
        for (int pass = 0; pass < 2; ++pass)  // temperatures first, then the rest in log order
            for (size_t c = 0; c < log->ch.size(); ++c) {
                const Channel& ch = log->ch[c];
                const bool temp = ch.unit == "°C" || ch.unit == "K";
                if (!l.channels.contains(ch.key) || temp != (pass == 0)) continue;
                const QString val = formatValue(ch, log->at(int(c), logT), temp ? l.decimals : -1);
                const bool bare = temp || ch.key.compare(ch.unit, Qt::CaseInsensitive) == 0;  // "0.3 dpa", not "dpa = 0.3 dpa"
                out << (bare ? val : QString("%1 = %2").arg(ch.key, val));
            }
    static const char* units[] = {"s", "min", "h"};
    static const double div[] = {1, 60, 3600}, dec[] = {1, 2, 3};
    const int u = std::clamp(l.timeUnit, 0, 2);
    auto tt = [&](double t) { return QString("t = %1 %2").arg(t / div[u], 0, 'f', int(dec[u])).arg(units[u]); };
    if (l.time == 1 && log) out << tt(logT);
    else if (l.time == 2 || (l.time == 1 && !log)) out << tt(movieT);
    if (l.frame) out << QString("frame %1 / %2").arg(frame + 1).arg(frames);
    return out;
}

QRectF drawLabel(QPainter& p, const QRectF& area, const Label& l, const QStringList& lines) {
    if (!l.show || lines.isEmpty() || area.height() <= 2) return {};
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    QFont f("Sans");
    f.setPixelSize(std::max(4, int(std::round(l.size * area.height()))));
    f.setWeight(QFont::DemiBold);
    QFontMetricsF fm(f);
    double w = 0;
    for (const QString& s : lines) w = std::max(w, fm.horizontalAdvance(s));
    const double lh = fm.height(), pad = 0.35 * lh;
    const QSizeF box(w + 2 * pad, lh * lines.size() + 2 * pad * 0.6);
    const double m = 0.025 * std::min(area.width(), area.height());
    QPointF tl;
    switch (l.corner) {
    case 0: tl = {area.left() + m, area.bottom() - m - box.height()}; break;
    case 1: tl = {area.right() - m - box.width(), area.bottom() - m - box.height()}; break;
    case 3: tl = {area.right() - m - box.width(), area.top() + m}; break;
    case 4: tl = {area.center().x() - box.width() / 2, area.bottom() - m - box.height()}; break;
    case 5: tl = {area.center().x() - box.width() / 2, area.top() + m}; break;
    case 6: tl = {area.left() + l.custom.x() * area.width(), area.top() + l.custom.y() * area.height()}; break;
    default: tl = {area.left() + m, area.top() + m}; break;
    }
    const QRectF r(tl, box);
    if (l.box) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 150));
        p.drawRoundedRect(r, 0.25 * lh, 0.25 * lh);
    }
    // text as paths (crisp at any scale, also in exported frames)
    for (int i = 0; i < lines.size(); ++i) {
        QPainterPath path;
        path.addText(QPointF(r.left() + pad, r.top() + pad * 0.6 + fm.ascent() + i * lh), f, lines[i]);
        if (!l.box) {
            p.setPen(QPen(QColor(0, 0, 0, 200), std::max(1.0, lh * 0.08)));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(l.color);
        p.drawPath(path);
    }
    p.restore();
    return r;
}

}  // namespace InSitu
