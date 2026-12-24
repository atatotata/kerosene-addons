// Part 3: how lit a spot is at night (0 dark .. 1 fully lit). No native reads light level, lamp state or
// headlight state, so this is an estimate built from what the world pools show:
//   lamps       world objects whose model is in lamps.cpp's table; lit until HAS_OBJECT_BEEN_BROKEN says otherwise
//   headlights  a car with a living driver at night is ASSUMED to have its lights on; forward cone
//   interior    GET_INTERIOR_FROM_ENTITY(who) != 0: indoors, assumed lit
//   flash       IS_PED_SHOOTING, every frame for the player and in turn (round-robin) for recently asked peds
// tick() keeps bounded tables by reading the pools a few objects per frame under a QPC cap; lit() only
// reads those tables and never calls a native. No rays (that budget belongs to core), rain changes
// nothing, and an unknown (no answer) counts as 0 (dark). Never call GET_CURRENT_TARGET_FOR_PED.
// Cost (0.2.0 perf): pool snapshots are timed with QPC and reported on the 5 s debug line, sized to the
// measured pools, spread so a snapshot frame never also runs a classification slice, and kept off each
// other's frame; IS_PED_SHOOTING for the recently asked peds runs round-robin, not for all of them per frame.
#include "sight.h"
#include "native.h"   // guarded natives; brings windows.h (NOMINMAX) and ViceHook's main.h
#include "lamps.h"

#include <cmath>
#include <cstdio>

namespace sight::lights {
namespace {

using H = KeroHandle;
using sight::nat::call;
using sight::nat::toEntity;

// ---- native ids, copied from third_party/vicehook/inc/natives.h ----
constexpr uint64_t kExists   = 0xD1F0E9882BD42914ull;  // DOES_ENTITY_EXIST(entity) -> BOOL
constexpr uint64_t kModel    = 0x6DEF2C9A2589560Cull;  // GET_ENTITY_MODEL(entity) -> model key (64-bit in the return slot)
constexpr uint64_t kCoords   = 0x6C660BB25792A0F9ull;  // GET_ENTITY_COORDS(entity, FALSE) -> Vector3
constexpr uint64_t kBroken   = 0xB633BC1D754048F3ull;  // HAS_OBJECT_BEEN_BROKEN(object, FALSE) -> BOOL
constexpr uint64_t kSeat     = 0x8F49AC9944BF22DDull;  // GET_PED_IN_VEHICLE_SEAT(vehicle, -1) -> Entity
constexpr uint64_t kDead     = 0x7736AFC7CCE82124ull;  // IS_PED_DEAD_OR_DYING(ped, TRUE) -> BOOL
constexpr uint64_t kForward  = 0xA44F6468DBED263Full;  // GET_ENTITY_FORWARD_VECTOR(entity) -> Vector3
constexpr uint64_t kInterior = 0xA89B909E4BE89767ull;  // GET_INTERIOR_FROM_ENTITY(entity) -> int, 0 = outdoors
constexpr uint64_t kShooting = 0x32F80E5ECB9E97D7ull;  // IS_PED_SHOOTING(ped) -> BOOL

// ---- tuning constants: named guesses, none measured in the game yet ----
constexpr double kLampScanEvery     = 2.0;    // s between object-pool snapshots
constexpr int    kObjBufCap         = 1024;   // object handles held per snapshot (measured 177-243 in one night runtime);
                                              // a larger pool is logged once and only its first kObjBufCap are checked
constexpr int    kObjPerFrame       = 256;    // pool objects classified per frame at most
constexpr double kObjMsCap          = 0.3;    // ms per frame the lamp classification may take (QPC)
constexpr float  kLampKeepRange     = 150.f;  // m from the player: lamps farther away are not kept
constexpr int    kLampMax           = 512;    // lamps kept at once
constexpr int    kNoLampSlots       = 8192;   // "not a lamp" memory, one handle per hash slot (power of two)
constexpr double kWorldRetry        = 5.0;    // s before asking again when ViceHook says it can not list the pools (yet)
constexpr double kNoLampTtl         = 10.0;   // s a "not a lamp" memory is trusted before it is checked again
constexpr float  kLampSameLevel     = 12.f;   // m: a lamp this far above or below pos does not light pos
constexpr float  kLampFullFrac      = 0.4f;   // full brightness inside this fraction of a lamp's radius
constexpr double kCarScanEvery      = 2.0;    // s between vehicle-pool snapshots (was 0.5). A car already in cars_
                                              // keeps following the road: its position and forward vector are
                                              // refreshed every kCarFwdEvery from the stored handle. A car not seen
                                              // yet (new in range, new driver) is picked up up to this much later.
constexpr int    kCarBufCap         = 256;    // vehicle handles held per snapshot (measured 80-131 at night; pool max
                                              // 700); a larger pool is logged once and only its first kCarBufCap are checked
constexpr int    kCarPerFrame       = 16;     // pool vehicles classified per frame at most
constexpr float  kCarKeepRange      = 80.f;   // m from the player: farther vehicles are not kept
constexpr int    kCarMax            = 64;     // cars with a living driver kept at once
constexpr double kCarFwdEvery       = 0.25;   // s between position/forward-vector refreshes of a kept car
constexpr int    kCarRefreshPerFrame = 4;     // kept cars refreshed per frame at most
constexpr int    kCarRefreshScan    = 16;     // kept-car slots looked at per frame at most
constexpr float  kHeadCos           = 0.9063f; // cos(25 deg): half-angle of the headlight cone
constexpr float  kHeadRange         = 30.f;   // m: how far a headlight reaches
constexpr double kInteriorEvery     = 1.0;    // s a ped's interior answer is cached
constexpr float  kInteriorLit       = 0.8f;   // brightness assumed inside any interior (named guess)
constexpr int    kInteriorPerFrame  = 2;      // interior lookups per frame at most
constexpr int    kRecentMax         = 48;     // recently asked peds sampled for flash and interior (the player is extra)
constexpr int    kRecentPerFrame    = 12;     // recent peds given exists + IS_PED_SHOOTING per frame, round-robin.
                                              // kRecentMax / kRecentPerFrame = 4 frames per turn: ~0.13 s at 30 Hz,
                                              // so a shot is caught within ~0.13 s and still gets its full flash.
constexpr double kRecentTtl         = 2.0;    // s without a lit() ask before a ped is forgotten
constexpr double kSnapStagger       = 0.5;    // s: object and vehicle snapshots are kept at least this far apart, so
                                              // one frame never pays both worldGetAll walks
constexpr double kFlashFull         = 0.5;    // s a shot lights the shooter at 1.0
constexpr double kFlashFade         = 0.5;    // s over which the flash then fades to 0
constexpr double kDebugEvery        = 5.0;    // s between debug lines (g_set.debug)

// ---- clock / small helpers ----
// QPC seconds (GetTickCount64 steps ~15 ms, too coarse for a 0.3 ms cap).
double perfNow() {
    static const double freq = [] {
        LARGE_INTEGER f{};
        return QueryPerformanceFrequency(&f) && f.QuadPart > 0 ? double(f.QuadPart) : 1.0;
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) / freq;
}
float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
float smooth01(float t) { t = clamp01(t); return t * t * (3.f - 2.f * t); }
float dist3(const KeroVec3& a, const KeroVec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool existsH(H h) {
    if (!sight::valid(h)) return false;
    BOOL b = FALSE;
    return nat::call<BOOL>(kExists, "DOES_ENTITY_EXIST", &b, toEntity(h)) && b != FALSE;
}
// Caller has checked existsH(h) this frame already.
bool coordsH(H h, KeroVec3& out) {
    Vector3 v;
    if (!nat::call<Vector3>(kCoords, "GET_ENTITY_COORDS", &v, toEntity(h), BOOL(FALSE))) return false;
    out = {v.x, v.y, v.z};
    return true;
}
// Normalized forward vector; caller has checked existsH(h) this frame already.
bool forwardH(H h, KeroVec3& out) {
    Vector3 f;
    if (!nat::call<Vector3>(kForward, "GET_ENTITY_FORWARD_VECTOR", &f, toEntity(h))) return false;
    const float l = std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z);
    if (!(l > 1e-4f)) return false;
    out = {f.x / l, f.y / l, f.z / l};
    return true;
}

// ---- worldGetAll: ViceHook pool reader, checked once and guarded by SEH ----
bool worldOff_ = false;       // faulted: lamps and headlights stay off for the session (logged once)
uint64_t dbgKey_ = 0;         // last model key that was not a lamp, for the debug line
bool worldWaitLogged_ = false; // "worldGetAll not available (yet)" has been logged once
bool objPoolLogged_ = false;  // "object pool larger than the buffer" has been logged once
bool vehPoolLogged_ = false;  // "vehicle pool larger than the buffer" has been logged once

// Only POD locals live in this function (__try cannot hold C++ objects with destructors).
int worldAllSeh(int kind, Entity* out, int cap) {
    __try {
        if (getHookFeature("worldGetAll") != 1) return -10;   // build lacks what it needs (or the export)
        const int n = worldGetAll(kind, out, cap);
        return n < 0 ? -12 : n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -11;
    }
}
// >= 0: pool size (OUT holds min(n, cap) handles); -1: no answer now (worldOff_: none this session), logged once.
int worldAll(int kind, Entity* out, int cap) {
    if (worldOff_) return -1;
    const int n = worldAllSeh(kind, out, cap);
    if (n >= 0) return n;
    if (n != -11) {   // not ready (ViceHook answers 0 until it has searched the game) or not supported: ask again later
        if (!worldWaitLogged_) logf("stealthsight: lights: worldGetAll not available (yet); no lamps or headlights until it is");
        worldWaitLogged_ = true;
        return -1;
    }
    worldOff_ = true;
    logf("stealthsight: lights: worldGetAll faulted; lamps and headlights off for the session");
    return -1;
}

// ---- state ----
enum Src { kSrcNone = 0, kSrcLamp, kSrcHead, kSrcInterior, kSrcFlash };
const char* srcName(int s) {
    switch (s) {
    case kSrcLamp: return "lamp";
    case kSrcHead: return "headlight";
    case kSrcInterior: return "interior";
    case kSrcFlash: return "flash";
    default: return "none";
    }
}

// Lamps (world objects). A kept lamp is re-checked every pool pass; lamps not seen in a pass are dropped.
struct LampLit {
    H        h{};
    KeroVec3 foot{};
    float    radius = 0.f;
    bool     on = false;        // not broken (HAS_OBJECT_BEEN_BROKEN answered FALSE)
    uint32_t seenSeq = 0;       // pass that last saw it
};
LampLit  lamps_[kLampMax];
int      lampN_ = 0;

// Objects whose model is not a lamp, so a pass does not ask the game about them again. One handle per hash slot (a
// clash just asks again), trusted for kNoLampTtl in case the game hands the same handle bits to a new object.
struct NoLamp {
    H        h{};
    double   checkedAt = -1e9;  // last exists + model answer
};
NoLamp   noLamps_[kNoLampSlots];

Entity   objSnap_[kObjBufCap];
int      objSnapN_ = 0, objPool_ = 0, objCursor_ = 0;
uint32_t objSeq_ = 0;
bool     objPassOpen_ = false;
double   objNextAt_ = 0.0;

// Cars with a living driver (headlights assumed on at night).
struct CarLit {
    H        h{};
    KeroVec3 pos{};
    KeroVec3 fwd{};             // normalized forward vector
    double   refreshedAt = -1e9;
    uint32_t seenSeq = 0;
};
CarLit   cars_[kCarMax];
int      carN_ = 0, carRefCursor_ = 0;

Entity   vehSnap_[kCarBufCap];
int      vehSnapN_ = 0, vehPool_ = 0, vehCursor_ = 0;
uint32_t vehSeq_ = 0;
bool     vehPassOpen_ = false;
double   vehNextAt_ = 0.0;

// Recently asked peds: per-ped muzzle flash and cached interior, sampled every frame by tick().
struct Recent {
    H      h{};
    double askedAt = -1e9;      // last lit() ask (now_ clock)
    double shotAt = -1e9;       // last sampled frame IS_PED_SHOOTING answered TRUE; the flash shows for 1 s from it
    double interiorAt = -1e9;   // last GET_INTERIOR_FROM_ENTITY answer (or attempt)
    float  interior = 0.f;      // 0 or kInteriorLit
};
Recent   recents_[kRecentMax];
int      recentN_ = 0;
int      recentCursor_ = 0;     // round-robin cursor into recents_: one slice per frame (kRecentPerFrame)
Recent   playerRec_;            // the player's permanent slot (never evicted, sampled every frame)
int      interiorLeft_ = 0;     // interior lookup budget left this frame

// Player (position for pool range checks) and the clock / debug window.
KeroVec3 playerPos_{};
bool     havePlayer_ = false;
double   now_ = 0.0;
bool     cleared_ = true;       // tables are empty (off, day, weather off, or before the first tick)
float    lastPlayerLit_ = -1.f; // last lit(player, ...) answer; negative = not asked since the last clear
int      lastPlayerSrc_ = kSrcNone;

double   dbgNextAt_ = -1.0;     // negative: window not running (g_set.debug off)
double   dbgTickSum_ = 0.0, dbgTickMax_ = 0.0;
long long dbgTicks_ = 0, dbgObjsWin_ = 0, dbgHitsWin_ = 0;
double   dbgObjSnapSum_ = 0.0, dbgObjSnapMax_ = 0.0;   // ms spent inside worldGetAll(objects) in this window
double   dbgVehSnapSum_ = 0.0, dbgVehSnapMax_ = 0.0;   // ms spent inside worldGetAll(vehicles) in this window
long long dbgObjSnapsWin_ = 0, dbgVehSnapsWin_ = 0;    // snapshot calls in this window (for the averages)

void clearState() {
    lampN_ = 0;
    for (NoLamp& e : noLamps_) e = NoLamp{};
    objSnapN_ = 0; objPool_ = 0; objCursor_ = 0; objPassOpen_ = false; objNextAt_ = 0.0;
    carN_ = 0; carRefCursor_ = 0;
    vehSnapN_ = 0; vehPool_ = 0; vehCursor_ = 0; vehPassOpen_ = false; vehNextAt_ = 0.0;
    recentN_ = 0; recentCursor_ = 0;
    for (int i = 0; i < kRecentMax; ++i) recents_[i] = Recent{};
    playerRec_ = Recent{};
    playerPos_ = {};
    havePlayer_ = false;
    interiorLeft_ = 0;
    now_ = 0.0;
    lastPlayerLit_ = -1.f;
    lastPlayerSrc_ = kSrcNone;
    dbgNextAt_ = -1.0; dbgTickSum_ = 0.0; dbgTickMax_ = 0.0; dbgTicks_ = 0; dbgObjsWin_ = 0; dbgHitsWin_ = 0;
    dbgObjSnapSum_ = 0.0; dbgObjSnapMax_ = 0.0; dbgVehSnapSum_ = 0.0; dbgVehSnapMax_ = 0.0;
    dbgObjSnapsWin_ = 0; dbgVehSnapsWin_ = 0;
    cleared_ = true;
    // worldOff_ and the poolLogged_ flags are ViceHook session facts and log-once guards: they survive stop().
}

void dropWorldLists() {
    lampN_ = 0;
    objSnapN_ = 0; objPool_ = 0; objCursor_ = 0; objPassOpen_ = false;
    carN_ = 0; carRefCursor_ = 0;
    vehSnapN_ = 0; vehPool_ = 0; vehCursor_ = 0; vehPassOpen_ = false;
}

// ---- lamps ----
LampLit* findLampLit(H h) {
    for (int i = 0; i < lampN_; ++i)
        if (sight::same(lamps_[i].h, h)) return &lamps_[i];
    return nullptr;
}
NoLamp& noLampSlot(H h) {
    uint64_t x = (uint64_t(h.a) ^ (uint64_t(h.b) << 1)) * 0x9E3779B97F4A7C15ull;
    return noLamps_[(x >> 40) & uint64_t(kNoLampSlots - 1)];
}
void removeLamp(LampLit* e) {
    const int i = int(e - lamps_);
    lamps_[i] = lamps_[--lampN_];
}
// A pool pass finished: any lamp it did not see is forgotten (gone, changed model or out of range).
void finishObjPass() {
    for (int i = 0; i < lampN_;) {
        if (lamps_[i].seenSeq != objSeq_) lamps_[i] = lamps_[--lampN_];
        else ++i;
    }
}

void lampsStep(double now) {
    if (worldOff_) return;
    if (!objPassOpen_ && now >= objNextAt_) {
        // One pool snapshot per frame: keep the vehicle snapshot off this frame (kSnapStagger), and do not also
        // run the classification slice below on it: the next frame starts the slice.
        if (!vehPassOpen_ && vehNextAt_ < now + kSnapStagger) vehNextAt_ = now + kSnapStagger;
        const double ts = perfNow();
        const int n = worldAll(VH_WORLD_OBJECTS, objSnap_, kObjBufCap);
        if (g_set.debug) {
            const double ms = (perfNow() - ts) * 1000.0;
            dbgObjSnapSum_ += ms; ++dbgObjSnapsWin_;
            if (ms > dbgObjSnapMax_) dbgObjSnapMax_ = ms;
        }
        if (n < 0) { if (worldOff_) dropWorldLists(); objNextAt_ = now + kWorldRetry; return; }
        objPool_ = n;
        objSnapN_ = n > kObjBufCap ? kObjBufCap : n;
        objCursor_ = 0;
        objNextAt_ = now + kLampScanEvery;
        ++objSeq_;
        objPassOpen_ = true;
        if (n > kObjBufCap && !objPoolLogged_) {
            objPoolLogged_ = true;
            logf("stealthsight: lights: object pool %d is larger than the %d buffer; only the first %d handles are checked",
                 n, kObjBufCap, kObjBufCap);
        }
        if (objSnapN_ == 0) {
            finishObjPass();
            objPassOpen_ = false;
        }
        return;   // snapshot frame: the slice starts on the next frame
    }
    if (!objPassOpen_) return;

    const double t0 = perfNow();
    int done = 0;
    while (objCursor_ < objSnapN_ && done < kObjPerFrame) {
        if (done > 0 && (perfNow() - t0) * 1000.0 >= kObjMsCap) break;   // one object at least per frame: progress is sure
        const H h{objSnap_[objCursor_].a, objSnap_[objCursor_].b};
        ++objCursor_;
        ++done;
        if (!sight::valid(h)) continue;

        NoLamp& c = noLampSlot(h);
        if (sight::same(c.h, h) && (now - c.checkedAt) < kNoLampTtl) {   // known not to be a lamp: no natives
            ++dbgHitsWin_;
            continue;
        }
        ++dbgObjsWin_;                // classified: exists -> model -> findLamp -> (lamp) coords -> broken
        if (!existsH(h)) {
            if (LampLit* old = findLampLit(h)) removeLamp(old);
            continue;
        }
        uint64_t key = 0;             // natives.h types GET_ENTITY_MODEL as a 32-bit Hash; the key is 64-bit
        if (!nat::call<uint64_t>(kModel, "GET_ENTITY_MODEL", &key, toEntity(h))) continue;   // no answer: retry next pass
        const Lamp* lm = findLamp(key);
        if (!lm) {
            c.h = h; c.checkedAt = now; dbgKey_ = key;
            if (LampLit* old = findLampLit(h)) removeLamp(old);   // was a lamp; this handle is not one now
            continue;
        }
        KeroVec3 foot;
        if (!coordsH(h, foot)) continue;
        if (!havePlayer_ || dist3(foot, playerPos_) > kLampKeepRange) continue;   // unseen: dropped at pass end
        BOOL broken = FALSE;          // p1 = "also count detached": untested guess FALSE (only broken counts)
        const bool answered = nat::call<BOOL>(kBroken, "HAS_OBJECT_BEEN_BROKEN", &broken, toEntity(h), BOOL(FALSE));
        const bool on = answered && broken == FALSE;   // broken = not lit; no answer = dark too
        LampLit* e = findLampLit(h);
        if (!e) {
            if (lampN_ < kLampMax) e = &lamps_[lampN_++];
            else {
                for (int i = 0; i < lampN_; ++i)
                    if (lamps_[i].seenSeq != objSeq_) { e = &lamps_[i]; break; }
            }
        }
        if (!e) continue;             // bounded: kLampMax lamps already kept and all seen this pass
        e->h = h;
        e->foot = foot;
        e->radius = lm->radius;
        e->on = on;
        e->seenSeq = objSeq_;
    }
    if (objCursor_ >= objSnapN_) {
        finishObjPass();
        objPassOpen_ = false;
    }
}

// ---- cars (headlights) ----
CarLit* findCar(H h) {
    for (int i = 0; i < carN_; ++i)
        if (sight::same(cars_[i].h, h)) return &cars_[i];
    return nullptr;
}
void finishVehPass() {
    for (int i = 0; i < carN_;) {
        if (cars_[i].seenSeq != vehSeq_) cars_[i] = cars_[--carN_];
        else ++i;
    }
    if (carRefCursor_ >= carN_) carRefCursor_ = 0;
}

void carsStep(double now) {
    if (worldOff_) return;
    if (!vehPassOpen_ && now >= vehNextAt_) {
        if (!objPassOpen_ && objNextAt_ < now + kSnapStagger) objNextAt_ = now + kSnapStagger;
        const double ts = perfNow();
        const int n = worldAll(VH_WORLD_VEHICLES, vehSnap_, kCarBufCap);
        if (g_set.debug) {
            const double ms = (perfNow() - ts) * 1000.0;
            dbgVehSnapSum_ += ms; ++dbgVehSnapsWin_;
            if (ms > dbgVehSnapMax_) dbgVehSnapMax_ = ms;
        }
        if (n < 0) { if (worldOff_) dropWorldLists(); vehNextAt_ = now + kWorldRetry; return; }
        vehPool_ = n;
        vehSnapN_ = n > kCarBufCap ? kCarBufCap : n;
        vehCursor_ = 0;
        vehNextAt_ = now + kCarScanEvery;
        ++vehSeq_;
        vehPassOpen_ = true;
        if (n > kCarBufCap && !vehPoolLogged_) {
            vehPoolLogged_ = true;
            logf("stealthsight: lights: vehicle pool %d is larger than the %d buffer; only the first %d handles are checked",
                 n, kCarBufCap, kCarBufCap);
        }
        if (vehSnapN_ == 0) {
            finishVehPass();
            vehPassOpen_ = false;
        }
        return;   // snapshot frame: the slice starts on the next frame
    }
    if (!vehPassOpen_) return;

    int done = 0;
    while (vehCursor_ < vehSnapN_ && done < kCarPerFrame) {
        const H v{vehSnap_[vehCursor_].a, vehSnap_[vehCursor_].b};
        ++vehCursor_;
        ++done;
        if (!sight::valid(v) || !havePlayer_) continue;
        if (!existsH(v)) continue;    // gone: a kept car is dropped at pass end (unseen)
        KeroVec3 cp;
        if (!coordsH(v, cp)) continue;
        if (dist3(cp, playerPos_) > kCarKeepRange) continue;
        // Only a car with a living driver in the driver's seat counts (seat -1).
        Entity drv{};
        if (!nat::call<Entity>(kSeat, "GET_PED_IN_VEHICLE_SEAT", &drv, toEntity(v), -1)) continue;
        const H dh = nat::toHandle(drv);
        if (!sight::valid(dh) || !existsH(dh)) continue;
        BOOL dead = TRUE;
        if (!nat::call<BOOL>(kDead, "IS_PED_DEAD_OR_DYING", &dead, toEntity(dh), BOOL(TRUE)) || dead != FALSE) continue;
        // ASSUMPTION: no native reads headlight state, so a driven car at night is taken to have its lights on
        // (parked cars with nobody in the driver's seat stay dark).
        KeroVec3 fwd;
        if (!forwardH(v, fwd)) continue;
        CarLit* c = findCar(v);
        if (!c) {
            if (carN_ < kCarMax) c = &cars_[carN_++];
            else {
                for (int i = 0; i < carN_; ++i)
                    if (cars_[i].seenSeq != vehSeq_) { c = &cars_[i]; break; }
            }
        }
        if (!c) continue;             // bounded: kCarMax cars already kept and all seen this pass
        c->h = v;
        c->pos = cp;
        c->fwd = fwd;
        c->refreshedAt = now;
        c->seenSeq = vehSeq_;
    }
    if (vehCursor_ >= vehSnapN_) {
        finishVehPass();
        vehPassOpen_ = false;
    }
}

// Moving cars: position and forward vector are refreshed between pool passes so the cone follows the car.
void carsRefresh(double now) {
    if (carN_ <= 0) { carRefCursor_ = 0; return; }
    if (carRefCursor_ >= carN_) carRefCursor_ = 0;
    int i = carRefCursor_, looked = 0, done = 0;
    while (i < carN_ && looked < kCarRefreshScan && done < kCarRefreshPerFrame) {
        ++looked;
        CarLit& c = cars_[i];
        if ((now - c.refreshedAt) < kCarFwdEvery) { ++i; continue; }
        ++done;
        if (!existsH(c.h)) {          // despawned between pool passes: forget it now
            cars_[i] = cars_[--carN_];
            continue;                 // the swapped-in car is looked at next (bounded by kCarRefreshScan)
        }
        KeroVec3 cp;
        if (coordsH(c.h, cp)) c.pos = cp;
        KeroVec3 fwd;
        if (forwardH(c.h, fwd)) c.fwd = fwd;
        c.refreshedAt = now;
        ++i;
    }
    carRefCursor_ = i < carN_ ? i : 0;
}

// ---- recently asked peds: muzzle flash and interior ----
float flashValue(double shotAt, double now) {
    const double age = now - shotAt;
    if (age < 0.0) return 0.f;
    if (age <= kFlashFull) return 1.f;                          // full for 0.5 s
    if (age >= kFlashFull + kFlashFade) return 0.f;             // never shot / finished fading
    return float((kFlashFull + kFlashFade - age) / kFlashFade); // then fades over 0.5 s
}

// Slot for `who` in the recently-asked table (created or touched), or nullptr for an invalid handle.
// The player's permanent slot is returned directly. Chosen as least recently asked when the table is full.
Recent* recentSlot(H h) {
    if (!sight::valid(h)) return nullptr;
    if (sight::same(h, playerRec_.h)) return &playerRec_;
    for (int i = 0; i < recentN_; ++i)
        if (sight::same(recents_[i].h, h)) { recents_[i].askedAt = now_; return &recents_[i]; }
    Recent* slot;
    if (recentN_ < kRecentMax) slot = &recents_[recentN_++];
    else {
        slot = &recents_[0];
        for (int i = 1; i < recentN_; ++i) if (recents_[i].askedAt < slot->askedAt) slot = &recents_[i];
    }
    *slot = Recent{};
    slot->h = h;
    slot->askedAt = now_;
    return slot;
}

void playerLost() {
    havePlayer_ = false;
    playerRec_.shotAt = -1e9;
    playerRec_.interiorAt = -1e9; playerRec_.interior = 0.f;
}
void refreshPlayer() {
    const H p = core::playerPed();
    if (!sight::valid(p) || !existsH(p)) { playerLost(); return; }
    KeroVec3 pos;
    if (!coordsH(p, pos)) { playerLost(); return; }
    if (!sight::same(p, playerRec_.h)) { playerRec_ = Recent{}; playerRec_.h = p; }
    playerPos_ = pos;
    havePlayer_ = true;
}

// One ped, on the frame it is sampled: exists check, IS_PED_SHOOTING, and its interior when the 1 s cache is due.
// The player is sampled every frame; recently asked peds take turns (sampleRecent).
// False when the ped is gone (or stopped existing).
bool samplePed(Recent& r, H h, double now) {
    if (!existsH(h)) return false;
    BOOL shooting = FALSE;
    if (nat::call<BOOL>(kShooting, "IS_PED_SHOOTING", &shooting, toEntity(h)) && shooting != FALSE) r.shotAt = now;
    if (interiorLeft_ > 0 && (now - r.interiorAt) >= kInteriorEvery) {
        --interiorLeft_;
        int id = 0;
        if (nat::call<int>(kInterior, "GET_INTERIOR_FROM_ENTITY", &id, toEntity(h))) r.interior = id != 0 ? kInteriorLit : 0.f;
        else r.interior = 0.f;    // no answer: dark
        r.interiorAt = now;
    }
    return true;
}

void sampleRecent(double now) {
    interiorLeft_ = kInteriorPerFrame;
    if (havePlayer_ && !samplePed(playerRec_, playerRec_.h, now)) playerLost();
    // Recently asked peds: a rotating slice of at most kRecentPerFrame per frame instead of all of them every
    // frame. 48 slots / 12 per frame = every slot is looked at once per 4 frames, ~0.13 s at 30 Hz and ~0.07 s
    // at 60: a shot is caught within that delay, and its flash still runs its full 1 s (kFlashFull + kFlashFade)
    // from the frame it was caught. Entries past kRecentTtl or gone are dropped when the rotation reaches them
    // (at most one turn late).
    int done = 0;
    while (recentN_ > 0 && done < kRecentPerFrame) {
        if (recentCursor_ >= recentN_) recentCursor_ = 0;
        Recent& r = recents_[recentCursor_];
        ++done;
        if ((now - r.askedAt) > kRecentTtl || !samplePed(r, r.h, now)) {
            recents_[recentCursor_] = recents_[--recentN_];   // not asked lately, or gone: forget it (handle may be reused)
            continue;                                         // the swapped-in entry is looked at next
        }
        ++recentCursor_;
    }
    if (recentN_ == 0) recentCursor_ = 0;
}

float lampBrightness(const LampLit& l, const KeroVec3& pos) {
    if (!l.on || l.radius <= 0.f) return 0.f;
    const float dz = pos.z - l.foot.z;
    if (dz > kLampSameLevel || dz < -kLampSameLevel) return 0.f;   // lamp on another level
    const float dx = pos.x - l.foot.x, dy = pos.y - l.foot.y;
    const float d = std::sqrt(dx * dx + dy * dy);                  // horizontal distance to the foot
    const float full = l.radius * kLampFullFrac;
    if (d <= full) return 1.f;                                     // full inside 40% of the radius
    if (d >= l.radius) return 0.f;                                 // nothing at the radius
    return 1.f - smooth01((d - full) / (l.radius - full));         // smooth in between
}

float headlightBrightness(const CarLit& c, const KeroVec3& pos) {
    const float dx = pos.x - c.pos.x, dy = pos.y - c.pos.y, dz = pos.z - c.pos.z;
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 >= kHeadRange * kHeadRange) return 0.f;
    const float dot = dx * c.fwd.x + dy * c.fwd.y + dz * c.fwd.z;
    if (dot <= 0.f) return 0.f;                                    // at or behind the car
    const float d = std::sqrt(d2);
    if (dot < kHeadCos * d) return 0.f;                            // outside the 25 degree half-angle cone
    return 1.f - smooth01(d / kHeadRange);                         // falls off with distance to 0 at kHeadRange
}

void debugStep(double now, double tickMs) {
    if (!g_set.debug) { dbgNextAt_ = -1.0; return; }
    if (dbgNextAt_ < 0.0) {   // switched on: a fresh window starts here
        dbgNextAt_ = now + kDebugEvery;
        dbgTickSum_ = 0.0; dbgTickMax_ = 0.0; dbgTicks_ = 0; dbgObjsWin_ = 0; dbgHitsWin_ = 0;
        dbgObjSnapSum_ = 0.0; dbgObjSnapMax_ = 0.0; dbgVehSnapSum_ = 0.0; dbgVehSnapMax_ = 0.0;
        dbgObjSnapsWin_ = 0; dbgVehSnapsWin_ = 0;
    }
    dbgTickSum_ += tickMs;
    ++dbgTicks_;
    if (tickMs > dbgTickMax_) dbgTickMax_ = tickMs;
    if (now < dbgNextAt_) return;
    dbgNextAt_ = now + kDebugEvery;

    int on = 0;
    for (int i = 0; i < lampN_; ++i) if (lamps_[i].on) ++on;
    char pbuf[48];
    if (lastPlayerLit_ < 0.f) std::snprintf(pbuf, sizeof pbuf, "n/a (not asked yet)");
    else std::snprintf(pbuf, sizeof pbuf, "%.2f (%s)", double(lastPlayerLit_), srcName(lastPlayerSrc_));
    const double avg = dbgTicks_ > 0 ? dbgTickSum_ / double(dbgTicks_) : 0.0;
    // objsnap/vehsnap: time spent inside the worldGetAll calls themselves (not the slices): average/max ms per
    // call and how many calls were made in this window. A window can have 2-3 object and vehicle snapshots.
    const double objSnapAvg = dbgObjSnapsWin_ > 0 ? dbgObjSnapSum_ / double(dbgObjSnapsWin_) : 0.0;
    const double vehSnapAvg = dbgVehSnapsWin_ > 0 ? dbgVehSnapSum_ / double(dbgVehSnapsWin_) : 0.0;
    logf("stealthsight: lights: obj pool %d snap %d/%d, veh pool %d snap %d/%d, objs %lld cached %lld, last key %016llX, "
         "objsnap avg %.3f max %.3f ms (%lld), vehsnap avg %.3f max %.3f ms (%lld), "
         "lamps %d on of %d, cars %d, recent %d, tick avg %.3f ms worst %.3f ms (%lld), player lit %s",
         objPool_, objSnapN_, kObjBufCap, vehPool_, vehSnapN_, kCarBufCap, dbgObjsWin_, dbgHitsWin_, (unsigned long long)dbgKey_,
         objSnapAvg, dbgObjSnapMax_, dbgObjSnapsWin_, vehSnapAvg, dbgVehSnapMax_, dbgVehSnapsWin_,
         on, lampN_, carN_, recentN_, avg, dbgTickMax_, dbgTicks_, pbuf);

    dbgTickSum_ = 0.0; dbgTickMax_ = 0.0; dbgTicks_ = 0; dbgObjsWin_ = 0; dbgHitsWin_ = 0;
    dbgObjSnapSum_ = 0.0; dbgObjSnapMax_ = 0.0; dbgVehSnapSum_ = 0.0; dbgVehSnapMax_ = 0.0;
    dbgObjSnapsWin_ = 0; dbgVehSnapsWin_ = 0;
}

}  // namespace

void tick() {
    if (!g_set.lights || !g_set.weather || !core::night()) {
        if (!cleared_) clearState();   // off, weather off or daytime: drop everything once, then return at once
        return;
    }
    const double t = perfNow();
    now_ = t;
    cleared_ = false;
    refreshPlayer();
    sampleRecent(t);
    lampsStep(t);
    carsStep(t);
    carsRefresh(t);
    const double tickMs = g_set.debug ? (perfNow() - t) * 1000.0 : 0.0;
    debugStep(t, tickMs);
}

void stop() { clearState(); }

float lit(KeroHandle who, KeroVec3 pos) {
    // Day, weather off or the setting off: dark (tick() drops its tables itself).
    if (!g_set.lights || !g_set.weather || !core::night()) return 0.f;
    const Recent* r = cleared_ ? nullptr : recentSlot(who);   // registers the ask (or touches it) for sampling

    float best = 0.f;
    int src = kSrcNone;
    for (int i = 0; i < lampN_; ++i) {
        const float v = lampBrightness(lamps_[i], pos);
        if (v > best) { best = v; src = kSrcLamp; }
    }
    for (int i = 0; i < carN_; ++i) {
        const float v = headlightBrightness(cars_[i], pos);
        if (v > best) { best = v; src = kSrcHead; }
    }
    if (r) {
        // Flash is computed from the last sampled shot (shotAt is set when the ped is sampled, every frame for
        // the player and in turn for the recently asked), so the decay stays exact between samples.
        const float flash = flashValue(r->shotAt, now_);
        if (flash > best) { best = flash; src = kSrcFlash; }
        if (r->interior > best) { best = r->interior; src = kSrcInterior; }
    }
    if (!cleared_ && sight::valid(playerRec_.h) && sight::same(who, playerRec_.h)) {
        lastPlayerLit_ = best;       // for the debug line
        lastPlayerSrc_ = src;
    }
    return best;
}

// Light sources known now (lit lamps and driven cars), for the menu.
int count() {
    int n = carN_;
    for (int i = 0; i < lampN_; ++i) if (lamps_[i].on) ++n;
    return n;
}

}  // namespace sight::lights
