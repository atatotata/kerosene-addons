# Loot ESP — a standalone Kerosene addon

`LootEsp.asi` carries Kerosene's Loot ESP as an addon, so it runs on **stock Kerosene 0.11.0-alpha** with no core
patches and keeps working across new alphas. It builds only against the stock addon header
(`include/kerosene_addon.h`, ABI 1.1) and the ViceHook SDK; it includes no Kerosene internal header and links nothing
from `Kerosene.exe`.

- Addon id: `io.github.atatotata.lootesp`
- ABI: 1.1 (exports `kerosene_addon_info`, `kerosene_addon_init`, `kerosene_addon_shutdown`)
- Author: otattemita <otakun@outlook.com>

## Install

```
mods\
  Kerosene.asi
  LootEsp.asi
  Kerosene\
    addons\
      io.github.atatotata.lootesp\
        loot.txt
```

`LootEsp.asi` goes next to `Kerosene.asi`. The addon's data folder is created by Kerosene; if `loot.txt` is missing
there, the addon writes a small default one on first load. The release folder in this repo has that layout ready.

**Keep only one Loot ESP on.** If you also run a custom Kerosene core that still has Loot ESP, turn one of them off:
two overlays will double-draw markers (and scan the pool twice).

## Menu

The addon's first page is its entry on the **Addons** page.

**Loot ESP page**

- Loot ESP (toggle), Loot range (20–200 m, step 10), Marker style (Dot / Corners / Frame / Label only),
  Marker opacity (20–100 %)
- Hide looted containers, Grey out instead of hide — shown as unavailable: the game call they need faulted in
  0.11.0 (`_IS_ENTITY_FULLY_LOOTED`), so these rows are informational and default off.
- Hide items on me, Off-screen arrows, Show distance, Status
- Weapon / Ammo / Cash / Drugs / Pickup / Container / Other category toggles
- Link to Tools

**Tools page**

- Log nearby objects — walks the object pool within 200 m and writes the 30 nearest to `ViceHook.log` (hash, weapon
  flag, distance, relative position, vtable RVA, `+0x30` type byte, loot.txt label). Also reloads `loot.txt`.
- Log what I'm looking at — uses `GET_PLAYER_INTERACTION_TARGET_ENTITY`, the handle-to-entity function, the archetype
  hash, model id, distance and line of sight. Writes one line to the log.
- Object Finder (toggle) — draws a dot and the 64-bit model hash of every object in range, loot or not. Works with
  Loot ESP off.
- Model List — the number of names loaded from the addon's `loot.txt`.

Defaults match the current core page: Loot ESP off, range 60, all seven categories on, hide items on me on, off-screen
arrows off, show distance on, style Dot, opacity 60. Settings persist with `item_set_saved` in the addon's
`values.ini` (Kerosene's per-addon save store, in the addon data folder).

## Behaviour

- Scanning is pure memory work and runs on `post_job`, never on the render tick. The tick only schedules a pass and
  draws the last snapshot.
- Markers are drawn by the addon with ViceHook `drawRect` / `drawText` from `register_tick`: Dot, Corners, Frame or
  Label only, a per-item distance fade, the opacity row, labels with distance, off-screen edge markers, and grey
  markers for a future "looted" state.
- Nothing is drawn while Kerosene's clean recording mode or hidden-from-capture state is on, and `EFFECTS_OFF` turns
  both Loot ESP and Object Finder off.
- Carried items are hidden without natives: within 1.2 m of the player, or moved more than 0.5 m since the previous
  pass (items on other peds/vehicles). The Object Finder ignores those filters on purpose.

## Build

```
build.bat
```

The script finds `cl.exe` through vswhere, generates `ViceHook.lib` from `ViceHook.def` when the SDK has no import
library, and compiles with `/W4`. Paths are environment-overridable:

- `KEROSENE_INCLUDE` — folder containing `kerosene_addon.h`
  (default `C:\TMP\opencode\kerosene-pr-mapesp\include`)
- `VICEHOOK_SDK` — ViceHook SDK root with `inc\natives.h`
  (default `C:\TMP\opencode\kerosene-0110\sdk\vicehook`)
- `KEROSENE_DIR` — convenience fallback for both (`%KEROSENE_DIR%\include`, `%KEROSENE_DIR%\sdk\vicehook`)

The build copies the result and `loot.txt` into `release\` in the layout above. `build.bat` itself is the same pattern
as the MapContrib addon.

## Native hashes

All calls are made through the ViceHook SDK (`vh::invoke`), each in its own `__try`/`__except`. A fault disables that
native for the session; the third distinct fault disables every native.

| Native | Hash | Used by |
| --- | --- | --- |
| `PLAYER::PLAYER_PED_ID` | `0x6471F11FF69D8A77` | player position every active tick |
| `ENTITY::GET_ENTITY_COORDS` | `0x6C660BB25792A0F9` | same |
| `GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD` | `0x3374F13934AF2850` | marker projection |
| `CAM::GET_FINAL_RENDERED_CAM_COORD` | `0x13D4BE90ACAD1FDA` | fallback projection, edge arrows |
| `CAM::GET_FINAL_RENDERED_CAM_ROT` | `0x7A22D9359FD97A42` | fallback projection, edge arrows |
| `CAM::GET_FINAL_RENDERED_CAM_FOV` | `0xE1AF7095FB508868` | fallback projection |
| `ENTITY::HAS_ENTITY_CLEAR_LOS_TO_COORD` | `0x394591B3F36240B7` | Log what I'm looking at |
| `PLAYER::GET_PLAYER_INTERACTION_TARGET_ENTITY` | `0x3CD0DB1EC11E0857` | Log what I'm looking at |
| `ENTITY::GET_ENTITY_MODEL` | `0x6DEF2C9A2589560C` | Log what I'm looking at |

Game functions / layout constants (memory only, no native):

- object pool `Kerosene.exe+0x0ABBE7C0+0x20`; weapon vtable `+0x06505580`; handle→entity `+0x050AB0D0`
- entity position `+0x70/+0x74/+0x78`, int16 `+0x7C/+0x7E`, archetype `+0x20`, type byte `+0x30`, hash `archetype+0x60`
- game build guard: `getGameVersion() == 1794606036` (1.0.2.1)

## Ported, dropped, changed

Ported from `src/loot.cpp`:

- The whole pure-memory pool walk with the same memo, archetype cache, VirtualQuery region cache, block copy, range
  and nearest-40 logic.
- `loot.txt` parsing, the worldsmith label rules (`weaponLabel`, `propLabel`), categories, colours and defaults.
- Carry/hide-on-me heuristics (1.2 m, 0.5 m moved, bounded seen map).
- Marker styles, fade, alpha, labels, off-screen edge markers and the distance row.
- Status, the Object Finder and both logging actions.

Dropped or changed:

- The hide/grey looted rows are informational. `_IS_ENTITY_FULLY_LOOTED` faulted in the core too; no native replaces it.
- Scanning is one synchronous pass on `post_job` instead of a 0.30 ms/tick time slice. The tick never walks the pool;
  the worker may take a few milliseconds for a full 40,000-slot pool.
- Drawing uses the raw ViceHook helpers instead of `visuals::look()` / `ui::*`. Text size, outline and distance fade
  are fixed to the core's small/text defaults; there is no Visuals page integration from inside an addon.
- Settings live in the addon's `values.ini` through `item_set_saved` rather than `settings.ini` keys.
- The addons API has no per-row `.na()`/disable: the unavailable rows use the NA badge plus a text row.
- English only: **addons cannot ship locales** in Kerosene 0.11.0, so all labels are English. Kerosene translates its
  own pages, not addon text.

## Untested runtime assumptions

- Drawing from an addon tick works: ViceHook's draw list is cleared each frame and the addon tick runs every frame, but
  this build has not been run in game. If markers flicker or persist, that assumption is the first to check.
- The object-pool and archetype offsets are copied from 0.11.0 and guarded by the exact game build (1.0.2.1). A new
  game build disables the scan with "Unavailable: needs game build 1.0.2.1" instead of reading wrong memory.
- `GET_SCREEN_COORD_FROM_WORLD_COORD` is tried first; the own-projection fallback needs a correct camera rotation unit
  (learned at runtime) and the game window's client aspect. Active-window aspect is used when the game is focused.
- The handle→entity function is called only by "Log what I'm looking at", trying both 32-bit halves of the handle, as
  the core did. A fault disables the row's data for the session.
- `loot.txt` model keys are the MurmurHash3 lo64 of the lower-case name, matching `util::modelKey`; seed names remain
  unverified against a live game.

## Credits

`loot.txt`, its format and the weapon/prop label rules come from worldsmith by worldsmithh (GPL-3.0-or-later); this
addon is a port of Kerosene's own Loot ESP module.
