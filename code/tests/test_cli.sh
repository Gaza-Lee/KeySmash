#!/bin/sh
set -eu

CODE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$CODE"

TMP=$(mktemp -d tests/tmp_cli.XXXXXX)
cleanup()
{
    rm -rf "$TMP"
}
trap cleanup EXIT HUP INT TERM

export XDG_DATA_HOME="$TMP/data"
export XDG_CONFIG_HOME="$TMP/config"
export XDG_RUNTIME_DIR="$TMP/run"
export KEYSMASH_RUNTIME_DIR="$TMP/run"
export KEYSMASH_AUTOSTART_FILE="$TMP/autostart.desktop"
export KEYSMASH_PACKS_DIR=$(CDPATH= cd -- ../packs && pwd)
unset KEYSMASH_PACK KEYSMASH_DATA_DIR KEYSMASH_CONFIG_DIR
mkdir -p "$TMP/run" "$TMP/files" "$XDG_CONFIG_HOME/keysmash"
BIN=./keysmash
OGG="$TMP/files/source.ogg"
SELECTION="$XDG_CONFIG_HOME/keysmash/config"

python3 -c "
import math, wave, struct
path = '$TMP/files/source.wav'
with wave.open(path, 'w') as wf:
    wf.setnchannels(1); wf.setsampwidth(2); wf.setframerate(48000)
    for i in range(48000):
        wf.writeframes(struct.pack('<h', int(12000 * math.sin(2*math.pi*440*i/48000))))
"
if command -v gst-launch-1.0 >/dev/null 2>&1; then
    gst-launch-1.0 -q filesrc location="$TMP/files/source.wav" ! wavparse ! audioconvert ! vorbisenc ! oggmux ! filesink location="$OGG" >/dev/null 2>&1 || cp "$TMP/files/source.wav" "$OGG"
else
    cp "$TMP/files/source.wav" "$OGG"
fi

fail()
{
    echo "FAILED: $*" >&2
    if [ -f "$TMP/out" ]; then
        echo "--- stdout ---" >&2
        cat "$TMP/out" >&2
    fi
    if [ -f "$TMP/err" ]; then
        echo "--- stderr ---" >&2
        cat "$TMP/err" >&2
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

"$BIN" version | grep -F 'keysmash 2.0.0' >/dev/null || fail "version"
"$BIN" help | grep -F 'select NAME' >/dev/null || fail "help lists select"
"$BIN" help | grep -F 'volume [PERCENT]' >/dev/null || fail "help lists volume"

# Built-in library listing, default selection, and selection persistence.
"$BIN" list >"$TMP/out" 2>"$TMP/err"
for pack in oreo red topre asmr-cream deep-thock velvet-deep wooden-keys; do
    grep -E "^. $pack([[:space:]]|$)" "$TMP/out" >/dev/null || fail "built-in $pack listed"
done
grep -E '^\* oreo ' "$TMP/out" >/dev/null || fail "Oreo selected by default"
expect_contains "built-in" "$TMP/out"


# A stale saved selection falls back to the default.
printf 'selected=old-removed-sound\n' >"$SELECTION"
"$BIN" list >"$TMP/out" 2>"$TMP/err"
grep -E '^\* oreo ' "$TMP/out" >/dev/null || fail "stale selection did not fall back to Oreo"

"$BIN" select "ASMR Cream" >"$TMP/out" 2>"$TMP/err"
expect_contains "Selected ASMR Cream (asmr-cream)." "$TMP/out"
grep -qx 'selected=asmr-cream' "$SELECTION" || fail "selection file after select"
"$BIN" list >"$TMP/out"
grep -E '^\* asmr-cream ' "$TMP/out" >/dev/null || fail "ASMR Cream marked selected"
"$BIN" select dEeP\ tHoCk >"$TMP/out" 2>"$TMP/err"
expect_contains "Selected Deep Thock (deep-thock)." "$TMP/out"
grep -qx 'selected=deep-thock' "$SELECTION" || fail "case-insensitive select persistence"

# Volume show/set with whole numbers, large values, validation, and preservation.
"$BIN" volume >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume: 100%" "$TMP/out"
"$BIN" volume 65 >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume set to 65%." "$TMP/out"
grep -qx 'selected=deep-thock' "$SELECTION" || fail "volume clobbered selection"
grep -qx 'volume=65' "$SELECTION" || fail "whole-number volume persistence"
"$BIN" select "Deep Thock" >"$TMP/out" 2>"$TMP/err"
expect_contains "Selected Deep Thock (deep-thock)." "$TMP/out"
grep -qx 'volume=65' "$SELECTION" || fail "select clobbered volume"
"$BIN" volume 123456 >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume set to 123456%." "$TMP/out"
"$BIN" volume >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume: 123456%" "$TMP/out"
grep -qx 'volume=123456' "$SELECTION" || fail "large volume persistence"
"$BIN" volume 50% >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume set to 50%." "$TMP/out"
grep -qx 'volume=50' "$SELECTION" || fail "percent volume persistence"
"$BIN" volume >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume: 50%" "$TMP/out"
expect_fail "$BIN" volume 65.25
expect_contains "invalid volume" "$TMP/err"
expect_fail "$BIN" volume 400001
expect_contains "invalid volume" "$TMP/err"
expect_fail "$BIN" volume -1
expect_contains "invalid volume" "$TMP/err"
expect_fail "$BIN" volume loud
expect_contains "invalid volume" "$TMP/err"
expect_fail "$BIN" volume 50 60
grep -qx 'volume=50' "$SELECTION" || fail "invalid volume changed config"
expect_fail "$BIN" select no-such-sound
expect_contains "no sound matches" "$TMP/err"

# Import, duplicate rejection, option ordering, and list integration.
"$BIN" import "$OGG" --name "My Sound" >"$TMP/out" 2>"$TMP/err"
expect_contains 'Imported "My Sound" (my-sound,' "$TMP/out"
expect_contains "keysmash select my-sound" "$TMP/out"
grep -qx 'selected=deep-thock' "$SELECTION" || fail "import must not change selection"
[ -f "$XDG_DATA_HOME/keysmash/sounds/my-sound/config.json" ] || fail "import config missing"
[ -f "$XDG_DATA_HOME/keysmash/sounds/my-sound/sound.ogg" ] || fail "import audio missing"
"$BIN" list >"$TMP/out"
grep -F 'my-sound' "$TMP/out" | grep -F 'My Sound' | grep -F 'imported' >/dev/null ||
    fail "imported sound not listed"
grep -E '^\* deep-thock ' "$TMP/out" >/dev/null || fail "selection changed after import"

expect_fail "$BIN" import "$OGG" --name "My Sound"
expect_contains "already exists" "$TMP/err"
"$BIN" import --name "Pre Named" "$OGG" >"$TMP/out" 2>"$TMP/err"
expect_contains 'Imported "Pre Named" (pre-named,' "$TMP/out"
"$BIN" remove "Pre Named" >"$TMP/out" 2>"$TMP/err"
expect_contains 'Removed "Pre Named" (pre-named).' "$TMP/out"
[ ! -e "$XDG_DATA_HOME/keysmash/sounds/pre-named" ] || fail "removed directory remains"

# Invalid, empty, unsupported, and undecodable imports.
: >"$TMP/files/empty.wav"
expect_fail "$BIN" import "$TMP/files/empty.wav" --name "Empty"
expect_contains "empty" "$TMP/err"
printf 'fake aac bytes' >"$TMP/files/tone.m4a"
expect_fail "$BIN" import "$TMP/files/tone.m4a" --name "AAC"
expect_contains "M4A/AAC is not supported" "$TMP/err"
printf 'not a wav file' >"$TMP/files/bad.wav"
expect_fail "$BIN" import "$TMP/files/bad.wav" --name "Bad"
expect_contains "Cannot decode" "$TMP/err"
expect_fail "$BIN" import "$OGG" --name "bad
name"
expect_contains "control characters" "$TMP/err"
expect_fail "$BIN" import "$OGG" --name "!!!"
expect_contains "letter or digit" "$TMP/err"
expect_fail "$BIN" import "$TMP/files/missing.wav" --name "Missing"
expect_contains "Cannot open" "$TMP/err"
expect_fail "$BIN" import "$OGG" --unknown
expect_fail "$BIN" import

# Select imported sound, then remove it: selection must fall back to the default.
"$BIN" select my-sound >"$TMP/out" 2>"$TMP/err"
expect_contains "Selected My Sound (my-sound)." "$TMP/out"
grep -qx 'selected=my-sound' "$SELECTION" || fail "imported select persistence"
"$BIN" remove my-sound >"$TMP/out" 2>"$TMP/err"
expect_contains 'Removed "My Sound" (my-sound).' "$TMP/out"
expect_contains "Selected sound reset to Real Oreo Soft." "$TMP/out"
grep -qx 'selected=oreo' "$SELECTION" || fail "remove failed to reset selection"
grep -qx 'volume=50' "$SELECTION" || fail "remove clobbered volume"
[ ! -e "$XDG_DATA_HOME/keysmash/sounds/my-sound" ] || fail "selected imported sound remains"
"$BIN" list >"$TMP/out"
grep -E '^\* oreo ' "$TMP/out" >/dev/null || fail "Oreo not selected after removal"
if grep -F 'my-sound' "$TMP/out" >/dev/null; then
    fail "removed sound still listed"
fi

expect_fail "$BIN" remove "Deep Thock"
expect_contains "built in" "$TMP/err"
expect_fail "$BIN" remove no-such-sound
expect_contains "no sound matches" "$TMP/err"
expect_fail "$BIN" remove

# Optional format coverage when local encoders are available.
if command -v gst-launch-1.0 >/dev/null 2>&1; then
    if gst-launch-1.0 -q filesrc location="$OGG" ! oggdemux ! vorbisdec \
        ! audioconvert ! audioresample \
        ! audio/x-raw,format=S16LE,rate=48000,channels=1 ! wavenc \
        ! filesink location="$TMP/files/tone.wav" >/dev/null 2>&1; then
        "$BIN" import "$TMP/files/tone.wav" --name "Test Wav" >"$TMP/out" 2>"$TMP/err"
        expect_contains 'Imported "Test Wav" (test-wav,' "$TMP/out"
        "$BIN" remove test-wav >/dev/null
        echo "WAV import OK"
        if command -v flac >/dev/null 2>&1 &&
            flac -s -f -o "$TMP/files/tone.flac" "$TMP/files/tone.wav" 2>/dev/null; then
            "$BIN" import "$TMP/files/tone.flac" --name "Test Flac" >"$TMP/out" 2>"$TMP/err"
            expect_contains 'Imported "Test Flac" (test-flac,' "$TMP/out"
            "$BIN" remove test-flac >/dev/null
            echo "FLAC import OK"
        fi
    fi
    if gst-launch-1.0 -q filesrc location="$OGG" ! oggdemux ! vorbisdec \
        ! audioconvert ! audioresample ! lamemp3enc ! filesink location="$TMP/files/tone.mp3" \
        >/dev/null 2>&1; then
        "$BIN" import "$TMP/files/tone.mp3" --name "Test Mp3" >"$TMP/out" 2>"$TMP/err"
        expect_contains 'Imported "Test Mp3" (test-mp3,' "$TMP/out"
        "$BIN" remove test-mp3 >/dev/null
        echo "MP3 import OK"
    fi
fi

"$BIN" volume 0 >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume set to 0%." "$TMP/out"
"$BIN" volume >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume: 0%" "$TMP/out"
"$BIN" volume 34 >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume set to 34%." "$TMP/out"
"$BIN" volume >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume: 34%" "$TMP/out"
"$BIN" volume 68% >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume set to 68%." "$TMP/out"
"$BIN" volume >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume: 68%" "$TMP/out"
"$BIN" volume 100% >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume set to 100%." "$TMP/out"
"$BIN" volume >"$TMP/out" 2>"$TMP/err"
expect_contains "Volume: 100%" "$TMP/out"

# Status/stop/autostart paths that do not need an audio device.
if "$BIN" status >"$TMP/out" 2>"$TMP/err"; then
    fail "status should report stopped"
else
    status_code=$?
    [ "$status_code" -eq 3 ] || fail "status stopped exit code was $status_code"
fi
expect_contains "keysmash is stopped" "$TMP/out"
"$BIN" stop >"$TMP/out" 2>"$TMP/err"
expect_contains "keysmash was not running" "$TMP/out"
"$BIN" autostart on >"$TMP/out" 2>"$TMP/err"
expect_contains "Autostart enabled." "$TMP/out"
# The autostart entry must run 'start': a word match covers the Linux
# .desktop ("...keysmash\" start") and the macOS LaunchAgent plist
# (<string>start</string>) alike.
grep -qw start "$KEYSMASH_AUTOSTART_FILE" >/dev/null || fail "autostart entry missing start"
"$BIN" autostart off >"$TMP/out" 2>"$TMP/err"
expect_contains "Autostart disabled." "$TMP/out"
[ ! -e "$KEYSMASH_AUTOSTART_FILE" ] || fail "autostart file still exists"

# Uninstall: one command removes sounds, settings, autostart, and the
# installed program; running it again stays clean.
"$BIN" volume 34 >"$TMP/out" 2>"$TMP/err"
"$BIN" autostart on >"$TMP/out" 2>"$TMP/err"
mkdir -p "$XDG_DATA_HOME/keysmash/sounds" "$TMP/home/.local/bin"
cp "$BIN" "$TMP/home/.local/bin/keysmash"
HOME="$TMP/home" "$TMP/home/.local/bin/keysmash" uninstall >"$TMP/out" 2>"$TMP/err" ||
    fail "uninstall failed"
expect_contains "keysmash was not running" "$TMP/out"
expect_contains "Autostart disabled." "$TMP/out"
expect_contains "Removed sounds ($XDG_DATA_HOME/keysmash)" "$TMP/out"
expect_contains "Removed settings ($XDG_CONFIG_HOME/keysmash)" "$TMP/out"
expect_contains "Removed the program ($TMP/home/.local/bin/keysmash)" "$TMP/out"
expect_contains "keysmash uninstalled." "$TMP/out"
[ ! -e "$XDG_DATA_HOME/keysmash" ] || fail "sounds remain after uninstall"
[ ! -e "$XDG_CONFIG_HOME/keysmash" ] || fail "settings remain after uninstall"
[ ! -e "$TMP/home/.local/bin/keysmash" ] || fail "program remains after uninstall"
[ ! -e "$KEYSMASH_AUTOSTART_FILE" ] || fail "autostart remains after uninstall"
HOME="$TMP/home" "$BIN" uninstall >"$TMP/out" 2>"$TMP/err" || fail "second uninstall failed"
expect_contains "No sounds to remove." "$TMP/out"
expect_contains "No settings to remove." "$TMP/out"
expect_contains "No installed program to remove" "$TMP/out"

echo "CLI and sound library tests OK"
