# Changelog

## 0.2.0 — 2026-12-03

### In situ TEM
- **Several detectors per movie.** STEM movies that record several detectors at once (e.g. BF + DF4 or HAADF) used to
  open the in situ workspace for only one of them. They now share one In situ tab with a *Data › Detector* selector:
  frame times, heating-log synchronisation and drift correction are shared, contrast is kept per detector.
- **Side-by-side export.** *Export video › Detectors › All detectors side by side* writes one panel per detector
  (same frames, crop, scale bar; data label on the first panel; each panel named in a free corner).
- **TEM cameras.** Detector and camera names are read from the file (BF, DF4, HAADF, BM-Ceta, OneView …). A camera
  movie with its own size or frame count gets its own In situ tab.
- **Filters.** *Filters (screen and export)*: a chain of the size-preserving Processing operations (smoothing,
  denoising, CLAHE, FFT filters, morphology, thresholds, arithmetic), applied after drift correction to the view and to
  every export, editable live, remembered per file. Optionally used for drift tracking, which makes tracking on noisy
  dark-field signals far more reliable.
- Drift is measured on the detector shown and applied to all detectors.
- **Time in seconds, minutes or hours.** A selector next to the label's *Time* option sets the unit of the time in the
  label (screen and exported video), the plot axes, the frame readout and the movie / log / sync information.
  Remembered between sessions.

### EDX
- **Choose the X-ray line.** Right-click an element in the periodic table to choose the line used for its map and its
  quantification (K, L or M family, e.g. Pb Lα instead of Pb Mα); only lines inside the spectrum and excited at the beam
  energy are offered. Elements on a chosen line are underlined; the line is kept in EDX presets. Before, maps could use a
  preset's line while the quantification always used the main line.
- **Line-overlap warnings.** Lines of the selected elements closer than one detector FWHM (e.g. Mn Kβ / Fe Kα,
  Ti Kβ / V Kα, S Kα / Mo Lα / Pb Mα) are flagged in the line menu, in the quantification table (⚠ + tooltip) and in an
  orange note under the table, with the remedy (another line, or the optimized fit). Hovering over an element also lists
  close lines of elements that are not selected.

### EELS and EFTEM (new module)
- **EELS workspace** for Gatan `.dm3`/`.dm4` EELS data: dual-EELS spectrum images (low + high loss) and single spectra
  (e.g. the DigitalMicrograph spectrum picker). Click a pixel or drag a region for its spectrum; maps and spectra
  exportable; edge markers; log scale.
- **ZLP alignment**: per-pixel zero-loss position (sub-channel), both low and high loss shifted so the ZLP sits at 0 eV;
  undo; drift map and energy resolution reported.
- **Thickness**: t/λ maps by the log-ratio method; t in nm with the mean free path of Iakoubovskii et al. (2008,
  density, α/β correction) or Malis et al. (1988, Z_eff) — for an element, an **alloy or a compound**: formulas
  (`TiO2`, `(Ti0.5Al0.5)N`), alloys (`Ti-6Al-4V`, wt% or at%), element lists, ~50 material presets, rule-of-mixtures
  density for alloys.
- **Fourier-log** (single-scattering distribution) and **Fourier-ratio** deconvolution, per spectrum or whole SI.
- **Automatic edge search**: finds edge onsets in the spectrum shown (pixel, region, whole scan) above the counting
  noise, ranks the tabulated edges that fit each one (edge shape, other edges of the element, how common it is),
  ticks the confident ones; one click adds them. Edge onsets for every shell from the Gatan EELS Atlas (via exSpy).
- **Edges**: K, L2,3, M4,5, N4,5 … edges from the element list, periodic table or automatic search, power-law background (log-log least
  squares or two-area), maps of the background-subtracted signal, jump ratio and background exponent.
- **EFTEM maps** (Modules menu): jump ratio, three-window elemental map (+ map of r), log-ratio thickness from open
  energy-filtered images.
- Checked against exSpy 2.6 (identical t/λ rule; Fourier-log r = 0.999; edge maps r = 0.994) — see `docs/EELS.md`.
  `--selftest` gains 12 EELS checks (61 in total).

### General
- **Two views in one tab.** Image tabs: *Side view* (right-click, or View › Side view, Ctrl+Shift+V) shows a live
  processing result next to the image: the FFT of the selection, a filter, denoising, CLAHE, edges, a threshold …;
  *Open as tab* turns it into an editable processed tab. Workspaces: EELS *Two maps* (own map list, shared pixel /
  region), EDX *Two views* (colour mix + one map at full size), in situ *Two views* (two detectors or raw vs filtered,
  frame-locked). Both halves zoom and pan together.
  The right half can also show **any image open in another tab** (any experiment; for workspaces the map shown there),
  e.g. HAADF next to BF, or the EELS thickness map next to the ADF survey image. Image tabs follow the other tab live.
- **One window.** Double-clicking more files in the file manager adds them to the OpenTEM window that is already open
  (it comes to the front) instead of starting another OpenTEM. Several files opened at once also land in one window.
  `opentem --new-window` (or `OPENTEM_NEW_WINDOW=1`) still starts a separate window. Linux menu entry now passes all
  selected files (`%F`).

### Documentation
- Manual: new chapter "EELS and EFTEM"; new sections "Filters" and "Several detectors and cameras" in the In situ chapter;
  new worked example "Thickness maps from EELS and EFTEM" (step by step, with an EELS vs EFTEM slit-width check).

## 0.1.0 — 2026-11-27
First public release.
