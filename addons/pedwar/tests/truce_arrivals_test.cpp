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

    // Aggressive acquisition: a live target keeps at least one acting hunter; a two-hunter effective fight may
    // give ONE donor to a brand-new arrival (old target keeps one), and a lone mover close to the arrival may be
    // turned toward it. A lone fighter actually fighting is never pulled.
    {
        DonorView moving;  // mode 2, live target, src 2
        moving.mode = 2;
        moving.liveTarget = true;
        moving.src = 2;
        CHECK(donorClass(moving, 0, 3) == DC_MOVING);
        moving.src = 1;  // after claims.remove(oldTarget) on the first hand-over; default 0 distances: not near
        CHECK(donorClass(moving, 0, 3) == DC_NONE);
        CHECK(donorClass(moving, 1, 3) == DC_NONE);
        DonorView loneMover = moving;
        loneMover.dist = 20.f;
        loneMover.distToOwnTarget = 50.f;  // 30 m nearer, within 50 m: near enough to turn
        CHECK(donorClass(loneMover, 0, 3) == DC_MOVING);
        CHECK(donorClass(loneMover, 1, 3) == DC_NONE);  // extras still need src >= 2
        loneMover.distToOwnTarget = 25.f;               // only 5 m nearer: not worth turning
        CHECK(donorClass(loneMover, 0, 3) == DC_NONE);
        DonorView fight = moving;  // mode 1 effective fight at src 1: never
        fight.mode = 1;
        fight.effectiveFight = true;
        CHECK(donorClass(fight, 0, 3) == DC_NONE);
        fight.src = 2;  // first hunter may leave one on the old target
        CHECK(donorClass(fight, 0, 3) == DC_EFFECTIVE_FIGHT);
        CHECK(donorClass(fight, 1, 3) == DC_NONE);
    }
    // Live check and leash: a failed check or a position beyond the leash only skips the arrival for the short
    // retry delay (retryAt); the pull is counted only when the order really landed on the arrival.
    CHECK(arrivalUsable(true, true));
    CHECK(!arrivalUsable(true, false));   // outside the leash: never pulled to
    CHECK(!arrivalUsable(false, true));   // dead or gone
    CHECK(arrivalWentStale(true, false)); // validated and failed -> skip for the retry delay
    CHECK(!arrivalWentStale(true, true)); // still live: not skipped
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
    // Zero-hunter arrival with every target fighting (mode 1 effective): the first hunter may come from a
    // two-hunter fight (src >= 2, one remains); the second and later hunters never take from src 2.
    {
        DonorView eff;
        eff.mode = 1;
        eff.liveTarget = true;
        eff.effectiveFight = true;
        eff.src = 2;
        CHECK(donorClass(eff, 0, 3) == DC_EFFECTIVE_FIGHT);  // first hunter leaves one on the old target
        CHECK(donorClass(eff, 1, 3) == DC_NONE);             // second hunter never breaks up a two-hunter fight
        eff.src = 3;
        CHECK(donorClass(eff, 0, 3) == DC_EFFECTIVE_FIGHT);  // first hunter on an arrival with zero
        CHECK(donorClass(eff, 1, 3) == DC_NONE);             // not near at default distances: no extra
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

    // Extras (have >= 1) come from a free fighter, a genuinely nearby mover, or a nearby effective fight with
    // src >= 3 (two remain on the old target).
    {
        DonorView freev;  // no live target: class 0 donates as an extra
        freev.mode = 3;
        CHECK(donorClass(freev, 1, 3) == DC_FREE);
        DonorView near;  // moving, target 90 m, arrival 30 m away: 60 m nearer -> nearby
        near.mode = 2;
        near.liveTarget = true;
        near.src = 3;
        near.dist = 30.f;
        near.distToOwnTarget = 90.f;
        CHECK(donorClass(near, 1, 3) == DC_MOVING);
        CHECK(donorClass(near, 0, 3) == DC_MOVING);
        near.distToOwnTarget = 30.f + kExtraNearerMargin - 0.1f;  // just under the margin: not worth turning
        CHECK(donorClass(near, 1, 3) == DC_NONE);
        near.distToOwnTarget = 30.f + kExtraNearerMargin;  // exactly kExtraNearerMargin nearer: allowed
        CHECK(moverNearArrival(near));
        near.distToOwnTarget = 30.f + kExtraNearerMargin - 0.1f;
        CHECK(!moverNearArrival(near));
        near.dist = kExtraMaxDist + 1.f;  // beyond kExtraMaxDist
        near.distToOwnTarget = 200.f;
        CHECK(!moverNearArrival(near));
        CHECK(donorClass(near, 1, 3) == DC_NONE);
        near.dist = kExtraMaxDist;  // at the maximum distance
        CHECK(moverNearArrival(near));
        near.src = 2;  // a two-hunter mover may also be an extra when nearby (src >= 2)
        near.dist = 30.f;
        near.distToOwnTarget = 90.f;
        CHECK(donorClass(near, 1, 3) == DC_MOVING);
        DonorView nearFight;  // effective fight, src 3, arrival 25 m away and much nearer than old target
        nearFight.mode = 1;
        nearFight.liveTarget = true;
        nearFight.effectiveFight = true;
        nearFight.src = 3;
        nearFight.dist = 25.f;
        nearFight.distToOwnTarget = 60.f;
        CHECK(donorClass(nearFight, 1, 3) == DC_EFFECTIVE_FIGHT);
        nearFight.src = 2;  // extras never break up a two-hunter fight
        CHECK(donorClass(nearFight, 1, 3) == DC_NONE);
        nearFight.src = 3;
        nearFight.dist = kExtraMaxDist + 1.f;  // too far for an extra
        nearFight.distToOwnTarget = 200.f;
        CHECK(donorClass(nearFight, 1, 3) == DC_NONE);
    }
    // Extras window: an arrival is served as an extra only while fresh (not after it reached its share once);
    // after the window or once topped, it is an ordinary target (a zero re-serve reopens a fresh window).
    {
        CHECK(extrasOpen(false, 0.0));
        CHECK(extrasOpen(false, kExtraWindowS));
        CHECK(!extrasOpen(false, kExtraWindowS + 0.1));  // window expired: normal picking from now on
        CHECK(!extrasOpen(true, 1.0));                   // topped up once: never an extra again
        CHECK(serveKind(false, 0, 3, false, 1.0, 0.0) == SK_FIRST);
        CHECK(serveKind(true, 1, 3, false, 1.0, 0.0) == SK_EXTRA);
        CHECK(serveKind(true, 2, 3, false, 1.0, 0.0) == SK_EXTRA);
        CHECK(serveKind(true, 1, 3, true, 1.0, 0.0) == SK_NONE);
        CHECK(serveKind(true, 1, 3, false, kExtraWindowS + 1.0, 0.0) == SK_NONE);
        CHECK(serveKind(true, 3, 3, false, 1.0, 0.0) == SK_NONE);  // at share
        CHECK(serveKind(false, 3, 3, false, 1.0, 0.0) == SK_NONE);
    }
    // Zero-hunter re-serve with a growing delay.
    {
        CHECK(serveKind(true, 0, 3, false, 5.0, 0.0) == SK_RESERVE);   // waited long enough: serve again
        CHECK(serveKind(true, 0, 3, false, 5.0, 3.0) == SK_NONE);      // still waiting
        CHECK(serveKind(false, 0, 3, false, 5.0, 100.0) == SK_FIRST);  // never served: the delay does not apply
        CHECK(zeroReserveDelayS(0) == kZeroReserveBaseS);
        CHECK(zeroReserveDelayS(1) == 2.0 * kZeroReserveBaseS);
        CHECK(zeroReserveDelayS(2) == 4.0 * kZeroReserveBaseS);
        CHECK(zeroReserveDelayS(20) == kZeroReserveCapS);  // bounded: an unreachable officer cannot drain hunters
    }
    // Nearer-police switch with hysteresis: runner with own target at 90 m meets an officer at 30 m.
    {
        CHECK(nearerPoliceSwitch(90.f, 30.f, kSwitchHoldS));       // 60 m nearer -> switch
        CHECK(!nearerPoliceSwitch(90.f, 30.f, kSwitchHoldS - 0.1)); // too soon after the last switch
        CHECK(nearerPoliceSwitch(90.f, 75.f, 100.0));              // exactly 15 m nearer: switch
        CHECK(!nearerPoliceSwitch(90.f, 75.1f, 100.0));            // only 14.9 m nearer (< 15): no switch
        CHECK(nearerPoliceSwitch(30.f, 5.f, 9.0));                 // rival at 5 m, officer at 30 m: switch
        // Two officers at a similar distance: after switching to one at 30 m, the other at 28 m is only 2 m
        // nearer and never pulls him off; an officer at 8 m (beside him) is 22 m nearer and does.
        CHECK(!nearerPoliceSwitch(30.f, 28.f, 20.0));
        CHECK(nearerPoliceSwitch(30.f, 30.f - kSwitchSaveM, 100.0));        // exactly kSwitchSaveM nearer: switch
        CHECK(!nearerPoliceSwitch(30.f, 30.f - kSwitchSaveM + 0.1f, 100.0)); // under the margin: no switch
        CHECK(nearerPoliceSwitch(30.f, 8.f, 20.0));
        CHECK(!nearerPoliceSwitch(30.f, 8.f, kSwitchHoldS - 0.1));  // and not inside the hold
    }
    // Detector protection by a same-floor officer: any hunt mode is left alone, mode 0 is not.
    {
        CHECK(policeProtects(1, 40.f));
        CHECK(policeProtects(2, 40.f));
        CHECK(policeProtects(3, 55.f));
        CHECK(!policeProtects(1, 55.1f));
        CHECK(!policeProtects(0, 10.f));  // mode 0: nothing to do with police, two-distance rule only
    }
    // 0.5.13-dev reinforcements fix (review): the share test now comes before the free-fighter branch, so a free
    // fighter is not donated to an arrival that already has its share (but is below share: still class 0).
    {
        DonorView freeF;  // no live target: class 0
        freeF.mode = 0;
        freeF.liveTarget = false;
        CHECK(donorClass(freeF, 0, 2) == DC_FREE);
        CHECK(donorClass(freeF, 1, 2) == DC_FREE);
        CHECK(donorClass(freeF, 2, 2) == DC_NONE);  // at share: no donation, free or not
        CHECK(donorClass(freeF, 3, 2) == DC_NONE);
        DonorView mover;  // live target, moving, would be DC_MOVING at have 0
        mover.mode = 2;
        mover.liveTarget = true;
        mover.src = 3;
        mover.dist = 10.f;
        mover.distToOwnTarget = 40.f;
        CHECK(donorClass(mover, 0, 2) == DC_MOVING);
        CHECK(donorClass(mover, 2, 2) == DC_NONE);
        // Invalid/excluded and avoiding still win over everything.
        DonorView ex = freeF;
        ex.excluded = true;
        CHECK(donorClass(ex, 0, 2) == DC_NONE);
    }
    // Arrival slot reuse (0.5.13-dev reinforcements fix): free slots first, then the oldest finished slot; never a
    // live unfinished one; exact classification of what a replaced entry counts as.
    {
        ArrivalSlot s[4];
        bool reused = true;
        CHECK(arrivalSlotFor(s, 4, &reused) == 0);  // first free slot
        CHECK(!reused);
        s[0].used = true;
        s[0].at = 10.0;
        s[1].used = true;
        s[1].at = 20.0;
        s[2].used = true;
        s[2].at = 30.0;
        CHECK(arrivalSlotFor(s, 4, &reused) == 3);  // last free slot
        s[3].used = true;
        reused = true;
        CHECK(arrivalSlotFor(s, 4, &reused) == -1);  // full of live unfinished arrivals: not tracked
        CHECK(!reused);
        s[1].reusable = true;  // finished at 20 s, finished at 30 s, finished at 10 s
        s[2].reusable = true;
        s[0].reusable = true;
        s[3].reusable = false;  // still live and unfinished: never evicted
        CHECK(arrivalSlotFor(s, 4, &reused) == 0);  // oldest finished slot (at 10)
        CHECK(reused);
        s[0].used = false;
        CHECK(arrivalSlotFor(s, 4, &reused) == 0);  // a freed slot is taken before any eviction
        CHECK(!reused);
        CHECK(arrivalSlotFor(nullptr, 4, &reused) == -1);
        CHECK(arrivalSlotFor(s, 0, &reused) == -1);
        CHECK(arrivalReusable(true, true, false));    // first order given and share reached
        CHECK(arrivalReusable(false, false, true));   // ped gone: nothing more to serve
        CHECK(!arrivalReusable(true, false, false));  // finished one order, share not reached, alive: keep
        CHECK(!arrivalReusable(false, false, false)); // never served, alive: keep (could still be served)
        // A replaced entry is classified the way huntArrivalFinalize would count it (review 9), not always "never".
        CHECK(arrivalEvicted(true, false, false) == EV_DONE);       // already timed: nothing more to count
        CHECK(arrivalEvicted(true, true, true) == EV_DONE);
        CHECK(arrivalEvicted(false, false, true) == EV_GONE);       // never ordered, ped gone: gone
        CHECK(arrivalEvicted(false, false, false) == EV_GONE);
        CHECK(arrivalEvicted(false, true, false) == EV_OUT_LEASH);  // never ordered, alive outside the band
        CHECK(arrivalEvicted(false, true, true) == EV_NEVER);       // never ordered, alive inside: never served
        int next = 0;
        for (int i = 0; i < kArrivalRetiredMax; ++i) next = arrivalRetireNext(next);
        CHECK(next == 0);  // ring comes back to start after kArrivalRetiredMax writes
        // Retired handles expire by age so a reused ped handle cannot match an old eviction forever.
        CHECK(arrivalRetiredActive(100.0, 100.0));                 // just retired
        CHECK(arrivalRetiredActive(100.0, 100.0 + kArrivalRetiredAgeS));  // boundary still active
        CHECK(!arrivalRetiredActive(100.0, 100.0 + kArrivalRetiredAgeS + 0.1));  // expired: reused handle allowed
        CHECK(!arrivalRetiredActive(100.0, 99.0));                 // clock before retirement: not active
    }
    std::printf("truce_arrivals_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
