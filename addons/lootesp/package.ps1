# Builds LootEsp.asi with build.bat, then packs the release zip and its SHA-256.
#
#   powershell -ExecutionPolicy Bypass -File package.ps1
#
# Output:
#   dist\kerosene-lootesp-v0.1.0.zip
#   dist\kerosene-lootesp-v0.1.0.zip.sha256
#
# The zip lays out as:
#   mods\LootEsp.asi
#   mods\Kerosene\addons\io.github.atatotata.lootesp\loot.txt
#   README.txt
#   LICENSE
#   THIRD-PARTY.md
[CmdletBinding()]
param(
    [string]$Version = '0.1.0',
    [string]$AssetName = 'kerosene-lootesp-v0.1.0.zip'
)

$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot

$addonId = 'io.github.atatotata.lootesp'
$binName = 'LootEsp.asi'
$distDir = Join-Path $PSScriptRoot 'dist'
$zipPath = Join-Path $distDir $AssetName
$stage = Join-Path $distDir 'stage'

if (Test-Path -LiteralPath $distDir) { Remove-Item -LiteralPath $distDir -Recurse -Force }
New-Item -ItemType Directory -Path $distDir | Out-Null

Write-Host 'Building...'
$build = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c', 'build.bat' -NoNewWindow -Wait -PassThru
if ($build.ExitCode -ne 0) { throw "build.bat failed with exit code $($build.ExitCode)" }

$asi = Join-Path $PSScriptRoot "build\$binName"
if (-not (Test-Path -LiteralPath $asi)) { throw "build.bat did not produce build\$binName" }

# Stage the release layout.
$modsDir = Join-Path $stage 'mods'
$addonDir = Join-Path $modsDir "Kerosene\addons\$addonId"
New-Item -ItemType Directory -Path $addonDir -Force | Out-Null
Copy-Item -LiteralPath $asi -Destination (Join-Path $modsDir $binName)
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'data\loot.txt') -Destination (Join-Path $addonDir 'loot.txt')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'LICENSE') -Destination $stage
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'THIRD-PARTY.md') -Destination $stage

$readme = @"
LootEsp $Version - Loot ESP for Kerosene 0.11.0-alpha and later (verified against 0.14.2-alpha; addon $addonId)

UNTESTED PRE-RELEASE. Nobody has run this build in the game yet.

REQUIRES GTA VI build 1.0.2.1 (title build 1794606036). Other game builds show
"Unavailable: needs game build 1.0.2.1" and do not scan. It also needs
Kerosene 0.11.0-alpha or newer (addon ABI 1.1; also accepted by stock 0.14.2-alpha, ABI 1.3) and
ViceHook, both already part of a normal Kerosene install. Kerosene 0.14.2-alpha still targets only
game build 1.0.2.1, so the fixed memory offsets stand.

INSTALL
  Unzip this archive into your game folder (the one that contains mods\), so it
  lands as:

    mods\LootEsp.asi
    mods\Kerosene\addons\$addonId\loot.txt

  LootEsp.asi must sit next to Kerosene.asi. If loot.txt is missing, the addon
  writes a default one on first load.

  The menu is at Kerosene menu > Addons > Loot ESP.

UNINSTALL
  Delete mods\LootEsp.asi and the folder
  mods\Kerosene\addons\$addonId\ (it holds loot.txt and your settings).

COEXISTENCE
  Keep only one Loot ESP on. If your Kerosene build still has its own Loot ESP,
  switch one of them off: two overlays draw every marker twice.

TROUBLESHOOTING
  mods\ViceHook.log should contain a line like
    Loot ESP $Version ready (ABI 1.3); loot.txt: <n> names
  (the ABI shown is the host's: 1.3 on stock 0.14.2-alpha, 1.6 on the World API fork).
  Kerosene switches off an addon that keeps crashing; drawing also stops while
  Clean Recording Mode is on.

Licences: LootEsp is GPL-3.0-or-later, (c) 2026 atatotata. Full text in
LICENSE; third-party notices in THIRD-PARTY.md. It contains code ported from
worldsmith by worldsmithh (GPL-3.0-or-later) and from Kerosene by ACDevkit and
contributors (MIT), and vendors the ViceHook SDK (MIT; generated natives.h
CC BY 4.0). Source code for this release: https://github.com/atatotata/kerosene-addons/tree/main/addons/lootesp
- that satisfies the GPL source-offer requirement for this zip. Not affiliated
with Rockstar Games or Take-Two. Story mode only.
"@
Set-Content -LiteralPath (Join-Path $stage 'README.txt') -Value ($readme -replace "`r?`n", "`r`n") -Encoding ASCII

# Fixed entry timestamps: the zip bytes depend only on the file contents, not on when you build.
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$stamp = [DateTimeOffset]::new(2026, 12, 12, 0, 0, 0, [TimeSpan]::Zero)
if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
$fs = [System.IO.File]::Open($zipPath, [System.IO.FileMode]::CreateNew)
try {
    $zip = New-Object System.IO.Compression.ZipArchive($fs, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        $files = Get-ChildItem -LiteralPath $stage -Recurse -File | Sort-Object FullName
        foreach ($f in $files) {
            $rel = $f.FullName.Substring($stage.Length + 1).Replace('\', '/')
            $entry = $zip.CreateEntry($rel, [System.IO.Compression.CompressionLevel]::Optimal)
            $entry.LastWriteTime = $stamp
            $out = $entry.Open()
            try {
                $in = [System.IO.File]::OpenRead($f.FullName)
                try { $in.CopyTo($out) } finally { $in.Dispose() }
            } finally { $out.Dispose() }
        }
    } finally { $zip.Dispose() }
} finally { $fs.Dispose() }

Remove-Item -LiteralPath $stage -Recurse -Force

$hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
$size = (Get-Item -LiteralPath $zipPath).Length
Set-Content -LiteralPath "$zipPath.sha256" -Value "$hash  $AssetName" -Encoding ASCII

$notes = @"
LootEsp $Version - untested pre-release
=======================================

Asset:  $AssetName
SHA256: $hash

UNTESTED PRE-RELEASE. Nobody has run this build in the game yet. It builds
cleanly and exports the addon entry points, but drawing, memory offsets and
menu rows are unverified in game. Treat it as a test build.

REQUIRES GTA VI build 1.0.2.1 (title build 1794606036). The addon reads game
memory at fixed offsets for that build only; on any other build it shows
"Unavailable: needs game build 1.0.2.1" and does not scan. It also needs
Kerosene 0.11.0-alpha or newer (addon ABI 1.1; also accepted by stock 0.14.2-alpha, ABI 1.3) and ViceHook.

INSTALL
  1. Close the game.
  2. Unzip into your game folder (the one containing mods\):
       mods\LootEsp.asi
       mods\Kerosene\addons\$addonId\loot.txt
  3. Start the game; the menu is at Kerosene menu > Addons > Loot ESP.

UNINSTALL
  Delete mods\LootEsp.asi and mods\Kerosene\addons\$addonId\.

KNOWN LIMITS
  - Game build locked to 1.0.2.1; a game patch needs a rebuild, not a setting.
  - "Hide looted containers" / "Grey out instead of hide" are informational: the
    game call they need faulted in Kerosene 0.11.0 and no native replaces it.
  - Scanning is one synchronous pass on post_job, not a per-tick time slice; a
    full pool can cost a few milliseconds.
  - Markers are drawn with raw ViceHook drawRect/drawText, not Kerosene visuals,
    so text size/outline/fade are fixed to the core defaults.
  - Settings live in the addon's values.ini, not settings.ini.
  - English only: addons ship no locale files; 0.14.2-alpha translates only
    labels that exactly match one of Kerosene's own strings.
  - Keep only one Loot ESP on; switch the built-in one (or this addon) off.

LICENCES
  GPL-3.0-or-later, (c) 2026 atatotata. Full text in LICENSE; third-party
  notices in THIRD-PARTY.md. Contains code ported from worldsmith by
  worldsmithh (GPL-3.0-or-later) and from Kerosene by ACDevkit and the
  Kerosene contributors (MIT), and vendors the ViceHook SDK (MIT; generated
  natives.h from the GTA VI NativeDB, CC BY 4.0).
  Source code for this release: https://github.com/atatotata/kerosene-addons/tree/main/addons/lootesp
  - this satisfies the GPL source-offer requirement for the zip.
  Not affiliated with Rockstar Games or Take-Two. Story mode only.

BUILD
  build.bat  (Visual Studio 2022 C++ x64; header and SDK are vendored)
  package.ps1 rebuilds this zip and its .sha256.
"@
Set-Content -LiteralPath (Join-Path $distDir 'RELEASE_NOTES.md') -Value ($notes -replace "`r?`n", "`r`n") -Encoding ASCII

Write-Host ''
Write-Host "Zip:    $zipPath"
Write-Host ("Size:   {0} bytes" -f $size)
Write-Host "SHA256: $hash"
Write-Host ''
Write-Host 'Contents:'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
try {
    foreach ($e in $archive.Entries) {
        Write-Host ("  {0}  ({1} bytes)" -f $e.FullName, $e.Length)
    }
} finally { $archive.Dispose() }
