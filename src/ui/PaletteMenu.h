#pragma once
// Palette picker menus shared by the EDX and 4D-STEM workspaces: one submenu per collection
// (long collections such as the 100 Japanese colour-harmony themes in groups of ten), each palette
// shown as a swatch strip with its name.
#include "core/Palettes.h"
#include <QMenu>
#include <functional>

namespace PaletteMenu {
// Adds the collection submenus to m; apply(key) is called with the chosen palette's key.
void fill(QMenu& m, const QList<Palettes::Palette>& all, const QString& current, const std::function<void(const QString&)>& apply);
}  // namespace PaletteMenu
