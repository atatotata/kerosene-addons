// SPDX-License-Identifier: GPL-3.0-or-later
#define NOMINMAX
#include "game.h"

#include <windows.h>

#include <cmath>
#include <cstring>
#include <string>

#include "main.h"     // ViceHook SDK
#include "natives.h"  // ViceHook SDK

namespace game {
namespace {

// Native hashes, copied from Kerosene 0.11.0's engine_vicehook.cpp / natives.h.
constexpr uint64_t kScreenCoord = 0x3374F13934AF2850ull;  // GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD
constexpr uint64_t kCamCoord = 0x13D4BE90ACAD1FDAull;     // CAM::GET_FINAL_RENDERED_CAM_COORD
constexpr uint64_t kCamRot = 0x7A22D9359FD97A42ull;       // CAM::GET_FINAL_RENDERED_CAM_ROT
constexpr uint64_t kCamFov = 0xE1AF7095FB508868ull;       // CAM::GET_FINAL_RENDERED_CAM_FOV
constexpr uint64_t kLoS = 0x394591B3F36240B7ull;          // ENTITY::HAS_ENTITY_CLEAR_LOS_TO_COORD
constexpr uint64_t kPlayerPed = 0x6471F11FF69D8A77ull;    // PLAYER::PLAYER_PED_ID
constexpr uint64_t kCoords = 0x6C660BB25792A0F9ull;       // ENTITY::GET_ENTITY_COORDS
constexpr uint64_t kModel = 0x6DEF2C9A2589560Cull;        // ENTITY::GET_ENTITY_MODEL
constexpr uint64_t kInteraction = 0x3CD0DB1EC11E0857ull;  // PLAYER::GET_PLAYER_INTERACTION_TARGET_ENTITY

constexpr int kMaxOff = 16;

uint64_t g_base = 0;
bool g_baseTried = false;
uint64_t g_off[kMaxOff] = {};
int g_offCount = 0;
bool g_allOff = false;
int g_faults = 0;

int g_units = 0;  // 0 unknown (degrees assumed), 1 degrees, 2 radians
float g_aspect = 16.f / 9.f;
bool g_learned = false;

void logRaw(const std::string& s) { logLine(s.c_str()); }

float degToRad() { return 0.017453292519943295f; }

Vec3 dirFromRot(const Vec3& rot, bool radians) {
    const float k = radians ? 1.f : degToRad();
    const float yaw = rot.z * k;
    const float pitch = rot.x * k;
    Vec3 d;
    d.x = -std::sin(yaw) * std::cos(pitch);
    d.y = std::cos(yaw) * std::cos(pitch);
    d.z = std::sin(pitch);
    return d;
}

}  // namespace

bool nativeOff(uint64_t id) {
    if (g_allOff) return true;
    for (int i = 0; i < g_offCount; ++i)
        if (g_off[i] == id) return true;
    return false;
}

void nativeFault(uint64_t id, const char* name) {
    if (nativeOff(id)) return;
    if (g_offCount < kMaxOff) g_off[g_offCount++] = id;
    ++g_faults;
    std::string line = "[LootESP] native faulted, off for this session: ";
    line += name ? name : "?";
    logRaw(line);
    if (g_faults >= 3 && !g_allOff) {
        g_allOff = true;
        logRaw("[LootESP] three native faults: every native is off for this session");
    }
}

int faultCount() { return g_faults; }

uint64_t base() {
    if (!g_baseTried) {
        g_baseTried = true;
        g_base = reinterpret_cast<uint64_t>(getGameBase());
    }
    return g_base;
}

uint32_t build() { return getGameVersion(); }

bool player(Vec3* pos, uint64_t* a, uint64_t* b) {
    if (nativeOff(kPlayerPed)) return false;
    Entity e;
    __try {
        e = PLAYER::PLAYER_PED_ID();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        nativeFault(kPlayerPed, "PLAYER_PED_ID");
        return false;
    }
    if (!e.valid()) return false;
    if (a) *a = e.a;
    if (b) *b = e.b;
    if (!pos) return true;
    if (nativeOff(kCoords)) return false;
    Vec3 p;
    __try {
        const Vector3 v = ENTITY::GET_ENTITY_COORDS(e, TRUE);
        p.x = v.x;
        p.y = v.y;
        p.z = v.z;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        nativeFault(kCoords, "GET_ENTITY_COORDS");
        return false;
    }
    *pos = p;
    return true;
}

bool camera(Vec3* pos, Vec3* rot, float* fov) {
    if (nativeOff(kCamCoord) || nativeOff(kCamRot) || nativeOff(kCamFov)) return false;
    Vec3 p, r;
    float f = 50.f;
    __try {
        const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD();
        const Vector3 v = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
        f = CAM::GET_FINAL_RENDERED_CAM_FOV();
        p.x = c.x; p.y = c.y; p.z = c.z;
        r.x = v.x; r.y = v.y; r.z = v.z;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        nativeFault(kCamCoord, "GET_FINAL_RENDERED_CAM_*");
        return false;
    }
    if (!(f >= 1.f && f <= 170.f)) f = 50.f;
    if (pos) *pos = p;
    if (rot) *rot = r;
    if (fov) *fov = f;
    return true;
}

bool rotRadians() { return g_units == 2; }

void learnCamera(const Vec3& playerPos) {
    if (g_learned) return;
    Vec3 cam, rot;
    float fov = 50.f;
    if (!camera(&cam, &rot, &fov)) return;
    Vec3 d{playerPos.x - cam.x, playerPos.y - cam.y, playerPos.z - cam.z};
    const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (len < 5.f) return;  // too close to tell the two readings apart
    d.x /= len;
    d.y /= len;
    d.z /= len;
    const Vec3 dg = dirFromRot(rot, false);
    const Vec3 dr = dirFromRot(rot, true);
    const float dotDeg = d.x * dg.x + d.y * dg.y + d.z * dg.z;
    const float dotRad = d.x * dr.x + d.y * dr.y + d.z * dr.z;
    if (dotDeg > 0.98f && dotRad < 0.9f) {
        g_units = 1;
        g_learned = true;
        logRaw("[LootESP] camera rotation is in degrees");
    } else if (dotRad > 0.98f && dotDeg < 0.9f) {
        g_units = 2;
        g_learned = true;
        logRaw("[LootESP] camera rotation is in radians");
    }
}

bool worldToScreen(const Vec3& world, float* sx, float* sy) {
    // The game's own projection first: it is the same call Kerosene's ESP uses.
    static bool screenWorked = false;
    static int screenFails = 0;
    if (!nativeOff(kScreenCoord) && screenFails < 600) {
        alignas(16) float x[4] = {};
        alignas(16) float y[4] = {};
        BOOL on = FALSE;
        __try {
            on = GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(
                Vector3{world.x, world.y, world.z, 0.f}, static_cast<Any>(reinterpret_cast<uint64_t>(x)),
                static_cast<Any>(reinterpret_cast<uint64_t>(y)));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            nativeFault(kScreenCoord, "GET_SCREEN_COORD_FROM_WORLD_COORD");
            on = FALSE;
            screenFails = 600;
        }
        if (on && x[0] >= 0.f && x[0] <= 1.f && y[0] >= 0.f && y[0] <= 1.f) {
            screenWorked = true;
            *sx = x[0];
            *sy = y[0];
            return true;
        }
        if (screenWorked) return false;  // it worked before: the point is simply off screen
        ++screenFails;
    }

    // Fallback: Kerosene's own projection. Aspect is the game window's client area, taken once per tick.
    Vec3 cam, rot;
    float fov = 50.f;
    if (!camera(&cam, &rot, &fov)) return false;
    const float k = rotRadians() ? 1.f : degToRad();
    const float yaw = rot.z * k;
    const float pitch = rot.x * k;
    const Vec3 fwd{-std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch)};
    const Vec3 right{std::cos(yaw), std::sin(yaw), 0.f};
    const Vec3 up{right.y * fwd.z - right.z * fwd.y, right.z * fwd.x - right.x * fwd.z,
                  right.x * fwd.y - right.y * fwd.x};
    const Vec3 d{world.x - cam.x, world.y - cam.y, world.z - cam.z};
    const float zf = d.x * fwd.x + d.y * fwd.y + d.z * fwd.z;
    if (zf < 0.2f) return false;
    const float th = std::tan(fov * 0.5f * degToRad());
    const float aspect = g_aspect > 0.1f ? g_aspect : 16.f / 9.f;
    const float nx = (d.x * right.x + d.y * right.y + d.z * right.z) / (zf * th * aspect);
    const float ny = (d.x * up.x + d.y * up.y + d.z * up.z) / (zf * th);
    const float px = 0.5f + nx * 0.5f;
    const float py = 0.5f - ny * 0.5f;
    if (px < 0.f || px > 1.f || py < 0.f || py > 1.f) return false;
    *sx = px;
    *sy = py;
    return true;
}

bool clearLoS(const Vec3& from, const Vec3& to, uint64_t ignoreA, uint64_t ignoreB) {
    (void)from;  // the entity argument is the ray's source; the coord is only the target
    if (nativeOff(kLoS)) return false;
    __try {
        const Entity e{ignoreA, ignoreB};
        return ENTITY::HAS_ENTITY_CLEAR_LOS_TO_COORD(e, Vector3{to.x, to.y, to.z, 0.f}, FALSE, FALSE) != FALSE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        nativeFault(kLoS, "HAS_ENTITY_CLEAR_LOS_TO_COORD");
        return false;
    }
}

bool interactionTarget(int playerIndex, uint64_t out[2]) {
    if (nativeOff(kInteraction)) return false;
    alignas(16) uint64_t cells[2] = {};
    __try {
        const BOOL ok = PLAYER::GET_PLAYER_INTERACTION_TARGET_ENTITY(
            playerIndex, static_cast<Any>(reinterpret_cast<uint64_t>(cells)), FALSE, FALSE);
        if (!ok) return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        nativeFault(kInteraction, "GET_PLAYER_INTERACTION_TARGET_ENTITY");
        return false;
    }
    out[0] = cells[0];
    out[1] = cells[1];
    return true;
}

int entityModel(uint64_t a, uint64_t b) {
    if (nativeOff(kModel)) return 0;
    __try {
        return static_cast<int>(ENTITY::GET_ENTITY_MODEL(Entity{a, b}));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        nativeFault(kModel, "GET_ENTITY_MODEL");
        return 0;
    }
}

void updateAspect() {
    HWND h = GetActiveWindow();
    if (!h) h = GetForegroundWindow();
    RECT r = {};
    if (h && GetClientRect(h, &r) && r.right > 0 && r.bottom > 0)
        g_aspect = static_cast<float>(r.right) / static_cast<float>(r.bottom);
}

}  // namespace game
