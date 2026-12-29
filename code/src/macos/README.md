# macOS backend

This folder implements the three platform interfaces declared in
`src/common` — `platform.h`, `input.h`, and `control.h` — for macOS.
Everything else in keysmash is portable C shared with the
[Linux](../linux/README.md) and [Windows](../windows/README.md) backends.

## Keyboard input (`input.c`)

A CoreGraphics event tap (`CGEventTapCreate` on `kCGSessionEventTap`,
listening for key-down and key-up) observes keystrokes in every
application. The tap runs on a dedicated thread with its own
CoreFoundation run loop; events are translated from the Mac virtual keys
(the `kVK_*` values from HIToolbox) into the shared evdev key space
(`src/common/keycodes.h`) and pushed to the lock-free audio mixer.
Auto-repeat is filtered by tracking held keys, and a tap that the system
disabled after a slow callback is re-enabled automatically.

macOS requires the user to trust the program before it can listen: on the
first run the system shows *"keysmash would like to monitor keyboard
input"*, and the tap starts only after keysmash is allowed under System
Settings → Privacy & Security → Input Monitoring (older systems:
Accessibility). Until then `run`/`start` print exactly that instruction.

## Instance control (`control.c`)

The same design as the Linux backend, with two macOS differences:

- The single-instance lock is a `flock()` PID file
  (`keysmash-<uid>.pid`) in the per-user `$TMPDIR` (or `/tmp`), and
  requests from other keysmash processes arrive as Unix signals
  (`SIGUSR1` reload, `SIGWINCH` volume, `SIGINT`/`SIGTERM` stop).
- Login autostart installs a LaunchAgent at
  `~/Library/LaunchAgents/com.keysmash.keysmash.plist` (`RunAtLoad`)
  that runs `<exe> start` at login, instead of an XDG `.desktop` entry.

`keysmash start` forks a `setsid()` child that reports its `OK ...` /
`ERR ...` startup line through a pipe, like Linux (macOS has no `pipe2`,
so the close-on-exec flag is set with `fcntl`).

## Paths (`platform.c`)

Sounds and the unpacked built-in packs live in
`~/Library/Application Support/keysmash`, settings in
`~/Library/Preferences/keysmash`. An explicitly set `XDG_DATA_HOME` or
`XDG_CONFIG_HOME` is honored the same way as on Linux — the test suite
isolates through them, and users who set them expect them to be respected;
`~/Library` remains the default. The executable locates itself through
`_NSGetExecutablePath` + `realpath`, so renaming or moving the file is
fine. Uninstall removes the program from the conventional locations
(`~/.local/bin`, `~/bin`, `/usr/local/bin`) but never from a source tree.

## Build

Apple's compiler and SDK are licensed for Apple hardware only, so this
backend cannot be built on Linux — it is built on a Mac, natively:

```sh
xcode-select --install   # once, for the Command Line Tools
cd code
make test                # full suite runs on macOS too
make release-macos       # arm64 + x86_64 + lipo-merged universal
```

`make` links against CoreGraphics, Carbon, CoreAudio, AudioToolbox, and
CoreFoundation. `release-macos` builds each architecture with
`clang -arch`, merges the universal file with `lipo`, embeds the sound
packs, and smoke-tests the native slice; the `build.yml` workflow does
the same on GitHub's macOS runners. The executables are not notarized,
so first-time users may need `xattr -d com.apple.quarantine <file>` or
right-click → Open.
