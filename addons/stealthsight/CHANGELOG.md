## Unreleased

- Rebuilt for Kerosene 0.15.6, World API 1.22: re-vendored include/kerosene_addon.h (ABI 1.22, SHA-256 1D251405...) and the ViceHook 0.38.1 SDK from Kerosene 0.15.6. No source changes; version stays 0.2.0.

# Changelog

## 0.2.0 — Lights at night and calm peds

- Compiled only, not tested in game: rebuilt for the Kerosene 0.15.0 fork (addon ABI 1.21, ViceHook SDK 0.33.0). It does not load on older fork builds (ABI 1.5 to 1.20), because the World API moved. Update Kerosene and all addons together.

Not tested in the game yet: this build has only been compiled, not run.

- New "Calm peds" section, off by default. A calm ped (one that is not fighting anyone) that can hardly see
  you ignores you while it is near you. How little it must see you is set by "Hardly seen below" (a sight
  score under 0.25 by default; 0.05 to 0.9). Only calm peds within "Calm radius" of you are affected (40 m by
  default; 10 to 80). While such a ped ignores you, it also ignores other things around it; that is a known
  side effect of how it works and it is untested. This is experimental.
- Aim penalties have no lower limits any more. Distance used to stop at 35%, cover at 15% and the whole score
  at 2%; now a ped at the edge of its seeing range, or with all of its sight rays blocked, gets the full
  penalty and should almost never hit. This changes fights that already used "Accuracy follows sight".
- New "Lights at night" toggle under General, off by default and needing "Weather and night" on. At night,
  when a target is near lamps, near headlights, indoors or has just fired, the target counts as lit and the
  night part of the sight score is eased toward no penalty. It never makes sight better than in daylight,
  weather still applies in full, and no aim penalty is floored, capped or softened. With it off, light
  changes nothing. It is an estimate only: lamp state and headlights are assumed
  on, and no game function reads the actual light level. Lamp models, radii and thresholds are untested
  guesses named in `src/lamps.cpp` and `src/lights.cpp`.
- Both halves are hooked in: the tick order is core, lights, player, pairs, calm, core. When only calm peds
  is on, the sight checks and their ray budget still run. Turning every feature off releases held calm peds
  and forgets the light sources; the same happens when the player dies and on addon shutdown. "Turn Everything
  Off" also switches the calm peds toggle off in the menu.
- Menu: new "Calm peds" section with the toggle and two sliders, and "Lights at night" under General. Every
  existing label, default and saved setting is unchanged. The calm radius slider is called "Calm radius" so
  it cannot collide with the pairs "Radius" setting.
- Status row and the 60 second summary now report calm peds held and light sources known. With the debug log
  on, the 5 second core debug line also shows the average light level of the looks scored since the last line.
- Calm peds and the light estimate have not been probed against the game yet. All timings and thresholds are
  untested guesses.

### Performance (0.2.0, compiled only, not yet tested in the game)

No setting, menu label or gameplay rule changed.

- Lights at night: pool snapshots are smaller (objects 4096 -> 1024 handles, vehicles 768 -> 256), the vehicle
  snapshot now runs every 2 s instead of 0.5 s, and the object and vehicle snapshots are kept off each
  other's frame and off their own classification slice. A car already tracked keeps being refreshed every
  0.25 s; a new lamp or car is picked up up to about 2 s later.
- Lights at night: `IS_PED_SHOOTING` is still read every frame for the player; the recently asked peds (up to
  48) are checked 12 per frame in turn, so each is looked at every 4th frame (about 0.13 s at 30 Hz). Flash
  timing (0.5 s full, 0.5 s fade) is derived from the last caught shot and is unchanged.
- Ped scans: pairs and calm read 2 peds' info per frame instead of 4 (part 1 stays at 4); a full scan pass
  takes proportionally longer before the new list swaps in. Calm keeps a separate one-per-frame slot for its
  hold check so a long scan cannot starve it.
- Lights debug line: adds the measured duration of the object and vehicle pool reads (average/max ms and
  how many reads were made in the window).
- Lights at night: map lamps are scanned from the object pool again, under the same demand gate as
  vehicles. A live lab probe (65 min) showed the pool does contain building light props after all, though
  only one kind (`prop_am_walllight_54a`, found in 16 samples near a building); streetlights have still never
  been seen in the pool. The object snapshot runs at most every 10 s while looks are being scored, backs off
  the same way as the vehicle snapshot (doubling up to 60 s when the read takes over 4 ms, reset on a fast
  read or when demand restarts), and is kept at least 0.5 s apart from the vehicle snapshot so one frame never
  pays both. Pool objects are classified 16 per frame against the compiled table in `src/lamps.cpp`; up to 256
  lit lamps are kept, dropped when gone, broken or out of range. Broken lamps count as not lit.
- Lights at night: the light scan is demand-driven. It runs only while looks are being scored (within 10 s
  of the last one); an idle session costs no natives at all. The vehicle pool is read every 10 s instead of
  2 s and the interval backs off (doubling, up to 60 s) when a read itself takes more than 4 ms, resetting
  on a fast read or when demand restarts. The lights debug line shows the lit lamp count, object pool size,
  object snapshot timing and object scan interval next to the vehicle pool, cars, vehicle read timing,
  tick timing and player lit/source.
- Slow-tick fix (scanfix): the host's `peds_near` walks the whole nearby list with several natives per ped and
  costs several milliseconds; player, pairs and calm were all calling it on the same tick and also spending
  their first `ped_info` reads on that same tick. Now the three scans sit on staggered 0.5 s grids (pairs 0.17 s,
  calm 0.33 s behind player), only one part may call `peds_near` per tick, and the `ped_info` reads start the
  frame after the `peds_near` call. The player's `ped_info` is read once a frame and shared by player and calm
  (was twice a frame). No detection, threshold, penalty or setting changed. A new breakdown line
  (`stealthsight: tick N ms: coreBegin=… lights=… player=… pairs=… calm=… coreEnd=… summary=…`) is logged
  when a tick takes 5 ms or more, at most once per 10 s.

## 0.1.1 — searches last, peds need a moment to react, no instant re-search

Not tested in the game yet: this build has only been compiled, not run. It follows up on a live 0.1.0
session log.

- A searching ped no longer fights again on a single clear look. It has to see you continuously for a
  moment first: 0.8 seconds at 25 m or more, falling to 0.2 seconds at 8 m or less. One look alone is
  never enough, and only looks taken after the search started count. A blocked look starts the moment
  over; a look the game cannot answer neither counts as seeing you nor adds time. If you fire while it
  sees you, it reacts at once. While it is reacting it stays in the search (accuracy is not touched).
- Searching peds now look around the last place they saw you. Once a ped is within about 3 m of that
  place, or has not got closer for about 4 seconds, it walks to up to three spots about 4–8 m around it
  (varied angles, one after another, with a short pause at each) instead of standing idle, and skips a
  spot it cannot reach in about 5 seconds. When the spots run out the search ends ("gave up") and the
  ped goes back to watching. This never uses where you are now, only where it last saw you. The 30
  second limit stays as a backstop.
- Fixed: when a ped came back to fighting you within 3 seconds of a search (still blind), the hidden
  timer was not reset, so the same ped could be sent searching again about a second and a half later.
  Every way a search ends now resets it.
- After any search ends on a ped (seen, failed, held then fought, gave up, the 30 second limit, it
  started fighting someone else, or it disappeared), that ped is left alone for 6 seconds before a new
  search can start on it. The cooldown is remembered while the ped is out of tracking too (bounded).
- If a searching ped starts fighting someone other than you (for example one of your bodyguards), it is
  sent no more walking tasks: the search ends at once with its own reason, checked about every 0.5 seconds.
- Debug logging: every search line carries the ped handle (same format as the pairs log), the search
  time, the distance, and, for the end line, one reason: `seen`, `fought_blind`, `held`, `gave_up`,
  `limit`, `other_fight` or `gone`. Search start, first sight (reaction begins) and end are logged. The
  60 second summary now reports how many searches started, how many are running, how many ended by each
  reason, and the mean length of ended searches. A ped that disappears mid-search, or the search
  feature being switched off (or the player dying, or the addon stopping), counts as `gone`, so starts
  always equal running plus ended.
- No accuracy or aim penalty was capped, floored or softened, no menu entry or default changed, and
  peds fighting each other (part 2) is untouched. All 0.1.1 timings are named, untested guesses in
  `src/player.cpp`.

### Review fixes

- A glimpse moves the search to the new spot: if a searching ped sees you again for a moment and then loses
  you, the walk and the look-around move to the newest last place it saw you instead of the older one.
- A ped does not give up while it sees you: giving up and changing look-around steps wait until it has lost
  you again.

## 0.1.0 — initial build (untested)

First build of Stealth Sight by atatotata (id `io.github.atatotata.stealthsight`).

- Shared sight core: game LOS first, then up to three budgeted rays (head/chest/pelvis) for a cover fraction,
  distance falloff from the ped's seeing range, and weather/night factors by weather-type hash. All tuning
  constants are named, untested guesses in one block in `src/core.cpp`.
- Part 1 (`src/player.cpp`): peds fighting the player within 120 m (nearest 12) follow sight with their
  accuracy; experimental lose/search sends a continuously blind ped to the last place it saw you, with a
  two-failure refusal list.
- Part 2 (`src/pairs.cpp`, other lane): peds fighting each other, bounded by radius, observer cap and the
  shared `fighting()` pair budget.
- Every native is SEH-guarded and logged once when faulted; unknown sight is never treated as hidden.
- Everything is off by default. The 60-second summary line reports peds handled, rays/frame avg+max,
  tick ms avg+max, active dims and lose attempts/returns.

Not tested in the game yet: all scoring constants, weather/night factors, the lowered fire rate, and
whether lose/search actually makes a ped drop you.

### Review fixes before first release

- Searching peds stay tracked after they stop fighting you (dead/gone, 160 m, or 30 s ends tracking), sees-you-again
  fights once, and failures/refusals are remembered per ped (bounded 64) after a ped leaves the candidate list.
- Candidates are scanned incrementally over 128 nearest peds; `fighting()` against the player never counts
  against the pair budget. Dimming requires a look under 2 s old and never applies while a ped is searching.
- A bodyguard fight refuses a search; "fired within the last 2 s" counts as firing while lose/search is on.
- Timings use the performance counter; debug logs one line every 5 s with totals; weather factors average
  prev/next; seeing range used is floored at 40 m; accuracy read-back is stored for ownership so a clamped
  write can never decay a ped; the pairs radius menu/clamp now use 10–150 m like pairs.cpp; "Turn Everything
  Off" now also switches this addon's own three toggles off.
