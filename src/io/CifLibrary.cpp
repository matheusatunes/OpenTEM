#include "CifLibrary.h"
#include "core/Xray.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <cmath>

namespace {

// "Fe2 O3", "O3Fe2", "Fe0.924O", "O1 Zn1" → {Fe:2, O:3}; empty map if not a formula
QMap<QString, double> parseFormula(QString s) {
    QMap<QString, double> m;
    s.remove(QRegularExpression("[\\s'\"()\\-]"));
    static const QRegularExpression tok("([A-Z][a-z]?)(\\d*\\.?\\d*)");
    int pos = 0;
    auto it = tok.globalMatch(s);
    while (it.hasNext()) {
        auto t = it.next();
        if (t.capturedStart() != pos || Xray::zOf(t.captured(1)) == 0) return {};
        pos = t.capturedEnd();
        m[t.captured(1)] += t.captured(2).isEmpty() ? 1.0 : t.captured(2).toDouble();
    }
    if (pos != s.size()) return {};
    return m;
}

// same composition up to a common factor (TiB2 ≡ Ti2B4), 1 % tolerance
bool sameComposition(const QMap<QString, double>& a, const QMap<QString, double>& b) {
    if (a.isEmpty() || a.keys() != b.keys()) return false;
    const double k = b.first() / a.first();
    for (auto it = a.begin(); it != a.end(); ++it)
        if (std::fabs(b.value(it.key()) - k * it.value()) > 0.01 * k * it.value() + 1e-9) return false;
    return true;
}

QString safeName(QString s) {
    s.replace(QRegularExpression("[^A-Za-z0-9._-]+"), "_");
    return s.left(40);
}

}  // namespace

QString CifLibrary::Entry::cell() const {
    auto f = [](double v) { return QString::number(v, 'f', v < 10 ? 4 : 3); };
    const bool ab = std::fabs(a - b) < 1e-4, bc = std::fabs(b - c) < 1e-4;
    const bool right = std::fabs(alpha - 90) < 1e-3 && std::fabs(beta - 90) < 1e-3 && std::fabs(gamma - 90) < 1e-3;
    if (right && ab && bc) return "a=" + f(a) + " Å";
    if (ab && std::fabs(gamma - 120) < 1e-3) return "a=" + f(a) + " c=" + f(c) + " Å (hex)";
    if (right && ab) return "a=" + f(a) + " c=" + f(c) + " Å";
    if (right) return "a=" + f(a) + " b=" + f(b) + " c=" + f(c) + " Å";
    return QString("a=%1 b=%2 c=%3 Å  %4/%5/%6°").arg(f(a), f(b), f(c)).arg(alpha, 0, 'f', 1).arg(beta, 0, 'f', 1).arg(gamma, 0, 'f', 1);
}

CifLibrary& CifLibrary::instance() {
    static CifLibrary lib;
    return lib;
}

CifLibrary::CifLibrary() {
    m_dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/cif";
    QDir().mkpath(m_dir);
    loadIndex();
}

void CifLibrary::loadIndex() {
    m_entries.clear();
    QFile f(m_dir + "/library.json");
    if (!f.open(QIODevice::ReadOnly)) return;
    for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).array()) {
        const QJsonObject o = v.toObject();
        Entry e;
        e.key = o["key"].toString();
        if (e.key.isEmpty() || !QFile::exists(m_dir + "/" + e.key + ".cif")) continue;
        e.source = o["source"].toString();
        e.origin = o["origin"].toString();
        e.name = o["name"].toString();
        e.formula = o["formula"].toString();
        e.spaceGroup = o["spaceGroup"].toString();
        e.a = o["a"].toDouble();
        e.b = o["b"].toDouble();
        e.c = o["c"].toDouble();
        e.alpha = o["alpha"].toDouble(90);
        e.beta = o["beta"].toDouble(90);
        e.gamma = o["gamma"].toDouble(90);
        e.added = QDateTime::fromString(o["added"].toString(), Qt::ISODate);
        e.lastUsed = QDateTime::fromString(o["lastUsed"].toString(), Qt::ISODate);
        e.uses = o["uses"].toInt();
        for (const QJsonValue& t : o["tags"].toArray()) e.tags << t.toString();
        m_entries << e;
    }
    sort();
}

void CifLibrary::saveIndex() {
    QJsonArray arr;
    for (const Entry& e : m_entries)
        arr.append(QJsonObject{{"key", e.key}, {"source", e.source}, {"origin", e.origin}, {"name", e.name}, {"formula", e.formula},
                               {"spaceGroup", e.spaceGroup}, {"a", e.a}, {"b", e.b}, {"c", e.c}, {"alpha", e.alpha}, {"beta", e.beta},
                               {"gamma", e.gamma}, {"added", e.added.toString(Qt::ISODate)}, {"lastUsed", e.lastUsed.toString(Qt::ISODate)},
                               {"uses", e.uses}, {"tags", QJsonArray::fromStringList(e.tags)}});
    QSaveFile f(m_dir + "/library.json");  // atomic: never leaves a half-written index
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(arr).toJson());
        f.commit();
    }
}

void CifLibrary::sort() {
    std::stable_sort(m_entries.begin(), m_entries.end(), [](const Entry& x, const Entry& y) {
        const QDateTime a = x.lastUsed.isValid() ? x.lastUsed : x.added, b = y.lastUsed.isValid() ? y.lastUsed : y.added;
        return a > b;
    });
}

void CifLibrary::rescan() {
    m_scanned = true;
    bool changed = false;
    const auto files = QDir(m_dir).entryInfoList({"*.cif", "*.CIF"}, QDir::Files);
    for (const QFileInfo& fi : files) {
        const QString key = fi.completeBaseName();
        if (find(key)) continue;
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        QString err;
        auto c = Cryst::parseCif(QString::fromUtf8(f.readAll()), &err);
        if (!c) continue;
        Entry e;
        e.key = key;
        e.source = key.startsWith("COD_") ? "COD " + key.mid(4) : fi.fileName();
        e.name = c->name;
        e.formula = c->formula;
        e.spaceGroup = c->spaceGroup;
        e.a = c->a; e.b = c->b; e.c = c->c;
        e.alpha = c->alpha; e.beta = c->beta; e.gamma = c->gamma;
        e.added = fi.lastModified();
        m_entries << e;
        changed = true;
    }
    if (changed) {
        sort();
        saveIndex();
    }
}

const QList<CifLibrary::Entry>& CifLibrary::entries() {
    if (!m_scanned) rescan();
    return m_entries;
}

const CifLibrary::Entry* CifLibrary::find(const QString& key) {
    for (const Entry& e : m_entries)
        if (e.key == key) return &e;
    return nullptr;
}

QString CifLibrary::store(const QByteArray& cif, const Cryst::Crystal& c, const QString& source, const QString& origin, const QString& preferredKey) {
    if (!m_scanned) rescan();
    const QString hash = QCryptographicHash::hash(cif, QCryptographicHash::Sha1).toHex().left(8);
    // already stored (same content)?
    for (const Entry& e : m_entries) {
        QFile f(m_dir + "/" + e.key + ".cif");
        if (f.size() == cif.size() && f.open(QIODevice::ReadOnly) && f.readAll() == cif) return e.key;
    }
    QString key = preferredKey.isEmpty() ? safeName(QFileInfo(source).completeBaseName()) + "_" + hash : preferredKey;
    if (find(key)) key += "_" + hash;
    QSaveFile f(m_dir + "/" + key + ".cif");
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(cif);
    if (!f.commit()) return {};
    Entry e;
    e.key = key;
    e.source = source;
    e.origin = origin;
    e.name = c.name;
    e.formula = c.formula;
    e.spaceGroup = c.spaceGroup;
    e.a = c.a; e.b = c.b; e.c = c.c;
    e.alpha = c.alpha; e.beta = c.beta; e.gamma = c.gamma;
    e.added = QDateTime::currentDateTime();
    m_entries.prepend(e);
    saveIndex();
    return key;
}

std::optional<Cryst::Crystal> CifLibrary::load(const QString& key, QString* err) {
    QFile f(m_dir + "/" + key + ".cif");
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = "Not in the library: " + key;
        return std::nullopt;
    }
    auto c = Cryst::parseCif(QString::fromUtf8(f.readAll()), err);
    if (c) {
        const Entry* e = find(key);
        c->source = e ? e->source : key;
        if (e && !e->name.isEmpty()) c->name = e->name;  // e.g. the label given by a phase pack
    }
    return c;
}

void CifLibrary::touch(const QString& key) {
    for (Entry& e : m_entries)
        if (e.key == key) {
            e.lastUsed = QDateTime::currentDateTime();
            ++e.uses;
        }
    sort();
    saveIndex();
}

bool CifLibrary::remove(const QString& key) {
    for (int i = 0; i < m_entries.size(); ++i)
        if (m_entries[i].key == key) {
            QFile::remove(m_dir + "/" + key + ".cif");
            m_entries.removeAt(i);
            saveIndex();
            return true;
        }
    return false;
}

QList<CifLibrary::Entry> CifLibrary::search(const QString& query) {
    const QList<Entry>& all = entries();
    const QString q = query.trimmed();
    if (q.isEmpty()) return all;
    const QStringList toks = q.split(QRegularExpression("[\\s,;]+"), Qt::SkipEmptyParts);
    // element list ("Ti B"): entries containing all of them
    bool elements = toks.size() > 1;
    for (const QString& t : toks) elements &= t.size() <= 2 && t[0].isUpper() && Xray::zOf(t) > 0;
    const auto qf = toks.size() == 1 ? parseFormula(q) : QMap<QString, double>{};
    QList<Entry> out;
    for (const Entry& e : all) {
        const auto ef = parseFormula(e.formula);
        bool hit = false;
        if (elements) {
            hit = !ef.isEmpty();
            for (const QString& t : toks) hit &= ef.contains(t);
        } else if (!qf.isEmpty() && sameComposition(qf, ef)) {
            hit = true;
        } else {
            QString hay = (e.name + " " + e.formula + " " + e.spaceGroup + " " + e.source + " " + e.key + " " + e.tags.join(' ')).toLower();
            hay += " " + QString(e.spaceGroup).remove(' ').toLower();  // "F m -3 m" also as "fm-3m"
            hit = true;
            for (const QString& t : toks) hit &= hay.contains(t.toLower());
        }
        if (hit) out << e;
    }
    return out;
}

void CifLibrary::addTag(const QString& key, const QString& tag) {
    for (Entry& e : m_entries)
        if (e.key == key && !e.tags.contains(tag)) e.tags << tag;
    saveIndex();
}

QList<CifLibrary::Pack> CifLibrary::packs() {
    entries();
    QList<Pack> out;
    auto parse = [&](const QByteArray& json, const QString& id, bool builtin) {
        const QJsonObject o = QJsonDocument::fromJson(json).object();
        if (o.isEmpty()) return;
        Pack p;
        p.id = id;
        p.builtin = builtin;
        p.name = o["name"].toString(id);
        p.description = o["description"].toString();
        for (const QJsonValue& v : o["phases"].toArray()) {
            const QJsonObject q = v.toObject();
            PackPhase ph;
            ph.cod = q["cod"].toString();
            ph.key = q["key"].toString(ph.cod.isEmpty() ? QString() : keyForCod(ph.cod));
            ph.label = q["label"].toString();
            ph.group = q["group"].toString();
            ph.file = q["file"].toString();
            ph.source = q["source"].toString();
            if (ph.key.isEmpty() && !ph.file.isEmpty()) ph.key = "BV_" + QFileInfo(ph.file).completeBaseName();
            if (find(ph.key)) ++p.installed;
            p.phases << ph;
        }
        out << p;
    };
    for (const QString& d : QDir(":/packs").entryList(QDir::Dirs)) {
        QFile f(":/packs/" + d + "/pack.json");
        if (f.open(QIODevice::ReadOnly)) parse(f.readAll(), d, true);
    }
    QDir ud(m_dir + "/packs");
    for (const QFileInfo& fi : ud.entryInfoList({"*.json"}, QDir::Files)) {
        QFile f(fi.absoluteFilePath());
        if (f.open(QIODevice::ReadOnly)) parse(f.readAll(), fi.fileName(), false);
    }
    return out;
}

QStringList CifLibrary::installPack(const Pack& p, QStringList* missing) {
    QStringList keys;
    for (const PackPhase& ph : p.phases) {
        if (find(ph.key)) {
            addTag(ph.key, p.name);
            keys << ph.key;
            continue;
        }
        QFile f(":/packs/" + p.id + "/" + (ph.file.isEmpty() ? ph.cod + ".cif" : ph.file));  // built-in packs ship their CIFs
        if (!p.builtin || !f.open(QIODevice::ReadOnly)) {
            if (missing) *missing << (ph.label.isEmpty() ? ph.key : ph.label);
            continue;
        }
        const QByteArray data = f.readAll();
        QString err;
        auto c = Cryst::parseCif(QString::fromUtf8(data), &err);
        if (!c) {
            if (missing) *missing << ph.label + " (" + err + ")";
            continue;
        }
        if (!ph.label.isEmpty()) c->name = ph.label;
        const QString k = store(data, *c, ph.source.isEmpty() ? "COD " + ph.cod : ph.source, QString(), ph.key);
        if (k.isEmpty()) continue;
        for (Entry& e : m_entries)
            if (e.key == k && !ph.label.isEmpty()) e.name = ph.label;  // also when the CIF was already stored under another key
        addTag(k, p.name);
        keys << k;
    }
    return keys;
}

bool CifLibrary::savePack(const QString& name, const QString& description, const QList<PackPhase>& phases, QString* err) {
    QDir().mkpath(m_dir + "/packs");
    QJsonArray arr;
    for (const PackPhase& ph : phases) {
        QJsonObject q{{"key", ph.key}, {"label", ph.label}};
        if (!ph.cod.isEmpty()) q["cod"] = ph.cod;
        if (!ph.group.isEmpty()) q["group"] = ph.group;
        arr.append(q);
        addTag(ph.key, name);
    }
    QSaveFile f(m_dir + "/packs/" + safeName(name) + ".json");
    if (!f.open(QIODevice::WriteOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    f.write(QJsonDocument(QJsonObject{{"name", name}, {"description", description}, {"version", 1}, {"phases", arr}}).toJson());
    return f.commit();
}

bool CifLibrary::deletePack(const Pack& p) {
    if (p.builtin) return false;
    return QFile::remove(m_dir + "/packs/" + p.id);
}
