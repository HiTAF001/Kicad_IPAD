# Library packs

The apps carry KiCad's official libraries as read-only files: `footprints.nlpack`, `symbols.nlpack`
and `models.nlpack` (the 3D models). The packs are not kept in this repository.

## Footprints

Made from a copy of the library with the desktop tool:

```sh
kpcli libpack footprints <folder with Library.pretty folders> library-packs/footprints.nlpack --version 10.0.4
kpcli libpack check library-packs/footprints.nlpack <the same folder>   # every file, byte for byte
kpcli libpack info | search | extract                                   # look inside
```

The folder is KiCad's `share/kicad/footprints`, or a clone of
<https://gitlab.com/kicad/libraries/kicad-footprints> at the tag of the KiCad version. Line ends are
stored as LF; nothing else of a footprint changes.

## Symbols

```sh
kpcli libpack symbols <folder with .kicad_sym files or .kicad_symdir folders> library-packs/symbols.nlpack --version 10.0.4
kpcli libpack checksymbols library-packs/symbols.nlpack <the same folder>   # every symbol as it is placed
kpcli libpack extract library-packs/symbols.nlpack Device:R --symbol       # one symbol, ready to place
```

The folder is KiCad's `share/kicad/symbols` or a clone of <https://gitlab.com/kicad/libraries/kicad-symbols>
(KiCad 10.0.4: 222 libraries, 22,776 symbols, 9.2 MB). The repository keeps each library as a
`.kicad_symdir` folder, one file per symbol; KiCad joins them into one file when it is installed, and
`JoinSymbolFiles` does the same (the first file's header, the symbols sorted by name). The 222 installed
files split into such folders give a pack byte for byte the same as the one made from the files
(ctest `sym_symdir_*`). Each symbol is kept without white space, a derived
symbol with its `extends`; `kp_libpack_symbol` resolves the parents (KiCad's rule) and writes the symbol in
KiCad's layout as a library of its own, which is what the preview and the schematic editor take
(`core/src/sym_library.*`). Writing all 222 files again gives them back byte for byte
(`kpcli symbols <file> --layout`).

## 3D models

KiCad's STEP files are turned into triangles once, on a PC with KiCad 10 installed. Both steps
together take about ten minutes and 2 GB of disk space (7,241 models, KiCad 10.0.4):

```sh
"<KiCad>/bin/python.exe" -I -X utf8 tools/library/export_models.py "<KiCad>/share/kicad/3dmodels" <work folder>
kpcli libpack models <work folder> library-packs/models.nlpack --version 10.0.4
kpcli libpack checkmodels library-packs/models.nlpack      # every model, damaged copies too
kpcli libpack modelsfor <pack> <out.nlpack> <board>...     # only the models of some boards
```

The first step lets `kicad-cli pcb export glb` do the conversion; the second keeps triangles, normals
and colours (`core/src/model3d.h`): 22.5 million triangles in 14 MB. CI cannot do this, so it takes the
pack from this repository's release `library-packs-<KiCad version>` and checks its SHA-256
(`.github/actions/library-packs`). Until that release exists, CI builds carry
`samples/calc/models.nlpack`, the 20 models of the example boards. A new pack = a new release file and
a new SHA-256 in the action.

A board names its models as `${KICAD10_3DMODEL_DIR}/Library.3dshapes/Name.step`; the pack is searched for
`Library:Name`, then for the name alone, whatever the extension, so boards of older KiCad versions find
their models too. A model that is not there is taken from the board (embedded) or its project
folder when it is a STEP file there (`core/src/part_models.*`); otherwise the part is a glassy box.

## In the apps

- Android: Gradle packs every `*.nlpack` of `library-packs/` at the root of the repository (or of
  `-Pnetloom.libraryDir=<folder>`) into the APK, uncompressed.
- iPad: `project.yml` adds `library-packs/` to the app when the folder exists.
- Without the packs both apps still build and work, with the example footprints and the user's own
  folder, and with boxes in the 3D view.

## Format

`NLPACK\0\1`, then little-endian `u32` kind (0 footprints, 1 symbols, 2 3D models), index size, packed index size and the
CRC-32 of the index; the zlib-compressed index; zlib blocks of about 256 KB that hold the file texts.
The index has names, descriptions and keywords for the search (`core/src/libpack.h`).

## Licence

The KiCad libraries are CC-BY-SA 4.0 with KiCad's exception for designs. A pack is a converted copy and
stays under that licence: see `THIRD_PARTY_NOTICES.md`. It must not be locked behind Netloom Pro.
