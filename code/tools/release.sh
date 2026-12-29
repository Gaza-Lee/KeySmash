#!/bin/sh
# Build the self-contained release executables into ../executables/linux/.
#
# Every release file is one native executable with all built-in sound packs
# embedded. Each architecture is compiled inside Docker against an old glibc,
# so the same file runs on old and new distributions alike; users need
# nothing but the file itself.
#
#   make release          all three architectures (needs Docker)
#   make release-local    this machine only, written to dist/ (no Docker;
#                         the result only runs on systems as new as this one)

set -eu

CODE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
ROOT=$(CDPATH= cd -- "$CODE/.." && pwd)
PACKS_ROOT="$ROOT/packs"
PACK_LIST="oreo red topre asmr-cream deep-thock velvet-deep wooden-keys"
MAKE=${MAKE:-make}

LOCAL=0
if [ "${1:-}" = "--local" ]; then
    LOCAL=1
elif [ $# -gt 0 ]; then
    echo "usage: tools/release.sh [--local]" >&2
    exit 2
fi

VERSION=$(sed -n 's/^#define KEYSMASH_VERSION "\([^"]*\)".*/\1/p' "$CODE/src/main.c" |
    head -n 1)
if [ -z "$VERSION" ]; then
    echo "release: cannot read KEYSMASH_VERSION from src/main.c" >&2
    exit 1
fi

host_arch()
{
    case $(uname -m) in
        x86_64) echo x86_64 ;;
        aarch64|arm64) echo arm64 ;;
        armv7l|armv6l) echo armv7 ;;
        *) uname -m ;;
    esac
}

# Unpacks the packs into a throwaway home and lists them through the file.
smoke_test()
{
    file=$1
    tmp=$(mktemp -d "${TMPDIR:-/tmp}/keysmash-smoke.XXXXXX")
    if ! env -i PATH=/usr/bin:/bin HOME="$tmp/home" XDG_DATA_HOME="$tmp/data" \
            XDG_CONFIG_HOME="$tmp/config" "$file" list >"$tmp/out" 2>"$tmp/err"; then
        echo "release: smoke test failed for $file" >&2
        cat "$tmp/out" "$tmp/err" >&2
        rm -rf "$tmp"
        return 1
    fi
    for pack in $PACK_LIST; do
        if ! grep -E "^. $pack([[:space:]]|$)" "$tmp/out" >/dev/null; then
            echo "release: smoke test: $pack missing from 'list'" >&2
            rm -rf "$tmp"
            return 1
        fi
    done
    rm -rf "$tmp"
}

finalize()
{
    arch=$1
    raw=$2
    final="$OUT/keysmash-$VERSION-linux-$arch"
    "$CODE/tools/mkpayload" "$raw" "$final" "$PACKS_ROOT" $PACK_LIST
    if [ "$arch" = "$(host_arch)" ]; then
        smoke_test "$final" || return 1
    fi
    echo "==> linux-$arch: $(basename -- "$final")"
}

WORK=$(mktemp -d "${TMPDIR:-/tmp}/keysmash-release.XXXXXX")
cleanup()
{
    rm -rf "$WORK"
}
trap cleanup EXIT HUP INT TERM

if [ "$LOCAL" = 1 ]; then
    OUT="$CODE/dist"
    arch=$(host_arch)
    echo "==> linux-$arch: building on this machine (no Docker, dist/ output)"
    mkdir -p "$OUT"
    (cd "$CODE" && "$MAKE" --no-print-directory -s keysmash >/dev/null)
    (cd "$CODE" && strip --strip-unneeded keysmash)
    finalize "$arch" "$CODE/keysmash" || exit 1
    echo "release-local complete"
    exit 0
fi

command -v docker >/dev/null 2>&1 || {
    echo "release: docker is required for 'make release' (or run: make release-local)" >&2
    exit 1
}

echo "==> running the test suite on this machine first"
(cd "$CODE" && "$MAKE" --no-print-directory -s test >/dev/null) || {
    echo "release: tests failed; fix them before releasing" >&2
    exit 1
}

OUT="$ROOT/executables/linux"
mkdir -p "$OUT"

EMULATION_FIXED=0

# Installs qemu-based emulation for foreign architectures (one-time setup).
ensure_emulation()
{
    platform=$1
    if docker run --rm --quiet --platform "$platform" alpine:3.20 true >/dev/null 2>&1; then
        return 0
    fi
    if [ "$EMULATION_FIXED" = 0 ]; then
        echo "==> enabling Docker emulation for ARM builds (one-time setup)"
        EMULATION_FIXED=1
        docker run --privileged --rm tonistiigi/binfmt --install arm,arm64 \
            >/dev/null 2>&1 || return 1
    fi
    docker run --rm --quiet --platform "$platform" alpine:3.20 true >/dev/null 2>&1
}

# Copies the tree into the container, builds, strips, smoke-tests, and copies
# the binary out. Runs as the invoking user so no root-owned files appear.
build_container()
{
    arch=$1
    platform=$2
    image=$3
    extra=$4

    ensure_emulation "$platform" || {
        echo "release: no Docker emulation for $platform; skipping linux-$arch" >&2
        return 1
    }
    docker pull --platform "$platform" "$image" >/dev/null 2>&1 || {
        echo "release: cannot pull $image; skipping linux-$arch" >&2
        return 1
    }
    rm -f "$WORK/keysmash-raw"
    docker run --rm --platform "$platform" \
        -u "$(id -u):$(id -g)" -e HOME=/tmp \
        -v "$ROOT:/src:ro" -v "$WORK:/out" -w /tmp \
        "$image" sh -c "$extra"'
        set -e
        mkdir -p /tmp/build
        cp -a /src/code /tmp/build/code
        cp -a /src/packs /tmp/build/packs
        cd /tmp/build/code
        make clean
        make -j keysmash
        strip --strip-unneeded keysmash
        ./keysmash version
        cp keysmash /out/keysmash-raw' || return 1
    if [ ! -f "$WORK/keysmash-raw" ]; then
        echo "release: container build produced no binary for linux-$arch" >&2
        return 1
    fi
}

# Same as build_container but as root, for images that need a package
# installed first (passed as $extra, run before the build steps). The
# copied-out binary is chowned back to this user.
build_container_root()
{
    arch=$1
    platform=$2
    image=$3
    extra=$4
    uid=$(id -u)
    gid=$(id -g)

    ensure_emulation "$platform" || {
        echo "release: no Docker emulation for $platform; skipping linux-$arch" >&2
        return 1
    }
    docker pull --platform "$platform" "$image" >/dev/null 2>&1 || {
        echo "release: cannot pull $image; skipping linux-$arch" >&2
        return 1
    }
    rm -f "$WORK/keysmash-raw"
    docker run --rm --platform "$platform" \
        -v "$ROOT:/src:ro" -v "$WORK:/out" -w /tmp \
        "$image" sh -c '
        set -e
        '"$extra"'
        mkdir -p /tmp/build
        cp -a /src/code /tmp/build/code
        cp -a /src/packs /tmp/build/packs
        cd /tmp/build/code
        make clean
        make -j keysmash
        strip --strip-unneeded keysmash
        ./keysmash version
        cp keysmash /out/keysmash-raw
        chown '"$uid:$gid"' /out/keysmash-raw' || return 1
    if [ ! -f "$WORK/keysmash-raw" ]; then
        echo "release: container build produced no binary for linux-$arch" >&2
        return 1
    fi
}

# Debian bullseye is past end of life: its packages only exist on
# archive.debian.org. libx11-dev provides X11/Xlib.h, which the tree does
# not vendor (only the XRecord extension headers are vendored).
BULLSEYE_PREPARE='
echo "deb http://archive.debian.org/debian bullseye main" > /etc/apt/sources.list
apt-get update -o Acquire::Check-Valid-Until=false >/dev/null 2>&1
apt-get install -y --no-install-recommends gcc make libc6-dev libx11-dev >/dev/null'

BOOKWORM_PREPARE='
apt-get update >/dev/null 2>&1
apt-get install -y --no-install-recommends gcc make libc6-dev libx11-dev >/dev/null'

failures=0

echo "==> linux-x86_64: building in quay.io/pypa/manylinux2014_x86_64 (glibc 2.17)"
if build_container x86_64 linux/amd64 quay.io/pypa/manylinux2014_x86_64 ""; then
    finalize x86_64 "$WORK/keysmash-raw" || failures=$((failures + 1))
else
    failures=$((failures + 1))
fi

echo "==> linux-arm64: building in quay.io/pypa/manylinux2014_aarch64 (glibc 2.17)"
if build_container arm64 linux/arm64 quay.io/pypa/manylinux2014_aarch64 ""; then
    finalize arm64 "$WORK/keysmash-raw" || failures=$((failures + 1))
else
    failures=$((failures + 1))
fi

echo "==> linux-armv7: building in debian:bullseye from archive.debian.org (glibc 2.31)"
if build_container_root armv7 linux/arm/v7 debian:bullseye "$BULLSEYE_PREPARE"; then
    finalize armv7 "$WORK/keysmash-raw" || failures=$((failures + 1))
else
    echo "==> linux-armv7: retrying with debian:bookworm (glibc 2.36)"
    if build_container_root armv7 linux/arm/v7 debian:bookworm "$BOOKWORM_PREPARE"; then
        finalize armv7 "$WORK/keysmash-raw" || failures=$((failures + 1))
    else
        failures=$((failures + 1))
    fi
fi

echo
echo "Release files in $OUT:"
ls -l "$OUT" || true
if [ "$failures" -gt 0 ]; then
    echo "release: $failures architecture(s) failed" >&2
    exit 1
fi
echo "release complete"
