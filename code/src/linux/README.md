# Linux backend

This folder implements the three platform interfaces declared in
`src/common` — `platform.h`, `input.h`, and `control.h` — for Linux.
Everything else in keysmash is portable C shared with the
[Windows](../windows/README.md) and [macOS](../macos/README.md) backends.

## Keyboard input (`input.c`)

Two backends, tried in order:

1. **evdev** — scans `/dev/input/event*`, keeps every device that reports
   `EV_KEY` with a full QWERTY layout (A, Z, and Enter), and polls them all.
   Works on X11 and Wayland and is used automatically whenever it is
   readable. Read access requires membership in the `input` group:
   `sudo usermod -a -G input "$USER"`, then log out and back in.
2. **X11 XRecord** — the fallback when `DISPLAY` is set and no evdev device
   is readable. Needs no permissions, but loads `libX11.so.6` and
   `libXtst.so.6` dynamically (only in this fallback) and cannot work in a
   Wayland session. Auto-repeat is filtered by matching each key press
   against the preceding release at the same server timestamp.

`keysmash run` and `keysmash start` print which backend is active.

## Instance control (`control.c`)

- **Single-instance lock**: `flock()` on `keysmash-<uid>.pid` in
  `$KEYSMASH_RUNTIME_DIR`, `$XDG_RUNTIME_DIR`, or `/tmp`.
- **Requests from other keysmash processes**: Unix signals — `SIGUSR1`
  reloads the selected sound, `SIGWINCH` applies the saved volume (it
  defaults to ignored, so older instances stay alive), `SIGINT`/`SIGTERM`
  stop.
- **Login autostart**: an XDG `.desktop` entry at
  `~/.config/autostart/keysmash.desktop` recording the executable's full
  path.
- **Background start**: `fork()` + `setsid()` with stdio redirected to
  `/dev/null`; the child reports its `OK ...`/`ERR ...` startup line back
  through a `pipe2(O_CLOEXEC)` descriptor, which the parent prints.

## Paths (`platform.c`)

Standard XDG locations, overridable through the `$XDG_*` and
`$KEYSMASH_*` variables: sounds in `~/.local/share/keysmash`, settings in
`~/.config/keysmash`. The executable locates itself through
`/proc/self/exe`, so renaming or moving the file is fine.

## Build and test

`make` on Linux compiles this backend plus `src/common` with
`-D_GNU_SOURCE -D_POSIX_C_SOURCE=200809L`, PIE, and full RELRO. The host
suite (`make test`) covers the core on this backend; `make test-input`
injects a key through X11, and `make test-live` exercises a real audio
device. Release executables for old-glibc distributions are built by
`make release` (Docker).
