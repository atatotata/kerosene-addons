# Stat Editor

A standalone [Kerosene](https://kerosene.gg) addon that lets you manually edit
the player's **Health**, **Stamina** and **Focus**, with a **Lock** toggle for
each stat that keeps the chosen value in place.

> **Untested pre-release.** This is v0.1.0, the first build. It has not been
> played in game yet. The Health calls are the same ones core Kerosene's Heal
> uses; the Stamina and Focus setters are estimated from Kerosene's own stamina
> and Focus natives and may not land exactly on the value you pick. Each time
> you change a value the addon logs what the game read back, so if a stat does
> not stick, check `ViceHook.log` (see Troubleshooting).

## Requirements

- **Kerosene 0.14.2-alpha or later recommended** (the addon loads on stock
  Kerosene 0.12/0.13/0.14.2 and on the ABI 1.6 World-API fork; it reports
  addon ABI 1.0 to Kerosene and only calls newer API fields when they exist).
- ViceHook, as shipped with Kerosene.
- Windows x64. No other addons are needed and nothing else is modified.

## Install

1. Close the game.
2. Copy `mods\StatEditor.asi` from the release zip into
   `mods\Kerosene\addons\io.github.atatotata.statedit\` under your GTA VI
   install (the same folder layout Kerosene uses for addons).
3. Start the game and open the Kerosene menu. **Stat Editor** is listed under
   **Addons**.

Upgrade by replacing `StatEditor.asi`. Uninstall by deleting the
`io.github.atatotata.statedit` folder; your chosen values stay in its
`values.ini` and are ignored.

## Where the menu is

Kerosene menu → **Addons** → **Stat Editor**. The page is the addon's own
top-level page:

```
---- Stat Editor: manual player Health, Stamina and Focus ----
---- Health ----
Health Now        <current> / <max>
Health Value      <number>   (stepper, 1..1000, step 5, saved)
Lock Health       [off/on]
---- Stamina ----
Stamina Now       <current> / <max>
Stamina Value     <number>   (stepper, 0..200, step 5, saved)
Lock Stamina      [off/on]
---- Focus ----
Focus Now         <current> [/ <full>] or "off"
Focus Value       <number>   (stepper, 0..100, step 0.5, saved; badge N/A while Focus is off)
Lock Focus        [off/on]
```

- **… Now** rows are live readouts, refreshed every 0.5 s. When the player ped
  is missing or dead they show `no player`. `Focus Now` shows `off` when Focus
  is disabled for the current character.
- **… Value** rows are the manual editors (Kerosene's number steppers). A
  value applies as soon as you change it.
- **Lock …** toggles are not saved: they start **off** every session. Switching
  one on applies the chosen value at once.

## How the stats are set

- **Health** — 1 up to your character's current maximum Health
  (`GET_ENTITY_MAX_HEALTH(p, FALSE)`); a higher choice is clamped. Set with
  `SET_ENTITY_HEALTH(p, value, Entity{}, FALSE, FALSE)`, the same call core
  Kerosene's Heal uses. Lock Health re-applies when current Health differs from
  the clamped value.
- **Stamina** — 0 up to your character's maximum Stamina. The setter resets
  stamina (`_RESET_PED_STAMINA`) and restores the target
  (`_RESTORE_PED_STAMINA`, the call core Kerosene's Unlimited Stamina uses with
  100), reads back, and if that is not near the target tries the change-style
  call (`_CHANGE_PED_STAMINA`) with the difference. Lock Stamina re-applies
  when current stamina is more than 0.5 away from the target.
- **Focus** — 0 to 100 (0 empties the meter). The full meter depends on the
  character's Focus level (core Kerosene notes about 7 per charge and 13 full
  at level 1), so the addon learns "full" by charging until a charge adds
  nothing (`VI_CHARGE_SPECIAL_ABILITY`, the call core's Unlimited Focus uses)
  and caches it per character for 30 s; `Focus Now` then shows
  `<current> / <full>`. Setting a value resets the meter
  (`VI_RESET_PLAYER_SPECIAL_ABILITY`) and charges in steps until it reaches the
  target or a charge adds nothing; 0 just resets. The meter is charged in
  steps, so the result can land a little above your choice (half a step for a
  full charge at level 1). Lock Focus re-applies when the meter drops below the
  level the last apply actually reached (or rises above empty when the choice
  is 0), so a target above full never loops.
  When Focus is off for the character (`IS_SPECIAL_ABILITY_ENABLED(p, 0)` is
  false) the readout shows `off`, the editor is no-op and marked N/A, and the
  lock does nothing.

### Lock behaviour

- The tick re-checks the active locks every ~0.45 s. A stat is only re-applied
  when it drifted beyond the small tolerances above.
- Nothing is applied while the player ped is missing or dead (loading screen,
  death, respawn); the lock picks up again once the player is back.
- The Health choice is always clamped to the current maximum, so a lowered or
  raised max Health is respected.

### Logging

Every user change logs what the game read back, at most one line a second (a
burst keeps only the newest line):

```
statedit: health: set 150 -> read back 150 (max 200)
statedit: stamina: set 100.0 -> read back 100.0 (max 100.0)
statedit: focus: set 13.00 -> read back 13.00 (full 13.00)
statedit: health lock: re-applied 150 -> read back 150 (max 200)
```

On load: `statedit: Stat Editor 0.1.0 ready (Kerosene <version>, ABI <major>.<minor>, game <build>)`.
If a native faults, it is switched off for the session and logged
(`statedit: native <name> (0x<hash>) faulted: off for this session`).

## Compatibility

- Loads on stock Kerosene 0.14.2-alpha (addon ABI 1.3) and older 0.12/0.13
  builds (ABI 1.0-1.2), and on the ABI 1.6 World-API fork. `kerosene_addon_info`
  reports id `io.github.atatotata.statedit`, name `Stat Editor`, version
  `0.1.0` and addon ABI minor 0 (the lowest explicit minor: only the ABI 1.0
  fields are called unconditionally). Init requires only those ABI 1.0 fields
  and checks each optional field with `KEROSENE_API_HAS`, never the table's
  full `sizeof`, so stock 0.14.2 (minor 3) still loads. `add_header`,
  `item_set_saved` and `item_set_badge` are used only when the running
  Kerosene has them, so older 1.x builds load too (without the section headers
  or saved values).
- The vendored header is the fork's `feature/world-api-0.14.2` header (ABI 1.6
  fork; stock ABI 1.3 prefix plus the World API tail; commit `212cf01`; see
  `include/VENDORED.md`). The addon does not use any World-API, spawn or
  ped-ammo call.
- ViceHook SDK re-vendored from upstream Kerosene `v0.14.2-alpha` (ViceHook
  0.28.1); the addon only uses `vh::invoke` (`nativeInit`/`nativePush64`/
  `nativeCall`), whose signatures are unchanged. The game build target is still
  `1794606036` in 0.14.2, so the native ids and memory assumptions are unchanged.
- No Kerosene files are modified and nothing is hooked. The addon only calls
  the natives listed in `src/statedit.cpp`.
- Saved values live in Kerosene's own `values.ini` for the addon folder
  (`mods/Kerosene/addons/io.github.atatotata.statedit/`).

## Known limits

- **Stamina and Focus setters are experimental.** They were written from the
  natives Kerosene uses, not yet checked in game. If `statedit: stamina: set`
  or `statedit: focus: set` logs a read-back far from the target, the game
  clamps or ignores that setter; Lock will keep trying (at most once per
  0.45 s) but cannot exceed what the game allows.
- **Focus full value** is learned, not hard-coded: `Focus Now` shows only the
  current amount until you have changed Focus Value (or switched Lock Focus on)
  once for that character.
- **Focus values are charges, not percentages.** The editor's 0..100 range is
  scaled to the meter by the charge procedure above; pick a value at or above
  the learned full to fill the meter.
- **Health is clamped to the current max**, so it cannot overheal past your
  character's maximum.
- Locks do nothing while the player is dead or loading (by design).

## Troubleshooting

- **No Stat Editor page under Addons.** Check `ViceHook.log` for
  `addon io.github.atatotata.statedit` or `statedit:`. A line saying the addon
  was rejected for an addon API version means the Kerosene build is older than
  addon ABI 1.0; a `statedit: Stat Editor 0.1.0 ready (...)` line means it
  loaded.
- **A stat does not change.** Look for the `statedit: ... set ... -> read back
  ...` line: it shows the value the game reported after the setter ran.
- **A lock keeps flipping a stat back.** Switch the Lock off; the addon
  re-applies the chosen value whenever the stat drifts.

## Building from source

Needs Visual Studio 2022's C++ toolset on Windows x64 (no other SDKs).

```
build.bat            -> build\StatEditor.asi (/std:c++17 /O2 /W4 /MT /LD)
package.ps1          -> build + dist\kerosene-statedit-v0.1.0.zip (+ .sha256)
```

`build.bat` uses the vendored header in `include\` and the ViceHook SDK in
`third_party\vicehook\`; override with the `KEROSENE_INCLUDE` and
`VICEHOOK_SDK` environment variables. The source is one file,
`src\statedit.cpp`; the DLL exports exactly `kerosene_addon_info`,
`kerosene_addon_init` and `kerosene_addon_shutdown`.

## Credits and licence

MIT (see `LICENSE`). Header vendored from the Kerosene World-API fork
(https://github.com/ACDevkit/Kerosene); ViceHook SDK by Ethan Aldrich; native
ids from the GTA VI NativeDB by ScriptHook VI. See `THIRD-PARTY.md`. Not
affiliated with Rockstar Games, Take-Two, the VIctory authors, ScriptHook VI,
ViceHook, or the Kerosene authors.
