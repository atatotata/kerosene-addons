# Map ESP Contributor (MapContrib) - Kerosene addon

Map ESP Contributor ("MapContrib") as a standalone `.asi` addon for **stock
Kerosene 0.14.5-alpha and later** (re-vendored against 0.14.5-alpha; it reports
addon ABI **1.1** and still loads on 0.10.0 and newer). It keeps an up-to-date copy of
the **Open GTA 6 Map** marker data for Kerosene's Map ESP, and opens the Open
GTA 6 Map's GitHub issue forms pre-filled with your in-game position so you can
report a missing location or a wrong marker. Nothing is submitted without you
reviewing it in the browser.

> **Version 1.1.0: rewritten from scratch.** The original 1.0 source was lost.
> 1.1.0 is a clean-room reimplementation recovered from the installed
> `MapContrib.asi`; see [`SPEC-recovered.md`](SPEC-recovered.md) for the
> recovered spec, the evidence and the list of deviations. It keeps the same
> addon id (`io.github.atatotata.mapcontrib`) and name so Kerosene treats it as
> the same addon.

## Requirements

- Kerosene **0.14.5-alpha or newer** (the vendored header and SDK are from
  0.14.5-alpha; addon ABI up to 1.3, while this addon reports ABI **1.1** and
  still loads on Kerosene 0.10.0 or newer), with **ViceHook** as shipped with
  it (the player-position natives come from ViceHook; the vendored SDK is
  ViceHook 0.33.0).
- Internet access from the game process for **Update markers** and for opening
  the GitHub pages in your browser.

## Install

1. Unzip the release into your game folder, next to the game executable, so
   that you get:
   ```
   mods\MapContrib.asi
   ```
   (`MapContrib.asi` sits beside `Kerosene.asi` in `mods\`.)
2. Start the game and wait for Kerosene.
3. Open the Kerosene menu, go to **Addons -> Map ESP Contributor**.

The addon creates its data folder
`mods\Kerosene\addons\io.github.atatotata.mapcontrib\` on first start. No data
file is shipped with the zip; press **Update markers** once to download it.

## Uninstall

1. Close the game.
2. Delete `mods\MapContrib.asi` and the folder
   `mods\Kerosene\addons\io.github.atatotata.mapcontrib\`.

The marker file in that folder is also what Kerosene's built-in Map ESP reads
when it is newer than Kerosene's own `mapmarkers.txt`; removing the folder
leaves Kerosene's own copy untouched.

## Menu

Kerosene menu -> **Addons** -> **Map ESP Contributor**. There is one page and
nothing is saved in Kerosene's settings; the only persistent state is the data
folder.

| Row | What it does |
| --- | --- |
| **Marker data** | Header. |
| **Map data** | Shows `no file yet - press Update markers`, or `<N> markers - updated <date> - source Open GTA 6 Map`. |
| **Update markers** | Downloads `locations.json` from the Open GTA 6 Map, converts it and replaces `mapmarkers.txt`. Runs in a Kerosene worker job, so the menu and game keep running. The old file is kept as `mapmarkers.prev.txt`. |
| **Update** | Progress of the last update: `Not checked yet`, `Checking...`, `Downloading...`, `Up to date`, `Cancelled`, `Updated: +N / -M markers`, or `download failed after N ms: <reason>`. |
| **Reporting** | Header. |
| **Report a missing location here** | Opens the Open GTA 6 Map `missing-location.yml` issue form with `game-coords`, `position` (map units) and `details` filled in. |
| **Report nearest marker as wrong** | Opens the `wrong-location.yml` issue form for the nearest marker within 50 m, with `location-id`, `name` and `details`. Needs marker ids, so run **Update markers** first. |
| **Credit** | `Open GTA 6 Map (fbritoferreira) and gtadb.org - CC BY 4.0`. The tooltip explains that the forms open in your browser for you to review and submit; contributions are CC BY 4.0. |

## How updating works

- Source: `https://fbritoferreira.github.io/gta6/data/locations.json` (the host
  redirects to `gta6.fbritoferreira.com`; redirects are followed). User agent:
  `Kerosene Map ESP Contributor/1.0`.
- Conditional requests: the addon stores the server's `ETag` and
  `Last-Modified` in `mapmarkers.meta` and sends `If-None-Match` /
  `If-Modified-Since`. A `304 Not Modified` answer shows `Up to date` and keeps
  the existing file.
- The download is capped at 32 MB. A file with 1,000 markers or fewer is
  rejected (`the new file has too few markers`).
- Conversion: `gx = 32*x - 16384`, `gy = 16384 - 32*y`; each row is
  `group|kind|x|y|type|name|id`, grouped into `loot`, `collectible`, `weapon`,
  `activity` and `other`. The generated file keeps the CC BY 4.0 attribution
  headers for Open GTA 6 Map (fbritoferreira) and gtadb.org.
- Write sequence: `mapmarkers.txt.tmp` is written first, the old
  `mapmarkers.txt` is moved to `mapmarkers.prev.txt`, the tmp file is renamed
  to `mapmarkers.txt`, then `mapmarkers.meta` is written. The result is
  announced as `Updated: +added / -removed markers` (compared by marker id).
- Files in the addon's data folder:
  - `mapmarkers.txt` - current markers (the file Kerosene's Map ESP uses when newer than its own).
  - `mapmarkers.prev.txt` - the previous marker file.
  - `mapmarkers.meta` - `etag=`, `last_modified=`, `updated=`, `count=`.
  - `mapmarkers.txt.tmp` - only present while an update is being written.

## Reporting

Both reporting actions read the player position through ViceHook natives
(`0x6471f11ff69d8a77` player ped, `0x6c660bb25792a0f9` entity coordinates).
Map units are `mapX = (16384 - gy) / 32`, `mapY = (gx + 16384) / 32`.
If there is no player character yet the addon shows
`Map ESP Contributor: no player character yet`. The browser is opened on a
short-lived worker thread with `ShellExecuteW(NULL, "open", ...)`, so the game
does not stall, and only `https://github.com/fbritoferreira/gta6/issues/new...`
URLs are ever opened.

Every inserted value is percent-encoded (RFC 3986), so marker names with `&`,
`#`, `+`, `%`, spaces or non-ASCII characters survive the form. Example URLs
built by the addon (player at game `1234.6,-789.1,12.3`, marker
`Clothes shop & Café`, id `clothing-001`):

```
https://github.com/fbritoferreira/gta6/issues/new?template=missing-location.yml&title=Missing:%20&game-coords=1234.6%2C-789.1%2C12.3&position=550.6%2C536.7&details=Reported%20from%20in%20game%20via%20Kerosene%20Map%20ESP%20Contributor

https://github.com/fbritoferreira/gta6/issues/new?template=wrong-location.yml&title=Wrong:%20Clothes%20shop%20%26%20Caf%C3%A9&location-id=clothing-001&name=Clothes%20shop%20%26%20Caf%C3%A9&details=player%201234.6%2C-789.1%2C12.3%20%28map%20550.6%2C536.7%29%3B%20marker%201220.0%2C-800.0%20%28map%20550.1%2C537.0%29%2C%2018.2%20m%20away
```

## Troubleshooting

- Check `mods\ViceHook.log`. Lines to look for:
  - `plugin MapContrib.asi loaded` - the DLL was loaded.
  - `addon io.github.atatotata.mapcontrib: ready, data folder ...` - init ran and found/created the data folder.
  - `addon io.github.atatotata.mapcontrib 1.1.0 (MapContrib.asi): loaded, 1 page(s)` - Kerosene registered the page.
  - `Map ESP Contributor: Updated: +N / -M markers` - an update finished.
  - `download failed after N ms: <reason>` - the update failed; the reason is one of the messages listed in `SPEC-recovered.md`.
- `Map ESP Contributor: an update is already running` - wait for the current
  download to finish.
- `No marker within 50 m` - the nearest marker is farther than 50 m from the
  player; move closer and try again.
- `Update markers first` - no marker file (with ids) is loaded yet.
- `Map ESP Contributor: no player character yet` - the game has not spawned the
  player, or ViceHook's native table does not match this game build.

## Building from source

Requirements: Windows, Visual Studio 2022 (or Build Tools) with **Desktop
development with C++**, and PowerShell for packaging. The addon header and the
ViceHook SDK headers/import library are vendored, so a plain build needs no
extra checkout:

```
build.bat
```

This finds `cl.exe` through `vswhere`, builds with `/W4`, and writes
`build\MapContrib.asi`. To use your own copies instead, override the
environment variables:

```
set KEROSENE_INCLUDE=C:\path\to\kerosene\include      (contains kerosene_addon.h; header ABI 1.3 from 0.14.5-alpha - the addon still reports ABI 1.1)
set VICEHOOK_SDK=C:\path\to\vicehook                  (contains inc\natives.h and lib\ViceHook.lib or ViceHook.def)
build.bat
```

To build and produce the release zip:

```
powershell -ExecutionPolicy Bypass -File package.ps1
```

This writes `dist\kerosene-mapcontrib-v1.1.0.zip` and its `.sha256` file.

To run the URL-construction self-check (prints each generated URL and the
encoding edge cases):

```
tools\selfcheck.bat
```

GitHub Actions: `.github/workflows/ci.yml` builds on pushes and pull requests
and checks the three exports; `.github/workflows/release.yml` builds, packages
and publishes a GitHub release with the zip on any `v*` tag.

## Recovered specification

[`SPEC-recovered.md`](SPEC-recovered.md) documents everything recovered from
the original `MapContrib.asi`: menu pages, labels, tooltips, data formats, URLs,
log lines, native hashes, the feature table and the deviations of 1.1.0.

## Credits and licence

- Code: MIT, copyright (c) 2026 atatotata. See `LICENSE` and
  `THIRD-PARTY.md`.
- Addon API header: Kerosene v0.14.5-alpha (stock ABI 1.3 table, by NaVAWU
  and Kyuhl; 1.2 spawn calls by Kyuhl) with the atatotata fork's World API
  tail (fork ABI 1.21, minor 21). The addon itself reports and uses only ABI
  1.1. See `include/VENDORED.md`.
- ViceHook SDK: ViceHook 0.33.0 from Kerosene v0.15.0-alpha, MIT, copyright
  (c) 2026 Ethan Aldrich; `natives.h` data from the ScriptHook VI GTA VI
  NativeDB, CC BY 4.0. See `third_party/vicehook/`.
- Marker data: **Open GTA 6 Map** by fbritoferreira
  (https://fbritoferreira.github.io/gta6/), CC BY 4.0, with underlying
  landmark data from gtadb.org and contributors, CC BY 4.0. Map ESP Contributor
  downloads and reformats this data at the user's request; keep the attribution
  when redistributing the generated `mapmarkers.txt`.

Author: otattemita <otakun@outlook.com>
