# Stat Editor

A standalone [Kerosene](https://kerosene.gg) addon that lets you manually edit
the player's **Health**, **Stamina** and **Focus**, with saved values and
**Lock** toggles that can be re-applied automatically after a load.

**Stat Editor 0.3.1 is stats-only.** The Body Shape editor, exact NPC body
copy, the Copy Body from Model catalog picker and Remembered Takeover that
lived in 0.2.x were split out into a separate addon, **BodyShapeTakeover**
(`BodyShapeTakeover.asi`, addon id `io.github.atatotata.bodyshape`, package
`kerosene-bodyshape-takeover-v0.1.0.zip`). Install that addon alongside Stat
Editor if you want those features. The two addons are independent, share no
files, and Stat Editor no longer links to Body Shape or Remembered Takeover
and makes no Kerosene World API calls.

> **Test status.** v0.3.1 builds cleanly, but has not been played in game by
> the author yet. The Health calls are the same ones core Kerosene's Heal
> uses; the Stamina and Focus setters are estimated from Kerosene's own
> natives and may not land exactly on the value you pick.
> Every user change logs what the game read back, so if a stat does not stick
> check `ViceHook.log` (see Troubleshooting).

## Requirements

- **Kerosene 0.14.5-alpha or later recommended.** Stat Editor 0.3.1 is
  rebuilt and checked against stock Kerosene 0.14.5-alpha (addon ABI 1.3); it
  is stats-only and needs nothing newer than addon ABI 1.0, so stock Kerosene
  0.12/0.13/0.14.2/0.14.5 (addon ABI 1.0-1.3) and World-API fork builds all
  load it. It reports addon ABI 1.0 to Kerosene and only calls newer API
  fields when they exist (`KEROSENE_API_HAS`). It does not use any World API
  and does not need the fork.
- **ViceHook**, as shipped with Kerosene.
- **Windows x64.** No other addons needed. For Body Shape / Takeover, install
  the separate BodyShapeTakeover addon.

## Install

1. Close the game.
2. If you are upgrading from 0.2.x, delete the old `StatEditor.asi` (keep
   `values.ini`).
3. Copy `mods\StatEditor.asi` from the zip into
   `mods\Kerosene\addons\io.github.atatotata.statedit\` in your GTA VI
   install, next to Kerosene's own files.
4. Start the game and open Kerosene's menu. Stat Editor adds its own
   **Stat Editor** page.

Uninstall by deleting `mods\Kerosene\addons\io.github.atatotata.statedit\StatEditor.asi`
(and the folder if you also want to remove saved values).

## Where the menu is

Kerosene's menu shows a **Stat Editor** page. It is one page, stats only:

| Section | Rows |
| --- | --- |
| Health | `Health Now` (live readout), `Health Value` (0-1000, step 5), `Lock Health` |
| Stamina | `Stamina Now` (live readout), `Stamina Value` (0-200, step 5), `Lock Stamina` |
| Focus | `Focus Now` (live readout), `Focus Value` (0-100, step 0.5), `Lock Focus` |
| Load | `Auto-apply Saved Values & Locks on Load` |

The page title and every row label are unchanged from 0.2.x.

## Save / restore behaviour (Auto-apply)

- **Values** (`Health Value`, `Stamina Value`, `Focus Value`), the three
  **Locks** and the **Auto-apply** toggle are saved by Kerosene in
  `mods/Kerosene/addons/io.github.atatotata.statedit/values.ini`.
- Because the page title and all stat / Lock / auto-apply row labels are the
  same as in 0.2.x, existing `values.ini` entries restore unchanged after the
  upgrade.
- **Auto-apply Saved Values & Locks on Load** re-applies the saved Values and
  arms the saved Locks once after a load, once the player ped is alive. If the
  setting is off, saved Values are not applied; saved Locks stay off until you
  turn them on. Switching Auto-apply off leaves already armed Locks alone
  until the next load.
- The core-owned `bodyshape.ini` and `takeover.ini` files are not read or
  written by Stat Editor.

## How the stats are set

- Changing **Health Value** applies it immediately.
- **Stamina** and **Focus** are re-applied while their Lock is on (the lock
  loop runs about every 0.45 s and only writes when the value drifted).
- **Focus at or above the full meter:** the full Focus meter depends on the
  character's Focus level and is learned on the first apply. A Focus Value at
  or above it (for example 100 on a character whose meter holds 20) is clamped
  to the full meter: the value shown and saved becomes the full meter, the
  meter is filled once, and Lock Focus then accepts it at full instead of
  refilling it every time the meter drains. A Focus Value below the full
  meter keeps working as before (the lock holds it at the level reached).
- **Ped changes:** the player ped is followed through Kerosene's player
  spawned event (addon ABI 1.3, so Kerosene 0.14.2-alpha and later) and a poll
  of `PLAYER_PED_ID`, so older hosts work too. The Focus learn cache and hold
  level are reset only on a real change (respawn, model change, Jason /
  Lucia, ped swap, loading a save); a ped reference the game only refreshed
  for the same ped is adopted silently.
- The `* Now` rows are read a few times per second, only while the menu is
  open.
- Every user change is logged, together with what the game read back.

## Compatibility

- Reports `abi_major=1, abi_minor=0`, flags `0`, id
  `io.github.atatotata.statedit`, name `Stat Editor`, version `0.3.1`.
- Exports exactly three functions: `kerosene_addon_info`,
  `kerosene_addon_init`, `kerosene_addon_shutdown`.
- Compiles and runs against stock Kerosene 0.14.5-alpha and 0.14.2-alpha
  (header ABI 1.3) and against the vendored World-API fork header (ABI 1.21).
  Stat Editor is stats-only: it makes no World API calls, and no longer needs
  the fork.
- Rebuilt for Kerosene 0.14.5-alpha: the vendored `include/kerosene_addon.h`
  (fork header, ABI 1.21) and the ViceHook SDK (0.33.0, from 0.15.0-alpha)
  were re-vendored; no behaviour change, version stays 0.3.0.
- Log prefix: `statedit:`.

## Known limits

- Not yet played in game by the author. Stamina and Focus setters are
  estimated from Kerosene's natives and may not land exactly on the chosen
  value; the read-back is logged.
- Health is clamped by the game to the ped's max health.
- Stats are for the player ped (Jason / Lucia) only.

## Troubleshooting

Check `ViceHook.log` in your GTA VI folder for lines starting with `statedit:`.

- `statedit: Stat Editor 0.3.1 ready (Kerosene ..., ABI 1.0, game ...)` - the
  addon loaded. A rejected-ABI line means your Kerosene is older than addon
  ABI 1.0.
- `statedit: <stat>: set X -> read back Y` - logged for every user change; if
  Y differs from X the game refused or clamped the value.
- `statedit: focus value X is above this character's full meter Y; clamped to
  the full meter` - the Focus Value you picked was above what this
  character's Focus can hold; the value (and the saved value) was set to the
  full meter.
- `statedit: player ped changes: Kerosene player spawned event subscribed` /
  `... watching the player ped directly (no player spawned event)` - logged
  once at load; the second line means your Kerosene is older than addon ABI
  1.3 and the addon polls the player ped instead.
- `statedit: player ped changed; Focus learn cache reset` - logged only when
  the player ped really changed (respawn, model change, character switch,
  ped swap, a load).
- `statedit: load settle: auto-apply on/off ...` - logged once per load when
  the saved auto-apply setting is settled.
- `statedit: native <name> faulted: off for this session` - a game native
  threw; the addon switches that one native off for the rest of the session
  rather than crashing the menu.
- Looking for Body Shape or Remembered Takeover? They are not part of Stat
  Editor from 0.3.0 on; install the BodyShapeTakeover addon.

## Building from source

`build.bat` builds `build\StatEditor.asi` with MSVC (`/W4`, x64). It uses the
vendored `include\kerosene_addon.h` and `third_party\vicehook\`. Override with
`KEROSENE_INCLUDE` / `VICEHOOK_SDK` to build against other trees, e.g. the
stock Kerosene 0.14.5-alpha or 0.14.2-alpha header.

`package.ps1` runs `build.bat` and produces
`dist\kerosene-statedit-v0.3.1.zip` (with `README.txt`, `LICENSE`,
`THIRD-PARTY.md`) plus a `.sha256` file.

## Credits and licence

MIT. Copyright (c) 2026 atatotata. Portions from Kerosene, (c) 2026 ACDevkit
and the Kerosene contributors, MIT. See `LICENSE` and `THIRD-PARTY.md`.
