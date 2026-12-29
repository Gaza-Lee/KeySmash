# Windows backend

This folder implements the three platform interfaces declared in
`src/common` — `platform.h`, `input.h`, and `control.h` — for Windows 7
and newer. Everything else in keysmash is portable C shared with the
[Linux](../linux/README.md) and [macOS](../macos/README.md) backends.

## Keyboard input (`input.c`)

A `WH_KEYBOARD_LL` low-level keyboard hook hears keystrokes in every
application, with no administrator rights and no drivers. Windows delivers
the hook on a thread that owns a message queue, so `input_open` starts one
dedicated thread that installs the hook and pumps messages. Key events are
translated from virtual-key codes into the shared evdev key space
(`src/common/keycodes.h`) and pushed to the lock-free audio mixer from the
hook thread. Auto-repeat is filtered by tracking which keys are currently
held; numpad Enter is told apart from the main Enter through the
`LLKHF_EXTENDED` flag.

## Instance control (`control.c`)

- **Single-instance lock**: the named mutex `Local\keysmash.lock` (one per
  login session), with the PID kept in `%TEMP%\keysmash.pid` for
  `status`.
- **Requests from other keysmash processes**: the named auto-reset events
  `Local\keysmash.stop`, `Local\keysmash.reload`, and
  `Local\keysmash.volume`. Ctrl+C arrives through a console control
  handler that sets the same stop event.
- **Login autostart**: the per-user registry Run value
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`, no administrator
  rights needed.
- **Background start**: `CreateProcessW` with `DETACHED_PROCESS` re-runs
  `<exe> run --pack DIR` with its stdout/stderr on a pipe; the parent
  reads the `OK ...`/`ERR ...` first line. A detached child (no console)
  reports through that stdout pipe via `control_startup_fd()`.
- **Uninstall**: deletes the running `.exe` when Windows allows it and
  otherwise schedules the deletion at the next restart with
  `MoveFileEx(MOVEFILE_DELAY_UNTIL_REBOOT)`.

## Paths and text (`platform.c`, `keysmash.rc`, `keysmash.manifest`)

Sounds in `%LOCALAPPDATA%\keysmash`, settings in `%APPDATA%\keysmash`,
runtime files in `%TEMP%` (all overridable with the `$KEYSMASH_*`
variables). All file I/O is UTF-8: the manifest embedded through
`keysmash.rc` puts Windows 10 1903 and newer on the UTF-8 code page, so
the ANSI CRT and Win32 calls used throughout accept any path. Binary-safe
opens use `O_BINARY` (through `PLAT_BINARY` in `platform.h`) — without it
the CRT would translate bytes and corrupt audio files and the embedded
payload.

## Build and test

The build is pure native cross-compilation: mingw-w64 emits a Windows PE
executable directly, and nothing in the build or in the shipped
executables involves wine. The release files import only the Windows
system DLLs that ship with Windows itself (kernel32, user32, advapi32,
msvcrt) and are otherwise fully static — they run on real Windows
as-is.

Cross-compile from Linux with mingw-w64:

```sh
make KEYSMASH_OS=windows CROSS=x86_64-w64-mingw32- keysmash.exe
make KEYSMASH_OS=windows CROSS=i686-w64-mingw32- keysmash.exe
```

or build natively from an MSYS2 MinGW shell with `make KEYSMASH_OS=windows`.
The mingw driver names the output `keysmash.exe` automatically.
`make release-windows` builds both architectures with the sound packs
embedded into `executables/windows/`.

Because a Linux development machine cannot execute Windows binaries
natively, `tools/test-windows.sh <exe>` is an *optional* verification
harness that runs the functional suite — library, selection, volume,
import, registry autostart, background lifecycle, uninstall — under
wine. It is skipped whenever wine is absent; it exercises the same
native executable, it merely executes it through wine on this machine.
Windows users never need wine. One wine quirk the harness works around:
wine replaces Windows-known variables such as `APPDATA` and `TEMP` with
values from its own prefix, so the suite drives the executable through
keysmash's `$KEYSMASH_*` environment overrides instead, which pass
through untouched.
