#!/usr/bin/env python3
"""Place library symbols with kpcli and let KiCad judge the result.

Empty sheets are filled with random symbols of KiCad's own libraries (`kpcli schedit ... symbol`),
then kicad-cli
  * runs the ERC: a `lib_symbol_mismatch` means our copy is not KiCad's symbol, `pin_not_connected`
    and the like are expected on such a sheet and ignored;
  * exports the netlist: every symbol is there with the reference, value, unit count and library
    Netloom gave it;
  * loads and saves the sheet (`sch upgrade --force`): the symbols it writes are ours, token by token.
    For an older sheet (--version) KiCad writes the newest format: what it makes of our older text
    has to be what Netloom writes into a new sheet.

    python sch_add_symbol.py --kpcli build/kpcli --kicad-cli .../kicad-cli.exe \
        --symbols .../share/kicad/symbols [--count 2000] [--per-sheet 100] [--version 20260306] [--all]
"""
import argparse
import collections
import json
import os
import random
import re
import subprocess
import sys
import tempfile
import uuid
import xml.etree.ElementTree as ET

NEWEST = 20260306
BLANK = """(kicad_sch
\t(version %d)
\t(generator "eeschema")
\t(generator_version "10.0")
\t(uuid "%s")
\t(paper "A0")
\t(lib_symbols)
\t(sheet_instances
\t\t(path "/"
\t\t\t(page "1")
\t\t)
\t)
)
"""


def tokens(text):
    """The tree of a KiCad file as nested tuples (strings keep their quotes)."""
    stack, cur = [], []

    for m in re.finditer(r'"(?:[^"\\]|\\.)*"|\(|\)|[^\s()]+', text):
        t = m.group(0)

        if t == "(":
            stack.append(cur)
            cur = []
        elif t == ")":
            done = tuple(cur)
            cur = stack.pop()
            cur.append(done)
        else:
            cur.append(t)

    return cur[0]


def canonical(node):
    """A symbol without the order of its members (KiCad sorts pins and shapes when it saves)."""
    if isinstance(node, str):
        return node

    kids = [canonical(k) for k in node]
    head = [k for k in kids if isinstance(k, str)]
    rest = sorted((k for k in kids if not isinstance(k, str)), key=repr)

    if kids and kids[0] in ("pts",):
        return tuple(kids)

    return tuple(head + rest)


def without_ids(node):
    """The same tree without its UUIDs and sheet paths."""
    if isinstance(node, str):
        return "" if re.fullmatch(r'"/?[0-9a-f]{8}-[0-9a-f-]{27}"', node) else node

    return tuple(without_ids(k) for k in node)


def members(tree, head):
    return [k for k in tree if isinstance(k, tuple) and k and k[0] == head]


def run(args, **kw):
    return subprocess.run(args, capture_output=True, text=True, encoding="utf-8", errors="replace", **kw)


def library_symbols(path):
    with open(path, encoding="utf-8") as f:
        return re.findall(r'^\t\(symbol "((?:[^"\\]|\\.)*)"', f.read(), re.M)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kpcli", required=True)
    ap.add_argument("--kicad-cli", required=True)
    ap.add_argument("--symbols", required=True)
    ap.add_argument("--count", type=int, default=2000)
    ap.add_argument("--per-sheet", type=int, default=100)
    ap.add_argument("--version", type=int, default=NEWEST)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--all", action="store_true", help="every symbol once")
    a = ap.parse_args()

    pool = []

    for name in sorted(os.listdir(a.symbols)):
        if name.endswith(".kicad_sym"):
            lib = os.path.join(a.symbols, name)
            pool += [(lib, s) for s in library_symbols(lib)]

    rnd = random.Random(a.seed)
    chosen = pool if a.all else rnd.sample(pool, min(a.count, len(pool)))
    total = collections.Counter()
    problems = []

    for start in range(0, len(chosen), a.per_sheet):
        part = chosen[start:start + a.per_sheet]

        with tempfile.TemporaryDirectory() as tmp:
            sheet = os.path.join(tmp, "in", "probe.kicad_sch")
            os.makedirs(os.path.dirname(sheet))

            with open(sheet, "w", encoding="utf-8", newline="\n") as f:
                f.write(BLANK % (a.version, uuid.UUID(int=rnd.getrandbits(128), version=4)))

            ops = []

            for i, (lib, name) in enumerate(part):
                ops += ["symbol", lib, name, "%.2f" % (101.6 * (1 + i % 10)), "%.2f" % (101.6 * (1 + i // 10)),
                        str(90 * rnd.randrange(4))]

            out = os.path.join(tmp, "out")
            r = run([a.kpcli, "schedit", sheet, out] + ops)
            lines = [l for l in r.stdout.splitlines() if l.startswith("symbol ")]
            refused = [l for l in lines if "FAILED" in l]
            total["refused"] += len(refused)
            problems += refused
            placed = os.path.join(out, "probe.kicad_sch")

            if not os.path.exists(placed):
                problems.append("no output: " + (r.stderr or r.stdout)[-300:])
                total["sheets failed"] += 1
                continue

            got = {}

            for (lib, name), line in zip(part, lines):
                m = re.search(r" = (\S+) \[", line)

                if m and "FAILED" not in line:
                    got[m.group(1)] = os.path.splitext(os.path.basename(lib))[0] + ":" + name

            total["placed"] += len(got)

            with open(os.path.join(out, "probe.kicad_pro"), "w") as f:
                f.write("{}")  # KiCad takes the project's name from it

            # 1. ERC: is our copy of the symbol KiCad's?
            report = os.path.join(tmp, "erc.json")

            if start == 0:
                # the check has to see a damaged copy
                spoilt = os.path.join(tmp, "spoilt", "probe.kicad_sch")
                os.makedirs(os.path.dirname(spoilt))

                with open(placed, encoding="utf-8") as f, open(spoilt, "w", encoding="utf-8", newline="\n") as g:
                    g.write(re.sub(r'\(number "[^"]*"', '(number "spoilt"', f.read(), count=1))

                run([a.kicad_cli, "sch", "erc", "--format", "json", "--severity-all", "-o", report, spoilt])

                with open(report, encoding="utf-8") as f:
                    if "lib_symbol_mismatch" not in f.read():
                        sys.exit("the ERC does not compare the symbols with the libraries here")

                os.remove(report)

            r = run([a.kicad_cli, "sch", "erc", "--format", "json", "--severity-all", "-o", report, placed])

            if not os.path.exists(report):
                problems.append("erc failed: " + (r.stderr or r.stdout)[-300:])
                total["sheets failed"] += 1
                continue

            with open(report, encoding="utf-8") as f:
                for s in json.load(f)["sheets"]:
                    for v in s["violations"]:
                        if v["type"].startswith("lib_symbol") or v["type"] in ("duplicate_reference", "unannotated", "extra_units"):
                            total[v["type"]] += 1
                            problems.append("%s: %s" % (v["type"], "; ".join(i["description"] for i in v["items"])))

            # 2. the netlist has every symbol (power symbols and "not in netlist" ones are left out)
            net = os.path.join(tmp, "net.xml")
            run([a.kicad_cli, "sch", "export", "netlist", "--format", "kicadxml", "-o", net, placed])
            seen = {c.get("ref"): c.find("libsource") for c in ET.parse(net).getroot().iter("comp")}

            for ref, lib_id in got.items():
                if ref.startswith("#"):
                    continue

                src = seen.get(ref)

                if src is None or src.get("lib") + ":" + src.get("part") != lib_id.replace("{slash}", "/"):
                    total["netlist"] += 1
                    problems.append("netlist: %s %s" % (ref, lib_id))

            # 3. KiCad loads and saves: the same symbols?
            with open(placed, encoding="utf-8") as f:
                before = tokens(f.read())

            if a.version != NEWEST:
                newest = os.path.join(tmp, "newest")
                with open(sheet, encoding="utf-8") as f:
                    text = f.read().replace("(version %d)" % a.version, "(version %d)" % NEWEST)

                with open(sheet, "w", encoding="utf-8", newline="\n") as f:
                    f.write(text)

                run([a.kpcli, "schedit", sheet, newest] + ops)

                with open(os.path.join(newest, "probe.kicad_sch"), encoding="utf-8") as f:
                    before = tokens(f.read())

            run([a.kicad_cli, "sch", "upgrade", "--force", placed])

            with open(placed, encoding="utf-8") as f:
                after = tokens(f.read())

            for what, left, right in (
                    ("library copy", members(members(before, "lib_symbols")[0], "symbol"),
                     members(members(after, "lib_symbols")[0], "symbol")),
                    ("symbol", members(before, "symbol"), members(after, "symbol"))):
                if a.version != NEWEST:
                    left, right = [without_ids(n) for n in left], [without_ids(n) for n in right]

                key = (lambda n: n[1]) if what == "library copy" else (
                    lambda n: next(p[2] for p in members(n, "property") if p[1] == '"Reference"'))
                other = {key(n): canonical(n) for n in right}

                for n in left:
                    if key(n) not in other and a.version != NEWEST:
                        total[what + " refused for the old format"] += 1
                    elif other.get(key(n)) == canonical(n):
                        total[what + " same"] += 1
                    else:
                        total[what + " different"] += 1

                        if total[what + " different"] <= 5:
                            x, y = set(map(repr, canonical(n))), set(map(repr, other.get(key(n), ())))
                            problems.append("%s %s:\n    ours  %s\n    KiCad %s" % (
                                what, n[1], str(sorted(x - y))[:400], str(sorted(y - x))[:400]))

        print("%d / %d  %s" % (start + len(part), len(chosen), dict(total)), flush=True)

    for p in problems[:40]:
        print(p)

    bad = sum(v for k, v in total.items()
              if not k.endswith((" same", "old format")) and k != "placed" and (k != "refused" or a.version == NEWEST))
    print("RESULT", dict(total), "OK" if bad == 0 else "PROBLEMS")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
