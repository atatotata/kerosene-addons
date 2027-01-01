# Ped War — GTA VI NPC faction war addon for Kerosene (LarpCity / LCP)

[![CI](https://github.com/atatotata/kerosene-pedwar/actions/workflows/ci.yml/badge.svg)](https://github.com/atatotata/kerosene-pedwar/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/atatotata/kerosene-pedwar)](https://github.com/atatotata/kerosene-pedwar/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**Ped War** is a free, open-source **GTA VI** mod for the **Kerosene** trainer: an NPC faction war (gang war) addon
for single-player story mode on the **LarpCity** GTA VI emulator (LCP). It spawns gangs, police, locals or animals as
rival factions around the player and lets them fight it out, from small skirmishes to escalating wars with cars,
aircraft and boats.

**Contents**

- [What is Ped War?](#what-is-ped-war)
- [Features](#features)
- [Requirements and compatibility](#requirements-and-compatibility)
- [Install and quick start](#install-and-quick-start)
- [Build from source](#build-from-source) and [Header vendoring](#header-vendoring)
- [Menu](#menu)
- [How it fights](#how-it-fights)
- [Vehicle waves](#vehicle-waves) and [Transport reinforcements](#transport-reinforcements)
- [Escalation](#escalation), [Finite ammo](#finite-ammo), [Police truce](#police-truce),
  [Moving war](#moving-war) and [Wanted backup](#wanted-backup)
- [Toggle combinations](#toggle-combinations) (0.5.13-dev)
- [World-ped cap](#world-ped-cap) and [Logging](#logging)
- [Known limits / World API gaps](#known-limits--world-api-gaps)
- [FAQ](#faq)
- [Troubleshooting](#troubleshooting)
- [Related projects](#related-projects)
- [Credits and legal](#credits-and-legal) and [License](#license)

## What is Ped War?

Ped War is a Kerosene addon (`.asi`) for the LarpCity GTA VI emulator that stages a faction war around the player.
It is built against a custom Kerosene **World API** fork rebased on upstream Kerosene **0.15.6-alpha**
(fork addon ABI **1.22**, minor 22; all stock API 1.4 fields come first and the World API is appended after them)
and lives under **Addons > Ped War**.
Current version: **0.5.13-dev** (a development build; tagged releases are on the
[Releases](https://github.com/atatotata/kerosene-pedwar/releases) page).

Ped War needs that custom fork's World API. On stock Kerosene 0.14.2-alpha (ABI 1.3, no World API fields) it
still loads — it declares addon ABI minor 1, never the header's 22 — but every World API field fails
`KEROSENE_API_HAS`, so its page shows only the World API requirement stub row and the addon stays inert. On
older World API builds the Finite Ammo rows show as unavailable (`Needs Kerosene with ped_ammo_set (ABI 1.3)`)
and ammo stays infinite there. On World API builds older than 1.9 (no `world_ped_limit`) the world-ped cap
falls back to the compiled 48.

Ped War spawns its own micro-factions in a ring around the player, gives each faction a relationship side,
arms them, and re-tasks them against the nearest enemy. Counts, intensity, zone, reinforcements, player role
and safety caps are all menu settings and are saved between sessions.

## Features

- **Faction war around the player** - 2-4 micro-factions (gangs, Gangs vs Police, or Random) deploy as groups in
  their own sectors of a 50-300 m war zone, get relationship sides and weapons, and fight until the timer runs out,
  one side is left standing, or forever (Endless). Intensity presets: Skirmish 4 v 4, Brawl 8 v 8, Warzone 12 v 12.
  Fixed zone or Follow player. Factions can use gang members, ambient local models, animals, or female-only /
  male-only pools. See [How it fights](#how-it-fights) and the [Menu](#menu).
- **Ambient recruits** - nearby gang and law peds inside the recruit radius are adopted into the war, armed if
  unarmed, and released (never despawned) when the war ends or they leave the zone. While the Police truce is armed
  for the war, ambient law peds are not recruited; they are left for the truce scan to count and adopt as truce
  police (0.5.10-dev).
- **Pursuit and stalemate push** - idle or out-of-range fighters chase the enemy in Squad or Individual mode with an
  engage range and cooldowns; when a fight stalls, each side pushes half its fighters toward the enemy.
- **Reinforcements by land, air and sea** - foot waves and crewed car waves (optionally police cars), plus boats,
  parachute drops and plane landings. Trains are disabled since 0.5.4 because the game build faults on the train
  native. See [Vehicle waves](#vehicle-waves) and [Transport reinforcements](#transport-reinforcements).
- **Escalation and aircraft** - optional tiers T0-T4 raise weapons and vehicles over time, and helicopter waves
  (Circle & shoot or Land & rappel) can be sent on their own timer. See [Escalation](#escalation).
- **Combination fixes (0.5.13-dev)** - Escalation off + Finite Ammo arms a Heavy-equivalent give loadout
  instead of falling to T0/bat; Aircraft and anti-air only run when the war's Max tier is 3+ (silent below,
  one war-start log); Police truce reserves ped slots for its police; Wanted backup works in any formation
  with a partner and does not adopt in Target role (unless the wanted alliance is active: then every partner gang
  helps against wanted cops in Target and Join faction A too); tier upgrades swap a fighter to the new tier gun with a fresh finite budget (see [Escalation](#escalation)).
- **Story partner safety (0.5.13-dev, unverified in game)** - at war start (immediately when she is within 60 m of
  the player, otherwise within about a second) and about once a second after, the addon finds Jason or Lucia (the
  lead model the player is not using) by handle and gives every owned side towards her group the same relation it
  has towards the player (NEUTRAL for a side hostile to the player by role) through the host's `partner_side_relation`;
  if her group is the player's nothing is written because the player relations already cover her. It never adopts,
  recruits, orders or targets her or a vehicle she is in, and adopted ambient peds have their side read back and a
  mismatch logged and counted. As a fallback, fighters of a side friendly to the player that are in combat next to
  her (or in her car) while she is in combat or just hurt and no enemy fighter is nearby are corrected like a
  fighter attacking the player; Target role does not correct. Older hosts without `partner_side_relation` get the
  earlier protections only, with one log line and `API missing` in the summary.
- **Anti-air (gangs)** - when an enemy aircraft comes within range (and the war's Max tier is 3+), the nearest gang fighters pick up launchers and
  engage it (an Escalation toggle, on by default). Gunners keep their slot while alive and are ordered at the
  aircraft only while the launcher is in hand; re-equips are bounded (3 per role, 8 per war, never reset by
  confirmation) and a spent budget ends the role after a short grace or two empty-handed reads, restoring the
  fighter's ordinary gun with a longer cooldown (unverified in game). A launcher fighter with no aircraft or vehicle target still fights normal targets and may fire
  the launcher at people on foot. During a police truce anti-air crews may target a rival partner gang's aircraft
  (not their own, same-camp or player-allied factions); ground relations and the truce itself are unchanged.
- **Finite ammo (0.5.5)** - every armed fighter can be given a limited ammo budget (60, 120, 240 or 480 rounds) and
  switches to melee, retreat or resupply at the anchor when empty. See [Finite ammo](#finite-ammo).
- **Female-only and male-only factions (0.5.5)** - each faction slot can be restricted to female or male models.
- **Police truce (0.5.6-dev, off by default)** - in every formation, enough ambient police in the zone can make the
  gangs hold fire while a share of each gang keeps fighting. See [Police truce](#police-truce).
- **Moving war (0.5.7-dev, off by default)** - in Follow-player mode, driving fast makes rival cars and crews clash
  on the road ahead while foot, car and transport waves pause. See [Moving war](#moving-war).
- **Indoors (0.5.13-dev, needs a Kerosene host with World API fork minor 20; unverified in game)** - when you are
  under a roof, a ped war's foot spawns ask the host for indoor floor points: your floor in the building, then points
  nearer you with the clear distance relaxed from `avoid_player` to 5 m and then 3 m, then, for wars only, confirmed
  street-level points outside within 60 m. This path is used by faction, formation and faction-count choices, radius
  from smallest to largest, Follow and moving wars, waves, relocate passes, animals and reserve, and `Spawn near
  cover` is scored on the indoor candidates too. A small room fits fewer fighters: when 24 do not fit, fewer are
  placed in that batch and later waves or relocate passes top up when there is room (no stacking, no endless retry).
  `Call local allies` asks the host not to use the street fallback (`KEROSENE_SPAWN_NO_STREET_FALLBACK`), so allies
  are placed on your floor or the host answers `KEROSENE_NOT_FOUND`. One such answer does not end the call any more:
  the remaining planned stages and the bounded retries still run, and the call ends with "no safe spawn point" (no
  cooldown) only when every stage and retry is used up with zero allies. Car waves, boats
  and aircraft crews are not indoor spawns: cars keep to roads and vehicle nodes, boats to water and aircraft to air
  spawns. On an older host the flag is ignored and things work as before.
- **Wanted backup and vehicle busters (0.5.8-dev, off by default; any partner since 0.5.13-dev)** - in any war with at least one partner faction, police that come for
  you while wanted are adopted as backup targets; your partner gangs turn launchers on their cars. See
  [Wanted backup](#wanted-backup).
- **Broader police recognition and truce scan diagnostics (0.5.9-dev)** - SWAT & Tactical, Military & Coast Guard
  and Security & Guards peds count as police (the same four categories Kerosene's ESP labels "Police"), law peds
  riding in vehicles count for the Police truce, and a rate-limited scan line reports the unadopted ambient law
  around the zone; truce police that leave the zone are released after 3 scans. See [Police truce](#police-truce).
- **Police needed 1 (0.5.10-dev)** - the **Police needed** list now offers 1, 2, 4, 6 or 8 ambient police (default
  still 4). A war set to 1 starts the truce as soon as one recognised ambient law ped is adopted. See
  [Police truce](#police-truce).
- **Police truce in every formation (0.5.10-dev)** - the Police truce is no longer limited to gang-vs-gang wars:
  Gangs, Gangs vs Police and Random all arm it when at least one partner (gang or local) faction is in the war. A
  law war faction acts as police: its fighters never roll holdouts, are enemies of every partner like the adopted
  truce police, and do not fight the truce police; holdouts are rolled only for partner fighters, and holdouts of
  allied same-camp gangs stay neutral to each other. While the truce is armed, ambient law peds are not recruited
  into a law faction; they are left for the truce. See [Police truce](#police-truce).
- **Player roles** - Watching, Join faction A or Target, optional faction blips and Keep wanted down. Since 0.5.13-dev a
  **wanted alliance** is core behaviour (always on, no toggle): while the player has any wanted state (white/hollow/flashing
  wanted stars, law wanted score, solid/hollow red heat stars), every gang faction in the war and its holdout side is the
  player's companion and no gang order targets the player, in every role - **Target and Join faction A included**. Law
  factions, truce police, wanted cops and animals keep their normal relation. See [Wanted backup](#wanted-backup).
- **Configurable world-ped cap (0.5.11-dev)** - Ped War reads the host's active per-addon ped cap through the
  World API 1.9 `world_ped_limit` getter (Kerosene's `Settings > Advanced > Addon Settings > Limits > Max World
  Peds`, default 48, range 8..512) on every call. **Max total peds** now ranges 8..512 (default 40 unchanged);
  the effective cap is the smaller of Max total peds and the host cap, so with the host default 48 nothing
  changes, and raising the host setting raises the limit. Older hosts without the getter fall back to 48.
- **All-star wanted backup and gendered crews (0.5.12-dev)** - Wanted backup now triggers on every wanted/heat
  star state (hollow white wanted stars, solid red and hollow red heat stars, and the law's wanted score) through
  World API 1.11 `wanted_state_get()`, read every war since 0.5.13-dev (the wanted alliance uses the same trigger);
  earlier builds called it only while the backup was armed, and older hosts fall back to `wanted_get()`; and vehicle, aircraft and
  boat crews follow the Faction gender setting (Female only / Male only) through World API 1.12
  `spawn_*_crew_model`. See [Wanted backup](#wanted-backup).
- **Lower idle polling cost (0.5.12-dev)** - behavior-preserving performance pass: fighters in combat, pursuing,
  adopted cops, animals, recently damaged fighters and the player's nearby opponents are still refreshed every
  0.5 s poll, while idle/far fighters are refreshed round-robin every 4th poll (2 s), so dead/gone detection for an
  idle fighter can be up to ~1.5 s late. The truce, wanted-backup, recruit and player scans share one `peds_near`
  snapshot per tick, and the transport-places worker rescan is throttled to 10 s and only runs while a
  place-using transport kind (plane, drop, train, boat) is enabled. Spawning, relations, truce/recruit logic,
  waves and menus are unchanged; not verified in-game.
- **Lower tick cost (0.5.13-dev, build-validated only, not verified in game)** - polls, scans, aircraft reads, new-fighter setup and retarget orders are spread over ticks under one shared `ped_info` budget of 24/tick (per-pass caps: poll 6, aircraft watch 2 + crew 1, truce 6, wanted 5, recruit 2; holds and the accuracy sweep take the last 2). Caps are maxima taken from what is left in call order, not reserves: aircraft reads and the 0.5 s priority / 2 s idle poll targets (6 reads/tick = 180/s at 30 fps, 120/s at 20 fps) hold only for modest counts; above that the due queue is served oldest first (70 priority + 10 idle at 20 fps: about 0.6 s) and nobody is skipped. Allies are polled every 0.5 s war or not. Scans take handles once, continue through ordinary Follow-mode movement (abandon only on a jump past 80 m or 3/4 of the scan radius) and decide only on a complete scan; wanted also drops on episode close or a player teleport. New fighters configure 2/tick (1-6 ticks for a 3-fighter wave, ceil(N/2) generally); retarget issues 8/tick and the 3 s restart waits for a running pass (role, alliance and relation changes restart at once; war stop clears it). A `warperf` line every 10 s of war time logs tick averages/worst, section averages, `ped_info` calls per tick and live counts; the slow-tick line stays. No host, ABI or header change; unverified in game, no FPS or crash-fix claim.
- **Merged 0.5.13-dev** - combines all of the above: the 0.5.12-dev wanted/heat state gating, gendered
  crew-model fallback, snapshot gender, no-weapon melee fallback and arm verification, together with the
  0.5.12-dev staggered fighter polling, shared nearby snapshot and transport throttle. Built against the merged
  World API 1.12 header.
- **Safety caps and clean-up** - Max total peds (8-512, default 40; the effective cap is min(Max total, host
  Max World Peds, default 48)), max cars alive, Clean up now, and every stop path despawns or releases the
  peds, cars, aircraft and blips Ped War owns.

## Requirements and compatibility

- The **LarpCity GTA VI emulator** (or a compatible build) with **ViceHook**
  installed. Kerosene runs on ViceHook.
- **Kerosene with the World API**: the custom World API fork (fork addon ABI 1.9, built on upstream Kerosene
  **0.14.2-alpha**). Stock Kerosene 0.14.2-alpha has no World API fields. The `-with-Kerosene-WorldAPI`
  release zip bundles a Kerosene build from the pinned fork commit.
- **Game build 1.0.2.1** (GTA VI Xbox Series), the build Kerosene targets, on Windows PC. Faction model names and
  weapon hashes are embedded in the addon for this build.
- **Single-player only, offline.** Ped War is not for GTA Online, GTA VI Online or any multiplayer service, and it is
  not affiliated with Rockstar Games or Take-Two Interactive.
- Ped War itself needs no ViceHook SDK, import library or extra DLLs: it talks
  only to Kerosene's addon API table.

On stock Kerosene 0.14.2-alpha, or any Kerosene without the World API fields, the addon still loads, but its
page shows only the World API requirement stub row and the addon stays inert.

The addon declares addon ABI **1.1** (`abi_minor = 1`) so release Kerosene 0.10.2 does not reject it for a
higher minor; it never reports the header's minor 9. The Kerosene loader only rejects a major mismatch, and the
World API fields are detected with `KEROSENE_API_HAS`.

| Kerosene host | What Ped War does |
| --- | --- |
| World API fork (fork addon ABI 1.9, on upstream 0.14.2-alpha) | Full feature set; world-ped cap honouring the host's Max World Peds setting (default 48, 8..512) |
| Older World API builds without `world_ped_limit` (before World API 1.9) | War runs; world-ped cap falls back to the compiled 48 |
| Older World API builds without `ped_ammo_set` | War runs; Finite Ammo rows show `Needs Kerosene with ped_ammo_set (ABI 1.3)` and ammo stays infinite |
| Stock Kerosene 0.14.2-alpha (ABI 1.3, no World API fields) | Loads, shows only the World API requirement stub row, stays inert |

## Install and quick start

**Quick start:** download `PedWar-<version>-with-Kerosene-WorldAPI.zip` from
[Releases](https://github.com/atatotata/kerosene-pedwar/releases), copy its contents into your emulator's `mods\`
folder (the one with `ViceHook.dll`), start the game and open **Addons > Ped War**, then press **Start War**.

### Download

Grab a zip from [Releases](https://github.com/atatotata/kerosene-pedwar/releases):

- **`PedWar-<version>.zip`** - just the addon. Use it when Kerosene with the
  World API is already installed and you only want Ped War or an update.
- **`PedWar-<version>-with-Kerosene-WorldAPI.zip`** - Ped War plus a
  ready-to-drop Kerosene build (`Kerosene.asi` and its `Kerosene\` data
  folder). Use it for a fresh install or when your Kerosene does not have the
  World API yet.

The bundled Kerosene is the custom **World API fork** (addon ABI 1.9) rebased on
upstream **Kerosene 0.14.2-alpha**, MIT-licensed (see `LICENSE-Kerosene`). It is
not an official Kerosene build. Once the World API lands in an official
Kerosene release, delete `Kerosene.asi` and the `Kerosene\` folder and install
the official release instead; keep `PedWar.asi`. Stock Kerosene 0.14.2-alpha has
no World API fields, so Ped War loads there but shows only the World API
requirement stub row and stays inert.

### Steps

1. Close the game.
2. Open your emulator's `mods\` folder (the one with `ViceHook.dll`). For the
   common LarpCity/ViceHook layout that is `%LOCALAPPDATA%\victory\mods`,
   `%LOCALAPPDATA%\darner\mods`, or the emulator's own `mods\` folder; check your
   emulator's instructions if unsure.
3. Copy everything from the zip into `mods\`:
   - `PedWar.asi` (always)
   - `Kerosene.asi` and the `Kerosene\` folder (only in the with-Kerosene zip;
     keep the folder name)
   - `README.md`, `INSTALL.txt`, `LICENSE`, `LICENSE-Kerosene` (optional docs)

   Choose **Replace the files in the destination** if Windows asks.
4. Start the game and open **Addons > Ped War** in the Kerosene menu. Press
   **Start War**. Settings are saved between sessions.

There is no installer, no admin rights and no internet requirement. See
[INSTALL.txt](INSTALL.txt) for the same steps in plain text.

### Upgrade and uninstall

To upgrade, replace `PedWar.asi` (and Kerosene too if the release notes ask for
a newer World API). To uninstall, close the game and delete `PedWar.asi`; delete
`Kerosene.asi` and `Kerosene\` only if you also want the bundled Kerosene gone.
Saved settings live in Kerosene's `values.ini` and can be removed by hand. Upgrading to 0.5.13-dev needs no
change to `values.ini`: page titles and row labels are unchanged, `Clean up now` and `World ped cap` are not saved
rows, and the saved rows that moved to another page (Factions to War Zone: Moving war, Skirmish spacing, Skirmish
lead; Factions to Combat: Combat style, Spawn near cover; Factions to Reinforcements: Ambient recruits, Recruit
radius; Factions to Police: Police truce, Police needed, Truce holdouts, Truce area, Wanted backup, Backup
radius, Vehicle busters; Safety to Reinforcements: Max total peds) keep their old key. Each moved row shows a
visible row on its new page and a hidden legacy row on its old page (hidden `item_set_visible`, or the hidden
`Ped War: Safety` page); the hidden row owns the old `<page title>/<label>` key and the visible row mirrors it, so
the old value is read on the first start after the update and a change in the menu is written back under the old
key. One key holds each setting, so a new value can never be replaced by an old one. With Kerosene's
`Save Addon Values` setting off, nothing is saved or loaded, as before.

## Build from source

```
build.bat
```

The script finds `cl.exe` with vswhere (or uses an x64 Native Tools prompt) and compiles `src\pedwar.cpp`
into `PedWar.asi`. It needs no ViceHook SDK or import library: the addon talks only to the addon API table.
`tools\package.ps1` builds and writes the release zips; pass
`-KeroseneDir <built Kerosene checkout>` to also make the with-Kerosene zip.

## Header vendoring

The Kerosene addon header is vendored at `include\kerosene_addon.h`, so the build never needs a trainer
checkout. `build.bat` uses it by default (`%~dp0include`). To build against a different checkout, set
`KEROSENE_INCLUDE` to a folder that holds `kerosene_addon.h`, for example:

```
set "KEROSENE_INCLUDE=C:\src\kerosene\include"
```

`include\VENDORED.md` records the source repo, branch, commit, ABI and date. Refresh the header when
upstream changes:

```
tools\vendor-header.ps1 -From C:\src\kerosene\include
```

That copies the header into `include\` and rewrites `VENDORED.md` (repo/branch/commit are read from the
checkout when possible).

The current header comes from `atatotata/Kerosene` `integrate/kerosene-0.15.6` @ `8fd56d1`: our World API fork (addon ABI 1.22) on
official Kerosene 0.15.6-alpha (upstream 0.15.6 left the addon header unchanged). Every official API 1.4 field comes first and unchanged, and the World API fields follow.
The World API moved in ABI 1.21 (0.15.0 fork); ABI 1.22 (0.15.6 fork) added the object scan/break calls, so this build does not load on fork builds with ABI 1.5 to 1.20. The pinned commit is in
`include\VENDORED.md`, and the release workflow builds the bundled Kerosene from that exact commit.

Ped War is compiled against this header (rebuild required whenever the header changes, because the World API
offsets after the stock fields shift), still declares `abi_minor = 1`, and gates every World API call with
`KEROSENE_API_HAS`; it does not check `sizeof(KeroseneApiV1)`. On stock Kerosene 0.14.2-alpha (ABI 1.3 table)
all those checks are false, so Ped War loads, shows only the World API requirement stub row and stays inert.
On older World API builds without `ped_ammo_set` the Ammo rows show as unavailable (`Needs Kerosene with
ped_ammo_set (ABI 1.3)`) and ammo stays infinite; without `world_ped_limit` (World API < 1.9) the world-ped cap
falls back to the compiled 48; without `wanted_state_get` (World API < 1.11) Wanted backup falls back to
`wanted_get()` stars only; without the `spawn_*_crew_model` calls (World API < 1.12) vehicle, aircraft and boat
crews keep the category models (no per-faction gender).

To build and package a release locally, run `tools\package.ps1`. It builds and
writes `dist\PedWar-<version>.zip` with `PedWar.asi`, `README.md`, `INSTALL.txt`
and `LICENSE`. Pass `-KeroseneDir <built Kerosene checkout>` to also write
`dist\PedWar-<version>-with-Kerosene-WorldAPI.zip` with `Kerosene.asi`, its
`Kerosene\` data folder and `LICENSE-Kerosene`.

## Menu

All numbers, toggles and lists are stored with `item_set_saved` (Kerosene `values.ini`) under
`<page title>/<label>`. Page titles and row labels are unchanged from 0.5.12, and every row that moved to another
page in 0.5.13-dev keeps its old saved key through a hidden legacy row on its old page (see
[Upgrade and uninstall](#upgrade-and-uninstall)); existing `values.ini` files carry over untouched.

The root page holds the three actions, the two most-used settings, then one link per page in the order a war is
usually set up. Page titles (in brackets) are the internal keys kept for `values.ini`.

```
Addons > Ped War
  Start War / Stop War                 (action; label follows the war state)
  Status                               (live: alive, deaths, elapsed, sides)
  Clean up now                         (action; despawn everything this addon owns)
  ---- Quick settings ----
  Intensity                            Skirmish 4 v 4 | Brawl 8 v 8 | Warzone 12 v 12 (default Brawl)
  Zone radius                          50-300 m (default 120)
  ---- Pages ----
  War Zone >                           Zone mode, end condition, timer and moving war
  Factions >                           Who fights, how many and their models
  Combat >                             Combat style, pursuit and finite ammo
  Reinforcements >                     Waves, recruits, transport and ped limits
  Escalation & aircraft >              Timed weapon and vehicle tiers, aircraft and anti-air
  Police >                             Police truce and wanted backup
  Ally assist >                        Call local NPCs to fight surrounding law enforcement
  You & display >                      Your role in the war and map blips

  War Zone >                         (Ped War: War Zone)
    Mode                             Fixed at start | Follow player (ABI 1.16: Fixed at start takes the zone
                                     centre X/Y from freecam_pos while a Spooner Mode / Detached Freecam /
                                     Ghost Observer camera is active - expected, unverified in game - keeping
                                     the player Z, else the player position; Follow player is unchanged)
    End condition                    Timer | Last standing | Endless (default Timer)
    Duration                         60-600 s (default 180; used when End condition is Timer)
    ---- Moving war ----
    Moving war                       follow mode only: while you drive, rival cars and crews clash on the road
                                     ahead; foot, car and transport waves pause while rolling (default off;
                                     takes effect next war; see "Moving war")
    Skirmish spacing                 15 s | 20 s | 30 s (or spacing x 9 m driven) between rolling skirmishes
                                     (default 20 s; takes effect next war)
    Skirmish lead                    140 m | 180 m | 220 m ahead of your vehicle (default 180 m; takes effect
                                     next war)

  Factions >                         (Ped War: Factions)
    Formation                        Gangs | Gangs vs Police | Random (default Gangs)
    Factions                         2-4 (default 2)
    ---- Genders ----
    All factions                     Mixed | Female only | Male only; sets all four faction slots; Mixed leaves
                                     each per-faction slot as-is below (default Mixed)
    Faction 1 gender                 slot 1: who fights for faction 1, on foot and in vehicle, aircraft and boat
                                     crews (see All factions)
    Faction 2 gender                 slot 2: likewise
    Faction 3 gender                 slot 3: likewise
    Faction 4 gender                 slot 4: likewise
    ---- Models ----
    Use locals                       ambient local models instead of gang members; each faction gets its own
                                     subset (default off)
    Include animals                  extra hostile animal pack (default off)

  Combat >                           (Ped War: Combat)
    Combat style                     Assault | Stand | Cover (default Assault)
    Spawn near cover                 prefer spots shielded from the nearest enemy; may be slightly slower
                                     (default off; needs a newer Kerosene, else an info row says so)
    Shoot CCTV cameras               nearby gang peds shoot out CCTV cameras on their floor inside premises they
                                     spawn in (default off; needs the host object API)
    ---- Pursuit ----
    Pursue enemies                   move out-of-range or idle fighters toward the enemy (default off)
    Engage range                     stop chasing and fight inside this distance, 20-120 m (default 35)
    Pursuit                          Squad | Individual (default Squad)
    ---- Ammo ----
    Finite Ammo                      every armed fighter runs out of ammo (default off; needs Kerosene with
                                     ped_ammo_set, else an info row says so; takes effect next war)
    Ammo per Fighter                 60 rounds | 120 rounds | 240 rounds | 480 rounds (default 120; takes
                                     effect next war)
    When Empty                       Melee | Retreat | Resupply at anchor (default Melee; takes effect next
                                     war)

  Escalation & aircraft >            (Ped War: Escalation)
    ---- Tiers ----
    Escalation                       raise weapons and vehicles over time (default off)
    Step every                       minutes per tier, 1-10 (default 2)
    Max tier                         highest tier reached, 1-4 (default 4); aircraft needs 3 or more, below
                                     that anti-air is inert
    Start tier                       tier the war starts at, 0-4 (default 0, capped by Max tier)
    Upgrade existing fighters        re-arm living fighters when the tier rises; with Finite Ammo each gets the
                                     new tier gun and a fresh finite budget (details under Escalation in README)
                                     (default on)
    Launcher frequency               Low (10%) | Normal (20%) | High (30%): share of the tier-4 primary draw that
                                     is a launcher; ordinary guns keep their proportions. Applies to later draws;
                                     police and allied factions use the same draw (default Normal)
    ---- Aircraft ----
    Aircraft                         send an air wave once the war reaches tier 3 (needs Escalation and Max
                                     tier 3+; default off; needs the air World API)
    Max aircraft                     1-2 active at once (default 1); leaving ones take no slot (Max + 2 total)
    Aircraft behaviour               Circle & shoot | Land & rappel (default Circle & shoot)
    Anti-air (gangs)                 gang factions put rocket gunners on incoming aircraft while Escalation
                                     is on and Max tier is 3 or more (default on)

  Reinforcements >                   (Ped War: Reinforcements)
    ---- Foot waves ----
    Foot waves                       on/off (default off)
    Wave interval                    20-120 s (default 45)
    Peds per wave                    1-8 (default 4)
    Max alive                        same limit the waves respect (default 32, 4-512, limited by Max total and the Kerosene world-ped limit)
    ---- Car waves ----
    Car waves                        on/off (default off; needs the vehicle World API)
    Car interval                     30-180 s (default 60)
    Cars per wave                    1-3 (default 1)
    Crew per car                     2-4 (default 2)
    Max cars alive                   stop sending at this many; hard cap 12 (default 3)
    Police cars                      one car per wave is law with police crew (default off)
    ---- Recruits ----
    Ambient recruits                 adopt nearby gang and law peds into the war; 0 turns it off (default 12,
                                     range 0-24)
    Recruit radius                   how far around the zone recruits are taken, 50-300 m (default follows the
                                     zone radius)
    ---- Transport ----
    Transport >                      Boats, parachute drops, plane landings and trains
    ---- Population limits ----
    Max total peds                   cap on peds owned at once (default 40, range 8-512)
    World ped cap                    info row: effective cap = min(Max total peds, host Max World Peds,
                                     default 48, range 8-512)

    Transport >                      (Ped War: Transport)
      Boats                          boat crew landed at the nearest shore (default off)
      Parachute drops                plane crew dropped over the faction (default off)
      Plane landings                 plane lands at an airport and unloads (default off)
      Choose transport by area       Auto | Cars only | Mixed (default Auto)
      Trains (disabled: unsafe)      info row: trains are disabled, the game native is unsafe in this build
      Limits                         info row; each missing API toggle shows "Needs newer Kerosene"

  Police >                           (Ped War: Police; new page in 0.5.13-dev)
    ---- Police truce ----
    Police truce                     every formation: enough ambient police in the area make the partner gangs
                                     hold fire against each other while a share of each keeps fighting; a law
                                     faction counts as police, partners still fight it; reserves ped slots
                                     (default off; takes effect next war; see "Police truce")
    Police needed                    1 police | 2 police | 4 police | 6 police | 8 police ambient police in
                                     the area to trigger (default 4; takes effect next war)
    Truce holdouts                   0% | 10% | 25% | 40% of each gang keeps fighting during a truce (default
                                     25%; takes effect next war)
    Manhunt                          fighters run at their enemies during a truce and in Ally assist; new police in the truce area are hunted too (default off)
    Truce area                       Warzone only | 100 m | 200 m | 300 m around the zone centre where police
                                     count for the truce and truce police are kept; never smaller than the
                                     war zone (default 200 m; takes effect next war; needs World API 1.13 for
                                     areas beyond your own nearby list, otherwise best effort from it)
    ---- Wanted backup ----
    Wanted backup                    any formation with a partner (Watching/Join A/Target) police become
                                     backup targets for your partner gangs (default off; takes effect next
                                     war; see "Wanted backup")
    Backup radius                    150 m | 200 m | 250 m around the player for adopting police and partner
                                     orders (default 200 m; takes effect next war)
    Vehicle busters                  0% | 25% | 50% of partner gang fighters carry a launcher for police cars
                                     (default 25%; takes effect next war)

  Ally assist >                      (Ped War: Ally assist)
    Call local allies                (action) spawn the local ally group around you; same as the hotkey
    Stop ally assist                 (action) end the encounter now and clean up the allies
    ---- Settings ----
    Ally assist                      on/off (default off; see "Ally assist")
    Auto-offer                       on/off (default off); corner note when ambient law keeps you surrounded
    Ally number                      3 allies | 5 allies | 7 allies | 10 allies | 15 allies | 20 allies (default 5
                                     allies; staged in small groups, large calls unverified in game)
    Keep allies in the search circle on/off (default off; needs Kerosene ABI 1.18 heat_area_get; spawning
                                     only; circle reading is a hypothesis, unverified in game)

  You & display >                    (Ped War: You)
    Role                             Watching | Join faction A | Target (default Watching)
    Keep wanted down                 on/off (default on); paused while Wanted backup is armed for the war
    Faction blips                    on/off (default off)
```

The old `Ped War: Safety` page is hidden and empty on screen; its title is kept only for the hidden legacy row
that still owns the saved key `Ped War: Safety/Max total peds`. Rows moved from `Ped War: Factions` leave the same
kind of hidden legacy row there under their old label; nothing extra is shown on either page.


## How it fights

**Launchers indoors (0.5.13-dev, unverified in game).** On a World API 1.21 host, ground fighters who carry a launcher (anti-air gunners, vehicle busters and random tier-4 launcher carriers) put the launcher away indoors and use an ordinary gun instead, then get the launcher back outdoors with the rounds they had left. Two agreeing reads (about 1.5 s to start switching on entry, 2 s to switch back) and a 6 s minimum gap keep doorways from causing constant switching; an unknown read changes nothing and the remembered ordinary gun is reused next time, with its own rounds. With Finite Ammo on, a launcher with 0 rounds left is not given back (no free rocket) and the role ends; with Finite Ammo off rounds are not tracked and the launcher comes back with the normal amount. Any launcher give indoors (spawn, anti-air or buster arm, upgrade, repair, re-arm) is held back by the same check (only a spawned fighter is owed a launcher), and an older host keeps the previous behaviour.

- All spawning happens on Kerosene's worker fiber through `post_job`; the tick never waits. Each job spawns at
  most 3 fighters and posts itself again for the rest, so no single job deploys a whole war.
- Spawns use `spawn_ped_placed` with `AVOID_ROAD | AVOID_ROOF | USE_PLACEMENT`. Each faction owns one angular
  sector (`360/n` degrees, rotated by a random base each war); its anchor is the zone centre plus the sector
  direction times `clamp(0.5 x radius, 20, 60)` m. Every fighter asks for a point 3-25 m around that anchor, so a
  faction deploys as a group in its own area and the query stays within roughly 85 m of the player even for a
  200 m zone. Each ped's query centre is pre-jittered by a golden-angle offset of 3-8 m, and the query carries a
  unique `seed` from a monotonic query serial that never resets between wars, plus `min_separation` 2.0 and
  `avoid_player` 8.0 when the Kerosene header provides those fields. `q.size` is always `sizeof q`, so an older
  Kerosene simply sees the short struct. 0.5.13 spawn balance: each faction also has two alternative anchors on its
  own sector angle, pulled toward the zone centre (`max(8 m, 0.20 x radius)` and `max(4 m, 0.10 x radius)`, never
  farther out than its normal anchor). When a spawn query answers `KEROSENE_NOT_FOUND`, deployment moves to the next
  alternative after 2 consecutive no-safe answers at its current anchor, while a reinforcement or relocate wave
  moves to the next alternative after each single no-safe answer (so its 3-answer stop covers all three anchors);
  a wave's anchor-switch retry does not use up one of its ped slots. The same query flags and host safety check are
  used and the farthest query centre stays inside `0.7 x radius` of the zone centre. An alternative anchor is only a
  better place to ask: the host still decides what is safe; near the zone centre the alternatives of different
  sides can be about 10 m apart, so their spawn rings may overlap there. Deployment anchors are fixed
  when the deployment starts, also in Follow mode; waves use the zone position at the time they are sent. The batch line reports the real spawn centroid (distance from the zone and offset from the anchor), so
  a batch can be checked to be centred on its own anchor. After every spawn the addon reads the real `ped_info`
  position and keeps the war's spawn list: a result within 1.5 m of another *living* ped logs
  `pedwar: stacked spawn N` (counted) even if the engine did not separate it. A dead ped's old point stops counting,
  so late waves are not flagged against positions that are already free.
- **Spawn near cover** (default off, 0.2.2) sets `KEROSENE_SPAWN_PREFER_COVER` and `cover_from` to the anchor of
  the nearest hostile faction. The engine then prefers points whose line of sight from that anchor is blocked by an
  obstacle within about 4 m, falling back to an open spot; the hint never fails a spawn, so it can be slightly
  slower. Reinforcement waves use the anchors recomputed around the current zone in Follow mode. The addon still
  sends `AVOID_ROAD | AVOID_ROOF | USE_PLACEMENT`. 0.5.3: only the initial deployment asks for cover; wave and
  relocate spawns do not set `PREFER_COVER` (which collects six candidates and runs placement probes), and the
  spawn ring is 0.35-0.5 x radius capped at 150 m, so large-radius waves stay inside Kerosene's 0.8 s spawn
  budget. The field and flag are detected at compile time, so an older
  header builds the same addon with the setting replaced by a `Needs newer Kerosene` info row. With Assault style
  the war start logs one hint that Cover style makes use of the hint; the style is never changed automatically.
- Follow mode (0.5.3): every 2 s fighters beyond 0.6x the radius that are not engaged, pursuing, in a vehicle,
  animals or AA gunners get `ped_go_to` at 4 m/s toward the midpoint of their anchor and the player; the number of
  such catch-up orders is reported as `catch-ups N` in telemetry. Reclaiming a stranded fighter (despawn and
  respawn) only happens beyond 2.5x the radius and at most 6 per pass.
- Formation **Gangs vs Police** uses exactly one police faction, always the last index; the other n-1 factions
  are distinct gangs (distinct model sets while enough exist). Police cars reinforce that faction, or a dedicated
  police side if the war has no law faction.
- Factions are addon-owned relationship sides, created once per session and reused. Own sides get
  `HATE`; in Gangs vs Police the police camp is `HATE` to every gang and the gangs are `NEUTRAL` to each other.
  Game-owned groups are never touched.
- When available, `player_side_relation` sets each faction's relation to the player both ways: Watching =
  `RESPECT`, Target = `HATE`, Join faction A = A `RESPECT`, the rest `HATE`. While the **wanted alliance** is active
  (0.5.13-dev, always on: any wanted star, law score or red heat star on the player) every gang faction and its holdout
  side is `COMPANION` to the player in every role, Target and Join faction A included; law factions, truce police,
  wanted cops and animals keep the role relation. The relations are re-applied once a second while a war runs, on
  role changes, at once when the wanted alliance starts or ends, and when the player ped changes (respawn, character
  swap, model change). It is reset to `NEUTRAL` on Stop War, cleanup and addon shutdown. Without that call the
  target-selection fallback below applies.
- Humans get the Heavy weapon loadout and Assault (chase) combat by default: advance, chase on foot, never
  flee. The nearest enemy is refreshed every 3 s. Stand and Cover map to `KEROSENE_COMBAT_STAND` and
  `KEROSENE_COMBAT_COVER_HOLD`. Per-ped accuracy is randomised: 60-75 for Assault and Cover, 45-55 for Stand.
  At escalation tier 4 gang-type factions get higher accuracy instead (75-88 Assault/Cover, 60-70 Stand; see
  [Escalation](#escalation) and the note there: more accurate gangs are more dangerous to the player when hostile).
- Animals use `ped_go_to` toward the prey and `ped_fight` inside 6 m. Flee is never used.
- Stalemate push: if 15 s pass without a death and total HP drops less than 5% over that window, half of each
  faction is sent 60% of the way toward the nearest enemy faction's centroid and then told to fight; pushes are
  at least 12 s apart. When pursuit is on, peds that are currently pursuing are skipped by the push.
- **Ambient recruits** (0.5.0, core): every 2 s nearby gang and law peds inside the recruit
  radius are adopted with ped_adopt, put on the matching faction side, armed if unarmed and
  fought like any other member. Law joins the war's police plan, or the police pseudo-faction
  (side 5) when there is none; that pseudo-faction is tracked in telemetry (`police alive/dead`),
  counted in the end summary, and takes part in pursuit and stalemate pushes. While a Police
  truce is armed for the war (0.5.10-dev), law peds are not recruited at all: they are left for
  the truce scan, which counts them and adopts them only as truce police. The first recruit scan
  that sees any logs `recruit scan: N law peds left for the police truce` once per war and the
  `recruit scan: ...` tally adds `law left for truce N`. With the truce off or the war ineligible
  for it, law recruitment works as before; gang-vs-gang wars have no law faction to recruit, and
  Wanted backup keeps its own eligibility and adoption path. Gang peds join
  the gang faction their model matches, else the nearest one; a ped whose category is not GANG
  but whose model is one of the `g_*` gang models is still adopted as gang (0.5.3). The first
  recruit scan that finds any ped logs the rejection counts once per war (`recruit scan: ...`).
  Every adopted ped gets a sequence number used in the `recruit N: adopted/released/died` lines.
  Recruits count toward the ped budget with one wave always kept in reserve, and are released
  with ped_release (never despawned) on stop, on death, and when they leave 1.5x the zone;
  their blip is removed on every release path. A ped is only touched after ped_adopt succeeds;
  a death counts as died, not also as released, and adoptions are counted once per unique ped
  per war, including those released because the war stopped. Without ped_adopt the
  addon uses ped_set_side + ped_fight and restores the side on stop (even for a dead ped
  whose handle still exists), skipping PLAYER/BODYGUARD peds and peds whose side no longer
  matches their home group. Settings: **Ambient recruits** (0-24, default 12) and
  **Recruit radius** (50-300 m, default the zone radius). Recruits are never anti-air gunners.
- **Anti-air (gangs)** (0.5.0, escalation toggle, default on): an air-wave aircraft within
  300 m (kept to 400 m) draws the nearest two gunners (three at tier 3) with a launcher
  (`0x1FEF3CBD`, the Hauners H-AT Kerosene's Heavy set uses, then `0xBC1A27DB`; the old
  `0x86F4CC1D`/`0xFFE8A461` hashes are not giveable to peds in this build). Any hash that
  fails three gives is blacklisted and skipped, and gunners fall back to `ped_arm_set` Heavy
  without retrying. Only hostile aircraft that are not flying out after their drop count: hostility uses the
  truce/holdout-aware
  `areEnemiesEx`, so a truce that starts mid-engagement makes partner gangs drop each other's
  aircraft on the next 3 s pass (truce police traffic stays a valid target). Anti-air alone also
  treats a rival partner gang's aircraft as hostile during a police truce (a separate helper;
  `areEnemiesEx`, ground orders and the truce are unchanged; same-camp gangs, factions allied to
  the player and the player's own aircraft stay excluded; the targeted aircraft's own faction
  still sees the gunner as neutral on the ground). **Stable crew
  (0.5.13-dev):** valid living gunners keep their slot; only empty slots (dead, released, gone
  or no longer holding a launcher role) are filled with the nearest eligible fighter that is
  not already a gunner, and only newly added gunners get an arm job. A re-picked gunner keeps a
  launcher he already has tracked: `aaArmJob` reads `ped_ammo_get(ped, launcherHash)` first
  and never sets the budget again on an already tracked launcher (no fresh rounds from
  re-assignment). The launcher is tracked by its explicit hash (`ped_ammo_set(ped, hash, ...)`)
  and the hash is reported back to `Fighter.gunHash` / `Fighter.launcherHash`; the old
  weapon-0 set, which was skipped whenever the give had not put the launcher in hand yet, is
  gone. **Engaging:** every 3 s each gunner is ordered `ped_fight` onto the live pilot's ped
  handle (the pilot is re-read from the aircraft; the old vehicle-handle fallback always
  answered `KEROSENE_BAD_HANDLE` because `ped_fight` takes a taskable ped only; the pilot target is only a ped
  that belongs to that aircraft's own `crew[]`). The launcher stays tracked by hash; the weapon-0 read (OK only
  while that tracked gun is in hand; its return code 11 = another gun or unarmed, 2 = no held value, is logged)
  confirms it and feeds the log, but is not taken as proof the launcher is lost (0.5.13-dev, unverified in game):
  the addon cannot see which other gun is held, so a missed read is recorded as "not in hand", not as a proven
  cause. A worker re-equip (`ped_give_weapon(hash, 0, 1)` only, no `ped_ammo_set`) is queued while he is not
  holding it, at most 3 per role assignment (reset only when tracked launcher rounds go down, i.e. the launcher
  really fired) and 8 per war (never reset).
  Once the budget is spent the gunner keeps the aircraft order only for a short grace (8 s) or until two counted
  pass reads with no held value at all (counted reads at least 1.5 s apart); then the role ends through the
  failed-role path with a 120 s cooldown (also used when the third re-equip itself fails, since the budget is
  spent then) and the normal restore runs (saved rounds carried), so he never stays on a sidearm in a crew slot.
  At most 6 new
  gunners are picked per aircraft per war, and a fighter at the 8-per-war
  cap is never picked again. Vehicle busters (and any ex-gunner who still tracks a launcher outside a crew) get
  the same upkeep from one 3 s periodic pass (`launcherRoleUpkeepPass`) whatever orders they get; with no vehicle
  target in range only "nothing in hand" is acted on, so a buster holding another gun never spends budget or
  starts the grace for that. A buster without the launcher in hand gets no vehicle order (his normal foot
  order runs). New log lines (0.5.13-dev): `launcher hold: ... not in hand: episode ...`, at most every 10 s per
  fighter, with fighter id, role, seconds since the last in-hand read, how long after that read the first missed
  read came and the target distance then, the weapon-0 return code (0 tracked launcher in hand, 11 another gun or
  unarmed, 2 nothing in hand), last order kind and age, target kind and distance, tracked rounds, in-vehicle and
  in-combat flags; and a war summary `launcher hold: lost, recovered, replaced, re-equip budget spent, launcher
  rounds fired` (a drop in tracked rounds is counted as fired; a baseline that rises on a refill is not). A dry gunner goes through When Empty instead (see
  [Finite ammo](#finite-ammo)). Whether the rockets
  hit the aircraft is up to the game. A crew whose aircraft is gone or has no valid pilot is held for a 10 s grace
  before it is released, so a short gap causes no crew churn and no role ends; an aircraft that still exists but is
  no longer hostile (truce, alliance) is different: the crew is released at once (not a failure, no
  `launcherFails`), and the ex-gunners are re-tasked right away (a new target, else the hold/normal orders), so
  their old `ped_fight` on that pilot is replaced; once a truce ends crews form again. After the grace the crew is
  unassigned (logged once as `air N left the AA range` when the aircraft still exists) and re-assigned only when an
  aircraft is back inside 300 m. Released, dead and erased fighters are dropped from the crew before every re-task,
  dead gunners are replaced, roles are cleared on a switch, and the pilot is re-read from the aircraft.
  When an AA role ends on a living fighter (crew dropped, re-equip attempts exhausted, arm failed, the aircraft
  stayed lost past the grace) the launcher role is cleared and the normal current-tier loadout is queued through
  the paced arm queue (`ARM_RESTORE`): the new primary is tracked with `carry` rounds - the saved pre-launcher rifle
  count read by the old `gunHash` before the launcher replaced the tracker when that is known (`launcherSavedRounds`;
  not overwritten while he already holds a launcher, cleared when a different gun is accepted or a normal resupply
  happens), else the launcher's remaining tracked rounds, else the launcher budget. A carry of 0 (dry launcher, or a
  saved count of 0) is tracked at 0 rounds and left to When Empty, never turned into a full budget, so ending a role
  never hands out a fresh full budget. A failure - launcher arm failed, 3 failed re-equips, or 3 failed launcher
  resupplies - goes through `failLauncherRole`: the buster role is turned off (no re-arm or re-roll as a buster in
  that war, out of the buster queue), `launcherFails` is incremented (at 2 the fighter is never picked as an AA
  gunner again that war; not reset by success and not counted for a crew drop, melee strip or a holdout leaving),
  `aaRole` is cleared so the next AA pass drops him from the crew, and the normal restore runs. A non-failure end
  (crew drop, holdout leaving) of a buster who still holds the buster launcher keeps that role. Ex-gunners are not
  re-picked for 15 s. Gunners are not picked while their When Empty state is active or pending (melee bat or
  resupply in flight). `aaArmJob` counts an arm as successful only when the launcher give landed AND the
  explicit-hash tracking succeeded (finite ammo on), and its Heavy fallback tracks the gun in hand where the host
  allows it (a host `KEROSENE_LIMIT` or a failing set can still leave that fallback ped untracked, so the finite
  cap is best effort there); `air N lost` is as before (`lost (shot down)` when AA gunners were assigned and it
  was destroyed, `lost (destroyed)` otherwise, low-altitude removals separately). Only destroyed aircraft (or dead
  pilots) count as downed, not ones that fly out of range.
- **Pursue enemies** (default off, 0.2.3) fixes wars where a big zone plus cover spawning leaves factions out of
  each other's view. Once a second, per faction, a fighter that is alive, on foot, and either has its nearest
  living enemy beyond **Engage range** or has had no HP drop or nearby death for 8 s counts as idle/far.
  In **Squad** mode the faction targets the nearest non-cooling enemy faction's nearest ped and sends its idle
  members with `ped_go_to` to a standoff point engaged-range short of that ped, spread ±6 m laterally so they
  do not walk single-file; orders are re-issued every 3 s while still far, and inside the range they get
  `ped_fight` plus the selected combat preset (Cover keeps using cover once close). With Cover style about a
  quarter of the faction (at least one) stays behind as anchors to hold a cover line. In **Individual** mode each
  idle fighter chases its own nearest enemy ped the same way. The player is never pursued (fighters only chase
  war factions), allies are excluded by the existing same-camp check, and animals participate. A chase that makes
  under 3 m in 6 s counts one failure, once per 15 s burst, with a 20/45/90 s cooldown that decays after 60 s;
  while a target is cooling the next-nearest enemy is tried. Lookups are nearest-ped only — the World API has no
  ped current-target getter. Orders are capped at about 12 `ped_go_to`/`ped_fight` calls per tick per war and the
  starting faction rotates, so the tick never waits and one crowded faction does not starve the others.
- Dead fighters keep their body for 8 s, then a batched worker job despawns the corpse so its world-ped slot is
  free again (the game counts dead owned peds against the cap).
- End conditions stop the war and despawn every owned ped and car; so do Stop War, Clean up now, Effects Off
  and addon shutdown. Every one of those paths reports the same `pedwar: cleanup removed P peds, C cars,
  B blips, S sides reset` line. `Keep wanted down` calls `wanted_clear` at most once a second, only when the
  player had a zero wanted level when the war began.
- Faction blips use distinct game colours through `blip_colour` (red, green, blue, yellow, purple) when the
  call is present; otherwise they fall back to distinct blip sprites.
- Without `player_side_relation`, player role is driven by target selection as a fallback: Watching excludes
  the player, Join faction A keeps faction A off the player, Target makes everyone hunt the player. The wanted
  alliance also applies to target selection: while it is active no gang fighter chooses the player as a target.
- **Friendly fighters attacking the player (0.5.13-dev).** With World API 1.14 (`ped_targets_player`) a
  round-robin probe checks a couple of living fighters per tick (UI fiber) for every fighter who should be friendly
  under the current role and alliance (Watching, Join faction A's partners, and every partner gang in every role
  while the wanted alliance is active - `wantsPlayer` is false for them, so they are probed and corrected too;
  animals and AA gunners are skipped). On a hit the side and the side's player relation are re-applied, and with
  World API 1.15 (`ped_forget_player` when present and the player is alive: immediate clear, forget the player as
  target, clear the damage record; `ped_clear_tasks` otherwise and for the player lost/dead path) the old fight task
  is cleared and the new order (normal new target, or a
  `ped_go_to` hold order at his own position when there is none) goes out on the next tick, so the game has
  dropped the old task first. Per-fighter back-off after a correction that did not hold: 4 s, 8 s, 16 s, then 30 s,
  checked before probing so a fighter who keeps returning to the player is not probed again until it expires; only
  a clean probe after the back-off resets the step to 4 s. Busy (vehicle, AA, ammo, pending arm) and
  retaliation-window detections wait 4 s before the same fighter is probed again, so the counts stay comparable;
  hurt-by-player is counted once per fighter (the same flag, so `ped_forget_player` clearing the game's damage
  record does not recount him); the 15 s window rests on its own timer, not on the sticky flag staying 1, so it
  cannot reopen even though the flag drops back to 0 after a correction. `ped_forget_player` BAD_ARG (unsafe
  moment: in a vehicle, getting in or out, climbing, vaulting, downed, ragdolling or in the air - no height rule since host a96eb34) is never replaced by a plain clear: the probe
  retries 1 s later, up to 5 times, without counting a correction or raising the back-off step, then uses
  `ped_clear_tasks` and the normal back-off. It is never used on police, animals, busy fighters or during the
  retaliation window, and it does not touch weapons or the finite-ammo tracker. The crosshair effect of the
  one-way relation is intended but untested. This holds for unprovoked attacks; when the player shoots a friendly fighter first, the
  recommended default leaves that one fighter uncorrected for 15 s (one window only), then corrects him normally -
  no window during the wanted alliance. While a non-alliance retaliation window is open on a non-busy on-foot fighter, retargetAll, the stalemate push and pursuit skip him so he keeps fighting back, and he gets a normal order when it ends. An ammo-melee order on the player is released like any other player order; orders after a clear always go out on a later tick and those fighters are skipped by the passes until then; unsafe-moment retries are not counted as new detections and a failed target read is not a clean probe. Moving war (which needs the real player handle) is effectively newly active with ABI 1.15 player_ped. Fighters in a vehicle, AA gunners,
  empty fighters running back and fighters with a pending arm/resupply are counted, keep their side and player
  relation re-applied, and are never cleared or re-tasked; the same holds for a `ped_clear_tasks` before the hold
  order when a role change or the wanted alliance makes an ordered player invalid. The host's `ped_fight` is
  `TASK_COMBAT_PED` and `ped_go_to` is `TASK_GO_TO_COORD_ANY_MEANS`, neither clears tasks first; whether the
  clear works as intended in-game is unverified.
  - **Shootable gangs (0.5.13-dev, expected not proven).** With World API 1.15 (`player_side_relation_ex`) every
    relation write sets the friendly direction to RESPECT/COMPANION and the player's side to NEUTRAL (hostile
    roles keep HATE both ways; reset writes NEUTRAL both ways), which is expected to stop the game showing the
    blocked "do not shoot" crosshair on war peds. Not verified in-game.
  - **Player found (0.5.13-dev).** With ABI 1.15 `player_ped` the player handle is now real (the old scan of
    `peds_near` never found the player), so Target and Join faction A really order their fighters at the player
    and may be harder than before; Watching never targets the player. A dead/respawning player is noticed the
    next tick (old orders cleared for a new one); a respawn/swap re-applies relations and re-orders the fighters
    that were on the player. Each ABI 1.15 call is gated: without it the addon falls back (old scan, two-way
    relation, no task clear, no hurt probe) and logs the missing set once per war.

## Air combat (0.5.13-dev, build-validated only)

- Circle & shoot passengers keep one target each and are re-ordered only for a new/changed target (or gone / no longer an enemy),
  a closer enemy switched early (12 m, at most once per 4 s), or when NOT in combat and the staggered 4 s passed (dead/gone
  passengers skipped, failed ped_info issues no order). The circle stays 50 m radius / 40 m altitude (host minHeight 40 rule);
  no claim of flying lower/closer. The normal seat weapon is T2-capped on every arm path (passengers first try a stronger seat gun; see Seat guns below), and seated passengers stay UNCAPPED.
- Targets: enemy gangs, plan police, truce police and wanted cops (when backup is active); never allies, the
  player, bodyguards or ambient unadopted police on foot or in ground vehicles (not Fighters); unadopted ambient
  law peds whose vehicle sits well above ground during a police truce are valid aircraft targets (see Air truce below). Aircrew are not Fighters (uncapped while seated; on
  rappel the seat marker clears before the ground arm item and he is a normally capped Fighter). No API can clear a seated passenger's old order (limit).
- Air truce (0.5.13-dev, unverified in game): during a police truce, the truce scan records which unadopted
  ambient law peds are riding in a vehicle at least 20 m (up to 5000 m) above ground, and gang aircraft gunners
  treat those ambient law helicopters as enemy targets alongside tracked Fighters, using the scan's stored
  position (at most a scan interval old). The nearest such target can be picked for a passenger order, `ped_fight`
  targets its handle, the existing target validation and gunner-in-combat checks accept it, and the circle centre
  also considers it; the 10 s `air N combat` log names `ambient-aircraft` as the target kind. No new native or
  host ABI is added, and a host without `entity_height_above_ground` keeps the old Fighter-only targeting.
- A friendly AA gunner on foot who targets the player is cleared with the normal wrapper and re-ordered at his
  aircraft next tick (role ends if no valid aircraft). Launcher re-equips have a per-fighter, per-war total cap of 8
  (never reset) and 3 per role assignment (reset only when tracked launcher rounds drop, i.e. the launcher really
  fired); when the budget is spent the role is kept only for an 8 s grace or until two counted pass reads (at
  least 1.5 s apart) find nothing in hand, then it ends through the failed-role path (restore with saved rounds,
  120 s cooldown, also on a failed third re-equip), at most 6 new gunners are picked per aircraft, a fighter at
  the per-war cap is never picked as a gunner again, and busters outside an anti-air crew get their upkeep from
  the 3 s `launcherRoleUpkeepPass` with no-target mode acting only on "nothing in hand" (unverified in game).
- The wave gate (`aliveWithin`) excludes adopted truce police / wanted cops (the total cap still counts them);
  a truce with no deaths for 60 s logs a diagnostic line.
- Seat combat (ABI 1.17, `ped_vehicle_combat`, needs Kerosene header 73ee304): each aircraft passenger (not the pilot) gets vehicle combat on after side/combat style, so DoDrivebys + UseVehicle are enabled for his seat; it is turned off again when he rappels and becomes an ordinary fighter, before his first ground order (and the seated-uncapped marker is cleared first). Firing from the seat is unverified in game. A missing call or a failure is logged once per war and passengers keep plain ped_fight orders. Car, boat and moving-war crews are NOT given it (LeaveVehicles off could stop them dismounting; they show the same seated-firing symptom in principle but untested). Whether the game actually fires from a helicopter seat is unverified in game. The war summary prints living passengers of live aircraft with seat combat on at end and failed calls. Car, boat and moving-war crews show the same seated-firing symptom in principle (armed the same way without vehicle-combat attributes) but were not changed.
- Seat guns (0.5.13-dev, build-validated only, not verified in game): each aircraft passenger (never the pilot; the pilot and car, boat and moving-war crews are unchanged) first tries a stronger gun and falls back to the normal T2-capped seat gun. Order: AdB M350, then Kozlov KZ-59, then Duke 556 (aircraft only spawn at tier 3 and up). Each candidate is tried once per passenger: the game is given the gun, the held weapon is read after a 3 s settle, and if that read is not "held" the gun is re-equipped once and read again about 1 s later. "Held" keeps the gun. Only the second read, with a successful re-equip, can be "no" (refused: another gun is in hand); empty hands give no held value, which is "unknown" like anything else and never condemns a gun. A refused gun is skipped for later aircraft only after two different aircraft refused it this session (two passengers of one helicopter count once; air seats only; ground fighters are unaffected), and the skip is logged. After the list, or after 25 s from spawn, the passenger gets the normal seat gun once; late trials are dropped. Landing, rappel, death, war stop and old hosts leave no tracking behind, and passengers end untracked with the game's own ammo. Logs: one line per verdict `air N: seat S seat gun <name> (<hash>): held yes|no|unknown (read rc A then B, re-equip rc E, give rc G, track rc T)` (-1 = not taken), the skip line, and a war summary of held, refused, unknown, normal seat gun and skipped. Seat use of rifles/MGs is unverified in game. 0.5.13-dev seat gun check and seat audit (build-validated only, not verified in game; no claim that shotguns are fixed): Ped War's own handling hands a seated aircraft passenger only one of the allowed seat guns (M350, KZ-59, Duke 556 or VF5 SMG), with the VF5 tried first for any fallback or repair, and never a shotgun, launcher, sidearm or unmanaged loadout from the game's arm sets. After the gun is confirmed held or given, it is re-read about every 5 s; a missing gun gets up to three quick re-equips, then one switch to the VF5 if it was another gun, then a quiet slow re-equip every 30 s, and the passenger is never capped to finite ammo. About 2 s after spawn every seat is read again; a living passenger read outside the aircraft on two reads at least 1 s apart is despawned and removed from the crew count, while a dead passenger is left to the normal cleanup. A known wrong gun in hand cannot be removed here because the addon cannot read which gun is held, and the host's weapon-removal call only confirms the requested gun is gone but may take another weapon of the same carry class along the way; that needs a host change.
- Air approach (0.5.13-dev, build-validated only, not verified in game): aircraft use their real spawn point until the first position read (an aircraft still in approach mode with no position read after 10 s gets the circle task once, logged once, instead of waiting), and **Land & rappel** only starts approaching, issues LAND and drops on fresh reads (below 15 m within 25 m of the anchor; a blocked anchor still falls back to **Circle & shoot** with nobody dropped). Landing limits scale with distance, height and speed, extend while altitude really falls and are capped (worst case 100 s per attempt). The circle centre is clamped near the live zone centre (zone radius plus 50 m, or the zone centre with no enemy), and a circling aircraft beyond zone radius plus 150 m horizontally for 18 s leaves through the normal leave path and frees its slot. **Air stay (0.5.13-dev, build-validated only, not verified in game):** the drift leave is measured horizontally only, and the timer is held while a living passenger gunner is in combat with a target within 300 m and the aircraft is within the drift bound plus 300 m horizontally (500 m at a 50 m zone). The leave line and telemetry log horizontal distance and altitude separately. The valkyrie keeps its pilot and two gunners; the host now retries a passenger who did not take his seat in another free seat on air crews only (host change), and an older host keeps the seat audit behaviour.

## Manhunt (0.5.13-dev, build-validated only, not verified in game)

Saved toggle **Manhunt** on the Police page (default off; off = the old behaviour, no extra orders or logs). On:

- **Police truce**: partner gang fighters, truce police and law plan fighters actively hunt their enemies through `areEnemiesEx` (truce police,
  law war factions, and holdouts where the truce rules already make them hostile) plus the unadopted ambient law
  handles the 1 Hz truce scan already found with their positions (the chosen ambient target is validated with one `ped_info`, no extra scan; wanted cops stay with the wanted backup pass outside a truce and are hunted here as law targets while a police truce runs, since backup orders are suspended then). Gangs still do not fight each
  other and no relation or holdout rule changes; truce police and law fighters hunt back.
- **Ally assist**: the 1 Hz law scan widens to 150 m; allies hunt hostile law, and the no-law end waits 45 s (search
  time) instead of 8 s. The 180 s timeout and the player-left/drove-off ends stay. A police truce still ends an ally
  encounter at once (unchanged).
- **Movement**: with hysteresis, a hunter enters the fight at 35 m and goes back to running beyond 55 m; far from the target he runs (`ped_go_to` 4 m/s), re-issued after 5 s, or once the target moved 8 m
  (at most every 1.5 s); the `ped_fight` order is issued once on entering combat and only re-issued when the fighter is not in combat for 8 s (then he closes in to 12 m first). A hunter stuck (7 s without closing 3 m and without own movement over 3 m or target movement) fights
  from where he is for 8 s, then takes another target if one is known, or the same one again. A fighter standing still for 15 s away from his
  target also closes in. Hunters are spread with at most `max(4, ceil(hunters / targets))` per target, counted per side;
  when every target is full he joins the nearest one. Only with no known target do they search, in small groups: first
  near that side's last known enemy position, then different points inside the truce area (or within 130 m of the player
  for allies). A search point is kept until reached (6 m), stuck or 25 s. Never the player, bodyguards, allies or neutral
  civilians; unarmed fighters, fighters with a launcher, AA gunners, empty/walking-back fighters, pending arm/resupply, open retaliation windows, pending
  re-issues, vehicle crews, animals and seated aircrew are left alone by their existing systems. Factions that are after the player (Target role, hostile factions in
  Join faction A) keep attacking the player and do not hunt while his position is known.
- **Limits / cost**: work is sliced (at most 2 war hunters + 1 ally hunter per tick, round robin, one O(n) claim scan
  per tick while serving). Toggle off, truce end, war stop, ally end and shutdown clear hunt state and normal orders
  resume immediately.
- **Idle in combat (0.5.13-dev, build-validated only, not verified in game)**: a Manhunt hunter (or ally) can hold
  `IN_COMBAT` (`IS_PED_IN_COMBAT(ped, 0)`) and stand idle, e.g. target on another floor. A mode 1 hunter who moves
  <= 3 m over a window while `IN_COMBAT` is set and shows no fighting evidence is flagged idle: he closes in once on
  the target (another floor: the target's real position via stairs, 20 s cap; same floor: 12 m point when farther,
  5 m short when closer - never farther than now, 10 s cap), then takes another reachable target, preferring a
  similar height. Evidence: tracked rounds falling via `ped_ammo_get` while the tracked gun is in hand
  (`ped_ammo_get(ped, 0)`, 8 s window) resets the window; target health falling and target moved > 5 m are weak
  (2 resets per window); other guns or no tracking give a 12 s window and weak evidence only, so such a ped can
  still be re-tasked. No shooting flag or line-of-sight call exists. Limits: 1 close-in per target, 4 actions per
  ped per hunt 12 s apart then a 50 s slow retry, samples every 2 s per suspect in the existing hunter slice only,
  existing exclusions and truce unchanged, state reset at war start/stop, truce clear, toggle off, ally call end and
  target change. Cumulative counters are per war (cleared at war start, like the order counters), so a truce end or
  ally end never wipes them; the war summary counts the whole war and an ally summary its own ally call. Log:
  `idle-in-combat F flagged, detected D (other-floor U), close-ins C, target switches W` in the 10 s line and the
  war/ally summaries; `detected` counts flag episodes, not distinct peds (a ped flagged again after a close-in or
  switch counts again). Not verified in game.
- **Logs**: `manhunt: on (war truce hunters on/off, ally hunters on/off)`, `manhunt: off; hunt orders cleared`, every 10 s `manhunt: moving M, fighting F, searching S, stuck so far K, hunters H, targets T,
  avg dist D m, orders N, idle-in-combat F flagged, detected D (other-floor U), close-ins C, target switches W`, and a summary line on war stop and ally end.
  The war summary's deaths count every side while a truce hunt ran, not only police.
- **New arrivals (0.5.13-dev, unverified in game)**: with a police truce and Manhunt on, a police arrival in the truce area gets a first hunter immediately when one can be spared, and can now also take one of two hunters from an effective fight (the old target keeps one) or turn a lone nearby mover. Further hunters come from a free fighter, a nearby mover or an effective fight with three or more hunters, within 50 m and at least 10 m nearer than the fighter's own target; the fresh window is 20 s, a zero-hunter arrival is re-served after 3 s doubling to a 60 s cap and its fresh window is reopened, and the pass can make 4 pulls per call with a 4 s hold and 0.75 s failed retry. A moving hunter also switches to an officer at least 15 m nearer after a 5 s hold, and war totals plus the rate-limited batch line still report first-hunter moves, extras and re-serves separately.
- **Slow spawn models (0.5.13-dev, unverified in game)**: a model that times out or fails to spawn rests for a growing time instead of being dropped for the session (only a model the host rejects as invalid is still excluded), and one success clears it. Waves skip a gang whose models are all resting and give the turn to the other side, and a gang that cannot deploy is retried for a while and named once. Long truces now track every arrival instead of losing count past the first ones. Deployment retries re-check live ped and Max-alive room before taking and per batch, so a wave plus a retry cannot exceed Max alive, and one job spends at most about 13 s probing (one slow model); a wiped-out side that has fielded fighters no longer keeps the war open for its pending peds. A gang whose gendered crew models are all resting skips car, aircraft, transport and moving spawns until a later wave instead of using another gender's look, and retired arrival handles expire after 15 s.

## Truce ceasefire (0.5.13-dev, unverified in game)

A truce start clears old fights of on-foot gang fighters and hands each to Manhunt, a police target or a hold order. During the truce a fighter is cleared again when a living rival gang fighter is within 30 m and the nearest live police officer (3D) is at least 8 m farther away than that rival, unless his own live hunt target is on the same floor and within 5 m of the rival's distance; the detector also spares a fighter already on an indoor exit move, any active hunter (hunt modes 1-3) while the wanted alliance is on, and outside the wanted window any live Manhunt order (a mode 2 mover at any distance, or a mode 1 fighter whose live target is on the same floor within 55 m). The old 25 m police-free zone, blanket 55 m police shield and general own-target shield remain gone, the order gate still refuses new rival-gang fight orders, a corrected fighter stays quiet for 2 s, accidental crossfire and return fire cannot be prevented, and totals still log cleared, corrected and refused with an estimated death split near police.

**Other addons' law-model peds (0.5.13-dev, unverified in game).** When `ped_adopt` refuses a law-style ped as another addon's (for example a bodyguard, which the Security model table labels as law), the handle is remembered for 5 minutes and filtered from truce police, wanted backup and recruit scans, ambient police counts and Manhunt targets, so one rejected guard cannot stall a truce or be hunted as an officer.

## Indoor hunt exits (0.5.13-dev, unverified in game)

On a host whose World API has `ped_indoors` (fork ABI 1.21), a gang fighter inside a building whose target is outside walks to that target's real position instead of getting a fight task, so the exit uses normal door and stair pathing. This applies to law targets only (truce cops, wanted cops, law-type factions and ambient law peds from Manhunt; never rival gang fighters, holdouts, animals, the partner or the player), and the target is checked before any indoor probe. While he is inside and the target is outside he gets no fight, search, stuck or close-in order; indoor reads are cached for 1.5 s per handle and war and capped at 80 host probes per tick, with the target checked first. If the host or the budget gives no answer, a fighter already walking out keeps his exit move and has it refreshed, while one with no exit in progress keeps the previous behaviour for that pass; an older host without `ped_indoors` always keeps the previous behaviour.

## Ally assist (player-defence standoff, 0.5.13-dev, off by default, build-validated only)

Everything here is inert until **Ally assist** is switched on (Addons > Ped War > Ally assist). The pass runs from the addon's outer tick, so it works standalone with no war running and during a war. It is a small
standalone encounter (not a Role and not a fourth war faction): when ambient law enforcement surrounds you in a
standoff/pre-engagement position - with any wanted level or none - you call local NPCs who fight that law
enforcement. The aim is assistance for the player character, not a police faction.

- **Trigger**: menu action **Call local allies** / **Stop ally assist** on the Ally assist page, or the rebindable
  hotkey registered as *Call local allies* (default **F9**, Settings > Hotkeys > Addon Hotkeys; pressing it while
  an encounter runs stops it). Optional **Auto-offer** (off by default) shows a corner note when the heuristic
  holds; it never spawns on its own. One encounter at a time; after it ends there is a 30 s cooldown. A call is
  refused (noted/logged) while a police truce runs, while a wanted backup episode is handling the police, while
  moving war is rolling, or when the addon is not live.
- **Auto-offer heuristic** (no interior or aiming signal exists in the device API): `peds_near_wide` scan every 10 s, repeated 4 s after a match
  (fallback `peds_near`) within 70 m of the player for ambient law peds (`isLawPed`: COP/LAW/SWAT/Military/
  Security, never ours, never PLAYER/BODYGUARD). Offer when at least 3 are found, they occupy at least 3 of 4
  quadrants, mean distance 8-60 m, none closer than 4 m, and at most a quarter of the first 6 checked already
  report `ped_targets_player` (pre-engagement); still true in the scan 4 s later. A passing convoy is unlikely
  to cover 3 quadrants steadily; this is still a heuristic (see Limits).
- **Allies**: 3 / 5 / 7 / 10 / 15 / 20 (default 5; the 10/15/20 options are unverified in game) from the plan's gang model pools (first non-law plan; `buildPlans()` runs
  first when no war has built them). Staged 1+1+1 / 2+2+1 / 2+2+3 / 2+2+2+2+2 / 3+3+3+2+2+2 / 3+3+3+3+2+2+2+2 (first
  group at once, then one group of at most 3 every 1.5 s, so the last group lands at 3.0 / 3.0 / 3.0 / 6.0 / 7.5 / 10.5 s
  before worker job time; 20 allies is never one large burst), spawned at 16 m from the player on
  the side away from the law centroid (lateral +-5 m) through the existing placement spawn, arm queue, combat
  preset, accuracy, blip and finite-ammo path; no launchers in this first version. Finite ammo follows the
  war's snapshot during a war, or the Finite Ammo setting as an ally snapshot standalone (no When Empty pass
  standalone: a dry stand-alone ally simply keeps fighting). Allies never get the When Empty pass or resupply
  (their bookkeeping faction is the police pseudo-faction, outside the plan factions); in a war with Finite Ammo on
  they hold their round count and stay at zero when dry. Before every stage the spawn uses the shared room formula
  `spawnRoom(cap)` (cap minus owned, pending, cleanup, pending crews, reservists, truce/wanted reserves) minus peds
  already asked of in-flight ally jobs; the stage count is clamped to that room, a stage with no room is skipped, and
  the shortfall (room or host LIMIT) is added to `short` in the end summary. During a war the cap used is the war's
  effective cap (the smaller of Max total peds and Kerosene's Max World Peds, default 40 / 48), so war plus 20 allies
  never exceed it; the truce and wanted-cop reserves are subtracted from the same room, so allies cannot take their
  slots. If the room is smaller than the chosen number, what fits spawns, a corner note says so once per encounter
  ("Ped War: room for only A of B allies this stage (ped cap C); spawning what fits.") and the log warns once; a stage
  with no room posts no job and leaves no reservation. Blips: the host cap is 64 per addon and 40 war peds + 20 allies
  is 60, so the default fits; vehicle and aircraft blips (faction-colour cars, crewed aircraft, transport) draw from
  the same 64, and with Max total peds raised far above 44 a missing blip (ped, vehicle or aircraft) is skipped while
  its owner still spawns.
  Large calls (10/15/20) trim the Info breadcrumbs to the before-spawn and before-arming lines per ally plus one
  adoption summary per batch (armed/melee/unarmed counts), because 5 lines x 20 allies would exceed the default 40
  log lines per 10 s (about 50 lines for a full 20 call).
- **Own side**: `pedwar_ally` created lazily with `side_create`; player relation `KEROSENE_REL_COMPANION` with the
  player's direction NEUTRAL through `player_side_relation_ex` when present (fallback `player_side_relation`, two
  way); `HATE` to the police pseudo side and every law war-faction side, NEUTRAL to gangs, locals and holdouts.
  Reset to NEUTRAL on encounter end and addon shutdown (the side itself is kept: the addon API has no side-remove
  call; the handle is reused on the next call in the session). Allied fighters are flagged `allyAssist` and kept
  out of every war fighter loop, so gang fighters never target them and they never receive war orders, counts or
  rewards: alive/total/aliveWithin/totalHp/telemetry, faction centroid and enemy centroid, nearest-enemy queries,
  chooseTarget, target resolution, health/status counts, animal target lookup, vehicle target collection,
  relocate/catch-up, stalemate push and pursuit, escalation upgrades, AA gunners, wanted backup/buster loops,
  truce/wanted counts, recruit release paths; their deaths are not counted as war deaths. Ambient law peds are
  never adopted or owned.
- **Targeting**: 1 Hz scan of ambient law peds within 70 m of the player (same filter) and a direct
  `ped_fight(ped, targetPed)` onto the nearest one every 3 s (the host task needs only a live taskable target).
  Targets are only ambient law peds: never the player, allies or civilians, never wanted-backup cops. If the
  player is wanted the law's own AI may also fight the player; the addon only controls its allies.
- **End**: no law target for 8 s, player lost, player > 90 m from the call point or in a vehicle for 3 s (drove
  off), 180 s timeout, manual stop (menu/hotkey), Stop War / Clean up now, a police truce starting, a wanted
  backup episode starting, or the feature being switched off. Clean up removes ally blips, untracks finite ammo
  and despawns the allies in one worker job (direct fallback if the job cannot be queued), resets the ally side
  relations and logs `ally assist: ended (...)`. Summary counters: calls, spawned, short, law seen, engaged.
  With a host returning `KEROSENE_NOT_FOUND` (no safe spawn point), the model is not blacklisted: the allies
  already spawned are kept and the shortfall is logged once. One NOT_FOUND no longer ends the call by itself: the
  remaining planned stages still run and the peds missing from that stage (all of them when none has spawned yet)
  are queued as bounded retry stages at the same 1.5 s cadence, groups of at most 3, at most two retry stages per
  encounter (`kAllyRetryStages`). The call ends with the note "Ped War: no safe place to spawn allies here. Move
  outside or to open ground and try again.", reason "no safe spawn point" and no 30 s cooldown only once every
  planned and retry stage is used up with zero allies spawned; when a stage of the same call also hit the ped cap
  (`g_allyRoomWarned`), the room note is shown instead of "Move outside". A retry result that still fails is counted as short
  once, so 5 spawned of 20 is not silently the end of the call, and a call that never got anyone in still ends
  clean after at most its planned stages plus two retries (fits the 180 s timeout). A host that returns
  `KEROSENE_NOT_ACTIVE` is not a model problem: `spawnOne` returns it without blacklisting, war deploy, animal
  and wave jobs stop quietly, and an ally batch in flight is dropped, its fighters despawned and its in-flight
  count returned. `KEROSENE_ERROR` is handled as before (model retry / blacklist).
  Older hosts never return it: their spawn paths are as before, while ally spawns still emit the Info breadcrumbs
  and read `ped_info` before arming. Initial deployment tries the factions round-robin, one attempt per turn in
  each 3-ped job, so a blocked anchor on one side cannot spend the whole batch while the other side waits; when a
  faction's spawn query answers no-safe it moves to its next alternative anchor (2 per faction, on its own side)
  after 2 consecutive answers and only after 6 consecutive no-safe answers (all three anchors tried) skips that
  faction's (or the remaining animals') peds for this deployment, still trying other factions. If nothing could be
  deployed it stops the war with "Ped War: no safe place to spawn peds here." When a side finishes deployment with
  fewer than half its planned peds, the log warns `spawn: deployed short: ...` and one corner note says
  "Ped War: side deployed short: <faction> deployed A of B (no safe spawn)." (the worker queues
  the text with its war epoch; the next war tick shows it only while that war is still current, and queued notes
  are cleared at war start; a deployment cut short by `KEROSENE_LIMIT` sends no note). Reinforcement waves try the
  three anchors (one no-safe answer per anchor switch), stop after 3 consecutive no-safe answers, skip that
  faction's anchor for 90 s so other factions get waves, and log the shortfall; a wave that already spawned peds
  and only had its last attempt answered no-safe (no alternative anchor left) ends with an info line and does not
  cool the anchor. Wave selection still picks the faction with the fewest fighters alive as soon as Max alive and
  the ped cap leave room; waves never exceed Max alive, Max total, the ped cap or reserves. Relocation respawns use
  the same alternative anchors and log how many reclaimed fighters were lost (not restored) when they fail. Last
  standing waits until no deployment/wave/relocate reserve is in flight and says when the other side could not be
  deployed.
- **Logs**: `ally assist: called ...` (with the stage plan, e.g. `stages 3+3+3+3+2+2+2+2, every 1.5 s`), `ally: active ...` every 5 s while running, `ally: offer ...`,
  `ally assist: ended (...)`; per-ally breadcrumbs `ally spawn: gen G idx I: ...` (spawn call, result and actual
  position with height difference from the player, arm verdict/gun hash, adoption) are Info lines on the ally path
  only. Large calls (10/15/20) keep the before-spawn and before-arming lines per ally (the arming line carries the
  position and spawn rc), drop the separate ok / armed-verdict / per-ally adopted lines and log one adoption summary
  per batch (`adopted N (idx A-B), configured C/N, gun G, melee M, unarmed U`) plus a line when a partial NOT_FOUND
  is retried; telemetry is unchanged when the feature is off.

- **Standalone and clocks**: with no war running the pass polls allies every 0.5 s and runs corpse cleanup itself, and the ally encounter uses its own monotonic clock (not `g_elapsed`, which a war start resets). A war start ends an active encounter first (Stop War too, before its idle early return). Auto-offer refreshes the player handle standalone. An encounter also ends when every stage finished, nothing is in flight and no ally is alive (clear note if nothing could spawn). Ally blips use the companion/teal style. In-flight ally peds count against `spawnRoom` for every spawn.

- **War isolation and limits**: allies are flagged `allyAssist` and kept out of every war fighter loop (alive/total/
  HP/telemetry counts, centroids, enemy queries, chooseTarget/target resolution, vehicle target collection,
  catch-up/relocate, push/pursuit, escalation upgrades, AA picker, wanted backup/buster loops, recruit/truce
  release paths, war deaths), so gang fighters never target them and they get no war orders. They never get When
  Empty or resupply; in a war with Finite Ammo on they hold their round count. Every spawn stage uses the shared
  `spawnRoom(cap)` formula minus in-flight ally peds, clamps to the room, skips empty stages and counts the
  shortfall as `short`. Spawn jobs are generation-stamped: results arriving after the encounter ended or shutdown
  are despawned on the worker and never queued; queued results are despawned at shutdown. The ally side is kept for
  the session (no side-remove API), relations reset to NEUTRAL.
- **Keep allies in the search circle (ABI 1.18 `heat_area_get`, off by default)**: on the Ally assist page. The addon *tries* to keep allies inside the circle; the host does not strictly keep spawns within max_radius, so the circle placement is best effort and inside/outside counts (in the log and summary) say what actually happened. When you are inside the police search circle (the circle the minimap draws; the host reads it as a hypothesis from heat records, unverified in game), each spawn stage reads `heat_area_get` fresh (KEROSENE_OK with `player_inside` plus the addon's own 2D check) and tries to place the stage anchor inside: the normal away-from-police point if it fits (kept); otherwise a bearing rotated around you at about 16 m that fits, preferring the point farthest from the law centroid (rotated); otherwise a shortened distance down to 6 m (shortened); otherwise normal spawning and a log line (fell back, e.g. circle too small for the spawn spread). The rotate/shorten search also skips candidates within 8 m of any current law target when a fitting clear point exists; if none is clear it uses the farthest-from-centroid choice anyway and the log says "no fitting point clear of law within 8 m; used the farthest from the law centroid". Affected by this option only when the toggle is on; placement with the toggle off is unchanged. Fit reserves the full spawn spread: 3-8 m placement jitter + 5 m spawn ring + 5 m margin = 18 m from the circle edge. Z is always the player's, never the area's. Stage log: `ally: spawn stage N circle: centre X,Y radius R m, player D m from centre, kept|rotated|shortened|normal spawn - reason`. After spawning each ally's actual position is compared with the circle (counts only; strays are never moved or despawned - the option governs spawning only, allies may leave the circle while fighting); the encounter summary adds `search-circle spawns inside N, outside M`. No circle / NOT_FOUND / LOOKING / UNSUPPORTED / error / outside / old host = exactly the old placement. While the toggle is on and Ally assist is enabled, `heat_area_get` is called about every 2 s only when wanted/score/heat is positive or an encounter is active (warms the look before the first stage); nothing when the toggle is off.

### Limits (unverified in game)

- Large ally calls (10 / 15 / 20) are unverified in game. They share the ped cap with a war and draw from the same
  per-addon owned-ped limit (Kerosene Max World Peds, default 48; Max total peds default 40, both configurable up to
  512) through `spawnRoom`, so 20 allies need at least 20 free slots against that cap and war reserves; the default
  cap of 40 fits 20 allies standalone and fits them beside a war only as far as the war leaves room. The host blip
  limit is 64 per addon (40 + 20 = 60 at the default), and vehicle and aircraft blips come out of the same 64, so
  above 44 war peds an ally, car or aircraft can spawn without a blip. The
  trimmed breadcrumbs still write two lines per ally, so a full 20 call is about 50 log lines in 10 s (fits the
  default 40 per 10 s only partly; raise addon_log_lines or expect some summary lines to be cut).
- The API exposes no interior/outdoor, aiming or weapon-drawn signal: "surrounded" is inferred from distance,
  ring coverage and `ped_targets_player` only; an indoor or rooftop standoff is seen the same as an outdoor ring,
  and false offers or misses are possible.
- Whether the game's law AI reacts to (fights back against) non-law NPCs spawned by an addon is unverified; the
  addon does not adopt the officers.
- Spawn placement near the player inside interiors, the 5 ms tick cost of the 1 Hz wide scan plus 3 s retarget,
  the F9 default binding and the corner note are unverified in game.
## Vehicle waves

Car waves (default **off**) send a small crewed car toward the fighting on their own timer, independent of the
foot waves. A worker job finds a road node 60-150 m from the zone centre toward the reinforced faction's anchor
(0.5.3): the spawn centre is the zone centre plus the sector direction times `clamp(anchor distance, 75, 105)` m,
with a 0-45 m road ring around it, and a node outside the 60-150 m band is rejected. If the faction's own sector
has no free node the search tries the two
neighbouring sectors, then wider angles, then any direction, and accepts the first valid node. Only one road
query runs per game tick across all car jobs, so the spawn budget is never exhausted by a burst. Each car uses
its own placement seed, and chosen nodes are reserved so two cars in a wave stay at least 8 m apart. The crew is
spawned with `spawn_vehicle_crew` on the node heading.

Each car has a small state machine:

- **Settle** — `vehicle_prepare`, then wait 3 s. The first drive order is issued only once `vehicle_info` shows
  a live driver seated, so a crew that is still climbing in is never left stalled.
- **Drive** — the first target is a `road_node_toward(car, faction anchor, 40, 80)` node; further staging points
  also head toward the faction anchor, and the car stops and unloads at the anchor rather than the zone centre,
  with `vehicle_drive_to_ex` at 18 m/s, stop range 6 m.
  A 1 s watch reads `vehicle_info`: below 1 m/s for 3 s re-issues the drive normal → rush → avoid, then
  wanders for 5 s and retries. A car with no live driver 3 s after spawn (driver died right after spawn)
  logs the living crew count and unloads them to walk — the World API has no seat/driver-set call. The
  car gives up when 60 s of driving brought it less than 10 m closer (checked every 20 s): it unloads
  only within 60 m of the goal, otherwise it drives straight at the goal for one more 30 s window and
  then unloads. Stage orders stay at least 2 s apart.
- **Unload** — `vehicle_unload`; 2 s later the surviving crew become ordinary fighters (same side, combat
  style, accuracy, weapon set, retarget and world-ped cap as everyone else).
- **Empty** — the car stays as cover until the war ends. If the empty cars would exceed **Max cars alive**,
  the oldest empty one is despawned. A car whose vehicle disappears or whose driver dies is unloaded and
  converted immediately.

Cars are limited to `min(Max cars alive, 12)` at once and their crew is budgeted against the same
`min(Max total, worldPedLimit())` ped cap as the fighters; a wave that would not fit is skipped and logged. A
`KEROSENE_LIMIT` stops car waves for the rest of the war (one warning). When **Police cars** is on, the first
car of a wave is a police car with law crew only when that wave reinforces a law faction; it reinforces the war's
single police faction when there is one, and otherwise joins a dedicated police side that hates every faction.
Gang factions always use gang cars, never police cruisers. With **Faction blips** on, a car gets the same sprite
and colour as its faction.

## Transport reinforcements

**Transport** (0.4.0, all toggles default **off**, needs the transport World API) plugs a non-car transport into
the car-wave scheduler. On every vehicle wave the addon first asks the transport picker what to send; the pick
replaces one car of that wave, so a wave can be transport-only when **Car waves** is off. Every option is
feature-detected with `KEROSENE_API_HAS`; a toggle whose API is missing is shown as an info row reading
`Needs newer Kerosene`, and the picker never chooses that option.

The picker looks at the world around the zone centre and caches `places_near` results per war (airports within
600 m, stations within 300 m, marinas within 400 m). The cache is refreshed when the zone moves more than 100 m.
**Auto** takes the most terrain-appropriate option with a 50% chance and a car otherwise, **Cars only** always
sends a car, and **Mixed** rotates through the available options.

- **Boat** — `find_water_spawn` must find water 80-250 m from the zone and `find_shore` a land point within 120 m
  of the zone. `spawn_boat_crew` creates the boat on the water surface; `boat_drive_to(beach=1)` runs it at the
  shore point. It anchors and unloads when it is within 10 m of the target or has been below 1 m/s for 4 s
  (`boat_anchor`, `vehicle_unload`); the crew then walks to the land point and fights. After 50 s it unloads where
  it is if that spot is within 60 m of land, otherwise it is despawned.
- **Parachute drop** — available at tier 3 (or with escalation off). A plane flies to the faction anchor; the drop
  triggers when the plane is within 80 m horizontally of the goal regardless of altitude, or after 20 s if it is
  within 250 m of the zone (hard cap 45 s). Each crew member jumps 0.7 s apart with `ped_parachute`, and
  `ped_parachute_state` is watched until landing (state 3). Landed crew become fighters; crew that die in the
  drop are counted as fall deaths.
- **Plane landing** — an airport within 600 m and tier 4 (or escalation off). The plane spawns 700 m out at 150 m
  and gets `KEROSENE_AIR_LAND_RUNWAY` to the airport point. It unloads when speed < 2 m/s and height above ground
  < 3 m. After 60 s it gives up: if the API supports paradrops and it is high enough, the crew jumps instead;
  otherwise the plane is despawned.
- **Train** (experimental, crash risk) — only with the toggle on, a station within 300 m and the train API.
  `spawn_train_crew` is called with flags `1` (explicit confirm). The run stops with `train_speed 0` within 150 m
  of the station or after 30 s and unloads; it gives up after 45 s.
- **Default** — a car, exactly as before.

Models come from `models_default.inc` keys:

- Boats: law `lurepredator` (explicit key `0x4788466D317AC90C`), gangs `squalo`, `speeder700gt`, `dinghy`,
  locals `dinghy`, `seashark`.
- Planes: `dodo`, plus the four-seat or larger entries in `vehicles.txt` Planes (`shamal`, `nimbus`); the plane
  model rotates per run.
- Trains: `metrotrain2` and `freight`, alternating.

Transport counts against the vehicle cap and its crew against the ped cap; at most one non-car transport of each
type is active at a time. Every stop path (war stop, restart, **Clean up now**, shutdown, cancelled job) despawns
the vehicle and any crew that was never converted.

Telemetry per war, all through `api->log`:

- `pedwar: transport pick <type> for faction f (reason ...)`
- `pedwar: transport N (<type>, <model>, faction f, crew n) spawned d m from the zone`
- state lines every 5 s while driving, and arrival/unload lines (`arrived at shore`, `over the drop zone`,
  `touched down and stopped`, `stopping at the station`, `unloaded k/n at the fight`)
- the summary adds one line per type used: `transport <type>: sent a, arrived b, unloaded c, gave up d, fall
  deaths e`.

## Escalation

**Escalation** (default **off**) raises the war's equipment on a timer. The tier is
`min(Max tier, Start tier + floor(elapsed / step))`, where step is **Step every** minutes, so the war opens at
**Start tier** and climbs one tier per step until it reaches **Max tier**. **Start tier** can be 0-4, capped by
**Max tier**, so a war can open at tier 3 or 4. Each change logs
`pedwar: escalation tier N (weapons X, vehicles Y)` and notifies once.

Weapons are given with `ped_give_weapon` on the worker fiber (32-bit joaat hashes). Each fighter gets a T0
sidearm plus a primary from its tier:

- **T0 sidearm** (first usable hash): `0x7F0243FE` Pistol (Story Version), else `0x5875B5DC` Klose K17
- **T1** (first usable hash): `0x9B877501` Vom Feuer VF5 SMG, else `0x2E40179C` Girardi AZ1200 shotgun
- **T2** (first usable hash): `0xA13BCF8E` Assault Rifle (Story Version), `0x298D4E30` Duke 556, then
  `0x88996B66` and `0xD25BA34B` (kept as fallbacks; neither has an entry in the item catalogue)
- **T3** (first usable hash): `0x5DD5E66D` Kozlov KZ-59, then `0xD1882243` AdB M350 LMG, then
  `0xF6F083A9` Fairview FF-50, then `0xACBF3E81` Hillinger M306 (so in practice the KZ-59, and the M350 only
  when the KZ-59 is blacklisted)
- **T4** weighted random mix from `kT4Guns` (see below)

**T4 primary mix and Launcher frequency (0.5.13-dev, build-validated only, not verified in game).** From escalation
tier 4 an ordinary fighter draws one primary at random, and the saved **Launcher frequency** row on the Escalation
page sets the launcher's exact share of that draw: Low 10 %, Normal 20 % (default) or High 30 %; the ordinary guns
keep their 40:15:20:10:5 proportions, so assault rifles get 55 / 48.9 / 42.8 %, LMGs 20 / 17.8 / 15.6 %,
marksman and sniper rifles 15 / 13.3 / 11.7 % and launchers 10 / 20 / 30 %, and High means more explosions in game.
The setting is saved, clamped on load (a save without this setting loads Normal, 20 %) and applies to later draws without a restart, and
police and allied factions use the same tier-4 draw and the same setting. A resupply of an ordinary gun holder may
draw a launcher only while that faction's other living launcher carriers plus queued resupplies stay below the
larger of 1 or its percentage of living fighters; for a carrier who is resupplying he does not count himself, and
repairs and restores never pick a launcher. During a police truce anti-air crews may also target a rival partner
gang's aircraft, while same-camp gangs, player-allied factions and the player's own aircraft stay excluded and
ground relations, other orders and the truce itself are unchanged. The war summary adds the configured share,
launchers landed by spawn, upgrade and resupply, resupply refusals at the limit, launchers replaced by a repair
and anti-air assignments made during a truce.

Police skew to rifles at T1-2 and gangs to SMGs/shotguns. If the running Kerosene has no `ped_give_weapon`,
arming falls back to `ped_arm_set`: T0-1 Basic, T2 medium, T3-4 Heavy. **Upgrade existing fighters** re-arms the
living on each tier change through batched worker jobs (at most three upgrade items per job, at most one of them
an old-gun removal on a host with `ped_remove_weapon_wait`, upgrade batches 0.5 s apart)
and logs how many were queued.

With Finite Ammo on (0.5.13-dev, build-validated only, not verified in game) a tier rise gives each living
ordinary fighter the new tier's loadout through the normal give path, with a fresh finite budget tracked on the
NEW primary's hash. **Landed** means the primary give answered OK (not sidearm-only), the budget set answered OK
and `ped_ammo_get(newHash)` reads OK; that is what `upgrades N` counts (once per fighter per tier change, kept as
`f.gunHash` for later polls, repair, resupply and When Empty). **In hand** is separate: `ped_ammo_get(0)` reading
the tracked new gun. The immediate weapon-0 read is not treated as failure evidence - if it does not show the gun
yet, the upgrade stays landed and one bounded delayed check (`ARM_EQUIP_CHECK`, about 1 s later) re-equips newHash
once with an ammo-0 give (no second budget, no loadout give, no loop) and logs whether it was confirmed in hand;
the budgeted no-weapon repair is held off during that window. If the give or the tracking failed, the old gun
is given back (an ammo-0 give, which answers OK only once the ped has it) and keeps its tracking at exactly its
remaining rounds (counted as `kept`); a failed give never leaves a fighter on a fresh budget. If the old gun
cannot be given back either, nothing is tracked for it: the existing carry-over no-weapon repair gives the current
tier loadout capped at the old rounds and never a launcher, with the bat as the last resort; if even that leaves
nothing in hand the fighter is reported unarmed and the budgeted repair picks him up. Same-hash tiers (e.g. T3 to
T4 both `0x5DD5E66D`) are a fresh budget on the same gun. Not upgraded: anti-air and vehicle-buster launcher roles (`aaRole`, `buster`, a tracked launcher hash),
seated aircrew, fighters in a melee or When Empty state (mode chosen, bat given or
pending, melee fallback, marked unarmed, or walking back), animals, truce police and wanted cops, and allies. A
fighter whose old gun is dry or no longer tracked when the job arrives is dropped without a give. Upgrade items
still in flight for a fighter are not queued twice on a later rise: the in-flight item gives the tier current at
processing time, and stale-war results are dropped. Every worker exit that does not post a result releases the in-flight mark.

Old gun removal (0.5.13-dev, host addon API ABI 1.19, build-validated only, not verified in game): on a host with
`ped_remove_weapon_wait` the upgrade removes the old gun BEFORE the new tier give, because the game's class remove
would otherwise also take a new gun of the same carry class; a sidearm of another class stays. The host call takes
the first body-carried weapon of the class (which may be another weapon of the class), loops like core's `clearKind`
(bounded: at most 270 frames, about 4.5 s) and answers OK only when the old hash is read back gone; the planned
primary is picked first so the same-hash draw removes nothing. Any other answer (the class is not limited or
unknown, the old gun was not found, removal not confirmed, or a host without the field) still runs the give
exactly as before. **Old hosts (no `ped_remove_weapon_wait`, ABI 1.18 and older):** nothing is removed, as in the
previous build: after a landed upgrade to a different hash the old gun stays in the inventory untracked (Kerosene
tracks one entry per ped and the new hash replaces it), and the game AI selecting it again could bypass the round
cap - unverified and unresolved. On a new host the removal itself is unverified in game (whether the game's NPC
removal behaves for every ped, and a stored copy would not be taken at all). Pass 2 of a worker job takes restore
items first and then upgrades, with at most one old-gun-removal-capable upgrade per job, so spawning and arming jobs
get a turn between removals. After the removal wait one `ped_info` read is made: gone (`KEROSENE_BAD_HANDLE`) or read
as dead drops the upgrade without a give, as do a stopped or cancelled war and a stale war epoch; any other read
failure does not drop it while the war is current. An upgrade whose old gun reads 0 rounds left after the wait (or
after an unconfirmed removal) never drops him gunless and never uses STRIP at 0: it untracks the ped first (which
also neutralises a strip job already queued for the old gun), tracks the old hash at 0 with FINITE only, gives the
old gun back equipped as that dry tracked gun (When Empty then owns him; a late equip that is not yet readable
changes nothing and the next check reads the tracked dry gun), and if the re-give fails untracks it again (never
tracking a gun he lacks) and uses the melee bat fallback. A failed upgrade may leave the T0
sidearm it tried (or engine-collection weapons from `ped_arm_set` on a total give failure) untracked in the
inventory. The war summary reports `upgrades N, kept old gun K`.

**Gang accuracy at tier 4** (0.5.13-dev, build-validated only, not verified in game): at escalation tier 4
gang-type factions (`FT_GANG`) roll higher accuracy, 75-88 for Assault/Cover and 60-70 for Stand (named
constants, every applied value clamped to 0-100). **This makes more accurate gangs also more dangerous to the
player when a gang is hostile.** Every other faction type, and every gang below tier 4 or with Escalation off,
keeps the base ranges (60-75 / 45-55). The range follows the ped's owning faction type, not the spawn path: foot
waves and relocates (`spawnOne`, `plan.type`), car crews and converted car crew (`carCrewType`), aircraft crews
and rappelled passengers (`a.type`), transport/boat crews and landed or dropped crew (`t.theme`), moving-skirmish
crews and converted crew (`carCrewType`), and ambient gang recruits (`g_plans[faction].type`). Police, wanted
cops, truce police, locals, animals and the player's ally-assist spawns are never boosted (ally spawns pass no
faction type). Living gang fighters already alive when the tier reaches 4 mid-war are raised by a UI-fiber sweep
(`gangAccuracyBoostPass`, right after `updateEscalation`; `ped_accuracy` is a UI-fiber call, runs only while a
war is active): at most 4 eligible fighters examined per tick, where a `ped_info` check and a `ped_accuracy` call
each use one slot of that budget, so dead, gone or released peds cannot cause a long run of calls in one tick.
A fighter is raised on a successful `ped_accuracy` (`Fighter::accuracyBoosted`); a failed call counts in
`ped_accuracy failed`, leaves his accuracy at the value that was really applied, and is retried at most once
(2 attempts per fighter per war). Independent of **Upgrade existing fighters** (that setting is about guns).
Seated crews are not in the fighter list; when a crew member later leaves the seat and becomes a fighter, the
conversion rolls at the tier current at that moment, so at tier 4 he gets the boosted range then. If the tier
falls below 4 during a war (Escalation switched off or Start tier lowered) the sweep pauses and new spawns roll
base again: fighters already raised keep the boosted value for the rest of the war, the rest keep their base roll
and are picked up if the tier returns to 4. The sweep state resets at war start and war stop, so nothing carries
over into the next war (the escalation tier itself is not touched at war stop). A war that starts at tier 4 needs no
sweep: its spawns roll the boosted ranges directly. When the sweep first runs out of work it logs one line, `accuracy
boost: tier 4 raised N living gang fighter(s) to 75-88 (Assault/Cover) / 60-70 (Stand); F call(s) failed`, where N and F are
that first completed sweep's successes and failures; fighters raised by a later returning tier in the same war
are not added to that line and no second line is written. The sweep's `ped_accuracy` results count in the
existing `ped_accuracy ok/failed` summary counters.

Car waves draw from the faction's current tier, falling back to a lower tier's list when a tier has none:

- **Gangs** — T0 emperor/primo/stanier, T1 buccaneer/tulip/dominator, T2-3 burrito/rumpo; car waves at T4
  (and the transport fallback) draw from the armoured table `apc`/`brigade`/`stockade` instead (see below).
  Moving-war skirmishes stay on burrito/rumpo.
- **Police** — T0 lowline/stanierg2, T1 buffalo6/granger, T2 riot/apc, T3 patriot3/brigade/stockade; one rhino
  at most per war, T4 only
- **Locals** — T0 minivan, T1+ baller2

**Armoured tier 4 gangs (0.5.13-dev, build-validated only, not verified in game).** Tier 4 gang car waves (and the
transport fallback) use `apc`, `brigade`, `stockade`: plain Emergency & Military names hashed with `modelKey`
(`carModelKey` only special-cases lowline/stanierg2/buffalo6/granger, so police and gang `apc` use the same plain
key, not the Police APC catalogue variant). The data has no armour, armament or seat fields, so these are
assumptions from the names, not proven: armoured; seats 4/4/2. The Stockade's assumed 2 seats cap its gang T4 crew
to 2 *before* the crew reserve is taken (a fallback T2 car keeps that smaller crew). `riot` is titled "Police
Riot" in the data and stays in the police table; no `rhino` tank is given to gangs by default. On a BAD_ARG/ERROR
spawn failure with no vehicle, a non-stale worker retries once with the previous gang model (burrito/rumpo) and
logs `car: <model> could not be spawned (rc); falling back to <model>`; the model is stored in the session
model-fail memo (second failure blacklists it for the session). A job that went stale during the model load does
not retry. After a car or aircraft is drained, one `ped_info` check per crew member logs the seated count once per
vehicle (`car 12 (stockade): 2 of 2 crew seated`, `air 3 (valkyrie): 3 of 3 crew seated`) because the host creates
every requested crew ped without checking the seats. Archived logs: plain-named `apc`, `riot` and `rhino` each
spawned once in police car waves with "crew 4" reported (the reported count, not proof that four were seated); no
archived log has a `brigade`, `stockade` or `valkyrie` spawn. An unseated car-crew ped is armed at drain and
becomes a Fighter when the car unloads; an unseated helicopter passenger falls from the spawn altitude. Moving-war skirmishes stay on T2 burrito/rumpo (spawned 8-20 m
from the player's car, never driven, unloaded within seconds).

**Aircraft** (default **off**, needs `spawn_air_crew`, `air_task`, `ped_rappel` and
`entity_height_above_ground`) sends a helicopter instead of a car on every other car wave once the tier is 3
for police or 4 for gangs. Police use polmav; gangs use maverick, except at T4 in **Circle &
shoot** where they use `valkyrie` (plain Emergency & Military model, assumed armed and assumed 4 seats for the
3-person crew; not proven by the data; buzzard is not used because it is assumed 2 seats) with maverick as the
fallback, including a one-retry worker fallback (`air: <model> could not be spawned (rc); falling back to
maverick`) with the same session model-fail memo and the same stale job check before the retry. The drained
aircraft logs `air <n> (<model>): <seated> of <crew> crew seated` once; an unseated passenger would start at the
spawn altitude and fall.
**Land & rappel** keeps maverick (rappelling from an armed model's gunner seats is unverified). Nothing in the
addon makes a pilot or passenger fire a helicopter's mounted weapons; passengers only get combat orders, seat
combat and launchers as described below (and whether those actually fire from a seat is unverified in game).
At most **Max aircraft** are alive; each counts against the 12-vehicle limit and its
crew against the ped cap. A crew is a pilot and two gunners spawned 150-250 m out at 70 m altitude in the
faction's sector. **Circle & shoot** orbits the nearest enemy centroid at 50 m radius and 40 m altitude,
re-issuing `air_task` every 10 s and ordering passengers to fight the nearest enemy. **Land & rappel** flies
to the faction anchor at 40 m, lands only close to it, and lets each passenger off only below 15 m and close
to the anchor, then holds at the anchor until every passenger is down or for a bounded time. If the landing
takes too long it drops nobody and falls back to **Circle & shoot** with the gunners aboard.
Dropped passengers get no orders or weapon changes until they are off the ropes, and relocate passes do not
reclaim them while they are dropping. Passengers still aboard when the hold times out are despawned where they
are; the aircraft then flies off.
The helicopter then flies far from the zone and the player and is removed once far enough or after a timeout,
logging `leaving` and `left` with the reason, distance and altitude. A leaving helicopter takes no Max aircraft
slot (at most two extra in total), still counts as a world vehicle and keeps its pilot in the ped cap, and is
counted as neither lost nor downed on that removal. An aircraft whose pilot dies, or that sits below 2 m for
10 s while not landing or leaving, is removed. Stop paths despawn aircraft along with cars.

## Finite ammo

**Combat > Finite Ammo** (default **off**) gives every armed participant a limited ammo budget per war. It needs
the ABI 1.3 ped-ammo calls `ped_ammo_set` / `ped_ammo_get`; on a Kerosene without them the toggle is replaced by a
`Needs Kerosene with ped_ammo_set (ABI 1.3)` info row and one line is logged, and the war runs with infinite ammo
as before. Kerosene emulates the rounds (this game build has no native that reads or writes NPC ammo): a FINITE
set tracks an estimate counted down from the shots it sees, and `ped_ammo_get` returns that estimate. Kerosene
tracks one entry per ped (setting a ped again replaces its track), and its tracking cap counts tracked peds.

- **Ammo per Fighter**: 60, 120, 240 or 480 rounds (default 120). The budget applies to the gun in hand (weapon 0)
  of every fighter armed by the war: spawned fighters, car, air and transport crews, recruits (adopted peds), AA
  gunners and tier upgrades. On top of the game's own gives the budget is set with `ped_ammo_set(..., FINITE)` on
  the worker fiber as each fighter is armed: the T0 sidearm gets a quarter of the budget (at least 10), the tier
  primary the full budget (the T4 LMG and every other ordinary T4 gun included), and a launcher (a T4 mix draw,
  the AA/buster role launcher or the AA launcher) a twelfth (at least 3). With Finite Ammo off nothing changes
  (gives stay at 60/300/10/20).
- **When Empty**:
  - **Melee** (default): the budget is set with `FINITE | STRIP_WHEN_EMPTY`; at 0 Kerosene removes the empty gun's
    class, the worker gives the proven Baseball Bat (`0x29E48687`, not equipped) once via `ped_give_weapon`, then
    once per fighter re-gives and equips the T0 sidearm and sets `FINITE | STRIP_WHEN_EMPTY` on it so the sidearm
    also runs out (the bat itself is never given a budget). The fighter is pinned to the Assault style and keeps
    fighting its target. A failed bat give is retried once on a later pass (one warning line).
  - **Retreat**: `FINITE` only. At 0 the fighter runs back with `ped_go_to` at `kAmmoRunSpeed = 4.0f` m/s (0.5.13-dev;
    was a 1.0 m/s walk; the host passes the speed straight to the go-to task, so whether the game actually sprints is
    an in-game check) to the faction anchor and is skipped by retargeting, the stalemate push, pursuit, catch-up and
    the AA/buster order passes until it has rounds again. The run order is not re-issued on every ammo check: only
    when there is none (or the last order failed), the anchor moved 3 m, the fighter made no progress for 3 s (stuck
    fallback), or after 6 s as a refresh.
  - **Resupply at anchor**: `FINITE` only. The fighter retreats like Retreat (same run speed); once it is within
    15 m of the anchor, a worker job runs after the fighter has been empty/unfilled for 10 s. The 10 s clock starts
    when the gun is first found empty (not on arrival) and restarts when each resupply result comes back, so a
    fighter that empties inside 15 m of the anchor is resupplied 10 s after it runs dry, and one that resupplies and
    is still dry is retried every ~10 s; for a fighter coming from further away the clock has usually already
    elapsed on arrival, so it does not wait another 10 s there. The worker job re-gives the loadout first
    (`ped_give_weapon`, or `ped_arm_set` when weapon gives are not available) and then sets the budget again on the
    gun in hand (`ped_ammo_set`); it never sets weapon 0 on empty hands. **Launcher resupply (0.5.13-dev):** a
    fighter whose launcher role is still confirmed (anti-air gunner, or a buster whose launcher give landed) gets
    the launcher back instead: the worker re-gives that launcher, untracks it and tracks it again by explicit hash
    with a fresh launcher budget (a twelfth of the fighter budget, at least 3 rounds). That is the Resupply path
    itself, not a refill: re-assignment and re-arming never re-set a tracked launcher. The worker reports the
    outcome back; the pending flag is cleared either way and the 10 s hold restarts, so a resupply that failed or
    left the ped untracked is retried after another 10 s. If the launcher give landed but the by-hash tracking
    failed, the worker first retries on the weapon in hand (the launcher just equipped, verified back to the
    launcher hash) so the ped is not left untracked; if tracking still fails the role is kept for up to 3 failed
    resupplies, after which it ends as a failed launcher role (`failLauncherRole`: buster role off, counted in
    `launcherFails`), the empty state is cleared and the fighter returns to normal orders and a normal loadout. The war summary logs `ammo: resupply outcomes: queued Q, succeeded S, failed F, died before
    refill D` (D = died in the Resupply empty state before rounds were confirmed again). An arm-queue item whose
    `post_job` fails goes back to the front of the queue instead of being dropped (`ARM_RESTORE` items are paced
    with the upgrade batches).
- Polling: a round robin checks at most 3 fighters per tick with `ped_ammo_get`, never more than once per fighter
  every ~2 s. Any non-OK read (a dead handle, `KEROSENE_UNSUPPORTED` for a ped or weapon that is not tracked, or
  `KEROSENE_BAD_ARG` with nothing in hand) is treated as unknown, never as empty.
- Restores: releasing an adopted recruit runs the untrack (`ped_ammo_set` without FINITE) and the `ped_release`
  in one worker job; stopping the war restores every surviving finite fighter in the cleanup worker job before
  despawn. The untrack needs no weapon in hand (Kerosene untracks first and returns OK), so stripped or unarmed
  peds are restored too.
- The settings are snapshotted at war start: Finite Ammo on/off, Ammo per Fighter and When Empty are fixed for the
  war (every arm site, resupply, the melee queues and the empty pass read only the snapshot); changing them
  mid-war takes effect next war. Restores always untrack, whatever the snapshot was.
- **Escalation off + Finite Ammo (0.5.13-dev):** with Finite Ammo on and Escalation off, arming no longer stops
  at `ped_arm_set` (the Heavy collection, which in this build can leave nothing in hand and used to drop the
  fighter to a T0 loadout or the bat). When `ped_give_weapon` is available the worker gives the Heavy-equivalent
  loadout directly with `giveWeaponsFor` at tier 3 (same T0 sidearm + T3 primary a Heavy escalation fighter gets,
  so never the T4 weighted mix or a launcher), caps the rounds and tracks it; the spawn path, the arm queue, resupply and the T0
  recheck all use this path. Only when every give fails does it fall back to `ped_arm_set` and the verification
  below. Without `ped_give_weapon` the old `ped_arm_set` behaviour stays.
- **No weapon in hand fallback (0.5.11-dev, refined 0.5.12-dev):** with Escalation off (or when every give hash
  is blacklisted) the war arms fighters through the engine loadout (`ped_arm_set`); in this game build that can
  leave a ped with nothing in hand, and the game does not make a weaponless ped pursue or fight. After every
  worker arm step (spawn, arm queue, ammo cap, resupply, anti-air and buster fallback sets) Ped War therefore
  verifies what the ped really holds: `ped_ammo_set` OK when a finite budget was just applied, `ped_info`'s
  ARMED flag (`IS_PED_ARMED(ped, 2)`), and `ped_ammo_get` on the weapon in hand (`OK`/`UNSUPPORTED` = armed,
  `BAD_ARG` = nothing in hand). The ARMED flag is only trusted when it says yes: the engine loadout give can
  land a moment later, so a "not armed" read alone, or a dead/gone ped or a failed read, changes nothing and
  the fighter keeps its normal fight orders. When the ped positively has nothing in hand the verdict is deferred
  about a second and checked again on the worker; if it is still empty it gets the T0 give loadout
  (`ped_give_weapon`, which also starts finite tracking when it lands), then the proven Baseball Bat
  (`0x29E48687`, equipped) as a melee fallback. A bat-only fighter is pinned to the Assault style and fights on
  the normal orders; the pin and the no-gun flags are cleared as soon as a real gun is in hand again (rounds
  read again, a resupply lands, or an arm step finds a weapon) and the war's combat style is re-applied. Only
  when a ped positively has nothing in hand and the bat give fails too is it walked to its target (`ped_go_to`)
  and ordered to fight once within 6 m (and ordered to fight directly if the target position is unknown). Truce
  and wanted cops keep their own weapons and never enter the arm queue; anti-air gunners and vehicle busters
  whose Heavy fallback set leaves them empty-handed do go through the same re-verify, T0 give loadout and bat
  fallback. The empty pass only queues this check for a finite fighter that has not reached the empty state yet
  (no When Empty action taken, no melee bat give pending or given): once per episode, then every 10 s while it
  stays marked unarmed (not counted again). When Empty Melee, Retreat and Resupply keep working exactly as
  before. **Escalation upgrade + Finite Ammo (0.5.13-dev):** a tier rise gives the new tier gun with a fresh
  budget on the new hash, holds repairs during the ~1 s in-hand confirm and keeps the old tracking and rounds if the
  give fails; the full rules, exclusions and known limits are in [Escalation](#escalation).
  **No-weapon repairs (0.5.13-dev):** a fighter that reads as empty-handed is given the loadout for the war's
  current tier (with Escalation off and Finite Ammo, the Heavy-equivalent T3 give loadout); the bat stays the
  last resort. The gun hash Ped War gave each finite-ammo fighter is remembered. `ped_ammo_get(ped, hash)`
  only reads Kerosene's ammo tracker, so "in hand empty, hash tracked with rounds" counts as unconfirmed, not
  armed: the worker re-equips that same gun with `ped_give_weapon(hash, ammo 0, equip)` (Kerosene hands out a
  single round for 0 and does not change the tracked count). The give answers OK once the ped owns the gun,
  even when the equip failed, so it only counts as armed once weapon 0 reads in hand (the re-equip hands back
  one real round outside the tracker). For a tracked launcher that is not in hand (whatever rounds it has left),
  up to three bounded re-equips of that same launcher (ammo 0, about 1 s apart, each judged on a later read and
  never fresh rounds) are tried before the normal current-tier repair replaces it, carrying the remaining rounds
  over instead of a fresh budget; the summary counts launchers replaced by a repair. That re-equip count carries
  across repair episodes. Since 0.5.13-dev (unverified in game) a fighter with a live launcher role (anti-air
  gunner, vehicle buster) is left to the role upkeep (the anti-air crew loop, or the 3 s `launcherRoleUpkeepPass`
  for every other launcher role fighter) and no repair episode starts for him, so a launcher that is
  merely not in the hand is not replaced; when his re-equip budget is spent the role itself ends through
  `failLauncherRole` (restore with the saved rounds, long cooldown; two empty-handed reads at least 1.5 s apart,
  or the grace) instead of a repair, and a random launcher
  carrier still goes through this repair. Every automatic repair (tracked-gun re-equip/carry-over, or an untracked empty-handed
  fighter) is a budgeted repair episode decided on the UI side: exponential
  back-off between episodes (10 s, 20 s, 40 s, ..., capped) and a hard cap of three episodes per fighter; after
  that no more guns are given to that fighter - at most one bat attempt, logged once. No new episode is started
  while a recheck for that fighter is pending or was just posted (a launcher recheck chain is not restarted
  mid-flight). The budget (and the launcher re-equip count) resets only
  when the periodic read confirms weapon 0 in hand with rounds again, or when a different tracked gun is accepted,
  never because a give answered OK. New
  spawns, a real Resupply and tier upgrades are not repairs and are neither blocked nor budgeted. The finite
  cap never re-sets an already tracked gun to the full budget (a holstered-then-drawn gun is not refilled), and
  a read-only armed verdict no longer wipes the remembered hash, so the next holster is not treated as a fresh
  repair. A tracked count of 0 (dry tracked gun with nothing in hand) still goes to When Empty in every mode
  (Melee, Retreat, Resupply). A `ped_ammo_get(weapon 0)` answer of UNSUPPORTED counts as armed as before; a
  rate-limited diagnostic line notes when that happens without the ped's armed flag so a game log can settle it.

## Police truce

**Police > Police truce** (default **off**) is an optional truce for wars in every formation (Gangs, Gangs vs
Police and Random, 2-4 factions), set up by three saved settings snapshotted at war start (changing them mid-war
takes effect next war):

- **Police truce**: on/off (default off).
- **Police needed**: 1, 2, 4, 6 or 8 ambient police in the area to trigger (default 4).
- **Truce holdouts**: 0%, 10%, 25% or 40% of each gang keeps fighting during the truce (default 25%).
- **Truce area (0.5.13-dev)**: Warzone only, 100 m, 200 m or 300 m around the zone centre where ambient police
  count for the truce, are adopted as truce police and are kept (default 200 m). The effective truce area is
  `max(live warzone radius, Truce area)`, so it is never smaller than the warzone and a warzone radius change
  mid-war applies at once; **Warzone only** keeps the old warzone-radius detection. Tradeoff: with Police needed
  at 1, a wide area means truces start more often and last longer.
  Detection beyond the player's own nearby list needs a Kerosene with `peds_near_wide` (World API 1.13); on an
  older host the truce falls back to `peds_near`, which is best effort from the player's own short list, and logs
  `truce: this Kerosene has no peds_near_wide; the truce area is limited to the player's own nearby list (keep
  Truce area small)` once per war. Live truce police are capped at `max(need, 8)`, never above half the ped cap
  and nearest to the zone first; cops beyond the limit stay ambient (still counted in the diagnostic) and are
  adopted later if slots free up. Detection itself is best effort: a dense crowd can still keep distant law peds
  out of the scan.

Saved setting note (0.5.10-dev): `values.ini` stores the list index, and adding "1 police" at index 0 shifted the
other choices up one. A **Police needed** index saved by 0.5.9-dev or earlier now picks the next-lower count
(0 -> 1, 1 -> 2, 2 -> 4, 3 -> 6; an old `Police needed=0`, which meant 2, now means 1). Pick the wanted value once
after upgrading; the default when nothing is saved stays 4.

When it applies (0.5.10-dev): the snapshot is on, the war has at least one **partner** faction - any war faction
plan that is not a police faction (gang or local) - and the World API has `ped_adopt`/`ped_release` and can create
the holdout sides. Every formation and faction mix qualifies: Gangs, Gangs vs Police and Random, with gang, local
and police plans in any combination. A law war faction acts as police for the truce: its fighters are not partners
and never roll holdouts, they are enemies of every partner main and holdout just like the adopted truce police,
and they do not fight the truce police themselves (law war-faction sides and the truce police side are neutral to
each other while the truce runs). While the truce is armed for the war, ambient law peds are not recruited into a
law faction: `recruitPass` leaves them alone and they are counted and adopted only as truce police (see
[How it fights](#how-it-fights) and the recruit log lines below).
With one partner (for example a two-faction Gangs vs Police war, or Random with one gang and one police faction)
the truce still runs: ambient unowned police are adopted as usual and the partner and its holdouts fight them;
there is simply no other partner main to pause against. Only a war with no non-law faction at all (if Random ever
produced one) is skipped. Otherwise the war runs normally and the war-start log says `police truce off` (plus one
`police truce: skipped this war (...)` line when the toggle was on but the war did not qualify; the skip reasons
are no gang or local factions, missing `ped_adopt`/`ped_release`, or holdout sides not available).

- **Ped-slot reservation (0.5.13-dev)**: from the moment the war starts with Police truce armed, every
  owned-ped spawn check leaves room for the truce police: foot waves, ambient recruits, car, air and transport
  waves, moving-war skirmishes, wanted cops and the relocate pass all subtract
  `min(need - trucePoliceAlive(), cap / 2)` slots from their room (need = Police needed, truce police alive =
  living adopted truce cops). The reservation shrinks by itself while the truce holds at least `need` live truce
  police and is zero once that is reached, so an active truce with enough police no longer holds slots back;
  adopted truce police still count as owned peds. It is clamped to half the effective cap so a very small Max
  total peds cannot deadlock spawning, and `slotUsageText` shows it as `reserved for truce police` (plus
  `reserved for wanted cops` when Wanted backup holds its own small reserve; see
  [Toggle combinations](#toggle-combinations)). The war-start log adds `reserving up to K ped slots for truce
  police`. Each ambient recruit adoption also checks the same room, so a recruit scan can no longer push owned
  peds past the cap.
- **Gangs vs Police**: during a truce the partner gangs hold fire against each other, not against police: a law
  war faction counts as police, so partner mains and holdouts keep fighting it (and the adopted truce police),
  while the law war faction and the truce police stay neutral to each other. In the same formation ambient
  police in the zone are still adopted as truce police and a single partner still qualifies.
- **Area and detection**: once a second a scan calls `peds_near` on the war zone circle (zone centre, zone radius)
  for the nearest **128 peds of any kind** (Kerosene does not clamp the cap; the list comes from the game's
  nearby-ped list around the player, sorted by distance to the player), then filters for living ambient law peds.
  **Law** (0.5.9-dev) means the same four `peds.txt` categories the Kerosene ESP labels "Police": "Police & Law"
  (`KEROSENE_CATEGORY_LAW`), "SWAT & Tactical", "Military & Coast Guard" and "Security & Guards", plus a ped
  whose side or home group is the COP police group. Concretely: peds.txt category "Police & Law", or a model
  from the SWAT & Tactical (19), Military & Coast Guard (16) or Security & Guards (29) lists of Kerosene's
  `peds.txt` (Kerosene's `ped_info().category` only reports `LAW` for "Police & Law"; the other three come back
  as `OTHER`). Note that the Security & Guards list includes static venue staff and guards, private security and
  bouncers (e.g. penthouse security, club bouncers, hotel and venue security), so the truce and Wanted backup can
  count those too when they are the nearest peds around the zone. The model names live in Ped War's own tables
  (`kLawSwatModels`, `kLawMilitaryModels`, `kLawSecurityModels`, hashed once into a 64-key cache and matched with
  the same model-key hash used for gangs); `peds.txt` is not read at runtime
  and no new native call is used. War-owned peds are skipped after that
  cut: living fighters, queued spawns, car, air and transport crews, the player, bodyguards, and truce police
  already adopted. Own police-car crews and already adopted truce police therefore never count as "ambient", and
  in a very dense scene peds beyond the 128th nearest are not seen that second. Law peds sitting in a vehicle now
  count (on foot and in vehicles are tallied separately) and can be adopted too; `ped_adopt` may refuse an
  in-vehicle ped, in which case it is skipped like any other refusal on a later scan.
- **Truce start**: when at least **Police needed** ambient police are in the area and the 20 s cooldown after a
  previous truce has elapsed, they are adopted with `ped_adopt` (including law peds in vehicles, up to the active
  world-ped cap, default 48; a `KEROSENE_LIMIT`
  stops the adoption for that pass and is logged, rate-limited). The truce starts only when at least **Police
  needed** of them were actually adopted; a short attempt hands back whatever was adopted and logs (rate-limited)
  that not enough could be adopted. Adopted peds become `Fighter` entries on the police side (`kPoliceFaction`,
  the existing police pseudo-faction that already counts in alive/dead telemetry and the end summary) marked as
  truce police. They are adopted peds: they are never despawned. On death, on truce end, on war stop and on addon
  shutdown their surviving handle is handed back with `ped_release` (original side and tasks restored). They are
  not recruits: no recruit counters, no arm or ammo queue entries (escalation upgrades skip them too), never
  anti-air gunners, never relocated or caught up. While a truce is active, further ambient police found by the
  1 Hz scan are adopted as truce reinforcements while the cap allows (logged, rate-limited).
- **Holdouts**: at truce start every living fighter of each partner (non-law) faction is rolled once against
  **Truce holdouts**; the rolled ones become holdout fighters and are moved with `ped_set_side` to a per-partner
  holdout side (`pedwar_holdout_<slot>`; four extra addon sides, ten owned sides in total, within Kerosene's
  16-side limit; the base six are created once per session and the holdout sides only when a truce-eligible war
  starts, each slot at most once). Law war-faction fighters are not partners and never roll holdouts. New spawns,
  recruits, and car, air and transport crews of partner factions converted during the truce roll the same chance
  and get the holdout side through one shared side helper; a crew keeps its roll only while the truce is running,
  and a fighter only carries a holdout flag while a truce is active. With 0% no holdout side is used. Holdouts of
  two different partner factions fight each other only where those partners would normally be enemies: in Gangs
  and Random all distinct partner factions are enemies, so their holdouts HATE each other, while in the allied camp
  of a Gangs vs Police war same-camp allied gangs' holdouts stay NEUTRAL to each other.
- **Relations during the truce** (applied with `side_relation` in both directions for every owned pair, since the
  native relationship call is one-way; 0.5.10-dev covers every formation): partner (non-law war faction) main
  side vs partner main side NEUTRAL; partner holdout vs partner holdout of a different partner HATE only where the
  two partner factions would normally be enemies (in the allied camp of Gangs vs Police, same-camp allied gangs'
  holdouts stay NEUTRAL to each other); holdout vs any partner main side (its own or another partner's) NEUTRAL;
  partner main or holdout vs the truce police side (`kPoliceFaction`) or any law war-faction side
  (`g_sides[planIdx]` of an `FT_LAW` plan) HATE; the truce police side and any law war-faction side are NEUTRAL
  to each other during the truce (the war's own police do not fight the adopted truce police), while law
  war-faction sides HATE each other, every partner side and animals; the truce police side HATEs every partner side
  and animals; animals HATE everything. When no truce is active the relation matrix is exactly the formation's
  normal one (including the Gangs vs Police same-camp NEUTRAL rule, with the police side HATE everywhere). Both
  the game's own AI and Ped War's targeting read these.
- **Targeting during the truce**: partner main fighters treat only the police sides (truce police and any law
  war faction) and animals as enemies (not other partners, not partner holdouts); partner holdout fighters treat
  other partners' holdouts that are normally enemies (not same-camp allied gangs' holdouts) and the police sides as
  enemies (not any partner main); police forces (truce police and law war factions) are enemies of every partner
  side but not of each other, so law war-faction fighters and truce police do not pursue or attack each other.
  Retargeting, squad and individual pursuit, stalemate
  pushes and transport, car and air crew orders all go through the same partner-aware, holdout-aware enemy test
  (`areEnemiesEx`); each partner's holdout group gets its own squad target and pursuit state. Pursuit cooldown
  memos and stall episodes are keyed by source group and target group (main body or holdouts), so one group
  stalling on a target never puts the other group on cooldown; they, and all squad targets, are reset when a
  truce starts and again when it ends, so no stale stall or cooldown blocks either side. Holdout fighters are
  dropped from anti-air gunner duty at once when they roll holdout and the AA pass re-picks main-side gunners.
  The police side is already in the pursuit and stalemate faction list while any truce police are alive.
- **Truce end**: when no living truce police remain for 3 s continuously (hysteresis), the truce ends. Ambient
  police that can be adopted are taken in as truce police on the same 1 Hz pass and keep the truce open; ambient
  peds that `ped_adopt` refuses (another addon's ped, the player's group) or that do not fit the active world-ped
  cap (default 48)
  do not block the end (ending frees no slot for them either). On end the normal relation matrix is restored,
  holdout flags are cleared and living fighters are put back on their faction sides, any surviving adopted truce
  police are released (`ped_release`, entries removed without despawn), pursuit state is reset and the 20 s
  cooldown starts. Stopping the war releases truce police and reverts relations too; the next war starts clean.
  **Truce police that leave the truce area** (for example a cop adopted out of a patrol car that drives away)
  are released only once they are beyond the truce area plus 50 m for 3 consecutive 1 Hz passes (`ped_release`,
  blip removed, never despawned, logged as `truce police: released (left the truce area (D m from the zone, edge
  E m))`). A truce cop missing from the 128-ped scan is judged by its `ped_info` position, so being crowded out
  of the scan no longer counts as having left; a valid handle whose `ped_info` fails counts as a miss
  (`left the truce area (position unknown)`), so it cannot hold the truce open forever. If that leaves no living
  truce police, the normal 3 s hysteresis ends the truce. Wanted cops are untouched.
- **Fighting in the truce area (0.5.13-dev)**: while a truce is active, the catch-up pass and the relocation
  pass follow the truce area (the reclaim line is never inside the truce area + 50 m), so gang fighters sent
  after truce police outside the warzone are not pulled back to the zone centre or reclaimed and respawned
  mid-fight. For 15 s after a truce ends the wider reclaim line is kept so distant fighters can walk back, and
  ambient recruits are not released inside truce area + 50 m while the truce runs. Engage range, pursuit caps
  and the warzone radius itself are unchanged. Precaution: during a truce, a partner fighter on foot with no
  target gets one walk-to-its-own-position order per truce (never repeated each tick; not for gunners, ammo
  walkers, holdouts, animals, crews in vehicles or cops) so a combat task still aimed at another gang is
  dropped; this is a precaution and is not proven to be the cause of gang deaths during truces.
- **Scan diagnostics (0.5.9-dev)**: while a truce-armed war is running, the 1 Hz scan keeps the count of
  unadopted ambient law peds in the truce area (on foot + in vehicles, whether or not a truce is active) and logs at
  most once per 10 s `truce: ambient law N (F on foot, V in vehicles) unadopted, P truce police live, need K,
  zone R m, truce area A m`, so a log shows whether the truce is waiting for law peds or for adoptable ones.
  The truce-start line and the war-start `police truce on` line also give the truce area and warzone radius. The
  same unadopted count is the `ambient` field of the 5 s telemetry line and its war-long maximum is the
  `ambient peak` field of the war-end truce summary.
- **Limitations**: ambient law peds adopted by another addon or in the player's group cannot be adopted and are
  skipped; `ped_adopt` may refuse a law ped still sitting in a vehicle, and such a ped is simply retried on later
  scans; the scan sees only the nearest 128 peds of any kind around the player inside the zone radius, so in a
  very dense crowd some police can be beyond the cut for a pass; the law model tables are static copies of
  Kerosene's `peds.txt` categories, so a model added there later is only recognised if its `ped_info().category`
  is `LAW` or its group is COP; a truce cop inside the zone but beyond the 128th nearest ped of the scan for 3
  passes in a row would be released as having left the area; the world-ped cap (host Max World Peds, default 48) is shared with the war's own fighters, so a nearly full cap
  leaves no room for truce police (the truce then ends); the truce does not stop the game's wanted system or
  scripted police, only the war's own factions. Not verified in-game yet - 0.5.10-dev is build-validated only.

## Moving war

**War Zone > Moving war** (default **off**) turns Follow-player wars into rolling road skirmishes: while you drive
fast, rival cars spawn ahead on the road, stop, unload and their crews become ordinary fighters, and the foot, car
and transport waves pause for as long as you keep rolling. It is set up by three saved settings snapshotted at war
start (changing them mid-war takes effect next war):

- **Moving war**: on/off (default off).
- **Skirmish spacing**: 15, 20 or 30 s (default 20 s). A skirmish is due when that long has passed since the last
  one **or** when you have driven spacing x 9 m while rolling (20 s -> 180 m).
- **Skirmish lead**: 140, 180 or 220 m ahead of your vehicle (default 180 m).

How it works:

- **Follow-player mode only.** In Fixed zone mode nothing happens. It needs the vehicle World API plus `ped_info`
  (so a war started without it logs `moving war off (vehicle World API missing)` and ignores the toggle).
- **Rolling**: the player must sit in a live vehicle (not destroyed) and hold **12 m/s for 2.5 s**. Before rolling
  starts a worker land check asks for a road node 20-80 m ahead; a node 15-95 m ahead at road level (within 8 m of
  the vehicle) is required, so boats away from shore and aircraft in the air normally do not start it (off-road
  driving near a road can still pass - the land check is a heuristic). Rolling stops when the speed stays below
  **4 m/s for 3 s**, when the player leaves the vehicle or it is gone/destroyed, when the zone mode is no longer
  Follow, or when a 0.25 s position sample jumps more than **200 m** (teleport; that also releases the skirmishes).
  An active **Police truce** also ends rolling at once (`moving war off (police truce)`), no new roll (or spawn)
  starts during the truce, and an in-flight spawn result arriving during it is cancelled and despawned; once the
  truce is over the speed hold starts again from zero and rolling can resume.
  The log says `moving war: rolling at X m/s` on start and `moving war off (reason)` on stop.
- **Spawning**: at most **2** skirmishes at once (2 skirmish slots, which stay occupied by converted prop-only cars
  until those are despawned); each is two cars (one per faction) with **3 crew** each. Two
  rival factions with plans are picked (fewest alive first, rotated on ties, the previous pair avoided when another
  rival pair exists, so four factions alternate pairs). A worker job spends at most one road query per tick
  (shared budget with car waves): `road_node_toward` finds the first node **lead** ± 50 m ahead (query range
  lead ± 40 m, accepted up to lead ± 50 m), validated to be
  genuinely ahead (`dot(node - vehicle, travel direction) >= 0.3 x distance`, road level within 10 m) so the
  nearest-node fallback behind the vehicle is rejected, then a second node 8-20 m away takes the rival car. Nodes
  are reserved with the same 8 m rule as car waves (against both lists) but tracked in a separate moving list, so
  they are released when a job fails or is cancelled, when its result is dropped, when that car despawns and on
  every release (a car wave's own reservation is never touched); the car models come from the same tier tables as car waves.
  No valid node ahead is logged rate-limited as `moving: no road node ahead`.
- **Crew and cars**: on the UI fiber each car gets `vehicle_prepare`, every crew member gets the faction side,
  combat style, accuracy and the car-crew loadout (same as car waves) and a faction-colour vehicle blip while
  `Faction blips` is on. After **1.4 s** both cars get `vehicle_unload(veh, 0)`; **2 s** later the living crew
  become normal `Fighter`s exactly like car crews (dead or missing crew are despawned, fighters get the faction
  side, combat style, accuracy and loadout, finite-ammo flag if that war has it). The cars stay as empty props
  tracked by the moving war: a car is despawned with `despawn` (and its blip removed) once it is more than **190 m**
  behind the player along the travel direction (or more than **400 m** away in any direction as a safety cap), or
  it is destroyed (`exists == 0` or health <= 0), or the skirmish is older than **25 s** with
  the player more than **120 m** away. Converted crew are ordinary fighters from then on: pursuit, stalemate
  pushes, relocate and cleanup treat them like any other fighter.
- **While rolling**: foot waves, car waves and transport waves (boats, paradrops, plane landings) pause; aircraft
  waves keep their own timer. Existing fighters keep fighting, and `relocatePass` brings stragglers beyond 2.5x the
  zone radius back. When rolling ends the normal wave timers simply continue.
- **Budget**: before a skirmish is posted its 6 crew are reserved and counted exactly like car-crew pending slots
  in every room calculation (foot, car, air waves, relocate, slot usage), and its 2 cars count in the 12-vehicle
  world budget (shared with cars, cover cars, aircraft and transports in flight). A war-end summary adds
  `moving skirmishes sent N, crews converted M, cars despawned K` when Moving war was on for that war.
- **Cleanup**: stopping the war, Clean up now, addon shutdown and a teleport jump release the in-flight spawns and
  despawn unconverted crew, tracked skirmish cars and their blips (`releaseMovingSkirmishes`); converted crew are
  cleaned up with the other fighters. Accounting balances: unconverted crew sit in the moving-crew pending count,
  converted crew in `g_fighters`, never both.

Limitations: an active **Police truce** ends rolling at once and skirmishes are skipped for the rest of the truce
(in-flight spawns are cancelled; rolling can start again after the truce, after 2.5 s at 12 m/s and a fresh land
check); the skirmish cars are props after the crews unload and do not chase or fire; crews do not fight from
the cars; the landing direction comes from position deltas (a heading fallback assumes the header's degrees and
is only used before the first usable delta); the land check and the road queries are heuristics, so a road next to
water or a bridge can still let a boat or a plane through; **not verified in-game yet** - 0.5.7-dev is
build-validated only.

## Wanted backup

**Police > Wanted backup** (default **off**) makes the police that respond to you while wanted part of a
gang-vs-gang war. It is snapshotted at war start, so changing it takes effect next war.

- **Wanted backup**: on/off (default off).
- **Backup radius**: 150, 200 or 250 m around the player (default 200 m). Police are only adopted inside it and
  partner fighters only get backup orders while they and the wanted cop are inside it.
- **Vehicle busters**: 0, 25 or 50 % of partner gang fighters (default 25 %) carry an anti-vehicle launcher.

Eligibility (0.5.13-dev): any formation with **at least one partner faction** (a gang or local plan, the same
partner rule as the Police truce), plus `ped_adopt`/`ped_release` and `wanted_get` in the World API. A law war
faction is not a partner: in Gangs vs Police the gang partners assist against wanted cops while the law war
faction simply stays outside the backup. The role still decides who is ordered: **Target** has no partner that
can be ordered, so in that role no wanted cops are adopted at all and the log says `backup: no partner can
assist in this role (Target); wanted cops not adopted` once (no backup window opens). While a backup window is active
and a law war faction exists, ambient law peds are left to the backup: `recruitPass` skips law recruits (one
`recruit scan: N law peds left for wanted backup` line per war) so law recruitment does not take the peds or
slots the wanted cops need; with no backup window active, or no law war faction, law recruitment works as
before. When the toggle is on but the war does
not qualify, the war log says `wanted backup: skipped this war (reason)` and `wanted backup off`; when it arms, the
war log says `wanted backup on (radius R m, vehicle busters P%, end delay 5 s; wanted + score + heat states
(wanted_state_get))` on World API 1.11+ hosts, or `...; wanted stars only (wanted_get, no wanted_state_get)` on
older Kerosene.

**Keep wanted down pauses.** While the wanted backup is armed for a war, the `Keep wanted down` clearing is
suppressed for the whole war (clearing wanted would close the backup window the feature is built around). The menu
setting itself is untouched (the in-game tooltip says so) and it applies again next war, or whenever Wanted
backup is not armed.

**Wanted alliance and Wanted backup together (0.5.13-dev).** The alliance does not arm the backup on its own: with
Wanted backup off, gangs only stay friendly to the player. With Wanted backup on and the alliance active, every
partner gang can assist against wanted police in every role (Target and Join faction A included), with the existing
backup limits (radius, at most 6 adopted cops, ped cap, buster share, no adoption while a truce is active). In Target
and Join faction A that eligibility exists only while the alliance is active: when it ends, the backup window closes
with `no partner can assist in this role` and the adopted cops are released. Watching is unchanged. The war-start
backup gate has no role check, so a Target or Join faction A war can use it as soon as the player becomes wanted.

**Wanted cops during a police truce (0.5.13-dev, unverified in game).** The truce suspends wanted backup orders, but
adopted wanted cops stay on the field and Manhunt now treats them as law targets until the truce ends, including
moving hunters' nearer-officer switches and the target count. Outside a truce they remain with the wanted backup pass
as before.

**Wanted alliance (0.5.13-dev, core behaviour, always on, no setting).** While the player has any wanted state -
wanted stars > 0 (white, hollow or flashing), the law's wanted score > 0, or red heat > 0 (solid or hollow) - every
partner (non-law) war faction and its holdout side is `KEROSENE_REL_COMPANION` to the player and no gang order may
target the player, in every role: **Target and Join faction A are overridden for gangs**. Law factions, truce police,
wanted cops and animals keep their normal relation, and gang-vs-gang fighting and the police truce rules are
unchanged. This works with Wanted backup on or off: `wanted_state_get()` is read every war when the API has it (each
call stamps Kerosene's heat look-on-demand). The alliance starts on the transition (relations re-applied at once and
the fighters re-targeted, so orders on the player are replaced by a new target or a hold order), also when a war
starts while the player is already wanted. When the state clears the alliance ends after the same 5 s delay as the
backup and the role's relations return. A heat LOOKING read never starts the alliance and holds an active one for at
most 8 s. The gamemode log lines are `alliance: gang factions become the player's companions (...)`,
`alliance: off, wanted state cleared (...)`, `alliance: player ped changed; role relations re-applied` and the
war-start line, and the summary has `player alliance: on N, off N; hostile to player: detected N (Watching N, Join
faction A N, Target N), corrected N, hold orders N, not corrected (vehicle/aa/ammo busy) N, correction did not hold N`.
The `hostile:` line also carries the wanted state text, the side the ped reports (`ped_get_side`) against the expected
side, the fighter's age since first configuration and spawn kind (wave/car crew/air crew/transport/recruit/moving/
truce cop/wanted cop), the alliance and truce flags and the fix number; `correction did not hold` is appended when the
same fighter is detected again after a correction. The look-hold budget (8 s for backup and alliance) starts only on
a real wanted/score/heat trigger, so flapping between LOOKING and a known heat 0 cannot restart it.

**How it works (0.5.12-dev: every wanted/heat star state).** While this war has Wanted backup armed, every tick
on the UI thread the mod makes one `wanted_state_get()` call (World API 1.11) and keeps the result in a per-tick
snapshot used by the backup pass, the keep-wanted-down check and the telemetry line. Since 0.5.13-dev that call is
made every war when the API has it (the wanted alliance above uses the same snapshot), also with Wanted backup off;
telemetry then prints the score and heat in every war. On hosts without `wanted_state_get` (older Kerosene) the mod
reads only the plain wanted stars with `wanted_get()` and telemetry prints `score n/a` and `heat n/a`. The backup is
triggered by any of the game's wanted/heat star states: the wanted stars including
hollow white (`wanted > 0`), the law's wanted score (`score > 0`, which the game can raise while the stars are
still hollow white or not yet shown - crime reported, suspect not identified) and the red heat stars (`heat > 0`,
solid while the stars are up and hollow as the heat drains with no current description). While the records for the
heat stars are still being looked for (`heat == -1` with the looking flag) an already open backup window is held
open for at most 8 s on its own; when the look resolves to heat 0 the normal end delay runs. On hosts without
`wanted_state_get` (older Kerosene) the mod falls back to `wanted_get() > 0` exactly as before. As soon as the
trigger holds, ambient police inside the backup radius are adopted with `ped_adopt` (never despawned) as tracked
"wanted cops" alongside the war's own fighters, up to 6 alive at once and only while the ped budget has room;
police already in pursuer cars are included. Since 0.5.9-dev "police" uses the same broader law test as the
Police truce: peds.txt "Police & Law", COP group, or a SWAT & Tactical / Military & Coast Guard / Security &
Guards model. The backup stays active while the trigger holds and for 5 s after it goes false (the end delay),
then the wanted cops are handed back with `ped_release`. Dying or vanishing wanted cops go through the same release
path, and the Clean up now / Stop war / shutdown paths release all of them before the normal cleanup. The window
never opens from a heat lookup alone: adoption needs `wanted > 0`, `score > 0` or `heat > 0`.

**Who fights the police.** Partner gangs depend on your role: **Watching** - every gang faction in the war; **Join
faction A** - faction A only; **Target** - nobody (the police are not your enemies either: player relations are
untouched). Partner-faction fighters prefer live wanted cops when they choose a target (spawns, waves and pursuit
included) and get direct `ped_fight` orders while the backup is active, ignoring Pursue enemies and Engage range;
the backup radius around the player is the only range gate. Orders are issued in passes every 2 s with a budget of
14 orders, rotated so no fighter starves. Non-partner gangs keep the normal relation matrix and get no orders.
Wanted cops keep their normal relation to the player: under **Watching** they respect you, while under **Join
faction A** or **Target** the police still treat you as a target and may attack you (partner assist is faction A
only for Join A and none for Target).

**Vehicle busters.** At creation, each partner-faction fighter is rolled as a buster with the chosen share
(deterministic per faction: 25 % is every 4th fighter, 50 % every 2nd). A worker job gives busters the Hauners H-AT
launcher and frag grenades; if the give fails the buster falls back to the Heavy loadout (`ped_arm_set` tier 2).
Under Finite Ammo the launcher is capped by its explicit hash to the same launcher ammo the anti-air gunners use
(a twelfth of the fighter budget, at least 3 rounds), and the launcher hash is reported back to the fighter only
when the tracking succeeded (`applyFiniteAmmo`; if the by-hash set fails, the worker retries on the weapon in hand,
the launcher just equipped, and requires the launcher hash to read back; otherwise the Heavy fallback runs and
tracks the fallback gun in hand under the finite budget where the host allows tracking - a host `KEROSENE_LIMIT`
or a failing set can still leave that fallback ped untracked, it is not claimed to be impossible; the launcher
role itself is what is bounded below). A buster
whose launcher gives or re-equips keep failing has a failed launcher role (`failLauncherRole`: no longer a buster,
no re-arm or re-roll that war, counted in `launcherFails`). The launcher is never re-set on a buster who already
has it tracked (no fresh rounds from re-arming). Before the launcher replaces the tracker, the tracked rounds of
his current gun are saved and restored exactly when the buster role ends (saved 0 goes to When Empty).

**Launcher targeting (0.5.13-dev).** Any fighter with a confirmed launcher role (a buster whose launcher give
landed, reported back by the arm job; the buster roll alone does not count; AA gunners use their own crew path) is
an anti-vehicle fighter: in `retargetAll` it first looks for the nearest occupied hostile vehicle within 70 m and
orders `ped_fight` onto the ped inside it - Fighters riding in a vehicle (wanted cops in cars, truce police vehicles,
moving-war car crews), addon cars currently carrying a crew (the driver must be that car's own `crew[]`), and
aircraft at or below 45 m (landed or low, the pilot must be that aircraft's own `crew[]`, so the player or a
bodyguard in a captured vehicle is never targeted). No extra fighters are armed beyond the existing toggles: the
Vehicle busters share (and a T4 random launcher carrier is not a launcher role: his `launcherHash` stays 0 and he
gets no vehicle preference) and
the anti-air crew. Hostility uses the truce/holdout-aware `areEnemiesEx`: partner gangs paused by a truce do not
shoot each other's cars, while truce police and wanted cop vehicles stay valid targets; the player and bodyguards
are never in the list. The vehicle pass is skipped while the fighter's role targets the player (Target, Join A).
With no vehicle target in range it falls back to the normal nearest-enemy targeting at once (it never idles
waiting for a car), and the wanted-cop buster preference above is unchanged for busters that do not hold a
launcher. `backupOrderPass` leaves confirmed launcher fighters and dry ones to the vehicle pass and When Empty.
Only while the tracked launcher is the weapon in hand is it ordered onto the vehicle target (`ped_ammo_get(hash)`
and `ped_ammo_get(0)` both OK); otherwise the foot order runs and the 3 s `launcherRoleUpkeepPass` queues the
worker re-equip (no ammo set, no refill; at most 3 attempts per role assignment and 8 per war, then the role
ends as below). The World API has no
vehicle-target combat task, so the fighter still targets a ped; whether the game fires the launcher at the vehicle
and whether rockets hit is up to the game (an exposed shoot-at-entity / vehicle-target task would be a host
addition). **Launchers may still be fired at people on foot:** there is no holster or weapon-switch API, so with
no vehicle target the fighter keeps its normal orders and the game decides which weapon it uses. Ammo: a dry
launcher fighter follows When Empty like any other gun - Melee strips the launcher and ends the role (bat + normal
targets), Retreat runs to the anchor, Resupply runs to the anchor and a launcher resupply returns the launcher to a
fighter whose role is still confirmed. When a launcher role ends (re-equip attempts exhausted, tracking failed
repeatedly, or a Melee bat / other gun really landed) the launcher hash is cleared and, unless the launcher is dry
and no saved pre-launcher count is known, one paced `ARM_RESTORE` item gives the current-tier loadout carrying the
saved pre-launcher rifle count exactly (else `min(budget, remaining launcher rounds)`) over, so a role change never
hands out a fresh full budget (a saved 0 is tracked at 0 rounds and left to When Empty); a failed role (see above)
counts in `launcherFails` and ends the buster role, and the ex-fighter is left out of launcher roles for 15 s (120 s
when the role ended with its re-equip budget spent).
**Launcher notes.** When a wanted cop's car disappears or they get out, the next target pick simply treats them as
ordinary wanted cops (or as a foot target for a launcher fighter with no vehicle in range).

**Police truce deferral.** Wanted cops are not truce police: the truce never counts, releases or restarts them, and
they keep their flag through truce start and end. While a truce is active the backup issues no adoption and no
orders; already adopted wanted cops stay tracked, their release and expiry still runs, and the backup resumes when
the truce ends.

Logs: `backup: adopted N law peds as wanted cops (...)`, `backup: wanted state (wanted W, score S, heat H):
partner fighters (...) engage wanted cops (...)` (heat prints `heat looking` while the records are being looked
for and `heat unsupported` when the game build has no heat; older Kerosene prints `wanted W (wanted_get only, no
score/heat)`), `backup: wanted cop died|released (reason)`, `backup: over after T s: wanted/heat state cleared
(...), ...`, `backup: armed N busters (...)`, rate-limited `backup: ...` warnings (including the `backup: orders N
this pass ...` line, at most every 10 s); the 5 s telemetry line adds
`backup A wanted W score S heat H cops C busters B` (`score` and `heat` print `n/a` when this war has no Wanted
backup armed, when `wanted_state_get` is missing or failed, and `heat` also when the game build has no heat; `heat`
prints `look` while the records are being looked for) and the war-end summary adds `wanted backup: starts S, active
T s, cops adopted A, killed K, released R, buster orders N` when the war started with it armed.

Limitations: the launcher and frag hashes are whatever Kerosene accepts - a rejected hash is blacklisted and the
buster falls back to the Heavy loadout; "in a vehicle" comes from `ped_info().in_vehicle`, so a cop who is still
targeted while climbing out or getting in can be shot at on foot; busters and orders only act on peds the mod
already tracks (cops adopted before the backup ends); a buster that died or vanished before its arm job ran is
skipped, and escalation upgrades no longer replace a buster's launcher with the tier loadout later in the war (the
upgrade queue skips anti-air/vehicle-buster launcher roles, a tracked launcher hash and wanted cops; the
stale-loadout guard keeps a confirmed launcher `gunHash`, and a role that ends through the normal ARM_RESTORE path
gives the tier loadout carrying the saved rounds); the launcher
priority targets a ped inside the vehicle, so rocket hits on vehicles are up to the game; eligibility only
checks `ped_adopt`/`ped_release` and `wanted_get` (not the other world ped calls); the all-star coverage (wanted
stars, law wanted score, red heat stars) relies on what `wanted_state_get` reports and is not verified in-game yet -
0.5.12-dev and the merged 0.5.13-dev are build-validated only. Launcher targeting is build-validated only too: in
the 2026-12-22 ammo log no aircraft was downed by AA gunners, which the old code explains (launcher tracking was
skipped when the give had not put the launcher in hand yet, the vehicle-handle fallback could never be tasked, and
dry gunners were excluded from When Empty), but the log cannot show whether the game's AI fires a launcher at an
aircraft once the launcher is tracked and in hand.

## 5-star gang surge (0.5.13-dev, unverified in game)

**Police > 5-star gang surge** is an optional toggle (default **off**, saved in `values.ini`, snapshotted at war start) that needs at least one partner faction and triggers while the war runs at 5 wanted stars or more. While it is active, the partner factions become one player-allied coalition against the law (rival partners stop fighting each other, an active police truce ends and no new truce scan starts), and endless partner foot waves plus armored gang cars and armed Valkyrie helicopters spawn around you with tier-4 military gear (launcher frequency High while it lasts) up to Kerosene's world-ped limit - the default is 48, and raise **Max World Peds** up to 512 to allow more (the host limit still applies; while the surge is active, 9 ped slots are kept free for its own armored cars and aircraft, normal foot/car/air waves pause, and Wanted backup's wanted-cop reserve is released so wanted cops can only use room above that vehicle reserve). The surge deactivates 5 seconds after wanted drops below 5 stars or when the war stops; spawned units stay ordinary war units and keep their gear, normal relations resume, and the war's own ped caps return.

## CCTV camera sweep (0.5.13-dev, unverified in game)

**Combat > Shoot CCTV cameras** is an optional toggle (default **off**, saved in `values.ini`, snapshotted at war start) and needs a host with the World API 1.22 object calls (`world_object_scan` and `world_object_break`). When it is on, partner gang peds that spawned inside a premises register that floor, and gang peds on the same floor within 45 m of a matching CCTV camera prop found within 24 m of the premises shoot it out, up to 2 per pass, without changing their combat orders; if no gang ped carries a tracked gun, a nearby on-foot gang ped without a launcher or bat can still break the camera (the host skips the visual shot when the hands hold no weapon). Cameras already gone are skipped and the diagnostics log found cameras with handles, break failures and fresh cameras left without a shooter. The option does nothing when the host lacks the object API.

## Toggle combinations (0.5.13-dev)

Some settings only make sense together, and since 0.5.13-dev the menu tooltips, logs and docs say so where it
matters:

- **Police truce with gangs vs police**: the truce pauses partner gangs against each other, never against a law
  war faction (or the adopted truce police). From 0.5.13 a truce-armed war also **reserves ped slots** for the
  truce police, and while Wanted backup is armed and a partner can assist in the current role, a smaller
  reserve for wanted cops: every owned-ped room check (foot waves, car, air and transport waves, moving-war
  skirmishes, recruits, wanted cops, relocate pass) leaves both reserves free. The truce part is
  `min(need - trucePoliceAlive(), cap / 2)`; the wanted-cop part is `min(2 - wantedCopsAlive(), cap / 2 - truce
  part)`, so together they never exceed half the effective cap (no deadlock at small caps) and each shrinks as
  its own cops are adopted. The wanted-cop adoption pass ignores its own part (it is what fills it); truce
  adoption is not blocked either. The reserves only stop new spawns, never despawn living fighters, and are
  zero once the active truce holds at least `need` live truce police (wanted part: two wanted cops, target
  role or no partner). `slotUsageText` lists `wave peds in flight`, `reserved for truce police` and `reserved for
  wanted cops`; the war log shows `police truce on (need N, holdouts P%, reserving up to K ped slots for truce
  police)` and one `ped reserves: A slot(s) for truce police + B slot(s) for wanted cops = C of cap D (...)` line.
  A truce whose need is more than half the ped cap can never start, so it is turned off for that war with one
  `police truce off this war: needs N truce police, more than half the ped cap (C)` line and no slots are held.
- **In-flight foot waves and relocates count against the cap (0.5.13-dev)**: foot-wave, relocate and deploy jobs
  used to reserve no slots until each ped was committed, so a wanted cop could be adopted into a slot a wave was
  about to fill (seen live: 49/48 owned when a wanted cop was adopted at 05:47:13.4 while a 2-ped foot wave was
  still spawning, `spawned 2` at 05:47:14.3). Every posted job now reserves its remaining peds from the moment it
  is posted until each ped is committed, the job ends, fails, is cancelled or belongs to an earlier war (one
  counter with an epoch guard, released exactly once, never below zero). Recruits, car, air, transport and moving
  spawns and wanted-cop adoption all use the same shared room formula.
- **Ambient recruits respect the cap per adoption (0.5.13-dev)**: a recruit scan used to adopt every eligible ped
  in one pass; each adoption now checks the shared room formula (owned peds, pending crews, in-flight wave peds
  and both reserves) and the scan stops when it is full.
- **Aircraft needs Max tier 3+**: with **Escalation** off or **Max tier** below 3 the air-wave timer and
  anti-air are skipped entirely (no periodic "air wave skipped" lines); the war log says
  `aircraft skipped: needs Escalation max tier 3+ (...)` once. The Aircraft and Anti-air menu tooltips say so.
- **Escalation off + Finite Ammo**: arms with the Heavy-equivalent give loadout instead of the Heavy
  collection; see [Finite ammo](#finite-ammo).
- **Escalation upgrade + Finite Ammo**: a tier rise swaps a living ordinary fighter to the new tier gun with a fresh
  budget (see [Escalation](#escalation) for what counts as landed and in hand, the skipped fighters and the known
  limits); repair is held during the ~1 s in-hand confirm, and upgrade re-arms stay paced.
- **No-weapon repairs keep the tier (0.5.13-dev)**: when a fighter reads as empty-handed, the repair gives the
  war's current tier loadout (T3 Heavy-equivalent when Escalation is off with Finite Ammo and `ped_give_weapon`),
  never a silent drop to T0; the bat stays the last resort. Known rounds are kept per gun, so a repair does not
  refill ammo; see [Finite ammo](#finite-ammo).
- **Boat fallback (0.5.13-dev)**: when a boat pick finds no water or no shore near the zone, the wave tries one
  other enabled, eligible transport for the same faction (car only if Car waves is on, drops/plane under their
  usual tier gates, within the ped room and 12-vehicle cap). If none qualifies one line says so, and boats are
  not picked again for that zone until it moves materially or a new war starts.
- **Wanted backup with any partner**: needs at least one gang/local partner faction, not only gang-vs-gang; in
  **Target** role no wanted cops are adopted; see [Wanted backup](#wanted-backup).

## World-ped cap

Kerosene enforces a per-addon cap on owned world peds (spawned peds, vehicle/boat/air crews and adopted truce
police). Since World API 1.9 the host exposes it as `world_ped_limit`: the active **Settings > Advanced > Addon
Settings > Limits > Max World Peds** value (default 48, range 8..512, applied by the host immediately). Ped War
calls the getter each time the cap is read (war start, the menu info row, fallback wave room), so no stale
value is cached; a pre-init call or an implausible answer (outside 8..512, 0 for an invalid context) falls back
to the compiled `KEROSENE_MAX_WORLD_PEDS` (48), as do older World API hosts without the getter.

**Max total peds** (default 40, range 8..512) means "peds owned at once". At war start Ped War picks
`effective cap = min(Max total, worldPedLimit())`; the initial deployment and every reinforcement wave
(including car, air and transport crews) are clamped to it. Dead fighters are despawned by a batched worker
job 8 s after death, so their world-ped slots come back and a wave's room is
`min(max alive - alive, cap - owned live)`, where owned live excludes despawned peds. When a setting exceeds
the cap it logs `pedwar: capped by Kerosene limit L` (L is the live host limit, 48 by default), and the first
wave that has no room logs `pedwar: wave skipped: alive a/max m, owned o/cap c`. The effective cap is shown on
**Reinforcements > World ped cap** as `E peds (Kerosene limit L)`. If a spawn still returns `KEROSENE_LIMIT`, that wave
stops, a single warning is logged, and it is not retried.

## Logging

Every line is written through `api->log` with the `pedwar:` prefix, so `ViceHook.log` can be filtered:

- War start: settings (intensity, factions, formation, style, role, radius, mode, end condition, duration,
  waves, max alive, max total, cap, spawn near cover on/off, `pursue on/off (squad|individual, engage N m)`,
  `escalation on (step N min, tier s->max, upgrade on, aircraft on/off)`), the
  gang/model names chosen for each faction, each faction's sector angle plus anchor distance, and, with cover on,
  the enemy faction anchor each faction faces (`pedwar: spawn near cover on, faction f facing faction e anchor (d m)`).
  Sector angles are normalised to 0-360 before they are logged and used.
- Transport: the pick line, spawn, state, arrival/unload and summary lines listed under
  **Transport reinforcements**.
- Spawn batches: `pedwar: faction f spawned k, centroid d m from zone (o m off anchor, spread s m), cover requested|off`,
  where centroid and spread come from that batch's real `ped_info` positions and cover is only the *request* (the
  addon cannot see which method the engine used). Any attempt landing within 1.5 m of another living ped this war
  adds `pedwar: stacked spawn N`. The engine logs its own covered/open placement detail.
- Spawn balance (0.5.13): `pedwar: spawn: no safe place near faction f anchor; trying anchor s of 3 on its side (d m
  from zone centre)` when a faction or wave moves to an alternative anchor, the skip and wave-stop warnings as
  before, `pedwar: spawn: no safe place for the last n of m ped(s) of faction f wave; wave ended, anchor not cooled
  down`, `pedwar: spawn: deployed short: ...` (and the corner note `Ped War: side deployed short: ...`), and
  `pedwar: wave skipped: ...` when Max alive or the ped cap leaves no room (unchanged).
- Player-impact checks, once per war: `player_side_relation` result code per side, and the note that the
  World API has no ped current-target getter (so player-targeting cannot be measured directly).
- Every 5 s: alive/dead per faction plus `police alive/dead` (the pseudo-faction of law recruits when the war has
  no law plan), total spawned, pushes, waves, cars active/sent, the player's wanted
  level, `pursuing P, engaged E, catch-ups C`, and, with escalation on, `tier T`. Each live aircraft logs
  `pedwar: air N alt a m dist d m pilot ok/dead`.
- Once per war: why the first wave had no room (`pedwar: wave skipped: alive a/max m, owned o/cap c`). Each
  stalemate push logs `pedwar: stalemate push #n after s s without deaths`.
- Cars: `car wave N: k car(s) for faction f`, one line per spawn (`car N (<model>, faction f, crew c) spawned
  on road node d m from zone`), the driver gate (`car N: driver ok|none after s`), state transitions, a
  `car N: arrival d m to goal` line every 5 s while driving, `car N: arrived|gave up after s (re-issues r, best d m)`
  and `car N: unloaded n/c`.
- Escalation (0.3.0): `pedwar: escalation tier N (weapons X, vehicles Y)` on each tier change, plus
  `pedwar: escalation upgrade: queued N fighters for tier T (re-arming N at a time, 0.5 s apart; new spawns,
  resupply and no-weapon repairs go first)` when existing fighters are upgraded (0.5.13-dev: paced, coalesced).
  Tier-4 gang accuracy (0.5.13-dev): one `accuracy boost: tier 4 raised N living gang fighter(s) to 75-88
  (Assault/Cover) / 60-70 (Stand); F call(s) failed` line when the mid-war sweep first runs out of work (not one
  line per ped); N and F are that first completed sweep's successes and failures (later returning-tier raises are
  not added; `ped_accuracy ok/failed` in the summary counts every call).
  The war summary adds `kept old gun K` for finite-ammo fighters left on their old tracked gun (a failed or
  skipped upgrade; a landed upgrade counts in `upgrades U`). Per-fighter worker lines: `escalation upgrade: type
  T new gun H at loadout landed, N round(s) tracked by hash (same gun re-budgeted; no second gun added | same gun
  removed, given again and re-budgeted | old gun removed before the give, confirmed gone by read-back | old gun
  removal not confirmed; it may stay in the inventory untracked | old gun stays in inventory untracked);
  confirmed in hand | ; not yet in hand, delayed check queued`, `escalation upgrade: type T new gun H delayed
  check: confirmed in hand | still not in hand after one re-equip ...`, `escalation upgrade: type T kept old gun O
  at N round(s) after the new tier give failed | tracking failed ... rc R`, and (old gun could not be given back
  either) `escalation upgrade: type T old gun O not re-given (rc R) after the new tier give failed (...);
  carry-over repair capped at N round(s), no launcher: new loadout landed and tracked | gun given but its tracking
  did not read back | melee fallback only (no-when-empty repair not needed) | nothing in hand; budgeted no-weapon
  repair queued`; unconfirmed
  tracked-gun re-equips log `tracked gun H was not in hand; re-equipped it (confirmed in hand; the give hands
  back one round outside the tracker)` (rate limited) or `tracked gun H could not be re-equipped; repairing to
  the <loadout> give loadout with R round(s) kept`; exhausting a fighter's repair budget logs once
  `fighter F still has no weapon in hand after 3 repair episode(s); stopping automatic gun gives (one melee
  attempt at most)` (warning), and the UNSUPPORTED weapon-0 read above logs once per ~10 s
  `weapon 0 read is UNSUPPORTED for a fighter without the ARMED flag (...); treating it as armed`.
- Aircraft (0.3.0): one line per spawn (`pedwar: air N (<model>, faction f) spawned at d m, alt a m`), a
  `pedwar: air N lost (...)` line when one is removed (0.5.3: one line per aircraft; `lost (shot down)` when AA
  gunners were assigned and it was destroyed, `lost (destroyed)` otherwise, low-altitude removals separately),
  a rappel line, and the 5 s status line above. AA crew changes log `aa: faction f assigns k gunners vs air N`
  only when the set of gunners changes; `air N left the AA range` logs once per loss of target.
- Finite ammo (0.5.5): `pedwar: ammo: finite, budget B rounds per fighter, when empty: melee|retreat|resupply`
  at war start (or one `pedwar: ammo: Finite Ammo is on but this Kerosene has no ped_ammo_set; ammo stays infinite
  this war` line when the API is missing); `pedwar: ammo: fighter N empty (faction F) -> melee|retreat|resupply`
  once per empty episode; `pedwar: ammo: ped_ammo_set(FINITE|FINITE|STRIP, B rounds) failed rc R; fighter stays
  infinite` (other failures; rc 3 prints `skipped rc 3 (KEROSENE_BAD_HANDLE: ped is gone or not owned)` instead,
  because rc 3 only means the ped is gone, dead or not owned, not an infinite-ammo verdict), `skipped: nothing in
  hand (rc R)` and `pedwar: ammo: untrack (ped_ammo_set without FINITE) failed rc R` are rate limited
  to at most one warning per 10 s per reason, and a `KEROSENE_UNSUPPORTED` answer on a set is logged once per
  session. The 5 s telemetry line adds `ammo empty N, resupplied M (budget B)` and the war-end summary adds
  `pedwar: ammo: budget B rounds, empty N, resupplied M` when the war started with Finite Ammo on.
- Launchers (0.5.13-dev): rate-limited (10 s, shared budget) `pedwar: launcher: ...` lines: `faction F fighter
  armed with launcher H` (arm verdict), `faction F AA gunner has launcher H in hand -> aircraft` / `faction F
  fighter has launcher H in hand -> vehicle (D m)` (target kind when the launcher is confirmed in hand), `faction F
  fighter's launcher H is not in hand; queued a re-equip`, `faction F fighter's launcher H confirmed in hand`,
  `resupply returned launcher H to a faction F fighter`, `resupply of launcher H for a faction F fighter failed rc
  R; role kept, retried`; the `aa: faction F assigns N gunners vs air A` line shares the same rate limit and
  `aa: faction F keeps N gunners, now vs air A` logs an aircraft switch without a crew change. The war summary adds
  `pedwar: launchers: assignments N, confirmed N, aircraft orders N, vehicle orders N, foot orders N, re-equip
  orders N, launcher resupplies N, dry skipped N, role ends N, arm fails N` (foot orders = passes where a
  confirmed launcher fighter had no vehicle in range and fell back to normal targeting; dry skipped = dry launcher
  fighters that went to When Empty; role ends = launcher roles ended on a living fighter; arm fails = anti-air arm
  jobs that reported no tracked launcher). A war with empty fighters also logs `pedwar: ammo: resupply outcomes:
  queued Q, succeeded S, failed F, died before refill D`.
- Wanted alliance and hostile-to-player probe (0.5.13-dev): transitions are logged once each (`pedwar: alliance:
  gang factions become the player's companions (wanted W, score S, heat H, role R); ...` and `pedwar: alliance: off,
  wanted state cleared (...); role relations restored`), a player ped change is logged, and each war logs the start
  line or `alliance: player not wanted at war start`. With World API 1.14 `ped_targets_player` the probe logs at
  most one line per 10 s: `pedwar: hostile: faction F role R targets the player at D m; ...` with how it was handled
  (`normal target`, `hold order`, or `side and player relation re-applied, not re-tasked (in a vehicle|aa gunner|ammo walk-back|pending arm/resupply)`, logged on its own 10 s throttle),
  the wanted text, side against expected side, age and spawn kind, alliance and truce flags, and `correction did not
  hold` on a repeat detection; police (law factions, truce police, wanted cops) and animals are never probed or
  re-tasked, a busy fighter keeps his side and player relation re-applied without a task change, and a probe never cancels a run-back, resupply or launcher arm. Since ABI 1.15 the line also carries the real distance and
  `hurt by player yes|no|unknown`, the correction says `tasks cleared`/`clear failed`/`no task clear` + `order next
  tick`, a retaliation window logs `retaliation window, not corrected`, each war logs `api 1.15 missing: ...` or
  the present calls, and the summary adds `hostile follow-up: hurt by player N, retaliation windows N, retaliation
  holds N, clears ok N, failed N, re-orders next tick N; forget ok N, refused (unsafe) N, failed N`; the alliance line ends `correction did not hold N, held
  after correction N` (the second counts corrections whose back-off expired and the next probe was clean). New wave/relocate fighters get their army side (or truce holdout side) right after spawn on the worker, so they never wait in the game's default group for a UI tick. Summary line: `pedwar:
  player alliance: on N, off N; hostile to player: detected N (Watching N, Join faction A N, Target N), corrected N,
  hold orders N, not corrected (vehicle/aa/ammo busy) N, correction did not hold N`. The telemetry line carries
  `ally 0/1 hostile D/C`.
- No-weapon fallback (0.5.11-dev, refined 0.5.12-dev): `pedwar: armed: no weapon in hand after <step>; trying
  the T0 give loadout` (or `giving the melee fallback`, or `no ped_give_weapon to fall back on, normal fight
  orders stay`), `pedwar: armed: fighter had no weapon in hand; gave the melee fallback (baseball bat)`,
  `pedwar: armed: fighter has no weapon in hand and the melee fallback give failed rc R; it gets walk-to-target
  orders instead`, and per retarget pass with no-gun fighters `pedwar: armed: N no-gun fighter(s) ordered to
  fight (M melee fallback, U unarmed walking to target)`; each is rate limited to one line per 10 s. The 5 s
  telemetry line adds `no-gun N melee M unarmed U` (living fighters currently on the melee fallback bat /
  currently unarmed) and the war-end summary adds `pedwar: armed: no weapon in hand after arming T time(s);
  melee fallback given G, failed F` (T counts arm episodes that ended with nothing in hand, not the 10 s
  re-checks).
- Police truce (0.5.6-dev): the war-start settings line adds `police truce on (need K, holdouts H%)` or
  `police truce off` (and `police truce: skipped this war (...)` when the toggle was on but the war did not
  qualify); `pedwar: truce: N ambient police in the area (need K): F gangs pause, H holdouts keep fighting` on
  truce start; `pedwar: truce over after T s: ...` on truce end; `truce police: died|released (reason)` per truce
  police ped; relation failures log once per war. Since 0.5.9-dev the 1 Hz scan also logs, at most once per 10 s
  while a truce-armed war runs, `pedwar: truce: ambient law N (F on foot, V in vehicles) unadopted, P truce
  police live, need K, zone R m` (the unadopted ambient law count against the live adopted truce police). The 5 s
  telemetry line adds `truce A police P holdouts H ambient N` (N = the unadopted ambient law peds of the last
  scan) and the war-end summary adds `police truce: starts S, active T s, truce police killed K, released R,
  ambient peak M` (M = the highest N seen during the war) when the war started with the truce enabled.
- Moving war (0.5.7-dev): the war-start settings line adds `moving war on (follow mode only, spacing S s or D m,
  lead L m)` or `moving war off`; `pedwar: moving war: rolling at X m/s` when a rolling stretch starts and
  `pedwar: moving war off (reason)` when it ends (slow, player left the vehicle, fixed zone mode, teleport, ...);
  `moving skirmish N: <model> x2|A + B (faction A vs B, crew 3 each) ahead X m on road node`, `unload ordered`,
  `converted X/Y crew into fighters`, `car C (model) despawned (destroyed|behind|aged out|...)` and `done` per
  skirmish; while rolling a 5 s line `moving: speed X m/s, skirmishes N, sent T`; rate-limited skips for ped
  budget, vehicle limit, no rival pair, `moving: no road node ahead`, `moving: no road node 8-20 m from the first
  for the rival car` and a land-check hold-off. The war-end summary adds `moving skirmishes sent N, crews converted
  M, cars despawned K` when the war started with Moving war on.
- Wanted backup (0.5.8-dev, all-star since 0.5.12-dev): the war-start settings line adds `wanted backup on
  (radius R m, vehicle busters P%, end delay 5 s; wanted + score + heat states (wanted_state_get))` or the
  `wanted_get`-only form on older hosts, or `wanted backup off` (plus `wanted backup: skipped this war (reason)`
  when the toggle is on but the war or the World API does not qualify); `backup: adopted N law peds as wanted
  cops (...)`, `backup: wanted state (wanted W, score S, heat H look|unsupported): ...`,
  `backup: wanted cop died|released (reason)`, `backup: over after T s: wanted/heat state cleared (...), ...`,
  `backup: armed N busters (...)` and rate-limited `backup: ...` warnings. The 5 s telemetry line adds `backup A
  wanted W score S heat H cops C busters B` (`score` and `heat` print `n/a` when `wanted_state_get` is unavailable,
  `heat` prints `look` while the records are being looked for; 0.5.13 wanted alliance: `wanted_state_get` is read
  during every war, also without Wanted backup armed). The war-end summary adds
  `wanted backup: starts S, active T s, cops adopted A, killed K, released R, buster orders N` when the war
  started with it armed. 0.5.13: `backup: no partner can assist in this role (Target); wanted cops not adopted`
  once when the role leaves no partner to assist (in Target, and in Join faction A when no faction 0 is present, that
  is now only while the wanted alliance is not active), and one `recruit scan: N law peds left for wanted backup`
  per war while a backup window holds law recruits back for the wanted cops.
- Toggle combinations (0.5.13-dev): `aircraft skipped: needs Escalation max tier 3+ (...)` once at war start
  when Aircraft is on but the war's Max tier is below 3; `police truce on (need N, holdouts P%, reserving up to K
  ped slots for truce police)` and `ped reserves: A slot(s) for truce police + B slot(s) for wanted cops = C of
  cap D (...)` at war start, `reserved for truce police` / `reserved for wanted cops` / `wave peds in flight`
  in `slotUsageText`, and `police truce off this war: needs N truce police, more than half the ped cap (C)` once
  when the truce need cannot fit the reserve. The
  trains-disabled warning reads `pedwar: trains are disabled (unsafe in this game build)` (single prefix).
  Boat fallback: `transport fallback: boat failed near the zone; car wave pick for faction F, tier T` (or the
  plane pick), or one `transport fallback: boat failed near the zone and no other transport is enabled and
  eligible for faction F (...)` line; boats are not picked again for that zone until it moves or a new war
  starts. No-weapon repair logs name the loadout given (`trying the T3 give loadout`, `heavy-equivalent (T3)`).
- Crew models (0.5.12-dev): a rate-limited `pedwar: crew: faction F is <gender> but its model pool has no usable
  crew model; the crew keeps the category model` warning when a gender-restricted faction has no crew model for
  its pool and falls back to the category call; and a rate-limited `pedwar: crew: faction F crew model could not be
  used (rc N); using the category model` warning when the explicit crew-model spawn call failed (for example the
  crew model did not load) and that spawn was retried once with the category call - after that the faction uses
  the category call for the rest of the war.
- Recruits: `recruit N: adopted law|gang ped for faction f (ped_adopt|limited)` and
  `recruit N: released|died (reason)` with a stable per-war sequence number, plus one `recruit scan: ...`
  rejection tally per war from the first scan that finds any ped (it includes `law left for truce N`), and at most
  one `recruit scan: N law peds left for the police truce` per truce-armed war when ambient law peds are in the
  recruit radius (0.5.10-dev; those peds are counted and adopted only as truce police).
- War end: winner, end reason, duration, first death time, deaths per faction, `police A alive/D dead`, pushes,
  waves, `cars sent/arrived/gave up/unloaded`, `aircraft sent S, lost L, rappelled R`, `near cover: on|off`,
  `pursuit orders N, fights started M`, and with escalation on when the war started
  `max tier T, upgrades U, weapon gives ok/failed`, and once if any landed `T4 primary mix given: N primary(s)
  landed: assault rifle A, LMG L, marksman/sniper M, launcher R` (0.5.13-dev, per-war counts by weapon kind,
  not a line per fighter),
  plus `ped_accuracy` ok/failed, `blip_colour` ok/failed and the number of `wanted_clear` calls. The transport
  cleanup line is logged on every stop path.
- Pursuit (0.2.3): `pedwar: pursuit: faction f -> faction g (d m)` once per target change and
  `pedwar: pursuit cooldown faction f target g Ns (n failures)` once per cooldown.
- Every stop path (Stop, end condition, Effects Off, restart, Clean up now, shutdown): the cleanup line with
  peds, cars, aircraft, blips and sides reset.

## Known limits / World API gaps

- **Vehicles:** car waves need the World API vehicle extension (`find_road_spawn`, `road_node_toward`,
  `vehicle_prepare`, `vehicle_drive_to_ex`, `vehicle_wander`, `vehicle_info`, `vehicle_unload`). On a Kerosene
  without it the car rows are replaced by `Needs Kerosene with vehicle World API` and car waves never run.
- **Weapons:** escalation uses `ped_give_weapon` when the World API has it; without it fighters fall back to the
  engine's Basic/medium/Heavy `ped_arm_set` loadout for their tier, so exact per-tier guns need the newer header.
  In this game build `ped_arm_set` can leave a spawned ped with nothing in hand; the no-weapon fallback above
  (short re-verify, T0 give loadout, the melee bat, then walk-to-target orders) covers that. The ARMED flag
  comes from `IS_PED_ARMED(ped, 2)` and whether that split really means "gun" is unverified, so a "yes" is
  trusted but a "no" is never taken alone: "nothing in hand" comes from `ped_ammo_set`/`ped_ammo_get` answering
  `BAD_ARG` on the weapon in hand (Kerosene finding nothing held). Without `ped_ammo_get` a ped that only
  reads "not armed" stays unknown and keeps normal fight orders (no bat, no walk-to-target); a ped that really
  only carries melee may still be read as armed and keep it. The delay before the re-verify is a guess (the
  engine loadout give is known to land late, how late is unmeasured); if it still lands after the bat was
  given, the next rounds read or arm result clears the bat-only pin. The fallback and the walk-to-target
  orders are build-validated only, not verified in-game.
- **Finite ammo:** needs `ped_ammo_get` and `ped_ammo_set` (ABI 1.3). Without them the **Finite Ammo** row is a
  `Needs Kerosene with ped_ammo_set (ABI 1.3)` info row, one line is logged, and ammo stays infinite. Rounds are
  Kerosene's estimate (this build has no NPC ammo native), not the game's own count. Kerosene tracks one entry per
  ped (a new set replaces it) and its tracking cap counts tracked peds; the melee sidearm re-arm costs no extra
  track because the primary's track is replaced by the sidearm's.
- **Aircraft:** need `spawn_air_crew`, `air_task`, `ped_rappel` and `entity_height_above_ground`. Without them
  the aircraft rows show a requirement row and no aircraft are sent; everything else still runs.
- **Transport:** boats need `find_water_spawn`, `find_shore`, `spawn_boat_crew`, `boat_drive_to` and `boat_anchor`;
  drops need the aircraft calls plus `ped_parachute`/`ped_parachute_state`; landings also need
  `KEROSENE_AIR_LAND_RUNWAY`; trains need `spawn_train_crew`, `train_speed` and `places_near`. Each missing
  dependency turns its toggle into a `Needs newer Kerosene` info row. Trains are experimental: the API creates a
  mission train and checks `_HAS_TRAIN_LOADED` and `_IS_ENTITY_ON_TRAIN_TRACK`, but the game build can still
  crash on a spawned train, so the toggle is off by default and the addon logs each train step before calling it.
- **Plane seats:** `vehicles.txt` carries no seat-count metadata, so the >=4-seat plane list (`dodo`, `shamal`,
  `nimbus`) is the game-knowledge subset of its Planes category rather than a data-driven filter.
- **Crew models:** with a Mixed gender setting (or on hosts without the World API 1.12 `spawn_*_crew_model`
  calls) the crew model comes from a world category, so crews are the game's law/gang/ambient models for the
  faction type rather than the exact faction ped list used on foot. Since 0.5.12-dev a Female only / Male only
  faction spawns its vehicle, aircraft and boat crews with one model of that sex from its own filtered pool
  (driver and passengers together), so every crew member can share the same model. The gender used is the one
  snapshotted for the war (changing Faction gender mid-war takes effect next war). A faction whose filtered pool
  has no usable crew model (for example the standalone police side when the war has no law plan) logs a
  rate-limited `crew: ...` warning and keeps the category models. If the explicit crew-model spawn call itself
  fails without producing a vehicle (for example the crew model did not load in time), that spawn is retried once
  with the category call; if the category call then succeeds, the faction stays on the category models for the
  rest of the war (logged once per 10 s) and tries its explicit crew model again next war. Cap and other
  non-model errors are not retried. This failure path is build-validated only, not reproduced in-game.
- **Gender-restricted factions:** Female only / Male only (Factions page) filters each faction's pool by
  sex: gangs draw on their `g_f_m_*`/`g_m_*` models (Italian Mafia has no female flavour model in the catalogue,
  so its female pool is the generic female gang set), police on `s_f_x_*_policeambient_00`/`s_m_x_*` variants,
  locals on the `a_f_*`/`a_m_*` twins. Since 0.5.12-dev the same setting also picks the vehicle, aircraft and
  boat crew model (through `spawn_*_crew_model`), not just on-foot fighters. Animals ignore the setting. If a
  pool is empty after filtering, the faction falls back to mixed and logs it once.
- **Wanted restore:** the World API has no wanted-level setter, so the wanted level cannot be restored on
  stop; Ped War simply stops clearing it.
- **Catalogue API:** there is no ped-catalogue API, so faction model names are embedded and hashed in the
  addon with the game's 64-bit MurmurHash3 model-key algorithm.
- Safety cap is enforced at spawn time; lowering it during a running war does not despawn existing fighters.
- **Ped current target:** the World API exposes `ped_info` flags (including `IN_COMBAT`) but no current-target
  handle. Without World API 1.14 `ped_targets_player`, whether a spawned ped is targeting the player cannot be read;
  the addon logs that limitation once per war instead of guessing. With 1.14 the round-robin probe described above
  reads it (about two `ped_targets_player` calls per tick) and corrects friendly fighters who target the player;
  with ABI 1.15 `ped_clear_tasks` the old task is cleared before the new order (next tick), plus `player_ped`,
  `ped_hurt_by_player` and `player_side_relation_ex` for the player handle, the hurt probe and the one-way
  shootable relation. Whether the clear replaces the old task reliably in-game is unverified.
- **Hurt by player:** `ped_hurt_by_player` is sticky (the game's damage record is not cleared by the addon), so the
  addon only sees a 0 -> 1 change and the 15 s retaliation window is one-time per fighter. Near misses and splash
  damage the game does not attribute to the player are not seen. The whole retaliation default is isolated in
  `retaliationWindowHolds` and switched by `g_retaliationEnabled`.
- Animal flee (`TASK_FLEE_PED`) is deliberately never used: it crashes this game build.

## FAQ

### Is Ped War for GTA Online or GTA VI Online?

No. Ped War is a single-player, offline addon for the LarpCity GTA VI emulator, loaded through the Kerosene trainer.
It has no online or multiplayer features, makes no network connections, and is not affiliated with, endorsed by or
sponsored by Rockstar Games or Take-Two Interactive.

### Do I need Kerosene with the World API fork?

Yes, for full function. Ped War is built against the custom Kerosene World API fork (fork addon ABI 1.9, rebased on
upstream Kerosene 0.14.2-alpha). Stock Kerosene 0.14.2-alpha still accepts the addon, but its page then shows only
the World API requirement stub row and the addon stays inert. The easiest route is the
`PedWar-<version>-with-Kerosene-WorldAPI.zip` release zip, which bundles a Kerosene build from the pinned fork
commit.

### Which game build and emulator does Ped War target?

GTA VI Xbox Series build **1.0.2.1** on the **LarpCity** GTA VI emulator (LCP) with ViceHook, on Windows PC. Faction
model names and weapon hashes are embedded for that build; a different game build is not supported.

### How is Ped War different from Bodyguards+?

[Bodyguards+](https://github.com/atatotata/kerosene-bodyguards-plus) is a separate Kerosene addon that hires a
bodyguard squad which follows and fights for the player; it runs on stock Kerosene (addon ABI 1.2, no World API).
Ped War goes the other way: it gives you no guards, it spawns NPC factions that fight each other around you. The two
are separate `.asi` files and can be installed side by side; Ped War's ambient recruit and police-truce scans skip
the player's bodyguards and peds owned by other addons.

### Can I use Ped War with other Kerosene addons and mods?

Generally yes. Addons are separate `.asi` files, and Ped War puts fighters only on relationship sides it created
itself: game-owned groups are never touched, adopted peds are released with `ped_release` instead of despawned, and
other addons' peds are left alone. Keep in mind that Ped War budgets its own fighters, crews and cars against
Kerosene's limits (per-addon world peds: `Max World Peds`, default 48, range 8..512; and 12 vehicles at once), and that the more peds and vehicles are active at
once, the more work the game build has to do.

### Will Ped War cause lag or crashes?

Ped War can field up to **Max total peds** (default 40, range 8..512; the effective cap is also limited by the host's
**Max World Peds** setting, default 48, range 8..512) and up to 12 vehicles at once, so busy settings are heavy
for the game build. Spawning runs as small batches on Kerosene's worker fiber (at most 3 fighters per job), as do
arming and clean-up jobs, so the frame tick never waits on them; dead fighters are despawned after 8 s to free
world-ped slots. If
the game feels slow, lower **Intensity**, **Max total peds**, **Max cars alive** or turn off waves and aircraft. Save
your game first: trains are disabled since 0.5.4 because the train native faults in this build, and the police truce
(0.5.6-dev) has not been verified in-game yet.

### Where can I see what Ped War is doing?

Filter `ViceHook.log` for the `pedwar:` prefix. Every war logs its settings at start, periodic alive/dead telemetry
every 5 s, spawn, car, air and transport events, and a war-end summary. See [Logging](#logging).

## Troubleshooting

- **No Ped War page in the menu** - check that `Kerosene.asi` and `PedWar.asi` sit in the emulator's `mods\` folder
  next to `ViceHook.dll`, and that ViceHook is loading Kerosene (`ViceHook.log` should mention Kerosene). Addons
  show up under **Addons** in Kerosene's main menu.
- **The page says "Needs Kerosene with World API" or shows only a stub row** - you are running stock Kerosene
  0.14.2-alpha or another build without the World API fields. Use the `-with-Kerosene-WorldAPI` zip or update
  Kerosene to the World API fork. Do not run Kerosene's `update.bat` or installer while you use the bundled build:
  they replace `Kerosene.asi` with a stock release that has no World API and Ped War then shows the stub row again;
  the updater keeps a copy of the replaced file under `Kerosene-backup\`.
- **Rows that read `Needs newer Kerosene` or `Needs Kerosene with ped_ammo_set (ABI 1.3)`** - the Kerosene you run
  lacks that World API call. Only that feature is unavailable (the row is replaced by an info row); the rest of the
  war still runs. Trains read "Trains (disabled: unsafe)" since 0.5.4 and never run.
- **A wave is skipped or the log says `capped by Kerosene limit N` / `KEROSENE_LIMIT`** - the host's world-ped
  cap (`Max World Peds`, default 48) or the vehicle cap was reached, usually with dead fighters still awaiting
  their 8 s corpse clean-up or with another addon holding slots. The next wave retries; raise **Max World Peds**
  under Kerosene's **Settings > Advanced > Addon Settings > Limits** (range 8..512) or lower **Max total peds** /
  **Max cars alive** if it keeps happening. **Clean up now** (on the Ped War page) despawns everything Ped War owns.
- **Something goes wrong in game** - filter `ViceHook.log` for `pedwar:` and attach those lines to a bug report.

## Related projects

- [Kerosene World API fork (atatotata/Kerosene)](https://github.com/atatotata/Kerosene) - the host build Ped War is
  compiled against (`integrate/kerosene-0.15.6`).
- [Kerosene upstream (ACDevkit/Kerosene)](https://github.com/ACDevkit/Kerosene) - the free, open-source GTA VI
  trainer this addon plugs into; official site [kerosene.gg](https://kerosene.gg).
- [Bodyguards+](https://github.com/atatotata/kerosene-bodyguards-plus) - bodyguard squad addon for Kerosene.
- [Map ESP](https://github.com/atatotata/kerosene-mapesp),
  [Loot ESP](https://github.com/atatotata/kerosene-lootesp) and
  [Map ESP Contributor](https://github.com/atatotata/kerosene-mapcontrib) - other Kerosene addons by the same author.
- [ViceHook](https://github.com/0x000NULL/vicehook) - the script hook Kerosene and Ped War run on.
- [Ped War releases](https://github.com/atatotata/kerosene-pedwar/releases) and [CHANGELOG.md](CHANGELOG.md).

## Credits and legal

- Kerosene is by ACDevkit and the Kerosene contributors; the addon API is by NaVAWU. Kerosene is MIT-licensed, and
  the `-with-Kerosene-WorldAPI` zip bundles a build of the custom World API fork, not an official Kerosene release.
- ViceHook is by 0x000NULL (MIT), the script hook Kerosene runs on.
- Ped War is an unofficial, fan-made addon. It is not affiliated with, endorsed by or sponsored by Rockstar Games or
  Take-Two Interactive; GTA, Grand Theft Auto and GTA VI are trademarks of their respective owners.
- Ped War is for single-player story mode on the LarpCity GTA VI emulator only. It has no online or multiplayer
  features and makes no network connections.

## License

Ped War is MIT-licensed; see [LICENSE](LICENSE). Author: otattemita <otakun@outlook.com>.

The optional with-Kerosene release zip bundles Kerosene (MIT, [LICENSE-Kerosene](https://github.com/ACDevkit/Kerosene/blob/master/LICENSE)) built from the custom World API fork (ABI 1.9) rebased on upstream 0.14.2-alpha. It is not an official Kerosene build.
