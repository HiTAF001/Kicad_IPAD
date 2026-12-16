#!/usr/bin/env bash
# Netloom - PCB design for Android
# Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

set -euo pipefail

OUT_DIR="${1:-shots}"
PKG="io.github.hitaf001.netloom"
ACT="$PKG/.MainActivity"
REPORT="$OUT_DIR/save-check.txt"
TIMEOUT_SECONDS="${SAVE_CHECK_TIMEOUT:-90}"

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SAMPLES="$REPO_ROOT/samples"
BUILD_HOST="$REPO_ROOT/build-host"
WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

mkdir -p "$OUT_DIR"
: > "$REPORT"

failed=0
case5_failed=0

log() {
    printf '%s\n' "$*" | tee -a "$REPORT"
}

record_pass() {
    log "PASS: $*"
}

record_fail() {
    log "FAIL: $*"
    echo "::error title=Save check::$*"
    failed=1
}

printf 'Netloom save check unrelated file\n' > "$WORK_DIR/expected_notes.txt"
EXPECTED_LISTING="$(printf '%s\n' \
    notes.txt \
    pic_programmer.kicad_pcb \
    pic_programmer.kicad_sch \
    pic_sockets.kicad_sch)"

log "Building host kpcli in $BUILD_HOST"
if ! cmake -S "$REPO_ROOT" -B "$BUILD_HOST" -DCMAKE_BUILD_TYPE=Release >> "$REPORT" 2>&1 ||
   ! cmake --build "$BUILD_HOST" --target kpcli -j >> "$REPORT" 2>&1; then
    record_fail "Host kpcli build failed"
    exit 1
fi

KPCLI="$BUILD_HOST/kpcli"
if [ ! -x "$KPCLI" ]; then
    record_fail "Host kpcli binary not found at $KPCLI"
    exit 1
fi

run_case() {
    local case_name="$1"
    local result=""
    local line=""

    adb shell am force-stop "$PKG" || true
    adb shell run-as "$PKG" rm -f files/save_check_result.txt || true

    if ! adb shell am start -W -n "$ACT" --es saveCheck "$case_name" >> "$REPORT" 2>&1; then
        record_fail "$case_name: am start failed"
        return 1
    fi

    for ((t = 0; t < TIMEOUT_SECONDS; t++)); do
        line="$(adb exec-out run-as "$PKG" cat files/save_check_result.txt 2>/dev/null || true)"
        line="${line%%$'\n'*}"
        line="${line%$'\r'}"
        if [ "$line" = "done" ] || [[ "$line" == error:* ]]; then
            result="$line"
            break
        fi
        sleep 1
    done

    if [ "$result" != "done" ]; then
        record_fail "$case_name: app returned '${result:-timeout}'"
        return 1
    fi
    return 0
}

pull_and_check_folder() {
    local case_name="$1"
    local dst_dir="$2"
    local skip_file="$3"
    local listing=""

    mkdir -p "$dst_dir"
    listing="$(adb shell run-as "$PKG" ls -A files/save_check_docs | tr -d '\r' | LC_ALL=C sort)"
    if [ "$listing" != "$EXPECTED_LISTING" ]; then
        case5_failed=1
        record_fail "$case_name (case 5): folder contents changed (got: $(printf '%s' "$listing" | tr '\n' ','))"
        return 1
    fi

    for f in notes.txt pic_programmer.kicad_pcb pic_programmer.kicad_sch pic_sockets.kicad_sch; do
        adb exec-out run-as "$PKG" cat "files/save_check_docs/$f" > "$dst_dir/$f"
    done

    if ! cmp -s "$dst_dir/notes.txt" "$WORK_DIR/expected_notes.txt"; then
        case5_failed=1
        record_fail "$case_name (case 5): unrelated notes.txt was modified"
        return 1
    fi

    for f in pic_programmer.kicad_pcb pic_programmer.kicad_sch pic_sockets.kicad_sch; do
        if [ "$f" = "$skip_file" ]; then
            continue
        fi
        if ! cmp -s "$dst_dir/$f" "$SAMPLES/$f"; then
            case5_failed=1
            record_fail "$case_name (case 5): sibling file $f was modified"
            return 1
        fi
    done

    return 0
}

# Case 1: board move, rotate, field -> byte-for-byte identical to kpcli edit
log "=== Case 1: board move, rotate, field ==="
if run_case board_edit && pull_and_check_folder board_edit "$WORK_DIR/case1" pic_programmer.kicad_pcb; then
    "$KPCLI" edit "$SAMPLES/pic_programmer.kicad_pcb" "$WORK_DIR/exp_case1.kicad_pcb" \
        move C1 2.54 -1.27 rotate C2 90 field C1 Value 470uF >> "$REPORT" 2>&1
    if cmp -s "$WORK_DIR/case1/pic_programmer.kicad_pcb" "$WORK_DIR/exp_case1.kicad_pcb"; then
        record_pass "case 1 (board move, rotate, field) matches kpcli byte for byte"
    else
        record_fail "case 1 (board move, rotate, field) differs from kpcli"
    fi
fi

# Case 1b: board move, rotate, field, add track (newUuid in core/src/edit.cpp is unseeded; verify
# exact byte-for-byte match on every byte outside the single added segment's random v4 UUID)
log "=== Case 1b: board move, rotate, field, add track ==="
if run_case board_track && pull_and_check_folder board_track "$WORK_DIR/case1b" pic_programmer.kicad_pcb; then
    "$KPCLI" edit "$SAMPLES/pic_programmer.kicad_pcb" "$WORK_DIR/exp_case1b.kicad_pcb" \
        move C1 2.54 -1.27 rotate C2 90 field C1 Value 470uF route F.Cu 0.25 2 10 10 20 10 >> "$REPORT" 2>&1
    if ! "$KPCLI" check "$WORK_DIR/case1b/pic_programmer.kicad_pcb" >> "$REPORT" 2>&1; then
        record_fail "case 1b (board add track): kpcli check failed"
    elif [ -f "$WORK_DIR/case1/pic_programmer.kicad_pcb" ] && cmp -s "$WORK_DIR/case1b/pic_programmer.kicad_pcb" "$WORK_DIR/case1/pic_programmer.kicad_pcb"; then
        record_fail "case 1b (board add track): track was not added"
    elif python3 - "$WORK_DIR/case1b/pic_programmer.kicad_pcb" "$WORK_DIR/exp_case1b.kicad_pcb" <<'PY'
import re
import sys

actual = open(sys.argv[1], "rb").read()
expected = open(sys.argv[2], "rb").read()
if len(actual) != len(expected):
    sys.stderr.write(f"length differs: actual={len(actual)} expected={len(expected)}\n")
    sys.exit(1)

diffs = [i for i in range(len(actual)) if actual[i] != expected[i]]
if not diffs:
    sys.exit(0)

# Only the single newly added track's (uuid "<v4-uuid>") may differ.
pat = re.compile(rb'\(uuid "[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}"\)')
a_matches = list(pat.finditer(actual))
e_matches = list(pat.finditer(expected))
if len(a_matches) != len(e_matches):
    sys.stderr.write("uuid count differs\n")
    sys.exit(1)

diff_spans = []
for am, em in zip(a_matches, e_matches):
    if am.span() != em.span():
        sys.stderr.write("uuid spans misaligned\n")
        sys.exit(1)
    if am.group(0) != em.group(0):
        diff_spans.append(am.span())

if len(diff_spans) != 1:
    sys.stderr.write(f"expected exactly 1 differing uuid, found {len(diff_spans)}\n")
    sys.exit(1)

lo, hi = diff_spans[0]
if any(i < lo or i >= hi for i in diffs):
    sys.stderr.write("bytes differ outside the single added track uuid\n")
    sys.exit(1)
PY
    then
        record_pass "case 1b (board add track) matches kpcli on every byte except the added track UUID"
    else
        record_fail "case 1b (board add track) differs from kpcli outside the added track UUID"
    fi
fi

# Case 2: board delete footprint -> shorter file, byte-for-byte identical to kpcli edit delete
log "=== Case 2: board delete footprint ==="
if run_case board_delete && pull_and_check_folder board_delete "$WORK_DIR/case2" pic_programmer.kicad_pcb; then
    "$KPCLI" edit "$SAMPLES/pic_programmer.kicad_pcb" "$WORK_DIR/exp_case2.kicad_pcb" \
        delete P101 >> "$REPORT" 2>&1
    orig_size="$(wc -c < "$SAMPLES/pic_programmer.kicad_pcb")"
    orig_size="${orig_size//[[:space:]]/}"
    del_size="$(wc -c < "$WORK_DIR/case2/pic_programmer.kicad_pcb")"
    del_size="${del_size//[[:space:]]/}"
    if [ "$del_size" -ge "$orig_size" ]; then
        record_fail "case 2 (board delete): expected shorter file (orig=$orig_size new=$del_size)"
    elif cmp -s "$WORK_DIR/case2/pic_programmer.kicad_pcb" "$WORK_DIR/exp_case2.kicad_pcb"; then
        record_pass "case 2 (board delete) shorter ($del_size < $orig_size) and matches kpcli byte for byte"
    else
        record_fail "case 2 (board delete) differs from kpcli"
    fi
fi

# Case 3: schematic drag symbol with wires + field -> byte-for-byte identical to kpcli schedit;
# unedited sheet (pic_sockets.kicad_sch) is byte-for-byte original
log "=== Case 3: schematic drag symbol with wires and change field ==="
if run_case sch_edit && pull_and_check_folder sch_edit "$WORK_DIR/case3" pic_programmer.kicad_sch; then
    mkdir -p "$WORK_DIR/exp_case3"
    "$KPCLI" schedit "$SAMPLES/pic_programmer.kicad_sch" "$WORK_DIR/exp_case3" \
        drag R18 2.54 0 field R3 Value 22K >> "$REPORT" 2>&1
    if cmp -s "$WORK_DIR/case3/pic_programmer.kicad_sch" "$SAMPLES/pic_programmer.kicad_sch"; then
        record_fail "case 3 (schematic edit): root sheet was not modified"
    elif ! cmp -s "$WORK_DIR/case3/pic_programmer.kicad_sch" "$WORK_DIR/exp_case3/pic_programmer.kicad_sch"; then
        record_fail "case 3 (schematic edit): root sheet differs from kpcli schedit"
    elif ! cmp -s "$WORK_DIR/case3/pic_sockets.kicad_sch" "$SAMPLES/pic_sockets.kicad_sch"; then
        record_fail "case 3 (schematic edit): unedited sheet pic_sockets.kicad_sch changed"
    else
        record_pass "case 3 (schematic edit) matches kpcli schedit byte for byte; unedited sheet unchanged"
    fi
fi

# Case 4: edit, undo everything, edit again, undo again, save == original
log "=== Case 4: edit, undo all, edit again, undo again, save ==="
if run_case undo_roundtrip && pull_and_check_folder undo_roundtrip "$WORK_DIR/case4" ""; then
    if cmp -s "$WORK_DIR/case4/pic_programmer.kicad_pcb" "$SAMPLES/pic_programmer.kicad_pcb"; then
        record_pass "case 4 (undo roundtrip) matches original byte for byte"
    else
        record_fail "case 4 (undo roundtrip) differs from original"
    fi
fi

# Case 6: provider fails after 1000 bytes -> file restored to original, document still modified
log "=== Case 6: provider fails after 1000 bytes ==="
if run_case fail_restore && pull_and_check_folder fail_restore "$WORK_DIR/case6" ""; then
    if cmp -s "$WORK_DIR/case6/pic_programmer.kicad_pcb" "$SAMPLES/pic_programmer.kicad_pcb"; then
        record_pass "case 6 (write failure after 1000 bytes) restored original bytes and kept document modified"
    else
        record_fail "case 6 (write failure after 1000 bytes) did not restore original bytes"
    fi
fi

# Case 6b: saving again after the failure works at once -> board move == kpcli
log "=== Case 6b: failed save, then a second save ==="
if run_case fail_then_save && pull_and_check_folder fail_then_save "$WORK_DIR/case6b" pic_programmer.kicad_pcb; then
    "$KPCLI" edit "$SAMPLES/pic_programmer.kicad_pcb" "$WORK_DIR/exp_case6b.kicad_pcb" \
        move C1 2.54 -1.27 >> "$REPORT" 2>&1
    if cmp -s "$WORK_DIR/case6b/pic_programmer.kicad_pcb" "$WORK_DIR/exp_case6b.kicad_pcb"; then
        record_pass "case 6b (second save after a failure) matches kpcli byte for byte"
    else
        record_fail "case 6b (second save after a failure) differs from kpcli"
    fi
fi

# Case 5 summary: every case above verified exact 4-file directory listing and untouched sibling files
if [ "$case5_failed" -eq 0 ]; then
    record_pass "case 5 (folder integrity) verified across all cases"
fi

# Case 7: negative check. 7a needs no app output: the comparison itself must see another move distance.
# 7b: what the app saved must differ from that other distance too; any case with C1 moved will do.
log "=== Case 7: negative check (different distance must differ) ==="
for dx in 2.54 5.08; do
    "$KPCLI" edit "$SAMPLES/pic_programmer.kicad_pcb" "$WORK_DIR/move_$dx.kicad_pcb" \
        move C1 "$dx" -1.27 >> "$REPORT" 2>&1
    "$KPCLI" edit "$SAMPLES/pic_programmer.kicad_pcb" "$WORK_DIR/edit_$dx.kicad_pcb" \
        move C1 "$dx" -1.27 rotate C2 90 field C1 Value 470uF >> "$REPORT" 2>&1
done
if cmp -s "$WORK_DIR/move_2.54.kicad_pcb" "$WORK_DIR/move_5.08.kicad_pcb"; then
    record_fail "case 7a (negative check): the comparison does not see a different move distance"
else
    record_pass "case 7a (negative check) the comparison sees a different move distance"
fi

compared=0
for pair in "case1 edit" "case6b move"; do
    read -r dir kind <<< "$pair"
    saved="$WORK_DIR/$dir/pic_programmer.kicad_pcb"
    [ -s "$saved" ] || continue
    compared=$((compared + 1))
    if cmp -s "$saved" "$WORK_DIR/${kind}_5.08.kicad_pcb"; then
        record_fail "case 7b (negative check): the file saved in $dir equals one with another move distance"
    else
        record_pass "case 7b (negative check) the file saved in $dir differs from another move distance"
    fi
done
if [ "$compared" -eq 0 ]; then
    log "SKIP: case 7b, the app saved no board with C1 moved (see the failures above)"
fi

adb shell am force-stop "$PKG" || true

if [ "$failed" -ne 0 ]; then
    log "Save check FAILED"
    exit 1
fi

log "Save check PASSED"
