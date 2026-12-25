# Netloom development

How Netloom is built, how to build and test the core on a desktop, how it is validated against KiCad, and how translations work. For what the app does, see the [README](../README.md).

## Architecture

```
core/            Portable C++17 core (compiles on iOS, Linux, Windows, macOS)
  src/sexpr.*        S-expression reader (streaming, locale-independent number parsing)
  src/board_parser.* .kicad_pcb → board model (KiCad 4 … 11 file formats)
  src/stroke_font.*  KiCad stroke font and text layout
  src/mesh.*         Board → triangle meshes split by layer/object groups (earcut, parallel),
                     per-item triangle ranges (highlighting), pad/net labels
  src/pick.*         Selection (hit-test), item/net readouts, snapping for measurement
  src/document.*     Lossless editable document: top-level items with byte ranges,
                     undo / redo
  src/edit.*         Edits (move, rotate, delete, zone, track width, via) — only mutate
                     bytes of affected nodes
  src/connectivity.* Copper connectivity analysis (pad/via/track/zone) and ratsnest (MST)
  src/geom.*         Copper shapes, distance calculations, per-layer grid index
  src/route.*        Freehand stroke → 45° track and via (simplification, direction
                     quantization, snapping, short and clearance checks)
  src/shove.*        Shove router foundation: walk tracks on path, route around octagonal
                     envelopes, push track sideways, pushed track pushes next
  src/zone_fill*     Copper zone fill (KiCad 10 behaviour, own code) on Clipper2
                     (third_party/clipper2, Boost licence); src/copper_poly.* wraps it in nm
  src/drc.*          Design rule check (KiCad rule semantics), .kicad_pro rules
  src/clearance.*    Clearance between two copper items (net classes, pads, pair gap): DRC,
                     pencil, pair and shove router share it
  src/fab.*          Gerber X2, Excellon, BOM, pick-and-place, ZIP
  src/gerber.*       Gerber / Excellon / ZIP reader → board for viewing only
  src/xml.*          Tiny XML reader (for Eagle)
  src/eagle_*        Eagle .brd / .sch → KiCad 10 board / schematic text (KiCad importer
                     rules), then usual readers; `kpcli convert` writes files
  src/sch_parser.*   .kicad_sch → schematic model, page hierarchy (KiCad 6 … 10)
  src/sch_mesh.*     Schematic page → triangle meshes (KiCad symbol, pin, label, and
                     title-block rules)
  src/sch_connectivity.* Schematic nets: KiCad connectivity engine rules (sheets, label
                     claims, page / global / hierarchical port scopes, bus members)
  src/sch_pick.*     Selection in schematic (with drawn triangles), readouts, highlight
  src/libpack.*      KiCad's footprint library as one searchable read-only file that the apps
                     carry (tools/library/README.md); the 3D models use the same kind of file
  src/model3d.*      3D model as packed triangles (positions, normals, colours)
  src/outline.*      Joins Edge.Cuts lines and arcs into closed outlines (DRC, 3D view)
  src/scene3d.*      Board in 3D: board faces from the 2D meshes, edge and hole walls, placed models
  src/camera3d.*     Camera of the 3D view (orbit, pan, zoom, fit) and its light
  src/part_models.*  3D models that are not in the library: STEP, VRML, OBJ and STL files in the board or its project
  src/vrml.*         VRML 2.0 (.wrl) reader
  src/mesh_files.*   STL and OBJ readers (triangle_sink.*: what the three share)
  src/part_edit.*    Footprint and symbol editor (kp_part_*): undo, fields as a list, moves, copies in rows, check;
                     part_footprint.cpp and part_symbol.cpp know the two kinds of file
  src/antenna.*      Antennas made of the board's copper (kp_antenna_*): sizes from formulas, tuning, footprint
  step/              The STEP converter: a Rust library without dependencies (step.cmake links it)
  em/                Field calculation of an antenna: grid, ports and results around the `ems` FDTD solver (Rust, MIT);
                     linked into the same library as the STEP converter
  include/kpcore.h   Flat C API used by Swift
App/             SwiftUI UI + Metal renderer
tools/kpcli.cpp  Desktop test tool: stats, PNG output (mimics Metal renderer)
samples/         Sample boards and schematics
project.yml      XcodeGen project definition (Xcode project generated in CI)
```

Rendering: each group is solid-color triangles. Layers draw back-to-front; within a layer the
stencil test ensures every pixel paints once, so translucent layers (mask, paste) look like
KiCad. Zones are drawn at 60 % of the layer colour (KiCad's default zone opacity) after the pads,
vias and tracks of their layer, so the tracks of a poured layer stand out and the layers under
an inner plane still show through (4-layer boards). Gerber "clear" polarity draws with the same stencil: layer shapes are fed back-to-front,
clearing shapes claim pixels with fully transparent color.

3D view: the board faces reuse the 2D triangles. The stencil buffer cuts them to the board's outline
without its holes, then paints mask, openings, bare copper and silkscreen (`kp_face_pass`); parts and
board edge are instanced triangles with a depth test. The recipe is in `kpcore.h` at
`kp_scene3d`; OpenGL ES (`scene_renderer.cpp`), Metal (`Board3DView.swift`) and the software renderer
(`tools/render3d.cpp`) follow it.

STEP models: `core/step` (Rust, only its standard library) reads a STEP file and returns triangles by
colour through the C interface `netloom_step.h`. `part21.rs` reads the file, `shape.rs` / `curve.rs` /
`surface.rs` make the geometry, `brep.rs` the solids and their places, `mesh.rs` and `cdt.rs` the
triangles, `zstd.rs` unpacks what KiCad keeps inside a board. Rust (rustup) is needed to build it; CMake
without Rust builds the core without it, and these parts are boxes. Devices need their target once:
`rustup target add aarch64-linux-android armv7-linux-androideabi x86_64-linux-android` for Android,
`aarch64-apple-ios aarch64-apple-ios-sim x86_64-apple-ios` for Xcode (`tools/build_step_ios.sh`). The
app searches the open project's folder by file name, because the paths in a board are often those of
another computer.

### Testing the core on a desktop

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/kpcli stats samples/pic_programmer.kicad_pcb
./build/kpcli render samples/pic_programmer.kicad_pcb out.png 1600          # top
./build/kpcli render samples/pic_programmer.kicad_pcb out-back.png 1600 --back
./build/kpcli pick samples/pic_programmer.kicad_pcb 110.49 78.867            # what's at that point
./build/kpcli render samples/pic_programmer.kicad_pcb net.png 1600 --pick 110.49 78.867 --net
./build/kpcli edit samples/pic_programmer.kicad_pcb out.kicad_pcb move C1 2.54 0 rotate C2 90 \
      field C1 Value 470uF delete P101 undo                                  # edit, save, reopen
./build/kpcli pickrect samples/pic_programmer.kicad_pcb 100 70 160 115 touch # what a drag rectangle selects
./build/kpcli edit samples/pic_programmer.kicad_pcb out.kicad_pcb flipitems rect:100:70:160:115:touch lr
./build/kpcli copy samples/pic_programmer.kicad_pcb fp:C1,fp:C2 100 70 clip.txt   # KiCad's clipboard text
./build/kpcli edit samples/ecc83-pp.kicad_pcb out.kicad_pcb paste clip.txt 120 80
./build/kpcli drawings samples/pic_programmer.kicad_pcb                       # texts and shapes with their properties
./build/kpcli edit samples/pic_programmer.kicad_pcb out.kicad_pcb addtext 120 90 text=Rev2 layer=F.SilkS w=1.5 h=1.5 \
      addshape rect 2 110 80 130 95 layer=F.SilkS width=0.12 settext 0 text=C9 bold=1
./build/kpcli rules samples/rules_test.kicad_pro out.kicad_pro set min_track_width=0.2 class POWER track_width=1 addpattern "*VCC*" POWER
./build/kpcli pdf samples/pic_programmer.kicad_sch sch.pdf                    # all sheets, bookmarks, links
./build/kpcli pdf samples/pic_programmer.kicad_pcb film.pdf --layers "B.Cu,Edge.Cuts;~F.Cu,Edge.Cuts" --bw --no-frame --holes marks
./build/kpcli step samples/pic_programmer.kicad_pcb board.step --models samples/calc/models.nlpack   # for mechanical CAD; --parts none|boxes|models
./build/kpcli stepcheck board.step                                           # products, closed solids, box, volume
./build/kpcli part samples/calc/parts/Test_DIP.kicad_mod list fields 0 set pads size.x 1.8 check png part.png 900 1.27 out new.kicad_mod
./build/kpcli part --new symbol Amp add pin "-7.62 2.54" 3 set 0 name "+" fields 0 out Amp.kicad_sym   # "!op" = must be refused
./build/kpcli partsweep "C:/Program Files/KiCad/10.0/share/kicad/footprints" --every 50   # every field, move, turn and undo
./build/kpcli schcopy samples/pic_programmer.kicad_sch 0 rect:40:40:120:100:inside 80 70 sclip.txt
./build/kpcli schedit samples/pic_programmer.kicad_sch out paste sclip.txt 300 70   # KiCad's default Paste
./build/kpcli cross samples/pic_programmer.kicad_pcb samples/pic_programmer.kicad_sch   # board <-> schematic
./build/kpcli drc samples/pic_programmer.kicad_pcb                           # design rule check
./build/kpcli fab samples/pic_programmer.kicad_pcb out/                      # Gerber, drill, BOM, CPL, ZIP
./build/kpcli render out/ gerber.png 1600                                    # Gerber folder, ZIP, or single file
./build/kpcli render samples/pic_programmer.kicad_sch sch.png 1600 --sheet 1  # page 2 of schematic
./build/kpcli sheets samples/pic_programmer.kicad_sch                        # page hierarchy
./build/kpcli netlist samples/pic_programmer.kicad_sch                       # nets and pins
./build/kpcli root path/to/project/                                          # root page guess
./build/kpcli render3d samples/pic_programmer.kicad_pcb 3d.png 1600 --models samples/calc/models.nlpack  # the 3D view
./build/kpcli symbols samples/calc/sym/Parts.kicad_sym Part_100R             # a library symbol, ready to place
./build/kpcli schedit samples/pic_programmer.kicad_sch out/ symbol samples/calc/sym/Parts.kicad_sym Part 50.8 50.8 90
./build/kpcli stackup samples/calc/stackup/rogers.kicad_pcb                  # stackup, track geometry per layer
./build/kpcli zcalc cases.txt                                                # impedance; lines 'ms er h t w f', 'csl ...'
#   field solver: 'cpwg er h t w s f', 'cpw ...', 'fcvms er h t w d er_coating f'; '<type>_w' width from target Z
ctest --test-dir build
```

The core opens all 446 test/demo boards from the KiCad repository (KiCad 4 through 11 dev) without errors under AddressSanitizer/UBSan. Corrupt files produce line-numbered error messages instead of crashing.

Validation (using KiCad 7's own Python API as reference):

- **Ratsnest:** On 71 boards readable by KiCad 7, missing connection counts match KiCad's `GetUnconnectedCount()` exactly.
- **Editing:** Random move/rotate/field changes on 40 boards; Netloom-saved files compared against the same operations via KiCad API (footprint position and angle, every pad position and angle, ref/value text position and angle): 0 differences.
- **Several items at once** (`tools/oracle/group_edit_check.py`, KiCad 10): drag rectangles on 20 boards, Netloom's selection against KiCad's `HitTest(BOX2I)` (88/120 the same; the rest are text boxes, which KiCad takes from font metrics and Netloom from the drawn strokes, and empty texts, which KiCad selects), then move / rotate / delete / flip of that selection against pcbnew doing the same: 274 of 275 edits and 109 of 110 flips the same (the one left: KiCad re-rounds the arc points of a curved zone by up to 12 nm when it flips), undo byte for byte 275/275. Locked items are skipped as KiCad's default "Skip Locked Items". Length-tuning tracks are left out of flips: KiCad builds a flipped tuning meander differently on every load, its own file too.
- **Length tuning** (`tools/oracle/tune_check.py`, KiCad 10): meanders put on a net 109 times on four boards (both sides, right, left): pcbnew's net length equals the wanted one to 1 µm, no new violation in KiCad's DRC, KiCad keeps the tuning pattern when it saves, and taking the meanders out gives the plain line back. 14 patterns drawn by KiCad (vme-wren) were tuned to the same length again.
- **Differential pairs, drawn and tuned** (KiCad 10): `tools/oracle/pair_route_check.py` draws both tracks of 288 pairs on 24 random boards from one stroke each: no new violation in KiCad's DRC, both nets connected. `tools/oracle/pair_tune_check.py` makes the tracks of random pairs equally long (37 times) or both longer (77 times) on 8 boards: the lengths and the difference are KiCad's, no new violation. KiCad's own pair patterns were tuned to the same length again (CM5, vme-wren, Jetson); one of the Jetson board has room for 0.4 mm less.
- **Length, skew and via count rules** (`tools/oracle/length_check.py`, KiCad 10): 25 rule files, all 252 violations the same as KiCad's (item, severity, rule, limit, value); the rules Netloom writes for limits of net classes (`--written`, 5 cases) are read by KiCad with the same result.
- **Sub-sheets and buses** (`tools/oracle/sch_sheet_check.py`, KiCad 10): random schematics built with `kpcli schedit` (a sheet with a new file and one that shows it again, labels and their sheet pins, flat and upright buses, their nets taken out to both sides one by one and several at once): the nets are those of `kicad-cli sch export netlist`, its ERC finds no loose wire or pin, KiCad keeps everything when it saves the files, and undo is byte for byte. 60 of 60.
- **Drawing sheets and page settings** (`tools/oracle/wks_check.py`, `tools/oracle/page_check.py`, KiCad 10): the lines and texts of KiCad's templates and of random drawing sheets lie where `kicad-cli` plots them (42 of 42 cases); random changes to paper and title block of boards and schematics are read back the same by KiCad, and undo gives back the same bytes (64 of 64)
- **Voltage drop in the copper of a net** (`tools/oracle/flow_check.py`, KiCad 10 and scipy): `core/src/copper_flow.*`, `kpcli flow`, in the apps `App/VoltageDropViews.swift` and `core/VoltageDrop.kt`. The map comes as triangles in 24 steps of colour whose areas together are the copper of the layer (`map=1`). Straight tracks at any angle, rings and vias agree with their formulas within 0.1 % (cells of 0.05 mm). On KiCad's demo boards and the samples, 86 random nets, sources and loads were solved a second time with finite elements on the copper pcbnew gives: all agree, the largest difference is 0.5 % of the drop with the present cell size. 100,000 cells take about 0.3 s on a PC
- **Pictures as footprints** (`tools/oracle/picture_check.py`, KiCad 10): random pictures (letters, rings, thin lines, specks, smooth and plain black and white) go through `kpcli picture`, pcbnew loads the footprint and its polygons are drawn over the picture: they cover the same pixels but for those on the edges, have the wanted width and do not cross themselves (240 of 240). Placed on either side of a board they bring no new violation in KiCad's design rules check. The contour follower (marching squares, then Douglas-Peucker) is Netloom's own; potrace is not used
- **Calculators** (`tools/oracle/calc_check.py`): random inputs for 14 of the 17 tools against a second calculation written from the same standards; attenuators and dividers are solved as circuits, resistor combinations are added up and compared with trying all of them (560 of 560 in each of three runs). The board classes and the galvanic table are fixed values, the sum of resistors is checked by the fixture alone. KiCad's own calculator has no command line, so its numbers were not compared one by one
- **Clipboard** (`tools/oracle/clipboard_check.py`): copy writes KiCad's clipboard text; loaded by pcbnew it equals the shifted originals and KiCad's own formatter's text, and paste (from Netloom's or KiCad's text) equals pcbnew duplicating the same items, with fresh UUIDs and nets by name: 74 of 74 rectangles on 20 boards. Pasting Netloom's text into KiCad's own window was not tried by hand.
- **Texts and graphic shapes** (`tools/oracle/text_shape_check.py`, KiCad 10): random texts and shapes added, and random changes to texts (footprint fields too) and shapes, against pcbnew setting the same properties, on the samples and all KiCad 10 demos and on small boards in the formats of KiCad 5 to 8: no difference in the edits; among the added items only the middle point of arcs given the other way round, by up to 40 nm.
- **Design rules and net classes** (`tools/oracle/rules_check.py`, KiCad 10): random edits of the constraints, net classes, class patterns and size lists of the 17 projects of the KiCad 10 demos: the `.kicad_pro` Netloom writes is byte for byte what the edit makes of the file in KiCad's own layout, KiCad reads the same constraints, classes and widths from it and keeps them when it saves the project; values KiCad would not take are refused.
- **Pictures in schematics and drawing sheets** (`tools/oracle/image_check.py`, KiCad 10): PNG files of every colour type, bit depth and filter, interlaced or not, are read with the pixels they were made from (ctest `png_read`, which also damages each file in every place); place and size agree with KiCad's SVG to 0.0001 mm on 7 demo sheets and on 80 made files of old and new versions.
- **JPEG pictures** (`tools/oracle/jpeg_check.py`, Pillow with libjpeg-turbo): 400 random files (sequential and progressive, 4:4:4 / 4:2:2 / 4:2:0, grey, CMYK, restart markers, 1 to 200 pixels) give the very same pixels; also 4:4:0, 4:1:1, RGB and one scan per colour. ctest `jpeg_read` reads 20 small ones and damages each in every place.
- **PDF output** (`tools/oracle/pdf_check.py`, KiCad 10): every plotted layer of 17 demo boards at 400 dpi (one pixel of tolerance, texts removed because KiCad's PDF uses another font) and every sheet of 35 demo schematics (wires and words) against `kicad-cli`: 15 boards and 32 schematics agree. The other boards differ where KiCad's PDF draws circles narrower than their own line too large (its Gerber agrees with Netloom); the other schematics have pictures, net class colours or their own drawing sheet, which Netloom does not draw. Unplated holes without copper stay empty on copper pages, as in the Gerbers; KiCad's PDF fills them.
- **STEP output** (`tools/oracle/step_check.py`, KiCad 10; both files read with OpenCASCADE): the bare board of 19 demo boards has the same area, centre, moments and box as KiCad's, with and without the holes of vias (19 of 19 each); every shape is valid. Netloom's board is as thick as the stackup says, KiCad's leaves out the outer copper and the mask (1.6 / 1.51 mm). Parts: on 17 demo boards 821 of 822 parts that both files have stand in the same place within 0.12 mm (in the other one two files of the same name were at hand). Parts come from the triangles of the 3D view: round surfaces are small flat faces, so files can be larger than KiCad's (pic_programmer 22 / 3.5 MB, most others about the same), and models that are not closed themselves are written as surfaces instead of solids.
- **Footprint and symbol editor** (`tools/oracle/part_edit_check.py`, KiCad 10): the same edit made by `kpcli part` and by pcbnew, 27 edits for each of 50 KiCad footprints (1,339 in all: pad size, shape, hole, layers, clearances, texts, shapes, moves, turns, mirroring), then both files read by pcbnew and compared field by field; the only differences came from the script (13: the number of holes without a pad, a footprint without pads). Symbols (`--symbols`): 4,037 symbols of KiCad's library edited and compared with what `kicad-cli sym upgrade --force` writes after reading them, 0 differ. `kpcli partsweep` changes every field and takes it back, moves, turns and mirrors every item, and undoes everything: the file must come back byte for byte. ctest: `part_sweep*`, `part_draw`, `part_refuse`, `part_check`.
- **Antennas** (`kpcli antenna patch|ifa|monopole MHZ [--run | --tune] [--check]`): patch, inverted F and monopole. The
  untuned antennas were also calculated by openEMS from the same shapes: inverted F 2,467 MHz here and 2,441 MHz there
  (1 %), monopole 2,493 to 2,519 MHz (fine to normal grid) and 2,449 MHz (2 to 3 %), impedances within 8 ohms at 2,450 MHz.
  Tuned: the inverted F ends at -18 dB or better on 12 boards (433 MHz to 5.8 GHz, 0.2 to 3.2 mm thick, dielectric
  constant 3 to 10; -13 dB at 10 and 1.6 mm, where the feed cannot come closer to the short), the patch at -17 dB or better on three, the monopole, which has no size for the match, at -14 dB or
  better on three. A phone (arm64) gives the same numbers as the PC. KiCad loads the footprints, its DRC
  finds no errors on boards made with them, and its zone fill keeps the clearance area free. This is a first design: a
  case or a battery moves the frequency, so a finished device has to be measured. A calculation that reaches the limit of steps says
  so (`"settled":false`), one whose fields grow is refused. ctest: `antenna_*`.
- **Schematic clipboard** (`tools/oracle/sch_clipboard_check.py`, `kicad-cli` 10): copy writes KiCad's clipboard text (no header, `lib_symbols` first, instances relative to the copied sheet); KiCad loads it (`sch upgrade`) and every item equals the shifted original. Paste follows KiCad's default Paste (new UUIDs, a taken reference gets the smallest free number at or above it, library symbols renamed like KiCad when two differ, junctions where pasted wires land on wires, sheets with their sub-sheet instances): on all 92 schematics of the samples and KiCad 10 demos, 240/240 copies, 480/480 pastes and 388/388 netlists the same, no new duplicate references.
- **Cross-probing** (`tools/oracle/cross_check.py`): which footprint belongs to which symbol, against the netlist `kicad-cli` exports (sheet path + UUID): 17 demos, 3907 of 4105 footprints linked, 0 differences. Schematic group rotate / mirror (`tools/oracle/sch_group_check.py`): netlist before and after the same, 54/54.
- All edits undone → file byte-identical to original (ctest).
- **DRC:** 267 of 274 geometric violation pairs match KiCad 7's DRC exactly; remaining differences are documented cases (no `.kicad_dru` custom rules in that measurement, behavioral differences between KiCad 7 and current KiCad). `.kicad_dru` track width / via diameter / drill rules added later: in 34 cases every violation matches KiCad 10's (`tools/oracle/dru_drc_check.py`).
  Differential pair gap and unconnected length (net class + `.kicad_dru`): on synthetic board 15 rule cases and on KiCad's paired demo boards (strict rules 3175 violations) every violation matches KiCad 10's (`tools/oracle/dp_drc_check.py`).
- **Zone fill** (`tools/oracle/zone_fill_compare.py`): every KiCad 10 demo with zones and the two samples (17 boards) is within 0.5 % of the area KiCad's own fill gives (`--variants all` also changes the zone settings of a board: hatch, smoothing, overlaps, islands, thermal reliefs, unused copper on vias and pads; 57 of 68 within 0.5 %, the rest are known cases: a via alone in a hatch hole keeps its copper in Netloom, overlapping hatched zones of one net, and holes KiCad leaves where it removed same-net islands). The pad and via layers a fill joins (`zone_layer_connections`) match KiCad's (791/791 on One-Air-Max), apart from spokes that end exactly on a hole edge, which KiCad's rounding drops. ctests `zone_fill_pour`, `zone_fill_planes` (boards written and filled by KiCad with `tools/oracle/zone_fill_fixture.py`), `zone_fill_again` (same result on one thread).
- **Zone editing** (`tools/oracle/zone_edit_check.py`): zones added and changed with `kpcli edit ... zone / zoneset / zoneoutline` on a KiCad 10 board and on a KiCad 9 demo (also set to versions 8, 7, 6): KiCad 10 reads back every setting (65/65), the rest of the file is unchanged, and a filled new zone is not read as a KiCad 5 zone. Files older than 20250210 need `(filled_areas_thickness no)` on every zone, or KiCad treats the fill outlines as stroked and the copper comes out min_thickness / 2 wider.
- **Fabrication outputs:** Copper, mask, paste, board edge, and drill files compared pixel-for-pixel against `kicad-cli` output (rasterized via gerbv): identical; minor approximation in mask, silkscreen only font glyph differences. Position file identical on 305 items.
- **Schematic rendering:** 163 pages readable by KiCad 7 compared as pixel masks against `kicad-cli sch export svg`: median 2.6% missing, 0.4% extra ink (difference mostly font). 482 schematic files opened and picked at every point without errors under ASan.
- **Schematic nets:** 22 of 23 reference netlists from KiCad repo identical (single remaining difference: legacy net name in reference file); 2082 nets across 112 schematics identical to KiCad 7's `kicad-cli sch export netlist`. Remaining differences KiCad-7-specific: unnamed (R?) symbols, order-dependent name selection on shared sub-sheets, and KiCad 7 not connecting bus members passing through hierarchy (current KiCad connects them).
- **Gerber reader:** KiCad's own Gerbers (X2, non-X2, 4.5/4.6 precision, with/without macros, Protel extensions; mm/inch, LZ/TZ/decimal drill files) read, rewritten, and compared to originals: silkscreen, edge, and drills identical; copper/mask/paste single-pixel edge differences only. gerbv sample files (Altium, Eagle, Mentor, OrCAD, gEDA) tested same way.
- **Eagle boards** (`tools/oracle/eagle_compare.py`): 5 open-license designs (Adafruit, SparkFun; Eagle 6.4 … 9.6) compared item-by-item against KiCad 10.0.4's `kicad-cli pcb import --format eagle` output: 177 footprints, 491 pads, 1489 tracks, 232 vias, 14 zones, 10 footprint zones identical (1 nm); 10,841 of 10,882 footprint drawings identical (remaining 41: corner count difference from KiCad expanding filled logo polygons via Clipper), 195/223 visible zones and 99/136 board texts identical. Text differences from KiCad 10.0.4's legacy text placement code; Netloom follows KiCad's current (master) rules. Dimensions KiCad placed on undefined layer not compared.
- **Eagle schematics** (`tools/oracle/eagle_sch_compare.py`): since `kicad-cli` cannot read Eagle schematics, reference is the board KiCad imported from the same design: 5 designs, 128 board nets identical with same pads (457 pads). 98 net names identical; 30 are single-piece nets KiCad also didn't label (taking `Net-(...)` name like KiCad).
- **3D placement** (`tools/oracle/scene3d_compare.py`): position of each part in the 3D view against `kicad-cli pcb export glb` of KiCad 10: 857 of 857 parts on 14 boards agree, worst difference 0.004 mm. KiCad lifts parts by the copper and mask thickness; that one height per side is left out of the comparison. Parts whose model is not in KiCad's library are boxes and not compared.
- **Parts whose 3D model is lost** (`part_body.cpp`, ctest `scene3d_lost_models`): boards often name models that only their author has. A model of KiCad's library with the same or an equal name stands in; since the offset and the turn in the board belong to the lost file, it is put where its lowest points meet the pads (`PadFit`), in the file's place or turned by quarters. When nothing fits, `LikelyBody` makes a body with leads from the pads and the fabrication drawing; its height is a guess (or in the footprint's name). On KiCad's Jetson AGX Thor demo, for which `kicad-cli pcb render` shows no part at all, 347 of 1006 parts hung in the air before and none does now. A footprint without pads gets no body.
- **Placing symbols** (`tools/oracle/sch_add_symbol.py`): random symbols of KiCad 10's library on empty sheets of KiCad 8, 9 and 10, 100 each: KiCad's ERC finds no `lib_symbol_mismatch` (it does find a spoilt copy), the netlist has every symbol, and after KiCad loads and saves the sheet the library copy and the symbol are token for token what Netloom wrote for KiCad 10. With `--all`, 22,774 of the 22,776 symbols are the same; the first full run found 30 Graphic symbols with KiCad 7's `Sim.Enable "0"` field, which KiCad turns into `exclude_from_sim yes` and drops (Netloom does the same now; Device + Graphic 568/568). The other 2 have "π" in their names, which Windows hands to kpcli as "?" (the apps pass UTF-8). Each block of a placed sheet is byte for byte what KiCad writes when it saves; only KiCad sorts the symbols by UUID. Writing all 222 library files of KiCad 10 again gives them back byte for byte; all 22,776 symbols of the pack equal their files (`kpcli libpack checksymbols`). ctest: `sym_library_layout`, `sch_add_symbol_*`.
- **STEP converter:** all 7,241 STEP files of KiCad 10's library, size, area, volume and area per colour against what `kicad-cli pcb export glb` makes of them: no file fails, 83 differ by more than 1 % (the largest differences are coil and LED models where our mesh is closed and KiCad's seems to lack a face; 62 of our meshes have open edges), 9 of 2.6 million faces are without triangles; 28 ms per file on a PC. The manufacturers' files in KiCad's demo projects (32 files, 33 embedded ones) convert too. ctest: `step_converter`, `scene3d_own_models`.
- **VRML reader** (`tools/oracle/vrml_compare.py`): 160 random files with nested transforms, groups and fields in any order, volume and outer corner against the scene that `kicad-cli pcb export vrml` writes: 0 differences. This includes KiCad's rule for the unit: 0.1 inch, but millimetres from the first outermost `Transform` with a scale of its own on. Netloom also cuts concave faces correctly and shows shapes without an appearance, which KiCad does not. Not read: VRML 1.0, `Inline` files, primitive bodies (`Box` ...; KiCad leaves these out too). ctest: `vrml_shapes`, `scene3d_meshes`.
- **STL and OBJ readers:** KiCad has none, so there is no oracle: ctest `mesh_obj`, `mesh_stl_ell`, `mesh_stl_text` check the volume, size and colours of a known body, then thousands of damaged copies. Both formats are read as millimetres. STL has no colours; OBJ colours come from the corners or from materials in the file itself, a separate `.mtl` file is not read.
- **Damaged files** (`tools/fuzz.cpp`, `tools/fuzz.py`): `kpfuzz` takes a file, damages it (the same way for the same seed: bytes, huge numbers, lists cut, doubled or nested, words swapped) and does with it what the apps do: open, draw, pick, run the checks, edit, undo, save, export, open again. `python tools/fuzz.py <kpfuzz> <folder> [--minutes 1] [--first SEED] [--files kind=path]` runs many at a time, sorts what they find by the place in the core and keeps the damaged files. The first run (2469 files) found 16 different faults, 14 of which ended the core; after the fixes over 20,000 files from the samples and from KiCad 10's demos are clean. 200 of each kind are ctests (`damaged_*`); the workflow `robust.yml` runs every test and other damaged files for twelve minutes under the address and undefined behaviour sanitizers. What a file may hold is limited in `sexpr.h`: lengths to 22 m, counts to 2e9, lists inside each other to 200.
- **Impedance** (YH0): microstrip, stripline, and coupled microstrip match KiCad 10's calculator in 926 cases (`samples/calc/impedance_kicad10.txt`; KiCad's transline code compiled standalone as oracle). KiCad's coupled stripline is buggy, so tested against 2D field solver (`tools/oracle/fd_stripline.py`): Zdiff ≤ 2.9% (`samples/calc/stripline_field.txt`). Stackup reading matches pcbnew + IPC-2581 on 19 boards (`tools/oracle/stackup_compare.py`). Coated microstrip (solder mask, embedded) and coplanar waveguide (CPW, CPWG) via core's 2D field solver (`core/src/field_solver.*`): ≤ 0.3% vs exact thin-track limits, ≤ 0.1% vs 4× finer gridded Python version of same method (`tools/oracle/fd_line.py`) for thick copper (`samples/calc/line_field.txt`).
  Details and KiCad bugs found: `docs/allegro-denklik.md`.

### Translations

UI texts are English in source code; translations reside in a single table:

- `tools/i18n/ui.tsv` (UI) and `tools/i18n/core.tsv` (core descriptions and error texts)
- `python3 tools/i18n/generate.py` → `App/Localization/*.lproj/{Localizable,Core}.strings`
- `--check` verifies that every text in code is translated into every language and that placeholders (`%@`, `{0}`) are preserved; CI runs this on every build.
- To test core texts on desktop:
  `KPCLI_STRINGS=App/Localization/tr.lproj/Core.strings ./build/kpcli pick ...`
- For a second opinion, `tools/i18n/deepseek_review.py` sends translations to DeepSeek and writes only corrections (with rationales). The "Translation review (DeepSeek)" workflow on GitHub (requires `DEEPSEEK_API_KEY` secret) or locally with an OpenAI-compatible gateway, e.g. OmniRoute (PowerShell):

```powershell
$env:OMNIROUTE_API_KEY = "<OmniRoute panelindeki anahtar>"
python tools\i18n\deepseek_review.py --base-url http://localhost:20128/v1 `
    --key-env OMNIROUTE_API_KEY --model <DeepSeek model id> --report review.md
python tools\i18n\generate.py
```

### Building on macOS (optional)

```sh
brew install xcodegen
rustup target add aarch64-apple-ios aarch64-apple-ios-sim   # https://rustup.rs
xcodegen generate
open Netloom.xcodeproj
```
