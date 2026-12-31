// 0.5.13-dev air truce: pure rules for treating unadopted ambient law helicopters as aircraft targets.
// The truce scan stores law peds riding well above ground; aircraft gunners may then pick them like any other enemy.
#pragma once

#include <cmath>

namespace airtruce {

inline constexpr float kMinTargetAlt = 20.0f;   // metres above ground; keeps cars on raised decks/overpasses out, catches circling police helicopters
inline constexpr float kMaxTargetAlt = 5000.0f; // ignore absurd readings / bad handles

inline bool looksAirborne(float alt) {
    return std::isfinite(alt) && alt >= kMinTargetAlt && alt <= kMaxTargetAlt;
}

inline bool ambientLawAircraft(bool lawPed, bool inVehicle, bool vehicleValid, float heightAboveGround) {
    return lawPed && inVehicle && vehicleValid && looksAirborne(heightAboveGround);
}

inline bool listedAirTarget(bool sameHandle, bool ambientAir, bool enemy) {
    return sameHandle && ambientAir && enemy;
}

}  // namespace airtruce
