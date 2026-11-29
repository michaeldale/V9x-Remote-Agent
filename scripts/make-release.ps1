[CmdletBinding()]
param(
    [switch]$SkipTests,
    [switch]$SkipDos
)

# Builds the complete release artifact set into build\release:
#   v9xremote-<version>.zip   host scripts, MCP server, docs, guest package
#   V9XREMOTE.ISO             first-install CD image of the guest package
#   v9x-remote-agent-<version>-win32.zip   self-update package (flat guest files)
#   v9xremote-dos-<version>.zip            DOS agent package (build\dos-install)
#   SHA256SUMS                digests of the four artifacts
#
# The DOS agent needs Watt-32: WATT_ROOT/WATT32 or third_party\watt32 if set
# up, otherwise scripts\build-watt32.ps1 builds the pinned upstream tree
# into build\watt32 (needs git and NASM). -SkipDos leaves the DOS package out.

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot

$versionHeader = Get-Content -LiteralPath (Join-Path $repoRoot 'include\v9xremote\version.h') -Raw
if ($versionHeader -notmatch '#define V9X_AGENT_VERSION "([^"]+)"') {
    throw 'V9X_AGENT_VERSION was not found in include\v9xremote\version.h.'
}
$version = $Matches[1]

& (Join-Path $PSScriptRoot 'build-guest.ps1') -BuildId "v$version" | Out-Host
if ($LASTEXITCODE -ne 0 -and $null -ne $LASTEXITCODE) { throw 'Guest build failed.' }

if (-not $SkipTests) {
    & (Join-Path $PSScriptRoot 'build-host-tests.ps1') | Out-Host
    if ($LASTEXITCODE -ne 0 -and $null -ne $LASTEXITCODE) { throw 'Host tests failed.' }
    if (Test-Path -LiteralPath (Join-Path $repoRoot 'mcp\test_v9x_mcp.py')) {
        $python = Get-Command python -ErrorAction SilentlyContinue
        if ($null -eq $python) { $python = Get-Command python3 -ErrorAction SilentlyContinue }
        if ($null -ne $python) {
            & $python.Source -m unittest discover -s (Join-Path $repoRoot 'mcp') -p 'test_*.py' | Out-Host
            if ($LASTEXITCODE -ne 0) { throw 'MCP server tests failed.' }
        } else {
            Write-Warning 'Python was not found; skipping MCP server tests.'
        }
    }
}

if (-not $SkipDos) {
    $haveWatt = $env:WATT_ROOT -or $env:WATT32 -or
        (Test-Path -LiteralPath (Join-Path $repoRoot 'third_party\watt32'))
    if (-not $haveWatt) {
        $wattRoot = & (Join-Path $PSScriptRoot 'build-watt32.ps1') | Select-Object -Last 1
        $env:WATT_ROOT = $wattRoot
    }
    # Start clean: anything left in build\dos-install would ship in the zip.
    $dosInstall = Join-Path $repoRoot 'build\dos-install'
    if (Test-Path -LiteralPath $dosInstall) { Remove-Item -LiteralPath $dosInstall -Recurse -Force -Confirm:$false }
    & (Join-Path $PSScriptRoot 'build-guest-dos.ps1') -BuildId "v$version" | Out-Host
    if ($LASTEXITCODE -ne 0 -and $null -ne $LASTEXITCODE) { throw 'DOS agent build failed.' }
    # build-guest-dos.ps1 only warns when DOS4GW.EXE is missing; a release
    # package without the extender would not run.
    if (-not (Test-Path -LiteralPath (Join-Path $repoRoot 'build\dos-install\DOS4GW.EXE'))) {
        throw 'build\dos-install has no DOS4GW.EXE (expected in the Open Watcom binw folder).'
    }
}

$isoPath = Join-Path $repoRoot 'build\V9XREMOTE.ISO'
& (Join-Path $PSScriptRoot 'make-install-media.ps1') -OutputPath $isoPath -Validate | Out-Host

$releaseRoot = Join-Path $repoRoot 'build\release'
$stageName = "v9xremote-$version"
$stageDir = Join-Path $releaseRoot $stageName
if (Test-Path -LiteralPath $stageDir) { Remove-Item -LiteralPath $stageDir -Recurse -Force -Confirm:$false }
New-Item -ItemType Directory -Force -Path $stageDir | Out-Null

Copy-Item -Path (Join-Path $repoRoot 'build\install') -Destination (Join-Path $stageDir 'install') -Recurse
New-Item -ItemType Directory -Force -Path (Join-Path $stageDir 'scripts') | Out-Null
foreach ($script in @('v9xctl.ps1', 'V9xProtocol.ps1', 'make-install-media.ps1')) {
    Copy-Item -LiteralPath (Join-Path $repoRoot "scripts\$script") -Destination (Join-Path $stageDir 'scripts')
}
if (Test-Path -LiteralPath (Join-Path $repoRoot 'mcp')) {
    Copy-Item -Path (Join-Path $repoRoot 'mcp') -Destination (Join-Path $stageDir 'mcp') -Recurse
    # Compiled Python embeds the absolute source path of the machine that
    # produced it, so __pycache__ must never ship in a public artifact: built
    # on a dev box those .pyc files carry the private workspace path, and the
    # publish scrub gate guards only the mirror, not this zip. Running the MCP
    # tests just before staging is what creates them.
    Get-ChildItem -LiteralPath (Join-Path $stageDir 'mcp') -Directory -Recurse -Filter '__pycache__' |
        Remove-Item -Recurse -Force -Confirm:$false
}
Copy-Item -Path (Join-Path $repoRoot 'docs') -Destination (Join-Path $stageDir 'docs') -Recurse
foreach ($file in @('README.md', 'AGENTS.md', 'LICENSE', 'CHANGELOG.md', 'SECURITY.md')) {
    Copy-Item -LiteralPath (Join-Path $repoRoot $file) -Destination $stageDir
}

$zipPath = Join-Path $releaseRoot "$stageName.zip"
if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force -Confirm:$false }
Compress-Archive -Path $stageDir -DestinationPath $zipPath
Copy-Item -LiteralPath $isoPath -Destination (Join-Path $releaseRoot 'V9XREMOTE.ISO') -Force

# The self-update package (SETUP.EXE /update, docs\remote-help.md): the
# guest package's files flat at the root, named <app>-<version>-<family>.zip
# as the update server's GitHub import expects. scripts\sign-release.ps1
# signs the copy CI publishes.
$updateName = "v9x-remote-agent-$version-win32.zip"
$updatePath = Join-Path $releaseRoot $updateName
if (Test-Path -LiteralPath $updatePath) { Remove-Item -LiteralPath $updatePath -Force -Confirm:$false }
Compress-Archive -Path (Join-Path $repoRoot 'build\install\*') -DestinationPath $updatePath

# The DOS package: build\dos-install's files at the root of the zip, ready to
# copy to a floppy or shared folder and run INSTALL.BAT.
$artifacts = @("$stageName.zip", 'V9XREMOTE.ISO', $updateName)
$dosPath = $null
if (-not $SkipDos) {
    $dosName = "v9xremote-dos-$version.zip"
    $dosPath = Join-Path $releaseRoot $dosName
    if (Test-Path -LiteralPath $dosPath) { Remove-Item -LiteralPath $dosPath -Force -Confirm:$false }
    Compress-Archive -Path (Join-Path $repoRoot 'build\dos-install\*') -DestinationPath $dosPath
    $artifacts += $dosName
}

$sums = @()
foreach ($artifact in $artifacts) {
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $releaseRoot $artifact)).Hash.ToLowerInvariant()
    $sums += "{0} *{1}" -f $hash, $artifact
}
Set-Content -LiteralPath (Join-Path $releaseRoot 'SHA256SUMS') -Encoding Ascii -Value $sums

[pscustomobject]@{
    Version = $version
    Zip = $zipPath
    Iso = (Join-Path $releaseRoot 'V9XREMOTE.ISO')
    Update = $updatePath
    Dos = $dosPath
    Sums = (Join-Path $releaseRoot 'SHA256SUMS')
}
