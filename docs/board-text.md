# Netloom board text, version 1 (draft)

Status: draft for review (2026-12-21), not implemented yet. Branch `phase-mcp`.

A small, strict text format that describes a finished board: outline, nets, footprints placed from
the library with their pad nets, tracks, vias and copper zones, every coordinate given exactly.
A design tool (for example an MCP agent layer) writes it; Netloom turns it into a KiCad 10 board
(`.kicad_pcb`) without guessing anything. There is no AI in Netloom's part: the conversion is
exact and repeatable.

Why not write `.kicad_pcb` directly: a placed footprint in a KiCad file repeats every pad, line and
text of the library footprint with fresh UUIDs; here it is one line (library id, position, pad nets)
and Netloom expands it from the library exactly the way KiCad places it (checked against pcbnew:
`tools/oracle/place_check.py`, 417 footprints, 0 differences). Shorter for a generator, fewer
ways to be wrong.

## Promises

1. **One grammar, no leniency.** Anything not in this document is an error with its line and
   column: unknown keywords, missing or extra parentheses, wrong value types. Nothing is skipped
   silently. A newer `version` than the reader knows is refused.
2. **Exact numbers.** Lengths in millimetres, angles in degrees, `.` as the decimal point, at most
   6 decimals. Each number is read as an exact integer count of nanometres (or micro-degrees),
   never through binary floating point, so `10.15` is exactly 10 150 000 nm on the board.
3. **No hidden defaults.** Every optional value has its default written in this document; the
   conversion report lists every default it used.
4. **All or nothing.** The whole text is checked first; with a single error nothing is created and
   every error is listed with its line. A text without errors gives the whole board.
5. **Same text, same file.** UUIDs are derived from the text (the element and its reference or
   position in the text), so converting the same text twice gives byte-identical `.kicad_pcb`
   files. Exporting a converted board back to text gives the same text in canonical form.
6. **Checked against KiCad.** Tests open the result in KiCad 10 (pcbnew), compare every item with
   the text to 1 nm and compare KiCad's DRC with Netloom's; the reader is run with broken and
   random input under the sanitizers (no crash, no partial board).

## Lexical rules

- UTF-8; lines end with LF or CRLF; a `;` outside a string starts a comment to the end of the line.
- Tokens: `(`, `)`, keywords, strings, numbers. Whitespace separates tokens.
- Keywords: lower case letters, digits and `_`, starting with a letter (`footprint`, `xy`). Never
  quoted.
- Strings: always in double quotes; escapes `\"`, `\\`, `\n`; no other backslash sequences. Names
  (references, library ids, nets, layers, field names) are always strings.
- Numbers: `-?[0-9]+(\.[0-9]{1,6})?`. No `+`, no exponent, no leading `.`, no `,`.
- Booleans: the keywords `yes` / `no`.

## Structure

```
(netloom_board
  (version 1)
  (generator "<name>" "<version>")            ; optional, written into the report only
  (board (copper_layers 2) (thickness 1.6))
  (outline (rect 0 0 50 30))
  (nets "GND" "VCC" "/LED_A")
  (footprint "R1" "Resistor_SMD:R_0805_2012Metric"
    (at 10 5 90) (side front) (value "10k")
    (pad "1" "VCC") (pad "2" "/LED_A"))
  (track "F.Cu" 0.25 "VCC" (xy 10 5) (xy 20 5) (xy 22 7))
  (via 22 7 0.6 0.3 "VCC")
  (zone "GND" (layers "B.Cu") (polygon (xy 0 0) (xy 50 0) (xy 50 30) (xy 0 30)))
)
```

`version` comes first; the other elements may come in any order (the file is checked as a whole).
`board` and `outline` appear exactly once, `nets` at most once.

| element | form | rules and defaults |
| --- | --- | --- |
| `board` | `(board (copper_layers N) [(thickness T)])` | N even, 2..32; T > 0, default 1.6 |
| `outline` | `(outline (rect X0 Y0 X1 Y1))` or `(outline (polygon (xy X Y) ...))` | rect: X0 < X1, Y0 < Y1; polygon: at least 3 points, closed implicitly, not self-intersecting |
| `nets` | `(nets "NAME" ...)` | every net used must be listed, no duplicates, no empty name; order = net order in the file |
| `footprint` | `(footprint "REF" "LIB:NAME" (at X Y [ANGLE]) [(side front\|back)] [(value "V")] [(field "NAME" "V")]... [(pad "NUM" "NET")]... [(locked yes\|no)])` | REF unique and not empty; LIB:NAME must exist in the library; ANGLE default 0, counterclockwise as in KiCad; side default `front`; value default the library's; every pad number must exist in the footprint; pads not listed have no net; a pad number used by several pads gives all of them the net; locked default `no` |
| `track` | `(track "LAYER" WIDTH "NET" (xy X Y) (xy X Y) ...)` | copper layer of the board; WIDTH > 0; NET `""` = no net; at least 2 points; no zero-length segment; one KiCad track per segment |
| `via` | `(via X Y SIZE DRILL "NET" [(layers "A" "B")])` | 0 < DRILL < SIZE; layers default the outer copper layers (through via); A above B in the stack |
| `zone` | `(zone "NET" (layers "L" ...) (polygon (xy X Y) ...) [(priority P)] [(clearance C)] [(min_width W)] [(connect thermal\|solid\|none\|thermal_pth)] [(thermal_gap G)] [(thermal_spoke S)] [(fill yes\|no)])` | copper layers; at least 3 points; defaults: priority 0, clearance 0.5, min_width 0.25, connect thermal, thermal_gap 0.5, thermal_spoke 0.5, fill yes (Netloom fills it, `tools/oracle` checks fills against KiCad) |

Coordinates are in KiCad's board frame: x to the right, y down, origin where the generator wants
it (KiCad shows the same numbers). Items outside the outline are reported as warnings.

## Conversion

- Input: the text and a footprint library (the app's embedded KiCad library, or a KiCad
  footprint folder / fp-lib-table for kpcli).
- Output: a new board document in KiCad 10 format and a report: errors (nothing created), or
  warnings, the defaults used and counts. DRC and unconnected items follow as for any board.
- Planned entry points: `kpcli boardtext <in.nlboard> <out.kicad_pcb>`, `kpcli boardtext --export
  <board.kicad_pcb>` (canonical text back), "Open board text" in the apps (file, share sheet,
  paste), and an MCP tool `apply_board_text` in the AI door.

## Not in version 1

Arc tracks, texts and drawings on silk / fab / user layers, keepout areas, net classes and design
rules (`.kicad_pro`), teardrops, schematic. Each comes as a later version with the same promises.
Back-side placement is in version 1 but needs Netloom's footprint flip, which is checked against
pcbnew before the reader accepts `(side back)`.
