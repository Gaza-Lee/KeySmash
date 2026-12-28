#!/bin/sh
set -eu

CODE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$CODE"

TMP=$(mktemp -d tests/tmp_live.XXXXXX)
DAEMON_PID=
cleanup()
{
    if [ -n "$DAEMON_PID" ] && kill -0 "$DAEMON_PID" 2>/dev/null; then
        kill -TERM "$DAEMON_PID" 2>/dev/null || true
        wait "$DAEMON_PID" 2>/dev/null || true
    fi
    rm -rf "$TMP"
}
trap cleanup EXIT HUP INT TERM

export XDG_DATA_HOME="$TMP/data"
export XDG_CONFIG_HOME="$TMP/config"
export XDG_RUNTIME_DIR="$TMP/run"
export KEYSOUND_RUNTIME_DIR="$TMP/run"
export KEYSOUND_AUTOSTART_FILE="$TMP/autostart.desktop"
export KEYSOUND_PACKS_DIR=$(CDPATH= cd -- ../packs && pwd)
unset KEYSOUND_PACK KEYSOUND_DATA_DIR KEYSOUND_CONFIG_DIR
mkdir -p "$TMP/run"
BIN=./keysound
OGG="$TMP/source.wav"
LOG="$TMP/run.log"

python3 -c "
import math, wave, struct
path = '$TMP/source.wav'
with wave.open(path, 'w') as wf:
    wf.setnchannels(1); wf.setsampwidth(2); wf.setframerate(48000)
    for i in range(48000):
        wf.writeframes(struct.pack('<h', int(12000 * math.sin(2*math.pi*440*i/48000))))
"

fail()
{
    echo "FAILED: $*" >&2
    if [ -f "$LOG" ]; then
        echo "--- keysound run log ---" >&2
        cat "$LOG" >&2
    fi
    exit 1
}

wait_for()
{
    pattern=$1
    attempts=0
    while ! grep -F -- "$pattern" "$LOG" >/dev/null 2>&1; do
        if ! kill -0 "$DAEMON_PID" 2>/dev/null; then
            fail "keysound exited while waiting for: $pattern"
        fi
        attempts=$((attempts + 1))
        [ "$attempts" -lt 100 ] || fail "timed out waiting for: $pattern"
        sleep 0.05
    done
}

"$BIN" run >"$LOG" 2>&1 &
DAEMON_PID=$!
wait_for "Real Oreo Soft;"
wait_for "Press Ctrl+C to stop."

"$BIN" volume 55 >"$TMP/out"
grep -F "Volume set to 55%." "$TMP/out" >/dev/null || fail "volume command output"
grep -F "Running keysound will use the new volume." "$TMP/out" >/dev/null ||
    fail "running instance volume notice"
wait_for "Volume set to 55%"
"$BIN" volume >"$TMP/out"
grep -F "Volume: 55%" "$TMP/out" >/dev/null || fail "volume query output"

"$BIN" select "Deep Thock" >"$TMP/out"
grep -F "Selected Deep Thock (deep-thock)." "$TMP/out" >/dev/null ||
    fail "select Deep Thock output"
grep -F "Running keysound will switch to it." "$TMP/out" >/dev/null ||
    fail "running instance notice"
wait_for "Switched to Deep Thock"

"$BIN" import "$OGG" --name "Live Sound" >/dev/null
"$BIN" select live-sound >"$TMP/out"
wait_for "Switched to Live Sound"

"$BIN" remove live-sound >"$TMP/out"
grep -F "Selected sound reset to Real Oreo Soft." "$TMP/out" >/dev/null || fail "remove fallback output"
wait_for "Switched to Real Oreo Soft"

kill -TERM "$DAEMON_PID"
wait "$DAEMON_PID"
DAEMON_PID=

"$BIN" test >"$TMP/test.out" 2>&1
grep -F "Audio test:" "$TMP/test.out" >/dev/null || fail "test command output"
grep -F "Real Oreo Soft" "$TMP/test.out" >/dev/null || fail "test command selected sound"

echo "Live daemon volume, reload, and audio device tests OK"
