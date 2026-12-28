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
    // Probe budget counts only failed-probe time: a 30 s old job with no failed probes may still probe (healthy
    // spawns/placement/arming never count), one 12 s failure stops further probes, two 0.3 s failures do not, and
    // three 0.4 s failures do (1.2 s + 12 s timeout no longer fits in the 13 s budget).
    CHECK(jobMayProbe(0.0));  // fresh job or 30 s old with no failed probes: still allowed
    CHECK(jobMayProbe(0.3 + 0.3));  // two 0.3 s failures: 0.6 + 12 <= 13, another probe may start
    CHECK(!jobMayProbe(0.4 + 0.4 + 0.4));  // three 0.4 s failures: 1.2 + 12 > 13, no further probe
    CHECK(jobMayProbe(kJobProbeBudgetS - kHostSpawnTimeoutS));  // exactly one full 12 s timeout still fits
    CHECK(!jobMayProbe(kJobProbeBudgetS - kHostSpawnTimeoutS + 0.1));
    CHECK(!jobMayProbe(kHostSpawnTimeoutS));  // one full timeout already exceeds what remains
    CHECK(!jobMayProbe(13.0));
    CHECK(!jobMayProbe(-1.0));  // invalid negative failure time: do not probe
    // A re-posted batch gets a fresh job-local failure time (0.0) after yielding to other queued jobs.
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
    // Rival pair: choose between non-paused crews if one exists, rather than giving up because the fewest-alive
    // side is paused; -1/false only when every rival pair has a paused end.
    {
        const int cand[4] = {0, 1, 2, 3};
        const int alive[8] = {5, 9, 2, 7, 0, 0, 0, 0};
        bool enemy[8][8] = {};
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) enemy[i][j] = i != j;
        bool paused[8] = {};
        int a = -1, b = -1;
        CHECK(pickRivalPair(4, cand, alive, enemy, paused, 0, -1, -1, &a, &b));
        CHECK(a == 0 && b == 2);  // lowest total alive (5 + 2)
        paused[2] = true;         // fewest-alive side paused: next best pair 0+3 (5 + 7) chosen
        CHECK(pickRivalPair(4, cand, alive, enemy, paused, 0, -1, -1, &a, &b));
        CHECK(a == 0 && b == 3);
        paused[0] = true;  // now only 1+3 remains among non-paused
        CHECK(pickRivalPair(4, cand, alive, enemy, paused, 0, -1, -1, &a, &b));
        CHECK(a == 1 && b == 3);
        paused[1] = true;
        paused[3] = true;  // all four paused: no pair
        CHECK(!pickRivalPair(4, cand, alive, enemy, paused, 0, -1, -1, &a, &b));
        // The last pair is avoided when another eligible pair exists.
        bool nonePaused[8] = {};
        CHECK(pickRivalPair(4, cand, alive, enemy, nonePaused, 0, 0, 2, &a, &b));
        CHECK(!(a == 0 && b == 2));
    }
    // Last standing: a waiting side keeps the war alive only up to the bound.
    CHECK(kPausedSideWaitS == 180.0);
    CHECK(pausedSideWait(true, 0.0));
    CHECK(pausedSideWait(true, 179.9));
    CHECK(!pausedSideWait(true, 180.0));
    CHECK(!pausedSideWait(true, 500.0));
    CHECK(!pausedSideWait(false, 10.0));  // not waiting (no paused model): no grace at all
    // Waiting rule (review 6): a side waits only while it still has deployment peds pending or carried by the retry
    // job. A side that was deployed, fought and was wiped out is not waiting even with its model paused.
    CHECK(sideWaitingDeploy(3, 0));
    CHECK(sideWaitingDeploy(0, 3));   // the retry job holds them: still waiting, clock keeps running
    CHECK(sideWaitingDeploy(2, 1));
    CHECK(!sideWaitingDeploy(0, 0));  // wiped-out side with waves off: not waiting
    CHECK(sideWaitElapsed(0.0) == false);
    CHECK(!sideWaitElapsed(179.9));
    CHECK(sideWaitElapsed(180.0));
    CHECK(sideWaitElapsed(500.0));
    // Last standing: only a side that never fielded anyone waits; fielded+wiped-out never waits on pending peds.
    CHECK(sideWaitingLastStand(true, 3, 0) == false);
    CHECK(sideWaitingLastStand(true, 0, 2) == false);
    CHECK(sideWaitingLastStand(false, 3, 0) == true);
    CHECK(sideWaitingLastStand(false, 0, 2) == true);
    CHECK(sideWaitingLastStand(false, 0, 0) == false);
    // A fielded wiped-out side with pending peds ends at once; the 180 s bound only applies to never-fielded sides.
    CHECK(pausedSideWait(sideWaitingLastStand(true, 3, 0), 10.0) == false);
    CHECK(pausedSideWait(sideWaitingLastStand(false, 3, 0), 10.0) == true);
    CHECK(pausedSideWait(sideWaitingLastStand(false, 3, 0), 180.0) == false);

    // Wave finish accounting (review 1): an 8-ped wave in 3 + 3 + 2 chunks with 12 pending deployment peds.
    {
        WaveTally t;
        int pending = 12;
        const int chunks[3] = {3, 3, 2};
        for (int c : chunks) {
            CHECK(t.sent == 0 && t.empty == 0);  // a chunk never counts the wave
            waveAddChunk(t, c);
            pending = pending - c < 0 ? 0 : pending - c;  // cover with the chunk's own made, not the cumulative
            CHECK(pending >= 0);
        }
        CHECK(t.covered == 8);   // the old code covered the cumulative 3 + 6 + 8 = 17
        CHECK(pending == 4);     // 12 - 8, not 12 - 17 clamped to 0
        waveFinish(t, 8, false, true);
        CHECK(t.sent == 1 && t.empty == 0);
        waveFinish(t, 8, false, true);  // counted once only
        CHECK(t.sent == 1 && t.empty == 0);
        waveAddChunk(t, 2);             // nothing more after finish
        CHECK(t.covered == 8);
    }
    // Empty wave: made nobody, finished once -> empty, not sent.
    {
        WaveTally t;
        waveAddChunk(t, 0);
        waveFinish(t, 0, false, true);
        CHECK(t.sent == 0 && t.empty == 1 && t.covered == 0);
    }
    // Stale wave (war stopped/restarted) counts as neither, and a relocation is not a reinforcement wave.
    {
        WaveTally t;
        waveAddChunk(t, 3);
        waveFinish(t, 3, true, true);
        CHECK(t.sent == 0 && t.empty == 0 && t.covered == 3);
        WaveTally r;
        waveFinish(r, 0, false, false);
        CHECK(r.sent == 0 && r.empty == 0);
    }

    // Crew outcome (review 2): the call returns crew made, 0..N, which collides with the error codes.
    CHECK(crewOutcome(0, true, 2, 2) == CO_FAILED);       // valid vehicle, crew asked, none made: crew model failed
    CHECK(crewOutcome(0, true, 4, 4) == CO_FAILED);
    CHECK(crewOutcome(1, true, 2, 2) == CO_SHORT);        // 1 made is a count, not KEROSENE_ERROR
    CHECK(crewOutcome(2, true, 2, 2) == CO_FULL);         // 2 made is a count, not KEROSENE_BAD_ARG
    CHECK(crewOutcome(4, true, 2, 4) == CO_FULL);         // capped at the two seats asked for
    CHECK(crewOutcome(1, true, 4, 2) == CO_SHORT);        // pedsCap 2: asked 2, one made
    CHECK(crewOutcome(2, true, 4, 2) == CO_FULL);
    CHECK(crewOutcome(0, false, 2, 2) == CO_NO_VEHICLE);  // no vehicle: an error code, says nothing of the crew model
    CHECK(crewOutcome(1, false, 2, 2) == CO_NO_VEHICLE);
    CHECK(crewOutcome(2, false, 2, 2) == CO_NO_VEHICLE);
    CHECK(crewOutcome(0, true, 0, 2) == CO_NONE_ASKED);
    CHECK(crewOutcome(0, true, 2, 0) == CO_NONE_ASKED);
    // Crew model choice: a gendered gang whose own models are all paused skips the spawn; category fallback only
    // for plans that never had a specific model or the existing explicit-failed cache.
    CHECK(crewPick(true, false, 1, 3, 3, 0) == CP_PAUSED_SKIP);  // female-only gang, every model paused
    CHECK(crewPick(true, false, 2, 3, 3, 0) == CP_PAUSED_SKIP);  // male-only gang, every model paused
    CHECK(crewPick(true, false, 1, 3, 3, 1) == CP_EXPLICIT);     // one model ready
    CHECK(crewPick(true, false, 1, 3, 3, 0) == CP_PAUSED_SKIP);  // paused, none ready: skip not category
    CHECK(crewPick(true, false, 1, 3, 0, 0) == CP_CATEGORY);     // every gendered model excluded for session
    CHECK(crewPick(true, false, 1, 3, 2, 0) == CP_PAUSED_SKIP);  // one excluded, two remain but paused: still skip
    CHECK(crewPick(true, false, 1, 0, 0, 0) == CP_CATEGORY);     // never had a specific crew model
    CHECK(crewPick(true, false, 0, 3, 3, 3) == CP_CATEGORY);     // Mixed plan
    CHECK(crewPick(true, true, 1, 3, 3, 3) == CP_CATEGORY);      // session fallback cache still applies
    CHECK(crewPick(false, false, 1, 3, 3, 3) == CP_CATEGORY);    // no gender crew API
    CHECK(crewModelInvalidByBadArg(true, true));                  // BAD_ARG + category worked: exclude
    CHECK(!crewModelInvalidByBadArg(true, false));                // not proven: pause only
    CHECK(!crewModelInvalidByBadArg(false, true));

    // Retry allowance (review 4): min of Max alive room and spawnRoom, split fewest-alive first, animals last.
    CHECK(retryRoom(10, 4) == 4);
    CHECK(retryRoom(3, 40) == 3);
    CHECK(retryRoom(0, 40) == 0);
    CHECK(retryRoom(-5, 40) == 0);
    CHECK(retryRoom(10, -1) == 0);
    // Live re-limit: two free slots (Max alive=20, alive=18), retry posted with allowance 2, wave of 2 posts first.
    // While the wave holds its reserve: death room 0, total room 0 -> retry takes 0 (pending stays).
    CHECK(retryRoom(20 - 18 - 0 - 2, 0) == 0);
    CHECK(retryLiveAllowance(2, 0) == 0);
    // Once the wave's 2 peds are committed pending (not yet drained): alive room 0, spawn room 0 -> still 0.
    CHECK(retryRoom(20 - 18 - 2 - 0, 20 - 20) == 0);
    CHECK(retryLiveAllowance(2, retryRoom(20 - 18 - 2, 20 - 20)) == 0);
    // The retry alone sees the 2 slots and may take 2.
    CHECK(retryLiveAllowance(2, retryRoom(2, 2)) == 2);
    CHECK(retryLiveAllowance(5, retryRoom(2, 10)) == 2);  // re-limit can only shrink the posted allowance
    CHECK(retryLiveAllowance(2, retryRoom(10, 10)) == 2);
    CHECK(retryLiveAllowance(0, retryRoom(10, 10)) == 0);
    // Per-batch: own carried reserve is not double-counted against itself; batch may spawn at most room now.
    CHECK(retryBatchAllowance(4, 4) == 4);
    CHECK(retryBatchAllowance(4, 2) == 2);
    CHECK(retryBatchAllowance(4, 0) == 0);
    CHECK(retryBatchAllowance(0, 4) == 0);
    {
        const int alive[2] = {10, 2};
        const int pending[2] = {5, 4};
        int take[2] = {-1, -1};
        int animals = -1;
        CHECK(retryTakeFor(2, alive, pending, 0, 3, take, &animals) == 3);  // side 1 has fewest alive: goes first
        CHECK(take[0] == 0 && take[1] == 3 && animals == 0);
        CHECK(retryTakeFor(2, alive, pending, 0, 8, take, &animals) == 8);  // side 1 takes 4 (all), side 0 takes 4 of 5
        CHECK(take[0] == 4 && take[1] == 4);
        CHECK(retryTakeFor(2, alive, pending, 2, 20, take, &animals) == 11);  // remainder stays pending; animals last
        CHECK(take[0] == 5 && take[1] == 4 && animals == 2);
        CHECK(retryTakeFor(2, alive, pending, 2, 9, take, &animals) == 9);  // 4 + 5 = 9: no allowance left for animals
        CHECK(take[0] == 5 && take[1] == 4 && animals == 0);
        CHECK(retryTakeFor(2, alive, pending, 2, 12, take, &animals) == 11);  // all peds plus both animals
        CHECK(take[0] == 5 && take[1] == 4 && animals == 2);
        CHECK(retryTakeFor(2, alive, pending, 2, 0, take, &animals) == 0);
        CHECK(take[0] == 0 && take[1] == 0 && animals == 0);
        const int tieAlive[2] = {1, 1};
        const int tiePending[2] = {3, 3};
        CHECK(retryTakeFor(2, tieAlive, tiePending, 0, 4, take, &animals) == 4);  // tie: lower index first
        CHECK(take[0] == 3 && take[1] == 1);
    }

    // Retry posting (review 7): no job while all blocked, while one is queued/running, or once exhausted.
    CHECK(kDeployRetryAttempts == 8);
    CHECK(kDeployRetryHorizonS == 300.0);
    CHECK(kDeployRetryPollS == 2.0);
    CHECK(retryShouldPost(true, false, true, 8, 10.0));
    CHECK(!retryShouldPost(true, false, false, 8, 10.0));  // every pending side still blocked: poll only
    CHECK(!retryShouldPost(true, true, true, 8, 10.0));    // a retry job is already queued/running
    CHECK(!retryShouldPost(false, false, true, 8, 10.0));  // nothing pending
    CHECK(!retryShouldPost(true, false, true, 0, 10.0));   // attempts used up
    CHECK(retryShouldPost(true, false, true, 1, 299.9));
    CHECK(!retryShouldPost(true, false, true, 8, 300.0));  // horizon reached
    CHECK(retryExhausted(0, 0.0));
    CHECK(!retryExhausted(1, 299.9));
    CHECK(retryExhausted(8, 300.0));
    CHECK(retryMayTakePending(false));
    CHECK(!retryMayTakePending(true));  // a stale retry touches nothing

    std::printf("spawn_backoff_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
