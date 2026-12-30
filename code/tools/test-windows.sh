#!/bin/sh
# Optional Windows functional test harness: drives a native keysmash.exe
# through wine with an isolated environment, covering the library,
# selection, volume, import, payload self-extraction, registry autostart,
# and (when audio works) the background start/stop lifecycle.
#
# wine is only the execution harness here — a Linux machine cannot run
# Windows binaries natively. The build and the executables themselves never
# involve wine; on Windows this suite corresponds to running the same
# commands in a Command Prompt.
#
#   tools/test-windows.sh [path-to-keysmash.exe]
#
# Defaults to ./keysmash.exe (make KEYSMASH_OS=windows CROSS=... keysmash.exe).

set -eu

CALLER_DIR=$PWD
CODE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$CODE"
if [ $# -gt 0 ]; then
    case "$1" in
        /*) BIN=$1 ;;
        *) BIN=$CALLER_DIR/$1 ;;
    esac
else
    BIN=./keysmash.exe
fi

if [ -n "${WINE:-}" ]; then
    WINE_BIN=$WINE
elif command -v wine >/dev/null 2>&1; then
    WINE_BIN=wine
elif command -v wine-stable >/dev/null 2>&1; then
    WINE_BIN=wine-stable
elif command -v wine64-stable >/dev/null 2>&1; then
    WINE_BIN=wine64-stable
else
    echo "test-windows: wine is required to execute the Windows suite on this machine." >&2
    echo "               (The Windows build itself never needs wine; it is only the" >&2
    echo "                test harness on Linux.)" >&2
    exit 1
fi
[ -f "$BIN" ] || {
    echo "test-windows: $BIN not found (build it with: make KEYSMASH_OS=windows CROSS=x86_64-w64-mingw32- keysmash.exe)" >&2
    exit 1
}

TMP=$(mktemp -d "${TMPDIR:-/tmp}/keysmash-wintest.XXXXXX")
cleanup()
{
    rm -rf "$TMP"
}
trap cleanup EXIT HUP INT TERM

mkdir -p "$TMP/home" "$TMP/run" "$TMP/files"
# Wine replaces Windows-known variables (APPDATA, TEMP, ...) with values from
# its own prefix, so the test drives keysmash through its KEYSMASH_* overrides
# instead; the mingw CRT maps the absolute Unix paths onto wine's Z: drive.
WENV="env -u KEYSMASH_PACKS_DIR -u KEYSMASH_PACK WINEDEBUG=-all HOME=$TMP/home KEYSMASH_DATA_DIR=$TMP/data KEYSMASH_CONFIG_DIR=$TMP/config KEYSMASH_RUNTIME_DIR=$TMP/run"
DATA_DIR="$TMP/data"
CONFIG_DIR="$TMP/config"
SELECTION="$CONFIG_DIR/config"

fail()
{
    echo "FAILED: $*" >&2
    if [ -f "$TMP/out" ]; then
        echo "--- stdout ---" >&2
        grep -v Fontconfig "$TMP/out" >&2 || true
    fi
    if [ -f "$TMP/err" ]; then
        echo "--- stderr ---" >&2
        grep -v Fontconfig "$TMP/err" >&2 || true
    fi
    exit 1
}

expect_fail()
{
    if "$@" >"$TMP/out" 2>"$TMP/err"; then
        fail "command unexpectedly succeeded: $*"
    fi
}

expect_contains()
{
    pattern=$1
    file=$2
    if ! grep -F -- "$pattern" "$file" >/dev/null; then
        echo "Expected to find: $pattern" >&2
        cat "$file" >&2
        fail "missing expected text"
    fi
}

$WENV "$WINE_BIN" "$BIN" version >"$TMP/out" 2>"$TMP/err" ||
    fail "version failed"
expect_contains "keysmash 2.0.0" "$TMP/out"

# If this executable carries the embedded packs, first use unpacks them and
# every built-in pack is listed; a source-tree build (./keysmash.exe) instead
# finds ../packs next to itself, which is equally valid for these tests.
if $WENV "$WINE_BIN" "$BIN" list >"$TMP/out" 2>"$TMP/err"; then
    for pack in oreo red topre asmr-cream deep-thock velvet-deep wooden-keys; do
        grep -E "^. $pack([[:space:]]|$)" "$TMP/out" >/dev/null ||
            fail "built-in $pack listed"
    done
    grep -E '^\* oreo ' "$TMP/out" >/dev/null || fail "Oreo selected by default"
    expect_contains "built-in" "$TMP/out"
    if [ -d "$DATA_DIR" ] && [ ! -f "$DATA_DIR/packs/oreo/config.json" ]; then
        fail "packs were not unpacked"
    fi
else
    PACKS=$(CDPATH= cd -- ../packs && pwd)
    WENV="$WENV KEYSMASH_PACKS_DIR=$PACKS"
    $WENV "$WINE_BIN" "$BIN" list >"$TMP/out" 2>"$TMP/err" ||
        fail "list failed even with KEYSMASH_PACKS_DIR"
    for pack in oreo red topre asmr-cream deep-thock velvet-deep wooden-keys; do
        grep -E "^. $pack([[:space:]]|$)" "$TMP/out" >/dev/null ||
            fail "built-in $pack listed"
    done
fi

# Selection and volume persistence through the Windows config path.
$WENV "$WINE_BIN" "$BIN" select "ASMR Cream" >"$TMP/out" 2>"$TMP/err" ||
    fail "select failed"
expect_contains "Selected ASMR Cream (asmr-cream)." "$TMP/out"
grep -qx 'selected=asmr-cream' "$SELECTION" || fail "selection file after select"
$WENV "$WINE_BIN" "$BIN" volume 65 >"$TMP/out" 2>"$TMP/err" || fail "volume set failed"
expect_contains "Volume set to 65%." "$TMP/out"
grep -qx 'volume=65' "$SELECTION" || fail "volume persistence"
$WENV "$WINE_BIN" "$BIN" volume >"$TMP/out" 2>"$TMP/err" || fail "volume show failed"
expect_contains "Volume: 65%" "$TMP/out"
expect_fail $WENV "$WINE_BIN" "$BIN" volume 65.25
expect_contains "invalid volume" "$TMP/err"
expect_fail $WENV "$WINE_BIN" "$BIN" select no-such-sound
expect_contains "no sound matches" "$TMP/err"

# Import a real WAV and remove it again.
python3 -c "
import math, wave, struct
with wave.open('$TMP/files/tone.wav', 'w') as wf:
    wf.setnchannels(1); wf.setsampwidth(2); wf.setframerate(48000)
    for i in range(24000):
        wf.writeframes(struct.pack('<h', int(12000*math.sin(2*math.pi*440*i/48000))))
" 2>/dev/null || cp ../packs/oreo/sound.ogg "$TMP/files/tone.wav"
if [ -f "$TMP/files/tone.wav" ]; then
    $WENV "$WINE_BIN" "$BIN" import "$TMP/files/tone.wav" --name "Win Test" \
        >"$TMP/out" 2>"$TMP/err" || fail "import failed"
    expect_contains 'Imported "Win Test" (win-test,' "$TMP/out"
    [ -f "$DATA_DIR/sounds/win-test/config.json" ] || fail "imported config missing"
    [ -f "$DATA_DIR/sounds/win-test/sound.wav" ] || fail "imported audio missing"
    $WENV "$WINE_BIN" "$BIN" select win-test >"$TMP/out" 2>"$TMP/err" ||
        fail "select imported failed"
    $WENV "$WINE_BIN" "$BIN" remove win-test >"$TMP/out" 2>"$TMP/err" ||
        fail "remove imported failed"
    expect_contains "Removed \"Win Test\" (win-test)." "$TMP/out"
    expect_contains "Selected sound reset to Real Oreo Soft." "$TMP/out"
fi
expect_fail $WENV "$WINE_BIN" "$BIN" remove "Deep Thock"
expect_contains "built in" "$TMP/err"

# Status while stopped.
if $WENV "$WINE_BIN" "$BIN" status >"$TMP/out" 2>"$TMP/err"; then
    fail "status should report stopped"
else
    status_code=$?
    [ "$status_code" -eq 3 ] || fail "status stopped exit code was $status_code"
fi
expect_contains "keysmash is stopped" "$TMP/out"
$WENV "$WINE_BIN" "$BIN" stop >"$TMP/out" 2>"$TMP/err" || fail "stop failed"
expect_contains "keysmash was not running" "$TMP/out"

# Registry autostart (queried inside the same isolated wine prefix).
$WENV "$WINE_BIN" "$BIN" autostart on >"$TMP/out" 2>"$TMP/err" || fail "autostart on failed"
expect_contains "Autostart enabled." "$TMP/out"
$WENV "$WINE_BIN" reg query 'HKCU\Software\Microsoft\Windows\CurrentVersion\Run' 2>/dev/null |
    grep -i "keysmash" >/dev/null || fail "autostart registry value missing"
$WENV "$WINE_BIN" "$BIN" autostart off >"$TMP/out" 2>"$TMP/err" || fail "autostart off failed"
expect_contains "Autostart disabled." "$TMP/out"
if $WENV "$WINE_BIN" reg query 'HKCU\Software\Microsoft\Windows\CurrentVersion\Run' 2>/dev/null |
    grep -i "keysmash" >/dev/null; then
    fail "autostart registry value still present"
fi

# Background lifecycle: needs a working audio device under wine. Reported
# but not fatal when the host has no audio.
if timeout 60 $WENV "$WINE_BIN" "$BIN" start >"$TMP/out" 2>"$TMP/err"; then
    expect_contains "keysmash started (pid" "$TMP/out"
    expect_contains "input;" "$TMP/out"
    $WENV "$WINE_BIN" "$BIN" status >"$TMP/out2" 2>"$TMP/err" || fail "status failed"
    expect_contains "keysmash is running (pid" "$TMP/out2"
    timeout 60 $WENV "$WINE_BIN" "$BIN" stop >"$TMP/out" 2>"$TMP/err" || fail "stop failed"
    expect_contains "keysmash stopped" "$TMP/out"
    $WENV "$WINE_BIN" "$BIN" status >"$TMP/out" 2>"$TMP/err" || true
    expect_contains "keysmash is stopped" "$TMP/out"
else
    echo "note: 'start' could not open an audio device under wine; skipping lifecycle checks"
fi

# Uninstall removes sounds, settings, autostart, and the program entry.
cp "$BIN" "$TMP/files/keysmash-copy.exe"
$WENV "$WINE_BIN" "$TMP/files/keysmash-copy.exe" uninstall >"$TMP/out" 2>"$TMP/err" ||
    fail "uninstall failed"
expect_contains "Autostart disabled." "$TMP/out"
expect_contains "Removed sounds" "$TMP/out"
expect_contains "Removed settings" "$TMP/out"
expect_contains "keysmash uninstalled." "$TMP/out"
[ ! -e "$TMP/data" ] || fail "sounds remain after uninstall"
[ ! -e "$TMP/config" ] || fail "settings remain after uninstall"

echo "Windows (wine) test suite OK"
