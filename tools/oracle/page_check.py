#!/usr/bin/env python3
"""Page settings written by Netloom, read by KiCad 10.

Random paper sizes and title blocks go into copies of a schematic with a sub-sheet and of a board
(`kpcli schedit ... page`, `kpcli edit ... page`). KiCad must find the same page and the same
texts, on every sheet they were set for and on no other; the rest of the file stays byte for byte,
and undo brings the old file back.

  "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" tools/oracle/page_check.py --kpcli build/kpcli.exe [--count 12] [--seed 1]
"""
import argparse
import os
import pathlib
import random
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import pcbnew
import wx

wx.Log.SetActiveTarget(wx.LogStderr())  # no windows

SAMPLES = pathlib.Path(__file__).resolve().parents[2] / "samples"
KEYS = ["title", "date", "rev", "company"] + [f"c{n}" for n in range(1, 10)]
VARIABLES = ["TITLE", "ISSUE_DATE", "REVISION", "COMPANY"] + [f"COMMENT{n}" for n in range(1, 10)]
PAPERS = ["A5", "A4", "A3", "A2", "A1", "A0", "A", "B", "C", "D", "E", "USLetter", "USLegal", "USLedger", "User"]
WORDS = ["Lamp driver", "Ağ \"dört\"", "a\\b", "2026-12-23", "C", "Größe 5 µm", "基板", "x" * 90, "%T (1)", ""]
# a drawing sheet that shows every field on its own line
SHOW = '(kicad_wks (version 20231118) (generator "test") (setup (textsize 1.5 1.5) (linewidth 0.15) (textlinewidth 0.15)' \
       " (left_margin 5) (right_margin 5) (top_margin 5) (bottom_margin 5))\n" \
       + "\n".join(f'(tbtext "{v}=${{{v}}}." (name "") (pos 5 {5 + 4 * k} ltcorner))' for k, v in enumerate(VARIABLES)) + ")\n"


def body_without_page(data):
    """The file without (paper ...) and (title_block ...)."""
    text = data.decode("utf-8")

    for head in ("paper", "title_block"):
        m = re.search(r"\s*\(" + head + r"\b", text)

        if not m:
            continue

        depth, k, quoted = 0, text.index("(", m.start()), False

        while True:
            ch = text[k]

            if quoted:
                k += ch == "\\"
                quoted = ch != '"'
            elif ch == '"':
                quoted = True
            else:
                depth += (ch == "(") - (ch == ")")

            k += 1

            if depth == 0 and not quoted:
                break

        text = text[:m.start()] + text[k:]

    return text


def choice(rng):
    """A random change: some of the keys, and maybe a paper."""
    spec = {k: rng.choice(WORDS) for k in KEYS if rng.random() < 0.5}
    paper = {}

    if rng.random() < 0.8:
        paper["paper"] = rng.choice(PAPERS)

        if paper["paper"] == "User":
            paper["size"] = f"{rng.randrange(260, 6000) / 10}x{rng.randrange(260, 6000) / 10}"
        else:
            paper["portrait"] = str(rng.randrange(2))

    return spec, paper


def text_of(spec, paper):
    return ";".join(f"{k}={v}" for k, v in {**paper, **spec}.items())


def size_of(paper, before):
    if not paper:
        return before

    if paper["paper"] == "User":
        return tuple(float(v) for v in paper["size"].split("x"))

    sizes = {"A5": (210, 148), "A4": (297, 210), "A3": (420, 297), "A2": (594, 420), "A1": (841, 594), "A0": (1189, 841),
             "A": (279.4, 215.9), "B": (431.8, 279.4), "C": (558.8, 431.8), "D": (863.6, 558.8), "E": (1117.6, 863.6),
             "USLetter": (279.4, 215.9), "USLegal": (355.6, 215.9), "USLedger": (431.8, 279.4)}
    w, h = sizes[paper["paper"]]
    return (h, w) if paper["portrait"] == "1" else (w, h)


def kicad_sheets(cli, folder):
    """Page size and title block KiCad shows on the two sheets."""
    subprocess.run([cli, "sch", "export", "svg", "-o", str(folder / "svg"), "--drawing-sheet", str(folder / "show.kicad_wks"),
                    str(folder / "pic_programmer.kicad_sch")], capture_output=True, check=True)
    out = []

    for name in ("pic_programmer.svg", "pic_programmer-pic_sockets.svg"):
        svg = (folder / "svg" / name).read_text(encoding="utf-8")
        found = {}

        for d in re.findall(r"<desc>(.*?)</desc>", svg, re.S):
            m = re.match(r"([A-Z_]+\d?)=(.*)\.$", d, re.S)

            if m and m.group(1) in VARIABLES:
                found[m.group(1)] = m.group(2).replace("&quot;", '"').replace("&lt;", "<").replace("&gt;", ">").replace("&amp;", "&")

        out.append((page_size(svg), found))

    return out


def same_page(page, size, texts):
    problems = []

    if any(abs(a - b) > 0.03 for a, b in zip(page[0], size)):  # KiCad rounds to mils
        problems.append(f"size {page[0]} instead of {size}")

    for key, variable in zip(KEYS, VARIABLES):
        if page[1].get(variable) != texts.get(key, ""):
            problems.append(f"{key}: {page[1].get(variable)!r} instead of {texts.get(key, '')!r}")

    return problems


def schematic(job):
    kpcli, cli, folder, seed, start = job
    rng = random.Random(seed)
    folder.mkdir(parents=True)

    for name in ("pic_programmer.kicad_sch", "pic_sockets.kicad_sch"):
        shutil.copy(SAMPLES / name, folder / name)

    (folder / "show.kicad_wks").write_text(SHOW, encoding="utf-8")
    sheet, every = rng.randrange(2), rng.randrange(2)
    spec, paper = choice(rng)
    (folder / "page.txt").write_text(text_of(spec, paper), encoding="utf-8", newline="")
    ops = (["sheet", "1"] if sheet else []) + ["page", "all" if every else "one", f"@{folder / 'page.txt'}"]
    out = folder / "out"
    run = subprocess.run([kpcli, "schedit", str(folder / "pic_programmer.kicad_sch"), str(out), *ops], capture_output=True, encoding="utf-8", errors="replace")
    name = f"schematic {seed}: {'every sheet' if every else 'sheet ' + str(sheet + 1)}, {text_of(spec, paper)[:80]}"

    if run.returncode:
        return name, ["kpcli: " + (run.stdout + run.stderr)[-300:]]

    problems = []

    for number, file in enumerate(("pic_programmer.kicad_sch", "pic_sockets.kicad_sch")):
        old, new = (folder / file).read_bytes(), (out / file).read_bytes() if (out / file).exists() else (folder / file).read_bytes()

        if body_without_page(old) != body_without_page(new):
            problems.append(f"{file}: changed outside the page settings")

        if not every and number != sheet and old != new:
            problems.append(f"{file}: changed as well")

        (folder / file).write_bytes(new)

    for number, page in enumerate(kicad_sheets(cli, folder)):
        before = start[number]
        touched = every or number == sheet
        texts = {k: before[1][v] for k, v in zip(KEYS, VARIABLES)}

        if touched:
            # for every sheet: only what is different on the sheet it was typed on
            here = {k: start[sheet][1][v] for k, v in zip(KEYS, VARIABLES)}
            texts.update({k: v for k, v in spec.items() if v != here[k]})

        problems += [f"sheet {number + 1}: {p}" for p in same_page(page, size_of(paper, before[0]) if touched else before[0], texts)]

    return name, problems


def page_size(svg):
    size = re.search(r'width="([\d.]+)mm" height="([\d.]+)mm"', svg)
    return float(size.group(1)), float(size.group(2))


def board(kpcli, cli, folder, seed):
    """pcbnew reads in this process, one board after the other."""
    rng = random.Random(1000 + seed)
    folder.mkdir(parents=True)
    source = SAMPLES / rng.choice(["pic_programmer.kicad_pcb", "ecc83-pp.kicad_pcb"])
    spec, paper = choice(rng)
    out, undone = folder / source.name, folder / ("undone-" + source.name)
    name = f"board {seed}: {source.stem}, {text_of(spec, paper)[:80]}"
    (folder / "page.txt").write_text(text_of(spec, paper), encoding="utf-8", newline="")
    ops = ["page", f"@{folder / 'page.txt'}"]

    for target, extra in ((out, []), (undone, ["undo"] if spec or paper else [])):
        run = subprocess.run([kpcli, "edit", str(source), str(target), *ops, *extra], capture_output=True, encoding="utf-8", errors="replace")

        if run.returncode and "nothing to undo" not in run.stdout:
            return name, ["kpcli: " + (run.stdout + run.stderr)[-300:]]

    problems = []
    old, new = source.read_bytes(), out.read_bytes()

    if body_without_page(old) != body_without_page(new):
        problems.append("changed outside the page settings")

    if old != undone.read_bytes():
        problems.append("undo does not bring the old file back")

    def read(path):
        b = pcbnew.LoadBoard(str(path))
        t = b.GetTitleBlock()
        texts = [t.GetTitle(), t.GetDate(), t.GetRevision(), t.GetCompany(), *(t.GetComment(k) for k in range(9))]
        # pcbnew does not give the page itself to Python
        svg = path.with_suffix(".svg")
        subprocess.run([cli, "pcb", "export", "svg", "--mode-single", "--page-size-mode", "0", "--layers", "Edge.Cuts", "-o", str(svg),
                        str(path)], capture_output=True, check=True)
        return page_size(svg.read_text(encoding="utf-8")), dict(zip(VARIABLES, texts))

    copy = folder / ("before-" + source.name)
    shutil.copy(source, copy)
    before = read(copy)
    texts = {k: before[1][v] for k, v in zip(KEYS, VARIABLES)}
    texts.update(spec)
    return name, problems + same_page(read(out), size_of(paper, before[0]), texts)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kpcli", required=True)
    ap.add_argument("--count", type=int, default=12)
    ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args()
    kpcli = os.path.abspath(args.kpcli)
    cli = str(pathlib.Path(sys.executable).with_name("kicad-cli.exe"))
    folder = pathlib.Path(tempfile.mkdtemp(prefix="page"))
    first = folder / "start"
    first.mkdir()

    for name in ("pic_programmer.kicad_sch", "pic_sockets.kicad_sch"):
        shutil.copy(SAMPLES / name, first / name)

    (first / "show.kicad_wks").write_text(SHOW, encoding="utf-8")
    start = kicad_sheets(cli, first)
    seeds = range(args.seed, args.seed + args.count)

    with ThreadPoolExecutor(4) as pool:
        results = list(pool.map(schematic, [(kpcli, cli, folder / f"s{s}", s, start) for s in seeds]))

    results += [board(kpcli, cli, folder / f"b{s}", s) for s in seeds]
    bad = 0

    for name, problems in results:
        bad += bool(problems)
        print(("FAIL " if problems else "ok   ") + name + "".join("\n       " + p for p in problems[:6]))

    print(f"{len(results) - bad} of {len(results)} ok")
    shutil.rmtree(folder, ignore_errors=True)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    raise SystemExit(main())
