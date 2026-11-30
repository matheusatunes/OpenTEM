#!/usr/bin/env bash
# Refresh the macOS installer folder in OneDrive from the committed source (HEAD).
# Makes OpenTEM-source-YYYYMMDD.tar.gz (git archive), moves older packages to archive/,
# syncs the guides and docs/ copies, and sets the date in START_HERE.md.
# Usage: tools/make_mac_package.sh   (run from anywhere; commit your changes first)
set -euo pipefail
cd "$(dirname "$0")/.."
O="${BV_MAC_DIR:-/mnt/OneDrive/My Programs GUI/OpenTEM-macOS}"
[ -d "$O" ] || { echo "OneDrive folder not mounted: $O (run mount-onedrive.sh)"; exit 1; }
[ -z "$(git status --porcelain)" ] || { echo "Uncommitted changes — commit first (the package is made from HEAD)."; git status --short; exit 1; }

D=$(date +%Y%m%d); NAME="OpenTEM-source-$D.tar.gz"
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
git archive --format=tar.gz --prefix=OpenTEM/ -o "$TMP/$NAME" HEAD

mkdir -p "$O/archive"
for f in "$O"/OpenTEM-source-*.tar.gz; do
    [ -e "$f" ] && [ "$(basename "$f")" != "$NAME" ] && mv "$f" "$O/archive/"
done
cp "$TMP/$NAME" "$O/$NAME"; cmp "$TMP/$NAME" "$O/$NAME"

cp packaging/macos/INSTALL_WITH_CLAUDE.md packaging/macos/README_macOS.md "$O/"
cp docs/banner.png "$O/OpenTEM-banner.png"
cp docs/manual/OpenTEM-Manual.pdf "$O/OpenTEM-Manual.pdf"  # user manual (docs/manual/build.sh)
mkdir -p "$O/docs"
cp CLAUDE.md LOG.md "$O/docs/"; cp README.md "$O/docs/README.md"
for f in docs/*.md docs/*.png; do [ -e "$f" ] && cp "$f" "$O/docs/"; done

# sed -i on the rclone mount reports I/O errors: edit with python
python3 - "$O/START_HERE.md" "$D" <<'EOF'
import re, sys
p, d = sys.argv[1], sys.argv[2]
s = open(p).read()
s2 = re.sub(r'now \d{8}', 'now ' + d, s)
if s2 != s:
    open(p, 'w').write(s2)
EOF

echo "OneDrive installer updated: $NAME (HEAD $(git rev-parse --short HEAD), $(tar -tzf "$O/$NAME" | wc -l) files)"
