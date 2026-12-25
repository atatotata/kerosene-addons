// Stealth Sight: the contract between the shared core and its two users.
//   core.cpp    natives, sight checks, the ray budget, and the ONLY place that changes a ped's accuracy or fire rate
//   player.cpp  part 1: peds fighting the player
//   pairs.cpp   part 2: peds fighting each other
//   calm.cpp    part 3: peds that are not fighting anyone notice you less when they can hardly see you
//   lights.cpp  how brightly lit a spot is at night (lamps.cpp: the lamp models)
//   native.h    guarded native calls for all of them
//   main.cpp    entry points, menu, settings, tick order: core::begin, lights, player, pairs, calm, core::end
// Everything runs on Kerosene's UI fiber. Nothing here may call GET_CURRENT_TARGET_FOR_PED: it crashed the game.
#pragma once
#include <cstdint>
#include "kerosene_addon.h"

namespace sight {

inline bool valid(KeroHandle h) { return h.a != 0 || h.b != 0; }
inline bool same(KeroHandle x, KeroHandle y) { return x.a == y.a && x.b == y.b; }

struct Settings {                 // every feature is off by default
    bool  playerOn = false;       // part 1: accuracy follows how well a ped sees you
    bool  playerLose = false;     // part 1, experimental: a ped that can't see you stops and searches the last place
    float loseAfter = 4.0f;       // seconds hidden before that
    bool  pairsOn = false;        // part 2: the same accuracy change between peds
    bool  fireRate = false;       // also lower the fire rate (no getter: put back to an assumed 100)
    bool  weather = true;         // weather and night shorten sight
    bool  lights = false;         // lamps, headlights, interiors and muzzle flash undo the night part of that
    bool  calmOn = false;         // part 3, experimental: calm peds ignore you while they can hardly see you
    float calmBelow = 0.25f;      // part 3: a sight score under this counts as hardly seen, 0.05..0.9
    float calmRadius = 40.0f;     // part 3: around the player, metres, 10..80
    float strength = 1.0f;        // 0..1: how much poor sight matters
    float pairsRadius = 60.0f;    // around the player, metres
    int   pairsMax = 12;          // observers handled at once, 1..32
    bool  debug = false;          // log each decision
};
extern Settings g_set;
extern const KeroseneApiV1* g_api;

namespace core {
// How well `observer` sees `target`.
struct Look {
    bool   known = false;         // false: not checked yet, or the natives didn't answer. Never treat as hidden.
    bool   blocked = false;       // the game's own line-of-sight check says no
    float  score = 1.0f;          // 0 hidden .. 1 in full view: cover x distance x weather x night (night eased by lit)
    float  distance = -1.0f;
    float  lit = 0.0f;            // how lit the target was, 0..1 (0 by day and with the setting off)
    double at = 0.0;              // when it was measured (now() seconds)
};
double now();
void begin();                     // once a frame, first: refreshes weather, night and the frame's budget
void end();                       // once a frame, last: runs the queue within budget, applies and restores effects

// Asks for a fresh look when the cached one is older than maxAge seconds. Cheap, call it every frame.
// urgent goes before the rest (part 1). The queue is shared, fair between observers, and bounded.
void want(KeroHandle observer, KeroHandle target, float maxAge, bool urgent);
Look look(KeroHandle observer, KeroHandle target);   // the cached answer

bool exists(KeroHandle ped);
KeroHandle playerPed();
// The player's ped_info, read at most once a frame and shared by every part (host ped_info is ~20 natives).
bool playerInfo(KeroPedInfoV1& out);
// One peds_near per tick: the host walk behind it calls natives per nearby ped (several ms), so player, pairs
// and calm take turns (resets in begin()). Returns true and takes this tick's slot when it is still free.
bool takeNearSlot();
bool night();                     // the clock says night (the same test the night factor uses)
// IS_PED_IN_COMBAT(ped, target), guarded. 1 / 0, or -1 when it can't be told. Counts against pairBudget().
int  fighting(KeroHandle ped, KeroHandle target);
int  pairBudget();                // fighting() calls part 2 may still make this frame

// Effects. Each source asks for a factor 0..1 of the ped's own accuracy; the lowest one wins. An ask lasts 1 second
// unless renewed, so a source that stops asking restores the ped by itself. core reads the original first (no
// original: no change), and on restore leaves the ped alone if someone else changed the value in the meantime.
enum class Source { Player = 0, Pairs = 1 };
void dim(KeroHandle ped, Source from, float factor);
void restoreAll();                // now: switched off, shutdown, player died
}  // namespace core

namespace player { void tick(); void stop(); int count(); }   // count: peds handled now, for the menu
namespace pairs  { void tick(); void stop(); int count(); }
namespace calm   { void tick(); void stop(); int count(); }   // stop: give every ped back its own reactions, now

namespace lights {
void tick();                      // once a frame after core::begin: spreads its scans over frames; idle by day or when off
void stop();                      // forget everything
// 0 dark .. 1 fully lit. who stands at pos. Never blocks; no answer counts as 0 (dark). Cheap: core calls it per look.
float lit(KeroHandle who, KeroVec3 pos);
int   count();                    // light sources known now, for the menu
}  // namespace lights

void logf(const char* fmt, ...);
}  // namespace sight