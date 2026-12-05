# Share banner for OpenTEM (1920×1080 PNG).
import os
import sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter
W, H = 1920, 1080
F = "/usr/share/fonts/opentype/inter/"
RC = "/usr/share/fonts/truetype/roboto/unhinted/"
def font(p, s): return ImageFont.truetype(p, s)
icon_p, logo_p, shot_p, out_p = sys.argv[1:5]
saed_p = sys.argv[5] if len(sys.argv) > 5 and sys.argv[5] else None  # optional labelled SAED inset

bg = Image.new("RGB", (W, H))
d = ImageDraw.Draw(bg)
for y in range(H):  # vertical gradient graphite -> near black
    t = y / H
    d.line([(0, y), (W, y)], fill=(int(34 - 22 * t), int(33 - 22 * t), int(35 - 22 * t)))
glow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
gd = ImageDraw.Draw(glow)
gd.ellipse([980, 60, 2100, 1100], fill=(226, 96, 30, 55))
gd.ellipse([-300, 600, 700, 1500], fill=(242, 166, 90, 30))
glow = glow.filter(ImageFilter.GaussianBlur(160))
bg = Image.alpha_composite(bg.convert("RGBA"), glow)
d = ImageDraw.Draw(bg)

# app screenshot, framed, right side
shot = Image.open(shot_p).convert("RGBA")
sw = 840
shot = shot.resize((sw, int(shot.height * sw / shot.width)), Image.LANCZOS)
mask = Image.new("L", shot.size, 0)
ImageDraw.Draw(mask).rounded_rectangle([0, 0, shot.width - 1, shot.height - 1], 18, fill=255)
shadow = Image.new("RGBA", (shot.width + 120, shot.height + 120), (0, 0, 0, 0))
ImageDraw.Draw(shadow).rounded_rectangle([60, 70, shot.width + 60, shot.height + 70], 22, fill=(0, 0, 0, 170))
shadow = shadow.filter(ImageFilter.GaussianBlur(28))
sx, sy = 1010, 330
if shot.getextrema()[3][0] < 255:  # transparency = a ready-made mosaic (tools/make_banner_mosaic.py): no frame
    bg.alpha_composite(shot, (sx, sy))
else:
    bg.alpha_composite(shadow, (sx - 60, sy - 60))
    bg.paste(shot, (sx, sy), mask)
    d.rounded_rectangle([sx - 1, sy - 1, sx + shot.width, sy + shot.height], 18, outline=(226, 96, 30, 180), width=2)
# what the screenshot shows (optional 6th argument: caption; '|' starts a second, dimmer line)
if len(sys.argv) > 6:
    cap = sys.argv[6].split("|")
    d.text((sx + 4, sy + shot.height + 16), cap[0], font=font(RC + "RobotoCondensed-Medium.ttf", 23), fill=(222, 216, 208))
    if len(cap) > 1:
        d.text((sx + 4, sy + shot.height + 46), cap[1], font=font(F + "Inter-Regular.otf", 17), fill=(150, 144, 136))

# labelled SAED pattern (real OpenTEM render) as an inset card over the screenshot
if saed_p:
    cs = 220
    card = Image.open(saed_p).convert("RGBA").resize((cs, cs), Image.LANCZOS)
    cm = Image.new("L", (cs, cs), 0)
    ImageDraw.Draw(cm).rounded_rectangle([0, 0, cs - 1, cs - 1], 16, fill=255)
    cx, cy = 1630, 92
    sh2 = Image.new("RGBA", (cs + 120, cs + 120), (0, 0, 0, 0))
    ImageDraw.Draw(sh2).rounded_rectangle([60, 72, cs + 60, cs + 72], 20, fill=(0, 0, 0, 200))
    sh2 = sh2.filter(ImageFilter.GaussianBlur(24))
    bg.alpha_composite(sh2, (cx - 60, cy - 60))
    bg.paste(card, (cx, cy), cm)
    d.rounded_rectangle([cx - 1, cy - 1, cx + cs, cy + cs], 16, outline=(255, 204, 51, 200), width=2)
    # status pill like the app's indexing light
    pf = font(RC + "RobotoCondensed-Bold.ttf", 22)
    txt = "Indexed — Al [0 1 1]"
    pw = int(d.textlength(txt, font=pf)) + 64
    px0, py0 = cx + cs - pw - 10, cy - 22
    gl = Image.new("RGBA", (pw + 80, 120), (0, 0, 0, 0))
    ImageDraw.Draw(gl).ellipse([20, 30, 90, 90], fill=(57, 224, 138, 150))
    gl = gl.filter(ImageFilter.GaussianBlur(14))
    d.rounded_rectangle([px0, py0, px0 + pw, py0 + 44], 22, fill=(24, 32, 42), outline=(57, 224, 138), width=2)
    bg.alpha_composite(gl, (px0 - 33, py0 - 38))
    d = ImageDraw.Draw(bg)
    d.ellipse([px0 + 14, py0 + 12, px0 + 34, py0 + 32], fill=(57, 224, 138), outline=(20, 90, 55))
    d.ellipse([px0 + 18, py0 + 15, px0 + 26, py0 + 21], fill=(200, 255, 225))
    d.text((px0 + 44, py0 + 22), txt, font=pf, fill=(120, 240, 170), anchor="lm")

# icon + title
icon = Image.open(icon_p).convert("RGBA").resize((200, 200), Image.LANCZOS)
bg.alpha_composite(icon, (90, 90))
d.text((316, 108), "OpenTEM", font=font(F + "Inter-Black.otf", 92), fill=(244, 240, 235))
# version pill after the title (from CMakeLists.txt, or BANNER_VERSION)
import re
_cm = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "CMakeLists.txt")).read()
ver = os.environ.get("BANNER_VERSION") or re.search(r"project\(OpenTEM VERSION ([0-9.]+)", _cm).group(1)
tx1 = 316 + d.textlength("OpenTEM", font=font(F + "Inter-Black.otf", 92)) + 26
vf = font(F + "Inter-Bold.otf", 34)
vt = "v" + ver
vw = d.textlength(vt, font=vf) + 40
d.rounded_rectangle([tx1, 140, tx1 + vw, 194], 27, fill=(178, 71, 15))
d.text((tx1 + vw / 2, 167), vt, font=vf, fill=(255, 255, 255), anchor="mm")
d.text((322, 222), "Open-source TEM · STEM · 4D-STEM · EDX · EELS · SAED · in situ · particles — Linux & macOS\nfor Velox .emd, Gatan .dm3 / .dm4, NanoMegas .blo and Merlin .mib data", font=font(F + "Inter-Regular.otf", 28), fill=(170, 164, 156), spacing=6)

# headline
y = 344
for line, col in [("Fast, open analysis", (255, 255, 255)), ("of electron-microscopy", (255, 255, 255)), ("data.", (240, 116, 48))]:
    d.text((92, y), line, font=font(F + "Inter-Black.otf", 70), fill=col)
    y += 82
d.text((94, y + 18), "Your data, your machine, your code — free to use,\nstudy and share, on Linux and macOS.",
       font=font(F + "Inter-Regular.otf", 29), fill=(222, 216, 208), spacing=10)

# features
feats = ["Native C++ / Qt 6 + OpenGL — instant zoom and contrast, two views per tab",
         "Reads Velox .emd, Gatan .dm3 / .dm4, NanoMegas .blo, Merlin .mib, ARINA .h5",
         "4D-STEM / SPED: virtual BF / DF, strain, matrix-aware phase & orientation maps",
         "In situ TEM & STEM: all detectors & cameras, AXON sync, live filters, drift, video",
         "EELS & EFTEM: ZLP alignment, thickness, deconvolution, auto edge search, maps",
         "EDX: ColorMix, standardless quant, K / L / M line choice, overlap warnings",
         "SAED indexing: spots & rings, CIF + COD, phase finder, multiphase packs",
         "DPC / iDPC: colour wheel, vector arrows, phase segmentation",
         "Bubbles, voids, precipitates & grains: sizes, swelling, ASTM E112 — live",
         "FFT, Bragg filter, NLM, CLAHE — 40+ tools · nine themes, from X-MAT dark to retro",
         "Figure, batch & movie export: PNG / TIFF / SVG / PDF / MP4 / GIF, CSV data"]
y = 706
fb = font(RC + "RobotoCondensed-Medium.ttf", 24)
for f in feats:
    d.ellipse([96, y + 9, 109, y + 22], fill=(240, 116, 48))
    d.text((124, y), f, font=fb, fill=(232, 228, 222))
    y += 32

# licence badge
lx, ly = 1010, 900
lab = "COPYLEFT"
val = "GNU GPL v3"
f1 = font(F + "Inter-Bold.otf", 26)
w1 = d.textlength(lab, font=f1) + 36
w2 = d.textlength(val, font=f1) + 36
d.rounded_rectangle([lx, ly, lx + w1 + w2, ly + 52], 10, fill=(178, 71, 15))
d.rounded_rectangle([lx + w1, ly, lx + w1 + w2, ly + 52], 10, fill=(40, 40, 42))
d.rectangle([lx + w1, ly, lx + w1 + 12, ly + 52], fill=(40, 40, 42))
d.text((lx + 18, ly + 11), lab, font=f1, fill="white")
d.text((lx + w1 + 18, ly + 11), val, font=f1, fill=(240, 116, 48))
d.text((lx + 4, ly + 66), "Free to use, study, share and improve —\nand every derivative stays free.",
       font=font(F + "Inter-Regular.otf", 22), fill=(170, 164, 156))
# authors
d.text((lx + 4, ly - 76), "Matheus A. Tunes · Martin Hasenburger\nClaude Opus 5.5 (Anthropic)",
       font=font(RC + "RobotoCondensed-Medium.ttf", 24), fill=(240, 116, 48), spacing=4)

# X-MAT logo bottom-right
logo = Image.open(logo_p).convert("RGBA")
bbox = logo.getbbox()
logo = logo.crop(bbox)
lh = 190
logo = logo.resize((int(logo.width * lh / logo.height), lh), Image.LANCZOS)
lx2 = W - logo.width - 70
bg.alpha_composite(logo, (lx2, H - lh - 84))
d.text((lx2 + logo.width // 2, H - 58), "[X-MAT]", font=font(RC + "RobotoCondensed-Bold.ttf", 34), fill=(255, 140, 40), anchor="mm")
d.text((lx2 + logo.width // 2, H - 26), "[x-mat.unileoben.ac.at]", font=font(RC + "RobotoCondensed-Medium.ttf", 22), fill=(222, 216, 208), anchor="mm")

bg.convert("RGB").save(out_p, optimize=True)
print(out_p)
