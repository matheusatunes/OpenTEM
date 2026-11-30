#pragma once
// Consistent, compact display labels for crystal phases: phase symbol + formula with subscripts,
// e.g. "η MgZn₂", "η′ Mg₄Zn₁₁Al", "T Mg₃₂(Al,Zn)₄₉ – Zn-rich", "Al", and pretty space groups ("P6₃/mmc").
// Labels come from the phase packs when the CIF belongs to one (they carry the metallurgical names),
// otherwise from the CIF formula.
#include "core/Crystal.h"
#include <QString>

namespace PhaseLabel {
// Digits in formula words become subscripts ("MgZn2" → "MgZn₂"); names such as "T1", "U1", "L1₂" are left alone.
QString subscriptFormulas(const QString& text);
// A pack label without remarks in parentheses ("Al (fcc matrix)" → "Al"), with subscripts.
QString clean(const QString& packLabel);
// From the CIF: integer formula ("Mg1 Zn2" → "MgZn₂"), else the reduced formula or the short chemical name.
QString fromCrystal(const Cryst::Crystal& c);
// Best label for a phase: pack label (by library key or CIF file name), else fromCrystal.
QString forPhase(const Cryst::Crystal& c, const QString& key);
// "P 63/m m c" → "P6₃/mmc", "F m -3 m" → "Fm-3m".
QString spaceGroup(const QString& hm);
// Second line for lists: space group · cell · source.
QString subtitle(const Cryst::Crystal& c, const QString& source);
}  // namespace PhaseLabel
