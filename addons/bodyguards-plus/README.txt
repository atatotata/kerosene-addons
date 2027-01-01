// Short install notes shipped inside the release zip.
Bodyguards+ v0.1.27 - UNTESTED PRE-RELEASE
===========================================

A standalone bodyguard squad addon for stock Kerosene 0.14.5-alpha (addon ABI 1.2
declared; optional World-API fields feature-detected). Kerosene 0.14.5-alpha+
compatible: loads on stock 0.14.5 and the 1.22 fork.

WARNING: This pre-release has not been tested in game. Back up your setup,
keep mods\ViceHook.log open, and expect to use the Diagnostics kill switch.

Requirements
------------
- Kerosene 0.14.5-alpha or later recommended (ABI 1.2 declared; loads on
  stock 0.14.5 and the 1.22 fork). Init requires only the stock ABI 1.2 fields
  it calls unconditionally, not the fork's full API table, so both stock
  Kerosene and the 1.22 World-API fork work; ViceHook spawnPed is only a
  defensive fallback for a table without spawn_ped.
- ViceHook (ships with Kerosene).
- GTA VI Xbox Series build 1.0.2.1 (PE timestamp 1794606036) under VIctory, offline.

Install
-------
1. Make sure Kerosene 0.14.5-alpha or later is installed and working.
2. Unzip this archive into the game folder so that the file lands as:
       mods\BodyguardsPlus.asi
3. Start the game. The addon creates its data folder on first run:
       mods\Kerosene\addons\io.github.atatotata.bodyguardsplus\
4. Open the menu at:  Kerosene menu -> Addons -> Bodyguards+

Coexistence
-----------
Bodyguards+ is a separate squad manager from Kerosene's built-in Bodyguards
(upstream 0.14.0-alpha merged the PR #90 bodyguard work into the built-in
feature). Use one at a time; running both will fight over the same followers.

Uninstall
---------
Delete mods\BodyguardsPlus.asi. Optionally delete the addon data folder to
reset settings and the saved squad.

Notes
-----
- 0.1.27: rebuilt for Kerosene 0.15.6 (World API 1.22) with the ViceHook 0.38.1
  SDK vendored with it; no behaviour change.
- 0.1.23-0.1.26: guards hired near gang/hostile peds got the game's fear reaction
  (fleeing, dropped guns, ran off). A 0.25 s fear watch logs `fear:`; only real
  fear (fleeing, cowering, intimidated) acts: once a second, up to 30 times per
  episode, it clears the ped's flee attributes (all 11 bits) and threat tier,
  clears tasks and hardens again, and logs `fear cleared:` when it ends.
  "Responding to threat" alone is normal alertness and is only logged (0.1.26).
  `flee probe:` lines trace real fear (task status, target state, time since the
  last clear). 0.1.24 raised squad size to 12 (Squad Size, Point Guards, Guards
  Who Patrol). Untested in game.
- 0.1.19: automatic loadout repairs are paced - first try at once, then after 10,
  30 and 90 s, then stopped with one log line (the guard keeps fighting with what
  it has). A gun lost right after every give (12/22: 90 re-arms in 90 s, fps cut
  in half) therefore cannot loop. Arm Now / Rearm, a new loadout pick, or 30 s
  complete and clean restart the count. A default gun that survives a strip is
  remembered and not stripped for again. Re-arm logs name the trigger and how
  long the last clean loadout lasted.
- "When You Go Inside" (station) and "Climb & Vault" are experimental and
  default OFF.
- 0.1.18: real weapon IDs for all four gun loadouts (Basic, Gunslinger, Heavy, Stealth; the old tables held nine
  hashes that match no weapon, so Heavy and Stealth landed nothing). A gun loadout now replaces the model's own
  guns instead of adding to them (stripped in the spawn job, and in play when a gun cannot be removed yet); each
  give is confirmed with HAS_PED_GOT_WEAPON, a fallback pair is given if no set gun lands, and the spawn/re-arm
  logs say what the guard really carries. The weapon-collection give is no longer used (it gives an NPC
  nothing). Gun loadouts need a Kerosene whose ped_give_weapon accepts spawned guards (the World-API fork); on
  stock Kerosene a guard keeps the guns it spawned with.
- 0.1.17: a chased ped is no longer a squad-wide foe (one guard's pursuit blocked the other six); step-aside
  no longer cancels a guard's fight; direct fights, idle-no-pursuit reasons and slow ticks are logged.
- 0.1.16: auto-pursuit fixed - the nearby snapshot is sorted by distance before it is truncated to 64 (was capped
  in pool order, so at Radius 500 gang peds could be left out), guards carrying a default-inventory firearm now
  count as armed and it is equipped, and Gang Targets "Threatening only" can pursue with hostile pursuit off.
  New throttled log line `pursuit: candidates hostile=<n> gang=<n> (snapshot <n>, scanned <n>)`.
- 0.1.15: a critical-hp bleed-out latch no longer clears after 4.5 s stable (only death or a full heal clears it);
  ragdoll-only re-latch has a 10 s cooldown unless hp drops. Melee gives are counted only once
  `HAS_PED_GOT_WEAPON` confirms them, and `still unarmed after re-arm` now shows the held hash and meleeHeld count.
- 0.1.14: Formation Spacing gains a fifth level, "Extra Wide" (4.0x); existing levels and saved settings unchanged.
- 0.1.13: weapon re-arm (watchdog, Weapons change, Diagnostics Arm Now/Rearm) now re-gives missing
  melee/gun items on a worker job, single-flight with a 2 s queue backoff, and verifies each guard.
- 0.1.12: pursuit no longer stops or refuses to start at wanted level 3+. The
  Targets & Pursuit status row names why nobody is pursuing when hostiles are
  nearby, and crouched-still sneaking is also detected by the move-blend fallback.
- 0.1.11: "Mirror My Stealth" (Behaviour page) is default OFF. While you sneak
  (slow + crouch signal), following guards walk, move slower, stay out of
  action mode and start no fights/pursuits on their own; they still defend
  against real attackers. Crouching itself cannot be forced.
- Combat data ids are hardcoded for game build 1794606036.
- 0.1.10: nearby scans (foes, pursuit candidates, ESP assault marking) share one snapshot per tick
  and run about once per second (staggered) while idle, returning to every 0.25 s tick in combat.
  Stale foes are pruned on the foe-scan cadence, so an idle foe can linger up to about 1 s longer.
- A downed (bleeding-out) guard is left alone (no tasks, no clearTasks) until it dies, its health is back at
  full and it is not ragdolled, or (ragdoll-only latch at healthy hp) its health holds steady (not ragdolled) for
  about 4.5 s - then the addon resumes follow/arm/harden. A critical-hp latch never clears on the 4.5 s timer.
  The addon does not heal it, and a reclaim from state.ini adopts a down guard without healing it. 0.1.8 removed
  the two bleed-out status natives 0.1.6 used: they faulted.
- Troubleshooting: see mods\ViceHook.log for the line
  "Bodyguards+ 0.1.27 ready (...)".

Licence: MIT (see LICENSE). Third-party notices: see THIRD-PARTY.md.
