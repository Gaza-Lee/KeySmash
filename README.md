# keysmash

**Every keypress deserves a sound.**

keysmash plays a real mechanical-keyboard sound for every key you press,
everywhere you type — any app, any terminal, any browser. It is one small
native program with no window, no tray icon, no Python, no Electron, and no
background service to babysit. Just typing sounds.

- **Real switch sounds** — seven packs recorded from real keyboards: Real
  Oreo Soft (default), Real Red Soft, Real Topre Soft, ASMR Cream, Deep
  Thock, Velvet Deep, and Wooden Keys. Import your own WAV, OGG, MP3, or
  FLAC too, or drop in a Mechvibes-style sound pack.
- **Works everywhere** — Linux (X11 and Wayland), Windows, and macOS,
  system-wide, in every app.
- **Small and fast** — one ~2.5 MB file, about 8 MB of memory while
  running, sounds within a few milliseconds of the keystroke.
- **Plays well with others** — runs in the background, starts at login if
  you want, and one command removes it completely.

One program, three platforms, identical sound packs: Linux, Windows 7+, and
macOS. The same sound pack files work on all of them.

## Get keysmash

### 1. One command — nothing else to install

Every release is a single, complete executable: the program **and** all the
sounds inside one file. Open a terminal and run:

```bash
# Skip this if you already downloaded the executable.
curl -fsSL https://raw.githubusercontent.com/Gaza-Lee/KeySmash/main/install.sh | sh
```

The script checks your operating system and CPU — Linux, Windows, or
macOS — reports every step, and installs the matching file as
`~/.local/bin/keysmash` (`keysmash.exe` on Windows). Then:

```bash
keysmash run          # try it in the foreground (Ctrl+C stops)
keysmash start        # or keep it running in the background now
keysmash autostart on # start automatically at login
```

Type something. It sounds. `keysmash status` checks whether it is running,
`keysmash list` shows the sounds, and `keysmash stop` stops the background
sounds.

### 2. By hand, with the single executable

Skip the script if you already downloaded the file. Pick yours from
[`executables/linux/`](executables/linux/):
| File | For |
| --- | --- |
| `keysmash-2.0.0-linux-x86_64` | PCs and laptops (Intel/AMD) |
| `keysmash-2.0.0-linux-arm64` | Raspberry Pi 3/4/5 with a 64-bit OS, other ARM64 machines |
| `keysmash-2.0.0-linux-armv7` | Raspberry Pi 2/3/4/5 with a 32-bit OS (Raspberry Pi OS Bookworm or newer) |

Make it runnable and start it, right where it landed (usually your
Downloads folder):

```bash
chmod +x keysmash-2.0.0-linux-x86_64
./keysmash-2.0.0-linux-x86_64 run
```

On its first run it unpacks the sounds to `~/.local/share/keysmash` (a few
MB, once) and then behaves like a normal installation. To use it as a plain
command from anywhere, move it into your PATH — any name works:

```bash
mv keysmash-2.0.0-linux-x86_64 ~/.local/bin/keysmash
keysmash start            # run in the background while you work
keysmash autostart on     # start automatically at login
```

No compiler, no installer, no dependencies.

### Windows and macOS

The same single-file executables live in
[`executables/windows/`](executables/windows/) and
[`executables/macos/`](executables/macos/):

- **Windows** (Windows 7 and newer): one command in PowerShell —

  ```powershell
  iwr https://raw.githubusercontent.com/Gaza-Lee/KeySmash/main/install.ps1 -UseBasicParsing | iex
  ```

  It installs to `%LOCALAPPDATA%\Programs\keysmash` and adds that folder to
  your PATH. Git Bash users can `sh install.sh` instead, or simply run the
  downloaded `keysmash-2.0.0-windows-x86_64.exe run` from a Command Prompt.
  Sounds unpack to `%LOCALAPPDATA%\keysmash`; `autostart on` uses the
  registry.
- **macOS**: one command from anywhere —

  ```sh
  curl -fsSL https://raw.githubusercontent.com/Gaza-Lee/KeySmash/main/install.sh | sh
  ```

  (or `sh install.sh` from a checkout — it picks Apple Silicon, Intel, or
  the universal file). Approve keysmash once under System Settings →
  Privacy & Security → Input Monitoring so it can hear the keyboard.

Everyday commands (`start`, `stop`, `select`, `volume`, `import`,
`autostart`, `uninstall`, …) are identical on all three platforms; only the
storage locations differ. See the README in each folder for the specifics.

### 3. Build it from source

If you would rather build it yourself, you need a C compiler and GNU make.
The build auto-detects your OS:

```bash
cd code
make -j
make install
```

The full developer documentation — building, the test suite, custom sound
packs, and how the single-file executables are made — lives in
[`code/README.md`](code/README.md).

## Everyday use

| Command | What it does |
| --- | --- |
| `keysmash run` | Play sounds while typing (Ctrl+C stops) |
| `keysmash start` / `stop` / `status` | Run in the background |
| `keysmash test` | Play the selected sound once |
| `keysmash list` | List every installed sound |
| `keysmash select "Deep Thock"` | Switch to another sound |
| `keysmash volume 65` | Set the volume (100 = normal) |
| `keysmash import song.ogg` | Use your own sound for every key |
| `keysmash autostart on` | Start automatically at login |
| `keysmash uninstall` | Remove sounds, settings, autostart, and the program |

Your chosen sound and volume are remembered in `~/.config/keysmash`. A
running instance picks up changes immediately — switch sounds or adjust the
volume without restarting it.

### Keyboard access

On most desktops keysmash just works. If no sound plays on Wayland, your
user may need read access to the keyboard devices:

```bash
sudo usermod -a -G input "$USER"
```

Log out and back in once after that. Details are in
[`code/README.md`](code/README.md).
