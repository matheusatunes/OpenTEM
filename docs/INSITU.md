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
- Label: any log channel (temperatures first), time (log or video), frame number; position (corners, centres, custom X/Y or *Place…*
  by clicking), size (% of image height), colour, dark box. Drawn identically on screen and in exports.
- Drift: phase correlation (frames binned to ≤ 512 px, Hann window, sub-pixel peak) against a key frame that is
  renewed when the structure has changed; every n-th frame, interpolated; optional smoothing; optional tracking
  rectangle. Correction is bilinear and crops to the area common to all frames of the export range.
- Export: MP4 (H.264), WebM (VP9), GIF, AVI (MJPEG) via ffmpeg, or PNG frames; frame range, every n-th frame,
  output frame rate, resolution (100/75/50/25 % or width), quality; speed-up vs real time shown; progress + cancel.

## Tested (FS40117 chip 4, 1200 °C ramp, 4052 Ceta frames 2048², 34 GB)
Clock sync: video starts at log −258.7 s; heating-onset jump (3, 52 px) found at frames 1764–1770 (log ≈ 5–10 s);
corrected frames before/after the jump line up. The movie ends at log 355 s ≈ 735 °C.
