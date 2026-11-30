#pragma once
#include <QStringList>
#include <QImage>

namespace Colormaps {
QStringList names();
// 256 RGB triplets (768 bytes) for the colormap with the given index.
const unsigned char* table(int index);
int indexOf(const QString& name);
// A small horizontal preview strip.
QImage preview(int index, int w = 96, int h = 12);
}
