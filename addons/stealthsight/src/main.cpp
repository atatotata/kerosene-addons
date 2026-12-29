// Stealth Sight: addon entry points, menu, settings, tick order (core::begin, lights::tick, player::tick,
// pairs::tick, calm::tick, core::end). Every feature is off by default; while everything is off the tick does
// almost no work and leaves everything restored.
#include "sight.h"

#define NOMINMAX  // std::min/std::max, not the windows macros
#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>

namespace sight {
Settings g_set;
const KeroseneApiV1* g_api = nullptr;
// Shared summary counters (defined in core.cpp / player.cpp; declared here so the header stays untouched).
long long g_statRaysTotal = 0, g_statRaysMax = 0, g_statTicks = 0;  // reset by the 60 s summary in onTick
int       g_statDims = 0;                                           // mirrors core's dim table size

namespace core { int raysThisFrame(); int dimsActive(); }  // defined in core.cpp (not in sight.h, by design)
namespace player { int searchSummary(char* out, uint32_t cap); }  // defined in player.cpp: cumulative search tally

void logf(const char* fmt, ...) {
    if (!g_api) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    g_api->log(g_api->context, KEROSENE_LOG_INFO, buf);
}

namespace {
KeroMenu g_page = 0;
KeroItem g_itPlayerOn = 0, g_itPlayerLose = 0, g_itPairsOn = 0, g_itCalmOn = 0;  // feature toggles, for EFFECTS_OFF (M1)
bool     g_wasOn = false;       // was anything on last frame (to restore once, on going all-off)
int      g_events = 0;          // first subscribe handle (kept for the summary); 0 = not subscribed
int      g_subDied = 0, g_subOff = 0;  // subscribe handles, dropped on shutdown
double   g_summaryAt = 0;       // core::now() of the last 60-second summary line
double   g_tickMsSum = 0, g_tickMsMax = 0;
long long g_tickN = 0;
// 0.2.0 scanfix: section breakdown of a slow tick, at most one line per 10 s (perfNowMs() of the last line).
constexpr double kSlowTickMs = 5.0;        // host's slow-tick limit
constexpr double kSlowLogGapMs = 10000.0;  // 10 s between breakdown lines
double   g_slowBreakAt = -1e9;

bool anyOn() { return g_set.playerOn || g_set.playerLose || g_set.pairsOn || g_set.calmOn; }

void clampSettings() {
    g_set.strength    = std::min(1.f, std::max(0.f, g_set.strength));
    g_set.loseAfter   = std::min(30.f, std::max(0.5f, g_set.loseAfter));
    g_set.pairsRadius = std::min(150.f, std::max(10.f, g_set.pairsRadius));  // same range pairs.cpp clamps to (M2)
    g_set.pairsMax    = std::min(32, std::max(1, g_set.pairsMax));
    g_set.calmBelow   = std::min(0.9f, std::max(0.05f, g_set.calmBelow));
    g_set.calmRadius  = std::min(80.f, std::max(10.f, g_set.calmRadius));
}

// Turning everything off restores every ped we touched, and drops tracked state.
void stopAll() {
    player::stop();
    pairs::stop();
    calm::stop();       // give every held calm ped back its own reactions
    lights::stop();     // forget the light sources known
    core::restoreAll();
}

// Sub-millisecond clock for the tick timings: GetTickCount64 steps (~15 ms) would make them meaningless (C1).
double perfNowMs() {
    static const double freq = [] {
        LARGE_INTEGER f{};
        return QueryPerformanceFrequency(&f) && f.QuadPart > 0 ? double(f.QuadPart) : 1.0;
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) / freq * 1000.0;
}

void CALLBACK onTick(void*, double) {  // KeroTickFn (matches register_tick)
    const double t0 = perfNowMs();
    if (!anyOn()) {
        if (g_wasOn) { stopAll(); g_wasOn = false; }
        return;  // almost no work while off
    }
    g_wasOn = true;
    clampSettings();
    core::begin();
    const double tCoreBegin = perfNowMs();
    lights::tick();
    const double tLights = perfNowMs();
    player::tick();
    const double tPlayer = perfNowMs();
    pairs::tick();
    const double tPairs = perfNowMs();
    calm::tick();
    const double tCalm = perfNowMs();
    core::end();
    const double tCoreEnd = perfNowMs();
    g_statDims = core::dimsActive();  // status row + summary read this counter
    g_statRaysTotal += core::raysThisFrame();
    if (core::raysThisFrame() > g_statRaysMax) g_statRaysMax = core::raysThisFrame();
    // Summary every 60 s while enabled.
    const double now = core::now();
    const double tickMs = perfNowMs() - t0;
    g_tickMsSum += tickMs;
    if (tickMs > g_tickMsMax) g_tickMsMax = tickMs;
    ++g_tickN;
    ++g_statTicks;
    if ((now - g_summaryAt) >= 60.0 && g_summaryAt > 0) {
        g_summaryAt = now;
        const double avgRays = g_statTicks ? double(g_statRaysTotal) / double(g_statTicks) : 0.0;
        const double avgTick = g_tickN ? g_tickMsSum / double(g_tickN) : 0.0;
        // 0.1.1: searches since load, by end reason (player.cpp), and their mean length. Cumulative, not reset here.
        char searches[320];
        player::searchSummary(searches, uint32_t(sizeof searches));
        logf("stealthsight summary: peds player=%d pairs=%d calm=%d, rays/frame avg %.2f max %lld, tick ms avg %.3f "
             "max %.3f, dims %d, lights %d, %s",
             player::count(), pairs::count(), calm::count(), avgRays, g_statRaysMax, avgTick, g_tickMsMax, g_statDims,
             lights::count(), searches);
        g_tickMsSum = 0; g_tickMsMax = 0; g_tickN = 0;
        g_statRaysTotal = 0; g_statRaysMax = 0; g_statTicks = 0;
    } else if (g_summaryAt == 0) {
        g_summaryAt = now;
    }
    // 0.2.0 scanfix: one breakdown line for a tick at or over the host's 5 ms limit, at most once per 10 s.
    // Stack buffer + logf only (no allocation); the sections sum to `tick` (the whole callback, summary included).
    const double tTail = perfNowMs();
    const double totalMs = tTail - t0;
    if (totalMs >= kSlowTickMs && (t0 - g_slowBreakAt) >= kSlowLogGapMs) {
        g_slowBreakAt = t0;
        char brk[320];
        snprintf(brk, sizeof brk,
                 "stealthsight: tick %.1f ms: coreBegin=%.1f lights=%.1f player=%.1f pairs=%.1f calm=%.1f coreEnd=%.1f "
                 "summary=%.1f",
                 totalMs, tCoreBegin - t0, tLights - tCoreBegin, tPlayer - tLights, tPairs - tPlayer, tCalm - tPairs,
                 tCoreEnd - tCalm, tTail - tCoreEnd);
        logf("%s", brk);
    }
}

// KeroEventFn(void* user, const KeroEventV1* event).
void CALLBACK onEvent(void*, const KeroEventV1* ev) {
    if (!ev) return;
    if (ev->type == KEROSENE_EVENT_EFFECTS_OFF) {
        // "Turn Everything Off" was pressed. The host turns off only its OWN built-in effects and then
        // fires this event; it never touches addon menu toggles (checked in the see-base sources:
        // reset.cpp/settings.cpp just call their own off()s and addons::event(...)). If we left our
        // settings on, the next tick would dim again — so switch our features off here, and push
        // the values into the menu so the toggles match (M1).
        if (g_api && KEROSENE_API_HAS(g_api, item_set_toggle)) {
            if (g_itPlayerOn)   g_api->item_set_toggle(g_api->context, g_itPlayerOn, 0);
            if (g_itPlayerLose) g_api->item_set_toggle(g_api->context, g_itPlayerLose, 0);
            if (g_itPairsOn)    g_api->item_set_toggle(g_api->context, g_itPairsOn, 0);
            if (g_itCalmOn)     g_api->item_set_toggle(g_api->context, g_itCalmOn, 0);
        }
        g_set.playerOn = false;
        g_set.playerLose = false;
        g_set.pairsOn = false;
        g_set.calmOn = false;
        stopAll();
    } else if (ev->type == KEROSENE_EVENT_PLAYER_DIED) {
        // Player died: restore everything we applied, calm peds included. Settings stay as the user set them.
        stopAll();
    }
}

void statusText(void*, char* out, uint32_t cap) {
    if (!out || !cap) return;
    snprintf(out, cap, "player peds %d, pairs peds %d, calm peds %d, dims %d, lights %d",
             player::count(), pairs::count(), calm::count(), g_statDims, lights::count());
}

void saveItem(KeroItem it) {
    if (it && g_api && KEROSENE_API_HAS(g_api, item_set_saved)) g_api->item_set_saved(g_api->context, it, 1);
}

// Menu callbacks: KeroToggleFn(void* user, int32_t value), KeroFloatFn(void* user, float value).
void onPlayerOn(void*, int32_t v)    { g_set.playerOn = v != 0; }
void onPlayerLose(void*, int32_t v)  { g_set.playerLose = v != 0; }
void onPairsOn(void*, int32_t v)     { g_set.pairsOn = v != 0; }
void onFireRate(void*, int32_t v)    { g_set.fireRate = v != 0; }
void onWeather(void*, int32_t v)     { g_set.weather = v != 0; }
void onDebug(void*, int32_t v)       { g_set.debug = v != 0; }
void onLoseAfter(void*, float v)     { g_set.loseAfter = std::min(30.f, std::max(0.5f, v)); }
void onStrength(void*, float v)      { g_set.strength = std::min(1.f, std::max(0.f, v)); }
void onPairsRadius(void*, float v)   { g_set.pairsRadius = std::min(150.f, std::max(10.f, v)); }
void onCalmOn(void*, int32_t v)      { g_set.calmOn = v != 0; }
void onCalmBelow(void*, float v)     { g_set.calmBelow = std::min(0.9f, std::max(0.05f, v)); }
void onCalmRadius(void*, float v)    { g_set.calmRadius = std::min(80.f, std::max(10.f, v)); }
void onLights(void*, int32_t v)      { g_set.lights = v != 0; }
// "Most peds" uses an inline lambda below (g_set is in sight::); no separate callback is needed.

void buildMenu() {
    const KeroseneApiV1* api = g_api;
    void* ctx = api->context;
    g_page = api->menu_create(ctx, "Stealth Sight");
    if (!g_page) return;
    const bool header = KEROSENE_API_HAS(api, add_header);
    if (header) api->add_header(ctx, g_page, "Peds fighting you");
    g_itPlayerOn = api->add_toggle(ctx, g_page, "Accuracy follows sight",
                                   "Peds fighting you aim worse the less well they can see you. Off by default.",
                                   g_set.playerOn ? 1 : 0, onPlayerOn, nullptr);
    saveItem(g_itPlayerOn);
    g_itPlayerLose = api->add_toggle(ctx, g_page, "Lose sight and search [experimental]",
                                     "A ped that cannot see you for a while stops and walks to the last place it saw you. "
                                     "Untested.",
                                     g_set.playerLose ? 1 : 0, onPlayerLose, nullptr);
    saveItem(g_itPlayerLose);
    saveItem(api->add_float(ctx, g_page, "Seconds hidden",
                            "How long a ped must stay blind to you before it searches (0.5 to 30 s, default 4).",
                            g_set.loseAfter, 0.5f, 30.f, 0.5f, "%.1f s", onLoseAfter, nullptr));
    if (header) api->add_header(ctx, g_page, "Peds fighting each other");
    g_itPairsOn = api->add_toggle(ctx, g_page, "On",
                                  "Peds fighting each other aim worse the less well they can see each other. Off by default.",
                                  g_set.pairsOn ? 1 : 0, onPairsOn, nullptr);
    saveItem(g_itPairsOn);
    saveItem(api->add_float(ctx, g_page, "Radius",
                            "Around the player, metres (10 to 150, default 60).",
                            g_set.pairsRadius, 10.f, 150.f, 5.f, "%.0f m", onPairsRadius, nullptr));
    saveItem(api->add_int(ctx, g_page, "Most peds",
                          "Observers handled at once (1 to 32, default 12).",
                          g_set.pairsMax, 1, 32, 1, "%d", +[](void* user, int32_t v) {
                              (void)user;
                              sight::g_set.pairsMax = std::min(32, std::max(1, int(v)));
                          }, nullptr));
    if (header) api->add_header(ctx, g_page, "Calm peds");
    g_itCalmOn = api->add_toggle(ctx, g_page, "Calm peds notice you less [experimental]",
                                 "Calm peds ignore you while they can hardly see you; while ignoring you they also "
                                 "ignore other things around them. Untested.",
                                 g_set.calmOn ? 1 : 0, onCalmOn, nullptr);
    saveItem(g_itCalmOn);
    saveItem(api->add_float(ctx, g_page, "Hardly seen below",
                            "A sight score under this counts as hardly seen (0.05 to 0.9, default 0.25).",
                            g_set.calmBelow, 0.05f, 0.9f, 0.05f, "%.2f", onCalmBelow, nullptr));
    saveItem(api->add_float(ctx, g_page, "Calm radius",
                            "Calm peds are only affected within this distance of the player, metres (10 to 80, "
                            "default 40).",
                            g_set.calmRadius, 10.f, 80.f, 5.f, "%.0f m", onCalmRadius, nullptr));
    if (header) api->add_header(ctx, g_page, "General");
    saveItem(api->add_toggle(ctx, g_page, "Weather and night",
                             "Weather and night shorten sight. On by default.",
                             g_set.weather ? 1 : 0, onWeather, nullptr));
    saveItem(api->add_toggle(ctx, g_page, "Lights at night",
                             "Near lamps, headlights, indoors or just after firing, night no longer hides a target. "
                             "An estimate; needs Weather and night. Off by default.",
                             g_set.lights ? 1 : 0, onLights, nullptr));
    saveItem(api->add_toggle(ctx, g_page, "Lower fire rate too",
                             "Also lower the fire rate of dimmed peds (put back to an assumed 100). Off by default.",
                             g_set.fireRate ? 1 : 0, onFireRate, nullptr));
    saveItem(api->add_float(ctx, g_page, "Strength",
                            "How much poor sight matters, 0 to 1 (default 1).",
                            g_set.strength, 0.f, 1.f, 0.05f, "%.2f", onStrength, nullptr));
    saveItem(api->add_toggle(ctx, g_page, "Debug log",
                             "Log each decision to the Kerosene log. Off by default.",
                             g_set.debug ? 1 : 0, onDebug, nullptr));
    api->add_info(ctx, g_page, "Status", "Peds handled now, dims active and light sources known.", statusText, nullptr);
}

}  // namespace
}  // namespace sight

KEROSENE_ADDON_MANIFEST("io.github.atatotata.stealthsight", "Stealth Sight", "0.2.0", 12);

extern "C" {

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    if (!out) return KEROSENE_BAD_ARG;
    out->size = sizeof(KeroseneAddonInfoV1);
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    out->abi_minor = KEROSENE_ADDON_ABI_MINOR;  // 1.21, as the vendored header and this build need
    out->flags = 0;
    snprintf(out->id, sizeof out->id, "io.github.atatotata.stealthsight");
    snprintf(out->name, sizeof out->name, "Stealth Sight");
    snprintf(out->version, sizeof out->version, "0.2.0");
    return KEROSENE_OK;
}

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    // old fork host (ABI 1.5 to 1.20): its World API sits at other offsets, so every fork call would be the wrong one
    if (api && api->abi_minor >= 5u && api->abi_minor <= 20u) return KEROSENE_UNSUPPORTED_ABI;
    if (!api) return KEROSENE_BAD_ARG;
    if (api->abi_major != KEROSENE_ADDON_ABI_MAJOR) return KEROSENE_UNSUPPORTED_ABI;
    // Fields this addon calls unconditionally. item_set_saved and add_header stay optional (checked at use).
    if (!KEROSENE_API_HAS(api, register_tick) || !KEROSENE_API_HAS(api, menu_create) ||
        !KEROSENE_API_HAS(api, add_toggle) || !KEROSENE_API_HAS(api, add_float) || !KEROSENE_API_HAS(api, add_int) ||
        !KEROSENE_API_HAS(api, add_info) || !KEROSENE_API_HAS(api, log) ||
        !KEROSENE_API_HAS(api, peds_near) || !KEROSENE_API_HAS(api, ped_info) ||
        !KEROSENE_API_HAS(api, ped_fight) || !KEROSENE_API_HAS(api, ped_go_to) ||
        !KEROSENE_API_HAS(api, player_pos))
        return KEROSENE_UNSUPPORTED_ABI;
    sight::g_api = api;
    sight::g_set = sight::Settings{};  // defaults; saved menu values replace them on the next tick
    sight::g_wasOn = false;
    sight::g_summaryAt = 0;
    sight::buildMenu();
    api->register_tick(api->context, sight::onTick, nullptr);
    sight::g_events = 0;
    if (KEROSENE_API_HAS(api, subscribe)) {
        // One subscription per event type; keep both handles so shutdown can drop them.
        sight::g_subDied = api->subscribe(api->context, KEROSENE_EVENT_PLAYER_DIED, sight::onEvent, nullptr);
        sight::g_subOff = api->subscribe(api->context, KEROSENE_EVENT_EFFECTS_OFF, sight::onEvent, nullptr);
        if (sight::g_subDied) sight::g_events = sight::g_subDied;
    }
    sight::logf("stealthsight: Stealth Sight 0.2.0 ready (ABI %u.%u, game %u)", api->abi_major, api->abi_minor,
                api->game_build);
    return KEROSENE_OK;
}

KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown(void) {
    // Restore first, while the API and the game are still ours to call. Calm peds get their own reactions back
    // before the API goes away; the light sources known are forgotten.
    sight::player::stop();
    sight::pairs::stop();
    sight::calm::stop();
    sight::lights::stop();
    sight::core::restoreAll();
    if (sight::g_api && KEROSENE_API_HAS(sight::g_api, unsubscribe)) {
        if (sight::g_subDied) sight::g_api->unsubscribe(sight::g_api->context, sight::g_subDied);
        if (sight::g_subOff) sight::g_api->unsubscribe(sight::g_api->context, sight::g_subOff);
    }
    sight::g_api = nullptr;
    sight::g_events = 0;
    sight::g_subDied = 0;
    sight::g_subOff = 0;
    sight::g_page = 0;
}

}  // extern "C"
