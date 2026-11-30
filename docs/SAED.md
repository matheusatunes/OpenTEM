# SAED indexing

Crystallographic indexing of selected-area electron diffraction patterns inside OpenTEM.

## Opening
- Every image with a reciprocal-space calibration (Velox diffraction images) gets a **"SAED: …"** tab.
- Any other image (e.g. an FFT of an HRTEM image): **Analysis › Index diffraction pattern (SAED)…** (Ctrl+Shift+I).
  Uncalibrated images ask for the pixel size in nm⁻¹/px.

## Calibration & centre
- Calibration = Velox pixel size × **correction factor**. After indexing a known phase, **Apply fitted scale** adopts the
  scale found; **Remember for this setup** stores it per detector · camera length · voltage (QSettings `saed/cal/…`) and it
  is applied automatically to later patterns with the same setup.
- **Centre:** *Auto* uses inversion (Friedel) symmetry — works with a beam stop. Spot detection refines it from Friedel
  pairs; ring detection refines it for maximum ring sharpness. *Click to set* snaps to the clicked spot.

## Phases
- **Load CIF…**: standard / ICSD / COD CIFs (cell, symmetry operators `_symmetry_equiv_pos_as_xyz` or
  `_space_group_symop_operation_xyz`, atom sites with occupancy and Uiso/Biso). The full cell is generated from the operators.
- **COD search** (Crystallography Open Database, crystallography.net, needs internet): type
  - a formula: `TiB2`, `Fe2O3` (converted to Hill order),
  - elements: `Ti B` (all structures with exactly these elements),
  - a name: `corundum`, `titanium diboride`,
  - or a 7-digit COD ID.
  Double-click a result to import. CIFs are cached in `~/.local/share/OpenTEM/cif/` (offline re-import).

## Unknown / multiphase samples
**Find phases** (expand the group): give the elements that may be present (or **From EDX** — add light elements
EDX cannot see, e.g. Li). Candidates come from your library + installed packs (instant, exact) and from COD
(one query per element combination up to "≤ elements/phase"; cached so the next search is instant/offline).
COD candidates are ranked from cell + space group (lattice-allowed rings; coincidences in crowded regions count
less). Tick the plausible ones → **Add ticked & index**: missing CIFs are downloaded into your library, then
multi-phase indexing runs.

- **Rings – Multi-phase** (default): phases are added while they explain more rings *and* show their strong
  rings; all share one calibration. Each ring lists its owner phase and other phases that also have a ring there;
  look-alike phases (e.g. isostructural NMC / NCA / LCO) are shown as alternatives (≈) — decide with EDX or spots.
- **Spots – Several grains / phases**: spots not explained by the best zone axis are indexed again (≤ 4 grains).

## Phase packs
**Packs…**: named sets of phases for a material system. Built-in: **Battery black mass** (29 phases: LCO, LNO,
NMC111, NCA, LMO, LFP, graphite, Si, Al, Cu, Li2CO3, LiF, Li2O, LiOH, Li3PO4, LiAlO2, Ni, Co, Ni/Co/Mn/Cu/Al/Fe
oxides) — structures ship with OpenTEM, no internet needed. **Save current candidates as pack…** makes your
own pack for any system (alloys, slags, catalysts…); packs live in `<library>/packs/`.

**Aluminium alloys** (43 phases), grouped by alloy series:
- 2xxx: θ″ (GP-II), θ′, θ Al2Cu, S Al2CuMg, σ Al5Cu6Mg2
- Al-Li: δ′ Al3Li, δ AlLi, T1 Al2CuLi, T_B
- 6xxx: β″ Mg5Si6, β′ Mg9Si5, U1, U2, β Mg2Si, Q
- 7xxx: η′, η MgZn2, Mg4Zn7, Mg2Zn11, Mg21Zn25
- crossover alloys: the T-phase Mg32(Al,Zn)49, in a Zn-rich and an Al-rich version
- 5xxx: β Al3Mg2, γ Al12Mg17
- Fe/Mn/Si constituents: Al13Fe4, Al6Mn, Al7Cu2Fe, β-AlFeSi, α_H-AlFeSi, cubic α-Al(Mn,Fe)Si (Mn- and Fe-rich), π
- dispersoids: Al3Zr (L1₂ and D0₂₃), Al3Sc, E-Al18Mg3Cr2
- grain refiners: Al3Ti, TiB2
- oxides: Al2O3, MgAl2O4, MgO
- plus Al and Si

The η1–η12 variants are orientation relationships of η with the matrix, not separate structures. There is no
established η″ structure.

The pack's sources:
- COD CIFs, public domain.
- ICSD CIFs, named `ICSD_<code>.cif`. These are licensed and only allowed because OpenTEM is not distributed publicly.
- Idealised models (key `BV_…`, source "Model (OpenTEM)") for phases with no deposited structure: θ″, θ′, δ′, δ,
  L1₂ Al3Zr, Al3Sc and D0₂₂ Al3Ti. They are written by `tools/make_al_metastable_cifs.py`, and their atom
  positions are unrelaxed.

Not included yet, for lack of a CIF: Al20Cu2Mn3, Ω, B′, T-Al6CuMg4, Al3Ni, Al7Cr.

## Spots (single crystal)
1. **Auto-detect spots** (beam stop masked, saturated blobs merged) or click to add/remove spots (snaps to the centroid).
2. **Index spots**: for several pairs of inner spots, all reflection pairs whose |g| ratio and angle match are tried; each
   candidate gives an orientation, is refined (2-D rotation + scale) and scored on *all* spots.
   Ranked by matched spots, then rms error; symmetry-equivalent zones are merged.
3. Select a solution: simulated zero-order Laue zone pattern (spot size ∝ √I) with hkl labels and the zone axis drawn on the image;
   measured spots get their hkl in the table.
- Tolerances: |g| %, angle °, calibration %. **Calibration unknown** runs a scale-free search (ratios + angles) then re-indexes
  at the scale found.

## Rings (Debye–Scherrer / nanocrystalline)
1. **Detect rings**: rotational average (0.5 px bins) → peaks over a rolling-minimum background; click to add/remove rings.
2. **Index rings**: each phase's {hkl} families (coincident rings labelled e.g. `333/511`) are matched within the tolerance,
   with a least-squares calibration fit; phases are ranked by rings matched, then rms.
3. Select a phase: calculated rings + labels on the image and as markers on the profile plot (right-click → CSV/TXT export).

## Display
- **Status light** (top of the panel, and a LED on the tab): green = indexed, amber = partially indexed, red = not indexed /
  weak fit, grey = not tried yet. Hover for details.
- **Labels**: hkl on indexed spots (default), hkl + d, hkl on all simulated reflections, spot numbers, or none; label size.
- **Info box**: phase, space group, lattice parameters, zone axis / rings, fit quality, and lattice parameters implied by the
  pattern (or a calibration warning).
- **Auto-index**: detect spots + index in one click.

## Export
- **Save labelled pattern (PNG)…** (or Ctrl+C): the pattern as shown, with labels, info box and scale bar.
**Export indexing results (CSV)**: calibration, centre, phases, spots (g, d, angle, hkl), solutions, rings and per-phase
assignments.

## Physics notes / limits
- Positions and systematic absences are exact (lattice + symmetry). Intensities are kinematic |F|² with a screened-Coulomb
  (Lenz–Wentzel) electron scattering factor and Debye–Waller factor — good for ranking and drawing, not quantitative
  (real SAED intensities are dynamical; forbidden spots can appear by double diffraction).
- Only the zero-order Laue zone is simulated. Spot indexing has a 180° / mirror ambiguity inherent to a single pattern.

## Code
`src/core/Crystal.*` (CIF, structure factors, indexing), `src/core/Saed.*` (centre, spots, rings, profiles),
`src/ui/SaedTab.*` (workspace, COD client). CLI checks: `opentem --saedtest pattern.emd phase.cif …`.
