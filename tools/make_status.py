# Vertical 1080×1920 "status" banner (WhatsApp / Instagram story) for OpenTEM.
#   python3 tools/make_status.py out.png
# Uses the manual's screenshots (docs/manual/fig) and the X-MAT logo (resources/icons/xmat-360.png).
import os
import sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
FIG = os.path.join(ROOT, "docs", "manual", "fig")
F = "/usr/share/fonts/opentype/inter/"
RC = "/usr/share/fonts/truetype/roboto/unhinted/"
def font(p, s): return ImageFont.truetype(p, s)
W, H = 1080, 1920
ORANGE, ORANGE_LT, INK, DIM = (240, 116, 48), (255, 168, 110), (244, 240, 235), (178, 171, 163)

bg = Image.new("RGB", (W, H))
d = ImageDraw.Draw(bg)
for y in range(H):  # graphite gradient
    t = y / H
    d.line([(0, y), (W, y)], fill=(int(36 - 24 * t), int(34 - 23 * t), int(37 - 24 * t)))
glow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
gd = ImageDraw.Draw(glow)
gd.ellipse([300, 700, 1500, 1700], fill=(226, 96, 30, 70))
gd.ellipse([-500, -300, 600, 700], fill=(242, 166, 90, 35))
bg = Image.alpha_composite(bg.convert("RGBA"), glow.filter(ImageFilter.GaussianBlur(170)))
d = ImageDraw.Draw(bg)

def centred(y, text, f, fill):
    d.text((W // 2, y), text, font=f, fill=fill, anchor="ma")

def card(path, width, rot, cx, cy, outline):
    im = Image.open(path).convert("RGBA")
    im = im.resize((width, int(im.height * width / im.width)), Image.LANCZOS)
    m = Image.new("L", im.size, 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, im.width - 1, im.height - 1], 16, fill=255)
    fr = Image.new("RGBA", (im.width + 6, im.height + 6), (0, 0, 0, 0))
    ImageDraw.Draw(fr).rounded_rectangle([0, 0, im.width + 5, im.height + 5], 19, fill=outline)
    fr.paste(im, (3, 3), m)
    fr = fr.rotate(rot, resample=Image.BICUBIC, expand=True)
    sh = Image.new("RGBA", (fr.width + 140, fr.height + 140), (0, 0, 0, 0))
    sh.paste((0, 0, 0, 190), (70, 85), fr.split()[3])
    sh = sh.filter(ImageFilter.GaussianBlur(26))
    bg.alpha_composite(sh, (cx - sh.width // 2, cy - sh.height // 2 + 10))
    bg.alpha_composite(fr, (cx - fr.width // 2, cy - fr.height // 2))

# top: icon + name (safe area starts ~170 px: the status bar covers the top)
icon = Image.open(os.path.join(ROOT, "resources", "icons", "opentem-256.png")).convert("RGBA").resize((150, 150), Image.LANCZOS)
bg.alpha_composite(icon, (W // 2 - 75, 170))
d = ImageDraw.Draw(bg)
centred(338, "OpenTEM", font(F + "Inter-Black.otf", 116), INK)
centred(482, "Fast, open analysis of", font(F + "Inter-Bold.otf", 50), INK)
centred(542, "electron-microscopy data", font(F + "Inter-Bold.otf", 50), ORANGE)

# screenshots
card(os.path.join(FIG, "fourd_thronsen.png"), 500, -5, 300, 830, ORANGE_LT + (255,))
card(os.path.join(FIG, "pt_bubbles.png"), 500, 5, 780, 850, (242, 166, 90, 255))
card(os.path.join(FIG, "edx.png"), 860, 0, W // 2, 1040, ORANGE + (255,))
d = ImageDraw.Draw(bg)

# features
y = 1318
fb = font(RC + "RobotoCondensed-Medium.ttf", 38)
for f in ["TEM · STEM · EDX · DPC · SAED · in situ · 4D-STEM",
          "Bubbles, voids, precipitates & grains (ASTM E112)",
          "Velox .emd · Gatan .dm3/.dm4 · .blo · .mib · ARINA"]:
    tw = d.textlength(f, font=fb)
    x0 = (W - tw) // 2
    d.ellipse([x0 - 30, y + 15, x0 - 14, y + 31], fill=ORANGE)
    d.text((x0, y), f, font=fb, fill=INK)
    y += 54

# badges
fbad = font(F + "Inter-Bold.otf", 32)
pills = [("FREE & OPEN SOURCE", ORANGE, (255, 255, 255)), ("GPL v3", (44, 43, 46), ORANGE_LT), ("Linux · macOS", (44, 43, 46), INK)]
widths = [d.textlength(t, font=fbad) + 44 for t, _, _ in pills]
x = (W - (sum(widths) + 16 * (len(pills) - 1))) // 2
for (t, c, tc), w in zip(pills, widths):
    d.rounded_rectangle([x, 1500, x + w, 1556], 28, fill=c)
    d.text((x + w / 2, 1528), t, font=fbad, fill=tc, anchor="mm")
    x += w + 16
centred(1582, "Coming soon on GitHub & Zenodo", font(F + "Inter-Regular.otf", 30), DIM)

# authors + X-MAT (bottom safe area ends ~1750 px: the reply bar covers the bottom)
logo = Image.open(os.path.join(ROOT, "resources", "icons", "xmat-360.png")).convert("RGBA")
logo = logo.resize((int(logo.width * 120 / logo.height), 120), Image.LANCZOS)
bg.alpha_composite(logo, (90, 1640))
d = ImageDraw.Draw(bg)
d.text((236, 1652), "Matheus A. Tunes · Martin Hasenburger", font=font(RC + "RobotoCondensed-Medium.ttf", 33), fill=INK)
d.text((236, 1694), "with Claude Opus 5.5 (Anthropic)", font=font(RC + "RobotoCondensed-Regular.ttf", 29), fill=DIM)
d.text((236, 1730), "[X-MAT]  [x-mat.unileoben.ac.at]", font=font(RC + "RobotoCondensed-Bold.ttf", 30), fill=ORANGE)

out = sys.argv[1] if len(sys.argv) > 1 else "opentem-status.png"
bg.convert("RGB").save(out, optimize=True)
print(out)
