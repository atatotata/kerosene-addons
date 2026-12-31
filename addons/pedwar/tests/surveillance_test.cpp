// Pure tests for src\surveillance.h (0.5.13-dev CCTV camera sweep rules). No game needed.
// MSVC: cl /nologo /std:c++17 /EHsc /W4 /WX tests\surveillance_test.cpp /Fe:build\surveillance_test.exe
#include "../src/surveillance.h"
#include <cstdio>
#include <cstring>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// Compares two values through a function call so constant-vs-literal checks do not trip MSVC C4127.
template <typename T>
static bool sameValue(T a, T b) { return a == b; }

// Builds the full argument list of shooterEligible with every condition good; tests flip one condition at a time.
struct ShooterArgs {
    bool alive = true, despawned = false, partnerGang = true, armedGun = true, inVehicle = false, dropping = false;
    bool ally = false, animal = false, aaRole = false, truceCop = false, wantedCop = false, ammoBusy = false;
    float dist = 10.f, camZ = 10.f, pedZ = 10.f;
    bool eligible() const {
        return camsweep::shooterEligible(alive, despawned, partnerGang, armedGun, inVehicle, dropping, ally, animal,
                                         aaRole, truceCop, wantedCop, ammoBusy, dist, camZ, pedZ);
    }
};

int main() {
    using namespace camsweep;

    // Constants are the documented ones.
    CHECK(sameValue(kScanRadius, 24.f));
    CHECK(sameValue(kFloorDz, 3.0f));
    CHECK(sameValue(kShootRange, 45.f));
    CHECK(sameValue(kScanIntervalS, 2.0f));
    CHECK(sameValue(kMaxPremises, 12));
    CHECK(sameValue(kMaxCameras, 64));
    CHECK(sameValue(kMaxBreaksPerPass, 2));
    CHECK(sameValue(kPremiseNearM, 8.f));
    CHECK(sameValue(kMaxCameraModels, 16));
    CHECK(sameValue(cameraModelCount(), 14));
    CHECK(cameraModelCount() <= kMaxCameraModels);
    CHECK(cameraModelNames() != nullptr);

    // All 14 camera models are accepted (exact names, and ASCII case variants of them).
    const char* const kCameras[14] = {
        "prop_am_cctv_camera_01a", "prop_am_cctv_camera_01b", "prop_am_cctv_camera_02a",
        "prop_am_cctv_camera_03a", "prop_am_cctv_camera_04a", "prop_am_cctv_camera_04b",
        "prop_am_cctv_camera_06a", "prop_am_cctv_camera_07a", "prop_am_cctv_camera_07b",
        "prop_am_cctv_camera_07c", "prop_am_cctv_camera_08a", "prop_am_cctv_camera_09a",
        "prop_am_cctv_camera_10a", "prop_am_cctv_camprison_01a",
    };
    for (int i = 0; i < 14; ++i) {
        CHECK(isCameraModel(kCameras[i]));
        CHECK(cameraModelIndex(kCameras[i]) == i);
        const char* tableName = cameraModelName(i);
        CHECK(tableName != nullptr && std::strcmp(tableName, kCameras[i]) == 0);
        // Every table entry is unique.
        for (int j = i + 1; j < 14; ++j) CHECK(std::strcmp(kCameras[i], kCameras[j]) != 0);
    }
    CHECK(isCameraModel("PROP_AM_CCTV_CAMERA_01A"));
    CHECK(isCameraModel("Prop_Am_Cctv_CamPrison_01A"));
    CHECK(cameraModelIndex("PROP_AM_CCTV_CAMERA_07C") == 9);
    CHECK(cameraModelName(-1) == nullptr);
    CHECK(cameraModelName(14) == nullptr);
    CHECK(cameraModelName(15) == nullptr);

    // Non-camera props, near misses and empty/null names are rejected.
    CHECK(!isCameraModel(nullptr));
    CHECK(!isCameraModel(""));
    CHECK(!isCameraModel("prop_am_cctv_monitor_01a"));
    CHECK(!isCameraModel("prop_cctv_monitor_01a"));
    CHECK(!isCameraModel("prop_am_cctv_pole_01a"));
    CHECK(!isCameraModel("prop_am_cctv_control_01a"));
    CHECK(!isCameraModel("prop_am_camera_digital_01a"));
    CHECK(!isCameraModel("prop_am_sign_cctv_01a"));
    CHECK(!isCameraModel("prop_am_cctv_camera_01"));     // prefix only
    CHECK(!isCameraModel("prop_am_cctv_camera_01aa"));   // longer than any name
    CHECK(!isCameraModel("prop_am_cctv_camera_05a"));    // 05 is not in the table
    CHECK(!isCameraModel(" prop_am_cctv_camera_01a"));   // leading space is not a camera model
    CHECK(!isCameraModel("prop_am_cctv_camera_01a "));   // trailing space is not a camera model
    CHECK(cameraModelIndex(nullptr) == -1);
    CHECK(cameraModelIndex("prop_am_camera_digital_01a") == -1);

    // sameFloor: vertical difference up to and including 3.0 m, in either direction.
    CHECK(sameFloor(10.f, 10.f));
    CHECK(sameFloor(10.f, 13.0f));
    CHECK(sameFloor(10.f, 7.0f));
    CHECK(!sameFloor(10.f, 13.01f));
    CHECK(!sameFloor(10.f, 6.99f));

    // premisesNear: 2D distance <= 8.0 m AND same floor (inclusive boundaries).
    CHECK(premisesNear(0.f, 0.f, 8.f, 0.f, 0.f, 0.f));          // exactly 8 m apart, same floor
    CHECK(!premisesNear(0.f, 0.f, 6.f, 8.f, 0.f, 0.f));         // 10 m apart (6,8): too far
    CHECK(premisesNear(3.f, 4.f, 3.0f, 4.0f, 0.f, 0.f));         // same point, same floor
    CHECK(premisesNear(10.f, 10.f, 10.f, 10.f, 5.f, 8.0f));      // same spot, 3.0 m up: same floor
    CHECK(!premisesNear(10.f, 10.f, 10.f, 10.f, 5.f, 8.01f));    // same spot but another floor
    CHECK(premisesNear(0.f, 0.f, 8.f, 0.f, 5.f, 8.0f));          // 8 m and 3.0 m up
    CHECK(!premisesNear(0.f, 0.f, 8.f, 0.f, 5.f, 8.01f));        // 8 m but another floor
    CHECK(!premisesNear(0.f, 0.f, 8.01f, 0.f, 0.f, 0.f));        // 8.01 m apart
    CHECK(premisesNear(100.f, -50.f, 100.f, -58.f, 20.f, 20.f)); // exactly 8 m along y

    // shooterEligible: base case is eligible; each single condition flipped rejects.
    {
        ShooterArgs a;
        CHECK(a.eligible());
        a.alive = false; CHECK(!a.eligible()); a.alive = true;
        a.despawned = true; CHECK(!a.eligible()); a.despawned = false;
        a.partnerGang = false; CHECK(!a.eligible()); a.partnerGang = true;
        a.armedGun = false; CHECK(!a.eligible()); a.armedGun = true;
        a.inVehicle = true; CHECK(!a.eligible()); a.inVehicle = false;
        a.dropping = true; CHECK(!a.eligible()); a.dropping = false;
        a.ally = true; CHECK(!a.eligible()); a.ally = false;
        a.animal = true; CHECK(!a.eligible()); a.animal = false;
        a.aaRole = true; CHECK(!a.eligible()); a.aaRole = false;
        a.truceCop = true; CHECK(!a.eligible()); a.truceCop = false;
        a.wantedCop = true; CHECK(!a.eligible()); a.wantedCop = false;
        a.ammoBusy = true; CHECK(!a.eligible()); a.ammoBusy = false;
        a.dist = 0.f; CHECK(!a.eligible()); a.dist = -1.f; CHECK(!a.eligible()); a.dist = 10.f;
        // Distance boundaries: > 0 and <= 45.
        a.dist = 45.f; CHECK(a.eligible());
        a.dist = 45.1f; CHECK(!a.eligible());
        a.dist = 30.f; CHECK(a.eligible());
        a.dist = 0.001f; CHECK(a.eligible());
        a.dist = 10.f;
        // Floor boundaries: sameFloor with the camera's z.
        a.camZ = 10.f; a.pedZ = 13.0f; CHECK(a.eligible());
        a.pedZ = 13.01f; CHECK(!a.eligible());
        a.camZ = 10.f; a.pedZ = 6.99f; CHECK(!a.eligible());
        a.pedZ = 7.0f; CHECK(a.eligible());
    }

    // targetFresh: now >= lastSeen and the age is at most 8.0 s.
    CHECK(targetFresh(100.0, 100.0));
    CHECK(targetFresh(108.0, 100.0));       // exactly 8 s old: fresh
    CHECK(!targetFresh(108.01, 100.0));     // older than 8 s: stale
    CHECK(targetFresh(100.5, 100.0));
    CHECK(!targetFresh(99.99, 100.0));      // lastSeen in the "future": not fresh
    CHECK(!targetFresh(0.0, 1e-9));
    CHECK(targetFresh(0.0, 0.0));

    std::printf("surveillance_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
