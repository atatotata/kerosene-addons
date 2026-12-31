// 0.5.13-dev CCTV camera sweep: pure rules for the optional "Shoot CCTV cameras" war setting.
// No game, no host calls: model name table, floor test, premise clustering, shooter eligibility and freshness.
#pragma once

#include <cmath>
#include <cstring>

namespace camsweep {

constexpr float kScanRadius = 24.f;        // metres: world_object_scan radius around a registered premise
constexpr float kFloorDz = 3.0f;           // metres: same-floor tolerance (different floors are never mixed)
constexpr float kShootRange = 45.f;        // metres (3D): how far a shooter may be from a camera
constexpr float kScanIntervalS = 2.0f;     // seconds between two scan rounds
constexpr int kMaxPremises = 12;           // registered indoor premises (spawn floors)
constexpr int kMaxCameras = 64;            // tracked camera targets
constexpr int kMaxBreaksPerPass = 2;       // break attempts per tick
constexpr float kPremiseNearM = 8.f;       // metres (2D): spawns this close on the same floor share one premise
constexpr int kMaxCameraModels = 16;       // capacity of the host key table (14 names today)
constexpr double kTargetFreshS = 8.0;      // a camera target not refreshed by a scan for this long is ignored

// The CCTV camera prop models a camera sweep may shoot out.
inline const char* const* cameraModelNames() {
    static const char* const kNames[] = {
        "prop_am_cctv_camera_01a",    "prop_am_cctv_camera_01b",    "prop_am_cctv_camera_02a",
        "prop_am_cctv_camera_03a",    "prop_am_cctv_camera_04a",    "prop_am_cctv_camera_04b",
        "prop_am_cctv_camera_06a",    "prop_am_cctv_camera_07a",    "prop_am_cctv_camera_07b",
        "prop_am_cctv_camera_07c",    "prop_am_cctv_camera_08a",    "prop_am_cctv_camera_09a",
        "prop_am_cctv_camera_10a",    "prop_am_cctv_camprison_01a",
    };
    return kNames;
}
inline int cameraModelCount() { return 14; }
inline const char* cameraModelName(int index) {
    if (index < 0 || index >= cameraModelCount()) return nullptr;
    return cameraModelNames()[index];
}

inline char asciiLower(char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c; }

// ASCII case-insensitive exact match against the camera model table; -1 when the name is not a camera model.
inline int cameraModelIndex(const char* name) {
    if (!name || !name[0]) return -1;
    for (int i = 0; i < cameraModelCount(); ++i) {
        const char* m = cameraModelNames()[i];
        size_t k = 0;
        for (; name[k] && m[k]; ++k)
            if (asciiLower(name[k]) != m[k]) break;
        if (!name[k] && !m[k]) return i;
    }
    return -1;
}
inline bool isCameraModel(const char* name) { return cameraModelIndex(name) >= 0; }

// Same floor: vertical distance within kFloorDz metres.
inline bool sameFloor(float aZ, float bZ) { return std::fabs(aZ - bZ) <= kFloorDz; }

// Same indoor premises: within kPremiseNearM metres in 2D and on the same floor.
inline bool premisesNear(float ax, float ay, float bx, float by, float az, float bz) {
    const float dx = ax - bx, dy = ay - by;
    return std::sqrt(dx * dx + dy * dy) <= kPremiseNearM && sameFloor(az, bz);
}

// A gang fighter allowed to shoot out a camera: alive, on foot, partner gang (not truce/wanted cop), armedGun
// (a tracked ordinary gun, or the fallback: an eligible on-foot partner whose hands may hold no weapon - the host
// still breaks the object and only skips the visual shot), not busy with ammo, within kShootRange (3D, > 0) of the
// camera and on the camera's floor.
inline bool shooterEligible(bool alive, bool despawned, bool partnerGang, bool armedGun, bool inVehicle,
                            bool dropping, bool ally, bool animal, bool aaRole, bool truceCop, bool wantedCop,
                            bool ammoBusy, float dist, float camZ, float pedZ) {
    if (!alive || despawned || !partnerGang || !armedGun || inVehicle || dropping || ally || animal || aaRole ||
        truceCop || wantedCop || ammoBusy)
        return false;
    if (!(dist > 0.f) || dist > kShootRange) return false;
    return sameFloor(camZ, pedZ);
}

// A camera target is fresh when a scan saw it no more than 8 s ago on the monotonic clock.
inline bool targetFresh(double now, double lastSeen) { return now >= lastSeen && now - lastSeen <= kTargetFreshS; }

}  // namespace camsweep
