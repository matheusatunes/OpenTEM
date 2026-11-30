# 4D-STEM / SPED workspace

Opens scanning (precession) electron diffraction datasets and makes virtual bright and dark-field images,
strain maps, and phase and orientation maps. Open a `.blo`, `.mib` or ARINA `.h5` file with File › Open, by double-clicking it, or with
Modules › 4D-STEM / SPED. The dataset is memory-mapped, so a 17 GB file opens at once. The first pass reads every
pattern once to make the mean and maximum patterns; this takes 2–10 s from the page cache, longer from a cold disk.

Supported formats:
- **NanoMegas / ASTAR block files** (`.blo`, 8- or 16-bit, e.g. ScanDpa with a QD Merlin).
- **Quantum Detectors Merlin** (`.mib`, single chip or quad, `U08` / `U16` / `U32` frames).
  - Each frame has its own ASCII header; the pixels are big-endian. 8-bit frames are read in place, 16- and 32-bit
    frames are byte-swapped on the fly (32-bit counts above 65535 are clipped).
  - The file is memory-mapped; the frame size and count come from the first header (the second and last frame
    headers are checked).
  - The scan size is not stored: a square scan is assumed when the pattern count is a square number, otherwise
    set width × height in the Dataset box. Calibration and scan step are not stored either.
  - Raw-mode (`R64`) and 1-bit (`U01`) files are refused with a message (not supported yet).
  - Exposure, counter depth, threshold 0 and the first frame's time stamp are shown in the properties.
  - Tested on two Merlin SPED scans (256 × 256 px, U16, 12-bit counter): 600 × 600 (47 GB) and 512 × 512 (34 GB).
    On the 47 GB scan from an external SSD: statistics 84 s, a virtual image ≈ 83 s (disk-bound), Bragg peaks in
    every pattern 88 s.
- **Dectris ARINA / EIGER NeXus HDF5:** open the `*_master.h5`, or any `*_data_NNNNNN.h5` (its master is used, so
  all data files load together).
  - The frames are bitshuffle-LZ4 compressed (HDF5 filter 32008). OpenTEM decodes them itself, on the fly and
    in parallel; no HDF5 plugin or extra library is needed.
  - The data files are memory-mapped. Each frame's compressed block is located once when the file opens: the first
    and last come from the HDF5 index, the rest by walking the file. The walk is checked against the index, with an
    exact fallback.
  - The scan size is not stored: a square scan is assumed when the pattern count is a square number.
  - The reciprocal calibration and the scan step are not stored either: enter them in the Dataset box. Both are
    remembered per file.
  - The detector pixel mask is read from the master file.
  - Tested on Zenodo 8354219 (DRCN5T:PCBM nanobeam scan, 1,000,000 patterns of 96 × 96 px, 1.7 GB compressed,
    18 GB raw). From the page cache: statistics 5 s, a virtual image 4–5 s, Bragg peaks in every pattern 51 s,
    memory ≈ 2 GB. The header gives
the scan size, step, pattern size, beam energy and the acquisition notes (precession angle, calibration). Other
formats (Velox 4D EMD, EMPAD, py4DSTEM HDF5) can be added on the same dataset interface (`src/core/FourD.*`).

## Layout
- **Left: maps.** *Maps* chooses 1, 2, 3, 4 (2 × 2) or 6 (3 × 2) panels, each with its own map list (e.g. VBF, εxx,
  εyy, εxy side by side).
  - The panels zoom and pan together.
  - A click in any panel selects that position everywhere, and a drawn region appears on all panels.
  - The active panel (highlighted, the last one clicked) is what Display Settings and *Save › Current map* act on.
  - *File › Export* makes a figure of all visible panels plus the pattern.
- **Real space.** The map chosen in *Map* (virtual images, strain, phase, orientation …). Click a position
  to show its pattern. Tick *Draw region* and drag a rectangle to get the mean pattern of that region; the region
  also serves as the strain reference.
- **Middle: diffraction.** Show the mean pattern, the maximum pattern, the pattern at the selected position, or the
  mean of the drawn region. Overlays:
  - detector (yellow; cyan for dark-field spots)
  - detected peaks (red)
  - fitted lattice with g1 / g2 (green / blue)
  - simulated pattern of the phase and orientation found (gold), labelled with phase, zone axis and score
  
  Right-click › *Index as diffraction pattern* sends the shown pattern to the SAED workspace.
- **Right: controls.** Below them is a progress bar with Cancel.

## Analysing a region only
Tick *Draw region*, drag a rectangle on the map, and tick **Analyse region only**. *Compute strain maps* and
*Compute phase & orientation maps* then process only the patterns inside the rectangle:
- **Peaks.** Bragg peaks are found only there, unless whole-scan peaks already exist; then they are reused.
- **Display.** Outside the region the maps are dimmed and the region is outlined (dashed), on screen and in saved PNGs.
- **Strain reference.** The median of the analysed region, unless the reference is set to a drawn region.
- **Phase fractions** refer to the region.

On the 7075 test scan a 30 × 30 region takes 0.4 s for peaks + strain and 0.4 s for three phases.

## Dataset checks done automatically
- **Bad detector pixels.** Chip-gap rows and columns of hybrid-pixel detectors (e.g. the 2 × 2 Merlin quad cross,
  which reads ≈ 1.7× too bright), and dead or hot pixels, are found from the mean pattern. They are replaced by the
  mean of their good neighbours in every pattern used for peaks and displays, and left out of virtual detectors.
- **Repeated scan lines.** If patterns half a row apart are as similar as neighbouring patterns, each scan line was
  recorded twice. The workspace then uses the first copy: width = file width / 2, row stride = file width. You can
  change *Scan W × H, row stride* and press *Apply*.
- **Drop-out patterns.** Positions with < 70 % of the total intensity of their neighbourhood (detector read-out
  drop-outs) are replaced by the median of their neighbours in virtual images. You can switch this off with
  *Repair drop-out patterns*.

## Virtual detectors
- **Bright field:** a disk on the direct beam. The default radius is 1.15 × the central-disk radius.
- **Annular dark field:** an annulus. Default 2.5 × the disk radius to 45 % of the pattern.
- **Dark field (selected spots):** a disk on one or several Bragg spots (VDF of precipitates, twins or variants).

Click the pattern to move the detector; it snaps to the nearest spot within 8–10 px. In dark-field mode,
Shift+click adds a spot and Ctrl+click removes the nearest one. The image updates live: about 0.01 s for a bright
field and 0.3 s for an annulus on 16 k patterns from the page cache.

## Bragg peaks
Each pattern goes through these steps:
1. The pattern is binned 2× and smoothed with a Gaussian (σ = *Smoothing*).
2. A local background (box mean) is subtracted.
3. Local maxima more than *Threshold* Poisson σ above the background are kept. For mean patterns the noise is
   scaled by the number of patterns averaged.
4. Peaks closer than *Min. separation* are suppressed.
5. Each peak is refined at full resolution as a background-subtracted centroid inside 3.5 px, with its integrated
   intensity.

Up to *Max. peaks / pattern* of the strongest are kept. Tick *Peaks* above the pattern to check the settings on the
shown pattern before running all patterns (about 6 s for 16 k patterns of 512 × 512).

## Strain
1. **Reference lattice.** *Auto lattice* takes the two shortest lattice vectors (Gauss-reduced) that index the
   strong spots of the mean pattern. Predicted spots that are missing are penalised, so a too-fine lattice loses.
   Or use *Pick g1* / *Pick g2* and click the spots; the pick is then least-squares refined against the mean pattern.
2. **Fit every pattern.** Each pattern's direct beam is the strongest peak near the reference origin. Peaks within
   *Fit tolerance* × |g|min of a lattice point are assigned. Origin, g1 and g2 are then least-squares refined
   (weights √I, 3 passes), and at least 4 matched spots are required.
3. **Strain.** The reference is the median lattice of the whole scan, or of the drawn region. In 2-D,
   F = (G₀ G⁻¹)ᵀ, where G holds the reciprocal basis vectors (x right, y up on the pattern). Then
   ε = sym(F) − I, and the rotation is atan2(F₂₁ − F₁₂, F₁₁ + F₂₂), counter-clockwise positive.
   - *x axis*: the angle of the strain x axis from the pattern x axis, or *x ∥ g1*.
   - The axes are those of the diffraction pattern. When you compare with the image, allow for the scan-to-pattern
     rotation of your microscope.
   
   Maps: εxx, εyy, εxy, dilatation, lattice rotation and matched spots. The colour range is ± the value you set.

## Phase and orientation
Phases come from the CIF library (*Library…*), a phase pack (*Pack…*, e.g. Aluminium alloys; you tick the phases
to use) or CIF files (*CIF…*, which also stores them in the library).

**Templates.** For every ticked phase, kinematic zero-order zone patterns are simulated over the beam directions
of one fundamental zone (Fibonacci sphere, spacing *Template step*):
- **Laue group.** Found from the structure factors: integer cell symmetries that are orthogonal and keep every
  strong |F|² unchanged, plus Friedel's law. This also works for model CIFs that list all atoms without symmetry
  operators.
- **Excitation.** A reflection is excited when its excitation error is below |g|·tan(precession angle) +
  0.012 1/Å + λ|g|²/2.
- **Weights.** √|F|², scaled by how far the reflection is from exact excitation.

**Matching.** Each pattern's peaks (√I weights, direct beam excluded, |g| ≤ *g max*) are correlated with each
template in polar coordinates. The in-plane rotation is searched in 1° bins and then refined. The position
tolerance is 0.015 1/Å + *Tolerance* × |g|, which allows a few % of lens distortion or calibration error.

Outputs:
- **Score:** normalised correlation, 0–1.
- **Phase reliability:** 1 − (best score of another phase) / (best score).
- **Maps:**
  - phase (with % per phase; patterns below *Min. score* are shown black)
  - orientation: beam direction in the crystal, IPF colours. Cubic: standard triangle 001 red, 101 green,
    111 blue. Other phases: azimuth → hue, tilt from c → saturation.
  - match score
  - phase reliability
  - in-plane rotation

**Speed.** The search runs on the CPU (all cores, OpenMP):
- Each template keeps its 60 strongest reflections. Large cells such as the T-phase otherwise have hundreds, which
  a measured pattern (≤ 60 peaks) never shows.
- *Fast (neighbour-guided)*, on by default:
  1. Each pattern starts from the neighbouring pattern's orientation and moves to better neighbouring directions
     (templates within 2.2 × step).
  2. The other phases are screened on a 3 × step grid and refined only if they come within half of the best score.
  3. Where the score drops by more than 15 % (grain or phase boundary), the full search runs.

  Untick it for the full search of every pattern.

7075 test, 16 384 patterns, 8 phases (Al, η, η′, two T-phase versions, S, Al₇Cu₂Fe, E, Mg₂Si; 6881 templates):

| Search | Time |
|---|---|
| Before these changes | 270 s |
| Full search, 60-spot cap | 118 s |
| Fast | 25 s |

Fast and full agree on the phase for 99.8 % of patterns and on the template for 94.6 %; the rest are neighbouring
directions with nearly equal scores (mean score ratio 0.994). Reliability is exact up to 50 % and a lower limit above
that.

**Calibration.** *Index mean pattern* matches the mean pattern (or the region mean, if shown) against the ticked
phases. It searches the calibration within ± *Calibration search* (default ± 25 %) and refines it by least squares on the
matched spot radii. The value is remembered for the file. Phase identification by
geometry depends on the calibration: with a free scale, all phases with the same lattice type and zone fit equally
well. Check that the refined calibration stays close to the known one for your camera length.

**Checked** on simulated patterns (Al, MgZn₂, θ-Al₂Cu, S-Al₂CuMg; 1 % calibration error, ±0.75 px noise, 15 %
missing spots, extra spots):
- phase right 31 of 32 times
- zone axis right 29 of 32 times (within 2.5°)
- simulated spots back on the measured ones within < 1 px, 30 of 32 times

The misses are sparse high-index zones (e.g. ⟨123⟩), the usual weak point of template matching.

## Precipitates in a matrix
When a precipitate shares (part of) the matrix lattice, e.g. θ′-Al₂Cu or δ′-Al₃Li in Al, its zone patterns contain every
matrix spot plus a few of its own. Plain template matching then prefers the precipitate on pure matrix patterns, and weak
precipitate spots next to strong matrix spots are drowned. Three options handle this (right-click a phase):

- **Matrix phase.** Per pattern the matrix orientation is found first and the measured spots on matrix positions are
  removed. The other phases are scored on the remaining spots only; template spots that fall on matrix positions do not
  count against them. With fewer than two remaining spots, or a best score below *Min. score*, the pattern is matrix.
  The full search is used (no neighbour seeding).
- **Allowed zone axes…** Beam directions are limited to cones (default ± 3°) around the given zone axes and their
  symmetry equivalents, sampled 3× finer than the template step. Use the orientation relationship with the matrix, e.g.
  θ′ viewed along [001]Al: [001] (face-on) and [100] (edge-on). This is needed for pseudo-cubic phases: θ′ has
  c ≈ a√2, so its [001] and [110] patterns put spots in almost the same places.
- **Clean isolated pixels (3 × 3 majority)** in the panel. Each pattern takes the phase that is most frequent among its
  neighbours when that phase occurs more often than its own. It can be switched on and off after matching.

- **Duplicate (separate orientation variant)** adds the same CIF again with its own label, colour and zone axes, so
  e.g. θ′ face-on ([001]) and θ′ edge-on ([100]) get their own colours in the phase map.
- For files without metadata (Merlin `.mib`), set **Calibration**, **Beam energy** and **Precession** in the dataset box.

**Colours ▾** applies any palette (built-in collections and your own palette files, as in the EDX tab) to the phases.

### Benchmark: Thronsen et al., Ultramicroscopy 255 (2024) 113861
SPED of an Al-Cu-Li alloy (T₁ and θ′ in Al, beam along [001]Al; Medipix `.mib`, 200 kV, 1.04°, 0.00952 1/Å per px), data
set A = first 512 × 512 positions, scored pixel by pixel against the paper's ground truth (classes Al, θ′ edge-on,
θ′ face-on, T₁). Paper CIFs; T₁ zones [4 0 1], θ′ zones [001] and [100].

| Method | Accuracy |
|---|---|
| Paper: neural network / NMF / vector matching / template matching (pyxem) | 99.04 / 98.50 / 98.46 / 98.25 % |
| OpenTEM, plain template matching | 11.2 % |
| + matrix phase + allowed zone axes (Min. score 0.10) | 97.3 % |
| + 3 × 3 clean-up | **98.4 %** |

Min. score 0.15 instead of 0.10 gives 97.3 % with the clean-up. Phase/orientation matching of all 360 000 patterns:
9 s (16 threads). Remaining errors are mostly precipitate edges, plus edge-on θ′ (75 % recall: thin plates, one or two
pixels wide).

## Phase labels
Every phase has one display label, used everywhere it appears:
- the phase list
- the map legend
- the simulated-pattern label
- the info line and Properties
- the CSV and saved PNGs

The label is the phase symbol plus the formula with subscripts, e.g. **η MgZn₂**, **η′ Mg₄Zn₁₁Al**,
**T Mg₃₂(Al,Zn)₄₉ – Zn-rich**, **θ Al₁₃Fe₄**, **Al**:
- For CIFs from a phase pack (matched by library key or CIF file name), the pack's metallurgical name is used,
  without remarks in parentheses.
- Otherwise the label comes from the CIF formula: integer, or reduced. Long non-stoichiometric formulas use the CIF's
  short chemical name.
- Space groups are written as Hermann–Mauguin symbols with screw-axis subscripts (P6₃/mmc).

The phase list shows two lines per phase: colour swatch and label, then the space group, cell and source in grey.
- Double-click to rename. Digits in formula words become subscripts automatically ("MgZn2" → "MgZn₂"; "T1" stays).
- Right-click for *Colour…*, *Reset label* and *Remove*. Renaming or recolouring updates the maps immediately; the
  templates are not rebuilt.
- Duplicate labels get "(2)".

The phase map legend, the orientation key ("Beam direction" + phase) and the simulated-pattern label share one
style: dark rounded plate, swatches with a light border, small-caps titles, area fractions right-aligned. It is the
same on screen and in saved PNGs. "Not indexed" has a dashed swatch.

## Displays
- Numeric maps show a colour bar with values and units at the top right.
- Strain, diverging and colour maps put the scale bar on a dark plate, so it stays visible on white strain colours.
- Phase maps list each phase with its area fraction. Orientation maps show the IPF colour key.

## Saving
- **Save › Current map:** PNG enlarged to ≥ 512 px with scale bar and colour bar (phase legend / IPF key for
  colour maps), plus a 32-bit TIFF of the values.
- **Save › All maps:** every map, the shown pattern, and a CSV with one row per scan position: all numeric maps
  plus phase, zone axis, in-plane rotation, score and reliability.
- **File › Export:** figure with the current map and the pattern (with overlays).

## Test modes
- `--fourdtest file.blo [phase.cif …]`: core checks and PNGs.
  - Environment: `FD_OUT`, `FD_THR`, `FD_STEP`, `FD_CAL`, `FD_CALRANGE`.
  - `FD_LAYOUT=header` keeps the file layout.
  - `FD_SCREEN=1` scores every CIF against the mean pattern.
  - `FD_DIR=u,v,w` scores one zone.
- `--fourdtest synth a.cif b.cif …`: synthetic orientation and phase recovery test.
- `--fourdui file.blo outdir [phase.cif …]`: the whole workspace off-screen (never shown). Runs every step, saves
  all maps, the CSV and rendered views.

## Limits
- Intensities are kinematic. Precession makes them more kinematic, but strong dynamical effects and thickness
  variations still affect scores. Geometry (positions) carries most of the information.
- Isostructural phases with similar cells, and different phases with the same projected net at a free
  calibration, cannot be separated by geometry. The reliability map shows where this matters.
- Only one phase or orientation per pattern; overlapping crystals give the stronger one.
- Orientation precision is limited by the template step (≈ 1.5°). The in-plane angle is refined continuously.

## Example: AA7075 (`ROI1_100dir_30ms.blo`)
- **Matrix.** Al ⟨233⟩ (≈[3 3 2]). Strong spots 0 2 −2 and 3 −1 −1 at 90°, |g|² ratio 11 : 8; (1, 1) = 3 3 −1.
- **Search.** Over every orientation at 0.5°, ⟨233⟩ scores 0.52. ⟨111⟩, ⟨011⟩, ⟨112⟩ and ⟨122⟩ score ≤ 0.31.
- **Calibration.** 0.01223 1/Å per px, 18.9 % above the file value (0.0102848). From the 022 and 311 spacings:
  0.01214 / 0.01219; the 0.4 % difference is pattern distortion.
- **Tilting.** [233], [111] and [011] all lie in the zone of [0 1 −1], the g1 (0 2 −2) direction in the pattern.
  Tilting about g1 by ≈ 10° reaches [111] and by ≈ 25° the other way reaches [011], the usual zones for η′ / η
  variants.
- **Precipitates.** The weak extra spots and the two large particles do not index uniquely against the 7xxx phases
  (best scores 0.29–0.43, high-index zones). With a matrix far from a precipitate zone they are not identifiable
  from this scan.
