# Windows executables

Each file here is a complete keysmash: the program plus every built-in sound
pack inside one native `.exe`, ready to run without an installer, runtime, or
any other setup. No window, no tray icon, no background service — just typing
sounds, exactly like the Linux version.

| File | Runs on |
| --- | --- |
| `keysmash-*-windows-x86_64.exe` | 64-bit Windows 7 and newer (Intel/AMD) |
| `keysmash-*-windows-i686.exe` | 32-bit Windows 7 and newer |

Every file is completely self-contained and statically linked: the program,
the audio engine, and all built-in sounds in one `.exe`. Nothing else is
needed, not even Visual C++ runtime libraries.

## Install with PowerShell

One command, from any directory, no administrator rights:

```powershell
iwr https://raw.githubusercontent.com/Gaza-Lee/KeySmash/main/install.ps1 -UseBasicParsing | iex
```

It checks your CPU, downloads the right file from the table below, installs
it as `%LOCALAPPDATA%\Programs\keysmash\keysmash.exe`, adds that folder to
your user PATH (new terminals pick it up automatically), clears the
downloaded file's "blocked" mark so SmartScreen stays quiet, and runs
`keysmash version` to verify before it declares success. Git Bash users get
the same result with `sh install.sh`.

## Use

Download the file for your machine and open a Command Prompt or PowerShell in
the folder it landed in (usually your Downloads folder):

```
keysmash-2.0.0-windows-x86_64.exe run
```

Typing now plays sounds; press `Ctrl+C` to stop. On first use the built-in
sounds unpack to `%LOCALAPPDATA%\keysmash\packs` (a few MB, once); after that
every command works normally: `select`, `volume`, `import`, `start`, and
`autostart`.

To use it as a plain command from anywhere, move it anywhere on your `PATH`
and rename it to `keysmash.exe`:

```
move keysmash-2.0.0-windows-x86_64.exe "C:\Users\you\bin\keysmash.exe"
keysmash start
keysmash autostart on
```

`autostart on` registers a normal per-user Run entry (no administrator
rights needed). Sounds live in `%LOCALAPPDATA%\keysmash`, settings in
`%APPDATA%\keysmash`, and `keysmash uninstall` removes all of it — the Run
entry, sounds, settings, and the program itself.

Because the executables are not digitally signed, Windows SmartScreen may
show "Windows protected your PC" the first time. Click *More info → Run
anyway*.

See [`code/README.md`](../../code/README.md) for the full command reference
and the Windows-specific build details.
