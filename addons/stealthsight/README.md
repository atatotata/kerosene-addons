# Stealth Sight

Stealth Sight is a Kerosene addon for GTA VI (`StealthSight.asi`). It makes peds aim worse when they cannot
see their target well, and — experimentally — it can make a ped that loses sight of you stop and search the
last place it saw you instead of fighting on.

## What it does

When a ped is fighting you (part 1) or fighting another ped (part 2), the addon measures how well it can
see its target each frame, within a small per-frame budget:

- the game's own line-of-sight check first (`HAS_ENTITY_CLEAR_LOS_TO_ENTITY`);
- if the game says clear, up to three shape-test rays (head, chest, pelvis) give a cover fraction;
- distance (against the ped's own seeing range, floored at 40 m), night, and the average of the previous
  and next weather types reduce the score further.

The score scales the ped's accuracy down (never below 1, never above the ped's own original). If another mod
changes the ped's accuracy while we hold it, we adopt their value as the new original; on restore we leave
the ped alone unless the value is still the one we wrote. When sight returns, the original accuracy is put
back. "Turn Everything Off" in Kerosene also switches this addon's own toggles off.

The experimental lose/search (part 1 only, off by default) watches for a ped that has stayed blind to you
for a few seconds, is on foot, is not a mission/scripted or law ped, and is more than 6 m away while you are
not firing. It then clears the ped's tasks once and sends it to the last place it saw you. If it fights you
again within 3 seconds that counts as a failure; after two failures it is left alone.

## Defaults

Every feature is off by default. Weather and night effects are on (they only shorten sight), strength is 1,
hidden-seconds is 4, pairs radius is 60 m, most peds is 12. Settings are saved between sessions by Kerosene
when the API supports it.

Turn everything on in the "Stealth Sight" menu page, under "Peds fighting you" and
"Peds fighting each other". Nothing is installed, pushed or run by itself: build with `build.bat`.

## What's untested

Everything about tuning is a guess so far. The constants are named in one block in `src/core.cpp` and are
deliberately conservative because ray cost is unmeasured:

- ray endpoints (eye at origin+0.7 m; head/chest/pelvis at +0.7/+0.35/0.0 m over a mid-body origin) were
  only validated against `losEnt` in about 94% of 2001 probe samples; the game's own LOS answer always wins
  over the rays, and a small cover floor is kept when all rays are blocked but the game says clear;
- the crouch read in the probe was 1 in every row, so stance is not used at all;
- weather/night factors, the seeing-range distance falloff, and the lowered fire rate (50, restored to an
  assumed 100 — there is no getter) have never been measured against the game;
- whether a ped can actually be made to lose you has not been probed yet: lose/search is experimental and
  the reaction probe has not been run.

## Files

- `src/core.cpp` — natives, sight checks, the ray/LOS budget, and the only place that changes accuracy or
  fire rate. Every native is SEH-guarded; a faulting native is off for the session, logged once.
- `src/player.cpp` — part 1: peds fighting the player.
- `src/pairs.cpp` — part 2: peds fighting each other (other lane).
- `src/main.cpp` — addon entry points, menu, settings, tick order.
- `src/sight.h` — the shared contract between core and its two users. Do not edit it casually.

See `README.txt` for the short version and `THIRD-PARTY.md` for the vendored SDKs.
