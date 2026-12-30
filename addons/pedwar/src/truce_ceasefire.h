// 0.5.13-dev truce crossfire ceasefire v3: pure evidence rule for the in-truce detector.
// Header-only and dependency-free so it can be tested without the game (tests\truce_ceasefire_test.cpp).
#pragma once

namespace trucefire {

// A stale rival fight is suspected when the nearest rival partner fighter is within rivalMax and the nearest live
// police officer (3D) is at least policeLead farther away than that rival. There is NO absolute police-clear radius
// (a rival fight right beside a cop is suspect when the rival is clearly the closer one), no blanket 55 m police
// shield for hunters, and no general own-hunt-target shield. The one exception: when the fighter's own live hunt
// target is on the same floor and at least as close as the rival plus ownSlack (ownTarget >= 0 means there is one),
// his own target is plausibly the one he is fighting, so he is not suspect. ownTarget < 0 or another floor: no
// exception. Still cannot prevent all crossfire; it only picks the likely stale fight to clear.
inline bool rivalFightSuspect(float rival, float nearestPolice, float ownTarget, bool ownSameFloor, float rivalMax,
                              float policeLead, float ownSlack) {
    if (rival > rivalMax) return false;
    if (ownSameFloor && ownTarget >= 0.f && ownTarget <= rival + ownSlack) return false;
    return (nearestPolice - rival) >= policeLead;
}

// 0.5.13-dev indoor/wanted acquisition exemption: never let the in-truce rival detector clear a fighter who is
// already executing an indoor exit move, or (while the wanted alliance is active) any fighter with an active hunt
// order (modes 1-3). Those orders already put law targets first; clearing them for a nearby rival stalled indoor
// starts and burned the fix budget. Rival-fight corrections resume once the exit move finishes or wanted ends.
inline bool ceasefireExempt(bool exitMove, bool wantedAlliance, int huntMode) {
    return exitMove || (wantedAlliance && huntMode != 0);
}

// 0.5.13-dev truce hunting-order shield: outside the wanted window too, an active Manhunt order with a live law
// target should not be cleared just because rival partner fighters stand closer than the officer. A mode 2
// hunter (moving or closing in on his live target) is protected at any distance (he is following the go-to route,
// including stairs to another floor); a mode 1 fighter is protected while his live target is on the same floor
// within fightOut (a plausible cop fight; a far or other-floor target still goes through rivalFightSuspect). No
// live own target (ownTarget < 0) or a search/idle order is never protected by this rule.
inline bool lawHuntInProgress(int huntMode, float ownTarget, bool ownSameFloor, float fightOut) {
    if (ownTarget < 0.f) return false;
    if (huntMode == 2) return true;
    return huntMode == 1 && ownSameFloor && ownTarget <= fightOut;
}

}  // namespace trucefire
