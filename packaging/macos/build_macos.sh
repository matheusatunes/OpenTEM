#!/usr/bin/env bash
# Build OpenTEM.app (+ a .dmg) on macOS.  Usage, from the OpenTEM folder:
#     bash packaging/macos/build_macos.sh
# Needs: Xcode Command Line Tools and Homebrew (the script installs the rest with brew).
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT="$PWD"
say() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }
die() { printf '\n\033[1;31mERROR: %s\033[0m\n' "$*" >&2; exit 1; }

[[ "$(uname)" == "Darwin" ]] || die "This script is for macOS."
xcode-select -p >/dev/null 2>&1 || die "Install the Xcode Command Line Tools first:  xcode-select --install   (then run this script again)"
command -v brew >/dev/null 2>&1 || die "Install Homebrew first (https://brew.sh):
  /bin/bash -c \"\$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)\"
then open a new Terminal and run this script again."

say "Installing / updating build dependencies with Homebrew (first time: several minutes)"
brew install cmake ninja pkg-config qt hdf5 fftw libtiff nlohmann-json libomp ffmpeg

ARCH="$(uname -m)"   # arm64 (Apple Silicon) or x86_64 (Intel)
QT="$(brew --prefix qt)"
BREW="$(brew --prefix)"
VERSION="$(sed -n 's/^project(OpenTEM VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)"
BUILD="$ROOT/build-mac"

say "Making the app icon"
ICONSET="$BUILD/OpenTEM.iconset"
rm -rf "$ICONSET"; mkdir -p "$ICONSET"
SRC_ICON="resources/icons/opentem-512.png"
for s in 16 32 128 256 512; do
  sips -z $s $s "$SRC_ICON" --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
  d=$((s * 2)); [[ $d -le 512 ]] && sips -z $d $d "$SRC_ICON" --out "$ICONSET/icon_${s}x${s}@2x.png" >/dev/null
done
cp "$SRC_ICON" "$ICONSET/icon_256x256@2x.png"
iconutil -c icns -o packaging/macos/OpenTEM.icns "$ICONSET"
# document icons for the file types OpenTEM opens (Finder shows them on .emd/.dm3/.dm4/.blo files)
for t in emd dm3 dm4 blo; do
  DSET="$BUILD/doc-$t.iconset"; rm -rf "$DSET"; mkdir -p "$DSET"
  M="resources/icons/mime/opentem-$t"
  for s in 16 32 128 256 512; do
    cp "$M-$s.png" "$DSET/icon_${s}x${s}.png" 2>/dev/null || sips -z $s $s "$M-512.png" --out "$DSET/icon_${s}x${s}.png" >/dev/null
    d=$((s * 2)); if [[ -f "$M-$d.png" ]]; then cp "$M-$d.png" "$DSET/icon_${s}x${s}@2x.png"; else sips -z $d $d "$M-512.png" --out "$DSET/icon_${s}x${s}@2x.png" >/dev/null; fi
  done
  iconutil -c icns -o "packaging/macos/doc-$t.icns" "$DSET"
done

say "Configuring (Qt: $QT)"
cmake -S . -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="$QT;$BREW" -DCMAKE_OSX_ARCHITECTURES="$ARCH"

say "Compiling (all CPU cores)"
cmake --build "$BUILD" 2>&1 | tee "$BUILD/build.log" | grep -E "error|warning: unused|Linking|FAILED|\[[0-9]+/[0-9]+\]" || true
[[ -d "$BUILD/OpenTEM.app" ]] || die "The build failed — see $BUILD/build.log (send the lines with 'error' to get it fixed)."

APP="$BUILD/OpenTEM.app"
say "Bundling Qt and libraries into the app (macdeployqt)"
"$QT/bin/macdeployqt" "$APP" -always-overwrite
# plugins whose frameworks macdeployqt cannot resolve with Homebrew Qt (unused by OpenTEM)
rm -f "$APP/Contents/PlugIns/imageformats/libqpdf.dylib"
rm -rf "$APP/Contents/PlugIns/platforminputcontexts"
# user manual inside the bundle (Help › User manual)
[[ -f docs/manual/OpenTEM-Manual.pdf ]] && cp docs/manual/OpenTEM-Manual.pdf "$APP/Contents/Resources/"
# macdeployqt changes the binaries: re-sign ad hoc (required on Apple Silicon, no developer account needed)
codesign --force --deep --sign - "$APP"

say "Quick self-check"
"$APP/Contents/MacOS/OpenTEM" --libtest >/dev/null 2>&1 && echo "  app starts and finds its phase library: OK" || echo "  (self-check skipped / failed — try opening the app)"

say "Creating the disk image"
mkdir -p dist
DMG="dist/OpenTEM-$VERSION-macOS-$ARCH.dmg"
rm -f "$DMG"
STAGE="$BUILD/dmg"; rm -rf "$STAGE"; mkdir -p "$STAGE"
cp -R "$APP" "$STAGE/"
ln -s /Applications "$STAGE/Applications"
hdiutil create -volname "OpenTEM" -srcfolder "$STAGE" -ov -format UDZO "$DMG" >/dev/null
echo "  $ROOT/$DMG"

say "Done"
echo "  App:        $APP"
echo "  Disk image: $ROOT/$DMG   (open it and drag OpenTEM into Applications)"
read -r -p "Copy OpenTEM.app into /Applications now? [y/N] " ans || true
if [[ "${ans:-}" =~ ^[Yy]$ ]]; then
  rm -rf "/Applications/OpenTEM.app"
  cp -R "$APP" /Applications/
  echo "  Installed: /Applications/OpenTEM.app"
  open -R /Applications/OpenTEM.app || true
fi
