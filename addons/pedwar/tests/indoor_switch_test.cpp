// Pure tests for src\indoor_switch.h (0.5.13-dev indoor launcher stow decision rules). No game needed.
// MSVC: cl /nologo /std:c++17 /EHsc /W4 /WX tests\indoor_switch_test.cpp /Fe:build\indoor_switch_test.exe
#include "../src/indoor_switch.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    using namespace indoorswitch;
    // Two agreeing reads: the second must be at least needS after the first counted read.
    CHECK(!pairReady(0, 0.0, 1.0, 0.75));
    CHECK(!pairReady(1, 10.0, 10.7, 0.75));
    CHECK(pairReady(2, 10.0, 10.75, 0.75));
    CHECK(pairReady(2, 10.0, 12.0, 2.0));
    CHECK(!pairReady(2, 10.0, 11.99, 2.0));
    // Inside may act faster than outside.
    CHECK(pairReady(2, 0.0, 0.75, 0.75) && !pairReady(2, 0.0, 0.75, 2.0));
    // A doorway flicker (two reads 0.3 s apart) never confirms either way.
    CHECK(!pairReady(2, 0.0, 0.3, 0.75));
    // Minimum switch gap and retry backoff.
    CHECK(gapOpen(10.0, 0.0, 0.0, 6.0));
    CHECK(!gapOpen(5.9, 0.0, 0.0, 6.0));
    CHECK(gapOpen(6.0, 0.0, 0.0, 6.0));
    CHECK(!gapOpen(100.0, 0.0, 105.0, 6.0));   // refused switch: nextTryAt in the future blocks
    CHECK(gapOpen(105.0, 0.0, 105.0, 6.0));
    CHECK(!gapOpen(20.0, 19.0, 0.0, 6.0));     // just switched: gap blocks even long after nextTryAt
    // Pick block expires on its own (a non-holder's indoor probe never sticks for the war).
    CHECK(pickBlocked(10.0, 13.0));
    CHECK(!pickBlocked(13.0, 13.0));
    CHECK(!pickBlocked(20.0, 13.0));
    CHECK(!pickBlocked(0.0, -1e9));
    // Pending timeout: must exceed the worst serial-worker backlog (one removal per job, ~4.5 s each).
    CHECK(!overdue(100.0 + 239.9, 100.0, 240.0));
    CHECK(overdue(100.0 + 240.0, 100.0, 240.0));
    // Seq match: only the pending op's own seq counts; 0 never matches.
    CHECK(!sameOp(0, 0));
    CHECK(!sameOp(0, 5));
    CHECK(!sameOp(5, 0));
    CHECK(!sameOp(5, 6));   // late result of an older op after a newer one was queued
    CHECK(sameOp(5, 5));
    std::printf("indoor_switch_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
