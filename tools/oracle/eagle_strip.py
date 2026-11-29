"""Shared by the Eagle oracles: KiCad board files without the items pcbnew cannot load."""


def strip_undefined(path):
    """KiCad's importer keeps the items of Eagle layers it does not map (dimensions, milling,
    measures, ...) on an undefined layer where nothing shows them, and pcbnew stops in an assert
    dialog when a script loads such a file. Those items are counted by kind and removed."""
    with open(path, encoding="utf-8") as f:
        s = f.read()
    stack, cut, counts, cut_names = [], [], {}, {}
    i, quoted = 0, False
    while i < len(s):
        c = s[i]
        if quoted:
            if c == "\\":
                i += 1
            elif c == '"':
                quoted = False
        elif c == '"':
            quoted = True
        elif c == "(":
            j = i + 1
            while j < len(s) and s[j] not in " ()\t\r\n":
                j += 1
            stack.append([s[i + 1:j], i, False])
        elif c == ")":
            name, start, undefined = stack.pop()
            if name == "layer" and s[start:i + 1].replace(" ", "") == '(layer"UNDEFINED")' and stack:
                stack[-1][2] = True
            if len(stack) in (1, 2) and (undefined or (name == "dimension" and len(stack) == 1)):
                inner = [(a, b) for a, b in cut if start <= a and b <= i + 1]
                for a, b in inner:  # a child cut before its parent
                    cut.remove((a, b))
                    counts[cut_names.pop((a, b))] -= 1
                cut.append((start, i + 1))
                cut_names[(start, i + 1)] = name
                counts[name] = counts.get(name, 0) + 1
        i += 1
    if cut:
        out, last = [], 0
        for a, b in sorted(cut):
            out.append(s[last:a])
            last = b
        out.append(s[last:])
        with open(path, "w", encoding="utf-8") as f:
            f.write("".join(out))
    return {k: n for k, n in counts.items() if n}
