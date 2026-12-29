// Pure rules for the optional 5-star gang surge (0.5.13-dev, unverified in game). No game or host calls.
#pragma once

namespace wanted_surge {
constexpr int kSurgeTier = 4;                 // military gear tier while the surge runs
constexpr int kLauncherFreqSurge = 2;         // High (30 % share of the T4 draw) forced while the surge runs
constexpr double kSurgeGraceS = 5.0;          // grace after wanted drops below 5 stars
constexpr float kScanMinRadius = 200.f;       // law scan radius never smaller than this (wider than the backup radius)
// Ped slots kept free for the surge's own ground and air waves while it is active. At the default car crew of 3
// this covers two armored cars (the car post check wants crew+1 = 4; 9 -> 6 -> 3 after their two 3-slot reserves)
// plus one aircraft crew (its post check asks for crew slots only, room >= 3, no +1). With crew-4 cars each needs
// room >= 5 and reserves 4; two can reserve 8 of the 9, so the aircraft waits until at least 3 free slots exist
// above the reserve (11 free). Foot, normal waves, recruits,
// allies and wanted-cop adoption all go through spawnRoom(), so the reserve is subtracted there; surge vehicles
// add it back.
constexpr int kSurgeVehicleReserve = 9;

// 0 below five stars, 1 at exactly five, 2 at six or more (stars clamped to 0..6).
inline int level(int wantedStars) {
    const int s = wantedStars < 0 ? 0 : (wantedStars > 6 ? 6 : wantedStars);
    if (s >= 6) return 2;
    if (s == 5) return 1;
    return 0;
}
inline bool armed(int wantedStars) { return level(wantedStars) != 0; }

// Effective weapons/vehicles tier: the surge forces tier 4, otherwise the escalation tier is unchanged.
inline int effectiveTier(int escTier, bool surgeOn) { return surgeOn ? kSurgeTier : escTier; }

// Tempo by surge level (1 = five stars, 2 = six or more).
inline double footInterval(int lvl) { return lvl >= 2 ? 1.0 : 1.5; }
inline int footBatch(int lvl) { return lvl >= 2 ? 8 : 6; }
inline double vehInterval(int lvl) { return lvl >= 2 ? 6.0 : 8.0; }
inline double airInterval(int lvl) { return lvl >= 2 ? 18.0 : 24.0; }

// True once the surge has been active with wanted below 5 stars for the whole grace.
inline bool graceDone(bool surgeActive, int stars, double now, double belowSince, double graceS = kSurgeGraceS) {
    if (!surgeActive || level(stars) != 0 || belowSince < 0.0) return false;
    return (now - belowSince) >= graceS;
}

// Coalition predicate: during a surge two partner factions are neutral to each other.
inline bool partnerVsPartnerNeutral(bool surgeOn, bool aPartner, bool bPartner) {
    return surgeOn && aPartner && bPartner;
}

// Law scan radius: at least 200 m, wider when the backup radius setting is wider.
inline float scanRadius(int backupRadius) {
    const float r = float(backupRadius);
    return r > kScanMinRadius ? r : kScanMinRadius;
}

// Launcher draw frequency index used for the next T4 draw: while the surge runs, at least High (2); the saved
// setting is never changed (max of the two so a saved High stays High).
inline int launcherFreqForDraw(int savedIdx, bool surgeOn) {
    const int cur = savedIdx < 0 ? 0 : (savedIdx > kLauncherFreqSurge ? kLauncherFreqSurge : savedIdx);
    return surgeOn && cur < kLauncherFreqSurge ? kLauncherFreqSurge : cur;
}

// Ped slots set aside from new foot/other spawns for the surge vehicles (0 when the surge is off).
inline int vehicleReserveSlots(bool surgeOn) { return surgeOn ? kSurgeVehicleReserve : 0; }
// Wanted-cop reserve slots wanted: released to zero while the surge is active so the unused reserve cannot
// starve surge vehicles; wanted-cop adoption still has to fit above the vehicle reserve via spawnRoom().
inline int wantedReserveWithSurge(int normalWantedReserve, bool surgeOn) {
    return surgeOn ? 0 : (normalWantedReserve > 0 ? normalWantedReserve : 0);
}
// Surge vehicle room check: spawnRoom() already subtracted the vehicle reserve, so add it back for vehicles.
inline int vehicleRoomFromReported(int reportedRoom, bool surgeOn) {
    const int r = reportedRoom + vehicleReserveSlots(surgeOn);
    return r > 0 ? r : 0;
}

// Keep wanted down is suppressed while Wanted backup or the surge is armed for the war (it would clear the stars).
inline bool suppressesKeepWantedDown(bool backupArmed, bool surgeArmed) { return backupArmed || surgeArmed; }

// A police truce may never run while the surge is active (active truce / in-flight truce scan gate).
inline bool truceAllowed(bool truceArmed, bool surgeOn) { return truceArmed && !surgeOn; }

// Surge hostility between two owned side slots: partner x partner is friendly (false), partner x non-partner is
// hostile (true); non-partner pairs keep the normal rule (false here = "not decided by the surge").
inline bool surgeHostile(bool aPartner, bool bPartner) { return aPartner != bPartner; }

// Wanted-cop reserve slots wanted: 0 while the surge suppresses the truce (no unused truce reserve may be held).
inline int truceReserveWanted(bool warActive, bool truceArmed, int need, int alive, bool surgeSuppressesTruce) {
    if (!warActive || !truceArmed || surgeSuppressesTruce) return 0;
    return need > alive ? need - alive : 0;
}

// Hunt band base radius: the truce area while a truce can hunt, wider under the surge scan radius, and the larger
// of both when both apply.
inline float huntBandBase(bool truceOn, float truceArea, bool surgeOn, float surgeScan) {
    float r = truceOn ? truceArea : 0.f;
    if (surgeOn && surgeScan > r) r = surgeScan;
    return r;
}
inline float huntBandRadius(bool truceOn, float truceArea, bool surgeOn, float surgeScan, float margin = 50.f) {
    return huntBandBase(truceOn, truceArea, surgeOn, surgeScan) + margin;
}
inline float huntSearchLimit(bool truceOn, float truceArea, bool surgeOn, float surgeScan) {
    const float v = huntBandBase(truceOn, truceArea, surgeOn, surgeScan) - 5.f;
    return v > 10.f ? v : 10.f;
}
}  // namespace wanted_surge
