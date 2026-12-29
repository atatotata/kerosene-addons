// MapEsp.asi - Map ESP as a standalone Kerosene addon, for stock Kerosene 0.14.5-alpha and later (ABI 1.1; also
// still loads on 0.11.0-alpha+). Built against the fork addon header (stock 1.3 table + fork World API tail, fork ABI
// minor 21) and the ViceHook 0.33.0 SDK; the addon itself still reports ABI 1.1 - see kerosene_addon_info below.
// Ported from Kerosene's src/mapesp.cpp and src/mapesp_link.h (MIT, (c) 2026 ACDevkit and the Kerosene
// contributors) and reworked against the public addon API. See THIRD-PARTY.md.
//
// Data: Open GTA 6 Map by fbritoferreira, https://fbritoferreira.github.io/gta6/ - CC BY 4.0, and the gtadb.org
// contributors (CC BY 4.0). A mapmarkers.txt in this addon's data folder uses group|kind|x|y|type|name; the optional
// 7th field (a source id) is read and ignored. X/Y are already game-world coordinates. When MapContrib's own file is
// newer (or larger) and has more than 1,000 valid markers, that one is used instead; this matches what the core's
// local Map ESP does with a newer addon-supplied file.
//
// This addon carries the feature without any core patch: it exports the three addon entry points, uses the addon API
// for its menu and saved values, calls the game through the ViceHook SDK natives (every call behind its own SEH guard
// with a session kill switch), and draws the 3D overlay itself with ViceHook's drawRect/drawText from its tick.
//
// Everything is off by default. The scan is a bounded 2D loop over the loaded markers every 500 ms, split into
// ~0.3 ms slices; it never walks game memory. Loading and the 5 s candidate-file sweep run on post_job workers (no
// natives there). Ground height is not asked for: the player's Z + 1 m is used, so no risky native call is needed.
//
// Auto-Collect (off by default): nearby collectible markers are given to the player's inventory through the Kerosene
// World API fork's item_give, called on a post_job worker only. That API entry point exists only in the fork; on stock
// Kerosene 0.14.5-alpha the addon still loads (it keeps reporting ABI 1.1) and the option is inert. Item hashes come from
// collect_items.inc (generated from the fork's data/items.txt by tools/gen_collect_items.py).
#define NOMINMAX
#include "kerosene_addon.h"

#include "main.h"          // ViceHook SDK: drawRect, drawText, exports
#include "nativecaller.h"  // ViceHook SDK: vh::invoke

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <unordered_set>
#include <vector>

namespace {

#include "collect_items.inc"

const KeroseneApiV1* g_api = nullptr;

// ---- groups, styles ---------------------------------------------------------------------------
enum Group { G_LOOT, G_COLLECTIBLE, G_WEAPON, G_ACTIVITY, G_OTHER, G_COUNT };
const uint32_t kGroupColours[G_COUNT] = {0xffd040u, 0x40e0ffu, 0xff7406u, 0x80ff80u, 0xc0c0c0u};
const char* const kGroupNames[G_COUNT] = {"Loot", "Collectible", "Weapon", "Activity", "Other"};
const char* const kGroupKeys[G_COUNT] = {"loot", "collectible", "weapon", "activity", "other"};

// The hashes Visuals' kBlipStyles exposes, in the same order. Only styles seen drawing in game are offered.
const char* const kBlipStyleNames[] = {
    "blip_style_friendly", "blip_style_cop_persistent", "blip_style_heat_vehicle", "blip_style_companion", "blip_style_dead",
    "blip_style_investigation", "blip_style_temporary_vehicle", "blip_style_objective", "blip_style_mission", "blip_style_activity",
    "blip_style_safehouse", "blip_style_store", "blip_style_personal_vehicle", "blip_style_waypoint"};
constexpr int kBlipStyleCount = int(sizeof(kBlipStyleNames) / sizeof(kBlipStyleNames[0]));
enum BlipStyle { BS_FRIENDLY = 0, BS_COP, BS_HEAT, BS_COMPANION, BS_DEAD, BS_INVESTIGATION, BS_TEMP_VEHICLE, BS_OBJECTIVE,
                 BS_MISSION, BS_ACTIVITY, BS_SAFEHOUSE, BS_STORE, BS_PERSONAL_VEHICLE, BS_WAYPOINT };
// Objective (pink) and Investigation (grey) stand outside the blue/teal/white/red set, so loot/weapon use them by default.
const int kDefaultBlipStyle[G_COUNT] = {BS_OBJECTIVE, BS_COMPANION, BS_INVESTIGATION, BS_ACTIVITY, BS_FRIENDLY};
const char* const kStyleNames[] = {"Dot", "Corners", "Frame", "Label only"};
constexpr int kStyleCount = 4;

// ---- tuning (same numbers as the core feature) -------------------------------------------------
constexpr double kScanEvery = 0.5;
constexpr double kSliceMs = 0.30;
constexpr double kSweepEvery = 5.0;
constexpr float kBlipKeep = 1.1f;         // a blip is only removed for distance beyond Blip range + 10 %
constexpr double kBlipRetarget = 2.0;     // the wanted set is recomputed at most this often while moving
constexpr float kBlipMoved = 50.f;        // or once the player has moved this far from the last target
constexpr double kBlipBudgetMs = 0.5;     // stop adding/removing when this much was spent in blip natives this tick
constexpr int kExistsPerTick = 8;         // cap on exists checks in one tick during the spread-out 5 s sweep
constexpr double kStyleTestLife = 60.0;
constexpr int kStyleTestMax = 24;
constexpr size_t kLabelChars = 48;
constexpr size_t kMinAddonMarkers = 1000; // MapContrib's file must beat this to replace our own
constexpr int kMaxBlips = 200;
constexpr float kTextSize = 0.0135f;      // drawText size: fraction of window height

struct Settings {
    bool enabled = false;
    bool group[G_COUNT] = {true, true, true, true, false};
    int range = 150;
    int maxShown = 30;
    bool showDist = true;
    bool arrows = false;
    int style = 0;
    int alpha = 60;
    bool blips = false;
    int blipMax = 30;
    bool screen = true;
    int blipRange = 1000;
    int blipStyle[G_COUNT] = {BS_OBJECTIVE, BS_COMPANION, BS_INVESTIGATION, BS_ACTIVITY, BS_FRIENDLY};
    bool bigBlips = false;
    // Auto-collect: gives nearby collectible markers to the inventory through the fork World API item_give. Off by default.
    bool autoCollect = false;
    int collectRadius = 8;
    // Container auto-collect (marker-based stand-in rewards): one toggle per marker kind, all off by default.
    bool containerLoot = false;   // group loot, kind "loot": yellow loot boxes
    bool containerScoop = false;  // group loot, kind "scoop": SCOOP containers
    bool containerSafe = false;   // group loot, kind "safe": safes
    int containerRadius = 8;
};
Settings S;

// ---- clocks ------------------------------------------------------------------------------------
double qpcMs() {
    static LARGE_INTEGER freq{};
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) * 1000.0 / double(freq.QuadPart);
}

// ---- native kill switch -----------------------------------------------------------------------
// One fault switches that native off for the session; three faults in total switch every native off. This mirrors the
// core's registry rule (a faulted native is never called again) without any core header.
namespace ng {
constexpr int kMax = 16;
uint64_t g_id[kMax];
const char* g_name[kMax];
int g_n = 0;
int g_faults = 0;
std::atomic<bool> g_dead{false};

bool off(uint64_t id) {
    if (g_dead.load()) return true;
    for (int i = 0; i < g_n; ++i)
        if (g_id[i] == id) return true;
    return false;
}
bool allDead() { return g_dead.load(); }
void fault(uint64_t id, const char* name) {
    for (int i = 0; i < g_n; ++i)
        if (g_id[i] == id) return;
    if (g_n < kMax) {
        g_id[g_n] = id;
        g_name[g_n] = name;
        ++g_n;
    }
    ++g_faults;
    if (g_faults >= 3) g_dead.store(true);
    if (g_api) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "native %016llX (%s) faulted; %s", static_cast<unsigned long long>(id), name,
                      g_dead.load() ? "all natives off for this session" : "this one is off for the session");
        g_api->log(g_api->context, KEROSENE_LOG_WARNING, buf);
    }
}
}  // namespace ng

// ---- native ids (the same hashes the core uses) ------------------------------------------------
constexpr uint64_t kPlayerPed = 0x6471F11FF69D8A77ull;          // PLAYER_PED_ID
constexpr uint64_t kGetEntityCoords = 0x6C660BB25792A0F9ull;    // GET_ENTITY_COORDS
constexpr uint64_t kGetEntityHeading = 0x91D0AAF83DCF226Aull;   // GET_ENTITY_HEADING
constexpr uint64_t kGetScreenCoord = 0x3374F13934AF2850ull;     // GET_SCREEN_COORD_FROM_WORLD_COORD
constexpr uint64_t kCamCoord = 0x13D4BE90ACAD1FDAull;           // GET_FINAL_RENDERED_CAM_COORD
constexpr uint64_t kCamRot = 0x7A22D9359FD97A42ull;             // GET_FINAL_RENDERED_CAM_ROT
constexpr uint64_t kCamFov = 0xE1AF7095FB508868ull;             // GET_FINAL_RENDERED_CAM_FOV
constexpr uint64_t kBlipAdd = 0x09692FFDAAB262ACull;            // BLIP_ADD_FOR_COORDS
constexpr uint64_t kBlipRemove = 0xB8555AB50D3C3625ull;         // REMOVE_BLIP
constexpr uint64_t kBlipExists = 0xBF7F4C4E327D05E8ull;         // DOES_BLIP_EXIST
constexpr uint64_t kBlipScale = 0x84D05DA82C78BBE9ull;          // SET_BLIP_SCALE

// ---- guarded natives ---------------------------------------------------------------------------
Entity playerPed() {
    Entity e{};
    if (ng::off(kPlayerPed)) return e;
    __try {
        e = vh::invoke<Entity>(kPlayerPed);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ng::fault(kPlayerPed, "PLAYER_PED_ID");
        e = Entity{};
    }
    return e;
}

bool entityCoords(const Entity& e, Vector3* out) {
    if (ng::off(kGetEntityCoords)) return false;
    Vector3 v{};
    __try {
        v = vh::invoke<Vector3>(kGetEntityCoords, e, FALSE);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ng::fault(kGetEntityCoords, "GET_ENTITY_COORDS");
        return false;
    }
    *out = v;
    return true;
}

bool entityHeading(const Entity& e, float* out) {
    if (ng::off(kGetEntityHeading)) return false;
    float v = 0.f;
    __try {
        v = vh::invoke<float>(kGetEntityHeading, e);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ng::fault(kGetEntityHeading, "GET_ENTITY_HEADING");
        return false;
    }
    *out = v;
    return true;
}

bool camCoord(Vector3* out) {
    if (ng::off(kCamCoord)) return false;
    Vector3 v{};
    __try {
        v = vh::invoke<Vector3>(kCamCoord);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ng::fault(kCamCoord, "GET_FINAL_RENDERED_CAM_COORD");
        return false;
    }
    *out = v;
    return true;
}

bool camRot(Vector3* out) {
    if (ng::off(kCamRot)) return false;
    Vector3 v{};
    __try {
        v = vh::invoke<Vector3>(kCamRot, 2);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ng::fault(kCamRot, "GET_FINAL_RENDERED_CAM_ROT");
        return false;
    }
    *out = v;
    return true;
}

bool camFov(float* out) {
    if (ng::off(kCamFov)) return false;
    float v = 0.f;
    __try {
        v = vh::invoke<float>(kCamFov);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ng::fault(kCamFov, "GET_FINAL_RENDERED_CAM_FOV");
        return false;
    }
    *out = v;
    return true;
}

int blipAdd(Vector3 at, uint32_t style) {
    if (ng::off(kBlipAdd)) return 0;
    int h = 0;
    __try {
        h = vh::invoke<int>(kBlipAdd, style, at);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ng::fault(kBlipAdd, "BLIP_ADD_FOR_COORDS");
        return 0;
    }
    return h;
}

bool blipExists(int blip) {
    if (!blip || ng::off(kBlipExists)) return false;
    BOOL ok = FALSE;
    __try {
        ok = vh::invoke<BOOL>(kBlipExists, blip);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ng::fault(kBlipExists, "DOES_BLIP_EXIST");
        return false;
    }
    return ok != FALSE;
}

void blipRemove(int* blip) {
    if (!blip || !*blip) return;
    if (ng::off(kBlipRemove)) {
        *blip = 0;
        return;
    }
    // REMOVE_BLIP takes a pointer to the id (as GTA V and RDR2 do); a bare id read as an address would crash. Use a
    // 16-byte aligned cell exactly as the core does.
    alignas(16) uint64_t cell[2] = {uint64_t(uint32_t(*blip)), 0};
    __try {
        vh::invoke<void>(kBlipRemove, Any(reinterpret_cast<uintptr_t>(cell)));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ng::fault(kBlipRemove, "REMOVE_BLIP");
    }
    *blip = 0;
}

bool blipScale(int blip, float scale) {
    if (!blip || ng::off(kBlipScale)) return false;
    BOOL ok = FALSE;
    __try {
        ok = vh::invoke<BOOL>(kBlipScale, blip, scale);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ng::fault(kBlipScale, "SET_BLIP_SCALE");
        return false;
    }
    return ok != FALSE;
}

bool blipGuardOff() { return ng::off(kBlipAdd) || ng::off(kBlipExists) || ng::off(kBlipRemove); }

// ---- world to screen ---------------------------------------------------------------------------
struct WinSize {
    float w = 1920.f, h = 1080.f;
};

WinSize windowSize() {
    WinSize s;
    HWND h = GetForegroundWindow();
    RECT r{};
    if (h && GetClientRect(h, &r) && r.right > r.left && r.bottom > r.top) {
        s.w = float(r.right - r.left);
        s.h = float(r.bottom - r.top);
    }
    return s;
}

float dot3(const Vector3& a, const Vector3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// The game's own projection when it answers, else our own from the rendered camera. The camera rotation is assumed to
// be in degrees, as in GTA V; the native path is tried first and works in game.
bool worldToScreen(Vector3 w, float* sx, float* sy, float aspect) {
    static bool nativeWorked = false;
    static int nativeFails = 0;
    if (!ng::off(kGetScreenCoord) && nativeFails < 600) {
        alignas(16) float x[4] = {}, y[4] = {};
        BOOL on = FALSE;
        __try {
            on = vh::invoke<BOOL>(kGetScreenCoord, w, Any(reinterpret_cast<uintptr_t>(x)), Any(reinterpret_cast<uintptr_t>(y)));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ng::fault(kGetScreenCoord, "GET_SCREEN_COORD_FROM_WORLD_COORD");
            on = FALSE;
        }
        if (on && x[0] >= 0.f && x[0] <= 1.f && y[0] >= 0.f && y[0] <= 1.f) {
            nativeWorked = true;
            *sx = x[0];
            *sy = y[0];
            return true;
        }
        if (nativeWorked) return false;  // the native works: this point is simply off screen
        ++nativeFails;
    }
    Vector3 cam{}, rot{};
    float fov = 0.f;
    if (!camCoord(&cam) || !camRot(&rot) || !camFov(&fov)) return false;
    if (!(fov > 1.f && fov < 170.f)) fov = 50.f;
    const float k = 0.01745329252f;
    const float yaw = rot.z * k, pitch = rot.x * k;
    Vector3 fwd{-std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch), 0.f};
    Vector3 right{std::cos(yaw), std::sin(yaw), 0.f, 0.f};
    Vector3 up{right.y * fwd.z - right.z * fwd.y, right.z * fwd.x - right.x * fwd.z, right.x * fwd.y - right.y * fwd.x, 0.f};
    Vector3 d{w.x - cam.x, w.y - cam.y, w.z - cam.z, 0.f};
    const float zf = dot3(d, fwd);
    if (zf < 0.2f) return false;
    const float th = std::tan(fov * 0.5f * k);
    const float nx = dot3(d, right) / (zf * th * aspect), ny = dot3(d, up) / (zf * th);
    *sx = 0.5f + nx * 0.5f;
    *sy = 0.5f - ny * 0.5f;
    return *sx >= 0.f && *sx <= 1.f && *sy >= 0.f && *sy <= 1.f;
}

// ---- drawing (ViceHook overlay, 0..1 of the window, origin top left) ----------------------------
void drawMarker(float sx, float sy, uint32_t c, int style, float px, float py) {
    auto seg = [](float x, float y, float w, float h, uint32_t col) { drawRect(x, y, w, h, col); };
    const float hx = 3.f * px, hy = 3.f * py;
    const float t = std::max(1.f * px, 1.f), ty = std::max(1.f * py, 1.f);
    if (style == 0) {  // a 2 px square with a 1 px dark edge
        const float ox = 2.f * px, oy = 2.f * py, ix = 1.f * px, iy = 1.f * py;
        seg(sx - ox, sy - oy, ox * 2, oy * 2, 0x00000080u);
        seg(sx - ix, sy - iy, ix * 2, iy * 2, c);
    } else if (style == 1) {  // short corner ticks
        const float lx = hx * 0.66f, ly = hy * 0.66f;
        auto corners = [&](float ox, float oy, uint32_t col) {
            const float x0 = sx - hx - ox, x1 = sx + hx + ox, y0 = sy - hy - oy, y1 = sy + hy + oy;
            seg(x0, y0, lx, ty, col);
            seg(x0, y1 - ty, lx, ty, col);
            seg(x1 - lx, y0, lx, ty, col);
            seg(x1 - lx, y1 - ty, lx, ty, col);
            seg(x0, y0, t, ly, col);
            seg(x1 - t, y0, t, ly, col);
            seg(x0, y1 - ly, t, ly, col);
            seg(x1 - t, y1 - ly, t, ly, col);
        };
        corners(1.f * px, 1.f * py, 0x00000080u);
        corners(0.f, 0.f, c);
    } else if (style == 2) {  // the full frame
        auto frame = [&](float ox, float oy, uint32_t col) {
            seg(sx - hx - ox, sy - hy - oy, hx * 2 + 2 * ox, ty, col);
            seg(sx - hx - ox, sy + hy + oy - ty, hx * 2 + 2 * ox, ty, col);
            seg(sx - hx - ox, sy - hy - oy, t, hy * 2 + 2 * oy, col);
            seg(sx + hx + ox - t, sy - hy - oy, t, hy * 2 + 2 * oy, col);
        };
        frame(1.f * px, 1.f * py, 0x00000080u);
        frame(0.f, 0.f, c);
    }
}

// ---- marker data (loaded and swept on a worker) ------------------------------------------------
struct Marker {
    float x = 0, y = 0;
    int group = G_OTHER;
    std::string base;  // "type: name", shortened once
    // Auto-collect markers only (empty otherwise): kind field, name field and a stable key. Filled for collectible
    // markers, and for container markers whose kind has a container reward pool (loot, scoop, safe).
    std::string kind;
    std::string name;
    uint64_t key = 0;
};

std::mutex g_mu;
std::shared_ptr<std::vector<Marker>> g_markers;
std::atomic<bool> g_loaded{false};
std::atomic<int> g_source{2};  // 0 own file, 1 MapContrib, 2 missing
std::atomic<size_t> g_count{0};
std::atomic<uint64_t> g_sig{0};
std::atomic<bool> g_reloadWanted{false};
std::atomic<bool> g_sweepBusy{false};

std::wstring g_dir;         // this addon's data folder, with a closing backslash
std::wstring g_contribPath;

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && static_cast<unsigned char>(s[a]) <= ' ') ++a;
    while (b > a && static_cast<unsigned char>(s[b - 1]) <= ' ') --b;
    return s.substr(a, b - a);
}

std::string utf8Prefix(const std::string& s, size_t maxChars) {
    size_t i = 0, count = 0;
    while (i < s.size() && count < maxChars) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = 1;
        if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        if (i + len > s.size()) break;
        i += len;
        ++count;
    }
    return s.substr(0, i);
}

int groupOf(const std::string& s) {
    const std::string t = trim(s);
    for (int i = 0; i < G_COUNT; ++i)
        if (t == kGroupKeys[i]) return i;
    return -1;
}

bool parseFloat(const std::string& s, float* out) {
    const std::string t = trim(s);
    if (t.empty()) return false;
    float v = 0.f;
    const auto r = std::from_chars(t.data(), t.data() + t.size(), v);
    if (r.ec != std::errc() || r.ptr != t.data() + t.size() || !std::isfinite(v)) return false;
    *out = v;
    return true;
}

std::vector<std::string> splitBar(const std::string& line) {
    std::vector<std::string> f;
    size_t from = 0;
    while (true) {
        const size_t at = line.find('|', from);
        if (at == std::string::npos) {
            f.push_back(line.substr(from));
            break;
        }
        f.push_back(line.substr(from, at - from));
        from = at + 1;
    }
    return f;
}

// ---- auto-collect: collectible/container kind -> item pool, stable marker keys, collected state ---
// The pools live in collect_items.inc (generated from Kerosene's data/items.txt by tools/gen_collect_items.py).
struct Collectible {
    float x = 0, y = 0;
    uint64_t key = 0;    // FNV-1a 64 of kind|raw x|raw y|name: stable across sessions and marker file edits
    uint32_t item = 0;   // item hash given for this marker: pool[key % pool.count]
    const char* pool = "";
    std::string name;    // for the log line
    bool collected = false;
};

// Container auto-collect: marker-based stand-in rewards. Group "loot" markers with kind "loot" (yellow loot boxes),
// "scoop" (SCOOP containers) or "safe" (safes). Each pays one item from its own pool; the real container is never
// opened or emptied. Other loot kinds (towatm, smash) are not part of this.
enum ContainerKind { CK_LOOT = 0, CK_SCOOP, CK_SAFE, CK_COUNT };
const char* const kContainerKeys[CK_COUNT] = {"loot", "scoop", "safe"};  // marker kind field = pool kind = state tag
const char* const kContainerLogKind[CK_COUNT] = {"loot box", "SCOOP container", "safe"};

struct Container {
    float x = 0, y = 0;
    uint64_t key = 0;    // domain-separated FNV-1a 64 of the marker: never equal to a collectible key
    uint32_t item = 0;   // item hash given for this marker: pool[key % pool.count]
    const char* itemName = "";
    const char* pool = "";
    int kind = CK_LOOT;
    std::string name;    // for the log line
    bool collected = false;
};

std::mutex g_acMu;                                      // guards g_acCollected and g_ctCollected
std::unordered_set<uint64_t> g_acCollected;             // collectible keys, collected or loaded from collect_state.txt
std::unordered_set<uint64_t> g_ctCollected[CK_COUNT];   // container keys, one set per container kind
std::shared_ptr<std::vector<Collectible>> g_collect;    // guarded by g_mu, like g_markers
std::shared_ptr<std::vector<Container>> g_containers;   // guarded by g_mu, like g_markers

uint64_t acFnv(uint64_t h, const char* s, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        h ^= static_cast<unsigned char>(s[i]);
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t collectKey(const std::string& kind, const std::string& rawX, const std::string& rawY, const std::string& name) {
    const std::string ax = trim(rawX), ay = trim(rawY);
    uint64_t h = 14695981039346656037ull;
    h = acFnv(h, kind.data(), kind.size());
    h = acFnv(h, "|", 1);
    h = acFnv(h, ax.data(), ax.size());
    h = acFnv(h, "|", 1);
    h = acFnv(h, ay.data(), ay.size());
    h = acFnv(h, "|", 1);
    return acFnv(h, name.data(), name.size());
}

const CollectPool* poolForKind(const std::string& kind) {
    const size_t n = sizeof(kCollectPools) / sizeof(kCollectPools[0]);
    for (size_t i = 0; i + 1 < n; ++i)
        if (kind == kCollectPools[i].kind) return &kCollectPools[i];
    return &kCollectPools[n - 1];  // kind "": the fallback pool for unknown kinds
}

int containerKindOf(const std::string& kind) {
    for (int i = 0; i < CK_COUNT; ++i)
        if (kind == kContainerKeys[i]) return i;
    return -1;
}

bool containerKindOn(int k) {
    switch (k) {
        case CK_LOOT: return S.containerLoot;
        case CK_SCOOP: return S.containerScoop;
        case CK_SAFE: return S.containerSafe;
        default: return false;
    }
}

bool anyContainerOn() { return S.containerLoot || S.containerScoop || S.containerSafe; }

// Container keys are domain-separated from collectible keys: the hashed text starts with a NUL byte, which cannot
// occur in any trimmed marker field, so a container key can never equal a collectible key.
uint64_t containerKey(const std::string& kind, const std::string& rawX, const std::string& rawY, const std::string& name) {
    static const char kTag[] = "\0mapesp-container";
    const std::string ax = trim(rawX), ay = trim(rawY);
    uint64_t h = 14695981039346656037ull;
    h = acFnv(h, kTag, sizeof(kTag) - 1);
    h = acFnv(h, kind.data(), kind.size());
    h = acFnv(h, "|", 1);
    h = acFnv(h, ax.data(), ax.size());
    h = acFnv(h, "|", 1);
    h = acFnv(h, ay.data(), ay.size());
    h = acFnv(h, "|", 1);
    return acFnv(h, name.data(), name.size());
}

const ContainerPool* containerPoolForKind(const std::string& kind) {
    const size_t n = sizeof(kContainerPools) / sizeof(kContainerPools[0]);
    for (size_t i = 0; i < n; ++i)
        if (kind == kContainerPools[i].kind) return &kContainerPools[i];
    return nullptr;  // no fallback: only loot, scoop and safe have container pools
}

std::vector<Collectible> buildCollectibles(const std::vector<Marker>& markers) {
    std::vector<Collectible> out;
    std::lock_guard<std::mutex> lock(g_acMu);
    out.reserve(markers.size());
    for (const Marker& m : markers) {
        if (m.group != G_COLLECTIBLE) continue;
        const CollectPool* p = poolForKind(m.kind);
        if (!p || !p->items || p->count == 0) continue;
        Collectible c;
        c.x = m.x;
        c.y = m.y;
        c.key = m.key;
        c.item = p->items[m.key % p->count];
        if (!c.item) continue;
        c.pool = p->kind[0] ? p->kind : "any";
        c.name = m.name.empty() ? m.base : m.name;
        c.collected = g_acCollected.count(m.key) != 0;
        out.push_back(std::move(c));
    }
    return out;
}

std::shared_ptr<std::vector<Collectible>> snapshotCollect() {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_collect;
}

std::vector<Container> buildContainers(const std::vector<Marker>& markers) {
    std::vector<Container> out;
    std::lock_guard<std::mutex> lock(g_acMu);
    out.reserve(markers.size() / 4);
    for (const Marker& m : markers) {
        if (m.group != G_LOOT) continue;
        const int k = containerKindOf(m.kind);
        if (k < 0) continue;
        const ContainerPool* p = containerPoolForKind(m.kind);
        if (!p || !p->items || !p->names || p->count == 0) continue;
        Container c;
        c.x = m.x;
        c.y = m.y;
        c.key = m.key;
        c.kind = k;
        const uint64_t ix = m.key % p->count;
        c.item = p->items[ix];
        if (!c.item) continue;
        c.itemName = p->names[ix];
        c.pool = p->kind;
        c.name = m.name.empty() ? m.base : m.name;
        c.collected = g_ctCollected[k].count(m.key) != 0;
        out.push_back(std::move(c));
    }
    return out;
}

std::shared_ptr<std::vector<Container>> snapshotContainers() {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_containers;
}

std::wstring collectStateFile() { return g_dir + L"collect_state.txt"; }

bool parseFile(const std::wstring& path, std::vector<Marker>& out, int* bad) {
    out.clear();
    *bad = 0;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const std::vector<std::string> f = splitBar(line);
        if (f.size() < 6) {
            ++*bad;
            continue;
        }
        const int group = groupOf(f[0]);
        float x = 0.f, y = 0.f;
        if (group < 0 || !parseFloat(f[2], &x) || !parseFloat(f[3], &y)) {
            ++*bad;
            continue;
        }
        const std::string type = trim(f[4]), name = trim(f[5]);
        if (type.empty() && name.empty()) {
            ++*bad;
            continue;
        }
        Marker m;
        m.x = x;
        m.y = y;
        m.group = group;
        const std::string joined = name.empty() ? type : type.empty() ? name : type + ": " + name;
        m.base = utf8Prefix(joined, kLabelChars);
        const std::string kind = trim(f[1]);
        if (group == G_COLLECTIBLE) {
            m.kind = kind;
            m.name = name;
            m.key = collectKey(m.kind, f[2], f[3], name);
        } else if (group == G_LOOT) {
            // Only container kinds with a reward pool get a key and name; other loot kinds (towatm, smash) stay plain markers.
            const int ck = containerKindOf(kind);
            const ContainerPool* cp = ck >= 0 ? containerPoolForKind(kind) : nullptr;
            if (cp && cp->count > 0) {
                m.kind = kind;
                m.name = name;
                m.key = containerKey(m.kind, f[2], f[3], name);
            }
        }
        out.push_back(std::move(m));
    }
    return true;
}

struct FileInfo {
    bool exists = false;
    uint64_t size = 0;
    FILETIME time{};
};

FileInfo statFile(const std::wstring& p) {
    FileInfo f;
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d) && !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        f.exists = true;
        f.size = (uint64_t(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
        f.time = d.ftLastWriteTime;
    }
    return f;
}

uint64_t sigOf(const FileInfo& a, const FileInfo& b) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    mix(a.exists ? 1u : 0u);
    mix(a.size);
    mix((uint64_t(a.time.dwHighDateTime) << 32) | a.time.dwLowDateTime);
    mix(b.exists ? 1u : 0u);
    mix(b.size);
    mix((uint64_t(b.time.dwHighDateTime) << 32) | b.time.dwLowDateTime);
    return h;
}

std::wstring ownFile() { return g_dir + L"mapmarkers.txt"; }

// Worker: one stat look at our own file and MapContrib's, then (only if either changed) a reload of the better one.
void runLoad() {
    const FileInfo own = statFile(ownFile());
    const FileInfo con = statFile(g_contribPath);
    const uint64_t sig = sigOf(own, con);
    if (g_loaded.load() && sig == g_sig.load()) {
        g_sweepBusy.store(false);
        return;
    }

    std::vector<Marker> out;
    int bad = 0, source = 2;
    const bool conWins = con.exists && con.size > 0 && (!own.exists || CompareFileTime(&con.time, &own.time) > 0 || con.size > own.size);
    if (conWins) {
        std::vector<Marker> cm;
        if (parseFile(g_contribPath, cm, &bad) && cm.size() > kMinAddonMarkers) {
            out = std::move(cm);
            source = 1;
        }
    }
    if (source != 1) {
        if (own.exists) {
            parseFile(ownFile(), out, &bad);
            source = 0;
        } else {
            out.clear();
            source = 2;
        }
    }

    std::shared_ptr<std::vector<Collectible>> collect;
    if (source != 2) collect = std::make_shared<std::vector<Collectible>>(buildCollectibles(out));
    else collect = std::make_shared<std::vector<Collectible>>();
    std::shared_ptr<std::vector<Container>> containers;
    if (source != 2) containers = std::make_shared<std::vector<Container>>(buildContainers(out));
    else containers = std::make_shared<std::vector<Container>>();

    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_markers = std::make_shared<std::vector<Marker>>(std::move(out));
        g_collect = collect;
        g_containers = containers;
        g_count.store(g_markers->size());
        g_sig.store(sig);
        g_source.store(source);
        g_loaded.store(true);
    }
    g_reloadWanted.store(true);
    g_sweepBusy.store(false);
}

void loadThunk(void*) { runLoad(); }

void postLoad(const char* label) {
    if (g_sweepBusy.exchange(true)) return;
    if (g_api->post_job(g_api->context, label, loadThunk, nullptr) != KEROSENE_OK) g_sweepBusy.store(false);
}

std::shared_ptr<std::vector<Marker>> snapshot() {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_markers;
}

// ---- selecting the nearest few, incrementally --------------------------------------------------
struct Shown {
    size_t idx = 0;
    int group = G_OTHER;
    float x = 0, y = 0, d = 0;
    uint32_t colour = kGroupColours[G_OTHER];
    std::string text;
    std::string shortText;
};
struct Sel {
    float d2 = 0;
    size_t i = 0;
};
struct Scan {
    bool active = false;
    size_t i = 0;
    Vector3 at{};
    float r2 = 0;
    int n = 0;
    std::vector<Sel> cands;
    std::shared_ptr<std::vector<Marker>> data;
};
Scan g_scan;
std::vector<Shown> g_shown;
double g_nextScan = 0;
double g_nextSweep = 0;

void addSel(Sel s) {
    std::vector<Sel>& v = g_scan.cands;
    if (v.size() >= size_t(g_scan.n) && s.d2 >= v.back().d2) return;
    const auto at = std::lower_bound(v.begin(), v.end(), s, [](const Sel& a, const Sel& b) { return a.d2 < b.d2; });
    if (v.size() >= size_t(g_scan.n)) v.pop_back();
    v.insert(at, s);
}

void beginScan(const std::shared_ptr<std::vector<Marker>>& data, const Vector3& at) {
    Scan& s = g_scan;
    s.i = 0;
    s.at = at;
    const float reach = std::max(float(S.range), S.blips ? float(S.blipRange) * kBlipKeep : 0.f);
    s.r2 = reach * reach;
    s.n = std::max(S.maxShown, S.blips ? S.blipMax : 0);
    s.cands.clear();
    s.data = data;
    s.active = true;
}

bool stepScan(double now) {
    Scan& s = g_scan;
    if (!s.active || !s.data) return false;
    const std::vector<Marker>& markers = *s.data;
    const double t0 = qpcMs();
    while (s.i < markers.size()) {
        const size_t end = std::min(markers.size(), s.i + size_t(256));
        for (; s.i < end; ++s.i) {
            const Marker& m = markers[s.i];
            if (!S.group[m.group]) continue;
            const float dx = m.x - s.at.x, dy = m.y - s.at.y;
            const float d2 = dx * dx + dy * dy;
            if (d2 <= s.r2) addSel(Sel{d2, s.i});
        }
        if (qpcMs() - t0 >= kSliceMs) break;
    }
    if (s.i < markers.size()) return false;
    std::vector<Shown> out;
    out.reserve(s.cands.size());
    for (const Sel& c : s.cands) {
        const Marker& m = markers[c.i];
        Shown o;
        o.idx = c.i;
        o.group = m.group;
        o.x = m.x;
        o.y = m.y;
        o.d = std::sqrt(c.d2);
        o.colour = kGroupColours[m.group];
        o.shortText = m.base;
        char buf[80];
        std::snprintf(buf, sizeof buf, "  %.0f m", o.d);
        o.text = utf8Prefix(m.base + buf, kLabelChars);
        out.push_back(std::move(o));
    }
    g_shown.swap(out);
    s.active = false;
    s.cands.clear();
    s.data.reset();
    g_nextScan = now + kScanEvery;
    return true;
}

// ---- game minimap / pause-map blips ------------------------------------------------------------
struct MarkerBlip {
    size_t idx = 0;
    int blip = 0;
    int style = 0;
};
std::vector<MarkerBlip> g_blips;
bool g_blipCapHit = false;
size_t g_blipCapAt = 0;
bool g_blipOff = false;
bool g_blipForce = false;
int g_blipAdds = 0, g_blipRemoves = 0;
bool g_blipLeftoversDone = false;
double g_blipFirst = 0;

size_t g_blipWantIdx[kMaxBlips];
float g_blipWantD[kMaxBlips], g_blipWantX[kMaxBlips], g_blipWantY[kMaxBlips];
int g_blipWantStyle[kMaxBlips];
size_t g_blipWantN = 0;
double g_blipLastTarget = 0;
float g_blipTargetX = 0, g_blipTargetY = 0;
uint64_t g_blipCfgSig = 0;

size_t g_existsCursor = 0;
double g_existsSweepStart = 0;

struct TestBlip {
    int blip = 0;
    int style = 0;
};
std::vector<TestBlip> g_testBlips;
bool g_testWanted = false;
double g_testAt = 0;

uint32_t joaat(const char* s) {
    uint32_t h = 0;
    while (*s) {
        h += static_cast<unsigned char>(*s++);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

uint32_t blipStyle(int style) {
    return joaat(kBlipStyleNames[style >= 0 && style < kBlipStyleCount ? style : BS_FRIENDLY]);
}

std::wstring blipFile() { return g_dir + L"mapesp_blips.txt"; }

void writeFileRaw(const std::wstring& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return;
    out.write(text.data(), std::streamsize(text.size()));
}

std::vector<std::string> readLines(const std::wstring& path) {
    std::vector<std::string> lines;
    std::ifstream in(path, std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

void writeBlipFileThunk(void* user) {
    std::unique_ptr<std::string> text(static_cast<std::string*>(user));
    writeFileRaw(blipFile(), *text);
}

void blipsWrite() {
    std::string t;
    t.reserve(32 + g_blips.size() * 8 + g_testBlips.size() * 8);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%lu\n", static_cast<unsigned long>(GetCurrentProcessId()));
    t += buf;
    for (const MarkerBlip& b : g_blips) {
        std::snprintf(buf, sizeof buf, "%d\n", b.blip);
        t += buf;
    }
    for (const TestBlip& b : g_testBlips) {
        std::snprintf(buf, sizeof buf, "%d\n", b.blip);
        t += buf;
    }
    std::string* heap = new std::string(std::move(t));
    if (g_api->post_job(g_api->context, "MapEsp blip file", writeBlipFileThunk, heap) != KEROSENE_OK) {
        writeFileRaw(blipFile(), *heap);
        delete heap;
    }
}

// ---- auto-collect: persistence, the give job and the UI-side sweep ----------------------------
constexpr double kAcSweepEvery = 0.25;  // seconds between proximity sweeps
constexpr double kAcRetry = 5.0;        // global retry backoff after a failed item_give

std::atomic<bool> g_acSupported{false};  // host has item_give (fork World API, added at fork minor 6)
std::atomic<bool> g_acBusy{false};       // one item_give job in flight, shared by collectibles and containers
std::atomic<bool> g_acHasResult{false};
std::atomic<int32_t> g_acJobResult{KEROSENE_ERROR};
std::atomic<uint32_t> g_acJobItem{0};
std::atomic<uint64_t> g_acJobKey{0};
std::atomic<const char*> g_acJobPool{""};
std::atomic<const char*> g_acJobItemName{""};  // container payouts: item name for the log line
std::atomic<int> g_acJobSource{0};       // 0 collectible marker, 1 container marker
std::atomic<int> g_acJobCKind{CK_LOOT};  // container kind of the job in flight
std::string g_acJobName;                 // written by the tick before the job starts, read after it ends
std::atomic<bool> g_acForce{false};      // "Collect nearby now": next sweep ignores throttle and backoff
std::atomic<int> g_acLastSource{-1};     // feature of the last posted job, so both get turns when both are due
double g_acNextSweep = 0;
double g_acBackoffUntil = 0;
int32_t g_acLastFail = 0;

const char* acResultName(int32_t r) {
    switch (r) {
        case KEROSENE_NOT_IN_JOB: return "KEROSENE_NOT_IN_JOB";
        case KEROSENE_BAD_ARG: return "KEROSENE_BAD_ARG";
        case KEROSENE_ERROR: return "KEROSENE_ERROR";
        case KEROSENE_NOT_ACTIVE: return "KEROSENE_NOT_ACTIVE";
        default: return "error";
    }
}

// collect_state.txt: one hex FNV-1a 64 key per line. A plain key is a collectible marker (the 0.1.x format, unchanged);
// container keys carry their marker kind after the key ("<hex> loot", "<hex> scoop" or "<hex> safe"). Builds before
// 0.2.0 read such a line as the same hex key and, since container keys never equal collectible keys, ignore it harmlessly.
void loadCollectState() {
    std::ifstream in(collectStateFile(), std::ios::binary);
    if (!in) return;  // no saved state: start empty (in-memory only until the first save)
    std::unordered_set<uint64_t> keys;
    std::unordered_set<uint64_t> ct[CK_COUNT];
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        char* end = nullptr;
        const unsigned long long v = std::strtoull(line.c_str(), &end, 16);
        if (end == line.c_str()) continue;
        if (*end == '\0') {
            keys.insert(uint64_t(v));
        } else if (*end == ' ' || *end == '\t') {
            const int ck = containerKindOf(trim(std::string(end)));
            if (ck >= 0) ct[ck].insert(uint64_t(v));
            else keys.insert(uint64_t(v));  // no or unrecognised tag: a collectible key, read as older builds did
        }
    }
    std::lock_guard<std::mutex> lock(g_acMu);
    g_acCollected.clear();
    for (uint64_t k : keys) g_acCollected.insert(k);
    for (int ck = 0; ck < CK_COUNT; ++ck) {
        g_ctCollected[ck].clear();
        for (uint64_t k : ct[ck]) g_ctCollected[ck].insert(k);
    }
}

void writeCollectFileThunk(void* user) {
    std::unique_ptr<std::string> text(static_cast<std::string*>(user));
    writeFileRaw(collectStateFile(), *text);
}

void autoCollectSave() {
    std::string t = "# Map ESP auto-collect state: one hex FNV-1a 64 key per collected marker.\n"
                    "# Collectible keys (collectible kind|x|y|name) are plain; container keys are followed by their marker "
                    "kind (loot, scoop or safe).\n";
    char buf[48];
    {
        std::lock_guard<std::mutex> lock(g_acMu);
        std::vector<uint64_t> keys(g_acCollected.begin(), g_acCollected.end());
        std::sort(keys.begin(), keys.end());
        for (uint64_t k : keys) {
            std::snprintf(buf, sizeof buf, "%016llX\n", static_cast<unsigned long long>(k));
            t += buf;
        }
        for (int ck = 0; ck < CK_COUNT; ++ck) {
            std::vector<uint64_t> ckeys(g_ctCollected[ck].begin(), g_ctCollected[ck].end());
            std::sort(ckeys.begin(), ckeys.end());
            for (uint64_t k : ckeys) {
                std::snprintf(buf, sizeof buf, "%016llX %s\n", static_cast<unsigned long long>(k), kContainerKeys[ck]);
                t += buf;
            }
        }
    }
    std::string* heap = new std::string(std::move(t));
    if (g_api->post_job(g_api->context, "MapEsp collect state", writeCollectFileThunk, heap) != KEROSENE_OK) {
        writeFileRaw(collectStateFile(), *heap);
        delete heap;
    }
}

// Worker (post_job): the only place item_give may be called from. One call, result left for the tick.
void autoCollectJob(void*) {
    const KeroseneApiV1* api = g_api;
    int32_t r = KEROSENE_ERROR;
    if (api && KEROSENE_API_HAS(api, item_give)) r = api->item_give(api->context, g_acJobItem.load(), 1);
    g_acJobResult.store(r);
    g_acHasResult.store(true);
    g_acBusy.store(false);
}

// True when the key is in the persisted collected set. The set is authoritative even if a marker list rebuilt while the
// job was in flight was built just before the key was inserted and still shows collected == false.
bool acCollectedInSet(int source, int ckind, uint64_t key) {
    std::lock_guard<std::mutex> lock(g_acMu);
    if (source == 1) return ckind >= 0 && ckind < CK_COUNT && g_ctCollected[ckind].count(key) != 0;
    return g_acCollected.count(key) != 0;
}

// UI side of auto-collect: handles the finished job first (whatever the toggles say now, since the payout already
// happened), then starts at most one new job for the nearest due marker across both features.
void autoCollectStep(std::vector<Collectible>* list, std::vector<Container>* clist, const Vector3* at, double now,
                     bool wantCollect, bool wantContainer) {
    if (!g_acBusy.load() && g_acHasResult.exchange(false)) {
        const int32_t r = g_acJobResult.load();
        if (r == KEROSENE_OK) {
            const uint64_t key = g_acJobKey.load();
            const bool container = g_acJobSource.load() == 1;
            const int ckind = g_acJobCKind.load();
            if (container) {
                if (ckind >= 0 && ckind < CK_COUNT) {
                    {
                        std::lock_guard<std::mutex> lock(g_acMu);
                        g_ctCollected[ckind].insert(key);
                    }
                    if (clist)
                        for (Container& c : *clist)
                            if (c.key == key) c.collected = true;
                }
            } else {
                if (list)
                    for (Collectible& c : *list)
                        if (c.key == key) c.collected = true;
                {
                    std::lock_guard<std::mutex> lock(g_acMu);
                    g_acCollected.insert(key);
                }
            }
            g_acLastFail = 0;
            if (g_api) {
                char buf[384];
                if (container && ckind >= 0 && ckind < CK_COUNT)
                    std::snprintf(buf, sizeof buf, "mapesp: container-collect %s: %s -> item 0x%08X (%s)",
                                  kContainerLogKind[ckind], g_acJobName.c_str(), static_cast<unsigned>(g_acJobItem.load()),
                                  g_acJobItemName.load());
                else
                    std::snprintf(buf, sizeof buf, "mapesp: auto-collect %s -> item 0x%08X (%s)", g_acJobName.c_str(),
                                  static_cast<unsigned>(g_acJobItem.load()), g_acJobPool.load());
                g_api->log(g_api->context, KEROSENE_LOG_INFO, buf);
            }
            autoCollectSave();
        } else {
            g_acBackoffUntil = now + kAcRetry;
            if (g_acLastFail != r) {
                g_acLastFail = r;
                if (g_api) {
                    char buf[160];
                    std::snprintf(buf, sizeof buf, "mapesp: auto-collect item_give failed (%s); retrying in %.0f s", acResultName(r), kAcRetry);
                    g_api->log(g_api->context, KEROSENE_LOG_WARNING, buf);
                }
            }
        }
    }
    if (g_acBusy.load() || !at || !g_api) return;
    if (!wantCollect && !wantContainer) return;
    const bool force = g_acForce.exchange(false);
    if (!force && (now < g_acNextSweep || now < g_acBackoffUntil)) return;
    g_acNextSweep = now + kAcSweepEvery;

    // Nearest uncollected marker per feature, each within its own radius. Lists are scanned once per sweep, no allocation.
    Collectible* bestC = nullptr;
    if (wantCollect && list && !list->empty()) {
        const float radius = float(S.collectRadius > 0 ? S.collectRadius : 8);
        const float r2 = radius * radius;
        float bestD2 = r2;
        for (Collectible& c : *list) {
            if (c.collected) continue;
            const float dx = c.x - at->x, dy = c.y - at->y;
            const float d2 = dx * dx + dy * dy;
            if (d2 > r2) continue;
            if (acCollectedInSet(0, 0, c.key)) {
                c.collected = true;
                continue;
            }
            if (!bestC || d2 < bestD2) {
                bestC = &c;
                bestD2 = d2;
            }
        }
    }
    Container* bestK = nullptr;
    if (wantContainer && clist && !clist->empty()) {
        const float radius = float(S.containerRadius > 0 ? S.containerRadius : 8);
        const float r2 = radius * radius;
        float bestD2 = r2;
        for (Container& c : *clist) {
            if (c.collected || !containerKindOn(c.kind)) continue;
            const float dx = c.x - at->x, dy = c.y - at->y;
            const float d2 = dx * dx + dy * dy;
            if (d2 > r2) continue;
            if (acCollectedInSet(1, c.kind, c.key)) {
                c.collected = true;
                continue;
            }
            if (!bestK || d2 < bestD2) {
                bestK = &c;
                bestD2 = d2;
            }
        }
    }

    // One give job in flight. When both features have a candidate, take turns so neither starves the other.
    bool useContainer = false;
    if (bestC && bestK) useContainer = g_acLastSource.load() == 0;
    else if (bestK) useContainer = true;
    else if (!bestC) return;

    if (useContainer) {
        g_acJobSource.store(1);
        g_acJobCKind.store(bestK->kind);
        g_acJobItem.store(bestK->item);
        g_acJobKey.store(bestK->key);
        g_acJobPool.store(bestK->pool);
        g_acJobItemName.store(bestK->itemName);
        g_acJobName = bestK->name;
        g_acLastSource.store(1);
    } else {
        g_acJobSource.store(0);
        g_acJobCKind.store(CK_LOOT);
        g_acJobItem.store(bestC->item);
        g_acJobKey.store(bestC->key);
        g_acJobPool.store(bestC->pool);
        g_acJobItemName.store("");
        g_acJobName = bestC->name;
        g_acLastSource.store(0);
    }
    g_acBusy.store(true);
    if (g_api->post_job(g_api->context, "MapEsp auto-collect", autoCollectJob, nullptr) != KEROSENE_OK) {
        g_acBusy.store(false);
        g_acBackoffUntil = now + kAcRetry;
        if (g_acLastFail != -1) {
            g_acLastFail = -1;
            if (g_api) g_api->log(g_api->context, KEROSENE_LOG_WARNING, "mapesp: auto-collect could not post the item_give job; retrying in 5 s");
        }
    }
}

// Called from the tick. at == nullptr on the paths that do not fetch the player position yet (display off).
void autoCollectTick(double now, const Vector3* at) {
    if (!g_acSupported.load()) return;
    const bool wantCollect = S.autoCollect;
    const bool wantContainer = anyContainerOn();
    const bool pending = g_acBusy.load() || g_acHasResult.load();
    if (!wantCollect && !wantContainer && !pending) return;
    auto list = snapshotCollect();
    auto clist = snapshotContainers();
    Vector3 pos{};
    const Vector3* ppos = nullptr;
    if (wantCollect || wantContainer) {
        if (at) {
            pos = *at;
            ppos = &pos;
        } else {
            const Entity me = playerPed();
            if (me.valid() && entityCoords(me, &pos)) ppos = &pos;
        }
    }
    autoCollectStep(list.get(), clist.get(), ppos, now, wantCollect, wantContainer);
}

// A hot reload unloads the copy that made the blips without removing them: take away what the last copy of this game
// process wrote down, and reset the record.
void blipsLeftovers() {
    g_blipLeftoversDone = true;
    const std::vector<std::string> lines = readLines(blipFile());
    if (lines.size() < 2 || std::strtoul(lines[0].c_str(), nullptr, 10) != GetCurrentProcessId()) return;
    int removed = 0;
    for (size_t i = 1; i < lines.size(); ++i) {
        int b = std::atoi(lines[i].c_str());
        if (blipExists(b)) {
            blipRemove(&b);
            ++removed;
        }
    }
    if (removed && g_api) {
        char buf[96];
        std::snprintf(buf, sizeof buf, "removed %d blips left by the copy before a reload", removed);
        g_api->log(g_api->context, KEROSENE_LOG_INFO, buf);
    }
    writeFileRaw(blipFile(), std::to_string(static_cast<unsigned long>(GetCurrentProcessId())) + "\n");
}

void blipsClear() {
    for (MarkerBlip& b : g_blips) {
        blipRemove(&b.blip);
        ++g_blipRemoves;
    }
    for (TestBlip& b : g_testBlips) blipRemove(&b.blip);
    if (g_blips.empty() && g_testBlips.empty()) {
        g_blipWantN = 0;
        g_existsCursor = 0;
        g_existsSweepStart = 0;
        return;
    }
    g_blips.clear();
    g_testBlips.clear();
    g_testWanted = false;
    g_blipWantN = 0;
    g_existsCursor = 0;
    g_existsSweepStart = 0;
    blipsWrite();
    g_blipForce = true;
}

void clearStyleTest() {
    if (g_testBlips.empty()) {
        g_testWanted = false;
        return;
    }
    for (TestBlip& b : g_testBlips) blipRemove(&b.blip);
    g_testBlips.clear();
    g_testWanted = false;
    g_testAt = 0;
    blipsWrite();
}

uint64_t blipCfgSig() {
    uint64_t h = joaat("mapesp");
    auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    mix(uint64_t(uint32_t(S.blipMax)));
    mix(uint64_t(uint32_t(S.blipRange)));
    mix(uint64_t(S.bigBlips ? 1u : 0u));
    for (int i = 0; i < G_COUNT; ++i) mix(uint64_t(uint32_t(S.blipStyle[i] + 1)));
    return h;
}

void buildWant(float px, float py, double now) {
    const size_t cap = size_t(S.blipMax);
    const float addR = float(S.blipRange), keepR = addR * kBlipKeep;
    g_blipWantN = 0;
    auto put = [&](const Shown& s, int style, size_t at) {
        g_blipWantIdx[at] = s.idx;
        g_blipWantD[at] = s.d;
        g_blipWantX[at] = s.x;
        g_blipWantY[at] = s.y;
        g_blipWantStyle[at] = style;
    };
    for (const Shown& s : g_shown) {
        if (s.d > keepR) break;
        const int style = S.blipStyle[s.group];
        bool have = false, force = false;
        for (const MarkerBlip& b : g_blips)
            if (b.idx == s.idx) {
                if (b.style == style) have = true;
                else force = true;
            }
        if (have) {
            put(s, style, g_blipWantN++);
            continue;
        }
        if (s.d > addR && !force) continue;
        if (g_blipWantN < cap) {
            put(s, style, g_blipWantN++);
            continue;
        }
        const size_t worst = g_blipWantN - 1;
        if (force || s.d + std::min(g_blipWantD[worst] * 0.10f, 50.f) < g_blipWantD[worst]) put(s, style, worst);
    }
    g_blipTargetX = px;
    g_blipTargetY = py;
    g_blipLastTarget = now;
    g_blipCfgSig = blipCfgSig();
}

void blipsSync(bool published, double now, float z, float px, float py) {
    if (!published && !g_blipForce) return;
    const bool moved = std::fabs(px - g_blipTargetX) > kBlipMoved || std::fabs(py - g_blipTargetY) > kBlipMoved;
    if (!g_blipWantN || g_blipCfgSig != blipCfgSig() || now - g_blipLastTarget >= kBlipRetarget || moved) buildWant(px, py, now);
    g_blipForce = false;
    double spent = 0;
    int ops = 0;
    const auto canOp = [&] { return ops == 0 || spent < kBlipBudgetMs; };
    bool changed = false, needMore = false;

    if (!g_blips.empty()) {
        if (!g_existsSweepStart) g_existsSweepStart = now;
        const size_t target = std::min<size_t>(g_blips.size(), size_t((now - g_existsSweepStart) / 5.0 * double(g_blips.size())));
        int checks = 0;
        while (g_existsCursor < target && checks < kExistsPerTick && canOp() && !blipGuardOff()) {
            ++checks;
            const double t = qpcMs();
            const bool ok = blipExists(g_blips[g_existsCursor].blip);
            spent += qpcMs() - t;
            ++ops;
            if (!ok) {
                g_blips[g_existsCursor].blip = 0;
                changed = true;
            }
            ++g_existsCursor;
        }
        if (g_existsCursor >= g_blips.size()) {
            g_existsCursor = 0;
            g_existsSweepStart = now;
        }
        if (changed) {
            for (size_t i = 0; i < g_blips.size();) {
                if (!g_blips[i].blip) g_blips.erase(g_blips.begin() + static_cast<std::ptrdiff_t>(i));
                else ++i;
            }
        }
    }

    for (size_t i = 0; i < g_blips.size();) {
        MarkerBlip& b = g_blips[i];
        bool keep = false;
        for (size_t k = 0; k < g_blipWantN; ++k)
            if (g_blipWantIdx[k] == b.idx && g_blipWantStyle[k] == b.style) {
                keep = true;
                break;
            }
        if (keep) {
            ++i;
            continue;
        }
        if (!canOp()) {
            needMore = true;
            ++i;
            continue;
        }
        const double t = qpcMs();
        blipRemove(&b.blip);
        spent += qpcMs() - t;
        ++ops;
        ++g_blipRemoves;
        g_blips.erase(g_blips.begin() + static_cast<std::ptrdiff_t>(i));
        changed = true;
    }

    const size_t cap = std::min(size_t(S.blipMax), size_t(kMaxBlips));
    for (size_t k = 0; k < g_blipWantN && !g_blipOff; ++k) {
        bool have = false;
        for (const MarkerBlip& b : g_blips)
            if (b.idx == g_blipWantIdx[k] && b.style == g_blipWantStyle[k]) {
                have = true;
                break;
            }
        if (have) continue;
        if (g_blips.size() >= cap || (g_blipCapHit && g_blips.size() >= g_blipCapAt)) break;
        if (!canOp()) {
            needMore = true;
            break;
        }
        const double t = qpcMs();
        const int h = blipAdd(Vector3{g_blipWantX[k], g_blipWantY[k], z, 0.f}, blipStyle(g_blipWantStyle[k]));
        spent += qpcMs() - t;
        ++ops;
        if (h == 0 || h == -1) {
            if (!blipGuardOff()) {  // refused, not a fault: the game's own blip limit
                g_blipCapHit = true;
                g_blipCapAt = g_blips.size();
                if (g_api) {
                    char buf[128];
                    std::snprintf(buf, sizeof buf, "the game refused a blip at %zu; Map ESP adds no more this session", g_blipCapAt);
                    g_api->log(g_api->context, KEROSENE_LOG_INFO, buf);
                }
            }
            break;
        }
        g_blips.push_back(MarkerBlip{g_blipWantIdx[k], h, g_blipWantStyle[k]});
        ++g_blipAdds;
        changed = true;
        if (S.bigBlips) {
            const double t2 = qpcMs();
            blipScale(h, 1.5f);
            spent += qpcMs() - t2;
            ++ops;
        }
    }

    if ((blipGuardOff() || ng::allDead()) && !g_blipOff) {
        g_blipOff = true;
        if (g_api) g_api->log(g_api->context, KEROSENE_LOG_WARNING, "a blip native faulted; Map ESP blips are off for this session");
        blipsClear();
        return;
    }
    if (needMore || g_blips.size() != g_blipWantN) g_blipForce = true;
    if (changed) blipsWrite();
}

// Places one blip of each style 15 m apart along the player's heading, on the pause map. The order is deterministic.
void runStyleTest(double now, float px, float py, float heading, float z) {
    g_testWanted = true;
    g_testAt = now;
    for (int i = 0; i < kBlipStyleCount && i < kStyleTestMax; ++i) {
        const float d = 15.f * float(i + 1);
        const float wx = px + std::sin(heading) * d, wy = py + std::cos(heading) * d;
        const int h = blipAdd(Vector3{wx, wy, z, 0.f}, blipStyle(i));
        if (h && h != -1) g_testBlips.push_back(TestBlip{h, i});
        if (g_api) {
            char buf[96];
            std::snprintf(buf, sizeof buf, "style test: %d %s -> handle %d", i, kBlipStyleNames[i], h);
            g_api->log(g_api->context, KEROSENE_LOG_INFO, buf);
        }
        if (S.bigBlips && h && h != -1) blipScale(h, 1.5f);
    }
    if ((blipGuardOff() || ng::allDead()) && !g_blipOff) {
        g_blipOff = true;
        blipsClear();
        return;
    }
    blipsWrite();
}

// ---- drawing the overlay -----------------------------------------------------------------------
void edgeMarker(const Shown& s, const Vector3& me, uint32_t c, const std::string& text, float px, float py) {
    const float dx = s.x - me.x, dy = s.y - me.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.001f) return;
    const float x = 0.5f + dx / len * 0.44f;
    const float y = 0.5f - dy / len * 0.40f;
    const float w = 7.f * px, h = 7.f * py;
    drawRect(x - w, y - h, w * 2, h * 2, 0x00000080u);
    drawRect(x - w * 0.7f, y - h * 0.7f, w * 1.4f, h * 1.4f, c);
    if (!text.empty()) drawText(text.c_str(), x, y + 11.f * py, kTextSize, c, 1);
}

void drawMarkers(const Vector3& me) {
    if (!S.screen || g_shown.empty()) return;
    const WinSize ws = windowSize();
    const float px = 1.f / std::max(1.f, ws.w), py = 1.f / std::max(1.f, ws.h);
    const float aspect = ws.w / std::max(1.f, ws.h);
    int drawn = 0;
    for (const Shown& s : g_shown) {
        if (s.d > float(S.range)) break;
        if (drawn++ >= S.maxShown) break;
        float a = float(S.alpha) / 100.f;
        a = std::max(0.f, std::min(1.f, a));
        const uint32_t c = (s.colour << 8) | uint32_t(a * 255.f + 0.5f);
        const Vector3 w{s.x, s.y, me.z + 1.f, 0.f};  // no Z in the data: the player's height plus a metre
        float sx = 0.f, sy = 0.f;
        if (!worldToScreen(w, &sx, &sy, aspect)) {
            if (S.arrows) edgeMarker(s, me, c, S.showDist ? s.text : s.shortText, px, py);
            continue;
        }
        if (S.style != 3) drawMarker(sx, sy, c, S.style, px, py);
        const std::string& text = S.showDist ? s.text : s.shortText;
        const float cy = sy + 5.f * py + kTextSize * 0.6f;
        drawText(text.c_str(), sx + 1.f * px, cy + 1.f * py, kTextSize, 0x00000080u, 1);
        drawText(text.c_str(), sx, cy, kTextSize, c, 1);
    }
}

// ---- menu rows ---------------------------------------------------------------------------------
KeroItem g_itEnabled = 0, g_itArrows = 0, g_itBlips = 0, g_itBigBlips = 0;
bool g_hasSaved = false;

void onBool(void* user, int32_t v) { *static_cast<bool*>(user) = v != 0; }
void onInt(void* user, int32_t v) { *static_cast<int*>(user) = v; }

void saved(KeroItem item) {
    if (g_hasSaved && item) g_api->item_set_saved(g_api->context, item, 1);
}

void statusText(void*, char* out, uint32_t capacity) {
    const int src = g_source.load();
    const size_t n = g_count.load();
    if (src == 2 && n == 0) std::snprintf(out, capacity, "mapmarkers.txt not found");
    else if (src == 1) std::snprintf(out, capacity, "%zu markers (from MapContrib)", n);
    else std::snprintf(out, capacity, "%zu markers", n);
}

void onTest(void*) {
    g_testWanted = !g_testWanted;
    if (!g_testWanted) clearStyleTest();
}

void onEffectsOff(void*, const KeroEventV1*) {
    S.enabled = false;
    S.arrows = false;
    S.blips = false;
    S.bigBlips = false;
    if (g_itEnabled) g_api->item_set_toggle(g_api->context, g_itEnabled, 0);
    if (g_itArrows) g_api->item_set_toggle(g_api->context, g_itArrows, 0);
    if (g_itBlips) g_api->item_set_toggle(g_api->context, g_itBlips, 0);
    if (g_itBigBlips) g_api->item_set_toggle(g_api->context, g_itBigBlips, 0);
    blipsClear();
    g_shown.clear();
    g_scan.active = false;
    g_scan.cands.clear();
    g_scan.data.reset();
}

// Auto-collect callbacks. The toggle log line fires only when the value really changes, so the saved value replayed at startup
// logs once and stock hosts say why the option stays inert.
void onAutoCollectToggle(void* user, int32_t v) {
    bool& dst = *static_cast<bool*>(user);
    const bool now = v != 0;
    if (dst == now) return;
    dst = now;
    if (!g_api) return;
    if (!now) {
        if (!anyContainerOn()) g_acForce.store(false);
        g_api->log(g_api->context, KEROSENE_LOG_INFO, "mapesp: auto-collect off");
    } else if (!g_acSupported.load()) {
        g_api->log(g_api->context, KEROSENE_LOG_WARNING,
                   "mapesp: auto-collect on, but this Kerosene has no fork World API (item_give); it stays inert");
    } else {
        g_api->log(g_api->context, KEROSENE_LOG_INFO, "mapesp: auto-collect on");
    }
}

// Container toggles: one per container marker kind, each independent of the others and of Auto-collect collectibles.
struct ContainerToggle {
    bool* value;
    int kind;
};
ContainerToggle g_ctToggle[CK_COUNT] = {{&S.containerLoot, CK_LOOT}, {&S.containerScoop, CK_SCOOP}, {&S.containerSafe, CK_SAFE}};

void onContainerToggle(void* user, int32_t v) {
    ContainerToggle* t = static_cast<ContainerToggle*>(user);
    const bool now = v != 0;
    if (*t->value == now) return;
    *t->value = now;
    if (!g_api) return;
    char buf[160];
    if (!now) {
        if (!S.autoCollect && !anyContainerOn()) g_acForce.store(false);
        std::snprintf(buf, sizeof buf, "mapesp: container-collect %s off", kContainerLogKind[t->kind]);
        g_api->log(g_api->context, KEROSENE_LOG_INFO, buf);
    } else if (!g_acSupported.load()) {
        std::snprintf(buf, sizeof buf,
                      "mapesp: container-collect %s on, but this Kerosene has no fork World API (item_give); it stays inert",
                      kContainerLogKind[t->kind]);
        g_api->log(g_api->context, KEROSENE_LOG_WARNING, buf);
    } else {
        std::snprintf(buf, sizeof buf, "mapesp: container-collect %s on", kContainerLogKind[t->kind]);
        g_api->log(g_api->context, KEROSENE_LOG_INFO, buf);
    }
}

void onCollectNow(void*) {
    if (!g_api) return;
    if (!S.autoCollect && !anyContainerOn()) {
        g_api->log(g_api->context, KEROSENE_LOG_INFO,
                   "mapesp: auto-collect is off; turn Auto-collect collectibles or a container toggle on first");
        return;
    }
    if (!g_acSupported.load()) {
        g_api->log(g_api->context, KEROSENE_LOG_WARNING, "mapesp: auto-collect needs the Kerosene World API fork (item_give); not available on this host");
        return;
    }
    g_acForce.store(true);  // one sweep on the next tick, ignoring the throttle and backoff
}

// Status row: collectibles collected/total, then collected/total for each container kind.
void acStatusText(void*, char* out, uint32_t capacity) {
    if (!g_acSupported.load()) {
        std::snprintf(out, capacity, "needs Kerosene World API fork (item_give)");
        return;
    }
    size_t n = 0, ccol[CK_COUNT] = {};
    {
        std::lock_guard<std::mutex> lock(g_acMu);
        n = g_acCollected.size();
        for (int k = 0; k < CK_COUNT; ++k) ccol[k] = g_ctCollected[k].size();
    }
    auto list = snapshotCollect();
    const size_t total = list ? list->size() : 0;
    auto clist = snapshotContainers();
    size_t ctot[CK_COUNT] = {};
    if (clist)
        for (const Container& c : *clist)
            if (c.kind >= 0 && c.kind < CK_COUNT) ++ctot[c.kind];
    const bool anyOn = S.autoCollect || anyContainerOn();
    std::snprintf(out, capacity, "%s, collectibles %zu/%zu; loot boxes %zu/%zu, SCOOP %zu/%zu, safes %zu/%zu",
                  anyOn ? "On" : "Off", n, total, ccol[CK_LOOT], ctot[CK_LOOT], ccol[CK_SCOOP], ctot[CK_SCOOP],
                  ccol[CK_SAFE], ctot[CK_SAFE]);
}

void ctHelpText(void*, char* out, uint32_t capacity) { std::snprintf(out, capacity, "1 reward item per marker"); }

void acCountText(void*, char* out, uint32_t capacity) {
    size_t n = 0;
    {
        std::lock_guard<std::mutex> lock(g_acMu);
        n = g_acCollected.size();
    }
    std::snprintf(out, capacity, "%zu", n);
}

void buildMenus(const KeroseneApiV1* api) {
    void* c = api->context;
    const KeroMenu main = api->menu_create(c, "Map ESP");
    const KeroMenu cat = api->menu_create(c, "Categories");
    const KeroMenu scr = api->menu_create(c, "On Screen");
    const KeroMenu rad = api->menu_create(c, "Radar & Pause Map");
    const KeroMenu ac = api->menu_create(c, "Auto-Collect");

    g_itEnabled = api->add_toggle(c, main, "Map ESP", "Static world markers around you, from this addon's mapmarkers.txt.",
                                  S.enabled ? 1 : 0, onBool, &S.enabled);
    saved(g_itEnabled);
    api->add_info(c, main, "Map data", "Markers loaded from this addon's folder, or MapContrib's newer/larger file.", statusText, nullptr);
    api->add_link(c, main, "Categories", "Loot, collectible, weapon, activity and other marker groups.", cat);
    api->add_link(c, main, "On Screen", "3D markers: range, count, distance, arrows, style and opacity.", scr);
    api->add_link(c, main, "Radar & Pause Map", "The game's own minimap and pause-map blips.", rad);
    api->add_link(c, main, "Auto-Collect", "Give nearby collectible and container markers a reward item (needs the fork World API).", ac);

    for (int i = 0; i < G_COUNT; ++i) {
        char desc[96];
        std::snprintf(desc, sizeof desc, "Show the %s markers.", kGroupKeys[i]);
        saved(api->add_toggle(c, cat, kGroupNames[i], desc, S.group[i] ? 1 : 0, onBool, &S.group[i]));
    }

    saved(api->add_toggle(c, scr, "Show on screen", "Draw markers in the 3D view. Turn off to keep only map blips.", S.screen ? 1 : 0,
                          onBool, &S.screen));
    saved(api->add_int(c, scr, "Range", "Only markers this close are selected.", S.range, 25, 1000, 25, "%d m", onInt, &S.range));
    saved(api->add_int(c, scr, "Max shown", "Nearest markers drawn.", S.maxShown, 10, 60, 5, "%d", onInt, &S.maxShown));
    saved(api->add_toggle(c, scr, "Show distance", "Append \"NN m\" to the marker label.", S.showDist ? 1 : 0, onBool, &S.showDist));
    g_itArrows = api->add_toggle(c, scr, "Off-screen arrows", "Show an edge marker toward markers you can't see.", S.arrows ? 1 : 0,
                                 onBool, &S.arrows);
    saved(g_itArrows);
    saved(api->add_list(c, scr, "Marker style", "Dot, corner ticks, a full frame, or just the label.", kStyleNames, kStyleCount, S.style,
                        onInt, &S.style));
    saved(api->add_int(c, scr, "Marker opacity", "Marker and label opacity, per cent.", S.alpha, 20, 100, 10, "%d%%", onInt, &S.alpha));

    g_itBlips = api->add_toggle(c, rad, "Game Map Blips",
                                "The nearest markers as the game's own blips on the minimap and pause map. Group colours via blip styles.",
                                S.blips ? 1 : 0, onBool, &S.blips);
    saved(g_itBlips);
    saved(api->add_int(c, rad, "Max blips", "Most game blips Map ESP makes at once (nearest markers first).", S.blipMax, 10, 200, 10, "%d",
                       onInt, &S.blipMax));
    saved(api->add_int(c, rad, "Blip range", "Only markers this close get a game blip. The overlay keeps Range and Max shown.", S.blipRange,
                       100, 3000, 100, "%d m", onInt, &S.blipRange));
    const char* const labels[G_COUNT] = {"Loot blip style", "Collectible blip style", "Weapon blip style", "Activity blip style",
                                         "Other blip style"};
    for (int i = 0; i < G_COUNT; ++i) {
        char desc[128];
        std::snprintf(desc, sizeof desc, "The game blip style for %s markers.", kGroupKeys[i]);
        saved(api->add_list(c, rad, labels[i], desc, kBlipStyleNames, kBlipStyleCount, S.blipStyle[i], onInt, &S.blipStyle[i]));
    }
    g_itBigBlips = api->add_toggle(c, rad, "Experimental: bigger blips", "Call SET_BLIP_SCALE once on each new blip. Not yet tested in game.",
                                   S.bigBlips ? 1 : 0, onBool, &S.bigBlips);
    saved(g_itBigBlips);
    api->add_action(c, rad, "Test blip styles (pause map)",
                    "Place one blip of each style 15 m apart; press again to remove. Logged with coordinates.", onTest, nullptr);

    // Auto-Collect: uses all collectible markers from the loaded map data, whatever the display toggles say.
    api->add_info(c, ac, "Status", "Auto-collect needs the Kerosene World API fork (item_give); on stock hosts it stays inert.",
                  acStatusText, nullptr);
    saved(api->add_toggle(c, ac, "Auto-collect collectibles",
                          "Give each collectible marker within Collect radius to your inventory once (1 item per marker, "
                          "saved in collect_state.txt). Needs the Kerosene World API fork (item_give).",
                          S.autoCollect ? 1 : 0, onAutoCollectToggle, &S.autoCollect));
    saved(api->add_int(c, ac, "Collect radius", "Collectible markers this close to you (2D) are collected. Default 8 m.",
                       S.collectRadius, 3, 150, 1, "%d m", onInt, &S.collectRadius));
    api->add_info(c, ac, "Collectibles collected", "Collectible markers already given to the inventory (in this file's marker set).",
                  acCountText, nullptr);
    api->add_action(c, ac, "Collect nearby now",
                    "Run one collection sweep right away; needs Auto-collect collectibles or a container toggle on.", onCollectNow,
                    nullptr);

    // Container auto-collect: stand-in rewards for container markers, independent of each other and of the collectible toggle.
    api->add_header(c, ac, "Container rewards (stand-in items)");
    api->add_info(c, ac, "How container rewards work",
                  "Pays a reward item chosen by the addon, once per marker, saved in collect_state.txt. It does not open or "
                  "empty the real container. Needs the Kerosene World API fork (item_give).",
                  ctHelpText, nullptr);
    saved(api->add_toggle(c, ac, "Auto-collect loot boxes",
                          "Yellow loot box markers within Container radius: pays one reward item chosen by the addon, once per "
                          "marker. Does not open or empty the real container.",
                          S.containerLoot ? 1 : 0, onContainerToggle, &g_ctToggle[CK_LOOT]));
    saved(api->add_toggle(c, ac, "Auto-collect SCOOP containers",
                          "SCOOP container markers within Container radius: pays one reward item chosen by the addon, once per "
                          "marker. Does not open or empty the real container.",
                          S.containerScoop ? 1 : 0, onContainerToggle, &g_ctToggle[CK_SCOOP]));
    saved(api->add_toggle(c, ac, "Auto-collect safes",
                          "Safe markers within Container radius: pays one reward item chosen by the addon, once per marker. "
                          "Does not open or empty the real container.",
                          S.containerSafe ? 1 : 0, onContainerToggle, &g_ctToggle[CK_SAFE]));
    saved(api->add_int(c, ac, "Container radius", "Container markers this close to you (2D) pay out. Default 8 m.",
                       S.containerRadius, 3, 150, 1, "%d m", onInt, &S.containerRadius));
}

// ---- tick --------------------------------------------------------------------------------------
double g_statSince = 0, g_tickSum = 0, g_tickMax = 0;
int g_statTicks = 0, g_passes = 0;

void onTick(void*, double dt) {
    (void)dt;
    const double now = qpcMs() * 0.001;

    if (g_reloadWanted.exchange(false)) {
        g_shown.clear();
        g_scan.active = false;
        g_scan.cands.clear();
        g_scan.data.reset();
        blipsClear();
        g_blipForce = true;
        g_nextScan = 0;
    }

    if (g_nextSweep == 0.0) g_nextSweep = now + kSweepEvery;
    else if (now >= g_nextSweep) {
        g_nextSweep = now + kSweepEvery;
        if (g_loaded.load()) postLoad("MapEsp marker check");
    }

    if (!g_blipFirst) g_blipFirst = now;
    Entity me = playerPed();
    const bool meValid = me.valid();
    if (!g_blipLeftoversDone && now - g_blipFirst > 10.0 && meValid && !blipGuardOff() && !ng::allDead()) {
        if (statFile(blipFile()).exists) blipsLeftovers();
        g_blipLeftoversDone = true;
    }

    const bool loaded = g_loaded.load() && g_count.load() > 0;
    if (!S.enabled || !loaded) {
        if (!g_shown.empty()) g_shown.clear();
        if (g_scan.active) {
            g_scan.active = false;
            g_scan.cands.clear();
            g_scan.data.reset();
        }
        blipsClear();
        autoCollectTick(now, nullptr);
        return;
    }
    if (!meValid) {
        blipsClear();
        autoCollectTick(now, nullptr);
        return;
    }
    Vector3 pos{};
    if (!entityCoords(me, &pos)) {
        blipsClear();
        autoCollectTick(now, nullptr);
        return;
    }

    const uint32_t state = g_api->get_state(g_api->context);
    const bool clean = (state & (KEROSENE_STATE_CLEAN_MODE | KEROSENE_STATE_HIDDEN_FROM_CAPTURE)) != 0;

    const double t0 = qpcMs();
    auto data = snapshot();
    if (!data || data->empty()) {
        blipsClear();
        autoCollectTick(now, &pos);
        return;
    }
    if (!g_scan.active && now >= g_nextScan) beginScan(data, pos);
    const bool published = g_scan.active && stepScan(now);
    if (published) ++g_passes;

    const bool blipsAllowed = S.blips && !g_blipOff && !blipGuardOff() && !ng::allDead() && !clean;
    if (!blipsAllowed) {
        blipsClear();
    } else {
        if (!g_testWanted && !g_testBlips.empty()) clearStyleTest();
        if (g_testWanted && g_testAt && now - g_testAt >= kStyleTestLife) clearStyleTest();
        if (g_testWanted && g_testBlips.empty() && !g_testAt) {
            float heading = 0.f;
            entityHeading(me, &heading);
            runStyleTest(now, pos.x, pos.y, heading, pos.z);
        }
        blipsSync(published, now, pos.z, pos.x, pos.y);
    }

    if (!clean && S.screen) drawMarkers(pos);

    // Auto-collect is independent of the display toggles and of clean mode: it never draws anything.
    autoCollectTick(now, &pos);

    const double ms = qpcMs() - t0;
    g_tickSum += ms;
    ++g_statTicks;
    if (ms > g_tickMax) g_tickMax = ms;
    if (!g_statSince) g_statSince = now;
    if (now - g_statSince >= 30.0) {
        if (g_api) {
            char buf[192];
            std::snprintf(buf, sizeof buf,
                          "tick %.3f ms avg, %.3f ms max; %d passes, %zu shown, %zu markers; blips %zu/%d (+%d -%d)",
                          g_statTicks ? g_tickSum / g_statTicks : 0.0, g_tickMax, g_passes, g_shown.size(), g_count.load(),
                          g_blips.size(), S.blipMax, g_blipAdds, g_blipRemoves);
            g_api->log(g_api->context, KEROSENE_LOG_INFO, buf);
        }
        g_statSince = now;
        g_tickSum = g_tickMax = 0;
        g_statTicks = g_passes = 0;
        g_blipAdds = g_blipRemoves = 0;
    }
}

// ---- lifecycle ---------------------------------------------------------------------------------
void fromUtf8(const char* s, std::wstring* out) {
    out->clear();
    if (!s || !*s) return;
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return;
    out->resize(size_t(n - 1));
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &(*out)[0], n);
}

}  // namespace

extern "C" {
KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    // Deliberately still ABI 1.1, not KEROSENE_ADDON_ABI_MINOR from the (fork minor 21) header: this addon uses no ABI 1.2+
    // additions, and reporting 1.1 keeps it loadable on stock Kerosene 0.14.5-alpha (ABI 1.3) as well as older and fork
    // builds (whose loader accepts any minor <= its own). The structures it touches (KeroseneAddonInfoV1, KeroseneApiV1
    // head) are unchanged since 1.1.
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    out->abi_minor = 1u;
    std::snprintf(out->id, sizeof out->id, "io.github.atatotata.mapesp");
    std::snprintf(out->name, sizeof out->name, "Map ESP");
    std::snprintf(out->version, sizeof out->version, "0.2.0");
    return KEROSENE_OK;
}

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    // old fork host (ABI 1.5 to 1.20): its World API sits at other offsets, so every fork call would be the wrong one
    if (api && api->abi_minor >= 5u && api->abi_minor <= 20u) return KEROSENE_UNSUPPORTED_ABI;
    if (!api || api->abi_major != KEROSENE_ADDON_ABI_MAJOR) return KEROSENE_UNSUPPORTED_ABI;
    if (!KEROSENE_API_HAS(api, get_data_dir) || !KEROSENE_API_HAS(api, register_tick) || !KEROSENE_API_HAS(api, add_list))
        return KEROSENE_UNSUPPORTED_ABI;
    g_api = api;
    g_hasSaved = KEROSENE_API_HAS(api, item_set_saved) != 0;

    // Auto-collect: only when the host's API struct actually reaches item_give (the fork World API tail, after stock 1.3). Everything else stays inert.
    g_acSupported.store(KEROSENE_API_HAS(api, item_give) != 0);
    g_acBusy.store(false);
    g_acHasResult.store(false);
    g_acForce.store(false);
    g_acJobResult.store(KEROSENE_ERROR);
    g_acJobSource.store(0);
    g_acJobCKind.store(CK_LOOT);
    g_acJobItemName.store("");
    g_acLastSource.store(-1);
    g_acNextSweep = 0;
    g_acBackoffUntil = 0;
    g_acLastFail = 0;

    char dir[520];
    if (api->get_data_dir(api->context, dir, sizeof dir) != KEROSENE_OK) return KEROSENE_ERROR;
    fromUtf8(dir, &g_dir);

    // The addons root is the parent of this addon's folder; MapContrib's data folder sits beside ours.
    std::wstring addonsRoot = g_dir;
    size_t cut = addonsRoot.find_last_of(L'\\');
    if (cut != std::wstring::npos) addonsRoot.erase(cut);
    cut = addonsRoot.find_last_of(L'\\');
    if (cut != std::wstring::npos) addonsRoot.erase(cut + 1);
    g_contribPath = addonsRoot + L"io.github.atatotata.mapcontrib\\mapmarkers.txt";

    loadCollectState();

    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_collect.reset();
        g_containers.reset();
    }
    g_shown.clear();
    g_scan.active = false;
    g_scan.cands.clear();
    g_scan.data.reset();
    g_testWanted = false;
    g_blipForce = true;
    g_nextSweep = 0;
    g_nextScan = 0;

    buildMenus(api);
    api->register_tick(api->context, onTick, nullptr);
    if (KEROSENE_API_HAS(api, subscribe)) api->subscribe(api->context, KEROSENE_EVENT_EFFECTS_OFF, onEffectsOff, nullptr);

    postLoad("MapEsp marker load");
    if (g_api) {
        if (!g_acSupported.load())
            g_api->log(g_api->context, KEROSENE_LOG_INFO,
                       "mapesp: auto-collect needs the Kerosene World API fork (item_give); the auto-collect options stay inert on this host");
        g_api->log(g_api->context, KEROSENE_LOG_INFO, "Map ESP addon ready (v0.2.0)");
    }
    return KEROSENE_OK;
}

KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown(void) {
    // Remove the game blips this addon made, then forget the marker list. If the DLL is going away mid-reload, the
    // mapesp_blips.txt record lets the next copy clean up instead.
    for (MarkerBlip& b : g_blips) blipRemove(&b.blip);
    for (TestBlip& b : g_testBlips) blipRemove(&b.blip);
    g_blips.clear();
    g_testBlips.clear();
    g_blipWantN = 0;
    g_shown.clear();
    g_scan.active = false;
    g_scan.cands.clear();
    g_scan.data.reset();
    g_acForce.store(false);
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_collect.reset();
        g_containers.reset();
    }
    g_api = nullptr;
}
}  // extern "C"
