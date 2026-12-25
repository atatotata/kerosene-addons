// BodyShapeTakeover - a standalone Kerosene addon for the Body Shape and Remembered Takeover World API features that
// used to live inside Stat Editor. Stat Editor is stats-only now; this addon owns everything body/takeover related.
//
// Main page, "Body Shape & Takeover":
//  - Status rows for the current non-story model (the model you became with Model Changer > Become Them; Jason /
//    Lucia use core Kerosene's built-in Wardrobe > Body Shape), Body Shape status, controls present, average Body
//    Fat / Muscle.
//  - "Exact NPC Copy" section (World API 1.8): status info, saved "NPC Copy Radius" (1..50 m, default 15), "Copy
//    Body from Nearest NPC" copies the exact absolute body-control targets of the nearest living human NPC onto the
//    story character (Jason / Lucia, only while playing them untransformed), "Clear Copied Body" drops that copy.
//  - "Copy from Model" section (World API 1.10): "Choose a Model" opens the "Copy Body from Model" page, a picker
//    over Kerosene's Model Changer ped catalog: saved "Filter" text input, session-only "Page" (0..25, 100 models
//    per page), "Models on page", "Model List", "Selected Model", "Copy Body from Model" (copies the exact body of
//    the nearest live NPC of the chosen model within the NPC Copy Radius onto Jason / Lucia untransformed only) and
//    "Clear Selection".
//  - Reset actions: "Reset Current Model" / "Reset All Models".
//  - Group pages: Chest, Belly & Waist, Hips & Butt, Legs, Arms & Shoulders, Back & Neck, with one add_float slider
//    per control reported by body_shape_info(...).controls (capped at 40) and bounds-checked against the reported
//    count.
//  - "Remembered Takeover" section (World API 1.7): remembered model / outfit / status info, "Auto-resume Takeover
//    on Load" toggle synced from core (never item_set_saved: core Kerosene persists it in takeover.ini and
//    takeover_info reports it), "Remember This Model Takeover" (worker job via post_job, because takeover_remember
//    is worker-fiber only and may take seconds), "Forget Remembered Takeover" and "Resume Takeover Now".
//
// Every World API call is behind both a compiled-header ABI minor gate (BODYSHAPE_HEADER_WORLDAPI17/18/1_10) and a
// runtime KEROSENE_API_HAS check, so the addon compiles against the stock Kerosene 0.14.2 header (ABI 1.3) too and
// then degrades to "Needs Kerosene World API 1.7/1.8/1.10" rows and notify-only actions. The addon reports
// abi_major = 1, abi_minor = 0 (the oldest addon API it needs); everything newer is KEROSENE_API_HAS-gated.
//
// Performance gating (carried over from Stat Editor 0.2.3, unchanged):
//  - body_shape_model_count is not called every tick. The picker caches {filter, count}; a recount happens on the
//    first build, when the Filter text or Page changes, when the menu opens, and (while the UI is active) as a
//    stale refresh every 30 s. The picker page is rebuilt with menu_clear only when the count, filter, page or
//    selection actually changed.
//  - The Body Shape world sync (body_shape_info + body_shape_control per slider, item_set_float/item_set_visible)
//    runs only while the UI is active: menu open per get_state, or within 15 s of the last Body Shape / picker
//    callback. body_shape_copy_info is polled at most once a second while active.
//
// Callbacks run on Kerosene's menu fiber and never wait. Every game native goes through the SEH guard in `gd` (the
// same helper pattern Bodyguards+ uses): a faulting native is switched off for the session and logged once. The
// Body Shape / Takeover / catalog calls themselves are Kerosene World API calls, which Kerosene guards on its side.

#define NOMINMAX
#include "kerosene_addon.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "nativecaller.h"  // ViceHook SDK: vh::invoke

namespace {

using std::string;

const KeroseneApiV1* g_api = nullptr;
void* g_ctx = nullptr;

// Addon-side World API return codes, repeated as plain numbers so this file still compiles against the stock
// 0.14.2 header (ABI 1.3), which does not name KEROSENE_UNSUPPORTED yet.
constexpr int32_t kRcOk = 0, kRcError = 1, kRcBadArg = 2, kRcBadHandle = 3, kRcNotActive = 8, kRcUnsupported = 11;

// Flags of KeroBodyShapeInfoV1 / KeroTakeoverInfoV1 (documented World API 1.7 values; repeated here so the
// logic below builds against the stock header too).
constexpr uint32_t kBsSupported = 1u, kBsStory = 2u, kBsEligible = 4u, kBsProfile = 8u,
                   kBsApplied = 16u, kBsUnsupported = 32u, kBsLoading = 64u;
constexpr uint32_t kTkRemembered = 1u, kTkAuto = 2u, kTkTransformed = 4u, kTkPlaying = 8u;
// Flags of KeroBodyCopyV1 (World API 1.8, repeated for the stock-header build).
constexpr uint32_t kCopySupported = 1u, kCopyReady = 2u, kCopyActive = 4u, kCopyExact = 8u;

// ---------------------------------------------------------------------------------------------------------------
// logging, time
// ---------------------------------------------------------------------------------------------------------------

double nowSec() { return double(GetTickCount64()) * 0.001; }

string fmt(const char* f, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return buf;
}

void klog(int level, const char* f, ...) {
    if (!g_api) return;
    char buf[512];
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    g_api->log(g_ctx, level, buf);
}

// Rate-limited log: at most one line a second, and a burst keeps only the newest line, written once the window
// has passed (see flushThrottled in onTick). Used for the copy failure logs so repeated clicks while e.g. playing
// a transformed model do not flood ViceHook.log.
struct Throttled {
    double nextAt = 0;
    string pending;
};
void throttledLog(Throttled& t, double now, const string& line) {
    if (now >= t.nextAt) {
        klog(0, "%s", line.c_str());
        t.nextAt = now + 1.0;
        t.pending.clear();
    } else {
        t.pending = line;
    }
}
void flushThrottled(Throttled& t, double now) {
    if (!t.pending.empty() && now >= t.nextAt) {
        klog(0, "%s", t.pending.c_str());
        t.pending.clear();
        t.nextAt = now + 1.0;
    }
}

void notifyUser(const char* text) {
    if (g_api && KEROSENE_API_HAS(g_api, notify)) g_api->notify(g_ctx, text);
    else klog(1, "bodyshape: %s", text);
}

double g_notifyAt = 0;
void notifyThrottled(const char* text) {
    const double t = nowSec();
    if (t - g_notifyAt < 1.0) return;
    g_notifyAt = t;
    notifyUser(text);
}

// ---------------------------------------------------------------------------------------------------------------
// natives (ViceHook SDK, third_party\vicehook\inc\natives.h; the function names are the ones natives.h uses)
// ---------------------------------------------------------------------------------------------------------------

enum : uint64_t {
    N_PLAYER_PED = 0x6471F11FF69D8A77ull,        // PLAYER_PED_ID()
    N_EXISTS = 0xD1F0E9882BD42914ull,            // DOES_ENTITY_EXIST(p)
    N_IS_PED = 0xD225B15A307E896Eull,            // IS_ENTITY_A_PED(p)
    N_IS_DEAD = 0x18AFB44582A4E077ull,           // IS_ENTITY_DEAD(p)
    N_ENTITY_HEALTH = 0x158C3F087DC97878ull,     // GET_ENTITY_HEALTH(p)
    N_ENTITY_MAX_HEALTH = 0x92E8F3C3EA28A89Full, // GET_ENTITY_MAX_HEALTH(p, FALSE)
    N_SET_HEALTH = 0x742054EA53D89812ull,        // SET_ENTITY_HEALTH(p, value, Entity{}, FALSE, FALSE)
    N_GET_STAMINA = 0x76C5574A88A5E358ull,       // _GET_PED_STAMINA(p) -> float
    N_GET_MAX_STAMINA = 0x49EC11AA34BD501Dull,   // _GET_PED_MAX_STAMINA(p) -> float
    N_RESET_STAMINA = 0x38FC39F2C9AEC500ull,     // _RESET_PED_STAMINA(p)
    N_RESTORE_STAMINA = 0x76405DE098A97F2Full,   // _RESTORE_PED_STAMINA(p, amount) (core: 100.f = full)
    N_CHANGE_STAMINA = 0x3F1794613C2B48ABull,    // _CHANGE_PED_STAMINA(p, delta) -> BOOL
    N_SPECIAL_ENABLED = 0xA062B76B21937A68ull,   // IS_SPECIAL_ABILITY_ENABLED(p, 0)
    N_SPECIAL_AMOUNT = 0xCB46515410D66217ull,    // VI_GET_PLAYER_SPECIAL_ABILITY_AMOUNT(p, 0) -> float
    N_SPECIAL_CHARGE = 0x8C63A2329E25363Cull,    // VI_CHARGE_SPECIAL_ABILITY(p, 0, amount, TRUE, FALSE)
    N_SPECIAL_RESET = 0x5C6F8422C801AE63ull,     // VI_RESET_PLAYER_SPECIAL_ABILITY(p, 0)
};

namespace gd {

struct OffEntry {
    uint64_t id;
};
OffEntry g_offs[64];
int g_offCount = 0;

bool off(uint64_t id) {
    for (int i = 0; i < g_offCount; ++i)
        if (g_offs[i].id == id) return true;
    return false;
}

void markOff(uint64_t id, const char* name) {
    for (int i = 0; i < g_offCount; ++i)
        if (g_offs[i].id == id) return;
    if (g_offCount < int(sizeof g_offs / sizeof g_offs[0])) g_offs[g_offCount++].id = id;
    klog(1, "bodyshape: native %s (0x%016llX) faulted: off for this session", name, (unsigned long long)id);
}

template <class R, class... A>
R ncall(uint64_t id, const char* name, A... a) {
    if (off(id)) return R{};
    __try {
        return vh::invoke<R>(id, a...);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        markOff(id, name);
        return R{};
    }
}

template <class... A>
void ncallv(uint64_t id, const char* name, A... a) {
    if (off(id)) return;
    __try {
        vh::invoke<void>(id, a...);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        markOff(id, name);
    }
}

}  // namespace gd

using gd::ncall;
using gd::ncallv;

// ---------------------------------------------------------------------------------------------------------------
// the player ped (shared helper kept for the carried native guard; the Body Shape / Takeover calls are World API)
// ---------------------------------------------------------------------------------------------------------------

bool same(const Entity& a, const Entity& b) { return a.a == b.a && a.b == b.b; }

Entity playerPed() { return ncall<Entity>(N_PLAYER_PED, "PLAYER_PED_ID"); }

bool isPed(const Entity& e) {
    return e.valid() && ncall<bool>(N_EXISTS, "DOES_ENTITY_EXIST", e) && ncall<bool>(N_IS_PED, "IS_ENTITY_A_PED", e);
}

// Alive and a ped: every apply re-checks this right before touching the game, and the locks skip everything
// while it does not hold (loading screen, dead player, respawn).
bool alive(const Entity& e) { return isPed(e) && !ncall<bool>(N_IS_DEAD, "IS_ENTITY_DEAD", e); }

// ---------------------------------------------------------------------------------------------------------------
// settings and state
// ---------------------------------------------------------------------------------------------------------------

constexpr double kWorldSyncEvery = 0.25;
constexpr int kCopyRadiusInit = 15, kCopyRadiusMin = 1, kCopyRadiusMax = 50, kCopyRadiusStep = 1;

// Menu rows (0 = not created).
KeroMenu g_page = 0, g_takeoverPage = 0;
KeroItem g_itTakeoverAuto = 0;
int g_npcCopyRadius = kCopyRadiusInit;
KeroItem g_itCopyRadius = 0;

// ---------------------------------------------------------------------------------------------------------------
// World API 1.7: Body Shape and Remembered Takeover
// ---------------------------------------------------------------------------------------------------------------

// The vendored header must be the World-API fork (ABI 1.7..1.10+) for the new types and table fields to exist
// at compile time (1.7 = Body Shape + Takeover, 1.8 = exact NPC body copy, 1.10 = model-catalog body copy).
// Against the stock 0.14.2 header all gates below are off and the features compile to no-ops that report the
// requirement.
#if defined(KEROSENE_ADDON_ABI_MINOR) && KEROSENE_ADDON_ABI_MINOR >= 7
#define BODYSHAPE_HEADER_WORLDAPI17 1
#endif
// World API 1.8 (exact body copy: body_shape_copy_from_ped / _nearest / _info / _clear and KeroBodyCopyV1).
#if defined(KEROSENE_ADDON_ABI_MINOR) && KEROSENE_ADDON_ABI_MINOR >= 8
#define BODYSHAPE_HEADER_WORLDAPI18 1
#endif
// World API 1.10 (Model Changer ped catalog and body copy from the nearest NPC of a chosen model:
// body_shape_model_count / body_shape_model_info / body_shape_copy_from_model and KeroBodyModelInfoV1).
#if defined(KEROSENE_ADDON_ABI_MINOR) && KEROSENE_ADDON_ABI_MINOR >= 10
#define BODYSHAPE_HEADER_WORLDAPI1_10 1
#endif

struct BodyInfo {
    bool ok = false;
    uint32_t flags = 0;
    uint64_t model = 0;
    char name[64] = "";
    int controls = 0, controlsPresent = 0;
    bool active = false;
    float bodyFat = 0.f, bodyMuscle = 0.f;
};
struct BodyCtlInfo {
    bool ok = false;
    uint32_t group = 0, kind = 0, hasLess = 0;
    bool present = false;
    float value = 0.f, lo = -100.f, hi = 150.f;
    char label[48] = "";
};
struct TakeoverSnapshot {
    bool ok = false;
    uint32_t flags = 0;
    uint64_t model = 0;
    char label[96] = "";
    int pieces = 0;
    bool autoResume = false;
};
// KeroBodyCopyV1 snapshot (World API 1.8 exact body copy of a nearby NPC onto the story character).
struct BodyCopyInfo {
    bool ok = false;
    uint32_t flags = 0;
    uint32_t copied = 0, clamped = 0, skipped = 0;
    uint64_t sourceModel = 0;
    char sourceLabel[64] = "";
};
// Rows created at init: controls reported by body_shape_info(...).controls (capped), or the fallback count
// when the World API is absent. Declared here because queryBodyControl below bounds-checks against both.
constexpr int kBodyControlsCap = 40;
int g_bodyCtlCount = 0;
BodyInfo g_bodyInfo;

bool bodyShapeApi() {
#ifdef BODYSHAPE_HEADER_WORLDAPI17
    return g_api && KEROSENE_API_HAS(g_api, body_shape_info) && KEROSENE_API_HAS(g_api, body_shape_control) &&
           KEROSENE_API_HAS(g_api, body_shape_set) && KEROSENE_API_HAS(g_api, body_shape_reset);
#else
    return false;
#endif
}
bool takeoverApi() {
#ifdef BODYSHAPE_HEADER_WORLDAPI17
    return g_api && KEROSENE_API_HAS(g_api, takeover_info) && KEROSENE_API_HAS(g_api, takeover_remember) &&
           KEROSENE_API_HAS(g_api, takeover_forget) && KEROSENE_API_HAS(g_api, takeover_set_auto) &&
           KEROSENE_API_HAS(g_api, takeover_resume_now);
#else
    return false;
#endif
}

bool bodyCopyApi() {
#ifdef BODYSHAPE_HEADER_WORLDAPI18
    return g_api && KEROSENE_API_HAS(g_api, body_shape_copy_from_ped) &&
           KEROSENE_API_HAS(g_api, body_shape_copy_nearest) && KEROSENE_API_HAS(g_api, body_shape_copy_info) &&
           KEROSENE_API_HAS(g_api, body_shape_copy_clear);
#else
    return false;
#endif
}

bool queryBodyInfo(BodyInfo& out) {
    out = BodyInfo{};
#ifdef BODYSHAPE_HEADER_WORLDAPI17
    if (!bodyShapeApi()) return false;
    KeroBodyShapeInfoV1 i{};
    i.size = sizeof i;
    if (g_api->body_shape_info(g_ctx, &i) != kRcOk) return false;
    out.ok = true;
    out.flags = i.flags;
    out.model = i.model;
    snprintf(out.name, sizeof out.name, "%s", i.model_name);
    out.controls = i.controls;
    out.controlsPresent = i.controls_present;
    out.active = i.active != 0;
    out.bodyFat = i.body_fat;
    out.bodyMuscle = i.body_muscle;
    return true;
#else
    return false;
#endif
}

bool queryBodyControl(int index, BodyCtlInfo& out) {
    out = BodyCtlInfo{};
    // Never ask body_shape_control for an index the core table does not have: the row count was sized from
    // body_shape_info(...).controls at init, and the live info's count is respected while it is known.
    if (index < 0 || index >= kBodyControlsCap || index >= g_bodyCtlCount) return false;
    if (g_bodyInfo.ok && index >= g_bodyInfo.controls) return false;
#ifdef BODYSHAPE_HEADER_WORLDAPI17
    if (!bodyShapeApi() || index < 0) return false;
    KeroBodyControlV1 c{};
    c.size = sizeof c;
    c.index = uint32_t(index);
    if (g_api->body_shape_control(g_ctx, uint32_t(index), &c) != kRcOk) return false;
    out.ok = true;
    out.group = c.group;
    out.kind = c.kind;
    out.hasLess = c.has_less;
    out.present = c.present != 0;
    out.value = c.value;
    out.lo = c.lo;
    out.hi = c.hi;
    snprintf(out.label, sizeof out.label, "%s", c.label);
    return true;
#else
    (void)index;
    return false;
#endif
}

int32_t bodyShapeSetCall(int index, float percent) {
#ifdef BODYSHAPE_HEADER_WORLDAPI17
    if (!bodyShapeApi()) return kRcUnsupported;
    return g_api->body_shape_set(g_ctx, uint32_t(index), percent);
#else
    (void)index;
    (void)percent;
    return kRcUnsupported;
#endif
}
int32_t bodyShapeResetCall(int all) {
#ifdef BODYSHAPE_HEADER_WORLDAPI17
    if (!bodyShapeApi()) return kRcUnsupported;
    return g_api->body_shape_reset(g_ctx, all ? 1 : 0);
#else
    (void)all;
    return kRcUnsupported;
#endif
}

bool queryTakeover(TakeoverSnapshot& out) {
    out = TakeoverSnapshot{};
#ifdef BODYSHAPE_HEADER_WORLDAPI17
    if (!takeoverApi()) return false;
    KeroTakeoverInfoV1 i{};
    i.size = sizeof i;
    if (g_api->takeover_info(g_ctx, &i) != kRcOk) return false;
    out.ok = true;
    out.flags = i.flags;
    out.model = i.model;
    snprintf(out.label, sizeof out.label, "%s", i.model_label);
    out.pieces = i.outfit_pieces;
    out.autoResume = i.auto_resume != 0;
    return true;
#else
    return false;
#endif
}

int32_t takeoverForgetCall() {
#ifdef BODYSHAPE_HEADER_WORLDAPI17
    if (!takeoverApi()) return kRcUnsupported;
    return g_api->takeover_forget(g_ctx);
#else
    return kRcUnsupported;
#endif
}
int32_t takeoverSetAutoCall(int on) {
#ifdef BODYSHAPE_HEADER_WORLDAPI17
    if (!takeoverApi()) return kRcUnsupported;
    return g_api->takeover_set_auto(g_ctx, on ? 1 : 0);
#else
    (void)on;
    return kRcUnsupported;
#endif
}
int32_t takeoverResumeNowCall() {
#ifdef BODYSHAPE_HEADER_WORLDAPI17
    if (!takeoverApi()) return kRcUnsupported;
    return g_api->takeover_resume_now(g_ctx);
#else
    return kRcUnsupported;
#endif
}

// ---- World API 1.8 exact body copy (all gated; stock builds compile to "needs 1.8") ----

bool queryCopyInfo(BodyCopyInfo& out) {
    out = BodyCopyInfo{};
#ifdef BODYSHAPE_HEADER_WORLDAPI18
    if (!bodyCopyApi()) return false;
    KeroBodyCopyV1 c{};
    c.size = sizeof c;
    if (g_api->body_shape_copy_info(g_ctx, &c) != kRcOk) return false;
    out.ok = true;
    out.flags = c.flags;
    out.copied = c.copied;
    out.clamped = c.clamped;
    out.skipped = c.skipped;
    out.sourceModel = c.source_model;
    snprintf(out.sourceLabel, sizeof out.sourceLabel, "%s", c.source_label);
    return true;
#else
    return false;
#endif
}

// On kRcOk fills out from the copy the core just made; on any other code returns it unchanged and out is empty.
int32_t bodyCopyNearestCall(float radius, BodyCopyInfo& out) {
    out = BodyCopyInfo{};
#ifdef BODYSHAPE_HEADER_WORLDAPI18
    if (!bodyCopyApi()) return kRcUnsupported;
    KeroBodyCopyV1 c{};
    c.size = sizeof c;
    const int32_t rc = g_api->body_shape_copy_nearest(g_ctx, radius, &c);
    if (rc != kRcOk) return rc;
    out.ok = true;
    out.flags = c.flags;
    out.copied = c.copied;
    out.clamped = c.clamped;
    out.skipped = c.skipped;
    out.sourceModel = c.source_model;
    snprintf(out.sourceLabel, sizeof out.sourceLabel, "%s", c.source_label);
    return rc;
#else
    (void)radius;
    return kRcUnsupported;
#endif
}

int32_t bodyCopyClearCall() {
#ifdef BODYSHAPE_HEADER_WORLDAPI18
    if (!bodyCopyApi()) return kRcUnsupported;
    return g_api->body_shape_copy_clear(g_ctx);
#else
    return kRcUnsupported;
#endif
}

// ---- Body Shape menu rows and cached state ----

// Core Kerosene's World API 1.7 shape reports its control table size in KeroBodyShapeInfoV1.controls (36 on
// the 0.14.2 fork: Chest 8, Belly & Waist 5, Hips & Butt 7, Legs 4, Arms & Shoulders 8, Back & Neck 4); the
// menu rows are sized from that reported count (capacity kBodyControlsCap) rather than a hard-coded 36.
constexpr int kBodyFallbackControls = 36; // descriptors below; used only when body_shape_info is unavailable
constexpr float kBodyStep = 5.f;
const char* const kBodyGroupName[6] = {"Chest", "Belly & Waist", "Hips & Butt", "Legs", "Arms & Shoulders", "Back & Neck"};
const char* const kBodyGroupDesc[6] = {
    "Chest Fat, Chest Muscle, breast shape and Chest Height for this model.",
    "Belly Fat, Belly Muscle, Belly Roundness and Love Handles for this model.",
    "Hip Fat, Hip Muscle, Hip Width, Hip Height, Butt Fat, Butt Muscle and Butt Size for this model.",
    "Thigh Fat, Thigh Muscle, Calf Fat and Calf Muscle for this model.",
    "Shoulder Fat, Shoulder Muscle, Upper Arm Fat, Upper Arm Muscle, Biceps, Triceps, Forearm Fat and Forearm Muscle.",
    "Back Fat, Back Muscle, Neck Fat and Neck Muscle for this model.",
};
struct BodyCtlDef {
    const char* label;
    int group;
    bool hasLess;
};
// Fallback descriptors (core's labels/groups/ranges) when World API 1.7 is absent; live hosts supply the
// authoritative descriptor through body_shape_control at init.
const BodyCtlDef kBodyCtlDefs[kBodyFallbackControls] = {
    {"Chest Fat", 0, true},       {"Chest Muscle", 0, false}, {"Breast Size", 0, true},
    {"Breast Height", 0, true},   {"Breast Spacing", 0, true}, {"Breast Roundness", 0, true},
    {"Cleavage", 0, true},        {"Chest Height", 0, true},
    {"Belly Fat", 1, true},       {"Belly Muscle", 1, false}, {"Belly Roundness", 1, false},
    {"Love Handles", 1, true},    {"Love Handles Muscle", 1, false},
    {"Hip Fat", 2, true},         {"Hip Muscle", 2, false},   {"Hip Width", 2, false},
    {"Hip Height", 2, true},      {"Butt Fat", 2, true},      {"Butt Muscle", 2, false},
    {"Butt Size", 2, false},
    {"Thigh Fat", 3, true},       {"Thigh Muscle", 3, false}, {"Calf Fat", 3, true},
    {"Calf Muscle", 3, false},
    {"Shoulder Fat", 4, true},    {"Shoulder Muscle", 4, false}, {"Upper Arm Fat", 4, true},
    {"Upper Arm Muscle", 4, false}, {"Biceps", 4, false},     {"Triceps", 4, false},
    {"Forearm Fat", 4, true},     {"Forearm Muscle", 4, false},
    {"Back Fat", 5, true},        {"Back Muscle", 5, false},  {"Neck Fat", 5, true},
    {"Neck Muscle", 5, false},
};

KeroMenu g_bodyGroupPage[6] = {};
KeroItem g_bodyCtlItem[kBodyControlsCap] = {};
float g_bodyCtlValue[kBodyControlsCap] = {};
bool g_bodyCtlOk[kBodyControlsCap] = {};
bool g_bodyCtlPresent[kBodyControlsCap] = {};
bool g_bodyCtlVisible[kBodyControlsCap] = {};
TakeoverSnapshot g_takeover;
bool g_takeoverAutoShown = false;
BodyCopyInfo g_copyInfo;
Throttled g_logCopy;
double g_worldSyncAt = -1e9;
double g_copyInfoAt = -1e9;           // when body_shape_copy_info was last called
double g_bodyActiveAt = -1e9;         // last Body Shape / picker interaction (or last tick with menu open)
void touchBodyUi(double t) { g_bodyActiveAt = t; }

void setToggleIfPossible(KeroItem item, int32_t v) {
    if (item && g_api && KEROSENE_API_HAS(g_api, item_set_toggle)) g_api->item_set_toggle(g_ctx, item, v ? 1 : 0);
}
void setFloatIfPossible(KeroItem item, float v) {
    if (item && g_api && KEROSENE_API_HAS(g_api, item_set_float)) g_api->item_set_float(g_ctx, item, v);
}
void setVisibleIfPossible(KeroItem item, bool visible) {
    if (item && g_api && KEROSENE_API_HAS(g_api, item_set_visible)) g_api->item_set_visible(g_ctx, item, visible ? 1 : 0);
}

void readBodyModel(void*, char* out, uint32_t cap) {
    if (!bodyShapeApi()) snprintf(out, cap, "Needs Kerosene World API 1.7 (Body Shape)");
    else if (!g_bodyInfo.ok) snprintf(out, cap, "unavailable");
    else if (g_bodyInfo.flags & kBsLoading) snprintf(out, cap, "loading...");
    else if (g_bodyInfo.flags & kBsStory) snprintf(out, cap, "Jason / Lucia (story character)");
    else if (!(g_bodyInfo.flags & kBsEligible)) snprintf(out, cap, "%s (not supported)",
                                                         g_bodyInfo.name[0] ? g_bodyInfo.name : "this model");
    else snprintf(out, cap, "%s", g_bodyInfo.name[0] ? g_bodyInfo.name : "this model");
}
void readBodyStatus(void*, char* out, uint32_t cap) {
    if (!bodyShapeApi()) snprintf(out, cap, "Needs Kerosene World API 1.7 (Body Shape)");
    else if (!g_bodyInfo.ok) snprintf(out, cap, "unavailable");
    else if (g_bodyInfo.flags & kBsLoading) snprintf(out, cap, "Loading: no player model yet");
    else if (g_bodyInfo.flags & kBsStory) snprintf(out, cap, "Story character: use Wardrobe > Body Shape for Jason / Lucia");
    else if (!(g_bodyInfo.flags & kBsEligible)) snprintf(out, cap, "Not available for this model");
    else if (g_bodyInfo.flags & kBsApplied) snprintf(out, cap, "Active on this ped");
    else if (g_bodyInfo.flags & kBsProfile) snprintf(out, cap, "Profile saved for this model (not active yet)");
    else snprintf(out, cap, "Eligible: no profile saved yet");
}
void readBodyControls(void*, char* out, uint32_t cap) {
    if (!bodyShapeApi()) snprintf(out, cap, "Needs Kerosene World API 1.7 (Body Shape)");
    else if (!g_bodyInfo.ok) snprintf(out, cap, "unavailable");
    else if (g_bodyInfo.flags & kBsLoading) snprintf(out, cap, "loading...");
    else snprintf(out, cap, "%d of %d present", g_bodyInfo.controlsPresent, g_bodyInfo.controls);
}
void readBodyFat(void*, char* out, uint32_t cap) {
    if (!bodyShapeApi()) snprintf(out, cap, "-");
    else if (!g_bodyInfo.ok || !(g_bodyInfo.flags & kBsProfile)) snprintf(out, cap, "-");
    else snprintf(out, cap, "%+.0f%%", g_bodyInfo.bodyFat);
}
void readBodyMuscle(void*, char* out, uint32_t cap) {
    if (!bodyShapeApi()) snprintf(out, cap, "-");
    else if (!g_bodyInfo.ok || !(g_bodyInfo.flags & kBsProfile)) snprintf(out, cap, "-");
    else snprintf(out, cap, "%+.0f%%", g_bodyInfo.bodyMuscle);
}
void readBodyCopyStatus(void*, char* out, uint32_t cap) {
    if (!bodyCopyApi()) {
        snprintf(out, cap, "Needs Kerosene World API 1.8 (exact body copy)");
        return;
    }
    if (!g_copyInfo.ok) {
        snprintf(out, cap, "unavailable");
        return;
    }
    const uint32_t f = g_copyInfo.flags;
    const char* const who = g_copyInfo.sourceLabel[0] ? g_copyInfo.sourceLabel : "NPC";
    if (!(f & kCopySupported)) snprintf(out, cap, "Exact body copy isn't available on this game build");
    else if (f & kCopyActive) {
        if (f & kCopyReady) snprintf(out, cap, "%s: %u controls from %s", (f & kCopyExact) ? "Exact copy" : "Copied body",
                                     (unsigned)g_copyInfo.copied, who);
        else snprintf(out, cap, "Exact copy stored: %u controls from %s (play Jason / Lucia to apply)",
                      (unsigned)g_copyInfo.copied, who);
    } else if (f & kCopyReady) snprintf(out, cap, "No copied body (story character)");
    else snprintf(out, cap, "Copy to Jason/Lucia only while playing them untransformed");
}
void readTakeoverModel(void*, char* out, uint32_t cap) {
    if (!takeoverApi()) snprintf(out, cap, "Needs Kerosene World API 1.7 (Takeover)");
    else if (!g_takeover.ok) snprintf(out, cap, "unavailable");
    else if (!(g_takeover.flags & kTkRemembered)) snprintf(out, cap, "Nothing remembered");
    else if (g_takeover.label[0]) snprintf(out, cap, "%s", g_takeover.label);
    else snprintf(out, cap, "Model 0x%016llX", (unsigned long long)g_takeover.model);
}
void readTakeoverOutfit(void*, char* out, uint32_t cap) {
    if (!takeoverApi()) snprintf(out, cap, "Needs Kerosene World API 1.7 (Takeover)");
    else if (!g_takeover.ok) snprintf(out, cap, "unavailable");
    else if (!(g_takeover.flags & kTkRemembered)) snprintf(out, cap, "Nothing remembered");
    else if (g_takeover.pieces <= 0) snprintf(out, cap, "Model only (no extra outfit pieces)");
    else snprintf(out, cap, "%d outfit piece%s", g_takeover.pieces, g_takeover.pieces == 1 ? "" : "s");
}
void readTakeoverStatus(void*, char* out, uint32_t cap) {
    if (!takeoverApi()) snprintf(out, cap, "Needs Kerosene World API 1.7 (Takeover)");
    else if (!g_takeover.ok) snprintf(out, cap, "unavailable");
    else if (g_takeover.flags & kTkPlaying) snprintf(out, cap, "Playing the remembered model now");
    else if (g_takeover.flags & kTkTransformed) snprintf(out, cap, "In another model now (Restore Original Character first)");
    else if (g_takeover.flags & kTkRemembered)
        snprintf(out, cap, "Remembered; auto-resume %s", g_takeover.autoResume ? "on" : "off");
    else snprintf(out, cap, "No takeover remembered");
}

void onBodyControlChanged(void* user, float v) {
    touchBodyUi(nowSec());
    const int idx = int(reinterpret_cast<intptr_t>(user));
    if (idx < 0 || idx >= g_bodyCtlCount || idx >= kBodyControlsCap) return;
    if (g_bodyInfo.ok && idx >= g_bodyInfo.controls) return;  // never set a control the core table doesn't report
    if (!bodyShapeApi()) {
        notifyThrottled("Needs Kerosene World API 1.7 (Body Shape)");
        return;
    }
    const int32_t rc = bodyShapeSetCall(idx, v);
    klog(0, "bodyshape: body shape control %d set %.0f%% -> rc=%d", idx, v, rc);
    if (rc == kRcOk) {
        g_bodyCtlValue[idx] = v;
        return;
    }
    BodyCtlInfo ci;
    if (queryBodyControl(idx, ci)) {
        g_bodyCtlValue[idx] = ci.value;
        g_bodyCtlOk[idx] = true;
        setFloatIfPossible(g_bodyCtlItem[idx], ci.value);
    }
    if (rc == kRcUnsupported)
        notifyThrottled("Body Shape isn't available for this model (use Wardrobe > Body Shape for Jason / Lucia)");
    else if (rc == kRcError)
        notifyThrottled("Body Shape isn't ready for the current player ped (ViceHook.log)");
    else
        notifyThrottled("Body Shape value was not accepted (ViceHook.log)");
}

void onResetCurrentModel(void*) {
    touchBodyUi(nowSec());
    if (!bodyShapeApi()) {
        notifyUser("Needs Kerosene World API 1.7 (Body Shape)");
        return;
    }
    const int32_t rc = bodyShapeResetCall(0);
    klog(0, "bodyshape: Body Shape reset current model -> rc=%d", rc);
    if (rc == kRcOk) notifyUser("Body Shape profile cleared for this model");
    else if (rc == kRcUnsupported) notifyUser("Body Shape isn't available for this model (use Wardrobe > Body Shape for Jason / Lucia)");
    else notifyUser("Couldn't reset this model's Body Shape (ViceHook.log)");
    g_worldSyncAt = -1e9;
}
void onResetAllModels(void*) {
    touchBodyUi(nowSec());
    if (!bodyShapeApi()) {
        notifyUser("Needs Kerosene World API 1.7 (Body Shape)");
        return;
    }
    const int32_t rc = bodyShapeResetCall(1);
    klog(0, "bodyshape: Body Shape reset all models -> rc=%d", rc);
    if (rc == kRcOk) notifyUser("All model Body Shape profiles cleared (Wardrobe > Body Shape for Jason / Lucia is untouched)");
    else notifyUser("Couldn't reset the model Body Shape profiles (ViceHook.log)");
    g_worldSyncAt = -1e9;
}

// ---- World API 1.8 exact body copy actions (story character only) ----

const char* copyErrorText(int32_t rc, bool clear) {
    switch (rc) {
    case kRcUnsupported:
        return clear ? "Clear copied body only while playing Jason / Lucia untransformed"
                     : "Copy to Jason / Lucia only while playing them untransformed";
    case kRcError:
        return "No suitable NPC nearby, source has no shared body controls, or Body Shape faulted (ViceHook.log)";
    case kRcBadArg:
        return "NPC Copy Radius must be 1 to 50 m";
    case kRcBadHandle:
        return "The source ped is no longer available";
    case kRcNotActive:
        return "Kerosene World API isn't active right now";
    default:
        return "Couldn't copy body from a nearby NPC (ViceHook.log)";
    }
}

// Failures are notified at most once a second and their log line goes through the throttled log (flushed by
// onTick), so repeated clicks while e.g. playing a transformed model don't flood the corner or ViceHook.log.
void copyFailed(const char* action, int32_t rc, bool clear) {
    const string msg = fmt("%s: %s (rc=%d)", action, copyErrorText(rc, clear), rc);
    notifyThrottled(msg.c_str());
    throttledLog(g_logCopy, nowSec(), fmt("bodyshape: %s -> rc=%d: %s", action, rc, copyErrorText(rc, clear)));
}

void onCopyBodyNearest(void*) {
    touchBodyUi(nowSec());
    if (!bodyCopyApi()) {
        notifyUser("Needs Kerosene World API 1.8 (exact body copy)");
        klog(1, "bodyshape: Copy Body from Nearest NPC needs Kerosene World API 1.8");
        return;
    }
    const int radius = std::min(std::max(g_npcCopyRadius, kCopyRadiusMin), kCopyRadiusMax);
    BodyCopyInfo out;
    const int32_t rc = bodyCopyNearestCall(float(radius), out);
    if (rc == kRcOk) {
        const string msg = fmt("Copied body from %s: %u control%s (%u clamped, %u skipped)",
                               out.sourceLabel[0] ? out.sourceLabel : "nearby NPC", (unsigned)out.copied,
                               out.copied == 1 ? "" : "s", (unsigned)out.clamped, (unsigned)out.skipped);
        notifyUser(msg.c_str());
        klog(0, "bodyshape: %s (radius %d m, source model 0x%016llX)", msg.c_str(), radius,
             (unsigned long long)out.sourceModel);
    } else {
        copyFailed("Copy Body from Nearest NPC", rc, false);
    }
    g_worldSyncAt = -1e9;
    g_copyInfoAt = -1e9;
}

void onCopyBodyClear(void*) {
    touchBodyUi(nowSec());
    if (!bodyCopyApi()) {
        notifyUser("Needs Kerosene World API 1.8 (exact body copy)");
        klog(1, "bodyshape: Clear Copied Body needs Kerosene World API 1.8");
        return;
    }
    const bool had = g_copyInfo.ok && (g_copyInfo.flags & kCopyActive);
    const int32_t rc = bodyCopyClearCall();
    if (rc == kRcOk) {
        notifyUser(had ? "Cleared the copied body; the character's own body returns"
                       : "No copied body to clear (story character)");
        klog(0, "bodyshape: Clear Copied Body -> ok (had copy: %s)", had ? "yes" : "no");
    } else {
        copyFailed("Clear Copied Body", rc, true);
    }
    g_worldSyncAt = -1e9;
    g_copyInfoAt = -1e9;
}

// ---- World API 1.10: Model Changer catalog picker + exact body copy from the nearest NPC of a chosen model ----

constexpr int kModelPageSize = 100;
constexpr int kModelPageMax = 25;  // pages 0..25 cover 2600 catalog entries (the catalog holds about 2540)
// 0.2.3 gating (carried over): no 0.5 s recount. Recounts happen on the first build, on Filter/Page changes, and
// as a stale refresh every kModelCountRefresh seconds only while the Body Shape UI is active (see bodyUiActive).
constexpr double kModelCountRefresh = 30.0;
// Body Shape UI is "active" while Kerosene's menu is open (get_state KEROSENE_STATE_MENU_OPEN, ABI 1.1) and for
// this many seconds after the last Body Shape / picker callback (the API exposes no per-page visibility).
constexpr double kBodyActiveWindow = 15.0;
// Exact NPC Copy info polls body_shape_copy_info at most this often, and only while the Body Shape UI is active.
constexpr double kCopyInfoEvery = 1.0;
constexpr size_t kModelOptionMaxBytes = 95;  // core KEROSENE_MAX_OPTION is 96 including the NUL

struct ModelEntry {
    bool valid = false;
    uint64_t model = 0;
    int32_t state = 0;
    char name[64] = "";
    char label[96] = "";
    char category[64] = "";
};
struct ModelSelection {
    bool valid = false;
    uint64_t model = 0;
    char name[64] = "";
    char label[96] = "";
};

char g_modelFilter[129] = "";  // addon-owned copy of the typed Filter (core KEROSENE_MAX_TEXT is 128)
int g_modelPage = 0;           // session-only Page (0..25)
ModelEntry g_modelPageEntries[kModelPageSize];
int g_modelPageCount = 0;
uint32_t g_modelPageFirst = 0;
uint32_t g_modelTotal = 0;
bool g_modelCountOk = false;
double g_modelCountAt = -1e9;         // when body_shape_model_count was last actually called
char g_modelCountFilter[129] = "";    // Filter text the cached count belongs to
bool g_modelCountForce = false;       // Filter/Page changed: recount even if the cached count looks usable
bool g_pickerDirty = false;
bool g_pickerBuilt = false;
bool g_menuWasOpen = false;           // previous world sync saw the menu open (edge: force recount on open)
// Menu visibility from the host (ABI 1.1 get_state, present in stock 0.14.2 and the World-API fork). The API has
// no per-page "current page" query, so an open menu counts as active Body Shape UI; closed, the 15 s callback
// window in bodyUiActive() covers navigation right after the menu was used.
bool hostMenuOpen() {
    return g_api && KEROSENE_API_HAS(g_api, get_state) &&
           (g_api->get_state(g_ctx) & KEROSENE_STATE_MENU_OPEN) != 0;
}

bool bodyUiActive(double t, bool menuOpen) { return menuOpen || (t - g_bodyActiveAt) < kBodyActiveWindow; }
ModelSelection g_modelSelected;
KeroItem g_itModelFilter = 0, g_itModelPage = 0;

bool modelCopyApi() {
#ifdef BODYSHAPE_HEADER_WORLDAPI1_10
    return g_api && KEROSENE_API_HAS(g_api, body_shape_model_count) &&
           KEROSENE_API_HAS(g_api, body_shape_model_info) &&
           KEROSENE_API_HAS(g_api, body_shape_copy_from_model);
#else
    return false;
#endif
}

bool pickerCanRebuild() { return g_api && KEROSENE_API_HAS(g_api, menu_clear); }

bool modelCountCall(uint32_t& total) {
    total = 0;
#ifdef BODYSHAPE_HEADER_WORLDAPI1_10
    if (!modelCopyApi()) return false;
    uint32_t n = 0;
    if (g_api->body_shape_model_count(g_ctx, g_modelFilter, &n) != kRcOk) return false;
    total = n;
    return true;
#else
    return false;
#endif
}

void fetchModelPage(uint32_t first, uint32_t count) {
    g_modelPageFirst = first;
    g_modelPageCount = 0;
    for (int i = 0; i < kModelPageSize; ++i) g_modelPageEntries[i] = ModelEntry{};
    if (count > uint32_t(kModelPageSize)) count = uint32_t(kModelPageSize);
#ifdef BODYSHAPE_HEADER_WORLDAPI1_10
    if (!modelCopyApi()) return;
    for (uint32_t i = 0; i < count; ++i) {
        KeroBodyModelInfoV1 mi{};
        mi.size = sizeof mi;
        if (g_api->body_shape_model_info(g_ctx, g_modelFilter, int32_t(first + i), &mi) != kRcOk) continue;
        ModelEntry& e = g_modelPageEntries[g_modelPageCount];
        e.valid = true;
        e.model = mi.model;
        e.state = mi.state;
        snprintf(e.name, sizeof e.name, "%s", mi.name);
        snprintf(e.label, sizeof e.label, "%s", mi.label);
        snprintf(e.category, sizeof e.category, "%s", mi.category);
        ++g_modelPageCount;
    }
#else
    (void)first;
    (void)count;
#endif
}

// On kRcOk fills out from the copy the core just made; on any other code returns it unchanged and out is empty.
int32_t bodyCopyFromModelCall(uint64_t model, float radius, BodyCopyInfo& out) {
    out = BodyCopyInfo{};
#ifdef BODYSHAPE_HEADER_WORLDAPI1_10
    if (!modelCopyApi()) return kRcUnsupported;
    KeroBodyCopyV1 c{};
    c.size = sizeof c;
    const int32_t rc = g_api->body_shape_copy_from_model(g_ctx, model, radius, &c);
    if (rc != kRcOk) return rc;
    out.ok = true;
    out.flags = c.flags;
    out.copied = c.copied;
    out.clamped = c.clamped;
    out.skipped = c.skipped;
    out.sourceModel = c.source_model;
    snprintf(out.sourceLabel, sizeof out.sourceLabel, "%s", c.source_label);
    return rc;
#else
    (void)model;
    (void)radius;
    return kRcUnsupported;
#endif
}

string utf8Clip(const string& s, size_t maxBytes) {
    if (s.size() <= maxBytes) return s;
    size_t cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0u) == 0x80u) --cut;
    return s.substr(0, cut);
}

string modelOptionText(const ModelEntry& e) {
    const char* label = e.label[0] ? e.label : (e.name[0] ? e.name : "Model");
    string s = label;
    if (e.name[0]) {
        s += "  \xC2\xB7  ";  // "  -  " (UTF-8 middle dot)
        s += e.name;
    }
    return utf8Clip(s, kModelOptionMaxBytes);
}

void rebuildPickerPage();

// g_modelCountForce: recount the catalog even if the cached {filter, count} would do (Filter/Page changed).
void requestPickerRebuild(bool recount) {
    if (recount) g_modelCountForce = true;
    if (modelCopyApi() && pickerCanRebuild()) g_pickerDirty = true;
}

void readModelCount(void*, char* out, uint32_t cap) {
    if (!modelCopyApi()) snprintf(out, cap, "Needs Kerosene World API 1.10 (copy from model)");
    else if (!g_modelCountOk) snprintf(out, cap, "unavailable");
    else snprintf(out, cap, "%u models", (unsigned)g_modelTotal);
}
void readModelsOnPage(void*, char* out, uint32_t cap) {
    if (!modelCopyApi()) snprintf(out, cap, "Needs Kerosene World API 1.10 (copy from model)");
    else if (!g_modelCountOk) snprintf(out, cap, "unavailable");
    else if (g_modelPageCount <= 0) snprintf(out, cap, "No models match the filter");
    else
        snprintf(out, cap, "%u-%u of %u (page %d)", (unsigned)(g_modelPageFirst + 1),
                 (unsigned)(g_modelPageFirst + uint32_t(g_modelPageCount)), (unsigned)g_modelTotal, g_modelPage);
}
void readModelSelected(void*, char* out, uint32_t cap) {
    if (!modelCopyApi()) {
        snprintf(out, cap, "Needs Kerosene World API 1.10 (copy from model)");
        return;
    }
    if (!g_modelSelected.valid) {
        snprintf(out, cap, "Nothing selected");
        return;
    }
    const char* label = g_modelSelected.label[0] ? g_modelSelected.label
                                                 : (g_modelSelected.name[0] ? g_modelSelected.name : "Model");
    if (g_modelSelected.name[0] && std::strcmp(label, g_modelSelected.name) != 0)
        snprintf(out, cap, "%s  \xC2\xB7  %s  \xC2\xB7  0x%016llX", label, g_modelSelected.name,
                 (unsigned long long)g_modelSelected.model);
    else snprintf(out, cap, "%s  \xC2\xB7  0x%016llX", label, (unsigned long long)g_modelSelected.model);
}

void onModelFilterChanged(void*, const char* value) {
    // The Filter callback only updates the addon-owned buffer; nothing is applied and the catalog is rebuilt on
    // the next tick (never inside the callback, so a startup-restore callback cannot invalidate rows mid-pass).
    touchBodyUi(nowSec());
    if (std::strcmp(g_modelFilter, value ? value : "") == 0) return;  // no change: no recount, no rebuild
    snprintf(g_modelFilter, sizeof g_modelFilter, "%s", value ? value : "");
    g_modelPage = 0;  // a new filter always starts on the first page
    requestPickerRebuild(true);
}

void onModelPageChanged(int32_t v) {
    const int pg = std::min(std::max(int(v), 0), kModelPageMax);
    if (pg == g_modelPage) return;
    touchBodyUi(nowSec());
    g_modelPage = pg;
    requestPickerRebuild(true);
}

void onModelSelected(void*, int32_t v) {
    touchBodyUi(nowSec());
    if (v < 0 || v >= g_modelPageCount) return;
    const ModelEntry& e = g_modelPageEntries[v];
    if (!e.valid || e.model == 0) return;
    g_modelSelected.valid = true;
    g_modelSelected.model = e.model;
    snprintf(g_modelSelected.name, sizeof g_modelSelected.name, "%s", e.name);
    snprintf(g_modelSelected.label, sizeof g_modelSelected.label, "%s", e.label);
    const char* label = e.label[0] ? e.label : (e.name[0] ? e.name : "model");
    klog(0, "bodyshape: Copy Body from Model: selected %s (0x%016llX)", label, (unsigned long long)e.model);
}

void onClearModelSelection(void*) {
    touchBodyUi(nowSec());
    const bool had = g_modelSelected.valid;
    g_modelSelected = ModelSelection{};
    if (had) klog(0, "bodyshape: Copy Body from Model: selection cleared");
    // Rebuild the list row so it no longer displays the old choice (selection is session-only). The count itself
    // did not change, so the cached catalog count is reused.
    if (had) requestPickerRebuild(false);
}

const char* copyModelErrorText(int32_t rc) {
    switch (rc) {
    case kRcUnsupported:
        return "Copy to Jason / Lucia only while playing them untransformed on a supported game build with a ped model";
    case kRcError:
        return "No live NPC of that model within the NPC Copy Radius (or it has no shared body controls); Body Shape "
               "may be busy or faulted (ViceHook.log)";
    case kRcBadArg:
        return "NPC Copy Radius must be 1 to 50 m and a model must be selected";
    case kRcBadHandle:
        return "The selected model is no longer available";
    case kRcNotActive:
        return "Kerosene World API isn't active right now";
    default:
        return "Couldn't copy body from the chosen model (ViceHook.log)";
    }
}

// UI fiber, quick: body_shape_copy_from_model uses no waits and spawns no hidden ped. Failures notify at most
// once a second and log through the throttled copy log (flushed by onTick), like Copy Body from Nearest NPC.
void onCopyBodyFromModel(void*) {
    touchBodyUi(nowSec());
    if (!modelCopyApi()) {
        notifyUser("Needs Kerosene World API 1.10 (copy from model)");
        klog(1, "bodyshape: Copy Body from Model needs Kerosene World API 1.10");
        return;
    }
    if (!g_modelSelected.valid || g_modelSelected.model == 0) {
        notifyUser("Choose a model first");
        klog(1, "bodyshape: Copy Body from Model: choose a model first");
        return;
    }
    const int radius = std::min(std::max(g_npcCopyRadius, kCopyRadiusMin), kCopyRadiusMax);
    BodyCopyInfo out;
    const int32_t rc = bodyCopyFromModelCall(g_modelSelected.model, float(radius), out);
    if (rc == kRcOk) {
        const char* who = out.sourceLabel[0]
                              ? out.sourceLabel
                              : (g_modelSelected.label[0] ? g_modelSelected.label
                                                           : (g_modelSelected.name[0] ? g_modelSelected.name : "chosen model"));
        const string msg = fmt("Copied body from %s: %u control%s (%u clamped, %u skipped)", who, (unsigned)out.copied,
                               out.copied == 1 ? "" : "s", (unsigned)out.clamped, (unsigned)out.skipped);
        notifyUser(msg.c_str());
        klog(0, "bodyshape: %s (radius %d m, chosen model 0x%016llX, source model 0x%016llX)", msg.c_str(), radius,
             (unsigned long long)g_modelSelected.model, (unsigned long long)out.sourceModel);
    } else {
        const string msg = fmt("Copy Body from Model: %s (rc=%d)", copyModelErrorText(rc), rc);
        notifyThrottled(msg.c_str());
        throttledLog(g_logCopy, nowSec(),
                     fmt("bodyshape: Copy Body from Model -> rc=%d: %s (chosen model 0x%016llX, radius %d m)", rc,
                         copyModelErrorText(rc), (unsigned long long)g_modelSelected.model, radius));
    }
    g_worldSyncAt = -1e9;
    g_copyInfoAt = -1e9;
}

// Recreates the picker page: clamp Page, fetch up to 100 model entries, menu_clear and re-add every row. The
// catalog count comes from body_shape_model_count only on the first build, when g_modelCountForce is set (Filter /
// Page changed) or when the cached count is for another Filter; otherwise the cached {filter, count} is reused.
// Called from buildMenu once and from the tick when a callback marked the page dirty or the count rolled over to
// a different value; never from a row callback. Optional row kinds are gated with KEROSENE_API_HAS.
void rebuildPickerPage() {
    if (!g_modelPage) return;
    void* c = g_ctx;
    const bool header = KEROSENE_API_HAS(g_api, add_header);
    const bool save = KEROSENE_API_HAS(g_api, item_set_saved);
    const bool addAction = KEROSENE_API_HAS(g_api, add_action);
    const bool canRebuild = pickerCanRebuild();
    if (!canRebuild && g_pickerBuilt) return;  // no menu_clear: keep the static first page built at init

    uint32_t total = 0;
    const bool haveCache = g_modelCountOk && std::strcmp(g_modelCountFilter, g_modelFilter) == 0;
    bool ok = false;
    if (modelCopyApi()) {
        if (haveCache && !g_modelCountForce) {
            ok = true;
            total = g_modelTotal;
        } else {
            ok = modelCountCall(total);
            g_modelCountAt = nowSec();
            // Remember the Filter the count attempt belongs to even on failure, so syncModelCatalog does not
            // retry a failing count every world sync (it backs off kModelCountRefresh instead).
            snprintf(g_modelCountFilter, sizeof g_modelCountFilter, "%s", g_modelFilter);
            if (ok) g_modelTotal = total;
        }
    }
    g_modelCountForce = false;
    g_modelCountOk = ok;
    if (!ok) g_modelTotal = 0;
    if (ok) {
        int last = total > 0 ? int((total - 1) / uint32_t(kModelPageSize)) : 0;
        if (last > kModelPageMax) last = kModelPageMax;
        if (g_modelPage > last) g_modelPage = last;
        if (g_modelPage < 0) g_modelPage = 0;
        const uint32_t first = std::min(uint32_t(g_modelPage) * uint32_t(kModelPageSize), total);
        const uint32_t remaining = total - first;
        fetchModelPage(first, std::min<uint32_t>(uint32_t(kModelPageSize), remaining));
    } else {
        g_modelPage = 0;
        fetchModelPage(0, 0);
    }

    if (canRebuild && g_pickerBuilt) g_api->menu_clear(c, g_modelPage);
    g_itModelFilter = 0;
    g_itModelPage = 0;

    if (header) g_api->add_header(c, g_modelPage, "Copy Body from Model");

    g_api->add_info(c, g_modelPage, "Models",
                    "How many models in Kerosene's Model Changer ped catalog (peds.txt, its built-in list and addon "
                    "ped lines) match the Filter. Recounted when the Filter or Page changes and at most every 30 s "
                    "while this picker is in use (menu open or recently interacted with). Needs Kerosene World API "
                    "1.10.",
                    readModelCount, nullptr);

    if (canRebuild && KEROSENE_API_HAS(g_api, add_text_input)) {
        g_itModelFilter = g_api->add_text_input(
            c, g_modelPage, "Filter",
            "Type part of a model's name, label or category to narrow the list (case-insensitive); leave empty to "
            "show every model. Changing it resets Page to 0. Saved with the addon's values. Needs Kerosene World API "
            "1.10.",
            "Filter models", g_modelFilter, onModelFilterChanged, nullptr);
        if (g_itModelFilter && KEROSENE_API_HAS(g_api, item_set_text))
            g_api->item_set_text(c, g_itModelFilter, g_modelFilter);  // show the addon-owned buffer, no callback
        if (save && g_itModelFilter) g_api->item_set_saved(c, g_itModelFilter, 1);
    }
    if (canRebuild) {
        g_itModelPage = g_api->add_int(c, g_modelPage, "Page",
                                       "Catalog page to show (0 to 25). Each page lists up to 100 matching models; "
                                       "changing Filter resets it to 0. Session only, not saved. Needs Kerosene World "
                                       "API 1.10.",
                                       g_modelPage, 0, kModelPageMax, 1, "%d",
                                       [](void*, int32_t v) { onModelPageChanged(v); }, nullptr);
    }
    g_api->add_info(c, g_modelPage, "Models on page",
                    "Which matching models this page lists (up to 100 per page) and of how many matches.",
                    readModelsOnPage, nullptr);

    if (g_modelPageCount > 0 && KEROSENE_API_HAS(g_api, add_list)) {
        string opts[kModelPageSize];
        const char* ptrs[kModelPageSize] = {};
        int initial = 0;
        for (int i = 0; i < g_modelPageCount; ++i) {
            opts[i] = modelOptionText(g_modelPageEntries[i]);
            ptrs[i] = opts[i].c_str();
            if (g_modelSelected.valid && g_modelPageEntries[i].model == g_modelSelected.model) initial = i;
        }
        g_api->add_list(c, g_modelPage, "Model List",
                        "Pick a model from Kerosene's Model Changer ped catalog: <display label>  \xC2\xB7  <internal "
                        "name>. Selecting an option only remembers the model; use Copy Body from Model below to copy "
                        "its body from the nearest live NPC of that model. Needs Kerosene World API 1.10.",
                        ptrs, uint32_t(g_modelPageCount), initial, onModelSelected, nullptr);
    }

    g_api->add_info(c, g_modelPage, "Selected Model",
                    "The model remembered from the Model List: display label, internal name and model key. Copy "
                    "Body from Model copies the body of the nearest live NPC of this model.",
                    readModelSelected, nullptr);

    if (addAction) {
        g_api->add_action(c, g_modelPage, "Copy Body from Model",
                          "Copy the exact absolute body shape of the nearest live human NPC of the Selected Model "
                          "within the NPC Copy Radius (set on the Body Shape & Takeover page, 1 to 50 m) onto the "
                          "story character (Jason / Lucia, only while playing them untransformed). Only NPCs already "
                          "standing nearby are used (no spawn, not you, the other story character or a bodyguard); "
                          "fails if no live NPC of that model is within the radius. Success shows \"Copied body from "
                          "<label>: N controls (M clamped, K skipped)\". Needs Kerosene World API 1.10.",
                          onCopyBodyFromModel, nullptr);
        g_api->add_action(c, g_modelPage, "Clear Selection",
                          "Forget the model picked in the Model List. Session only.", onClearModelSelection, nullptr);
    }

    g_pickerBuilt = true;
    g_pickerDirty = false;
}

// Runs from syncWorld. Rebuilds when a callback asked for it (Filter / Page / Clear Selection), otherwise calls
// body_shape_model_count only while the Body Shape UI is active and the cached count is at least kModelCountRefresh
// seconds old (the catalog is read live; model checks can add or drop entries), and rebuilds only when the count
// actually changed. A filter the cache does not cover (e.g. host without menu_clear) forces a recount.
void syncModelCatalog(double t, bool active) {
    if (!modelCopyApi()) return;
    if (g_pickerDirty) {
        if (pickerCanRebuild()) rebuildPickerPage();
        else { g_pickerDirty = false; g_modelCountForce = false; }
        return;
    }
    // A Filter the cache does not cover (e.g. a host driven without the callbacks) also forces a recount.
    const bool filterChanged = std::strcmp(g_modelFilter, g_modelCountFilter) != 0;
    if (filterChanged) g_modelCountForce = true;
    if (filterChanged && pickerCanRebuild()) {
        rebuildPickerPage();
        return;
    }
    if (!active) return;
    // First build (if buildMenu could not do it), a failed/uncached count, or the 30 s stale refresh: never more
    // often than kModelCountRefresh for retries, and only while the Body Shape UI is active.
    if (t - g_modelCountAt < kModelCountRefresh) return;
    uint32_t n = 0;
    if (modelCountCall(n)) {
        g_modelCountAt = t;
        const bool changed = !g_modelCountOk || n != g_modelTotal || filterChanged;
        g_modelCountOk = true;
        g_modelTotal = n;
        snprintf(g_modelCountFilter, sizeof g_modelCountFilter, "%s", g_modelFilter);
        if (changed && pickerCanRebuild()) rebuildPickerPage();  // reuses the fresh cached count
    } else {
        g_modelCountAt = t;  // back off a full kModelCountRefresh before retrying a failing count
        g_modelCountOk = false;
        snprintf(g_modelCountFilter, sizeof g_modelCountFilter, "%s", g_modelFilter);
    }
}

// ---- Remembered Takeover actions (worker job for Remember) ----

constexpr int32_t kTakeoverJobNone = INT32_MIN;
std::atomic<int32_t> g_takeoverJobResult{kTakeoverJobNone};
std::atomic<bool> g_takeoverJobRunning{false};

// Worker fiber (Kerosene post_job): takeover_remember is worker-only and may take seconds learning looks.
void takeoverRememberJob(void*) {
    int32_t rc = kRcError;
#ifdef BODYSHAPE_HEADER_WORLDAPI17
    const KeroseneApiV1* api = g_api;
    void* ctx = g_ctx;
    if (api && ctx && KEROSENE_API_HAS(api, takeover_remember)) rc = api->takeover_remember(ctx);
#endif
    g_takeoverJobResult.store(rc);
    g_takeoverJobRunning.store(false);
}

void pollTakeoverJob() {
    const int32_t rc = g_takeoverJobResult.exchange(kTakeoverJobNone);
    if (rc == kTakeoverJobNone) return;
    klog(rc == kRcOk ? 0 : 1, "bodyshape: Remember This Model Takeover finished: rc=%d", rc);
    if (rc == kRcOk) {
        // Core notified "Remembered ..."; refresh the status rows right away.
        g_worldSyncAt = -1e9;
    } else if (rc != kRcError && rc != kRcUnsupported && rc != kRcBadArg) {
        // Core reports the usual refusals itself; cover the rare codes (e.g. not active, job misuse).
        notifyUser("Couldn't remember this model takeover (ViceHook.log)");
    }
}

void onRememberTakeover(void*) {
    if (!takeoverApi()) {
        notifyUser("Needs Kerosene World API 1.7 (Takeover)");
        return;
    }
    if (!KEROSENE_API_HAS(g_api, post_job)) {
        notifyUser("Needs Kerosene World API 1.7 (Takeover)");
        return;
    }
    if (g_takeoverJobRunning.exchange(true)) {
        notifyUser("Takeover capture is already running");
        return;
    }
    const int32_t pr = g_api->post_job(g_ctx, "takeover remember", takeoverRememberJob, nullptr);
    if (pr != kRcOk) {
        g_takeoverJobRunning.store(false);
        klog(1, "bodyshape: post_job takeover remember -> rc=%d", pr);
        notifyUser(pr == 4 ? "Couldn't start takeover capture: job queue is full, try again"
                           : "Couldn't start takeover capture (ViceHook.log)");
        return;
    }
    klog(0, "bodyshape: Remember This Model Takeover queued");
}

void onForgetTakeover(void*) {
    if (!takeoverApi()) {
        notifyUser("Needs Kerosene World API 1.7 (Takeover)");
        return;
    }
    const bool had = g_takeover.ok && (g_takeover.flags & kTkRemembered) != 0;
    const int32_t rc = takeoverForgetCall();
    klog(0, "bodyshape: takeover forget -> rc=%d", rc);
    if (rc == kRcOk) {
        if (!had) notifyUser("No remembered takeover was stored");
        // Core notified the forgotten label when there was one.
    } else {
        notifyUser("Couldn't forget the remembered takeover (ViceHook.log)");
    }
    g_worldSyncAt = -1e9;
}

void onResumeTakeoverNow(void*) {
    if (!takeoverApi()) {
        notifyUser("Needs Kerosene World API 1.7 (Takeover)");
        return;
    }
    const bool remembered = g_takeover.ok && (g_takeover.flags & kTkRemembered) != 0;
    const int32_t rc = takeoverResumeNowCall();
    klog(rc == kRcOk ? 0 : 1, "bodyshape: takeover resume now -> rc=%d", rc);
    if (rc != kRcOk && remembered) {
        // Core already explained "no character remembered"/"not a model ped"; cover the rest (e.g. queue full).
        notifyUser("Couldn't resume the remembered takeover (ViceHook.log)");
    }
    g_worldSyncAt = -1e9;
}

void onTakeoverAutoChanged(int32_t on) {
    const bool v = on != 0;
    if (!takeoverApi()) {
        notifyUser("Needs Kerosene World API 1.7 (Takeover)");
        setToggleIfPossible(g_itTakeoverAuto, g_takeoverAutoShown ? 1 : 0);
        return;
    }
    const int32_t rc = takeoverSetAutoCall(v ? 1 : 0);
    klog(rc == kRcOk ? 0 : 1, "bodyshape: takeover auto-resume %s -> rc=%d", v ? "on" : "off", rc);
    if (rc == kRcOk) {
        g_takeoverAutoShown = v;
        if (g_takeover.ok) {
            if (v) g_takeover.flags |= kTkAuto;
            else g_takeover.flags &= ~kTkAuto;
            g_takeover.autoResume = v;
        }
    } else {
        notifyUser("Couldn't save the Auto-resume Takeover setting (ViceHook.log)");
        setToggleIfPossible(g_itTakeoverAuto, g_takeoverAutoShown ? 1 : 0);
    }
}

// ---- throttled sync (0.25 s): status, slider values, visibility, core-owned Auto toggle ----
// syncBodyShape (body_shape_info + body_shape_control per slider + item_set_float/item_set_visible) only runs while
// the Body Shape UI is active (syncWorld). Inactive, those native and item calls are skipped entirely.

void syncBodyShape() {
    BodyInfo bi;
    const bool ok = queryBodyInfo(bi);
    g_bodyInfo = ok ? bi : BodyInfo{};
    const bool eligible = ok && (bi.flags & kBsEligible) != 0;
    for (int i = 0; i < g_bodyCtlCount; ++i) {
        KeroItem item = g_bodyCtlItem[i];
        if (!item) continue;
        BodyCtlInfo ci;
        const bool have = ok && i < bi.controls && queryBodyControl(i, ci);
        const bool present = have && ci.present;
        g_bodyCtlPresent[i] = present;
        const bool shown = eligible && present;
        if (shown) {
            if (!g_bodyCtlOk[i] || ci.value != g_bodyCtlValue[i]) {
                g_bodyCtlValue[i] = ci.value;
                g_bodyCtlOk[i] = true;
                setFloatIfPossible(item, ci.value); // does not fire the callback
            }
        } else {
            g_bodyCtlOk[i] = false;
        }
        if (shown != g_bodyCtlVisible[i]) {
            g_bodyCtlVisible[i] = shown;
            setVisibleIfPossible(item, shown);
        }
    }
}

void syncTakeover() {
    TakeoverSnapshot tk;
    const bool ok = queryTakeover(tk);
    g_takeover = ok ? tk : TakeoverSnapshot{};
    const bool on = ok && tk.autoResume;
    if (on != g_takeoverAutoShown) {
        g_takeoverAutoShown = on;
        setToggleIfPossible(g_itTakeoverAuto, on ? 1 : 0); // core owns persistence; not item_set_saved
    }
}

// Throttled to at most once per kCopyInfoEvery (1 s) and only while the Body Shape UI is active; the copy actions
// reset g_copyInfoAt so their result shows on the next sync.
void syncBodyCopy() {
    BodyCopyInfo ci;
    const bool ok = queryCopyInfo(ci);
    g_copyInfo = ok ? ci : BodyCopyInfo{};
}

void syncWorld(double t) {
    pollTakeoverJob();
    if (t - g_worldSyncAt < kWorldSyncEvery) return;
    g_worldSyncAt = t;
    // Body Shape UI activity: menu open (host get_state) or within kBodyActiveWindow of the last Body Shape /
    // picker callback. Opening the menu forces a fresh catalog count + body sync on the next active pass instead
    // of waiting out the stale window; while inactive, none of the Body Shape world calls run at all.
    const bool menuOpen = hostMenuOpen();
    if (menuOpen) {
        if (!g_menuWasOpen) g_modelCountAt = -1e9;
        g_bodyActiveAt = t;
    }
    g_menuWasOpen = menuOpen;
    const bool active = bodyUiActive(t, menuOpen);
    if (active) syncBodyShape();
    syncTakeover();
    if (active && t - g_copyInfoAt >= kCopyInfoEvery) {
        g_copyInfoAt = t;
        syncBodyCopy();
    }
    syncModelCatalog(t, active);
}

// ---------------------------------------------------------------------------------------------------------------
// menu
// ---------------------------------------------------------------------------------------------------------------

void buildMenu() {
    void* c = g_ctx;
    const bool header = KEROSENE_API_HAS(g_api, add_header);
    const bool save = KEROSENE_API_HAS(g_api, item_set_saved);
    const bool addLink = KEROSENE_API_HAS(g_api, add_link);
    const bool addAction = KEROSENE_API_HAS(g_api, add_action);

    g_page = g_api->menu_create(c, "Body Shape & Takeover");
    if (!g_page) return;
    // The group pages and the catalog picker are created up front so the root page can link to them.
    if (header) {
        for (int g = 0; g < 6; ++g) g_bodyGroupPage[g] = g_api->menu_create(c, kBodyGroupName[g]);
        g_modelPage = g_api->menu_create(c, "Copy Body from Model");
    }

    if (header) g_api->add_header(c, g_page, "Body Shape & Takeover: non-story model Body Shape, exact NPC body copy, catalog copy and Remembered Takeover");
    g_api->add_info(c, g_page, "Current Model",
                    "The model Body Shape works on: the non-story human ped model you became with Model Changer > Become "
                    "Them. Jason / Lucia use the built-in Wardrobe > Body Shape instead. Needs Kerosene World API 1.7.",
                    readBodyModel, nullptr);
    g_api->add_info(c, g_page, "Body Shape Status",
                    "Whether Body Shape is available for the current model and whether a saved profile is applied.",
                    readBodyStatus, nullptr);
    g_api->add_info(c, g_page, "Controls Present", "Body controls this model actually has.", readBodyControls, nullptr);
    g_api->add_info(c, g_page, "Body Fat",
                    "Average of the fat controls in this model's saved Body Shape profile (percent).", readBodyFat, nullptr);
    g_api->add_info(c, g_page, "Body Muscle",
                    "Average of the muscle controls in this model's saved Body Shape profile (percent).", readBodyMuscle, nullptr);

    // ---- Exact NPC Copy (World API 1.8) ----
    if (header) g_api->add_header(c, g_page, "Exact NPC Copy");
    g_api->add_info(c, g_page, "Exact NPC Copy",
                    "Exact body copy onto the story character (Jason / Lucia) copied from another living human ped: "
                    "whether a copy is stored, how many controls it holds and its source. Shown only while playing "
                    "Jason or Lucia untransformed. Needs Kerosene World API 1.8.",
                    readBodyCopyStatus, nullptr);
    g_itCopyRadius = g_api->add_int(c, g_page, "NPC Copy Radius",
                                    "How far around the player, in metres, Copy Body from Nearest NPC and Copy "
                                    "Body from Model look for a living human ped (1 to 50 m, default 15 m). Saved "
                                    "with the addon's values.",
                                    g_npcCopyRadius, kCopyRadiusMin, kCopyRadiusMax, kCopyRadiusStep, "%d m",
                                    [](void*, int32_t v) {
                                        g_npcCopyRadius = std::min(std::max(int(v), kCopyRadiusMin), kCopyRadiusMax);
                                    },
                                    nullptr);
    if (save && g_itCopyRadius) g_api->item_set_saved(c, g_itCopyRadius, 1);
    if (addAction) {
        g_api->add_action(c, g_page, "Copy Body from Nearest NPC",
                          "Copy the exact absolute body shape of the nearest living human ped within the NPC Copy "
                          "Radius onto the story character (Jason / Lucia). Only works while actually playing Jason or "
                          "Lucia untransformed (not in another model); the source ped cannot be you, the other story "
                          "character or a bodyguard. The character's Wardrobe > Body Shape sliders are replaced on the "
                          "controls the source has; controls it lacks are skipped. Reset Body, Reset Everything, a "
                          "slider move, Random Body or switching characters clears the copy. Needs Kerosene World API "
                          "1.8.",
                          onCopyBodyNearest, nullptr);
        g_api->add_action(c, g_page, "Clear Copied Body",
                          "Drop the body copied onto the story character (Jason / Lucia) so the character's own body "
                          "returns. Only available while playing Jason or Lucia untransformed. Needs Kerosene World "
                          "API 1.8.",
                          onCopyBodyClear, nullptr);
    }

    // ---- Reset actions (World API 1.7) ----
    if (addAction) {
        g_api->add_action(c, g_page, "Reset Current Model",
                          "Clear this model's saved Body Shape profile so the ped's own body comes back. Needs Kerosene World "
                          "API 1.7 and a supported non-story model.",
                          onResetCurrentModel, nullptr);
        g_api->add_action(c, g_page, "Reset All Models",
                          "Clear every model's saved Body Shape profile (bodyshape.ini). Jason / Lucia's Wardrobe > Body "
                          "Shape is not touched. Needs Kerosene World API 1.7.",
                          onResetAllModels, nullptr);
    }

    // ---- Copy from Model (World API 1.10 catalog picker) ----
    if (addLink && g_modelPage) {
        if (header) g_api->add_header(c, g_page, "Copy from Model");
        g_api->add_link(c, g_page, "Choose a Model",
                        "Pick a model from Kerosene's Model Changer ped catalog (filter by name, label or "
                        "category; 100 models per page) and copy the exact body of the nearest live NPC of that "
                        "model within the NPC Copy Radius onto the story character (Jason / Lucia). Needs "
                        "Kerosene World API 1.10.",
                        g_modelPage);
    }

    // ---- Body Shape group page links ----
    if (addLink) {
        for (int g = 0; g < 6; ++g)
            if (g_bodyGroupPage[g])
                g_api->add_link(c, g_page, kBodyGroupName[g], kBodyGroupDesc[g], g_bodyGroupPage[g]);
    }

    // ---- Remembered Takeover section (World API 1.7) ----
    if (header) g_api->add_header(c, g_page, "Remembered Takeover");
    g_api->add_info(c, g_page, "Remembered Model",
                    "The model saved with Remember This Model Takeover. Needs Kerosene World API 1.7.",
                    readTakeoverModel, nullptr);
    g_api->add_info(c, g_page, "Remembered Outfit", "How many exact outfit pieces are remembered with the model.",
                    readTakeoverOutfit, nullptr);
    g_api->add_info(c, g_page, "Takeover Status",
                    "Whether the remembered model is playing, whether you are in another model right now, and whether "
                    "auto-resume is on.",
                    readTakeoverStatus, nullptr);
    g_itTakeoverAuto = g_api->add_toggle(c, g_page, "Auto-resume Takeover on Load",
                                         "On: after a save loads and the character is controllable for about 4 seconds, "
                                         "Kerosene brings the remembered model and outfit back once (not in a mission, on the "
                                         "phone, during a fade or another job). Saved by Kerosene in takeover.ini; it applies "
                                         "from the next load - use Resume Takeover Now to switch at once. Model Changer > "
                                         "Restore Original Character clears the remembered takeover. Needs Kerosene World "
                                         "API 1.7.",
                                         0, [](void*, int32_t v) { onTakeoverAutoChanged(v); }, nullptr);
    // Not item_set_saved: core Kerosene persists the Auto flag in takeover.ini and takeover_info reports it.
    if (addAction) {
        g_api->add_action(c, g_page, "Remember This Model Takeover",
                          "Capture the non-story human model you are in now (Model Changer > Become Them) and its exact "
                          "outfit, saving them in Kerosene's takeover.ini. Capturing can take a few seconds while the game "
                          "learns the model's looks; Kerosene shows progress and the result in the corner and ViceHook.log. "
                          "Needs Kerosene World API 1.7.",
                          onRememberTakeover, nullptr);
        g_api->add_action(c, g_page, "Forget Remembered Takeover",
                          "Clear the remembered model and outfit. The Auto-resume Takeover on Load setting stays as set. "
                          "Needs Kerosene World API 1.7.",
                          onForgetTakeover, nullptr);
        g_api->add_action(c, g_page, "Resume Takeover Now",
                          "Switch to the remembered model and outfit right away instead of waiting for the next load. "
                          "Restore Original Character first if you are in another model now. Needs Kerosene World API 1.7.",
                          onResumeTakeoverNow, nullptr);
    }

    // ---- Body Shape group pages: controls sized from body_shape_info(...).controls (capped), allocated once ----
    for (int g = 0; g < 6; ++g) {
        if (!g_bodyGroupPage[g]) continue;
        if (header) g_api->add_header(c, g_bodyGroupPage[g], kBodyGroupName[g]);
        g_api->add_info(c, g_bodyGroupPage[g], "Body Shape Status",
                        "Available only for the right non-story model; rows appear only for controls this model has. Jason / "
                        "Lucia use Wardrobe > Body Shape instead.",
                        readBodyStatus, nullptr);
    }
    {
        // Create only the rows the host reports (KeroBodyShapeInfoV1.controls, at most kBodyControlsCap); when the
        // World API is absent or info fails, the fallback descriptors still create hidden rows for older hosts.
        BodyInfo initInfo;
        const bool haveInfo = queryBodyInfo(initInfo);
        g_bodyInfo = haveInfo ? initInfo : BodyInfo{};
        int count = kBodyFallbackControls;
        if (haveInfo) count = initInfo.controls < 0 ? 0 : std::min(initInfo.controls, kBodyControlsCap);
        g_bodyCtlCount = count;
        for (int i = 0; i < g_bodyCtlCount; ++i) {
            BodyCtlInfo ci;
            const bool have = queryBodyControl(i, ci);
            const BodyCtlDef& def = kBodyCtlDefs[i < kBodyFallbackControls ? i : 0];
            int group = have && ci.group < 6 ? int(ci.group) : def.group;
            if (group < 0 || group >= 6) group = def.group;
            KeroMenu pg = g_bodyGroupPage[group];
            if (!pg) continue;
            string label = have && ci.label[0] ? string(ci.label) : string(def.label);
            float lo = have ? ci.lo : (def.hasLess ? -100.f : -50.f);
            float hi = have ? ci.hi : 150.f;
            if (!(hi > lo)) {
                lo = def.hasLess ? -100.f : -50.f;
                hi = 150.f;
            }
            const string desc = fmt("Body Shape control for this model: percent from %.0f to %+.0f (step 5). Saved per "
                                    "model in Kerosene's bodyshape.ini; needs Kerosene World API 1.7 and a non-story human "
                                    "model from Model Changer > Become Them.",
                                    lo, hi);
            KeroItem it = g_api->add_float(c, pg, label.c_str(), desc.c_str(), 0.f, lo, hi, kBodyStep, "%+.0f%%",
                                           [](void* user, float v) { onBodyControlChanged(user, v); },
                                           reinterpret_cast<void*>(static_cast<intptr_t>(i)));
            g_bodyCtlItem[i] = it;
            g_bodyCtlValue[i] = 0.f;
            g_bodyCtlOk[i] = false;
            g_bodyCtlVisible[i] = false;
            if (it && KEROSENE_API_HAS(g_api, item_set_visible)) {
                g_api->item_set_visible(c, it, 0);  // shown by the tick only when eligible/present
            }
        }
    }

    // ---- Copy Body from Model page (World API 1.10 catalog picker); static first page if menu_clear is absent ----
    if (g_modelPage) rebuildPickerPage();
}

// Every frame (Kerosene calls the tick each frame): flush rate-limited copy log lines, poll the takeover worker job
// and refresh the World API pages/slider values while the Body Shape UI is active (syncWorld, 0.25 s throttle).
void onTick(void*, double) {
    if (!g_api) return;
    const double t = nowSec();
    flushThrottled(g_logCopy, t);
    syncWorld(t);
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// exports
// ---------------------------------------------------------------------------------------------------------------

extern "C" KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    if (!out) return KEROSENE_BAD_ARG;
    out->size = sizeof(KeroseneAddonInfoV1);
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    // The oldest addon API this needs: 1.0. Everything newer (add_header, item_set_saved, add_link, add_action,
    // add_text_input, add_list, menu_clear, post_job, get_state, and the World API 1.7/1.8/1.10 fields) is behind
    // KEROSENE_API_HAS, so reporting the header's minor (12 in the vendored World-API fork, 3 in stock 0.14.2)
    // would make stock Kerosene 0.14.2 and older 1.x builds refuse it.
    out->abi_minor = 0;
    out->flags = 0;
    snprintf(out->id, sizeof out->id, "io.github.atatotata.bodyshape");
    snprintf(out->name, sizeof out->name, "BodyShapeTakeover");
    snprintf(out->version, sizeof out->version, "0.1.0");
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    // old fork host (ABI 1.5 to 1.20): its World API sits at other offsets, so every fork call would be the wrong one
    if (api && api->abi_minor >= 5u && api->abi_minor <= 20u) return KEROSENE_UNSUPPORTED_ABI;
    if (!api) return KEROSENE_BAD_ARG;
    // Require only the stock prefix fields this addon calls unconditionally (ABI 1.0 rows, log, register_tick).
    // The vendored header is the World-API fork's ABI 1.21 superset of stock 0.14.2 (ABI 1.3); a full-size check
    // would refuse stock Kerosene 0.14.2 (minor 3) and older 1.x builds. The optional fields are behind KEROSENE_API_HAS at use.
    if (api->abi_major != KEROSENE_ADDON_ABI_MAJOR || !KEROSENE_API_HAS(api, register_tick) ||
        !KEROSENE_API_HAS(api, menu_create) || !KEROSENE_API_HAS(api, add_toggle) ||
        !KEROSENE_API_HAS(api, add_int) || !KEROSENE_API_HAS(api, add_float) ||
        !KEROSENE_API_HAS(api, add_info) || !KEROSENE_API_HAS(api, log))
        return KEROSENE_UNSUPPORTED_ABI;
    g_api = api;
    g_ctx = api->context;
    g_takeoverJobResult.store(kTakeoverJobNone);
    g_takeoverJobRunning.store(false);
    g_bodyInfo = BodyInfo{};
    g_bodyCtlCount = 0;
    g_takeover = TakeoverSnapshot{};
    g_takeoverAutoShown = false;
    g_copyInfo = BodyCopyInfo{};
    g_logCopy = Throttled{};
    g_npcCopyRadius = kCopyRadiusInit;
    g_itCopyRadius = 0;
    g_itTakeoverAuto = 0;
    for (int i = 0; i < kBodyControlsCap; ++i) {
        g_bodyCtlItem[i] = 0;
        g_bodyCtlValue[i] = 0.f;
        g_bodyCtlOk[i] = false;
        g_bodyCtlPresent[i] = false;
        g_bodyCtlVisible[i] = false;
    }
    for (int g = 0; g < 6; ++g) g_bodyGroupPage[g] = 0;
    g_modelPage = 0;
    g_modelFilter[0] = '\0';
    g_modelPage = 0;
    for (int i = 0; i < kModelPageSize; ++i) g_modelPageEntries[i] = ModelEntry{};
    g_modelPageCount = 0;
    g_modelPageFirst = 0;
    g_modelTotal = 0;
    g_modelCountOk = false;
    g_modelCountAt = -1e9;
    g_modelCountFilter[0] = '\0';
    g_modelCountForce = false;
    g_pickerDirty = false;
    g_pickerBuilt = false;
    g_modelSelected = ModelSelection{};
    g_itModelFilter = 0;
    g_itModelPage = 0;
    g_copyInfoAt = -1e9;
    g_bodyActiveAt = nowSec();  // active for the initial sync pass so the World API pages fill once at load
    g_menuWasOpen = false;
    g_worldSyncAt = -1e9;
    g_notifyAt = 0;
    buildMenu();
    // Fill the World API pages once now that the rows exist (they are hidden by default above).
    syncWorld(nowSec());
    api->register_tick(g_ctx, onTick, nullptr);
    klog(0, "bodyshape: BodyShapeTakeover %s ready (Kerosene %s, ABI %u.%u, game %u)", "0.1.0",
         api->kerosene_version ? api->kerosene_version : "?", api->abi_major, api->abi_minor, api->game_build);
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown(void) {
    // Nothing to undo: Body Shape profiles and the remembered takeover are Kerosene's own files (bodyshape.ini,
    // takeover.ini) and the tick stops with us.
    g_api = nullptr;
    g_ctx = nullptr;
}
