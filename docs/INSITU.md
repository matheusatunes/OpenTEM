# In situ TEM module (heating)

**Modules › In situ TEM** (Ctrl+Shift+H). Opening a movie (Velox `.emd` series with > 100 frames, or a long Gatan
stack) also adds the **In situ** tab automatically.

## Sources
| Source | Frames | Frame times |
|---|---|---|
| Velox `.emd` image series | read on demand (direct HDF5 chunk reads, ~15–20 ms per 2048² frame) | per-frame camera `TimeStamp` (µs), read in the background with a progress bar; dropped frames from `FrameID` gaps |
| Gatan `.dm3`/`.dm4` 3-D stack | read on demand (one seek per frame) | time-axis calibration (s) or exposure; otherwise 1 s assumed (fix with *Video ends at log time*) |
| Folder of single-frame DM files | `Modules › In situ TEM — open folder of DM frames…` | GMS In-Situ `Hour_/Minute_/Second_` folder names; otherwise frame interval |

DM stacks and DM frame folders are implemented from the format but **not yet tested on real in situ DM data**.

## Heating log (Protochips AXON / Fusion CSV)
Found automatically below the movie folder (e.g. `AXON Data/Raw/FusionAX_001.csv`) or via *Import heating log*.
Columns Time (ms), Notes, Temperature, Current, Resistance, Voltage, Power; header notes give the date, start time and
chip calibration file. Outside the log the first / last values are held (room temperature before the ramp).

## No AXON file? Plain CSV or expressions
- **CSV**: first column the time with its unit in brackets (`Time (s)`, `Time (min)`, `ms`, `h`), then one column per
  quantity as `Name (unit)`, e.g. `Time (min), Temperature (°C), Dose (dpa)`. Comma, semicolon or tab.
- **Expressions** (*Build log from expressions / hand-written points…*): one row per quantity — Name, Symbol, Unit,
  Expression of `t` (seconds on the log timeline; video placed on it by the synchronisation, default start 0).
  Rows can use the symbols of earlier rows. Hover over the button or the Expression column for the tutorial.

  | Want | Expression |
  |---|---|
  | linear ramp, capped | `min(25 + 2*t, 1200)` |
  | ramp in °C/min | `25 + 10*t_min` |
  | hand-written notes | `interp(t, 0,25, 60,150, 300,600)` (straight lines, held outside) |
  | set-points | `steps(t, 0,25, 120,300, 240,500)` |
  | heat, hold, cool | `if(t < 600, 25 + 2*t, if(t < 1200, 1225, 1225 - (t-1200)))` |
  | dose from flux | `flux` = `1e12`; `dpa` = `flux * t * 1e-15` |
  | beam on 0–300 s only | `if(t >= 0 && t < 300, 1e12, 0)` |

  Functions: min max clamp abs sqrt exp ln log10 pow sin cos floor ceil round step if ramp interp steps; operators
  + − * / % ^, comparisons, && || !. Definitions save as `.bvlog` (JSON) and are remembered per movie.

## Synchronisation
*Video starts at log time* / *Video ends at log time* (s). Initial value from the clocks (acquisition PC vs
controller PC). Shift by hand from your notes (e.g. video started 10 s after the log → 10 s), *This frame = …* to
type the log time of the current frame, *Keep the video duration* off to stretch (clock-rate differences, unknown DM
frame interval). Saved per movie.

## Plots, label, drift, export
- Plot buttons (one per log channel: AXON T / R / I / V / P, or your own) toggle the plots vs log time; click a plot to jump to that
  moment; markers show video start / end and the current frame.
- Label: any log channel (temperatures first), time (log or video) in seconds, minutes or hours (the unit also applies to
  the plot axes and readouts; `insitu/timeUnit`, test `IS_UNIT=0|1|2 --insituui`), frame number; position (corners, centres, custom X/Y or *Place…*
  by clicking), size (% of image height), colour, dark box. Drawn identically on screen and in exports.
- Drift: phase correlation (frames binned to ≤ 512 px, Hann window, sub-pixel peak) against a key frame that is
  renewed when the structure has changed; every n-th frame, interpolated; optional smoothing; optional tracking
  rectangle. Correction is bilinear and crops to the area common to all frames of the export range.
- Export: MP4 (H.264), WebM (VP9), GIF, AVI (MJPEG) via ffmpeg, or PNG frames; frame range, every n-th frame,
  output frame rate, resolution (100/75/50/25 % or width), quality; speed-up vs real time shown; progress + cancel.

## Several detectors / cameras (2026-12-03)
- `Movie::open(path, err, series)` takes the chosen series plus every other image series of the same scan (same size
  and frame count) into `Movie::detectors` (names: Velox label, else `BinaryResult.Detector`: BF, DF2, DF4, HAADF,
  BM-Ceta…; DM data: the `Acquisition › Device › Name` camera). `Movie::detector` selects the series `frame()` reads;
  jobs pass it explicitly (`frame(k, det)`, `DriftOptions::detector`). Time stamps come from the first series.
- `Movie::seriesGroups(path, minFrames)`: one series per group of the same size and frame count, longest first. MainWindow
  adds one In situ tab per group of > 100 frames. A TEM camera movie of another size/length therefore gets its own tab,
  and the tab title then lists the detectors.
- Tab: *Data › Detector* combo (only with ≥ 2 detectors; remembered per file as `insitu/files/<path>/detector`); locked
  only while drift/export run (not during the time-stamp scan). Fixed contrast is kept per detector (`m_levels`). Drift is
  measured on the shown detector and applied to all.
- Export › *Detectors*: shown one, or *All detectors side by side* (one panel per detector, black 2 px divider, detector
  name in the first corner not used by the label or scale bar; the label goes on panel 1; detectors without fixed levels get them
  from the first exported frame). File names get `_<detector>` / `_DF4-BF`.
- Tested on the paint-bake STEM movie (1524 20201019 STEM 770 kx DF4-BF.emd, 6.4 GB, 5499 frames 512², DF4 + BF):
  `IS_DET=BF IS_SIDE=1 --insituui` → MP4/GIF/PNG side by side OK. Drift over frames 1700–1900 is 19 px measured on BF
  vs 192 px on DF4 (noisy DF4 tracking), so track on BF. BF median drops from 45 475 (frame 0) to 16 074 (frame 1700):
  fixed contrast from frame 0 turns BF black later, so press *Set contrast from this frame* on a representative frame.
  Ceta movie (FS40117) still one tab, `--insitutest` unchanged; `--selftest` 49 OK.

## Filters (2026-12-03)
- *Filters (screen and export)* group: a chain of the Processing-menu operations that keep the image size (Filters,
  Denoise, Contrast, FFT filters, Morphology, Threshold, Math, local std; not geometry, FFT display, autocorrelation,
  gradient colour wheel, crop). Add filter ▾, ▲ ▼ ✕ Clear, tick box to switch one off; the selected filter's parameters
  appear below (the same ProcessingPanel as the main window), live with a 150 ms debounce. Saved per file
  (`insitu/files/<path>/filters`, JSON).
- Order: frame → drift correction/crop → filters (in the frame loader thread, so playback does not block the UI).
  The frame cache holds the processed frames; `m_gen` is bumped (cache cleared) when drift, filters or detector change.
  A filter change resets the fixed contrast of all detectors (the value range changes).
- *Also use the filters for drift tracking*: `DriftOptions::pre` runs the chain on every tracked frame. On the
  DF4-BF file (frames 1700–1900, DF4): 192 px unfiltered → 44 px with NLM 1.2 σ + CLAHE (BF unfiltered: 19 px).
- Exports apply the same chain to every panel; the export summary lists it. Cost: NLM + CLAHE on 2 × 512² ≈ 70 ms per
  frame (201 frames in 14.6 s).
- Test: `IS_FILTERS="nlm:h=1.2;clahe" IS_FDRIFT=1 IS_SIDE=1 --insituui`.

## Tested (FS40117 chip 4, 1200 °C ramp, 4052 Ceta frames 2048², 34 GB)
Clock sync: video starts at log −258.7 s; heating-onset jump (3, 52 px) found at frames 1764–1770 (log ≈ 5–10 s);
corrected frames before/after the jump line up. The movie ends at log 355 s ≈ 735 °C.
