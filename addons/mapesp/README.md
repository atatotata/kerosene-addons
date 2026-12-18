# Map ESP (Kerosene addon)

Map ESP as a standalone `.asi` addon for **stock Kerosene v0.13.1-alpha** and
later (also still loads on 0.11.0-alpha and newer; see Requirements). It
needs no core patch: the overlay, the marker scan and the game blips
all live in this DLL and are reached only through the public addon API and the
ViceHook SDK. It draws nearby loot, collectible, weapon, activity and other
map markers on screen and can mirror them as minimap / pause-map blips.

> **Untested pre-release (v0.1.0).** This addon has not been tested in a live
> GTA VI game session yet. It builds cleanly and its exports load, but drawing,
> world-to-screen projection, blip calls and shutdown behaviour still need an
> in-game check. Treat it as experimental and report problems.

## Requirements

- Kerosene **0.13.1-alpha or newer** recommended (addon ABI up to **1.2**);
  this addon reports ABI **1.1** and still loads on **0.11.0-alpha or newer**,
  because the 0.13.1 loader accepts any addon minor up to its own and this
  addon uses no ABI 1.2 additions.
- **ViceHook**, as shipped with the Kerosene build you use (Kerosene runs on it).
- The GTA VI build this addon was made against: **1.0.2.1** (build
  `1794606036`). Other builds may work but the native hashes are not verified
  for them.

## Install

1. Unzip the release into your game folder, next to the game executable, so
   the files land as:
   ```
   mods\MapEsp.asi
   mods\Kerosene\addons\io.github.atatotata.mapesp\mapmarkers.txt
   ```
   (`MapEsp.asi` sits beside `Kerosene.asi` in `mods\`.)
2. Start the game and wait for Kerosene.
3. Open the Kerosene menu, go to **Addons -> Map ESP**. Everything is off by
   default; turn on **Map ESP**, then choose categories, range and style.

The addon creates its data folder if it is missing, but `mapmarkers.txt` must
be present for markers to appear.

## Uninstall

1. In Kerosene -> Addons, turn **Map ESP** off (or use Kerosene's addon reload
   controls) and close the game.
2. Delete `mods\MapEsp.asi` and the folder
   `mods\Kerosene\addons\io.github.atatotata.mapesp\`.
3. If a stale `mapesp_blips.txt` is left in that folder, deleting the folder
   removes it too.

## Menu location

Kerosene menu -> **Addons** -> **Map ESP**. Per-addon settings are stored by
Kerosene under this addon's page and row labels.

## Features

- **On-screen markers** up to a chosen range, nearest first, with a distance
  label and four styles (dot, corner ticks, full frame, label only), adjustable
  opacity, and optional off-screen edge arrows.
- **Categories**: loot, collectible, weapon, activity and other, each with its
  own toggle and colour.
- **Game map blips** on the minimap and pause map through the game's own blips,
  with per-group blip styles, a blip range, a maximum, and an optional
  experimental bigger-blip scale. No radar-texture hook is used.
- **Marker data** loaded from this addon's `mapmarkers.txt`. If MapContrib's
  `mods\Kerosene\addons\io.github.atatotata.mapcontrib\mapmarkers.txt` is newer
  **or larger** and still has more than 1,000 valid markers, that file is used
  instead, matching what the core's local Map ESP does with a newer
  addon-supplied file.
- **Safe natives**: every game call is behind its own SEH guard. A faulting
  native is switched off for the session; three faults switch all of them off.
  Blips also stop after repeated faults.
- **Cheap ticks**: with 8,797 markers, the 5 s file sweep and the blip-list
  write run on `post_job` workers with no natives. The tick only does a bounded
  2D distance scan in ~0.3 ms slices, a bounded number of blip calls (~0.5 ms),
  and the draw.

## Known limits and differences from the built-in Kerosene feature

- **No radar-dot hook.** The core's Visuals radar-dot hook (`mapesp_link.h`) is
  a private-core API and cannot be used by an addon. The "Show on Radar" option
  is therefore **dropped**; use **Game Map Blips** instead, which draws on the
  game's minimap and pause map through natives. There is no per-frame radar
  texture blit.
- **No ground height query.** The data is 2D, so markers are drawn at the
  player's Z + 1 m. This avoids another native and matches the old look
  closely.
- **Link rows have no value label.** The addon API's `add_link` has no
  right-hand value, so the subpage links do not show a summary; the **Map data**
  info row shows marker count and source.
- **No coexistence detection.** The API has no cheap way to enumerate core
  menus, so a core that also ships a built-in Map ESP cannot be detected.
  **Keep one of the two off.** Both loaded at once will draw twice and fight
  over blips; the addon itself still loads and runs.
- **Labels are English only.** Addons cannot ship locale files.
- **Settings** are kept by Kerosene (`item_set_saved`), under the addon's page
  and row labels; no `settings.ini` is written. Defaults are the old ones, and
  every new option defaults off.
- A hot reload cannot remove its own blips (the code is already gone), so the
  addon writes the blip handles to `mapesp_blips.txt` in its data folder and
  the next copy removes what the previous copy of the same process left behind
  about 10 s after start.
- **Untested runtime assumptions.** Drawing from a tick, the fallback
  world-to-screen projection, window-size pixel scaling, and the live blip and
  camera natives have not been exercised by this standalone build in game.

## Coexistence with the built-in Map ESP

If your Kerosene build already contains a built-in Map ESP (for example a
custom build with the core patch), **turn the built-in version off** before
using this addon. The addon cannot detect it, and running both will draw markers
twice and compete for game blips. The addon still loads and runs, only the
result is duplicated.

## Troubleshooting

- Check `mods\ViceHook.log`. Lines to look for:
  - `Map ESP addon ready` - the addon initialised.
  - `MapEsp marker load` - the marker file load job completed.
  - `mapmarkers.txt not found` - the data file is missing from
    `mods\Kerosene\addons\io.github.atatotata.mapesp\`.
  - Native-fault messages - a guarded game call failed and was switched off.
- **Kill switch:** every native call is SEH-guarded. One fault disables that
  native for the session; three faults disable all of them. Blips stop after
  repeated faults. The addon keeps running with whatever still works.
- If nothing draws, confirm Kerosene is 0.13.1-alpha (0.11.0-alpha or newer
  still loads this addon), the addon shows
  under **Addons**, and **Map ESP** itself is switched on (categories alone do
  not enable it).
- If markers appear twice or blips flicker, another Map ESP (built-in or
  MapContrib) is active. Turn one off.

## Building from source

Requirements: Windows, Visual Studio 2022 (or Build Tools) with **Desktop
development with C++**, and PowerShell for packaging.

The addon header and the ViceHook SDK headers/import library are vendored, so a
plain build needs no extra checkout:

```
build.bat
```

This finds `cl.exe` through `vswhere`, builds with `/W4`, and writes
`build\MapEsp.asi`. To use your own copies instead, override the environment
variables:

```
set KEROSENE_INCLUDE=C:\path\to\kerosene\include      (contains kerosene_addon.h; ABI 1.2 header in 0.13.1 - the addon still reports 1.1)
set VICEHOOK_SDK=C:\path\to\vicehook                  (contains inc\natives.h and lib\ViceHook.lib or ViceHook.def)
build.bat
```

To build and produce the release zip:

```
powershell -ExecutionPolicy Bypass -File package.ps1
```

This writes `dist\kerosene-mapesp-v0.1.0.zip` and its `.sha256` file. There is
no CI workflow: the build needs the MSVC toolchain and the vendored import
library, and is verified locally.

## Data format

`mapmarkers.txt` has one marker per line:

```
group|kind|x|y|type|name
```

Groups: `loot`, `collectible`, `weapon`, `activity`, `other`. The optional 7th
field (source id) is read and ignored. X/Y are already game-world coordinates.

## Credits and licence

- Code: MIT, copyright (c) 2026 atatotata. Ported from **Kerosene** (MIT,
  copyright (c) 2026 ACDevkit and the Kerosene contributors); see `LICENSE` and
  `THIRD-PARTY.md`.
- Addon API header: Kerosene 0.13.1 (ABI 1.2 table, by NaVAWU; 1.2 spawning by
  Kyuhl). This addon still reports ABI 1.1 - see the Requirements note above.
- ViceHook SDK: MIT, copyright (c) 2026 Ethan Aldrich; `natives.h` data from the
  ScriptHook VI GTA VI NativeDB, CC BY 4.0. See `third_party/vicehook/`.
- Marker data: **Open GTA 6 Map** by fbritoferreira
  (https://fbritoferreira.github.io/gta6/), CC BY 4.0, with underlying
  landmark data from gtadb.org and contributors, CC BY 4.0. Reformatting and
  coordinate conversion as described in `THIRD-PARTY.md`; keep the attribution
  when redistributing the data.

Author: otattemita <otakun@outlook.com>
