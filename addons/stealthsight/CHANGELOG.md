# Changelog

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
