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

// Probe budget for one spawn job: after a failed probe the job may try another model only while it has spent less
// than kJobProbeBudgetS since the job started. One timeout is the host's 12 s wait, so a job can spend at most
// two of them, never one per model of a 9-model pool.
constexpr double kJobProbeBudgetS = 24.0;
inline bool jobMayProbe(double jobStartS, double nowS) {
    if (jobStartS <= 0.0) return true;
    return (nowS - jobStartS) < kJobProbeBudgetS;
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

// Last standing: a side that is only waiting for its paused spawn models (or their bounded deployment retry) is
// not called beaten before this bound; once the wait reaches it the war ends normally.
constexpr double kPausedSideWaitS = 180.0;
inline bool pausedSideWait(bool waiting, double secondsWaiting) {
    return waiting && secondsWaiting < kPausedSideWaitS;
}

}  // namespace spawnbackoff
