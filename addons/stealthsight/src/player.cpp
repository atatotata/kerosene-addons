// Stealth Sight, part 1: peds fighting the player. Accuracy follows how well a ped sees you (core::Look), and the
// experimental lose/search makes a ped that stays blind to you for a while stop and go to the last place it saw you.
// Since 0.1.1 a searching ped walks to lastSeen, then looks around spots near it; it must see you continuously for a
// short reaction time before it fights again, and after ANY search ends it is left alone for a cooldown.
// Everything here is off by default; tick() returns at once while both features are off.
#include "sight.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <vector>

#include "nativecaller.h"  // ViceHook SDK: vh::invoke for the guarded reads and the one task clear below

// Lose/search counters live in sight:: below (main.cpp reads them for its 60-second summary line).

namespace {
using H = KeroHandle;  // KeroHandle is a global type (not in sight::)

// Native ids from third_party/vicehook/inc/natives.h.
constexpr uint64_t kIsShooting = 0x32F80E5ECB9E97D7ull;  // IS_PED_SHOOTING(ped)
constexpr uint64_t kPopType    = 0x492847A4521D779Dull;  // GET_ENTITY_POPULATION_TYPE(entity) -> Hash
constexpr uint64_t kClearTasks = 0xE9500D321E10C3EDull;  // CLEAR_PED_TASKS(ped, false, false)
constexpr uint64_t kExists     = 0xD1F0E9882BD42914ull;  // DOES_ENTITY_EXIST(entity)

// ---- tuning constants: untested guesses ----------------------------------------------------------------------------
constexpr float  kScanRadius  = 120.f;   // candidates are gathered this far around the player
constexpr int    kScanBuffer  = 128;     // peds_near buffer: look at 128 nearest, not 48 (P4)
constexpr int    kScanInfoMax = 4;       // ped_info calls per frame while scanning, spread over frames (P4); kept at
                                         // 4 in 0.2.0 perf (pairs.cpp and calm.cpp were cut to 2): part 1 is the
                                         // most latency-sensitive list, and scanning already costs at most 4 a frame
constexpr double kScanGap     = 0.5;     // seconds between scan starts
constexpr int    kMaxTracked  = 12;      // nearest candidates handled at once
constexpr float  kWantAge     = 0.3f;    // want() maxAge for the accuracy feature
constexpr float  kLoseAge     = 0.35f;   // want() maxAge while lose/search is on: "fresh blocked" must be fresh
constexpr double kDimFreshAge = 2.0;     // a cached look older than this never dims anything (P5)
constexpr double kFiringHold  = 2.0;     // "fired within this many seconds" counts as firing (P7)
constexpr float  kMinLoseDist = 6.f;     // never send a ped searching this close to you
constexpr double kSettle      = 1.0;     // combat may linger after the task clear; not judged before this
constexpr double kReturnWin   = 3.0;     // fighting again within this many seconds counts as a failed search
constexpr double kSearchLimit = 30.0;    // a Searching ped is untracked after this long no matter what (P1)
constexpr float  kFarDrop     = 160.f;   // a Searching ped farther than this from the player is untracked (P1)
constexpr int    kMaxFailures = 2;       // after this many failed searches, never try again on that ped
constexpr size_t kRefusedMax  = 64;      // bounded per-ped failure/refusal memory, survives leaving g_cands (P1)
constexpr int    kGuardsMax   = 16;      // bodyguard-flagged peds kept for the lose/search refusal (P8)
constexpr float  kWalkSpeed   = 2.5f;    // ped_go_to speed while searching

// ---- 0.1.1 search tuning: all untested guesses ----------------------------------------------------------------------
// Reaction: a searching ped must see you continuously for this long before ped_fight is issued, instead of on one clear
// look. Linear in distance: kReactFar at kReactFarDist and beyond, kReactNear at kReactNearDist and nearer.
constexpr double kReactFar       = 0.8;   // seconds, at kReactFarDist or more
constexpr double kReactNear      = 0.2;   // seconds, at kReactNearDist or less
constexpr float  kReactFarDist   = 25.f;  // metres
constexpr float  kReactNearDist  = 8.f;   // metres
constexpr double kReactMaxGap    = 0.6;   // clear looks further apart than this add no reaction time (looks ~0.35 s)
constexpr double kSearchCooldown = 6.0;   // s after ANY search ends on a ped: no new search on it for this long
constexpr size_t kCooldownMax    = 64;    // bounded per-ped cooldown memory, survives leaving g_cands (like kRefusedMax)
// Looking around lastSeen once the ped is there (or stuck): spots walked to one after another, never the player.
constexpr float  kArriveLastSeen = 3.f;   // within this of lastSeen the ped starts looking around instead, m
constexpr double kNoProgress     = 4.0;   // not closer to lastSeen for this long: look around instead, s
constexpr float  kProgressEps    = 0.5f;  // getting at least this much closer counts as progress, m
constexpr int    kLookPoints     = 3;     // spots around lastSeen, in order
constexpr float  kLookRMin       = 4.f;   // spot radius around lastSeen, metres (kLookRMin..kLookRMax)
constexpr float  kLookRMax       = 8.f;
constexpr float  kPointArrive    = 1.5f;  // within this of a spot counts as reached, m
constexpr double kPointPause     = 1.5;   // pause at each reached spot before moving on, s
constexpr double kPointTimeout   = 5.0;   // a spot not reached in this long is left for the next one, s
constexpr double kSearchPoll     = 0.5;   // ped_info poll while searching: other-fight check + position, s

// ---- SEH guards (file-local copy of core's pattern; a faulting native is off for the session, logged once) -------
uint64_t g_off[16];
int      g_offN = 0;
bool off(uint64_t id) {
    for (int i = 0; i < g_offN; ++i) if (g_off[i] == id) return true;
    return false;
}
bool usable(uint64_t id) { return !off(id) && nativeExists(id) != FALSE; }
void markOff(uint64_t id, const char* name) {
    if (off(id)) return;
    if (g_offN < int(sizeof g_off / sizeof g_off[0])) g_off[g_offN++] = id;
    sight::logf("stealthsight: native %016llX (%s) faulted; off for the session", (unsigned long long)id, name);
}
template <class R, class... A>
bool call(uint64_t id, const char* name, R* out, A... a) {
    if (!usable(id)) return false;
    __try {
        *out = vh::invoke<R>(id, a...);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        markOff(id, name);
        return false;
    }
}
template <class... A>
bool callVoid(uint64_t id, const char* name, A... a) {
    if (!usable(id)) return false;
    __try {
        vh::invoke<void>(id, a...);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        markOff(id, name);
        return false;
    }
}

Entity toEntity(H h) { return Entity{h.a, h.b}; }
// Handle fields for log lines, printed as %llx:%llx the way pairs.cpp does.
unsigned long long ua(H h) { return (unsigned long long)h.a; }
unsigned long long ub(H h) { return (unsigned long long)h.b; }
bool existsH(H h) {
    if (!sight::valid(h)) return false;
    BOOL b = FALSE;
    return call<BOOL>(kExists, "DOES_ENTITY_EXIST", &b, toEntity(h)) && b != FALSE;
}
bool pedInfoOf(H h, KeroPedInfoV1& out) {
    if (!sight::g_api || !KEROSENE_API_HAS(sight::g_api, ped_info)) return false;
    out.size = sizeof(KeroPedInfoV1);
    return sight::g_api->ped_info(sight::g_api->context, h, &out) == KEROSENE_OK;
}
void dbg(const char* fmt, ...) {
    if (!sight::g_set.debug) return;
    char buf[384];
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    sight::logf("%s", buf);
}

// Population type: 7/8 are mission/scripted peds. Unknown (native off or faulted) means refuse.
bool missionPed(H ped) {
    uint32_t t = 0;
    if (!call<uint32_t>(kPopType, "GET_ENTITY_POPULATION_TYPE", &t, toEntity(ped))) return true;
    return t == 7 || t == 8;
}
// Player firing: IS_PED_SHOOTING is true only for the instant of a shot, so it is sampled every frame while
// lose/search is on and "fired within the last 2 s" counts as firing. An unanswerable read also counts as
// firing, so we never send a ped searching while you might be shooting.
double g_lastFiredAt = -1e9;
bool   g_firingRead = false;  // did this frame's read answer
void sampleFiring(H player, double now) {
    BOOL b = FALSE;
    g_firingRead = call<BOOL>(kIsShooting, "IS_PED_SHOOTING", &b, toEntity(player));
    if (g_firingRead && b != FALSE) g_lastFiredAt = now;
}
bool playerFiring(double now) {
    return (now - g_lastFiredAt) <= kFiringHold;
}
bool firingUnknown() { return !g_firingRead; }  // not having fired yet is a known "no"

// Reaction time (0.1.1): how long a searching ped must see you continuously before it fights again. Linear from
// kReactFar at kReactFarDist and beyond down to kReactNear at kReactNearDist and nearer. Unknown distance: the long end.
double reactTimeFor(float d) {
    if (d < 0.f || d >= kReactFarDist) return kReactFar;
    if (d <= kReactNearDist) return kReactNear;
    return kReactNear + (double(d) - double(kReactNearDist)) * (kReactFar - kReactNear) /
                            double(kReactFarDist - kReactNearDist);
}

// ---- search accounting (0.1.1): cumulative since the addon loaded, never reset ---------------------------------------
// Every search that starts ends exactly once: starts == searching + sum(ended) holds at every moment. player::searchSummary
// formats this for main.cpp's 60 s summary line.
enum SearchEnd { kEndSeen = 0, kEndFoughtBlind, kEndHeld, kEndGaveUp, kEndLimit, kEndOtherFight, kEndGone, kEndCount };
const char* const kEndNames[kEndCount] = {"seen", "fought_blind", "held", "gave_up", "limit", "other_fight", "gone"};
struct SearchTally {
    long long starts = 0;               // searches started
    long long ended[kEndCount] = {};    // searches ended, by reason (see SearchEnd)
    double    durSum = 0.0;             // total length of the ended searches, s (for the mean)
    long long endTotal() const { long long n = 0; for (long long v : ended) n += v; return n; }
};
SearchTally g_tally;

// ---- tracked candidates ----------------------------------------------------------------------------------------------
enum class LoseState { Watching, Searching, Refused };
struct Cand {
    H ped = KEROSENE_HANDLE_NONE;
    KeroVec3 lastSeen{};        // last position where it saw the player (recorded only while it saw you)
    bool     hasSeen = false;
    double   hiddenSince = -1;  // when continuous fresh blocking began; -1 = seeing you now
    LoseState lose = LoseState::Watching;
    double   searchedAt = 0;    // when the search task was issued
    int      failures = 0;      // failed searches; at kMaxFailures the ped is refused for good (while tracked)
    float    lastDist = -1.f;   // latest known distance to the player (search log lines)
    // ---- 0.1.1 search state: reset at every search start and end ----
    double   reactAt = 0;           // lk.at of the first clear look of the current reaction chain; 0 = not reacting
    double   reactLastClearAt = 0;  // lk.at of the last clear look counted in that chain
    double   reactSpan = 0;         // continuous clear time counted from look timestamps, s
    int      reactLooks = 0;        // clear looks counted in the chain (one look alone never fights)
    bool     reactPaused = false;   // an unknown look came since the last clear look: the next gap adds no time
    double   reactLookAt = 0;       // lk.at of the last look processed while searching; starts at searchedAt
    float    reactDist = -1.f;      // distance of the latest clear look counted (sets the required reaction time)
    bool     arriveWalk = true;     // true: walking to lastSeen; false: looking around the spots
    float    bestDist = 0.f;        // closest to lastSeen so far while walking to it
    double   bestDistAt = 0;        // when bestDist last improved
    int      lookIdx = 0;           // index of the look-around spot being walked to
    bool     pausing = false;       // pausing at the spot just reached
    double   pauseEnd = 0;          // when that pause ends
    KeroVec3 stepPoint{};           // the spot of the current walk task (computed once, from lastSeen only)
    double   stepAt = 0;            // when the current walk task was issued
    double   pollAt = 0;            // next ped_info poll while searching
};
std::vector<Cand> g_cands;
H      g_player = KEROSENE_HANDLE_NONE;
double g_scanAt = -1e9;
KeroVec3 g_playerPos{};
bool   g_havePos = false;
std::vector<H> g_guards;  // bodyguard-flagged peds from the latest completed scan (P8)

// Failures and refusals live apart from g_cands so they survive a ped leaving combat (P1).
struct FailRec { H ped; int failures; double at; };
std::vector<FailRec> g_failures;
int failuresOf(H ped) {
    for (const FailRec& f : g_failures) if (sight::same(f.ped, ped)) return f.failures;
    return 0;
}
void noteFailure(H ped, double now) {
    for (FailRec& f : g_failures) {
        if (sight::same(f.ped, ped)) { ++f.failures; f.at = now; return; }
    }
    g_failures.push_back({ped, 1, now});
    while (g_failures.size() > kRefusedMax) {  // bounded: the oldest record drops first
        size_t old = 0;
        for (size_t i = 1; i < g_failures.size(); ++i) if (g_failures[i].at < g_failures[old].at) old = i;
        g_failures[old] = g_failures.back();
        g_failures.pop_back();
    }
}

// Search cooldowns (0.1.1): after ANY search ends on a ped, no new search is started on it for kSearchCooldown
// seconds. Kept apart from g_cands, like the failure memory above, so it survives the ped leaving and re-entering
// tracking; bounded (kCooldownMax), the record that expires first drops when a new one would overflow it.
struct CoolRec { H ped; double until; };
std::vector<CoolRec> g_cooldowns;
double cooldownOf(H ped) {
    for (const CoolRec& r : g_cooldowns) if (sight::same(r.ped, ped)) return r.until;
    return -1e9;
}
void startCooldown(H ped, double now) {
    const double until = now + kSearchCooldown;
    for (CoolRec& r : g_cooldowns) {
        if (sight::same(r.ped, ped)) { r.until = until; return; }
    }
    g_cooldowns.push_back({ped, until});
    while (g_cooldowns.size() > kCooldownMax) {
        size_t old = 0;
        for (size_t i = 1; i < g_cooldowns.size(); ++i) if (g_cooldowns[i].until < g_cooldowns[old].until) old = i;
        g_cooldowns[old] = g_cooldowns.back();
        g_cooldowns.pop_back();
    }
}

Cand* findCand(H ped) {
    for (Cand& c : g_cands) if (sight::same(c.ped, ped)) return &c;
    return nullptr;
}
float dist3(const KeroVec3& a, const KeroVec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// ---- 0.1.1 search walk helpers ----------------------------------------------------------------------------------------
// A look-around spot: on the ground kLookRMin..kLookRMax metres from lastSeen, at a per-ped rotated angle. Uses
// lastSeen only, never the player's current position.
KeroVec3 lookPoint(const KeroVec3& lastSeen, H ped, int i) {
    const double twoPi = 6.28318530717958647692;
    const double rot = double((ped.a ^ ped.b) % 360ull) * twoPi / 360.0;        // varied per ped
    const double ang = rot + 0.4 + double(i) * (twoPi / double(kLookPoints));   // spots spread around the circle
    const float r = kLookRMin + (kLookRMax - kLookRMin) * float((i * 37 + 11) % 100) / 100.f;  // varied radii
    KeroVec3 p = lastSeen;
    p.x += float(std::cos(ang)) * r;
    p.y += float(std::sin(ang)) * r;
    return p;
}
// Forget every piece of 0.1.1 search state (the walk task already issued is left as it is in the game).
void clearSearchState(Cand& c) {
    c.searchedAt = 0;
    c.reactAt = 0; c.reactLastClearAt = 0; c.reactSpan = 0; c.reactLooks = 0; c.reactPaused = false;
    c.reactLookAt = 0; c.reactDist = -1.f;
    c.arriveWalk = true; c.bestDist = 0.f; c.bestDistAt = 0;
    c.lookIdx = 0; c.pausing = false; c.pauseEnd = 0; c.stepPoint = KeroVec3{}; c.stepAt = 0; c.pollAt = 0;
}
// One search ended: tally, debug log (handle, duration, distance, reason), cooldown, state back to `next`.
// hiddenSince is reset here, so the hidden timer can never carry over into the state after a search.
void endSearch(Cand& c, double now, SearchEnd why, LoseState next) {
    const double dur = now - c.searchedAt;
    ++g_tally.ended[int(why)];
    g_tally.durSum += dur;
    dbg("stealthsight: search %llx:%llx end dur=%.2fs dist=%.1fm reason=%s",
        ua(c.ped), ub(c.ped), dur, double(c.lastDist), kEndNames[int(why)]);
    startCooldown(c.ped, now);
    c.lose = next;
    c.hiddenSince = -1;
    clearSearchState(c);
}
// Issue the walk task for look-around spot c.lookIdx. Called only on a step change, never per frame.
void goLookPoint(Cand& c, double now) {
    c.stepPoint = lookPoint(c.lastSeen, c.ped, c.lookIdx);
    c.stepAt = now;
    if (sight::g_api && KEROSENE_API_HAS(sight::g_api, ped_go_to))
        sight::g_api->ped_go_to(sight::g_api->context, c.ped, c.stepPoint, kWalkSpeed);
}
// Walk to the newest lastSeen from the start: used when a glimpse during a search moved it.
void goLastSeen(Cand& c, double now) {
    c.arriveWalk = true;
    c.bestDist = 1e9f;  // the next polled position sets it
    c.bestDistAt = now;
    c.lookIdx = 0;
    c.pausing = false;
    c.stepAt = now;
    if (sight::g_api && KEROSENE_API_HAS(sight::g_api, ped_go_to))
        sight::g_api->ped_go_to(sight::g_api->context, c.ped, c.lastSeen, kWalkSpeed);
}
// One frame of the searching walk (0.1.1). `pos` is a freshly polled ped position, or null when this frame has none.
// First the ped walks to lastSeen. Within kArriveLastSeen of it, or when it has not got closer for kNoProgress, it
// looks around instead of standing idle: up to kLookPoints spots around lastSeen, one after another, pausing
// kPointPause at each reached spot and leaving a spot not reached in kPointTimeout for the next. Tasks are issued
// ONLY on a step change. Every coordinate comes from lastSeen, never from the player's current position.
// Returns true when the spots have run out: the search is over ("gave up"), and no task is issued for that.
bool searchStep(Cand& c, double now, const KeroVec3* pos) {
    if (c.arriveWalk) {
        if (!pos) return false;
        const float d = dist3(*pos, c.lastSeen);
        if (d < c.bestDist - kProgressEps) { c.bestDist = d; c.bestDistAt = now; }
        if (d > kArriveLastSeen && (now - c.bestDistAt) < kNoProgress) return false;
        c.arriveWalk = false;  // arrived, or stopped getting closer: look around there
        c.pausing = false;
        c.lookIdx = 0;
        goLookPoint(c, now);
        return false;
    }
    if (c.pausing) {
        if (now < c.pauseEnd) return false;
        c.pausing = false;
        if (++c.lookIdx >= kLookPoints) return true;  // spots run out: gave up, no further task
        goLookPoint(c, now);
        return false;
    }
    if (pos && dist3(*pos, c.stepPoint) <= kPointArrive) {
        c.pausing = true;  // reached the spot: pause there, then move on
        c.pauseEnd = now + kPointPause;
        return false;
    }
    if ((now - c.stepAt) >= kPointTimeout) {
        if (++c.lookIdx >= kLookPoints) return true;  // never reached, and spots run out: gave up
        goLookPoint(c, now);
    }
    return false;
}

// The scan is incremental (P4): peds_near returns up to kScanBuffer nearest peds at once, but the ped_info
// reads — the expensive part — are spread a few per frame, and the new candidate list swaps in only when the
// pass completes. fighting(ped, player) is free against the cached player ped (core P4), so the whole near list
// is checked without the pair budget ever refusing a real candidate.
KeroHandle g_scanBuf[kScanBuffer];
uint32_t   g_scanN = 0;
uint32_t   g_scanNext = 0;
bool       g_scanDone = true;
std::vector<Cand> g_scanPicked;
std::vector<H>    g_scanGuards;

void scanStep(double now) {
    if (g_scanDone) {
        if ((now - g_scanAt) < kScanGap) return;
        if (!sight::g_api || !KEROSENE_API_HAS(sight::g_api, peds_near) || !KEROSENE_API_HAS(sight::g_api, player_pos)) return;
        if (!sight::core::takeNearSlot()) return;  // another part already ran peds_near this tick: try the next frame
        g_scanAt = now;
        KeroVec3 pp{};
        if (sight::g_api->player_pos(sight::g_api->context, &pp) != KEROSENE_OK) return;
        g_playerPos = pp;
        g_havePos = true;
        g_scanN = sight::g_api->peds_near(sight::g_api->context, pp, kScanRadius, g_scanBuf, kScanBuffer);
        g_scanNext = 0;
        g_scanPicked.clear();
        g_scanGuards.clear();
        g_scanDone = false;
        return;  // 0.2.0 scanfix: the ped_info reads start next frame, not on the peds_near frame itself
    }
    int budget = kScanInfoMax;
    while (budget > 0 && g_scanNext < g_scanN) {
        const H h = g_scanBuf[g_scanNext++];
        if (!sight::valid(h) || sight::same(h, g_player)) continue;
        --budget;  // one ped_info read spent
        KeroPedInfoV1 info{};
        if (!pedInfoOf(h, info)) {  // unknown: keep any existing entry
            if (Cand* old = findCand(h)) g_scanPicked.push_back(*old);
            continue;
        }
        if (!info.alive || info.kind != KEROSENE_KIND_PED) continue;
        if (info.flags & KEROSENE_PEDFLAG_BODYGUARD) {
            // Kept (bounded) so lose/search can refuse to stop a ped that is fighting your guards (P8).
            if (int(g_scanGuards.size()) < kGuardsMax) g_scanGuards.push_back(h);
            continue;
        }
        if (info.flags & KEROSENE_PEDFLAG_PLAYER) continue;
        if (!(info.flags & KEROSENE_PEDFLAG_IN_COMBAT)) continue;
        const int f = sight::core::fighting(h, g_player);  // free against the cached player (core P4)
        if (f == 0) continue;                              // definitely not fighting you: drop (P3)
        if (f < 0) {                                       // unknown: keep the existing entry, don't drop (P3)
            if (Cand* old = findCand(h)) g_scanPicked.push_back(*old);
            continue;
        }
        if (Cand* old = findCand(h)) {
            g_scanPicked.push_back(*old);  // carry lastSeen/hidden/failure state across scans
        } else {
            Cand c;
            c.ped = h;
            c.failures = failuresOf(h);  // remembered from an earlier fight
            if (c.failures >= kMaxFailures) c.lose = LoseState::Refused;
            g_scanPicked.push_back(c);
        }
    }
    if (g_scanNext >= g_scanN) {
        // Pass complete: swap in. Searching peds stay tracked even though they no longer fight you (P1) —
        // until dead/gone, far away, or the named time limit runs out.
        std::vector<Cand> next = std::move(g_scanPicked);
        g_scanPicked.clear();
        // The pass took several frames: take today's state, not the copy made when the ped was scanned.
        for (Cand& c : next)
            if (const Cand* live = findCand(c.ped)) c = *live;
        for (Cand& c : g_cands) {
            if (c.lose != LoseState::Searching) continue;
            bool kept = false;
            for (const Cand& old : next) if (sight::same(old.ped, c.ped)) kept = true;
            if (kept) continue;
            if (!existsH(c.ped)) { endSearch(c, now, kEndGone, LoseState::Watching); continue; }  // gone: drop, counted
            if ((now - c.searchedAt) > kSearchLimit) {  // time limit: drop (tick() normally gets here first)
                endSearch(c, now, kEndLimit, LoseState::Watching);
                continue;
            }
            KeroPedInfoV1 info{};
            if (pedInfoOf(c.ped, info) && g_havePos && dist3(info.pos, g_playerPos) > kFarDrop) {  // far: drop, counted
                endSearch(c, now, kEndGone, LoseState::Watching);
                continue;
            }
            next.push_back(c);  // still searching: keep tracking regardless of combat flags
        }
        // Nearest 12 of the fighting set (peds_near order is nearest-first; Searching carry-overs append last).
        // Searching peds go first so the cap never drops one half way through its search.
        std::stable_partition(next.begin(), next.end(), [](const Cand& c) { return c.lose == LoseState::Searching; });
        // endSearch only counts, logs, records the cooldown and resets that Cand: it never touches g_cands.
        if (next.size() > size_t(std::max(0, kMaxTracked))) {
            // Only fighting candidates can be cut here (Searching ones sit in front), but account for one if it ever is.
            const size_t keep = size_t(std::max(0, kMaxTracked));
            for (size_t i = keep; i < next.size(); ++i)
                if (next[i].lose == LoseState::Searching) endSearch(next[i], now, kEndGone, LoseState::Watching);
            next.resize(keep);
        }
        g_cands.swap(next);
        g_guards = g_scanGuards;  // bodyguards from this completed scan (P8)
        g_scanDone = true;
    }
}

// Forget tracked candidates. `restore` is for player death/identity change and stop(): everything resets.
// Switching the features off does NOT restore here (P6): pairs may still be dimming the same peds, and the
// 1-second ask lapse in core puts our dims back by itself.
void resetTracked(bool restore) {
    // Every search still running leaves tracking here without a game outcome: count it as gone before forgetting it,
    // so starts == ends + searching stays true (feature off, player death, stop, shutdown).
    const double now = sight::core::now();
    for (Cand& c : g_cands)
        if (c.lose == LoseState::Searching) endSearch(c, now, kEndGone, LoseState::Watching);
    g_cands.clear();
    g_guards.clear();
    g_scanPicked.clear();
    g_scanGuards.clear();
    g_scanDone = true;
    g_scanNext = 0;
    g_scanN = 0;
    g_player = KEROSENE_HANDLE_NONE;
    g_havePos = false;
    g_lastFiredAt = -1e9;
    if (restore) sight::core::restoreAll();  // put every dimmed ped back before we forget them
}

}  // namespace

namespace sight {

namespace player {

bool g_seenOn = false;  // last frame's feature state, for the one-time clears below (P6)

void tick() {
    const double now = core::now();
    const bool want = g_set.playerOn || g_set.playerLose;
    if (!want) {
        // Both features off: clear once on the transition, without restoreAll — pairs may still be dimming
        // these peds, and the 1-second ask lapse in core puts our dims back by itself (P6). A stale
        // hiddenSince can then never trigger an instant search when the features come back on.
        if (g_seenOn) { resetTracked(false); g_seenOn = false; }
        return;
    }
    g_seenOn = true;
    if (!g_set.playerLose) {
        // Lose/search turned off alone: forget lose state (and the failure list above it), keep the accuracy
        // candidates. Dimming is unaffected either way (P9: searching peds are never dimmed from part 1).
        for (Cand& c : g_cands) {
            // A search still running when the ped goes away is counted as gone ("gone", 0.1.1).
            if (c.lose == LoseState::Searching) endSearch(c, now, kEndGone, LoseState::Watching);
            c.lose = LoseState::Watching;
            c.hiddenSince = -1;
            c.failures = 0;
            clearSearchState(c);
        }
        g_failures.clear();
        g_cooldowns.clear();  // lose/search was switched off: no stale cooldown memory either
        g_lastFiredAt = -1e9;
    }

    // Player identity: a new or dead player ped drops all tracked state and restores every dim — including
    // pairs' dims; the player died, everything starts over. That is the spec'd restore behaviour, kept.
    const H cur = core::playerPed();
    if (!valid(cur)) { if (valid(g_player)) resetTracked(true); return; }
    if (!same(cur, g_player)) {
        if (valid(g_player)) resetTracked(true);
        g_player = cur;
    }
    KeroPedInfoV1 pinfo{};
    if (!core::playerInfo(pinfo)) { if (valid(g_player)) resetTracked(true); return; }  // read once a frame, shared with calm
    if (!pinfo.alive) { resetTracked(true); return; }
    g_playerPos = pinfo.pos;
    g_havePos = true;

    if (g_set.playerLose) sampleFiring(g_player, now);  // IS_PED_SHOOTING is instant-only (P7)
    scanStep(now);

    const float maxAge = g_set.playerLose ? kLoseAge : kWantAge;
    for (Cand& c : g_cands) {
        if (!existsH(c.ped)) {
            // Gone mid-frame: account for a running search as gone, then the next scan drops the ped.
            if (c.lose == LoseState::Searching) endSearch(c, now, kEndGone, LoseState::Watching);
            continue;
        }
        core::want(c.ped, g_player, maxAge, true);
        const core::Look lk = core::look(c.ped, g_player);
        if (lk.distance >= 0.f) c.lastDist = lk.distance;

        // Record where it saw you, only while it sees you: that is the search destination.
        const bool sees = lk.known && !lk.blocked;
        if (sees && g_havePos) {
            c.lastSeen = g_playerPos;
            c.hasSeen = true;
            c.hiddenSince = -1;
        } else if (lk.known && lk.blocked) {
            if (c.hiddenSince < 0) c.hiddenSince = now;
        } else {
            c.hiddenSince = -1;  // unknown: no effect, and it breaks the "continuous" chain honestly
        }

        // Accuracy follows sight, but only from a look under 2 s old (P5) — the cache keeps answers for 20 s,
        // and dimming from a stale one holds a ped down long after the picture changed. Never while Searching
        // (P9): a searching ped's accuracy is none of part 1's business. Unknown means no effect.
        if (g_set.playerOn && c.lose != LoseState::Searching && lk.known && (now - lk.at) <= kDimFreshAge) {
            float f = lk.blocked ? 0.f : lk.score;  // fresh blocked holds the low factor
            if (f < 0.f) f = 0.f;
            if (f > 1.f) f = 1.f;
            core::dim(c.ped, core::Source::Player, f);
        }

        if (!g_set.playerLose) continue;

        // --- lose/search (experimental, 0.1.1) ---
        if (c.lose == LoseState::Searching) {
            // Came back to fighting (against you)? That search failed. Fighting is free against the cached player
            // (core P4), so a 0 answer here is a real "no longer fighting".
            const int f = core::fighting(c.ped, g_player);

            // Reaction (0.1.1): a searching ped must SEE you continuously for reactTimeFor(distance) seconds before
            // ped_fight is issued, not on one clear look. Only looks measured AFTER searchedAt count, and each look
            // is used once (its timestamp moves when a new one is measured). The time is the sum of the gaps
            // between consecutive clear look timestamps, so it never runs while no new look arrives: one look alone
            // gives 0 s and can never satisfy it. A blocked look resets it; an unknown look neither counts as seeing
            // nor adds time (the gap across it is not counted).
            if (lk.at > c.reactLookAt) {
                c.reactLookAt = lk.at;
                if (!lk.known) {
                    if (c.reactAt > 0) c.reactPaused = true;  // unknown: pause the reaction clock, no reset
                } else if (lk.blocked) {
                    // Glimpsed you, then lost you again: lastSeen moved with the glimpse, so walk there instead of to
                    // the old place, and start the look-around over.
                    if (c.reactAt > 0) goLastSeen(c, now);
                    c.reactAt = 0; c.reactLastClearAt = 0; c.reactSpan = 0; c.reactLooks = 0; c.reactPaused = false;
                } else {
                    const float cd = lk.distance >= 0.f ? lk.distance : c.lastDist;
                    if (c.reactAt <= 0) {
                        // First clear look: the reaction begins here; its timestamp starts the clock.
                        c.reactAt = lk.at; c.reactLastClearAt = lk.at; c.reactLooks = 1; c.reactSpan = 0;
                        c.reactPaused = false; c.reactDist = cd;
                        dbg("stealthsight: search %llx:%llx first_sight dur=%.2fs dist=%.1fm react=%.2fs",
                            ua(c.ped), ub(c.ped), lk.at - c.searchedAt, double(cd), reactTimeFor(cd));
                    } else {
                        const double gap = lk.at - c.reactLastClearAt;
                        if (!c.reactPaused && gap > 0.0 && gap <= kReactMaxGap) c.reactSpan += gap;
                        c.reactPaused = false;
                        c.reactLastClearAt = lk.at;
                        ++c.reactLooks;
                        c.reactDist = cd;
                    }
                }
            }

            // Sees you long enough (two clear looks at the least), or you fired while it sees you: fight once (P2).
            const bool reacting = c.reactAt > 0;
            const bool firedWhileSeen = reacting && lk.known && !lk.blocked && lk.at > c.searchedAt && playerFiring(now);
            if (reacting && ((c.reactLooks >= 2 && c.reactSpan >= reactTimeFor(c.reactDist)) || firedWhileSeen)) {
                if (sight::g_api && KEROSENE_API_HAS(sight::g_api, ped_fight))
                    sight::g_api->ped_fight(sight::g_api->context, c.ped, g_player);
                endSearch(c, now, kEndSeen, LoseState::Watching);
                continue;
            }
            // While it is reacting (clear looks) the fight-again branches wait: it is not "still blind".
            if (f == 1 && !reacting) {
                const double el = now - c.searchedAt;
                if (el < kSettle) {
                    // combat may take a moment to end after the clear: not a failure yet
                } else if (el > kReturnWin) {
                    // the search held, and it found the fight again later
                    endSearch(c, now, kEndHeld, LoseState::Watching);
                    continue;
                } else {
                    // Came back to fighting on its own within 3 s, still blind: a failed search (P2).
                    noteFailure(c.ped, now);
                    c.failures = failuresOf(c.ped);
                    const bool refused = c.failures >= kMaxFailures;
                    endSearch(c, now, kEndFoughtBlind, refused ? LoseState::Refused : LoseState::Watching);
                    if (refused)
                        sight::logf("stealthsight: ped %llx:%llx gave up twice after lose/search; not trying again on it",
                                    ua(c.ped), ub(c.ped));
                    continue;
                }
            }
            if ((now - c.searchedAt) > kSearchLimit) {  // backstop: a search never lasts longer than this (P1)
                endSearch(c, now, kEndLimit, LoseState::Watching);
                continue;
            }

            // Walk to lastSeen, then look around spots near it. ped_info is polled at most every kSearchPoll
            // seconds; that poll is also where "fighting someone else" is checked (IN_COMBAT set while not
            // fighting you, e.g. a bodyguard): the search ends there and no further movement task is issued.
            KeroPedInfoV1 info{};
            const KeroVec3* pos = nullptr;
            if (now >= c.pollAt) {
                c.pollAt = now + kSearchPoll;
                if (pedInfoOf(c.ped, info)) {
                    if (f == 0 && (info.flags & KEROSENE_PEDFLAG_IN_COMBAT)) {
                        endSearch(c, now, kEndOtherFight, LoseState::Watching);
                        continue;
                    }
                    pos = &info.pos;
                }
            }
            // Never give up or change step while it is looking at you: a blocked look restarts the walk above.
            if (c.reactAt > 0) continue;
            if (searchStep(c, now, pos)) {  // spots run out: gave up, no further task, cooldown applies
                endSearch(c, now, kEndGaveUp, LoseState::Watching);
                continue;
            }
            continue;
        }
        if (c.lose == LoseState::Refused) continue;
        if (!c.hasSeen || c.hiddenSince < 0) continue;
        if ((now - c.hiddenSince) < double(g_set.loseAfter)) continue;
        if (!lk.known || !lk.blocked || (now - lk.at) > double(kLoseAge)) continue;  // continuous FRESH blocked
        if (now < cooldownOf(c.ped)) continue;  // 0.1.1: 6 s after ANY search ended on this ped, no new search
        KeroPedInfoV1 info{};  // read only once everything cheap has passed
        if (!pedInfoOf(c.ped, info) || info.in_vehicle) continue;              // on foot only (unknown: refuse)
        if (info.category == KEROSENE_CATEGORY_LAW) continue;  // never send law peds searching
        if (missionPed(c.ped)) continue;                        // mission/scripted or unknown: refuse
        const float d = lk.distance >= 0.f ? lk.distance : (g_havePos ? dist3(info.pos, g_playerPos) : -1.f);
        if (d <= kMinLoseDist) continue;
        // You fired recently (or the read never answered): hold off, try again next frame.
        if (playerFiring(now) || firingUnknown()) continue;
        // Fighting one of your bodyguards? CLEAR_PED_TASKS would stop that fight too (P8). -1 (can't be told)
        // refuses for now and retries; only a clean 0 from every guard lets the search proceed.
        bool busyGuard = false;
        for (const H g : g_guards) {
            if (core::fighting(c.ped, g) != 0) { busyGuard = true; break; }
        }
        if (busyGuard) continue;

        // Clear its tasks, then walk to the last place it saw you. The search is now bounded by the reaction, the
        // look-around and the 30 s backstop; the cooldown and failure memory keep it from restarting right away.
        callVoid(kClearTasks, "CLEAR_PED_TASKS", toEntity(c.ped), BOOL(FALSE), BOOL(FALSE));
        if (sight::g_api && KEROSENE_API_HAS(sight::g_api, ped_go_to))
            sight::g_api->ped_go_to(sight::g_api->context, c.ped, c.lastSeen, kWalkSpeed);
        clearSearchState(c);
        c.lose = LoseState::Searching;
        c.searchedAt = now;
        c.hiddenSince = -1;
        c.lastDist = d;
        c.reactDist = d;
        c.reactLookAt = now;  // only looks measured after searchedAt count for the reaction
        c.bestDist = dist3(info.pos, c.lastSeen);
        c.bestDistAt = now;
        c.stepAt = now;
        c.pollAt = now + kSearchPoll;  // first ped_info poll half a second in (info above is this frame's)
        ++g_tally.starts;
        dbg("stealthsight: search %llx:%llx start dur=%.2fs dist=%.1fm", ua(c.ped), ub(c.ped), 0.0, double(d));
    }
}

void stop() { resetTracked(true); g_seenOn = false; }

int count() { return int(g_cands.size()); }

// Cumulative search tally for main.cpp's 60 s summary (one formatted string; never reset, so "start == searching +
// ended" can be checked on every summary line). Every way a search can end, including a ped despawning or the
// feature going off, is counted exactly once.
int searchSummary(char* out, uint32_t cap) {
    if (!out || !cap) return 0;
    int searching = 0;
    for (const Cand& c : g_cands) if (c.lose == LoseState::Searching) ++searching;
    const long long ended = g_tally.endTotal();
    const double mean = ended > 0 ? g_tally.durSum / double(ended) : 0.0;
    return snprintf(out, cap,
                    "searches start %lld searching %d ended %lld [seen %lld fought_blind %lld held %lld gave_up %lld "
                    "limit %lld other_fight %lld gone %lld] mean %.1f s",
                    g_tally.starts, searching, ended, g_tally.ended[kEndSeen], g_tally.ended[kEndFoughtBlind],
                    g_tally.ended[kEndHeld], g_tally.ended[kEndGaveUp], g_tally.ended[kEndLimit],
                    g_tally.ended[kEndOtherFight], g_tally.ended[kEndGone], mean);
}

}  // namespace player
}  // namespace sight
