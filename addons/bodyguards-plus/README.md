# Bodyguards+

Bodyguards+ is a standalone bodyguard squad addon for **stock Kerosene v0.14.5-alpha**. It hires, tasks and persists
its own guards, and it is a Kerosene addon (reports addon ABI 1.2; every fork-only World-API field is optional and
feature-detected, so no World API is required). Kerosene 0.14.5-alpha+ compatible (ABI 1.2 declared; loads on stock
0.14.5 and the 1.22 fork). It does not patch or hook core Kerosene, so it keeps working across new alphas as long as
the addon API does.

> **Untested pre-release.** This is v0.1.27; 0.1.27 has not been tested in game yet (0.1.23-0.1.25 had short live sessions; 0.1.22 was tested). It may crash, misbehave, or fail to
> spawn guards. Back up your Kerosene and save setup first, keep `mods\ViceHook.log` open, and expect to use the
> Diagnostics kill switch. Treat it as a preview, not a finished feature.

## Requirements

- **Kerosene 0.14.5-alpha or later recommended** (addon ABI **1.2** declared; stock Kerosene accepts that). Init requires only the stock ABI 1.2 fields it calls unconditionally (it does not demand the fork's API table size), so stock Kerosene 0.14.5 (ABI 1.3) and the 1.22 World-API fork both load; ViceHook `spawnPed` is only a defensive fallback for a table without `spawn_ped`.
- **ViceHook**, the script hook Kerosene runs on. It comes with Kerosene; you do not install it separately to use the
  addon.
- The game build this is made against: **GTA VI Xbox Series 1.0.2.1**, PE timestamp **1794606036**. Some combat data
  (weapon/ability/movement ids) is hardcoded for this build; on another build the addon degrades gracefully rather
  than guessing. Running it under VIctory, offline, story mode.

## Install

1. Make sure stock Kerosene 0.14.5-alpha or later is installed and working.
2. Unzip `kerosene-bodyguards-plus-v0.1.27.zip` **into the game folder**, so that the files land as:
   - `mods\BodyguardsPlus.asi`
   - (the addon writes its own data under `mods\Kerosene\addons\io.github.atatotata.bodyguardsplus\`)
3. Start the game. The addon's data folder (`settings.ini`, `state.ini`) is created on first run.

The zip has no data files to copy beyond the `.asi`; settings and saved guards are generated at runtime.

## Uninstall

Delete `mods\BodyguardsPlus.asi`. Optionally delete
`mods\Kerosene\addons\io.github.atatotata.bodyguardsplus\` to reset its settings and saved squad.

## Where the menu is

**Kerosene menu → Addons → Bodyguards+.** The root page puts the quick actions first (spawn, size, weapons, attack
aimed, follow, hold, bring, dismiss) and links to the detail pages after them.

## Features

- **Hire** - eight guard types (Private Security, Elite Coast Guard, Penthouse Security, Bouncers, Guardia, Hitman,
  Valentina's Bodyguard, Female Security), four gun loadouts plus Melee and Own Weapons, four toughness levels,
  squad size 1-12, spawn a squad, spawn one, or recruit the ped you are aiming at.
- **Orders** - attack the aimed ped, follow me, hold position, bring guards to me, dismiss all.
- **Behaviour** - defend you, back up your shots, ride with you (takes free seats, exits with you when you get out or
  switch cars), keep up after teleports, mirror my stealth (default off), and a formation spacing scale (Tight /
  Normal / Loose / Wide / Extra Wide). A seated
  guard that needs to fight or pursue gets out first and fights on foot (0.1.9).
- **Mirror My Stealth (0.1.11, default off)** - while you sneak (on foot, below the 2.2 m/s walk threshold and the
  crouch signal, 0.5 s debounced) following guards walk at pace 1, get a 0.8 move-rate override (reset to 1.0 on
  exit), are kept out of action mode and start no proactive fights or pursuits; real attackers are still fought
  (Defend), a fight already running finishes, and seated/stationed/holding/down guards are skipped. There is no
  sneak setter in the SDK, so the crouch posture itself is not forced; the crouch signal is inferred and falls back
  to a low move-blend heuristic (slow, or stationary with a small non-zero blend) if the native faults. See the
  changelog and Limits.
- **Idle scan cadence (0.1.10)** - the nearby scans (foes, pursuit candidates, ESP assault marking) share one
  snapshot per tick and, while the squad is idle, run about once per second at staggered phases; any foe,
  pursuit, guard/player combat or player shooting puts them back on the normal 0.25 s tick cadence. Stale-foe
  pruning follows the foe-scan cadence, so an idle foe can linger up to about 1 s longer before it is dropped.
- **Targets & Pursuit** - automatic hostile classification, auto-attack of hostiles, pursuit of hostiles and of gang
  peds (by relation to you, or by Kerosene's gang label — see Limits), with an escalating per-episode cooldown (30 s / 90 s / 300 s, gang
  episodes capped at 90 s) and decay back to 30 s after a quiet minute. Point Guards caps simultaneous chasers;
  Pursuit Radius caps start/continue distance. Next-candidate selection skips cooling targets. Pursuit also engages
  while you are in a vehicle, with on-foot guards chasing on foot (0.1.9). Pursuit is not gated on wanted level
  (0.1.12); the Status row's Pursuit info names why nobody is pursuing when hostiles are nearby (0.1.12). Candidate
  scans log `pursuit: candidates hostile=N gang=N (snapshot N, scanned N)` when the count changes or every 10 s
  (0.1.16); the nearby snapshot is sorted by distance before it is capped at 64 peds (0.1.16), and a guard carrying
  a default-inventory firearm counts as armed and gets it equipped (0.1.16).
- **Indoors: going in after a target (0.1.22)** - a target (auto-pursue or a direct foe) in a different interior
  than the guard is no longer chased with a follow task that stops at the wall: the guard runs to the target's
  real position (go-to, which paths through doors and stairs) for 6 s (`indoor chase:` in the log), then is
  moved beside the target (`bg breach:`, only to a spot whose chest-height line from the target is clear) and
  fights. The same applies when you are inside and a following guard is not: it runs to your position, then is
  moved to its formation slot (at once when Keep Up is on and it is far behind; held or stationed guards are
  not moved). A same-interior stall (an enclosed complex, a gate) spends a move going in before giving up
  `stalled`; a target in a vehicle is not moved to. Two moves per episode, then the usual cooldown; targets
  beyond 1.5 x Pursuit Radius still end `out of range`. Untested in game.
- **Fear near enemies (0.1.23-0.1.26)** - guards hired beside gang or hostile peds could get the game's fear
  reaction (flagged fleeing / responding to threat), drop their guns and run. A 0.25 s fear watch logs
  `fear: <name> [flags] held ...`; only the three real fear flags (fleeing, cowering, intimidated) act:
  at most once a second, up to 30 times per episode, it clears the ped's flee attributes (all 11 bits) and
  threat tier, clears its tasks, hardens it and orders it again, and logs `fear cleared:` when they end.
  "Responding to threat" alone is normal combat alertness (it was present almost all the time, even while
  following) and is only logged, never acted on (0.1.26; before that, clears fired on it and interrupted
  real fights). While a real fear flag is up, `flee probe:` lines record the script task status, the target's
  state and the time since the last clear. The same calm runs when a guard is enlisted and in `harden`.
  Untested in game; 0.1.25 live sessions showed guards still fleeing a gang target at 10-20 m.
- **When You Go Inside (experimental)** - guards wait at the entrance or patrol a four-point loop while you are
  inside, with hysteresis on interior detection and a teleport guard. Default **off**.
- **Climb & Vault (experimental)** - a stuck guard probes one aligned chest-height line of sight (250 ms throttle)
  and either climbs/vaults or runs straight, with drop and water gates, a give-up timer, and a global off switch.
  Default **off**.
- **Weapons** - each guard is given its loadout through Kerosene's `ped_give_weapon` on a worker job (the melee
  items, or the set's missing guns; every give is confirmed with `HAS_PED_GOT_WEAPON`), and the model's own
  firearms are taken off first so a guard carries the set, not the set plus its default gun. 0.1.18: the gun
  tables now hold real game weapons - Basic Moreland 850 + Klose K17, Gunslinger Duke Mustang .357 + Hawk &
  Little .38, Heavy Kozlov KZ-59 + Goodwin Comshot 12 + Fairview Kalinga .50, Stealth Vom Feuer VF5C + Scorpio
  Nipper .38 (if none of a set lands, Klose K17 / Schlamm DW-9 are given instead); the
  `GIVE_WEAPON_COLLECTION` give is gone because it gives an NPC nothing. A 5 s watchdog queues the worker re-arm
  job when a set gun is missing or a non-set gun is still carried, and the spawn/re-arm logs say what the
  guard really carries (`armed Heavy: ...`, `partly armed`, `no set gun landed`); see Limits. 0.1.19: automatic
  repairs are paced (first try at once, then after 10, 30 and 90 s, then stopped with one log line and the
  guard keeps fighting with what it has; Arm Now / Rearm, a new loadout pick, or 30 s complete and clean
  restart the count), so a gun the game takes away right after each give cannot loop and stutter the game;
  a default gun that survives a strip is remembered and not stripped for again. Each re-arm log line names
  the trigger and how long the last clean loadout lasted. A melee
  close-range fix (combat ability 2, range 0) stays.
- **Down state** - a living guard observed down (health at or below a quarter of its configured maximum, never above
  100, or ragdolled with at most 100 health) is latched as standing down and gets no tasks, no `clearTasks`, no
  regroup, station, arm, health or strip work: the latch log is `wounded: <name> down (hp N), standing down until
  death`, once per latch. A **critical-hp** latch (hp at or below the down threshold at latch time) clears only on
  death or when the guard is back at its configured maximum health and not ragdolled; it never clears on a stable
  timer. A **ragdoll-only** latch (healthy hp, ragdolled) also clears when the guard is not ragdolled and its
  health has not dropped for about 4.5 s (`wounded: <name> not bleeding out (hp N stable), standing down
  cleared`) — a guard that is only hurt resumes follow/arm/harden on the next tick. Nothing heals a standing-down
  guard: later heals from the addon skip it, and reclaiming a down guard from `state.ini` adopts it without healing
  it. After a ragdoll-only stability clear at hp H, ragdoll alone latches again only if health drops below H or
  10 s pass since the clear (0.1.15); the cleared level resets once health is back above the down threshold and
  the guard is not ragdolled. A guard that keeps losing health or stays ragdolled stays latched until it dies.
  0.1.8 removed the two bleed-out status natives 0.1.6 used: they faulted in this game build.
- **Your Guards** - live health and distance for every slot.
- **Diagnostics** - state dump, arm, rearm, native kill switch, and a native-fault reset.

## Differences from the built-in Kerosene Bodyguards

- **This is a separate squad manager, not the built-in feature.** An addon cannot reach into core Kerosene's
  Bodyguards page, so this addon hires and commands its own followers. Two squads with two sets of orders will fight
  over the same followers - **use one or the other, not both at once**.
- Core Kerosene's Ped ESP is a visuals feature; an addon cannot read it. This addon classifies hostiles itself with
  native relationship and combat checks (`IS_PED_IN_COMBAT` against you or a guard, relationship to your group,
  `IS_PED_SHOOTING`, damage attribution). Gang targets are peds whose relationship group has the `Hate` relationship
  toward you, or — with **Gang Targets: By gang label** — peds Kerosene's `ped_info` reports as
  `KEROSENE_CATEGORY_GANG`, whatever their relation to you (this is what lets your guards pursue a warring faction
  a mod like Ped War otherwise holds at RESPECT); without `ped_info` that option falls back to the Hate check and
  logs once. Expect slightly different target sets than core's ESP-based version.
- Core uses a build-specific combat data table for abilities/movement/ranges/combat flags. The addon cannot read it,
  so it **hardcodes the numeric ids for game build 1794606036** (Xbox Series 1.0.2.1) and degrades gracefully if the
  natives reject them.
- Core's model list and `state.ini` format are core-internal. The addon has its own `settings.ini` and `state.ini`
  in `mods\Kerosene\addons\io.github.atatotata.bodyguardsplus\`.
- No lab commands. They are core-only; the Diagnostics page replaces them with actions.
- Spawning uses Kerosene's `spawn_ped` (ABI 1.2) inside a Kerosene `post_job`; ViceHook's `spawnPed` is a
  defensive fallback for a table without `spawn_ped`. Armament is Kerosene's `ped_give_weapon` item give inside
  the spawn job, plus the worker re-arm job in play; see Limits.

## Coexistence with the built-in Bodyguards

Turn the built-in Kerosene **Bodyguards** feature off (or just do not use it) before using this addon. Upstream
Kerosene 0.14.0-alpha merged the bodyguard work from PR #90 into the built-in Bodyguards, so core is now a full
squad manager too - but it is still core code an addon cannot reach into, and this addon remains its own separate
manager. Both manage the same followers; running both at once leads to two factions of orders and unpredictable
guards. The addon does not hook or modify core Kerosene, so disabling it leaves core untouched.

## Known limits

- **Melee** - on a Kerosene whose `ped_give_weapon` accepts this addon's `spawn_ped` guards (the World-API
  fork), the Melee setting works: inside the spawn job each hire has every firearm it carries removed (through
  `_REMOVE_PED_WEAPONS_OF_TYPE`, the same native Kerosene's own loadout apply clears guns with) and is then
  given the melee items (the first one equipped; each give is counted only once `HAS_PED_GOT_WEAPON` confirms it,
  and the log says `armed melee (N items via kerosene)`). Gun
  sets work the same way (strip the model's firearms, give the set's guns, fallback Klose K17 / Schlamm DW-9
  if none of the set lands); a gun the spawn-time strip could not take off yet is stripped and the set
  re-given in play by the re-arm job. The addon never calls the per-item async give directly
  — an incomplete item block built by this addon crashed the game in 0.1.1; it only ever goes through
  Kerosene's `ped_give_weapon`. Because the game's combat pick prefers the best weapon a ped carries, and the
  security models carry a firearm by default, the tick also handles a Melee guard holding something else: it
  re-equips the melee (at most once a second per guard, combat ability 2 / range 0 re-applied) and queues a
  worker job that takes the firearm off the body by its carry class — the remove skips weapons that have no
  object on the body yet, so a gun that survives the spawn-time strip is taken in play instead (the log says
  so, `melee strip: … removed … (class …)`); the re-equip stays as the fallback. No path uses a weapon-collection give. On stock
  Kerosene (no `ped_give_weapon` field at all) no items are given: a Melee guard
  keeps only a melee weapon it already holds (for example a recruited ped) and otherwise fights with the melee
  combat style (close range, ability 2) and fists, and a gun-set guard keeps the guns it spawned with. A guard
  reclaimed from `state.ini` is never in Kerosene's spawned list, so its item gives are refused
  (`KEROSENE_BAD_HANDLE`) and it keeps what it carries. Verify with `HAS_PED_GOT_WEAPON`; the Diagnostics dump
  shows health but not the loadout.
- **Mirror My Stealth is experimental and default off.** The crouch signal native (`GET_PED_CROUCH_MOVEMENT`,
  inferred id) and the move-rate override are unverified in game: a crouch native returning 0 always means the
  crouch path never triggers, and the 0.8 move-rate override may or may not visibly slow a guard. The guard's
  crouched posture cannot be forced (no sneak setter in the SDK); the mirror is pace + move rate + holding fire.
- **Climb & Vault is experimental and default off.** The shape-test and climb natives are guarded and checked, but
  the exact task behaviour on ledges is unverified. Keep the kill switch within reach.
- **When You Go Inside (station) is experimental and default off.**
- **Pursuit** requires at least one weapon check to pass; guards without a usable weapon arm first and skip the chase
  for that tick.
- **Going in after indoor targets (0.1.22) is unverified in game.** The entrance is a teleport: a guard that cannot
  walk into the target's interior within 6 s (or that stalls 6 s while chasing) is moved beside the target, so
  it can appear inside out of your sight. The interior detection uses the same natives as Kerosene's
  `ped_indoors` (valid interior id, room key, interior scene; 2 of 3), each fault guarded (a fault is a no vote
  for that native); where the vote says same place, the guard keeps the pre-0.1.22 behaviour. The same-interior
  stall move does not depend on the interior test. No cross-map chases: a target more than 1.5 x Pursuit Radius
  from you still ends `out of range`.
- **The fear fix (0.1.23-0.1.26) is unverified in game.** The four fear reads and the two calm calls
  (`SET_PED_FLEE_ATTRIBUTES`, `_SET_ENTITY_THREAT_TIER`) are new natives for this addon; each is fault guarded,
  and a fault logs `native <name> ... faulted` and switches that native off for the session. The flee mask
  (11 bits, 0x7FF) and the threat tier meaning were read from the game's native code, not confirmed in play.
  0.1.25 live sessions showed guards still fleeing a gang target at 10-20 m even while the clears ran; 0.1.26
  no longer clears on threat response alone and adds the `flee probe:` lines to diagnose real fear.
- Twelve hostiles are added per scan at most, with a foe list cap of 24.
- Only one guard set at a time: the built-in Bodyguards or this addon.
- Hardcoded combat ids are only valid for game build 1794606036; other builds fall back to unarmed/simple behaviour
  for the affected settings.

## Troubleshooting

- Open **`mods\ViceHook.log`**. On load the addon logs `Bodyguards+ 0.1.27 ready (Kerosene <ver>, ABI <host major>.<host
  minor>, game <build>)` (stock 0.14.5 hosts run ABI 1.3; the addon itself declares ABI 1.2). If that line is missing,
  the addon did not load: check the ABI, that Kerosene is 0.14.5-alpha or later, and that the `.asi` is directly in
  `mods\`.
- If the game crashes or a native faults, the addon's per-call SEH guard counts the fault and the Diagnostics
  **Status** row shows it. Use **Diagnostics → Native Kill Switch** to stop all native calls from this addon without
  unloading it; the log then shows `kill switch on: no more natives`. Turn it back off to resume.
- `Diagnostics → State dump` writes a guard/foe/state summary to the log for bug reports.

## Building from source

You need Visual Studio with the C++ desktop workload (x64 tools) and the Windows SDK.

- `build.bat` builds `build\BodyguardsPlus.asi` with `/W4 /O2 /MT` (static CRT).
- It uses the **vendored** addon header at `include\kerosene_addon.h` (World-API fork ABI 1.22 on upstream
  Kerosene 0.15.6-alpha: official 1.4 fields first, then the fork World API) and the **vendored** ViceHook SDK at `third_party\vicehook\` (from
  Kerosene 0.15.6, ViceHook 0.38.1; `ViceHook.lib` is regenerated from `ViceHook.def` into `build\`). No
  external paths are needed.
- Override with environment variables if you keep your own copies: `KEROSENE_INCLUDE` (a folder containing
  `kerosene_addon.h`) and `VICEHOOK_SDK` (a folder containing `inc\natives.h` and `ViceHook.def` or `ViceHook.lib`).
- `package.ps1` runs `build.bat`, assembles `dist\kerosene-bodyguards-plus-v0.1.27.zip`, prints its SHA-256 and writes
  `dist\kerosene-bodyguards-plus-v0.1.27.zip.sha256`.

The build can run on a clean machine because the SDK headers are vendored. It still needs a real Visual Studio C++
toolchain; the GitHub-hosted `windows-latest` runner has one, but no CI workflow is shipped with this pre-release.

## Credits and licence

- **Bodyguards+** - MIT, Copyright (c) 2026 atatotata. See `LICENSE`.
- **Kerosene** - the addon is ported from Kerosene, MIT, Copyright (c) 2026 ACDevkit and the Kerosene contributors
  (https://github.com/ACDevkit/Kerosene, https://kerosene.gg). The addon header `include\kerosene_addon.h` is
  vendored from the World-API fork (upstream 0.15.6-alpha plus the fork's World API, ABI 1.22).
- **ViceHook** - MIT (own code), Copyright (c) 2026 Ethan Aldrich
  (https://github.com/0x000NULL/vicehook); the generated `natives.h` and native database are under CC BY 4.0.
- **GTA VI NativeDB** - from ScriptHook VI (https://github.com/modpapi/scripthook-vi), CC BY 4.0.

Full third-party notices are in `THIRD-PARTY.md`. GTA VI is a trademark of Take-Two Interactive; this project is not
affiliated with Rockstar Games, Take-Two, ViceHook, ScriptHook VI, or the Kerosene authors.
