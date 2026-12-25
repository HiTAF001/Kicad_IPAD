<img src="App/Assets.xcassets/AppIcon.appiconset/icon-1024.png" width="96" align="right" alt="">

# Netloom

**View, check, draw and edit KiCad boards and schematics on iPad and iPhone**

Netloom is a native iPad and iPhone app that opens and edits KiCad `.kicad_pcb` boards and `.kicad_sch`
schematics. Draw tracks with Apple Pencil, fill copper zones, look at the board in 3D, run a design
rule check and export Gerber files for manufacturing, without a computer. Everything you do not change is kept byte for byte, so the
files go straight back to KiCad on the desktop.

The interface is SwiftUI, drawing is Metal, and file reading, geometry and checks live in a
portable C++17 core. Features are validated against KiCad's own output (see
[Development](docs/DEVELOPMENT.md)).

| Top view | Bottom view | Layer panel |
|---|---|---|
| ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/2-pic-front.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/3-pic-back.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/4-ecc83-layers.png) |
| **Footprint selection** | **Net highlight** | **Pad and net labels** |
| ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/6-select-footprint.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/7-net-highlight.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/9-labels.png) |
| **Editing (rotated footprint and ratsnest)** | **Reference and value** | **Measuring** |
| ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/11-edit-rotate.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/12-edit-fields.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/8-measure.png) |
| **Drawing tracks with Apple Pencil** | **Design rule check** | **Gerber viewer** |
| ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/16-route.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/19-turkish-drc.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/20-gerber.png) |
| **Schematic viewer** | **Net highlight in the schematic** | **Sub-sheet** |
| ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/22-schematic.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/23-schematic-net.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/25-schematic-subsheet.png) |
| **Schematic editing** | **Update the board from the schematic** | **Footprint library** |
| ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/32-schematic-edit.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/30-pcb-update.png) | ![](https://raw.githubusercontent.com/HiTAF001/netloom/ci-screenshots/31-turkish-library.png) |

*The screenshots are taken in the iPad simulator by CI on every build (`ci-screenshots` branch).*

## Features

- **KiCad PCB Support:** Opens KiCad 4 – 10 (and 11 dev) board files with tracks, arc tracks, vias (blind, buried, micro, padstacks), all pad shapes, copper zones, drawings, text, and dimensions.
- **Accurate Typography:** Renders Hershey-based stroke text matching KiCad font metrics and alignments (full Latin, Greek, math/unit symbols), and renders TrueType text using `render_cache` polygons.
- **Native KiCad Rendering:** Faithful recreation of KiCad default color themes, layer ordering, and semi-transparent solder mask and paste layers.
- **High Performance:** Capable of rendering massive designs, tested with the 85 MB `jetson-agx-thor-baseboard` demo (15 million triangles).
- **Layer Panel:** Toggle individual layers and object types (tracks, vias, pads, zones, text, holes) with quick filters for "Copper only", "Front/Back only", and flipped bottom view.
- **Selection & Inspector:** Tap any element to view net, dimensions, drill size, layer, footprint, pin function, and track length; tap repeatedly to cycle through overlapping items.
- **Net Highlighting:** Highlights entire net connections while dimming unrelated elements; displays pad/via/track counts, total track length, and connected components.
- **Search:** Find and jump directly to footprints (by reference or value) or nets, highlighting them instantly.
- **3D View:** Turn the board with the 3D models of its parts, from KiCad's library in the app, from the board file or from the project folder (STEP, VRML, OBJ, STL); a part you tap is also selected on the board and in the schematic. A part without a model gets a simple body with leads, made from its footprint.
- **Measurement Tool:** Snap to pad and via centers to measure point-to-point distance, ΔX, ΔY, and angle.
- **Dynamic Pad & Net Labels:** Zooms in to display pad numbers and net names directly on pads and tracks, fully readable in flipped bottom view.
- **Lossless Board Editing:** Drag footprints to snap to grid (0.1 – 2.54 mm), rotate 90°, edit reference/value, track width, and via size with unlimited undo/redo; preserves untouched file bytes exactly.
- **Several Items at Once:** Select with a rectangle, move, rotate, flip and delete together; copy, cut and paste use KiCad's clipboard format, on boards and schematics.
- **Copper Zones:** Draw zones, change their settings and outline, and fill them by KiCad's rules; on 17 demo and sample boards the copper area is within 0.5 % of KiCad 10's own fill.
- **Texts, Shapes and Board Setup:** Add texts and graphic shapes; edit design rules, net classes and predefined sizes of the project.
- **Real-Time Ratsnest:** Computes unrouted connections dynamically after every edit, displaying the remaining unrouted count in the board info panel.
- **Interactive Routing:** Route 45° tracks with Apple Pencil or finger; features snap-to-copper, automatic via insertion across layers, clearance validation, and push-and-shove routing for conflicting tracks; both tracks of a differential pair from one stroke, with the width and gap of its net class.
- **Length Tuning:** Meanders on one track, on the shorter track of a differential pair until both are equally long, or on both together, stored as KiCad's tuning patterns; length, difference and via limits per net class are written as KiCad design rules.
- **Design Rule Checking (DRC):** Evaluates clearances, shorts, hole-to-hole distances, courtyard overlaps, unrouted nets, and differential pair gap and uncoupled length against the rules and net classes in `.kicad_pro`, plus the track width, via, hole, length, skew and via count rules of `.kicad_dru` (differential pair results identical to KiCad 10 on its demo boards).
- **Production Exports:** Standard Gerber X2, Excellon drill files, BOM (CSV), and CPL (centroid) files in a single ZIP, including dedicated presets for JLCPCB and PCBWay.
- **PDF and STEP Output:** PDFs of schematics and layers, true-size films for making a board at home, and the board with its parts as a STEP file for mechanical CAD.
- **Gerber Viewer:** Standalone viewer for Gerber and drill files from any CAD software (KiCad, Protel/Altium, Eagle), supporting aperture macros, negative layers, and step-and-repeat.
- **Autodesk Eagle Viewer:** View-only support for Autodesk Eagle 6+ boards (`.brd`) and schematics (`.sch`), with cross-navigation and net highlighting.
- **Hierarchical Schematic Viewer:** Renders KiCad 6 – 10 `.kicad_sch` files with symbols (multi-unit, De Morgan, mirrored), buses, labels, sheet pins, bus aliases, and multi-sheet navigation.
- **Schematic Drawing and Editing:** Place symbols from KiCad's library, draw wires, add labels, no-connect flags and junctions; move symbols, labels, and wires on a 1.27 mm grid with connected wire tracking; rotate, mirror, delete, edit fields, and save changes losslessly.
- **Annotation and ERC:** Number the whole schematic like KiCad's Annotate Schematic, and run an electrical rules check that takes its severities from the project.
- **Update PCB from Schematic:** Synchronizes schematics to PCBs with default KiCad settings (matches KiCad 10 across 27 oracle test scenarios), pulling missing footprints from library folders.
- **Board Creation from Scratch:** Generate 2, 4, or 6-layer KiCad 10 boards with custom Edge.Cuts rectangles and insert footprints from KiCad `.pretty` libraries (1 nm placement parity with KiCad 10).
- **Stackup and Impedance:** Edit the board stackup with a material library; impedance calculator for microstrip, stripline, coupled pairs and coplanar waveguide with a built-in field solver (matches KiCad 10 in 926 cases); impedance and delay of the selected track.
- **Net Class Target Impedance:** Give a net class a target impedance; the track width is worked out and saved as a KiCad `.kicad_dru` design rule.
- **Projects and Cloud Folders:** Link folders from any storage in the Files app (iCloud Drive, OneDrive, Google Drive, Dropbox, Nextcloud, SMB, USB); KiCad projects are listed without downloading them, boards save back to their own file, and Netloom asks before overwriting a file changed elsewhere.
- **KiCad's Library Inside:** Footprints and symbols of KiCad 10 are searched and placed without a network connection.
- **New Parts:** Create a footprint and a schematic symbol from package dimensions and a pin list, with a live preview, or draw them yourself in the footprint and symbol editor.
- **Picture on the board:** A logo or drawing from Photos or Files becomes shapes on the silkscreen, the copper or the solder mask, with threshold, width and a warning for lines a manufacturer may leave out.
- **Calculators:** Track width, via, electrical spacing, voltage regulator, resistor colours and combinations, attenuators and more, 17 tools in all, also without an open board.
- **Voltage drop:** Where the direct current of a net loses voltage and where the copper is loaded most, as colours on the board: tracks, copper zones, vias and plated holes (one net at a time, without the return path).
- **Antennas:** Patch, inverted F and monopole antennas are calculated and placed as footprints: a first design, to be measured in the finished device.
- **Projects in One File:** A whole KiCad project, unchanged, in one `.netloom` file (a ZIP), which can be saved as a KiCad folder again.
- **Unsaved Work Is Kept:** If the app is ended, the last edits are offered on the start screen.
- **Multilingual Support:** Fully localized in 11 languages (English, Turkish, German, French, Spanish, Italian, Finnish, Russian, Japanese, Korean, Simplified Chinese).
- **Board Diagnostics:** View comprehensive board statistics, element counts, KiCad version data, and test built-in KiCad demo projects.

## Installing on iPad or iPhone

Until Netloom is on the App Store, install the IPA yourself. Stable builds are available under **Releases** (e.g., `Netloom-0.10.0.ipa`). Unsigned development builds are generated on every `main` push:
- Under **Releases → "latest"** as `Netloom.ipa`, or
- Under **Actions → latest workflow run → Artifacts → `Netloom-ipa`**.

Install onto your iPad using Windows or macOS via one of the following methods:

### Sideloadly

1. Install the standalone web versions of **iTunes** and **iCloud** (do not use Microsoft Store versions).
2. Install [Sideloadly](https://sideloadly.io), connect your iPad via USB, and select "Trust This Computer".
3. Drag `Netloom.ipa` into Sideloadly, enter your Apple ID, and click **Start**.
4. On your iPad: enable **Settings → Privacy & Security → Developer Mode** (iPadOS 16+), restart, then trust your Apple ID under **Settings → General → VPN & Device Management**.

### AltStore

1. Install [AltServer for Windows](https://altstore.io) and set up AltStore on your iPad.
2. Transfer `Netloom.ipa` to the iPad and open it via AltStore → My Apps → **+**.

*Note: Free Apple IDs require refreshing the app every 7 days (handled automatically by Sideloadly/AltStore). Netloom collects no data and makes no network requests ([PRIVACY.md](PRIVACY.md)).*

## Usage

| Gesture | Action |
|---|---|
| One or two-finger drag | Pan |
| Pinch with two fingers | Zoom in / out |
| Double-tap | 2× zoom at tap position |
| Two-finger single-tap | Zoom to fit |
| Single tap | Select element & show info (Measurement mode: set point) |
| Tap selected item again | Cycle overlapping elements |
| Trackpad / Magic Keyboard | Native scroll and pinch-to-zoom |
| **In Edit Mode:** drag selected footprint | Move (snaps to grid); drag on empty space pans |

- **Editing:** Tap the pencil icon in the top right. In edit mode, tapping a pad selects its footprint. The top bar provides undo/redo, rotate, delete, reference/value, track width, via size, grid spacing, and save.
- **Routing:** Tap the pencil-tip icon on the edit bar. Apple Pencil draws tracks while fingers pan (or one finger draws, two fingers pan). Tracks snap to 45° on release.
- **DRC & Exports:** Tap the shield icon to run the Design Rule Checker; tap the box icon to generate fabrication exports (Gerber, Drill, BOM, CPL).
- **PDF:** The menu's **PDF output** makes schematic PDFs with bookmarks, layer pages, assembly drawings, and true-size films for making a board at home.
- **STEP:** The menu's **3D model (STEP)** writes the board with its parts for mechanical CAD (Fusion, FreeCAD, SolidWorks): the board exact, parts from their 3D models, as boxes, or left out.
- **Opening Files:** Use the **Open** button to select files via Files, iCloud Drive, OneDrive, or AirDrop. You can also share a `.kicad_pcb` directly to Netloom.
- **Gerber & Eagle:** Open full Gerber sets by selecting multiple files, a folder, or a ZIP. For Eagle, select individual `.brd` / `.sch` files, or open their containing folder to link them.
- **Schematics:** Select the **project folder** to load all hierarchical sheets and the matching PCB simultaneously, enabling the **Board / Schematic** toolbar toggle. Use the sheet stack icon to browse sheets, or tap sheet pins and hierarchical labels to traverse nets across sheets.
- **Syncing PCB from Schematic:** Choose **Update PCB from schematic** in the menu, in either view. New parts come to lie side by side below the board. A part without a footprint gets one from the schematic: select its symbol, then **Choose footprint**. A project that has only its schematic gets its board this way too: it asks for layers and size, and the board is saved into the project.
- **New Project:** Tap **New project** on the start screen and give it a name. It opens an empty schematic: place parts with **Add symbol**, join them with **Draw wire**, then **Update PCB from schematic** asks for the board's layers and size. For a board alone, switch on **Board only, without a schematic**.
- **Zone Fills:** After moving parts or tracks, tap **Fill zones** on the edit bar (KiCad's **B**); the fabrication page reminds you when the board was edited after the last fill.

## Development

Architecture, building and testing the core on a desktop, the scripts that check Netloom against
KiCad, and translations: [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Roadmap

- Done: viewer, inspection, editing, Apple Pencil routing, design rule check, fabrication files,
  Gerber viewer, schematic viewer, drawing and rules check, update PCB from schematic, new projects,
  KiCad's library, copper zones, 3D view, footprint and symbol editor, PDF and STEP output, Eagle
  viewing, cloud folders, stackup and impedance, differential pair checks, pushing other tracks aside,
  first antennas, length tuning, bill of materials, sub-sheets and buses, page settings, calculators, pictures,
  voltage drop.
- Added last: differential pairs, both tracks drawn together, their lengths made equal or tuned, and limits
  for length and difference per net class.

## Planned, not done

Development stopped on 25 December 2026. These things were wanted and are not in the app:

**Releases**
- 0.11.0 is finished on `main`, but it was not published as a release; the last release is 0.10.0.
- The App Store, a release of the Android app (its source is in `android/`), and HarmonyOS.

**High-speed boards**
- Delays in picoseconds with the speed of each layer, nets that go on behind a series part (Xnets), and a
  length display that follows the pencil.
- Ready rule sets for USB, PCIe, HDMI, Ethernet, DDR, MIPI and LVDS.
- Impedance along a track, return path, crosstalk and via stub checks while designing.
- Loss, reflections (IBIS), S-parameters and eye diagrams.

**Routing and rules**
- Pushing vias and track ends aside, and pushing while dragging.
- Starting a differential pair in the middle of a track.
- Clearance rules of `.kicad_dru` files.

**Simulation and antennas**
- Circuit simulation with ngspice.
- Voltage drop with the way back through ground and with parts in between.
- Antenna calculation on the graphics processor, more kinds of antennas, antennas together with the copper
  and the case of the real board, and filters.

**A door for AI assistants**
- An MCP server that lets an assistant read and draw boards. It is unfinished, on the branch `phase-mcp`.

**Files and editing**
- Pictures on boards, KiCad 5 schematics (`.sch`), and placing footprints on KiCad 11 boards.
- An editor for drawing sheets (`.kicad_wks`), and drawing sheets embedded in a project.
- Sheet boxes resized by dragging, bus aliases, and net class colours in schematics.
- Eagle: filled copper areas and libraries (`.lbr`).
- True round surfaces in STEP output, and smooth 3D on very large boards.
- Version history with Git and a visual comparison of two versions.

## Licence

<img src="branding/netloom-mark.png" width="72" align="right" alt="Netloom">

Netloom © 2026 Fatih Yenigün. The source code in this repository is published under
**GPL-3.0-or-later** (see `LICENSE`). As the sole copyright holder, the author can also distribute
the app under other terms (for example on the App Store); see `COPYRIGHT.md`. Contributions can
only be accepted under a contributor licence agreement, see `CONTRIBUTING.md`.

Third-party parts (`THIRD_PARTY_NOTICES.md`):

- Hershey font data (free use with attribution, `core/third_party/hershey/NOTICE`)
- `core/third_party/earcut.hpp`: Mapbox earcut (ISC)
- `core/third_party/clipper2/`: Clipper2 by Angus Johnson (Boost Software License 1.0)
- `ems` and `csx` by Karpelès Lab Inc., the field solver of the antenna calculation (MIT)
- `tools/stb_image_write.h`: stb (MIT / public domain, desktop test tool only)
- `samples/*.kicad_pcb`: KiCad demo boards (CC BY-SA 4.0, the KiCad developers)

Netloom is not affiliated with the KiCad project. "KiCad" is a registered trademark of
LF Projects, LLC.
