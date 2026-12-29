# keysmash installer for Windows PowerShell.
#
# Checks this machine's CPU, picks the matching prebuilt executable, and
# installs it as %LOCALAPPDATA%\Programs\keysmash\keysmash.exe with that
# folder added to the user PATH (no administrator rights needed). Every
# step is reported as it happens, the download shows a progress bar, and
# the finished executable is verified before the installer claims success.
#
# One command, from anywhere (PowerShell or PowerShell 7):
#   iwr https://raw.githubusercontent.com/Gaza-Lee/KeySmash/main/install.ps1 -UseBasicParsing | iex
#
# From a checkout of this repository (if execution policy blocks scripts):
#   powershell -ExecutionPolicy Bypass -File .\install.ps1
#
# Git Bash users can use install.sh instead; both install the same file.
#
# Overrides: KEYSMASH_REPO=owner/name, KEYSMASH_BRANCH=branch,
# KEYSMASH_DEST=full path to the executable to install,
# KEYSMASH_FORCE_WINDOWS=1 to skip the Windows check (forced/test installs).

$ErrorActionPreference = 'Stop'

$Repo = if ($env:KEYSMASH_REPO) { $env:KEYSMASH_REPO } else { 'Gaza-Lee/KeySmash' }
$Branch = if ($env:KEYSMASH_BRANCH) { $env:KEYSMASH_BRANCH } else { 'main' }
$Version = '2.0.0'

function Write-Step([string]$Message)
{
    Write-Host "==> $Message" -ForegroundColor Cyan
}

function Write-Fail([string]$Message)
{
    # throw (not exit) so a piped 'iwr | iex' install reports the problem
    # without closing the caller's PowerShell session.
    throw "install.ps1: $Message"
}

# --- 1. What is this machine? -----------------------------------------------

$onWindows = ($PSVersionTable.PSEdition -eq 'Desktop') -or $IsWindows
if (-not $onWindows -and -not $env:KEYSMASH_FORCE_WINDOWS) {
    Write-Fail "this installer is for Windows; on this machine use install.sh instead."
}

# A 32-bit PowerShell on 64-bit Windows reports x86; the real architecture
# is in PROCESSOR_ARCHITEW6432. On non-Windows hosts (forced installs and
# tests) the environment variable is unset, so fall back to .NET's
# RuntimeInformation, which exists everywhere PowerShell 6+ runs.
$architecture = $env:PROCESSOR_ARCHITECTURE
if ($env:PROCESSOR_ARCHITEW6432) { $architecture = $env:PROCESSOR_ARCHITEW6432 }
if (-not $architecture) {
    try {
        $architecture = [string][System.Runtime.InteropServices.RuntimeInformation]::ProcessArchitecture
    } catch {
        $architecture = ''
    }
}

switch ("$architecture") {
    'AMD64'  { $cpu = 'x86_64' }
    'x86_64' { $cpu = 'x86_64' }
    'X64'    { $cpu = 'x86_64' }
    'x86'    { $cpu = 'i686' }
    'X86'    { $cpu = 'i686' }
    'ARM64'  { $cpu = 'arm64' }
    'Arm64'  { $cpu = 'arm64' }
    default  { $cpu = '' }
}

if ($cpu -eq 'arm64' -or $cpu -eq '') {
    Write-Fail "no prebuilt keysmash for Windows ($architecture). Pick a file manually from executables/windows/ at https://github.com/$Repo, or build from source (code/README.md)."
}

Write-Step "System: Windows $cpu"

$Name = "keysmash-$Version-windows-$cpu.exe"

if ($env:KEYSMASH_DEST) {
    $Destination = $env:KEYSMASH_DEST
} else {
    $base = if ($env:LOCALAPPDATA) { $env:LOCALAPPDATA }
            else { [System.IO.Path]::Combine($env:USERPROFILE, 'AppData', 'Local') }
    $Destination = [System.IO.Path]::Combine($base, 'Programs', 'keysmash', 'keysmash.exe')
}

# --- 2. Fetch the executable -------------------------------------------------

function Get-FileSize([string]$Path)
{
    '{0:N1} MB' -f ((Get-Item -LiteralPath $Path).Length / 1MB)
}

function Fetch([string]$Url, [string]$ToFile)
{
    # curl.exe ships with Windows 10 1803+ and shows a real progress bar;
    # note the .exe name: plain 'curl' is aliased to Invoke-WebRequest in
    # Windows PowerShell 5.1.
    if (Get-Command curl.exe -ErrorAction SilentlyContinue) {
        & curl.exe -fL --progress-bar --connect-timeout 15 -o $ToFile $Url
        return ($LASTEXITCODE -eq 0)
    }
    try {
        Invoke-WebRequest -Uri $Url -OutFile $ToFile -UseBasicParsing
        return $true
    } catch {
        return $false
    }
}

$directory = Split-Path -Parent $Destination
New-Item -ItemType Directory -Force -Path $directory | Out-Null
$Temporary = "$Destination.new"

# A checkout of this repository can install without any network access
# ($PSScriptRoot is empty when this script arrives through 'iwr | iex').
$local = ''
if ($PSScriptRoot) {
    $candidate = [System.IO.Path]::Combine($PSScriptRoot, 'executables', 'windows', $Name)
    if (Test-Path -LiteralPath $candidate) { $local = $candidate }
}

if ($local) {
    Write-Step "Copying $Name ($(Get-FileSize $local)) from a local checkout"
    Copy-Item -LiteralPath $local -Destination $Temporary -Force
} else {
    $url = "https://raw.githubusercontent.com/$Repo/$Branch/executables/windows/$Name"
    Write-Step "Downloading $Name from $Repo"
    if (-not (Fetch $url $Temporary)) {
        Remove-Item -LiteralPath $Temporary -Force -ErrorAction SilentlyContinue
        Write-Fail "could not download $Name from $Repo. Pick a file manually from https://github.com/$Repo/tree/$Branch/executables/windows, or build from source (code/README.md)."
    }
    Write-Step "Downloaded $Name ($(Get-FileSize $Temporary))"
}

# --- 3. Install and verify ----------------------------------------------------

if (Test-Path -LiteralPath $Destination) {
    Write-Step "Replacing the existing $Destination"
    try {
        Move-Item -LiteralPath $Temporary -Destination $Destination -Force -ErrorAction Stop
    } catch {
        # A running keysmash keeps its executable locked; stop it and retry.
        Write-Step 'The old executable is busy; stopping the running keysmash'
        try { & $Destination stop | Out-Null } catch { }
        Start-Sleep -Seconds 2
        try {
            Move-Item -LiteralPath $Temporary -Destination $Destination -Force -ErrorAction Stop
        } catch {
            Write-Fail "cannot replace $Destination because it is in use. Run 'keysmash stop' and install again."
        }
    }
} else {
    Move-Item -LiteralPath $Temporary -Destination $Destination -Force
}

# Downloaded files can carry the Mark-of-the-Web; clear it so SmartScreen
# does not flag the program on every start.
try { Unblock-File -LiteralPath $Destination -ErrorAction SilentlyContinue } catch { }

Write-Step "Installed: $Destination ($Name)"

# --- 4. Make 'keysmash' a command ----------------------------------------------

$userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
$entries = @()
if ($userPath) { $entries = @($userPath -split ';' | Where-Object { $_ -ne '' }) }
if ($entries -notcontains $directory) {
    try {
        [Environment]::SetEnvironmentVariable('Path', (($entries + $directory) -join ';'), 'User')
        Write-Step "Added $directory to the user PATH (new terminals pick it up)"
    } catch {
        Write-Host "Note: could not update the user PATH automatically; add $directory to PATH yourself." -ForegroundColor Yellow
    }
}
if (($env:Path -split ';') -notcontains $directory) {
    $env:Path += ";$directory"
}

# --- 5. Verify -----------------------------------------------------------------

Write-Step 'Verifying the installation'
try {
    $output = (& $Destination version 2>&1)
} catch {
    Write-Fail "the installed executable did not run."
}
if ("$output" -notmatch "keysmash $Version") {
    Write-Fail "unexpected version output: $output"
}
Write-Host "    $output"

Write-Host ''
Write-Host 'Next steps:'
Write-Host '  keysmash run          Try it in the foreground now (Ctrl+C stops)'
Write-Host '  keysmash start        Start typing sounds in the background now'
Write-Host '  keysmash autostart on Start automatically at login'
Write-Host '  keysmash status       Check whether it is running'
Write-Host '  keysmash list         List available sounds'
Write-Host '  keysmash stop         Stop the background sounds'
Write-Host 'Note: if Windows SmartScreen still asks once, choose More info -> Run anyway.'
