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

// One living gang fighter as seen by the donor choice.
struct DonorView {
    int mode = 0;                    // huntMode: 0 none/pending, 1 fighting, 2 moving to target, 3 searching
    bool liveTarget = false;         // own hunt target is still a live police target inside the leash
    bool effectiveFight = false;     // mode 1 with the target within kHuntFightOut (55 m) on the same floor
    int src = 0;                     // living hunters on the donor's own target (0 without a live target)
    bool srcIsArrival = false;       // the donor's target is a tracked arrival
    bool avoiding = false;           // inside the avoid window of the arrival being served
    bool stuckWindow = false;        // mode 1 with no target inside huntNextAt ("let him shoot")
    bool excluded = false;           // manhuntExcluded, idle-in-combat window, or the reassignment hold
    float dist = 0.f;                // distance from the donor to the arrival
};

// Class of a donor for an arrival that already has `have` hunters. `share` is the fair share for one arrival.
//  - excluded fighters and those avoiding this arrival never donate.
//  - no live target: class 0 (nothing to lose), except a mode 1 fighter inside the "let him shoot" window.
//  - live target: the target must keep two living hunters (src >= 2) and a tracked arrival still below its
//    share is never stripped. The first hunter of an arrival may also come from an idle fight order (class 2)
//    or, only from an overcrowded target (src >= 3), from an effective fight (class 3). The second and later
//    hunters only come from class 0 or class 1 (merely moving), so filling the share never breaks up fights.
inline int donorClass(const DonorView& v, int have, int share) {
    if (v.excluded || v.avoiding) return DC_NONE;
    if (!v.liveTarget) {
        if (v.mode == 1 && v.stuckWindow) return DC_NONE;
        return DC_FREE;
    }
    if (v.src < 2) return DC_NONE;
    if (v.srcIsArrival && v.src <= share) return DC_NONE;
    if (have >= 1) return (v.mode == 0 || v.mode == 2) ? DC_MOVING : DC_NONE;
    if (v.mode == 0 || v.mode == 2) return DC_MOVING;
    if (v.mode == 1) {
        if (v.effectiveFight) return v.src >= 3 ? DC_EFFECTIVE_FIGHT : DC_NONE;
        return DC_IDLE_FIGHT;
    }
    return DC_NONE;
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
// An arrival whose live check failed is marked unavailable until the next completed scan notes him again.
inline bool arrivalWentStale(bool validated, bool live) { return validated && !live; }
// Count the pull only when the order really landed on this arrival (mode 2 move or mode 1 fight, same target).
inline bool arrivalOrderLanded(int mode, bool sameTarget) { return sameTarget && (mode == 1 || mode == 2); }

}  // namespace trucearrivals
