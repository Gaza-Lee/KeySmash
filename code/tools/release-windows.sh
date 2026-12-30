#!/bin/sh
# Build the self-contained Windows release executables into
# ../executables/windows/ using the mingw-w64 cross compilers.
#
# Every release file is one native .exe with all built-in sound packs
# embedded, exactly like the Linux releases: the program plus the packs in
# one file that unpacks itself on first run. Runs on any Linux host with
# gcc-mingw-w64 installed. The cross-compilation is fully native — wine,
# when present, only runs an optional smoke test of the finished .exe.
#
#   make release-windows     (or: sh tools/release-windows.sh)

set -eu

CODE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
ROOT=$(CDPATH= cd -- "$CODE/.." && pwd)
PACKS_ROOT="$ROOT/packs"
PACK_LIST="oreo red topre asmr-cream deep-thock velvet-deep wooden-keys"
MAKE=${MAKE:-make}

VERSION=$(sed -n 's/^#define KEYSMASH_VERSION "\([^"]*\)".*/\1/p' "$CODE/src/main.c" |
    head -n 1)
if [ -z "$VERSION" ]; then
    echo "release-windows: cannot read KEYSMASH_VERSION from src/main.c" >&2
    exit 1
fi

OUT="$ROOT/executables/windows"
mkdir -p "$OUT"

ARCH_LIST="x86_64 i686"

have_compiler()
{
    command -v "$1gcc" >/dev/null 2>&1
}

find_wine()
{
    if [ -n "${WINE:-}" ]; then
        printf '%s\n' "$WINE"
    elif command -v wine >/dev/null 2>&1; then
        printf '%s\n' wine
    elif command -v wine-stable >/dev/null 2>&1; then
        printf '%s\n' wine-stable
    elif command -v wine64-stable >/dev/null 2>&1; then
        printf '%s\n' wine64-stable
    fi
}

# Runs the release executable under wine with an isolated environment and
# checks that the embedded packs self-extract and show up in 'list'. Wine
# replaces Windows-known variables (APPDATA, TEMP, ...), so the environment
# is driven through keysmash's own KEYSMASH_* overrides.
smoke_test()
{
    file=$1
    arch=$2
    wine=$3
    tmp=$(mktemp -d "${TMPDIR:-/tmp}/keysmash-win-smoke.XXXXXX")
    mkdir -p "$tmp/home"
    wine_error=0
    if ! env -u KEYSMASH_PACKS_DIR -u KEYSMASH_PACK -u KEYSMASH_DATA_DIR -u KEYSMASH_CONFIG_DIR \
            WINEDEBUG=-all HOME="$tmp/home" KEYSMASH_DATA_DIR="$tmp/data" \
            KEYSMASH_CONFIG_DIR="$tmp/config" KEYSMASH_RUNTIME_DIR="$tmp/run" \
            "$wine" "$file" list >"$tmp/out" 2>"$tmp/err"; then
        wine_error=1
    fi
    for pack in $PACK_LIST; do
        if [ "$wine_error" = 1 ] ||
            ! grep -E "^. $pack([[:space:]]|$)" "$tmp/out" >/dev/null; then
            echo "release-windows: smoke test failed for $arch:" >&2
            cat "$tmp/out" "$tmp/err" >&2
            rm -rf "$tmp"
            return 1
        fi
    done
    if [ ! -f "$tmp/data/packs/oreo/config.json" ]; then
        echo "release-windows: smoke test: packs did not self-extract ($arch)" >&2
        rm -rf "$tmp"
        return 1
    fi
    rm -rf "$tmp"
}

failures=0
built_any=0
WINE_BIN=$(find_wine)

for arch in $ARCH_LIST; do
    cross="${arch}-w64-mingw32-"
    if ! have_compiler "$cross"; then
        echo "==> windows-$arch: no $cross"'"gcc" found; skipping' >&2
        failures=$((failures + 1))
        continue
    fi
    echo "==> windows-$arch: building with $cross"gcc" (static, UTF-8 manifest)"
    rm -rf "$CODE/build/windows"
    (cd "$CODE" && "$MAKE" --no-print-directory -s \
        KEYSMASH_OS=windows CROSS="$cross" keysmash.exe >/dev/null)
    "$cross"strip --strip-unneeded "$CODE/keysmash.exe"
    final="$OUT/keysmash-$VERSION-windows-$arch.exe"
    "$CODE/tools/mkpayload" "$CODE/keysmash.exe" "$final" "$PACKS_ROOT" $PACK_LIST
    if [ -n "$WINE_BIN" ]; then
        smoke_test "$final" "$arch" "$WINE_BIN" || failures=$((failures + 1))
    else
        echo "==> windows-$arch: wine not found; skipping the optional smoke test" >&2
        echo "    (the executables are native Windows binaries and are built regardless)" >&2
    fi
    built_any=1
    echo "==> windows-$arch: $(basename -- "$final")"
done

if [ "$built_any" = 0 ]; then
    echo "release-windows: nothing was built (install gcc-mingw-w64-x86-64 and gcc-mingw-w64-i686)" >&2
    exit 1
fi

echo
echo "Release files in $OUT:"
ls -l "$OUT" || true
if [ "$failures" -gt 0 ]; then
    echo "release-windows: $failures architecture(s) failed" >&2
    exit 1
fi
echo "release-windows complete"
