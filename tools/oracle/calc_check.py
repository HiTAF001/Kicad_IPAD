#!/usr/bin/env python3
"""The calculators (core/src/calc_tools.cpp) against a second calculation written from the same standards.

Random inputs for every tool. Attenuators and dividers are checked as circuits (what a source sees and what
arrives at the load), resistor combinations by adding up the printed expression and, for up to three
resistors, by trying all of them. The formulas and constants are those of KiCad 10's PCB calculator
(IPC-2221 track, via and spacing, fusing, cable, regulator).

  python tools/oracle/calc_check.py --kpcli build/kpcli.exe [--count 20] [--seed 1] [--fixture samples/calc/tools.txt]
"""
import argparse
import itertools
import math
import pathlib
import random
import subprocess
import sys

RHO = 1.72e-8
E24 = [1.0, 1.1, 1.2, 1.3, 1.5, 1.6, 1.8, 2.0, 2.2, 2.4, 2.7, 3.0, 3.3, 3.6, 3.9, 4.3, 4.7, 5.1, 5.6, 6.2, 6.8, 7.5, 8.2, 9.1]
AWG = {n + 3: d for n, d in ((n, 0.127 * 92 ** ((36 - n) / 39)) for n in range(-3, 31))}
SPACING = {  # IPC-2221A table 6-1: upper end of the range -> B1 B2 B3 B4 A5 A6 A7
    15: (.05, .1, .1, .05, .13, .13, .13), 30: (.05, .1, .1, .05, .13, .25, .13), 50: (.1, .6, .6, .13, .13, .4, .13),
    100: (.1, .6, 1.5, .13, .13, .5, .13), 150: (.2, .6, 3.2, .4, .4, .8, .4), 170: (.2, 1.25, 3.2, .4, .4, .8, .4),
    250: (.2, 1.25, 6.4, .4, .4, .8, .4), 300: (.2, 1.25, 12.5, .4, .4, .8, .8), 500: (.25, 2.5, 12.5, .8, .8, 1.5, .8)}
OVER = (.0025, .005, .025, .00305, .00305, .00305, .00305)
SPACING_ROWS = ["B1: inner layers", "B2: outer layers, bare, up to 3050 m", "B3: outer layers, bare, above 3050 m",
                "B4: outer layers, solder mask", "A5: outer layers, coated after assembly", "A6: pins and pads, bare",
                "A7: pins and pads, coated after assembly"]


def log_random(low, high):
    return float(f"{math.exp(random.uniform(math.log(low), math.log(high))):.4g}")


def par(*r):
    return 1 / sum(1 / x if x else math.inf for x in r)


def ipc(k, rise, mm2):
    return k * rise ** 0.44 * (mm2 / 0.0254 ** 2) ** 0.725


def track():
    goal, i, w, t, rise, length = random.randrange(2), log_random(.05, 30), log_random(.1, 9), log_random(9, 210), \
        log_random(2, 90), log_random(1, 500)
    args = dict(goal=goal, current=i, width=w, thickness=t, rise=rise, length=length)
    out = {}

    for name, k in (("Outer layer", .048), ("Inner layer", .024)):
        if goal:
            area = w * t / 1000
            i = ipc(k, rise, area)
            out[f"{name}/Highest current"] = i
        else:
            low, high = 1e-9, 1e6  # find the area by trying

            for _ in range(200):
                area = math.sqrt(low * high)
                low, high = (area, high) if ipc(k, rise, area) < i else (low, area)

            out[f"{name}/Width"] = area / t * 1000

        r = RHO * length / 1000 / (area / 1e6)
        out |= {f"{name}/Cross-section": area, f"{name}/Resistance": r, f"{name}/Voltage drop": r * i, f"{name}/Power loss": r * i * i}

    return "track", args, out


def via():
    a = dict(hole=log_random(.1, 3), plating=log_random(10, 70), length=log_random(.2, 5), pad=log_random(.3, 4), current=log_random(.1, 20),
             impedance=log_random(20, 150), er=log_random(1, 12), rise=log_random(2, 80), rise_time=log_random(.05, 20))
    a["clearance"] = round(a["pad"] * random.uniform(1.1, 3), 4)
    outer, inner = a["hole"] / 2 + a["plating"] / 1000, a["hole"] / 2
    area = math.pi * (outer ** 2 - inner ** 2)  # a ring
    r = RHO * a["length"] / 1000 / (area / 1e6)
    c = 1.41 / .0254 * a["er"] * a["length"] / 1000 * a["pad"] / (a["clearance"] - a["pad"]) * 1e-12  # Johnson & Graham, inches
    ind = 5.08 / .0254 * a["length"] / 1000 * (math.log(4 * a["length"] / a["hole"]) + 1) * 1e-9
    return "via", a, {"Resistance": r, "Voltage drop": r * a["current"], "Power loss": r * a["current"] ** 2,
                      "Highest current": ipc(.048, a["rise"], area), "Thermal resistance": 2.49e-3 * a["length"] * 1000 / area,
                      "~Capacitance": c, "~Added to the rise time": 1.1 * c * a["impedance"], "Inductance": ind,
                      "Reactance": math.pi * ind / (a["rise_time"] * 1e-9)}


def spacing():
    v = random.choice([log_random(1, 499), log_random(501, 5000), 15, 30, 50, 100, 150, 170, 250, 300, 500])
    row = SPACING[min(k for k in SPACING if k >= v)] if v <= 500 else [a + b * (v - 500) for a, b in zip(SPACING[500], OVER)]
    return "spacing", dict(voltage=v), dict(zip(SPACING_ROWS, row))


def regulator():
    kind, goal = random.randrange(2), random.randrange(3)
    v = round(random.uniform(.6, 2.5), 3)
    a = dict(type=kind, goal=goal, vref=v, vref_min=round(v * .97, 4), vref_max=round(v * 1.02, 4), tolerance=random.choice([0, 1, 5]),
             iadj=random.choice([0, 50]), iadj_max=100, r1=log_random(100, 1000), r2=log_random(100, 9000), vout=round(v + random.uniform(.5, 20), 2))

    def out(r1, r2, ref, adj):  # the current through R1 (and the pin) flows through R2
        return ref + (ref / r1 + adj * 1e-6) * r2 if kind == 0 else ref / r2 * (r1 + r2)

    rows, r1, r2 = {}, a["r1"], a["r2"]

    if goal < 2:
        low, high = 1e-6, 1e12
        rising = (goal == 1) == (kind == 0)

        for _ in range(200):
            r = math.sqrt(low * high)
            got = out(r, r2, v, a["iadj"]) if goal == 0 else out(r1, r, v, a["iadj"])
            low, high = (r, high) if (got < a["vout"]) == rising else (low, r)

        if goal == 0:
            r1 = r
        else:
            r2 = r

        if kind == 0 and goal == 0 and v + a["iadj"] * 1e-6 * r2 >= a["vout"]:
            return "regulator", a, None

        rows["R1" if goal == 0 else "R2"] = r

    t = a["tolerance"] / 100
    corners = [out(r1 * x, r2 * y, v, a["iadj"]) for x in (1 - t, 1 + t) for y in (1 - t, 1 + t)]
    rows["Output voltage"] = out(r1, r2, v, a["iadj"])
    rows["Lowest"] = min(out(r1 * x, r2 * y, a["vref_min"], a["iadj"]) for x in (1 - t, 1 + t) for y in (1 - t, 1 + t))
    rows["Highest"] = max(out(r1 * x, r2 * y, a["vref_max"], a["iadj_max"]) for x in (1 - t, 1 + t) for y in (1 - t, 1 + t))
    assert rows["Lowest"] <= min(corners) and rows["Highest"] >= max(corners)
    return "regulator", a, rows


def divider():
    goal, vin = random.randrange(3), log_random(1, 400)
    a = dict(goal=goal, vin=vin, vout=round(vin * random.uniform(.05, .95), 4), r1=log_random(10, 1e6), r2=log_random(10, 1e6))
    r1, r2 = a["r1"], a["r2"]

    if goal == 1:
        r1 = (vin - a["vout"]) / (a["vout"] / r2)
    elif goal == 2:
        r2 = a["vout"] / ((vin - a["vout"]) / r1)

    i = vin / (r1 + r2)
    rows = {"Output voltage": i * r2, "Current": i, "Power in R1": i * i * r1, "Power in R2": i * i * r2, "Output resistance": par(r1, r2)}
    return "divider", a, rows | ({1: {"R1": r1}, 2: {"R2": r2}}.get(goal, {}))


def led():
    n, v = random.randint(1, 5), round(random.uniform(1.5, 3.5), 2)
    a = dict(count=n, forward=v, supply=round(n * v + random.uniform(-1, 20), 2), current=log_random(.5, 100))
    rest = a["supply"] - n * v

    if rest <= 1e-9:
        return "led", a, None

    r = rest / a["current"] * 1000
    chosen = min(e * 10 ** d for e in E24 for d in range(-3, 8) if e * 10 ** d >= r * (1 - 1e-9))
    return "led", a, {"Resistor": r, "Next higher in E24": chosen, "Current with it": rest / chosen, "Power in the resistor": rest ** 2 / chosen}


def rc():
    a = dict(goal=random.randrange(3), frequency=log_random(1, 1e7), r=log_random(10, 1e6), c=log_random(1e-12, 1e-4))
    r = 1 / (2 * math.pi * a["frequency"] * a["c"]) if a["goal"] == 1 else a["r"]
    c = 1 / (2 * math.pi * a["frequency"] * a["r"]) if a["goal"] == 2 else a["c"]
    return "rc", a, {"Cutoff frequency (−3 dB)": 1 / (2 * math.pi * r * c), "Time constant": r * c, "Charged to 99 %": -r * c * math.log(.01)}


def attenuator():
    """The printed resistors must match both sides and give the attenuation."""
    kind = random.randrange(4)
    a = dict(type=kind, attenuation=log_random(.5, 40), zin=random.choice([50, 75, 300, log_random(20, 600)]), zout=random.choice([50, 75, 600]))
    ratio = max(a["zin"], a["zout"]) / min(a["zin"], a["zout"])
    least = 20 * math.log10(math.sqrt(ratio) + math.sqrt(ratio - 1))

    if kind < 2 and least > a["attenuation"]:
        return "attenuator", a, None

    def check(rows):
        zi, zo, want = a["zin"] if kind < 2 else a["zout"], a["zout"], a["attenuation"] if kind < 3 else 20 * math.log10(2)
        r = [v or 1e-12 for v in rows.values()]

        if kind == 0:
            r = [x if 0 < x < 1e12 else math.inf for x in rows.values()]
            right = par(r[2], zo)
            seen, back = par(r[0], r[1] + right), par(r[2], r[1] + par(r[0], zi))
            ratio_v = right / (r[1] + right)
        elif kind == 1:
            right = par(r[1], r[2] + zo)
            seen, back = r[0] + right, r[2] + par(r[1], r[0] + zi)
            ratio_v = right / (r[0] + right) * zo / (r[2] + zo)
        elif kind == 2:  # nodes: input 1 V, middle m, output o; R = zo from both to the middle
            g1, g2, g = 1 / r[0], 1 / r[1], 1 / zo
            # m (2g + g2) - o g = g ; -m g + o (g + g1 + g) = g1
            det = (2 * g + g2) * (2 * g + g1) - g * g
            m, o = (g * (2 * g + g1) + g1 * g) / det, ((2 * g + g2) * g1 + g * g) / det
            seen = back = 1 / ((1 - m) * g + (1 - o) * g1)
            ratio_v = o
        else:
            branch = r[0] + zo
            seen = back = r[0] + par(branch, branch)
            ratio_v = par(branch, branch) / seen * zo / branch

        loss = 10 * math.log10((1 / zi) / (ratio_v ** 2 / zo))
        return abs(seen / zi - 1) < 1e-6 and abs(back / zo - 1) < 1e-6 and abs(loss - want) < 1e-5

    return "attenuator", a, check


def wavelength():
    a = dict(frequency=log_random(.01, 1e5), er=round(random.uniform(1, 15), 2), mur=random.choice([1, 1, 4.2]))
    f, v = a["frequency"] * 1e6, 299792458 / math.sqrt(a["er"]) / math.sqrt(a["mur"])
    return "wavelength", a, {"Wavelength in vacuum": 299792458 / f, "Wavelength in the material": v / f, "Quarter of it": v / f / 4,
                             "Period": 1 / f, "Speed": v}


def cable():
    size = random.choice([34, *range(34)])
    a = dict(size=size, diameter=log_random(.1, 12), length=log_random(.1, 200), current=log_random(.01, 50),
             temperature=round(random.uniform(-40, 120), 1), density=random.choice([3, 5, 8]))
    d = a["diameter"] if size == 34 else AWG[size]
    area = math.pi / 4 * d * d
    rho = RHO * (1 + 3.93e-3 * (a["temperature"] - 20))
    r = rho / area * 1e6 * a["length"]
    near = "" if size == 34 else "~~"  # KiCad's table of sizes is rounded
    return "cable", a, {near + "Diameter": d, near + "Cross-section": area, near + "Highest current": area * a["density"],
                        near + "Resistance": r, near + "Voltage drop": r * a["current"], near + "Power loss": r * a["current"] ** 2,
                        near + "Full cross-section up to": rho / (math.pi * 4e-7 * math.pi * (d / 2000) ** 2)}


def fusing():
    a = dict(goal=random.randrange(4), width=log_random(.05, 5), thickness=log_random(9, 210), current=log_random(1, 500),
             time=log_random(1e-4, 3), ambient=random.choice([-20, 25, 60]))
    rho = lambda c: RHO * (1 + 3.93e-3 * (c + 273.15 - 293))
    energy = 8940 * (385 * (1084 - a["ambient"]) + 205350) / ((rho(1084) + rho(a["ambient"])) / 2)  # (A/m²)² s
    w, t, i, s = a["width"] / 1e3, a["thickness"] / 1e6, a["current"], a["time"]
    rows = [{"Fusing current": w * t * math.sqrt(energy / s)}, {"Width": i / math.sqrt(energy / s) / t * 1e3},
            {"Thickness": i / math.sqrt(energy / s) / w * 1e6}, {"Time": energy * (w * t / i) ** 2}]
    return "fusing", a, rows[a["goal"]]


def value_of(text):
    """Adds up "10k || (22k + 470)"."""
    def word(token):
        scale = {"k": 1e3, "M": 1e6}.get(token[-1], 1)
        return float(token[:-1] if scale > 1 else token) * scale

    def expression(tokens):
        value = term(tokens)

        while tokens and tokens[0] in ("+", "||"):
            op = tokens.pop(0)
            other = term(tokens)
            assert op == "+" or not tokens or tokens[0] != "+", "+ after || without brackets"
            value = value + other if op == "+" else par(value, other)

        return value

    def term(tokens):
        token = tokens.pop(0)

        if token == "(":
            value = expression(tokens)
            assert tokens.pop(0) == ")"
            return value

        return word(token)

    return expression(text.replace("(", "( ").replace(")", " )").split())


def combine():
    """Every expression must have the value it says; one to three resistors must be the best there are."""
    series = random.choice([1, 3, 6, 12, 24])
    want = log_random(8, 2e6)
    parts = [round(E24[k] * 10 ** d, 6) for d in range(1, 6) for k in range(0, 24, 24 // series)] + [1e6]
    out = random.sample(parts, 2)
    a = dict(value=want, series=[1, 3, 6, 12, 24].index(series), exclude1=out[0], exclude2=out[1])
    parts = [p for p in parts if p not in out]

    def check(rows, texts):
        left = [value_of(t.split(" = ")[0]) for t in texts.values()]

        if any(abs(l / v - 1) > 1e-9 for l, v in zip(left, rows.values())):
            return False

        errors = {k: abs(v - want) for k, v in rows.items()}
        pairs = [f(x, y) for x, y in itertools.combinations_with_replacement(parts, 2) for f in (lambda x, y: x + y, par)]
        best = {"One resistor": min(abs(p - want) for p in parts), "Two resistors": min(abs(p - want) for p in pairs)}

        if series <= 6:
            best["Three resistors"] = min(min(abs(p + q - want), abs(p * q / (p + q) - want)) for p in parts for q in pairs)

        if series <= 3:
            best["Four resistors"] = min(min(abs(p + q - want), abs(par(p, q) - want)) for p, q in itertools.combinations_with_replacement(pairs, 2))
            best["Four resistors"] = min(best["Four resistors"], *(
                abs(v - want) for p in parts for q in parts for r in pairs for v in (p + par(q, r), par(p, q + r))))

        last = math.inf

        for label in ("One resistor", "Two resistors", "Three resistors", "Four resistors"):
            if label in errors:
                if errors[label] >= last or errors[label] > best.get(label, math.inf) + 1e-9 * want:
                    return False

                last = errors[label]
            elif best.get(label, last) < last * (1 - 1e-5) - 1e-8 * want:
                return False  # it has something better and does not say it

        return True

    return "combine", a, check


def eseries():
    want = log_random(1e-3, 1e8)
    rows = {}

    for n in (3, 6, 12, 24, 48, 96, 192):
        decade = E24[::24 // n] if n <= 24 else [9.2 if round(10 ** (k / n), 2) == 9.19 else round(10 ** (k / n), 2) for k in range(n)]
        rows[f"E{n}"] = [e * 10 ** d for e in decade for d in range(-5, 10)]

    def check(got):  # in the middle between two of them either will do
        return all(abs(min(values, key=lambda v: abs(v - got[name])) / got[name] - 1) < 1e-9
                   and abs(got[name] - want) <= min(abs(v - want) for v in values) + 1e-9 * want for name, values in rows.items())

    return "eseries", dict(value=want), check


def colors():
    bands = random.randrange(3)
    digits = [random.randint(1, 9), random.randint(0, 9), random.randint(0, 9)][:2 if bands == 0 else 3]
    power = random.randrange(-2, 10)
    value = int("".join(map(str, digits))) * 10.0 ** power
    a = dict(goal=random.randrange(2), bands=bands, value=f"{value:.6g}", multiplier=power if power >= 0 else 9 - power,
             **{f"digit{k + 1}": d for k, d in enumerate(digits)})
    names = ["First digit", "Second digit", "Third digit"]
    return "colors", a, {"Resistance": value, "Colours/Multiplier": power if power >= 0 else 9 - power} \
        | {"Colours/" + n: d for n, d in zip(names, digits)}


TOOLS = [track, via, spacing, regulator, divider, led, rc, attenuator, wavelength, cable, fusing, combine, eseries, colors]


def run(kpcli, tool, args):
    done = subprocess.run([kpcli, "calc", tool, *(f"{k}={v}" for k, v in args.items())], capture_output=True, encoding="utf-8")

    if done.returncode:
        return None, None, done.stderr.strip()

    numbers, texts = {}, {}

    for line in done.stdout.splitlines():
        if line.endswith("]") and " = " in line:
            label, rest = line.split(" = ", 1)
            texts[label], number = rest[:-1].rsplit(" [", 1)
            numbers[label] = float(number)

    return numbers, texts, ""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kpcli", required=True)
    ap.add_argument("--count", type=int, default=20)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--fixture")
    opt = ap.parse_args()
    random.seed(opt.seed)
    bad = checked = 0
    fixture = ["# Written by tools/oracle/calc_check.py --fixture"]

    for make in TOOLS:
        failed = 0

        for n in range(opt.count):
            tool, args, want = make()
            got, texts, error = run(opt.kpcli, tool, args)
            wrong = []

            if want is None or got is None:
                wrong = [] if want is None and got is None else [error or "not refused"]
            elif callable(want):
                ok = want(got, texts) if make is combine else want(got)
                wrong = [] if ok else [str(got)]
            else:
                for label, value in want.items():
                    tolerance = 1e-6

                    if label.startswith("~~"):
                        label, tolerance = label[2:], .02
                    elif label.startswith("~"):
                        label, tolerance = label[1:], 2e-4

                    if label not in got or abs(got[label] - value) > tolerance * abs(value) + 1e-15:
                        wrong.append(f"{label}: {got.get(label)} instead of {value}")

            checked += 1

            if wrong:
                failed += 1
                print(tool, args, *wrong, sep="\n    ")
            elif n < 3:
                line = "|".join([tool, *(f"{k}={v}" for k, v in args.items()), "=>"])
                fixture += [line + "|error"] if got is None else [f"{line}|{label}|{value:.10g}" for label, value in got.items()]

        bad += failed
        print(f"{make.__name__}: {opt.count - failed} of {opt.count}")

    print(f"{checked - bad} of {checked} the same")

    if opt.fixture and not bad:
        pathlib.Path(opt.fixture).write_text("\n".join(fixture) + "\n", encoding="utf-8", newline="\n")

    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
