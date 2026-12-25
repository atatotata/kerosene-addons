# World Timers (Kerosene addon)

World Timers is a standalone `.asi` addon for Kerosene that adds a **World
Timers** page under Addons. It is meant to reset the game's open-world cooldown
timers on request:

- **Reset Gang Hideout Timers** — gang hideout respawn timers.
- **Reset Vehicle Fence Timers** — the vehicle-fence sale cooldown and its
  daily cap.
- **Reset Vendor Timers** — vendor restock timers.
- **Reset All Open-World Timers** — all three groups at once.

> **Not functional yet (v0.1.0 scaffold).** The backend behind the World API
> call is inert: no timer address, table offset or signature is mapped for
> game build **1.0.2.1** (`1794606036`). Every action resets nothing and
> reports `0 timers reset; timer map not available for this game build`. The
> addon itself is complete — menu, Status row, one-at-a-time worker job, result
> reporting and the host check — and needs no change once a live-session
> discovery pass fills in Kerosene's timer table. It has not been played in
> game yet.

## Requirements

- **Kerosene 0.15.0-alpha or newer** with **ViceHook** (as shipped with your
  Kerosene build; the re-vendored SDK is ViceHook 0.33.0). The addon reports
  addon ABI **1.1** (the oldest table its own rows need) and never touches the
  fork's World API `world_timers_reset` field unless the host advertises it
  (`KEROSENE_API_HAS`, which checks `api->size` against the field's offset), so
  stock 0.14.5-alpha (addon ABI minor 3) loads it, and so do older stock builds
  from 0.11.0-alpha onward.
- **For the reset actions to do anything:** a Kerosene build with **World API
  1.6**, the custom fork (`kerosene-worldapi`; rebased on upstream
  0.14.5-alpha, header `KEROSENE_ADDON_ABI_MINOR` 21 now: the fork is ABI 1.21
  overall, but `world_timers_reset` is still the ABI 1.6 field appended after
  `item_give`, and its contract is unchanged; later fork fields are appended
  after it).
  - On **stock Kerosene 0.14.5-alpha** (addon ABI minor 3, table ends at
    `addon_info`) the addon still loads and the World Timers page is created.
    The Status row says *Needs Kerosene World API 1.6
    (world_timers_reset)*, and pressing an action only shows a notification and
    a throttled log line saying the same. The new API field is never touched
    (`KEROSENE_API_HAS(api, world_timers_reset)` is false there).
  - On the fork today the call exists, but its backend answers `KEROSENE_ERROR`
    because the timer map is not mapped yet (see above). The actions report
    that plainly and never claim success.
- The game build this was made against: **GTA VI 1.0.2.1**, build
  `1794606036`. The backend checks the build and refuses any other one; other
  game builds are untested.

## Install

1. Unzip the release into your game folder (next to the game executable) so
   the files land as:
   ```
   mods\WorldTimers.asi
   README.txt
   LICENSE
   THIRD-PARTY.md
   ```
2. Start the game and open the Kerosene menu.
3. Go to **Addons → World Timers**.

## Menu

| Row | What it does |
| --- | --- |
| **Status** (info row) | `Actions available; timer map pending` until the first reset; then `Timer map not available for this game build` while the backend is unmapped, `Last reset: N timer(s)` after a mapped reset, or `Last reset failed; see the log`. On stock Kerosene 0.14.5-alpha: `Needs Kerosene World API 1.6 (world_timers_reset)`. |
| **Reset Gang Hideout Timers** | Asks the World API to reset the gang hideout respawn timers (mask `1`). |
| **Reset Vehicle Fence Timers** | Asks the World API to reset the vehicle-fence sale cooldown and its daily cap (mask `2`). |
| **Reset Vendor Timers** | Asks the World API to reset the vendor restock timers (mask `4`). |
| **Reset All Open-World Timers** | Asks the World API to reset all three groups (mask `1|2|4`). |

Each action posts **one** `post_job` worker job; the reset itself runs on the
worker fiber, never on the UI fiber. Only one job is in flight at a time: a
press while one is running (or while its result is still waiting to be shown)
is refused with a notification. The result is shown as a Kerosene notification
and one log line; an identical log line within 5 seconds is dropped (the
notification is always shown). Nothing runs at start-up, on a tick or on a
key, and no options or data are saved.

## Current state and what happens on each action

| Host | Status row | Pressing an action |
| --- | --- | --- |
| Stock Kerosene 0.14.5-alpha (addon ABI minor 3, no `world_timers_reset`) | `Needs Kerosene World API 1.6 (world_timers_reset)` | Notification + one throttled log line: `World Timers: <action>: needs Kerosene World API 1.6 (world_timers_reset); not available on this host`. Nothing posted. |
| Fork, World API 1.6 field (fork ABI 1.21, minor 21), backend unmapped (today) | `Actions available; timer map pending`, then `Timer map not available for this game build` | Worker job calls `world_timers_reset(mask)`; the backend logs one throttled `worldtimers:` line, touches nothing and returns `-KEROSENE_ERROR`; the addon notifies/logs `World Timers: <action>: 0 timers reset; timer map not available for this game build`. |
| Fork, World API 1.6 field (fork ABI 1.21, minor 21), backend mapped (later) | `Last reset: N timer(s)` | `World Timers: <action>: reset N timer(s)` (or `0 timers reset` when nothing needed clearing). |

A successful reset only reports what the backend actually cleared; a slot that
faults is skipped and not counted.

## Safety

- **Manual, local, single-player use only.** Resetting cooldown timers changes
  game state (hideouts, fence payouts and vendor stock can become available
  again earlier than the game intended). Do not use it in GTA Online or any
  mode with other players. Back up your save first.
- The addon calls **no game native** and touches no game memory. It only calls
  Kerosene's public addon API (`menu_create`, `add_info`, `add_action`,
  `post_job`, `register_tick`, `notify`, `log`, and `world_timers_reset` when
  present). Every game-memory read or write — when the backend is mapped — is
  Kerosene's, under a game-build check and SEH guard.
- The backend only accepts build `1794606036` (1.0.2.1). On any other build it
  reports unmapped and touches nothing.
- No timer address is invented or guessed in this release: the backend's timer
  table is empty.

## Troubleshooting

- **The addon doesn't show up.** See `docs/ADDONS.md` in the Kerosene
  repository ("If an addon doesn't show up"): Kerosene 0.15.0-alpha and ViceHook
  must be installed, and `mods\WorldTimers.asi` must sit in the game's `mods`
  folder.
- **Status says "Needs Kerosene World API 1.6 (world_timers_reset)".** You are
  on stock Kerosene or a fork without World API 1.6. The addon loaded fine;
  only the reset call is missing.
- **Status says "Timer map not available for this game build".** Expected in
  this release: the backend is not mapped yet for game build 1.0.2.1.
- **Check `mods\ViceHook.log`** for `worldtimers:` lines: `World Timers addon
  ready (World API 1.6 world_timers_reset present)`, `worldtimers: reset mask
  0x1 -> 0 (...) [timer map not yet available for game build 1794606036]`, and
  the addon's result line.

## Building from source

Requirements: Visual Studio 2022 (or newer) with the "Desktop development with
C++" workload (MSVC `cl`, `lib`). `build.bat` locates `vcvars64.bat` through
`vswhere` (or the default install paths) and compiles the single translation
unit `src\worldtimers_addon.cpp` with `/std:c++17 /O2 /EHsc /MT /LD /utf-8 /W4
/Brepro`.

```
build.bat        builds build\WorldTimers.asi (zero warnings at /W4)
package.ps1      runs build.bat, then makes dist\kerosene-worldtimers-v0.1.0.zip,
                 dist\kerosene-worldtimers-v0.1.0.zip.sha256 and dist\RELEASE_NOTES.md
```

- `KEROSENE_INCLUDE` (folder containing `kerosene_addon.h`) defaults to
  `include\`; `VICEHOOK_SDK` (folder containing `inc\natives.h`) defaults to
  `third_party\vicehook\`. Override either in the environment.
- By default the vendored `include\kerosene_addon.h` (World API fork
  header, ABI 1.21 overall with `world_timers_reset` still the ABI 1.6 field
  after `item_give`, on top of upstream 0.14.5-alpha's addon ABI 1.3) is used.
  To build
  against another Kerosene checkout, point `KEROSENE_INCLUDE` at its `include`
  folder; the addon only needs fields that
  exist in every addon ABI 1.1 header, plus the feature-detected
  `world_timers_reset`.
- `WorldTimers.asi` exports exactly `kerosene_addon_info`,
  `kerosene_addon_init` and `kerosene_addon_shutdown`, and imports only
  `KERNEL32.dll` (it makes no native calls).

Repository layout:

```
src\worldtimers_addon.cpp      the whole addon (one translation unit)
include\kerosene_addon.h       vendored Kerosene addon API header
                               (fork ABI 1.21; World API 1.6 field
                               `world_timers_reset`, stock ABI 1.3 prefix)
third_party\vicehook\          vendored ViceHook SDK (ViceHook 0.33.0:
                               headers, ViceHook.def, VERSION)
build.bat, package.ps1         build and package scripts
```

## Credits and licence

MIT (c) 2026 atatotata. See `LICENSE` (which appends Kerosene's MIT notice)
and `THIRD-PARTY.md` for Kerosene, the addon API header and the ViceHook SDK.
GTA VI, Grand Theft Auto and Vice City are trademarks of Take-Two Interactive;
this project is not affiliated with or endorsed by Rockstar Games or Take-Two.
