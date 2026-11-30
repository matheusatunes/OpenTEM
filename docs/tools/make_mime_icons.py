#!/usr/bin/env python3
"""Document icons for the file types OpenTEM opens (.emd, .dm3, .dm4, 4D-STEM .blo).

A white page with a folded corner, the OpenTEM logo on it and a coloured band naming the format.
Writes resources/icons/mime/<name>-<size>.png for the hicolor sizes (small sizes drop the text) and <name>.svg
(the 256 px icon embedded) for scalable theme directories.
Usage: python3 tools/make_mime_icons.py   (run from the repository root)
"""
import base64
import io
import os
from PIL import Image, ImageDraw, ImageFilter, ImageFont

RC = "/usr/share/fonts/truetype/roboto/unhinted/"
LOGO = "resources/icons/opentem-512.png"
OUT = "resources/icons/mime"
TYPES = {  # icon name: (label, band colour top, band colour bottom)
    "opentem-emd": ("EMD", (46, 116, 230), (22, 72, 170)),
    "opentem-dm3": ("DM3", (240, 132, 40), (196, 88, 18)),
    "opentem-dm4": ("DM4", (28, 170, 140), (12, 120, 100)),
    "opentem-blo": ("4D", (150, 80, 225), (98, 44, 170)),
}
SIZES = [16, 22, 24, 32, 48, 64, 96, 128, 256, 512]
S = 1024  # master canvas


def gradient(w, h, c0, c1):
    g = Image.new("RGB", (1, h))
    for y in range(h):
        t = y / max(1, h - 1)
        g.putpixel((0, y), tuple(int(c0[i] + (c1[i] - c0[i]) * t) for i in range(3)))
    return g.resize((w, h))


def master(label, c0, c1, small):
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    # page geometry (portrait, centred), folded corner top-right
    pw, ph = int(S * 0.74), int(S * 0.92)
    x0, y0 = (S - pw) // 2, (S - ph) // 2
    x1, y1 = x0 + pw, y0 + ph
    fold = int(pw * 0.27)
    r = int(S * 0.045)
    page = [(x0, y0), (x1 - fold, y0), (x1, y0 + fold), (x1, y1), (x0, y1)]

    # soft shadow
    sh = Image.new("L", (S, S), 0)
    ImageDraw.Draw(sh).polygon([(x + 0, y + int(S * 0.012)) for x, y in page], fill=110)
    sh = sh.filter(ImageFilter.GaussianBlur(S * 0.014))
    img.paste((0, 0, 0, 255), (0, 0), sh)

    # page body (rounded bottom corners via mask)
    mask = Image.new("L", (S, S), 0)
    md = ImageDraw.Draw(mask)
    md.polygon(page, fill=255)
    corner = Image.new("L", (S, S), 0)
    ImageDraw.Draw(corner).rounded_rectangle([x0, y0 - r, x1, y1], radius=r, fill=255)
    mask = Image.composite(mask, Image.new("L", (S, S), 0), corner)
    body = gradient(S, S, (252, 252, 253), (232, 235, 240)).convert("RGBA")
    img.paste(body, (0, 0), mask)

    # coloured band at the bottom (holds the label)
    band_h = int(ph * (0.40 if small else 0.27))
    band = gradient(pw, band_h, c0, c1).convert("RGBA")
    bm = Image.new("L", (S, S), 0)
    ImageDraw.Draw(bm).rectangle([x0, y1 - band_h, x1, y1], fill=255)
    bm = Image.composite(bm, Image.new("L", (S, S), 0), mask)
    full = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    full.paste(band, (x0, y1 - band_h))
    img.paste(full, (0, 0), bm)

    # folded corner
    d = ImageDraw.Draw(img)
    d.polygon([(x1 - fold, y0), (x1 - fold, y0 + fold), (x1, y0 + fold)], fill=(205, 210, 220, 255))
    d.line([(x1 - fold, y0), (x1 - fold, y0 + fold), (x1, y0 + fold)], fill=(180, 186, 198, 255), width=max(2, S // 300))
    # thin outline so the page reads on light backgrounds
    d.line(page + [page[0]], fill=(170, 176, 188, 255), width=max(2, S // 340))

    # logo
    logo = Image.open(LOGO).convert("RGBA")
    ls = int(pw * (0.72 if small else 0.62))
    logo = logo.resize((ls, ls), Image.LANCZOS)
    area_top, area_bot = y0 + fold * 0.55, y1 - band_h
    ly = int(area_top + (area_bot - area_top - ls) / 2)
    if small:
        ly = int(y0 + (ph - band_h - ls) * 0.5 + fold * 0.15)
    img.alpha_composite(logo, (x0 + (pw - ls) // 2 - (int(pw * 0.03) if not small else 0), ly))

    if not small:
        f = ImageFont.truetype(RC + "RobotoCondensed-Bold.ttf", int(band_h * 0.66))
        cx, cy = x0 + pw // 2, y1 - band_h // 2
        d.text((cx, cy + int(S * 0.006)), label, font=f, fill=(0, 0, 0, 70), anchor="mm")
        d.text((cx, cy), label, font=f, fill=(255, 255, 255, 255), anchor="mm")
    return img


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, (label, c0, c1) in TYPES.items():
        big, small = master(label, c0, c1, False), master(label, c0, c1, True)
        for s in SIZES:
            src = small if s < 48 else big
            src.resize((s, s), Image.LANCZOS).save(f"{OUT}/{name}-{s}.png")
        # scalable variant for icon themes that only look in scalable dirs (the PNG embedded in an SVG)
        buf = io.BytesIO()
        big.resize((256, 256), Image.LANCZOS).save(buf, "PNG", optimize=True)
        b64 = base64.b64encode(buf.getvalue()).decode()
        with open(f"{OUT}/{name}.svg", "w") as fh:
            fh.write('<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" '
                     'width="256" height="256" viewBox="0 0 256 256">\n'
                     f' <image width="256" height="256" xlink:href="data:image/png;base64,{b64}"/>\n</svg>\n')
    print("wrote", OUT)


if __name__ == "__main__":
    main()
