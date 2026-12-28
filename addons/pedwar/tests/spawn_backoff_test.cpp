// Pure tests for src\spawn_backoff.h (0.5.13-dev reinforcements fix: model pause/backoff, job probe budget, wave
// pick, paused-side wait). No game needed.
// MSVC: cl /nologo /std:c++17 /EHsc /W4 /WX tests\spawn_backoff_test.cpp /Fe:C:\TMP\opencode\spawn_backoff_test.exe
#include "../src/spawn_backoff.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
// C4127 under /W4 /WX: a constant condition is legal here (constants are under test), so go through a variable.
#define CHECK(c) do { const bool ok_ = static_cast<bool>(c); if (ok_) ++g_pass; else { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    using namespace spawnbackoff;
    // Pause ladder: 20, 40, 80, then the 120 s cap (no overflow for huge counts).
    CHECK(pauseSeconds(1) == 20);
    CHECK(pauseSeconds(2) == 40);
    CHECK(pauseSeconds(3) == 80);
    CHECK(pauseSeconds(4) == 120);
    CHECK(pauseSeconds(5) == 120);
    CHECK(pauseSeconds(1000000) == 120);
    CHECK(kPauseCapS == 120);
    {
        Pause p;
        CHECK(availability(p, 0.0) == AV_OK);
        CHECK(!blocked(p, 100.0));
        // A transient failure pauses the model for 20 s and not later than that.
        CHECK(noteFailure(p, false, 1000.0) == 20.0);
        CHECK(availability(p, 1000.0) == AV_PAUSED);
        CHECK(availability(p, 1019.9) == AV_PAUSED);
        CHECK(availability(p, 1020.0) == AV_OK);  // the pause ends by itself
        CHECK(!blocked(p, 1021.0));
        // Second failure: 40 s from its own time.
        CHECK(noteFailure(p, false, 1021.0) == 40.0);
        CHECK(availability(p, 1050.0) == AV_PAUSED);
        CHECK(availability(p, 1061.0) == AV_OK);
        CHECK(noteFailure(p, false, 1061.0) == 80.0);
        CHECK(noteFailure(p, false, 1200.0) == 120.0);
        CHECK(noteFailure(p, false, 1400.0) == 120.0);  // capped
        CHECK(p.fails == 5);
        // One success clears the streak and the pause; the next failure starts the ladder at 20 s again.
        CHECK(noteSuccess(p) == 5);
        CHECK(availability(p, 1400.0) == AV_OK);
        CHECK(p.fails == 0);
        CHECK(noteSuccess(p) == 0);
        CHECK(noteFailure(p, false, 2000.0) == 20.0);
    }
    {
        // A definitely invalid model is excluded for the session: never available, a success does not clear it
        // and a later transient note does not change it.
        Pause p;
        CHECK(noteFailure(p, true, 50.0) == 0.0);
        CHECK(p.invalid);
        CHECK(availability(p, 50.0) == AV_INVALID);
        CHECK(availability(p, 50.0 + 100000.0) == AV_INVALID);
        CHECK(noteSuccess(p) == 0);
        CHECK(availability(p, 200000.0) == AV_INVALID);
        CHECK(noteFailure(p, false, 200000.0) == 0.0);
        CHECK(availability(p, 200000.0) == AV_INVALID);
    }
    // Probe budget per job: a job may probe while it has spent under kJobProbeBudgetS (< 2 host timeouts of 12 s).
    CHECK(kJobProbeBudgetS == 24.0);
    CHECK(jobMayProbe(0.0, 9999.0));  // no job start given (tests / standalone call): no budget applied
    CHECK(jobMayProbe(100.0, 100.0));  // first probe
    CHECK(jobMayProbe(100.0, 111.9));
    CHECK(jobMayProbe(100.0, 112.0));   // after one timeout: one more probe allowed
    CHECK(jobMayProbe(100.0, 123.9));
    CHECK(!jobMayProbe(100.0, 124.0));  // two timeouts spent: no third probe in this job
    CHECK(!jobMayProbe(100.0, 130.0));
    // Wave pick: fewest alive first; a cooling or blocked faction is skipped; the natural pick ignores blocked.
    {
        const int alive[3] = {5, 9, 2};
        const bool none[3] = {false, false, false};
        CHECK(pickWaveFaction(3, alive, none, none) == 2);
        CHECK(pickWaveNatural(3, alive, none) == 2);
        // Faction 2 (fewest) is paused: the wave goes to faction 0 (next fewest), and the natural pick was 2.
        const bool blocked2[3] = {false, false, true};
        CHECK(pickWaveNatural(3, alive, none) == 2);
        CHECK(pickWaveFaction(3, alive, none, blocked2) == 0);
        // Faction 2 is cooling down: same skip, but it is the cooldown rule, not a pause.
        const bool cool2[3] = {false, false, true};
        CHECK(pickWaveFaction(3, alive, cool2, none) == 0);
        // Ties go to the lowest index among the eligible.
        const int tie[3] = {4, 4, 4};
        CHECK(pickWaveFaction(3, tie, none, none) == 0);
        const bool blocked0[3] = {true, false, false};
        CHECK(pickWaveFaction(3, tie, none, blocked0) == 1);
        // Once the pause ends, the short side goes first again.
        const bool unblocked[3] = {false, false, false};
        CHECK(pickWaveFaction(3, alive, none, unblocked) == 2);
        // Nobody eligible: -1, while the natural pick still reports who is blocked (for the skip log).
        const bool allBlocked[3] = {true, true, true};
        CHECK(pickWaveFaction(3, alive, none, allBlocked) == -1);
        CHECK(pickWaveNatural(3, alive, none) == 2);
        const bool allCool[3] = {true, true, true};
        CHECK(pickWaveFaction(3, alive, allCool, none) == -1);
        CHECK(pickWaveNatural(3, alive, allCool) == -1);
        CHECK(pickWaveFaction(0, alive, none, none) == -1);
        // A blocked faction that is cooling down anyway does not change the pick.
        const bool cool0block2[3] = {true, false, true};
        const bool blocked2b[3] = {false, false, true};
        CHECK(pickWaveFaction(3, alive, cool0block2, blocked2b) == 1);
    }
    // Last standing: a waiting side keeps the war alive only up to the bound.
    CHECK(kPausedSideWaitS == 180.0);
    CHECK(pausedSideWait(true, 0.0));
    CHECK(pausedSideWait(true, 179.9));
    CHECK(!pausedSideWait(true, 180.0));
    CHECK(!pausedSideWait(true, 500.0));
    CHECK(!pausedSideWait(false, 10.0));  // not waiting (no paused model): no grace at all
    std::printf("spawn_backoff_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
