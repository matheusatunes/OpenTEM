#!/usr/bin/env python3
"""Score an OpenTEM 4D-STEM phase map against the ground truth of Thronsen et al. (2024).

Paper : E. Thronsen et al., "Scanning precession electron diffraction data analysis approaches for phase mapping of
        precipitates in aluminium alloys", Ultramicroscopy 255 (2024) 113861.
Data  : Zenodo 10.5281/zenodo.6645396 (CC BY 4.0): datasetA.mib (600 x 600 scan) and ground_truth.hspy (first 512 x 512).

usage : score_thronsen.py ground_truth.hspy "<name> - 4D-STEM maps.csv" [--png out.png] [--map "label=class,..."]

The CSV is the one OpenTEM writes with 4D-STEM › Save › All maps… (one row per scan position, columns x, y, phase,
zone_axis …). Classes as in the paper: Al, theta' edge-on, theta' face-on, T1, not indexed.
Phase labels are recognised by name ("Al", "T₁ …", "θ′ … face-on", "θ′ … edge-on"); a single θ′ phase is split into
face-on / edge-on by its zone axis (near [0 0 1] = face-on). Other labels: --map "New structure=Al,VESTA_phase_1=T1".
Needs numpy and h5py (matplotlib for --png).
"""
import argparse
import csv
import re
import sys

import numpy as np

NAMES = ["Al", "θ′ edge-on", "θ′ face-on", "T1", "not indexed"]
ALIASES = {"al": 0, "edge": 1, "edge-on": 1, "face": 2, "face-on": 2, "t1": 3, "theta": -1, "θ′": -1, "none": 4}


def load_hspy(path):
    import h5py
    with h5py.File(path, "r") as f:
        found = []
        f.visititems(lambda n, o: found.append(n) if isinstance(o, h5py.Dataset) and n.endswith("/data") else None)
        if not found:
            sys.exit(f"{path}: no HyperSpy data set found")
        return np.array(f[found[0]]).astype(int)


def class_of(label, user_map):
    """Class 0-4 for a phase label, or -1 for 'θ′, split by zone axis'."""
    if label in user_map:
        return user_map[label]
    s = label.strip().lower()
    if not s:
        return 4
    if "edge" in s:
        return 1
    if "face" in s:
        return 2
    if "t₁" in s or "t1" in s or "al₂culi" in s or "al2culi" in s:
        return 3
    if "θ" in s or "theta" in s or "al₂cu" in s or "al2cu" in s:
        return -1
    if s in ("al", "aluminium", "aluminum") or s.startswith("al ") or s.startswith("al("):
        return 0
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ground_truth")
    ap.add_argument("csv")
    ap.add_argument("--png", help="save ground truth / OpenTEM / difference side by side")
    ap.add_argument("--map", default="", help='extra label → class, e.g. "New structure=Al,VESTA_phase_1=T1"')
    a = ap.parse_args()

    user_map = {}
    for item in filter(None, (x.strip() for x in a.map.split(","))):
        lab, _, cls = item.rpartition("=")
        key = cls.strip().lower()
        if key not in ALIASES:
            sys.exit(f"--map: unknown class '{cls}' (use Al, T1, edge, face, theta or none)")
        user_map[lab.strip()] = ALIASES[key]

    gt = load_hspy(a.ground_truth)
    n = gt.shape[0]
    rows = list(csv.DictReader(open(a.csv, encoding="utf-8")))
    W = max(int(r["x"]) for r in rows) + 1
    H = max(int(r["y"]) for r in rows) + 1
    if W < n or H < n:
        sys.exit(f"the map is {W} x {H}; the ground truth needs the first {n} x {n} positions (analyse the whole scan)")

    cls = np.full((H, W), 4)
    used, unknown = {}, set()
    for r in rows:
        c = class_of(r["phase"], user_map)
        if c is None:
            unknown.add(r["phase"])
            continue
        if c == -1:
            u = [abs(int(v)) for v in re.findall(r"-?\d+", r["zone_axis"])]
            # beam direction [u v w] of tetragonal θ′ (a 4.04, c 5.80 Å) in Cartesian; within ~45° of c = face-on
            vec = np.array([u[0] * 4.04, u[1] * 4.04, u[2] * 5.80]) if len(u) == 3 else np.zeros(3)
            c = 2 if np.linalg.norm(vec) > 0 and vec[2] / np.linalg.norm(vec) >= 0.7 else 1
            used.setdefault(r["phase"], "θ′ (face-on near [0 0 1], else edge-on)")
        else:
            used.setdefault(r["phase"], NAMES[c])
        cls[int(r["y"]), int(r["x"])] = c
    if unknown:
        sys.exit("unknown phase label(s): " + ", ".join(sorted(unknown)) +
                 '\nrename them in OpenTEM, or pass e.g. --map "' + next(iter(unknown)) + '=Al"')

    print("phase labels:")
    for k, v in used.items():
        print(f"  {k or '(not indexed)'!s:28s} → {v}")
    cls = cls[:n, :n]
    acc = 100 * np.mean(cls == gt)
    print(f"\naccuracy on the first {n} × {n} positions: {acc:.2f} %")
    print("paper (same ground truth): ANN 99.04, NMF 98.50, vector matching 98.46, template matching 98.25 %\n")
    print("confusion (rows = ground truth, columns = OpenTEM):")
    print(" " * 14 + "".join(f"{x:>13s}" for x in NAMES))
    for i, name in enumerate(NAMES):
        print(f"{name:>14s}" + "".join(f"{np.sum((gt == i) & (cls == j)):13d}" for j in range(5)))
    print()
    for i, name in enumerate(NAMES[:4]):
        m = gt == i
        if m.any():
            prec = 100 * np.sum((cls == i) & m) / max(1, np.sum(cls == i))
            print(f"  {name:12s} recall {100 * np.mean(cls[m] == i):5.1f} %   precision {prec:5.1f} %")

    if a.png:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        from matplotlib.colors import ListedColormap
        from matplotlib.patches import Patch
        cols = ["linen", "darkorange", "dodgerblue", "forestgreen", "black"]
        cmap = ListedColormap(cols)
        plt.rcParams.update({"font.family": ["Roboto Condensed", "DejaVu Sans"], "font.size": 15})
        fig, ax = plt.subplots(1, 3, figsize=(18, 6.8), constrained_layout=True)
        for axis, img, title in [(ax[0], gt, "Ground truth (Thronsen et al. 2024)"),
                                 (ax[1], cls, f"OpenTEM — {acc:.2f} %"),
                                 (ax[2], cls != gt, f"Mislabelled positions ({100 - acc:.2f} %)")]:
            if img.dtype == bool:
                axis.imshow(img, cmap="Greys", interpolation="nearest")
            else:
                axis.imshow(img, cmap=cmap, vmin=0, vmax=4, interpolation="nearest")
            axis.set_title(title)
            axis.axis("off")
        fig.legend(handles=[Patch(color=c, label=x) for c, x in zip(cols, NAMES)], loc="lower center", ncol=5,
                   frameon=False, bbox_to_anchor=(0.5, -0.06))
        fig.savefig(a.png, dpi=110, bbox_inches="tight")
        print(f"\nsaved {a.png}")


if __name__ == "__main__":
    main()
