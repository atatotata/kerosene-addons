// 0.5.13-dev indoor launcher stow: pure decision rules for the hysteresis and the pending-op guard.
// Header-only and dependency-free so they can be tested without the game (tests\indoor_switch_test.cpp).
#pragma once
#include <cstddef>
#include <vector>

namespace indoorswitch {

// Two agreeing reads: the second read is at least needS after the first counted one.
inline bool pairReady(int reads, double lastCountedAt, double now, double needS) {
    return reads >= 2 && now - lastCountedAt >= needS;
}

// A switch may start only outside the retry backoff and at least gapS after the previous switch.
inline bool gapOpen(double now, double switchAt, double nextTryAt, double gapS) {
    return now >= nextTryAt && now - switchAt >= gapS;
}

// A non-holder blocked from anti-air picking by an indoor probe: expires on its own.
inline bool pickBlocked(double now, double blockedUntil) { return now < blockedUntil; }

// A pending stow/restore whose result never arrived is cleared once timeoutS has elapsed.
inline bool overdue(double now, double pendingAt, double timeoutS) { return now - pendingAt >= timeoutS; }

// A result / queue item belongs to the pending op only when its seq matches the stored one (seq 0 = none).
inline bool sameOp(unsigned pendingSeq, unsigned itemSeq) { return pendingSeq != 0 && pendingSeq == itemSeq; }

// Candidate-once picking in a picker loop (anti-air slots): markTried returns true the first time an index is
// visited in this pass and false afterwards, so the `while (slots < wanted)` picker can never re-pick the
// same man, whatever the probe helper answers. The caller breaks when no untried candidate is left.
inline bool markTried(std::vector<unsigned char>& tried, std::size_t idx) {
    if (idx >= tried.size()) tried.resize(idx + 1, 0);
    if (tried[idx]) return false;
    tried[idx] = 1;
    return true;
}
// Bound on ped_indoors probe reads per picker pass: a candidate that would need a read beyond the budget is not
// tried in this pass (left unmarked / for the next pass) so a pass costs at most maxReads host reads.
inline bool readBudgetLeft(int reads, int maxReads) { return reads < maxReads; }

// Worker's removal verdict for a stow (tri-state, decided on this alone, never on the gun it reports):
// attempted=false (no removal transaction ran) or rollbackBack (confirmed gone, but the rollback put it back)
// -> REMOVED_NO (launcher still on the ped); attempted and not confirmed -> REMOVED_UNKNOWN; else REMOVED_YES.
enum RemovedVerdict { REMOVED_UNKNOWN = 0, REMOVED_YES = 1, REMOVED_NO = 2 };
inline int removedVerdict(bool attempted, bool confirmed, bool rollbackBack) {
    if (!attempted) return REMOVED_NO;
    if (!confirmed) return REMOVED_UNKNOWN;
    return rollbackBack ? REMOVED_NO : REMOVED_YES;
}
// A stow result refused but removal was confirmed (REMOVED_YES): the launcher is physically gone, so the role
// ends and he stays owed it with its rounds. REMOVED_NO / REMOVED_UNKNOWN: role kept as it was.
inline bool refusalOwesLauncher(int removedVerdictValue) { return removedVerdictValue == REMOVED_YES; }

}  // namespace indoorswitch
