# macOS executables

Each file here is a complete keysmash: the program plus every built-in sound
pack inside one native executable, ready to run without a compiler, installer,
or any other setup — the same single-file design as the Linux and Windows
releases.

| File | Runs on |
| --- | --- |
| `keysmash-*-macos-universal` | Every Mac from 2018 on (Apple Silicon and Intel) |
| `keysmash-*-macos-arm64` | Apple Silicon Macs (M1/M2/M3/M4) |
| `keysmash-*-macos-x86_64` | Intel Macs |

## Building these files

Apple's compiler and SDK are licensed for use on Apple hardware only, so
macOS executables cannot be cross-compiled from Linux. They are built on a
Mac — with nothing but the stock tools:

```bash
xcode-select --install     # once, if Xcode Command Line Tools are missing
cd code
make test                  # runs the full test suite
make release-macos         # builds all three files into ../executables/macos/
```

The `build.yml` workflow in `.github/workflows/` does the same on GitHub's
macOS runners and attaches the files to every push, so the executables
appear here automatically.

## Install from the terminal

One command, no compiler, no Xcode needed:

```sh
curl -fsSL https://raw.githubusercontent.com/Gaza-Lee/KeySmash/main/install.sh | sh
```

It checks your Mac's CPU (Apple Silicon, Intel, or the universal file as a
fallback), downloads the matching executable, installs it as
`~/.local/bin/keysmash`, clears the quarantine attribute, verifies it runs,
and prints how to put `~/.local/bin` on your PATH.

## Use

Pick the file for your Mac, make it executable, and run it:

```bash
chmod +x keysmash-2.0.0-macos-universal
./keysmash-2.0.0-macos-universal run
```

Typing now plays sounds; press `Ctrl+C` to stop. On first use the built-in
sounds unpack to `~/Library/Application Support/keysmash/packs` (a few MB,
once); after that every command works normally.

To run it as a command from anywhere, move it into `~/bin` or
`/usr/local/bin` under any name. `keysmash autostart on` installs a
LaunchAgent so keysmash starts at login.

Two one-time macOS approvals:

- **Keyboard access**: the first `run` or `start` shows *"keysmash would
  like to monitor keyboard input"* — approve it under System Settings →
  Privacy & Security → Input Monitoring (on older systems, Accessibility).
- **Gatekeeper**: because the executables are not notarized, the first start
  may be blocked. Either right-click the file → *Open*, or run
  `xattr -d com.apple.quarantine keysmash-2.0.0-macos-*` once after
  downloading.

See [`code/README.md`](../../code/README.md) for the full command reference
and the macOS-specific details.
