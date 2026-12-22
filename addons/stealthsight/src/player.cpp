// Stealth Sight, part 1: peds fighting the player. Accuracy follows how well a ped sees you (core::Look), and the
// experimental lose/search makes a ped that stays blind to you for a while stop and go to the last place it saw you.
// Everything here is off by default; tick() returns at once while both features are off.
#include "sight.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cmath>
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
constexpr int    kScanInfoMax = 4;       // ped_info calls per frame while scanning, spread over frames (P4)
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

// ---- tracked candidates ----------------------------------------------------------------------------------------------
enum class LoseState { Watching, Searching, Refused };
struct Cand {
    H ped = KEROSENE_HANDLE_NONE;
    KeroVec3 lastSeen{};        // last position where it saw the player (recorded only while it saw you)
    bool     hasSeen = false;
    double   hiddenSince = -1;  // when continuous fresh blocking began; -1 = seeing you now
    LoseState lose = LoseState::Watching;
    double   searchedAt = 0;    // when the search task was issued
    bool     foughtAgain = false;  // ped_fight issued once for this episode
    int      failures = 0;      // failed searches; at kMaxFailures the ped is refused for good (while tracked)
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

Cand* findCand(H ped) {
    for (Cand& c : g_cands) if (sight::same(c.ped, ped)) return &c;
    return nullptr;
}
float dist3(const KeroVec3& a, const KeroVec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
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
        g_scanAt = now;
        if (!sight::g_api || !KEROSENE_API_HAS(sight::g_api, peds_near) || !KEROSENE_API_HAS(sight::g_api, player_pos)) return;
        KeroVec3 pp{};
        if (sight::g_api->player_pos(sight::g_api->context, &pp) != KEROSENE_OK) return;
        g_playerPos = pp;
        g_havePos = true;
        g_scanN = sight::g_api->peds_near(sight::g_api->context, pp, kScanRadius, g_scanBuf, kScanBuffer);
        g_scanNext = 0;
        g_scanPicked.clear();
        g_scanGuards.clear();
        g_scanDone = false;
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
            if (!existsH(c.ped)) continue;  // gone: drop
            if ((now - c.searchedAt) > kSearchLimit) continue;  // time limit: drop
            KeroPedInfoV1 info{};
            if (pedInfoOf(c.ped, info) && g_havePos && dist3(info.pos, g_playerPos) > kFarDrop) continue;  // far: drop
            next.push_back(c);  // still searching: keep tracking regardless of combat flags
        }
        // Nearest 12 of the fighting set (peds_near order is nearest-first; Searching carry-overs append last).
        // Searching peds go first so the cap never drops one half way through its search.
        std::stable_partition(next.begin(), next.end(), [](const Cand& c) { return c.lose == LoseState::Searching; });
        if (int(next.size()) > kMaxTracked) next.resize(kMaxTracked);
        g_cands.swap(next);
        g_guards = g_scanGuards;  // bodyguards from this completed scan (P8)
        g_scanDone = true;
    }
}

// Forget tracked candidates. `restore` is for player death/identity change and stop(): everything resets.
// Switching the features off does NOT restore here (P6): pairs may still be dimming the same peds, and the
// 1-second ask lapse in core puts our dims back by itself.
void resetTracked(bool restore) {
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
long long g_loseAttemptsP = 0, g_loseReturnsP = 0;  // read by main.cpp's summary line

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
            c.lose = LoseState::Watching;
            c.hiddenSince = -1;
            c.foughtAgain = false;
            c.failures = 0;
        }
        g_failures.clear();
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
    if (!pedInfoOf(g_player, pinfo)) { if (valid(g_player)) resetTracked(true); return; }
    if (!pinfo.alive) { resetTracked(true); return; }
    g_playerPos = pinfo.pos;
    g_havePos = true;

    if (g_set.playerLose) sampleFiring(g_player, now);  // IS_PED_SHOOTING is instant-only (P7)
    scanStep(now);

    const float maxAge = g_set.playerLose ? kLoseAge : kWantAge;
    for (Cand& c : g_cands) {
        if (!existsH(c.ped)) continue;  // gone mid-frame; the next scan drops it
        core::want(c.ped, g_player, maxAge, true);
        const core::Look lk = core::look(c.ped, g_player);

        // Record where it saw you, only while it sees you: that is the search destination.
        const bool sees = lk.known && !lk.blocked;
        if (sees && g_havePos) {
            c.lastSeen = g_playerPos;
            c.hasSeen = true;
            c.hiddenSince = -1;
            c.foughtAgain = false;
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

        // --- lose/search (experimental) ---
        if (c.lose == LoseState::Searching) {
            // Came back to fighting (against you) within the window? That search failed. Fighting is free
            // against the cached player (core P4), so a 0 answer here is a real "no longer fighting".
            const int f = core::fighting(c.ped, g_player);
            // Sees you again on a look measured AFTER we sent it: fight once (P2). A look stamped before
            // searchedAt proves nothing about the present.
            const bool seesNow = lk.known && !lk.blocked && lk.at > c.searchedAt;
            if (seesNow && !c.foughtAgain) {
                if (sight::g_api && KEROSENE_API_HAS(sight::g_api, ped_fight))
                    sight::g_api->ped_fight(sight::g_api->context, c.ped, g_player);
                c.foughtAgain = true;
                c.lose = LoseState::Watching;
                c.hiddenSince = -1;
                dbg("stealthsight: searching ped sees you again; ped_fight issued once");
            } else if (f == 1 && (now - c.searchedAt) < kSettle) {
                // combat may take a moment to end after the clear: not a failure yet
            } else if (f == 1 && (now - c.searchedAt) > kReturnWin) {
                c.lose = LoseState::Watching;  // the search held, and it found the fight again later
                c.hiddenSince = -1;
            } else if (f == 1) {
                // Came back to fighting on its own within 3 s, still blind: a failed search (P2).
                noteFailure(c.ped, now);
                ++g_loseReturnsP;
                c.failures = failuresOf(c.ped);
                c.lose = c.failures >= kMaxFailures ? LoseState::Refused : LoseState::Watching;
                if (c.lose == LoseState::Refused)
                    sight::logf("stealthsight: ped gave up twice after lose/search; not trying again on it");
                dbg("stealthsight: ped fought again %d time(s) after search; state now %d",
                    c.failures, int(c.lose));
            } else if ((now - c.searchedAt) > kSearchLimit) {
                c.lose = LoseState::Watching;
                c.hiddenSince = -1;
                dbg("stealthsight: search time limit reached; watching again");
            }
            continue;
        }
        if (c.lose == LoseState::Refused) continue;
        if (!c.hasSeen || c.hiddenSince < 0) continue;
        if ((now - c.hiddenSince) < double(g_set.loseAfter)) continue;
        if (!lk.known || !lk.blocked || (now - lk.at) > double(kLoseAge)) continue;  // continuous FRESH blocked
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

        // Clear its tasks, then walk to the last place it saw you. One task per episode: the state machine
        // refuses to re-enter until it has seen you again or the return window passed.
        callVoid(kClearTasks, "CLEAR_PED_TASKS", toEntity(c.ped), BOOL(FALSE), BOOL(FALSE));
        if (sight::g_api && KEROSENE_API_HAS(sight::g_api, ped_go_to))
            sight::g_api->ped_go_to(sight::g_api->context, c.ped, c.lastSeen, kWalkSpeed);
        c.lose = LoseState::Searching;
        c.searchedAt = now;
        c.hiddenSince = -1;
        ++g_loseAttemptsP;
        dbg("stealthsight: ped blind for %.1f s at %.0f m; searching last seen", double(g_set.loseAfter), double(d));
    }
}

void stop() { resetTracked(true); g_seenOn = false; }

int count() { return int(g_cands.size()); }

}  // namespace player
}  // namespace sight
