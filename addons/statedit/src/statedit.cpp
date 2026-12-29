// Stat Editor - a standalone Kerosene addon for manually editing the player's Health, Stamina and Focus, with a
// Lock toggle per stat that keeps the chosen value in place.
//
// Scope (0.3.x, stats only): Stat Editor edits Health, Stamina and Focus. The Body Shape editor / exact NPC body
// copy / Model Changer catalog picker and the Remembered Takeover page moved to the separate BodyShapeTakeover
// addon (BodyShapeTakeover, addon id io.github.atatotata.bodyshape); this addon no
// longer links to them and makes no World API calls. The page title ("Stat Editor") and every stat/lock/auto-apply
// row label are unchanged from 0.2.x, so values.ini entries saved by older versions restore as before.
//
// Main page, "Stat Editor": a live readout row per stat (throttled to 0.5 s like core Kerosene's focusText), a
// numeric editor (Kerosene's add_int / add_float stepper rows) and a Lock toggle. A value applies as soon as it
// is changed and when its Lock is switched on. The tick re-checks the locks every ~0.45 s and re-applies the
// chosen value if it drifted; it never touches the player when the player ped is missing or dead.
//
// Ped changes and clamped Focus (0.3.1): the player ped is followed through Kerosene's player spawned event
// (ABI 1.3) and a poll of PLAYER_PED_ID. Only a real ped change (old ped gone or dead, different model, or a
// new reference with no cell of the old one in common) resets the Focus learn cache; a reference the game
// merely refreshed for the same ped is adopted without a reset or a log line. A Focus value at or above the
// character's full meter is clamped to that meter (saved value and editor row included) and accepted there, and
// the Focus lock leaves an at-full meter alone instead of refilling it on every drain.
//
// Saved values and locks (0.2.0): the values, the three Lock toggles and the "Auto-apply Saved Values & Locks
// on Load" toggle are saved through Kerosene's own item_set_saved (values.ini in the addon folder). Kerosene
// delivers saved rows' callbacks on the first UI tick before the addon's tick; those restores are captured
// (g_startupRestore) and applied only once on the first settle tick, and only while the player ped is alive.
// With Auto-apply off (the default) the locks stay off after a load, saved lock intents are kept for the
// session, and the saved values only fill the editors.
//
// Natives: Health uses the same calls as core Kerosene's Heal (GET_ENTITY_HEALTH, GET_ENTITY_MAX_HEALTH,
// SET_ENTITY_HEALTH). Stamina and Focus use named natives only (no unnamed setters, no SET_AMMO_IN_CLIP):
// the Focus calls are the ones core Kerosene's Focus feature uses, the stamina calls are the ones core's
// Unlimited Stamina uses (_RESTORE_PED_STAMINA) plus the stamina getters. The stamina and Focus setters are
// estimated rather than verified in game, so every user change logs what the game read back.
//
// Callbacks run on Kerosene's menu fiber and never wait. Every native goes through the SEH guard in `gd` (the
// same helper pattern Bodyguards+ uses): a faulting native is switched off for the session and logged once.
#define NOMINMAX
#include "kerosene_addon.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>

#include "nativecaller.h"  // ViceHook SDK: vh::invoke

namespace {

using std::string;

const KeroseneApiV1* g_api = nullptr;
void* g_ctx = nullptr;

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
// has passed (see flushThrottled in onTick). Used for the setter read-backs so a field test can tell what the
// estimated stamina / Focus setters did without flooding ViceHook.log.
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

// ---------------------------------------------------------------------------------------------------------------
// natives (ViceHook SDK, third_party\vicehook\inc\natives.h; the function names are the ones natives.h uses)
// ---------------------------------------------------------------------------------------------------------------

enum : uint64_t {
    N_PLAYER_PED = 0x6471F11FF69D8A77ull,        // PLAYER_PED_ID()
    N_EXISTS = 0xD1F0E9882BD42914ull,            // DOES_ENTITY_EXIST(p)
    N_IS_PED = 0xD225B15A307E896Eull,            // IS_ENTITY_A_PED(p)
    N_IS_DEAD = 0x18AFB44582A4E077ull,           // IS_ENTITY_DEAD(p)
    N_ENTITY_MODEL = 0x6DEF2C9A2589560Cull,      // GET_ENTITY_MODEL(p) -> 64-bit model key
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
    klog(1, "statedit: native %s (0x%016llX) faulted: off for this session", name, (unsigned long long)id);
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
// the player ped
// ---------------------------------------------------------------------------------------------------------------

bool same(const Entity& a, const Entity& b) { return a.a == b.a && a.b == b.b; }

Entity playerPed() { return ncall<Entity>(N_PLAYER_PED, "PLAYER_PED_ID"); }

bool isPed(const Entity& e) {
    return e.valid() && ncall<bool>(N_EXISTS, "DOES_ENTITY_EXIST", e) && ncall<bool>(N_IS_PED, "IS_ENTITY_A_PED", e);
}

// Alive and a ped: every apply re-checks this right before touching the game, and the locks skip everything
// while it does not hold (loading screen, dead player, respawn).
bool alive(const Entity& e) { return isPed(e) && !ncall<bool>(N_IS_DEAD, "IS_ENTITY_DEAD", e); }

uint64_t modelOf(const Entity& p) { return ncall<uint64_t>(N_ENTITY_MODEL, "GET_ENTITY_MODEL", p); }

// ---------------------------------------------------------------------------------------------------------------
// settings and state
// ---------------------------------------------------------------------------------------------------------------

constexpr int kHealthEditorMax = 1000, kHealthStep = 5, kHealthInit = 100;
constexpr float kStaminaEditorMax = 200.f, kStaminaStep = 5.f, kStaminaInit = 100.f;
constexpr float kFocusEditorMax = 100.f, kFocusStep = 0.5f;
constexpr float kFocusInit = 13.f;    // core Kerosene: Focus level 1 holds about 13, 7 per full charge
constexpr float kFocusCharge = 100.f; // core Kerosene's kFocusCharge (one full VI_CHARGE_SPECIAL_ABILITY call)
constexpr float kStaminaEps = 0.5f, kFocusEps = 0.25f;
constexpr double kLockEvery = 0.45, kReadEvery = 0.5, kFocusFullTtl = 30.0;

int g_healthWant = kHealthInit;
float g_staminaWant = kStaminaInit;
float g_focusWant = kFocusInit;
bool g_lockHealth = false, g_lockStamina = false, g_lockFocus = false;

// Saved lock intents: captured from Kerosene's startup restore callbacks (and kept in step by user toggles),
// armed at settle only when Auto-apply is on.
bool g_savedLockHealth = false, g_savedLockStamina = false, g_savedLockFocus = false;
bool g_autoApply = false;
// True from init until the first tick after Kerosene delivered the restored saved rows: every callback in that
// window is a restore, so it only records the intent and never applies or arms a lock.
bool g_startupRestore = true;
// Auto-apply is on and the saved values still have to be applied once (set at settle or when Auto is switched
// on mid-session); applied on the first tick the player ped is alive.
bool g_pendingApply = false;

// The Focus level the last apply actually reached (it can overshoot the target because a charge has a
// minimum size, and it is clamped to the character's full meter). The Focus lock re-applies when the meter
// drops below this, so a target above full or a coarse charge never starts a re-apply loop.
float g_focusHold = 0.f;
bool g_focusHoldSet = false;  // the last apply ran with Focus enabled on this character
// The last apply asked for the full meter or more (so it was clamped to the full meter, g_fullVal) and was
// accepted there: the lock leaves the meter to the game instead of refilling it every time it drains.
bool g_focusAtMax = false;
// Full Focus meter as the game counts it, learned by charging until a charge adds nothing (core refillFocus
// loop). Cached for the current ped for a while (g_seenPed); reset when the player ped really changes.
double g_fullAt = -1e9;
float g_fullVal = 0.f;
bool g_focusBadgeNa = false;
// The player ped reference as last accepted, and Kerosene's player spawned event (ABI 1.3) when the host has
// it: the event's ped waits here until the next tick looks at it (the callback only records).
Entity g_seenPed{};
bool g_pedEventPending = false;
Entity g_pedEventPed{};
int32_t g_spawnSub = 0;

Throttled g_logHealth, g_logStamina, g_logFocus;
double g_initAt = 0, g_lastLock = 0;

// Menu rows (0 = not created).
KeroMenu g_page = 0;
KeroItem g_itHealthValue = 0, g_itStaminaValue = 0, g_itFocusValue = 0;
KeroItem g_itLockHealth = 0, g_itLockStamina = 0, g_itLockFocus = 0, g_itAutoApply = 0;

// ---------------------------------------------------------------------------------------------------------------
// stat reads and applies
// ---------------------------------------------------------------------------------------------------------------

int maxHealthOf(const Entity& p) {
    const int m = ncall<int>(N_ENTITY_MAX_HEALTH, "GET_ENTITY_MAX_HEALTH", p, 0);
    return m > 0 ? m : 1;
}
int healthOf(const Entity& p) { return ncall<int>(N_ENTITY_HEALTH, "GET_ENTITY_HEALTH", p); }

float maxStaminaOf(const Entity& p) {
    const float m = ncall<float>(N_GET_MAX_STAMINA, "_GET_PED_MAX_STAMINA", p);
    return m > 0.f ? m : 100.f;
}
float staminaOf(const Entity& p) { return ncall<float>(N_GET_STAMINA, "_GET_PED_STAMINA", p); }

bool focusEnabled(const Entity& p) { return ncall<bool>(N_SPECIAL_ENABLED, "IS_SPECIAL_ABILITY_ENABLED", p, 0); }
float focusAmountOf(const Entity& p) { return ncall<float>(N_SPECIAL_AMOUNT, "VI_GET_PLAYER_SPECIAL_ABILITY_AMOUNT", p, 0); }
void focusReset(const Entity& p) { ncallv(N_SPECIAL_RESET, "VI_RESET_PLAYER_SPECIAL_ABILITY", p, 0); }
void focusCharge(const Entity& p, float amount) {
    ncallv(N_SPECIAL_CHARGE, "VI_CHARGE_SPECIAL_ABILITY", p, 0, amount, 1, 0);
}

// Health: the same call shape as core Kerosene's Heal (GET_ENTITY_MAX_HEALTH(p, FALSE) then
// SET_ENTITY_HEALTH(p, value, Entity{}, FALSE, FALSE)). The choice is clamped to 1..current max.
void applyHealth(const Entity& p, int want, const char* what) {
    const int mx = maxHealthOf(p);
    const int v = std::min(std::max(want, 1), mx);
    ncallv(N_SET_HEALTH, "SET_ENTITY_HEALTH", p, v, Entity{}, 0, 0);
    const int read = healthOf(p);
    throttledLog(g_logHealth, nowSec(), fmt("statedit: %s %d -> read back %d (max %d)", what, v, read, mx));
}

// Stamina: reset to 0, restore the target (core's Unlimited Stamina calls _RESTORE_PED_STAMINA(p, 100.f)),
// read back; if that is not near the target, try the change-style call with the difference. Read-back logged.
float applyStamina(const Entity& p, float want, const char* what) {
    const float mx = maxStaminaOf(p);
    const float target = std::min(std::max(want, 0.f), mx);
    ncallv(N_RESET_STAMINA, "_RESET_PED_STAMINA", p);
    if (target > 0.f) ncallv(N_RESTORE_STAMINA, "_RESTORE_PED_STAMINA", p, target);
    float read = staminaOf(p);
    if (std::fabs(read - target) > kStaminaEps) {
        ncall<bool>(N_CHANGE_STAMINA, "_CHANGE_PED_STAMINA", p, target - read);
        read = staminaOf(p);
    }
    throttledLog(g_logStamina, nowSec(), fmt("statedit: %s %.1f -> read back %.1f (max %.1f)", what, target, read, mx));
    return read;
}

// Focus: reset to 0, then charge in steps until the meter is at the target or a charge adds nothing (core's
// refillFocus loop, bounded to 64 charges). 0 just resets. The full meter depends on the character's Focus
// level: it is learned by charging until no change and cached (g_fullVal). The first full charge tells how much
// one charge adds on this character; a target below that is approached with a scaled charge amount.
// A target at or above the full meter cannot be reached: it is clamped to the full meter (the saved value and
// the editor row follow) and accepted there (g_focusAtMax), so the lock does not re-apply on every drain.
float applyFocus(const Entity& p, float want, const char* what) {
    g_focusAtMax = false;
    if (!focusEnabled(p)) {
        g_focusHold = 0.f;
        g_focusHoldSet = false;
        throttledLog(g_logFocus, nowSec(), "statedit: focus: this character's Focus is off; nothing changed");
        return 0.f;
    }
    const double t = nowSec();
    focusReset(p);
    float read = focusAmountOf(p);
    if (want <= 0.f) {
        g_focusHold = read;
        g_focusHoldSet = true;
        throttledLog(g_logFocus, t, fmt("statedit: %s 0.0 -> read back %.2f", what, read));
        return read;
    }
    // Full: charge until a charge adds nothing.
    float was = read;
    int charges = 0;
    for (int i = 0; i < 64; ++i) {
        focusCharge(p, kFocusCharge);
        const float cur = focusAmountOf(p);
        if (cur <= was + 0.01f) break;
        was = cur;
        ++charges;
    }
    const float full = was;
    g_fullAt = t;
    g_fullVal = full;
    // Above the full meter: clamp the choice to the meter the game reports, keep the saved value and editor row
    // in step with it (item_set_float only stores/saves, it does not call back), and treat the meter as at its
    // full reading from the loop above.
    if (full > 0.f && want > full + 0.01f) {
        g_focusWant = full;
        if (g_itFocusValue && g_api && KEROSENE_API_HAS(g_api, item_set_float))
            g_api->item_set_float(g_ctx, g_itFocusValue, full);
        klog(0, "statedit: focus value %.2f is above this character's full meter %.2f; clamped to the full meter",
             want, full);
        want = full;
    }
    float readback = full;
    const bool atMax = full > 0.f && want >= full - 0.01f;
    if (!atMax && full > 0.f && charges > 0) {
        focusReset(p);
        const float per = full / float(charges);  // what one full charge adds on this character
        for (int i = 0; i < 64; ++i) {
            const float cur = focusAmountOf(p);
            if (cur >= want - 0.01f) break;
            const float remain = want - cur;
            const float step = remain < per ? kFocusCharge * (remain / per) : kFocusCharge;
            focusCharge(p, step);
            const float after = focusAmountOf(p);
            if (after <= cur + 0.001f) break;
        }
        readback = focusAmountOf(p);
    }
    g_focusHold = readback;
    g_focusHoldSet = true;
    g_focusAtMax = atMax;
    throttledLog(g_logFocus, t, fmt("statedit: %s %.2f -> read back %.2f (full %.2f)", what, want, readback, full));
    return readback;
}

// Apply the three saved/edited values once (caller checked the ped is alive).
void applyHealthStaminaFocus(const Entity& p, const char* what) {
    applyHealth(p, g_healthWant, fmt("%s health", what).c_str());
    applyStamina(p, g_staminaWant, fmt("%s stamina", what).c_str());
    applyFocus(p, g_focusWant, fmt("%s focus", what).c_str());
}

// Same ped, different 16-byte reference: the game refreshed one cell of the reference while the ped itself is
// still alive (seen live in 0.3.0: the reference's second cell changed now and then during normal play and every
// ~10 s near the end of a session, which the old full-reference compare took for a new character).
bool sharesCell(const Entity& a, const Entity& b) {
    return (a.a != 0 && a.a == b.a) || (a.b != 0 && a.b == b.b);
}

// True only when the player ped really changed (respawn, model change, character switch, ped swap, loading a
// save): the old reference is no longer a live ped, or its body is a different model. A reference that differs
// while the old ped is still alive and is either the same body or shares a cell with the new one is a refresh of
// the same ped and keeps the learned Focus state. A missing player ped (loading screen) is not a change.
bool pedReallyChanged(const Entity& old, const Entity& p) {
    if (!p.valid()) return false;
    if (!old.valid()) return true;
    if (same(old, p)) return false;
    if (!alive(old)) return true;
    if (sharesCell(old, p)) return false;
    return modelOf(old) != modelOf(p);
}

// Remember which ped is around; when the player ped really changes the Focus learn cache and hold level belong
// to the old character and are dropped so the Focus lock works from scratch on the new one. A refreshed
// reference is adopted silently (no log, no reset).
void observePed(const Entity& p) {
    if (!p.valid()) return;
    if (same(p, g_seenPed)) return;
    const bool first = !g_seenPed.valid();
    if (first || pedReallyChanged(g_seenPed, p)) {
        if (!first) klog(0, "statedit: player ped changed; Focus learn cache reset");
        g_focusHold = 0.f;
        g_focusHoldSet = false;
        g_focusAtMax = false;
        g_fullAt = -1e9;
        g_fullVal = 0.f;
    }
    g_seenPed = p;
}

// KEROSENE_EVENT_PLAYER_SPAWNED (ABI 1.3): Kerosene's own watch of the game says the player ped changed (new
// ped, model change, Jason / Lucia, alive again). Runs on the UI fiber: only record, the tick decides.
void KEROSENE_CALL onPlayerSpawned(void*, const KeroEventV1* e) {
    if (!e || e->type != KEROSENE_EVENT_PLAYER_SPAWNED) return;
    g_pedEventPed = Entity{};
    if (e->data && e->data_size >= sizeof(KeroPlayerEventV1)) {
        const KeroPlayerEventV1* d = static_cast<const KeroPlayerEventV1*>(e->data);
        g_pedEventPed = Entity{d->ped[0], d->ped[1]};
    }
    g_pedEventPending = true;
}

// ---------------------------------------------------------------------------------------------------------------
// live readout rows (throttled 0.5 s; the function runs every frame while the row is drawn, so keep it cheap)
// ---------------------------------------------------------------------------------------------------------------

double g_rdHealthNext = 0, g_rdStaminaNext = 0, g_rdFocusNext = 0;
char g_rdHealth[64] = "", g_rdStamina[64] = "", g_rdFocus[64] = "";

void readHealth(void*, char* out, uint32_t cap) {
    const double t = nowSec();
    if (t >= g_rdHealthNext) {
        g_rdHealthNext = t + kReadEvery;
        const Entity p = playerPed();
        if (!alive(p)) snprintf(g_rdHealth, sizeof g_rdHealth, "no player");
        else snprintf(g_rdHealth, sizeof g_rdHealth, "%d / %d", healthOf(p), maxHealthOf(p));
    }
    snprintf(out, cap, "%s", g_rdHealth);
}

void readStamina(void*, char* out, uint32_t cap) {
    const double t = nowSec();
    if (t >= g_rdStaminaNext) {
        g_rdStaminaNext = t + kReadEvery;
        const Entity p = playerPed();
        if (!alive(p)) snprintf(g_rdStamina, sizeof g_rdStamina, "no player");
        else snprintf(g_rdStamina, sizeof g_rdStamina, "%.1f / %.1f", staminaOf(p), maxStaminaOf(p));
    }
    snprintf(out, cap, "%s", g_rdStamina);
}

void readFocus(void*, char* out, uint32_t cap) {
    const double t = nowSec();
    if (t >= g_rdFocusNext) {
        g_rdFocusNext = t + kReadEvery;
        const Entity p = playerPed();
        if (!alive(p)) snprintf(g_rdFocus, sizeof g_rdFocus, "no player");
        else if (!focusEnabled(p)) snprintf(g_rdFocus, sizeof g_rdFocus, "off");
        else if (same(p, g_seenPed) && t - g_fullAt < kFocusFullTtl && g_fullVal > 0.f)
            snprintf(g_rdFocus, sizeof g_rdFocus, "%.1f / %.1f", focusAmountOf(p), g_fullVal);
        else snprintf(g_rdFocus, sizeof g_rdFocus, "%.1f", focusAmountOf(p));
    }
    snprintf(out, cap, "%s", g_rdFocus);
}

// ---------------------------------------------------------------------------------------------------------------
// row callbacks (menu fiber - quick work only, never WAIT)
// ---------------------------------------------------------------------------------------------------------------

void onHealthChanged(int32_t v) {
    g_healthWant = std::min(std::max(int(v), 1), kHealthEditorMax);
    if (g_startupRestore) return;  // startup restore: record the saved value, do not apply yet
    const Entity p = playerPed();
    if (!alive(p)) {
        klog(1, "statedit: health: no live player ped; value %d kept for the next apply", g_healthWant);
        return;
    }
    applyHealth(p, g_healthWant, "health: set");
}

void onStaminaChanged(float v) {
    g_staminaWant = std::min(std::max(v, 0.f), kStaminaEditorMax);
    if (g_startupRestore) return;
    const Entity p = playerPed();
    if (!alive(p)) {
        klog(1, "statedit: stamina: no live player ped; value %.1f kept for the next apply", g_staminaWant);
        return;
    }
    applyStamina(p, g_staminaWant, "stamina: set");
}

void onFocusChanged(float v) {
    g_focusWant = std::min(std::max(v, 0.f), kFocusEditorMax);
    if (g_startupRestore) return;
    const Entity p = playerPed();
    if (!alive(p)) {
        klog(1, "statedit: focus: no live player ped; value %.2f kept for the next apply", g_focusWant);
        return;
    }
    applyFocus(p, g_focusWant, "focus: set");
}

// Switching a Lock on applies the chosen value at once. During the startup restore window the value is only
// remembered as the saved lock intent; settleStartupRestore() arms it if Auto-apply is on.
void onLockHealth(int32_t on) {
    const bool v = on != 0;
    g_savedLockHealth = v;
    if (g_startupRestore) return;
    g_lockHealth = v;
    g_logHealth.nextAt = 0;  // a Lock switch always logs its apply right away
    if (g_lockHealth) onHealthChanged(g_healthWant);
}

void onLockStamina(int32_t on) {
    const bool v = on != 0;
    g_savedLockStamina = v;
    if (g_startupRestore) return;
    g_lockStamina = v;
    g_logStamina.nextAt = 0;
    if (g_lockStamina) onStaminaChanged(g_staminaWant);
}

void onLockFocus(int32_t on) {
    const bool v = on != 0;
    g_savedLockFocus = v;
    if (g_startupRestore) return;
    g_lockFocus = v;
    g_logFocus.nextAt = 0;
    if (g_lockFocus) onFocusChanged(g_focusWant);
}

void setToggleIfPossible(KeroItem item, int32_t v) {
    if (item && g_api && KEROSENE_API_HAS(g_api, item_set_toggle)) g_api->item_set_toggle(g_ctx, item, v ? 1 : 0);
}

void onAutoChanged(int32_t on) {
    const bool v = on != 0;
    g_autoApply = v;
    if (g_startupRestore) return;  // captured; acted on at settle
    if (!v) {
        klog(0, "statedit: auto-apply off; currently armed locks stay as they are until the next load");
        return;
    }
    // Switched on mid-session: arm the remembered saved lock intents and apply the saved values once now.
    g_lockHealth = g_savedLockHealth;
    g_lockStamina = g_savedLockStamina;
    g_lockFocus = g_savedLockFocus;
    setToggleIfPossible(g_itLockHealth, g_lockHealth ? 1 : 0);
    setToggleIfPossible(g_itLockStamina, g_lockStamina ? 1 : 0);
    setToggleIfPossible(g_itLockFocus, g_lockFocus ? 1 : 0);
    g_pendingApply = true;
    klog(0, "statedit: auto-apply on: locks %s%s%s, saved values queued",
         g_lockHealth ? "Health " : "", g_lockStamina ? "Stamina " : "", g_lockFocus ? "Focus " : "");
    const Entity p = playerPed();
    if (alive(p)) {
        g_pendingApply = false;
        applyHealthStaminaFocus(p, "auto-apply");
        g_lastLock = nowSec();
    }
}

void updateFocusBadge(bool enabled) {
    if (!g_api || !KEROSENE_API_HAS(g_api, item_set_badge) || !g_itFocusValue) return;
    const bool na = !enabled;
    if (na == g_focusBadgeNa) return;
    g_focusBadgeNa = na;
    g_api->item_set_badge(g_ctx, g_itFocusValue, na ? KEROSENE_BADGE_NA : KEROSENE_BADGE_NONE);
}

// First tick after Kerosene delivered the restored saved rows. Auto on: arm the captured lock intents, apply
// the saved values once (queued until alive), then hold them with the locks. Auto off: locks off, lock
// toggles forced to 0 (their remembered intents stay in g_savedLock* for this session), no apply.
void settleStartupRestore() {
    g_startupRestore = false;
    if (g_autoApply) {
        g_lockHealth = g_savedLockHealth;
        g_lockStamina = g_savedLockStamina;
        g_lockFocus = g_savedLockFocus;
        g_pendingApply = true;
        klog(0, "statedit: load settle: auto-apply on; locks %s%s%s; saved values queued",
             g_lockHealth ? "Health " : "", g_lockStamina ? "Stamina " : "", g_lockFocus ? "Focus " : "");
    } else {
        g_lockHealth = g_lockStamina = g_lockFocus = false;
        g_pendingApply = false;
        setToggleIfPossible(g_itLockHealth, 0);
        setToggleIfPossible(g_itLockStamina, 0);
        setToggleIfPossible(g_itLockFocus, 0);
        klog(0, "statedit: load settle: auto-apply off; locks off (values restored to editors only)");
    }
}

void tryApplyPending() {
    if (!g_pendingApply) return;
    const Entity p = playerPed();
    if (!alive(p)) return;
    g_pendingApply = false;
    applyHealthStaminaFocus(p, "auto-apply");
    g_lastLock = nowSec();
}

// Every frame (Kerosene calls the tick each frame): handle the startup settle, flush rate-limited log lines,
// apply a pending Auto-apply once the ped is alive, then every ~0.45 s check the locks and re-apply the chosen
// value if the stat drifted.
void onTick(void*, double) {
    if (!g_api) return;
    const double t = nowSec();
    const Entity p = playerPed();
    if (g_pedEventPending) {
        // Kerosene said the player ped changed: check the ped the event named (or the live one) with the same
        // rules as the poll, so a refreshed reference reported as an event does not reset the learn cache either.
        g_pedEventPending = false;
        const Entity ep = g_pedEventPed.valid() ? g_pedEventPed : p;
        g_pedEventPed = Entity{};
        observePed(ep);
    }
    observePed(p);
    if (g_startupRestore) settleStartupRestore();
    flushThrottled(g_logHealth, t);
    flushThrottled(g_logStamina, t);
    flushThrottled(g_logFocus, t);
    tryApplyPending();
    if (t - g_lastLock < kLockEvery) return;
    g_lastLock = t;
    if (!alive(p)) return;  // never apply on a missing or dead player ped
    const bool focusOn = focusEnabled(p);
    updateFocusBadge(focusOn);
    if (g_lockHealth) {
        const int mx = maxHealthOf(p);
        const int target = std::min(std::max(g_healthWant, 1), mx);
        if (healthOf(p) != target) applyHealth(p, target, "health lock: re-applied");
    }
    if (g_lockStamina) {
        const float mx = maxStaminaOf(p);
        const float target = std::min(std::max(g_staminaWant, 0.f), mx);
        if (std::fabs(staminaOf(p) - target) > kStaminaEps) applyStamina(p, target, "stamina lock: re-applied");
    }
    if (g_lockFocus && focusOn) {
        // 0 holds the meter empty; a value at or above the full meter is accepted at full by the last apply and
        // left alone after that (the meter's own drain is the game's); any other value holds the level the last
        // apply reached (applied once first).
        const float cur = focusAmountOf(p);
        bool drift;
        if (g_focusWant <= 0.f) drift = cur > kFocusEps;
        else if (g_focusAtMax) drift = false;
        else drift = !g_focusHoldSet || cur < g_focusHold - kFocusEps;
        if (drift) applyFocus(p, g_focusWant, "focus lock: re-applied");
    }
}

// ---------------------------------------------------------------------------------------------------------------
// menu
// ---------------------------------------------------------------------------------------------------------------

void buildMenu() {
    void* c = g_ctx;
    const bool header = KEROSENE_API_HAS(g_api, add_header);
    const bool save = KEROSENE_API_HAS(g_api, item_set_saved);

    g_page = g_api->menu_create(c, "Stat Editor");
    if (!g_page) return;

    if (header) g_api->add_header(c, g_page, "Stat Editor: manual player Health, Stamina and Focus");

    // Health
    if (header) g_api->add_header(c, g_page, "Health");
    g_api->add_info(c, g_page, "Health Now", "Your current Health and your character's maximum Health.", readHealth, nullptr);
    g_itHealthValue = g_api->add_int(c, g_page, "Health Value",
                                     "The Health to set: 1 up to your character's maximum (a higher choice is clamped to the "
                                     "maximum). Applies as soon as you change it; Lock Health holds it.",
                                     g_healthWant, 1, kHealthEditorMax, kHealthStep, "%d", [](void*, int32_t v) { onHealthChanged(v); },
                                     nullptr);
    if (save && g_itHealthValue) g_api->item_set_saved(c, g_itHealthValue, 1);
    g_itLockHealth = g_api->add_toggle(c, g_page, "Lock Health",
                                       "Holds Health at Health Value: re-applied about every half second if it goes down or up. Never "
                                       "while the player ped is missing or dead. Saved with Auto-apply Saved Values & Locks on Load.",
                                       0, [](void*, int32_t v) { onLockHealth(v); }, nullptr);
    if (save && g_itLockHealth) g_api->item_set_saved(c, g_itLockHealth, 1);

    // Stamina
    if (header) g_api->add_header(c, g_page, "Stamina");
    g_api->add_info(c, g_page, "Stamina Now", "Your current Stamina and your character's maximum Stamina.", readStamina, nullptr);
    g_itStaminaValue = g_api->add_float(c, g_page, "Stamina Value",
                                        "The Stamina to set: 0 up to your character's maximum (a higher choice is clamped; the "
                                        "setter is experimental - ViceHook.log shows what the game read back). Applies as soon as "
                                        "you change it; Lock Stamina holds it.",
                                        g_staminaWant, 0.f, kStaminaEditorMax, kStaminaStep, "%.0f",
                                        [](void*, float v) { onStaminaChanged(v); }, nullptr);
    if (save && g_itStaminaValue) g_api->item_set_saved(c, g_itStaminaValue, 1);
    g_itLockStamina = g_api->add_toggle(c, g_page, "Lock Stamina",
                                        "Holds Stamina at Stamina Value: re-applied about every half second if it drifts. Never while "
                                        "the player ped is missing or dead. Saved with Auto-apply Saved Values & Locks on Load.",
                                        0, [](void*, int32_t v) { onLockStamina(v); }, nullptr);
    if (save && g_itLockStamina) g_api->item_set_saved(c, g_itLockStamina, 1);

    // Focus
    if (header) g_api->add_header(c, g_page, "Focus");
    g_api->add_info(c, g_page, "Focus Now",
                    "Your current Focus meter; \"off\" when Focus is disabled for this character. The full value depends on "
                    "your Focus level and is shown once the addon has learned it.",
                    readFocus, nullptr);
    g_itFocusValue = g_api->add_float(c, g_page, "Focus Value",
                                      "The Focus meter to set: 0 empties it; a value at or above the full meter fills it and "
                                      "is clamped to the full meter, which then replaces the value (the meter is charged in "
                                      "steps, so a result below the full meter can land a little above the choice - "
                                      "ViceHook.log shows what the game read back). Marked N/A while Focus is off for this "
                                      "character. Applies as soon as you change it; Lock Focus holds it.",
                                      g_focusWant, 0.f, kFocusEditorMax, kFocusStep, "%.1f",
                                      [](void*, float v) { onFocusChanged(v); }, nullptr);
    if (save && g_itFocusValue) g_api->item_set_saved(c, g_itFocusValue, 1);
    g_itLockFocus = g_api->add_toggle(c, g_page, "Lock Focus",
                                      "Holds Focus at Focus Value: re-applied about every half second when the meter drops below it. "
                                      "A Focus Value at or above the full meter is filled once and accepted at full: the lock does "
                                      "not refill it again while the meter drains. Does nothing while Focus is off for this "
                                      "character or the player ped is missing or dead. Saved with Auto-apply Saved Values & Locks "
                                      "on Load.",
                                      0, [](void*, int32_t v) { onLockFocus(v); }, nullptr);
    if (save && g_itLockFocus) g_api->item_set_saved(c, g_itLockFocus, 1);

    // Load (Auto-apply)
    if (header) g_api->add_header(c, g_page, "Load");
    g_itAutoApply = g_api->add_toggle(c, g_page, "Auto-apply Saved Values & Locks on Load",
                                      "Off (default): after a save or game load the saved Health, Stamina and Focus values only "
                                      "fill the editors and the saved Locks stay off until you switch them on. On: once the player "
                                      "is alive, the saved values are applied once and the saved Locks are switched back on and keep "
                                      "holding them. Switching it on mid-session applies the saved values and arms the saved Locks "
                                      "now; switching it off leaves currently armed Locks alone until the next load. Saved by "
                                      "Kerosene with the addon's values.",
                                      0, [](void*, int32_t v) { onAutoChanged(v); }, nullptr);
    if (save && g_itAutoApply) g_api->item_set_saved(c, g_itAutoApply, 1);
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// exports
// ---------------------------------------------------------------------------------------------------------------

extern "C" KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    if (!out) return KEROSENE_BAD_ARG;
    out->size = sizeof(KeroseneAddonInfoV1);
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    // The oldest addon API this needs: 1.0. Everything newer (add_header, item_set_saved, item_set_badge) is
    // behind KEROSENE_API_HAS, so reporting the header's minor (12 in the vendored World-API fork header, 3 in
    // stock 0.14.2) would make stock Kerosene 0.14.2 and older 1.x builds refuse it.
    out->abi_minor = 0;
    out->flags = 0;
    snprintf(out->id, sizeof out->id, "io.github.atatotata.statedit");
    snprintf(out->name, sizeof out->name, "Stat Editor");
    snprintf(out->version, sizeof out->version, "0.3.1");
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    // old fork host (ABI 1.5 to 1.20): its World API sits at other offsets, so every fork call would be the wrong one
    if (api && api->abi_minor >= 5u && api->abi_minor <= 20u) return KEROSENE_UNSUPPORTED_ABI;
    if (!api) return KEROSENE_BAD_ARG;
    // Require only the stock prefix fields this addon calls unconditionally (ABI 1.0 rows, log, register_tick).
    // The vendored file is still the World-API fork's ABI 1.21 header, a superset of stock 0.14.2 (ABI 1.3), but
    // this addon no longer calls any World API field; a full-size check would refuse stock Kerosene 0.14.2
    // (minor 3) and older 1.x builds. The optional fields are behind KEROSENE_API_HAS at use.
    if (api->abi_major != KEROSENE_ADDON_ABI_MAJOR || !KEROSENE_API_HAS(api, register_tick) ||
        !KEROSENE_API_HAS(api, menu_create) || !KEROSENE_API_HAS(api, add_toggle) ||
        !KEROSENE_API_HAS(api, add_int) || !KEROSENE_API_HAS(api, add_float) ||
        !KEROSENE_API_HAS(api, add_info) || !KEROSENE_API_HAS(api, log))
        return KEROSENE_UNSUPPORTED_ABI;
    g_api = api;
    g_ctx = api->context;
    g_initAt = nowSec();
    g_startupRestore = true;
    g_autoApply = false;
    g_pendingApply = false;
    g_savedLockHealth = g_savedLockStamina = g_savedLockFocus = false;
    g_lockHealth = g_lockStamina = g_lockFocus = false;
    g_lastLock = 0;
    g_healthWant = kHealthInit;
    g_staminaWant = kStaminaInit;
    g_focusWant = kFocusInit;
    g_focusHold = 0.f;
    g_focusHoldSet = false;
    g_focusAtMax = false;
    g_fullAt = -1e9;
    g_fullVal = 0.f;
    g_focusBadgeNa = false;
    g_seenPed = Entity{};
    g_pedEventPending = false;
    g_pedEventPed = Entity{};
    g_spawnSub = 0;
    g_logHealth = Throttled{};
    g_logStamina = Throttled{};
    g_logFocus = Throttled{};
    g_rdHealth[0] = g_rdStamina[0] = g_rdFocus[0] = '\0';
    g_rdHealthNext = g_rdStaminaNext = g_rdFocusNext = 0;
    buildMenu();
    // Kerosene's own player ped change signal when the host has it (ABI 1.3); the tick still polls the ped, so an
    // older host without the event works the same way, just without the host's head start.
    if (KEROSENE_API_HAS(api, subscribe))
        g_spawnSub = api->subscribe(g_ctx, KEROSENE_EVENT_PLAYER_SPAWNED, onPlayerSpawned, nullptr);
    klog(0, "%s", g_spawnSub > 0 ? "statedit: player ped changes: Kerosene player spawned event subscribed"
                                 : "statedit: player ped changes: watching the player ped directly (no player spawned event)");
    api->register_tick(g_ctx, onTick, nullptr);
    klog(0, "statedit: Stat Editor %s ready (Kerosene %s, ABI %u.%u, game %u)", "0.3.1",
         api->kerosene_version ? api->kerosene_version : "?", api->abi_major, api->abi_minor, api->game_build);
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown(void) {
    // Nothing to undo: the stats are the player's own game state, the Locks are off and the tick stops with us.
    if (g_api && g_spawnSub > 0 && KEROSENE_API_HAS(g_api, unsubscribe)) g_api->unsubscribe(g_ctx, g_spawnSub);
    g_spawnSub = 0;
    g_pedEventPending = false;
    g_pedEventPed = Entity{};
    g_api = nullptr;
    g_ctx = nullptr;
    g_lockHealth = g_lockStamina = g_lockFocus = false;
    g_startupRestore = true;
    g_pendingApply = false;
}
