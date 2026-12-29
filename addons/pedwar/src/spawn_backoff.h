// 0.5.13-dev reinforcements fix: pure rules for slow or failing spawn models and for wave selection when a
// faction cannot spawn right now. Header-only and dependency-free so they can be tested without the game
// (tests\spawn_backoff_test.cpp).
#pragma once

namespace spawnbackoff {

// Pause ladder for a model that failed to spawn (timeout or a generic error): the first failure pauses it
// kPauseBaseS, every further consecutive failure doubles the pause up to kPauseCapS: 20 s, 40 s, 80 s, 120 s,
// 120 s ... One success clears the streak and the pause.
constexpr int kPauseBaseS = 20;
constexpr int kPauseCapS = 120;

inline int pauseSeconds(int failures) {
    if (failures <= 1) return kPauseBaseS;
    int s = kPauseBaseS;
    for (int i = 1; i < failures && s < kPauseCapS; ++i) s *= 2;
    return s < kPauseCapS ? s : kPauseCapS;
}

struct Pause {
    int fails = 0;         // consecutive transient failures (cleared by one success)
    bool invalid = false;  // definitely invalid model (BAD_ARG on a null model key): excluded for the session
    double until = 0.0;    // paused while fails > 0 and now < until
};
enum Avail { AV_OK = 0, AV_PAUSED = 1, AV_INVALID = 2 };

inline int availability(const Pause& p, double now) {
    if (p.invalid) return AV_INVALID;
    if (p.fails > 0 && now < p.until) return AV_PAUSED;
    return AV_OK;
}
inline bool blocked(const Pause& p, double now) { return availability(p, now) != AV_OK; }

// Record a failure: a transient one pauses the model and returns the pause in seconds (growing per failure); a
// definitely invalid one excludes it for the session and returns 0 (a success never clears that).
inline double noteFailure(Pause& p, bool definitelyInvalid, double now) {
    if (definitelyInvalid) {
        p.invalid = true;
        return 0.0;
    }
    if (p.invalid) return 0.0;
    if (p.fails < 1000000) ++p.fails;
    const double s = double(pauseSeconds(p.fails));
    p.until = now + s;
    return s;
}
// One success clears the failure streak and the pause; returns the streak it cleared (0 = was not failing).
inline int noteSuccess(Pause& p) {
    if (p.invalid) return 0;
    const int had = p.fails;
    p.fails = 0;
    p.until = 0.0;
    return had;
}

// Probe budget for one spawn job: only time spent in FAILED probes of this job counts (a probe that returned ERROR
// or no handle). Healthy spawns, placement waits and arming do not count, so a long successful wave is never cut.
// A probe may start while failedProbeS + one full host timeout (12 s) still fits in kJobProbeBudgetS (13 s): one
// 12 s failure stops further probes in this job, while a few short failures (two 0.3 s) still leave room for
// another try. A re-posted batch gets a fresh job-local failure time only after it queues behind other jobs.
constexpr double kHostSpawnTimeoutS = 12.0;
constexpr double kJobProbeBudgetS = 13.0;
inline bool jobMayProbe(double failedProbeS) {
    return failedProbeS >= 0.0 && failedProbeS + kHostSpawnTimeoutS <= kJobProbeBudgetS;
}

// Wave selection: the cooling-down-free, spawnable faction with the fewest alive goes first (-1 if none).
// pickWaveNatural is the same choice ignoring spawn-blocked factions, so the caller can tell when a wave was
// given to another side because the natural pick cannot spawn.
inline int pickWaveFaction(int planCount, const int alive[], const bool cooling[], const bool blockedNow[]) {
    int best = -1;
    for (int i = 0; i < planCount; ++i) {
        if (cooling[i] || blockedNow[i]) continue;
        if (best < 0 || alive[i] < alive[best]) best = i;
    }
    return best;
}
inline int pickWaveNatural(int planCount, const int alive[], const bool cooling[]) {
    int best = -1;
    for (int i = 0; i < planCount; ++i) {
        if (cooling[i]) continue;
        if (best < 0 || alive[i] < alive[best]) best = i;
    }
    return best;
}

// Moving-war rival pair: candidates are faction indices; choose a pair of enemies where NEITHER crew is paused
// (paused crews wait for a later tick rather than skipping every pair because the fewest-alive side is paused).
// Lowest total alive first, rotated on ties by cursor, avoiding the last pair when another eligible pair exists.
constexpr int kPickRivalMax = 8;
inline bool pickRivalPair(int n, const int cand[], const int alive[], const bool enemy[][kPickRivalMax],
                          const bool paused[], int cursor, int lastA, int lastB, int* outA, int* outB) {
    if (n < 2) return false;
    const int start = cursor % n;
    int anyPair[2] = {-1, -1}, altPair[2] = {-1, -1};
    long anyScore = 0, altScore = 0;
    for (int ii = 0; ii < n; ++ii) {
        for (int jj = ii + 1; jj < n; ++jj) {
            const int a = cand[(start + ii) % n];
            const int b = cand[(start + jj) % n];
            if (a < 0 || a >= kPickRivalMax || b < 0 || b >= kPickRivalMax) continue;
            if (!enemy[a][b]) continue;
            if (paused[a] || paused[b]) continue;
            const long score = long(alive[a]) + long(alive[b]);
            if (anyPair[0] < 0 || score < anyScore) {
                anyPair[0] = a;
                anyPair[1] = b;
                anyScore = score;
            }
            const bool last = (a == lastA && b == lastB) || (a == lastB && b == lastA);
            if (!last && (altPair[0] < 0 || score < altScore)) {
                altPair[0] = a;
                altPair[1] = b;
                altScore = score;
            }
        }
    }
    if (anyPair[0] < 0) return false;
    const int* pick = altPair[0] >= 0 ? altPair : anyPair;
    *outA = pick[0];
    *outB = pick[1];
    return true;
}

// Last standing (0.5.13-dev reinforcements review): a side with nobody alive is waiting only while it still has
// deployment peds pending or a retry job is carrying them (it never got its deployment). A side that was deployed,
// fought and was wiped out is never "waiting", even if its model happens to be paused. The wait is bounded by
// kPausedSideWaitS; the caller's clock must not reset while the pending counts pass to the retry job and back.
constexpr double kPausedSideWaitS = 180.0;
inline bool pausedSideWait(bool waiting, double secondsWaiting) {
    return waiting && secondsWaiting < kPausedSideWaitS;
}
inline bool sideWaitingDeploy(int pendingPeds, int carriedInFlight) {
    return pendingPeds > 0 || carriedInFlight > 0;
}
inline bool sideWaitElapsed(double secondsWaiting) { return secondsWaiting >= kPausedSideWaitS; }
// Last standing: a side that has already fielded fighters and was wiped out is never waiting, even if some
// original deployment peds are still pending or carried; only a side that has never fielded anyone waits.
inline bool sideWaitingLastStand(bool everFielded, int pendingPeds, int carriedInFlight) {
    return !everFielded && sideWaitingDeploy(pendingPeds, carriedInFlight);
}

// Wave finish accounting (0.5.13-dev reinforcements review 1): a wave job runs in chunks of kSpawnBatch peds and
// re-posts itself with the same context, so a wave must be counted once, when it finishes, and pending deployment
// peds are covered only by the peds a chunk itself made.
struct WaveTally {
    int covered = 0;   // peds spawned by the chunks so far that cover pending deployment peds
    int sent = 0;      // finished waves that spawned at least one ped (0 or 1)
    int empty = 0;     // finished waves that spawned nobody (0 or 1)
    bool finished = false;
};
inline void waveAddChunk(WaveTally& t, int chunkMade) {
    if (t.finished || chunkMade <= 0) return;
    t.covered += chunkMade;
}
// Call once when the wave ends (every exit, including a failed re-post). A stale wave (war stopped/restarted) is
// counted as neither sent nor empty. Returns the total coverage for the wave.
inline int waveFinish(WaveTally& t, int waveMadeTotal, bool stale, bool countsAsWave) {
    if (t.finished) return t.covered;
    t.finished = true;
    if (stale || !countsAsWave) return t.covered;
    if (waveMadeTotal > 0) ++t.sent;
    else ++t.empty;
    return t.covered;
}

// Crew spawn result (0.5.13-dev reinforcements review 2): spawn_vehicle_crew_model / spawn_air_crew_model /
// spawn_boat_crew_model return the NUMBER of crew made (>= 0), or a KEROSENE_* code; counts 1 and 2 collide with
// KEROSENE_ERROR and KEROSENE_BAD_ARG, so only the vehicle handle separates them. With a valid vehicle the return
// is the count. Zero made while some crew were asked (within pedsCap) means the crew model failed (a timeout is
// the usual cause; the host stops seating at the first createPed failure). A short crew (some, not all made) means
// the model does work, so the streak clears; the missing seats stay the caller's shortfall. Without a vehicle the
// return is an error code and says nothing about the crew model.
enum CrewOutcome { CO_NO_VEHICLE = 0, CO_NONE_ASKED = 1, CO_FAILED = 2, CO_SHORT = 3, CO_FULL = 4 };
inline int crewOutcome(int rc, bool vehicleValid, int crewRequested, int pedsCap) {
    if (!vehicleValid) return CO_NO_VEHICLE;
    int asked = crewRequested;
    if (pedsCap <= 0) asked = 0;
    else if (asked > pedsCap) asked = pedsCap;
    if (asked <= 0) return CO_NONE_ASKED;
    if (rc <= 0) return CO_FAILED;
    return rc < asked ? CO_SHORT : CO_FULL;
}

// Gendered crew choice: never substitute another gender's or gang's model because a pause blocked the gang's own
// crew models. A gang whose per-war plan is Female or Male only and has models of that sex skips the vehicle/air
// spawn while every one of them still usable for the session is paused (readyModels == 0 while sessionModels > 0).
// Category fallback stays for plans without a specific crew model (Mixed, no plan, empty gendered pool) and for
// the session fallback cache once every gendered model has been excluded for the session (sessionModels == 0).
enum CrewPick { CP_CATEGORY = 0, CP_EXPLICIT = 1, CP_PAUSED_SKIP = 2 };
inline int crewPick(bool crewModelApi, bool crewModelFailed, int gender, int genderedModels, int sessionModels,
                    int readyModels) {
    if (!crewModelApi || crewModelFailed) return CP_CATEGORY;
    if (gender != 1 && gender != 2) return CP_CATEGORY;
    if (genderedModels <= 0) return CP_CATEGORY;  // never had a specific crew model
    if (sessionModels <= 0) return CP_CATEGORY;   // every gendered model excluded for the session: category
    if (readyModels <= 0) return CP_PAUSED_SKIP;  // some remain usable later, all paused now: skip for now
    return CP_EXPLICIT;
}
// An explicit-call BAD_ARG is proven to be about the crew model only when the category retry with the same
// vehicle model and arguments made a vehicle; then the crew model key is definitely invalid (exclude, like foot).
inline bool crewModelInvalidByBadArg(bool explicitBadArg, bool categoryWorked) {
    return explicitBadArg && categoryWorked;
}

// Deployment retry allowance (0.5.13-dev reinforcements review 4): what the live limits allow is
// min(Max alive room, spawnRoom). The worker splits it fewest-alive side first (ties by lower index), each side
// taking min(pending, allowance left); animals come last. The remainder stays pending for the next retry.
inline int retryRoom(int maxAliveRoom, int spawnRoomFree) {
    if (maxAliveRoom <= 0 || spawnRoomFree <= 0) return 0;
    return maxAliveRoom < spawnRoomFree ? maxAliveRoom : spawnRoomFree;
}
// Live re-limit: the job posted allowance can only shrink (never grow) at take time and per re-posted batch.
inline int retryLiveAllowance(int postedAllowance, int liveAllowance) {
    if (postedAllowance <= 0 || liveAllowance <= 0) return 0;
    return postedAllowance < liveAllowance ? postedAllowance : liveAllowance;
}
// Per-batch cap against this job's own remaining carried reserve: 0 means return the reserve to pending.
inline int retryBatchAllowance(int ownReserve, int liveAllowanceNow) {
    if (ownReserve <= 0 || liveAllowanceNow <= 0) return 0;
    return ownReserve < liveAllowanceNow ? ownReserve : liveAllowanceNow;
}
// Returns the allowance used; take[] gets one entry per side (zeroed first) and *animalsTake the animals part.
inline int retryTakeFor(int planCount, const int alive[], const int pending[], int animalsPending, int allowance,
                        int take[], int* animalsTake) {
    if (animalsTake) *animalsTake = 0;
    for (int i = 0; i < planCount; ++i) take[i] = 0;
    int left = allowance > 0 ? allowance : 0;
    int total = 0;
    for (int rank = 0; rank < planCount && left > 0; ++rank) {
        int pick = -1;
        for (int i = 0; i < planCount && pick < 0; ++i) {
            int r = 0;
            for (int j = 0; j < planCount; ++j)
                if (alive[j] < alive[i] || (alive[j] == alive[i] && j < i)) ++r;
            if (r == rank) pick = i;
        }
        if (pick < 0) break;
        const int n = pending[pick] < left ? pending[pick] : left;
        if (n <= 0) continue;
        take[pick] = n;
        left -= n;
        total += n;
    }
    const int a = animalsPending < left ? animalsPending : left;
    if (a > 0) {
        if (animalsTake) *animalsTake = a;
        total += a;
    }
    return total;
}

// Deployment retry posting (0.5.13-dev reinforcements review 7): a retry is posted only when at least one pending
// side can spawn right now and no retry job for this war is queued or running; while every pending side is
// blocked the UI tick just polls (kDeployRetryPollS). A stale retry job takes nothing (retryMayTakePending).
constexpr int kDeployRetryAttempts = 8;      // real posted attempts per war
constexpr double kDeployRetryHorizonS = 300.0;  // war time after which the retry gives up with peds still missing
constexpr double kDeployRetryPollS = 2.0;    // UI check interval while blocked or waiting for room
inline bool retryMayTakePending(bool stale) { return !stale; }
inline bool retryShouldPost(bool pendingAny, bool jobActive, bool anyPendingUnblocked, int attemptsLeft,
                            double warElapsed) {
    if (!pendingAny || jobActive || attemptsLeft <= 0) return false;
    if (warElapsed >= kDeployRetryHorizonS) return false;
    return anyPendingUnblocked;
}
inline bool retryExhausted(int attemptsLeft, double warElapsed) {
    return attemptsLeft <= 0 || warElapsed >= kDeployRetryHorizonS;
}

}  // namespace spawnbackoff
