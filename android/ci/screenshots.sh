#!/usr/bin/env bash
# Netloom - PCB design for Android
# Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

set -euo pipefail

PKG="io.github.hitaf001.netloom"
ACT="$PKG/.MainActivity"
OUT_DIR="${1:-shots}"
SETTLE_SECONDS="${SCREENSHOT_WAIT:-5}"

mkdir -p "$OUT_DIR"

shot_failed=0

shoot() {
    local name="$1"
    shift
    echo "Capturing $name"
    adb shell am force-stop "$PKG" || true
    if ! adb shell am start -W -n "$ACT" "$@"; then
        echo "::error title=Screenshot launch::am start failed for $name"
        shot_failed=1
        return 0
    fi
    sleep "$SETTLE_SECONDS"
    if ! adb exec-out screencap -p > "$OUT_DIR/$name.png" || [ ! -s "$OUT_DIR/$name.png" ]; then
        echo "::error title=Screenshot capture::screencap failed for $name"
        shot_failed=1
    fi
}

shoot_set() {
    local prefix="$1"
    adb shell pm clear "$PKG" || true
    adb shell cmd locale set-app-locales "$PKG" --user current --locales en || true
    shoot "${prefix}01-welcome"
    shoot "${prefix}02-pic-front" --es openSample pic_programmer
    shoot "${prefix}03-pic-back" --es openSample pic_programmer --ez flip true
    shoot "${prefix}04-ecc83-layers" --es openSample ecc83-pp --es panel layers
    shoot "${prefix}05-pic-info" --es openSample pic_programmer --es panel info
    shoot "${prefix}06-select-footprint" --es openSample pic_programmer --es demo select
    shoot "${prefix}07-net-highlight" --es openSample pic_programmer --es demo net
    shoot "${prefix}08-measure" --es openSample pic_programmer --es demo measure
    shoot "${prefix}09-labels" --es openSample pic_programmer --es demo labels
    shoot "${prefix}10-search" --es openSample pic_programmer --es panel search
    shoot "${prefix}11-schematic" --es openSample pic_programmer_sch
    shoot "${prefix}12-schematic-net" --es openSample pic_programmer_sch --es demo net
    shoot "${prefix}13-schematic-select" --es openSample pic_programmer_sch --es demo select
    shoot "${prefix}14-schematic-sheet" --es openSample pic_programmer_sch --es demo sheet

    adb shell cmd locale set-app-locales "$PKG" --user current --locales tr
    shoot "${prefix}15-turkish-help" --es openSample pic_programmer --es panel help
    adb shell cmd locale set-app-locales "$PKG" --user current --locales en

    shoot "${prefix}16-edit" --es openSample pic_programmer --es demo edit
    shoot "${prefix}17-edit-fields" --es openSample pic_programmer --es demo edit --es panel fields
    shoot "${prefix}18-route" --es openSample pic_programmer --es demo route
    shoot "${prefix}20-drc" --es openSample pic_programmer --es demo drc
    shoot "${prefix}21-fab" --es openSample pic_programmer --es demo fab
    shoot "${prefix}22-gerber" --es openSample pic_programmer --es demo gerber
    shoot "${prefix}24-schematic-edit" --es openSample pic_programmer_sch --es demo schedit
    shoot "${prefix}25-pcb-update" --es openSample pic_programmer --es demo pcbupdate
    shoot "${prefix}27-new-project-form" --es panel newproject
    shoot "${prefix}28-new-board-placed" --es demo newboard
    shoot "${prefix}94-new-project" --es demo newproject
    shoot "${prefix}29-library" --es openSample pic_programmer --es panel library
    shoot "${prefix}31-new-part" --es panel newpart
    shoot "${prefix}32-locations" --es panel locations --ez demoLocation true
    shoot "${prefix}34-impedance" --es openSample pic_programmer --es panel impedance
    shoot "${prefix}35-impedance-coated" --es openSample pic_programmer --es panel impedance --es impedanceLine coated_microstrip
    shoot "${prefix}36-net-class-impedance" --es openSample pic_programmer --es panel impedance --es impedanceTarget "'50 90 0.15'"
    shoot "${prefix}37-stackup-editor" --es openSample pic_programmer --es panel impedance --ez stackupEditor true
    shoot "${prefix}40-gerber-layers" --es openSample pic_programmer --es demo gerber --es panel layers
    shoot "${prefix}41-schematic-info" --es openSample pic_programmer_sch --es panel info
    shoot "${prefix}42-schematic-search" --es openSample pic_programmer_sch --es panel search
    shoot "${prefix}43-location-projects" --es panel location --ez demoLocation true
    shoot "${prefix}45-welcome-recent" --ez demoLocation true
    shoot "${prefix}46-impedance-cpwg" --es openSample pic_programmer --es panel impedance --es impedanceLine grounded_coplanar
    shoot "${prefix}47-symbol-library" --es openSample pic_programmer_sch --es demo symbols
    shoot "${prefix}48-symbol-placed" --es openSample pic_programmer_sch --es demo placesymbol
    shoot "${prefix}49-symbol-footprint" --es openSample pic_programmer_sch --es demo symbolfields
    shoot "${prefix}52-schematic-wire" --es openSample pic_programmer_sch --es demo schwire
    shoot "${prefix}53-schematic-label" --es openSample pic_programmer_sch --es demo schlabel
    shoot "${prefix}54-annotate" --es openSample pic_programmer_sch --es demo annotate
    shoot "${prefix}55-erc" --es openSample pic_programmer_sch --es demo erc
    shoot "${prefix}56-multi-select" --es openSample pic_programmer --es demo multiselect
    shoot "${prefix}57-cross-probe" --es openSample pic_programmer --es demo crossprobe
    shoot "${prefix}58-select-3d" --es openSample pic_programmer --es demo select3d
    shoot "${prefix}59-schematic-paste" --es openSample pic_programmer_sch --es demo schpaste
    shoot "${prefix}60-text-properties" --es openSample pic_programmer --es demo textprops
    shoot "${prefix}61-draw-shape" --es openSample pic_programmer --es demo drawshape
    shoot "${prefix}62-board-setup" --es openSample pic_programmer --es demo boardsetup
    shoot "${prefix}63-net-classes" --es openSample pic_programmer --es demo netclasses
    shoot "${prefix}64-pdf-schematic" --es openSample pic_programmer_sch --es demo pdf
    shoot "${prefix}78-bom" --es openSample pic_programmer_sch --es demo bom
    shoot "${prefix}79-tune-length" --es openSample pic_programmer --es demo tune
    shoot "${prefix}81-add-sheet" --es openSample pic_programmer_sch --es demo schsheet
    shoot "${prefix}82-bus" --es openSample pic_programmer_sch --es demo schbus
    shoot "${prefix}84-page-settings" --es openSample pic_programmer_sch --es demo page
    shoot "${prefix}85-calculator-track" --es openSample pic_programmer --es panel calculators --es partDemo track
    shoot "${prefix}86-calculators" --es panel calculators
    shoot "${prefix}89-picture" --es openSample pic_programmer --es panel picture --es partDemo logo
    shoot "${prefix}91-voltage-drop" --es openSample ecc83-pp --es panel voltagedrop --es partDemo sheet
    shoot "${prefix}92-voltage-drop-map" --es openSample ecc83-pp --es panel voltagedrop --es partDemo map
    shoot "${prefix}65-pdf-film" --es openSample pic_programmer --es demo pdfhome
    shoot "${prefix}66-step" --es openSample pic_programmer --es demo step
    shoot "${prefix}67-footprint-editor" --es footprint Package_DIP:DIP-8_W7.62mm --es partDemo select
    shoot "${prefix}68-footprint-draw" --es footprint Package_DIP:DIP-8_W7.62mm --es partDemo draw
    shoot "${prefix}69-footprint-check" --es footprint Package_DIP:DIP-8_W7.62mm --es partDemo check
    shoot "${prefix}70-symbol-editor" --es symbol Amplifier_Operational:LM358 --es partDemo select
    # the calculation takes a while on the runner
    SETTLE_SECONDS=40 shoot "${prefix}71-antenna" --es openSample pic_programmer --es panel antenna --es partDemo run
}

adb logcat -c || true
adb shell settings put system accelerometer_rotation 0 || true
adb shell settings put system user_rotation 0 || true

# Phone set (default 1080x2400)
adb shell wm size reset || true
adb shell wm density reset || true
sleep 1
shoot_set p

# Tablet set (2560x1600 @ 320 dpi)
adb shell wm size 2560x1600
adb shell wm density 320
sleep 2
shoot_set t

# German edit shot on tablet
adb shell cmd locale set-app-locales "$PKG" --user current --locales de
shoot "t19-german-edit" --es openSample pic_programmer --es demo edit
adb shell cmd locale set-app-locales "$PKG" --user current --locales en

# Japanese selection shot on tablet
adb shell cmd locale set-app-locales "$PKG" --user current --locales ja
shoot "t39-japanese" --es openSample pic_programmer --es demo select
adb shell cmd locale set-app-locales "$PKG" --user current --locales en

# Turkish shots on tablet
adb shell cmd locale set-app-locales "$PKG" --user current --locales tr
shoot "t23-turkish-drc" --es openSample pic_programmer --es demo drc
shoot "t26-turkish-pcb-update" --es openSample pic_programmer --es demo pcbupdate
shoot "t30-turkish-library" --es openSample pic_programmer --es panel library
shoot "t33-turkish-new-part" --es panel newpart
shoot "t38-turkish-stackup-editor" --es openSample pic_programmer --es panel impedance --ez stackupEditor true
shoot "t44-turkish-locations" --es panel location --ez demoLocation true
shoot "t88-turkish-regulator" --es panel calculators --es partDemo regulator
adb shell cmd locale set-app-locales "$PKG" --user current --locales en

adb shell am force-stop "$PKG" || true
adb shell wm size reset || true
adb shell wm density reset || true
sleep 1

if ! bash "$(dirname "$0")/save-check.sh" "$OUT_DIR"; then
    shot_failed=1
fi

adb logcat -d -v threadtime > "$OUT_DIR/logcat-full.tmp" 2>&1 || true
grep -E 'AndroidRuntime|io\.github\.hitaf001\.netloom|itaf001\.netloom|Netloom|Fatal signal|[[:space:]]F[[:space:]]+DEBUG[[:space:]]*:' \
    "$OUT_DIR/logcat-full.tmp" > "$OUT_DIR/logcat.txt" || true
rm -f "$OUT_DIR/logcat-full.tmp"

ls -la "$OUT_DIR"

crashed=0
if awk -v pkg="$PKG" '/FATAL EXCEPTION/{n=3} n>0{n--; if(index($0, pkg)) found=1} END{exit !found}' "$OUT_DIR/logcat.txt"; then
    summary=$(awk '/FATAL EXCEPTION/{c=5} c>0 && n<5{n++; gsub(/\r/, ""); s = s (s ? " | " : "") $0; c--} END{gsub(/%/, "%25", s); print s}' "$OUT_DIR/logcat.txt")
    echo "::error title=App crash (FATAL EXCEPTION)::${summary}"
    crashed=1
fi

if grep -iE 'Fatal signal.*netloom|>>> io\.github\.hitaf001\.netloom <<<' "$OUT_DIR/logcat.txt" >/dev/null; then
    summary=$(awk 'tolower($0) ~ /fatal signal.*netloom|>>> io\.github\.hitaf001\.netloom <<</ && n<4{n++; gsub(/\r/, ""); s = s (s ? " | " : "") $0} END{gsub(/%/, "%25", s); print s}' "$OUT_DIR/logcat.txt")
    echo "::error title=Native crash (Fatal signal)::${summary}"
    crashed=1
fi

if [ "$crashed" -ne 0 ] || [ "$shot_failed" -ne 0 ]; then
    exit 1
fi
