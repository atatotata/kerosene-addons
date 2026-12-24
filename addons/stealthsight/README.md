# Stealth Sight

Stealth Sight is a Kerosene addon for GTA VI (`StealthSight.asi`). It makes peds aim worse when they cannot
see their target well, can make a ped that loses sight of you stop and search the last place it saw you
instead of fighting on (experimental), and can make calm peds ignore you when they can hardly see you
(experimental). At night, an option makes nearby lit lamps, vehicle headlights, being indoors or just
having fired count as light.

## What it does

When a ped is fighting you (part 1) or fighting another ped (part 2), the addon measures how well it can
see its target each frame, within a small per-frame budget:

- the game's own line-of-sight check first (`HAS_ENTITY_CLEAR_LOS_TO_ENTITY`);
- if the game says clear, up to three shape-test rays (head, chest, pelvis) give a cover fraction;
- distance (against the ped's own seeing range, floored at 40 m), night, and the average of the previous
  and next weather types reduce the score further. None of these penalties has a lower limit: past its
  seeing range, or with every ray blocked, a ped's score is 0.

The score scales the ped's accuracy down (never below 1, never above the ped's own original). If another mod
changes the ped's accuracy while we hold it, we adopt their value as the new original; on restore we leave
the ped alone unless the value is still the one we wrote. When sight returns, the original accuracy is put
back. "Turn Everything Off" in Kerosene also switches this addon's own toggles off.

The experimental lose/search (part 1 only, off by default) watches for a ped that has stayed blind to you
for a few seconds, is on foot, is not a mission/scripted or law ped, and is more than 6 m away while you are
not firing. It then clears the ped's tasks once and sends it to the last place it saw you. When it gets
within about 3 m of that place (or stops getting closer for about 4 s) it looks around: it walks to up to
three spots about 4–8 m from that place, one after another, pauses about 1.5 s at each, and leaves a spot
it cannot reach in about 5 s for the next. When the spots run out it gives up and goes back to watching;
a 30 s limit is kept as a backstop. While searching it never fights on a single clear look: it has to see
you continuously for a moment (0.8 s at 25 m or more, falling to 0.2 s at 8 m or less), or react at once
if you fire while it sees you. If it fights you again within 3 seconds without having seen you, that counts
as a failure; after two failures it is left alone. After any search ends on a ped (seen, failed, held,
gave up, time limit, fighting someone else, or gone) that ped is left alone for 6 seconds. The search only
ever uses the last place it saw you, never where you are now. If it glimpses you and loses you again, the
search moves to the newest place it saw you: it walks there and looks around there. It never gives up or
changes its look-around step while it can see you.

### Lights at night

"Lights at night" (under General, off by default) needs "Weather and night" on. At night, a target's spot
counts as lit when it is near a lit lamp, near vehicle headlights, indoors, or just after a shot was fired.
Lamps are found by scanning the game's object pool for the models listed in `src/lamps.cpp`, and only while
looks are being scored. Streetlights have not been seen in the object pool in a live probe; the one lamp kind
that did appear there was a wall light (`prop_am_walllight_54a`). The table still covers every lamp model
from `objects.txt` in case others appear.
Light only eases the night part of the score toward no night penalty: it never makes a target easier to see
than in daylight, weather still applies in full, and no penalty is floored, capped or softened. With
the option off, light changes nothing. It is an estimate: headlights are assumed to be on, and no game
function reads the actual light level, so the lamp radii, cone, brightness and timing values in
`src/lights.cpp` and `src/lamps.cpp` are untested guesses. The light scans only run while a look is being
scored, so a session without fights costs nothing.

### Calm peds

"Calm peds notice you less [experimental]" (off by default) is for peds that are not fighting anyone. A
calm ped within "Calm radius" of you (40 m by default, 10 to 80) whose sight score for you is under "Hardly
seen below" (0.25 by default, 0.05 to 0.9) ignores you. While it is ignoring you it also ignores other
things around it; that is a known side effect of how it is done, and none of it has been tested in the game.
When calm peds is on alone, the sight checks and their per-frame budget still run. When you switch the
feature off, turn everything off, or the player dies, every held ped gets its own reactions back; the same
happens before the game API goes away when the addon shuts down.

## Defaults

Every feature is off by default. Weather and night effects are on (they only shorten sight), strength is 1,
hidden-seconds is 4, pairs radius is 60 m, most peds is 12, calm "Hardly seen below" is 0.25, calm radius is
40 m, Lights at night is off. Settings are saved between sessions by Kerosene when the API supports it.

Turn features on in the "Stealth Sight" menu page, under "Peds fighting you", "Peds fighting each other",
"Calm peds" and "General". Nothing is installed, pushed or run by itself: build with `build.bat`.

## What's untested

Everything about tuning is a guess so far. The constants are named in one block in `src/core.cpp` and are
deliberately conservative because ray cost is unmeasured:

- ray endpoints (eye at origin+0.7 m; head/chest/pelvis at +0.7/+0.35/0.0 m over a mid-body origin) were
  only validated against `losEnt` in about 94% of 2001 probe samples; the game's own LOS answer alone
  decides whether you are hidden; rays that are all blocked while the game says clear give the full aim penalty;
- the crouch read in the probe was 1 in every row, so stance is not used at all;
- weather/night factors, the seeing-range distance falloff, and the lowered fire rate (50, restored to an
  assumed 100 — there is no getter) have never been measured against the game;
- whether a ped can actually be made to lose you has not been probed yet: lose/search is experimental and
  the reaction probe has not been run. The search timings (reaction time, look-around spots, 6 s cooldown,
  0.5 s poll; named in `src/player.cpp`) are untested guesses too;
- calm peds and the light estimate have never been probed in the game. For lights, headlights are
  assumed on and no function reads light level; the headlight cone, interior brightness and flash timing
  are guesses named in `src/lights.cpp`. Lamps are scanned from the object pool while looks are scored, but
  a live probe only ever found one lamp model there (`prop_am_walllight_54a`); streetlights were not observed
  in the pool, so lamp coverage in real play is largely unmeasured. The calm peds thresholds and radius are guesses
  named in `src/calm.cpp`, and the side effect that a calm ped ignoring you also ignores other things
  around it is unmeasured.

## Files

- `src/core.cpp` — natives, sight checks, the ray/LOS budget, the light estimate in the score, and the only
  place that changes accuracy or fire rate. Every native is SEH-guarded; a faulting native is off for the
  session, logged once.
- `src/player.cpp` — part 1: peds fighting the player.
- `src/pairs.cpp` — part 2: peds fighting each other.
- `src/calm.cpp` — part 3: calm peds that notice you less.
- `src/lights.cpp` — Lights at night: how lit a target's spot is (0 to 1) from nearby light sources.
- `src/lamps.cpp` — lamp model table (280 models from `objects.txt`, with per-kind radius guesses), used by
  `src/lights.cpp` to recognise lamp objects in the game's object pool.
- `src/main.cpp` — addon entry points, menu, settings, tick order.
- `src/sight.h` — the shared contract between core and its users. Do not edit it casually.
- `src/native.h`, `src/lamps.h` — shared native guard and lamp interface.

See `README.txt` for the short version and `THIRD-PARTY.md` for the vendored SDKs.
