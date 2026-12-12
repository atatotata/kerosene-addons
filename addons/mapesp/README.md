# Map ESP (Kerosene addon)

Map ESP as a standalone `.asi` addon for **stock Kerosene v0.11.0-alpha** and later. It needs no core patch, so it
keeps working across new alphas: the overlay, the marker scan and the game blips all live in this DLL, reached only
through the public addon API and the ViceHook SDK.

## Install

1. Copy `MapEsp.asi` next to `Kerosene.asi` (as with any Kerosene addon).
2. Copy `addons\io.github.atatotata.mapesp\` into Kerosene's addons folder, so you end up with
   `mods\Kerosene\addons\io.github.atatotata.mapesp\mapmarkers.txt`.
   The data folder is created automatically if it is missing, but the marker file has to be there.
3. Open Kerosene → Addons → **Map ESP**. Everything is off by default; turn on **Map ESP**, then choose categories,
   range and style.

`release\` already has this layout:

```
release\MapEsp.asi
release\addons\io.github.atatotata.mapesp\mapmarkers.txt
```

## Features

- **On-screen markers** up to a chosen range, nearest first, with a distance label and four styles (dot, corner ticks,
  full frame, label only), adjustable opacity, and optional off-screen edge arrows.
- **Categories**: loot, collectible, weapon, activity and other, each with its own toggle and colour.
- **Game map blips** on the minimap and pause map through the game's own blips, with per-group blip styles, a blip
  range, a maximum, and an optional experimental bigger-blip scale. No radar-texture hook is used (see Limits).
- **Marker data** loaded from this addon's `mapmarkers.txt`. If MapContrib's
  `mods\Kerosene\addons\io.github.atatotata.mapcontrib\mapmarkers.txt` is newer **or larger** and still has more
  than 1,000 valid markers, that file is used instead, matching what the core's local Map ESP does with a newer
  addon-supplied file.
- **Safe natives**: every game call is behind its own SEH guard. A faulting native is switched off for the session;
  three faults switch all of them off. Blips also stop after repeated faults.
- **Cheap ticks**: loading 8,797 markers, the 5 s file sweep and the blip-list write run on `post_job` workers with no
  natives. The tick only does a bounded 2D distance scan in ~0.3 ms slices, a bounded number of blip calls (~0.5 ms),
  and the draw.

## Limits and deliberate differences from the in-core feature

- **No radar-dot hook.** The core's Visuals radar-dot hook (`mapesp_link.h`) is a private-core API and cannot be used
  by an addon. The "Show on Radar" option is therefore **dropped**; use **Game Map Blips** instead, which draws on the
  game's minimap and pause map through natives. There is no per-frame radar texture blit.
- **No ground height query.** The data is 2D, so markers are drawn at the player's Z + 1 m. This avoids another native
  and matches the old look closely.
- **Link rows have no value label.** The addon API's `add_link` has no right-hand value, so the subpage links don't
  show a summary; the **Map data** info row shows marker count and source.
- **No coexistence detection.** The API has no cheap way to enumerate core menus, so a core that also ships a built-in
  Map ESP (our custom build) cannot be detected. **Keep one of the two off.** Both loaded at once will draw twice and
  fight over blips; the addon itself still loads and runs.
- **Labels are English only.** Addons cannot ship locale files.
- **Settings** are kept by Kerosene (`item_set_saved`), under the addon's page and row labels; no `settings.ini` is
  written. Defaults are the old ones, and every new option defaults off.
- A hot reload cannot remove its own blips (the code is already gone), so the addon writes the blip handles to
  `mapesp_blips.txt` in its data folder and the next copy removes what the previous copy of the same process left
  behind about 10 s after start.

## Build

`build.bat` looks for `cl.exe` through vswhere and links the ViceHook import library (building it from `ViceHook.def`
when only the SDK is present). Override paths with environment variables:

```
set KEROSENE_INCLUDE=C:\path\to\kerosene\include      (contains kerosene_addon.h; ABI 1.1)
set VICEHOOK_SDK=C:\path\to\kerosene\sdk\vicehook     (contains inc\natives.h and ViceHook.def)
build.bat
```

Defaults are the sibling checkouts `..\kerosene-pr-mapesp\include` and `..\kerosene-0110\sdk\vicehook`. The build uses
`/W4` and produces `build\MapEsp.asi`, copied to `release\MapEsp.asi`.

## Untested runtime assumptions

- **Drawing from a tick.** `drawRect`/`drawText` are called from `register_tick`, once per frame, in normalised window
  coordinates (0..1, origin top left) with size as a fraction of window height. This has not been checked in a live
  game build: if the ViceHook overlay list is presented before Kerosene's tick, the overlay could lag a frame or need a
  different hook point.
- **Window size for pixel scaling.** Marker thickness is derived from `GetForegroundWindow()`'s client rect (fallback
  1920×1080). If another window is foreground while playing, the overlay is still placed correctly (0..1 space) but the
  marker line thickness may look slightly off.
- **World-to-screen.** The native `GET_SCREEN_COORD_FROM_WORLD_COORD` is tried first. The fallback projection assumes
  the rendered camera rotation is in degrees (as in GTA V) and uses the client-rect aspect ratio.
- **Live native results.** Blip add/remove/exists/scale and the camera natives have the same hashes the core uses, but
  they have not been exercised by this standalone build in game. The addon removes its blips in `shutdown`; if Kerosene
  ever calls `shutdown` under the loader lock the SEH guards turn a fault into a session kill rather than a crash, and
  the leftover file is the fallback.

## Credits and licence

Marker data: **Open GTA 6 Map** by fbritoferreira and the gtadb.org contributors, licensed **CC BY 4.0**
(<https://fbritoferreira.github.io/gta6/>). The shipped `mapmarkers.txt` is that data, reformatted as
`group|kind|x|y|type|name`. This addon's code is provided as-is for use with Kerosene; keep the CC BY 4.0 attribution
when redistributing the data.

Author: otattemita <otakun@outlook.com>
