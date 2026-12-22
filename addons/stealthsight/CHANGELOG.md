# Changelog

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
