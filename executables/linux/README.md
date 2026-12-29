# Linux executables

Each file here is a complete keysmash: the program plus every built-in sound
pack inside one native executable, ready to run without a compiler, installer,
or any other setup.

| File | Runs on |
| --- | --- |
| `keysmash-*-linux-x86_64` | PCs and laptops (Intel/AMD), glibc 2.17 or newer (2014+) |
| `keysmash-*-linux-arm64` | Raspberry Pi 3/4/5 with a 64-bit OS, and other ARM64 machines, glibc 2.17 or newer |
| `keysmash-*-linux-armv7` | Raspberry Pi 2/3/4/5 with a 32-bit OS, and other ARM boards, glibc 2.36 or newer (Raspberry Pi OS Bookworm, 2023, and newer) |

Every file is completely self-contained: the program and all built-in sounds
in one executable. Pick your file, and nothing else is needed.

## Use

Pick the file for your machine, make it executable, and run it:

```bash
chmod +x keysmash-2.0.0-linux-x86_64
./keysmash-2.0.0-linux-x86_64 run
```

Typing now plays sounds. Press Ctrl+C to stop. On first use the built-in
sounds unpack to `~/.local/share/keysmash/packs` (a few MB, once); everything
else works like a normal install: `select`, `volume`, `import`, `start`, and
`autostart`.

To run it as a command from anywhere, move it to `~/.local/bin` under any
name (`mv keysmash-2.0.0-linux-x86_64 ~/.local/bin/keysmash`) — the program
does not depend on its file name. See [`code/README.md`](../../code/README.md)
for the full command reference.

Windows and macOS executables will live in sibling `windows/` and `macos/`
folders once they are available.
