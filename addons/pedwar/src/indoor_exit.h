// 0.5.13-dev indoor hunt exits: pure decision rule for an inside fighter whose law target is outside.
// Header-only and dependency-free so they can be tested without the game (tests\indoor_exit_test.cpp).
#pragma once

namespace indoorexit {

constexpr int kUnknown = 0;
constexpr int kInside = 1;
constexpr int kOutside = 2;

// An exit move is due only when the fighter is known inside and his target is known outside; every other pair
// (unknown on either side, both inside, both outside, fighter outside with target inside) keeps the normal orders.
inline bool mismatchExit(int fighterState, int targetState) {
    return fighterState == kInside && targetState == kOutside;
}

}  // namespace indoorexit
