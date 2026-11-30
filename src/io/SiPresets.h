#pragma once
// Named EDX spectrum-image settings ("EDX settings" in Velox): element list + lines, colours /
// palette, colour-mix membership, map quantity, pre-filter, profile width and the quantification
// model — reusable on any SI dataset. One JSON file per preset in <AppData>/si_presets/ (shareable).
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace SiPresets {
QString dir();
QStringList names();  // sorted
bool exists(const QString& name);
QJsonObject load(const QString& name);
bool save(const QString& name, QJsonObject o, QString* err = nullptr);
bool remove(const QString& name);
bool rename(const QString& from, const QString& to, QString* err = nullptr);
bool exportTo(const QString& name, const QString& path, QString* err = nullptr);
QString importFrom(const QString& path, QString* err = nullptr);  // returns the preset name ("" on failure)
QString summary(const QJsonObject& o);                              // one-paragraph description (HTML)
}  // namespace SiPresets
