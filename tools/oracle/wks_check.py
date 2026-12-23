#!/usr/bin/env python3
"""Drawing sheets (.kicad_wks): Netloom's pages against KiCad 10's own.

Every drawing sheet becomes the project's page of an otherwise empty schematic with a sub-sheet;
`kicad-cli sch export svg` and `kpcli sheetframe` draw both pages. Lines, frames and fills must be
in the same places with the same width, texts must say the same at the same place in the same size
and direction (the letters themselves differ: Netloom has its own stroke font).

  python tools/oracle/wks_check.py --kpcli build/kpcli.exe [--keep DIR] [file.kicad_wks or folder ...]
"""
import argparse
import json
import pathlib
import re
import shutil
import subprocess
import tempfile
import xml.etree.ElementTree as ET
from concurrent.futures import ThreadPoolExecutor

KICAD = r"C:\Program Files\KiCad\10.0"
TOLERANCE = 0.02     # KiCad rounds the page to mils, 297.0022 mm for an A4
THINNEST = 0.1524    # KiCad plots nothing thinner
LINE_PITCH = 1.61    # of the height of the letters
VERSION = ""

ROOT = """(kicad_sch (version 20250114) (generator "eeschema") (generator_version "9.0")
 (uuid "11111111-2222-3333-4444-555555555555") (paper "%s")
 (title_block (title "Board ${PRODUCT}") (date "2026-12-23") (rev "B") (company "Company")
  (comment 1 "First comment") (comment 2 "${PROJECTNAME} two") (comment 9 "Nine"))
 (lib_symbols)
 (sheet (at 100 60) (size 30 20) (stroke (width 0.1524) (type solid)) (fill (color 0 0 0 0))
  (uuid "aaaaaaaa-2222-3333-4444-555555555555")
  (property "Sheetname" "Sub" (at 100 59 0) (effects (font (size 1.27 1.27)) (justify left bottom)))
  (property "Sheetfile" "sub.kicad_sch" (at 100 81 0) (effects (font (size 1.27 1.27)) (justify left top)))
  (instances (project "design" (path "/11111111-2222-3333-4444-555555555555" (page "2")))))
 (sheet_instances (path "/" (page "1"))) (embedded_fonts no))
"""
SUB = """(kicad_sch (version 20250114) (generator "eeschema") (generator_version "9.0")
 (uuid "99999999-2222-3333-4444-555555555555") (paper "%s") %s (lib_symbols) (embedded_fonts no))
"""

# What the files that come with KiCad do not use
SYNTHETIC = {
    "options": """(kicad_wks (version 20231118) (generator "test")
 (setup (textsize 2 1.5) (linewidth 0.2) (textlinewidth 0.25) (left_margin 15) (right_margin 5) (top_margin 8) (bottom_margin 12))
 (rect (name "") (start 0 0 ltcorner) (end 0 0) (repeat 3) (incrx 1.5) (incry 2))
 (line (name "first") (start 20 20) (end 60 20) (option page1only) (linewidth 0.4))
 (line (name "rest") (start 20 24) (end 60 24) (option notonpage1))
 (tbtext "Z" (name "") (pos 5 5 lbcorner) (repeat 4) (incrx 10) (incrlabel -2))
 (tbtext "7" (name "") (pos 5 15 lbcorner) (font (size 3 2) bold) (repeat 5) (incrx 9) (incry 1))
 (tbtext "K8" (name "") (pos 5 30 rtcorner) (justify right) (repeat 30) (incry 12) (incrlabel 3))
 (tbtext "Title ${TITLE} / ${COMMENT2} ${COMMENT9} ${NOTHING}" (name "") (pos 100 40) (font (size 2.5 2.5) italic) (justify center top))
 (tbtext "Up ${SHEETNAME} ${SHEETPATH}" (name "") (pos 30 80) (rotate 90) (justify left bottom))
 (tbtext "Slanted" (name "") (pos 60 80 ltcorner) (rotate 30) (justify right top))
 (tbtext "Upside down" (name "") (pos 60 60 ltcorner) (rotate 180))
 (tbtext "A long text that has to become narrower" (name "") (pos 120 60) (maxlen 20))
 (tbtext "Low" (name "") (pos 120 70) (font (size 6 6)) (maxheight 2))
 (tbtext "Two\\\\nlines" (name "") (pos 120 90))
 (tbtext "${PRODUCT} ${PROJECTNAME} ${PAPER} ${FILENAME} ${#} of ${##}" (name "") (pos 150 110))
 (polygon (name "") (pos 40 40 ltcorner) (rotate 30) (linewidth 0.1) (repeat 3) (incrx 15)
  (pts (xy 0 0) (xy 8 0) (xy 4 6)) (pts (xy 0 8) (xy 3 8) (xy 3 11) (xy 0 11))))
""",
    "old_codes": """(page_layout (setup (textsize 1.5 1.5) (linewidth 0.15) (textlinewidth 0.15)
 (left_margin 10) (right_margin 10) (top_margin 10) (bottom_margin 10))
 (tbtext "%T|%D|%R|%Y|%Z|%F|%C0|%C1|100%%" (pos 150 20)) (tbtext "Id: %S/%N" (pos 24 4.1)))
""",
}


def segments(points, closed):
    ends = list(zip(points, points[1:]))

    if closed and points[0] != points[-1]:
        ends.append((points[-1], points[0]))

    return [tuple(sorted(e)) for e in ends if e[0] != e[1]]


def kicad_page(path):
    lines, fills, texts = [], [], []

    def style(node, name, inherited):
        m = re.search(r"(?:^|[;\s])%s:\s*([^;]+)" % name, node.get("style", ""))
        return m.group(1).strip() if m else inherited

    def walk(node, width, fill, letters, turn):
        tag = node.tag.split("}")[-1]
        width, fill = style(node, "stroke-width", width), style(node, "fill", fill)

        m = re.match(r"rotate\((\S+) (\S+) (\S+)\)", node.get("transform", ""))
        turn = tuple(float(v) for v in m.groups()) if m else turn

        if tag == "text":
            texts.append({"x": float(node.get("x")), "y": float(node.get("y")), "w": float(node.get("font-size")) * 0.75,
                          "anchor": node.get("text-anchor"), "turn": turn, "text": node.text or "", "strokes": []})
        elif tag == "path":
            numbers = [float(v) for v in re.findall(r"-?\d+(?:\.\d+)?", node.get("d"))]
            points = list(zip(numbers[::2], numbers[1::2]))
            closed = "Z" in node.get("d")

            if letters:
                texts[-1]["strokes"] += points
            elif fill != "none":
                fills.append(points)
            else:
                lines.extend((float(width), s) for s in segments(points, closed))
        elif tag == "rect" and node.get("rx") is not None and fill == "none":
            x, y, w, h = (float(node.get(k)) for k in ("x", "y", "width", "height"))
            lines.extend((float(width), s) for s in segments([(x, y), (x + w, y), (x + w, y + h), (x, y + h)], True))

        for child in node:
            walk(child, width, fill, letters or node.get("class") == "stroked-text", turn)

    walk(ET.parse(path).getroot(), "0", "none", False, None)
    return lines, fills, [t for t in texts if t["text"].strip()]


def netloom_pages(out):
    pages = []

    for row in out.splitlines():
        kind, _, rest = row.partition(" ")

        if kind == "page":
            pages.append(([], [], []))
            continue

        lines, fills, texts = pages[-1]

        if kind == "text":
            v = rest.split(" ", 9)
            rows = v[9].split("\\n")
            above = {"top": 0, "center": 0.5, "bottom": 1}[v[7]] * (len(rows) - 1)

            for row, words in enumerate(rows):
                texts.append({"x": float(v[0]), "y": float(v[1]) + (row - above) * LINE_PITCH * float(v[3]), "w": float(v[2]), "h": float(v[3]),
                              "angle": float(v[5]), "ha": v[6], "va": v[7], "text": words})

            continue

        numbers = [float(v) for v in rest.split()]
        width = 0 if kind == "fill" else numbers.pop(0)
        points = list(zip(numbers[::2], numbers[1::2]))

        if kind == "fill":
            fills.append(points)
        else:
            lines.append((width, points, kind == "loop"))

    return pages


def near(a, b, tolerance=TOLERANCE):
    return all(abs(p - q) <= tolerance for x, y in zip(a, b) for p, q in zip(x, y))


def compare(theirs, ours):
    """The differences between two pages, as text."""
    problems = []
    lines, fills, texts = theirs
    frame = [(w, s) for w, p, closed in ours[0] for s in segments(p, closed)]

    # the letters of Netloom are lines as well: what KiCad has must be there, and what is
    # left over must belong to a text
    for width, s in lines:
        hit = next((k for k, (w, o) in enumerate(frame) if near(s, o) and abs(max(w, THINNEST) - width) < 0.002), None)

        if hit is None:
            problems.append(f"line missing: {s} width {width}")
        else:
            frame.pop(hit)

    for f in fills:
        want = sorted(set(f))
        hit = next((k for k, o in enumerate(ours[1]) if len(set(o)) == len(want) and near(want, sorted(set(o)))), None)

        if hit is None:
            # the order can differ by rounding
            hit = next((k for k, o in enumerate(ours[1]) if all(any(near([p], [q]) for q in o) for p in want)
                        and all(any(near([p], [q]) for p in want) for q in o)), None)

        if hit is None:
            problems.append(f"fill missing: {f[:4]}...")
        else:
            ours[1].pop(hit)

    if ours[1]:
        problems.append(f"{len(ours[1])} fills too many")

    # the names under the box of the sub-sheet are not part of the drawing sheet, and KiCad writes
    # its own version where Netloom writes the one that saved the file
    names = re.compile(r"Sub$|\S+: sub\.kicad_sch$")
    texts = [{**t, "text": t["text"].replace("KiCad E.D.A. " + VERSION, "KiCad E.D.A. 9.0")} for t in texts
             if not (names.match(t["text"]) and 99 < t["x"] < 131 and 58 < t["y"] < 83)]
    left = [t for t in ours[2] if t["text"].strip() and not (names.match(t["text"]) and 99 < t["x"] < 131 and 58 < t["y"] < 83)]

    for t in texts:
        # KiCad gives the base line and the width of the letters
        ascent = {"top": 1.0, "center": 0.5, "bottom": 0.0}
        hit = None

        for k, o in enumerate(left):
            # a text squeezed into its room depends on the letter widths of the font, and those of
            # Netloom's own font are not KiCad's outside of ASCII
            loose = 0.02 if t["text"].isascii() else 0.25

            if o["text"] != t["text"] or abs(o["w"] - t["w"]) > max(0.01, loose * t["w"]):
                continue

            angle, x, y = t["turn"] or (0, o["x"], o["y"])

            if abs((o["angle"] + angle + 180) % 360 - 180) > 0.1 or not near([(x, y)], [(o["x"], o["y"])]):
                continue

            if abs(t["x"] - o["x"]) > TOLERANCE or abs(t["y"] - o["y"] - ascent[o["va"]] * o["h"]) > 0.05:
                continue

            if {"left": "start", "center": "middle", "right": "end"}[o["ha"]] != t["anchor"]:
                continue

            hit = k
            break

        if hit is None:
            problems.append(f"text missing: {t['text']!r} at {t['x']:.2f} {t['y']:.2f} width {t['w']:.2f} {t['anchor']} {t['turn'] or ''}")
        else:
            left.pop(hit)

    problems += [f"text too many: {t['text']!r} at {t['x']:.2f} {t['y']:.2f} size {t['w']:.2f} {t['h']:.2f} {t['ha']} {t['va']} {t['angle']}" for t in left]
    return problems


def check(job):
    kpcli, cli, name, sheet, paper, sub_title, folder = job
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "design.kicad_sch").write_text(ROOT % paper, encoding="utf-8")
    (folder / "sub.kicad_sch").write_text(SUB % (paper, sub_title), encoding="utf-8")
    (folder / "design.kicad_pro").write_text(json.dumps({
        "schematic": {"page_layout_descr_file": "page.kicad_wks"}, "text_variables": {"PRODUCT": "Lamp"}}), encoding="utf-8")
    (folder / "page.kicad_wks").write_text(sheet, encoding="utf-8")
    # an empty folder of its own for the pictures: no old picture can be taken for a new one
    run = subprocess.run([cli, "sch", "export", "svg", "-o", str(folder / "svg"), str(folder / "design.kicad_sch")], capture_output=True)
    out = subprocess.run([kpcli, "sheetframe", str(folder / "design.kicad_sch")], capture_output=True, encoding="utf-8")
    pictures = [folder / "svg" / "design.svg", folder / "svg" / "design-Sub.svg"]

    if run.returncode or out.returncode or not all(p.exists() for p in pictures):
        return name, ["no pictures: " + run.stderr.decode(errors="replace")[-200:] + out.stderr[-200:]], 0

    pages = netloom_pages(out.stdout)
    problems, count = [], 0

    for number, picture in enumerate(pictures):
        theirs = kicad_page(picture)

        if number == 0:
            # the box of the sub-sheet and its two names
            theirs = ([l for l in theirs[0] if not near(l[1], ((100, 60), (100, 80))) and not near(l[1], ((100, 80), (130, 80)))
                       and not near(l[1], ((100, 60), (130, 60))) and not near(l[1], ((130, 60), (130, 80)))], theirs[1], theirs[2])

        count += sum(len(part) for part in theirs)
        problems += [f"page {number + 1}: {p}" for p in compare(theirs, pages[number])]

    return name, problems, count


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kpcli", required=True)
    ap.add_argument("--kicad", default=KICAD)
    ap.add_argument("--keep", help="folder for the projects made here")
    ap.add_argument("paths", nargs="*")
    args = ap.parse_args()
    cli = str(pathlib.Path(args.kicad) / "bin" / "kicad-cli.exe")
    global VERSION
    VERSION = subprocess.run([cli, "version"], capture_output=True, text=True).stdout.strip()
    share = pathlib.Path(args.kicad) / "share" / "kicad"
    paths = [pathlib.Path(p) for p in args.paths] or [share / "template", share / "demos"]
    files = sorted({f for p in paths for f in ([p] if p.is_file() else p.rglob("*.kicad_wks"))})
    folder = pathlib.Path(args.keep) if args.keep else pathlib.Path(tempfile.mkdtemp(prefix="wks"))
    sub_title = '(title_block (title "Below") (rev "C"))'
    jobs = []

    for f in files:
        paper = re.match(r"A\d", f.name)
        jobs.append((args.kpcli, cli, f.stem, f.read_text(encoding="utf-8"), paper.group(0) if paper else "A4", sub_title, folder / f"{len(jobs)}"))

    if not args.paths:
        for name, text in SYNTHETIC.items():
            jobs.append((args.kpcli, cli, name, text, "A4", sub_title, folder / f"{len(jobs)}"))
            jobs.append((args.kpcli, cli, name + ", sub-sheet without a title", text, "A3", "", folder / f"{len(jobs)}"))

    bad = 0

    with ThreadPoolExecutor(4) as pool:
        for name, problems, count in pool.map(check, jobs):
            bad += bool(problems)
            print(f"{'FAIL' if problems else 'ok  '} {name}: {count} items" + "".join("\n       " + p for p in problems[:8])
                  + (f"\n       ... {len(problems)} in all" if len(problems) > 8 else ""))

    print(f"{len(jobs) - bad} of {len(jobs)} ok")

    if not args.keep:
        shutil.rmtree(folder, ignore_errors=True)

    return 1 if bad else 0


if __name__ == "__main__":
    raise SystemExit(main())
