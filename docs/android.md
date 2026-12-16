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
not fit in an overflow menu. Everything works with one hand, a stylus, a mouse (wheel = zoom) and in
both orientations. Rotation keeps the open file and its edits (view model).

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
`ecc83-pp`), `demo` (`select`, `net`, `measure`, `labels`, `sheet`, later `edit`, `route`, `drc`, `fab`, `gerber` ...),
`panel` (`layers`, `info`, `search`, `help` ...), `flip` (boolean). They do what `-NetloomOpenSample` etc. do on the iPad.

## Phases

| | Contents | State |
|---|---|---|
| 1 | Viewer: boards, schematics, project folders, Gerber files, samples, layers, pan / zoom, selection, net highlight, search, info, measuring, help, 11 languages, CI with APK and emulator screenshots | done, seen in the emulator (CI); not tried on a device |
| 2 | Editing: move, rotate, delete, fields, track width, via, undo / redo, save, save as, external changes | done, seen in the emulator (CI); not tried on a device |
| 3 | Drawing tracks with stylus or finger, push-and-shove, layer change vias | done, seen in the emulator (CI); not tried on a device |
| 4 | Design rule check with `.kicad_pro` / `.kicad_dru` | done, seen in the emulator (CI); not tried on a device |
| 5 | Fabrication files with JLCPCB / PCBWay presets, opening them as Gerber | done, seen in the emulator (CI); not tried on a device |
| 6 | Schematic editing, "Update PCB from schematic" | done, seen in the emulator (CI); not tried on a device |
| 7 | New board, outline, footprint library, new part, projects and locations | new board, outline and footprint library written; new part, projects and locations open |
| 8 | Impedance calculator, net class impedance, stackup editor | impedance calculator written; net class impedance and stackup editor open |

A phase is done when CI builds the APK, the screenshots match the iPad's, and the 31 core tests and
`generate.py --check` pass. What was not tried on a real device is listed here:

- Nothing has been tried on a physical device yet; 32-bit (armeabi-v7a) is built but untested.

## Building

CI (`.github/workflows/android.yml`) builds the debug APK (artifact `Netloom-android-apk`). Locally, with
Android Studio or JDK 17 + SDK: `gradle -p android assembleDebug` (Gradle 8.13). Debug APKs of
different CI runs have different keys: uninstall the old one first.
