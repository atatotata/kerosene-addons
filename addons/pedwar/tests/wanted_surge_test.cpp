// Pure tests for src\wanted_surge.h (0.5.13-dev 5-star gang surge rules). No game needed.
// MSVC: cl /nologo /std:c++17 /EHsc /W4 /WX tests\wanted_surge_test.cpp /Fe:build\wanted_surge_test.exe
#include "../src/wanted_surge.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    using namespace wanted_surge;
    // Trigger levels: 0-4 do not arm, 5 is level 1, 6 and above level 2.
    CHECK(level(-3) == 0);
    CHECK(level(0) == 0);
    CHECK(level(1) == 0);
    CHECK(level(2) == 0);
    CHECK(level(3) == 0);
    CHECK(level(4) == 0);
    CHECK(level(5) == 1);
    CHECK(level(6) == 2);
    CHECK(level(7) == 2);
    CHECK(!armed(0));
    CHECK(!armed(4));
    CHECK(armed(5));
    CHECK(armed(6));
    CHECK(armed(7));

    // Tempo: 5 stars is the slower level-1 tempo, 6+ the faster one; level 0 falls back to the slow values.
    CHECK(footInterval(1) == 1.5);
    CHECK(footInterval(2) == 1.0);
    CHECK(footBatch(1) == 6);
    CHECK(footBatch(2) == 8);
    CHECK(vehInterval(1) == 8.0);
    CHECK(vehInterval(2) == 6.0);
    CHECK(airInterval(1) == 24.0);
    CHECK(airInterval(2) == 18.0);
    CHECK(footInterval(0) == 1.5);
    CHECK(footBatch(0) == 6);

    // Effective tier: the surge forces 4 and otherwise the escalation tier passes through untouched.
    CHECK(effectiveTier(-1, false) == -1);
    CHECK(effectiveTier(2, false) == 2);
    CHECK(effectiveTier(4, false) == 4);
    CHECK(effectiveTier(-1, true) == 4);
    CHECK(effectiveTier(0, true) == 4);
    CHECK(effectiveTier(2, true) == 4);
    CHECK(effectiveTier(4, true) == 4);

    // Grace: not active, at 5+ stars, without a start time or before 5 s never ends; at and after 5 s it ends.
    CHECK(!graceDone(false, 0, 100.0, 90.0));
    CHECK(!graceDone(true, 0, 100.0, -1.0));
    CHECK(!graceDone(true, 5, 100.0, 90.0));
    CHECK(!graceDone(true, 6, 100.0, 90.0));
    CHECK(!graceDone(true, 0, 100.0, 96.0));          // 4 s below: still running
    CHECK(!graceDone(true, 0, 100.0, 95.01));         // 4.99 s below
    CHECK(graceDone(true, 0, 100.0, 95.0));           // exactly 5 s
    CHECK(graceDone(true, 0, 100.0, 90.0));
    CHECK(graceDone(true, 0, 100.0, 50.0, 5.0));
    CHECK(!graceDone(true, 0, 100.0, 97.0, 5.0));
    CHECK(graceDone(true, 0, 102.0, 97.0, 5.0));

    // Coalition predicate: only during a surge are two partner factions neutral.
    CHECK(partnerVsPartnerNeutral(true, true, true));
    CHECK(!partnerVsPartnerNeutral(false, true, true));
    CHECK(!partnerVsPartnerNeutral(true, true, false));
    CHECK(!partnerVsPartnerNeutral(true, false, true));
    CHECK(!partnerVsPartnerNeutral(true, false, false));

    // Law scan radius: never below 200 m, wider only when the backup radius setting is wider.
    CHECK(scanRadius(0) == 200.f);
    CHECK(scanRadius(150) == 200.f);
    CHECK(scanRadius(200) == 200.f);
    CHECK(scanRadius(250) == 250.f);

    // Launcher draw frequency: surge forces at least High (2) without lowering a saved High; off passes through.
    CHECK(launcherFreqForDraw(0, false) == 0);
    CHECK(launcherFreqForDraw(1, false) == 1);
    CHECK(launcherFreqForDraw(2, false) == 2);
    CHECK(launcherFreqForDraw(0, true) == 2);
    CHECK(launcherFreqForDraw(1, true) == 2);
    CHECK(launcherFreqForDraw(2, true) == 2);
    CHECK(launcherFreqForDraw(-1, true) == 2);
    CHECK(launcherFreqForDraw(5, true) == 2);

    // Surge vehicle reserve: 0 when off, 7 slots when on; wanted reserve is released to 0 while the surge runs;
    // vehicles add the reserve back to spawnRoom()'s reported room (never below 0).
    CHECK(vehicleReserveSlots(false) == 0);
    CHECK(vehicleReserveSlots(true) == 9);
    CHECK(wantedReserveWithSurge(2, false) == 2);
    CHECK(wantedReserveWithSurge(2, true) == 0);
    CHECK(wantedReserveWithSurge(0, false) == 0);
    CHECK(wantedReserveWithSurge(-3, false) == 0);
    CHECK(vehicleRoomFromReported(0, false) == 0);
    CHECK(vehicleRoomFromReported(0, true) == 9);
    CHECK(vehicleRoomFromReported(2, true) == 11);
    CHECK(vehicleRoomFromReported(-9, true) == 0);
    CHECK(vehicleRoomFromReported(-11, true) == 0);
    CHECK(vehicleRoomFromReported(-2, false) == 0);
    // Worst-case surge plan at the default 48 cap (default crew 3): foot leaves 9 free. Car 1 needs room >= 4 and
    // reserves 3, car 2 still sees room 6 and reserves 3, then the aircraft sees the remaining 3 and posts.
    int freeAfterFoot = 9;
    int reportedWithFoot = freeAfterFoot - 9;
    int carRoom = vehicleRoomFromReported(reportedWithFoot, true);
    CHECK(carRoom == 9);
    CHECK(carRoom >= 3 + 1);
    int roomAfterCar1 = carRoom - 3;
    CHECK(roomAfterCar1 >= 3 + 1);
    int roomAfterCar2 = roomAfterCar1 - 3;
    CHECK(roomAfterCar2 >= 3);
    // Crew 4: the first car (needs 5, reserves 4) leaves 5, so a second crew-4 car also passes its check and
    // reserves 4, leaving 1: the aircraft then waits for a slot to open instead of posting on the same pass.
    int crew4CarRoom = vehicleRoomFromReported(0, true);
    CHECK(crew4CarRoom >= 4 + 1);
    int crew4AfterTwoCars = crew4CarRoom - 4 - 4;
    CHECK(crew4AfterTwoCars < 3);

    // Keep wanted down suppression: armed Wanted backup or armed surge suppresses it; neither keeps it on.
    CHECK(!suppressesKeepWantedDown(false, false));
    CHECK(suppressesKeepWantedDown(true, false));
    CHECK(suppressesKeepWantedDown(false, true));
    CHECK(suppressesKeepWantedDown(true, true));

    // Truce gate: a truce may never run while the surge is active.
    CHECK(truceAllowed(true, false));
    CHECK(!truceAllowed(true, true));
    CHECK(!truceAllowed(false, false));
    CHECK(!truceAllowed(false, true));

    // Surge hostility: partner x partner friendly, partner x non-partner hostile (same-camp law included),
    // non-partner pairs not decided by the surge.
    CHECK(!surgeHostile(true, true));
    CHECK(surgeHostile(true, false));
    CHECK(surgeHostile(false, true));
    CHECK(!surgeHostile(false, false));

    // Wanted-cop reserve wanted: 0 when the war is off, the truce is not armed or the surge suppresses truce.
    CHECK(truceReserveWanted(true, true, 4, 1, false) == 3);
    CHECK(truceReserveWanted(true, true, 4, 4, false) == 0);
    CHECK(truceReserveWanted(true, true, 4, 6, false) == 0);
    CHECK(truceReserveWanted(true, true, 4, 1, true) == 0);
    CHECK(truceReserveWanted(true, false, 4, 1, false) == 0);
    CHECK(truceReserveWanted(false, true, 4, 1, false) == 0);

    // Hunt band: truce area when truce hunts, surge scan when the surge hunts, the wider of both when both do.
    CHECK(huntBandBase(false, 0.f, false, 0.f) == 0.f);
    CHECK(huntBandBase(true, 100.f, false, 0.f) == 100.f);
    CHECK(huntBandBase(false, 100.f, true, 200.f) == 200.f);
    CHECK(huntBandBase(true, 100.f, true, 200.f) == 200.f);
    CHECK(huntBandBase(true, 250.f, true, 200.f) == 250.f);
    CHECK(huntBandRadius(true, 100.f, false, 0.f) == 150.f);
    CHECK(huntBandRadius(true, 100.f, true, 200.f) == 250.f);
    CHECK(huntBandRadius(true, 250.f, true, 200.f) == 300.f);
    CHECK(huntSearchLimit(true, 100.f, false, 0.f) == 95.f);
    CHECK(huntSearchLimit(true, 100.f, true, 200.f) == 195.f);
    CHECK(huntSearchLimit(true, 250.f, true, 200.f) == 245.f);
    CHECK(huntSearchLimit(false, 0.f, false, 0.f) == 10.f);  // floor 10 m, never negative

    std::printf("wanted_surge_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
