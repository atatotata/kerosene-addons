# Builds WorldTimers.asi and packages dist\kerosene-worldtimers-v0.1.0.zip with its SHA-256 and ASCII release notes.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root

$asset = 'kerosene-worldtimers-v0.1.0.zip'
$addonId = 'io.github.atatotata.worldtimers'
$version = '0.1.0'

& cmd.exe /c build.bat
if ($LASTEXITCODE -ne 0) {
    Write-Error "build.bat failed with exit code $LASTEXITCODE"
    exit $LASTEXITCODE
}
if (-not (Test-Path 'build\WorldTimers.asi')) {
    Write-Error 'build\WorldTimers.asi was not produced'
    exit 1
}

$dist = Join-Path $root 'dist'
if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory -Force $dist | Out-Null

# Archive paths always use forward slashes so every unzip tool gets the same layout.
$entries = [ordered]@{
    'mods/WorldTimers.asi' = 'build\WorldTimers.asi'
    'README.txt'           = 'README.txt'
    'LICENSE'              = 'LICENSE'
    'THIRD-PARTY.md'       = 'THIRD-PARTY.md'
}

$zip = Join-Path $dist $asset
Add-Type -AssemblyName System.IO.Compression
$stream = [System.IO.File]::Open($zip, [System.IO.FileMode]::Create)
try {
    $archive = New-Object System.IO.Compression.ZipArchive($stream, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($name in $entries.Keys) {
            $source = $entries[$name]
            if (-not (Test-Path $source)) { throw "Missing file for archive: $source" }
            $entry = $archive.CreateEntry($name, [System.IO.Compression.CompressionLevel]::Optimal)
            $entryStream = $entry.Open()
            try {
                $bytes = [System.IO.File]::ReadAllBytes((Resolve-Path $source))
                $entryStream.Write($bytes, 0, $bytes.Length)
            } finally {
                $entryStream.Dispose()
            }
        }
    } finally {
        $archive.Dispose()
    }
} finally {
    $stream.Dispose()
}

$hash = (Get-FileHash -Path $zip -Algorithm SHA256).Hash.ToLowerInvariant()
"$hash  $asset" | Set-Content -Path "$zip.sha256" -Encoding ASCII
$zipSize = (Get-Item $zip).Length
$asiSize = (Get-Item 'build\WorldTimers.asi').Length

# ASCII release notes (no characters outside 7-bit ASCII: safe in any editor or terminal).
$notes = @"
World Timers v$version - Kerosene addon (PRE-RELEASE SCAFFOLD, NOT FUNCTIONAL YET)
===============================================================================

World Timers adds a "World Timers" page under Addons in the Kerosene menu. It is
meant to reset the game's open-world cooldown timers on demand:

  - Reset Gang Hideout Timers     (gang hideout respawn timers)
  - Reset Vehicle Fence Timers    (vehicle-fence sale cooldown + daily cap)
  - Reset Vendor Timers           (vendor restock timers)
  - Reset All Open-World Timers   (all three groups at once)

CURRENT STATE: THE RESET BACKEND IS NOT MAPPED YET
--------------------------------------------------
No timer address, table offset or signature is known for game build 1.0.2.1
(build 1794606036). The backend behind the World API call is inert: it touches
nothing, so every action here reports

    0 timers reset; timer map not available for this game build

and the Status row reads "Timer map not available for this game build" after
the first action (before that: "Actions available; timer map pending"). Nothing
runs automatically and nothing is saved. A later live-session discovery pass
fills in the timer table; this addon then works unchanged.

Requirements
------------
- Kerosene 0.14.5-alpha or newer, with ViceHook (0.38.1 as vendored), to load
  the addon (it reports addon ABI 1.1).
- The reset actions need the custom Kerosene fork (rebased on upstream
  0.14.5-alpha; fork ABI minor 21 or newer, with the World API 1.6 field
  world_timers_reset after item_give, contract unchanged). On stock
  Kerosene 0.14.5-alpha the addon loads, the page is there, and the
  Status row says "Needs Kerosene World API 1.6 (world_timers_reset)"; the
  actions only report that and do nothing. (The stock 0.14.5-alpha table is
  addon ABI minor 3 and ends before the fork's World API fields, so
  KEROSENE_API_HAS(api, world_timers_reset) is false there.)
- Made against GTA VI build 1.0.2.1 (build 1794606036). Other builds are
  refused by the backend (nothing is read or written).

Install
-------
Unzip this archive into your game folder (next to the game executable) so you
get:

    mods\WorldTimers.asi
    README.txt, LICENSE, THIRD-PARTY.md   (optional documentation)

Start the game, open the Kerosene menu, go to Addons -> World Timers.

Uninstall
---------
Close the game, then delete mods\WorldTimers.asi.

Safety notes
------------
- Manual actions only. The addon makes one worker job per click, never at
  start-up, on a tick, or on a key.
- The addon itself calls no game native and writes no game memory: it only
  calls Kerosene's World API. All game memory access, when the backend is
  mapped, happens in Kerosene, guarded by a game-build check and SEH.
- Changing cooldown timers is a game-state change (hideouts, fence payouts,
  vendor stock can become available again earlier than intended). It is for
  offline / single-player use on your own save only; do not use it in GTA
  Online or any mode with other players. Back up your save first.

Package
-------
- File:    $asset
- SHA-256: $hash
- The hash is also in $asset.sha256 (format: "<hash>  <file>").
- Inside:  mods/WorldTimers.asi ($asiSize bytes), README.txt, LICENSE,
  THIRD-PARTY.md
- Addon id: $addonId, version $version, addon ABI 1.1
- Game build targeted: 1.0.2.1 (1794606036)
- Licence: MIT (c) 2026 atatotata; the Kerosene MIT notice is in LICENSE.

This is a pre-release scaffold: it has not been played in game yet.
"@
# Normalize to CRLF and make sure the notes are pure ASCII.
$notes = ($notes -replace "`r`n", "`n") -replace "`n", "`r`n"
$nonAscii = [regex]::Match($notes, '[^\x00-\x7F]')
if ($nonAscii.Success) { throw "RELEASE_NOTES.md would contain a non-ASCII character: '$($nonAscii.Value)'" }
[System.IO.File]::WriteAllText((Join-Path $dist 'RELEASE_NOTES.md'), $notes, [System.Text.Encoding]::ASCII)

Write-Host "Packaged $zip"
Write-Host "Size: $zipSize bytes (WorldTimers.asi $asiSize bytes)"
Write-Host "SHA-256: $hash"
exit 0
