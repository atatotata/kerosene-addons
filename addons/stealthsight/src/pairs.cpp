// Part 2: peds fighting each other (gangs, police, PedWar crews, bodyguards) shoot worse when
// they see their opponent poorly. Accuracy only, through core::dim: tasks, targets, relationships
// and combat are never touched, so a hidden opponent never makes a ped drop a fight.
// No native calls at all here (and never GET_CURRENT_TARGET_FOR_PED, which crashed the game):
// likely opponents are found with core::fighting() within core::pairBudget(), and every ped's
// original accuracy is saved and restored by core.
#include "sight.h"
#include <cstring>

namespace sight::pairs {
namespace {

constexpr double kScanInterval = 0.5;      // seconds between snapshots around the player
constexpr double kScanPhase = 0.17;        // 0.2.0 scanfix: pairs' scan grid sits this far behind player's so the
                                           // host's multi-ms peds_near walks of the three parts never share a tick
constexpr int    kScanPerFrame = 2;        // ped_info calls per frame while a snapshot is spread out (was 4; a full
                                           // 128-ped snapshot now takes ~64 frames, about 2.1 s at 30 Hz, before the
                                           // new observer list swaps in: new in-combat peds are adopted that much later;
                                           // peds already tracked as observers keep their state meanwhile)
constexpr int    kSnapCap = 128;           // handles kept from one peds_near call (nearest first)
constexpr int    kCandCap = 64;            // living humans kept as possible opponents
constexpr int    kObsCap = 32;             // observer slots (pairsMax is clamped to this)
constexpr int    kMaxFoes = 3;             // confirmed opponents kept per observer
constexpr double kRecheck = 1.0;           // seconds between rechecks of a confirmed opponent
constexpr float  kWantAge = 0.6f;          // ask core for a fresher look than this
constexpr double kLookFresh = 2.0;         // a look older than this does not count
constexpr double kPlayerCheck = 1.0;       // seconds a cached fighting-the-player answer stays fresh
constexpr int    kRebuildPerFrame = 4;     // candidate orderings rebuilt per frame after a scan
constexpr double kCycleGap = 0.5;          // rest after an observer has tried its whole list
constexpr double kSummaryEvery = 30.0;
constexpr double kEventLogGap = 2.0;       // rate limit for confirm/drop log lines
constexpr float  kRadiusMin = 10.0f, kRadiusMax = 150.0f;

struct Cand { KeroHandle h; uint32_t side; KeroVec3 pos; };
struct Foe { KeroHandle h; double at; };   // at: last fighting() recheck (core::now() seconds)
struct Obs {
    KeroHandle h; uint32_t side; KeroVec3 pos; bool active;
    Foe foes[kMaxFoes]; int nFoes;
    KeroHandle lastFoe; bool hasLast;                  // most recently confirmed opponent
    // Handles, not indices: a list outlives the scan it came from, so a new scan can't restart it halfway.
    KeroHandle order[kCandCap]; int orderN; int cursor; bool orderDirty; double nextCycleAt;
    int vsPlayer; double vsPlayerAt; bool vsPlayerKnown;  // cached fighting(player): -1/0/1
    bool dimmed;
};

KeroHandle snap_[kSnapCap];
int snapN_ = 0, snapIdx_ = 0;
bool scanning_ = false;
double nextScanAt_ = 0.0, scanStartAt_ = 0.0;
bool phaseSet_ = false;
Cand buildCands_[kCandCap]; int buildN_ = 0;
Cand liveCands_[kCandCap]; int liveN_ = 0;
Cand buildObs_[kObsCap]; int buildObsN_ = 0;
Obs obs_[kObsCap];
int rrSlot_ = 0;                           // round-robin start for the fighting() budget pass
bool cleared_ = true;
double lastEventLogAt_ = -1e9;
double windowStart_ = 0.0; bool windowInit_ = false;
long long checksWin_ = 0, lookedWin_ = 0, blockedWin_ = 0;

void clearSlot(Obs& o) { o = Obs{}; }

void clearState() {
    std::memset(obs_, 0, sizeof obs_);
    snapN_ = snapIdx_ = buildN_ = liveN_ = buildObsN_ = 0;
    scanning_ = false;
    nextScanAt_ = 0.0;
    phaseSet_ = false;
    rrSlot_ = 0;
    checksWin_ = lookedWin_ = blockedWin_ = 0;
    windowInit_ = false;
    lastEventLogAt_ = -1e9;
    cleared_ = true;   // core's 1 s lapse restores any ped we were dimming
}

bool usableApi() {
    return g_api && KEROSENE_API_HAS(g_api, peds_near) && KEROSENE_API_HAS(g_api, ped_info);
}

float clampRadius() {
    float r = g_set.pairsRadius;
    if (r < kRadiusMin) r = kRadiusMin;
    if (r > kRadiusMax) r = kRadiusMax;
    return r;
}

int clampMax() {
    int m = g_set.pairsMax;
    if (m < 1) m = 1;
    if (m > kObsCap) m = kObsCap;
    return m;
}

Obs* findObs(KeroHandle h) {
    for (int i = 0; i < kObsCap; ++i)
        if (obs_[i].active && same(obs_[i].h, h)) return &obs_[i];
    return nullptr;
}

bool isFoe(const Obs& o, KeroHandle h) {
    for (int i = 0; i < o.nFoes; ++i)
        if (same(o.foes[i].h, h)) return true;
    return false;
}

bool logReady(double t) { return g_set.debug && t - lastEventLogAt_ >= kEventLogGap; }

void dropFoe(Obs& o, int idx, double t, const char* why) {
    if (logReady(t)) {
        lastEventLogAt_ = t;
        logf("[pairs] drop %llx:%llx (%s)", (unsigned long long)o.foes[idx].h.a,
             (unsigned long long)o.foes[idx].h.b, why);
    }
    for (int i = idx + 1; i < o.nFoes; ++i) o.foes[i - 1] = o.foes[i];
    --o.nFoes;   // lastFoe keeps the handle: it stays first in the search order
}

void confirmFoe(Obs& o, KeroHandle h, double t) {
    for (int i = 0; i < o.nFoes; ++i) {
        if (same(o.foes[i].h, h)) { o.foes[i].at = t; o.lastFoe = h; o.hasLast = true; return; }
    }
    if (o.nFoes >= kMaxFoes) return;
    o.foes[o.nFoes++] = {h, t};
    o.lastFoe = h; o.hasLast = true;
    if (logReady(t)) {
        lastEventLogAt_ = t;
        logf("[pairs] confirm %llx:%llx fought by %llx:%llx", (unsigned long long)h.a,
             (unsigned long long)h.b, (unsigned long long)o.h.a, (unsigned long long)o.h.b);
    }
}

// True when every confirmed foe has a known look younger than kLookFresh; bestOut gets the best score.
bool looksReady(const Obs& o, double t, float* bestOut) {
    float best = 0.0f;
    for (int i = 0; i < o.nFoes; ++i) {
        core::Look lk = core::look(o.h, o.foes[i].h);
        if (!lk.known || t - lk.at >= kLookFresh) return false;
        if (lk.score > best) best = lk.score;
    }
    *bestOut = best;
    return o.nFoes > 0;
}

bool playerFresh(const Obs& o, double t) {
    return o.vsPlayerKnown && t - o.vsPlayerAt < kPlayerCheck;
}

void removeObs(Obs& o, double t, const char* why) {
    if (o.nFoes > 0 && logReady(t)) {
        lastEventLogAt_ = t;
        logf("[pairs] drop observer %llx:%llx (%s, %d foes)", (unsigned long long)o.h.a,
             (unsigned long long)o.h.b, why, o.nFoes);
    }
    clearSlot(o);
}

// One fighting() task for this observer: 1 = made a call, 2 = free work (dropped a gone foe), 0 = none.
int tryOne(Obs& o, double t, KeroHandle player) {
    // 1) Recheck the most overdue confirmed opponent (about once a second each).
    int due = -1; double overdue = 0.0;
    for (int i = 0; i < o.nFoes; ++i) {
        double age = t - o.foes[i].at;
        if (age >= kRecheck && (due < 0 || age > overdue)) { due = i; overdue = age; }
    }
    if (due >= 0) {
        KeroHandle fh = o.foes[due].h;
        if (!core::exists(fh)) { dropFoe(o, due, t, "gone"); return 2; }
        int r = core::fighting(o.h, fh);
        if (r == 0) dropFoe(o, due, t, "not fought");
        else o.foes[due].at = t;   // 1: still fought. -1: unknown, keep and retry in kRecheck
        return 1;
    }
    // 2) Refresh fighting-the-player, sparingly: only when a dim decision is pending, or while
    //    suppressed (looks then go stale because we stop asking, so readiness cannot gate it).
    if (o.nFoes > 0 && valid(player) && !playerFresh(o, t)) {
        float best = 0.0f;
        if (looksReady(o, t, &best) || o.vsPlayer == 1) {
            o.vsPlayer = core::fighting(o.h, player);   // -1 unknown: don't dim, retry in kPlayerCheck
            o.vsPlayerAt = t; o.vsPlayerKnown = true;
            return 1;
        }
    }
    // 3) Search: next candidate in this observer's order (last known foe, then nearest from a
    //    different side, then the rest). Confirmed foes are skipped, they are rechecked above.
    if (o.nFoes < kMaxFoes && !o.orderDirty) {
        while (o.cursor < o.orderN) {
            const KeroHandle h = o.order[o.cursor++];
            if (same(h, o.h) || isFoe(o, h)) continue;
            if (core::fighting(o.h, h) == 1) confirmFoe(o, h, t);
            // 0: not their fight. -1: unknown, never a "no": the cursor has moved on and
            //    this candidate is retried on the next cycle through the order.
            return 1;
        }
        o.orderDirty = true;   // whole list tried: rest, then start again from the newest scan
        o.nextCycleAt = t + kCycleGap;
    }
    return 0;
}

void fightingPass(double t, KeroHandle player) {
    int budget = core::pairBudget();
    if (budget < 0) budget = 0;
    while (budget > 0) {
        bool any = false;
        int served = -1;
        int start = rrSlot_;
        for (int k = 0; k < kObsCap && budget > 0; ++k) {
            int i = start + k;
            if (i >= kObsCap) i -= kObsCap;
            Obs& o = obs_[i];
            if (!o.active) continue;
            int r = tryOne(o, t, player);
            if (r == 1) { --budget; ++checksWin_; any = true; served = i; }
            else if (r == 2) { any = true; served = i; }
        }
        if (served >= 0) rrSlot_ = served + 1 >= kObsCap ? 0 : served + 1;
        if (!any) break;
    }
}

bool inBuildObs(KeroHandle h) {
    for (int i = 0; i < buildObsN_; ++i)
        if (same(buildObs_[i].h, h)) return true;
    return false;
}

void finishScan(double t) {
    liveN_ = buildN_;
    for (int i = 0; i < liveN_; ++i) liveCands_[i] = buildCands_[i];
    // Drop tracked observers that are no longer among the nearest in-combat peds
    // (dead, gone, left the radius, or pushed out by nearer fighters).
    for (int i = 0; i < kObsCap; ++i)
        if (obs_[i].active && !inBuildObs(obs_[i].h)) removeObs(obs_[i], t, "observer gone");
    // Adopt new observers and refresh side/position of survivors.
    for (int i = 0; i < buildObsN_; ++i) {
        Obs* o = findObs(buildObs_[i].h);
        if (!o) {
            for (int s = 0; s < kObsCap; ++s) if (!obs_[s].active) { o = &obs_[s]; break; }
            if (!o) continue;   // cannot happen: buildObsN_ <= kObsCap after the prune above
            clearSlot(*o);
            o->h = buildObs_[i].h;
            o->active = true;
            o->vsPlayer = -1;
            o->orderDirty = true;
        }
        o->side = buildObs_[i].side;
        o->pos = buildObs_[i].pos;
    }
    scanning_ = false;
    nextScanAt_ = scanStartAt_ + kScanInterval;
    while (nextScanAt_ < t) nextScanAt_ += kScanInterval;  // spreading overran the interval: next grid slot, phase kept
}

void scanStep(double t, KeroHandle player) {
    if (!phaseSet_) { phaseSet_ = true; nextScanAt_ = t + kScanPhase; }
    if (!scanning_ && t >= nextScanAt_) {
        if (!core::takeNearSlot()) return;  // another part ran peds_near this tick: try the next frame
        KeroVec3 zero{};   // an all-zero pos means the player (kerosene_addon.h)
        uint32_t n = g_api->peds_near(g_api->context, zero, clampRadius(), snap_, (uint32_t)kSnapCap);
        snapN_ = n > (uint32_t)kSnapCap ? kSnapCap : (int)n;
        snapIdx_ = 0; buildN_ = 0; buildObsN_ = 0;
        scanning_ = true; scanStartAt_ = t;
        return;  // 0.2.0 scanfix: the ped_info reads start next frame, not on the peds_near frame itself
    }
    if (!scanning_) return;
    int maxObs = clampMax();
    int left = kScanPerFrame;
    while (left-- > 0 && snapIdx_ < snapN_) {
        KeroHandle h = snap_[snapIdx_++];
        if (!valid(h)) continue;
        KeroPedInfoV1 info{};
        info.size = (uint32_t)sizeof(info);
        if (g_api->ped_info(g_api->context, h, &info) != KEROSENE_OK) continue;
        if (!info.alive || info.kind != KEROSENE_KIND_PED) continue;
        if ((info.flags & KEROSENE_PEDFLAG_PLAYER) || (valid(player) && same(h, player))) continue;
        if (buildN_ < kCandCap) buildCands_[buildN_++] = {h, info.side, info.pos};
        // The snapshot is nearest first, so the first pairsMax in combat are the nearest observers.
        // Any living human above can be an opponent, combat flag or not.
        if ((info.flags & KEROSENE_PEDFLAG_IN_COMBAT) && buildObsN_ < maxObs)
            buildObs_[buildObsN_++] = {h, info.side, info.pos};
    }
    if (snapIdx_ >= snapN_) finishScan(t);
}

void buildOrder(Obs& o) {
    int n = liveN_;
    float d2[kCandCap];
    uint8_t grp[kCandCap], idx[kCandCap];
    for (int i = 0; i < n; ++i) {
        float dx = liveCands_[i].pos.x - o.pos.x;
        float dy = liveCands_[i].pos.y - o.pos.y;
        float dz = liveCands_[i].pos.z - o.pos.z;
        d2[i] = dx * dx + dy * dy + dz * dz;
        grp[i] = 2;
        if (o.hasLast && same(liveCands_[i].h, o.lastFoe)) grp[i] = 0;
        else if (liveCands_[i].side != o.side) grp[i] = 1;
        idx[i] = (uint8_t)i;
    }
    for (int i = 1; i < n; ++i) {   // insertion sort by (group, distance); n <= 64
        int v = idx[i], j = i - 1;
        while (j >= 0 && (grp[idx[j]] > grp[v] ||
               (grp[idx[j]] == grp[v] && d2[idx[j]] > d2[v]))) { idx[j + 1] = idx[j]; --j; }
        idx[j + 1] = (uint8_t)v;
    }
    for (int i = 0; i < n; ++i) o.order[i] = liveCands_[idx[i]].h;
    o.orderN = n;
    o.cursor = 0;
}

void rebuildStep(double t) {
    int done = 0;
    for (int i = 0; i < kObsCap && done < kRebuildPerFrame; ++i) {
        if (obs_[i].active && obs_[i].orderDirty && t >= obs_[i].nextCycleAt) {
            buildOrder(obs_[i]);
            obs_[i].orderDirty = false;
            ++done;
        }
    }
}

void pruneGone(double t, KeroHandle player) {
    for (int i = 0; i < kObsCap; ++i) {
        Obs& o = obs_[i];
        if (!o.active) continue;
        if (valid(player) && same(o.h, player)) removeObs(o, t, "is the player");
        else if (!core::exists(o.h)) removeObs(o, t, "gone");
    }
}

void applyLooks(double t) {
    for (int i = 0; i < kObsCap; ++i) {
        Obs& o = obs_[i];
        if (!o.active) continue;
        o.dimmed = false;
        if (o.nFoes == 0) continue;
        if (o.vsPlayer == 1) continue;   // also fights the player: part 1 owns this ped, don't even ask
        for (int f = 0; f < o.nFoes; ++f) core::want(o.h, o.foes[f].h, kWantAge, false);
        // IS_PED_IN_COMBAT may be true for several opponents and we cannot know which one this
        // ped is aiming at, so use the BEST known look among them: a ped with one clear
        // opponent is not penalised for another opponent it cannot see.
        float best = 0.0f;
        bool ready = true;
        for (int f = 0; f < o.nFoes; ++f) {
            core::Look lk = core::look(o.h, o.foes[f].h);
            if (!lk.known || t - lk.at >= kLookFresh) { ready = false; continue; }
            ++lookedWin_;
            if (lk.blocked) ++blockedWin_;
            if (lk.score > best) best = lk.score;
        }
        if (!ready) continue;   // unknown or stale look: don't ask, core's 1 s lapse restores the ped
        if (!(o.vsPlayerKnown && o.vsPlayer == 0 && playerFresh(o, t))) continue;   // unknown: don't dim
        if (best < 0.0f) best = 0.0f;
        if (best > 1.0f) best = 1.0f;
        core::dim(o.h, core::Source::Pairs, best);   // renewed every tick, so the 1 s ask never lapses
        o.dimmed = true;
    }
}

void summaryStep(double t) {
    if (!windowInit_) { windowInit_ = true; windowStart_ = t; return; }
    double el = t - windowStart_;
    if (el < kSummaryEvery) return;
    if (g_set.debug) {
        int observers = 0, pairs = 0;
        for (int i = 0; i < kObsCap; ++i)
            if (obs_[i].active) { ++observers; pairs += obs_[i].nFoes; }
        double perSec = el > 0.0 ? (double)checksWin_ / el : 0.0;
        double share = lookedWin_ > 0 ? 100.0 * (double)blockedWin_ / (double)lookedWin_ : 0.0;
        logf("[pairs] observers=%d confirmed=%d checks=%.1f/s blocked=%.1f%%", observers, pairs, perSec, share);
    }
    windowStart_ = t;
    checksWin_ = lookedWin_ = blockedWin_ = 0;
}

}  // namespace

void tick() {
    if (!g_set.pairsOn) { if (!cleared_) clearState(); return; }
    if (!usableApi()) { if (!cleared_) clearState(); return; }
    cleared_ = false;
    double t = core::now();
    KeroHandle player = core::playerPed();
    pruneGone(t, player);
    scanStep(t, player);
    rebuildStep(t);
    fightingPass(t, player);
    applyLooks(t);
    summaryStep(t);
}

void stop() { clearState(); }

// Observers tracked with at least one confirmed opponent (dimmed or awaiting a fresh look).
int count() {
    int n = 0;
    for (int i = 0; i < kObsCap; ++i)
        if (obs_[i].active && obs_[i].nFoes > 0) ++n;
    return n;
}

}  // namespace sight::pairs
