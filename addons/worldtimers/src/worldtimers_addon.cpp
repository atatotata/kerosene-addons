// World Timers - a standalone Kerosene addon that resets the game's open-world cooldown timers on request:
//   - gang hideout respawn timers,
//   - the vehicle-fence sale cooldown and its daily cap,
//   - vendor restock timers,
//   - or all of them ("Reset All Open-World Timers").
//
// The work happens in Kerosene's World API call `world_timers_reset` (fork World API 1.6 field, appended after `item_give`; the fork header is now ABI 1.21 overall but the call's contract is unchanged), which
// this addon reaches through the public addon API only. The addon itself is one translation unit: no native calls,
// no game addresses, nothing runs on its own (every row is a manual action, one post_job worker job at a time).
//
// NOT FUNCTIONAL YET: Kerosene's backend for that call (src/worldtimers.cpp in the Kerosene fork) has no timer
// address, offset or signature mapped for game build 1.0.2.1 (build 1794606036). The call answers KEROSENE_ERROR
// (negated) and touches nothing, so every action here reports "0 timers reset; timer map not available for this game
// build" and the Status row says so. A later live-session discovery pass fills in the backend's timer table; the
// addon then works unchanged.
//
// Hosts:
//   - custom Kerosene fork with the World API 1.6 field (fork ABI 1.21, KEROSENE_ADDON_ABI_MINOR 21): the call exists, actions are posted to
//     the worker fiber and their result is shown in the Status row, a notification and a throttled log line.
//   - stock Kerosene (0.14.5-alpha and other upstream builds: addon ABI minor 3) or an older fork: this addon reports addon ABI 1.1 (the oldest table it needs:
//     menu_create, add_info, add_action, post_job, register_tick, notify, log), so it still loads there; the
//     `world_timers_reset` field is missing, KEROSENE_API_HAS(api, world_timers_reset) is false, and every action
//     only says it needs Kerosene World API 1.6. The pointer is never touched on such a host.
#include "kerosene_addon.h"

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

constexpr const char* kAddonId = "io.github.atatotata.worldtimers";
constexpr const char* kAddonName = "World Timers";
constexpr const char* kAddonVersion = "0.1.0";

// The mask bits of world_timers_reset (fixed by the fork World API 1.5; unchanged in 1.6).
constexpr uint32_t kHideouts = 1u;  // gang hideout respawn timers
constexpr uint32_t kFences = 2u;    // vehicle-fence sale cooldown + daily cap
constexpr uint32_t kVendors = 4u;   // vendor restock timers
constexpr uint32_t kAll = kHideouts | kFences | kVendors;

// What the Status row shows. Written and read on the UI fiber only.
enum class State { kPending, kUnmapped, kDone, kFailed };

const KeroseneApiV1* g_api = nullptr;  // the host's table; nullptr once shut down
bool g_supported = false;              // the host's table has world_timers_reset (fork World API 1.6 field)

// Shared with the worker job (post_job). At most one job is in flight: g_busy stays true from the click until the
// tick has shown the job's result.
std::atomic<bool> g_busy{false};
std::atomic<bool> g_hasResult{false};
std::atomic<uint32_t> g_jobMask{0};
std::atomic<int32_t> g_jobResult{0};

// UI-fiber state: the last action's outcome, for the Status row and the duplicate-log throttle.
State g_state = State::kPending;
const char* g_lastAction = "";
int32_t g_lastCount = 0;
std::string g_lastLog;
double g_lastLogAt = -1e9;

double secondsNow() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// One log line; the same text again within 5 s is dropped (notifications are always shown: the user asked).
void logLine(int32_t level, const char* text) {
    if (!g_api) return;
    const double now = secondsNow();
    if (g_lastLog == text && now - g_lastLogAt < 5.0) return;
    g_lastLog = text;
    g_lastLogAt = now;
    g_api->log(g_api->context, level, text);
}

// The worker job: the one place world_timers_reset is called. It runs off the UI fiber; stores the result for the
// tick, which notifies and logs it. g_busy is cleared by the tick once the result has been shown.
void KEROSENE_CALL resetJob(void*) {
    const KeroseneApiV1* api = g_api;
    const uint32_t mask = g_jobMask.load();
    int32_t r = -KEROSENE_ERROR;
    // KEROSENE_API_HAS is the gate: on a host without the field (stock 0.14.5-alpha, ABI minor 3) the pointer is never
    // touched. post_job is only reached when init found the field, so the check is true here on supported hosts.
    if (api && KEROSENE_API_HAS(api, world_timers_reset)) r = api->world_timers_reset(api->context, mask);
    g_jobResult.store(r);
    g_hasResult.store(true);
}

// Called on the UI fiber when an action row is pressed (KeroActionFn). Posts one worker job for `mask`; never calls
// the World API from here. Only one job in flight; nothing is posted on a host without the call.
void startAction(const char* action, uint32_t mask) {
    if (!g_api) return;
    char buf[256];
    if (!g_supported) {
        std::snprintf(buf, sizeof buf,
                      "World Timers: %s: needs Kerosene World API 1.6 (world_timers_reset); not available on this host",
                      action);
        g_api->notify(g_api->context, buf);
        logLine(KEROSENE_LOG_WARNING, buf);
        return;
    }
    if (g_busy.exchange(true)) {
        std::snprintf(buf, sizeof buf, "World Timers: a reset is already running; %s was not queued", action);
        g_api->notify(g_api->context, buf);
        logLine(KEROSENE_LOG_WARNING, buf);
        return;
    }
    g_jobMask.store(mask);
    g_hasResult.store(false);
    g_lastAction = action;
    if (g_api->post_job(g_api->context, "WorldTimers reset", resetJob, nullptr) != KEROSENE_OK) {
        g_busy.store(false);
        std::snprintf(buf, sizeof buf, "World Timers: %s could not be queued (job queue full); try again", action);
        g_api->notify(g_api->context, buf);
        logLine(KEROSENE_LOG_WARNING, buf);
    }
}

void KEROSENE_CALL onResetHideouts(void*) { startAction("Reset Gang Hideout Timers", kHideouts); }
void KEROSENE_CALL onResetFences(void*) { startAction("Reset Vehicle Fence Timers", kFences); }
void KEROSENE_CALL onResetVendors(void*) { startAction("Reset Vendor Timers", kVendors); }
void KEROSENE_CALL onResetAll(void*) { startAction("Reset All Open-World Timers", kAll); }

const char* resultName(int32_t code) {
    switch (code) {
    case KEROSENE_ERROR: return "error";
    case KEROSENE_BAD_ARG: return "bad argument";
    case KEROSENE_NOT_ACTIVE: return "addon not active";
    case KEROSENE_NOT_IN_JOB: return "not called from a worker job";
    default: return "unknown error";
    }
}

// Shows the worker job's result: Status row state, one notification and one (throttled) log line. UI fiber.
void showResult() {
    if (!g_hasResult.exchange(false)) return;
    const int32_t r = g_jobResult.load();
    const char* action = g_lastAction;
    char buf[256];
    int32_t level = KEROSENE_LOG_INFO;
    if (r >= 0) {
        g_lastCount = r;
        if (r == 0) {
            // A mapped backend with nothing to clear answers 0 too; the backend logs which case it was.
            g_state = State::kDone;
            std::snprintf(buf, sizeof buf, "World Timers: %s: 0 timers reset", action);
        } else {
            g_state = State::kDone;
            std::snprintf(buf, sizeof buf, "World Timers: %s: reset %d timer%s", action, static_cast<int>(r),
                          r == 1 ? "" : "s");
        }
    } else {
        const int32_t code = -r;
        if (code == KEROSENE_ERROR) {
            // What the inert backend on game build 1.0.2.1 answers today: the timer map does not exist yet, so
            // nothing was touched. Do not claim success.
            g_state = State::kUnmapped;
            level = KEROSENE_LOG_WARNING;
            std::snprintf(buf, sizeof buf, "World Timers: %s: 0 timers reset; timer map not available for this game build",
                          action);
        } else {
            g_state = State::kFailed;
            level = KEROSENE_LOG_WARNING;
            std::snprintf(buf, sizeof buf, "World Timers: %s failed (%s); 0 timers reset", action, resultName(code));
        }
    }
    if (g_api) {
        g_api->notify(g_api->context, buf);
        logLine(level, buf);
    }
}

// Kerosene calls this every frame on the UI fiber. While the job is still running (busy, no result yet) it does
// nothing; once the worker has left a result, it is shown and the one in-flight slot becomes free again.
void KEROSENE_CALL onTick(void*, double) {
    if (!g_busy.load() || !g_hasResult.load()) return;
    showResult();
    g_busy.store(false);
}

// Status row text; Kerosene calls it each time the row is drawn, so keep it quick. UI fiber.
void KEROSENE_CALL statusText(void*, char* out, uint32_t capacity) {
    if (!out || capacity == 0) return;
    char buf[160];
    if (!g_api) {
        std::snprintf(buf, sizeof buf, "Addon not active");
    } else if (!g_supported) {
        std::snprintf(buf, sizeof buf, "Needs Kerosene World API 1.6 (world_timers_reset)");
    } else {
        switch (g_state) {
        case State::kPending: std::snprintf(buf, sizeof buf, "Actions available; timer map pending"); break;
        case State::kUnmapped: std::snprintf(buf, sizeof buf, "Timer map not available for this game build"); break;
        case State::kDone:
            std::snprintf(buf, sizeof buf, "Last reset: %d timer%s", static_cast<int>(g_lastCount),
                          g_lastCount == 1 ? "" : "s");
            break;
        case State::kFailed: std::snprintf(buf, sizeof buf, "Last reset failed; see the log"); break;
        }
    }
    std::snprintf(out, capacity, "%s", buf);
}

// The page is created once, when the addon starts. `page` is "World Timers".
void buildMenu(const KeroseneApiV1* api) {
    const KeroMenu page = api->menu_create(api->context, "World Timers");
    if (!page) return;
    api->add_info(api->context, page, "Status",
                  "Timer map for this game build and the result of the last reset. The backend is not mapped yet: "
                  "actions reset nothing until timer discovery is done.",
                  statusText, nullptr);
    api->add_action(api->context, page, "Reset Gang Hideout Timers",
                    "Reset the gang hideout respawn timers so the hideouts can be hit again.", onResetHideouts, nullptr);
    api->add_action(api->context, page, "Reset Vehicle Fence Timers",
                    "Reset the vehicle-fence sale cooldown and its daily cap.", onResetFences, nullptr);
    api->add_action(api->context, page, "Reset Vendor Timers", "Reset the vendor restock timers.", onResetVendors,
                    nullptr);
    api->add_action(api->context, page, "Reset All Open-World Timers",
                    "Reset gang hideout, vehicle fence and vendor timers together (mask 1|2|4).", onResetAll, nullptr);
}

}  // namespace

extern "C" {

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    if (!out) return KEROSENE_BAD_ARG;
    // Deliberately ABI 1.1, not KEROSENE_ADDON_ABI_MINOR from the header (12 in the fork header now): this addon's
    // own rows use no newer table field, and reporting 1.1 keeps it loadable on stock Kerosene 0.14.5-alpha and older.
    // The World API 1.6 field it wants is feature-detected with KEROSENE_API_HAS (which checks api->size against the field offset) in init and the job.
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    out->abi_minor = 1u;
    out->flags = 0;
    std::snprintf(out->id, sizeof out->id, "%s", kAddonId);
    std::snprintf(out->name, sizeof out->name, "%s", kAddonName);
    std::snprintf(out->version, sizeof out->version, "%s", kAddonVersion);
    return KEROSENE_OK;
}

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    // old fork host (ABI 1.5 to 1.20): its World API sits at other offsets, so every fork call would be the wrong one
    if (api && api->abi_minor >= 5u && api->abi_minor <= 20u) return KEROSENE_UNSUPPORTED_ABI;
    if (!api || api->abi_major != KEROSENE_ADDON_ABI_MAJOR) return KEROSENE_UNSUPPORTED_ABI;
    if (!KEROSENE_API_HAS(api, menu_create) || !KEROSENE_API_HAS(api, add_info) || !KEROSENE_API_HAS(api, add_action) ||
        !KEROSENE_API_HAS(api, post_job) || !KEROSENE_API_HAS(api, register_tick) || !KEROSENE_API_HAS(api, notify) ||
        !KEROSENE_API_HAS(api, log))
        return KEROSENE_UNSUPPORTED_ABI;

    g_api = api;
    g_supported = KEROSENE_API_HAS(api, world_timers_reset) != 0;
    g_busy.store(false);
    g_hasResult.store(false);
    g_jobMask.store(0);
    g_jobResult.store(0);
    g_state = State::kPending;
    g_lastAction = "";
    g_lastCount = 0;
    g_lastLog.clear();
    g_lastLogAt = -1e9;

    buildMenu(api);
    api->register_tick(api->context, onTick, nullptr);

    if (g_supported)
        logLine(KEROSENE_LOG_INFO, "worldtimers: World Timers addon ready (World API 1.6 world_timers_reset present)");
    else
        logLine(KEROSENE_LOG_WARNING,
                "worldtimers: needs Kerosene World API 1.6 (world_timers_reset); actions stay unavailable on this host");
    return KEROSENE_OK;
}

KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown(void) {
    g_api = nullptr;
    g_supported = false;
    g_busy.store(false);
    g_hasResult.store(false);
    g_lastLog.clear();
}

}  // extern "C"
