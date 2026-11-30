#!/usr/bin/env python3
"""Writes resources/packs/aluminium_alloys/pack.json (phase list of the aluminium-alloy pack).

Only phases whose CIF is present in the folder are listed. CIF sources:
  <cod>.cif          Crystallography Open Database (public domain)
  ICSD_<code>.cif    ICSD (licensed to the user; OpenTEM is not distributed publicly)
  <model>.cif        idealised models from tools/make_al_metastable_cifs.py
Usage: python3 tools/make_al_pack.py   (then add new files to resources/resources.qrc)
"""
import json
import os

DIR = "resources/packs/aluminium_alloys"

# (file, label, group)
PHASES = [
    # matrix / elements
    ("4004108.cif", "Al (fcc matrix)", "Matrix and elements"),
    ("4507226.cif", "Si (diamond; eutectic Si, 4xxx / cast)", "Matrix and elements"),
    # 2xxx Al-Cu(-Mg)
    ("theta_dprime_Al3Cu.cif", "θ″ Al3Cu (GP-II, model)", "2xxx Al-Cu(-Mg)"),
    ("theta_prime_Al2Cu.cif", "θ′ Al2Cu (model)", "2xxx Al-Cu(-Mg)"),
    ("9012196.cif", "θ Al2Cu", "2xxx Al-Cu(-Mg)"),
    ("7222567.cif", "S Al2CuMg", "2xxx Al-Cu(-Mg)"),
    ("ICSD_57694.cif", "σ Al5Cu6Mg2", "2xxx Al-Cu(-Mg)"),
    # Al-Li
    ("delta_prime_Al3Li.cif", "δ′ Al3Li (L1₂, model)", "Al-Li (2xxx / 8xxx)"),
    ("delta_AlLi_B32.cif", "δ AlLi (B32, model)", "Al-Li (2xxx / 8xxx)"),
    ("ICSD_150111.cif", "T1 Al2CuLi", "Al-Li (2xxx / 8xxx)"),
    ("ICSD_107777.cif", "T_B Al7.5Cu4Li", "Al-Li (2xxx / 8xxx)"),
    # 6xxx
    ("ICSD_85529.cif", "β″ Mg5Si6", "6xxx Al-Mg-Si(-Cu)"),
    ("4334343.cif", "β′ Mg9Si5", "6xxx Al-Mg-Si(-Cu)"),
    ("ICSD_156100.cif", "U1 MgAl2Si2", "6xxx Al-Mg-Si(-Cu)"),
    ("ICSD_153549.cif", "U2 MgAlSi", "6xxx Al-Mg-Si(-Cu)"),
    ("1537740.cif", "β Mg2Si", "6xxx Al-Mg-Si(-Cu)"),
    ("ICSD_52620.cif", "Q Al4Cu2Mg8Si7", "6xxx Al-Mg-Si(-Cu)"),
    # 7xxx
    ("ICSD_57967.cif", "η′ Mg4Zn11Al (Auld & Cousland)", "7xxx Al-Zn-Mg(-Cu)"),
    ("ICSD_46006.cif", "η MgZn2", "7xxx Al-Zn-Mg(-Cu)"),
    ("1523102.cif", "Mg4Zn7", "7xxx Al-Zn-Mg(-Cu)"),
    ("1522821.cif", "Mg2Zn11", "7xxx Al-Zn-Mg(-Cu)"),
    ("2013036.cif", "Mg21Zn25 (MgZn)", "7xxx Al-Zn-Mg(-Cu)"),
    # crossover
    ("ICSD_57968.cif", "T Mg32(Al,Zn)49 – Zn-rich (a = 14.16 Å)", "Crossover alloys (5xxx/7xxx, T-phase)"),
    ("ICSD_209546.cif", "T Mg32(Al,Zn)49 – Al-rich (a = 14.21 Å)", "Crossover alloys (5xxx/7xxx, T-phase)"),
    # 5xxx
    ("8107722.cif", "β Al3Mg2", "5xxx Al-Mg"),
    ("1576218.cif", "γ Al12Mg17", "5xxx Al-Mg"),
    # Fe / Si / Mn constituents
    ("1571554.cif", "θ Al13Fe4 (Al3Fe)", "Fe-, Mn-, Si-bearing constituents"),
    ("ICSD_57973.cif", "Al6Mn (≈ Al6(Mn,Fe), Al6Fe)", "Fe-, Mn-, Si-bearing constituents"),
    ("7223749.cif", "Al7Cu2Fe", "Fe-, Mn-, Si-bearing constituents"),
    ("2002891.cif", "β-AlFeSi (Al4.5FeSi)", "Fe-, Mn-, Si-bearing constituents"),
    ("2106287.cif", "α_H-AlFeSi (Al8Fe2Si type)", "Fe-, Mn-, Si-bearing constituents"),
    ("2310366.cif", "α-Al(Mn,Fe)Si, Mn-rich (Pm-3, a = 12.68 Å)", "Fe-, Mn-, Si-bearing constituents"),
    ("2311008.cif", "α-Al(Fe,Mn)Si, Fe-rich (Im-3, a = 12.56 Å)", "Fe-, Mn-, Si-bearing constituents"),
    ("2106758.cif", "π Al9FeMg3Si5 (Al8FeMg3Si6 type)", "Fe-, Mn-, Si-bearing constituents"),
    # dispersoids
    ("Al3Zr_L12.cif", "Al3Zr L1₂ (model)", "Dispersoids"),
    ("2100751.cif", "Al3Zr D0₂₃", "Dispersoids"),
    ("Al3Sc_L12.cif", "Al3Sc L1₂ (model)", "Dispersoids"),
    ("ICSD_57659.cif", "E Al18Mg3Cr2", "Dispersoids"),
    # grain refiners
    ("Al3Ti_D022.cif", "Al3Ti D0₂₂ (model)", "Grain refiners"),
    ("2002799.cif", "TiB2", "Grain refiners"),
    # oxides
    ("5000092.cif", "α-Al2O3 corundum", "Oxides"),
    ("9001364.cif", "MgAl2O4 spinel", "Oxides"),
    ("1000053.cif", "MgO", "Oxides"),
]


def entry(fname, label, group):
    stem = fname[:-4]
    e = {"label": label, "group": group}
    if stem.isdigit():
        e["cod"] = stem
    elif stem.startswith("ICSD_"):
        e["file"] = fname
        e["key"] = stem
        e["source"] = "ICSD " + stem[5:]
    else:
        e["file"] = fname
        e["key"] = "BV_" + stem
        e["source"] = "Model (OpenTEM)"
    return e


def main():
    present = [p for p in PHASES if os.path.exists(f"{DIR}/{p[0]}")]
    missing = [p[1] for p in PHASES if p not in present]
    pack = {
        "name": "Aluminium alloys",
        "version": 1,
        "description": (
            "Hardening precipitates and secondary phases of commercial aluminium alloys: 2xxx (θ″, θ′, θ, S, σ), "
            "Al-Li (δ′, T1, T_B), 6xxx (β″, β′, U1, U2, β, Q), 7xxx (η′, η and other Mg-Zn phases), crossover "
            "alloys (T-phase, Zn- and Al-rich), 5xxx (β, γ), Fe/Mn/Si constituents, dispersoids (Al3Zr, Al3Sc, "
            "Al18Mg3Cr2), grain refiners (Al3Ti, TiB2) and oxides. Sources: COD (public domain), ICSD (licensed, "
            "files ICSD_*.cif) and idealised models for metastable phases (OpenTEM)."),
        "phases": [entry(*p) for p in present],
    }
    with open(f"{DIR}/pack.json", "w") as f:
        json.dump(pack, f, indent=1, ensure_ascii=False)
    print(f"{len(present)} phases written; missing CIFs: {missing}")


if __name__ == "__main__":
    main()
