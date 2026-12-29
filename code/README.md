# keysmash

A small native C program that plays a keyboard typing sound whenever you type. It
includes built-in sound packs (default: **Real Oreo Soft**) and lets you import and
select your own sound. It has no window, tray icon, Python runtime, or systemd
service. One codebase builds native executables for **Linux, Windows, and macOS**
that share the same sound packs, the same payload format, and the same commands.

## Source layout

The sources are grouped by operating system:

```
src/
  main.c           portable command line and run loop
  common/          portable core shared by every OS
    audio.c        miniaudio playback mixer (WASAPI / PulseAudio / CoreAudio)
    pack.c         sound pack loading (Mechvibes-style config.json)
    library.c      sound library, selection, volume, import
    payload.c      embedded sound-pack self-extraction
    platform.h     the thin OS abstraction used by the portable core
    keycodes.h     the shared evdev key space (packs are OS-independent)
    input.h        keyboard input interface
    control.h      single-instance lock, requests, autostart, spawn interface
  linux/           Linux backends: evdev + X11 input, flock/lock-file control,
                   XDG autostart, forked background instances
  windows/         Windows backends: WH_KEYBOARD_LL input, named-mutex and
                   named-event control, registry autostart, DETACHED_PROCESS
                   background instances, UTF-8 application manifest
  macos/           macOS backends: CGEventTap input, LaunchAgent autostart,
                   ~/Library storage, forked background instances
```

`make` detects the OS and compiles `src/common` plus the matching backend; cross
builds select the backend with `KEYSMASH_OS=windows` (or `macos`).

Everything that differs per OS is documented in that OS's own backend
README: [`src/linux/README.md`](src/linux/README.md),
[`src/windows/README.md`](src/windows/README.md), and
[`src/macos/README.md`](src/macos/README.md).

## Quick start

### Download (no compiler needed)

Prebuilt executables live in `executables/`, one folder per OS. Each file is a
complete keysmash: the program plus all built-in sounds inside one native
executable.

| Folder | Files | Runs on |
| --- | --- | --- |
| [`executables/linux/`](../executables/linux/) | `keysmash-2.0.0-linux-x86_64` | PCs and laptops (Intel/AMD), glibc 2.17+ (2014 and newer) |
| | `keysmash-2.0.0-linux-arm64` | Raspberry Pi 3/4/5 with a 64-bit OS, other ARM64 machines, glibc 2.17+ |
| | `keysmash-2.0.0-linux-armv7` | Raspberry Pi 2/3/4/5 with a 32-bit OS, other ARM boards, glibc 2.36+ (Raspberry Pi OS Bookworm, 2023, and newer) |
| [`executables/windows/`](../executables/windows/) | `keysmash-2.0.0-windows-x86_64.exe` | 64-bit Windows 7 and newer, fully statically linked |
| | `keysmash-2.0.0-windows-i686.exe` | 32-bit Windows 7 and newer |
| [`executables/macos/`](../executables/macos/) | `keysmash-2.0.0-macos-universal` | Every Mac from 2018 on (Apple Silicon + Intel) |
| | `keysmash-2.0.0-macos-arm64` / `keysmash-2.0.0-macos-x86_64` | Apple Silicon Macs / Intel Macs |

Pick the file for your machine, then:

```bash
chmod +x keysmash-2.0.0-linux-x86_64
./keysmash-2.0.0-linux-x86_64 run
```

That is the whole install. On first use the built-in sounds unpack to
`~/.local/share/keysmash/packs` (a few MB, once); after that every command
works exactly like a normal install. To run it from anywhere under the plain
name, move it into your PATH — the file name does not matter:

```bash
mv keysmash-2.0.0-linux-x86_64 ~/.local/bin/keysmash
keysmash run
```

- A newer executable refreshes the unpacked built-in sounds by itself. A
  directory installed with `make install` or filled by hand is never
  overwritten; to force a refresh, remove the packs directory and run
  keysmash again.
- Renaming or moving the file is fine: it locates itself through the OS
  (Linux `/proc/self/exe`, Windows `GetModuleFileName`, macOS
  `_NSGetExecutablePath`), and `keysmash autostart on` records the current
  path.

### Try it from source

You need a C compiler and GNU make. On Debian/Ubuntu:

```bash
sudo apt install build-essential
```

Then, from the `code` directory:

```bash
make -j
make test
./keysmash test     # play the selected sound once
./keysmash run      # play sounds as you type; press Ctrl+C to stop
```

### Install

From the `code` directory:

```bash
make install
```

This installs:

- `~/.local/bin/keysmash`
- `~/.local/share/keysmash/packs/` with the bundled sound packs

If the `keysmash` command is not found, add `~/.local/bin` to your `PATH`:

```bash
export PATH="$HOME/.local/bin:$PATH"
```

Add that line to your shell profile (for example `~/.bashrc` or `~/.profile`) to
keep it for new terminals.

Start using it:

```bash
keysmash list       # * marks the active sound
keysmash start      # start in the background
keysmash test       # play the active sound once
```

`keysmash start` returns immediately. To have it start automatically at login:

```bash
keysmash autostart on
```

After that, log in and type normally; there is nothing to keep open. The autostart
entry is `~/.config/autostart/keysmash.desktop` (or
`$XDG_CONFIG_HOME/autostart/keysmash.desktop`) and records the full path of the
`keysmash` executable. Run `keysmash autostart on` again if you move the executable.

`make install` replaces the bundled packs, so removed built-in sounds do not linger.
It keeps your imported sounds, selected sound, and volume setting. To see the full
build commands, run `make V=1 install`.

### Uninstall

```bash
keysmash uninstall
```

One command: it stops the running instance, removes the login autostart
entry, the sounds (`~/.local/share/keysmash`), the settings
(`~/.config/keysmash`), and the installed program (`~/.local/bin/keysmash`).
Nothing is kept. To remove only the executable and the bundled packs while
keeping imported sounds and configuration, run `make uninstall` from the
`code` directory instead.

## Everyday use

Common tasks:

```bash
keysmash list                    # list built-in and imported sounds
keysmash select "Deep Thock"     # switch to another sound
keysmash volume                  # show the current volume
keysmash volume 65               # set volume to 65%
keysmash volume 100              # normal (pack default)
keysmash volume 150              # louder than normal
keysmash volume 0                # mute
keysmash test                    # play the selected sound once
keysmash status                  # check whether the background process is running
keysmash stop                    # stop the background process
```

- `select NAME` accepts a display name or ID. The change takes effect immediately
  in a running instance and is saved for later.
- `volume [PERCENT]` sets the overall volume, which multiplies the selected pack's
  gain. Use a whole number from `0` to `400000`, with an optional trailing `%`.
  `100%` is the pack's normal level, not the maximum. `0` mutes, `1`–`99%` make it
  quieter, and values above `100%` boost it louder (and may clip on loud peaks).
  Decimals such as `65.5` are rejected. Changes apply immediately to a running
  instance.
- The selected sound and volume are saved in
  `${XDG_CONFIG_HOME:-$HOME/.config}/keysmash/config` as `selected=<id>` and
  `volume=<percent>`.
- Removing the selected imported sound resets the selection to the default pack,
  both on disk and in a running instance. Importing a sound does not change the
  selection.
- A running instance is detected through a locked PID file, so calling `start`
  twice will not double the sounds.

### Command reference

| Command | What it does |
| --- | --- |
| `keysmash run [--pack DIR]` | Run in the foreground; Ctrl+C stops |
| `keysmash start [--pack DIR]` | Start in the background |
| `keysmash stop` | Stop the background process |
| `keysmash restart [--pack DIR]` | Restart the background process |
| `keysmash status` | Print running/stopped; exits 0 when running and 3 when stopped |
| `keysmash test [--pack DIR]` | Play the selected sound once without monitoring the keyboard |
| `keysmash list` | List built-in and imported sounds; `*` marks the selected one |
| `keysmash select NAME` | Select a sound by name or ID |
| `keysmash volume [PERCENT]` | Show or set overall volume (`100%` = normal, above `100%` = louder) |
| `keysmash import FILE [--name NAME]` | Import a WAV, OGG, MP3, or FLAC sound |
| `keysmash remove NAME` | Remove an imported sound by name or ID |
| `keysmash autostart on\|off` | Create or remove the login autostart entry |
| `keysmash uninstall` | Stop keysmash and remove sounds, settings, autostart, and the installed program |
| `keysmash version` | Print the version |

## Sounds

### Built-in packs

| Name | ID | Gain |
| --- | --- | --- |
| Real Oreo Soft (default) | `oreo` | 1.0 |
| Real Red Soft | `red` | 1.0 |
| Real Topre Soft | `topre` | 1.0 |
| ASMR Cream | `asmr-cream` | 0.6 |
| Deep Thock | `deep-thock` | 0.6 |
| Velvet Deep | `velvet-deep` | 0.6 |
| Wooden Keys | `wooden-keys` | 0.6 |

See [`../packs/README.md`](../packs/README.md) for file layout details.

### Import your own sound

`keysmash import FILE` accepts one WAV, OGG, MP3, or FLAC file and applies it to
every supported typing key. `--name NAME` sets the display name; otherwise the
filename without its extension is used. The ID shown by `list` is a lowercase slug
of the name.

- The audio must decode correctly and contain audible sound. Empty, silent, and
  invalid files are rejected.
- Audio is limited to **5 seconds**, and source files to 32 MiB.
- M4A/AAC is not supported; convert it to WAV, OGG, MP3, or FLAC first.
- Imported sounds are copied to
  `${XDG_DATA_HOME:-$HOME/.local/share}/keysmash/sounds/<id>/` with a generated
  `config.json`.
- `keysmash remove NAME` removes only imported sounds. Built-in packs cannot be
  removed.

### Custom sound packs

`keysmash run`, `start`, `restart`, and `test` accept `--pack DIR` to load a complete
per-key V2 sound pack instead of the selected library sound. You can also set
`KEYSMASH_PACK=DIR`. `config.json` uses the Mechvibes-style V2 single-file format:

- `name` and `audio_file` are read from the top level.
- Each entry under `definitions` maps a browser key name such as `KeyA`, `Enter`, or
  `NumpadDecimal` to the first `[start_ms, end_ms]` timing pair.
- `options.recommended_volume` sets the pack's voice gain (clamped to 0.0–1.0,
  default 0.9). `keysmash volume` multiplies this gain.
- Unsupported key names are ignored, and unknown physical keys stay silent.
- WAV, OGG, MP3, and FLAC audio are supported. Key-release timings and
  `random_pitch` are not used.

## Keyboard access

Per-OS details live in each backend's README —
[Linux](src/linux/README.md), [Windows](src/windows/README.md), and
[macOS](src/macos/README.md). In short:

**Linux.** `keysmash` first tries Linux `evdev` (`/dev/input/event*`). If it can read
a keyboard there, it uses `evdev` on both X11 and Wayland. If `evdev` is not
readable, it falls back to X11 XRecord when `DISPLAY` is set (no extra permissions,
but it needs `libXtst.so.6` and does not work in a Wayland session). To enable the
lower-overhead `evdev` path, add your user to the `input` group, then log out and
back in:

```bash
sudo usermod -a -G input "$USER"
```

Membership in `input` grants read access to input devices, so this is a real
permission change. To check the active backend, run `keysmash run` or
`keysmash start`; it prints `evdev` or `X11`. If `keysmash` is already running,
`keysmash restart` uses the updated permissions.

**Windows.** A `WH_KEYBOARD_LL` low-level keyboard hook hears keystrokes in every
app with no administrator rights and no drivers. `keysmash run` reports
"Windows keyboard hook input". Only one instance can hold the hook at a time —
which the single-instance lock already enforces.

**macOS.** A CoreGraphics event tap hears keystrokes in every app. macOS requires
the user to trust the program first: on the first run it asks to monitor the
keyboard, and you approve keysmash under System Settings → Privacy & Security →
Input Monitoring (older systems: Accessibility). `keysmash run` prints
"macOS event tap input" once access is granted, and a clear instruction while
it is not.

## Where things are stored

| | Linux | Windows | macOS |
| --- | --- | --- | --- |
| Built-in and imported sounds | `~/.local/share/keysmash` | `%LOCALAPPDATA%\keysmash` | `~/Library/Application Support/keysmash` |
| Selection and volume settings | `~/.config/keysmash` | `%APPDATA%\keysmash` | `~/Library/Preferences/keysmash` |
| Runtime (PID) file | `$XDG_RUNTIME_DIR` or `/tmp` | `%TEMP%` | `$TMPDIR` or `/tmp` |
| Login autostart | `~/.config/autostart/keysmash.desktop` | registry Run value (HKCU) | `~/Library/LaunchAgents/com.keysmash.keysmash.plist` |

The `KEYSMASH_DATA_DIR`, `KEYSMASH_CONFIG_DIR`, and `KEYSMASH_RUNTIME_DIR`
environment overrides work on every OS.

## Small and light

`keysmash` is a single native executable of about 300 KiB, with no Python, Electron,
or browser runtime. The downloadable executable is about 2.5 MB because all seven
sound packs are embedded inside it. A running instance uses roughly 7–9 MiB of
memory. On the development machine (X11 with PipeWire's PulseAudio interface),
the audio period was 256 frames at 48 kHz, or 5.3 ms. Actual key-to-sound latency
depends on the audio server, desktop session, and hardware.

## Build and test

Building requires only a C compiler and GNU make; X11 headers are vendored with the
source and the OS is detected automatically. From the `code` directory:

```bash
make -j            # build ./keysmash (keysmash.exe on Windows)
make test          # config, library, import, CLI, and payload tests
make test-live     # optional: real audio device and live update tests
make test-input    # optional (Linux): inject a test key through X11
./keysmash test    # play the selected sound through the real audio device
```

Per platform:

- **Linux**: any distribution with GCC or Clang. Tests also exercise real
  WAV/FLAC/MP3 import decoding when `gst-launch-1.0` is available.
- **Windows**: cross-compile from Linux with mingw-w64
  (`gcc-mingw-w64-x86_64` / `gcc-mingw-w64-i686`) using
  `make KEYSMASH_OS=windows CROSS=x86_64-w64-mingw32- keysmash.exe`, or build
  natively from an MSYS2 MinGW shell with `make KEYSMASH_OS=windows`. The
  result is fully statically linked. `code/tools/test-windows.sh` is an
  optional verification harness that runs the full functional suite against
  a built `.exe` through wine — the build and the executables themselves
  are native and never involve wine.
- **macOS**: on a Mac with Xcode Command Line Tools
  (`xcode-select --install`), plain `make -j` links against CoreGraphics,
  CoreAudio, and CoreFoundation.

Object files for each platform build into `build/<os>/`, so several platforms
can be built from one tree without interference.

- Build and install steps show a single updating progress line with percentage and
  step count. Use `make V=1 ...` to print the full commands.
- `make test` runs with temporary XDG directories and does not touch your real
  sounds or configuration. When `gst-launch-1.0` and/or `flac` are available, it
  also tests real WAV, FLAC, and MP3 import decoding; otherwise those cases are
  skipped.
- `make test-live` requires a working audio device and X11 or readable `evdev`
  input. It checks volume and selection updates while the program is running.
- `make test-input` requires `xdotool` and an active X11 session. It injects F24,
  which the bundled packs do not map.
- Run `make strip` to strip `./keysmash`; `make install` always installs a stripped
  copy.

## Release executables

`make release-*` builds the downloadable single-file executables into
`../executables/<os>/`. Every file embeds all built-in sound packs; on first
run it unpacks them and then behaves like a normal install. The payload
format (program image + packs + trailer) is identical on all three OSes —
trailing data after the native program image is ignored by the ELF, PE, and
Mach-O loaders alike.

| Target | Output | Where it can run |
| --- | --- | --- |
| `make release` | `executables/linux/` ×3 (x86_64, arm64, armv7) | any Linux host with Docker (old-glibc images, so one file runs everywhere) |
| `make release-local` | `dist/` for this machine | no Docker needed |
| `make release-windows` | `executables/windows/` ×2 (x86_64.exe, i686.exe) | any Linux host with mingw-w64; wine, when present, only runs an optional smoke test |
| `make release-macos` | `executables/macos/` ×3 (arm64, x86_64, universal) | **on a Mac only** — Apple's compiler and SDK are not licensed to run elsewhere |

The Linux builds happen inside Docker against old glibc versions, so one file
runs on old and new distributions alike; end users never need Docker. The
first release also downloads the build images (about 1 GB) and, if needed,
enables Docker's ARM emulation once.

The Windows builds are fully static (no Visual C++ runtime needed) and embed
a manifest that puts the process on the UTF-8 code page, so paths with any
characters work everywhere. The executables import only Windows' own system
DLLs and are native in every respect; on this Linux development machine they
are functionally verified through the optional wine harness
(`tools/test-windows.sh`), which executes the same native binaries — Windows
users never need wine.

The macOS builds need a Mac because Apple licenses its toolchain and SDK for
Apple hardware only. `make release-macos` (which first runs the test suite)
builds arm64 and x86_64 natively, merges a universal binary with `lipo`, and
smoke-tests the native architecture. The `build.yml` GitHub workflow does
exactly this on GitHub's macOS runners and attaches the files to every push,
which is the easiest way to produce the macOS executables without owning a
Mac.
