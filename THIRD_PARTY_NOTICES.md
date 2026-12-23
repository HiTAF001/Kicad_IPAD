# Third-party notices

Netloom includes the following third-party material. Each keeps its own licence.

## Hershey fonts (glyph data)

`core/third_party/hershey/*.jhf`, used by `tools/gen_stroke_font.py` to generate
`core/src/stroke_glyphs.cpp`.

- The Hershey Fonts were originally created by Dr. A. V. Hershey while working at the U. S.
  National Bureau of Standards.
- The format of the Font data in this distribution was originally created by James Hurt,
  Cognition, Inc., 900 Technology Park Drive, Billerica, MA 01821 (mit-eddie!ci-dandelion!hurt).

Use, including commercial use, is permitted with these acknowledgements; the full notice is in
`core/third_party/hershey/NOTICE`. The accented letters and symbols of the Netloom stroke font
were composed or drawn for Netloom.

## earcut.hpp (polygon triangulation)

`core/third_party/earcut.hpp` - Copyright (c) 2015, Mapbox. ISC License:

> Permission to use, copy, modify, and/or distribute this software for any purpose with or
> without fee is hereby granted, provided that the above copyright notice and this permission
> notice appear in all copies.
>
> THE SOFTWARE IS PROVIDED "AS IS" AND ISC DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS
> SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL
> ISC BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
> WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT,
> NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
> PERFORMANCE OF THIS SOFTWARE.

## Clipper2 (polygon clipping and offsetting)

`core/third_party/clipper2/` - Clipper2 2.0.1 by Angus Johnson (tag `Clipper2_2.0.1`), used by the
copper zone fill. Boost Software License 1.0; the full text is in `core/third_party/clipper2/LICENSE`.
The files are unchanged.

## stb_image_write.h (desktop test tool only)

`tools/stb_image_write.h` - Sean Barrett, public domain / MIT (dual). Used only by the `kpcli`
desktop tool, not by the app.

## Rust standard library

The STEP converter (`core/step`) and the antenna calculation (`core/em`) are linked with the Rust standard library - Copyright The Rust Project
Contributors, <https://github.com/rust-lang/rust>, licensed under the MIT licence or the Apache License 2.0.
The STEP converter uses no other Rust libraries.

## ems and csx (field calculation of antennas)

The antenna calculation (`core/em`) uses the Rust libraries `ems` 0.0.18 and `csx` 0.0.3 by Karpelès Lab Inc.,
<https://crates.io/crates/ems> and <https://crates.io/crates/csx>, unchanged. MIT licence:

> MIT License
>
> Copyright (c) 2026 Karpelès Lab Inc.
>
> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to deal
> in the Software without restriction, including without limitation the rights
> to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
> copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all
> copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.

## KiCad footprint library

The apps may contain KiCad's official footprint library (`footprints.nlpack`, made as described in
`tools/library/README.md`; it is not part of this repository) - Copyright the KiCad library
contributors, <https://gitlab.com/kicad/libraries/kicad-footprints>.

Licence: Creative Commons Attribution-ShareAlike 4.0 International (CC-BY-SA 4.0),
<https://creativecommons.org/licenses/by-sa/4.0/legalcode>, with KiCad's exception: the licence's
conditions do not extend to electronic designs that use the library, nor to the files made from them
(<https://www.kicad.org/libraries/license/>).

Changes: the files were collected into one compressed file with a search index; the footprints
themselves were not changed. The packed library stays under CC-BY-SA 4.0.

## KiCad 3D models

The apps may contain the 3D models of KiCad's libraries (`models.nlpack`, made as described in
`tools/library/README.md`), and `samples/calc/models.nlpack` holds the 20 models of the example
boards - Copyright the KiCad library contributors, <https://gitlab.com/kicad/libraries/kicad-packages3D>.

Licence: CC-BY-SA 4.0 with KiCad's exception, as for the footprint library above.

Changes: the STEP models were converted to triangles with a colour per vertex, their corners rounded
to a fine grid, and collected into one compressed file. The converted models stay under CC-BY-SA 4.0.

## Example boards and schematics

`samples/pic_programmer.kicad_pcb`, `samples/pic_programmer.kicad_sch`,
`samples/pic_sockets.kicad_sch`, `samples/ecc83-pp.kicad_pcb` and the 3D
models in `samples/libs/3d_shapes` and `samples/3d_shapes` - KiCad demo projects,
© KiCad developers, licensed under Creative Commons Attribution-ShareAlike 4.0 (CC BY-SA 4.0,
https://creativecommons.org/licenses/by-sa/4.0/). Bundled unchanged as example files.

`samples/eagle/qwiic_button.brd` and `samples/eagle/qwiic_button.sch` - the SparkFun Qwiic
Button (Autodesk Eagle 9.5.2 design files, `Hardware/Qwiic_Button.brd` and `.sch` of
https://github.com/sparkfun/Qwiic_Button), © SparkFun Electronics, licensed under Creative
Commons Attribution-ShareAlike 4.0 (CC BY-SA 4.0, https://creativecommons.org/licenses/by-sa/4.0/).
Unchanged except for the file names; used to test the Eagle reader. `samples/eagle/qwiic_button.net`
is the netlist Netloom reads from it.

The example footprints `samples/netloom_test.kicad_mod` and `samples/testlib/` were made for
Netloom and are covered by the Netloom licence.
