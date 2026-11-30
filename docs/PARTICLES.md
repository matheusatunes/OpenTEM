# Bubbles, voids, precipitates & grains (Modules menu)

Port of BubbleScope (Python/Tk, by M. A. Tunes) into OpenTEM, in C++.
It **never opens by itself**: only from the menu bar.
- **Modules ▸ Bubbles, voids, precipitates & grains — current image** (Ctrl+Alt+B): the selected image tab, or its live crop
  (frozen when the module opens).
- **Modules ▸ … — open PNG / JPG / TIF image…**: exported micrographs. These have no calibration, so measure the burnt-in scale bar.

Code: `src/core/Particles.*` (no GUI: segmentation, measurement, statistics, ASTM E112) and `src/ui/ParticleTab.*` (workspace,
histogram figure, exports). It adds no dependencies, only about 0.5 MB to the binary.

## Workflow (same as BubbleScope)
1. Mode: Bubbles / voids · Precipitates · Grains (ASTM E112).
2. Calibration is read from .emd/.dm; for raster images use *Scale bar…*: click both ends of the bar, type its length.
   A nearly horizontal bar snaps to horizontal.
3. Region: Rectangle (drag), Polygon (click corners, click the first one or press Polygon again), Whole image.
4. **Run detection** (Ctrl+R). **Show** and the **threshold offset** sit in the bar above the image and in the menu bar
   (Modules › Particle analysis — current tab: Alt+1/2/3 show, Alt+Up / Alt+Down offset ± one step, Alt+0 reset). After the first run, results follow every setting (Live update). Detection runs in the
   background; changes made while it runs are queued, so the interface never blocks.
5. Clean up: Delete object (click), Add object (click centre, then edge), Ctrl+Z. Edits are counted in the exports.
6. Histogram tab (log-normal MLE fit, mean/median lines, statistics box, font / size / bold / line width; font defaults to
   Roboto Condensed and is remembered) and Results tab (summary + table; the table shows the first 3000 objects, the CSV has all of them).
7. Export: CSV (per object), summary TXT (with every parameter as JSON), histogram PNG 300 dpi / PDF / SVG (6.4 × 4.8 in),
   annotated image PNG, settings JSON (save/load = the same recipe for a whole series). The last settings are remembered.

## Algorithms (identical to BubbleScope unless noted)
- Signal: image − Gaussian(σ_bg) (scipy reflect border, truncate 4σ), Gaussian smoothing, polarity, divided by its σ within the region.
- Thresholds: Otsu, Yen, Triangle (skimage, 256 bins), Li (iterative, on a 4096-bin histogram), mean, percentile, + offset in σ.
- Fill holes (4-connected background), closing / opening with skimage `disk(r)`, remove objects < min area (4-connected),
  split touching objects (distance-transform peaks, Chebyshev min. distance, watershed), drop objects touching the region edge.
- Measurement = skimage regionprops: area, ECD, major/minor axis (inertia tensor), orientation, perimeter (4-neighbourhood
  weighted), circularity 4πA/P², solidity (convex hull of pixel corners, pixel centres counted).
- Grains: Sobel / direct / tophat / Frangi boundary map, threshold, closing, Zhang–Suen thinning, seeds = 4-connected interior
  regions ≥ min seed area, watershed on the boundary map. Jeffries counting (edge grains ½), planimetric and intercept G
  (E112 constants), 95 % CI with Student t, %RA, warnings (< 50 intercepts, %RA > 10 %, G outside −3…14).
- Precipitates: equiaxed / elongated at an aspect cut, axial circular statistics for alignment (R, mean angle), number density
  with the t + d correction, volume fraction with a prolate / sphere / oblate model.

### Deliberate differences from BubbleScope
- **Split touching objects really splits.** In BubbleScope `apply_shape_filters` relabels with `measure.label(lut[lab] > 0)`,
  which merges watershed-split neighbours back into one object (1781 split objects → 346 reported on the 770 kx HAADF sample).
  OpenTEM keeps the split ids.
- **Min. area keeps objects of exactly that size** (skimage < 0.26 behaviour and the BubbleScope README: "keep it at ≥ 6 px").
  scikit-image 0.26 maps the deprecated `min_size` argument to an inclusive cut (≤), so a BubbleScope run on a new
  Python install also removes objects of exactly min-area pixels.
- A blob whose seed lies too close to a stronger seed in a *different* blob keeps its own label; skimage drops it.

## Validation against BubbleScope (scikit-image 0.26, pre-0.26 min-size semantics, split off)
| image (BubbleScope `input files`) | BubbleScope N / mean ECD | OpenTEM N / mean ECD |
|---|---|---|
| Sample1-b | 5 / 38.886 | 5 / 38.886 |
| Sample4-b - Icaro | 140 / 6.3164 | 140 / 6.3164 |
| Precipitates/…390 kx HAADF (precipitate mode) | 150 / 7.4515 | 150 / 7.4515 |
| 20260821 … 770 kx HAADF | 145 / 4.4068 | 144 / 4.4023 |
| Figure_He_650oC | 3660 / 6.6446 | 3650 / 6.6425 |
| grains: 20251207 … 28500 x Ceta | G 23.92 / 21.30 | G 23.88 / 21.29 |
| grains: 20251202 … 14000 x Ceta | G 22.12 / 18.97 | G 22.11 / 18.97 |
The thresholds are identical to 4 digits. The remaining ≤ 0.3 % difference in N comes from single objects at the
circularity / solidity cut.

## Speed (16 threads, 4096 × 4096 = 16.7 MP, whole frame)
| | BubbleScope | OpenTEM |
|---|---|---|
| bubbles, Si He-implanted 0001.dm3 (28 800 objects, split on) | — | 0.77 s segment, 0.9 s with measurement |
| bubbles, 1024² HAADF sample (split on) | 0.9 s | 0.22 s |
| grains, 28500 x Ceta PNG | 12.5 s | 0.9 s |
How: everything runs on the region's bounding box only. Labelling is run-length union–find; small-radius morphology uses
shifted rows; the distance transform is exact (Felzenszwalb); Gaussians are separable and vectorised; splitting runs per blob
in parallel and floods only blobs with ≥ 2 seeds; the watershed queue starts from the seeds' frontier pixels only
(identical result to queueing all seed pixels). `PT_PROF=1` prints per-step timings.

## Test mode
`--particleui image outdir` (`.emd`, `.dm3/.dm4`, PNG/JPG/TIF): builds the workspace off-screen, runs, prints the summary,
writes `_objects.csv`, `_summary.txt`, `_histogram.png/.pdf`, `_annotated.png`, `_ui.png`. Env: PT_MODE=bubbles|precip|grains,
PT_JSON=settings.json, PT_SET='{"bubbles":{"thr_offset":0.5}}' (merged), PT_ROI=x,y,w,h, PT_NMPX, PT_REPEAT, PT_W, PT_PROF.
Python reference scripts used for the table are not in the repo; they import BubbleScope's `bs_core` / `bs_grains` from OneDrive.

## Known limits
- Grain mode inherits BubbleScope's single global threshold on the boundary map. In bright-field images grains of similar
  brightness have weak boundaries and merge (e.g. `bubble sizes/grain sizes/20251110 0907 Camera 150 kx Ceta.emd`: the dark
  grains separate, the bright ones become one region). Ideas: gradient normalised by local contrast, hysteresis threshold,
  a hand tool to draw / erase boundaries. Orientation mapping (4D-STEM ACOM) is the real fix.
- Projected sizes depend on defocus (Fresnel fringes); swelling assumes spheres and no overlap in projection.
