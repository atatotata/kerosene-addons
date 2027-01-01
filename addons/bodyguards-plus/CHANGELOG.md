# Changelog

All notable changes to this project are documented here. The format is based on
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [0.1.27] - 2026-12-31

Compiled only; not yet tested in game.

### Changed

- **Rebuilt for Kerosene 0.15.6, World API 1.22.** Re-vendored `include/kerosene_addon.h` byte-for-byte
  from the fork's `integrate/kerosene-0.15.6` @ `8fd56d1` (ABI 1.22; upstream 0.15.6 left the addon
  header unchanged) and the ViceHook SDK from 0.33.0 to 0.38.1 (Kerosene 0.15.6's `sdk/vicehook`).
  No native id, ViceHook signature or source behaviour changed: the 112 native ids and 47 native names
  this addon calls keep the same ids in the new SDK, `spawnPed` and `vh::invoke` are unchanged, and the
  new SDK only adds exports the addon does not use. `include/VENDORED.md` and `THIRD-PARTY.md` record
  the new branch, commit, ABI and ViceHook version. The addon still declares ABI minor 2 and stays
  compatible with stock Kerosene and older forks.

## [0.1.26] - 2026-12-29

Compiled only; not yet tested in game.

### Fixed

- **Fear watch cleared tasks on "responding to threat" and interrupted real fights.** In the 12/28 18:25
  live session (a Ped War battle) 1,462 of 1,464 `fear:` samples carried `responding-to-threat` (34 of them
  while following with no target), so the watch ran 1,092 clearing cycles, spent the full 30-clear budget
  110 times and cleared and re-tasked fighting guards once a second. 0.1.26 acts only on the three real
  fear flags (fleeing, cowering, intimidated; `kFearActionMask` = 7). `responding-to-threat` alone is
  logged with "threat response only, not clearing" (on flag change or every 30 s) and never clears tasks.
  The clear budget (30, at most one a second) is now per real-fear episode and resets when the episode ends
  instead of lasting the guard's whole life.

### Added

- **`flee probe:` diagnostics.** While a real fear flag is up, every 0.25 s sample logs up to 16 lines per
  episode: held weapon, hp, script task status, in combat, speed, target hp / in combat / shooting /
  distance, time since the last clear and clears so far. In the 12/28 20:04 session 11 fresh Stealth guards
  pursuing one gang ped fled at 10-18 m with `combat 0`; the clears did not break it and all 11 dropped
  the pursuit after 15 s (`no combat`). The probe shows what the game does across a clear.

## [0.1.25] - 2026-12-28

Compiled only; not yet tested in game in this build (0.1.24 had one short session: no native faulted, 9
`fear cleared:` lines, but the flee-attribute call was a no-op until 0.1.25 fixed its mask).

### Fixed

- **Guards hired beside gang or hostile peds still ran away and dropped their guns (the game's fear reaction).**
  0.1.23 showed guards flagged `[fleeing responding-to-threat]` for minutes; clearing their tasks and hardening
  did not stop it and the flags came back within 0.25 s. 0.1.24 makes `calmFear` clear the ped's flee attributes
  (`SET_PED_FLEE_ATTRIBUTES`) and set its threat tier to 0 (`_SET_ENTITY_THREAT_TIER`) when the guard is
  enlisted, inside `harden`, and when the fear watch acts. The watch samples four natives (`IS_PED_FLEEING`,
  `_IS_PED_COWERING`, `_IS_PED_INTIMIDATED`, `IS_PED_RESPONDING_TO_THREAT`) every 0.25 s and, at most once per
  second up to 30 times per guard, clears tasks, calms, hardens and re-tasks. Logs: `fear: <name> [flags] held ...
  clearing tasks, calming, hardening and order again` (throttled 2 s), `fear cleared: <name> is not afraid any
  more (N clear(s))`, and `watching` once the budget is spent.
- **0.1.25: the 0.1.24 flee-attribute call did nothing.** `SET_PED_FLEE_ATTRIBUTES(ped, 0, false)` is a no-op:
  the native works on an 11-bit mask (`[ped+0x1580]`), and with `enable` false it clears only the bits named in
  the mask. It now passes `0x7FF` (all 11 bits). The clear budget rose from 6 to 30 per guard after one guard
  stayed flagged for 18 s.

### Added

- **Squad size up to 12 (0.1.24).** The squad cap rose from 7 to 12: Squad Size, Point Guards and Guards Who
  Patrol accept up to 12, the formation has twelve slots, and spawn, recruit, candidate and menu limits follow
  it. Kerosene's per-addon ped cap still applies (`KEROSENE_LIMIT` is logged). Kerosene's built-in group may
  refuse membership past its own limit; following and keep-up do not depend on group membership.
- **Single version constant (0.1.23).** Addon info and the startup banner both use `kVersion`; the banner used
  to keep printing 0.1.21.

## [0.1.22] - 2026-12-28

Compiled only; not yet tested in game.

### Fixed

- **Guards in auto-pursue did not go into a building or gang complex that had gang NPCs inside; they stood
  around outside.** A chasing guard was given a follow task aimed straight at its target, which cannot route
  through a door or to another floor: it stopped at the wall, stalled 6 s later, went on cooldown and tried
  again. Now, when the target is in a different interior than the guard (a valid interior id, or the natives'
  2-of-3 indoor vote: interior id, room key, interior scene - the same vote Kerosene's `ped_indoors` uses; the
  verdict must hold for 0.75 s before it flips, so a noisy reading at a doorway does not alternate tasks),
  the guard runs to the target's real position with `TASK_GO_TO_COORD_ANY_MEANS` for 6 s (`indoor chase:`
  log) and, if it is still in another interior, is moved beside the target (`bg breach:` log) and fights from
  there. A move happens only to a spot whose chest-height line from the target is clear (the preferred spot,
  else the first clear point on a 1.5 m ring); if no spot passes, the guard is not moved. Two moves per chase;
  a chase still in another interior after them, or that stalls again after a stall move, ends `stalled` and
  goes on cooldown as before. The chase timeout and stall clocks are held during the run in. The same goes for
  a direct foe (0.1.21 `updateDirect`): a foe inside is no longer "close" across interiors, the guard runs in,
  then is moved beside it. And guards following you when you are inside and they are not run to your position
  (go-to) and, if still outside after 6 s, are moved to their formation slot (at once when Keep Up is on and
  they are over the catch-up distance behind; held or stationed guards are never moved).
- **A chase that stalled in the same interior** (an enclosed complex, a gate, a room the navmesh does not
  link, an interior the natives did not name) now spends one of its moves on going in beside the target
  before the 0.1.20 rule of giving up `stalled` applies. A target sitting in a vehicle is not moved to.
- **Hold Position guards are no longer given the follow task** (the follow block had no hold check, so it
  overrode their stand task every second).
- **A close fight is never started across interiors:** a target 10 m away inside a building used to count as
  within `kGangCombatRange`, so the guard got a fight task at a wall; the chase/in run now comes first.

### Limits

- The breach is a teleport (to a spot beside the target that a chest-height line test finds clear): a guard
  can appear beside its target inside, out of your sight. `kIndoorWalkS` (6 s), `kBreachTries` (2 per episode)
  and `kSpaceFlipS` (0.75 s) are untested guesses; the interior natives (`GET_INTERIOR_FROM_ENTITY`,
  `IS_VALID_INTERIOR`, `GET_ROOM_KEY_FROM_ENTITY`, `IS_INTERIOR_SCENE`) are the ones Kerosene's World API uses
  for `ped_indoors` (unverified on this build) and each is fault guarded (a fault counts as a no vote for that
  native; `IS_INTERIOR_SCENE` is only "inferred" in the SDK, so the vote can be wrong if it reflects your view
  rather than the ped's). Where the vote says same place the old behaviour applies; the same-interior stall
  move does not depend on the interior test.
- The out-of-range end is unchanged: a target more than 1.5 x Pursuit Radius from you still ends the pursuit
  `out of range` even if it is in another interior (no cross-map chases).

## [0.1.21] - 2026-12-25

- Compiled only, not tested in game: rebuilt for the Kerosene 0.15.0 fork (addon ABI 1.21, ViceHook SDK 0.33.0). It does not load on older fork builds (ABI 1.5 to 1.20), because the World API moved. Update Kerosene and all addons together.

Compiled only; not yet tested in game.

### Fixed

- **Guards stood still 57 m away and "fought" a far foe without ever fighting (12/25 log).** An auto-detected
  hostile was attacked at once from any distance with the stand-and-fight style and re-tasked every 6 s, so the
  0.1.20 chase changes never ran on it. A guard now runs to a foe that is out of close range (chase style while
  closing), fights at once inside 20 m (or when the foe is shooting at you or the squad within 30 m), keeps
  fighting out to 30 m, and gives up a foe it cannot reach in 30 s or cannot get closer to for 6 s.
- **A fight task that never became a fight was repeated forever.** If a guard given the attack task in close
  range is still not in combat with the foe after 3 s, it escalates: registers the target again, clears its
  tasks once, re-equips a gun it really carries and re-tasks; then provokes the foe once and re-tasks. If that
  still does not fight, it drops that foe for itself (30 s, then 90 s, 300 s) with one log line and takes
  another foe or goes back to following. No loops.
- **One guard's automatic repair re-armed every guard**, so the per-guard backoff did nothing. Automatic jobs
  now serve only the guards whose own backoff is due; Arm Now, Rearm, a loadout change, recruit and reclaim
  still serve all guards.
- **A set gun lost twice within 60 s is no longer given to that guard.** It fights with the set guns it keeps
  (a kept one is equipped and the set counts as complete for repairs); if it keeps none the fallback pair
  applies. One log line; Rearm or a loadout change resets it.

### Changed

- New `engage: ...` log line per engaged guard, at most every 3 s: guard and target position, distance, in
  combat, held weapon and script task status. `gun lost: ...` adds ms since the last give and the last action
  this addon applied to that guard, and set guns are sampled every tick for 5 s after a give, so a disappearance
  is timed within about 0.25 s. Why guards lose the long gun is still unknown.

## [0.1.20] - 2026-12-24

Compiled only; not yet tested in game.

### Fixed

- **Guards ran up to a target and walked away without fighting (likely cause, from the 12/24 log and the source).**
  - The 2 s regroup pass put the stand-and-fight combat style back on a guard in the middle of a chase. It now leaves
    chasing guards alone, as Kerosene's own bodyguards do.
  - Guards with guns get the chase combat style in the close phase too, instead of standing still.
  - A chasing guard that is exchanging blows with its target is no longer given a new combat task every 6 s, and the
    direct-fight path no longer wipes the guard's tasks when it renews the order on the same target.
  - The stall and time-out clocks restart in the close phase, and a close fight holds out to 30 m (it starts at 20 m),
    so a target stepping back no longer ends the chase at once.

### Changed

- A chase with no shot and no damage seen for 15 s at close range ends as `stops pursuing (no combat)` and that target cools
  down like any other failed chase.
- New log lines: `chase: ...` every 3 s per chasing guard (distance, combat state, held weapon) and
  `gun lost: ...` when a set gun leaves a guard. Why guards lose their long gun is still unknown; these are to find out.

## [0.1.19] - 2026-12-23

Compiled only; not yet tested in game.

### Fixed

- **Automatic re-arm loop stuttered the game.** In the 12/22 22:29 session a Stealth set guard lost its long gun
  (Vom Feuer VF5C) about 2 s after every give; the 5 s watchdog saw the set incomplete and queued the re-arm
  job again and again: 90 jobs in 90 s for 7 guards, 250 item-give frames at 45-60 ms each, fps down from ~47
  to 19-22. Automatic repairs are now paced per guard: first try at once, then after 10, 30 and 90 s, then
  stopped for that guard with one log line (`auto re-arm stopped for ...: use Rearm in the menu`). The count
  resets only after 30 s complete and clean, on a new loadout pick, or on Arm Now / Rearm. The pursuit
  no-weapon trigger uses the same pacing.
- **A default gun that cannot be stripped was stripped for on every job.** A non-set gun that survives the
  firearm strip is now remembered per guard (`still carries ... after removing its firearms; leaving that gun
  alone`) and ignored by the completeness check; a new loadout pick or Rearm forgets it.

### Changed

- Re-arm logs name the job trigger and how long the last clean loadout lasted
  (`re-armed ... (1 given, 0 removed, watchdog)`, `set ... still incomplete ... (given 1, watchdog, auto try 2,
  last clean 1.9 s ago)`), so a gun that is lost in use is visible in one line.

## [0.1.18] - 2026-12-23

Compiled only; not yet tested in game.

### Fixed

- **Gun loadouts used weapon IDs that match no weapon.** Nine hashes in the old tables (`0xF802B279`,
  `0x58A6DAA2`, `0x98FD64C0`, `0x5C8D3FBB`, `0xE1697765`, `0xF83634D3`, `0xBD56DB74`, `0xB6617F6E`,
  `0x88996B66`) are not weapons in Kerosene's catalog. The 0.1.17 log shows every give of one failing
  (`items: give ... rc=1`), so Heavy and Stealth landed nothing and Basic/Gunslinger were short a gun, yet
  the spawn line still said `armed (collection)`. The four sets are now Kerosene's own bodyguard guns:
  Basic Moreland 850 + Klose K17; Gunslinger Duke Mustang .357 + Hawk & Little .38; Heavy Kozlov KZ-59 +
  Goodwin Comshot 12 + Fairview Kalinga .50; Stealth Vom Feuer VF5C + Scorpio Nipper .38. If none of a set
  lands, a fallback pair (Klose K17, Schlamm DW-9) is given instead.
- **A loadout was added to the model's own guns instead of replacing them.** Gun sets now take the guard's
  existing firearms off before giving the set (the same `_REMOVE_PED_WEAPONS_OF_TYPE` remove Melee used).
  A gun that has no body object yet right after spawn cannot be removed then; the 5 s watchdog sees the
  non-set gun, and the re-arm job strips it and gives the set again in play.
- **The watchdog only re-armed a guard with nothing at all.** It now queues the re-arm job when a set gun
  is missing or a non-set gun is still carried; the job gives only what is missing and confirms each give
  with `HAS_PED_GOT_WEAPON` (up to 45 frames, as Melee already did). The `GIVE_WEAPON_COLLECTION` give is
  gone: it gives an NPC nothing.

### Changed

- The spawn and re-arm logs say what the guard really carries: `armed Heavy: Kozlov KZ-59, Goodwin Comshot
  12, Fairview Kalinga .50`, `partly armed: carries ...; missing ...`, `no set gun landed`, `own weapons:
  carries ...`, and `re-armed <name> <set>: ... (N given, M removed)`. Default guns still on a guard are
  named in the spawn line.
- On stock Kerosene without `ped_give_weapon` (no item gives), gun-set guards keep the guns they spawned
  with and the log says so. Gun loadouts need the World-API fork.
- Melee gives equip the first confirmed melee item the same way; the log reads `armed melee (N items via
  kerosene)`.

## [0.1.17] - 2026-12-22

### Fixed

- **One guard's pursuit blocked the other six.** When a chasing guard got within 20 m,
  `provokeTarget` marked the target as a squad-wide foe (`ordered`), so every other guard took it as a
  direct fight (`fight`) and the pursuit-start gate (`!g.target.valid()`) then never opened for them;
  a non-empty foe list also stopped follow/catch-up/harden for the whole squad. The provoked target is
  now private to the chasing guard (`g.pursue`/`g.target` only - no `g_foes` entry), so the other
  guards pursue their own candidates and follow normally. A ped that fights back against
  only the guard(s) chasing it stays private too; attacking the player, or a guard that is not chasing it,
  makes it a foe and everyone defends. Player-ordered Attack
  is unchanged (still squad-wide, ordered/direct).
- **Step-aside cancelled fights.** The line-of-fire step-aside used `taskFollow`, which cancels the
  `TASK_COMBAT_PED` of a guard that was already fighting a foe. This may be why guards sometimes stood off
  from hostiles without pursuing; not confirmed. Step-aside now only applies when the guard has no
  target and no pursuit of its own.

### Added

- **Direct-fight logging.** `<guard> fights foe (ordered|direct|other, <dist> m)` when a guard starts
  or changes a direct fight (the foe path was silent before), throttled to the existing re-task cadence.
- **Idle-no-pursuit line.** When candidates exist but guards are not pursuing, one squad line every
  10 s counts the reasons: busy/target, cap, no weapon, cooldown, vehicle, other.
- **Slow-tick breakdown.** When a whole think tick exceeds 5 ms, one line at most every 10 s with the
  section times (health, scan, candidates, guards), the slowest guard, and guard/foe/candidate counts.
  Timing only - nothing was optimised on a guess.

Untested in game; build-checked only.

## [0.1.16] - 2026-12-22

### Fixed

- **Auto-pursuit never found gang targets: the nearby snapshot was capped before it was sorted.** Field session
  (0.1.15, Radius 500 m, Gang Targets "by gang label", 7 guards, Pursue Gang Peds + Pursue Hostiles ON): ZERO
  `pursues` lines all session while Ped ESP labelled gang NPCs at 12-97 m, status "0 hostile nearby, 0 pursuing".
  `buildSnapshot` stopped accepting peds once `found.size() >= max` (64) and only then sorted by distance, but
  `GET_PED_NEARBY_PEDS` returns peds in pool order, not distance order - at radius 500 the first 64 accepted could
  be all ambient peds with every gang ped left out, and `collectCands` only scans that snapshot. The snapshot now
  collects every accepted ped within radius (dedupe / isPed / not-player / distance checks unchanged), sorts by
  distance, then truncates to `max`. `nearbyPeds()` had the same cap-before-sort pattern and is fixed the same way.
  The ring fallback at `radius * 0.6` is unchanged.
- **Guards carrying a spawn firearm were treated as unarmed.** Every 0.1.15 spawn logged `NO WEAPON after item gives
  (set melee)` / the prior batch `firearms none removed, 1-2 still carried (no body object yet?)`: guards carry
  default-inventory firearms outside `kSetWeapons` (e.g. Moreland 850, Duke 556, Pistol Story Version, already in
  `kKnownGuns`), and `heldWeapon` reads 0 until one is equipped. `hasWeaponForFight` only checked `heldWeapon`,
  `meleeHeld` and `gunsHeld` over `kSetWeapons`, so such a guard logged `has no weapon for pursuit: arming` and
  never pursued. `hasWeaponForFight` now also accepts any carried firearm from the existing `kSetWeapons` +
  `kKnownGuns` probe list (`carriedFirearmHash`), and `armNow` equips it with `SET_CURRENT_PED_WEAPON` when the
  guard carries one but has nothing in hand. The Melee loadout is excluded from the carried-firearm fallback so a
  not-yet-stripped gun cannot mask a missing melee item; the 0.1.15 confirmed-melee-give logic is untouched and
  item gives still count only after `HAS_PED_GOT_WEAPON` confirms them.
- **Gang Targets "Threatening only" (mode 1) could never pursue.** `collectCands` set `gang = false` for every ped
  in mode 1, so with hostile pursuit off it produced no candidates at all. In mode 1 a threatening, hated ped now
  also counts as a gang target, and is pursued as gang when hostile pursuit is off and gang pursuit is on (both on:
  still hostile, as before). Modes 0 and 2 are unchanged.

### Added

- **Pursuit candidate diagnostics.** `collectCands` now logs, when the candidate count changes or at most once per
  10 s, `pursuit: candidates hostile=<n> gang=<n> (snapshot <n>, scanned <n>)` - plus `ped_info gang=<n> other=<n>
  err=<n>` in By-gang-label mode (counts of `ped_info` calls this scan). A failing `ped_info` logs
  `pursuit: ped_info failed rc=<rc> (falling back to hate check)` at most once per 10 s and keeps the hate-check
  fallback. `pursuit:` log lines are new; the `pursuit paused:` gate lines are unchanged.

### Changed

- Re-vendored for Kerosene **v0.14.5-alpha** (upstream `b7c8893`; released as 0.1.16) - Kerosene 0.14.5-alpha+ compatible (ABI 1.2 declared;
  loads on stock 0.14.5 and the 1.12 fork):
  - `include/kerosene_addon.h` from the World-API fork lane `ker-merged`
    (commit `4f592a6`, SHA-256 `487F08EC...BE7A`): stock ABI 1.3 fields first
    (byte-identical stock 0.14.5 prefix), then the fork's World API tail; fork
    ABI minor 12. The fork header is semantically unchanged by the 0.14.5
    rebase, and the 0.14.2 -> 0.14.5 fork header change is additive only.
    All fork-only fields stay behind `KEROSENE_API_HAS` and
    `#ifdef KEROSENE_HANDLE_NONE`, so they compile out against the stock
    header.
  - `third_party/vicehook/` from upstream tag `v0.14.5-alpha` `sdk/vicehook/`
    (ViceHook 0.29.2; `ViceHook.lib` is regenerated from `ViceHook.def` by
    `build.bat`).
- `kerosene_addon_info` reports the lowest ABI minor the addon actually needs,
  **1.2** (`kRequiredAbiMinor`, stock `spawn_ped` / `delete_spawned`), instead
  of the vendored header's fork minor (12), so stock Kerosene 0.14.5 (ABI 1.3)
  and the 1.12 fork both load it. Init keeps its field-offset `KEROSENE_API_HAS`
  checks only and never size-checks `KeroseneApiV1`. Fork-only item gives
  (`ped_give_weapon`) and gang labels (`ped_info`) are behind
  `#ifdef KEROSENE_HANDLE_NONE` so a build against the stock header compiles
  to the collection-only / hate-check fallbacks. No behaviour change on the
  fork.
- Docs: compatibility lines now Kerosene 0.14.5-alpha+ (ABI 1.2 declared; loads
  on stock 0.14.5 and the 1.12 fork); game build lock is unchanged
  (1794606036 / 1.0.2.1).

## [0.1.15] - 2026-12-22

### Fixed

- **Bleed-out latch no longer clears itself at critical health.** Field log (Melee, `hire_health=0`): a guard
  latched down at hp 1-10 cleared after 4.5 s with no new hp drop (`not bleeding out (hp N stable), standing down
  cleared`), resumed tasks, got back up and was latched again seconds later. The latch now remembers its reason:
  a critical-hp latch (hp at or below the down threshold at latch time, ragdolled or not) clears only on death or a
  full-health heal; only a ragdoll-only latch at healthy hp stability-clears as before. After a ragdoll-only
  stability clear, ragdoll alone re-latches only when hp drops below the cleared level or 10 s
  (`kStandDownRagdollCooldown`) pass, so a knock-down fight cannot cycle latch -> clear -> resume.
- **Melee item gives are counted only once they land.** `armItemsViaKerosene` now waits (up to 45 frames, the same
  window the gun-strip wait uses) for `HAS_PED_GOT_WEAPON` to confirm each give before counting it, so
  `armed (collection, N items via kerosene)` and `armed` re-arm logs reflect what is actually carried. The re-arm
  verify re-reads `heldWeapon`/`meleeHeld`/`gunsHeld` directly and the failure line now reports them
  (`still unarmed after re-arm: <name> (held <hash>, meleeHeld <n>)`); the 5 s watchdog's Melee empty-handed case
  queues the re-arm job instead of the equip-only `armNow`.

## [0.1.14] - 2026-12-22

### Added

- **Extra Wide formation spacing.** The Behaviour page's Formation Spacing setting has a fifth level, Extra Wide
  (4.0x, appended after Wide 2.4x), spreading the 7-guard squad's outer slots to about +/-13.6 m to the sides for both
  spawn positions and follow slots. Default (Normal), the existing four levels and every saved `spacing=` value keep
  their meaning.

## [0.1.13] - 2026-12-22

### Fixed

- **Weapon re-arm can no longer stay armed-on-paper.** Field log (Melee, `hire_weapon=100`): guards logged
  `spawn N/7: armed (collection, 5 items via kerosene)` at hire, then seconds later repeated
  `Female Security 3/4 has no weapon for pursuit: arming` with no success line, and `arm job could not be queued`
  ~13 times in 4 s. Root cause: `armNow` only re-equipped an already-held melee weapon and never re-gave items,
  so a guard that lost its weapon (or whose give never registered) could never be repaired by the 5 s regroup
  watchdog, the pursuit gate, the Weapons menu change, or Diagnostics Arm Now/Rearm.
  - The re-arm worker job (`armJob`) now repairs any guard that fails `hasWeaponForFight`: it re-gives every
    missing melee item (Machete-first equip, unchanged strip behavior), gives gun sets the collection via
    `armNow` first and then the missing guns via Kerosene's `ped_give_weapon` item fallback, and does the same
    default-set item fallback for Own Weapons when the collection gave nothing. It then equips/sets style via
    `armNow` and verifies, logging `re-armed <name> (<N> items given, now holding <hash>)` on success or
    `still unarmed after re-arm: <name>` on failure (at most once per guard per 10 s).
  - `armAllAsync` is single-flight (a job in flight is skipped) and backs off 2 s after a failed queue, with
    `arm job could not be queued` logged at most once per 10 s globally, so tick-path callers stay quiet.
  - Spawn verification: when a Melee hire gets 0 items from the item gives, spawn now logs
    `spawn N/M: NO WEAPON after item gives (set melee)` at warning level instead of the misleading
    `armed (collection)` line.
  - Diagnostics Rearm description updated (melee items are given again).

## [0.1.12] - 2026-12-22

### Changed

- **Wanted-level pursuit gate removed.** Pursuit candidates are now collected at any wanted level
  (`collectCands` no longer returns on wanted level 3+), and an active pursuit is no longer ended for wanted
  level alone (`updatePursuit` dropped its wanted >= 3 check). The `N_WANTED` enum id is kept in the native table
  but is no longer called.
- **Honest pursuit status line.** The Targets & Pursuit info row keeps its `"%d hostile nearby, %d pursuing"`
  prefix; when hostiles are nearby and nobody is pursuing it appends the first matching reason:
  ` (paused: mirroring stealth)`, ` (holding position)`, ` (stationed inside)`, ` (N cooling down)` (active pursuit
  cooldown memos) or ` (no guards free to pursue)`. The row's menu description now states that "hostile nearby"
  counts peds in combat with you or your guards (not gang targets).
- **Gate-block logging (throttled).** When `collectCands` early-returns because of hold/station or stealth
  mirroring, it logs `pursuit paused: holding position` / `pursuit paused: stationed` /
  `pursuit paused: mirroring stealth`, at most once every 10 s per reason.
- **Stationary-crouch stealth detection (fallback heuristic only).** When `GET_PED_CROUCH_MOVEMENT` is
  unavailable, the move-blend fallback now also accepts a stationary player (speed <= 0.15 m/s) with a desired
  move blend above a small idle epsilon (0.05) and below `kStealthBlendLow`, so crouching still counts as sneaking
  even while not moving; a standing-still player reports blend 0 and still does not trigger. The 0.5 s sustained
  enter and immediate exit are unchanged.

## [0.1.11] - 2026-12-22

### Added

- **Mirror My Stealth** (Behaviour page, default **off**, ini key `stealthMirror`). While the player is detected
  sneaking, following guards mirror what the SDK can actually force:
  - **Detection** (called each think tick, only while the option is on): the player is stealthing when on foot,
    alive and not ragdolled, moving below the walk threshold (2.2 m/s, the same threshold `followPacePhys` uses),
    and `GET_PED_CROUCH_MOVEMENT(player, player)` (`0x294D59B6750719B8`, inferred id) answers `1` (answers `0`/`1`
    are taken as the crouch flag). If that native faults (`gd::ncall` puts it on the session off-list and logs once)
    or answers anything else, the fallback heuristic decides: moving slowly with a low
    `GET_PED_DESIRED_MOVE_BLEND_RATIO(player)` (`0x357AEC127AE82B59`) reads as sneaking, logged once. Enter needs
    0.5 s sustained; exit is immediate when speed or crouch goes away. Transitions log `stealth: on/off (...)`.
  - **Follow pace**: `followPacePhys` returns pace 1 (walk) while stealthing; the `behind > spaced(7)` catch-up
    +1 boost is skipped while stealthing (unchanged otherwise).
  - **Move rate**: each eligible guard gets `SET_PED_MOVE_RATE_OVERRIDE(ped, 0.8)` (`0x5AF5C62EF7A407F0`) once on
    entering stealth and `1.0` on exit, tracked per guard (`Guard::stealthRateApplied`) so a guard whose rate was
    never set is never touched.
  - **Action mode**: `IS_PED_USING_ACTION_MODE` (`0x2F7A08BAFF18CB97`) is read and `SET_PED_USING_ACTION_MODE`
    (`0x1F04AC9828A5330A`, off) is called only when it reads as on. There is no sneak/crouch setter in the
    VC SDK; the guard's crouched posture itself cannot be forced, the mirror is pace + move rate + holding fire.
  - **No proactive combat**: while stealthing, `collectCands()` returns early (no new pursuit starts),
    `markEspAssault()` returns early (no proactive foe marking), and the foe-fight picker only selects a ped
    actually fighting the player or the squad (`IS_PED_IN_COMBAT`); a guard already fighting keeps its target so
    the fight finishes naturally. Defend still works against real attackers; an active pursuit continues.
  - Guards in vehicles, stationed, holding, dead/down (standing down) or banished are skipped: no stealth rate,
    no re-tasking of seated guards (0.1.9 vehicle rules intact).
  - New native ids used (all through the existing guarded `ncall`/`ncallv` SEH layer with the kill switch):
    `0x294D59B6750719B8` GET_PED_CROUCH_MOVEMENT, `0x2F7A08BAFF18CB97` IS_PED_USING_ACTION_MODE,
    `0x1F04AC9828A5330A` SET_PED_USING_ACTION_MODE, `0x5AF5C62EF7A407F0` SET_PED_MOVE_RATE_OVERRIDE,
    `0x357AEC127AE82B59` GET_PED_DESIRED_MOVE_BLEND_RATIO. A fault disables only that native for the session.
  - Untested in game: whether `GET_PED_CROUCH_MOVEMENT` actually reports crouching on this build (a constant
    `0` would mean the crouch path never triggers) and whether the 0.8 move-rate override visibly slows guards.

## [0.1.10] - 2026-12-21

### Changed

- Performance: the three nearby scans in `think()` no longer each call `nearbyPeds()` on every 0.25 s tick.
  - One shared nearby snapshot is built lazily at most once per think cycle, at the largest radius and cap the
    enabled features need this cycle (threat 70 m / gang radius, cap 64; the ESP assault marking still keeps its
    24-ped cap, 12 adds and 24-foe list cap). `scanFoes`, `collectCands` and `markEspAssault` filter that sorted
    list by their own radius and cap, with the same filters, ordering and distance checks as before.
  - Per-ped derived data (coords, exists/is-ped/alive/down, group membership, attacks-player/squad-combat and
    hostile result) is cached for the cycle in a small vector keyed by ped handle (64 entries max, uncached
    fallback when full) and dropped at the start of the next think cycle; the snapshot's distance sort uses the
    cached coords instead of re-reading them in the comparator.
  - Adaptive scan cadence: `think()` stays at 4 Hz for follow/tasks/health, but while the squad is idle each of
    the three scans runs about once per second on its own staggered phase (foes at 0.00 s, ESP assault marking
    at 0.33 s, candidates at 0.66 s). The normal every-tick 0.25 s cadence returns immediately when anything is
    active: any foe present, any active pursuit or guard target, a guard in combat with the player, or the
    player shooting (or having shot within the last 2 s). A scan that is not due returns without touching its
    lists; stale-foe pruning runs on the foe-scan cadence, so while idle a gone/far/stale foe can linger up to
    about 1 s longer than before. `markEspAssault` still early-outs when the option is off.
  - Behaviour otherwise unchanged: pursuit memo/cooldown, the 0.1.9 vehicle exit/pursuit logic, orders,
    station/climb, menus and settings are untouched, and no new natives are used (every call stays behind the
    existing guarded `ncall`/`ncallv` and SEH helpers).

## [0.1.9] - 2026-12-21

### Fixed

- Fixed: guards who got into a car with the player never got out. The exit branch in `think()` tested
  `!riding && !gv.valid() && same(g.ride, veh) && g.ride.valid()`: with the player on foot `veh` is empty, so
  `same(g.ride, veh)` demanded `g.ride == 0` while `g.ride.valid()` demanded the opposite. The condition could
  never be true, `TASK_LEAVE_ANY_VEHICLE` was dead code, and the 4 s `SET_ENTITY_COORDS` fallback inside it could
  never run either. Now a guard that is seated (`GET_VEHICLE_PED_IS_USING` valid) while the player is not in its
  remembered ride vehicle (player on foot, player switched cars, guard left behind) is asked to leave once
  (`<name> leaving the vehicle (you are on foot | you changed vehicles)`); the 4 s fallback
  (`<name> would not leave the vehicle: moved out`) stays, and once the guard is out the remembered ride is
  cleared (`<name> left the vehicle`). A ride that was never taken (the player drove off first) is dropped after
  3 s. Guards on foot are never told to leave. The exit does not depend on Ride With You (turning the setting off
  while a guard sits in your car still gets it out); hold and station behave as before.
- Fixed: auto-pursuit never engaged while the player was in a vehicle, and an active pursuit ended the moment
  the player got into one. The pursuit start was gated on `!riding`, and `updatePursuit()` ended any pursuit with
  `in a vehicle` when the player was riding or the guard sat in any vehicle. Now:
  - on-foot guards start and continue pursuits on foot while you are in a vehicle
    (`<name>: pursuit on foot while you are in a vehicle`);
  - a guard seated in a vehicle does not fight from the seat (`TASK_COMBAT_PED`, step-aside, chase follow and
    the fight scan are all skipped while it is in a vehicle). With a pursuit target, a foe, or a takeable
    pursuit candidate it is asked to leave (`<name> leaving the vehicle (to fight on foot)`, one leave task and
    the 4 s fallback); its pursuit stays active while it gets out (`<name> keeps pursuing from a vehicle: getting
    out to fight on foot`, phase-1 stall clock held), and it fights on foot once out. While it is engaged it is
    not seated again; once it has no target or foe, Ride With You seats it again as before;
  - an active pursuit is no longer ended by the player driving; it still ends for target down, out of range,
    timeout, stall, wanted level 3+, hold, station, preemption and the other existing reasons;
  - the 0.25 s no-op/throttle/fight-let-go and cooldown memo behaviour is unchanged, and held/stationed guards
    do not start pursuits.

## [0.1.8] - 2026-12-21

### Fixed

- Fixed: the guard down state no longer uses `IS_PED_IN_WRITHE` or `IS_PED_FATALLY_INJURED`
  (`0xD91829BF21492ADE` / `0xA912A57F27C6BAF8`). Those two bleed-out status natives, added in 0.1.6, faulted
  in the game on 12/21 (`native 0xD91829BF21492ADE: faulted (0xC0000005)`, then a 20 s stall and a crash) and
  are removed from the addon completely. The bleed-out behaviour stays, on safe signals only: a living guard
  is observed down at health ≤ a quarter of its configured maximum (never above 100), or ragdolled with
  health ≤ 100, and is latched as standing down once (`wounded: <name> down (hp N), standing down until
  death`). A standing-down guard gets no tasks, no `clearTasks`, no regroup, station, arm, health or strip
  work. The latch clears on death, when the guard is back at full health and not ragdolled, or when it is not
  ragdolled and its health has not dropped for 4.5 s (`wounded: <name> not bleeding out (hp N stable),
  standing down cleared`); the addon never heals a standing-down guard and a reclaim from `state.ini` adopts
  it without healing it. After a stability clear at hp H, low health alone latches again only if health drops
  below H (reset once health is back above the down threshold), so a stable hurt guard is not latched every
  tick. Latching also drops the guard's target, regroup/step-aside flags and station assignment.
  `isDown()` (targets and candidates) is back to health ≤ 20 or ragdoll with health ≤ 100.

## [0.1.7] - 2026-12-19

### Fixed

- Fixed: during a war between warring gang factions the guards barely pursued
  anyone - every pursuit ended within a few seconds (`(ended)`), new pursuits
  rarely started, and melee guards "stalled" 6-11 m from their target.
  `IS_PED_SHOOTING` was treated as hostility, so in a war every firing fighter
  was marked a direct foe, a pursued target preempted its own pursuit the
  moment it fired, and every stop (even "target down") put the target on a
  squad 30-90 s cooldown. A guard's own pursued target now never preempts,
  hostility is fighting the player or a guard, the defend scan no longer calls
  `GET_CURRENT_TARGET_FOR_PED`, cooldowns are only created for chase failures
  (stalled / timed out / out of range), pursuits can start while foes are
  present, melee guards engage inside the usual 20 m combat range, the
  candidate scan covers 64 nearby peds, and guards spread over distinct
  targets instead of mobbing the nearest one.

## [0.1.6] - 2026-12-19

### Fixed

- Fixed: mortally wounded guards spontaneously got back up and resumed fighting.
  The addon counted a guard down only at health ≤ 20 or ragdoll, so a ped in the
  state's bleed-out/writhe kept being re-tasked (fight/follow/climb/teleport)
  every tick, and every task cancelled the bleed-out animation. Guards are now
  detected down also when `IS_PED_FATALLY_INJURED` or `IS_PED_IN_WRITHE` holds,
  and a mortally wounded guard is told nothing until it dies: the tick, the
  regroup pass, the station enter/exit tasking, arming, health resets, the
  reclaim reset, and the melee strip all skip it, and `clearTasks` is never
  called on it. The wound is logged once per guard
  (`wounded: … mortally wounded (hp …), standing down until death`); the death
  path is unchanged.

## [0.1.5] - 2026-12-19

### Fixed

- Fixed: Melee guards still drew firearms in play (35 switch-backs in 2.5 minutes
  on the 0.1.4 build). The spawn-time strip only probed the weapon-set tables, so
  the default-inventory guns the security models carry
  (`F238661C` Moreland 850, `298D4E30` Duke 556, `7F0243FE` Pistol Story Version,
  plus `5875B5DC` Klose K17) were never seen by it, and a guard's default guns may
  have no object on the body yet at spawn, so the remove skipped them anyway
  (`kerosene-worldapi/src/weapons.cpp:241-245`). The spawn-time strip now probes
  the set tables **and** a known-gun table, and logs what went
  (`spawn i/n: firearms removed N (kept: … melee)`, or that some are still
  carried). When a Melee guard is holding something else in play, the tick now
  also queues a worker job that takes that gun off the body by its carry class,
  gives back any melee the remove also took, and re-equips the melee; the
  per-second melee-hold switch-back stays as the fallback.

## [0.1.4] - 2026-12-19

### Fixed

- Fixed: with the weapon setting on Melee, guards kept switching back to
  firearms in play. A guard's combat pick takes the best weapon it carries, and
  the security models carry a firearm in their default inventory, so a melee
  set at hire did not stick. A Melee hire now has every firearm removed in the
  spawn job (through Kerosene's own `_REMOVE_PED_WEAPONS_OF_TYPE`, the native
  its loadouts clear guns with) before the melee items are given, and the tick
  re-equips the melee (at most once per second per guard, logged once per held
  weapon) if the game still switches it out. The Melee setting never receives
  a weapon collection on any path. The Baseball Bat item now uses the
  catalogued hash `0x29E48687` (the old `0x185AE7B8` was refused with
  `KEROSENE_ERROR` on every hire).

## [0.1.2] - 2026-12-19

### Fixed

- Fixed: hiring guards could crash the game. The addon no longer calls the
  item-give native with an incomplete item block; the game processed that bogus
  block on its own thread and crashed (found by the 2026-12-19 diagnostic run,
  whose last log line was the give). A guard is armed with the weapon-collection
  give only, as core Kerosene's bodyguards are. Melee is now best-effort: a guard
  that already holds a melee weapon keeps it, otherwise it fights with the melee
  combat style and fists, since no safe per-item give is reachable from this
  addon (Kerosene's `ped_give_weapon` only accepts World-API-owned peds, which
  `spawn_ped` and reclaimed guards are not).

## [0.1.3] - 2026-12-19

### Added

- Melee and the missing extras of a gun set are now given through Kerosene's
  World-API `ped_give_weapon` when this Kerosene build exposes it and accepts
  this addon's `spawn_ped` guards (the World-API fork). Buying guards in a
  `post_job` (worker fiber) is the only place items are given; a Kerosene that
  refuses them (stock 0.13.1, or an older fork without the spawned-list rule)
  is logged once and the addon falls back to the weapon-collection give only.
  A guard reclaimed from `state.ini` is never in Kerosene's spawned list, so it
  gets `KEROSENE_BAD_HANDLE` and keeps the collection only. The raw item-give
  native is never called directly (it crashed the game in 0.1.1). The
  "Gang Targets" setting gains a third option, **By gang label**, which marks
  a ped a gang target when Kerosene's `ped_info` reports
  `category == KEROSENE_CATEGORY_GANG` regardless of its relation to the
  player — so a faction Ped War holds at RESPECT still gets pursued during a
  war. Without `ped_info` it falls back to the hate check and logs once.
- The addon header is now vendored from the Kerosene World-API fork
  (ABI 1.3); init requires only the stock 1.2 field prefix it calls
  unconditionally, so it still loads on stock Kerosene 0.13.1 (minor 2) and
  every World-API use is behind `KEROSENE_API_HAS`.

## [0.1.1] - 2026-12-18

### Fixed

- Fixed: guards are created through Kerosene's spawn path (ABI 1.2) instead of
  ViceHook's spawnPed, which crashed the game under load. Spawning is paced one
  guard per frame at most, with a per-guard log line so a crash log shows the
  last step reached. Dismiss and banish now delete a Kerosene-spawned guard
  through `delete_spawned` (falling back to the DELETE_PED native) so Kerosene's
  spawn bookkeeping stays consistent. Builds without `spawn_ped` keep the old
  ViceHook spawnPed path as a fallback.

## [Unreleased]

### Changed

- Rebased onto Kerosene v0.13.1-alpha: re-vendored `include/kerosene_addon.h`
  (addon ABI 1.2) and the ViceHook SDK (`inc/main.h`, `inc/types.h`,
  `ViceHook.def`, `LICENSE`, `NOTICE.md`; `inc/natives.h` and
  `inc/nativecaller.h` unchanged). Requires Kerosene 0.12.1-alpha or newer.
  No source behaviour change; upstream `src/builds` still targets game build
  1794606036 and upstream `src/bodyguards.cpp` changes since 0.12.0 are
  menu-text only.

## [0.1.0] - 2026-12-12

### Added

- First public pre-release of Bodyguards+, a standalone bodyguard squad addon
  for stock Kerosene 0.11.0-alpha (addon ABI 1.1).
- Hire eight guard types with four gun loadouts plus Melee and Own Weapons,
  four toughness levels, squad size 1-7; spawn a squad, spawn one, or recruit
  the aimed ped.
- Orders: attack aimed ped, follow, hold position, bring guards, dismiss.
- Behaviour: defend you, back up your shots, ride with you, keep up after
  teleports, formation spacing scale.
- Hostile classification, auto-attack, and pursuit with an escalating
  per-episode cooldown, plus gang-target pursuit.
- Experimental, default-off "When You Go Inside" (station) and "Climb & Vault".
- Weapons arming with a per-ped verification pass and a non-thrashing watchdog.
- Live guard health/distance and a Diagnostics page (state dump, arm, rearm,
  native kill switch, fault reset).

### Notes

- Untested pre-release: not yet verified in game.
- Separate squad manager from Kerosene's built-in Bodyguards; use one at a time.
- Combat data ids are hardcoded for game build 1794606036 (Xbox Series 1.0.2.1).
