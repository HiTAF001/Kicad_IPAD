# Library packs

The apps carry KiCad's official footprint library as one read-only file, `footprints.nlpack`. The
pack is not kept in this repository; it is made from a copy of the library with the desktop tool:

```sh
kpcli libpack footprints <folder with Library.pretty folders> library-packs/footprints.nlpack --version 10.0.4
kpcli libpack check library-packs/footprints.nlpack <the same folder>   # every file, byte for byte
kpcli libpack info | search | extract                                   # look inside
```

The folder is KiCad's `share/kicad/footprints`, or a clone of
<https://gitlab.com/kicad/libraries/kicad-footprints> at the tag of the KiCad version. Line ends are
stored as LF; nothing else of a footprint changes.

- Android: Gradle packs every `*.nlpack` of `library-packs/` at the root of the repository (or of
  `-Pnetloom.libraryDir=<folder>`) into the APK, uncompressed.
- iPad: `project.yml` adds `library-packs/` to the app when the folder exists.
- Without a pack both apps still build and work, with the example footprints and the user's own folder.

## Format

`NLPACK\0\1`, then little-endian `u32` kind (0 footprints), index size, packed index size and the
CRC-32 of the index; the zlib-compressed index; zlib blocks of about 256 KB that hold the file texts.
The index has names, descriptions and keywords for the search (`core/src/libpack.h`).

## Licence

The KiCad libraries are CC-BY-SA 4.0 with KiCad's exception for designs. A pack is a converted copy and
stays under that licence: see `THIRD_PARTY_NOTICES.md`. It must not be locked behind Netloom Pro.
