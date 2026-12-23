#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
"""
Collects the localizable English strings:
  ui      - SwiftUI / String(localized:) literals in App/*.swift (interpolations -> %@ / %lld)
  core    - Tr("...") / TrF("...") literals in core/src (placeholders {0}, {1} kept)
  android - tr("...") / .tr("...") literals in android/app/src/main/java/**/*.kt (key as written)
Prints them as  table<TAB>key  lines.
"""
import glob
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

SWIFT_CALLS = [
    r'Text\(', r'Label\(', r'Button\(', r'Section\(', r'\.navigationTitle\(', r'TextField\(',
    r'Picker\(', r'\.alert\(', r'\.confirmationDialog\(', r'\.accessibilityLabel\(', r'Toggle\(',
    r'String\(localized:\s*', r'helpRow\("[^"]*",\s*', r'row\(', r'Menu\(',
    r'numberRow\(', r'resultRow\(', r'placeholder:\s*', r'LocalizedStringKey\(',
]
LIT = r'"((?:[^"\\]|\\.)*)"'
INT_HINTS = ('Int(', '.count', '1_048_576', 'Index + 1', 'partCount', 'unnumberedCount')

# Kotlin: a call tr( or .tr( and string literals (no raw strings) joined with +
KT_CALL = re.compile(r'\btr\(\s*')
KT_LIT = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
KT_PLUS = re.compile(r'\s*\+\s*')
KT_ESCAPES = {'n': '\n', 't': '\t', 'r': '\r', 'b': '\b', '"': '"', "'": "'", '\\': '\\', '$': '$'}
# the generated map of key -> R.string id must never be read as a source of keys
KT_GENERATED = 'UiStrings.kt'


def swift_key(lit):
    """Literal source text -> localization key (SwiftUI rules)."""
    out, i = '', 0
    while i < len(lit):
        if lit.startswith('\\(', i):
            depth, j = 1, i + 2
            while j < len(lit) and depth:
                depth += lit[j] == '('
                depth -= lit[j] == ')'
                j += 1
            expr = lit[i + 2:j - 1]
            # String(...) makes it a string argument whatever is inside
            out += '%lld' if not expr.startswith('String(') and any(h in expr for h in INT_HINTS) else '%@'
            i = j
        elif lit.startswith('\\"', i):
            out += '"'
            i += 2
        else:
            out += lit[i]
            i += 1
    return out


def ui_keys():
    keys = []
    for path in sorted(glob.glob(os.path.join(ROOT, 'App', '*.swift'))):
        src = open(path, encoding='utf-8').read()
        for call in SWIFT_CALLS:
            for m in re.finditer(call + LIT, src):
                keys.append(swift_key(m.group(1)))
        # helpRow detail (third argument) and ternaries typed as LocalizedStringKey
        for m in re.finditer(r'helpRow\("[^"]*",\s*' + LIT + r',\s*' + LIT, src):
            keys.append(swift_key(m.group(2)))
        for m in re.finditer(LIT + r' as LocalizedStringKey\s*:\s*' + LIT, src):
            keys.append(swift_key(m.group(1)))
            keys.append(swift_key(m.group(2)))
        for m in re.finditer(r'\?\s*' + LIT + r' as LocalizedStringKey', src):
            keys.append(swift_key(m.group(1)))
        # row helpers whose title is a ternary of two literals
        for m in re.finditer(r'(?:numberRow|resultRow)\([^"\n]*\?\s*' + LIT + r'\s*:\s*' + LIT, src):
            keys.append(swift_key(m.group(1)))
            keys.append(swift_key(m.group(2)))
    skip = {'', 'Netloom', 'KiCad', 'mm', 'SMD', 'TrueType', 'Ratsnest'}
    out = []
    for k in keys:
        if k in skip or k.startswith('%') and k.replace('%lld', '').replace('/', '') == '':
            continue
        if not re.search(r'[A-Za-z]', k) or k in out:
            continue
        out.append(k)
    return out


def core_keys():
    out = []
    for path in sorted(glob.glob(os.path.join(ROOT, 'core', 'src', '*.cpp'))):
        if path.endswith('stroke_glyphs.cpp'):
            continue
        src = open(path, encoding='utf-8').read()
        for m in re.finditer(r'(?:\bTrF?\(|\bN_\(|[iI]nfo\.add\()\s*' + LIT, src):
            k = m.group(1).replace('\\"', '"')
            if k not in out:
                out.append(k)
        # fail("...") messages are translated inside SReader::fail
        if path.endswith('sexpr.cpp'):
            for m in re.finditer(r'\bfail\(\s*' + LIT, src):
                k = m.group(1)
                if k not in out:
                    out.append(k)
    # field names translated through Tr( field.c_str() )
    for k in ('Reference', 'Value'):
        if k not in out:
            out.append(k)
    return out


def kotlin_unescape(lit):
    """Body of a Kotlin string literal -> the string (\\" \\\\ \\n \\$ \\uXXXX and the other simple escapes)."""
    def repl(m):
        esc = m.group(1)
        if len(esc) == 5 and esc[0] == 'u':
            return chr(int(esc[1:], 16))
        return KT_ESCAPES.get(esc, esc)

    text = re.sub(r'\\(u[0-9a-fA-F]{4}|.)', repl, lit)
    try:
        # two \uXXXX escapes may form one character outside the basic plane
        text = text.encode('utf-16-le', 'surrogatepass').decode('utf-16-le')
    except UnicodeDecodeError:
        pass
    return text


def kotlin_literals(src, pos):
    """Parses  "a" + "b" + ...  at pos; returns the joined text, or None if it is not only literals."""
    parts = []
    while True:
        if src.startswith('"""', pos):
            return None
        m = KT_LIT.match(src, pos)
        if m is None:
            return None
        parts.append(kotlin_unescape(m.group(1)))
        pos = m.end()
        plus = KT_PLUS.match(src, pos)
        if plus is None:
            return ''.join(parts)
        pos = plus.end()


def android_keys():
    base = os.path.join(ROOT, 'android', 'app', 'src', 'main', 'java')
    if not os.path.isdir(base):
        return []
    out = []
    seen = set()
    for path in sorted(glob.glob(os.path.join(base, '**', '*.kt'), recursive=True)):
        if os.path.basename(path) == KT_GENERATED:
            continue
        with open(path, encoding='utf-8') as f:
            src = f.read()
        for m in KT_CALL.finditer(src):
            key = kotlin_literals(src, m.end())
            if not key or key in seen:
                continue
            seen.add(key)
            out.append(key)
    return out


if __name__ == '__main__':
    for k in ui_keys():
        print('ui\t' + k)
    for k in core_keys():
        print('core\t' + k)
    for k in android_keys():
        print('android\t' + k)
