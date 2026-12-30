#!/bin/sh
# Build the self-contained macOS release executables into ../executables/macos/.
#
# Every release file is one native executable with all built-in sound packs
# embedded, exactly like the Linux and Windows releases. Apple's toolchain
# and SDK only run on a Mac, so this script must run ON macOS (any Mac with
# Xcode Command Line Tools installed: xcode-select --install). It builds
# both architectures plus a universal binary, embeds the packs,
# and smoke tests the native one.
#
#   make release-macos     (on a Mac, from the code directory)

set -eu

CODE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
ROOT=$(CDPATH= cd -- "$CODE/.." && pwd)
PACKS_ROOT="$ROOT/packs"
PACK_LIST="oreo red topre asmr-cream deep-thock velvet-deep wooden-keys"
MAKE=${MAKE:-make}

if [ "$(uname -s)" != "Darwin" ]; then
    echo "release-macos: must run on macOS; Apple's compiler and SDK cannot be" >&2
    echo "               redistributed to Linux. On a Mac:" >&2
    echo "                   cd code && make test && make release-macos" >&2
    exit 1
fi
if ! command -v clang >/dev/null 2>&1; then
    echo "release-macos: clang not found; install Xcode Command Line Tools:" >&2
    echo "               xcode-select --install" >&2
    exit 1
fi

VERSION=$(sed -n 's/^#define KEYSMASH_VERSION "\([^"]*\)".*/\1/p' "$CODE/src/main.c" |
    head -n 1)
if [ -z "$VERSION" ]; then
    echo "release-macos: cannot read KEYSMASH_VERSION from src/main.c" >&2
    exit 1
fi

OUT="$ROOT/executables/macos"
mkdir -p "$OUT"

echo "==> running the test suite first"
(cd "$CODE" && "$MAKE" --no-print-directory -s test >/dev/null) || {
    echo "release-macos: tests failed; fix them before releasing" >&2
    exit 1
}

RAW="$CODE/dist/macos-raw"
mkdir -p "$CODE/dist"

# Builds one architecture into dist/keysmash-<arch>.
# CC is passed through with -arch so Apple's clang cross-compiles between
# arm64 and x86_64 natively; CFLAGS stay as defined in the Makefile.
build_arch()
{
    arch=$1
    echo "==> macos-$arch: building native executable"
    rm -rf "$CODE/build/macos"
    (cd "$CODE" && "$MAKE" --no-print-directory -s KEYSMASH_OS=macos \
        CC="clang -arch $arch" keysmash >/dev/null)
    mv "$CODE/keysmash" "$CODE/dist/keysmash-$arch"
}

host_arch()
{
    case $(uname -m) in
        arm64|arm64e) echo arm64 ;;
        *) echo x86_64 ;;
    esac
}

finalize()
{
    arch=$1
    raw=$2
    final="$OUT/keysmash-$VERSION-macos-$arch"
    "$CODE/tools/mkpayload" "$raw" "$final" "$PACKS_ROOT" $PACK_LIST
    if [ "$arch" = "$(host_arch)" ] || [ "$arch" = "universal" ]; then
        tmp=$(mktemp -d "${TMPDIR:-/tmp}/keysmash-mac-smoke.XXXXXX")
        if ! env -i PATH=/usr/bin:/bin HOME="$tmp/home" KEYSMASH_RUNTIME_DIR="$tmp/run" \
                "$final" list >"$tmp/out" 2>"$tmp/err" ||
            ! grep -q oreo "$tmp/out"; then
            echo "release-macos: smoke test failed for $arch" >&2
            cat "$tmp/out" "$tmp/err" >&2
            rm -rf "$tmp"
            return 1
        fi
        rm -rf "$tmp"
    fi
    echo "==> macos-$arch: $(basename -- "$final")"
}

failures=0
build_arch x86_64 || failures=$((failures + 1))
build_arch arm64 || failures=$((failures + 1))

if [ -f "$CODE/dist/keysmash-x86_64" ] && [ -f "$CODE/dist/keysmash-arm64" ]; then
    echo "==> macos-universal: merging arm64 + x86_64 with lipo"
    lipo -create -output "$CODE/dist/keysmash-universal" \
        "$CODE/dist/keysmash-x86_64" "$CODE/dist/keysmash-arm64"
    # lipo output is not signed; arm64 macOS refuses to run unsigned code.
    if command -v codesign >/dev/null 2>&1; then
        codesign --force --sign - "$CODE/dist/keysmash-universal" >/dev/null
    fi
fi

for arch in x86_64 arm64 universal; do
    if [ -f "$CODE/dist/keysmash-$arch" ]; then
        finalize "$arch" "$CODE/dist/keysmash-$arch" || failures=$((failures + 1))
    else
        echo "==> macos-$arch: build missing; skipping" >&2
        failures=$((failures + 1))
    fi
done

echo
echo "Release files in $OUT:"
ls -l "$OUT" || true
if [ "$failures" -gt 0 ]; then
    echo "release-macos: $failures build(s) failed" >&2
    exit 1
fi
echo "release-macos complete"
echo "Note: users may need to run 'xattr -d com.apple.quarantine <file>' once,"
echo "or approve keysmash in System Settings -> Privacy & Security, because the"
echo "executables are not notarized."
