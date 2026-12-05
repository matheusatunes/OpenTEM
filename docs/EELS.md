# EELS and EFTEM

`src/core/Eels.{h,cpp}` (numerics), `src/ui/EelsTab.{h,cpp}` (workspace), `src/ui/EftemDialog.{h,cpp}` (EFTEM maps from
open images). DM reader: `GatanDM::File::eels` keeps whole EELS cubes / spectra (eV axis) with their tags.

## What it does
| Step | Method | Notes |
|---|---|---|
| ZLP position | maximum in ±50 eV, parabolic sub-channel | per pixel (`zlpMap`) |
| ZLP alignment | shift each pixel's LL **and** HL by −ZLP (linear interpolation, edge values repeated) | Undo keeps the original data; drift map kept |
| Energy resolution | FWHM of the summed ZLP (interpolated half-maximum crossings) | |
| Elastic threshold | first channel after ZLP+1 eV (10 eV window) where the 5-point SG derivative ≤ tolerance; tolerance = largest per-pixel minimum \|slope\| (exSpy `estimate_elastic_scattering_threshold`) | window relative to each pixel's ZLP |
| t/λ | ln(I_total / I_0), I_0 = sum up to the threshold | flagged above 3 |
| λ Iakoubovskii 2008 | 1/λ = 11ρ^0.3/(200 F E0) ln(θc²/θE²), θc = 20 mrad, θE = 5.5ρ^0.3/(F E0) | + α/β correction (exSpy `iMFP_angular_correction`) |
| λ Malis 1988 | λ = 106 F E0/(Em ln(2βE0/Em)), Em = 7.6 Z_eff^0.36 | Z_eff = Σ f Z^1.3 / Σ f Z^0.3 |
| Composition | formula (`TiO2`, `(Ti0.5Al0.5)N`, `Ca(OH)2`), alloy (`Ti-6Al-4V`, balance first), list (`Fe 70 Cr 18 Ni 12`); wt% or at% | rule-of-mixtures density for alloys; ~50 material presets |
| Fourier-log | z = rfft(ZLP up to threshold), j = rfft(Hann-tapered spectrum), irfft(z·log(j/z)) | SSD stays convolved with the ZLP (like exSpy) |
| Fourier-ratio | power-law extrapolation (core 20 ch → +100, LL 100 ch → +100), irfft(G·Jk/Jl)·I0, G = unit-sum Gaussian of the ZLP FWHM | per channel (exSpy normalises G per eV → its result is 1/dE × ours) |
| Background | power law, log-log least squares or Egerton two-area | windows kept clear of lower edges in the table |
| Edge maps | background-subtracted integral, jump ratio (mean post / mean pre), exponent r | no cross-section quantification yet |
| Edge table | onsets, relevance (major/minor) and shape of every shell, Gatan EELS Atlas via exSpy (`src/core/EelsEdges.inc`, `tools/gen_eels_edges.py`) | subshells grouped: L2,3, M4,5, N4,5 … (onset of the lower one) |
| Automatic edge search | `findEdges`: Gaussian smoothing (σ 1 eV) → slope D = d ln I / d ln E (±1.5 eV) → minus running median (±30 eV) → ÷ counting noise (MAD of 2nd differences of the raw spectrum, propagated), rescaled by the robust spread of the whole trace when > 1 (correlated detector noise) → peaks ≥ threshold (6σ), ≥ 10 eV apart, intensity above the extrapolated power law | matching: sharp edges by the steepest point, delayed edges by the start of the rise (+2 % offset); scores × major/minor × element prior × shape (delayed edge rising within < 8 eV ×0.3; sharp edge rising over > 20 eV ×0.5) × other major edges of the element in range found (×1.6) / missing (lower ×0.35, higher ×0.8); weakly matched rises within 30 eV / 10 % after a stronger edge = fine structure, dropped. UI ticks best ≥ 0.3 and ≥ threshold + 2σ |
| EFTEM | jump ratio; three-window (power law through 2 pre-edge images); log-ratio t/λ | energies from DM tags when present |

## Validation (2026-12-03)
Data: `~/Desktop/TEM STEM Data/EELS/STEM SI.dm4` (dual EELS, 80 × 90 × 3456, 0.9 eV/ch, 300 kV, α 25, β 74.5 mrad,
ZLP at about −4.9 eV before alignment). Reference: exSpy 2.6.0 / HyperSpy 2.6.0 (scratch venv, script `compare.py`).

| Quantity | OpenTEM | exSpy | Agreement |
|---|---|---|---|
| ZLP centre (eV), mean | −4.907 | −4.952 | r = 0.94 (exSpy: integer-channel maximum) |
| t/λ, same alignment | 0.9171 | 0.9194 | median \|rel. diff.\| 0.000 %, r = 0.97 |
| t/λ, each program's own alignment | 0.9171 | 0.9061 | 0.6 % (exSpy crops + cross-correlates) |
| λ Iakoubovskii (4.23 g/cm³, 300 kV) | 154.1247 nm | 154.1247 nm | exact |
| angular correction (α 25, β 74.52) | 1.005934 | 1.005934 | exact |
| Ti L2,3 map, two-area vs exSpy `fast=True` | 4940 | 4902 | r = 0.994, 0.8 % |
| Ti L2,3 map, log-LSQ vs exSpy NLLS | 4954 | 4909 | r = 0.980, 0.9 % |
| Fourier-log SSD of the sum, 5–150 eV | — | — | r = 0.9993, area ratio 1.0008, both peak at 18.0 eV |
| Fourier-ratio, Ti L (bg-subtracted sum), 440–600 eV | — | — | r = 0.9977; area ratio 0.902 = dE (normalisation, see above) |

Synthetic (in `--selftest`): ZLP σ 0.6 eV at +1.37 eV ⊗ Poisson sum of a 22 eV Drude plasmon with t/λ = 1 →
ZLP 1.3708 eV, t/λ 0.99993, Fourier-log area/I0 0.99996, SSD peak and shape exact (L1 error 1e-4).

EFTEM three-window maps built from 20 eV energy slices of the same SI vs the SI edge maps (5 × 5 binned):
Ti L2,3 r = 0.86, O K r = 0.84, Al K r = 0.16 (Al K is barely above noise in this scan).

Single spectrum (picker file): after alignment the Ti L3 onset sits at the tabulated 456 eV.

Automatic edge search: whole-scan HL sum → C K 281 eV (18σ), Ti L2,3 455 eV (677σ), O K 531 eV (46σ), all first-ranked
and ticked (In M4,5 second at Ti L thanks to the shape rule); single pixel → Ti L2,3 only; 5×5 region → Ti L2,3 only;
picker spectrum → C, Ti, O ticked + one weak unticked rise. Al K (1560 eV) is below the noise in this scan (not reported).
Synthetic (`--selftest`): power law + C K step + Ti L3/L2 white lines + O K step with Poisson noise → exactly C K,
Ti L2,3, O K; 20 edge-free spectra → 0 confident false edges. Before the photon-noise model (structure MAD as noise)
O K was missed; before self-calibration, single pixels gave 6–8σ false rises at high energy.

Known limits: O K sits on the Ti L2,3 tail in TiO2 → its per-pixel signal is noisy/negative in places (warned in the
UI); no cross-sections (quantification) yet — the open Dirac GOS tables (Zhang et al.) would allow it later.

## Test modes
- `--eelstest file.dm4` (env `EELS_OUT=dir` raw `.f32` maps + CSV spectra, `EELS_EDGES="Ti L2,3;O K;Al K"`,
  `EELS_COMP`, `EELS_RHO`, `EELS_ALIGN=0|1`, `EELS_METHOD=0|1`).
- `--eelsui file.dm4 out.png` — workspace off-screen: align, thickness (Iakoubovskii + Malis), Fourier-log/ratio,
  edges, screenshot (env `EELS_COMP`, `EELS_RHO`, `EELS_EDGES="Ti O Al"` or `auto` (automatic search + add ticked),
  `EELS_MAP`, `EELS_ROW`, `EELS_FOUNDROW`, `EELS_SCROLLEND=1`, `EELS_PX=x,y`, `EELS_ITEM`, `EELS_SSD=1`).
- `--eftemui si.dm4 outprefix` — EFTEM thickness check: unfiltered (whole low loss) and zero-loss (slit) images cut from the
  aligned SI → EftemDialog → t/λ. STEM SI.dm4: EELS 0.917; EFTEM 10 eV slit 1.002 (+9 %), 15 eV 0.976, 20 eV 0.942, 30 eV 0.855
  (EELS I0 = everything below the elastic threshold, incl. tails and the negative-energy baseline, as exSpy).
- `--eelstest` also prints the automatic search (HL sum, one pixel, 5×5 region; env `EELS_SENS`, `EELS_DEBUG=1`).
- `--dmtest file` with `DM_GREP=regex` dumps matching DM tags (used to find the EELS acquisition tags).
