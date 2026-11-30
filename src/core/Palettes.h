#pragma once
// Colour palettes for element maps (EDX colour mix).
//
// Built-in: scientific sets (colour-blind safe, Tableau, ColorBrewer …) and palettes inspired by
// artists (my own colour picks, no artwork reproduced). More palettes are loaded from JSON files
// in <AppData>/palettes/*.json, e.g. the Japanese Color Harmony Dictionary themes extracted
// from the user's copy of the book (personal data, not shipped with OpenTEM):
//
//   {"collection": "My palettes", "palettes": [
//       {"name": "Lab default", "description": "…", "colors": ["#ff2828", "#28e63c", …]} ]}
#include <QColor>
#include <QList>
#include <QMap>
#include <QString>

namespace Palettes {

struct Palette {
    QString collection;   // menu group, e.g. "Art-inspired"
    QString name;         // e.g. "Warhol — Marilyn pop"
    QString description;  // tooltip
    QList<QColor> colors;
    QMap<int, QColor> byElement;  // optional: a fixed colour per element (atomic number), e.g. Jmol/CPK
    QString key() const { return collection + " / " + name; }
};

QList<Palette> all();          // built-in + user files (cached; reload() re-reads the files)
void reload();
QString userDir();             // <AppData>/palettes
const Palette* find(const QString& key);

// n colours for element maps on a black background: the most distinct colours of the palette
// that are bright enough; dark ones are lightened (keeping their hue) rather than dropped.
QList<QColor> pickForMaps(const Palette& p, int n);
// The same lifting for a single colour (used for per-element palettes).
QColor visibleOnBlack(QColor c);

}  // namespace Palettes
