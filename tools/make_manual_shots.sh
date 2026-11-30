#!/usr/bin/env bash
# Re-shoots every program screenshot of the user manual (docs/manual/fig) with the current build, off-screen.
# PRIVATE TOOL (uses the authors' data folders) — not part of the public release.
#   tools/make_manual_shots.sh [only-these-names…]      e.g. tools/make_manual_shots.sh main_dark themes
# Needs: build/opentem, python3 with Pillow (PY=… to choose), the data under "$DATA".
# Never touches the user's settings: every shot runs with its own scratch XDG_CONFIG_HOME / XDG_DATA_HOME.
set -uo pipefail
cd "$(dirname "$0")/.."
B="$PWD/build/opentem"
FIG="$PWD/docs/manual/fig"
DATA="${DATA:-$HOME/Desktop/TEM STEM Data}"
WORK="${WORK:-$(mktemp -d)}"
PY="${PY:-python3}"
JSON="$PWD/tools/manual_shots"  # particle settings of the shots (he / pre / gr .json)
HE="$DATA/bubble sizes/M970 - 06.08.25 - 2 keV He Colutron SIMPore single crystal Si SED MAT JAH/0001.dm3"
GR="$DATA/bubble sizes/grain sizes/20251110 0907 Camera 150 kx Ceta.emd"
TR="$DATA/Trondheim"
want() { [ $# -eq 0 ] && return 0; [ -z "${ONLY:-}" ] && return 0; [[ " $ONLY " == *" $1 "* ]]; }
ONLY="$*"

shot() {  # shot <name> <out> [ENV=… …] -- <file>
    local name=$1 out=$2; shift 2
    local envs=()
    while [ "$1" != "--" ]; do envs+=("$1"); shift; done
    shift
    local cfg="$WORK/cfg_$name"; rm -rf "$cfg"; mkdir -p "$cfg/data"
    (cd "$WORK" && env XDG_CONFIG_HOME="$cfg" XDG_DATA_HOME="$cfg/data" QT_QPA_PLATFORM=offscreen "${envs[@]}" \
        timeout 600 "$B" --shot "$1" "$out" > "$WORK/$name.log" 2>&1)
    echo "$name: rc=$? $(grep -c '^tab' "$WORK/$name.log") tabs $(grep -h 'no action' "$WORK/$name.log")"
}

want main_dark && shot main_dark "$FIG/main_dark.png" BV_WAIT=7000 BV_FOLDER="$DATA" -- "$DATA/20260320 2312 STEM 135 kx HAADF-BF.emd"
want main_light && shot main_light "$FIG/main_light.png" BV_THEME=light BV_WAIT=7000 BV_FOLDER="$DATA" -- "$DATA/20260320 2312 STEM 135 kx HAADF-BF.emd"
want edx && shot edx "$FIG/edx.png" BV_WAIT=20000 -- "$DATA/20260320 2323 SI 135 kx HAADF-BF.emd"
want dpc && shot dpc "$FIG/dpc.png" BV_WAIT=9000 -- "$DATA/20260320 2311 DPC 135 kx DF4.emd"
want saed && shot saed "$FIG/saed.png" BV_WAIT=9000 BV_TAB=SaedTab -- "$DATA/20250827 1034 Camera 1.1 m Ceta.emd"
want insitu && shot insitu "$FIG/insitu.png" BV_WAIT=20000 -- "$DATA/in situ TEM /In situ TEM heating 1 FS40117 chip 4 - T 1200oC/20260602 1658 Camera 14000 x Ceta.emd"
want fourd_thronsen && shot fourd_thronsen "$WORK/fourd_thronsen.png" BV_WAIT=60000 BV_TAB=4D BV_SIZE=1670x1000 -- "$TR/raw_data_A_and_B/datasetA.mib" && cp "$WORK/fourd_thronsen.png" "$FIG/"
want pt_bubbles && shot pt_bubbles "$WORK/pt_bubbles.png" BV_PT_JSON="$JSON/he.json" BV_MODULE="Bubbles, voids|Run detection" BV_ZOOM=0.55 BV_WAIT=9000 BV_SIZE=2022x1000 -- "$HE" && cp "$WORK/pt_bubbles.png" "$FIG/"
want pt_precip && shot pt_precip "$WORK/pt_precip.png" BV_PT_JSON="$JSON/pre.json" BV_MODULE="Bubbles, voids|Run detection" BV_WAIT=9000 BV_SIZE=2022x1000 -- "$DATA/20260320 2312 STEM 135 kx HAADF-BF.emd" && cp "$WORK/pt_precip.png" "$FIG/"
want pt_grains && shot pt_grains "$WORK/pt_grains.png" BV_PT_JSON="$JSON/gr.json" BV_MODULE="Bubbles, voids|Run detection" BV_WAIT=9000 BV_SIZE=2020x1000 -- "$GR" && cp "$WORK/pt_grains.png" "$FIG/"
if want layouts; then
    shot layout_two "$FIG/layout_two.png" BV_MODULE="Two, horizontal" BV_WAIT=8000 -- "$DATA/20260320 2312 STEM 135 kx HAADF-BF.emd"
    shot layout_four "$WORK/layout_four.png" BV_MODULE="Four" BV_SIZE=2300x1250 BV_WAIT=9000 -- "$DATA/20260320 2228 DPC 48000 x HAADF-DF4.emd"
    "$PY" -I -c "from PIL import Image; import sys; Image.open(sys.argv[1]).convert('RGB').save(sys.argv[2], quality=90); Image.open(sys.argv[3]).convert('RGB').save(sys.argv[4], quality=90)" \
        "$FIG/layout_two.png" "$FIG/layout_two.jpg" "$WORK/layout_four.png" "$FIG/layout_four.jpg" && rm -f "$FIG/layout_two.png"
fi
if want expviews; then  # Experiments panel: icons / list / tree
    for v in 0 1 2; do
        shot exp$v "$WORK/exp$v.png" BV_EXPVIEW=$v BV_FOLDER="$DATA" BV_WAIT=7000 -- "$DATA/20260320 2312 STEM 135 kx HAADF-BF.emd"
    done
    "$PY" -I - "$WORK" "$FIG/experiments_views.png" <<'EOF'
import sys
from PIL import Image
w, out = sys.argv[1], sys.argv[2]
ims = [Image.open(f"{w}/exp{v}.png").convert("RGB") for v in range(3)]
W, H = ims[0].size
cw = 272  # the Experiments dock is the right-most column of the window
crops = [im.crop((W - cw, 62, W, 762)) for im in ims]
o = Image.new("RGB", (cw * 3 + 40, 700), (255, 255, 255))
for i, c in enumerate(crops): o.paste(c, (i * (cw + 20), 0))
o.save(out)
EOF
fi
if want themes; then  # one small window per theme
    for t in dark light dracula retro amber nord solarized synthwave gruvbox; do
        shot theme_$t "$WORK/theme_$t.png" BV_THEME=$t BV_WAIT=7000 BV_FOLDER="$DATA" -- "$DATA/20260320 2312 STEM 135 kx HAADF-BF.emd"
    done
    "$PY" -I - "$WORK" "$FIG/themes.jpg" <<'EOF'
import sys, glob
from PIL import Image, ImageDraw, ImageFont
w, out = sys.argv[1], sys.argv[2]
names = [("dark", "Dark (default)"), ("light", "Light"), ("dracula", "Dracula"), ("retro", "Retro console"), ("amber", "Amber terminal"),
         ("nord", "Nord"), ("solarized", "Solarized dark"), ("synthwave", "Synthwave"), ("gruvbox", "Gruvbox dark")]
fb = ImageFont.truetype(glob.glob('/usr/share/fonts/**/RobotoCondensed-Bold.ttf', recursive=True)[0], 34)
tw, th = 800, 500
o = Image.new("RGB", (3 * tw + 4 * 24, 3 * (th + 56) + 24), (255, 255, 255))
d = ImageDraw.Draw(o)
for i, (k, n) in enumerate(names):
    im = Image.open(f"{w}/theme_{k}.png").convert("RGB").resize((tw, th), Image.LANCZOS)
    x, y = 24 + (i % 3) * (tw + 24), 12 + (i // 3) * (th + 56)
    d.text((x, y), n, fill=(29, 38, 51), font=fb)
    o.paste(im, (x, y + 46))
o.save(out, quality=88)
EOF
fi
echo "work dir: $WORK"
