#include "SiPresets.h"
#include "core/EdsQuant.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

namespace SiPresets {

namespace {
QString fileFor(const QString& name) {
    QString f = name;
    f.replace(QRegularExpression("[^A-Za-z0-9 ._()+-]+"), "_");
    return dir() + "/" + f.trimmed() + ".json";
}
}  // namespace

QString dir() {
    const QString d = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/si_presets";
    QDir().mkpath(d);
    return d;
}

QStringList names() {
    QStringList out;
    for (const QFileInfo& fi : QDir(dir()).entryInfoList({"*.json"}, QDir::Files)) {
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        out << o.value("name").toString(fi.completeBaseName());
    }
    out.sort(Qt::CaseInsensitive);
    return out;
}

bool exists(const QString& name) { return names().contains(name); }

QJsonObject load(const QString& name) {
    for (const QFileInfo& fi : QDir(dir()).entryInfoList({"*.json"}, QDir::Files)) {
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        if (o.value("name").toString(fi.completeBaseName()) == name) return o;
    }
    return {};
}

bool save(const QString& name, QJsonObject o, QString* err) {
    o["name"] = name;
    o["format"] = "OpenTEM SI preset";
    o["version"] = 1;
    if (!o.contains("created")) o["created"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    o["modified"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    if (exists(name)) remove(name);  // same name: replace (file name may differ)
    QSaveFile f(fileFor(name));
    if (!f.open(QIODevice::WriteOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    f.write(QJsonDocument(o).toJson());
    if (!f.commit()) {
        if (err) *err = f.errorString();
        return false;
    }
    return true;
}

bool remove(const QString& name) {
    for (const QFileInfo& fi : QDir(dir()).entryInfoList({"*.json"}, QDir::Files)) {
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        if (o.value("name").toString(fi.completeBaseName()) == name) return QFile::remove(fi.absoluteFilePath());
    }
    return false;
}

bool rename(const QString& from, const QString& to, QString* err) {
    if (to.trimmed().isEmpty() || exists(to)) {
        if (err) *err = "A preset with that name already exists.";
        return false;
    }
    QJsonObject o = load(from);
    if (o.isEmpty()) return false;
    remove(from);
    return save(to.trimmed(), o, err);
}

bool exportTo(const QString& name, const QString& path, QString* err) {
    const QJsonObject o = load(name);
    QSaveFile f(path);
    if (o.isEmpty() || !f.open(QIODevice::WriteOnly)) {
        if (err) *err = o.isEmpty() ? "Preset not found." : f.errorString();
        return false;
    }
    f.write(QJsonDocument(o).toJson());
    return f.commit();
}

QString importFrom(const QString& path, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = f.errorString();
        return {};
    }
    QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (!o.contains("elements")) {
        if (err) *err = "Not an OpenTEM SI preset.";
        return {};
    }
    QString name = o.value("name").toString(QFileInfo(path).completeBaseName());
    const QString base = name;
    for (int k = 2; exists(name); ++k) name = QString("%1 (%2)").arg(base).arg(k);
    return save(name, o, err) ? name : QString();
}

QString summary(const QJsonObject& o) {
    QStringList els;
    for (const QJsonValue& v : o["elements"].toArray()) {
        const QJsonObject e = v.toObject();
        els << QString("<span style='color:%1'>■</span> %2 %3").arg(e["color"].toString("#ffffff"), e["symbol"].toString(), e["line"].toString());
    }
    const QJsonObject q = o["quant"].toObject();
    const QStringList modes{"Counts", "Net", "wt%", "at%"};
    QStringList parts;
    parts << "<b>Elements:</b> " + (els.isEmpty() ? QString("none") : els.join(" &nbsp;"));
    parts << "<b>Maps:</b> " + modes.value(o["mode"].toInt()) + QString(", pre-filter σ %1 px").arg(o["prefilter"].toDouble(1.0)) +
                 (o["palette"].toString().isEmpty() ? QString() : ", palette " + o["palette"].toString().section(" / ", -1));
    parts << QString("<b>Quantification:</b> %1%2, %3, %4%5%6")
                 .arg(EdsQuant::bgModelNames().value(q["bgModel"].toInt()))
                 .arg(q["bgModel"].toInt() == 0 ? QString(" (order %1)").arg(q["bgOrder"].toInt(2)) : QString())
                 .arg(q["fit"].toBool() ? QString("spectrum fit") : QString("windows %1×FWHM").arg(q["window"].toDouble(1.2)))
                 .arg(EdsQuant::xsModelNames().value(q["xsModel"].toInt()))
                 .arg(q["absorption"].toBool() ? QString(", absorption %1 nm").arg(q["thicknessNm"].toDouble()) : QString())
                 .arg(q["postFilter"].toBool() ? QString(", map post-filter") : QString());
    if (o.contains("modified")) parts << "<span style='color:#8a98ad'>Saved " + o["modified"].toString().replace('T', ' ').left(16) + "</span>";
    return parts.join("<br>");
}

}  // namespace SiPresets
