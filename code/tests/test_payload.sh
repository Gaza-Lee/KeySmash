#!/bin/sh
# Self-extraction of the embedded sound packs in release executables.
set -eu

CODE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$CODE"

TMP=$(mktemp -d tests/tmp_payload.XXXXXX)
cleanup()
{
    rm -rf "$TMP"
}
trap cleanup EXIT HUP INT TERM

PACKS=$(CDPATH= cd -- ../packs && pwd)
PACK_LIST="oreo red topre asmr-cream deep-thock velvet-deep wooden-keys"

unset KEYSMASH_PACKS_DIR KEYSMASH_PACK KEYSMASH_DATA_DIR KEYSMASH_CONFIG_DIR
export XDG_DATA_HOME="$TMP/data"
export XDG_CONFIG_HOME="$TMP/config"
export KEYSMASH_RUNTIME_DIR="$TMP/run"
export KEYSMASH_AUTOSTART_FILE="$TMP/autostart.desktop"
PACK_ROOT="$XDG_DATA_HOME/keysmash/packs"
SELECTION="$XDG_CONFIG_HOME/keysmash/config"
mkdir -p "$TMP/run" "$XDG_CONFIG_HOME/keysmash"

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

# A release-style executable: ./keysmash with the packs appended.
./tools/mkpayload ./keysmash "$TMP/keysmash-bundled" "$PACKS" $PACK_LIST \
    >"$TMP/out" 2>"$TMP/err" || fail "mkpayload failed"
expect_contains "files," "$TMP/out"

# Fresh machine: first run unpacks the packs and lists them all.
"$TMP/keysmash-bundled" list >"$TMP/out" 2>"$TMP/err" || fail "bundled list failed"
for pack in $PACK_LIST; do
    grep -E "^. $pack([[:space:]]|$)" "$TMP/out" >/dev/null || fail "built-in $pack listed"
done
[ -f "$PACK_ROOT/oreo/config.json" ] || fail "pack config was not extracted"
[ -f "$PACK_ROOT/oreo/sound.ogg" ] || fail "pack audio was not extracted"
[ -f "$PACK_ROOT/.builtin-payload" ] || fail "payload marker missing"
grep -E '^crc32=[0-9a-f]{8}$' "$PACK_ROOT/.builtin-payload" >/dev/null ||
    fail "marker format"
cmp -s "$PACK_ROOT/oreo/sound.ogg" "$PACKS/oreo/sound.ogg" || fail "extracted audio differs"
cmp -s "$PACK_ROOT/oreo/config.json" "$PACKS/oreo/config.json" ||
    fail "extracted config differs"

# Everyday commands work right after extraction.
"$TMP/keysmash-bundled" select "Deep Thock" >"$TMP/out" 2>"$TMP/err" || fail "select failed"
expect_contains "Selected Deep Thock (deep-thock)." "$TMP/out"
"$TMP/keysmash-bundled" volume >"$TMP/out" 2>"$TMP/err" || fail "volume failed"
expect_contains "Volume: 100%" "$TMP/out"
grep -qx 'selected=deep-thock' "$SELECTION" || fail "selection not saved"

# Second run: a matching marker means no re-extraction.
printf 'not json at all' >"$PACK_ROOT/wooden-keys/config.json"
"$TMP/keysmash-bundled" list >"$TMP/out" 2>"$TMP/err" || fail "second bundled run failed"
if grep -E "^. wooden-keys([[:space:]]|$)" "$TMP/out" >/dev/null; then
    fail "packs were re-extracted although the marker matched"
fi

# A deleted packs directory is unpacked again from the executable.
rm -rf "$PACK_ROOT"
"$TMP/keysmash-bundled" list >"$TMP/out" 2>"$TMP/err" || fail "re-extraction failed"
for pack in $PACK_LIST; do
    grep -E "^. $pack([[:space:]]|$)" "$TMP/out" >/dev/null || fail "built-in $pack after re-extract"
done

# An executable from a release with fewer packs refreshes the directory
# instead of leaving old packs behind.
./tools/mkpayload ./keysmash "$TMP/keysmash-fewer" "$PACKS" oreo red topre \
    >"$TMP/out" 2>"$TMP/err" || fail "mkpayload (fewer packs) failed"
"$TMP/keysmash-fewer" list >"$TMP/out" 2>"$TMP/err" || fail "fewer-pack release failed"
for pack in oreo red topre; do
    grep -E "^. $pack([[:space:]]|$)" "$TMP/out" >/dev/null || fail "pack $pack after update"
done
for pack in asmr-cream deep-thock velvet-deep wooden-keys; do
    if grep -E "^. $pack([[:space:]]|$)" "$TMP/out" >/dev/null; then
        fail "old pack $pack lingers after a payload update"
    fi
done
"$TMP/keysmash-bundled" list >"$TMP/out" 2>"$TMP/err" || fail "full release after update"
for pack in $PACK_LIST; do
    grep -E "^. $pack([[:space:]]|$)" "$TMP/out" >/dev/null || fail "pack $pack after full update"
done

# KEYSMASH_PACKS_DIR wins and nothing is unpacked behind it.
rm -rf "$XDG_DATA_HOME"
KEYSMASH_PACKS_DIR="$PACKS" "$TMP/keysmash-bundled" list >"$TMP/out" 2>"$TMP/err" ||
    fail "KEYSMASH_PACKS_DIR run failed"
[ ! -e "$XDG_DATA_HOME/keysmash/packs" ] || fail "unpacked despite KEYSMASH_PACKS_DIR"

# KEYSMASH_DATA_DIR receives the unpacked packs.
KEYSMASH_DATA_DIR="$TMP/altdata" "$TMP/keysmash-bundled" list >"$TMP/out" 2>"$TMP/err" ||
    fail "KEYSMASH_DATA_DIR run failed"
[ -f "$TMP/altdata/packs/oreo/config.json" ] || fail "KEYSMASH_DATA_DIR packs missing"

# A packs directory next to the executable wins (source-tree layout).
mkdir -p "$TMP/tree/bin" "$TMP/tree/packs"
cp "$TMP/keysmash-bundled" "$TMP/tree/bin/keysmash"
cp -r "$PACKS/oreo" "$TMP/tree/packs/oreo"
rm -rf "$XDG_DATA_HOME"
"$TMP/tree/bin/keysmash" list >"$TMP/out" 2>"$TMP/err" || fail "tree layout run failed"
grep -E "^. oreo([[:space:]]|$)" "$TMP/out" >/dev/null || fail "tree layout pack missing"
if grep -E "^. red([[:space:]]|$)" "$TMP/out" >/dev/null; then
    fail "tree layout did not use the local packs directory"
fi
[ ! -e "$XDG_DATA_HOME/keysmash/packs" ] || fail "unpacked despite local packs"

# Directories installed by make install (packs without a marker) are kept.
rm -rf "$XDG_DATA_HOME"
mkdir -p "$PACK_ROOT"
cp -r "$PACKS/red" "$PACKS/topre" "$PACK_ROOT/"
"$TMP/keysmash-bundled" list >"$TMP/out" 2>"$TMP/err" || fail "make-install style run failed"
grep -E "^. red([[:space:]]|$)" "$TMP/out" >/dev/null || fail "installed red missing"
grep -E "^. topre([[:space:]]|$)" "$TMP/out" >/dev/null || fail "installed topre missing"
[ ! -e "$PACK_ROOT/oreo" ] || fail "installed directory was overwritten"
[ ! -e "$PACK_ROOT/.builtin-payload" ] || fail "marker written over an installed directory"

# A plain build (no embedded packs) fails with the usual guidance.
rm -rf "$XDG_DATA_HOME"
cp ./keysmash "$TMP/keysmash-plain"
expect_fail "$TMP/keysmash-plain" list
expect_contains "Cannot find the built-in packs directory" "$TMP/err"

# A damaged trailer is ignored rather than crashing.
cp "$TMP/keysmash-bundled" "$TMP/keysmash-damaged"
size=$(wc -c <"$TMP/keysmash-damaged")
head -c $((size - 1)) "$TMP/keysmash-damaged" >"$TMP/keysmash-truncated"
chmod 0755 "$TMP/keysmash-truncated"
mv "$TMP/keysmash-truncated" "$TMP/keysmash-damaged"
expect_fail "$TMP/keysmash-damaged" list
expect_contains "Cannot find the built-in packs directory" "$TMP/err"

echo "Payload self-extraction tests OK"
