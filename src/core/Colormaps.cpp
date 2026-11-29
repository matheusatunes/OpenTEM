#include "Colormaps.h"
#include "Colormaps.inc"

namespace Colormaps {

static constexpr int kCount = int(sizeof(kColormaps) / sizeof(kColormaps[0]));

QStringList names() {
    QStringList l;
    for (int i = 0; i < kCount; ++i) l << QString::fromLatin1(kColormaps[i].name);
    return l;
}

const unsigned char* table(int index) {
    if (index < 0 || index >= kCount) index = 0;
    return kColormaps[index].rgb;
}

int indexOf(const QString& name) {
    for (int i = 0; i < kCount; ++i)
        if (name == QLatin1String(kColormaps[i].name)) return i;
    return 0;
}

QImage preview(int index, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    const unsigned char* t = table(index);
    for (int x = 0; x < w; ++x) {
        int i = x * 255 / std::max(1, w - 1);
        QRgb c = qRgb(t[3 * i], t[3 * i + 1], t[3 * i + 2]);
        for (int y = 0; y < h; ++y) img.setPixel(x, y, c);
    }
    return img;
}

}  // namespace Colormaps
