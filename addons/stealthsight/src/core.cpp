// Stealth Sight: shared sight core. Every native goes through an SEH guard here (core is the only place that calls
// natives), and every effect on a ped's accuracy or fire rate is made here. A faulting native is off for the session
// and logged once; `known=false` on a Look means no effect, never "hidden".
#include "sight.h"

#include "native.h"  // guarded natives (windows.h with NOMINMAX, ViceHook SDK)

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// Native ids from third_party/vicehook/inc/natives.h. Do not guess others.
namespace {
constexpr uint64_t kClearLos   = 0xD2DC5E5303200848ull;  // HAS_ENTITY_CLEAR_LOS_TO_ENTITY(observer, target, false, false)
constexpr uint64_t kStartRay   = 0x5CE1AA79C886F927ull;  // START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, to, flags, ignore, options)
constexpr uint64_t kRayResult  = 0xAEF704E212175383ull;  // GET_SHAPE_TEST_RESULT(handle, hit, end, normal, entity, false)
constexpr uint64_t kGetAcc     = 0x1343F329C80B52A9ull;  // GET_PED_ACCURACY(ped)
constexpr uint64_t kSetAcc     = 0xE2B62149851047A3ull;  // SET_PED_ACCURACY(ped, value)
constexpr uint64_t kSetRate    = 0x66F8AD239EB25FDDull;  // SET_PED_SHOOT_RATE(ped, value); no getter
constexpr uint64_t kInCombat   = 0x9959D871B7A60E03ull;  // IS_PED_IN_COMBAT(ped, target)
constexpr uint64_t kSeeing     = 0x9D606DF3D4562840ull;  // _GET_PED_SEEING_RANGE(ped) -> float metres
constexpr uint64_t kPrevWx     = 0x4358CD16B414BD51ull;  // GET_PREV_WEATHER_TYPE_HASH_NAME()
constexpr uint64_t kNextWx     = 0x09D5557CAEFDE2C9ull;  // GET_NEXT_WEATHER_TYPE_HASH_NAME()
constexpr uint64_t kClockHour  = 0x3D4E6E6637D30DF7ull;  // GET_CLOCK_HOURS()
constexpr uint64_t kPlayerPed  = 0x2DFE46C8D8A0DAA1ull;  // GET_PLAYER_PED(0)
constexpr uint64_t kExists     = 0xD1F0E9882BD42914ull;  // DOES_ENTITY_EXIST(entity)
constexpr uint64_t kCoords     = 0x6C660BB25792A0F9ull;  // GET_ENTITY_COORDS(entity, false) -> Vector3

// ---- tuning constants: untested guesses, kept conservative because ray cost is unmeasured -------------------------
constexpr int     kFrameRays      = 6;     // rays per frame at most; a look only starts with 3 still in hand (C4)
constexpr int     kFrameLos       = 2;     // game LOS calls per frame at most
constexpr double  kFrameMs        = 0.7;   // time cap for the queue run, ms (measured with the performance counter)
constexpr int     kPairBudget     = 16;    // IS_PED_IN_COMBAT calls pairs may make per frame; calls against the
                                           // cached player ped are free (P4), so part 1 is never budget-starved
constexpr size_t  kQueueMax       = 192;   // bounded sight queue; past it the oldest non-urgent ask drops
constexpr double  kQueueStale     = 0.5;   // seconds a queued ask may go unre-asked before it is dropped (C2)
constexpr size_t  kCacheMax       = 256;   // bounded sight cache; stale and dead entries pruned
constexpr double  kCachePruneAge  = 20.0;  // a cached Look older than this is dropped even if both peds live
constexpr double  kDimHold        = 1.0;   // seconds a dim ask lasts unless renewed
constexpr double  kDimWriteGap    = 0.25;  // at most ~4 accuracy writes a second per ped
constexpr int     kMinAccuracy    = 1;     // never write accuracy below this, and never above the original (C6)
constexpr int     kRateOn         = 50;    // fire rate while dimmed (only with the setting on; no getter, so restore is this in reverse)
constexpr int     kRateDefault    = 100;   // assumed default the rate is restored to; only peds we changed are set back
constexpr float   kNightFactor    = 0.6f;  // hour >= 21 or < 6
constexpr float   kDistNear       = 0.25f; // distance falloff starts here, as a fraction of the ped's seeing range
constexpr float   kDistFar        = 1.0f;  // ...and the score reaches 0 at the seeing range itself
constexpr float   kDefaultSeeing  = 60.f;  // used when the seeing-range read fails or is implausible
constexpr float   kMinSeeing      = 40.f;  // used-range floor: probes read 14.4 m (and 72/108 m) on ordinary peds,
                                           // so the raw read plainly varies with state; a 14 m range would force
                                           // a score of 0 at 14 m in the open by day (C9)
constexpr float   kMaxSeeing      = 250.f; // implausible above this
// Weather factors by weather-type hash (joaat of the weather id, the way see-base computes them: util::joaat in
// see-base weather.cpp, and GET_PREV/NEXT_WEATHER_TYPE_HASH_NAME return those hashes). Unknown weather = 1.0.
// Untested guesses: nothing measured yet says the game does not already shorten sight in rain.
struct WxRow { const char* id; float factor; };
constexpr WxRow kWxTable[] = {
    {"am_fog", 0.35f}, {"am_veryfoggy", 0.25f}, {"am_seafog", 0.35f}, {"am_misty", 0.5f}, {"am_patchymist", 0.55f},
    {"am_haze", 0.75f}, {"am_haze_cool", 0.75f}, {"am_veryhaze", 0.6f}, {"am_drizzle", 0.8f}, {"am_shower", 0.75f},
    {"am_heavyshowera", 0.65f}, {"am_heavyshowerb", 0.65f}, {"am_rain", 0.7f}, {"am_heavyrain", 0.55f},
    {"am_convection", 0.8f}, {"am_thunder", 0.75f}, {"am_thunder_lightning", 0.7f}, {"am_thunder_storm", 0.65f},
    {"am_tropical_storm", 0.55f}, {"am_hurricane", 0.45f}, {"sandstorm", 0.4f},
    {"am_overcast_light", 0.9f}, {"am_overcast_bright", 0.9f}, {"am_overcast", 0.85f},
    {"am_mixed_heavy", 0.9f}, {"am_mixed", 0.95f},
};
// The classic (group 1) names the game still loads:
constexpr WxRow kWxClassic[] = {
    {"fog", 0.35f}, {"misty", 0.5f}, {"hail", 0.6f}, {"rain", 0.7f}, {"thunder", 0.7f}, {"smog", 0.7f},
    {"overcastdark", 0.85f}, {"snowlight", 0.85f}, {"blizzard", 0.5f}, {"xmas", 0.9f},
};

// ---- SEH-guarded native calls: a faulting native is off for the session, logged once -------------------------------
uint64_t g_off[64];
int      g_offN = 0;

bool off(uint64_t id) {
    for (int i = 0; i < g_offN; ++i) if (g_off[i] == id) return true;
    return false;
}
}  // namespace
namespace sight::nat {
bool usable(uint64_t id) { return !off(id) && nativeExists(id) != FALSE; }
void markOff(uint64_t id, const char* name) {
    if (off(id)) return;
    if (g_offN < int(sizeof g_off / sizeof g_off[0])) g_off[g_offN++] = id;
    if (name && name[0]) sight::logf("stealthsight: native %016llX (%s) faulted; off for the session", (unsigned long long)id, name);
    else sight::logf("stealthsight: native %016llX faulted; off for the session", (unsigned long long)id);
}

}  // namespace sight::nat
namespace {
using sight::nat::usable;
using sight::nat::call;
using sight::nat::callVoid;
using sight::nat::toHandle;
using sight::nat::toEntity;
using H = KeroHandle;  // KeroHandle is a global type (not in sight::)


bool existsNative(H h) {
    if (!sight::valid(h)) return false;
    BOOL b = FALSE;
    return call<BOOL>(kExists, "DOES_ENTITY_EXIST", &b, toEntity(h)) && b != FALSE;
}
// High-resolution clock: GetTickCount64 steps are ~15 ms, which makes a 0.7 ms cap meaningless (C1).
double perfNow() {
    static const double freq = [] {
        LARGE_INTEGER f{};
        return QueryPerformanceFrequency(&f) && f.QuadPart > 0 ? double(f.QuadPart) : 1.0;
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) / freq;
}
double msSince(const double t0) { return (perfNow() - t0) * 1000.0; }
bool coordsOf(H h, KeroVec3& out) {
    if (!existsNative(h)) return false;  // never ask the game about a ped that is not there
    Vector3 v;
    if (!call<Vector3>(kCoords, "GET_ENTITY_COORDS", &v, toEntity(h), BOOL(FALSE))) return false;
    out = {v.x, v.y, v.z};
    return true;
}
float dist3(const KeroVec3& a, const KeroVec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float smooth01(float t) {  // smoothstep 0..1
    t = clampf(t, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
uint32_t joaat(const char* s) {  // the game's 32-bit name hash (see-base util::joaat)
    uint32_t h = 0;
    for (const char* p = s; p && *p; ++p) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
        h += uint32_t(uint8_t(c));
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

// ---- frame state, refreshed in begin() -----------------------------------------------------------------------------
double g_now = 0;          // seconds; QueryPerformanceCounter (GetTickCount64 steps make the 0.7 ms cap meaningless, C1)
int    g_pairLeft = 0;     // fighting() calls pairs may still make this frame (player calls are free, P4)
int    g_frameLos = 0;     // game LOS calls made this frame
int    g_statRays = 0;     // rays cast this frame (for the summary in main)
int    g_statQueries = 0;  // queue entries answered this frame
float  g_statLit = 0.f;    // sum of Look.lit over the looks scored this frame (debug average only)
int    g_statLooks = 0;    // looks scored this frame (debug average only)
uint32_t g_wxPrev = 0, g_wxNext = 0;  // current weather hashes (0 = unknown: factor 1)
int    g_hour = -1;
bool   g_night = false;
H      g_playerCache = KEROSENE_HANDLE_NONE;  // this frame's player ped; fighting() against it is free (P4)
bool   g_nearUsed = false;                    // this tick's peds_near slot is taken (core::takeNearSlot)
KeroPedInfoV1 g_pinfo{};                      // this frame's player ped_info (core::playerInfo)
bool   g_pinfoDone = false, g_pinfoOk = false;

struct WxHash { uint32_t h; float factor; };
std::vector<WxHash> g_wxHashes;  // precomputed once (C8), never per look

void refreshWx() {
    uint32_t p = 0, n = 0;
    if (call<uint32_t>(kPrevWx, "GET_PREV_WEATHER_TYPE_HASH_NAME", &p)) g_wxPrev = p;
    if (call<uint32_t>(kNextWx, "GET_NEXT_WEATHER_TYPE_HASH_NAME", &n)) g_wxNext = n;
    int h = -1;
    if (call<int>(kClockHour, "GET_CLOCK_HOURS", &h)) g_hour = h;
    g_night = g_hour < 0 ? false : (g_hour >= 21 || g_hour < 6);
    if (g_wxHashes.empty()) {  // build the hash table once, on the first frame that needs it
        for (const WxRow& r : kWxTable) g_wxHashes.push_back({joaat(r.id), r.factor});
        for (const WxRow& r : kWxClassic) g_wxHashes.push_back({joaat(r.id), r.factor});
    }
}
// Prev and next are averaged (unknown = 1): halfway through a transition neither is fully in force (C8).
float wxOne(uint32_t h) {
    for (const WxHash& r : g_wxHashes) if (r.h == h) return r.factor;
    return 1.f;
}
float weatherFactor() {
    if (!sight::g_set.weather) return 1.f;  // setting off: no weather, no night
    return (wxOne(g_wxPrev) + wxOne(g_wxNext)) * 0.5f;
}
float nightFactor() {
    return (sight::g_set.weather && g_night) ? kNightFactor : 1.f;
}

// ---- sight queue and cache -------------------------------------------------------------------------------------------
struct QEntry {
    H     observer, target;
    float maxAge = 0.f;
    bool  urgent = false;
    double firstAskedAt = 0;  // first ask of this entry: ordering key, never refreshed (C2)
    double lastAskedAt = 0;   // latest ask: drops the entry when it goes stale
};
struct CEntry {
    H     observer, target;
    sight::core::Look look;
    double lastAttemptAt = -1e9;  // last measure time, known or not: the freshness key for want() (C3)
};
std::vector<QEntry> g_queue;
std::vector<CEntry> g_cache;
size_t g_rr = 0;  // round-robin cursor over queue observers

CEntry* findCache(const H& o, const H& t) {
    for (CEntry& c : g_cache) if (sight::same(c.observer, o) && sight::same(c.target, t)) return &c;
    return nullptr;
}
QEntry* findQueue(const H& o, const H& t) {
    for (QEntry& q : g_queue) if (sight::same(q.observer, o) && sight::same(q.target, t)) return &q;
    return nullptr;
}

int g_rayBudget = 0;        // rays still allowed this frame; castRay refuses past it
double g_prunedAt = -1e9;   // last cache-prune time (pruning every frame is several exists checks)

// One ray from the observer's eye to a point on the target. Returns: 1 sees (clear, or hit the target itself),
// 0 blocked (hit something else first), -1 no answer (native off/faulted, no handle, status not ready).
// Unanswered rays don't count. The ray is ignored-entity = observer, as the probe casts it.
int castRay(const KeroVec3& from, const KeroVec3& to, H ignore, H target) {
    if (g_rayBudget <= 0) return -1;  // frame budget spent: unanswered, and unanswered never counts
    if (!usable(kRayResult)) return -1;  // never start a shape test whose answer can't be read
    Vector3 vf{from.x, from.y, from.z, 0.f}, vt{to.x, to.y, to.z, 0.f};
    int h = 0;
    if (!call<int>(kStartRay, "START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE", &h, vf, vt, -1, toEntity(ignore), 7) || h <= 0)
        return -1;
    ++g_statRays;
    --g_rayBudget;
    // Four 16-byte cells that must be 16-byte aligned, as in the probe.
    alignas(16) uint64_t hit[2] = {}, endp[2] = {}, normal[2] = {}, ent[2] = {};
    uint32_t status = 0;
    if (!call<uint32_t>(kRayResult, "GET_SHAPE_TEST_RESULT", &status, h, &hit[0], &endp[0], &normal[0], &ent[0], BOOL(FALSE)))
        return -1;
    (void)endp; (void)normal;
    if (status != 2) return -1;
    if (!(hit[0] & 0xFF)) return 1;  // nothing hit: clear
    H hitH{ent[0], ent[1]};
    if (sight::valid(hitH) && sight::same(hitH, target)) return 1;  // hit the target itself: clear
    return 0;
}

// Measure one pair. Budget is enforced by the caller (end()).
sight::core::Look measure(H observer, H target) {
    sight::core::Look lk;
    lk.at = g_now;
    KeroVec3 op{}, tp{};
    if (!coordsOf(observer, op) || !coordsOf(target, tp)) return lk;  // known stays false
    lk.distance = dist3(op, tp);
    // Game LOS first.
    BOOL clear = FALSE;
    if (!call<BOOL>(kClearLos, "HAS_ENTITY_CLEAR_LOS_TO_ENTITY", &clear, toEntity(observer), toEntity(target), BOOL(FALSE), BOOL(FALSE)))
        return lk;  // unknown, not blocked
    lk.known = true;
    if (clear == FALSE) {
        lk.blocked = true;
        lk.score = 0.f;
        return lk;
    }
    // Clear by the game: 3 rays (head, chest, pelvis) for the cover fraction. Origins look mid-body
    // (measured: origin+0.7 standing/+0.45 crouched = head, +0.35/+0.20 = chest, +0.0 = pelvis over a mid-body origin).
    // end() only starts a look with 3 rays in hand (C4), so every look measured here can cast all three — a
    // partial cast (budget ran out mid-look) is refused by castRay and must never surface as cover. Rays whose
    // natives don't answer still don't count, and a look where none answered falls back to the game's clear.
    const KeroVec3 eye{op.x, op.y, op.z + 0.7f};
    const KeroVec3 pts[3] = {{tp.x, tp.y, tp.z + 0.7f}, {tp.x, tp.y, tp.z + 0.35f}, {tp.x, tp.y, tp.z}};
    int sees = 0, answered = 0;
    for (int i = 0; i < 3; ++i) {
        const int r = castRay(eye, pts[i], observer, target);
        if (r < 0) continue;
        ++answered;
        if (r == 1) ++sees;
    }
    float cover;
    if (answered == 0) cover = 1.f;            // no ray answered: fall back to the game's clear
    else if (sees == 0) cover = 0.f;           // all rays blocked while the game says clear: full penalty, but not 'blocked' (hidden)
    else cover = float(sees) / float(answered);
    // Distance falloff from the ped's seeing range. The raw read varies with state (14.4 m seen on an ordinary
    // ped), so the used range is floored at kMinSeeing; the read itself is only implausible past kMaxSeeing (C9).
    float seeing = kDefaultSeeing;
    float sr = -1.f;
    if (call<float>(kSeeing, "_GET_PED_SEEING_RANGE", &sr, toEntity(observer)) && sr > 0.f && sr <= kMaxSeeing)
        seeing = std::max(sr, kMinSeeing);
    const float frac = seeing > 0.f ? lk.distance / seeing : 1.f;
    const float t = clampf((frac - kDistNear) / (kDistFar - kDistNear), 0.f, 1.f);
    const float distF = 1.f - smooth01(t);
    // Lights at night: light only eases the night part of the score toward 1. Weather stays in full, and no
    // penalty has a floor. By day, with Weather and night off, or with Lights at night off, lit stays 0 and the
    // score is exactly the same as without this option.
    float nightF = nightFactor();
    if (sight::g_set.lights && sight::g_set.weather && g_night) {
        lk.lit = clampf(sight::lights::lit(target, tp), 0.f, 1.f);
        nightF = kNightFactor + (1.f - kNightFactor) * lk.lit;  // lit 0: kNightFactor, lit 1: 1
    }
    float score = cover * distF * weatherFactor() * nightF;
    if (score > 1.f) score = 1.f;
    lk.score = score;
    lk.blocked = false;
    g_statLit += lk.lit;
    ++g_statLooks;
    return lk;
}

// Pick the next queue entry: urgent first, then round-robin over observers so nobody starves. A non-urgent ask
// that has waited kUrgentAging seconds is promoted, so a steady stream of urgent asks cannot starve it forever.
// Ordering uses firstAskedAt, which re-asks never refresh, so "oldest" means something (C2).
constexpr double kUrgentAging = 0.5;
bool pickNext(size_t& idx) {
    if (g_queue.empty()) return false;
    const size_t n = g_queue.size();
    // Oldest urgent wins.
    size_t best = size_t(-1);
    double bestAt = 1e100;
    for (size_t i = 0; i < n; ++i)
        if (g_queue[i].urgent && g_queue[i].firstAskedAt < bestAt) { bestAt = g_queue[i].firstAskedAt; best = i; }
    // Aged non-urgent asks outrank urgent ones older than the aging window only by being older still: serve the
    // single oldest aged ask first if any exists, else the oldest urgent.
    for (size_t i = 0; i < n; ++i) {
        if (!g_queue[i].urgent && (g_now - g_queue[i].firstAskedAt) > kUrgentAging && g_queue[i].firstAskedAt < bestAt) {
            bestAt = g_queue[i].firstAskedAt;
            best = i;
        }
    }
    if (best != size_t(-1)) { idx = best; return true; }
    // Round-robin: start after the entry served last time.
    if (g_rr >= n) g_rr = 0;
    idx = g_rr % n;
    g_rr = idx + 1;
    return true;
}

// ---- dimming state: per ped, the original accuracy, what we wrote, and the asks -----------------------------------
struct DimEntry {
    H     ped;
    int   original = -1;   // read before the first change; -1 = not read (no change allowed)
    int   requested = -1;  // last value we asked the game to store (change detection only)
    int   written = -1;    // value READ BACK after that write: the ownership comparison key (C5). The game may
                           // store value-1 (rounding/clamping), so comparing against `requested` would make every
                           // frame look like someone else's change and decay the ped toward the floor.
    bool  rateOn = false;  // we lowered this ped's fire rate (only when the setting was on)
    double lastWrite = -1e9;
    double askAt[2] = {-1e9, -1e9};    // last ask time per source
    float  ask[2] = {1.f, 1.f};        // factor per source
};
std::vector<DimEntry> g_dims;

DimEntry* findDim(H ped) {
    for (DimEntry& d : g_dims) if (sight::same(d.ped, ped)) return &d;
    return nullptr;
}
DimEntry& dimSlot(H ped) {
    if (DimEntry* d = findDim(ped)) return *d;
    g_dims.push_back(DimEntry{});
    DimEntry& d = g_dims.back();
    d.ped = ped;
    return d;
}
bool readAcc(H ped, int& out) { return call<int>(kGetAcc, "GET_PED_ACCURACY", &out, toEntity(ped)); }
bool writeAcc(H ped, int v) { return callVoid(kSetAcc, "SET_PED_ACCURACY", toEntity(ped), v); }
bool writeRate(H ped, int v) { return callVoid(kSetRate, "SET_PED_SHOOT_RATE", toEntity(ped), v); }

// Restore one ped: put back the original accuracy only if the current value is still what we wrote (someone else
// owns it now otherwise: leave it alone) or can not be read (then it is most likely still ours), and put the fire rate back to the assumed default only if we changed it.
void restoreDim(DimEntry& d) {
    if (!sight::valid(d.ped) || !existsNative(d.ped)) return;  // never write to a gone ped
    if (d.original >= 0 && d.written >= 0) {
        int cur = -1;
        if (!readAcc(d.ped, cur) || cur == d.written) writeAcc(d.ped, d.original);
    }
    if (d.rateOn) writeRate(d.ped, kRateDefault);
}

void pruneDeadCache() {
    for (size_t i = 0; i < g_cache.size();) {
        const CEntry& c = g_cache[i];
        const bool stale = (g_now - c.look.at) > kCachePruneAge;
        const bool dead = !existsNative(c.observer) || !existsNative(c.target);
        if (stale || dead) {
            g_cache[i] = g_cache.back();
            g_cache.pop_back();
        } else ++i;
    }
    // Bound the cache: drop the oldest remaining entries.
    while (g_cache.size() > kCacheMax) {
        size_t old = 0;
        for (size_t i = 1; i < g_cache.size(); ++i) if (g_cache[i].look.at < g_cache[old].look.at) old = i;
        g_cache[old] = g_cache.back();
        g_cache.pop_back();
    }
}

}  // namespace

namespace sight::core {

// Extra read-outs for main.cpp's 60-second summary (declared there, not in sight.h, so the contract stays frozen).
int raysThisFrame() { return g_statRays; }
int dimsActive() { return int(g_dims.size()); }

double now() { return g_now; }
bool night() { return g_night; }

void begin() {
    g_now = perfNow();  // sub-millisecond clock (C1)
    g_pairLeft = kPairBudget;
    g_frameLos = 0;
    g_rayBudget = kFrameRays;
    g_statRays = 0;
    g_statQueries = 0;
    g_statLit = 0.f;
    g_statLooks = 0;
    // Cached once a frame so fighting() against the player is free (P4); refreshed here, the first thing each frame.
    g_playerCache = playerPed();
    g_pinfoDone = false;
    g_pinfoOk = false;
    g_nearUsed = false;
    refreshWx();
}

void end() {
    const double t0 = perfNow();
    // Run the queue within budget: rays, game LOS calls, and a time cap. Leftover entries stay queued.
    // Stale asks (not re-asked for kQueueStale seconds) die here so the queue can't fill with ghosts (C2).
    for (size_t i = 0; i < g_queue.size();) {
        if ((g_now - g_queue[i].lastAskedAt) > kQueueStale) {
            g_queue[i] = g_queue.back();
            g_queue.pop_back();
        } else ++i;
    }
    while (!g_queue.empty()) {
        if (msSince(t0) > kFrameMs) break;
        if (g_frameLos >= kFrameLos) break;  // a measure costs one game LOS call; nothing more this frame
        if (g_rayBudget < 3) break;          // never start a look that cannot cast all 3 rays (C4)
        size_t idx = 0;
        if (!pickNext(idx)) break;
        const QEntry q = g_queue[idx];
        ++g_frameLos;
        sight::core::Look lk = measure(q.observer, q.target);
        if (CEntry* c = findCache(q.observer, q.target)) {
            c->look = lk;
            c->lastAttemptAt = g_now;
        } else {
            CEntry ce;
            ce.observer = q.observer; ce.target = q.target; ce.look = lk;
            ce.lastAttemptAt = g_now;
            g_cache.push_back(ce);
        }
        g_queue[idx] = g_queue.back();
        g_queue.pop_back();
        ++g_statQueries;
    }
    // Apply dimming: for each dimmed ped, the lowest live ask wins; expired asks restore.
    for (size_t i = 0; i < g_dims.size();) {
        DimEntry& d = g_dims[i];
        const auto live = [&](int s) { return (g_now - d.askAt[s]) <= kDimHold; };
        const bool anyLive = live(0) || live(1);
        if (!anyLive) {
            restoreDim(d);
            d = g_dims.back();
            g_dims.pop_back();
            continue;
        }
        if (!existsNative(d.ped)) {  // gone: drop the entry, write nothing
            d = g_dims.back();
            g_dims.pop_back();
            continue;
        }
        float factor = 1.f;
        for (int s = 0; s < 2; ++s) if (live(s)) factor = std::min(factor, d.ask[s]);
        // Read the original before the first change; without it, no change.
        if (d.original < 0) {
            int v = -1;
            if (readAcc(d.ped, v)) d.original = v;
            else { ++i; continue; }
        }
        // Fire rate: only with the setting on, and only once per ped while dimmed.
        const bool wantRate = sight::g_set.fireRate && factor < 1.f;
        if (wantRate && !d.rateOn) {
            if (writeRate(d.ped, kRateOn)) d.rateOn = true;
        } else if (!wantRate && d.rateOn) {
            // Setting turned off (or factor back to 1): put the rate back now, not at restore.
            writeRate(d.ped, kRateDefault);
            d.rateOn = false;
        }
        // Someone else owns the accuracy now (current != the value we read back after our write): adopt their
        // value as the new original, then write ours again even when the new target equals the old one — the
        // ped is holding THEIR value now, not ours (C5).
        bool adopted = false;
        if (d.written >= 0) {
            int cur = -1;
            if (readAcc(d.ped, cur) && cur != d.written) { d.original = cur; adopted = true; }
        }
        const float strength = clampf(sight::g_set.strength, 0.f, 1.f);
        const float eff = 1.f + (clampf(factor, 0.f, 1.f) - 1.f) * strength;  // lerp(1, factor, strength)
        int target = int(std::lround(float(d.original) * eff));
        if (target < kMinAccuracy) target = kMinAccuracy;
        if (target > d.original) target = d.original;  // never write above the original (C6: an original of 0 stays 0)
        const bool changed = adopted || (d.requested < 0) || (target != d.requested);
        if (changed && (g_now - d.lastWrite) >= kDimWriteGap) {
            if (writeAcc(d.ped, target)) {
                d.requested = target;
                d.lastWrite = g_now;
                int back = -1;
                // Store what the game actually kept; that is what the ownership comparison uses (C5).
                d.written = readAcc(d.ped, back) ? back : target;
            }
        }
        ++i;
    }
    if ((g_now - g_prunedAt) >= 1.0) {  // pruning is an exists check per entry; once a second is enough
        g_prunedAt = g_now;
        pruneDeadCache();
    }
    // Debug: one line every 5 s with running totals, never one per frame (C7).
    static double dbgAt = -1e9;
    static long long dbgRays = 0, dbgQueries = 0, dbgLooks = 0;
    static double dbgLit = 0.0;
    dbgRays += g_statRays;
    dbgQueries += g_statQueries;
    dbgLit += double(g_statLit);
    dbgLooks += g_statLooks;
    if (sight::g_set.debug && (g_now - dbgAt) >= 5.0) {
        dbgAt = g_now;
        const double litAvg = dbgLooks ? dbgLit / double(dbgLooks) : 0.0;  // cheap running mean over scored looks
        sight::logf("stealthsight: core end: queue %d, queries %lld, rays %lld, cache %d, dims %d, weather %08X/%08X x%.2f, hour %d, lit avg %.2f",
                    int(g_queue.size()), dbgQueries, dbgRays, int(g_cache.size()), int(g_dims.size()), g_wxPrev, g_wxNext, double(weatherFactor()), g_hour, litAvg);
        dbgQueries = 0;
        dbgRays = 0;
        dbgLit = 0.0;
        dbgLooks = 0;
    }
}

void want(KeroHandle observer, KeroHandle target, float maxAge, bool urgent) {
    if (!sight::valid(observer) || !sight::valid(target) || sight::same(observer, target)) return;
    // Freshness is measured from the last ATTEMPT, known or not: an unknown result retried every frame would
    // hog the budget with a pair whose natives never answer (C3).
    if (CEntry* c = findCache(observer, target)) {
        if ((g_now - c->lastAttemptAt) <= double(maxAge)) return;  // fresh enough, answered or not
    }
    if (QEntry* q = findQueue(observer, target)) {
        q->urgent = q->urgent || urgent;  // an urgent ask upgrades the queued one, never duplicates it
        q->lastAskedAt = g_now;           // firstAskedAt stands: re-asks never refresh the ordering key (C2)
        q->maxAge = maxAge;
        return;
    }
    if (g_queue.size() >= kQueueMax) {
        // Bounded: drop the oldest non-urgent entry to make room; a new urgent ask always gets in.
        size_t drop = size_t(-1);
        double oldest = 1e100;
        for (size_t i = 0; i < g_queue.size(); ++i) {
            if (!g_queue[i].urgent && g_queue[i].firstAskedAt < oldest) { oldest = g_queue[i].firstAskedAt; drop = i; }
        }
        if (drop == size_t(-1)) {
            if (!urgent) return;  // full of urgent asks: a non-urgent one waits for a later frame
            drop = 0;
        }
        g_queue[drop] = g_queue.back();
        g_queue.pop_back();
    }
    QEntry q;
    q.observer = observer; q.target = target; q.maxAge = maxAge; q.urgent = urgent;
    q.firstAskedAt = g_now;
    q.lastAskedAt = g_now;
    g_queue.push_back(q);
}

Look look(KeroHandle observer, KeroHandle target) {
    if (CEntry* c = findCache(observer, target)) return c->look;
    return Look{};
}

bool exists(KeroHandle ped) { return existsNative(ped); }

bool playerInfo(KeroPedInfoV1& out) {
    if (!g_pinfoDone) {
        g_pinfoDone = true;
        g_pinfo = KeroPedInfoV1{};
        g_pinfo.size = uint32_t(sizeof g_pinfo);
        g_pinfoOk = sight::g_api && KEROSENE_API_HAS(sight::g_api, ped_info) && sight::valid(g_playerCache) &&
                    sight::g_api->ped_info(sight::g_api->context, g_playerCache, &g_pinfo) == KEROSENE_OK;
    }
    if (g_pinfoOk) out = g_pinfo;
    return g_pinfoOk;
}

bool takeNearSlot() {
    if (g_nearUsed) return false;
    g_nearUsed = true;
    return true;
}

KeroHandle playerPed() {
    Entity e;
    if (!call<Entity>(kPlayerPed, "GET_PLAYER_PED", &e, 0)) return KEROSENE_HANDLE_NONE;
    if (!e.valid()) return KEROSENE_HANDLE_NONE;
    return toHandle(e);
}

int fighting(KeroHandle ped, KeroHandle target) {
    if (!sight::valid(ped) || !sight::valid(target)) return -1;
    // Calls against this frame's cached player ped are part 1's own and are never budget-gated (P4): the pair
    // budget limits part 2's calls between other peds only, so a war around you cannot starve your own candidates.
    const bool free = sight::valid(g_playerCache) && sight::same(target, g_playerCache);
    if (!free && g_pairLeft <= 0) return -1;  // exhausted: unknown, never guessed
    if (!existsNative(ped)) return -1;
    BOOL b = FALSE;
    if (!call<BOOL>(kInCombat, "IS_PED_IN_COMBAT", &b, toEntity(ped), toEntity(target))) return -1;
    if (!free) --g_pairLeft;  // one pairs-budget fighting() call spent
    return b != FALSE ? 1 : 0;
}

int pairBudget() { return g_pairLeft; }

void dim(KeroHandle ped, Source from, float factor) {
    if (!sight::valid(ped)) return;
    factor = clampf(factor, 0.f, 1.f);
    DimEntry& d = dimSlot(ped);
    const int s = from == Source::Player ? 0 : 1;
    d.ask[s] = factor;
    d.askAt[s] = g_now;
}

void restoreAll() {
    for (DimEntry& d : g_dims) restoreDim(d);
    g_dims.clear();
    g_queue.clear();  // queued and cached sight answers describe peds that may be gone; never keep them across
    g_cache.clear();  // a restore (C10) — the next asks rebuild both from scratch
}

}  // namespace sight::core
