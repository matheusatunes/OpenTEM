# OpenTEM on macOS

A Mac app has to be compiled on a Mac, so this package contains the full source plus a script that
builds `OpenTEM.app` (and a `.dmg`) on your Mac in one go. Works on Apple Silicon (M1–M4) and Intel,
macOS 12 Monterey or newer.

## 1. One-time preparation (≈ 10–20 min, mostly downloads)

Open **Terminal** (Applications › Utilities › Terminal) and run:

1. Apple's command-line developer tools — a window pops up, click *Install*:

       xcode-select --install

   (If it says they are already installed, fine.)

2. Homebrew (the package manager the build uses) — paste this line, then follow what it prints
   at the end (on Apple Silicon it asks you to run two `echo … >> ~/.zprofile` / `eval …` lines):

       /bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"

   Close Terminal and open a new one afterwards.

## 2. Build the app (≈ 5–15 min the first time)

1. Double-click **`OpenTEM-source-*.tar.gz`** in Finder: it unpacks into a `OpenTEM` folder.
   (Tip: move that folder somewhere outside OneDrive first, e.g. your home folder — building inside a
   synced folder works but uploads thousands of temporary files.)
2. In Terminal, go into it and run the build script, e.g.:

       cd ~/OpenTEM
       bash packaging/macos/build_macos.sh

   The script installs the libraries it needs with Homebrew (Qt 6, HDF5, FFTW, libtiff, json, OpenMP,
   ffmpeg for in situ video export),
   compiles OpenTEM, bundles everything into `OpenTEM.app`, signs it locally, and makes
   `dist/OpenTEM-<version>-macOS-<arm64|x86_64>.dmg`.
3. At the end it asks whether to copy the app into **/Applications** — answer `y`.
   Otherwise open the `.dmg` and drag OpenTEM into Applications.

Double-clicking `.emd` files then opens them in OpenTEM (or right-click › Open With › OpenTEM).

### If something goes wrong
- *"Install the Xcode Command Line Tools"* / *"Install Homebrew"* → do step 1, open a new Terminal, rerun.
- *Build failed* → the script tells you where the log is (`build-mac/build.log`). Send the lines containing
  `error` and it can be fixed.
- *"OpenTEM can't be opened"* (only if you copy the app to another Mac): right-click the app › Open › Open,
  or run `xattr -dr com.apple.quarantine /Applications/OpenTEM.app`. On the Mac where you built it this
  does not happen.
- The `.dmg` runs on Macs with the same processor type (arm64 = Apple Silicon, x86_64 = Intel).

## 3. Your data from the Linux machine (optional)

- **Phase library** (CIFs you downloaded / loaded, incl. the battery black-mass pack phases): the folder
  `my-cif-library` next to this README. Either copy its contents into

      ~/Library/Application Support/OpenTEM/OpenTEM/cif/

  (create the folders if needed; in Finder: Go › Go to Folder… and paste the path), or in OpenTEM use
  SAED tab › **Library…** › **Import CIF files…**. The built-in black-mass pack is inside the app anyway.
- **Japanese colour-harmony palettes** for EDX maps: `japanese_color_harmony.json` next to this README (100 themes
  extracted from your copy of the book — personal use). Copy it into
  `~/Library/Application Support/OpenTEM/OpenTEM/palettes/` (create the folder); it then appears in the EDX
  tab › **Palette ▾** menu. The scientific and art-inspired palettes are built in.
- **Saved calibrations** ("Remember for this setup", e.g. the ×1.996 correction found with the Al pattern
  for the Ceta at 844 mm) are stored per computer: index your Al standard once on the Mac and click
  *Apply fitted scale* → *Remember for this setup* again.

## Where things live on the Mac
- App: `/Applications/OpenTEM.app`
- Phase library, COD query cache, packs: `~/Library/Application Support/OpenTEM/OpenTEM/`
- Settings: `~/Library/Preferences/com.opentem.OpenTEM.plist`

## Updating later
Replace the `OpenTEM` source folder with a newer one and run the build script again
(Homebrew packages are only updated, not reinstalled).
