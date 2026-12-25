// Part 3: calm peds (not fighting anyone) notice the player less when they can hardly see them.
// No native sets a ped's seeing range, so the lever is SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped, TRUE): the ped
// stops reacting to ALL ambient events (gunfire, fights), not only the player. It is therefore held narrowly
// (two distinct fresh blind looks, unblocked, beyond 4 m, getter answered FALSE) and released at once on anything
// that says the situation changed, and only on the flag we set ourselves (getter must answer FALSE before we
// set it; we clear it unless the getter says it is already clear). Never GET_CURRENT_TARGET_FOR_PED. Accuracy, tasks and combat are never
// touched here.
#include "sight.h"

#include "native.h"  // guarded natives (windows.h with NOMINMAX, ViceHook SDK; false = no answer)

#include <cmath>
#include <cstdio>

namespace sight::calm {
namespace {

using H = KeroHandle;  // KeroHandle is a global type (not in sight::)
using sight::nat::call;
using sight::nat::callVoid;
using sight::nat::toEntity;

// Native ids from third_party/vicehook/inc/natives.h. Do not guess others.
constexpr uint64_t kExists     = 0xD1F0E9882BD42914ull;  // DOES_ENTITY_EXIST(entity)
constexpr uint64_t kPopType    = 0x492847A4521D779Dull;  // GET_ENTITY_POPULATION_TYPE(entity) -> Hash
constexpr uint64_t kGetBlock   = 0x0FCD5772D974C514ull;  // _GET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped) -> BOOL
constexpr uint64_t kSetBlock   = 0x9268240B607556B2ull;  // SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped, BOOL)
constexpr uint64_t kIsShooting = 0x32F80E5ECB9E97D7ull;  // IS_PED_SHOOTING(ped)
constexpr uint64_t kFreeAim    = 0x978EC2DA73983EE3ull;  // IS_PLAYER_FREE_AIMING_AT_ENTITY(player, entity)
constexpr uint64_t kHealth     = 0x158C3F087DC97878ull;  // GET_ENTITY_HEALTH(entity)
constexpr uint64_t kInAnyVeh   = 0xE2DA35F466854298ull;  // IS_PED_IN_ANY_VEHICLE(ped, ...)

// ---- tuning constants: untested guesses --------------------------------------------------------------------------
constexpr double kScanGap          = 0.5;   // seconds between scan starts
constexpr double kScanPhase        = 0.33;  // 0.2.0 scanfix: calm's scan grid sits this far behind player's and
                                            // pairs': the host's multi-ms peds_near walks never share a tick
constexpr int    kScanInfoMax      = 2;     // ped_info calls per frame at most for the scan (was 4; a 48-ped scan now
                                            // takes ~0.8 s at 30 Hz, so with more than ~30 peds near the next scan starts
                                            // right after the last one instead of resting until kScanGap)
constexpr int    kHoldInfoMax      = 1;     // ped_info calls per frame at most for hold verification (tryHold).
                                            // Separate from the scan budget so a back-to-back scan cannot starve holds;
                                            // calm's ped_info total stays <= 3 a frame.
constexpr int    kSnapCap          = 64;    // peds_near buffer (nearest first)
constexpr int    kScanMax          = 48;    // nearest snapshot entries read per scan pass (scan data)
constexpr int    kScanPedsCap      = 48;    // scan rows kept per pass (position + flags for nearby-fight checks)
constexpr int    kCandCap          = 16;    // candidates kept from a scan (nearest first)
constexpr int    kHeldCap          = 16;    // peds whose flag we may hold at once (bounded)
constexpr float  kRadiusMin        = 10.f, kRadiusMax = 80.f;   // calmRadius clamp, metres
constexpr float  kBelowMin         = 0.05f, kBelowMax = 0.9f;   // calmBelow clamp
constexpr float  kWantAge          = 0.4f;  // core::want maxAge: candidates non-urgent, held peds urgent
constexpr double kHoldLookAge      = 1.5;   // a look older than this never counts towards (or keeps) a hold
constexpr double kReleaseLookAge   = 2.0;   // a held ped's look older than this releases it
constexpr double kHysteresis       = 0.05;  // release at score >= calmBelow + this
constexpr float  kMinHoldDist      = 4.f;   // hold only beyond this distance; release at or under it, metres
constexpr int    kHoldLooks        = 2;     // different qualifying looks needed before holding
constexpr double kFireRelease      = 3.0;   // player fired within this many seconds: release
constexpr double kNoHoldAfter      = 5.0;   // after firing or wanted: no new holds for this long
constexpr float  kNearbyCombatDist = 25.f;  // another ped in combat within this of a held ped releases it, metres
constexpr int    kReleaseTries     = 3;     // tries at once when there is no later frame to retry in (setting off, shutdown)
constexpr int    kReleaseFrames    = 600;   // otherwise one try a frame, this many (~10 s): past that someone else keeps setting the flag
constexpr double kSummaryEvery     = 30.0;  // seconds between debug summary lines

// Release reasons (logs and the 30 s summary's holds by release reason).
enum Rel {
    kRelSeen = 0, kRelLookUnknown, kRelLookStale, kRelBlocked, kRelClose, kRelFired, kRelWanted, kRelCombat,
    kRelHealth, kRelVehicle, kRelAimed, kRelNearbyCombat, kRelPlayerGone, kRelPlayerChanged, kRelPlayerDead,
    kRelPlayerVehicle, kRelPlayerUnknown, kRelExistsUnknown, kRelHoldFailed, kRelOff, kRelStop, kRelGone, kRelGiveUp,
    kRelCount
};
const char* const kRelNames[kRelCount] = {
    "seen", "look_unknown", "look_stale", "blocked", "close", "fired", "wanted", "combat", "health", "vehicle",
    "aimed", "nearby_combat", "player_gone", "player_changed", "player_dead", "player_vehicle", "player_unknown",
    "exists_unknown", "hold_failed", "off", "stopped", "gone", "give_up"
};

struct ScanPed {            // one row of the latest completed scan (scan data)
    H        h{};
    KeroVec3 pos{};
    bool     inCombat = false;
    bool     inVehicle = false;
};
struct Cand {               // a calm candidate from the latest completed scan
    H        h{};
    KeroVec3 pos{};
    int      streak = 0;        // qualifying distinct looks in a row
    double   countedAt = 0.0;   // lk.at of the last look counted in streak
    double   firstAt = 0.0;     // lk.at of the first look of the streak (debug: how long blind)
};
struct Held {               // a ped whose event-blocking flag we set (this record IS the ownership)
    bool     active = false;
    bool     releasing = false;
    Rel      rel = kRelSeen;
    int      tries = 0;
    H        h{};
    double   heldAt = 0.0;
    float    score = 0.f, dist = -1.f, lit = 0.f;   // values at hold (shown when no current look answers)
    KeroVec3 pos{};                                  // last known position
    int      hpBase = -1;                            // health at hold; <= 0 = not known yet
};

// ---- state ---------------------------------------------------------------------------------------------------------
KeroHandle snap_[kSnapCap];
int    snapN_ = 0, snapIdx_ = 0;
bool   scanning_ = false;
double nextScanAt_ = 0.0, scanStartAt_ = 0.0;
bool   phaseSet_ = false;
ScanPed buildPeds_[kScanPedsCap]; int buildPedN_ = 0;
Cand    buildCands_[kCandCap];    int buildCandN_ = 0;
ScanPed peds_[kScanPedsCap];      int pedN_ = 0;
Cand    cands_[kCandCap];         int candN_ = 0;
Held    held_[kHeldCap];
H       pl_ = KEROSENE_HANDLE_NONE;  // the player ped this state belongs to
bool    on_ = false;                 // tick has run active since the last clear (for the one-time clear)
int     infoLeft_ = 0;               // ped_info calls left this frame for the scan (kScanInfoMax)
int     holdInfoLeft_ = 0;           // ped_info calls left this frame for tryHold (kHoldInfoMax)
double  lastShotAt_ = -1e9;          // last frame IS_PED_SHOOTING answered TRUE (or did not answer)
double  lastWantedAt_ = -1e9;        // last frame wanted_get was non-zero (wanted, or an error code)
double  windowStart_ = 0.0; bool windowInit_ = false;
long long holdsWin_ = 0;
long long relWin_[kRelCount] = {};

unsigned long long ua(H h) { return (unsigned long long)h.a; }
unsigned long long ub(H h) { return (unsigned long long)h.b; }

// 1 exists, 0 gone, -1 no answer (exists check unavailable: no entity native may follow).
int existsState(H h) {
    if (!valid(h)) return 0;
    BOOL b = FALSE;
    if (!call<BOOL>(kExists, "DOES_ENTITY_EXIST", &b, toEntity(h))) return -1;
    return b != FALSE ? 1 : 0;
}
bool pedInfoOf(H h, KeroPedInfoV1& out) {   // Kerosene API read, not an entity native
    if (!g_api || !KEROSENE_API_HAS(g_api, ped_info)) return false;
    out.size = (uint32_t)sizeof out;
    return g_api->ped_info(g_api->context, h, &out) == KEROSENE_OK;
}
bool usableApi() {
    return g_api && KEROSENE_API_HAS(g_api, peds_near) && KEROSENE_API_HAS(g_api, ped_info) &&
           KEROSENE_API_HAS(g_api, wanted_get);
}
float clampRadius() {
    float r = g_set.calmRadius;
    if (!(r >= kRadiusMin)) r = kRadiusMin;   // also catches NaN
    if (r > kRadiusMax) r = kRadiusMax;
    return r;
}
float clampBelow() {
    float b = g_set.calmBelow;
    if (!(b >= kBelowMin)) b = kBelowMin;
    if (b > kBelowMax) b = kBelowMax;
    return b;
}
float dist3(const KeroVec3& a, const KeroVec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
Held* findHeld(H h) {
    for (int i = 0; i < kHeldCap; ++i)
        if (held_[i].active && same(held_[i].h, h)) return &held_[i];
    return nullptr;
}
int heldCount() {
    int n = 0;
    for (int i = 0; i < kHeldCap; ++i) if (held_[i].active) ++n;
    return n;
}
const ScanPed* findScanPed(H h) {
    for (int i = 0; i < pedN_; ++i) if (same(peds_[i].h, h)) return &peds_[i];
    return nullptr;
}
bool inAnyVehicle(H h) {
    BOOL b = FALSE;
    if (!call<BOOL>(kInAnyVeh, "IS_PED_IN_ANY_VEHICLE", &b, toEntity(h), BOOL(FALSE), BOOL(FALSE), BOOL(FALSE)))
        return false;   // no answer: never read as yes
    return b != FALSE;
}
// Population type 7/8 is mission/scripted; unknown (no answer) refuses, as in player.cpp.
bool missionPed(H h) {
    uint32_t t = 0;
    if (!call<uint32_t>(kPopType, "GET_ENTITY_POPULATION_TYPE", &t, toEntity(h))) return true;
    return t == 7 || t == 8;
}

void clearTracking() {
    candN_ = 0; pedN_ = 0; buildCandN_ = 0; buildPedN_ = 0;
    scanning_ = false;
    nextScanAt_ = 0.0;
    phaseSet_ = false;
}
void clearState() {
    for (int i = 0; i < kHeldCap; ++i) held_[i] = Held{};   // releaseEveryone() already released them
    clearTracking();
    snapN_ = snapIdx_ = 0;
    scanStartAt_ = 0.0;
    pl_ = KEROSENE_HANDLE_NONE;
    on_ = false;
    infoLeft_ = 0;
    holdInfoLeft_ = 0;
    lastShotAt_ = -1e9; lastWantedAt_ = -1e9;
    windowStart_ = 0.0; windowInit_ = false;
    holdsWin_ = 0;
    for (int i = 0; i < kRelCount; ++i) relWin_[i] = 0;
}

// ---- release -------------------------------------------------------------------------------------------------------
void finishRelease(Held& d, double t, const char* note) {
    ++relWin_[int(d.rel)];
    if (g_set.debug) {
        core::Look lk = core::look(d.h, pl_);
        float sc = d.score, di = d.dist, li = d.lit;
        if (lk.known) { sc = lk.score; di = lk.distance; li = lk.lit; }
        if (note)
            logf("[calm] release %llx:%llx score=%.3f dist=%.1fm lit=%.2f reason=%s held=%.2fs %s",
                 ua(d.h), ub(d.h), sc, di, li, kRelNames[int(d.rel)], t - d.heldAt, note);
        else
            logf("[calm] release %llx:%llx score=%.3f dist=%.1fm lit=%.2f reason=%s held=%.2fs",
                 ua(d.h), ub(d.h), sc, di, li, kRelNames[int(d.rel)], t - d.heldAt);
    }
    d = Held{};
}
void goneDrop(Held& d, double t) {   // ped despawned while held: nothing left to set
    d.rel = kRelGone;
    finishRelease(d, t, "despawned");
}
// Only when trying again can not help: the setter is off for the session, or every retry is spent. Always logged.
void giveUp(Held& d, double t) {
    ++relWin_[int(kRelGiveUp)];
    logf("[calm] release FAILED %llx:%llx reason=%s held=%.2fs tries=%d; gave up, flag left as it was",
         ua(d.h), ub(d.h), kRelNames[int(d.rel)], t - d.heldAt, d.tries);
    d = Held{};
}

bool releaseSpent(const Held& d) { return d.tries >= kReleaseFrames || !nat::usable(kSetBlock); }

enum class Step { Done, Retry };

// Release = exists check, getter still TRUE, set FALSE, read back. Returns Retry on any failure (the caller
// counts tries while the ped exists and eventually gives up and logs it). Done clears the slot.
Step tryRelease(Held& d, double t) {
    // 1. exists check first: no entity native on a ped that may be gone
    const int ex = existsState(d.h);
    if (ex == 0) { goneDrop(d, t); return Step::Done; }
    if (ex < 0) {
        if (g_set.debug) logf("[calm] release %llx:%llx retry: exists check did not answer", ua(d.h), ub(d.h));
        return Step::Retry;
    }
    // 2. getter still TRUE: the flag is ours to clear (FALSE = someone else already cleared it, or never set)
    // No answer: the record says we set it, so clear it anyway rather than leave the ped deaf to everything.
    BOOL cur = TRUE;
    const bool curOk = call<BOOL>(kGetBlock, "GET_BLOCKING_OF_NON_TEMPORARY_EVENTS", &cur, toEntity(d.h));
    if (curOk && cur == FALSE) { finishRelease(d, t, "already clear"); return Step::Done; }
    // 3. set FALSE
    if (existsState(d.h) != 1) return Step::Retry;
    if (!callVoid(kSetBlock, "SET_BLOCKING_OF_NON_TEMPORARY_EVENTS", toEntity(d.h), BOOL(FALSE))) {
        if (g_set.debug) logf("[calm] release %llx:%llx retry: set FALSE did not answer", ua(d.h), ub(d.h));
        return Step::Retry;
    }
    // 4. read back
    const int ex2 = existsState(d.h);
    if (ex2 == 0) { finishRelease(d, t, "released, gone before read-back"); return Step::Done; }
    if (ex2 < 0) return Step::Retry;
    BOOL back = TRUE;
    if (!call<BOOL>(kGetBlock, "GET_BLOCKING_OF_NON_TEMPORARY_EVENTS", &back, toEntity(d.h))) {
        finishRelease(d, t, "set FALSE, read-back did not answer");
        return Step::Done;
    }
    if (back != FALSE) {
        if (g_set.debug) logf("[calm] release %llx:%llx retry: still set after FALSE", ua(d.h), ub(d.h));
        return Step::Retry;
    }
    finishRelease(d, t, nullptr);
    return Step::Done;
}

// Release everybody now (setting off, stop, player dead/changed/gone, player in a vehicle). LAST: no later frame will
// retry, so spend the tries here; otherwise a ped that is not confirmed released keeps its record for the next frame.
void releaseEveryone(Rel why, bool last) {
    const double t = core::now();
    for (int i = 0; i < kHeldCap; ++i) {
        Held& d = held_[i];
        if (!d.active) continue;
        if (!d.releasing) { d.releasing = true; d.rel = why; d.tries = 0; }
        bool done = false;
        for (int n = last ? kReleaseTries : 1; !done && n > 0; --n) {
            if (tryRelease(d, t) == Step::Done) done = true;
            else ++d.tries;
        }
        if (!done && (last || releaseSpent(d))) giveUp(d, t);
    }
}

// Every "release at once" condition for one held ped (exists was already verified this frame). The caller sets
// want(h, pl, kWantAge, true) before this so the look is as fresh as core can make it.
bool releaseReason(Held& d, double t, H pl, bool firedRelease, bool wantedRelease, Rel* why) {
    if (firedRelease) { *why = kRelFired; return true; }
    if (wantedRelease) { *why = kRelWanted; return true; }
    const core::Look lk = core::look(d.h, pl);
    if (!lk.known) { *why = kRelLookUnknown; return true; }
    if ((t - lk.at) > kReleaseLookAge) { *why = kRelLookStale; return true; }
    if (lk.blocked) { *why = kRelBlocked; return true; }   // behind a wall: the game handles it itself
    if (lk.distance >= 0.f && lk.distance <= kMinHoldDist) { *why = kRelClose; return true; }
    if (lk.score >= clampBelow() + kHysteresis) { *why = kRelSeen; return true; }
    // Ped state read fresh (the scan rows can be up to kScanGap old).
    if (core::fighting(d.h, pl) == 1) { *why = kRelCombat; return true; }
    if (inAnyVehicle(d.h)) { *why = kRelVehicle; return true; }
    int hp = 0;
    if (call<int>(kHealth, "GET_ENTITY_HEALTH", &hp, toEntity(d.h))) {
        if (hp <= 0) { *why = kRelHealth; return true; }
        if (d.hpBase <= 0) d.hpBase = hp;                 // baseline was unknown at hold: adopt the first read
        else if (hp < d.hpBase) { *why = kRelHealth; return true; }
    }
    BOOL aim = FALSE;
    if (call<BOOL>(kFreeAim, "IS_PLAYER_FREE_AIMING_AT_ENTITY", &aim, 0, toEntity(d.h)) && aim != FALSE) {
        *why = kRelAimed; return true;
    }
    // Scan data: this ped's own row, and any other ped in combat within ~25 m of it.
    KeroVec3 pos = d.pos;
    const ScanPed* row = findScanPed(d.h);
    if (row) {
        pos = row->pos;
        if (row->inCombat) { *why = kRelCombat; return true; }
        if (row->inVehicle) { *why = kRelVehicle; return true; }
    }
    for (int i = 0; i < pedN_; ++i) {
        const ScanPed& o = peds_[i];
        if (same(o.h, d.h) || same(o.h, pl)) continue;
        if (!o.inCombat) continue;
        if (dist3(o.pos, pos) <= kNearbyCombatDist) { *why = kRelNearbyCombat; return true; }
    }
    return false;
}

void heldStep(double t, H pl, bool firedRelease, bool wantedRelease) {
    for (int i = 0; i < kHeldCap; ++i) {
        Held& d = held_[i];
        if (!d.active) continue;
        if (!d.releasing) {
            const int ex = existsState(d.h);
            if (ex == 0) { goneDrop(d, t); continue; }
            if (ex < 0) {
                d.releasing = true; d.rel = kRelExistsUnknown; d.tries = 0;
            } else {
                core::want(d.h, pl, kWantAge, true);   // held peds are urgent
                Rel why = kRelSeen;
                if (!releaseReason(d, t, pl, firedRelease, wantedRelease, &why)) {
                    if (const ScanPed* row = findScanPed(d.h)) d.pos = row->pos;
                    continue;
                }
                d.releasing = true; d.rel = why; d.tries = 0;
            }
        }
        if (tryRelease(d, t) == Step::Done) continue;
        ++d.tries;
        if (releaseSpent(d)) giveUp(d, t);
    }
}

// ---- hold ----------------------------------------------------------------------------------------------------------
bool tryHold(Cand& c, double t, H pl, const core::Look& lk) {
    // Hold verification has its own ped_info slot (kHoldInfoMax), separate from the scan budget, so a long or
    // back-to-back scan cannot starve holds.
    if (holdInfoLeft_ <= 0) return false;   // checked first: no natives for a hold attempt we cannot afford
    // Exists check first, then the getter: only a clean FALSE (nobody else owns the flag) lets us hold.
    if (existsState(c.h) != 1) return false;
    BOOL other = TRUE;
    if (!call<BOOL>(kGetBlock, "GET_BLOCKING_OF_NON_TEMPORARY_EVENTS", &other, toEntity(c.h))) return false;
    if (other != FALSE) return false;   // answered TRUE: someone else owns this ped, leave it alone
    // Fresh ped state right before we change anything (the scan row can be up to kScanGap old).
    --holdInfoLeft_;
    KeroPedInfoV1 info{};
    if (!pedInfoOf(c.h, info)) return false;   // unknown: no hold
    if (!info.alive || info.kind != KEROSENE_KIND_PED) return false;
    if (same(c.h, pl)) return false;
    if (info.flags & (KEROSENE_PEDFLAG_PLAYER | KEROSENE_PEDFLAG_BODYGUARD | KEROSENE_PEDFLAG_IN_COMBAT)) return false;
    if (info.in_vehicle) return false;
    if (existsState(c.h) != 1) return false;   // last exists check before the setter
    Held* d = nullptr;
    for (int i = 0; i < kHeldCap; ++i) if (!held_[i].active) { d = &held_[i]; break; }
    if (!d) return false;
    // Ownership is recorded BEFORE the set call: if the native faults midway the record still exists and
    // the release path (exists, getter, set FALSE, read back) cleans up whatever was set.
    *d = Held{};
    d->active = true;
    d->h = c.h;
    d->heldAt = t;
    d->score = lk.score; d->dist = lk.distance; d->lit = lk.lit;
    d->pos = info.pos;
    d->hpBase = info.health;
    // Anything that would release this ped next frame (a fight nearby, you aiming at it) refuses the hold now,
    // so the flag never flickers on and off. Firing and wanted are already covered by noHold.
    Rel why = kRelSeen;
    if (releaseReason(*d, t, pl, false, false, &why)) { *d = Held{}; return false; }
    if (existsState(c.h) != 1) { *d = Held{}; return false; }
    const bool setOk = callVoid(kSetBlock, "SET_BLOCKING_OF_NON_TEMPORARY_EVENTS", toEntity(c.h), BOOL(TRUE));
    BOOL back = FALSE;
    const bool readOk = setOk && existsState(c.h) == 1 &&
                        call<BOOL>(kGetBlock, "GET_BLOCKING_OF_NON_TEMPORARY_EVENTS", &back, toEntity(c.h));
    const int looks = c.streak;
    const double blindFor = lk.at - c.firstAt;
    c.streak = 0; c.countedAt = 0.0; c.firstAt = 0.0;
    if (!setOk || !readOk || back == FALSE) {
        // Did not take (or cannot be confirmed): the release path clears it if it did set, else sees it clear.
        d->releasing = true; d->rel = kRelHoldFailed; d->tries = 0;
        if (g_set.debug)
            logf("[calm] hold %llx:%llx failed (set=%d read=%d back=%d); releasing", ua(c.h), ub(c.h),
                 setOk ? 1 : 0, readOk ? 1 : 0, back != FALSE ? 1 : 0);
        return false;
    }
    ++holdsWin_;
    if (g_set.debug)
        logf("[calm] hold %llx:%llx score=%.3f dist=%.1fm lit=%.2f reason=two_blind_looks looks=%d blind=%.2fs look_age=%.2fs",
             ua(c.h), ub(c.h), lk.score, lk.distance, lk.lit, looks, blindFor, t - lk.at);
    return true;
}

void candStep(double t, H pl, bool noHold) {
    const float below = clampBelow();
    for (int i = 0; i < candN_; ++i) {
        Cand& c = cands_[i];
        if (findHeld(c.h)) continue;   // held peds are handled (urgent want, release checks) in heldStep
        core::want(c.h, pl, kWantAge, false);
        const core::Look lk = core::look(c.h, pl);
        const bool good = lk.known && !lk.blocked && (t - lk.at) <= kHoldLookAge &&
                          lk.distance > kMinHoldDist && lk.score < below;
        if (!good) { c.streak = 0; c.countedAt = 0.0; c.firstAt = 0.0; continue; }
        if (c.streak == 0 || lk.at != c.countedAt) {
            if (c.streak == 0) c.firstAt = lk.at;
            ++c.streak;
            c.countedAt = lk.at;
        }
        if (c.streak < kHoldLooks || noHold) continue;
        tryHold(c, t, pl, lk);
    }
}

// ---- scan (incremental: peds_near once, then at most kScanInfoMax ped_info reads a frame) --------------------------
void finishScan(double t) {
    pedN_ = buildPedN_;
    for (int i = 0; i < pedN_; ++i) peds_[i] = buildPeds_[i];
    Cand next[kCandCap];
    for (int i = 0; i < buildCandN_; ++i) {
        Cand c = buildCands_[i];
        for (int j = 0; j < candN_; ++j) {
            if (same(cands_[j].h, c.h)) {
                c.streak = cands_[j].streak; c.countedAt = cands_[j].countedAt; c.firstAt = cands_[j].firstAt;
                break;
            }
        }
        next[i] = c;
    }
    candN_ = buildCandN_;
    for (int i = 0; i < candN_; ++i) cands_[i] = next[i];
    scanning_ = false;
    nextScanAt_ = scanStartAt_ + kScanGap;
    while (nextScanAt_ < t) nextScanAt_ += kScanGap;   // spreading overran the interval: next grid slot, phase kept
}

void scanStep(double t, H pl) {
    if (!phaseSet_) { phaseSet_ = true; nextScanAt_ = t + kScanPhase; }
    if (!scanning_ && t >= nextScanAt_) {
        if (!core::takeNearSlot()) return;  // player or pairs ran peds_near this tick: try the next frame
        KeroVec3 zero{};   // an all-zero pos means the player (kerosene_addon.h)
        const uint32_t n = g_api->peds_near(g_api->context, zero, clampRadius(), snap_, (uint32_t)kSnapCap);
        snapN_ = n > (uint32_t)kSnapCap ? kSnapCap : int(n);
        snapIdx_ = 0; buildPedN_ = 0; buildCandN_ = 0;
        scanning_ = true; scanStartAt_ = t;
        return;  // 0.2.0 scanfix: the ped_info reads start next frame, not on the peds_near frame itself
    }
    if (!scanning_) return;
    const int limit = snapN_ < kScanMax ? snapN_ : kScanMax;   // nearest snapshot entries only
    while (infoLeft_ > 0 && snapIdx_ < limit) {
        const H h = snap_[snapIdx_++];
        if (!valid(h) || same(h, pl)) continue;
        --infoLeft_;   // one ped_info read spent
        KeroPedInfoV1 info{};
        info.size = (uint32_t)sizeof info;
        if (g_api->ped_info(g_api->context, h, &info) != KEROSENE_OK) continue;   // unknown: skipped this pass
        if (!info.alive || info.kind != KEROSENE_KIND_PED) continue;
        if (info.flags & KEROSENE_PEDFLAG_PLAYER) continue;
        // Scan data: every living human read this pass (only the walking living ones can be candidates).
        if (buildPedN_ < kScanPedsCap)
            buildPeds_[buildPedN_++] = ScanPed{h, info.pos, (info.flags & KEROSENE_PEDFLAG_IN_COMBAT) != 0,
                                               info.in_vehicle != 0};
        if (buildCandN_ >= kCandCap) continue;   // candidates: the nearest kCandCap calm peds only
        if (info.flags & KEROSENE_PEDFLAG_BODYGUARD) continue;
        if (info.flags & KEROSENE_PEDFLAG_IN_COMBAT) continue;
        if (info.in_vehicle) continue;
        if (existsState(h) != 1) continue;       // exists check before the next entity native
        if (missionPed(h)) continue;             // mission/scripted (7/8) or no answer: refuse
        buildCands_[buildCandN_++] = Cand{h, info.pos, 0, 0.0, 0.0};
    }
    if (snapIdx_ >= limit) finishScan(t);
}

void summaryStep(double t) {
    if (!windowInit_) { windowInit_ = true; windowStart_ = t; return; }
    if (t - windowStart_ < kSummaryEvery) return;
    if (g_set.debug) {
        long long total = 0;
        char rel[400]; int off = 0; rel[0] = 0;
        for (int i = 0; i < kRelCount; ++i) {
            if (!relWin_[i]) continue;
            total += relWin_[i];
            if (off >= int(sizeof rel) - 1) continue;
            const int w = snprintf(rel + off, sizeof rel - size_t(off), " %s=%lld", kRelNames[i], relWin_[i]);
            if (w <= 0) break;
            off += w;
            if (off > int(sizeof rel) - 1) off = int(sizeof rel) - 1;
        }
        logf("[calm] summary candidates=%d held=%d holds=%lld released=%lld%s", candN_, heldCount(), holdsWin_,
             total, off ? rel : " -");
    }
    windowStart_ = t;
    holdsWin_ = 0;
    for (int i = 0; i < kRelCount; ++i) relWin_[i] = 0;
}

}  // namespace

void tick() {
    if (!g_set.calmOn) {
        if (on_) { releaseEveryone(kRelOff, true); clearState(); }   // one-time release, then return at once
        return;
    }
    if (!usableApi()) {
        if (on_) { releaseEveryone(kRelOff, true); clearState(); }   // a needed API field is missing: stay idle
        return;
    }
    on_ = true;
    const double t = core::now();
    const H pl = core::playerPed();
    if (!valid(pl)) { releaseEveryone(kRelPlayerGone, false); clearTracking(); return; }

    if (!same(pl, pl_)) {
        if (valid(pl_)) releaseEveryone(kRelPlayerChanged, false);
        clearTracking();
        pl_ = pl;
        lastShotAt_ = -1e9; lastWantedAt_ = -1e9;
    }
    KeroPedInfoV1 pinfo{};
    if (!core::playerInfo(pinfo)) { releaseEveryone(kRelPlayerUnknown, false); clearTracking(); return; }  // shared once-a-frame read
    if (!pinfo.alive) { releaseEveryone(kRelPlayerDead, false); clearTracking(); return; }
    if (pinfo.in_vehicle) { releaseEveryone(kRelPlayerVehicle, false); clearTracking(); return; }

    // IS_PED_SHOOTING is true only for the instant of a shot, so it is sampled every frame. An unanswered
    // read counts as firing: never hold anyone while you might be shooting.
    BOOL shoot = FALSE;
    const bool shootOk = existsState(pl) == 1 &&
                         call<BOOL>(kIsShooting, "IS_PED_SHOOTING", &shoot, toEntity(pl));
    if (!shootOk || shoot != FALSE) lastShotAt_ = t;
    const int32_t wanted = g_api->wanted_get(g_api->context);
    if (wanted != 0) lastWantedAt_ = t;   // > 0 wanted, < 0 an error code: not confirmed not wanted

    const bool firedRelease = (t - lastShotAt_) <= kFireRelease;
    const bool wantedRelease = wanted != 0;
    const bool noHold = (t - lastShotAt_) <= kNoHoldAfter || (t - lastWantedAt_) <= kNoHoldAfter;

    infoLeft_ = kScanInfoMax;
    holdInfoLeft_ = kHoldInfoMax;
    scanStep(t, pl);
    heldStep(t, pl, firedRelease, wantedRelease);
    candStep(t, pl, noHold);
    summaryStep(t);
}

void stop() {
    releaseEveryone(kRelStop, true);
    clearState();
}

// Peds whose flag we hold now (releasing entries still hold it until the release is confirmed).
int count() { return heldCount(); }

}  // namespace sight::calm
