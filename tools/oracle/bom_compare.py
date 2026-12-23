#!/usr/bin/env python3
"""Compare `kpcli bom` with KiCad 10's own bill of materials (`kicad-cli sch export bom`).

Every project is listed three ways: grouped, without the DNP parts, and one line per part. With
--mutate the first sub-sheet of a project is also marked DNP, and excluded from the BOM, in a copy.

  python tools/oracle/bom_compare.py --kpcli build/kpcli.exe [--mutate] [folder or root sheet ...]
"""
import argparse
import csv
import io
import pathlib
import re
import shutil
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor

# Where Netloom differs on purpose
KNOWN = {
    "buck_conv": "KiCad puts parts together whose value is the same variable, here a coil and a capacitor",
    "jetson-agx-thor-baseboard [dnp] --no-dnp --no-ranges": "one unit of U30 is on the DNP sheet: KiCad still lists the rest",
}
KICAD = r"C:\Program Files\KiCad\10.0"


def table(text):
    return list(csv.reader(io.StringIO(text)))


def ours(kpcli, root, flags):
    out = subprocess.run([kpcli, "bom", str(root), *flags], capture_output=True, encoding="utf-8")
    return table(out.stdout) if out.returncode == 0 else None


def theirs(cli, root, header, flags, out):
    fields = ["Reference", "Value", "Footprint", "${QUANTITY}", "${DNP}", *header[5:]]
    group = [] if "--single" in flags else ["--group-by", ",".join(f for f in fields if f not in ("Reference", "${QUANTITY}"))]
    run = subprocess.run([cli, "sch", "export", "bom", "--fields", ",".join(fields), "--labels", ",".join(header), *group,
                          *(["--exclude-dnp"] if "--no-dnp" in flags else []),
                          *(["--ref-range-delimiter", ""] if "--no-ranges" in flags else []), "-o", str(out), str(root)],
                         capture_output=True)
    return table(out.read_text(encoding="utf-8")) if run.returncode == 0 and out.exists() else None


def normal(rows):
    """KiCad writes the DNP mark in its own language."""
    return [[c if i != 4 or not c else "DNP" for i, c in enumerate(r)] for r in rows[1:]]


def compare(job):
    kpcli, cli, name, root, flags, out = job
    a = ours(kpcli, root, flags)

    if a is None:
        return name, flags, "kpcli failed", 0

    if any("," in f for f in a[0]):
        return name, flags, "skipped: a field name with a comma", 0

    b = theirs(cli, root, a[0], flags, out)

    if b is None:
        return name, flags, "kicad-cli failed", 0

    a, b = normal(a), normal(b)

    if a == b:
        return name, flags, "", len(a)

    left, right = [r for r in a if r not in b], [r for r in b if r not in a]
    note = "same lines, other order" if not left and not right else ""
    return name, flags, f"DIFFERENT {note}\n    ours   {left[:3]}\n    KiCad  {right[:3]}", len(a)


def mutated(root, folder, mark):
    """A copy of the project whose first sub-sheet carries the mark; None without a sub-sheet."""
    text = root.read_text(encoding="utf-8")
    at = re.search(r"\n\t\(sheet\n", text)
    old, new = {"dnp": ("(dnp no)", "(dnp yes)"), "nobom": ("(in_bom yes)", "(in_bom no)")}[mark]

    if not at or old not in text[at.start():at.start() + 600]:
        return None

    target = folder / f"{root.stem}_{mark}"
    shutil.copytree(root.parent, target, ignore=lambda d, names: [n for n in names if not (pathlib.Path(d) / n).is_dir()
                                                                  and not n.endswith((".kicad_sch", ".kicad_pro"))])
    (target / root.name).write_text(text[:at.start()] + text[at.start():].replace(old, new, 1), encoding="utf-8")
    return target / root.name


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--kpcli", required=True)
    p.add_argument("--kicad", default=KICAD)
    p.add_argument("--mutate", action="store_true")
    p.add_argument("projects", nargs="*")
    args = p.parse_args()
    cli = str(pathlib.Path(args.kicad) / "bin" / "kicad-cli.exe")
    roots = []

    for item in args.projects or [pathlib.Path(args.kicad) / "share" / "kicad" / "demos"]:
        item = pathlib.Path(item)
        roots += [item] if item.is_file() else sorted(pro.with_suffix(".kicad_sch") for pro in item.rglob("*.kicad_pro")
                                                      if pro.with_suffix(".kicad_sch").exists())

    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        cases = [(r.stem, r) for r in roots]

        if args.mutate:
            cases += [(f"{r.stem} [{m}]", c) for r in roots for m in ("dnp", "nobom") if (c := mutated(r, tmp, m))]

        jobs = [(args.kpcli, cli, name, root, flags, tmp / f"{i}_{k}.csv") for i, (name, root) in enumerate(cases)
                for k, flags in enumerate(([], ["--no-dnp", "--no-ranges"], ["--single"]))]

        with ThreadPoolExecutor(4) as pool:
            results = list(pool.map(compare, jobs))

    bad = equal = 0

    for name, flags, problem, lines in results:
        known = KNOWN.get(f"{name} {' '.join(flags)}") or KNOWN.get(name) if problem else None
        equal += not problem
        bad += bool(problem and not known)
        print(f"{'ok ' if not problem else 'known' if known else 'BAD'} {name} {' '.join(flags)}: {lines} lines {known or problem}")

    print(f"{equal}/{len(results)} lists equal, {bad} unexpected, {sum(r[3] for r in results)} lines")
    raise SystemExit(1 if bad else 0)


if __name__ == "__main__":
    main()
