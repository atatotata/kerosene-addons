# Map ESP (Kerosene addon)

Map ESP as a standalone `.asi` addon for **stock Kerosene v0.14.5-alpha** and
later (also still loads on 0.11.0-alpha and newer; see Requirements). It
needs no core patch: the overlay, the marker scan and the game blips
all live in this DLL and are reached only through the public addon API and the
ViceHook SDK. It draws nearby loot, collectible, weapon, activity and other
map markers on screen, can mirror them as minimap / pause-map blips, and can
optionally auto-collect collectible markers into your inventory and pay
stand-in rewards for container markers (loot boxes, SCOOP containers and
safes). Those auto-collect features need a Kerosene fork with the extended
World API (fork ABI minor 12).

> **Untested pre-release (v0.2.0).** This addon has not been tested in a live
> GTA VI game session yet. It builds cleanly and its exports load, but drawing,
> world-to-screen projection, blip calls and shutdown behaviour still need an
> in-game check. Treat it as experimental and report problems.

## Requirements

- Kerosene **0.14.5-alpha or newer** recommended for stock builds (stock
  addon ABI up to **1.3**); this addon reports ABI **1.1** and still loads on
  **0.11.0-alpha or newer**, because loaders accept any addon minor up to
  their own and this addon uses no ABI 1.2/1.3 additions.
- **ViceHook**, as shipped with the Kerosene build you use (Kerosene runs on it).
- **Auto-collect only:** a Kerosene fork with the extended **World API**
  (`item_give` appended after the stock 1.3 fields; fork ABI minor 12).
  Stock Kerosene **0.14.5-alpha** loads the addon and everything else works,
  but auto-collect stays inert and its menu shows *needs Kerosene World API
  fork (item_give)*. The addon still reports ABI 1.1 and does not require the
  fork to load.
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
- **Auto-collect** (off by default, see below): gives nearby collectible
  markers to your inventory through the World API fork's `item_give`, and pays
  stand-in reward items for nearby container markers (loot boxes, SCOOP
  containers and safes), each with its own toggle.
- **Safe natives**: every game call is behind its own SEH guard. A faulting
  native is switched off for the session; three faults switch all of them off.
  Blips also stop after repeated faults.
- **Cheap ticks**: with 8,797 markers, the 5 s file sweep and the blip-list
  write run on `post_job` workers with no natives. The tick only does a bounded
  2D distance scan in ~0.3 ms slices, a bounded number of blip calls (~0.5 ms),
  and the draw.

## Auto-Collect

**Addons -> Map ESP -> Auto-Collect.** Requires a Kerosene fork with the
extended **World API** (`item_give`, fork ABI minor 12). On stock Kerosene
0.14.5-alpha the addon still loads; the **Status** row says *needs Kerosene
World API fork (item_give)* and the option does nothing (no crash, no job
posted).

- **Auto-collect collectibles** (default off, saved): when on, each
  `collectible` marker from the loaded map data that comes within the
  collector radius is given to the player's inventory - item count 1 - and
  marked found in the collection (`item_give` does both).
- **Collect radius** (default 8 m, 3..150 m): 2D distance from the player to
  the marker's map X/Y (Z is ignored, the markers have no height).
- **Collectibles collected**: number of markers already given.
- **Collect nearby now**: runs one sweep immediately (ignores the throttle and
  retry backoff); needs **Auto-collect collectibles** or a container toggle on.

Container rewards (below the collectible options on the same page, under the
heading **Container rewards (stand-in items)**; the page says in plain words
that this pays a reward item chosen by the addon, once per marker, and does
not open or empty the real container):

- **Auto-collect loot boxes** (default off, saved): markers in group `loot`,
  kind `loot` (`Yellow Loot Box` markers, 903 in the bundled file).
- **Auto-collect SCOOP containers** (default off, saved): group `loot`, kind
  `scoop` (`Scoop Container` markers, 369).
- **Auto-collect safes** (default off, saved): group `loot`, kind `safe`
  (`Safe` markers, 326).
- **Container radius** (default 8 m, 3..150 m): 2D distance from the player to
  a container marker. It is separate from the collectible **Collect radius**
  and does not change it.
- The three container toggles work independently of each other and of
  **Auto-collect collectibles**. Group `loot` kinds `towatm` (towable ATMs) and
  `smash` (Smash 'n' Grab shops) are not included.

Behaviour:

- Uses **all** collectible markers in the loaded map data (this addon's
  `mapmarkers.txt`, or the newer/larger MapContrib file when chosen), whatever
  the display toggles and categories say, and also while Map ESP itself is
  off. It never draws anything, and runs in clean mode too. Before markers are
  loaded it simply waits.
- Sweeps run at most every 250 ms and keep **one** `item_give` job in flight;
  `item_give` is only ever called on a `post_job` worker fiber. On
  `KEROSENE_OK` the marker is marked collected and logged
  (`mapesp: auto-collect <name> -> item 0xHASH (<pool>)`). On any other result
  (or a failed `post_job`) the marker stays uncollected, all collection backs
  off for 5 s, and the failure is logged once per result code.
- Collected markers are saved by a stable FNV-1a 64 key of
  `kind|x|y|name` to `collect_state.txt` in the addon's data folder (written
  on a `post_job` worker, falling back to a direct write if the job cannot be
  posted), and loaded on init, so re-entering the area does not give the item
  again and ordinary marker-file updates do not duplicate entries. If the
  state file cannot be written the session still works, in memory only.
- Per-marker item: a deterministic pool per collectible kind
  (`card`, `magazine`, `bottle`, `doubloon`, `meteorite`, `watch`, `treasure`,
  `package`, `flamingo`, `waink`, `easteregg`, `underwater`, `streetart`,
  `mural`, `clothing`), hashes taken from Kerosene's item catalog
  (`data/items.txt`); the item is `pool[key % pool size]`, identical across
  sessions for the same marker. Unknown kinds use a fallback pool of all
  collectible-like categories. The pools are generated into
  `include/collect_items.inc` by `tools/gen_collect_items.py`.
- Container markers use the same queue and timing: **one** `item_give` job in
  flight for collectibles and containers together, the same 250 ms sweep and
  the same 5 s retry backoff. The job is recorded only on `KEROSENE_OK`. When
  both features have a marker in range, the next job alternates between them,
  so neither can hold the other back. A finished job is still recorded if its
  toggle was turned off or the marker list was reloaded while it was running.
  Each container payout is logged as
  `mapesp: container-collect <kind>: <marker name> -> item 0xHASH (<item name>)`
  (for example `mapesp: container-collect safe: Safe - Stash House -> item
  0x... (Diamond Ring)`).
- Container keys are stored in the same `collect_state.txt`. Collectible keys
  are written exactly as before (plain hex). Container keys are written as
  `<hex> loot`, `<hex> scoop` or `<hex> safe`; they are hashed from a different
  domain, so a container key can never equal a collectible key. State files
  written by 0.1.x load unchanged and keep their meaning; builds before 0.2.0
  ignore container lines harmlessly.
- The **Status** row shows `collectibles <collected>/<total>; loot boxes
  <collected>/<total>, SCOOP <collected>/<total>, safes <collected>/<total>`.
  Collected container markers stay on screen and on the map exactly like
  collectible markers: collecting never changed the display for collectibles,
  so it is left alone for containers too.
- Container mapping (generated from the same catalog by
  `tools/gen_collect_items.py`):

  | container kind | item pool (items.txt category / name filter) | pool size |
  |---|---|---|
  | `loot` (loot boxes) | `STAKS Cards` + `Treasures & Relics` | 570 |
  | `scoop` (SCOOP containers) | `STAKS Cards` + jewellery/watches from `Valuables & Watches` | 531 |
  | `safe` (safes) | `Treasures & Relics` + jewellery/watches from `Valuables & Watches` | 75 |

  Left out of the container pools: data, phone, credit-card and weapon-like
  entries of `Valuables & Watches` (`Data`, `Blackmail Data`, `Financial Data`,
  `Personal Data`, `VIP Data`, `Cell Phone`, `Credit Card`, `Gold Blammer`),
  and the categories clothing (`Supplies & Salvage`), tools (`Tools & Lures`),
  passes (`Memberships & Passes`), story items, hunting, food, health,
  notes/photos/maps (they include safe codes), magazines/books, hidden/unused
  and contraband/cash. `towatm` and `smash` markers are not collected.
- Collectible mapping:

  | marker kind | item pool (items.txt category / name filter) | pool size |
  |---|---|---|
  | `card` | `STAKS Cards` | 513 |
  | `magazine` | `Magazines & Comics` + `Books & Movies` | 38 |
  | `bottle` | names containing `Bottle` (`Bottled Note ...`) | 7 |
  | `doubloon` | names containing `Doubloon` | 8 |
  | `meteorite` | names containing `Meteorite` | 14 |
  | `watch` | `Valuables & Watches` | 27 |
  | `treasure` | `Treasures & Relics` | 57 |
  | `package` | `Contraband & Cash` | 26 |
  | `flamingo` | `Contraband & Cash` names containing `Cocaine` | 3 |
  | `waink`, `easteregg`, `underwater` | `Hidden & Unused` | 60 each |
  | `streetart`, `mural` | `Notes, Photos & Letters` | 104 each |
  | `clothing` | `Supplies & Salvage` | 20 |
  | (unknown kind) | all collectible-like categories | 825 |

- **Untested in game.** Auto-collect (collectibles and container rewards) has
  only been built and checked statically; it has not yet given an item in a
  live session.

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
  info row shows marker count and source, and auto-collect shows its own
  **Status** row (collectibles and per-kind container counts) and
  **Collectibles collected** row on its subpage.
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
  - `Map ESP addon ready (v0.2.0)` - the addon initialised.
  - `MapEsp marker load` - the marker file load job completed.
  - `mapmarkers.txt not found` - the data file is missing from
    `mods\Kerosene\addons\io.github.atatotata.mapesp\`.
  - `mapesp: auto-collect ...` - toggle on/off, each collected marker
    (`mapesp: auto-collect <name> -> item 0xHASH (<pool>)`), and throttled
    failure lines (once per result code).
  - `mapesp: container-collect ...` - container toggle on/off and each
    container payout (`mapesp: container-collect <kind>: <marker name> ->
    item 0xHASH (<item name>)`).
  - `mapesp: auto-collect needs the Kerosene World API fork (item_give)` - the host
    has no `item_give`; the option is inert. Check the **Status** row on the
    Auto-Collect page.
  - Native-fault messages - a guarded game call failed and was switched off.
- **Kill switch:** every native call is SEH-guarded. One fault disables that
  native for the session; three faults disable all of them. Blips stop after
  repeated faults. The addon keeps running with whatever still works.
- If nothing draws, confirm Kerosene is 0.14.5-alpha (0.11.0-alpha or newer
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
set KEROSENE_INCLUDE=C:\path\to\kerosene\include      (contains kerosene_addon.h; stock 0.14.5-alpha is ABI 1.3, the fork header is minor 12 - the addon still reports 1.1)
set VICEHOOK_SDK=C:\path\to\vicehook                  (contains inc\natives.h and lib\ViceHook.lib or ViceHook.def)
build.bat
```

To build and produce the release zip:

```
powershell -ExecutionPolicy Bypass -File package.ps1
```

This writes `dist\kerosene-mapesp-v0.2.0.zip` and its `.sha256` file. There is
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
- Addon API header: the Kerosene fork header (stock 0.14.5-alpha 1.3 table, by
  NaVAWU; 1.2 spawning by Kyuhl; World API tail appended, fork ABI minor 12).
  This addon still reports ABI 1.1 - see the Requirements note above.
- ViceHook SDK: 0.29.2 as shipped with Kerosene 0.14.5-alpha (MIT, copyright
  (c) 2026 Ethan Aldrich); `natives.h` data from the ScriptHook VI GTA VI
  NativeDB, CC BY 4.0. See `third_party/vicehook/`.
- Item hashes for auto-collect: Kerosene's item catalog (`data/items.txt`,
  `0xHASH|name|category|group`) from the Kerosene World API fork;
  `include/collect_items.inc` is generated from it by
  `tools/gen_collect_items.py`.
- Marker data: **Open GTA 6 Map** by fbritoferreira
  (https://fbritoferreira.github.io/gta6/), CC BY 4.0, with underlying
  landmark data from gtadb.org and contributors, CC BY 4.0. Reformatting and
  coordinate conversion as described in `THIRD-PARTY.md`; keep the attribution
  when redistributing the data.

Author: otattemita <otakun@outlook.com>
