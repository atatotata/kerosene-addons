// SPDX-License-Identifier: GPL-3.0-or-later
// Loot ESP: a standalone Kerosene addon (declares ABI 1.1; header re-vendored from the Kerosene fork's 0.14.2 header,
// ABI 1.6 = stock 1.3 fields + World API tail) for stock Kerosene 0.11.0-alpha and later. It declares and uses only
// stock ABI 1.0/1.1 calls, so both stock hosts (0.14.2-alpha is ABI 1.3) and the fork accept it.
//
// It carries the Loot ESP that used to live in Kerosene's own visuals: the same object-pool walk, loot.txt label rules,
// carry heuristics, marker styles and Tools page. Nothing here includes or links a Kerosene internal header; the only
// Kerosene surface is include/kerosene_addon.h, and the only game surface is the ViceHook SDK.
//
// Scanning is pure memory work and runs on post_job. Ticks only schedule a pass and draw the published snapshot, so a
// frame never pays for the pool walk. Every native call has its own SEH guard; three distinct faults turn every native
// off for the session.
#define NOMINMAX
#include "kerosene_addon.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "game.h"
#include "lootcore.h"
#include "main.h"  // ViceHook SDK: drawRect / drawText / logLine
#include "util.h"

namespace {

const char* const kId = "io.github.atatotata.lootesp";
const char* const kName = "Loot ESP";
const char* const kVersion = "0.1.0";

const KeroseneApiV1* g_api = nullptr;
std::string g_dir;
std::atomic<int> g_gen{0};

struct Settings {
    bool enabled = false;
    int range = 60;
    bool cat[lootcore::CAT_COUNT] = {true, true, true, true, true, true, true};
    bool hideCarried = true;
    bool arrows = false;
    int style = 0;
    int alpha = 60;
    bool showDist = true;
    bool finder = false;
};

Settings g_s;

const char* const kStyleNames[4] = {"Dot", "Corners", "Frame", "Label only"};
const char* const kCatNames[lootcore::CAT_COUNT] = {"Weapon", "Ammo", "Cash", "Drugs", "Pickup", "Container", "Other"};

std::mutex g_snapMu;
lootcore::ScanResult g_snap;
std::atomic<bool> g_scanInFlight{false};
std::atomic<int> g_lastCount{0};
std::atomic<bool> g_jobDone{false};
lootcore::ScanInput g_pending;
bool g_pendingCats[lootcore::CAT_COUNT] = {};

double g_now = 0;
double g_nextScan = 0;
double g_interval = 0.25;
double g_tickMax = 0;
double g_lastMax = 0;
double g_statSince = 0;

KeroItem g_enabledItem = 0;
KeroItem g_finderItem = 0;

double qpcMs() {
    static LARGE_INTEGER freq = {};
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) * 1000.0 / double(freq.QuadPart);
}

float clamp01(float v) { return v < 0.f ? 0.f : v > 1.f ? 1.f : v; }
float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

uint32_t rgba(uint32_t rgb, float alpha) {
    const uint32_t a = uint32_t(clamp01(alpha) * 255.f + 0.5f);
    return (rgb << 8) | a;
}

void notify(const std::string& s) {
    if (g_api) g_api->notify(g_api->context, s.c_str());
}
void logInfo(const std::string& s) {
    if (g_api) g_api->log(g_api->context, KEROSENE_LOG_INFO, s.c_str());
}

void clearSnapshot() {
    std::lock_guard<std::mutex> lock(g_snapMu);
    g_snap.items.clear();
    g_snap.markers.clear();
}

// ---- settings callbacks ------------------------------------------------------------------------
void KEROSENE_CALL onEnabled(void*, int32_t v) {
    g_s.enabled = v != 0;
    g_nextScan = 0;
}
void KEROSENE_CALL onRange(void*, int32_t v) {
    g_s.range = std::max(20, std::min(200, int(v)));
    g_nextScan = 0;
}
void KEROSENE_CALL onStyle(void*, int32_t v) { g_s.style = std::max(0, std::min(3, int(v))); }
void KEROSENE_CALL onAlpha(void*, int32_t v) { g_s.alpha = std::max(20, std::min(100, int(v))); }
void KEROSENE_CALL onCat(void* user, int32_t v) {
    const intptr_t index = reinterpret_cast<intptr_t>(user);
    if (index >= 0 && index < lootcore::CAT_COUNT) g_s.cat[index] = v != 0;
    g_nextScan = 0;
}
void KEROSENE_CALL onHideCarried(void*, int32_t v) {
    g_s.hideCarried = v != 0;
    g_nextScan = 0;
}
void KEROSENE_CALL onArrows(void*, int32_t v) { g_s.arrows = v != 0; }
void KEROSENE_CALL onDistance(void*, int32_t v) { g_s.showDist = v != 0; }
void KEROSENE_CALL onFinder(void*, int32_t v) {
    g_s.finder = v != 0;
    g_nextScan = 0;
}

void KEROSENE_CALL statusText(void*, char* out, uint32_t cap) {
    if (!out || !cap) return;
    if (!g_s.enabled && !g_s.finder) {
        std::snprintf(out, cap, "Off");
        return;
    }
    std::lock_guard<std::mutex> lock(g_snapMu);
    if (g_snap.state < 0) {
        std::snprintf(out, cap, "Unavailable: %s", g_snap.why.c_str());
        return;
    }
    const int items = int(g_snap.items.size());
    const int markers = int(g_snap.markers.size());
    const double m = std::max(g_lastMax, g_tickMax);
    if (g_s.finder)
        std::snprintf(out, cap, "%d objects, %d loot%s", markers, items,
                      m > 0.01 ? util::fmt("  (max tick %.2f ms)", m).c_str() : "");
    else
        std::snprintf(out, cap, "%d shown%s", items, m > 0.01 ? util::fmt("  (max tick %.2f ms)", m).c_str() : "");
}

void KEROSENE_CALL modelListText(void*, char* out, uint32_t cap) {
    if (!out || !cap) return;
    std::snprintf(out, cap, "%zu names", lootcore::nameCount());
}

// ---- the scan job ------------------------------------------------------------------------------
void KEROSENE_CALL scanJob(void*) {
    const int gen = g_gen.load();
    lootcore::ScanResult result;
    lootcore::scan(g_pending, g_pendingCats, &result);
    const int count = int(result.items.size() + result.markers.size());
    if (gen == g_gen.load()) {
        {
            std::lock_guard<std::mutex> lock(g_snapMu);
            g_snap = std::move(result);
        }
        g_lastCount.store(count);
        g_jobDone.store(true);
    }
    g_scanInFlight.store(false);
}

// ---- Tools actions -----------------------------------------------------------------------------
void KEROSENE_CALL logNearbyAction(void*) {
    Vec3 me;
    uint64_t a = 0, b = 0;
    if (!game::player(&me, &a, &b)) {
        notify("Loot ESP: no player character yet");
        return;
    }
    std::string err;
    lootcore::loadList(g_dir, &err);
    const std::vector<std::string> lines = lootcore::logNearby(me, 200.f, 30);
    for (const std::string& line : lines) logInfo(line);
    if (lines.size() <= 1)
        notify(lines.empty() ? "Loot ESP: the log is empty" : lines[0]);
    else
        notify(util::fmt("Loot ESP: logged %d nearby objects", int(lines.size()) - 1));
}

void KEROSENE_CALL logLookingAction(void*) {
    Vec3 me;
    uint64_t a = 0, b = 0;
    if (!game::player(&me, &a, &b)) {
        notify("Loot ESP: no player character yet");
        return;
    }
    uint64_t target[2] = {};
    const int faults = game::faultCount();
    if (!game::interactionTarget(0, target)) {
        if (game::faultCount() != faults)
            notify("Loot ESP: the interaction target native faulted (off for this session)");
        else
            notify("Loot ESP: nothing targeted");
        return;
    }
    if (target[0] == 0 && target[1] == 0) {
        notify("Loot ESP: nothing targeted");
        return;
    }
    const int model = game::entityModel(target[0], target[1]);
    const std::string line = lootcore::logLooking(me, a, b, target, model);
    logInfo(line);
    notify("Loot ESP: wrote what you are looking at to the log");
}

// ---- drawing -----------------------------------------------------------------------------------
void drawLabel(const std::string& text, float x, float y, float size, uint32_t colour, bool outline) {
    if (outline) drawText(text.c_str(), x + 0.0012f, y + 0.0012f, size, 0x00000080u, 1);
    drawText(text.c_str(), x, y, size, colour, 1);
}

void drawEdgeMarker(const Vec3& world, uint32_t rgb, float alpha, const std::string& text) {
    Vec3 cam, rot;
    float fov = 50.f;
    if (!game::camera(&cam, &rot, &fov)) return;
    const float k = game::rotRadians() ? 1.f : 0.017453292519943295f;
    const float yaw = rot.z * k;
    const float dx = world.x - cam.x, dy = world.y - cam.y;
    const float rel = std::atan2(dx, dy) - yaw;
    float x = 0.5f + std::sin(rel) * 0.45f;
    float y = 0.5f - std::cos(rel) * 0.42f;
    x = clampf(x, 0.03f, 0.97f);
    y = clampf(y, 0.05f, 0.95f);
    const uint32_t c = rgba(rgb, alpha);
    drawRect(x - 0.008f, y - 0.004f, 0.016f, 0.006f, c);
    drawRect(x - 0.004f, y - 0.008f, 0.008f, 0.005f, c);
    drawRect(x - 0.002f, y - 0.011f, 0.004f, 0.004f, c);
    drawLabel(text, x, y + 0.004f, 0.010f, c, true);
}

void drawLootMarker(const lootcore::Item& it) {
    float sx = 0, sy = 0;
    const float dist = std::max(0.f, it.dist);
    const float fade = 1.f - 0.55f * dist / std::max(20.f, float(g_s.range));
    float a = clamp01(fade) * float(g_s.alpha) / 100.f;
    if (it.looted) a *= 0.5f;
    const uint32_t rgb = it.looted ? 0xb0b0b0u : it.colour;
    if (!game::worldToScreen(it.pos, &sx, &sy)) {
        if (g_s.arrows)
            drawEdgeMarker(it.pos, rgb, clamp01(fade) * float(g_s.alpha) / 100.f * 0.9f,
                           g_s.showDist ? it.text : it.shortText);
        return;
    }
    const uint32_t c = rgba(rgb, a);
    const float hx = 0.0035f, hy = 0.0050f;
    const float tx = 0.0010f, ty = 0.0015f;
    const float lx = hx * 0.66f, ly = hy * 0.66f;
    auto seg = [](float x, float y, float w, float h, uint32_t col) { drawRect(x, y, w, h, col); };

    if (g_s.style == 1) {
        auto ticks = [&](float ox, float oy, uint32_t col) {
            const float x0 = sx - hx - ox, x1 = sx + hx + ox;
            const float y0 = sy - hy - oy, y1 = sy + hy + oy;
            seg(x0, y0, lx, ty, col);
            seg(x0, y1 - ty, lx, ty, col);
            seg(x1 - lx, y0, lx, ty, col);
            seg(x1 - lx, y1 - ty, lx, ty, col);
            seg(x0, y0, tx, ly, col);
            seg(x1 - tx, y0, tx, ly, col);
            seg(x0, y1 - ly, tx, ly, col);
            seg(x1 - tx, y1 - ly, tx, ly, col);
        };
        ticks(0.0010f, 0.0015f, 0x00000080u);
        ticks(0.f, 0.f, c);
    } else if (g_s.style == 2) {
        auto frame = [&](float ox, float oy, uint32_t col) {
            seg(sx - hx - ox, sy - hy - oy, hx * 2 + 2 * ox, ty, col);
            seg(sx - hx - ox, sy + hy + oy - ty, hx * 2 + 2 * ox, ty, col);
            seg(sx - hx - ox, sy - hy - oy, tx, hy * 2 + 2 * oy, col);
            seg(sx + hx + ox - tx, sy - hy - oy, tx, hy * 2 + 2 * oy, col);
        };
        frame(0.0010f, 0.0015f, 0x00000080u);
        frame(0.f, 0.f, c);
    } else if (g_s.style == 0) {
        seg(sx - 0.0028f, sy - 0.0040f, 0.0056f, 0.0080f, 0x00000080u);
        seg(sx - 0.0014f, sy - 0.0020f, 0.0028f, 0.0040f, c);
    }  // style 3: label only

    const std::string& text = g_s.showDist ? it.text : it.shortText;
    const float size = 0.0115f;
    const float cy = sy + hy + 0.004f + size * 0.6f;
    drawLabel(text, sx, cy, size, c, true);
}

void drawFinderMarker(const lootcore::Marker& m) {
    float sx = 0, sy = 0;
    if (!game::worldToScreen(m.pos, &sx, &sy)) {
        if (g_s.arrows) drawEdgeMarker(m.pos, m.colour, 0.85f, m.text);
        return;
    }
    const uint32_t c = rgba(m.colour, 0.85f);
    drawRect(sx - 0.0016f, sy - 0.0024f, 0.0032f, 0.0048f, c);
    const float size = 0.0100f;
    drawLabel(m.text, sx, sy + 0.0038f + size * 0.6f, size, c, true);
}

void drawOverlay() {
    const uint32_t state = g_api ? g_api->get_state(g_api->context) : 0;
    if (state & (KEROSENE_STATE_CLEAN_MODE | KEROSENE_STATE_HIDDEN_FROM_CAPTURE)) return;
    std::lock_guard<std::mutex> lock(g_snapMu);
    if (g_s.finder)
        for (const lootcore::Marker& m : g_snap.markers) drawFinderMarker(m);
    if (g_s.enabled)
        for (const lootcore::Item& it : g_snap.items) drawLootMarker(it);
}

// ---- tick --------------------------------------------------------------------------------------
void KEROSENE_CALL onTick(void*, double dt) {
    const double t0 = qpcMs();
    g_now += dt;
    game::updateAspect();
    const bool active = g_s.enabled || g_s.finder;
    if (!active) {
        {
            std::lock_guard<std::mutex> lock(g_snapMu);
            if (!g_snap.items.empty() || !g_snap.markers.empty()) {
                g_snap.items.clear();
                g_snap.markers.clear();
            }
        }
        g_jobDone.store(false);
        g_nextScan = 0;
        g_interval = 0.25;
        g_tickMax = 0;
        return;
    }

    Vec3 me;
    uint64_t a = 0, b = 0;
    const bool havePlayer = game::player(&me, &a, &b);
    if (havePlayer) game::learnCamera(me);

    if (havePlayer && !g_scanInFlight.load()) {
        if (g_jobDone.exchange(false)) {
            g_interval = g_lastCount.load() > 0 ? 0.25 : 1.0;
            g_nextScan = g_now + g_interval;
        }
        if (g_now >= g_nextScan) {
            g_pending.at = me;
            g_pending.range = float(g_s.range);
            g_pending.finder = g_s.finder;
            g_pending.hideCarried = g_s.hideCarried;
            g_pending.showDist = g_s.showDist;
            for (int i = 0; i < lootcore::CAT_COUNT; ++i) g_pendingCats[i] = g_s.cat[i];
            g_scanInFlight.store(true);
            g_jobDone.store(false);
            if (g_api->post_job(g_api->context, "loot esp scan", scanJob, nullptr) != KEROSENE_OK) {
                g_scanInFlight.store(false);
                g_nextScan = g_now + 0.5;
            } else {
                g_nextScan = g_now + g_interval;
            }
        }
    }

    drawOverlay();

    const double ms = qpcMs() - t0;
    if (ms > g_tickMax) g_tickMax = ms;
    if (!g_statSince) g_statSince = g_now;
    if (g_now - g_statSince >= 30.0) {
        g_lastMax = g_tickMax;
        g_statSince = g_now;
        g_tickMax = 0;
    }
}

void KEROSENE_CALL onEvent(void*, const KeroEventV1* event) {
    if (!event || event->type != KEROSENE_EVENT_EFFECTS_OFF) return;
    g_s.enabled = false;
    g_s.finder = false;
    if (g_api) {
        if (g_enabledItem) g_api->item_set_toggle(g_api->context, g_enabledItem, 0);
        if (g_finderItem) g_api->item_set_toggle(g_api->context, g_finderItem, 0);
    }
    clearSnapshot();
    g_nextScan = 0;
}

// ---- menu --------------------------------------------------------------------------------------
void buildMenus() {
    const KeroMenu main = g_api->menu_create(g_api->context, "Loot ESP");
    const KeroMenu tools = g_api->menu_create(g_api->context, "Tools");

    g_enabledItem = g_api->add_toggle(
        g_api->context, main, "Loot ESP",
        "A small marker and a label over weapon pickups and the props listed in the addon's loot.txt, around you. "
        "Nothing is scanned while this is off.",
        g_s.enabled ? 1 : 0, onEnabled, nullptr);
    g_api->item_set_saved(g_api->context, g_enabledItem, 1);

    const KeroItem rangeItem = g_api->add_int(
        g_api->context, main, "Loot range",
        "Only loot within this distance is drawn. The nearest 40 matches are checked against the game.", g_s.range, 20,
        200, 10, "%d m", onRange, nullptr);
    g_api->item_set_saved(g_api->context, rangeItem, 1);

    const KeroItem styleItem = g_api->add_list(
        g_api->context, main, "Marker style",
        "Dot: a small filled square. Corners: short ticks at the box corners. Frame: the full box. Label only: no "
        "marker.",
        kStyleNames, 4, g_s.style, onStyle, nullptr);
    g_api->item_set_saved(g_api->context, styleItem, 1);

    const KeroItem alphaItem = g_api->add_int(
        g_api->context, main, "Marker opacity",
        "How solid the loot marker and its label are drawn (multiplied into the overall opacity).", g_s.alpha, 20, 100,
        10, "%d %%", onAlpha, nullptr);
    g_api->item_set_saved(g_api->context, alphaItem, 1);

    const KeroItem hideLooted = g_api->add_info(
        g_api->context, main, "Hide looted containers", "unavailable: needs a game call that crashed this build.",
        [](void*, char* out, uint32_t cap) {
            if (out && cap) std::snprintf(out, cap, "unavailable (faulted)");
        },
        nullptr);
    g_api->item_set_badge(g_api->context, hideLooted, KEROSENE_BADGE_NA);
    const KeroItem greyLooted = g_api->add_info(
        g_api->context, main, "Grey out instead of hide", "unavailable: needs the same game call.",
        [](void*, char* out, uint32_t cap) {
            if (out && cap) std::snprintf(out, cap, "unavailable (faulted)");
        },
        nullptr);
    g_api->item_set_badge(g_api->context, greyLooted, KEROSENE_BADGE_NA);

    const KeroItem carriedItem = g_api->add_toggle(
        g_api->context, main, "Hide items on me",
        "Pure-memory check: hide objects within 1.2 m of the player, and objects that moved since the last pass (items "
        "on other peds or vehicles). The Object Finder is not filtered.",
        g_s.hideCarried ? 1 : 0, onHideCarried, nullptr);
    g_api->item_set_saved(g_api->context, carriedItem, 1);

    const KeroItem arrowsItem = g_api->add_toggle(
        g_api->context, main, "Off-screen arrows",
        "Loot and finder objects behind you or off screen get a marker at the screen edge.", g_s.arrows ? 1 : 0,
        onArrows, nullptr);
    g_api->item_set_saved(g_api->context, arrowsItem, 1);

    const KeroItem distItem = g_api->add_toggle(
        g_api->context, main, "Show distance", "Label loot with \"name  NN m\", or just the name.",
        g_s.showDist ? 1 : 0, onDistance, nullptr);
    g_api->item_set_saved(g_api->context, distItem, 1);

    g_api->add_info(g_api->context, main, "Status", "What the Loot ESP is doing now.", statusText, nullptr);

    static const char* const catDesc[lootcore::CAT_COUNT] = {
        "Weapon pickups (objects on a weapon model): orange.",
        "Ammo pickups: amber.",
        "Cash and money props: green.",
        "Drugs props: magenta.",
        "Props the name calls a pickup: cyan.",
        "Things to loot, like bags and boxes: gold.",
        "Anything else in loot.txt: white."};
    for (int i = 0; i < lootcore::CAT_COUNT; ++i) {
        const KeroItem item = g_api->add_toggle(g_api->context, main, kCatNames[i], catDesc[i],
                                                g_s.cat[i] ? 1 : 0, onCat, reinterpret_cast<void*>(intptr_t(i)));
        g_api->item_set_saved(g_api->context, item, 1);
    }

    g_api->add_link(g_api->context, main, "Tools", "Logging, the object finder and the loot.txt model list.", tools);

    g_api->add_action(g_api->context, tools, "Log nearby objects",
                      "Writes the 30 nearest objects in the game's object pool to ViceHook.log: model hash, weapon or "
                      "not, distance, position relative to the player, vtable RVA, the +0x30 type byte and its loot.txt "
                      "label. Use it to find hashes to add to loot.txt.",
                      logNearbyAction, nullptr);
    g_api->add_action(g_api->context, tools, "Log what I'm looking at",
                      "Logs the entity under your crosshair (GET_PLAYER_INTERACTION_TARGET_ENTITY): handle, model id, "
                      "archetype hash, distance, line of sight and its loot.txt label.",
                      logLookingAction, nullptr);
    g_finderItem = g_api->add_toggle(
        g_api->context, tools, "Object Finder",
        "A dot and the 64-bit model hash of every object in range (not just loot.txt matches), so you can read hashes "
        "off the screen and add them to loot.txt. Works with Loot ESP off.",
        g_s.finder ? 1 : 0, onFinder, nullptr);
    g_api->item_set_saved(g_api->context, g_finderItem, 1);
    g_api->add_info(g_api->context, tools, "Model List",
                    "Names in the addon's loot.txt (name or 0xHASH, |label, |category).", modelListText, nullptr);
}

void resetRuntime() {
    g_gen.fetch_add(1);
    g_s = Settings{};
    g_pending = lootcore::ScanInput{};
    for (bool& c : g_pendingCats) c = false;
    g_now = 0;
    g_nextScan = 0;
    g_interval = 0.25;
    g_tickMax = 0;
    g_lastMax = 0;
    g_statSince = 0;
    g_lastCount.store(0);
    g_jobDone.store(false);
    g_scanInFlight.store(false);
    g_enabledItem = 0;
    g_finderItem = 0;
    clearSnapshot();
}

}  // namespace

// ---- exports -----------------------------------------------------------------------------------
extern "C" KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    if (!out) return KEROSENE_BAD_ARG;
    std::memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    out->abi_minor = 1u;  // explicit: the header is fork ABI 1.6; this addon needs only stock ABI 1.1
    out->flags = 0;
    std::snprintf(out->id, sizeof(out->id), "%s", kId);
    std::snprintf(out->name, sizeof(out->name), "%s", kName);
    std::snprintf(out->version, sizeof(out->version), "%s", kVersion);
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    if (!api) return KEROSENE_BAD_ARG;
    // The vendored header describes fork ABI 1.6 (stock 1.3 fields + World API tail); a stock host passes its shorter
    // official table. Require only the fields this addon uses (all stock ABI 1.0/1.1), up to item_set_saved.
    if (api->abi_major != KEROSENE_ADDON_ABI_MAJOR ||
        api->size < offsetof(KeroseneApiV1, item_set_saved) + sizeof(api->item_set_saved))
        return KEROSENE_UNSUPPORTED_ABI;
    if (!KEROSENE_API_HAS(api, item_set_saved) || !KEROSENE_API_HAS(api, get_state) ||
        !KEROSENE_API_HAS(api, get_data_dir) || !KEROSENE_API_HAS(api, subscribe) || !KEROSENE_API_HAS(api, add_info))
        return KEROSENE_UNSUPPORTED_ABI;

    g_api = api;
    resetRuntime();

    char dir[512] = {};
    if (api->get_data_dir(api->context, dir, sizeof(dir)) != KEROSENE_OK) {
        g_api = nullptr;
        return KEROSENE_ERROR;
    }
    g_dir = dir;
    lootcore::ensureListFile(g_dir);
    std::string err;
    const bool loaded = lootcore::loadList(g_dir, &err);

    buildMenus();
    api->register_tick(api->context, onTick, nullptr);
    api->subscribe(api->context, KEROSENE_EVENT_EFFECTS_OFF, onEvent, nullptr);
    api->log(api->context, KEROSENE_LOG_INFO,
             util::fmt("Loot ESP %s ready (ABI %u.%u); loot.txt: %s", kVersion, api->abi_major, api->abi_minor,
                       loaded ? util::fmt("%zu names", lootcore::nameCount()).c_str() : err.c_str())
                 .c_str());
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown(void) {
    g_gen.fetch_add(1);
    g_api = nullptr;
    g_scanInFlight.store(false);
    clearSnapshot();
}
