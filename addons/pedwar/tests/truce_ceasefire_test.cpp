// Pure tests for src\truce_ceasefire.h (0.5.13-dev truce crossfire ceasefire v3 rule). No game needed.
// MSVC: cl /nologo /std:c++17 /EHsc /W4 /WX tests\truce_ceasefire_test.cpp /Fe:build\truce_ceasefire_test.exe
#include "../src/truce_ceasefire.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    using namespace trucefire;
    const float rivalMax = 30.f, policeLead = 8.f, ownSlack = 5.f;
    const float none = -1.f;
    // Baseline: rival within 30 m, police at least 8 m farther than the rival, no own target.
    CHECK(rivalFightSuspect(20.f, 28.f, none, false, rivalMax, policeLead, ownSlack));
    CHECK(rivalFightSuspect(0.f, 8.f, none, false, rivalMax, policeLead, ownSlack));
    CHECK(rivalFightSuspect(18.f, 26.f, none, false, rivalMax, policeLead, ownSlack));
    CHECK(rivalFightSuspect(2.f, 1e9f, none, false, rivalMax, policeLead, ownSlack));   // no police at all
    // Rival range boundary: 30 m is still in range, 30.1 is not.
    CHECK(rivalFightSuspect(30.f, 38.f, none, false, rivalMax, policeLead, ownSlack));
    CHECK(!rivalFightSuspect(30.1f, 45.f, none, false, rivalMax, policeLead, ownSlack));
    CHECK(!rivalFightSuspect(100.f, 1e9f, none, false, rivalMax, policeLead, ownSlack));
    // Police lead boundary: police - rival == 8 passes, 7.99 does not (no absolute police-clear radius any more).
    CHECK(rivalFightSuspect(20.f, 28.f, none, false, rivalMax, policeLead, ownSlack));
    CHECK(!rivalFightSuspect(20.f, 27.99f, none, false, rivalMax, policeLead, ownSlack));
    CHECK(!rivalFightSuspect(30.f, 37.f, none, false, rivalMax, policeLead, ownSlack));   // diff 7
    CHECK(rivalFightSuspect(30.f, 38.f, none, false, rivalMax, policeLead, ownSlack));    // diff 8
    // No 25 m police-clear shield (v2 rule removed): a rival 1 m away with a cop 9 m away is suspect, the same near a
    // cop at any distance.
    CHECK(rivalFightSuspect(1.f, 9.f, none, false, rivalMax, policeLead, ownSlack));
    CHECK(rivalFightSuspect(10.f, 18.f, none, false, rivalMax, policeLead, ownSlack));
    CHECK(rivalFightSuspect(10.f, 25.f, none, false, rivalMax, policeLead, ownSlack));
    CHECK(rivalFightSuspect(10.f, 40.f, none, false, rivalMax, policeLead, ownSlack));    // old 55 m shield gone
    // Police closer to the rival than the lead (cop fight cluster): protected.
    CHECK(!rivalFightSuspect(22.f, 29.f, none, false, rivalMax, policeLead, ownSlack));   // diff 7
    CHECK(rivalFightSuspect(22.f, 30.f, none, false, rivalMax, policeLead, ownSlack));    // diff exactly 8 passes
    CHECK(!rivalFightSuspect(25.f, 30.f, none, false, rivalMax, policeLead, ownSlack));   // diff 5
    // Own-target exception: own live target same floor and within rival + 5 m protects.
    CHECK(!rivalFightSuspect(10.f, 30.f, 15.f, true, rivalMax, policeLead, ownSlack));    // own 15 == rival+5 -> shielded
    CHECK(!rivalFightSuspect(10.f, 30.f, 10.f, true, rivalMax, policeLead, ownSlack));    // own target is the rival? closer -> shielded
    CHECK(!rivalFightSuspect(10.f, 30.f, 0.f, true, rivalMax, policeLead, ownSlack));     // own 0 is within rival+5
    CHECK(rivalFightSuspect(10.f, 30.f, 15.01f, true, rivalMax, policeLead, ownSlack));   // own 0.01 beyond -> suspect
    CHECK(rivalFightSuspect(10.f, 30.f, 26.f, true, rivalMax, policeLead, ownSlack));     // own 26 far beyond -> suspect
    // Own target on another floor or unknown height never shields.
    CHECK(rivalFightSuspect(10.f, 30.f, 15.f, false, rivalMax, policeLead, ownSlack));    // other floor
    CHECK(rivalFightSuspect(10.f, 30.f, -1.f, true, rivalMax, policeLead, ownSlack));     // no own target
    // Own-target exception does not apply to a rival out of range either.
    CHECK(!rivalFightSuspect(31.f, 60.f, 31.f, true, rivalMax, policeLead, ownSlack));
    // 0.5.13-dev indoor/wanted acquisition exemption.
    CHECK(ceasefireExempt(true, false, 0));    // indoor exit move always exempt
    CHECK(ceasefireExempt(true, true, 2));     // exit + wanted hunter
    CHECK(ceasefireExempt(false, true, 1));    // wanted alliance: active hunter
    CHECK(ceasefireExempt(false, true, 2));
    CHECK(ceasefireExempt(false, true, 3));
    CHECK(!ceasefireExempt(false, true, 0));   // wanted but not hunting: normal detector
    CHECK(!ceasefireExempt(false, false, 1));  // no wanted, not exiting: normal detector
    CHECK(!ceasefireExempt(false, false, 0));
    // 0.5.13-dev truce hunting-order shield: live law target / active mode order.
    const float fightOut = 55.f;
    CHECK(!lawHuntInProgress(1, -1.f, true, fightOut));      // no live own target
    CHECK(!lawHuntInProgress(2, -1.f, true, fightOut));      // moving state without a live target
    CHECK(!lawHuntInProgress(0, 20.f, true, fightOut));      // no hunt order
    CHECK(!lawHuntInProgress(3, 20.f, true, fightOut));      // search order is not shielded
    CHECK(lawHuntInProgress(1, 55.f, true, fightOut));       // fight target at the boundary
    CHECK(lawHuntInProgress(1, 0.f, true, fightOut));
    CHECK(!lawHuntInProgress(1, 55.1f, true, fightOut));     // too far for a fight order
    CHECK(!lawHuntInProgress(1, 20.f, false, fightOut));     // other-floor fight target
    CHECK(lawHuntInProgress(2, 55.f, true, fightOut));       // moving to a live target
    CHECK(lawHuntInProgress(2, 120.f, false, fightOut));     // stairs/route to another floor still shielded
    CHECK(lawHuntInProgress(2, 0.f, true, fightOut));
    std::printf("truce_ceasefire_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
