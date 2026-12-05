#!/usr/bin/env bash
# Install OpenTEM for the current user: binary, icons, menu entry, .emd/.dm3/.dm4 file association + file-type
# icons, Desktop launcher.
set -euo pipefail
cd "$(dirname "$0")/.."
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build
PREFIX="$HOME/.local/opt/OpenTEM"
mkdir -p "$PREFIX" "$HOME/.local/bin" "$HOME/.local/share/applications" "$HOME/.local/share/mime/packages"
install -m755 build/opentem "$PREFIX/opentem"
[ -f docs/manual/OpenTEM-Manual.pdf ] && install -m644 docs/manual/OpenTEM-Manual.pdf "$PREFIX/OpenTEM-Manual.pdf"
ln -sf "$PREFIX/opentem" "$HOME/.local/bin/opentem"
for s in 32 48 64 128 256 512; do
  d="$HOME/.local/share/icons/hicolor/${s}x${s}/apps"; mkdir -p "$d"
  install -m644 "resources/icons/opentem-$s.png" "$d/opentem.png"
done
[ -f "$HOME/.local/share/icons/hicolor/index.theme" ] || cp /usr/share/icons/hicolor/index.theme "$HOME/.local/share/icons/hicolor/index.theme" 2>/dev/null || true
mkdir -p "$HOME/.local/share/icons/hicolor/scalable/apps"
install -m644 resources/icons/opentem.svg "$HOME/.local/share/icons/hicolor/scalable/apps/opentem.svg"
# File-type (document) icons: tools/make_mime_icons.py → resources/icons/mime/
for f in resources/icons/mime/*-*.png; do
  b="$(basename "$f" .png)"; n="${b%-*}"; s="${b##*-}"
  d="$HOME/.local/share/icons/hicolor/${s}x${s}/mimetypes"; mkdir -p "$d"
  install -m644 "$f" "$d/$n.png"
done
mkdir -p "$HOME/.local/share/icons/hicolor/scalable/mimetypes"
install -m644 resources/icons/mime/*.svg "$HOME/.local/share/icons/hicolor/scalable/mimetypes/"
# GTK 4 (Nautilus) tries every fallback name in the current theme before inherited ones, so a theme's own
# application-x-generic beats hicolor's opentem-emd. If the current icon theme lives in ~/.local/share/icons,
# also put the file-type icons into its scalable mime directory (re-run install.sh after updating the theme).
THEME="$(gsettings get org.gnome.desktop.interface icon-theme 2>/dev/null | tr -d "'")"
for TD in "$HOME/.local/share/icons/$THEME" "$HOME/.icons/$THEME"; do
  [ -n "$THEME" ] && [ -f "$TD/index.theme" ] || continue
  for sub in mimes/scalable mimetypes/scalable scalable/mimetypes; do
    # Variants such as WhiteSur-light symlink their folders to the base theme: install into the real folder.
    if [ -d "$TD/$sub" ]; then
      install -m644 resources/icons/mime/*.svg "$(readlink -f "$TD/$sub")/"
      break
    fi
  done
done
# Every user theme that now sees the icons (directly or through symlinks, e.g. WhiteSur, -light, -dark) needs its own
# icon-theme.cache rebuilt: GTK trusts a theme's cache and ignores files missing from it (12-04: icons vanished after
# switching WhiteSur → WhiteSur-light, whose March cache had no opentem-* entries).
for TD in "$HOME/.local/share/icons"/*/ "$HOME/.icons"/*/; do
  [ -f "$TD/index.theme" ] && [ -f "$TD/icon-theme.cache" ] || continue
  [ -n "$(find -L "$TD" -maxdepth 3 -name 'opentem-emd.*' -print -quit 2>/dev/null)" ] || continue
  gtk-update-icon-cache -q -f "$TD" >/dev/null 2>&1 || true
done
# .emd → application/x-velox-emd; .dm3/.dm4 → image/x-dm3 / image/x-dm4 (the names Fiji also uses, so both apps
# stay in "Open with"). Weight 60 beats the default 50 of other definitions of the same globs.
cat > "$HOME/.local/share/mime/packages/velox-emd.xml" <<'X'
<?xml version="1.0" encoding="UTF-8"?>
<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">
  <mime-type type="application/x-velox-emd">
    <comment>Velox electron microscopy data</comment>
    <glob pattern="*.emd" weight="60"/>
    <glob pattern="*.EMD" weight="60"/>
    <icon name="opentem-emd"/>
  </mime-type>
  <mime-type type="image/x-dm3">
    <comment>Gatan DigitalMicrograph 3 image</comment>
    <glob pattern="*.dm3" weight="60"/>
    <glob pattern="*.DM3" weight="60"/>
    <icon name="opentem-dm3"/>
  </mime-type>
  <mime-type type="image/x-dm4">
    <comment>Gatan DigitalMicrograph 4 image</comment>
    <glob pattern="*.dm4" weight="60"/>
    <glob pattern="*.DM4" weight="60"/>
    <icon name="opentem-dm4"/>
  </mime-type>
  <mime-type type="application/x-gatan-dm">
    <comment>Gatan DigitalMicrograph image</comment>
    <icon name="opentem-dm4"/>
  </mime-type>
  <mime-type type="application/x-nanomegas-blo">
    <comment>4D-STEM / SPED block file (NanoMegas)</comment>
    <glob pattern="*.blo" weight="60"/>
    <glob pattern="*.BLO" weight="60"/>
    <icon name="opentem-blo"/>
  </mime-type>
  <mime-type type="application/x-merlin-mib">
    <comment>4D-STEM Merlin (Medipix) frame stack</comment>
    <glob pattern="*.mib" weight="60"/>
    <glob pattern="*.MIB" weight="60"/>
    <icon name="opentem-blo"/>
  </mime-type>
</mime-info>
X
cat > "$HOME/.local/share/applications/opentem.desktop" <<X
[Desktop Entry]
Type=Application
Name=OpenTEM
GenericName=TEM/STEM/EDX data viewer
Comment=Fast native viewer for Velox .emd and Gatan .dm3/.dm4 electron microscopy data
Exec=$PREFIX/opentem %F
Icon=$HOME/.local/share/icons/hicolor/256x256/apps/opentem.png
Terminal=false
Categories=Science;Physics;Graphics;Viewer;
MimeType=application/x-velox-emd;application/x-gatan-dm;image/x-dm3;image/x-dm4;application/x-nanomegas-blo;application/x-merlin-mib;
StartupWMClass=OpenTEM
X
update-mime-database "$HOME/.local/share/mime" >/dev/null 2>&1 || true
update-desktop-database "$HOME/.local/share/applications" >/dev/null 2>&1 || true
gtk-update-icon-cache -q "$HOME/.local/share/icons/hicolor" >/dev/null 2>&1 || true
# OpenTEM opens .emd / .dm3 / .dm4 / .blo / .mib by default
for t in application/x-velox-emd image/x-dm3 image/x-dm4 application/x-gatan-dm application/x-nanomegas-blo application/x-merlin-mib; do
  xdg-mime default opentem.desktop $t 2>/dev/null || true
done
DESK="$(xdg-user-dir DESKTOP 2>/dev/null || echo "$HOME/Desktop")"
cp "$HOME/.local/share/applications/opentem.desktop" "$DESK/OpenTEM.desktop"
chmod +x "$DESK/OpenTEM.desktop"
gio set "$DESK/OpenTEM.desktop" metadata::trusted true 2>/dev/null || true
gio set "$DESK/OpenTEM.desktop" metadata::custom-icon "file://$HOME/.local/share/icons/hicolor/256x256/apps/opentem.png" 2>/dev/null || true
echo "Installed OpenTEM to $PREFIX"
