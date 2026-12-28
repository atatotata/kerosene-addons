// 0.5.13-dev truce crossfire ceasefire v2: pure evidence rule for the in-truce detector.
// Header-only and dependency-free so they can be tested without the game (tests\truce_ceasefire_test.cpp).
#pragma once

namespace trucefire {

// A stale rival fight is suspected only when the nearest rival partner fighter is within rivalMax, no live police is
// within policeClear, and the nearest live police is at least margin farther away than that rival (the two-distance
// rule). There is no blanket 55 m police shield and no own-hunt-target shield: a rival closer than the police is
// suspect whatever the fighter's own target is doing.
inline bool rivalFightSuspect(float rival, float police, float rivalMax, float policeClear, float margin) {
    return rival <= rivalMax && police > policeClear && (police - rival) >= margin;
}

}  // namespace trucefire
