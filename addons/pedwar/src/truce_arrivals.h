// 0.5.13-dev truce arrivals: pure donor-choice rules for moving hunters onto new law candidates in the truce
// area. Header-only and dependency-free so they can be tested without the game (tests\truce_arrivals_test.cpp).
#pragma once

namespace trucearrivals {

constexpr int kPerTargetMin = 4;  // fair-share cap per target (same value as kHuntPerTargetMin in pedwar.cpp)

// Hunters wanted on each new arrival: ceil(hunters / targets), at least 1 and at most kPerTargetMin.
// 40 hunters on 15 targets -> 3; 6 hunters on 6 targets -> 1.
inline int shareFor(int hunters, int targets) {
    if (hunters <= 0 || targets <= 0) return 1;
    int s = (hunters + targets - 1) / targets;
    if (s < 1) s = 1;
    if (s > kPerTargetMin) s = kPerTargetMin;
    return s;
}

enum DonorClass { DC_NONE = -1, DC_FREE = 0, DC_MOVING = 1, DC_IDLE_FIGHT = 2, DC_EFFECTIVE_FIGHT = 3 };

// Extras (second and later hunters on a new arrival) are pulled only from a moving fighter who is genuinely
// nearby: the arrival is within kExtraMaxDist of him, and clearly nearer to him than his present target
// (distToOwnTarget - dist >= kExtraNearerMargin). The margin stops a fighter who is running past an arrival that
// is only slightly off his route from being turned around (which caused most of the reshuffling).
constexpr float kExtraMaxDist = 40.f;
constexpr float kExtraNearerMargin = 15.f;
// Extras only while the arrival is young; after that it is an ordinary target for normal picking.
constexpr double kExtraWindowS = 15.0;
// An arrival that fell back to zero hunters after it was first served is re-served after this growing delay
// (base * 2^repeats, capped): an unreachable officer cannot drain one hunter after another.
constexpr double kZeroReserveBaseS = 10.0;
constexpr double kZeroReserveCapS = 300.0;

// One living gang fighter as seen by the donor choice.
struct DonorView {
    int mode = 0;                    // huntMode: 0 none/pending, 1 fighting, 2 moving to target, 3 searching
    bool liveTarget = false;         // own hunt target is still a live police target inside the leash
    bool effectiveFight = false;     // mode 1 with the target within kHuntFightOut (55 m) on the same floor
    int src = 0;                     // living, acting hunters on the donor's own target (0 without a live target)
    bool srcIsArrival = false;       // the donor's target is a tracked arrival
    bool avoiding = false;           // inside the avoid window of the arrival being served
    bool stuckWindow = false;        // mode 1 with no target inside huntNextAt ("let him shoot")
    bool excluded = false;           // manhuntExcluded, idle-in-combat window, or the reassignment hold
    float dist = 0.f;                // distance from the donor to the arrival
    float distToOwnTarget = 0.f;     // distance from the donor to his present live target
};

inline bool moverNearArrival(const DonorView& v) {
    return v.dist <= kExtraMaxDist && (v.distToOwnTarget - v.dist) >= kExtraNearerMargin;
}

// Class of a donor for an arrival that already has `have` hunters. `share` is the fair share for one arrival.
//  - excluded fighters and those avoiding this arrival never donate.
//  - no live target: class 0 (nothing to lose), except a mode 1 fighter inside the "let him shoot" window.
//  - an arrival at or above its share is never served again by the reassignment.
//  - live target: the target must keep two living, acting hunters (src >= 2) and a tracked arrival still below
//    its share is never stripped.
//  - first hunter (have == 0): may come from class 0, a merely moving fighter (class 1), an idle fight order
//    (class 2) or, only from an overcrowded target (src >= 3, two remain), an effective fight (class 3).
//  - extras (have >= 1): only class 0, or a class 1 mover who is genuinely nearby (moverNearArrival): the
//    arrival is at most kExtraMaxDist away and at least kExtraNearerMargin nearer than his own target.
inline int donorClass(const DonorView& v, int have, int share) {
    if (v.excluded || v.avoiding) return DC_NONE;
    if (!v.liveTarget) {
        if (v.mode == 1 && v.stuckWindow) return DC_NONE;
        return DC_FREE;
    }
    if (have >= share) return DC_NONE;
    if (v.src < 2) return DC_NONE;
    if (v.srcIsArrival && v.src <= share) return DC_NONE;
    if (have >= 1) return ((v.mode == 0 || v.mode == 2) && moverNearArrival(v)) ? DC_MOVING : DC_NONE;
    if (v.mode == 0 || v.mode == 2) return DC_MOVING;
    if (v.mode == 1) {
        if (v.effectiveFight) return v.src >= 3 ? DC_EFFECTIVE_FIGHT : DC_NONE;
        return DC_IDLE_FIGHT;
    }
    return DC_NONE;
}

// What the reassignment may do for one arrival, and the counters for the war summary.
enum ServeKind { SK_NONE = 0, SK_FIRST = 1, SK_EXTRA = 2, SK_RESERVE = 3 };
inline bool extrasOpen(bool topped, double ageS) { return !topped && ageS <= kExtraWindowS; }
// Growing delay before a zero-hunter arrival may be re-served: base, 2*base, 4*base, ... capped.
inline double zeroReserveDelayS(int repeats) {
    double d = kZeroReserveBaseS;
    for (int i = 0; i < repeats && d < kZeroReserveCapS; ++i) d *= 2.0;
    return d < kZeroReserveCapS ? d : kZeroReserveCapS;
}
// `done`: a first hunt order was issued on him; `have`: living, acting hunters on him; `topped`: he once reached
// his share (an ordinary target from then on); `ageS`: seconds since he was noted; `zeroWaitS`: seconds until a
// zero-hunter re-serve is allowed (<= 0 = allowed now).
inline int serveKind(bool done, int have, int share, bool topped, double ageS, double zeroWaitS) {
    if (have >= share) return SK_NONE;
    if (have <= 0) return (done && zeroWaitS > 0.0) ? SK_NONE : (done ? SK_RESERVE : SK_FIRST);
    if (!done) return SK_FIRST;  // e.g. picked by the normal pass before the first-order timing was recorded
    return extrasOpen(topped, ageS) ? SK_EXTRA : SK_NONE;
}

// Ranking: better class first, then the more crowded source (src), then the nearer fighter.
struct DonorKey {
    int cls = DC_NONE;
    int src = 0;
    float dist = 0.f;
};
inline bool betterDonor(const DonorKey& a, const DonorKey& b) {
    if (a.cls != b.cls) return a.cls < b.cls;
    if (a.src != b.src) return a.src > b.src;
    return a.dist < b.dist;
}

// An arrival is only worth serving when its live check passed and it is inside the leash.
inline bool arrivalUsable(bool live, bool insideLeash) { return live && insideLeash; }
// An arrival whose live check failed is skipped for a short retry delay.
inline bool arrivalWentStale(bool validated, bool live) { return validated && !live; }
// Count the pull only when the order really landed on this arrival (mode 2 move or mode 1 fight, same target).
inline bool arrivalOrderLanded(int mode, bool sameTarget) { return sameTarget && (mode == 1 || mode == 2); }

// In-truce detector protection (review 3): a hunting fighter (any hunt mode, 1-3) with live police within
// kPoliceProtectM on a plausible floor (|dz| <= kFloorDz) is probably fighting or meeting that officer, so the
// detector leaves him alone. Mode 0 has no police target and gets no protection from this rule.
constexpr float kPoliceProtectM = 55.f;
constexpr float kFloorDz = 3.f;
inline bool policeProtects(int huntMode, float sameFloorPoliceDist) {
    return huntMode != 0 && sameFloorPoliceDist <= kPoliceProtectM;
}
// Nearer-police switch: a moving hunter takes an officer only when the officer is at least kSwitchSaveM
// nearer than his present target and kSwitchHoldS have passed since his last switch (hysteresis: two officers
// at a similar distance never flip-flop).
constexpr float kSwitchSaveM = 20.f;
constexpr double kSwitchHoldS = 8.0;
inline bool nearerPoliceSwitch(float ownDist, float officerDist, double sinceLastSwitchS) {
    return sinceLastSwitchS >= kSwitchHoldS && officerDist <= ownDist - kSwitchSaveM;
}

}  // namespace trucearrivals
