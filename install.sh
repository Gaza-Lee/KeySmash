#!/bin/sh
# keysmash one-command installer.
#
# Checks the operating system and CPU this machine is running, picks the
# matching prebuilt executable, and installs it as ~/.local/bin/keysmash
# (keysmash.exe on Windows). Every step is reported as it happens, and the
# download shows a progress bar when the terminal supports one. The program
# and all its sounds are inside the single file; nothing else is needed.
#
# The executable comes from a checkout of this repository when one is
# present, and from GitHub otherwise.
#
# Run it directly:
#   sh install.sh
# Or from anywhere:
#   curl -fsSL <raw url>/install.sh | sh
#
# Overrides: KEYSMASH_REPO=owner/name, KEYSMASH_BRANCH=branch.

set -eu

REPO=${KEYSMASH_REPO:-Gaza-Lee/KeySmash}
BRANCH=${KEYSMASH_BRANCH:-main}
VERSION=2.0.0
KERNEL=$(uname -s)
MACHINE=$(uname -m)

step()
{
    printf '==> %s\n' "$1"
}

fail()
{
    printf 'install.sh: %s\n' "$1" >&2
    exit 1
}

# --- 1. What is this machine? ------------------------------------------------

step "System: $KERNEL $MACHINE"

case $KERNEL in
    Linux) os=linux ;;
    Darwin) os=macos ;;
    MINGW*|MSYS*|CYGWIN*) os=windows ;;
    *)
        fail "no prebuilt keysmash for $KERNEL. Pick a file manually from executables/ at https://github.com/$REPO, or build from source (code/README.md)."
        ;;
esac

case $MACHINE in
    x86_64|amd64) cpu=x86_64 ;;
    aarch64|arm64) cpu=arm64 ;;
    armv7l|armv6l) cpu=armv7 ;;
    i686|i386|i486|i586) cpu=i686 ;;
    *)
        fail "no prebuilt keysmash for a $MACHINE machine. Pick a file manually from executables/ at https://github.com/$REPO."
        ;;
esac

case $os in
    linux) pretty="Linux $cpu" ;;
    macos) pretty="macOS $cpu" ;;
    windows) pretty="Windows $cpu" ;;
esac

# Candidate file names, best match first. macOS falls back to the
# universal file that runs on both Apple Silicon and Intel.
case $os in
    linux) candidates="keysmash-$VERSION-linux-$cpu" ;;
    windows) candidates="keysmash-$VERSION-windows-$cpu.exe" ;;
    macos) candidates="keysmash-$VERSION-macos-$cpu keysmash-$VERSION-macos-universal" ;;
esac

if [ "$os" = windows ]; then
    DEST=$HOME/.local/bin/keysmash.exe
else
    DEST=$HOME/.local/bin/keysmash
fi

# --- 2. Fetch the executable -------------------------------------------------

human_size()
{
    awk -v bytes="$1" 'BEGIN {
        if (bytes >= 1048576) printf "%.1f MB", bytes / 1048576;
        else if (bytes >= 1024) printf "%.0f KB", bytes / 1024;
        else printf "%d bytes", bytes + 0;
    }'
}

# Downloads with a progress bar when stderr is a terminal, quietly otherwise.
fetch()
{
    if command -v curl >/dev/null 2>&1; then
        if [ -t 2 ]; then
            curl -fL --progress-bar --connect-timeout 15 -o "$1" "$2"
        else
            curl -fsSL --connect-timeout 15 -o "$1" "$2"
        fi
    elif command -v wget >/dev/null 2>&1; then
        if [ -t 2 ]; then
            wget -q --show-progress --timeout=15 -O "$1" "$2"
        else
            wget -q --timeout=15 -O "$1" "$2"
        fi
    else
        fail "need curl or wget to download keysmash."
    fi
}

# A checkout of this repository can install without any network access.
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" 2>/dev/null && pwd) || script_dir=.

mkdir -p "${DEST%/*}"
temporary="$DEST.new.$$"

cleanup()
{
    if [ -n "$temporary" ]; then
        rm -f "$temporary"
    fi
}
trap cleanup EXIT HUP INT TERM

chosen=
for candidate in $candidates; do
    if [ -f "$script_dir/executables/$os/$candidate" ]; then
        chosen=$candidate
        break
    fi
done

if [ -n "$chosen" ]; then
    bytes=$(wc -c < "$script_dir/executables/$os/$chosen" | tr -d ' \t')
    step "Copying $chosen ($(human_size "$bytes")) from a local checkout"
    cp "$script_dir/executables/$os/$chosen" "$temporary"
else
    for candidate in $candidates; do
        url="https://raw.githubusercontent.com/$REPO/$BRANCH/executables/$os/$candidate"
        step "Downloading $candidate from $REPO"
        if fetch "$temporary" "$url"; then
            chosen=$candidate
            break
        fi
        rm -f "$temporary"
        printf '    %s is not available, trying the next candidate\n' "$candidate" >&2
    done
    if [ -z "$chosen" ]; then
        fail "could not find a prebuilt keysmash for $pretty. Pick a file manually from https://github.com/$REPO/tree/$BRANCH/executables/$os, or build from source (code/README.md)."
    fi
    bytes=$(wc -c < "$temporary" | tr -d ' \t')
    step "Downloaded $chosen ($(human_size "$bytes"))"
fi

chmod +x "$temporary"

# --- 3. Install and verify ---------------------------------------------------

if [ -e "$DEST" ]; then
    step "Replacing the existing $DEST"
fi
step "Installing to $DEST"
mv -f "$temporary" "$DEST"
temporary=

# A binary can arrive flagged by the browser even when fetched with curl;
# clear the quarantine bit so macOS lets it run.
if [ "$os" = macos ]; then
    xattr -d com.apple.quarantine "$DEST" 2>/dev/null || true
fi

step "Verifying the installation"
if ! output=$("$DEST" version 2>&1); then
    reason="the installed executable did not run."
    if [ "$os" = macos ]; then
        reason="$reason If macOS blocked it, run: xattr -d com.apple.quarantine '$DEST'"
    fi
    fail "$reason"
fi
printf '    %s\n' "$output"

step "Installed: $DEST ($chosen)"
case ":$PATH:" in
    *":$HOME/.local/bin:"*) ;;
    *)
        echo "Note: ~/.local/bin is not in your PATH. Add it to run 'keysmash' as a command."
        if [ "$os" = macos ]; then
            echo "      Add this line to ~/.zshrc (or ~/.bashrc), then open a new terminal:"
            echo "          export PATH=\"\$HOME/.local/bin:\$PATH\""
        fi
        ;;
esac
if [ "$os" = macos ]; then
    echo "Note: the first 'keysmash run' asks macOS to allow keyboard input (System Settings -> Privacy & Security -> Input Monitoring)."
fi
if [ "$os" = windows ]; then
    echo "Note: Windows SmartScreen may ask once before running the new executable (More info -> Run anyway)."
fi
echo "Run 'keysmash run' to hear it, 'keysmash autostart on' to keep it."
