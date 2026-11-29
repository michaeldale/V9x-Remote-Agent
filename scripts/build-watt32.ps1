[CmdletBinding()]
param(
    [string]$Destination,
    # Upstream gvanem/Watt-32 master with the fix for gvanem/Watt-32#133:
    # with the fast packet receiver under DOS/4GW, _eth_init() cleared the Tx
    # buffer past its DOS block, after which system() failed with ENOMEM.
    [ValidatePattern('^[0-9a-f]{40}$')]
    [string]$Commit = '9dab1c237f5e3b2c3139aaf4248236cb6dec570c',
    [switch]$Force
)

# Fetches Watt-32 at a pinned upstream commit and builds the 32-bit flat
# (DOS/4GW) Open Watcom library, lib\wattcpwf.lib, for build-guest-dos.ps1.
# Used by make-release.ps1 and CI on a machine with no Watt-32 tree. Needs git,
# Open Watcom (WATCOM or C:\WATCOM) and NASM (W32_NASM, PATH, or the default
# install folder), which Watt-32 uses to assemble its packet-driver stub.
# Prints the tree's path; pass it to build-guest-dos.ps1 as WATT_ROOT.

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($Destination)) { $Destination = Join-Path $repoRoot 'build\watt32' }
if (-not [IO.Path]::IsPathRooted($Destination)) { $Destination = Join-Path $repoRoot $Destination }
$library = Join-Path $Destination 'lib\wattcpwf.lib'
$stamp = Join-Path $Destination 'V9X-BUILT-FROM.TXT'

if (-not $Force -and (Test-Path -LiteralPath $library) -and (Test-Path -LiteralPath $stamp) -and
    ((Get-Content -LiteralPath $stamp -Raw).Trim() -eq $Commit)) {
    Write-Output $Destination
    return
}

$watcomRoot = $env:WATCOM
if (-not $watcomRoot -and (Test-Path -LiteralPath 'C:\WATCOM')) { $watcomRoot = 'C:\WATCOM' }
if (-not $watcomRoot) { throw 'Open Watcom was not found. Set WATCOM or install it at C:\WATCOM.' }

$nasm = $env:W32_NASM
if (-not $nasm) {
    $found = Get-Command nasm -ErrorAction SilentlyContinue
    if ($found) { $nasm = $found.Source }
}
# Chocolatey installs for all users; winget (NASM.NASM) per user.
foreach ($candidate in @('C:\Program Files\NASM\nasm.exe', (Join-Path $env:LOCALAPPDATA 'bin\NASM\nasm.exe'))) {
    if (-not $nasm -and (Test-Path -LiteralPath $candidate)) { $nasm = $candidate }
}
if (-not $nasm) { throw 'NASM was not found. Install it (choco install nasm) or set W32_NASM.' }

if (Test-Path -LiteralPath $Destination) {
    Remove-Item -LiteralPath $Destination -Recurse -Force -Confirm:$false
}
New-Item -ItemType Directory -Force -Path $Destination | Out-Null

# Fetch exactly one commit; git writes progress to stderr, so judge it by the
# exit code only (no stderr redirection under PowerShell 5.1).
& git -C $Destination init -q
if ($LASTEXITCODE -ne 0) { throw 'git init failed.' }
& git -C $Destination fetch -q --depth 1 'https://github.com/gvanem/Watt-32.git' $Commit
if ($LASTEXITCODE -ne 0) { throw "git fetch of Watt-32 $Commit failed." }
& git -C $Destination checkout -q FETCH_HEAD
if ($LASTEXITCODE -ne 0) { throw 'git checkout of Watt-32 failed.' }

# configur.bat only sets environment variables for the makefile, so it and
# wmake must run in one cmd.exe session.
$toolDir = Join-Path $watcomRoot 'binnt64'
if (-not (Test-Path -LiteralPath (Join-Path $toolDir 'wmake.exe'))) { $toolDir = Join-Path $watcomRoot 'binnt' }
$runner = Join-Path $Destination 'v9x-build.cmd'
$lines = @(
    '@echo off',
    "set WATCOM=$watcomRoot",
    "set WATT_ROOT=$Destination",
    # The makefile runs $(W32_NASM) unquoted, so put NASM's folder (often
    # under Program Files) on PATH and name it bare.
    'set W32_NASM=nasm',
    "set INCLUDE=$(Join-Path $watcomRoot 'h')",
    "set PATH=$toolDir;$(Join-Path $watcomRoot 'binnt');$(Split-Path -Parent $nasm);%PATH%",
    "cd /d `"$(Join-Path $Destination 'src')`"",
    # Explicit .\ : with NoDefaultCurrentDirectoryInExePath set, cmd.exe
    # does not look in the current folder for a bare name.
    'call .\configur.bat watcom > nul',
    'if errorlevel 1 exit /b 1',
    'wmake -h -f watcom_f.mak',
    'exit /b %errorlevel%'
)
Set-Content -LiteralPath $runner -Encoding Ascii -Value $lines
& cmd.exe /c "`"$runner`"" | Out-Host
if ($LASTEXITCODE -ne 0) { throw "Watt-32 build failed (exit $LASTEXITCODE)." }
if (-not (Test-Path -LiteralPath $library)) { throw "Watt-32 build did not produce $library." }

Set-Content -LiteralPath $stamp -Encoding Ascii -Value $Commit
Write-Output $Destination
