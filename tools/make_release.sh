#!/usr/bin/env bash
# Public release folder (GitHub / Zenodo) from the committed source (HEAD). PRIVATE TOOL — not part of the release.
#   tools/make_release.sh [outdir]      default: ~/Desktop/OpenTEM-release
# Removes what may not or should not be published:
#   - licensed ICSD structures (resources/packs/aluminium_alloys/ICSD_*.cif, their qrc lines and pack entries)
#   - internal notes and private tooling (CLAUDE.md, LOG.md, docs/TODO.md, OneDrive packaging, Mac guide for Claude)
# and writes OpenTEM-<version>/, OpenTEM-<version>.zip and a copy of the manual.
set -euo pipefail
cd "$(dirname "$0")/.."
VER=$(sed -n 's/^project(OpenTEM VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
OUT="${1:-$HOME/Desktop/OpenTEM-release}"
SRC="$OUT/OpenTEM-$VER"
mkdir -p "$OUT"
rm -rf "$SRC" "$OUT/OpenTEM-$VER.zip"
git archive --format=tar --prefix="OpenTEM-$VER/" HEAD | tar -x -C "$OUT"
cd "$SRC"
rm -rf CLAUDE.md LOG.md docs/TODO.md tools/make_mac_package.sh tools/make_release.sh tools/make_manual_shots.sh tools/manual_shots \
      packaging/macos/INSTALL_WITH_CLAUDE.md resources/packs/aluminium_alloys/ICSD_*.cif
sed -i '/ICSD_[0-9]*\.cif/d' resources/resources.qrc
python3 - <<'EOF'
import json
p = 'resources/packs/aluminium_alloys/pack.json'
d = json.load(open(p))
d['phases'] = [e for e in d['phases'] if 'ICSD' not in e.get('file', '')]
d['description'] = d['description'].replace("ICSD (licensed, files ICSD_*.cif) and ", "")
json.dump(d, open(p, 'w'), ensure_ascii=False, indent=1)
for p, a, b in [('docs/PARTICLES.md', "Port of the user's BubbleScope (Python/Tk, `OneDrive/My Programs GUI/BubbleScope`) into OpenTEM, in C++.",
                 "Port of BubbleScope (Python/Tk, by M. A. Tunes) into OpenTEM, in C++."),
                ('tools/make_al_pack.py', "ICSD (licensed to the user; OpenTEM is not distributed publicly)",
                 "ICSD (licensed; not included in public releases)")]:
    s = open(p).read()
    open(p, 'w').write(s.replace(a, b))
print(f"aluminium pack: {len(d['phases'])} phases")
EOF
# nothing private may remain
if grep -rIl -e "/home/matheustunes" -e "/mnt/OneDrive" -e "matheus.tunes@gmail" . ; then echo "PRIVATE PATHS FOUND (above)"; exit 1; fi
ls resources/packs/aluminium_alloys | grep -q ICSD_ && { echo "ICSD files left"; exit 1; }
cd "$OUT"
zip -qr "OpenTEM-$VER.zip" "OpenTEM-$VER"
cp "$SRC/docs/manual/OpenTEM-Manual.pdf" "$OUT/"
echo "Release: $SRC  +  $OUT/OpenTEM-$VER.zip  ($(du -h "$OUT/OpenTEM-$VER.zip" | cut -f1))"
