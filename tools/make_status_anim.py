# Animated vertical status (WhatsApp / Instagram story) for OpenTEM: 1080×1920 MP4 + a smaller GIF.
#   python3 tools/make_status_anim.py out_basename        → out_basename.mp4 and out_basename.gif
# Needs Pillow and ffmpeg. Uses the manual's screenshots (docs/manual/fig) and resources/icons.
import os
import subprocess
import sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
FIG = os.path.join(ROOT, "docs", "manual", "fig")
F = "/usr/share/fonts/opentype/inter/"
RC = "/usr/share/fonts/truetype/roboto/unhinted/"
def font(p, s): return ImageFont.truetype(p, s)
W, H, FPS = 1080, 1920, 30
ORANGE, ORANGE_LT, INK, DIM = (240, 116, 48), (255, 168, 110), (244, 240, 235), (178, 171, 163)

def ease(t):  # smooth 0..1
    t = max(0.0, min(1.0, t))
    return t * t * (3 - 2 * t)

def ease_out(t):
    t = max(0.0, min(1.0, t))
    return 1 - (1 - t) ** 3

# ---------------------------------------------------------------- static layers
def background():
    bg = Image.new("RGB", (W, H))
    d = ImageDraw.Draw(bg)
    for y in range(H):
        t = y / H
        d.line([(0, y), (W, y)], fill=(int(36 - 24 * t), int(34 - 23 * t), int(37 - 24 * t)))
    glow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    gd.ellipse([300, 600, 1500, 1600], fill=(226, 96, 30, 70))
    gd.ellipse([-500, -300, 600, 700], fill=(242, 166, 90, 35))
    return Image.alpha_composite(bg.convert("RGBA"), glow.filter(ImageFilter.GaussianBlur(170)))

def text_layer(draw_fn):
    L = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    draw_fn(ImageDraw.Draw(L), L)
    return L

def centred(d, y, text, f, fill):
    d.text((W // 2, y), text, font=f, fill=fill, anchor="ma")

BG = background()
ICON = Image.open(os.path.join(ROOT, "resources", "icons", "opentem-256.png")).convert("RGBA").resize((150, 150), Image.LANCZOS)
TITLE = text_layer(lambda d, L: centred(d, 0, "OpenTEM", font(F + "Inter-Black.otf", 116), INK))
HEAD1 = text_layer(lambda d, L: centred(d, 0, "Fast, open analysis of", font(F + "Inter-Bold.otf", 50), INK))
HEAD2 = text_layer(lambda d, L: centred(d, 0, "electron-microscopy data", font(F + "Inter-Bold.otf", 50), ORANGE))

def badges(d, L):
    fbad = font(F + "Inter-Bold.otf", 32)
    pills = [("FREE & OPEN SOURCE", ORANGE, (255, 255, 255)), ("GPL v3", (44, 43, 46), ORANGE_LT), ("Linux · macOS", (44, 43, 46), INK)]
    widths = [d.textlength(t, font=fbad) + 44 for t, _, _ in pills]
    x = (W - (sum(widths) + 16 * (len(pills) - 1))) // 2
    for (t, c, tc), w in zip(pills, widths):
        d.rounded_rectangle([x, 0, x + w, 56], 28, fill=c)
        d.text((x + w / 2, 28), t, font=fbad, fill=tc, anchor="mm")
        x += w + 16
    centred(d, 82, "Coming soon on GitHub & Zenodo", font(F + "Inter-Regular.otf", 30), DIM)
BADGES = text_layer(badges)

def footer(d, L):
    logo = Image.open(os.path.join(ROOT, "resources", "icons", "xmat-360.png")).convert("RGBA")
    logo = logo.resize((int(logo.width * 120 / logo.height), 120), Image.LANCZOS)
    L.alpha_composite(logo, (90, 0))
    d.text((236, 12), "Matheus A. Tunes · Martin Hasenburger", font=font(RC + "RobotoCondensed-Medium.ttf", 33), fill=INK)
    d.text((236, 54), "with Claude Opus 5.5 (Anthropic)", font=font(RC + "RobotoCondensed-Regular.ttf", 29), fill=DIM)
    d.text((236, 90), "[X-MAT]  [x-mat.unileoben.ac.at]", font=font(RC + "RobotoCondensed-Bold.ttf", 30), fill=ORANGE)
FOOTER = text_layer(footer)

# the showcase: one screenshot at a time, with a caption
SHOWS = [("edx.png", "EDX spectrum imaging", "element maps · spectra · standardless quantification"),
         ("fourd_thronsen.png", "4D-STEM / SPED", "virtual imaging · strain · phase & orientation maps"),
         ("pt_bubbles.png", "Bubbles, voids, precipitates & grains", "9 945 bubbles measured in 0.9 s · ASTM E112"),
         ("dpc.png", "Differential phase contrast", "colour wheel · vector fields · segmentation"),
         ("saed.png", "SAED indexing", "spots & rings · CIF + COD · phase finder"),
         ("insitu.png", "In situ heating", "movie + heating log · drift correction · video export"),
         ("themes.jpg", "Nine themes", "from X-MAT dark to retro console")]
BOX_W, BOX_TOP, BOX_H = 960, 640, 640

def framed(path):
    im = Image.open(os.path.join(FIG, path)).convert("RGBA")
    s = min(BOX_W / im.width, (BOX_H - 20) / im.height)
    im = im.resize((int(im.width * s), int(im.height * s)), Image.LANCZOS)
    pad = 40
    out = Image.new("RGBA", (im.width + 2 * pad, im.height + 2 * pad), (0, 0, 0, 0))
    sh = Image.new("RGBA", out.size, (0, 0, 0, 0))
    ImageDraw.Draw(sh).rounded_rectangle([pad, pad + 14, pad + im.width, pad + im.height + 14], 18, fill=(0, 0, 0, 200))
    out.alpha_composite(sh.filter(ImageFilter.GaussianBlur(18)))
    m = Image.new("L", im.size, 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, im.width - 1, im.height - 1], 16, fill=255)
    ImageDraw.Draw(out).rounded_rectangle([pad - 3, pad - 3, pad + im.width + 2, pad + im.height + 2], 19, fill=ORANGE + (255,))
    out.paste(im, (pad, pad), m)
    return out

CARDS = [framed(p) for p, _, _ in SHOWS]
def caption_layer(title, sub):
    L = Image.new("RGBA", (W, 130), (0, 0, 0, 0))
    d = ImageDraw.Draw(L)
    d.text((W // 2, 0), title, font=font(RC + "RobotoCondensed-Bold.ttf", 52), fill=INK, anchor="ma")
    d.text((W // 2, 66), sub, font=font(RC + "RobotoCondensed-Regular.ttf", 36), fill=ORANGE_LT, anchor="ma")
    return L
CAPS = [caption_layer(t, s) for _, t, s in SHOWS]

def put(frame, layer, x, y, alpha=1.0):
    if alpha <= 0: return
    if alpha < 1:
        layer = layer.copy()
        a = layer.split()[3].point(lambda v: int(v * alpha))
        layer.putalpha(a)
    frame.alpha_composite(layer, (int(x), int(y)))

# ---------------------------------------------------------------- timeline (seconds)
INTRO, PER, TRANS, OUTRO = 1.6, 1.7, 0.45, 2.2
SHOW0 = INTRO
TOTAL = SHOW0 + PER * len(SHOWS) + OUTRO

def render(t):
    fr = BG.copy()
    # icon pops in, title rises, headline slides
    a = ease_out(t / 0.6)
    if a > 0:
        s = 0.6 + 0.4 * a
        ic = ICON.resize((int(150 * s), int(150 * s)), Image.LANCZOS)
        put(fr, ic, W // 2 - ic.width // 2, 245 - ic.height // 2, a)
    put(fr, TITLE, 0, 338 + 40 * (1 - ease_out((t - 0.3) / 0.6)) - 0, ease((t - 0.3) / 0.5)) if t > 0.3 else None
    put(fr, HEAD1, -W * (1 - ease_out((t - 0.7) / 0.6)), 482, ease((t - 0.7) / 0.4)) if t > 0.7 else None
    put(fr, HEAD2, W * (1 - ease_out((t - 0.9) / 0.6)), 542, ease((t - 0.9) / 0.4)) if t > 0.9 else None
    # showcase
    if t >= SHOW0 - TRANS:
        k = int((t - SHOW0) // PER) if t >= SHOW0 else -1
        k = min(k, len(SHOWS) - 1)
        local = t - SHOW0 - k * PER if k >= 0 else 0
        for idx in (k, k + 1):
            if idx < 0 or idx >= len(SHOWS): continue
            if idx == k + 1:  # incoming card during the last TRANS of the current slot (or the intro)
                start = SHOW0 + idx * PER - TRANS
                if t < start: continue
                p = ease((t - start) / TRANS)
                xoff, alpha = W * (1 - p), p
            else:
                end = SHOW0 + (idx + 1) * PER - TRANS
                if idx == len(SHOWS) - 1 or t < end:
                    xoff, alpha = 0, 1
                else:
                    p = ease((t - end) / TRANS)
                    xoff, alpha = -W * 0.6 * p, 1 - p
            c = CARDS[idx]
            # gentle zoom while on screen
            zl = (t - (SHOW0 + idx * PER - TRANS)) / (PER + TRANS)
            z = 1.0 + 0.04 * max(0.0, min(1.0, zl))
            cz = c.resize((int(c.width * z), int(c.height * z)), Image.BILINEAR) if z != 1.0 else c
            put(fr, cz, (W - cz.width) / 2 + xoff, BOX_TOP + (BOX_H - cz.height) / 2, alpha)
            put(fr, CAPS[idx], xoff, BOX_TOP + BOX_H + 18, alpha)
    # badges and footer slide up at the end of the intro
    put(fr, BADGES, 0, 1500 + 80 * (1 - ease_out((t - 1.0) / 0.7)), ease((t - 1.0) / 0.5)) if t > 1.0 else None
    put(fr, FOOTER, 0, 1640 + 80 * (1 - ease_out((t - 1.2) / 0.7)), ease((t - 1.2) / 0.5)) if t > 1.2 else None
    # outro: a pulse on the badges
    if t > TOTAL - OUTRO + 0.3:
        p = (t - (TOTAL - OUTRO + 0.3)) / 0.8
        if p < 1:
            ring = Image.new("RGBA", (W, H), (0, 0, 0, 0))
            ImageDraw.Draw(ring).rounded_rectangle([60 - 30 * p, 1490 - 30 * p, W - 60 + 30 * p, 1566 + 30 * p], 40,
                                                   outline=ORANGE + (int(200 * (1 - p)),), width=4)
            fr.alpha_composite(ring)
    return fr.convert("RGB")

base = sys.argv[1] if len(sys.argv) > 1 else "opentem-status"
n = int(TOTAL * FPS)
ff = subprocess.Popen(["ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}", "-r", str(FPS),
                       "-i", "-", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "20", "-preset", "slow", "-movflags", "+faststart",
                       base + ".mp4"], stdin=subprocess.PIPE)
for i in range(n):
    ff.stdin.write(render(i / FPS).tobytes())
ff.stdin.close()
ff.wait()
# GIF: 480×854, 12 fps, one optimised palette
subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", base + ".mp4", "-vf",
                "fps=12,scale=480:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=160:stats_mode=diff[p];[b][p]paletteuse=dither=bayer:bayer_scale=4:diff_mode=rectangle",
                "-loop", "0", base + ".gif"], check=True)
print(base + ".mp4", base + ".gif", f"{TOTAL:.1f} s")
