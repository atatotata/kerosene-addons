// Pure tests for src\truce_arrivals.h (0.5.13-dev truce arrivals: donor choice for moving hunters). No game needed.
// MSVC: cl /nologo /std:c++17 /EHsc /W4 /WX tests\truce_arrivals_test.cpp /Fe:build\truce_arrivals_test.exe
#include "../src/truce_arrivals.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    using namespace trucearrivals;
    // Share per arrival: ceil(hunters / targets), clamped to 1..4.
    CHECK(shareFor(40, 15) == 3);
    CHECK(shareFor(40, 13) == 4);
    CHECK(shareFor(6, 6) == 1);
    CHECK(shareFor(1, 6) == 1);
    CHECK(shareFor(100, 10) == 4);
    CHECK(shareFor(0, 5) == 1);
    CHECK(shareFor(10, 0) == 1);

    // A live target keeps two hunters; a target with src == 2 can give ONE donor, then no more (two pulls from the
    // same src == 2 target in one pass must not strip it: after the first hand-over claims.remove makes it src 1).
    {
        DonorView moving;  // mode 2, live target, src 2
        moving.mode = 2;
        moving.liveTarget = true;
        moving.src = 2;
        CHECK(donorClass(moving, 0, 3) == DC_MOVING);
        moving.src = 1;  // after claims.remove(oldTarget) on the first hand-over
        CHECK(donorClass(moving, 0, 3) == DC_NONE);
        CHECK(donorClass(moving, 1, 3) == DC_NONE);
        DonorView fight = moving;  // mode 1 effective fight at src 2: never
        fight.mode = 1;
        fight.effectiveFight = true;
        CHECK(donorClass(fight, 0, 3) == DC_NONE);
    }
    // Stale arrival: only served when the live check passed and it is inside the leash; a failed check marks it
    // stale until the next completed scan notes it again.
    CHECK(arrivalUsable(true, true));
    CHECK(!arrivalUsable(true, false));   // outside the leash: never pulled to
    CHECK(!arrivalUsable(false, true));   // dead or gone
    CHECK(arrivalWentStale(true, false)); // validated and failed -> mark stale
    CHECK(!arrivalWentStale(true, true)); // still live: not stale
    // The pull is counted only when the order really landed on the arrival.
    CHECK(arrivalOrderLanded(2, true));
    CHECK(arrivalOrderLanded(1, true));
    CHECK(!arrivalOrderLanded(0, true));
    CHECK(!arrivalOrderLanded(3, true));   // search has no target
    CHECK(!arrivalOrderLanded(2, false));  // re-picked another target

    // Avoid window: a fighter who just gave this arrival up never donates back to it (any class), but may donate
    // to another arrival or once the window is over (avoiding is set per arrival by the caller).
    {
        DonorView freev;
        freev.mode = 3;
        CHECK(donorClass(freev, 0, 3) == DC_FREE);
        freev.avoiding = true;
        CHECK(donorClass(freev, 0, 3) == DC_NONE);
        freev.avoiding = false;
        CHECK(donorClass(freev, 0, 3) == DC_FREE);
        // A mode 1 fighter with no target inside its "let him shoot" window (stuck fallback) is not free.
        DonorView stuck;
        stuck.mode = 1;
        stuck.liveTarget = false;
        stuck.stuckWindow = true;
        CHECK(donorClass(stuck, 0, 3) == DC_NONE);
        stuck.stuckWindow = false;  // window over
        CHECK(donorClass(stuck, 0, 3) == DC_FREE);
        // Excluded (manhuntExcluded, idle window, hold) never donates.
        DonorView ex;
        ex.excluded = true;
        CHECK(donorClass(ex, 0, 3) == DC_NONE);
    }
    // Zero-hunter arrival with every target fighting (mode 1 effective): the first hunter may come from an
    // overcrowded target (src >= 3, two remain), never from src 2; the second hunter only from class 0 or 1.
    {
        DonorView eff;
        eff.mode = 1;
        eff.liveTarget = true;
        eff.effectiveFight = true;
        eff.src = 2;
        CHECK(donorClass(eff, 0, 3) == DC_NONE);
        eff.src = 3;
        CHECK(donorClass(eff, 0, 3) == DC_EFFECTIVE_FIGHT);  // first hunter on an arrival with zero
        CHECK(donorClass(eff, 1, 3) == DC_NONE);             // second hunter never breaks up a fight
        eff.src = 8;
        CHECK(donorClass(eff, 0, 3) == DC_EFFECTIVE_FIGHT);
        CHECK(donorClass(eff, 1, 3) == DC_NONE);
        // A fight order that is not effective (target far or another floor) may give the first hunter at src 2,
        // but not the second.
        DonorView idle = eff;
        idle.effectiveFight = false;
        idle.src = 2;
        CHECK(donorClass(idle, 0, 3) == DC_IDLE_FIGHT);
        CHECK(donorClass(idle, 1, 3) == DC_NONE);
        // A target that died (liveTarget false) makes the fighter class 0, not moving or fighting.
        DonorView deadTarget = eff;
        deadTarget.liveTarget = false;
        CHECK(donorClass(deadTarget, 0, 3) == DC_FREE);
        CHECK(donorClass(deadTarget, 1, 3) == DC_FREE);
        // A tracked arrival still below its share is never stripped, even when its src is high enough otherwise.
        DonorView fromArrival = eff;
        fromArrival.srcIsArrival = true;
        fromArrival.src = 3;
        CHECK(donorClass(fromArrival, 0, 3) == DC_NONE);
        fromArrival.src = 4;
        CHECK(donorClass(fromArrival, 0, 3) == DC_EFFECTIVE_FIGHT);
    }
    // 6 hunters on 6 targets (share 1): every target has src == 1, so a moving fighter on it never donates: the
    // arrival waits for a free hunter instead of stripping a target to zero.
    {
        const int share = shareFor(6, 6);
        CHECK(share == 1);
        DonorView onTarget;
        onTarget.mode = 2;
        onTarget.liveTarget = true;
        onTarget.src = 1;
        CHECK(donorClass(onTarget, 0, share) == DC_NONE);
        onTarget.src = 2;  // one target holds two hunters: one can be spared
        CHECK(donorClass(onTarget, 0, share) == DC_MOVING);
    }
    // Ranking: class first, then the more crowded source, then distance.
    CHECK(betterDonor({DC_FREE, 0, 90.f}, {DC_MOVING, 5, 1.f}));
    CHECK(betterDonor({DC_MOVING, 4, 80.f}, {DC_MOVING, 2, 1.f}));  // most crowded source before distance
    CHECK(betterDonor({DC_MOVING, 3, 10.f}, {DC_MOVING, 3, 12.f}));
    CHECK(!betterDonor({DC_MOVING, 3, 12.f}, {DC_MOVING, 3, 10.f}));
    CHECK(!betterDonor({DC_EFFECTIVE_FIGHT, 9, 1.f}, {DC_IDLE_FIGHT, 2, 99.f}));
    std::printf("truce_arrivals_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
