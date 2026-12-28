// Pure tests for src\truce_ceasefire.h (0.5.13-dev truce crossfire ceasefire v2 two-distance rule). No game needed.
// MSVC: cl /nologo /std:c++17 /EHsc /W4 /WX tests\truce_ceasefire_test.cpp /Fe:build\truce_ceasefire_test.exe
#include "../src/truce_ceasefire.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    using namespace trucefire;
    const float rivalMax = 30.f, policeClear = 25.f, margin = 12.f;
    // Baseline: rival within 30 m, police beyond 25 m and at least 12 m farther than the rival.
    CHECK(rivalFightSuspect(20.f, 45.f, rivalMax, policeClear, margin));
    CHECK(rivalFightSuspect(0.f, 25.1f, rivalMax, policeClear, margin));
    CHECK(rivalFightSuspect(18.f, 30.f, rivalMax, policeClear, margin));
    // Rival range boundary: 30 m is still a rival in range, anything beyond is not.
    CHECK(rivalFightSuspect(30.f, 45.f, rivalMax, policeClear, margin));
    CHECK(!rivalFightSuspect(30.1f, 45.f, rivalMax, policeClear, margin));
    CHECK(!rivalFightSuspect(100.f, 1e9f, rivalMax, policeClear, margin));
    // No police in the clear radius: 25 is not clear, just above is.
    CHECK(!rivalFightSuspect(10.f, 25.f, rivalMax, policeClear, margin));
    CHECK(!rivalFightSuspect(0.f, 20.f, rivalMax, policeClear, margin));
    CHECK(rivalFightSuspect(10.f, 25.1f, rivalMax, policeClear, margin));
    // Police margin boundary: police - rival >= 12 (exactly 12 passes, 11.99 does not).
    CHECK(rivalFightSuspect(20.f, 32.f, rivalMax, policeClear, margin));
    CHECK(!rivalFightSuspect(20.f, 31.99f, rivalMax, policeClear, margin));
    CHECK(!rivalFightSuspect(28.f, 39.f, rivalMax, policeClear, margin));   // diff 11
    CHECK(rivalFightSuspect(28.f, 40.f, rivalMax, policeClear, margin));    // diff 12
    // No police at all (1e9 sentinel) and a rival beside the fighter: suspect.
    CHECK(rivalFightSuspect(2.f, 1e9f, rivalMax, policeClear, margin));
    CHECK(rivalFightSuspect(30.f, 1e9f, rivalMax, policeClear, margin));
    // The own-hunt-target shield and the 55 m police shield are gone: a fighter inside the old 26-55 m police band
    // is suspect whenever the rival is clearly closer than that officer.
    CHECK(rivalFightSuspect(10.f, 40.f, rivalMax, policeClear, margin));    // police at 40 m (old 55 m shield)
    CHECK(rivalFightSuspect(10.f, 55.f, rivalMax, policeClear, margin));
    // Police closer to the rival than the margin (a cop fight cluster) stays protected.
    CHECK(!rivalFightSuspect(22.f, 30.f, rivalMax, policeClear, margin));   // diff 8
    CHECK(!rivalFightSuspect(25.f, 30.f, rivalMax, policeClear, margin));   // diff 5
    // No police at all with a rival exactly at the range limit is still suspect; a rival 0.1 m beyond is not.
    CHECK(rivalFightSuspect(30.f, 30.f + margin, rivalMax, policeClear, margin));   // diff exactly 12
    CHECK(!rivalFightSuspect(30.f, 30.f + margin - 0.01f, rivalMax, policeClear, margin));
    std::printf("truce_ceasefire_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
