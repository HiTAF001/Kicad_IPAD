#!/usr/bin/env python3
"""Oracle for kpcli sch2pcb ("Update PCB from Schematic") on projects with changes.

Each case copies a project (root schematic, its sub-sheets and the board), changes the
schematic (text edits) and/or the board (KiCad's pcbnew module), and then:
  1. kpcli sch2pcb prints the plan and applies it to out/<root>.kicad_pcb;
  2. kicad-cli pcb drc --schematic-parity runs before and after the update;
  3. pcbnew loads the updated board: item counts are compared with the input; pad pin
     functions and types, fabrication attributes and fields with kicad-cli's netlist (new
     fields must be hidden, on the side's Fab layer, at the footprint origin); and KiCad's net
     propagation (which runs when KiCad commits its own update) is run on it to find tracks
     and vias KiCad would have moved to the pads' new nets.
A case passes when the update ran, after it KiCad's parity check finds only what the plan
reports as not done (missing footprints, other footprint ids, footprints without a symbol),
and nothing was lost. Gaps against KiCad's own update with its default options are listed
separately (KiCad also replaces footprints whose library id changed). With --fp-dir (KiCad's
footprints folder) missing footprints are added from their libraries, and then KiCad must
find none. Last run (2026-11-28, KiCad 10.0.4): 27/27 cases pass, with and without --fp-dir.

Run with KiCad's Python, which has pcbnew (Windows):
  & "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" tools/oracle/sch_pcb_update.py `
      build/kpcli samples/pic_programmer.kicad_sch samples/pic_programmer.kicad_pcb out
  options: --case NAME (repeatable), --kicad-cli PATH, --fp-dir DIR, --verbose
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import uuid
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sch_net_compare import find, parse, unescape  # noqa: E402

import pcbnew  # noqa: E402  (KiCad's Python)

# ---------------------------------------------------------------------- schematic text edits


def block_end(text, start):
    depth, i, in_str = 0, start, False
    while i < len(text):
        ch = text[i]
        if in_str:
            if ch == "\\":
                i += 1
            elif ch == '"':
                in_str = False
        elif ch == '"':
            in_str = True
        elif ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    raise ValueError("unbalanced s-expression")


def symbol_blocks(text, ref):
    """(start, end) of the placed symbols with reference ref; start is at the tab."""
    out = []
    for m in re.finditer(r"\n\t\(symbol\r?\n", text):
        s = m.start() + 1
        e = block_end(text, s)
        b = text[s:e]
        if ('(property "Reference" "%s"' % ref) in b or ('(reference "%s")' % ref) in b:
            out.append((s, e))
    return out


def locate(files, ref):
    hits = [(f, se) for f, t in files.items() for se in symbol_blocks(t, ref)]
    if len(hits) != 1:
        raise ValueError("%s: %d symbol blocks" % (ref, len(hits)))
    return hits[0]


def shift_at(block, dx, dy):
    def one(m):
        return "(at %s %s" % (fmt(float(m.group(1)) + dx), fmt(float(m.group(2)) + dy))
    return re.sub(r"\(at (-?[\d.]+) (-?[\d.]+)", one, block)


def fmt(v):
    s = ("%.4f" % v).rstrip("0").rstrip(".")
    return "0" if s == "-0" else s


def sch_field(ref, name, value):
    def run(files):
        f, (s, e) = locate(files, ref)
        b = files[f][s:e]
        pat = r'(\(property "%s" ")((?:[^"\\]|\\.)*)(")' % re.escape(name)
        b, n = re.subn(pat, lambda m: m.group(1) + value + m.group(3), b, count=1)
        if not n:
            raise ValueError("%s has no field %s" % (ref, name))
        if name == "Reference":
            b = b.replace('(reference "%s")' % ref, '(reference "%s")' % value)
        files[f] = files[f][:s] + b + files[f][e:]
    return run


def sch_delete(ref):
    def run(files):
        f, (s, e) = locate(files, ref)
        t = files[f]
        files[f] = t[:s] + t[e + (2 if t.startswith("\r\n", e) else 1):]
    return run


def sch_place(ref, x, y, copy_as=None):
    """Move the symbol to (x, y), or with copy_as place a copy with that reference there."""
    def run(files):
        f, (s, e) = locate(files, ref)
        b = files[f][s:e]
        m = re.search(r"\(at (-?[\d.]+) (-?[\d.]+)", b)
        b = shift_at(b, x - float(m.group(1)), y - float(m.group(2)))
        if copy_as:
            b = re.sub(r'\(uuid "[^"]*"\)', lambda _: '(uuid "%s")' % uuid.uuid4(), b)
            b = b.replace('(property "Reference" "%s"' % ref, '(property "Reference" "%s"' % copy_as)
            b = b.replace('(reference "%s")' % ref, '(reference "%s")' % copy_as)
            nl = "\r\n" if "\r\n" in files[f] else "\n"
            files[f] = files[f][:e] + nl + b + files[f][e:]
        else:
            files[f] = files[f][:s] + b + files[f][e:]
    return run


def sch_flag(ref, name, value):
    """A flag of the symbol such as (dnp no) or (in_bom yes)."""
    def run(files):
        f, (s, e) = locate(files, ref)
        b, n = re.subn(r"\(%s (yes|no)\)" % name, "(%s %s)" % (name, value), files[f][s:e], count=1)
        if not n:
            raise ValueError("%s has no flag %s" % (ref, name))
        files[f] = files[f][:s] + b + files[f][e:]
    return run


def sch_add_field(ref, name, value):
    """A new hidden user field, after the symbol's last property."""
    def run(files):
        f, (s, e) = locate(files, ref)
        b = files[f][s:e]
        last = [m.start() for m in re.finditer(r"\n\t\t\(property ", b)][-1] + 1
        end = block_end(b, last)
        nl = "\r\n" if "\r\n" in b else "\n"
        b = b[:end] + nl + '\t\t(property "%s" "%s" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))' % (
            name, value) + b[end:]
        files[f] = files[f][:s] + b + files[f][e:]
    return run


def sch_label(old, new):
    def run(files):
        n = 0
        for f in files:
            files[f], k = re.subn(r'\(label "%s"' % re.escape(old), '(label "%s"' % new, files[f])
            n += k
        if not n:
            raise ValueError("no label %s" % old)
    return run


# ------------------------------------------------------------------------------ board edits


def footprint(board, ref):
    fp = board.FindFootprintByReference(ref)
    if fp is None:
        raise ValueError("no footprint %s" % ref)
    return fp


def pcb_value(ref, value):
    return lambda b: footprint(b, ref).SetValue(value)


def pcb_reference(ref, new):
    return lambda b: footprint(b, ref).SetReference(new)


def pcb_clear_path(ref):
    return lambda b: footprint(b, ref).SetPath(pcbnew.KIID_PATH())


def pcb_delete(ref):
    """A text edit of the board file: BOARD.Remove/Delete from Python corrupts later loads."""
    def run(text):
        for m in re.finditer(r"\n\t\(footprint ", text):
            s = m.start() + 1
            e = block_end(text, s)
            if ('(property "Reference" "%s"' % ref) in text[s:e]:
                return text[:s] + text[e + (2 if text.startswith("\r\n", e) else 1):]
        raise ValueError("no footprint %s" % ref)
    run.on_text = True
    return run


def pcb_pin_function(ref, pad, function):
    return lambda b: footprint(b, ref).FindPadByNumber(pad).SetPinFunction(function)


def pcb_pin_clear(ref, pad):
    """No pin function and no pin type: the update has to write both nodes."""
    def run(b):
        p = footprint(b, ref).FindPadByNumber(pad)
        p.SetPinFunction("")
        p.SetPinType("")
    return run


def pcb_attrs(ref, dnp, bom, pos):
    def run(b):
        fp = footprint(b, ref)
        fp.SetDNP(dnp)
        fp.SetExcludedFromBOM(bom)
        fp.SetExcludedFromPosFiles(pos)
    return run


def pcb_remove_field(ref, name):
    """A text edit: the footprint loses a field, the update has to add it again."""
    def run(text):
        for m in re.finditer(r"\n\t\(footprint ", text):
            s = m.start() + 1
            e = block_end(text, s)
            blk = text[s:e]
            if ('(property "Reference" "%s"' % ref) not in blk:
                continue
            p = blk.find('\n\t\t(property "%s"' % name)
            if p < 0:
                raise ValueError("%s has no field %s" % (ref, name))
            q = block_end(blk, p + 3)
            if blk[p - 1] == "\r":
                p -= 1
            return text[:s] + blk[:p] + blk[q:] + text[e:]
        raise ValueError("no footprint %s" % ref)
    run.on_text = True
    return run


def pcb_pad_net(ref, pad, net):
    def run(b):
        p = footprint(b, ref).FindPadByNumber(pad)
        if net:
            p.SetNet(b.FindNet(net))
        else:
            p.SetNetCode(0)
    return run


# ---------------------------------------------------------------------------------- cases

CASES = [
    ("unchanged", [], []),
    ("value", [sch_field("R3", "Value", "22K")], []),
    ("footprint-id", [sch_field("R3", "Footprint", "Resistor_SMD:R_0805_2012Metric")], []),
    ("reference", [sch_field("R3", "Reference", "R30")], []),
    ("symbol-deleted", [sch_delete("C3")], []),
    ("symbol-added", [sch_place("R3", 25.4, 25.4, copy_as="R99")], []),
    ("symbol-moved-away", [sch_place("R2", 25.4, 25.4)], []),
    ("net-renamed", [sch_label("PC-DATA-IN", "PC-DATA-RX")], []),
    ("nets-merged", [sch_label("VPP_ON", "PC-DATA-IN")], []),
    ("subsheet-value", [sch_field("U5", "Value", "74HC125")], []),
    ("field-changed", [sch_field("R3", "Datasheet", "https://example.com/r.pdf")], []),
    ("dnp", [sch_flag("R3", "dnp", "yes")], []),
    ("bom-excluded", [sch_flag("R3", "in_bom", "no")], []),
    ("pos-excluded", [sch_flag("R3", "in_pos_files", "no")], []),
    ("field-added", [sch_add_field("R13", "MPN", "CFR-25JB-10K")], []),
    ("back-field-added", [sch_add_field("JP1", "MPN", "SJ-2")], []),
    ("board-attributes", [], [pcb_attrs("R3", True, True, True)]),
    ("board-field-removed", [], [pcb_remove_field("R3", "Description")]),
    ("board-pin-cleared", [], [pcb_pin_clear("U5", "2")]),
    ("board-pin-function", [], [pcb_pin_function("U5", "1", "WRONG")]),
    ("board-value", [], [pcb_value("R3", "99K")]),
    ("board-reference", [], [pcb_reference("R3", "R300")]),
    ("board-no-path", [], [pcb_clear_path("R3")]),
    ("board-pad-net", [], [pcb_pad_net("R3", "1", "GND")]),
    ("board-pad-no-net", [], [pcb_pad_net("R3", "2", "")]),
    ("board-footprint-deleted", [], [pcb_delete("R3")]),
    ("mixed", [sch_field("R4", "Value", "4K7"), sch_label("VPP_ON", "VPP_ENABLE"), sch_delete("C3")],
     [pcb_pad_net("R3", "1", "GND")]),
]

# ------------------------------------------------------------------------------ the checks


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", **kw)


def parity(cli, board):
    out = board + ".drc.json"
    if os.path.exists(out):
        os.remove(out)
    r = run([cli, "pcb", "drc", "--schematic-parity", "--severity-all", "--format", "json", "-o", out, board],
            timeout=600)
    if not os.path.exists(out):
        raise RuntimeError("kicad-cli drc failed: %s %s" % (r.stdout, r.stderr))
    d = json.load(open(out, encoding="utf-8"))
    par = [(v["type"], v["description"], " | ".join(i["description"] for i in v.get("items", [])))
           for v in d.get("schematic_parity", [])]
    other = Counter(v["type"] for v in d.get("violations", []))
    other["unconnected"] = len(d.get("unconnected_items", []))
    return par, other


def netlist(cli, root, tmp):
    out = os.path.join(tmp, "k.net")
    run([cli, "sch", "export", "netlist", "--format", "kicadsexpr", "-o", out, root], timeout=300)
    tree = parse(open(out, encoding="utf-8").read())
    pins, names = {}, set()
    for net in find(tree, "nets")[1:]:
        name = unescape(find(net, "name")[1])
        names.add(name)
        for c in net[1:]:
            if isinstance(c, list) and c and c[0] == "node":
                fn = find(c, "pinfunction")
                ty = find(c, "pintype")
                pins[(find(c, "ref")[1], find(c, "pin")[1])] = (
                    name, unescape(fn[1]) if fn else "", ty[1] if ty else "")
    comps = {}
    for c in find(tree, "components")[1:]:
        if not isinstance(c, list):
            continue
        fields = {}
        for fl in (find(c, "fields") or [])[1:]:
            if isinstance(fl, list) and fl[0] == "field":
                vals = [x for x in fl[1:] if not isinstance(x, list)]
                fields[unescape(find(fl, "name")[1])] = unescape(vals[0]) if vals else ""
        props = {find(p, "name")[1] for p in c[1:] if isinstance(p, list) and p[0] == "property"}
        comps[find(c, "ref")[1]] = {"fields": fields, "props": props}
    return pins, names, comps


KEEP = []  # boards are never freed: freeing them from Python breaks later LoadBoard calls


def file_track_nets(path):
    """uuid -> net name of the segments, arcs and vias as the board file writes them."""
    text = open(path, encoding="utf-8").read()
    codes = {m.group(1): unescape(m.group(2)) for m in re.finditer(r'\n\t\(net (\d+) "((?:[^"\\]|\\.)*)"\)', text)}
    out = {}
    for m in re.finditer(r"\n\t\((segment|arc|via)\b", text):
        s = m.start() + 1
        body = text[s:block_end(text, s)]
        u = re.search(r'\((?:uuid|tstamp) "?([^")\s]+)"?\)', body)
        n = re.search(r'\(net (?:"((?:[^"\\]|\\.)*)"|(\d+))\)', body)
        if u:
            out[u.group(1)] = "" if not n else unescape(n.group(1)) if n.group(1) is not None else codes.get(n.group(2), "")
    return out


def board_facts(path):
    b = pcbnew.LoadBoard(path)
    KEEP.append(b)
    tracks = list(b.GetTracks())
    facts = {
        "footprints": len(b.GetFootprints()),
        "tracks": sum(1 for t in tracks if t.GetClass() != "PCB_VIA"),
        "vias": sum(1 for t in tracks if t.GetClass() == "PCB_VIA"),
        "zones": len(b.Zones()),
        "pads": {},
        "paths": {},
    }
    facts["attrs"], facts["fields"] = {}, {}
    for fp in b.GetFootprints():
        ref = fp.GetReference()
        facts["paths"][ref] = fp.GetPath().AsString()
        facts["attrs"][ref] = (fp.IsDNP(), fp.IsExcludedFromBOM(), fp.IsExcludedFromPosFiles())
        pos, angle = fp.GetPosition(), fp.GetOrientation().AsDegrees() % 360
        fields = {}
        for f in fp.GetFields():
            fpos = f.GetPosition()
            fields[f.GetName()] = {
                "text": f.GetText(), "visible": f.IsVisible(),
                "layer": "B.Fab" if f.GetLayer() == pcbnew.B_Fab else "F.Fab" if f.GetLayer() == pcbnew.F_Fab else "other",
                "at_origin": (fpos.x, fpos.y) == (pos.x, pos.y),
                "turned": abs((f.GetTextAngle().AsDegrees() - angle + 180) % 360 - 180) < 1e-6,
                "fab": "B.Fab" if fp.IsFlipped() else "F.Fab"}
        facts["fields"][ref] = fields
        for p in fp.Pads():
            facts["pads"][(fp.GetReference(), p.GetNumber())] = (p.GetNetname(), p.GetPinFunction(), p.GetPinType())
    # KiCad propagates pad nets to tracks and vias when it builds connectivity (on load, and
    # when it commits its own update); compare with the nets the file itself gives them
    in_file = file_track_nets(path)
    facts["propagated"] = sorted("%s %s -> %s" % (t.GetClass(), in_file.get(t.m_Uuid.AsString()), t.GetNetname())
                                 for t in tracks if in_file.get(t.m_Uuid.AsString(), "") != t.GetNetname())
    facts["zone_nets"] = [z.GetNetname() for z in b.Zones() if z.IsOnCopperLayer() and not z.GetIsRuleArea()]
    return facts


def plan_of(text):
    lines = [l.split("\t", 2) for l in text.splitlines() if re.match(r"\d+\t", l)]
    m = re.search(r"^changes (\d+)", text, re.M)
    return lines, int(m.group(1)) if m else -1


KIND = {1: "match-ref", 2: "reference", 3: "value", 4: "association", 5: "footprint-differs", 6: "connect",
        7: "reconnect", 8: "disconnect", 9: "no-pin", 10: "net-add", 11: "net-rename", 12: "net-remove",
        13: "net-items-stay", 14: "net-kept", 15: "missing", 16: "extra", 17: "incomplete",
        18: "items-reconnect", 19: "zone-reconnect", 20: "fields", 21: "attribute", 22: "pin-functions",
        23: "add-footprint"}


def lib_id_message(desc, ids):
    return any(i and i in desc for i in ids)


def check_case(a, name, sch_ops, pcb_ops):
    case = os.path.join(a.workdir, name)
    shutil.rmtree(case, ignore_errors=True)
    out = os.path.join(case, "out")
    os.makedirs(out)
    src = os.path.dirname(os.path.abspath(a.root))
    files = {}
    for f in os.listdir(src):
        if f.endswith(".kicad_sch"):
            files[f] = open(os.path.join(src, f), encoding="utf-8", newline="").read()
    for op in sch_ops:
        op(files)
    stem = os.path.splitext(os.path.basename(a.root))[0]
    for d in (case, out):
        for f, t in files.items():
            open(os.path.join(d, f), "w", encoding="utf-8", newline="").write(t)
    board = os.path.join(case, stem + ".kicad_pcb")
    shutil.copyfile(a.board, board)
    board_ops = [op for op in pcb_ops if not getattr(op, "on_text", False)]
    if board_ops:
        b = pcbnew.LoadBoard(board)
        KEEP.append(b)
        for op in board_ops:
            op(b)
        pcbnew.SaveBoard(board, b)
    for op in pcb_ops:
        if getattr(op, "on_text", False):
            text = open(board, encoding="utf-8", newline="").read()
            open(board, "w", encoding="utf-8", newline="").write(op(text))
    root = os.path.join(case, stem + ".kicad_sch")
    updated = os.path.join(out, stem + ".kicad_pcb")

    plan_run = run([a.kpcli, "sch2pcb", root, board, updated] + (["--fp-dir", a.fp_dir] if a.fp_dir else []), timeout=300)
    lines, changes = plan_of(plan_run.stdout)
    problems, gaps = [], []
    if plan_run.returncode != 0:
        problems.append("kpcli sch2pcb exit %d: %s" % (plan_run.returncode, plan_run.stderr.strip()))
    if not os.path.exists(updated):
        if changes != 0:
            problems.append("no updated board although the plan has %d changes" % changes)
        shutil.copyfile(board, updated)

    par0, drc0 = parity(a.kicad_cli, board)
    par1, drc1 = parity(a.kicad_cli, updated)
    pins, netnames, comps = netlist(a.kicad_cli, root, case)
    refs = set(comps)
    f0, f1 = board_facts(board), board_facts(updated)
    kinds = Counter(KIND.get(int(l[0]), l[0]) for l in lines)

    # after the update KiCad may only find what the plan leaves alone
    want_ids = [m.group(1) for l in lines if l[0] == "5" for m in [re.search(r"the symbol says (\S+);", l[2])] if m]
    for typ, desc, items in par1:
        if typ == "missing_footprint" and kinds["missing"]:
            gaps.append("KiCad adds the missing footprint: " + desc)
        elif typ == "extra_footprint" and kinds["extra"]:
            continue
        elif typ == "lib_footprint_mismatch" or (typ == "footprint_symbol_mismatch" and lib_id_message(desc, want_ids)):
            gaps.append("KiCad replaces the footprint: " + desc)
        elif typ == "footprint_symbol_field_mismatch":
            gaps.append("KiCad updates the fields: " + desc + " [" + items + "]")
        elif (typ, desc, items) in par0 and typ in ("footprint_filters_mismatch", "duplicate_footprints"):
            continue
        else:
            problems.append("after the update KiCad still finds %s: %s [%s]" % (typ, desc, items))

    for k in ("footprints", "tracks", "vias", "zones"):
        if k == "footprints" and f1[k] == f0[k] + kinds["add-footprint"]:
            continue  # added from the libraries (--fp-dir)
        if f0[k] != f1[k]:
            problems.append("%s: %d before, %d after" % (k, f0[k], f1[k]))

    # pads of footprints that have a symbol: pin function and type as KiCad's update sets them
    pinfn = []
    for (ref, num), (net, fn, ty) in f1["pads"].items():
        if ref in refs and (ref, num) in pins and net:
            want = pins[(ref, num)]
            if (fn, ty) != (want[1], want[2]):
                pinfn.append("%s.%s %r/%r, KiCad: %r/%r" % (ref, num, fn, ty, want[1], want[2]))
    if pinfn:
        problems.append("%d pads keep another pin function/type, e.g. %s" % (len(pinfn), pinfn[0]))

    # fabrication attributes and fields as KiCad's update (default options) leaves them
    for ref, comp in comps.items():
        if ref not in f1["attrs"]:
            continue
        want = tuple(p in comp["props"] for p in ("dnp", "exclude_from_bom", "exclude_from_pos_files"))
        if f1["attrs"][ref] != want:
            problems.append("%s attributes dnp/bom/pos %s, KiCad: %s" % (ref, f1["attrs"][ref], want))
        have = f1["fields"][ref]
        for fname, value in comp["fields"].items():
            if fname in ("Reference", "Value", "Footprint", "Component Class"):
                continue
            if fname not in have or have[fname]["text"] != value:
                problems.append("%s field %s is %r, KiCad: %r" % (
                    ref, fname, have[fname]["text"] if fname in have else None, value))
            elif fname not in f0["fields"].get(ref, {}):
                nf = have[fname]
                if nf["visible"] or nf["layer"] != nf["fab"] or not nf["at_origin"] or not nf["turned"]:
                    problems.append("%s new field %s: %s (KiCad: hidden, on %s, at the origin, turned with it)" % (
                        ref, fname, nf, nf["fab"]))
    for ref, path in f1["paths"].items():
        if ref not in refs and path and kinds["extra"]:
            gaps.append("KiCad clears the symbol path of %s (no symbol)" % ref)
    new_prop = [p for p in f1["propagated"] if p not in f0["propagated"]]
    if new_prop:
        gaps.append("KiCad's commit would move %d tracks/vias to their pads' nets, e.g. %s" % (len(new_prop), new_prop[0]))
    dead = [z for z in f1["zone_nets"] if z and z not in netnames]
    if dead:
        gaps.append("zones on nets the schematic does not have: %s" % ", ".join(sorted(set(dead))))

    more = {k: drc1[k] - drc0.get(k, 0) for k in drc1 if drc1[k] > drc0.get(k, 0)}
    return {"name": name, "changes": changes, "kinds": kinds, "par0": par0, "par1": par1, "problems": problems,
            "gaps": gaps, "drc_more": more, "plan": plan_run.stdout}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("kpcli")
    ap.add_argument("root")
    ap.add_argument("board")
    ap.add_argument("workdir")
    ap.add_argument("--case", action="append")
    ap.add_argument("--kicad-cli", default=shutil.which("kicad-cli")
                    or r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe")
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--fp-dir", help="KiCad footprint libraries (<Lib>.pretty folders): missing footprints are added")
    a = ap.parse_args()
    a.kpcli = os.path.abspath(a.kpcli)
    os.makedirs(a.workdir, exist_ok=True)

    failed = 0
    for name, sch_ops, pcb_ops in CASES:
        if a.case and name not in a.case:
            continue
        r = check_case(a, name, sch_ops, pcb_ops)
        ok = not r["problems"]
        failed += not ok
        kinds = ", ".join("%s %d" % kv for kv in sorted(r["kinds"].items()))
        print("%-24s %s  plan: %d changes (%s); KiCad parity %d -> %d" % (
            name, "ok  " if ok else "FAIL", r["changes"], kinds, len(r["par0"]), len(r["par1"])))
        for p in r["problems"]:
            print("    problem: " + p)
        for g in r["gaps"]:
            print("    gap: " + g)
        if r["drc_more"]:
            print("    more DRC violations after: %s" % r["drc_more"])
        if a.verbose:
            for p in r["par0"]:
                print("    parity before: %s: %s [%s]" % p)
            for p in r["par1"]:
                print("    parity after:  %s: %s [%s]" % p)
            print("    " + r["plan"].replace("\n", "\n    "))
    print("%d case(s) failed" % failed)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
