#include "GatanDM.h"
#include "core/Units.h"
#include <QFile>
#include <QFileInfo>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <limits>
#include <cstring>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace GatanDM {

namespace {

using json = nlohmann::json;

// element sizes of the tag data types
int typeSize(int t) {
    switch (t) {
    case 2: case 4: return 2;            // int16, uint16
    case 3: case 5: case 6: return 4;    // int32, uint32, float32
    case 7: case 11: case 12: return 8;  // float64, int64, uint64
    case 8: case 9: case 10: return 1;   // bool, int8 (char), uint8 (octet)
    default: return 0;
    }
}

// A large array we do not keep in memory while parsing: where it is and what it holds.
struct ArrayRef {
    qint64 offset = -1;
    qint64 count = 0;
    int type = 0;
};

class Parser {
public:
    Parser(QFile& f) : m_f(f) {}

    json parse() {
        m_version = int(beU32());
        if (m_version != 3 && m_version != 4) throw std::runtime_error("Not a DigitalMicrograph file (version " + std::to_string(m_version) + ")");
        m_wide = m_version == 4;
        m_declaredSize = m_wide ? qint64(beU64()) : qint64(beU32());
        m_little = beU32() == 1;
        json root = json::object();
        group(root, "", 0);
        return root;
    }
    int version() const { return m_version; }
    qint64 declaredSize() const { return m_declaredSize; }
    bool little() const { return m_little; }
    // big arrays by tag path, e.g. "ImageList/1/ImageData/Data"
    std::map<std::string, ArrayRef> arrays;

private:
    QFile& m_f;
    int m_version = 0;
    bool m_wide = false, m_little = true;
    qint64 m_declaredSize = 0;

    QByteArray need(qint64 n) {
        if (n < 0 || n > m_f.size() - m_f.pos()) throw std::runtime_error("File ends unexpectedly (truncated or corrupt?)");
        QByteArray b = m_f.read(n);
        if (b.size() != n) throw std::runtime_error("File ends unexpectedly (truncated?)");
        return b;
    }
    quint32 beU32() { return qFromBigEndian<quint32>(need(4).constData()); }
    quint64 beU64() { return qFromBigEndian<quint64>(need(8).constData()); }
    quint16 beU16() { return qFromBigEndian<quint16>(need(2).constData()); }
    quint64 beSize() { return m_wide ? beU64() : beU32(); }  // counts / info entries in tag headers
    qint64 remaining() const { return m_f.size() - m_f.pos(); }
    void skip(qint64 n) {
        if (n < 0 || n > remaining()) throw std::runtime_error("File ends unexpectedly (truncated or corrupt?)");
        m_f.seek(m_f.pos() + n);
    }

    template <class T>
    T val(const char* p) const {
        return m_little ? qFromLittleEndian<T>(p) : qFromBigEndian<T>(p);
    }
    json scalar(int t, const char* p) const {
        switch (t) {
        case 2: return val<qint16>(p);
        case 3: return val<qint32>(p);
        case 4: return val<quint16>(p);
        case 5: return val<quint32>(p);
        case 6: { quint32 u = val<quint32>(p); float f; std::memcpy(&f, &u, 4); return f; }
        case 7: { quint64 u = val<quint64>(p); double d; std::memcpy(&d, &u, 8); return d; }
        case 8: return bool(*p);
        case 9: return int(qint8(*p));
        case 10: return int(quint8(*p));
        case 11: return val<qint64>(p);
        case 12: return val<quint64>(p);
        default: return nullptr;
        }
    }

    void group(json& node, const std::string& path, int depth) {
        if (depth > 64) throw std::runtime_error("Corrupt tag tree (nested too deeply)");
        need(2);  // sorted, open
        const quint64 n = beSize();
        if (n > 1000000) throw std::runtime_error("Corrupt tag group");
        for (quint64 i = 0; i < n; ++i) {
            const int kind = quint8(need(1)[0]);
            const int len = beU16();
            std::string label = need(len).toStdString();
            if (label.empty()) label = std::to_string(i);  // unnamed list entries
            if (m_wide) beU64();                           // DM4: total size of this tag
            const std::string p = path.empty() ? label : path + "/" + label;
            if (kind == 20) {
                json child = json::object();
                group(child, p, depth + 1);
                node[label] = std::move(child);
            } else if (kind == 21) {
                node[label] = data(p);
            } else if (kind == 0) {
                break;
            } else {
                throw std::runtime_error("Corrupt tag (kind " + std::to_string(kind) + ")");
            }
        }
    }

    json data(const std::string& path) {
        if (need(4) != "%%%%") throw std::runtime_error("Corrupt data tag");
        const quint64 ninfo = beSize();
        if (ninfo == 0 || ninfo > 10000) throw std::runtime_error("Corrupt data tag info");
        std::vector<quint64> info(ninfo);
        for (auto& x : info) x = beSize();
        // the info list describes the layout; a corrupt one must not index past its end
        auto I = [&](quint64 i) {
            if (i >= info.size()) throw std::runtime_error("Corrupt data tag info");
            return info[size_t(i)];
        };
        const int t = int(I(0));
        if (typeSize(t)) return scalar(t, need(typeSize(t)).constData());
        if (t == 18) return need(qint64(I(1))).toStdString();  // plain string
        if (t == 15) {                                          // struct: [15, nameLen, nFields, (nameLen, type)…]
            const quint64 nf = I(2);
            if (nf > 10000) throw std::runtime_error("Corrupt struct tag");
            json arr = json::array();
            for (quint64 k = 0; k < nf; ++k) {
                const int ft = int(I(4 + 2 * k));
                if (!typeSize(ft)) throw std::runtime_error("Unsupported struct field");
                arr.push_back(scalar(ft, need(typeSize(ft)).constData()));
            }
            return arr;
        }
        if (t == 20) {                                             // array
            const int et = int(I(1));
            if (et == 15) {                                        // array of structs: skip, remember
                const quint64 nf = I(3);
                if (nf > 10000) throw std::runtime_error("Corrupt struct array tag");
                qint64 sz = 0;
                for (quint64 k = 0; k < nf; ++k) sz += typeSize(int(I(5 + 2 * k)));
                const qint64 count = qint64(info.back());
                if (sz <= 0 || count < 0 || count > remaining() / sz) throw std::runtime_error("File ends unexpectedly (truncated or corrupt?)");
                skip(sz * count);
                return "<array of " + std::to_string(count) + " structs>";
            }
            const qint64 count = qint64(I(2));
            const int es = typeSize(et);
            if (!es) throw std::runtime_error("Unsupported array type");
            if (count < 0 || count > remaining() / es) throw std::runtime_error("File ends unexpectedly (truncated or corrupt?)");
            const qint64 bytes = count * es;
            // pixel data is always kept as an array reference, even when it is small or uint16 (which would
            // otherwise look like UTF-16 text: a uint16 image of ≤ 4096 pixels, e.g. 64 × 64, failed to open)
            const bool pixels = path == "ImageData/Data" || path.ends_with("/ImageData/Data");
            if (!pixels && et == 4 && count <= 4096) {  // UTF-16 text (units, names, …)
                QByteArray b = need(bytes);
                QString s;
                for (qint64 k = 0; k < count; ++k) s += QChar(val<quint16>(b.constData() + 2 * k));
                return s.toStdString();
            }
            if (!pixels && count <= 32) {  // small numeric arrays: keep
                QByteArray b = need(bytes);
                json arr = json::array();
                for (qint64 k = 0; k < count; ++k) arr.push_back(scalar(et, b.constData() + k * es));
                return arr;
            }
            arrays[path] = {m_f.pos(), count, et};
            skip(bytes);
            return "<array of " + std::to_string(count) + " × " + std::to_string(es) + " bytes>";
        }
        throw std::runtime_error("Unsupported data type " + std::to_string(t));
    }
};

const json* at(const json& j, std::initializer_list<const char*> keys) {
    const json* cur = &j;
    for (const char* k : keys) {
        if (!cur->is_object() || !cur->contains(k)) return nullptr;
        cur = &(*cur)[k];
    }
    return cur;
}
double num(const json* j, double def = std::nan("")) {
    if (!j) return def;
    if (j->is_number()) return j->get<double>();
    if (j->is_boolean()) return j->get<bool>();
    return def;
}
// integer tag value (dimensions, data type); out-of-range or non-finite values give `def` instead of undefined behaviour
qint64 inum(const json* j, qint64 def = 0) {
    const double v = num(j, std::nan(""));
    return std::isfinite(v) && std::fabs(v) < 9.0e15 ? qint64(v) : def;
}
QString str(const json* j) { return j && j->is_string() ? QString::fromStdString(j->get<std::string>()) : QString(); }

// physical unit → (factor to SI, reciprocal)
bool unitToSI(QString u, double& factor, bool& reciprocal) {
    u = u.trimmed();
    reciprocal = u.startsWith("1/");
    if (reciprocal) u = u.mid(2);
    static const QList<QPair<QString, double>> L = {{"m", 1}, {"mm", 1e-3}, {"µm", 1e-6}, {"um", 1e-6}, {"μm", 1e-6}, {"nm", 1e-9},
                                                    {"Å", 1e-10}, {"A", 1e-10}, {"pm", 1e-12}};
    for (auto& [n, f] : L)
        if (u == n) {
            factor = reciprocal ? 1.0 / f : f;
            return true;
        }
    return false;
}

// Read `count` elements of DM data type `dt` at `ref` and convert to float.
// bytes per pixel of a DM image data type (0 = unsupported)
int pixelBytes(int dataType) {
    switch (dataType) {
    case 6: case 9: case 14: return 1;
    case 1: case 10: return 2;
    case 2: case 7: case 11: case 23: return 4;
    case 3: case 12: case 27: case 28: return 8;
    case 13: return 16;
    default: return 0;
    }
}

bool readPixels(QFile& f, const ArrayRef& ref, int dataType, bool little, qint64 count, std::vector<float>& re, std::vector<float>* im, QString* err) {
    const int es = typeSize(ref.type);
    const int pb = pixelBytes(dataType);
    if (es <= 0 || ref.offset < 0 || ref.count < 0 || ref.count > f.size() / es) {
        if (err) *err = "Corrupt image data reference.";
        return false;
    }
    if (pb == 0) {
        if (err) *err = QString("Unsupported DM data type %1").arg(dataType);
        return false;
    }
    // the image dimensions must fit into the array that is actually stored
    if (count < 0 || count > ref.count * es / pb) {
        if (err) *err = "The image dimensions do not match the stored data (corrupt file?).";
        return false;
    }
    if (!f.seek(ref.offset)) return false;
    const qint64 bytes = ref.count * es;
    if (ref.offset + bytes > f.size()) {
        if (err) *err = QString("The file is truncated: the image needs %1 MB but only %2 MB are present (incomplete copy?).")
                            .arg((ref.offset + bytes) / 1048576.0, 0, 'f', 1).arg(f.size() / 1048576.0, 0, 'f', 1);
        return false;
    }
    QByteArray b = f.read(bytes);
    if (b.size() < count * pb) {
        if (err) *err = "The file ends inside the image data.";
        return false;
    }
    const char* p = b.constData();
    auto L16 = [&](qint64 i) { return little ? qFromLittleEndian<quint16>(p + 2 * i) : qFromBigEndian<quint16>(p + 2 * i); };
    auto L32 = [&](qint64 i) { return little ? qFromLittleEndian<quint32>(p + 4 * i) : qFromBigEndian<quint32>(p + 4 * i); };
    auto L64 = [&](qint64 i) { return little ? qFromLittleEndian<quint64>(p + 8 * i) : qFromBigEndian<quint64>(p + 8 * i); };
    auto f32 = [&](qint64 i) { quint32 u = L32(i); float v; std::memcpy(&v, &u, 4); return v; };
    auto f64 = [&](qint64 i) { quint64 u = L64(i); double v; std::memcpy(&v, &u, 8); return v; };
    re.assign(size_t(count), 0.f);
    switch (dataType) {
    case 1: for (qint64 i = 0; i < count; ++i) re[size_t(i)] = float(qint16(L16(i))); break;   // int16
    case 10: for (qint64 i = 0; i < count; ++i) re[size_t(i)] = float(L16(i)); break;          // uint16
    case 2: for (qint64 i = 0; i < count; ++i) re[size_t(i)] = f32(i); break;                  // float32
    case 7: for (qint64 i = 0; i < count; ++i) re[size_t(i)] = float(qint32(L32(i))); break;   // int32
    case 11: for (qint64 i = 0; i < count; ++i) re[size_t(i)] = float(L32(i)); break;          // uint32
    case 6: case 14: for (qint64 i = 0; i < count; ++i) re[size_t(i)] = float(quint8(p[i])); break;  // uint8, bool
    case 9: for (qint64 i = 0; i < count; ++i) re[size_t(i)] = float(qint8(p[i])); break;      // int8
    case 12: for (qint64 i = 0; i < count; ++i) re[size_t(i)] = float(f64(i)); break;          // float64
    case 27: for (qint64 i = 0; i < count; ++i) re[size_t(i)] = float(qint64(L64(i))); break;  // int64
    case 28: for (qint64 i = 0; i < count; ++i) re[size_t(i)] = float(L64(i)); break;          // uint64
    case 3:                                                                                     // complex64
        if (im) im->assign(size_t(count), 0.f);
        for (qint64 i = 0; i < count; ++i) {
            re[size_t(i)] = f32(2 * i);
            if (im) (*im)[size_t(i)] = f32(2 * i + 1);
        }
        break;
    case 13:  // complex128
        if (im) im->assign(size_t(count), 0.f);
        for (qint64 i = 0; i < count; ++i) {
            re[size_t(i)] = float(f64(2 * i));
            if (im) (*im)[size_t(i)] = float(f64(2 * i + 1));
        }
        break;
    case 23:  // RGB(A) packed in 32 bits → luminance
        for (qint64 i = 0; i < count; ++i) {
            const quint32 v = L32(i);
            re[size_t(i)] = 0.299f * (v & 0xff) + 0.587f * ((v >> 8) & 0xff) + 0.114f * ((v >> 16) & 0xff);
        }
        break;
    default:
        if (err) *err = QString("Unsupported DM data type %1").arg(dataType);
        return false;
    }
    return true;
}

// "Microscope Info" etc. → readable properties
QList<QPair<QString, QString>> summary(const json& tags) {
    QList<QPair<QString, QString>> p;
    auto add = [&](const QString& k, const QString& v) { if (!v.isEmpty()) p.append({k, v}); };
    const json* mi = at(tags, {"Microscope Info"});
    if (mi) {
        p.append({"§Microscope", QString()});
        add("Instrument", str(at(*mi, {"Name"})));
        const double kv = num(at(*mi, {"Voltage"}));
        if (std::isfinite(kv) && kv > 0) add("High tension", QString("%1 kV").arg(kv / 1000.0, 0, 'g', 4));
        QStringList mode;
        for (const char* k : {"Operation Mode", "Illumination Mode", "Imaging Mode"}) if (auto s = str(at(*mi, {k})); !s.isEmpty() && !mode.contains(s)) mode << s;
        add("Mode", mode.join(" · "));
        const double im = num(at(*mi, {"Indicated Magnification"})), am = num(at(*mi, {"Actual Magnification"}));
        if (std::isfinite(im) && im > 0) add("Magnification (indicated)", QString("%1 ×").arg(im, 0, 'f', 0));
        if (std::isfinite(am) && am > 0) add("Magnification (actual)", QString("%1 ×").arg(am, 0, 'f', 0));
        const double cl = num(at(*mi, {"STEM Camera Length"}));
        if (std::isfinite(cl) && cl > 0) add("Camera length", QString("%1 mm").arg(cl, 0, 'g', 5));
        const double cs = num(at(*mi, {"Cs(mm)"}));
        if (std::isfinite(cs) && cs > 0) add("Cs", QString("%1 mm").arg(cs));
        const double ec = num(at(*mi, {"Emission Current (µA)"}));
        if (std::isfinite(ec) && ec > 0) add("Emission current", QString("%1 µA").arg(ec));
        if (const json* st = at(*mi, {"Stage Position"})) {
            QStringList s;
            for (const char* k : {"Stage X", "Stage Y", "Stage Z"}) if (double v = num(at(*st, {k})); std::isfinite(v)) s << QString("%1 %2").arg(QString(k).mid(6)).arg(v, 0, 'f', 2);
            for (const char* k : {"Stage Alpha", "Stage Beta"}) if (double v = num(at(*st, {k})); std::isfinite(v)) s << QString("%1 %2°").arg(QString(k) == "Stage Alpha" ? "α" : "β").arg(v, 0, 'f', 2);
            add("Stage", s.join(", "));
        }
    }
    if (const json* dev = at(tags, {"Acquisition", "Device"})) {
        p.append({"§Acquisition", QString()});
        add("Camera", str(at(*dev, {"Name"})));
        if (const json* hl = at(tags, {"Acquisition", "Parameters", "High Level"})) {
            const double ex = num(at(*hl, {"Exposure (s)"}));
            if (std::isfinite(ex)) add("Exposure", QString("%1 s").arg(ex, 0, 'g', 4));
            if (const json* bn = at(*hl, {"Binning"}); bn && bn->is_array() && bn->size() >= 2)
                add("Binning", QString("%1 × %2").arg(num(&(*bn)[0])).arg(num(&(*bn)[1])));
        }
        const double t = num(at(*dev, {"Temperature (C)"}));
        if (std::isfinite(t)) add("Camera temperature", QString("%1 °C").arg(t, 0, 'f', 1));
    }
    if (const json* ds = at(tags, {"DigiScan"})) {
        p.append({"§Scan", QString()});
        const double dw = num(at(*ds, {"Sample Time"}));
        if (std::isfinite(dw)) add("Dwell time", QString("%1 µs").arg(dw, 0, 'g', 4));
        const double rot = num(at(*ds, {"Rotation"}));
        if (std::isfinite(rot)) add("Scan rotation", QString("%1°").arg(rot, 0, 'g', 4));
    }
    if (const json* db = at(tags, {"DataBar"})) add("Acquired", (str(at(*db, {"Acquisition Date"})) + " " + str(at(*db, {"Acquisition Time"}))).trimmed());
    return p;
}

}  // namespace

bool isDmFile(const QString& path) {
    const QString s = QFileInfo(path).suffix().toLower();
    return s == "dm3" || s == "dm4";
}

std::unique_ptr<File> open(const QString& path, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = f.errorString();
        return nullptr;
    }
    Parser P(f);
    json root;
    try {
        root = P.parse();
    } catch (const std::exception& e) {
        if (err) *err = QString("Could not read the DigitalMicrograph file: %1").arg(e.what());
        return nullptr;
    }
    auto out = std::make_unique<File>();
    out->tags = std::make_shared<const json>(root);
    const json* list = at(root, {"ImageList"});
    if (!list || !list->is_object()) {
        if (err) *err = "No images in this DigitalMicrograph file.";
        return nullptr;
    }
    const QString base = QFileInfo(path).completeBaseName();
    // non-thumbnail entries first; an RGB entry only counts if it is the only one
    std::vector<std::string> keys;
    for (auto it = list->begin(); it != list->end(); ++it) keys.push_back(it.key());
    auto keyNum = [](const std::string& k) {  // list entries are numbered; anything else sorts last
        bool ok = false;
        const qlonglong v = QString::fromStdString(k).toLongLong(&ok);
        return ok ? v : std::numeric_limits<qlonglong>::max();
    };
    std::sort(keys.begin(), keys.end(), [&](const std::string& a, const std::string& b) { return keyNum(a) < keyNum(b); });
    int nNonRgb = 0;
    for (const auto& k : keys) if (num(at((*list)[k], {"ImageData", "DataType"}), 0) != 23) ++nNonRgb;
    QString lastErr;
    for (const auto& k : keys) {
        const json& entry = (*list)[k];
        const int dtype = int(std::clamp<qint64>(inum(at(entry, {"ImageData", "DataType"}), 0), 0, 1000));
        if (dtype == 23 && nNonRgb > 0) continue;  // the embedded thumbnail
        const json* dims = at(entry, {"ImageData", "Dimensions"});
        std::vector<qint64> d;
        if (dims && dims->is_object())
            for (int i = 0; dims->contains(std::to_string(i)); ++i) d.push_back(inum(&(*dims)[std::to_string(i)], 0));
        if (d.empty() || d.size() > 4) continue;
        auto ref = P.arrays.find("ImageList/" + k + "/ImageData/Data");
        if (ref == P.arrays.end()) continue;
        // every dimension ≥ 1 and the product no larger than the stored array (no overflow, no division by 0)
        qint64 total = 1;
        bool dimsOk = true;
        for (auto x : d) {
            if (x < 1 || x > (1 << 30) || x > ref->second.count / total) { dimsOk = false; break; }
            total *= x;
        }
        if (!dimsOk) {
            lastErr = "The image dimensions do not match the stored data (corrupt file?).";
            continue;
        }
        // calibrations per dimension
        struct Cal { double scale = 1, origin = 0; QString units; };
        std::vector<Cal> cal(d.size());
        if (const json* cd = at(entry, {"ImageData", "Calibrations", "Dimension"}))
            for (size_t i = 0; i < d.size(); ++i)
                if (const json* c = at(*cd, {std::to_string(i).c_str()})) {
                    cal[i].scale = num(at(*c, {"Scale"}), 1);
                    cal[i].origin = num(at(*c, {"Origin"}), 0);
                    cal[i].units = str(at(*c, {"Units"}));
                }
        const json& itags = entry.contains("ImageTags") ? entry["ImageTags"] : json::object();
        QString name = str(at(entry, {"Name"}));
        if (name.isEmpty()) name = base;
        auto meta = std::make_shared<const json>(itags);
        auto props = summary(itags);
        std::vector<float> re, im;
        QString e;
        const bool energyAxis = d.size() >= 3 && (cal[2].units.trimmed() == "eV" || cal[2].units.trimmed() == "keV");
        const qint64 nStack = d.size() >= 3 ? total / (d[0] * d[1]) : 1;
        if (d.size() >= 3 && !energyAxis && nStack > 100) {  // movie: first frame only (a full read can be many GB)
            ArrayRef first = ref->second;
            first.count = d[0] * d[1];
            if (!readPixels(f, first, dtype, P.little(), d[0] * d[1], re, nullptr, &e)) { lastErr = e; continue; }
            out->movieFrames = int(nStack);
        } else if (!readPixels(f, ref->second, dtype, P.little(), total, re, (dtype == 3 || dtype == 13) ? &im : nullptr, &e)) {
            lastErr = e;
            continue;
        }
        auto imageFrom = [&](std::vector<float> px, int w, int h, const QString& title) {
            auto img = std::make_shared<ImageData>();
            img->width = w;
            img->height = h;
            img->px = std::move(px);
            img->title = title;
            img->source = QFileInfo(path).fileName();
            double fx = 0;
            bool rec = false;
            if (unitToSI(cal[0].units, fx, rec)) {
                img->scaleX = cal[0].scale * fx;
                double fy = 0;
                bool rec2 = false;
                img->scaleY = (cal.size() > 1 && unitToSI(cal[1].units, fy, rec2)) ? cal[1].scale * fy : img->scaleX;
                img->reciprocal = rec;
            }
            img->properties = {{"§Image", QString()},
                               {"Format", QString("Gatan DigitalMicrograph (DM%1)").arg(P.version())},
                               {"Image size", QString("%1 × %2").arg(w).arg(h)}};
            if (img->scaleX > 0)
                img->properties.append({"Pixel size", rec ? Units::formatReciprocal(img->scaleX) : Units::formatLength(img->scaleX, 4)});
            img->properties += props;
            img->meta = meta;
            return img;
        };
        // EELS data (eV axis): kept whole for the EELS workspace
        const int eAxis = d.size() == 1 ? 0 : 2;
        const bool eelsTags = itags.contains("EELS") || itags.contains("EELS Spectrometer");
        auto makeEels = [&](const std::vector<float>& v, int w, int h, int n) {
            auto e = std::make_shared<Eels::Data>();
            e->name = name;
            e->source = QFileInfo(path).fileName();
            e->w = w; e->h = h; e->n = n;
            e->d = v;
            e->de = cal[size_t(eAxis)].scale;
            e->e0 = -cal[size_t(eAxis)].origin * cal[size_t(eAxis)].scale;
            if (cal[size_t(eAxis)].units.trimmed() == "keV") { e->de *= 1000; e->e0 *= 1000; }
            e->lowLoss = e->e0 < 0 && e->energy(n - 1) > 0;
            if (const json* x = at(itags, {"EELS", "Acquisition", "Is dual acquire low-loss"}); x && x->is_boolean()) e->lowLoss = x->get<bool>() || e->lowLoss;
            if (name.contains("Inelastic", Qt::CaseInsensitive)) e->lowLoss = false;  // Gatan's ZLP-removed spectrum
            e->exposure = num(at(itags, {"EELS", "Acquisition", "Exposure (s)"}), 0);
            double fx = 0;
            bool rec = false;
            if (d.size() >= 3 && unitToSI(cal[0].units, fx, rec)) e->scaleX = cal[0].scale * fx;
            e->meta = meta;
            e->properties = props;
            out->eels << e;
        };
        if (eelsTags && d.size() == 1 && (cal[0].units.trimmed() == "eV" || cal[0].units.trimmed() == "keV"))
            makeEels(re, 1, 1, int(d[0]));
        if (d.size() == 1) {  // spectrum (EELS / EDS)
            auto sp = std::make_shared<SpectrumData>();
            sp->counts.assign(re.begin(), re.end());
            const bool eV = cal[0].units.trimmed() == "eV";
            const double k = eV ? 1e-3 : 1.0;  // the spectrum views work in keV
            sp->dispersion = cal[0].scale * k;
            sp->offset = -cal[0].origin * cal[0].scale * k;
            sp->title = name;
            sp->source = QFileInfo(path).fileName();
            sp->properties = props;
            sp->meta = meta;
            out->spectra << sp;
        } else if (d.size() == 2) {
            auto img = imageFrom(std::move(re), int(d[0]), int(d[1]), name);
            if (!im.empty()) img->im = std::move(im);
            out->images << img;
        } else if (d.size() >= 3 && out->movieFrames > 0) {
            out->images << imageFrom(std::move(re), int(d[0]), int(d[1]), name + QString(" (frame 1 of %1)").arg(nStack));
            out->notes << QString("%1: stack of %2 frames — open it in Modules › In situ TEM to play, sync and export it.").arg(name).arg(nStack);
        } else if (d.size() >= 3) {
            const qint64 w = d[0], h = d[1], n = total / (w * h);
            const QString u2 = cal[2].units.trimmed();
            const bool energy = u2 == "eV" || u2 == "keV";
            if (energy) {
                // spectrum image stored [x][y][E] with E slowest: sum image + total spectrum
                std::vector<float> sum(size_t(w * h), 0.f);
                std::vector<double> spec(size_t(n), 0.0);
                for (qint64 c = 0; c < n; ++c)
                    for (qint64 i = 0; i < w * h; ++i) {
                        const float v = re[size_t(c * w * h + i)];
                        sum[size_t(i)] += v;
                        spec[size_t(c)] += v;
                    }
                out->images << imageFrom(std::move(sum), int(w), int(h), name + " (sum over energy)");
                if (eelsTags || u2 == "eV") makeEels(re, int(w), int(h), int(n));
                auto sp = std::make_shared<SpectrumData>();
                sp->counts = std::move(spec);
                const double k = u2 == "eV" ? 1e-3 : 1.0;
                sp->dispersion = cal[2].scale * k;
                sp->offset = -cal[2].origin * cal[2].scale * k;
                sp->title = name + " (total spectrum)";
                sp->source = QFileInfo(path).fileName();
                sp->properties = props;
                sp->meta = meta;
                out->spectra << sp;
                out->notes << QString("%1: spectrum image %2 × %3 × %4 channels — shown as the summed image and the total spectrum.")
                                  .arg(name).arg(w).arg(h).arg(n);
            } else {
                // image stack: average + first frame
                std::vector<float> avg(size_t(w * h), 0.f), first(re.begin(), re.begin() + w * h);
                for (qint64 c = 0; c < n; ++c)
                    for (qint64 i = 0; i < w * h; ++i) avg[size_t(i)] += re[size_t(c * w * h + i)] / float(n);
                out->images << imageFrom(std::move(avg), int(w), int(h), name + QString(" (average of %1 frames)").arg(n));
                out->images << imageFrom(std::move(first), int(w), int(h), name + " (frame 1)");
                out->notes << QString("%1: stack of %2 frames — shown as the average and the first frame.").arg(name).arg(n);
            }
        }
    }
    if (out->images.isEmpty() && out->spectra.isEmpty()) {
        if (err) *err = lastErr.isEmpty() ? "No readable image or spectrum in this file." : lastErr;
        return nullptr;
    }
    return out;
}

std::unique_ptr<Stack> openStack(const QString& path, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = f.errorString();
        return nullptr;
    }
    Parser P(f);
    json root;
    try {
        root = P.parse();
    } catch (const std::exception& e) {
        if (err) *err = QString("Could not read the DigitalMicrograph file: %1").arg(e.what());
        return nullptr;
    }
    const json* list = at(root, {"ImageList"});
    if (!list) {
        if (err) *err = "No images in this file.";
        return nullptr;
    }
    std::unique_ptr<Stack> best;
    for (auto it = list->begin(); it != list->end(); ++it) {
        const json& entry = it.value();
        const int dtype = int(std::clamp<qint64>(inum(at(entry, {"ImageData", "DataType"}), 0), 0, 1000));
        if (dtype == 23 || dtype == 3 || dtype == 13) continue;  // thumbnails, complex
        const json* dims = at(entry, {"ImageData", "Dimensions"});
        if (!dims || !dims->is_object()) continue;
        std::vector<qint64> d;
        for (int i = 0; dims->contains(std::to_string(i)); ++i) d.push_back(inum(&(*dims)[std::to_string(i)], 0));
        if (d.size() < 2 || d.size() > 4) continue;
        auto ref = P.arrays.find("ImageList/" + it.key() + "/ImageData/Data");
        if (ref == P.arrays.end()) continue;
        qint64 total = 1;
        bool dimsOk = true;
        for (auto x : d) {
            if (x < 1 || x > (1 << 30) || x > ref->second.count / total) { dimsOk = false; break; }
            total *= x;
        }
        if (!dimsOk || total / (d[0] * d[1]) > std::numeric_limits<int>::max()) continue;
        auto st = std::make_unique<Stack>();
        st->path = path;
        st->width = int(d[0]);
        st->height = int(d[1]);
        qint64 n = 1;
        for (size_t i = 2; i < d.size(); ++i) n *= d[i];
        st->frames = int(n);
        st->dataType = dtype;
        st->offset = ref->second.offset;
        st->elemType = ref->second.type;
        st->little = P.little();
        if (const json* cd = at(entry, {"ImageData", "Calibrations", "Dimension"})) {
            double fx = 0;
            bool rec = false;
            if (const json* c = at(*cd, {"0"}); c && unitToSI(str(at(*c, {"Units"})), fx, rec)) {
                st->scaleX = num(at(*c, {"Scale"}), 1) * fx;
                st->reciprocal = rec;
            }
            if (d.size() >= 3)
                if (const json* c = at(*cd, {"2"}); c && str(at(*c, {"Units"})).trimmed() == "s") st->frameTime = num(at(*c, {"Scale"}), 0);
        }
        const json& itags = entry.contains("ImageTags") ? entry["ImageTags"] : json::object();
        if (st->frameTime <= 0)
            if (const json* hl = at(itags, {"Acquisition", "Parameters", "High Level"})) st->frameTime = num(at(*hl, {"Exposure (s)"}), 0);
        if (!std::isfinite(st->frameTime)) st->frameTime = 0;
        st->properties = summary(itags);
        st->meta = std::make_shared<const json>(itags);
        st->name = str(at(entry, {"Name"}));
        if (const json* db = at(itags, {"DataBar"})) st->acquired = (str(at(*db, {"Acquisition Date"})) + " " + str(at(*db, {"Acquisition Time"}))).trimmed();
        if (!best || qint64(st->frames) * st->width * st->height > qint64(best->frames) * best->width * best->height) best = std::move(st);
    }
    if (!best && err) *err = "No image data in this file.";
    return best;
}

bool readStackFrame(const Stack& s, int k, std::vector<float>& out, QString* err) {
    QFile f(s.path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    if (k < 0 || k >= s.frames || s.width <= 0 || s.height <= 0) {
        if (err) *err = "Frame index out of range.";
        return false;
    }
    const qint64 n = qint64(s.width) * s.height;
    ArrayRef r;
    r.offset = s.offset + qint64(k) * n * typeSize(s.elemType);
    r.count = n;
    r.type = s.elemType;
    return readPixels(f, r, s.dataType, s.little, n, out, nullptr, err);
}

QImage readThumbnail(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    Parser P(f);
    json root;
    try {
        root = P.parse();
    } catch (...) {
        return {};
    }
    const json* list = at(root, {"ImageList"});
    if (!list) return {};
    for (auto it = list->begin(); it != list->end(); ++it) {
        if (num(at(it.value(), {"ImageData", "DataType"}), 0) != 23) continue;
        const json* dims = at(it.value(), {"ImageData", "Dimensions"});
        const int w = int(std::clamp<qint64>(inum(dims ? at(*dims, {"0"}) : nullptr, 0), 0, 1 << 20)), h = int(std::clamp<qint64>(inum(dims ? at(*dims, {"1"}) : nullptr, 0), 0, 1 << 20));
        auto ref = P.arrays.find("ImageList/" + it.key() + "/ImageData/Data");
        if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || ref == P.arrays.end() || !f.seek(ref->second.offset)) continue;
        QByteArray b = f.read(qint64(w) * h * 4);
        if (qint64(b.size()) != qint64(w) * h * 4) continue;
        QImage q(w, h, QImage::Format_RGB32);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const quint32 v = qFromLittleEndian<quint32>(b.constData() + 4 * (size_t(y) * w + x));
                q.setPixel(x, y, qRgb(int(v & 0xff), int((v >> 8) & 0xff), int((v >> 16) & 0xff)));
            }
        return q;
    }
    return {};
}

}  // namespace GatanDM
