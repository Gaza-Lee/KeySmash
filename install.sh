#!/bin/sh
# keysmash one-command installer.
#
# Detects this machine's architecture, then either copies the executable
# from a checkout of this repository or downloads it from GitHub, and
# installs it as ~/.local/bin/keysmash. The program and all its sounds are
# inside the single file; nothing else is needed.
#
# Run it directly:
#   sh install.sh
# Or from anywhere:
#   curl -fsSL <raw url>/install.sh | sh
#
# Override the repository with KEYSMASH_REPO=owner/name.

set -eu

REPO=${KEYSMASH_REPO:-Gaza-Lee/KeySmash}
VERSION=2.0.0
DEST=$HOME/.local/bin/keysmash

case $(uname -m) in
    x86_64) arch=x86_64 ;;
    aarch64|arm64) arch=arm64 ;;
    armv7l|armv6l) arch=armv7 ;;
    *)
        echo "install.sh: no keysmash build for this machine ($(uname -m))." >&2
        echo "Pick a file manually from executables/linux/ in the repository." >&2
        exit 1
        ;;
esac

name="keysmash-$VERSION-linux-$arch"
url="https://raw.githubusercontent.com/$REPO/main/executables/linux/$name"

fetch()
{
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL -o "$1" "$2"
    elif command -v wget >/dev/null 2>&1; then
        wget -qO "$1" "$2"
    else
        echo "install.sh: need curl or wget to download keysmash." >&2
        exit 1
    fi
}

mkdir -p "${DEST%/*}"

# A checkout of this repository can install without any network access.
if [ -f "executables/linux/$name" ]; then
    cp "executables/linux/$name" "$DEST"
else
    temporary=$(mktemp)
    trap 'rm -f "$temporary"' EXIT HUP INT TERM
    if ! fetch "$temporary" "$url"; then
        echo "install.sh: could not download $name from $REPO." >&2
        exit 1
    fi
    mv "$temporary" "$DEST"
    trap - EXIT HUP INT TERM
fi
chmod +x "$DEST"

echo "Installed $DEST ($name)."
case ":$PATH:" in
    *":$HOME/.local/bin:"*) ;;
    *) echo "Note: ~/.local/bin is not in your PATH. Add it to run 'keysmash' as a command." ;;
esac
echo "Run 'keysmash run' to hear it, 'keysmash autostart on' to keep it."
