#!/usr/bin/env python3
"""Idealised CIFs for aluminium-alloy phases that are not in the COD (metastable hardening phases and simple
ordered dispersoids such as L1_2 Al3Sc and D0_22 Al3Ti).

Every atom of the conventional cell is listed explicitly (symmetry operator x,y,z only), so the structure
factors are exact for the model; the space group is given for information. Lattice parameters and models
are the ones commonly used in the literature (references in each file). Positions are idealised (no
relaxation) unless stated.

Usage: python3 tools/make_al_metastable_cifs.py resources/packs/aluminium_alloys
"""
import os
import sys

PHASES = {
    "theta_prime_Al2Cu": dict(
        name="theta' Al2Cu (metastable)", formula="Al2 Cu", sg="I -4 m 2", a=4.04, c=5.80,
        ref="Silcock, Heal & Hardy, J. Inst. Met. 82 (1953-54) 239; distorted CaF2-type model "
            "(Cu body-centred tetragonal, Al on the tetrahedral sites).",
        atoms=[("Cu", 0, 0, 0), ("Cu", .5, .5, .5),
               ("Al", 0, .5, .25), ("Al", .5, 0, .25), ("Al", 0, .5, .75), ("Al", .5, 0, .75)]),
    "theta_dprime_Al3Cu": dict(
        name="theta'' Al3Cu (GP-II, metastable)", formula="Al3 Cu", sg="P 4/m m m", a=4.04, c=7.68,
        ref="Gerold, Z. Metallkd. 45 (1954) 599; Wolverton, Acta Mater. 49 (2001) 3129. "
            "Single Cu {001} layer + three Al layers; Al(4i) z = 0.235 (layers relaxed towards the Cu plane).",
        atoms=[("Cu", 0, 0, 0), ("Cu", .5, .5, 0),
               ("Al", .5, 0, .235), ("Al", 0, .5, .235), ("Al", .5, 0, .765), ("Al", 0, .5, .765),
               ("Al", 0, 0, .5), ("Al", .5, .5, .5)]),
    "delta_prime_Al3Li": dict(
        name="delta' Al3Li (L1_2, metastable)", formula="Al3 Li", sg="P m -3 m", a=4.01, c=None,
        ref="Noble & Thompson, Met. Sci. J. 5 (1971) 114; L1_2 (Cu3Au type).",
        atoms=[("Li", 0, 0, 0), ("Al", .5, .5, 0), ("Al", .5, 0, .5), ("Al", 0, .5, .5)]),
    "Al3Zr_L12": dict(
        name="Al3Zr (L1_2 dispersoid, metastable)", formula="Al3 Zr", sg="P m -3 m", a=4.08, c=None,
        ref="Ryum, Acta Metall. 17 (1969) 269; Nes, Acta Metall. 20 (1972) 499; L1_2 (Cu3Au type).",
        atoms=[("Zr", 0, 0, 0), ("Al", .5, .5, 0), ("Al", .5, 0, .5), ("Al", 0, .5, .5)]),
    "Al3Ti_D022": dict(
        name="Al3Ti (D0_22)", formula="Al3 Ti", sg="I 4/m m m", a=3.848, c=8.596,
        ref="Norby & Christensen, Acta Chem. Scand. A40 (1986) 157; D0_22 (TiAl3 type): Ti 2a, Al 2b + 4d.",
        atoms=[("Ti", 0, 0, 0), ("Ti", .5, .5, .5), ("Al", 0, 0, .5), ("Al", .5, .5, 0),
               ("Al", 0, .5, .25), ("Al", .5, 0, .25), ("Al", 0, .5, .75), ("Al", .5, 0, .75)]),
    "delta_AlLi_B32": dict(
        name="delta AlLi (B32, NaTl type)", formula="Al Li", sg="F d -3 m", a=6.37, c=None,
        ref="Zintl & Brauer, Z. Phys. Chem. B20 (1933) 245; B32 (NaTl type): Al 8a, Li 8b, a = 6.37 A.",
        atoms=[('Al', 0, 0, 0), ('Al', 0, 0.5, 0.5), ('Al', 0.5, 0, 0.5), ('Al', 0.5, 0.5, 0), ('Al', 0.25, 0.25, 0.25), ('Al', 0.25, 0.75, 0.75), ('Al', 0.75, 0.25, 0.75), ('Al', 0.75, 0.75, 0.25), ('Li', 0.5, 0.5, 0.5), ('Li', 0.5, 0.0, 0.0), ('Li', 0.0, 0.5, 0.0), ('Li', 0.0, 0.0, 0.5), ('Li', 0.75, 0.75, 0.75), ('Li', 0.75, 0.25, 0.25), ('Li', 0.25, 0.75, 0.25), ('Li', 0.25, 0.25, 0.75)]),
    "Al3Sc_L12": dict(
        name="Al3Sc (L1_2)", formula="Al3 Sc", sg="P m -3 m", a=4.103, c=None,
        ref="Royset & Ryum, Int. Mater. Rev. 50 (2005) 19; L1_2 (Cu3Au type), a = 4.103 A.",
        atoms=[("Sc", 0, 0, 0), ("Al", .5, .5, 0), ("Al", .5, 0, .5), ("Al", 0, .5, .5)]),
}


def cif(key, p):
    a = p["a"]
    c = p["c"] if p["c"] else a
    lines = [
        f"data_{key}",
        f"# {p['ref']}",
        "# Idealised model written for OpenTEM (tools/make_al_metastable_cifs.py): all atoms of the",
        "# conventional cell are listed, symmetry operator x,y,z only; the space group is for information.",
        f'_chemical_name_common "{p["name"]}"',
        f"_chemical_formula_sum '{p['formula']}'",
        f"_symmetry_space_group_name_H-M '{p['sg']}'",
        f"_cell_length_a {a:.4f}", f"_cell_length_b {a:.4f}", f"_cell_length_c {c:.4f}",
        "_cell_angle_alpha 90", "_cell_angle_beta 90", "_cell_angle_gamma 90",
        "loop_", "_symmetry_equiv_pos_as_xyz", "x,y,z",
        "loop_", "_atom_site_label", "_atom_site_type_symbol", "_atom_site_fract_x", "_atom_site_fract_y",
        "_atom_site_fract_z", "_atom_site_occupancy", "_atom_site_B_iso_or_equiv",
    ]
    n = {}
    for el, x, y, z in p["atoms"]:
        n[el] = n.get(el, 0) + 1
        lines.append(f"{el}{n[el]} {el} {x:.4f} {y:.4f} {z:.4f} 1.0 0.8")
    return "\n".join(lines) + "\n"


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "resources/packs/aluminium_alloys"
    os.makedirs(out, exist_ok=True)
    for key, p in PHASES.items():
        with open(f"{out}/{key}.cif", "w") as f:
            f.write(cif(key, p))
        print("wrote", f"{out}/{key}.cif")


if __name__ == "__main__":
    main()
