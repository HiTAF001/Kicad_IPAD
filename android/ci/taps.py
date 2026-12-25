#!/usr/bin/env python3
# Netloom - PCB design for Android
# Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
"""Taps through the app in the emulator like a finger does (UITests/ does the same on iOS).

A screenshot shows a button, only a tap shows that it does something. After the steps that open tools, the
buttons one gets out with have to be on the screen. Everything goes through what the system says about the
screen (uiautomator), so a button without a name is found out too.

    taps.py OUT_DIR [PART ...]

On a telephone: NETLOOM_TAPS_PKG names the build beside the user's own, only the parts named are run, and
nothing outside of that app is touched.
"""
import os
import pathlib
import re
import shlex
import struct
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

PKG = os.environ.get("NETLOOM_TAPS_PKG", "io.github.hitaf001.netloom")
ACT = PKG + "/io.github.hitaf001.netloom.MainActivity"
OUT = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "shots")
WAYS_OUT = ["Start screen", "More", "Save", "Finish editing"]
WIDTH, HEIGHT = map(int, os.environ.get("NETLOOM_TAPS_SIZE", "1080x2400").split("x"))  # of the emulator
NO_SELECTION = "Editing: select*"  # what the hint says while nothing is selected

failures = []
section = ""


def adb(*args, timeout=60):
    return subprocess.run(["adb", *args], capture_output=True, timeout=timeout).stdout


def note(text, bad=False):
    line = f"{section}: {text}"
    print(("::error title=Tap::" if bad else "TAP ") + line, flush=True)

    if bad:
        failures.append(line)
        name = "failed-" + re.sub(r"[^A-Za-z0-9]+", "-", line)[:70]
        picture(name)
        record(name)


def picture(name):
    (OUT / f"{name}.png").write_bytes(adb("exec-out", "screencap", "-p"))


def record(name):
    """What the system says about it, and where the app stands. On the emulator only: a telephone's log
    tells of other apps too."""
    if sys.argv[2:]:
        return

    try:
        log = adb("shell", f"cat /proc/loadavg; su 0 debuggerd -j $(pidof {PKG}) 2>&1 | head -n 400", timeout=30)
        log += b"\n\n" + adb("logcat", "-d", "-v", "time", "-t", "1500", timeout=30)
        (OUT / f"{name}.log.txt").write_bytes(log)
    except Exception as error:
        print(f"no record: {error!r}", flush=True)


def touch(*what):
    """Input for the app alone. On somebody's own telephone the drawer with the notifications, or one of them
    over the top bar, can come down at any time, and a tap would open a message: asked in the same breath."""
    if not sys.argv[2:]:
        return adb("shell", "input", *what)

    line = " ".join(shlex.quote(word) for word in what)
    # the window in front by its owner: a menu of the app is a window of its own, without the app's name
    said = adb("shell", f"""
        w=$(dumpsys window)
        front=$(echo "$w" | grep -m1 mCurrentFocus | sed 's/.*Window{{\\([0-9a-f]*\\) .*/\\1/')
        owner=$(echo "$w" | grep -A8 "Window #[0-9]* Window{{$front " | grep -m1 -o 'package=[A-Za-z0-9_.]*')
        shade=$(echo "$w" | grep -A45 'Window #.* NotificationShade}}' | grep -m1 -o 'isVisible=[a-z]*')
        if [ "$owner $shade" = "package={PKG} isVisible=false" ]; then input {line}; else echo "OTHER $owner $shade"; fi""")

    if b"OTHER" in said:
        sys.exit(f"something else is in front, stopped: {said.decode().strip()}")


class Element:
    def __init__(self, node, enabled):
        self.name = node.get("text") or node.get("content-desc") or ""
        self.enabled = enabled
        self.box = [int(n) for n in re.findall(r"-?\d+", node.get("bounds", "[0,0][0,0]"))]

    @property
    def middle(self):
        a, b, c, d = self.box
        return (a + c) // 2, (b + d) // 2

    @property
    def shown(self):
        a, b, c, d = self.box
        return c - a >= 8 and d - b >= 8


def elements_of(node, enabled=True):
    """The named elements; the icon of a button that is off does not know it, the button does."""
    enabled = enabled and node.get("enabled", "true") == "true"
    element = Element(node, enabled)

    if element.name and element.shown:
        yield element

    for child in node:
        yield from elements_of(child, enabled)


def front():
    """The app in front, as the system names it."""
    said = adb("shell", "dumpsys", "window").decode("utf-8", "replace")
    return next((line for line in said.splitlines() if "mFocusedApp" in line), "")


def screen():
    """What is on the screen now; the system cannot say it while something moves."""
    if sys.argv[2:] and PKG not in front():
        sys.exit("another app is in front: stopped")

    # without "--windows" a telephone with an accessibility service told of the window behind a new one
    every = ["--windows"] if sys.argv[2:] else []

    for _ in range(6):
        adb("shell", "rm", "-f", "/sdcard/ui.xml")
        said = adb("shell", "uiautomator", "dump", *every, "/sdcard/ui.xml", "2>&1")
        text = adb("exec-out", "cat", "/sdcard/ui.xml")

        try:
            root = ET.fromstring(text)
        except ET.ParseError:
            time.sleep(0.5)
            continue

        if not every:
            return list(elements_of(root))

        # of all the windows only the app's own, and of those the one in front
        for window in root.iter("window"):
            if window.get("active") == "true" and {node.get("package") for node in window.iter("node")} == {PKG}:
                return [element for node in window for element in elements_of(node)]

        time.sleep(0.5)

    print(f"the screen cannot be read: {said.decode('utf-8', 'replace').strip()}", flush=True)
    return []


def named(name, elements=None):
    """An element by its name; "Undo:*" finds the ones that begin so."""
    elements = screen() if elements is None else elements

    if name.endswith("*"):
        return next((e for e in elements if e.name.startswith(name[:-1])), None)

    return next((e for e in elements if e.name == name), None)


def wait(name, seconds=12):
    end = time.monotonic() + seconds

    while True:
        found = named(name)

        if found or time.monotonic() > end:
            return found


def swipe(x1, y1, x2, y2):
    touch("swipe", *map(str, (x1, y1, x2, y2, 300)))
    time.sleep(0.5)


def still(name):
    """An element once it has come to rest: a tap on a bar that still rolls only stops the bar."""
    found = named(name)

    for _ in range(6):
        if found is None:
            return None

        last, found = found, named(name)

        if found and found.box == last.box:
            break

    return found


def reach(name):
    """The edit bar scrolls sideways and the More menu upwards."""
    elements = screen()
    found = named(name, elements)

    if found:
        return found

    tool = next((e for e in elements if e.name.startswith(("Undo", "Draw tracks", "Text", "Shape", "Annotate",
                                                           "Rotate", "Board outline", "Fill zones", "Paste"))), None)

    if named("Finish editing", elements) and tool:
        y = tool.middle[1]

        right, left = WIDTH * 2 // 3, WIDTH // 5

        for a, b in [(right, left)] * 5 + [(left, right)] * 10:
            swipe(a, y, b, y)
            found = still(name)

            if found:
                return found
    elif elements:
        a, b, c, d = elements[len(elements) // 2].box

        for _ in range(4):
            swipe((a + c) // 2, HEIGHT * 7 // 10, (a + c) // 2, HEIGHT * 2 // 5)
            found = still(name)

            if found:
                return found

    return None


def press(element):
    touch("tap", *map(str, element.middle))
    time.sleep(0.4)


def tap(name, brings, title=None):
    """Taps, and waits for what has to come of it."""
    title = title or name
    element = reach(name)

    if element is None:
        note(f"{title} is not there", bad=True)
        return False

    # an edit is still being worked in
    end = time.monotonic() + 10

    while element and not element.enabled and time.monotonic() < end:
        time.sleep(0.5)
        element = named(name)

    if element is None or not element.enabled:
        note(f"{title} is off", bad=True)
        return False

    press(element)
    came = wait(brings) is not None
    again = None if came else named(name)

    if again and again.enabled:
        # a tool that never works is told apart from a tap that was lost
        lost = "lost-" + re.sub(r"[^A-Za-z0-9]+", "-", f"{section}-{title}")[:70]
        picture(lost)
        record(lost)
        press(again)

        if wait(brings):
            print(f"::warning title=Tap::{section}: {title}: the first tap was lost", flush=True)
            return True

    note(f"{title}: {'works' if came else 'does nothing'}", bad=not came)
    return came


def back(until):
    touch("keyevent", "BACK")
    gone = wait(until) is not None
    note(f"back to {until}: {'works' if gone else 'stays'}", bad=not gone)


def inside(step, names=WAYS_OUT):
    elements = screen()

    for name in names:
        if not named(name + "*", elements):
            note(f"{step}: {name} is not on the screen", bad=True)

    alive = adb("shell", "pidof", PKG).strip()

    if not alive:
        note(f"{step}: the app has ended", bad=True)


def start(title, *extras, until="Search"):
    global section
    section = title
    adb("shell", "am", "force-stop", PKG)

    if not sys.argv[2:]:
        for window in ("com.android.documentsui", "com.google.android.documentsui"):  # a folder window left open
            adb("shell", "am", "force-stop", window)

    try:
        adb("shell", "am", "start", "-W", "-n", ACT, *extras)
    except subprocess.TimeoutExpired:
        print("TAP am start does not come back", flush=True)  # it can miss the first picture; what counts is below
        adb("shell", "am", "start", "-n", ACT, *extras)

    if not wait(until, 40):
        note(f"{until} does not come", bad=True)


def sample(name, *more):
    return ["--es", "openSample", name, *more]


def menu(entry, brings):
    if tap("More", "Info", f"More for {entry}"):
        return tap(entry, brings)

    return False


# --- the screens

def start_screen():
    start("start", until="Open files")
    picture("start")

    if tap("New project", "Create"):
        tap("Cancel", "Open files", "cancel the new project")

    if tap("New part", "Empty footprint"):
        tap("Cancel", "Open files", "cancel the new part")

    if tap("Projects and locations", "Done"):
        if reach("Link a folder") is None:  # below what was opened lately
            note("no folder can be linked", bad=True)

        tap("Done", "Open files", "close the locations")

    if tap("Help", "Pinch"):
        tap("Close", "Open files", "close the help")

    if tap("Calculators", "Track width"):
        if tap("Track width", "Copper thickness", "a calculator"):
            picture("calculator")
            tap("Calculators", "Voltage regulator", "back to the calculators")

        tap("Close", "Open files", "close the calculators")

    tap("PIC programmer (2 layers)", "Search", "sample")
    tap("Start screen", "Open files")


def one_window():
    """A board that another app opens takes the place of the one that is there."""
    start("one window", *sample("pic_programmer"))
    adb("shell", "am", "start", "-W", "-a", "android.intent.action.VIEW", "-n", ACT, *sample("ecc83-pp"))

    if not wait("ecc83-pp", 20):
        note("the second board does not come", bad=True)

    found = re.search(r"Activities:\s+(\d+)", adb("shell", "dumpsys", "meminfo", PKG).decode("utf-8", "replace"))
    count = found.group(1) if found else "?"
    note(f"windows: {count}", bad=count != "1")


def bars():
    start("board", *sample("pic_programmer"))
    tap("Search", "Net", "search")
    tap("Close", "Layers", "close the search")
    tap("Layers", "All layers")
    tap("Close", "Search", "close the layers")

    for entry, brings in [("Info", "Board info"), ("Design check", "Run again"), ("Fabrication files", "Close"),
                          ("PDF output", "Close"), ("3D model (STEP)", "Close"), ("Impedance", "Board layer"),
                          ("Board setup", "Net classes"), ("Project in one file", "Save as one file")]:
        if menu(entry, brings):
            picture("menu-" + re.sub(r"\W+", "-", entry).strip("-"))
            out = named("Close") or named("Cancel") or named("Done")

            if out:
                press(out)
                gone = wait("Search") is not None and wait("More") is not None
                note(f"{entry} closes" if gone else f"{entry} stays", bad=not gone)
            else:
                back("More")
        else:  # what did not open or close must not stand in the way of the next ones
            start("board", *sample("pic_programmer"))

    if menu("Measure", "Close measurement"):
        inside("measure", ["Start screen", "More", "Close measurement"])
        tap("Close measurement", "Search")

    if menu("Full screen", "Exit full screen"):
        tap("Exit full screen", "Search")


def view_3d():
    start("3d", *sample("pic_programmer"))

    if not menu("3D view", "Close the 3D view"):
        return

    time.sleep(4)
    picture("3d")

    for name in ["View from bottom", "View from top", "View at an angle", "Fit"]:
        tap(name, "Close the 3D view")

    tap("Search", "Net", "search over 3d")
    tap("Close", "Layers", "close the search over 3d")
    tap("Layers", "All layers", "layers over 3d")
    tap("Close", "Search", "close the layers over 3d")
    inside("3d", ["Start screen", "More", "Close the 3D view"])
    tap("Close the 3D view", "Search")


def board_tools():
    start("board tools", *sample("pic_programmer", "--es", "demo", "edit"), until="Finish editing")
    inside("editing")
    picture("editing")

    # a long press tells the name of a tool and does not use it
    undo = named("Undo:*")

    if undo:
        x, y = map(str, undo.middle)
        touch("swipe", x, y, x, y, "900")
        picture("tool-name")
        used = named("Redo:*") is not None
        note(f"a long press {'uses the tool' if used else 'only tells its name'}", bad=used)

    tap("Undo:*", "Redo:*", "undo")
    tap("Redo:*", "Undo:*", "redo")

    if tap("Reference and value", "Cancel"):
        tap("Cancel", "Finish editing", "cancel the fields")

    # the bar has been scrolled to these: the card of the part tells what became of it
    tap("Flip to the other side", "Back (B)")
    time.sleep(1)
    tap("Delete:*", NO_SELECTION, "delete")
    time.sleep(1)

    for tool, stop in [("Draw tracks", "Stop drawing tracks"), ("Draw zone", "Stop drawing zone"),
                       ("Select several items", "Stop selecting several items")]:
        if tap(tool, stop):
            inside(tool)
            tap(stop, tool)

    if tap("Text", "Cancel"):
        tap("Cancel", "Finish editing", "cancel the text")

    if tap("Shape", "Rectangle") and tap("Rectangle", "Cancel"):
        inside("rectangle", WAYS_OUT + ["Cancel"])
        tap("Cancel", "Finish editing", "cancel the shape")

    if tap("Board outline", "Cancel"):
        tap("Cancel", "Finish editing", "cancel the outline")

    if tap("Add footprint", "Place"):
        picture("library")
        tap("Place", "REF**", "place a footprint")

    tap("Finish editing", "Edit")


def tune_length():
    """Meanders on a track: changed, applied, taken out again."""
    start("tune length", *sample("pic_programmer", "--es", "demo", "tune"), until="New length:*")
    picture("tune")
    inside("tune", ["Close", "Same length as…", "Side", "Apply"])

    if tap("Side", "Both sides"):
        tap("Right", "New length:*", "meanders on one side")

    if tap("Same length as…", "Net"):
        tap("Close", "Apply", "close the nets")

    tap("Apply", "Undo: Tune length*", "apply the meanders")
    time.sleep(2)
    picture("tune-applied")
    tap("Undo: Tune length*", "Redo: Tune length*", "undo the meanders")


def pairs():
    """Both tracks of a differential pair drawn at once, then the lengths of another one."""
    start("pair", *sample("usb-pair", "--es", "demo", "pair"), until="Stop drawing tracks")
    picture("pair")

    if tap("Pair width and gap", "From the net class"):
        tap("0.2 / 0.15 mm", "Pair width and gap", "choose a size")

    tap("Draw both tracks of a pair", "Track width", "one track again")

    for size, choice in [("Track width", "0.3 mm"), ("Via diameter and hole", "0.8 / 0.4 mm")]:
        if tap(size, "From the net class"):
            picture(size.split()[0].lower() + "-sizes")
            tap(choice, size, "choose " + choice)

    start("tune pair", *sample("usb-pair", "--es", "demo", "tunepair"), until="New length: 52.500 mm*")
    picture("tune-pair")

    if tap("Equal lengths", "Difference", "the shorter track only"):
        picture("tune-equal")
        tap("Apply", "Undo: Tune length*", "apply equal lengths")
        time.sleep(2)
        picture("tune-equal-applied")

    start("length limits", *sample("usb-pair"), "--es", "panel", "lengthrules", until="Length limits")
    picture("length-limits")

    if tap("Lanes", "Lengths now"):
        picture("length-limits-class")


def logo():
    """A picture on the board: the other side of its colours, then placed and undone."""
    start("picture", *sample("pic_programmer"), "--es", "panel", "picture", "--es", "partDemo", "logo", until="Picture on the board")

    if not wait("Choose from Photos"):
        return note("no picture sheet", bad=True)

    picture("picture")

    if tap("Place on the board", "Undo:*"):
        picture("picture-placed")

        if named("Picture on the board"):
            note("the sheet stays", bad=True)


def voltage_drop():
    """Calculated from the sheet; the map then stands on the board with its bar."""
    start("voltage drop", *sample("ecc83-pp"), "--es", "panel", "voltagedrop", "--es", "partDemo", "sheet",
          until="Current comes from")
    picture("voltage-drop")

    if tap("Calculate", "Largest drop:*"):
        picture("voltage-drop-map")
        tap("Current density", "≥*")
        picture("current-density-map")

        if tap("Change values", "Current comes from"):
            tap("Close", "Change values", "close the values")

        if tap("Close", "Search", "take the map off") and named("Change values"):
            note("the bar of the map stays", bad=True)


def type_text(text):
    touch("text", text)
    time.sleep(0.5)


def add_sheet(name):
    """A sub-sheet with a file of its own, placed with a finger."""
    if not (tap("Add", "Add sheet") and tap("Add sheet", "Tap where the sheet goes")):
        return False

    touch("tap", "500", "1000")

    if not wait("Sheet name"):
        note("a tap asks for no name", bad=True)
        return False

    type_text(name)
    return tap("Add", "Open sheet", "add the sheet")


def sheets_and_buses():
    start("sheet", *sample("pic_programmer_sch", "--es", "demo", "schedit"), until="Finish editing")

    if add_sheet("Amplifier"):
        picture("sheet")

        if tap("Rename", "Cancel"):
            type_text("2")
            tap("Save", "Undo: Rename sheet*", "save the new name")

        tap("Open sheet", "Parent sheet")
        inside("in the new sheet")
        picture("sheet-inside")
        tap("Parent sheet", "Finish editing")

    start("bus", *sample("pic_programmer_sch", "--es", "demo", "schbus"), until="Take nets out")
    picture("bus")

    if tap("Take nets out", "Select all"):
        tap("D7", "Add", "choose a net")
        tap("Add", "Undo: Take D7*", "take it out")
        picture("bus-out")

    if tap("Add", "Draw bus") and tap("Draw bus", "Draw where the bus goes"):
        tap("Close", "Finish editing", "stop the bus")


def page_settings():
    start("page", *sample("pic_programmer_sch", "--es", "demo", "page"), until="Title block")
    inside("page settings", ["Close", "Apply"])

    if tap("Portrait", "Portrait", "turn the page"):
        picture("page")
        tap("Apply", "Undo: Page settings*", "apply the page")
        picture("page-applied")


FOLDER = "/sdcard/Documents/sheettest"


def project_folder():
    """A sheet that is added in a project folder gets its file there, with the root that names it."""
    adb("shell", "rm", "-rf", FOLDER)
    adb("shell", "mkdir", "-p", FOLDER)
    samples = pathlib.Path(__file__).resolve().parents[2] / "samples"

    for name in ("pic_programmer.kicad_sch", "pic_sockets.kicad_sch"):
        adb("push", str(samples / name), f"{FOLDER}/{name}")

    before = adb("shell", "cat", f"{FOLDER}/pic_sockets.kicad_sch")
    start("folder", until="Open files")
    press(reach("Open the project folder"))
    time.sleep(4)

    # the system's own window, which cannot always be read: then the place on the emulator's screen
    for step, name, x, y in [("documents", "Documents", 0.27, 0.507), ("folder", "sheettest", 0.27, 0.262),
                             ("use", "Use this folder", 0.5, 0.921), ("allow", "Allow", 0.82, 0.565)]:
        picture(f"folder-{step}")
        seen = screen()
        found = next((e for e in seen if e.name.lower() == name.lower()), None)
        print(f"TAP folder: {name}: {'read' if found else 'by its place'} ({len(seen)} names)", flush=True)

        if found:
            press(found)
        else:
            touch("tap", str(int(x * WIDTH)), str(int(y * HEIGHT)))

        time.sleep(2)

    if not wait("Edit", 20):
        note("the folder does not open", bad=True)
        return

    tap("Edit", "Finish editing")

    if not add_sheet("Power"):
        picture("folder-stops")
        return

    if tap("Save (unsaved changes)", "Save as…", "the save menu"):
        press(named("Save"))
        note("saved in place", bad=not wait("Saved:*", 15))

    time.sleep(2)
    picture("folder-saved")
    files = adb("shell", "ls", FOLDER).decode().split()
    note(f"files: {' '.join(files)}", bad="Power.kicad_sch" not in files)
    root = adb("shell", "cat", f"{FOLDER}/pic_programmer.kicad_sch").decode("utf-8", "replace")
    note("the root names the new file", bad='"Power.kicad_sch"' not in root)
    new = adb("shell", "cat", f"{FOLDER}/Power.kicad_sch").decode("utf-8", "replace")
    note("the new file is a schematic", bad=not new.startswith("(kicad_sch"))
    note("the other sheet is as it was", bad=adb("shell", "cat", f"{FOLDER}/pic_sockets.kicad_sch") != before)

    # the folder has no board yet: it is made from the schematic, and gets its file there as well
    menu("Update PCB from schematic", "Copper layers")

    if not tap("Continue", "Changes to make:*"):
        return

    if not tap("Update PCB", "Undo: Update PCB*", "put the parts on the board"):
        return

    time.sleep(2)
    picture("folder-board")

    if tap("Save (unsaved changes)", "Save as…", "the save menu"):
        press(named("Save"))
        note("the board is saved in place", bad=not wait("Saved: pic_programmer.kicad_pcb", 15))

    time.sleep(2)
    files = adb("shell", "ls", FOLDER).decode().split()
    board = adb("shell", "cat", f"{FOLDER}/pic_programmer.kicad_pcb").decode("utf-8", "replace")
    parts = board.count("(footprint ")
    note(f"files: {' '.join(files)}; {parts} parts on the board", bad=not board.startswith("(kicad_pcb") or parts < 20)


def search(field, text):
    """Types into a search field; the keyboard may not push the buttons of the window off the screen."""
    press(wait(field))
    time.sleep(1)
    type_text(text)
    time.sleep(2)
    cancel = named("Cancel")
    top = cancel.box[1] if cancel else 0
    note(f"{field}: the buttons stay {'on the screen' if top > 0.045 * HEIGHT else 'UNDER THE STATUS BAR'} ({top})",
         bad=top <= 0.045 * HEIGHT)


def new_project():
    """From nothing to a board with its parts, the way of someone who never had a project."""
    start("new project", until="Open files")

    if not tap("New project", "Project name"):
        return

    press(named("Project name"))
    type_text("Lamp")

    if not tap("Create", "The schematic is empty"):
        return

    inside("empty schematic")
    picture("new-schematic")

    for part in ("D1", "D2"):
        if part == "D1":
            tap("Add symbol", "Search symbols")
            search("Search symbols", "LED")
        else:  # what was looked for is still there
            tap("Add", "Add symbol")
            tap("Add symbol", "Place", "a second symbol")

        if not tap("Place", f"Undo: Add {part}*", f"place {part}"):
            return

        picture(f"new-{part}")
        tap("Choose footprint", "Choose from library")
        tap("Choose from library", "Choose")

        if part == "D1":
            search("Search footprints", "LED_D5.0mm")

        tap("Choose", "Apply", "take the footprint")
        tap("Apply", "Undo:*", "apply the footprint")

        if wait("Choose footprint", 1):
            note(f"{part} still has no footprint", bad=True)

    wire_between()
    menu("Update PCB from schematic", "Copper layers")
    picture("new-board-start")

    if not tap("Continue", "Changes to make:*"):
        return

    picture("new-changes")
    lines = [e.name for e in screen()]
    joined = any("Net-(D1-K)" in line for line in lines)
    note(f"the two parts are joined: {joined}", bad=not joined)

    if tap("Update PCB", "Undo: Update PCB*", "put the parts on the board"):
        time.sleep(1)
        picture("new-board")
        inside("new board")
        menu("Fabrication files", "Close")
        picture("new-fabrication")


def symbol_lines():
    """Where long level lines in the colour of symbols are on the screen, a LED with its two pins being one:
    left end, right end, height."""
    raw = adb("exec-out", "screencap")
    width, height = struct.unpack("<II", raw[:8])
    data = raw[len(raw) - width * height * 4:]
    found = []

    for y in range(height // 8, height * 9 // 10, 2):
        row = data[y * width * 4:(y + 1) * width * 4]
        marks = "".join("#" if r in range(100, 160) and g < 30 and b < 30 else "." for r, g, b in
                        zip(row[0::4], row[1::4], row[2::4]))

        for run in re.finditer(r"#{%d,}" % (width // 5), marks):
            if not found or y - found[-1][2] > 20:
                found.append((run.start(), run.end(), y))

    return found


def wire_between():
    """Joins the left pins of the two parts, which lie one below the other."""
    tap("Close", "Finish editing", "close the card")
    touch("swipe", *map(str, (WIDTH // 2, HEIGHT * 2 // 5, WIDTH // 2, HEIGHT * 7 // 10, 600)))
    time.sleep(1)
    lines = symbol_lines()

    if len(lines) != 2:
        note(f"two parts have to be there: {lines}", bad=True)
        return

    if not tap("Draw wire", "Draw wire"):
        return

    (x, _, y1), (_, _, y2) = lines
    touch("swipe", *map(str, (x + 2, y1, x + 2, y2, 900)))
    drawn = wait("Undo: Add wire*") is not None
    note(f"a wire from pin to pin: {'works' if drawn else 'does nothing'}", bad=not drawn)
    picture("new-wire")
    tap("Draw wire", "Draw wire", "stop the wire")


def schematic_tools():
    start("schematic tools", *sample("pic_programmer_sch", "--es", "demo", "schedit"), until="Finish editing")
    inside("editing")
    tap("Undo:*", "Redo:*", "undo")
    tap("Redo:*", "Undo:*", "redo")

    if tap("Add", "Add symbol") and tap("Add symbol", "Place"):
        picture("symbols")
        tap("Place", "Undo:*", "place a symbol")

    if tap("Add", "Add label") and tap("Add label", "Tap where the label goes"):
        inside("add label")
        tap("Close", "Finish editing", "stop the label")

    if tap("Annotate", "Numbering order"):
        tap("Cancel", "Finish editing", "cancel the numbers")

    tap("Finish editing", "Edit")
    menu("Electrical Rules Check", "Run again")
    back("More")
    menu("Bill of materials", "Equal parts on one line")
    back("More")
    tap("More", "Info", "More for Board")
    tap("Board", "Search", "to the board")


def parts():
    for entry, tool in [("Empty footprint", "Pad"), ("Empty symbol", "Pin")]:
        start(entry.lower(), until="Open files")
        tap("New part", entry)

        if not tap(entry, tool):
            continue

        picture(entry.replace(" ", "-").lower())
        inside(entry, ["Close", "Save", "Undo"])
        tap(tool, tool)
        touch("tap", "400", "700")
        time.sleep(1)
        undo = named("Undo")
        drawn = undo is not None and undo.enabled
        note(f"{tool}: {'drawn' if drawn else 'draws nothing'}", bad=not drawn)
        tap("Close", "Continue without saving", "leave")
        tap("Continue without saving", "Open files")


def fresh():
    adb("shell", "pm", "clear", PKG)
    time.sleep(5)  # Android goes on removing the app's task: an app started meanwhile is ended with it
    adb("shell", "cmd", "locale", "set-app-locales", PKG, "--user", "current", "--locales", "en")


def recovery():
    """Ended with unsaved work: it is offered, comes back, and is gone once it is deleted."""
    fresh()  # the parts before this one were ended with unsaved work too
    start("recovery", *sample("pic_programmer", "--es", "demo", "edit"), until="Finish editing")
    time.sleep(4)
    adb("shell", "input", "keyevent", "HOME")
    time.sleep(2)
    adb("shell", "am", "kill", PKG)
    time.sleep(1)
    start("recovery", until="Unsaved work")
    tap("Restore", "Save (unsaved changes)")
    adb("shell", "input", "keyevent", "HOME")
    time.sleep(2)
    adb("shell", "am", "kill", PKG)
    time.sleep(1)
    start("recovery", until="Unsaved work")

    offers = len([e for e in screen() if e.name == "Restore"])
    note(f"{offers} offered", bad=offers != 1)

    if tap("Delete", "Cancel", "delete the unsaved work"):
        questions = [e for e in screen() if e.name == "Delete"]
        press(questions[-1])
        time.sleep(2)
        gone = named("Unsaved work") is None
        note("deleted" if gone else "still offered", bad=not gone)


def main():
    OUT.mkdir(parents=True, exist_ok=True)

    if sys.argv[2:]:
        adb("shell", "cmd", "locale", "set-app-locales", PKG, "--user", "current", "--locales", "en")
    else:
        # Android explains full screen once, in a window of its own that lies before the app's
        adb("shell", "settings", "put", "secure", "immersive_mode_confirmations", "confirmed")
        fresh()

    for part in (start_screen, one_window, bars, view_3d, board_tools, tune_length, pairs, logo, voltage_drop, schematic_tools,
                 sheets_and_buses, page_settings, project_folder, parts, new_project, recovery):
        if sys.argv[2:] and part.__name__ not in sys.argv[2:]:
            continue

        try:
            part()
        except Exception as error:  # the other parts still have something to say
            note(f"{part.__name__}: {error!r}", bad=True)

    crash = adb("logcat", "-d", "-b", "crash").decode("utf-8", "replace")

    if sys.argv[2:]:  # what other apps of the telephone crashed with is nobody's business
        crash = "\n".join(line for line in crash.splitlines() if PKG in line)

    if PKG in crash:
        (OUT / "crash.txt").write_text(crash, encoding="utf-8")
        note("the app crashed, see crash.txt", bad=True)

    print(f"TAP {len(failures)} failures")
    (OUT / "taps.txt").write_text("\n".join(failures) or "every tap works", encoding="utf-8")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
