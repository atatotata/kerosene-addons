// SPDX-License-Identifier: GPL-3.0-or-later
// Guarded ViceHook access for the Loot ESP addon: player, coordinates, world-to-screen, camera and line of sight.
// Every native call carries its own SEH guard. A fault switches that one native off for the session; the third
// distinct fault switches every native off, so a broken game build cannot keep faulting once per frame.
#pragma once

#include <cstdint>

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

namespace game {

uint64_t base();          // getGameBase(), 0 if the image cannot be read
uint32_t build();         // getGameVersion() PE timestamp
int faultCount();         // distinct native faults seen this session
bool nativeOff(uint64_t id);
void nativeFault(uint64_t id, const char* name);

// PLAYER_PED_ID + GET_ENTITY_COORDS. False when there is no player character yet or a native is off.
bool player(Vec3* pos, uint64_t* a, uint64_t* b);

// GET_SCREEN_COORD_FROM_WORLD_COORD first (the same call Kerosene's ESP uses), with an own projection as fallback.
bool worldToScreen(const Vec3& world, float* sx, float* sy);

// The final rendered camera, for the off-screen arrows. rot is the game's native rotation (degrees on 1.0.2.1).
bool camera(Vec3* pos, Vec3* rot, float* fov);
bool rotRadians();        // learned from the camera vs. the player direction; degrees until known
void learnCamera(const Vec3& playerPos);  // one-time degrees/radians vote, called from the tick

// HAS_ENTITY_CLEAR_LOS_TO_COORD, used by "Log what I'm looking at".
bool clearLoS(const Vec3& from, const Vec3& to, uint64_t ignoreA, uint64_t ignoreB);

// GET_PLAYER_INTERACTION_TARGET_ENTITY(player, out, FALSE, FALSE).
bool interactionTarget(int playerIndex, uint64_t out[2]);
// GET_ENTITY_MODEL.
int entityModel(uint64_t a, uint64_t b);

// Window client aspect, refreshed once per tick, for the fallback projection.
void updateAspect();

}  // namespace game
