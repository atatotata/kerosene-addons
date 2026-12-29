// Pure tests for src\indoor_exit.h (0.5.13-dev indoor hunt exits: inside fighter, outside target). No game needed.
// MSVC: cl /nologo /std:c++17 /EHsc /W4 /WX tests\indoor_exit_test.cpp /Fe:build\indoor_exit_test.exe
#include "../src/indoor_exit.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    using namespace indoorexit;
    // State values are fixed (they are mapped from the host ped_indoors states 0/1/2). Read through volatile copies
    // so /W4 /WX does not flag the checks as constant conditions.
    volatile int unknown = kUnknown, inside = kInside, outside = kOutside;
    CHECK(unknown == 0);
    CHECK(inside == 1);
    CHECK(outside == 2);
    // Only inside fighter + outside target asks for an exit move.
    CHECK(mismatchExit(kInside, kOutside));
    CHECK(!mismatchExit(kUnknown, kOutside));
    CHECK(!mismatchExit(kInside, kUnknown));
    CHECK(!mismatchExit(kUnknown, kUnknown));
    CHECK(!mismatchExit(kInside, kInside));
    CHECK(!mismatchExit(kOutside, kOutside));
    CHECK(!mismatchExit(kOutside, kInside));
    CHECK(!mismatchExit(kOutside, kUnknown));
    CHECK(!mismatchExit(kUnknown, kInside));
    // Values outside the three known states never request an exit move.
    CHECK(!mismatchExit(3, kOutside));
    CHECK(!mismatchExit(kInside, 3));
    CHECK(!mismatchExit(-1, kOutside));
    CHECK(!mismatchExit(kInside, -1));
    // Law-target restriction (re-review 2, N1): targetAllowed(knownFighter, lawFighter) = !knownFighter || lawFighter.
    // A known tracked fighter (known = true) passes only when it is law: truce cop, wanted cop and law-type faction
    // all map to law = true (allowed); rival gang fighters, holdouts, animals, partners and the player are known
    // non-law fighters (law = false, denied). A handle that is not one of our fighters (known = false, the ambient
    // law handles manhunt passes) is allowed whatever the law flag says. Volatile copies keep /W4 /WX from treating
    // the calls as constant conditions.
    volatile bool known = true, law = true;
    CHECK(targetAllowed(known, law));        // known law fighter (truce cop / wanted cop / law faction)
    law = false;
    CHECK(!targetAllowed(known, law));       // known rival gang fighter / holdout / animal / partner / player
    known = false;
    CHECK(targetAllowed(known, law));        // ambient handle, not a tracked Fighter (manhunt ambient law)
    law = true;
    CHECK(targetAllowed(known, law));        // ambient handle with law flag set
    // Combined with the state rule: an inside fighter's exit needs a known-outside target and an allowed target.
    known = true;
    CHECK(mismatchExit(kInside, kOutside) && targetAllowed(known, law));
    law = false;
    CHECK(mismatchExit(kInside, kOutside) && !targetAllowed(known, law));
    std::printf("indoor_exit_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
