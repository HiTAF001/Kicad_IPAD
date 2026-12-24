#!/usr/bin/env python3
"""Finds chains of SwiftUI modifiers that are too long for the main thread of an iPhone.

App/ErasedView.swift tells why. A simulator has eight times the stack and shows nothing, so this counts
the modifiers in the source: a chain may have LIMIT of them before an .erased().
"""

import pathlib
import re
import sys

LIMIT = 14


def chains(text):
    """(modifiers, line of the first one) of every chain; its modifiers stand on lines with the same indentation."""
    open_chains = {}  # indentation -> [modifiers, line]

    for number, line in enumerate(text.splitlines(), 1):
        code = line.strip()

        if not code or code.startswith("//"):
            continue

        indent = len(line) - len(line.lstrip())
        goes_on = code[0] in ".})"

        for other in [i for i in open_chains if i > indent or (i == indent and not goes_on)]:
            yield tuple(open_chains.pop(other))

        if code.startswith(".erased()"):
            if indent in open_chains:
                yield tuple(open_chains.pop(indent))
        elif re.match(r"\.[a-z]\w*\s*[({]", code):
            open_chains.setdefault(indent, [0, number])[0] += 1

    for chain in open_chains.values():
        yield tuple(chain)


def main():
    app = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).parent.parent / "App")
    found = [(count, path, line) for path in sorted(app.glob("**/*.swift"))
             for count, line in chains(path.read_text(encoding="utf-8"))]

    if not found:
        sys.exit(f"no modifiers found in {app}")

    for count, path, line in found:
        if count > LIMIT:
            print(f"{path}:{line}: {count} modifiers in one chain, at most {LIMIT}: put an .erased() between them")

    count, path, line = max(found, key=lambda chain: chain[0])
    print(f"longest chain: {count} modifiers, {path.name}:{line}")
    sys.exit(count > LIMIT)


if __name__ == "__main__":
    main()
