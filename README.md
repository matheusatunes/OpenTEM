<div align="center">

<img src="resources/icons/opentem-256.png" width="120" alt="OpenTEM logo">

# OpenTEM

**An open-source, native platform for fast and reproducible analysis of electron-microscopy data.**

![Licence: GPL v3+](https://img.shields.io/badge/licence-GPL--3.0--or--later-e2601e)
![Platforms: Linux | macOS](https://img.shields.io/badge/platforms-Linux%20%7C%20macOS-3a3a3e)
![C++20 / Qt 6](https://img.shields.io/badge/C%2B%2B20-Qt%206%20%C2%B7%20OpenGL%20%C2%B7%20OpenMP-3a3a3e)
![Version 0.2.0](https://img.shields.io/badge/version-0.2.0-f2a65a)
[![DOI](https://img.shields.io/badge/DOI-10.5281/zenodo.24593252-1682d4)](https://doi.org/10.5281/zenodo.24593252)

[Features](#features) · [Screenshots](#screenshots) · [Install](#install) · [Documentation](#documentation) · [Benchmarks](#benchmarks) · [How to cite](#how-to-cite)

</div>

![OpenTEM banner](docs/banner.png)

Modern (scanning) transmission electron microscopes produce images, spectrum images, diffraction patterns, movies and
four-dimensional datasets faster than they can be analysed. Most of the software used to read and analyse these data
is proprietary, tied to one operating system and to licence keys, and its algorithms are hidden from the scientists
who rely on them.

**OpenTEM** is a free desktop program written natively in C++20 with Qt 6, OpenGL and OpenMP. It runs on Linux and
macOS, opens the native formats of several vendors directly, and records every processing step with its parameters.
Your data stay on your machine, and the code is open to read and change.

## Features

| | |
|---|---|
| **Images** | TEM, STEM, HAADF/BF/DF and DPC images with instant zoom and contrast, colour maps, scale bar, line and radial profiles, tiled window layouts, a live side view (FFT / filter next to the image; two maps or detectors in one workspace), and **40+ live, re-editable operations** (FFT and Bragg filters, non-local means, CLAHE, morphology, geometry, image arithmetic). |
| **EDX spectrum imaging** | Element maps, colour mix with 150+ palettes, area spectra, composition profiles, standardless Cliff–Lorimer quantification (at% / wt%) with a free choice of X-ray line per element and line-overlap warnings, presets. |
| **DPC / iDPC** | Magnitude, angle, colour wheel, vector arrows and segmentation by field direction ([Tunes et al., *Small Methods* 2026](https://doi.org/10.1002/smtd.70743)). |
| **SAED indexing** | Spot and ring patterns indexed against CIF structures, the Crystallography Open Database and built-in phase packs (battery black mass, aluminium alloys). |
| **In situ heating** | Movies of any size (STEM detectors or TEM cameras) synchronised with heating logs (AXON, CSV or hand-made), detector switching (BF / DF / HAADF of one scan), live filters (denoise, CLAHE, FFT …), drift correction, video export (MP4, WebM, GIF, AVI) with data labels, single or side by side. |
| **EELS & EFTEM** | Gatan dual-EELS spectrum images and spectra: per-pixel ZLP alignment, thickness maps (log-ratio; mean free path for an element, alloy or compound), Fourier-log / Fourier-ratio deconvolution, automatic edge search, edge, jump-ratio and background maps; EFTEM jump-ratio, three-window and thickness maps. |
| **4D-STEM / SPED** | Memory-mapped `.blo`, `.mib` and ARINA `.h5` scans: virtual BF/ADF/spot-DF images, Bragg peaks, strain maps, and matrix-aware phase and orientation (IPF) maps. |
| **Bubbles, voids, precipitates & grains** | Size distributions (log-normal fit, D₃₂, number density, swelling), precipitate shape and volume fraction, ASTM E112 grain size. A 4096² frame in under a second. |
| **Workspace** | Experiments panel as icons, list or folder tree; one toolbar button per module; nine themes, from the graphite / orange default to Dracula, Nord and a retro green-phosphor console. |

**File formats read:** Velox `.emd` · Gatan `.dm3` / `.dm4` · NanoMegas `.blo` · Quantum Detectors Merlin `.mib` ·
Dectris ARINA `.h5` · TIFF / PNG · CIF.
**Written:** PNG, TIFF, SVG, PDF, CSV, JSON, MP4 / WebM / GIF / AVI.

## Screenshots

| EDX spectrum imaging | 4D-STEM phase & orientation mapping¹ |
|---|---|
| ![EDX](docs/manual/fig/edx.png) | ![4D-STEM](docs/manual/fig/fourd_thronsen.png) |
| **Bubble statistics (He in Si, 9 945 bubbles)** | **Differential phase contrast** |
| ![Bubbles](docs/manual/fig/pt_bubbles.png) | ![DPC](docs/manual/fig/dpc.png) |
| **SAED indexing** | **In situ heating** |
| ![SAED](docs/manual/fig/saed.png) | ![In situ](docs/manual/fig/insitu.png) |

<details>
<summary><b>Nine themes</b></summary>

![Themes](docs/manual/fig/themes.jpg)
</details>

¹ Data: Thronsen et al., *Ultramicroscopy* 255 (2024) 113861, CC BY 4.0 (see [Acknowledgements](#acknowledgements)).

## Philosophy
- **Open.** GPL-3.0-or-later: free to use, study, share and improve, and every derivative stays free.
- **Native and fast.** Compiled C++ with all cores in use and the GPU for display. 4D-STEM scans larger than the memory are streamed from disk.
- **Local.** No accounts and no cloud. The internet is needed only for the optional COD search.
- **Reproducible.** Every export carries its parameters, settings files can be reused for a whole series, and the self-tests and published benchmarks let anyone check the numbers.
- **Honest.** Limits are written down: kinematic intensities, projection effects, segmentation errors.
- **Vendor-neutral.** It reads the formats of several manufacturers and writes open ones.

## Install

### Linux
Ubuntu 24.04, Zorin OS 18, Debian 12 or newer:

```bash
sudo apt install build-essential pkg-config ninja-build cmake qt6-base-dev qt6-base-dev-tools qt6-svg-dev \
                 libhdf5-dev libfftw3-dev libtiff-dev nlohmann-json3-dev ffmpeg
./packaging/install.sh
```

`install.sh` builds a Release binary, installs it to `~/.local/opt/OpenTEM`, and adds a menu entry, a Desktop
launcher and file associations for `.emd`, `.dm3`, `.dm4`, `.blo` and `.mib`.

### macOS
Apple Silicon or Intel. Install the Xcode Command Line Tools (`xcode-select --install`) and [Homebrew](https://brew.sh), then:

```bash
bash packaging/macos/build_macos.sh      # → OpenTEM.app and a .dmg in dist/
```

See [packaging/macos/README_macOS.md](packaging/macos/README_macOS.md).

### Requirements
64-bit CPU (4+ cores, 8+ recommended), 8 GB memory (16–32 GB for large EDX and in situ data), OpenGL 3.3, and an SSD
for 4D-STEM.

## Documentation
- **User manual** — 58 pages with worked examples on real data: [docs/manual/OpenTEM-Manual.pdf](docs/manual/OpenTEM-Manual.pdf)
- What is new: [CHANGELOG](CHANGELOG.md)
- Module notes: [SAED](docs/SAED.md) · [4D-STEM](docs/FOURD.md) · [in situ](docs/INSITU.md) · [EELS](docs/EELS.md) · [particles](docs/PARTICLES.md)

## Benchmarks
- **4D-STEM / SPED.** On the public benchmark of Thronsen et al. (2024), OpenTEM maps 360 000 precession diffraction
  patterns of an Al–Cu–Li alloy in about ten seconds on a desktop computer and agrees with the published ground truth at
  **98.4 %** of the scan positions. Reproduce it with the manual (Section 12.1) and `tools/score_thronsen.py`.
- **Particles.** A 4096 × 4096 micrograph of helium bubbles in silicon is segmented and measured in 0.9 s (9 945 bubbles).
- **EDX.** The decoded sum spectrum equals the sum stored in the file exactly, channel by channel.
- **EELS.** Same t/λ as exSpy 2.6 on a dual-EELS spectrum image; Fourier-log and Fourier-ratio r ≥ 0.998; edge maps
  r = 0.994 ([docs/EELS.md](docs/EELS.md)).

### Self-tests
```bash
./build/opentem --selftest file.emd                    # every processing operation + EDX decoding checks
./build/opentem --saedtest pattern.emd phase.cif …     # SAED centre, spots, rings and indexing
./build/opentem --fourdtest scan.mib phase.cif …       # 4D-STEM: peaks, strain, phase / orientation
./build/opentem --eelstest si.dm4                      # EELS: ZLP, thickness, deconvolution, edges, EFTEM
```

## Source layout
| Path | Contents |
|---|---|
| `src/io/` | Readers for `.emd` (HDF5: metadata, frame series, complex DPC, spectra, EDX event streams) and DM3/DM4, the CIF library, export and figures |
| `src/core/Processing.*` | Image operations (FFTW + OpenMP) |
| `src/core/SpectrumImage.*`, `Xray.*` | EDX decoding, X-ray lines, auto-ID, Cliff–Lorimer sensitivities |
| `src/core/Crystal.*`, `Saed.*` | CIF parsing, structure factors, ring and zone-axis indexing |
| `src/core/FourD*.*` | 4D-STEM datasets (`.blo`, `.mib`, ARINA), virtual detectors, Bragg peaks, strain, template matching |
| `src/core/Eels.*` | EELS: ZLP alignment, log-ratio thickness and mean free paths (compositions), Fourier-log / Fourier-ratio, power-law edges, EFTEM maps |
| `src/core/Particles.*`, `Dpc.*` | Bubble / precipitate / grain analysis; DPC |
| `src/ui/` | GPU image view, workspaces (EDX, DPC, SAED, in situ, 4D-STEM, particles, EELS), panels, themes |
| `docs/` | Manual and module notes |
| `tools/` | Benchmark scoring, data generators, banner |

## How to cite
If OpenTEM helps your work, please cite the Zenodo record ([CITATION.cff](CITATION.cff); GitHub's "Cite this repository" button gives APA and BibTeX):

> Tunes, M. A., & Hasenburger, M. (2026). *OpenTEM: an open-source, native platform for fast and reproducible analysis of
> electron-microscopy data* (Version 0.2.0) [Computer software]. Zenodo. https://doi.org/10.5281/zenodo.24593252

```bibtex
@software{Tunes_OpenTEM_2026,
  author    = {Tunes, Matheus A. and Hasenburger, Martin},
  title     = {{OpenTEM: an open-source, native platform for fast and reproducible analysis of electron-microscopy data}},
  year      = {2026},
  version   = {0.2.0},
  publisher = {Zenodo},
  doi       = {10.5281/zenodo.24593252},
  url       = {https://doi.org/10.5281/zenodo.24593252}
}
```

If you use the DPC segmentation, please also cite Tunes et al., *Small Methods* (2026),
doi:[10.1002/smtd.70743](https://doi.org/10.1002/smtd.70743).

## Authors
- **Matheus A. Tunes** — [ORCID 0000-0002-5988-5363](https://orcid.org/0000-0002-5988-5363)
- **Martin Hasenburger** — [ORCID 0009-0000-9027-5558](https://orcid.org/0009-0000-9027-5558)
- Developed with the assistance of Claude Opus 5.5 (Anthropic).

Made at [X-MAT], Chair of Nonferrous Metallurgy, Montanuniversität Leoben —
[[x-mat.unileoben.ac.at]](https://x-mat.unileoben.ac.at).

## Acknowledgements
- 4D-STEM benchmark and figures: E. Thronsen, T. Bergh, T. I. Thorsen, E. F. Christiansen, J. Frafjord, P. Crout,
  A. T. J. van Helvoort, P. A. Midgley, R. Holmestad, *Ultramicroscopy* 255 (2024) 113861,
  doi:[10.1016/j.ultramic.2023.113861](https://doi.org/10.1016/j.ultramic.2023.113861); data
  doi:[10.5281/zenodo.6645396](https://doi.org/10.5281/zenodo.6645396) (CC BY 4.0).
- Crystal structures: the Crystallography Open Database (public domain). Licensed ICSD structures are not distributed.
- Built on Qt 6, HDF5, FFTW, libtiff, nlohmann-json and OpenMP.
- Third-party components and licences: see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Licence
Copyleft — GNU General Public License v3.0 or later. See [LICENSE](LICENSE).

## Trademarks
Velox, Talos and Ceta are trademarks of Thermo Fisher Scientific; Gatan and DigitalMicrograph are trademarks of Gatan, Inc.; NanoMegas, Quantum Detectors (Merlin) and Dectris (ARINA) are names of their respective owners. They are named only to describe file compatibility. OpenTEM is not affiliated with or endorsed by any electron-microscopy company.
