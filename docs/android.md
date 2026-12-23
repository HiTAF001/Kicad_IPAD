# Netloom for Android

The Android app is a second front end for the same C++ core. Goal: the features and behaviour of the
iPad app (`App/`), on phones and tablets. The Swift code is the specification: when this document
does not say otherwise, do what the Swift file does.

## Architecture

```
android/                     Gradle project (Kotlin DSL), one module: app
  app/src/main/cpp/          CMakeLists.txt  builds ../../../../../ (the repository's CMakeLists.txt) with
                             EXCLUDE_FROM_ALL and links kpcore: the core's sources are never copied or listed again
                             board_renderer.{h,cpp}  OpenGL ES 3 renderer (counterpart of App/BoardRenderer.swift)
                             jni_util.{h,cpp}, jni_board.cpp, jni_edit.cpp, jni_tools.cpp  JNI bindings of kpcore.h
  app/src/main/java/io/github/hitaf001/netloom/
    core/    NativeCore (all external functions), LoadedBoard, BoardDocument, SchematicDocument, models
    canvas/  Camera (pure Kotlin, unit tested), BoardSurfaceView (GLSurfaceView + touch), BoardCanvas (Compose)
    ui/      theme, icons, screens and panels (Compose, Material 3)
    BoardViewModel.kt (counterpart of App/BoardStore.swift), MainActivity.kt, NetloomApplication.kt
```

- **Kotlin + Jetpack Compose** for the UI (counterpart of SwiftUI), **OpenGL ES 3.0** for drawing:
  the renderer needs only flat triangles, a stencil test and 4x multisampling, which every device
  since Android 5 has; Vulkan would add a lot of code for no gain.
- **The renderer is C++** next to the core: it reads the core's vertex and index arrays directly.
  The mesh is *not* released after the upload (`kp_board_release_mesh` is not called), because the
  highlight is built from it and a lost GL context has to upload it again.
- Versions: AGP 8.11.1, Gradle 8.13, Kotlin 2.2.0 (Compose compiler plugin), Compose BOM 2025.06.01,
  compileSdk / targetSdk 36, minSdk 26, NDK 28.2.13676358, CMake 3.22.1, Java 17.
  ABIs: arm64-v8a, armeabi-v7a, x86_64 (emulator).
- Application ID and namespace `io.github.hitaf001.netloom` (as on iOS). It is final once the app is on
  Google Play, so confirm it with Fatih before the first upload.
- **No INTERNET permission, no third-party SDKs, no analytics, no Pro / purchase screens**: "no data
  collected" stays true. Only AndroidX and Kotlin libraries.

## HarmonyOS later

A HarmonyOS version is planned after Android. To keep that open, `board_renderer.*` uses only C++17,
OpenGL ES 3 and `kpcore.h`: no JNI, no Android types, and the same file can be built with the HarmonyOS NDK
behind another binding. `jni_*.cpp` only converts types. Nothing specific to a platform goes into
`core/`; `kpcore.h` stays the border. The camera (`canvas/Camera.kt`, pan / zoom / fit arithmetic) is pure
Kotlin without Android types instead of C++: it is about a hundred lines, belongs to the gesture code and
can be unit tested on the JVM; the renderer gets only centre, zoom and size.

## Native interface

`core/NativeCore.kt` is a Kotlin `object` in package `io.github.hitaf001.netloom.core` with `@JvmStatic
external` functions and `System.loadLibrary("netloom")`; the C++ side names them with `JNI_FN`.

- Handles are pointers in a `Long`. A board handle points to a `std::shared_ptr<kp_board>`, so the
  renderer can finish a frame with a board the app has just closed. Documents, routes, DRC results ...
  are plain pointers owned by their Kotlin class (`AutoCloseable`).
- An item (`kp_item`) crosses as `IntArray(5)`: type, index, footprint, net, layer. Structs cross as
  `IntArray` / `DoubleArray` in declaration order, lists of texts as `Array<String>`, files as
  `ByteArray`. The order is documented at the C++ function.
- Strings are converted by hand between UTF-8 and UTF-16 (`NewStringUTF` aborts on 4-byte or broken
  UTF-8); invalid bytes become U+FFFD. Local references are deleted in loops.
- A failed load or edit throws `NetloomException(message)` with the core's translated message.
- Loading, rebuilding, DRC and fabrication run on `Dispatchers.Default`; picking and descriptions on
  the main thread, as on the iPad. One background job at a time touches a board (`isLoading`).

## Files

Storage Access Framework instead of the Files app: `OpenDocument` / `OpenMultipleDocuments` for files,
`OpenDocumentTree` with a persisted permission for project folders, `CreateDocument` for "Save as".
A folder is read as `FileReader.readProject` does (5 levels, no `-backups`, no hidden folders, 512 MB).
The samples are taken from `samples/` at build time, not copied into `android/`.

## Screens

Wide windows (700 dp and more): panels as a 380 dp side sheet on the right, selection card top right.
Narrow windows: panels as modal bottom sheets, selection card at the bottom, toolbar actions that do
not fit in an overflow menu. Designed for one hand, a stylus, a mouse (wheel = zoom) and both
orientations. Rotation keeps the open file and its edits (view model).

Gestures: one or two finger drag pans, pinch zooms around the fingers, double tap zooms 2x, two finger
tap fits, tap selects, tap again takes the item underneath. Touch tolerance is 12 dp.

Sizes in `App/BoardRenderer.swift` are iPad pixels (2 per point): `density / 2` converts them, and
`min_zoom` of label groups is compared with `zoom * 2 / density`.

## Texts

Texts are written in English in the code as `tr("Layers")` (composable) or `context.tr("Net: %@", name)`
with exactly the key of `tools/i18n/ui.tsv`, including its `%@` / `%lld` placeholders. `tools/i18n/generate.py`
finds these calls, checks them and writes `res/values*/strings.xml`, `res/raw*/core_strings.txt` (the core's
messages) and `UiStrings.kt` (key -> `R.string` id). Reuse existing keys of `ui.tsv` wherever the iPad app has the
same text; a text only Android has gets a new row in all 11 languages. The iPad's `.strings` files must not change.

## Debug launch arguments

Debug builds read intent extras, for CI screenshots: `openSample` (`pic_programmer`, `pic_programmer_sch`,
`ecc83-pp`), `demo` (`select`, `net`, `measure`, `labels`, `sheet`, `edit`, `schedit`, `save`, `route`, `drc`, `fab`, `gerber` ...; without
`openSample` they act on what is open),
`panel` (`layers`, `info`, `search`, `help`, `projectfile` ...), `flip` (boolean). They do what `-NetloomOpenSample` etc. do on the iPad.

## Phases

| | Contents | State |
|---|---|---|
| 1 | Viewer: boards, schematics, project folders, Gerber files, samples, layers, pan / zoom, selection, net highlight, search, info, measuring, help, 11 languages, CI with APK and emulator screenshots | done, seen in the emulator (CI); not tried on a device |
| 2 | Editing: move, rotate, delete, fields, track width, via, undo / redo, save, save as, external changes | done, seen in the emulator (CI); not tried on a device |
| 3 | Drawing tracks with stylus or finger, push-and-shove, layer change vias | done, seen in the emulator (CI); not tried on a device |
| 4 | Design rule check with `.kicad_pro` / `.kicad_dru` | done, seen in the emulator (CI); not tried on a device |
| 5 | Fabrication files with JLCPCB / PCBWay presets, opening them as Gerber | done, seen in the emulator (CI); not tried on a device |
| 6 | Schematic editing, "Update PCB from schematic" | done, seen in the emulator (CI); not tried on a device |
| 7 | New project, new board, outline, footprint library, new part, projects and locations | done, seen in the emulator (CI); not tried on a device |
| 8 | Impedance calculator, net class impedance, stackup editor | done, seen in the emulator (CI); not tried on a device |
| 9 | Parity pass: text parity, GPU memory errors, phone edit bar, preview bounds, SAF tree permission release, bottom sheet insets, missing CI shots | done, seen in the emulator (CI); not tried on a device |
| 10 | Safe overwrite (backup, read back, restore) and the save check in CI | done, checked in the emulator (CI); not tried on a device |

A phase is done when CI builds the APK, the screenshots match the iPad's, and the 31 core tests and
`generate.py --check` pass.

## Save check

At the end of `android/ci/screenshots.sh` (at phone size), `android/ci/save-check.sh` drives a debug-only `DocumentsProvider` over private storage through `openTreeUri` and `BoardViewModel.save()`, pulls the saved files with `adb exec-out run-as`, and compares them byte for byte with host `kpcli` across board edits, footprint deletion, schematic edits (keeping unedited sheets and sibling files untouched), undo roundtrips, a simulated 1000-byte write failure that must restore the original file (and a second save after it), and a negative check with a different move distance. Because `core/src/edit.cpp` generates an unseeded random v4 UUID (`newUuid()`) for each newly added track, the add-track subcase verifies exact byte equality everywhere except that single UUID; raw `cmp` for newly added tracks would require a seedable UUID hook in `core/`. Saving through real cloud storage providers on a physical device is still untested.

Before a file is overwritten, its old content is kept in the app's private storage (`filesDir/backup`, the newest 10). The app has no screen to open these copies yet; after a failed save the edited document stays open and "Save as" can write it somewhere else.

## Tests on a real device

On a phone (Tecno Spark 20C, Android 13, 2026-12-17) the app opens the sample boards, searches KiCad's
built-in footprint library, places a footprint from it, and "Update PCB from schematic" brings a deleted
part back from it. On the same phone (2026-12-23): unsaved work comes back after the system ended the app
(restore, save, delete), and a project is saved as one `.netloom` file, reopened, edited and saved again, opened
from a ZIP made by Windows, and saved as a KiCad folder; only the edited files differed. Everything else has only the emulator screenshots and the save check in CI. In
particular, the following have not been checked one by one on real hardware:

- Touch gestures (pan, pinch zoom, double tap, two-finger tap, footprint dragging, finger track drawing)
- Stylus drawing and palm rejection / stylus-vs-finger switching
- Real folders and cloud storage providers through the system file picker (Google Drive, OneDrive, Dropbox, Nextcloud, SMB/network providers, USB drives), including cloud-only (`FLAG_PARTIAL`) files
- Saving boards, schematics, `.kicad_dru` files, new parts and fabrication ZIPs back to SAF folders and cloud providers, and external-change conflict handling there
- Sharing exported files through `FileProvider` and other installed apps
- Screen rotation, dark mode, soft keyboard insets and process death on a real phone and tablet
- Performance, frame rate and GPU buffer memory limits on large boards
- 32-bit `armeabi-v7a` binaries (built in CI, never executed)

## Deliberate differences

Texts used in `App/*.swift` that are intentionally not used on Android:

| iPad text | Reason |
|---|---|
| "Keyboard / trackpad" | Apple iPad trackpad section; Android lists "Mouse wheel" under "Gestures". |
| "Scroll on the trackpad" | Apple trackpad gesture; Android lists "Mouse wheel" ("Zooms in and out"). |
| "Pinch on the trackpad" | Apple trackpad gesture; Android uses touch "Pinch" and "Mouse wheel". |
| "Zooms in" | Used on iPad only for "Pinch on the trackpad"; Android "Mouse wheel" uses "Zooms in and out". |
| "This device does not support Metal graphics." | Apple Metal only; Android uses OpenGL ES 3 (`glEsVersion="0x00030000"`). |
| "Apple Pencil draws; fingers move the board" | Apple Pencil wording; Android uses "Stylus draws; fingers move the board". |
| "In the edit bar. Draw with Apple Pencil from a pad, via or track end: the line becomes a clean 45° track that locks onto the copper" | Apple Pencil wording; Android uses "In the edit bar. Draw with a stylus from a pad, via or track end: the line becomes a clean 45° track that locks onto the copper". |
| "Draw with Apple Pencil from a pad, via or track end · Fingers move the board" | Apple Pencil wording; Android uses "Draw with a stylus from a pad, via or track end · Fingers move the board". |
| "Layer" | iPad uses a nested `Picker("Layer")` inside the route bar; Android's dropdown uses "Copper layer" directly. |
| "Open a KiCad file or project folder" | iOS opens files and folders from one picker; Android SAF separates "Open files" and "Open the project folder". |
| "Opens KiCad 4 – 10 board files and KiCad 6 – 10 schematics. Pick a file from the Files app, iCloud Drive or AirDrop." | iCloud Drive and AirDrop are Apple-only; Android uses "Opens KiCad 4 – 10 board files and KiCad 6 – 10 schematics. Pick files or a project folder from the Files app.". |
| "Netloom Pro" | Hidden in 0.10.0; Android has no Pro purchase screens and no network access. |
| "Link a folder from any storage the Files app shows: iCloud Drive, OneDrive, Google Drive, Dropbox, a server or a USB drive. Netloom opens and saves the files right there and does not upload them anywhere itself. Removing a location removes only the link, not your files." | iCloud Drive is Apple-only; Android uses "Link a folder from any storage the Files app shows: Google Drive, OneDrive, Dropbox, Nextcloud, a server or a USB drive. Netloom opens and saves the files right there and does not upload them anywhere itself. Removing a location removes only the link, not your files.". |
| "From datasheet" | Hidden in 0.10.0 (Netloom Pro datasheet import feature, excluded on Android). |
| "Read from the datasheet. Check every row against it before adding the part." | Hidden in 0.10.0 (Netloom Pro datasheet import feature, excluded on Android). |

## Screenshots

Counterparts of every iPad simulator shot (`33-netloom-pro` is omitted because Netloom Pro is hidden in 0.10.0), taken by `android/ci/screenshots.sh`:

| iPad | Android |
|---|---|
| 1-welcome | p01-welcome, t01-welcome |
| 2-pic-front | p02-pic-front, t02-pic-front |
| 3-pic-back | p03-pic-back, t03-pic-back |
| 4-ecc83-layers | p04-ecc83-layers, t04-ecc83-layers |
| 5-pic-info | p05-pic-info, t05-pic-info |
| 6-select-footprint | p06-select-footprint, t06-select-footprint |
| 7-net-highlight | p07-net-highlight, t07-net-highlight |
| 8-measure | p08-measure, t08-measure |
| 9-labels | p09-labels, t09-labels |
| 10-search | p10-search, t10-search |
| 11-edit-rotate | p16-edit, t16-edit |
| 12-edit-fields | p17-edit-fields, t17-edit-fields |
| 13-japanese | t39-japanese |
| 14-german-edit | t19-german-edit |
| 15-turkish-help | p15-turkish-help, t15-turkish-help |
| 16-route | p18-route, t18-route |
| 17-drc | p20-drc, t20-drc |
| 18-fab | p21-fab, t21-fab |
| 19-turkish-drc | t23-turkish-drc |
| 20-gerber | p22-gerber, t22-gerber |
| 21-gerber-layers | p40-gerber-layers, t40-gerber-layers |
| 22-schematic | p11-schematic, t11-schematic |
| 23-schematic-net | p12-schematic-net, t12-schematic-net |
| 24-schematic-symbol | p13-schematic-select, t13-schematic-select |
| 25-schematic-subsheet | p14-schematic-sheet, t14-schematic-sheet |
| 26-schematic-info | p41-schematic-info, t41-schematic-info |
| 27-schematic-search | p42-schematic-search, t42-schematic-search |
| 28-new-board | p28-new-board-placed, t28-new-board-placed |
| 94-new-project, 95-iphone-new-project | p94-new-project, t94-new-project, p27-new-project-form, t27-new-project-form |
| 29-footprint-library | p29-library, t29-library |
| 30-pcb-update | p25-pcb-update, t25-pcb-update, t26-turkish-pcb-update |
| 31-turkish-library | t30-turkish-library |
| 32-schematic-edit | p24-schematic-edit, t24-schematic-edit |
| 34-new-part | p31-new-part, t31-new-part, t33-turkish-new-part |
| 35-locations | p32-locations, t32-locations |
| 36-location-projects | p43-location-projects, t43-location-projects |
| 37-turkish-locations | t44-turkish-locations |
| 38-welcome-recent | p45-welcome-recent, t45-welcome-recent |
| 39-impedance | p34-impedance, t34-impedance, p35-impedance-coated, t35-impedance-coated |
| 40-impedance-cpwg | p46-impedance-cpwg, t46-impedance-cpwg |
| 41-netclass-impedance | p36-net-class-impedance, t36-net-class-impedance |
| 42-stackup-editor | p37-stackup-editor, t37-stackup-editor, t38-turkish-stackup-editor |

## Building

CI (`.github/workflows/android.yml`) builds the debug APK (artifact `Netloom-android-apk`). Locally, with
Android Studio or JDK 17 + SDK: `gradle -p android assembleDebug` (Gradle 8.13). Debug APKs of
different CI runs have different keys: uninstall the old one first.
