// 0.5.13-dev indoor launcher stow: pure decision rules for the hysteresis and the pending-op guard.
// Header-only and dependency-free so they can be tested without the game (tests\indoor_switch_test.cpp).
#pragma once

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

}  // namespace indoorswitch
