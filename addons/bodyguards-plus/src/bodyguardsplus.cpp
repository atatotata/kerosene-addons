// Bodyguards+ - a standalone bodyguard squad addon for stock Kerosene.
//
// Kerosene's own Bodyguards page is core code and an addon cannot hook into it. This addon is therefore a
// self-contained squad manager with its own guards, its own native calls and its own settings; it does not touch
// core Kerosene or the core Bodyguards feature. Use one or the other, not both at once.
//
// Everything that may wait (model requests, ped creation) runs in a post_job on Kerosene's worker
// fiber. The tick only issues tasks and reads state, throttled to 4 Hz, and every native goes through the SEH
// guard in `gd` plus the addon-level kill switch (Diagnostics page).
//
// Settings live in settings.ini, guard handles to reclaim after a plugin reload in state.ini, both in the addon
// data folder Kerosene hands us (mods\Kerosene\addons\io.github.atatotata.bodyguardsplus\).
#define NOMINMAX
#include "kerosene_addon.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "nativecaller.h"  // ViceHook SDK: vh::invoke, WAIT, spawnPed (fallback only)

namespace {

using std::string;
using std::vector;

// Lowest addon ABI minor this addon actually needs from its host: stock ABI 1.2, whose spawning calls
// (spawn_ped, delete_spawned) are the newest stock fields it calls. Everything the World-API fork appends
// after the stock 1.3 table (ped_give_weapon, ped_info) is optional and behind KEROSENE_API_HAS. Never report
// the vendored header's fork minor (12) here: Kerosene refuses an addon that asks for more than the host has.
constexpr uint32_t kRequiredAbiMinor = 2u;

const KeroseneApiV1* g_api = nullptr;
void* g_ctx = nullptr;
string g_dir;  // addon data folder, ends with a backslash
const char* const kVersion = "0.1.26";  // the addon info version and the "ready" line (same string)

// ---------------------------------------------------------------------------------------------------------------
// strings, logging, files, ini
// ---------------------------------------------------------------------------------------------------------------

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

void knote(const char* f, ...) {
    if (!g_api) return;
    char buf[512];
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    g_api->notify(g_ctx, buf);
}

std::wstring widen(const string& s) {
    if (s.empty()) return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
    return w;
}

bool readFile(const string& path, string& out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, widen(path).c_str(), L"rb") != 0 || !f) return false;
    char buf[4096];
    size_t n;
    out.clear();
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    fclose(f);
    return true;
}

bool writeFile(const string& path, const string& data) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, widen(path).c_str(), L"wb") != 0 || !f) return false;
    const bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    fclose(f);
    return ok;
}

// A tiny INI: one `key=value` per line, `;`/`#` comments, no sections. Enough for our two files.
struct Ini {
    vector<std::pair<string, string>> kv;

    void load(const string& path) {
        kv.clear();
        string text;
        if (!readFile(path, text)) return;
        size_t pos = 0;
        while (pos <= text.size()) {
            size_t nl = text.find('\n', pos);
            if (nl == string::npos) nl = text.size();
            string line = text.substr(pos, nl - pos);
            pos = nl + 1;
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
            while (!line.empty() && (line[0] == ' ' || line[0] == '\t')) line.erase(line.begin());
            if (line.empty() || line[0] == ';' || line[0] == '#') continue;
            const size_t eq = line.find('=');
            if (eq == string::npos) continue;
            string k = line.substr(0, eq), v = line.substr(eq + 1);
            while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
            while (!v.empty() && (v[0] == ' ' || v[0] == '\t')) v.erase(v.begin());
            set(k, v);
        }
    }
    const string* find(const string& key) const {
        for (const auto& p : kv)
            if (p.first == key) return &p.second;
        return nullptr;
    }
    string get(const string& key, const string& def = "") const {
        const string* v = find(key);
        return v ? *v : def;
    }
    int geti(const string& key, int def) const {
        const string* v = find(key);
        if (!v || v->empty()) return def;
        return atoi(v->c_str());
    }
    float getf(const string& key, float def) const {
        const string* v = find(key);
        if (!v || v->empty()) return def;
        return float(atof(v->c_str()));
    }
    void set(const string& key, const string& val) {
        for (auto& p : kv)
            if (p.first == key) {
                p.second = val;
                return;
            }
        kv.push_back({key, val});
    }
    void seti(const string& key, int v) { set(key, fmt("%d", v)); }
    void setf(const string& key, float v) { set(key, fmt("%.3f", v)); }
    bool save(const string& path) const {
        string text = "; Bodyguards+ (kerosene-addon-bodyguards) - written by the addon\n";
        for (const auto& p : kv) text += p.first + "=" + p.second + "\n";
        return writeFile(path, text);
    }
};

// ---------------------------------------------------------------------------------------------------------------
// native ids (ViceHook SDK, game build 1794606036). Every one goes through gd::ncall below.
// ---------------------------------------------------------------------------------------------------------------
enum : uint64_t {
    N_PLAYER_PED = 0x6471F11FF69D8A77ull,
    N_FREE_AIM = 0xF47CF152597E83EEull,
    N_LOCK_TARGET = 0x6637598F5199C222ull,
    N_NEARBY_PEDS = 0x8173B594DC070A03ull,
    N_CLOSEST_PED = 0x58807E9B3CC54789ull,
    N_IS_SHOOTING = 0x32F80E5ECB9E97D7ull,
    N_IN_COMBAT = 0x9959D871B7A60E03ull,
    N_REL_GROUP = 0x9D26A0FB82422FB7ull,
    N_SET_REL_GROUP = 0x7D62226D37F58B53ull,
    N_REL_DEFAULT = 0xE84E1C71BD022F0Full,
    N_SET_REL_DEFAULT = 0xAE786617524C0DF9ull,
    N_GROUP_OF = 0x4B18598A0E9D1ECCull,
    N_GROUP_MEMBER = 0xCB98EE6E644FE1C7ull,
    N_JOIN_GROUP = 0x9A24CE4A60CB7F01ull,
    N_LEAVE_GROUP = 0x04EB943D128BFF80ull,
    N_GROUP_TELEPORT = 0x4C0DB9B8D1D0BDBFull,
    N_IN_ANY_VEH = 0xE2DA35F466854298ull,
    N_VEH_USING = 0xE5D157829F6B52FEull,
    N_INTO_VEH = 0x61E3F9C208A4F29Dull,
    N_PED_IN_SEAT = 0x8F49AC9944BF22DDull,
    N_SEAT_FREE = 0x355B131B1FAD3E4Eull,
    N_LEAVE_VEH = 0xC090DDB8AFB2AB20ull,
    N_TASK_COMBAT = 0xF8453B7B0E991B7Bull,
    N_TASK_FOLLOW = 0xCA847381CFB51BD1ull,
    N_TASK_STAND = 0x126CE6A66E641EC1ull,
    N_TASK_GO = 0x8705C177A43BB734ull,
    N_TASK_FACE = 0xF53C7A8EE2256CF5ull,
    N_TASK_CLIMB = 0xBCAEED0E7626033Dull,
    N_SCRIPT_TASK_STATUS = 0x79CD772A880E4147ull,  // GET_SCRIPT_TASK_STATUS(ped, taskHash, p2) int (0.1.21 diagnostics)
    N_BLOCK_EVENTS = 0x9268240B607556B2ull,
    N_KEEP_TASK = 0xF043FD1068E2C789ull,
    N_ACCURACY = 0xE2B62149851047A3ull,
    N_SHOOT_RATE = 0x66F8AD239EB25FDDull,
    N_COMBAT_ATTR = 0xF86A1FE660886B8Cull,
    N_COMBAT_FLOAT = 0xBE1267E300BE4B4Eull,
    N_COMBAT_MOVE = 0x65042FA8B2635EFFull,
    N_COMBAT_RANGE = 0x4DC1B684C39F98B8ull,
    N_COMBAT_ABILITY = 0xC94D0257389DD3F2ull,
    N_TARGET_LOSS = 0x67DC25B5F8FC46F8ull,
    N_HAS_WEAPON = 0x770BD74372134FD0ull,
    N_HELD_WEAPON = 0xA8FED2547BDA3A0Full,
    N_SET_WEAPON = 0xAB6883F352096D4Dull,
    N_GIVE_COLLECTION = 0x338DA2FB7665FB50ull,
    N_REMOVE_WEAPONS_OF_TYPE = 0xEA2BB98924C11E6Cull,  // _REMOVE_PED_WEAPONS_OF_TYPE(ped, carry class 1..3)
    N_REGISTER_TARGET = 0x05CB045DD0DA2651ull,
    N_CUR_TARGET = 0x6BFF5F4A3299015Dull,
    N_FACING = 0xF5ABA55C28E9B624ull,
    N_CLEAR_DEFAREA = 0xEF8BAF568B2B1FD7ull,
    N_REMOVE_TARGET = 0xC2735C01B8F8163Dull,
    N_CAN_RAGDOLL = 0xA95AB1D54ED7C88Full,
    N_RAGDOLL_IMPACT = 0x16F545DA2066C11Aull,
    N_RAGDOLL_BLOCK = 0x988D727BD996A138ull,
    N_KNOCKED_VEH = 0xE4B883B7859ACA96ull,
    N_GROUND_Z = 0x9CE61954D5D63565ull,
    N_REQUEST_MODEL = 0x9DB903CF05D701C5ull,
    N_MODEL_LOADED = 0x622A2E49ED7C4747ull,
    N_MODEL_UNNEEDED = 0xD742B065B5269106ull,
    N_IS_MODEL_PED = 0x292E82253C0F6216ull,
    N_SET_HEALTH = 0x742054EA53D89812ull,
    N_SET_MAX_HEALTH = 0xB0CBE62C0A09C873ull,
    N_ENTITY_HEALTH = 0x158C3F087DC97878ull,
    N_ENTITY_MAX_HEALTH = 0x92E8F3C3EA28A89Full,
    N_SET_INVINCIBLE = 0x3BD903475A3C78C9ull,
    N_CAN_DAMAGE_BY_REL = 0x79B61FEAF10E504Eull,
    N_DAMAGED_BY_ANY_PED = 0xD2AD278166CB163Bull,
    N_DAMAGED_BY_ENTITY = 0xEEBC537984918413ull,
    N_CLEAR_DAMAGE = 0xB23102F044E65382ull,
    N_MISSION_ENTITY = 0xF7D1A79123E63D77ull,
    N_OFFSET = 0x4F1ED7B7E7660CD7ull,
    N_SPEED = 0x5ACC207E04945AEFull,
    N_HEIGHT_AG = 0x5F709C16F2C4A451ull,
    N_IN_WATER = 0x53BB98DC221A3EDAull,
    N_SWIMMING = 0xED6A4B3D621CD89Cull,
    N_CLIMBING = 0xB74019DCAC1734B0ull,
    N_VAULTING = 0x0A8CF4A1EE838F2Eull,
    N_SET_HEADING = 0xBA3B9AE430D463F9ull,
    N_GET_HEADING = 0x91D0AAF83DCF226Aull,
    N_COORDS = 0x6C660BB25792A0F9ull,
    N_SET_COORDS = 0xF9F5FD94F97BC258ull,
    N_EXISTS = 0xD1F0E9882BD42914ull,
    N_DELETE_PED = 0x066C9A3A33F10EBFull,
    N_MODEL_OF = 0x6DEF2C9A2589560Cull,
    N_IS_PED = 0xD225B15A307E896Eull,
    N_IS_PLAYER = 0x73934974EDACB3CBull,
    N_RAGDOLL = 0xA7E3A4AAB81B1688ull,
    N_FALLING = 0x0E3B205C046D5EFDull,
    N_REL_BETWEEN = 0xF1508EDE145A52C5ull,
    N_IS_DEAD = 0x18AFB44582A4E077ull,
    N_LAW = 0x0E8BD0B87E6522A1ull,
    N_CLEAR_TASKS = 0xE9500D321E10C3EDull,
    N_CLEAR_TASKS_IMM = 0x834CDF67555CB075ull,
    N_FLEEING = 0xC7E07B7D44331FF4ull,
    N_COWERING = 0x0A8FE2EB4F79373Full,      // _IS_PED_COWERING (0.1.23 fear watch)
    N_INTIMIDATED = 0x47C1D415A88864AAull,   // _IS_PED_INTIMIDATED
    N_THREAT_RESPOND = 0xBCC0D32988ADA440ull,  // IS_PED_RESPONDING_TO_THREAT
    N_FLEE_ATTR = 0x837128368F5D2EECull,      // SET_PED_FLEE_ATTRIBUTES(ped, flags, enable) (0.1.24)
    N_THREAT_TIER = 0x734164F8B4BC9453ull,    // _SET_ENTITY_THREAT_TIER(entity, tier 0..3, p2) (0.1.24)
    N_SHAPE_START = 0x5CE1AA79C886F927ull,
    N_SHAPE_RESULT = 0xAEF704E212175383ull,
    N_INTERIOR = 0xA89B909E4BE89767ull,
    N_VALID_INTERIOR = 0xA6086093FE83E4CEull,
    N_ROOM_KEY = 0x14AD5039F891B91Full,
    N_INTERIOR_SCENE = 0xAF04EFE13F20E9E6ull,
    N_WANTED = 0xF6740262543ACD06ull,
    N_SET_VISIBLE = 0x37B27ED0E86B4B03ull,
    N_CAN_CLIMB = 0xF706C3B3DB512D59ull,
    N_CAN_VAULT = 0x057706287F9B98BBull,
    // 0.1.11 stealth mirroring (ViceHook SDK natives.h, game build 1794606036). Inferred/unverified ids: every
    // call is fault-guarded, a fault puts only that native on the session off-list.
    N_CROUCH_MOVE = 0x294D59B6750719B8ull,      // GET_PED_CROUCH_MOVEMENT(p0, p1) int
    N_ACTION_MODE_GET = 0x2F7A08BAFF18CB97ull,  // IS_PED_USING_ACTION_MODE(ped) BOOL
    N_ACTION_MODE_SET = 0x1F04AC9828A5330Aull,  // SET_PED_USING_ACTION_MODE(ped, BOOL, int)
    N_MOVE_RATE = 0x5AF5C62EF7A407F0ull,        // SET_PED_MOVE_RATE_OVERRIDE(ped, float)
    N_DESIRED_BLEND = 0x357AEC127AE82B59ull,    // GET_PED_DESIRED_MOVE_BLEND_RATIO(ped) float
};

namespace gd {

bool g_kill = false;  // addon-level kill switch: no native is called while this is set
bool g_losFaulted = false;

struct OffEntry {
    uint64_t id;
};
OffEntry g_offs[256];
int g_offCount = 0;

bool off(uint64_t id) {
    if (g_kill) return true;
    for (int i = 0; i < g_offCount; ++i)
        if (g_offs[i].id == id) return true;
    return false;
}

void markOff(uint64_t id, const char* name) {
    for (int i = 0; i < g_offCount; ++i)
        if (g_offs[i].id == id) return;
    if (g_offCount < int(sizeof g_offs / sizeof g_offs[0])) g_offs[g_offCount++].id = id;
    if (name && name[0])
        klog(1, "native %s (0x%016llX) faulted: off for this session", name, (unsigned long long)id);
    else
        klog(1, "native 0x%016llX faulted: off for this session", (unsigned long long)id);
}

#define GUARD_NATIVE 1

template <class R, class... A>
R ncall(uint64_t id, const char* name, A... a) {
    if (off(id)) return R{};
#if GUARD_NATIVE
    __try {
        return vh::invoke<R>(id, a...);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        markOff(id, name);
        return R{};
    }
#else
    return vh::invoke<R>(id, a...);
#endif
}

template <class... A>
void ncallv(uint64_t id, const char* name, A... a) {
    if (off(id)) return;
#if GUARD_NATIVE
    __try {
        vh::invoke<void>(id, a...);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        markOff(id, name);
    }
#else
    vh::invoke<void>(id, a...);
#endif
}

}  // namespace gd

using gd::ncall;
using gd::ncallv;

void killSwitch(bool on) {
    gd::g_kill = on;
    gd::g_losFaulted = false;
    klog(0, "kill switch %s", on ? "on: no more natives" : "off");
}

void resetFaults() {
    gd::g_offCount = 0;
    gd::g_losFaulted = false;
    klog(0, "native fault list cleared");
}

// ---------------------------------------------------------------------------------------------------------------
// hashing (the game's name hash and 64-bit model key) - needed for weapons, sides and peds
// ---------------------------------------------------------------------------------------------------------------

uint32_t joaat(const char* s) {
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

uint64_t rotl64(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
uint64_t fmix64(uint64_t k) {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdull;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ull;
    k ^= k >> 33;
    return k;
}
// MurmurHash3_x64_128, seed 0, low 64 bits - the game's model keys (verified: player_story000_00 = 0x6B13B6B43F959856).
uint64_t modelKey(const string& name) {
    string n = name;
    for (char& c : n)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    const uint8_t* data = reinterpret_cast<const uint8_t*>(n.data());
    const int len = int(n.size());
    const int nblocks = len / 16;
    uint64_t h1 = 0, h2 = 0;
    const uint64_t c1 = 0x87c37b91114253d5ull, c2 = 0x4cf5ad432745937full;
    for (int i = 0; i < nblocks; ++i) {
        uint64_t k1, k2;
        memcpy(&k1, data + i * 16, 8);
        memcpy(&k2, data + i * 16 + 8, 8);
        k1 *= c1;
        k1 = rotl64(k1, 31);
        k1 *= c2;
        h1 ^= k1;
        h1 = rotl64(h1, 27);
        h1 += h2;
        h1 = h1 * 5 + 0x52dce729;
        k2 *= c2;
        k2 = rotl64(k2, 33);
        k2 *= c1;
        h2 ^= k2;
        h2 = rotl64(h2, 31);
        h2 += h1;
        h2 = h2 * 5 + 0x38495ab5;
    }
    const uint8_t* tail = data + nblocks * 16;
    uint64_t k1 = 0, k2 = 0;
    switch (len & 15) {
        case 15: k2 ^= uint64_t(tail[14]) << 48; [[fallthrough]];
        case 14: k2 ^= uint64_t(tail[13]) << 40; [[fallthrough]];
        case 13: k2 ^= uint64_t(tail[12]) << 32; [[fallthrough]];
        case 12: k2 ^= uint64_t(tail[11]) << 24; [[fallthrough]];
        case 11: k2 ^= uint64_t(tail[10]) << 16; [[fallthrough]];
        case 10: k2 ^= uint64_t(tail[9]) << 8; [[fallthrough]];
        case 9:
            k2 ^= uint64_t(tail[8]);
            k2 *= c2;
            k2 = rotl64(k2, 33);
            k2 *= c1;
            h2 ^= k2;
            [[fallthrough]];
        case 8: k1 ^= uint64_t(tail[7]) << 56; [[fallthrough]];
        case 7: k1 ^= uint64_t(tail[6]) << 48; [[fallthrough]];
        case 6: k1 ^= uint64_t(tail[5]) << 40; [[fallthrough]];
        case 5: k1 ^= uint64_t(tail[4]) << 32; [[fallthrough]];
        case 4: k1 ^= uint64_t(tail[3]) << 24; [[fallthrough]];
        case 3: k1 ^= uint64_t(tail[2]) << 16; [[fallthrough]];
        case 2: k1 ^= uint64_t(tail[1]) << 8; [[fallthrough]];
        case 1:
            k1 ^= uint64_t(tail[0]);
            k1 *= c1;
            k1 = rotl64(k1, 31);
            k1 *= c2;
            h1 ^= k1;
            break;
        default: break;
    }
    h1 ^= uint64_t(len);
    h2 ^= uint64_t(len);
    h1 += h2;
    h2 += h1;
    h1 = fmix64(h1);
    h2 = fmix64(h2);
    h1 += h2;
    return h1;
}

// ---------------------------------------------------------------------------------------------------------------
// geometry helpers
// ---------------------------------------------------------------------------------------------------------------

Vector3 v3(float x, float y, float z) {
    Vector3 v{};
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}
float dist(const Vector3& a, const Vector3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
float dist2d(const Vector3& a, const Vector3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

bool same(const Entity& a, const Entity& b) { return a.a == b.a && a.b == b.b; }

bool isPed(const Entity& e) {
    return e.valid() && ncall<bool>(N_EXISTS, "DOES_ENTITY_EXIST", e) &&
           ncall<bool>(N_IS_PED, "IS_ENTITY_A_PED", e);
}
bool alive(const Entity& e) {
    return isPed(e) && !ncall<bool>(N_IS_DEAD, "IS_ENTITY_DEAD", e);
}
Vector3 coords(const Entity& e) { return ncall<Vector3>(N_COORDS, "GET_ENTITY_COORDS", e, 0); }
float heading(const Entity& e) { return ncall<float>(N_GET_HEADING, "GET_ENTITY_HEADING", e); }
float speed(const Entity& e) { return ncall<float>(N_SPEED, "GET_ENTITY_SPEED", e); }
int health(const Entity& e) { return ncall<int>(N_ENTITY_HEALTH, "GET_ENTITY_HEALTH", e); }
bool inWater(const Entity& e) {
    return ncall<bool>(N_IN_WATER, "IS_ENTITY_IN_WATER", e) || ncall<bool>(N_SWIMMING, "IS_PED_SWIMMING", e);
}
bool groundZ(const Vector3& at, float& out) {
    alignas(16) float found[4] = {0, 0, 0, 0};
    alignas(16) float normal[4] = {0, 0, 0, 0};
    Vector3 from = at;
    from.z = 1000.f;
    if (!ncall<bool>(N_GROUND_Z, "GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD", from, reinterpret_cast<Any>(found),
                     reinterpret_cast<Any>(normal)))
        return false;
    if (!std::isfinite(found[0])) return false;
    out = found[0];
    return true;
}

Entity playerPed() { return ncall<Entity>(N_PLAYER_PED, "PLAYER_PED_ID"); }

// 0.1.22: where a ped is. `interior` is the valid interior id (0 = none, outdoors, or the natives are unusable);
// `inside` is the natives' 2-of-3 indoor vote (valid interior id, nonzero room key, interior scene) - the same
// vote Kerosene's World API ped_indoors uses. Each native is fault guarded by ncall: a fault reads as a no vote.
struct Place {
    int interior = 0;
    bool inside = false;
};
Place placeOf(const Entity& p) {
    Place r;
    const int id = ncall<int>(N_INTERIOR, "GET_INTERIOR_FROM_ENTITY", p);
    const bool valid = id > 0 && ncall<bool>(N_VALID_INTERIOR, "IS_VALID_INTERIOR", id);
    const bool room = ncall<uint32_t>(N_ROOM_KEY, "GET_ROOM_KEY_FROM_ENTITY", p) != 0;
    const bool scene = ncall<bool>(N_INTERIOR_SCENE, "IS_INTERIOR_SCENE", p);
    r.interior = valid ? id : 0;
    r.inside = (int(valid) + int(room) + int(scene)) >= 2;
    return r;
}
bool samePlace(const Place& a, const Place& b) { return a.interior == b.interior && a.inside == b.inside; }

// 0.1.22: other-interior state for one role (auto-pursue target, direct foe, or you while following).
struct SpaceWatch {
    double otherAt = 0;   // when the current "another interior" reading began
    double sameAt = 0;    // when the current "same place" reading began
    double since = 0;     // when the current indoor approach began (0 = none); cleared when it is interrupted
    int tries = 0;        // moves (breachTo) taken in this episode
    bool other = false;   // debounced verdict: the ped is in another interior than the guard
};
// The verdict flips only after the new reading held for this long: the interior natives are noisy at a
// doorway, and one stray reading must not alternate tasks or restart an episode.
constexpr float kSpaceFlipS = 0.75f;

// 0.1.22: feeds one raw same/different reading into `w` and returns the debounced verdict. Flipping back to
// same place ends the episode: walk clock and move count reset.
bool spaceOther(SpaceWatch& w, bool same, double now) {
    if (!same) {
        w.sameAt = 0;
        if (w.otherAt == 0) w.otherAt = now;
        if (!w.other && now - w.otherAt >= kSpaceFlipS) w.other = true;
    } else {
        w.otherAt = 0;
        if (w.sameAt == 0) w.sameAt = now;
        if (w.other && now - w.sameAt >= kSpaceFlipS) {
            w.other = false;
            w.since = 0;
            w.tries = 0;
        }
    }
    return w.other;
}

// 0.1.22: a fresh watch for a new engagement. Its first reading is taken as is (no debounce): a new pursuit
// or direct foe behind a wall must not get one fight task first.
SpaceWatch spaceStart(const Entity& guard, const Entity& ped, double now) {
    SpaceWatch w;
    if (!samePlace(placeOf(guard), placeOf(ped))) {
        w.other = true;
        w.otherAt = now;
    }
    return w;
}

// ---------------------------------------------------------------------------------------------------------------
// settings
// ---------------------------------------------------------------------------------------------------------------

// 0.1.24: raised from 7 to 12. Every "1..kMax" setting, the formation slots below, the squad menu and the
// spawn cap follow kMax automatically. Kerosene's own per-addon ped cap still applies (spawn_ped returns
// KEROSENE_LIMIT and the spawn line says so). The game's group limit may refuse group membership for the
// extra guards; following, keep-up and the follow task do not depend on group membership.
constexpr int kMax = 12;
constexpr float kCatchUp = 30.f, kThreatRadius = 70.f;
constexpr float kLineClear = 0.9f, kStep = 2.2f;
constexpr int kTurnsToBanish = 3;
constexpr int kGangCombatRange = 20;
constexpr float kPursueTimeout = 30.f, kPursueStall = 6.f, kPursueLogGap = 5.f;
constexpr float kPursueRetryAfter = 2.f, kPursueNoCombatAfter = 6.f;
// 0.1.22: other-interior approach (auto-pursue, direct foe, following you indoors). A guard runs to the ped's
// real position for kIndoorWalkS before it is moved beside it, and may be moved kBreachTries times per episode
// (a move at the walk timeout or after a stall). Both untested guesses.
constexpr float kIndoorWalkS = 6.f;
constexpr int kBreachTries = 2;
constexpr float kSpaceRetryS = 1.f;  // after a move did not happen (no clear spot), wait this long before testing spots again
// 0.1.20: a chase that reached its target stays a close fight out to kGangLeaveRange (no flip back to following at
// 20 m), and one in which nobody fights for kPursueIdleEnd s is given up. Both untested guesses.
constexpr float kGangLeaveRange = 30.f, kPursueIdleEnd = 15.f, kChaseLogGap = 3.f;
constexpr float kPursueCooldown = 30.f, kPursueCooldown2 = 90.f, kPursueCooldown3 = 300.f;
// 0.1.21: direct-foe engagement (think()'s foe path). Close range to enter a fight, kGangLeaveRange to stay
// in it; a guard not in combat with the target kDirectCombatWait s after its attack task escalates once per
// step and then drops that foe for itself. Untested guesses.
constexpr float kDirectCombatWait = 3.0f;
constexpr double kDirectLogGap = 3.0;      // engagement diagnostics: at most one line per guard per this many s
// 0.1.21: gun-loss sampling and refusal. Set guns are sampled every tick (0.25 s) for kGunDenseWindow s
// after a confirmed give to that guard (so a disappearance is timed within ~0.25 s), every kGunLazyEvery s
// otherwise. A set gun lost twice within kGunRefuseWindow is refused for that guard.
constexpr double kGunDenseWindow = 5.0;
constexpr double kGunLazyEvery = 2.0;
constexpr double kGunRefuseWindow = 60.0;
// 0.1.23: fear watch. Every guard is sampled every kFearSampleS s for the game's fear reactions (fleeing,
// cowering, intimidated, responding to threat). Only the real fear flags (kFearActionMask) act: a guard with
// one has its tasks cleared, its hardening re-applied and its order given again (think() re-tasks when the
// clocks are reset), at most once per kFearClearGap s and kFearClears times per episode; "responding to
// threat" alone is normal combat alertness and is only logged (0.1.26). Logs are throttled per guard.
constexpr double kFearSampleS = 0.25;
constexpr double kFearClearGap = 1.0;
constexpr double kFearLogGap = 2.0;
constexpr double kThreatLogGap = 30.0;  // 0.1.26: responding-to-threat alone: at most one line per this many s
constexpr int kFearActionMask = 7;      // 0.1.26: bits 1 fleeing, 2 cowering, 4 intimidated (8 = threat response)
constexpr int kFleeTraceSamples = 16;   // 0.1.26: "flee probe:" lines per fear episode (one per 0.25 s sample)
constexpr int kFearClears = 30;  // per fear episode (0.1.26), was per guard lifetime
constexpr int kDefaultWeaponSet = 1;
constexpr int kWeaponNone = -1;
constexpr int kWeaponMelee = 100;
constexpr int kPursueMemo = 32;
constexpr int kKindGang = 1, kKindHostile = 2;

int g_preset = 0;
int g_weapon = kDefaultWeaponSet;
int g_health = 1;
int g_count = 2;
int g_spacing = 1;
bool g_defend = true, g_assist = true, g_ride = true, g_keep = true, g_hold = false;
bool g_espAssault = false;     // new option: off
bool g_stealthMirror = false;  // new option: off (0.1.11)
// Stealth mirroring runtime state (0.1.11), set each think() by updatePlayerStealth().
bool g_playerStealth = false;
double g_stealthSince = 0, g_stealthLogAt = -1e9;
bool g_stealthHeurLogged = false;
// 0.1.12: throttled "pursuit paused: ..." gate logs in collectCands(), one per 10 s per reason
constexpr double kPauseLogGap = 10.0;
double g_pauseLogHoldAt = -1e9, g_pauseLogStationAt = -1e9, g_pauseLogStealthAt = -1e9;
// 0.1.17: slow-tick section timing (think()) and the idle-no-pursuit aggregate, both throttled below.
double g_noPursueLogAt = -1e9, g_slowTickLogAt = -1e9;
// 0.1.17: QueryPerformanceCounter clock for the slow-tick breakdown. qpcMs() returns -1 when QPC is
// unavailable (sections then report 0). Two counter reads per section boundary: negligible next to natives.
inline double qpcMs() {
    static LARGE_INTEGER freq{};
    static bool ok = QueryPerformanceFrequency(&freq) != 0 && freq.QuadPart > 0;
    if (!ok) return -1;
    LARGE_INTEGER n{};
    QueryPerformanceCounter(&n);
    return double(n.QuadPart) * 1000.0 / double(freq.QuadPart);
}
inline double secMs(double a, double b) { return a < 0 || b < 0 ? 0.0 : b - a; }
// 0.1.16: pursuit candidate diagnostics (collectCands), logged when the candidate count changes or at
// most once per 10 s; ped_info result counters for the current scan and the ped_info error log throttle.
double g_candLogAt = -1e9;
int g_candLogSig = -1;
int g_pedInfoGang = 0, g_pedInfoOther = 0, g_pedInfoErr = 0;
double g_pedInfoErrLogAt = -1e9;
constexpr double kPedInfoErrGap = 10.0;
bool g_gangPursue = false;     // new option: off
bool g_hostilePursue = false;  // new option: off
int g_gangTargets = 0, g_gangPoint = kMax;  // 0 hated gang, 1 threatening, 2 by gang label
float g_gangRadius = 80.f;
int g_station = 0;  // off
int g_stationPatrol = 2;
float g_stationRadius = 6.f, g_stationLeash = 25.f;
int g_climb = 0;  // off
int g_drop = 0, g_avoidWater = 1, g_climbGiveup = 4;

const char* const kHealthNames[] = {"Normal", "Tough (2x)", "Tank (4x)", "Invincible"};
const char* const kSpacingNames[] = {"Tight", "Normal", "Loose", "Wide", "Extra Wide"};
const float kSpacingScales[] = {0.6f, 1.f, 1.6f, 2.4f, 4.0f};
constexpr int kSpacingCount = int(sizeof(kSpacingScales) / sizeof(kSpacingScales[0]));
float spacingScale() {
    return kSpacingScales[g_spacing < 0 ? 0 : g_spacing >= kSpacingCount ? kSpacingCount - 1 : g_spacing];
}
float spaced(float d) { return d * spacingScale(); }

const float kSlots[kMax][2] = {{-1.4f, -1.2f}, {1.4f, -1.2f}, {-2.4f, -2.6f}, {2.4f, -2.6f}, {0.f, -3.0f},
                               {-3.4f, -0.2f}, {3.4f, -0.2f}, {-4.6f, -1.4f}, {4.6f, -1.4f}, {-3.6f, -3.9f},
                               {3.6f, -3.9f},  {0.f, -5.2f}};
Vector3 slotOffset(int slot) {
    const float s = spacingScale();
    float x = kSlots[slot % kMax][0] * s, y = kSlots[slot % kMax][1] * s;
    const float len = std::sqrt(x * x + y * y);
    if (len < 1.2f) {
        if (len < 0.001f)
            y = -1.2f;
        else {
            x *= 1.2f / len;
            y *= 1.2f / len;
        }
    }
    return v3(x, y, 0.f);
}
Vector3 slotPos(const Entity& around, int slot) {
    Vector3 p = coords(around);
    Vector3 off = ncall<Vector3>(N_OFFSET, "GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS", around, slotOffset(slot));
    float z = p.z;
    if (groundZ(off, z) && std::fabs(z - p.z) < 2.5f) off.z = z;
    else off.z = p.z;
    return off;
}

int maxHealth() {
    switch (g_health) {
        case 0: return 200;
        case 2: return 800;
        case 3: return 200;
        default: return 400;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// presets and combat style
// ---------------------------------------------------------------------------------------------------------------

struct Preset {
    const char* label;
    const char* models[3];
};
const Preset kPresets[] = {
    {"Private Security", {"s_m_x_aa_privatesecurityhighend_00", "s_m_x_aa_privatesecurityhigh_00", nullptr}},
    {"Elite Coast Guard",
     {"s_m_x_aa_elitecoastguardheavy_00", "s_m_x_aa_elitecoastguardlight_00", "s_m_x_aa_elitecoastguard_00"}},
    {"Penthouse Security", {"g_m_m_penthouse_security_00", "g_m_m_penthouse_security_01", nullptr}},
    {"Bouncers", {"s_m_m_aa_bouncerhigh_00", "s_m_x_aa_bouncerlow_00", nullptr}},
    {"Guardia", {"g_m_m_guardia_grd_00", "g_m_m_guardia_00", "g_f_m_guardia_00"}},
    {"Hitman", {"cs_the_hitman", "cs_hitman", nullptr}},
    {"Valentina's Bodyguard", {"cs_valentinabodyguard", nullptr, nullptr}},
    {"Female Security",
     {"s_f_x_aa_privatesecurityhighend_00", "s_f_x_di_privatesecurity_00", "s_f_x_aa_securityguard_00"}},
};
const int kPresetCount = int(sizeof kPresets / sizeof kPresets[0]);

// Combat attribute and float ids are the game's own enum values, hardcoded from the build data for build
// 1794606036 (the ids the core build table reads out of the executable). They are not build-independent; an
// unverified id is harmless because every native call is fault-guarded and an unknown attribute is ignored.
struct FlagId {
    int id;
    bool on;
};
struct FloatId {
    int id;
    float v;
};
struct Style {
    int ability, movement, range, targetLoss;
    const FlagId* flags;
    int nflags;
    const FloatId* floats;
    int nfloats;
};

// Stand and shoot: no flee decision, no cover, no charge, no chase, no backing off, no flinching.
const FlagId kStandFlags[] = {
    {7, true},   {43, true},  {38, true},  {42, true},  {48, true},  {50, true},  {54, true},  {23, true},
    {115, true}, {75, true},  {61, true},  {127, true}, {113, true}, {8, false},  {15, false}, {16, false},
    {17, false}, {19, false}, {25, false}, {64, false}, {65, false}, {76, false}, {78, false}, {80, false},
    {90, false}, {96, false}, {102, false}, {122, false}, {123, false}, {124, false}, {144, false}, {145, false},
    {161, false}, {13, false}, {22, false},
};
const FloatId kStandFloats[] = {
    {8, 0.f},   {7, 0.f},   {69, 0.f},   {12, 0.f}, {44, 0.f},
    {48, -1.f}, {50, -1.f}, {55, 250.f}, {30, 100.f}, {61, 100000.f}, {62, 100000.f},
};
// The chase variant of standAndFight: advance and chase on foot, engage from closer.
const FlagId kChaseFlags[] = {
    {7, true},   {43, true},  {38, true},  {42, true},  {48, true},  {50, true},  {54, true},  {23, true},
    {115, true}, {75, true},  {61, true},  {127, true}, {113, true}, {17, true},  {8, false},  {15, false},
    {16, false}, {19, false}, {25, false}, {64, false}, {65, false}, {76, false}, {78, false}, {80, false},
    {90, false}, {96, false}, {102, false}, {122, false}, {123, false}, {124, false}, {144, false}, {145, false},
    {161, false}, {13, false}, {22, false},
};
const FloatId kChaseFloats[] = {
    {8, 0.f},   {7, 0.f},   {69, 0.f},   {12, 0.f}, {44, 2.f},
    {48, -1.f}, {50, -1.f}, {55, 20.f},  {30, 80.f}, {61, 100000.f}, {62, 100000.f},
};
const Style kStandStyle = {2, 0, 3, 0, kStandFlags, static_cast<int>(sizeof kStandFlags / sizeof kStandFlags[0]),
                           kStandFloats, static_cast<int>(sizeof kStandFloats / sizeof kStandFloats[0])};
const Style kChaseStyle = {2, 2, 3, 0, kChaseFlags, static_cast<int>(sizeof kChaseFlags / sizeof kChaseFlags[0]),
                           kChaseFloats, static_cast<int>(sizeof kChaseFloats / sizeof kChaseFloats[0])};

void applyStyle(const Entity& e, const Style& st) {
    ncallv(N_COMBAT_ABILITY, "SET_PED_COMBAT_ABILITY", e, st.ability);
    ncallv(N_COMBAT_MOVE, "SET_PED_COMBAT_MOVEMENT", e, st.movement);
    ncallv(N_COMBAT_RANGE, "SET_PED_COMBAT_RANGE", e, st.range);
    ncallv(N_TARGET_LOSS, "SET_PED_TARGET_LOSS_RESPONSE", e, st.targetLoss);
    for (int i = 0; i < st.nflags; ++i)
        ncallv(N_COMBAT_ATTR, "SET_PED_COMBAT_ATTRIBUTES", e, st.flags[i].id, st.flags[i].on ? 1 : 0);
    for (int i = 0; i < st.nfloats; ++i)
        ncallv(N_COMBAT_FLOAT, "SET_COMBAT_FLOAT", e, st.floats[i].id, st.floats[i].v);
}

// ---------------------------------------------------------------------------------------------------------------
// weapons
// ---------------------------------------------------------------------------------------------------------------
const int kSetCount = 4;
const char* const kSetLabels[] = {"Basic", "Gunslinger", "Heavy", "Stealth"};
// 0.1.18: every hash below is a real weapon in Kerosene's 0.14.5-alpha weapon catalog (data weapons.txt).
// The old tables had nine hashes (0xF802B279, 0x58A6DAA2, 0x98FD64C0, 0x5C8D3FBB, 0xE1697765, 0xF83634D3,
// 0xBD56DB74, 0xB6617F6E, 0x88996B66) that match no weapon in it: the 0.1.17 logs show every give of one
// ending rc=1 (KEROSENE_ERROR), so Heavy and Stealth landed nothing and Basic/Gunslinger came up short. The
// sets are Kerosene's own bodyguard guns (fork src/bodyguards.cpp kLoadouts): first is the gun put in hand
// when it lands, at most two long guns and one handgun (a body carries 2 long guns, 2 handguns, 1 melee).
const uint32_t kSetWeapons[4][3] = {
    {0xF238661Cu, 0x5875B5DCu, 0},              // Basic: Moreland 850 (pump shotgun), Klose K17
    {0x63900E61u, 0xB0942FB7u, 0},              // Gunslinger: Duke Mustang .357, Hawk & Little .38
    {0x5DD5E66Du, 0x8A47693Cu, 0x29EB8AE0u},    // Heavy: Kozlov KZ-59, Goodwin Comshot 12, Fairview Kalinga .50
    {0xEDDA1BF8u, 0xA0F6D6A7u, 0},              // Stealth: Vom Feuer VF5C, Scorpio Nipper .38
};
// Given (in this order) when none of a gun set's guns lands at all, so the guard is not left without a gun.
const uint32_t kFallbackGuns[] = {0x5875B5DCu, 0x42A2194Au};  // Klose K17, Schlamm DW-9
const int kFallbackGunCount = int(sizeof kFallbackGuns / sizeof kFallbackGuns[0]);
struct Melee {
    const char* name;
    uint32_t hash;
};
const Melee kMelee[] = {{"Machete", 0xED6E6008u},  {"Baseball Bat", 0x29E48687u}, {"Combat Knife", 0x4969611Cu},
                        {"Crowbar", 0xD39BACD9u},  {"Brass Knuckles", 0xE9578D10u}};
const int kMeleeCount = int(sizeof kMelee / sizeof kMelee[0]);

// 0.1.21: defined after guardOf.
void noteAction(const Entity& p, const char* what);
void noteGiveLanded(const Entity& p);
bool gunRefused(const Entity& p, uint32_t h);
bool reequipCarried(const Entity& p);

bool hasWeapon(const Entity& p, uint32_t hash) {
    return hash && ncall<bool>(N_HAS_WEAPON, "HAS_PED_GOT_WEAPON", p, hash, 0, 0);
}
uint32_t heldWeapon(const Entity& p) { return ncall<uint32_t>(N_HELD_WEAPON, "_GET_PED_CURRENT_HELD_WEAPON", p); }
void setCurrentWeapon(const Entity& p, uint32_t hash) {
    ncallv(N_SET_WEAPON, "SET_CURRENT_PED_WEAPON", p, hash, 1, 0, 0, 0, 0);
    noteAction(p, "equip");
}
bool isMeleeHash(uint32_t h) {
    for (int i = 0; i < kMeleeCount; ++i)
        if (kMelee[i].hash == h) return true;
    return false;
}
int gunsHeld(const Entity& p, int set) {
    if (set < 0 || set >= kSetCount) return 0;
    int n = 0;
    for (int i = 0; i < 3; ++i)
        if (kSetWeapons[set][i] && hasWeapon(p, kSetWeapons[set][i])) ++n;
    return n;
}
int meleeHeld(const Entity& p) {
    int n = 0;
    for (int i = 0; i < kMeleeCount; ++i)
        if (hasWeapon(p, kMelee[i].hash)) ++n;
    return n;
}
bool meleeFighter(const Entity& p) {
    const uint32_t h = heldWeapon(p);
    return isMeleeHash(h) || (h == 0 && meleeHeld(p) > 0);
}
// 0.1.16: hasWeaponForFight moved below kKnownGuns (it needs the known default guns too).

// Take firearms off a guard so a loadout is what it carries, not an addition to the model's default gun.
// Melee: so the game's combat weapon pick has nothing to fall back to but the melee; a fresh guard of the
// security presets carries a firearm in its default inventory, and SET_CURRENT_PED_WEAPON to a melee
// weapon does not stick against it (0.1.3/0.1.4 field reports: melee guards kept switching back to
// firearms every few seconds). Gun sets (0.1.18): the combat AI picks the best weapon a guard holds, and
// the model's default guns would otherwise stay alongside the set's (Heavy plus a default Moreland 850 is
// not Heavy). Worker fiber only (spawnJob and the re-arm job below), like the item gives: removals may
// wait while the game takes a weapon away.
//
// _REMOVE_PED_WEAPONS_OF_TYPE(ped, carry class) takes one carry class off the body per call (3 = long
// gun, 2 = handgun) - the same native Kerosene's own loadout apply uses to clear a kind (weapons.cpp:241,
// 387). It removes, it neither drops nor stores, and it skips weapons that have no object on the body
// (weapons.cpp:241-245), so a just-created guard's default guns may not be removable yet at spawn time:
// whatever is still held then is cleaned up in play instead, when it has a body object. Kerosene's
// clearKind (:373-405) is the pattern: remove by class, wait for the weapon to leave, give back anything
// not of the kind being cleared. This addon does not carry Kerosene's full weapon catalog, so "carried"
// is probed with HAS_PED_GOT_WEAPON over the known guns table below (every loadout gun, the fallback guns
// and the default guns seen on fresh guards), the melee items, and the set tables; the class of a hash
// comes from the same table (a hash not in it is tried as class 3, then class 2, as Kerosene's loader does
// for unclassified weapons).
struct KnownGun {
    uint32_t hash;
    int cls;  // 3 long gun, 2 handgun
    const char* name;
};
const KnownGun kKnownGuns[] = {
    // Loadout guns (kSetWeapons) and fallback guns:
    {0x5875B5DCu, 2, "Klose K17"},
    {0xF238661Cu, 3, "Moreland 850"},
    {0x63900E61u, 2, "Duke Mustang .357"},
    {0xB0942FB7u, 2, "Hawk & Little .38"},
    {0x5DD5E66Du, 3, "Kozlov KZ-59"},
    {0x8A47693Cu, 3, "Goodwin Comshot 12"},
    {0x29EB8AE0u, 2, "Fairview Kalinga .50"},
    {0xEDDA1BF8u, 3, "Vom Feuer VF5C"},
    {0xA0F6D6A7u, 2, "Scorpio Nipper .38"},
    {0x42A2194Au, 3, "Schlamm DW-9"},
    // Default-inventory guns seen on fresh security guards in 0.1.4 field tests (class by weapon kind):
    {0x298D4E30u, 3, "Duke 556"},
    {0x7F0243FEu, 2, "Pistol (Story Version)"},
};
const int kKnownGunCount = int(sizeof kKnownGuns / sizeof kKnownGuns[0]);

bool isRagdoll(const Entity& p);  // defined below; guardDownNow (below, near stripJob) gates on it

int knownGunClass(uint32_t h) {
    for (int i = 0; i < kKnownGunCount; ++i)
        if (kKnownGuns[i].hash == h) return kKnownGuns[i].cls;
    return 0;  // not in the table: the stripper tries class 3, then class 2
}
const char* weaponLabel(uint32_t h) {
    for (int i = 0; i < kKnownGunCount; ++i)
        if (kKnownGuns[i].hash == h) return kKnownGuns[i].name;
    return "";
}

int weaponSet();  // defined just below the helpers; the strip runs only for the Melee setting
bool giveItemViaKerosene(const Entity& p, uint32_t hash, int32_t ammo, bool equip);  // defined below
bool guardStandDown(const Entity& p);  // defined below; armItemsViaKerosene's settle wait re-checks it

// 0.1.16: the first carried firearm we can name: the kSetWeapons tables, then kKnownGuns (which holds
// the fresh security guards' default-inventory guns: Moreland 850, Duke 556, Pistol Story Version) plus
// the set guns. Only hashes already in this addon's tables are probed - no invented hashes.
// Field 0.1.15: spawn-carried firearms sit outside kSetWeapons and heldWeapon() reads 0 until one is
// equipped, so the old gunsHeld()-only check called an armed guard unarmed ("has no weapon for pursuit:
// arming" / "NO WEAPON after item gives") and it never pursued.
uint32_t carriedFirearmHash(const Entity& p) {
    for (int s = 0; s < kSetCount; ++s)
        for (int i = 0; i < 3; ++i) {
            const uint32_t h = kSetWeapons[s][i];
            if (h && hasWeapon(p, h)) return h;
        }
    for (int i = 0; i < kKnownGunCount; ++i)
        if (hasWeapon(p, kKnownGuns[i].hash)) return kKnownGuns[i].hash;
    return 0;
}
bool hasWeaponForFight(const Entity& p) {
    if (heldWeapon(p)) return true;
    if (meleeHeld(p) > 0) return true;
    // Melee loadout: firearms are stripped at spawn (removeFirearmsViaKerosene). A firearm probe that
    // still hits on a Melee guard is a strip that has not landed yet (no body object) - it must not
    // make the guard look fight-ready, or the melee item give/equip path would be skipped. A Melee guard
    // whose items are confirmed already passed on meleeHeld() above. So the carried-firearm fallback is
    // only for the gun sets and Own Weapons.
    if (weaponSet() == kWeaponMelee) return false;
    return carriedFirearmHash(p) != 0;
}

// Everything of interest on one guard right now: which probe hashes it holds. Kept deliberately cheap.
struct CarriedProbe {
    vector<uint32_t> guns;   // firearms held, from the tables and the seen-default list
    vector<uint32_t> melee;  // melee items held
};

CarriedProbe probeCarried(const Entity& p) {
    CarriedProbe c;
    for (int i = 0; i < kKnownGunCount; ++i)
        if (hasWeapon(p, kKnownGuns[i].hash)) c.guns.push_back(kKnownGuns[i].hash);
    for (int s = 0; s < kSetCount; ++s)
        for (int i = 0; i < 3; ++i) {
            const uint32_t h = kSetWeapons[s][i];
            if (h && hasWeapon(p, h) && std::find(c.guns.begin(), c.guns.end(), h) == c.guns.end())
                c.guns.push_back(h);
        }
    for (int i = 0; i < kMeleeCount; ++i)
        if (hasWeapon(p, kMelee[i].hash)) c.melee.push_back(kMelee[i].hash);
    return c;
}

// Strip firearms off a guard (worker fiber: spawnJob and armJob): remove each probed gun by its class,
// repeat while a class still holds one, and give back any melee the remove also took (via ped_give_weapon,
// never a raw give). Returns the number of guns removed. Callers only call it when item gives work
// (canGiveItems): the set's guns are given back right after. A gun that never leaves usually has no body
// object yet; the spawn log says so and armJob strips it in play.
int removeFirearmsViaKerosene(const Entity& p) {
    if (!alive(p) || gd::off(N_REMOVE_WEAPONS_OF_TYPE)) return 0;
    const CarriedProbe baseline = probeCarried(p);  // melee held before the strip, for the give-back below
    int removed = 0;
    for (int cls = 3; cls >= 2; --cls) {
        for (int attempt = 0; attempt < 4; ++attempt) {
            const CarriedProbe before = probeCarried(p);
            vector<uint32_t> inClass;
            for (uint32_t h : before.guns)
                if (!knownGunClass(h) || knownGunClass(h) == cls) inClass.push_back(h);
            if (inClass.empty()) break;
            ncallv(N_REMOVE_WEAPONS_OF_TYPE, "_REMOVE_PED_WEAPONS_OF_TYPE", p, cls);
            bool gone = false;
            for (int f = 0; f < 45 && !gone; ++f) {
                WAIT(0);
                if (!g_api) return removed;
                for (uint32_t h : inClass)
                    if (!hasWeapon(p, h)) gone = true;
            }
            if (!gone) break;  // nothing left the inventory for this class: stop, do not loop
            for (uint32_t h : inClass)
                if (!hasWeapon(p, h)) ++removed;
        }
    }
    if (!g_api) return removed;
    // Give back any melee a class remove also took (the give-back Kerosene's clearKind does at
    // weapons.cpp:398-406): baseline melee that is no longer held. Through ped_give_weapon only.
    for (uint32_t h : baseline.melee) {
        if (!g_api) break;
        if (!hasWeapon(p, h)) giveItemViaKerosene(p, h, 1, false);
    }
    return removed;
}


// Item gives only through Kerosene's World API ped_give_weapon, never a raw native call from this addon:
// the per-item async give needs a complete 48-byte item block whose type token is a game-internal value an
// addon cannot build, and an incomplete block crashed the game on its own thread (12/19 diag run: the last
// log line was the give; an incomplete block made the game process it and crash). ped_give_weapon waits on
// the game's async task, so it is worker-fiber only (KEROSENE_WRONG_FIBER elsewhere) and returns
// KEROSENE_BAD_HANDLE for a ped that is not in the addon's own lists. The fork's api_ped_give_weapon accepts
// a living ped in the caller's World API lists OR its ABI 1.2 `spawned` list, so guards just made by
// spawn_ped in spawnJob (this addon runs in its own post_job there, worker fiber) can be given items. A
// Kerosene that refuses spawned guards, and a guard reclaimed from state.ini (never in the spawned list),
// gets KEROSENE_BAD_HANDLE: that is expected, collection-only.
bool g_itemsRefused = false;  // a BAD_HANDLE told us this Kerosene will not give items to spawned guards

// Give one weapon through Kerosene's ped_give_weapon. Worker fiber only; the caller re-checks g_api after
// any WAIT before calling this. Returns true when the give landed (KEROSENE_OK, so HAS_PED_GOT_WEAPON holds).
// On KEROSENE_BAD_HANDLE it latches g_itemsRefused and logs once, so every later give is skipped without a
// call; on stock Kerosene (no ped_give_weapon field) it returns false without trying.
bool giveItemViaKerosene(const Entity& p, uint32_t hash, int32_t ammo, bool equip) {
    // KEROSENE_HANDLE_NONE marks the fork World-API header; stock Kerosene 0.14.5-alpha's header has no
    // ped_give_weapon or KeroHandle, so a build against the stock header compiles this to a no-give path.
#ifdef KEROSENE_HANDLE_NONE
    if (g_itemsRefused || !g_api || !KEROSENE_API_HAS(g_api, ped_give_weapon) || !hash || !p.valid()) return false;
    const KeroHandle h{p.a, p.b};
    const int32_t rc = g_api->ped_give_weapon(g_ctx, h, hash, ammo > 0 ? ammo : 1, equip ? 1 : 0);
    if (rc == KEROSENE_OK) return true;
    if (rc == KEROSENE_BAD_HANDLE) {
        g_itemsRefused = true;
        klog(1, "items: this Kerosene refuses item gives for spawned guards; loadouts cannot be given");
    } else if (rc != KEROSENE_NOT_ACTIVE && rc != KEROSENE_WRONG_FIBER) {
        klog(1, "items: give %s %08X rc=%d", weaponLabel(hash), unsigned(hash), int(rc));
    }
    return false;
#else
    (void)p; (void)hash; (void)ammo; (void)equip;
    static bool logged = false;  // once: say the build's header has no ped_give_weapon, so "no items" is visible
    if (!logged) {
        logged = true;
        klog(1, "items: this Kerosene header has no ped_give_weapon (World API); loadout items cannot be given");
    }
    return false;
#endif
}

int weaponSet() {
    if (g_weapon == kWeaponNone || g_weapon == kWeaponMelee) return g_weapon;
    if (g_weapon < 0 || g_weapon >= kSetCount) return kDefaultWeaponSet;
    return g_weapon;
}

// Whether item gives can work on this host: the fork World API's ped_give_weapon (KEROSENE_HANDLE_NONE marks
// that header), not refused for good (g_itemsRefused) and a live API. On stock Kerosene without it, gun
// loadouts cannot be applied and the addon leaves each guard the guns it spawned with.
bool canGiveItems() {
#ifdef KEROSENE_HANDLE_NONE
    return !g_itemsRefused && g_api && KEROSENE_API_HAS(g_api, ped_give_weapon);
#else
    return false;
#endif
}

bool inSetGuns(int set, uint32_t h) {
    if (h && set >= 0 && set < kSetCount)
        for (int i = 0; i < 3; ++i)
            if (kSetWeapons[set][i] == h) return true;
    return false;
}
bool inFallbackGuns(uint32_t h) {
    for (int i = 0; i < kFallbackGunCount; ++i)
        if (kFallbackGuns[i] == h) return true;
    return false;
}
// Every gun of the set is carried. 0.1.21: a gun refused for this guard (lost twice within kGunRefuseWindow)
// does not count, so a guard keeping the rest of its set counts as complete for repair purposes (and one
// whose every set gun is refused has nothing left to wait for; the fallback pair covers it when it keeps none).
bool setComplete(const Entity& p, int set) {
    if (set < 0 || set >= kSetCount) return false;
    for (int i = 0; i < 3; ++i) {
        const uint32_t h = kSetWeapons[set][i];
        if (!h || gunRefused(p, h)) continue;
        if (!hasWeapon(p, h)) return false;
    }
    return true;
}
// A gun that belongs neither to the guard's set nor to the fallback pair: the model's own default guns.
bool isForeignGun(int set, uint32_t h) { return !inSetGuns(set, h) && !inFallbackGuns(h); }
bool foreignIsStuck(const Entity& p, uint32_t h);  // 0.1.19: defined after guardOf (uses Guard)
bool hasForeignGun(const Entity& p, int set) {
    const CarriedProbe c = probeCarried(p);
    for (uint32_t h : c.guns)
        if (isForeignGun(set, h) && !foreignIsStuck(p, h)) return true;
    return false;
}
uint32_t firstCarriedSetGun(const Entity& p, int set) {
    if (set < 0 || set >= kSetCount) return 0;
    for (int i = 0; i < 3; ++i) {
        const uint32_t h = kSetWeapons[set][i];
        if (h && !gunRefused(p, h) && hasWeapon(p, h)) return h;  // 0.1.21: a refused gun is not equipped
    }
    return 0;
}
// "Moreland 850, Klose K17"; "none" when empty. Names come from the known guns table.
string gunNames(const vector<uint32_t>& guns) {
    string s;
    for (uint32_t h : guns) {
        const char* nm = weaponLabel(h);
        s += fmt("%s%s", s.empty() ? "" : ", ", nm[0] ? nm : "unknown gun");
    }
    return s.empty() ? "none" : s;
}

// Tick-safe arming pass. Never waits and never gives items (item gives are worker-fiber only: see
// giveItemViaKerosene). A gun set puts the first set gun the guard carries in hand; while the re-arm job is
// still giving them, or the model's own default gun is all it has, that gun is equipped so it can fight.
// 0.1.18: the GIVE_WEAPON_COLLECTION give is gone - it gives an NPC nothing (Kerosene's own loadout code and
// the 0.1.17 logs: "armed (collection)" guards holding no set gun).
void armNow(Entity p) {
    if (!alive(p)) return;
    const int set = weaponSet();
    if (set == kWeaponNone) {
        if (!hasWeaponForFight(p)) return;  // nothing held: armJob gives the default set
        if (heldWeapon(p) == 0) {
            // 0.1.16: armed on paper (a carried firearm) but nothing in hand: equip what it carries.
            const uint32_t pick = carriedFirearmHash(p);
            if (pick) setCurrentWeapon(p, pick);
        }
        return;
    }
    if (set == kWeaponMelee) {
        // Item gives happen in spawnJob/armJob (worker fiber); here, on whichever fiber: a guard that
        // already holds a melee weapon keeps it. Otherwise the melee combat style below is all it gets.
        uint32_t pick = 0;
        if (hasWeapon(p, kMelee[0].hash)) pick = kMelee[0].hash;
        else if (hasWeapon(p, kMelee[1].hash)) pick = kMelee[1].hash;
        else
            for (int i = 2; i < kMeleeCount && !pick; ++i)
                if (hasWeapon(p, kMelee[i].hash)) pick = kMelee[i].hash;
        if (pick) setCurrentWeapon(p, pick);
        ncallv(N_COMBAT_ABILITY, "SET_PED_COMBAT_ABILITY", p, 2);
        ncallv(N_COMBAT_RANGE, "SET_PED_COMBAT_RANGE", p, 0);
        return;
    }
    uint32_t pick = firstCarriedSetGun(p, set);
    if (!pick) pick = carriedFirearmHash(p);
    if (pick) {
        setCurrentWeapon(p, pick);
        ncallv(N_COMBAT_ABILITY, "SET_PED_COMBAT_ABILITY", p, 2);
        ncallv(N_COMBAT_RANGE, "SET_PED_COMBAT_RANGE", p, 2);
    }
}

// Worker fiber only: give one weapon and wait (up to 45 frames) for HAS_PED_GOT_WEAPON to confirm it. The
// give is async (Kerosene waits on the game's task, the item still has to land in the inventory): the 0.1.15
// Melee lesson, applied to every loadout gun in 0.1.18. Re-checks g_api/alive/standDown after every WAIT.
bool giveLand(const Entity& p, uint32_t hash, int32_t ammo) {
    if (!giveItemViaKerosene(p, hash, ammo, false)) return false;
    if (hasWeapon(p, hash)) {
        noteGiveLanded(p);
        return true;
    }
    for (int f = 0; f < 45; ++f) {
        WAIT(0);
        if (!g_api || !alive(p) || guardStandDown(p)) return false;
        if (hasWeapon(p, hash)) {
            noteGiveLanded(p);
            return true;
        }
    }
    return false;
}

// The item half of arming, worker fiber only (spawnJob, and the re-arm job in armJob): every missing item
// of the chosen loadout through Kerosene's ped_give_weapon, then the first carried one is equipped. Melee:
// the kMelee items. Gun set: each missing gun of kSetWeapons[set]; if none of the set ended up held, the
// fallback guns kFallbackGuns. setOverride >= 0 forces the set (armJob uses kDefaultWeaponSet for Own
// Weapons when the guard has no gun at all); -1 = weaponSet(). Returns how many gives landed. g_api is
// re-checked before every call (a WAIT inside a give can land after shutdown cleared it).
int armItemsViaKerosene(const Entity& p, int setOverride = -1) {
#ifdef KEROSENE_HANDLE_NONE
    if (g_itemsRefused || !g_api || !KEROSENE_API_HAS(g_api, ped_give_weapon) || !alive(p)) return 0;
    const int set = setOverride >= 0 ? setOverride : weaponSet();
    int given = 0;
    if (set == kWeaponMelee) {
        for (int i = 0; i < kMeleeCount; ++i) {
            if (!g_api || g_itemsRefused) break;
            const uint32_t hash = kMelee[i].hash;
            if (!hash || hasWeapon(p, hash)) continue;
            if (giveLand(p, hash, 1)) ++given;
            if (!g_api || !alive(p) || guardStandDown(p)) break;
        }
        if (g_api && alive(p) && !guardStandDown(p)) {
            for (int i = 0; i < kMeleeCount; ++i)
                if (hasWeapon(p, kMelee[i].hash)) {
                    setCurrentWeapon(p, kMelee[i].hash);
                    break;
                }
        }
        return given;
    }
    if (set == kWeaponNone || set < 0 || set >= kSetCount) return 0;
    for (int i = 0; i < 3; ++i) {
        if (!g_api || g_itemsRefused) break;
        const uint32_t hash = kSetWeapons[set][i];
        // 0.1.21: a set gun refused for this guard (lost twice within kGunRefuseWindow) is not given again;
        // it fights with the set guns it keeps (setComplete ignores the refused ones).
        if (!hash || hasWeapon(p, hash) || gunRefused(p, hash)) continue;
        if (giveLand(p, hash, 250)) ++given;
        if (!g_api || !alive(p) || guardStandDown(p)) break;
    }
    if (g_api && alive(p) && !guardStandDown(p) && !g_itemsRefused && gunsHeld(p, set) == 0) {
        // Keeps none of the set (all refused, or none landed): the existing fallback pair, minus any refused.
        for (int i = 0; i < kFallbackGunCount; ++i) {
            const uint32_t hash = kFallbackGuns[i];
            if (!hash || hasWeapon(p, hash) || gunRefused(p, hash)) continue;
            if (giveLand(p, hash, 250)) ++given;
            if (!g_api || !alive(p) || guardStandDown(p)) break;
        }
    }
    if (g_api && alive(p) && !guardStandDown(p)) {
        uint32_t pick = firstCarriedSetGun(p, set);
        for (int i = 0; i < kFallbackGunCount && !pick; ++i)
            if (hasWeapon(p, kFallbackGuns[i])) pick = kFallbackGuns[i];
        if (pick) setCurrentWeapon(p, pick);
    }
    return given;
#else
    (void)p; (void)setOverride;
    return 0;
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// guard bookkeeping
// ---------------------------------------------------------------------------------------------------------------

struct Guard {
    Entity ped;
    string name;
    Entity target, pursue, post, wp, ride;
    double deadAt = 0, seatSince = 0, exitSince = 0, taskedAt = 0, stuckSince = 0, leashAt = 0;
    // Ride tracking (0.1.9): rideAt is the last time the guard was seen inside g.ride or was seated into it;
    // a remembered ride that has not been real for a few seconds is dropped (see think()). The two log
    // times throttle the vehicle leave / fight-on-foot pursuit lines.
    double rideAt = 0, rideLogAt = 0, ridePursueLogAt = 0;
    float lastDist = 0;
    bool regrouping = false, stepping = false, banished = false;
    float stepOff = 0;
    double stepUntil = 0, stepAt = 0;
    double hurtYouAt = 0;
    int fightingYou = 0;
    vector<double> turns;
    bool firingAtYou = false;
    int afterYou = 0;
    bool stealthRateApplied = false;  // 0.1.11: SET_PED_MOVE_RATE_OVERRIDE(kStealthMoveRate) is set on this ped
    bool pursueActive = false;
    int pursueKind = 0, pursuePhase = 0;
    double pursueAt = 0, pursueProgressAt = 0, pursueLogAt = 0, pursueFightAt = 0;
    bool pursueRetried = false, pursueProvoked = false;
    float pursueLastDist = 0;
    int pursueHp = 0;
    double pursueHurtAt = 0;
    int station = 0;  // 0 none, 1 wait, 2 patrol
    float wpDist = 0;
    int wpSlot = -1;
    double wpAt = 0, stationAt = 0, stationLogAt = 0;
    double climbAt = 0, climbEpisodeAt = 0, climbLogAt = 0, climbApplyAt = 0;
    double armAt = 0, unarmedLogAt = 0;
    double pursueFoughtAt = 0;     // 0.1.20: last time a shot or damage was seen (or the close phase began)
    double chaseLogAt = 0;         // 0.1.20: chase diagnostics, one line per kChaseLogGap
    // 0.1.22: the ped this guard is heading for is in another interior than the guard (pursuit, direct foe,
    // or you while following): debounced verdict, episode clock and moves taken.
    SpaceWatch pursueSpace, directSpace, followSpace;
    double breachLogAt = -1e9;     // 0.1.22: last "no clear spot beside" line
    // 0.1.23: fear watch (fearWatch): when the guard was hired, sample/log/clear clocks and clears so far.
    // 0.1.26: fearEpisode = real fear being acted on (budget resets when it ends); fleeTraceLeft = probe lines
    // left in this episode; lastFearMask/threatLogAt throttle "responding to threat" only logging.
    double bornAt = -1e9, fearProbeAt = -1e9, fearLogAt = -1e9, fearClearAt = -1e9, threatLogAt = -1e9;
    int fearClears = 0;
    bool fearEpisode = false;
    int fleeTraceLeft = 0;
    int lastFearMask = 0;
    int gunMask = 0, gunMaskSet = -1;  // 0.1.20: set guns seen on this guard at the last look, and for which set
    double gunProbeAt = 0;         // 0.1.21: last set-gun sample (dense for kGunDenseWindow s after a give)
    double gunLostAt[3] = {-1e9, -1e9, -1e9};  // 0.1.21: last time set gun i (of the current set) left this guard
    uint32_t gunLostHash[3] = {};
    uint32_t refusedGun[3] = {};   // 0.1.21: set guns lost twice within kGunRefuseWindow: not given to this guard
    int refusedGunN = 0;           // (setComplete ignores them, a carried gun is equipped; Rearm resets)
    double lastGiveAt = -1e9;      // 0.1.21: last confirmed item give to this guard (worker fiber, giveLand)
    char lastAction[32] = {};      // 0.1.21: last action this addon applied to this guard (noteAction)
    double lastActionAt = -1e9;
    // 0.1.21: direct-foe engagement (updateDirect): closing on g.target, or fighting it close.
    bool directActive = false, directChase = false;
    double directAt = 0, directProgressAt = 0, directTaskAt = 0, directLogAt = -1e9;
    float directLastDist = 0;
    int directStage = 0;           // 0 attack task given, 1 re-register/clear/equip/re-task, 2 provoke/re-task
    struct DroppedFoe {
        Entity ped;
        double until = 0;
        int drops = 0;
    };
    DroppedFoe dropped[4] = {};    // foes dropped for this guard only, with a cooldown (30/90/300 s)
    int droppedN = 0;
    double rearmFailLogAt = -1e9;  // 0.1.13: last "still unarmed after re-arm" log for this guard (10 s throttle, worker job)
    // 0.1.19: automatic re-arm pacing. repairTries counts the automatic repair jobs queued for this guard
    // since it was last stable; a gun lost again right after a give would otherwise make the watchdog
    // re-give it every few seconds and stutter the game (12/22 22:29 session: 90 jobs in 90 s).
    int repairTries = 0;
    double lastRepairAt = -1e9, firstRepairAt = -1e9, completeSince = -1e9;
    bool repairStopped = false;     // after kRepairWaitCount automatic tries: manual Rearm only
    uint32_t stuckForeign[4] = {};
    int stuckForeignN = 0;          // model guns that survived a strip: never stripped for again
    double goodAt = -1e9;           // last job that left the set complete and clean
    bool meleeLogged = false;
    double meleeHoldAt = 0;
    uint32_t meleeHoldLoggedFor = 0;
    // Down state (0.1.8). Latched while the guard looks down; no tasking/regroup/arm/health work until it
    // dies or the latch clears (recovery rule in think()'s guard health loop).
    bool standDown = false;
    bool standDownCritical = false;  // 0.1.15: latched at hp <= guardDownHp(): never stability-clears
    int standDownHp = 0;          // health last seen while latched (a drop restarts the stability timer)
    double standDownDropAt = 0;   // last time health dropped while latched
    int standDownClearedHp = 0;   // hp at which a ragdoll-only latch was cleared: ragdoll re-latches only below it
    double standDownRagdollClearAt = -1e9;  // 0.1.15: time of last ragdoll-only stability clear (10 s re-latch cooldown)
    double stripAt = 0;            // last on-demand strip queued for this guard (throttle)
    bool stripInFlight = false;    // one strip job at a time per guard
    uint32_t stripFailsHash = 0;   // a hash whose class took nothing twice: stop trying it for this guard
    int stripFails = 0;
    int climbTries = 0;
    bool climbGivenUp = false;
    Vector3 climbFrom{};
    float climbGoalDist = 0;
    bool climbHit = false;
    float climbDist = 0;
    double climbProbeAt = 0;
};

struct Foe {
    Entity ped;
    double seen = 0;
    bool ordered = false;
    double orderedAt = 0;
    bool direct = false;
};
const float kForget = 8.f, kOrderTimeout = 45.f;

struct Memo {
    Entity target, guard;
    double until = 0, lastFailure = 0;
    int failures = 0, kind = 0;
    bool squad = false, logged = false;
};

vector<Guard> g_guards;
vector<Foe> g_foes;
vector<Memo> g_memo;
double g_now = 0;
bool g_loaded = false;
double g_nextThink = 0, g_nextRegroup = 0, g_nextRegister = 0;
// 0.1.13: single-flight + backoff for the re-arm job (armAllAsync/armJob), the same pattern as the
// per-guard stripInFlight/g_stripParam pair: armAllAsync sets g_armInFlight before post_job and armJob
// clears it on every exit (RAII); a failed post clears it and backs off 2 s. The queue-failure line is
// throttled to once per 10 s globally. Only tick-side code touches g_armNextAt/g_armFailLogAt.
bool g_armInFlight = false;
double g_armNextAt = 0;
double g_armFailLogAt = -1e9;
char g_armWhy[16] = {};  // 0.1.19: trigger of the queued arm job ("watchdog", "pursuit", ...) for its logs
Entity g_player{};
Entity g_aimed{};
double g_aimedAt = 0;

// station state
bool g_stationed = false;
int g_stationMode = 0;
bool g_stationVisit = false, g_stationSkipVisit = false;
Vector3 g_entrance{};
float g_entranceHeading = 0;
bool g_haveEntrance = false;
Vector3 g_patrol[4]{};
bool g_patrolOk[4]{};
bool g_inside = false, g_insideJump = false;
Entity g_stationPlayer{};
double g_stationClearAt = 0;
struct Sample {
    Vector3 pos;
    float heading;
};
vector<Sample> g_insideSamples;

Guard* guardOf(const Entity& e) {
    for (Guard& g : g_guards)
        if (same(g.ped, e)) return &g;
    return nullptr;
}
bool isGuard(const Entity& e) { return e.valid() && guardOf(e) != nullptr; }

// 0.1.21: a set gun refused for this guard (lost twice within kGunRefuseWindow): not given to it again and
// ignored by setComplete; reset by menu Rearm or a loadout change (resetAutoRepair(g, true)).
bool gunRefused(const Entity& p, uint32_t h) {
    const Guard* g = guardOf(p);
    if (!g || !h) return false;
    for (int i = 0; i < g->refusedGunN; ++i)
        if (g->refusedGun[i] == h) return true;
    return false;
}

// 0.1.21 diagnostics: remember the last action this addon applied to a guard (equip, clear tasks, harden,
// task fight, ...) and when, so a "gun lost" line can say what the guard was doing right before. Only a
// handle and a string literal; finds the guard by handle (guardOf), so it is safe on either fiber.
void noteAction(const Entity& p, const char* what) {
    Guard* g = guardOf(p);
    if (!g) return;
    snprintf(g->lastAction, sizeof g->lastAction, "%s", what ? what : "?");
    g->lastActionAt = g_now;
}
// 0.1.21: a confirmed item give to a guard (worker fiber, giveLand): the dense set-gun sampling window and
// the "ms after last give" part of a "gun lost" line run from here.
void noteGiveLanded(const Entity& p) {
    Guard* g = guardOf(p);
    if (g) g->lastGiveAt = g_now;
}

// 0.1.19: a gun that survived a strip (the game re-adds the model's default gun, or it cannot be removed
// mid-task). Remembered per guard so the watchdog stops stripping for it after one real attempt.
bool foreignIsStuck(const Entity& p, uint32_t h) {
    const Guard* g = guardOf(p);
    if (!g) return false;
    for (int i = 0; i < g->stuckForeignN; ++i)
        if (g->stuckForeign[i] == h) return true;
    return false;
}
void noteStuckForeign(const Entity& p, uint32_t h, const char* name) {
    Guard* g = guardOf(p);
    if (!g || !h) return;
    for (int i = 0; i < g->stuckForeignN; ++i)
        if (g->stuckForeign[i] == h) return;
    if (g->stuckForeignN >= 4) return;
    g->stuckForeign[g->stuckForeignN++] = h;
    klog(1, "set: %s still carries %08X (%s) after removing its firearms; leaving that gun alone from now on",
         g->name.c_str(), unsigned(h), name && name[0] ? name : "unknown gun");
}

// 0.1.19: automatic repair pacing (watchdog and the pursuit no-weapon trigger). Waits before automatic
// try 2, 3 and 4; after the 4th try the guard is left to the manual re-arm actions. The count resets only
// after the guard has been complete and clean for kStableComplete, on a new loadout pick, or on a manual
// Arm Now / Rearm. A single give that holds is therefore repaired once, while a gun lost right after every
// give backs off (0 s, 10 s, 30 s, 90 s) and then stops instead of looping.
const double kRepairWait[] = {0.0, 10.0, 30.0, 90.0};
const int kRepairWaitCount = 4;
const double kStableComplete = 30.0;
bool repairDue(const Guard& g, double now) {
    if (g.repairStopped) return false;
    if (g.repairTries <= 0) return true;
    if (g.repairTries >= kRepairWaitCount) return false;
    return now - g.lastRepairAt >= kRepairWait[g.repairTries];
}
void noteRepairQueued(Guard& g, double now) {
    if (g.repairTries <= 0) g.firstRepairAt = now;
    g.lastRepairAt = now;
    ++g.repairTries;
    if (g.repairTries >= kRepairWaitCount) {
        g.repairStopped = true;
        klog(1, "auto re-arm stopped for %s: loadout still broken after %d tries in %.0f s (a gun is lost again after each give); use Rearm in the menu",
             g.name.c_str(), g.repairTries, now - g.firstRepairAt);
    }
}
void resetAutoRepair(Guard& g, bool forgetStuck) {
    g.repairTries = 0;
    g.lastRepairAt = g.firstRepairAt = g.completeSince = -1e9;
    g.repairStopped = false;
    if (forgetStuck) {
        g.stuckForeignN = 0;
        // 0.1.21: menu Rearm / loadout change also lets a refused set gun be given to this guard again.
        g.refusedGunN = 0;
        for (int i = 0; i < 3; ++i) {
            g.gunLostAt[i] = -1e9;
            g.gunLostHash[i] = 0;
        }
    }
}
void resetAutoRepairAll(bool forgetStuck) {
    for (Guard& g : g_guards) resetAutoRepair(g, forgetStuck);
}

// -----------------------------------------------------------------------------------------------------------
// down state (proven-safe signals only)
// -----------------------------------------------------------------------------------------------------------
// 0.1.8: the two bleed-out status natives added in 0.1.6 faulted in this game build (12/21 07:37:
// 0xC0000005, then a 20 s stall and a crash) and are never called again (their ids are gone from the
// native enum above). A living guard is observed down with the pre-0.1.6 isDown-style signals instead: health at or below a
// quarter of its configured maximum (never above 100), or ragdolled with at most 100 health - the low
// health and posture of a bleed-out. The Guard::standDown latch then keeps it down: think/regroup/station/
// arm/health/strip work all skip it (see those sites) and clearTasks is never called on it.
int guardDownHp() { return std::min(100, maxHealth() / 4); }
bool guardDownNow(const Entity& p) {
    if (!alive(p)) return false;
    const int hp = health(p);
    if (hp <= guardDownHp()) return true;
    return isRagdoll(p) && hp <= 100;
}
// True when the ped is a guard that is standing down, or a ped that looks down right now. Used by the
// worker-fiber jobs (stripJob, armJob) to re-check a ped before working on it.
bool guardStandDown(const Entity& p) {
    const Guard* g = guardOf(p);
    return (g && g->standDown) || guardDownNow(p);
}
// A ragdoll-only latch (healthy hp, see Guard::standDownCritical) whose health has not dropped for this
// long, and that is not ragdolled, is not bleeding out: the latch clears (think(), guard health loop) and
// normal work resumes. A critical-hp latch never clears this way (0.1.15).
constexpr double kStandDownStable = 4.5;
// A ragdoll-only latch that stability-cleared will not re-latch on ragdoll alone for this long (unless hp
// dropped below the cleared level): stops the latch -> 4.5 s clear -> resume -> latch cycle in a fight.
constexpr double kStandDownRagdollCooldown = 10.0;

// -----------------------------------------------------------------------------------------------------------
// on-demand melee strip (worker fiber): a Melee guard still holding a firearm H in play loses it here.
// Queueing lives in the tick (regroup); this runs in a post_job, so the remove and any give-back may
// wait. The job param packs H (hash) in the high word and the ped handle's `a` in the low word; it finds
// the guard by that handle and re-checks it is still alive and still ours before every native. The guard
// is re-found at the end (the list may have moved). Class of H: the known table, else try 3 then 2; a
// class that took nothing twice for the same hash on this guard stops being tried for it.
struct StripJobParam {
    Entity ped;
    uint32_t hash;
};
StripJobParam* g_stripParam = nullptr;  // one strip at a time, squad-wide (jobs are cheap; the throttle is per guard)

void stripJob(void* user) {
    StripJobParam* sp = static_cast<StripJobParam*>(user);
    if (!sp) return;
    // Ownership: the job owns the param from here on. The queueing side deletes it only when post_job
    // refused to enqueue it (see regroup); once queued, the job deletes it on every exit through this
    // guard, and the guard clears the squad-wide in-flight pointer only while it still points here, so a
    // stale job can never clear a newer job's throttle flag (and never use freed memory).
    struct StripDone {
        StripJobParam* sp;
        ~StripDone() {
            if (g_stripParam == sp) g_stripParam = nullptr;
            delete sp;
        }
    };
    StripDone done{sp};
    const Entity ped = sp->ped;
    const uint32_t hash = sp->hash;
    auto finish = [&](const char* how) {
        if (Guard* g = guardOf(ped)) {
            g->stripInFlight = false;
            klog(0, "melee strip: %s %s", g->name.c_str(), how);
        }
    };
    if (!g_api || !alive(ped) || !isGuard(ped) || weaponSet() != kWeaponMelee || guardStandDown(ped)) {
        if (Guard* g = guardOf(ped)) g->stripInFlight = false;
        return;
    }
    if (!hash || isMeleeHash(hash) || gd::off(N_REMOVE_WEAPONS_OF_TYPE)) {
        if (Guard* g = guardOf(ped)) g->stripInFlight = false;
        return;
    }
    if (!hasWeapon(ped, hash)) {
        // Already gone (someone else took it, or it was never carried): nothing to do.
        if (Guard* g = guardOf(ped)) g->stripInFlight = false;
        return;
    }
    const CarriedProbe baseline = probeCarried(ped);
    int firstClass = knownGunClass(hash);
    const int classes[2] = {firstClass ? firstClass : 3, firstClass ? (firstClass == 3 ? 2 : 3) : 2};
    bool removedNow = false;
    int tookClass = 0;
    for (int ci = 0; ci < 2 && !removedNow; ++ci) {
        const int cls = classes[ci];
        ncallv(N_REMOVE_WEAPONS_OF_TYPE, "_REMOVE_PED_WEAPONS_OF_TYPE", ped, cls);
        bool gone = false;
        for (int f = 0; f < 45 && !gone; ++f) {
            WAIT(0);
            if (!g_api || !alive(ped) || guardStandDown(ped)) {
                if (Guard* g = guardOf(ped)) g->stripInFlight = false;
                return;
            }
            if (!hasWeapon(ped, hash)) gone = true;
        }
        if (gone) {
            removedNow = true;
            tookClass = cls;
            break;
        }
        if (Guard* g = guardOf(ped)) {
            if (g->stripFailsHash == hash) ++g->stripFails;
            else {
                g->stripFailsHash = hash;
                g->stripFails = 1;
            }
        }
        if (ci == 0 && firstClass) break;  // a table class is definitive: one failed try is enough
    }
    if (!g_api || !alive(ped) || guardStandDown(ped)) {
        if (Guard* g = guardOf(ped)) g->stripInFlight = false;
        return;
    }
    // Give back any melee the remove also took, and put the melee back in hand if the pick changed.
    for (uint32_t h : baseline.melee) {
        if (!g_api) break;
        if (!hasWeapon(ped, h)) giveItemViaKerosene(ped, h, 1, false);
    }
    if (!g_api || !alive(ped) || guardStandDown(ped)) {
        if (Guard* g = guardOf(ped)) g->stripInFlight = false;
        return;
    }
    if (removedNow) {
        uint32_t pick = 0;
        for (int i = 0; i < kMeleeCount; ++i)
            if (hasWeapon(ped, kMelee[i].hash)) {
                pick = kMelee[i].hash;
                break;
            }
        if (pick) {
            setCurrentWeapon(ped, pick);
            ncallv(N_COMBAT_ABILITY, "SET_PED_COMBAT_ABILITY", ped, 2);
            ncallv(N_COMBAT_RANGE, "SET_PED_COMBAT_RANGE", ped, 0);
        }
        if (Guard* g = guardOf(ped)) {
            g->stripFails = 0;  // a success clears the strike for this guard
            g->stripFailsHash = 0;
        }
    }
    char buf[96];
    if (removedNow) snprintf(buf, sizeof buf, "removed %08X (class %d)", unsigned(hash), tookClass);
    else snprintf(buf, sizeof buf, "could not remove %08X (class %d took nothing)", unsigned(hash), classes[0]);
    finish(buf);
}


int aliveCount() {
    int n = 0;
    for (const Guard& g : g_guards)
        if (g.deadAt == 0 && alive(g.ped)) ++n;
    return n;
}

void saveSettings();
void saveState();
bool armAllAsync(const char* why, bool allGuards = true, const vector<Entity>* only = nullptr);
bool deleteGuardPed(const Entity& ped);
void endDirect(Guard& g);  // 0.1.21: defined with the direct-foe engagement; used by enterStation/exitStation

// ---------------------------------------------------------------------------------------------------------------
// basic ped control
// ---------------------------------------------------------------------------------------------------------------

void ignoreEvents(const Entity& p) {
    ncallv(N_BLOCK_EVENTS, "SET_BLOCKING_OF_NON_TEMPORARY_EVENTS", p, 1);
    ncallv(N_KEEP_TASK, "SET_PED_KEEP_TASK", p, 1);
}
void clearTasks(const Entity& p, bool immediate) {
    if (immediate)
        ncallv(N_CLEAR_TASKS_IMM, "CLEAR_PED_TASKS_IMMEDIATELY", p, 0, 0);
    else
        ncallv(N_CLEAR_TASKS, "CLEAR_PED_TASKS", p, 0, 0);
    noteAction(p, immediate ? "clear tasks (immediate)" : "clear tasks");
}
void taskFight(const Entity& p, const Entity& t) {
    ncallv(N_TASK_COMBAT, "TASK_COMBAT_PED", p, t, 0, 0, 0, 0);
    noteAction(p, "task fight");
}
void taskFollow(const Entity& p, const Entity& leader, const Vector3& off, float pace) {
    ncallv(N_TASK_FOLLOW, "TASK_FOLLOW_TO_OFFSET_OF_ENTITY", p, leader, off, pace, -1, 0.75f, 1, 0, 0, 0, 0);
    noteAction(p, "task follow");
}
void taskStand(const Entity& p) {
    ncallv(N_TASK_STAND, "TASK_STAND_STILL", p, -1);
    noteAction(p, "task stand");
}
void taskGo(const Entity& p, const Vector3& to, float pace) {
    ncallv(N_TASK_GO, "TASK_GO_TO_COORD_ANY_MEANS", p, to, pace, Entity{}, 0, 0, 0.f);
    noteAction(p, "task go");
}
void taskFace(const Entity& p, const Vector3& at) {
    ncallv(N_TASK_FACE, "TASK_TURN_PED_TO_FACE_COORD", p, at, 0);
    noteAction(p, "task face");
}
void taskClimb(const Entity& p) {
    ncallv(N_TASK_CLIMB, "TASK_CLIMB", p, 0);
    noteAction(p, "task climb");
}
void registerTarget(const Entity& p, const Entity& t) { ncallv(N_REGISTER_TARGET, "REGISTER_TARGET", p, t, 1); }
void forgetTarget(const Entity& p, const Entity& t) { ncallv(N_REMOVE_TARGET, "_REMOVE_TARGET", p, t); }
Entity currentTarget(const Entity& p) { return ncall<Entity>(N_CUR_TARGET, "GET_CURRENT_TARGET_FOR_PED", p); }
bool inCombatWith(const Entity& p, const Entity& q) { return ncall<bool>(N_IN_COMBAT, "IS_PED_IN_COMBAT", p, q); }
bool isShooting(const Entity& p) { return ncall<bool>(N_IS_SHOOTING, "IS_PED_SHOOTING", p); }
bool isFacing(const Entity& p, const Entity& q) { return ncall<bool>(N_FACING, "IS_PED_FACING_PED", p, q); }
bool isRagdoll(const Entity& p) { return ncall<bool>(N_RAGDOLL, "IS_PED_RAGDOLL", p); }
bool isFalling(const Entity& p) { return ncall<bool>(N_FALLING, "IS_PED_FALLING", p); }
bool isDown(const Entity& p) {
    if (!alive(p)) return true;
    if (health(p) <= 20) return true;
    return isRagdoll(p) && health(p) <= 100;
}
// isDown is for targets and candidates (health / ragdoll only since 0.1.8; the two bleed-out status natives
// are gone). Guards have their own latched down state: Guard::standDown, set from guardDownNow() and maintained in
// think()'s guard health loop. A standing-down guard gets no tasking, no clearTasks, no regroup, station,
// arm, health or strip work until it dies or the latch clears (see think()'s guard health loop).

void setEntityHealth(const Entity& p, int hp) {
    ncallv(N_SET_MAX_HEALTH, "SET_PED_MAX_HEALTH", p, hp);
    ncallv(N_SET_HEALTH, "SET_ENTITY_HEALTH", p, hp, Entity{}, 0, 0);
}

void setRagdoll(const Entity& p, bool allowed) {
    ncallv(N_CAN_RAGDOLL, "SET_PED_CAN_RAGDOLL", p, allowed ? 1 : 0);
    ncallv(N_RAGDOLL_IMPACT, "SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT", p, allowed ? 1 : 0);
}
void resistKnockdown(const Entity& p) {
    ncallv(N_RAGDOLL_BLOCK, "SET_RAGDOLL_BLOCKING_FLAGS", p, 1 | 16);
    ncallv(N_KNOCKED_VEH, "SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE", p, 1);
}
void setAim(const Entity& p) {
    ncallv(N_ACCURACY, "SET_PED_ACCURACY", p, 100);
    ncallv(N_SHOOT_RATE, "SET_PED_SHOOT_RATE", p, 400);
}

uint32_t playerSide() {
    const Entity me = playerPed();
    return me.valid() ? ncall<uint32_t>(N_REL_GROUP, "GET_PED_RELATIONSHIP_GROUP_HASH", me) : 0;
}

void makeOurs(const Entity& p) {
    ncallv(N_LAW, "SET_PED_LAW_BEHAVIOUR", p, 0);
    const uint32_t side = playerSide();
    if (side) {
        ncallv(N_SET_REL_GROUP, "SET_PED_RELATIONSHIP_GROUP_HASH", p, side);
        ncallv(N_SET_REL_DEFAULT, "SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH", p, side);
        ncallv(N_CAN_DAMAGE_BY_REL, "SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP", p, 0, side);
    }
}

// 0.1.25: SET_PED_FLEE_ATTRIBUTES(ped, flags, enable) is a read-modify-write on an 11-bit mask
// ([ped+0x1580], bits 0..0x7FF): enable=true sets the listed bits, enable=false clears only the listed
// bits. flags=0 with enable=false therefore clears nothing. 0x7FF with enable=false clears all 11.
constexpr int kFleeAttrAll = 0x7FF;

// 0.1.24: the game's threat/fear response. The 0.1.24 log showed guards staying afraid although
// clearing tasks and re-hardening ran once a second: the combat style (AlwaysFight, DisableFleeFromCombat)
// does not stop this reaction. _SET_ENTITY_THREAT_TIER(ped, tier, p2) sets the entity's threat tier
// (the native accepts tiers 0..3; 0 is the lowest) and is fault-guarded like every other native.
void calmFear(const Entity& p) {
    ncallv(N_FLEE_ATTR, "SET_PED_FLEE_ATTRIBUTES", p, kFleeAttrAll, 0);  // 0.1.25: really clear all 11 bits
    ncallv(N_THREAT_TIER, "_SET_ENTITY_THREAT_TIER", p, 0, 0);
}

void harden(const Entity& p) {
    ignoreEvents(p);
    setAim(p);
    applyStyle(p, kStandStyle);
    ncallv(N_FLEE_ATTR, "SET_PED_FLEE_ATTRIBUTES", p, kFleeAttrAll, 0);  // 0.1.25: no flee attributes
    ncallv(N_CLEAR_DEFAREA, "REMOVE_PED_DEFENSIVE_AREA", p, 0);
    resistKnockdown(p);
    noteAction(p, "harden");
}

void brace(const Entity& p) {
    const bool god = g_health == 3;
    ignoreEvents(p);
    ncallv(N_SET_INVINCIBLE, "SET_ENTITY_INVINCIBLE", p, god ? 1 : 0);
    setRagdoll(p, !god);
}

void applyClimb(const Entity& p) {
    ncallv(N_CAN_CLIMB, "SET_CAN_CLIMB", p, 1);
    ncallv(N_CAN_VAULT, "SET_CAN_AUTO_VAULT", p, g_climb ? 1 : 0);
}
void applyClimbAll() {
    for (const Guard& g : g_guards)
        if (alive(g.ped)) applyClimb(g.ped);
}

void applyHealth() {
    for (Guard& g : g_guards)
        if (alive(g.ped) && !g.standDown) {  // healing a guard standing down (bleeding out) would stand it up
            setEntityHealth(g.ped, maxHealth());
            brace(g.ped);
        }
}

void enlist(Entity p, bool arm) {
    ncallv(N_MISSION_ENTITY, "SET_ENTITY_AS_MISSION_ENTITY", p, 1, 1);
    makeOurs(p);
    const Entity me = playerPed();
    if (!g_hold && me.valid()) {
        ncallv(N_JOIN_GROUP, "SET_PED_AS_GROUP_MEMBER", p, me);
        ncallv(N_GROUP_TELEPORT, "SET_PED_CAN_TELEPORT_TO_GROUP_LEADER", p, me, 0);
    }
    harden(p);
    calmFear(p);  // 0.1.24: lowest threat tier from the start
    setEntityHealth(p, maxHealth());
    brace(p);
    clearTasks(p, true);
    applyClimb(p);
    if (arm) armNow(p);
}

// ---------------------------------------------------------------------------------------------------------------
// nearby peds (the game's own list; the ring sample is only a fallback)
// ---------------------------------------------------------------------------------------------------------------

bool readablePtr(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
    return true;
}

template <class Accept>
bool scanNearbyRaw(Entity self, Accept accept) {
    alignas(16) uint64_t buf[8] = {};
    ncallv(N_NEARBY_PEDS, "GET_PED_NEARBY_PEDS", self, reinterpret_cast<Any>(buf), -1);
    __try {
        const uint64_t arr = buf[0];
        if (!readablePtr(arr, 0x30)) return false;
        const uint64_t* q = reinterpret_cast<const uint64_t*>(arr);
        const uint64_t count = q[2];
        if (count > 512) return false;
        if (count == 0) return true;
        if (!readablePtr(arr + 0x28, size_t(count) * 16)) return false;
        for (uint64_t i = 0; i < count; ++i) {
            Entity e{};
            e.a = q[5 + i * 2];
            e.b = q[6 + i * 2];
            if (e.valid()) accept(e);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void nearbyPeds(float radius, int max, vector<Entity>& out) {
    out.clear();
    const Entity self = playerPed();
    if (!self.valid()) return;
    const Vector3 c = coords(self);
    auto accept = [&](const Entity& e) {
        // 0.1.16: no size cap here. GET_PED_NEARBY_PEDS returns peds in pool order, not by distance, so
        // capping before the sort kept whichever peds came first in the pool and threw away the rest -
        // at radius 500 the first `max` could exclude every gang ped. Collect all, sort, then truncate.
        if (same(e, self)) return;
        for (const Entity& o : out)
            if (same(o, e)) return;
        if (!isPed(e) || ncall<bool>(N_IS_PLAYER, "IS_PED_A_PLAYER", e)) return;
        if (dist(coords(e), c) > radius) return;
        out.push_back(e);
    };
    bool managed = false;
    if (!gd::off(N_NEARBY_PEDS)) managed = scanNearbyRaw(self, accept);
    if (!managed && !gd::off(N_COORDS)) {
        const float r = radius * 0.6f;
        for (int i = 0; i < 8 && int(out.size()) < max; ++i) {
            Vector3 p = c;
            p.x += r * std::cos(i * 0.785398f);
            p.y += r * std::sin(i * 0.785398f);
            Entity found{};
            if (ncall<bool>(N_CLOSEST_PED, "GET_CLOSEST_PED", p, radius * 0.5f, 1, 1,
                            reinterpret_cast<Any>(&found), 0, 0, 0, 0))
                accept(found);
        }
    }
    std::sort(out.begin(), out.end(), [&](const Entity& a, const Entity& b) {
        return dist(coords(a), c) < dist(coords(b), c);
    });
    if (int(out.size()) > max) out.resize(size_t(max));
}

// ---------------------------------------------------------------------------------------------------------------
// who is hostile (the addon classifies this itself; core's Ped ESP does it in Kerosene's visuals)
// ---------------------------------------------------------------------------------------------------------------

bool inCombatWithSquad(const Entity& p) {
    for (const Guard& g : g_guards)
        if (alive(g.ped) && inCombatWith(p, g.ped)) return true;
    return false;
}
// By-gang-label (Gang Targets option 2): a ped is a gang target when Kerosene's ped_info reports
// category == KEROSENE_CATEGORY_GANG, whatever its relation to the player. api_ped_info needs no
// ownership (byContext + size checks, then BAD_HANDLE only for a missing/not-a-ped handle), and the call
// is from-anywhere, so the tick may use it. Cost stays bounded: the category is cached per ped handle
// for at least 2 s and collectCands scans at most the existing 24 nearby peds. Without ped_info (stock
// Kerosene) this falls back to the hate check and logs once.
#ifdef KEROSENE_HANDLE_NONE
struct GangCacheEntry {
    Entity ped;
    uint32_t category = KEROSENE_CATEGORY_OTHER;
    double at = -1e9;
};
GangCacheEntry g_gangCache[64];
int g_gangCacheNext = 0;
bool g_gangLabelMissLogged = false;
#endif

bool relationHatesPlayer(const Entity& p);  // defined just below; gangByLabel falls back to it

#ifdef KEROSENE_HANDLE_NONE
bool gangByLabel(const Entity& p, double now) {
    if (!g_api || !KEROSENE_API_HAS(g_api, ped_info)) {
        if (!g_gangLabelMissLogged) {
            g_gangLabelMissLogged = true;
            if (g_api) klog(1, "gang label: this Kerosene has no ped_info; falling back to the hate check");
        }
        return relationHatesPlayer(p);  // no ped_info: fail to the option-0 rule
    }
    int staleSlot = -1;
    for (int s = 0; s < int(sizeof g_gangCache / sizeof g_gangCache[0]) && staleSlot < 0; ++s) {
        GangCacheEntry& e = g_gangCache[s];
        if (e.ped.valid() && same(e.ped, p)) {
            if (now - e.at < 2.0) return e.category == KEROSENE_CATEGORY_GANG;
            staleSlot = s;  // stale entry for this ped: refresh it in place below
        }
    }
    KeroPedInfoV1 info{};
    info.size = sizeof info;
    const KeroHandle h{p.a, p.b};
    const int32_t rc = g_api->ped_info(g_ctx, h, &info);
    if (rc != KEROSENE_OK) {
        // 0.1.16: keep the hate-check fallback, but say (once per 10 s) that ped_info is failing.
        ++g_pedInfoErr;
        if (now - g_pedInfoErrLogAt > kPedInfoErrGap) {
            g_pedInfoErrLogAt = now;
            klog(1, "pursuit: ped_info failed rc=%d (falling back to hate check)", int(rc));
        }
        return relationHatesPlayer(p);
    }
    if (info.category == KEROSENE_CATEGORY_GANG) ++g_pedInfoGang;
    else ++g_pedInfoOther;
    GangCacheEntry& slot = g_gangCache[staleSlot >= 0 ? staleSlot : g_gangCacheNext];
    if (staleSlot < 0) g_gangCacheNext = (g_gangCacheNext + 1) % int(sizeof g_gangCache / sizeof g_gangCache[0]);
    slot.ped = p;
    slot.category = info.category;
    slot.at = now;
    return info.category == KEROSENE_CATEGORY_GANG;
}
#else
// Stock addon header: no ped_info / KeroPedInfoV1, so gang labels always fall back to the hate check.
bool gangByLabel(const Entity& p, double now) {
    (void)now;
    return relationHatesPlayer(p);
}
#endif

bool relationHatesPlayer(const Entity& p) {
    const Entity me = playerPed();
    if (!me.valid()) return false;
    return ncall<uint32_t>(N_REL_BETWEEN, "GET_RELATIONSHIP_BETWEEN_PEDS", p, me) == 5;  // 5 = hate
}
bool hostileToUs(const Entity& p) {
    const Entity me = playerPed();
    if (!p.valid() || same(p, me) || isGuard(p) || !alive(p)) return false;
    // Fighting the player or a guard. NOT isShooting: in a war every fighter fires at someone, and
    // calling that "hostile to us" marked the whole 48-ped war as our foe every tick (0.1.6 field log).
    if (inCombatWith(p, me) || inCombatWithSquad(p)) return true;
    return false;
}

// ---------------------------------------------------------------------------------------------------------------
// shared scan state (0.1.10): one nearby snapshot and one small per-ped derived-data cache per think() cycle
// ---------------------------------------------------------------------------------------------------------------
// think() used to call nearbyPeds() up to three times per tick (scanFoes at kThreatRadius/64, collectCands at
// g_gangRadius/64, markEspAssault at g_gangRadius/24), each re-reading coords/relationship/group/combat for the
// same peds. Now one snapshot is built lazily (at most once per think) at the largest radius and cap the
// features enabled this cycle need; the three scans filter that list by their own radius and cap (the snapshot
// is sorted by distance from the player, so "first N within radius" is the same list each scan built for itself
// before). Per-ped derived values are cached for the cycle only and dropped at the next beginScanCycle().

constexpr int kScanCacheMax = 64;

struct PedInfo {
    Entity ped{};
    bool hasCoords = false;
    Vector3 pos{};
    bool hasPed = false, pedOk = false;
    bool hasAlive = false, aliveOk = false;
    bool hasDown = false, downOk = false;
    bool hasGroup = false, groupOk = false;
    bool hasAttacks = false, attacksOk = false;
    bool hasFights = false, fightsOk = false;
    bool hasHostile = false, hostileOk = false;
};
vector<PedInfo> g_pedInfo;

PedInfo* pedInfo(const Entity& e) {
    if (!e.valid()) return nullptr;
    for (PedInfo& pi : g_pedInfo)
        if (same(pi.ped, e)) return &pi;
    if (int(g_pedInfo.size()) >= kScanCacheMax) return nullptr;  // full: compute uncached for this ped
    g_pedInfo.push_back(PedInfo{});
    g_pedInfo.back().ped = e;
    return &g_pedInfo.back();
}

bool cachedIsPed(const Entity& e) {
    if (PedInfo* pi = pedInfo(e)) {
        if (!pi->hasPed) {
            pi->pedOk = isPed(e);
            pi->hasPed = true;
        }
        return pi->pedOk;
    }
    return isPed(e);
}
bool cachedAlive(const Entity& e) {
    const bool pedOk = cachedIsPed(e);
    if (PedInfo* pi = pedInfo(e)) {
        if (!pi->hasAlive) {
            pi->aliveOk = pedOk && !ncall<bool>(N_IS_DEAD, "IS_ENTITY_DEAD", e);
            pi->hasAlive = true;
        }
        return pi->aliveOk;
    }
    return pedOk && !ncall<bool>(N_IS_DEAD, "IS_ENTITY_DEAD", e);
}
Vector3 cachedCoords(const Entity& e) {
    if (PedInfo* pi = pedInfo(e)) {
        if (!pi->hasCoords) {
            pi->pos = coords(e);
            pi->hasCoords = true;
        }
        return pi->pos;
    }
    return coords(e);
}
// Same rule as isDown(): not alive, health <= 20, or ragdolled with health <= 100. Cached per cycle.
bool cachedDown(const Entity& e) {
    const bool live = cachedAlive(e);
    if (PedInfo* pi = pedInfo(e)) {
        if (!pi->hasDown) {
            bool down = false;
            if (!live) {
                down = true;
            } else {
                const int hp = health(e);
                if (hp <= 20)
                    down = true;
                else
                    down = isRagdoll(e) && health(e) <= 100;
            }
            pi->downOk = down;
            pi->hasDown = true;
        }
        return pi->downOk;
    }
    if (!live) return true;
    const int hp = health(e);
    if (hp <= 20) return true;
    return isRagdoll(e) && health(e) <= 100;
}
bool cachedGroupMember(const Entity& e, const Entity& me) {
    if (PedInfo* pi = pedInfo(e)) {
        if (!pi->hasGroup) {
            pi->groupOk = ncall<bool>(N_GROUP_MEMBER, "IS_PED_GROUP_MEMBER", e, me, 0);
            pi->hasGroup = true;
        }
        return pi->groupOk;
    }
    return ncall<bool>(N_GROUP_MEMBER, "IS_PED_GROUP_MEMBER", e, me, 0);
}
bool cachedAttacksPlayer(const Entity& e, const Entity& me) {
    if (PedInfo* pi = pedInfo(e)) {
        if (!pi->hasAttacks) {
            pi->attacksOk = inCombatWith(e, me);
            pi->hasAttacks = true;
        }
        return pi->attacksOk;
    }
    return inCombatWith(e, me);
}
bool cachedFightsSquad(const Entity& e) {
    if (PedInfo* pi = pedInfo(e)) {
        if (!pi->hasFights) {
            pi->fightsOk = inCombatWithSquad(e);
            pi->hasFights = true;
        }
        return pi->fightsOk;
    }
    return inCombatWithSquad(e);
}
// 0.1.17: a ped fighting only the guard(s) chasing it is that chase, not an attack on the squad. provokeTarget()
// makes it fight its guard, so without this the next scan would put it in g_foes and stop everyone else's
// pursuit and follow again. Attacking you, or a guard that is not chasing it, still makes it a foe.
bool privateChase(const Entity& e, const Entity& me) {
    bool chased = false;
    for (const Guard& g : g_guards)
        if (g.pursueActive && same(g.pursue, e)) chased = true;
    if (!chased || cachedAttacksPlayer(e, me)) return false;
    for (const Guard& g : g_guards) {
        if (g.pursueActive && same(g.pursue, e)) continue;
        if (g.deadAt == 0 && alive(g.ped) && inCombatWith(e, g.ped)) return false;
    }
    return true;
}
// hostileToUs() for the scans, cached for this think cycle (same rule, same short-circuit order).
bool cachedHostile(const Entity& e, const Entity& me) {
    if (PedInfo* pi = pedInfo(e))
        if (pi->hasHostile) return pi->hostileOk;
    bool v = false;
    if (!e.valid() || same(e, me) || isGuard(e) || !cachedAlive(e))
        v = false;
    else
        v = cachedAttacksPlayer(e, me) || cachedFightsSquad(e);
    if (PedInfo* pi = pedInfo(e)) {
        pi->hostileOk = v;
        pi->hasHostile = true;
    }
    return v;
}

// Shared snapshot ------------------------------------------------------------

bool g_snapBuilt = false;
float g_cycleRadius = 0.f;
int g_cycleMax = 0;
vector<Entity> g_snapPeds;
vector<float> g_snapDists;
Vector3 g_snapCenter{};

// Adaptive scan cadence state (see scanDue).
double g_scanEpoch = 0;
double g_nextScanFoes = 0, g_nextScanEsp = 0, g_nextScanCands = 0;
bool g_scanInit = false, g_scanHotPrev = false;
double g_lastPlayerShotAt = -1e9;
constexpr double kScanActiveEvery = 0.25, kScanIdleEvery = 1.0;
constexpr double kScanPhaseFoes = 0.0, kScanPhaseEsp = 0.33, kScanPhaseCands = 0.66;

// Resets the cycle's snapshot and ped cache and works out the largest radius/cap any enabled feature needs
// this cycle. The snapshot itself is only built when a due scan actually asks for it (ensureSnapshot).
void beginScanCycle() {
    g_snapBuilt = false;
    g_snapPeds.clear();
    g_snapDists.clear();
    g_pedInfo.clear();
    g_cycleRadius = 0.f;
    g_cycleMax = 0;
    const auto want = [&](float radius, int max) {
        if (radius > g_cycleRadius) g_cycleRadius = radius;
        if (max > g_cycleMax) g_cycleMax = max;
    };
    if (g_defend) want(kThreatRadius, 64);
    if (g_gangPursue || g_hostilePursue) want(g_gangRadius, 64);
    if (g_espAssault) want(g_gangRadius, 24);
}

// Mirrors nearbyPeds() (same accepts: not self, no duplicates, a ped, not a player, within radius; same ring
// fallback when the game's list is unreadable) but records each distance once and seeds the per-cycle
// coordinate cache, so the scans filter on cached values instead of calling coords/isPed again.
void buildSnapshot(Entity self, float radius, int max, const Vector3& c) {
    struct Found {
        Entity ped;
        float d;
    };
    vector<Found> found;
    auto accept = [&](const Entity& e) {
        // 0.1.16: no size cap before the sort (GET_PED_NEARBY_PEDS order is pool order, not distance, so a
        // pre-sort cap could fill up with far ambient peds and leave out every gang ped). Collect all
        // accepted peds within radius, sort by distance, then truncate to `max`. scanNearbyRaw rejects
        // counts over 512, so `found` stays bounded.
        if (same(e, self)) return;
        for (const Found& o : found)
            if (same(o.ped, e)) return;
        if (!cachedIsPed(e) || ncall<bool>(N_IS_PLAYER, "IS_PED_A_PLAYER", e)) return;
        const float d = dist(cachedCoords(e), c);
        if (d > radius) return;
        found.push_back(Found{e, d});
    };
    bool managed = false;
    if (!gd::off(N_NEARBY_PEDS)) managed = scanNearbyRaw(self, accept);
    if (!managed && !gd::off(N_COORDS)) {
        const float r = radius * 0.6f;
        for (int i = 0; i < 8 && int(found.size()) < max; ++i) {
            Vector3 p = c;
            p.x += r * std::cos(i * 0.785398f);
            p.y += r * std::sin(i * 0.785398f);
            Entity closest{};
            if (ncall<bool>(N_CLOSEST_PED, "GET_CLOSEST_PED", p, radius * 0.5f, 1, 1, reinterpret_cast<Any>(&closest), 0, 0, 0, 0))
                accept(closest);
        }
    }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.d < b.d; });
    const size_t keep = found.size() < size_t(max > 0 ? max : 0) ? found.size() : size_t(max > 0 ? max : 0);
    g_snapPeds.reserve(keep);
    g_snapDists.reserve(keep);
    for (size_t i = 0; i < keep; ++i) {
        g_snapPeds.push_back(found[i].ped);
        g_snapDists.push_back(found[i].d);
    }
}

void ensureSnapshot() {
    if (g_snapBuilt) return;
    g_snapBuilt = true;
    if (g_cycleRadius <= 0.f || g_cycleMax <= 0) return;
    const Entity self = playerPed();
    if (!self.valid()) return;
    g_snapCenter = coords(self);
    buildSnapshot(self, g_cycleRadius, g_cycleMax, g_snapCenter);
}

// Next staggered idle slot for a scan's phase (epoch + phase + k * 1 s, strictly after now).
double nextIdleSlot(double now, double phase) {
    const double k = std::floor((now - g_scanEpoch - phase) / kScanIdleEvery + 1e-6) + 1.0;
    return g_scanEpoch + phase + k * kScanIdleEvery;
}

// Per-scan due gate. When the squad is hot (foes, pursuits, guard/player in combat, player just shot) a scan
// runs on every 0.25 s think tick; when idle it runs once per second on its own offset phase. A scan that is
// not due returns before touching its lists.
bool scanDue(double now, double& next, double phase, bool hot) {
    if (hot) {
        next = now + kScanActiveEvery;
        return true;
    }
    if (now + 1e-9 < next) return false;
    next = nextIdleSlot(now, phase);
    return true;
}

// "Active" for the scan cadence: any foe, any pursuit or guard target, a guard in combat with the player,
// or the player shooting (or having shot within the last 2 s). Cheap reads only; everything else the scans
// find becomes a foe/pursuit and keeps the cadence active from then on.
bool scansActive(double now, const Entity& me) {
    if (!g_foes.empty()) return true;
    for (const Guard& g : g_guards) {
        if (g.deadAt != 0) continue;
        if (g.pursueActive || g.target.valid()) return true;
        if (inCombatWith(g.ped, me)) return true;
    }
    if (isShooting(me)) g_lastPlayerShotAt = now;
    if (now - g_lastPlayerShotAt < 2.0) return true;
    return false;
}

bool isFoe(const Entity& e) {
    for (const Foe& f : g_foes)
        if (same(f.ped, e)) return true;
    return false;
}
bool isDirectFoe(const Entity& e) {
    for (const Foe& f : g_foes)
        if (same(f.ped, e)) return f.direct;
    return false;
}
void markFoe(const Entity& p, double now, bool ordered = false, bool refresh = true, bool direct = false) {
    for (Foe& f : g_foes)
        if (same(f.ped, p)) {
            if (refresh) f.seen = now;
            if (direct) f.direct = true;
            if (ordered) {
                f.ordered = true;
                f.orderedAt = now;
            }
            return;
        }
    Foe f;
    f.ped = p;
    f.seen = now;
    f.ordered = ordered;
    f.orderedAt = ordered ? now : 0;
    f.direct = direct;
    g_foes.push_back(f);
}

// ---------------------------------------------------------------------------------------------------------------
// pursuit (gang and hostile, escalating cooldowns with decay)
// ---------------------------------------------------------------------------------------------------------------

const Memo* coolingMemo(const Entity& target, double now) {
    for (const Memo& m : g_memo)
        if (same(m.target, target) && now < m.until) return &m;
    return nullptr;
}
void rememberPursuit(Entity target, Entity guard, double now, bool squad, int kind) {
    Memo* memo = nullptr;
    for (Memo& m : g_memo)
        if (same(m.target, target)) memo = &m;
    if (!memo) {
        if (int(g_memo.size()) >= kPursueMemo) g_memo.erase(g_memo.begin());
        g_memo.push_back(Memo{});
        memo = &g_memo.back();
        memo->target = target;
        memo->kind = kind;
    }
    if (now - memo->until < 15.0 && memo->failures > 0) {
        // a burst of failures on one target escalates as one episode
    } else if (now > memo->until + 60.0) {
        memo->failures = 0;
    }
    memo->failures = memo->failures < 1 ? 1 : memo->failures + 1;
    double cool = memo->failures == 1 ? kPursueCooldown : memo->failures == 2 ? kPursueCooldown2 : kPursueCooldown3;
    if (kind == kKindGang && squad) cool = std::min(cool, double(kPursueCooldown2));  // gang cap 90 s
    memo->until = now + cool;
    memo->lastFailure = now;
    memo->squad = squad;
    memo->guard = guard;
    memo->logged = false;
}

void endPursuit(Guard& g, const char* reason, double now, bool keepTarget = false) {
    if (!g.pursueActive) return;
    if (now - g.pursueLogAt > kPursueLogGap) {
        klog(0, "%s stops pursuing (%s)", g.name.c_str(), reason);
        g.pursueLogAt = now;
    }
    // Only chase failures go on cooldown. Everything else (ended, target down, guard down,
    // station, ...) is not a failure of this target and must not create or extend a memo: in a war the
    // old always-remember rule put every target on a squad 30-90 s cooldown the moment it fired a shot
    // (0.1.6 field log: 51 "(ended)" stops, 6 "cooling down (89 s left)" lines).
    const bool chaseFailure = reason && (!strcmp(reason, "stalled") || !strcmp(reason, "timed out") ||
                                        !strcmp(reason, "out of range") || !strcmp(reason, "no combat"));
    if (chaseFailure) {
        const bool noCombat = strstr(reason, "combat") != nullptr;
        rememberPursuit(g.pursue, g.ped, now, !noCombat, g.pursueKind);
    }
    g.pursueActive = false;
    g.pursue = Entity{};
    if (!keepTarget) g.target = Entity{};
    g.taskedAt = 0;
    g.pursueRetried = g.pursueProvoked = false;
    g.pursueFightAt = 0;
    g.pursueFoughtAt = 0;
    g.pursueLastDist = 0;
    g.pursueHp = 0;
    g.pursueHurtAt = 0;
    g.pursueKind = 0;
    g.pursuePhase = 0;
    g.pursueSpace = SpaceWatch{};
}

struct Cand {
    Entity ped;
    float d = 0;
    int kind = 0;
};
void collectCands(vector<Cand>& out, double now, bool hot) {
    if (!(g_gangPursue || g_hostilePursue)) return;
    if (g_hold || g_stationed || g_playerStealth) {
        // 0.1.12: say why no new pursuit starts, at most once per 10 s per reason
        const char* why = g_hold ? "holding position" : g_stationed ? "stationed" : "mirroring stealth";
        double& at = g_hold ? g_pauseLogHoldAt : g_stationed ? g_pauseLogStationAt : g_pauseLogStealthAt;
        if (now - at > kPauseLogGap) {
            at = now;
            klog(0, "pursuit paused: %s", why);
        }
        return;
    }
    if (!scanDue(now, g_nextScanCands, kScanPhaseCands, hot)) return;  // not due: out is left untouched
    out.clear();
    g_pedInfoGang = g_pedInfoOther = g_pedInfoErr = 0;  // 0.1.16: per-scan ped_info result counters
    const Entity me = playerPed();
    if (!me.valid()) return;
    // 0.1.12: the wanted-level gate is gone; candidates are collected at any wanted level.
    const float radius = g_gangRadius;
    const Vector3 c = cachedCoords(me);
    ensureSnapshot();  // shared list (same 64 cap, built at the largest radius needed this cycle)
    auto add = [&](const Entity& p, bool haveD, float dIn) {
        if (int(out.size()) >= kMax) return;
        if (!p.valid() || same(p, me) || isGuard(p) || !cachedAlive(p) || cachedDown(p)) return;
        if (cachedGroupMember(p, me)) return;
        const float d = haveD ? dIn : dist(cachedCoords(p), c);
        if (d > radius) return;
        const bool hostile = cachedHostile(p, me);
        bool gang = false;
        // 0.1.16: mode 1 ("Threatening only") was gang=false for every ped, so with hostile pursuit off it
        // could never pursue anything. A threatening hated ped is hostile above; in mode 1 it also counts
        // as a gang target, so gang pursuit alone can take it (see `kind` below). Modes 0 and 2 unchanged.
        if (g_gangTargets == 0) gang = !hostile && relationHatesPlayer(p);
        else if (g_gangTargets == 1) gang = hostile && relationHatesPlayer(p);
        else if (g_gangTargets == 2) gang = !hostile && gangByLabel(p, g_now);
        if (!hostile && !gang) return;
        // Mode 1 with both pursuit switches on stays hostile (as before); with hostile pursuit off and gang
        // pursuit on, a threatening hated ped is pursued as a gang target instead of being dropped.
        const bool gangOnlyMode1 = g_gangTargets == 1 && gang && !g_hostilePursue && g_gangPursue;
        const int kind = hostile && !gangOnlyMode1 ? kKindHostile : kKindGang;
        if (kind == kKindGang && !g_gangPursue) return;
        if (kind == kKindHostile && !g_hostilePursue) return;
        for (Cand& o : out)
            if (same(o.ped, p)) {
                if (kind > o.kind) o.kind = kind;
                return;
            }
        out.push_back(Cand{p, d, kind});
    };
    // a war is 48 fighters plus guards and ambient; 24 missed most of it (the snapshot keeps the 64 cap)
    int scanned = 0;
    for (size_t i = 0; i < g_snapPeds.size(); ++i) {
        if (g_snapDists[i] > radius || scanned >= 64) break;  // snapshot is sorted by distance from the player
        ++scanned;
        add(g_snapPeds[i], true, g_snapDists[i]);
    }
    for (const Foe& f : g_foes) add(f.ped, false, 0.f);
    std::sort(out.begin(), out.end(), [](const Cand& a, const Cand& b) {
        if (a.kind != b.kind) return a.kind > b.kind;
        return a.d < b.d;
    });
    // 0.1.16 diagnostics: collectCands failed silently in 0.1.15 (zero pursuit lines all session). Say
    // what the scan saw - when the candidate count changes or at most once per 10 s.
    int nHostile = 0, nGang = 0;
    for (const Cand& cd : out) (cd.kind == kKindHostile ? nHostile : nGang)++;
    const int sig = int(out.size());
    if (sig != g_candLogSig || now - g_candLogAt >= kPauseLogGap) {
        g_candLogSig = sig;
        g_candLogAt = now;
        if (g_gangTargets == 2)
            klog(0, "pursuit: candidates hostile=%d gang=%d (snapshot %d, scanned %d) ped_info gang=%d other=%d err=%d",
                 nHostile, nGang, int(g_snapPeds.size()), scanned, g_pedInfoGang, g_pedInfoOther, g_pedInfoErr);
        else
            klog(0, "pursuit: candidates hostile=%d gang=%d (snapshot %d, scanned %d)", nHostile, nGang,
                 int(g_snapPeds.size()), scanned);
    }
}

bool beginPursuit(Guard& g, const Cand& c, double now) {
    const Memo* m = coolingMemo(c.ped, now);
    if (m) {
        if (!m->logged) {
            const_cast<Memo*>(m)->logged = true;
            klog(0, "%s: pursuit target cooling down (%.0f s left)", g.name.c_str(), m->until - now);
        }
        return false;
    }
    g.pursueActive = true;
    g.pursue = c.ped;
    g.target = Entity{};
    g.pursueKind = c.kind;
    g.pursuePhase = 1;
    g.pursueAt = g.pursueProgressAt = now;
    g.pursueLogAt = 0;
    g.pursueFightAt = 0;
    g.pursueFoughtAt = 0;
    g.chaseLogAt = now;
    g.pursueRetried = g.pursueProvoked = false;
    g.pursueLastDist = c.d;
    g.pursueHp = health(c.ped);
    g.pursueHurtAt = 0;
    g.pursueSpace = spaceStart(g.ped, c.ped, now);
    klog(0, "%s pursues %s (%s, %.0f m)", g.name.c_str(), c.kind == kKindGang ? "gang" : "hostile", "target", c.d);
    return true;
}

void provokeTarget(const Entity& p, const Entity& guard, double) {
    registerTarget(guard, p);
    taskFight(p, guard);
    // 0.1.17: no markFoe here. This chase target belongs to this guard alone (g.pursue/g.target); putting
    // it in the squad-wide g_foes made every other guard take it as a direct fight and blocked their own
    // pursuits/follow (06:41 session: 7 guards parked ~50 m away, only the provoking guard pursued). If the
    // ped attacks the player or a guard not chasing it, scanFoes() makes it a foe (see privateChase()).
}

void timelineFollow(Guard& g, const Entity& target, float behind, double now);

// 0.1.20 diagnostics: say when a set gun leaves a guard's body and what it was doing (12/24 log: the long gun was gone
// ~10 s after a confirmed give, cause unknown). 0.1.21: sampled every tick for kGunDenseWindow s after a give
// (within ~0.25 s) and every kGunLazyEvery s otherwise; the line adds ms since the last give and the last
// action this addon applied to the guard (noteAction), the 12/25 log had Moreland 850 gone from guards 1-3
// about every 6 s while Klose K17 stayed. A set gun lost twice within kGunRefuseWindow is refused for this
// guard: one log line, not given again, not counted by setComplete, a kept set gun equipped (armNow).
void watchGuns(Guard& g) {
    const int set = weaponSet();
    if (set < 0 || set >= kSetCount) {
        g.gunMaskSet = -1;
        return;
    }
    const bool dense = g_now - g.lastGiveAt <= kGunDenseWindow;
    if (!dense && g.gunMaskSet == set && g_now - g.gunProbeAt < kGunLazyEvery) return;
    g.gunProbeAt = g_now;
    int mask = 0;
    for (int i = 0; i < 3; ++i)
        if (kSetWeapons[set][i] && hasWeapon(g.ped, kSetWeapons[set][i])) mask |= 1 << i;
    bool refusedNow = false;
    if (g.gunMaskSet == set) {
        for (int i = 0; i < 3; ++i) {
            if (!(g.gunMask & (1 << i)) || (mask & (1 << i))) continue;
            const uint32_t h = kSetWeapons[set][i];
            const Entity t = g.pursueActive ? g.pursue : g.target;
            const float d = t.valid() ? dist(coords(g.ped), coords(t)) : -1.f;
            const long sinceGive = g.lastGiveAt > -1e8 ? long((g_now - g.lastGiveAt) * 1000.0) : -1L;
            const bool hadAction = g.lastAction[0] != 0;
            const long sinceAct = hadAction ? long((g_now - g.lastActionAt) * 1000.0) : -1L;
            klog(1, "gun lost: %s no longer has %08X; now holding %08X, %s phase %d, target %.0f m, in combat %d, ragdoll %d, hp %d, arm job %s, %ld ms after last give, last action %s %ld ms ago",
                 g.name.c_str(), unsigned(h), unsigned(heldWeapon(g.ped)),
                 g.pursueActive ? "chasing" : g.target.valid() ? "fighting" : "following", g.pursuePhase, d,
                 t.valid() && inCombatWith(g.ped, t) ? 1 : 0, isRagdoll(g.ped) ? 1 : 0, health(g.ped),
                 g_armInFlight ? "running" : "idle", sinceGive, hadAction ? g.lastAction : "-", sinceAct);
            const bool repeat = g.gunLostHash[i] == h && g_now - g.gunLostAt[i] <= kGunRefuseWindow;
            g.gunLostHash[i] = h;
            g.gunLostAt[i] = g_now;
            if (repeat && !gunRefused(g.ped, h)) {
                if (g.refusedGunN < 3) g.refusedGun[g.refusedGunN++] = h;
                refusedNow = true;
                klog(1, "set: %s loses %08X twice within %.0f s; no longer giving it to this guard (it keeps its other set guns; Rearm or a loadout change resets)",
                     g.name.c_str(), unsigned(h), kGunRefuseWindow);
            }
        }
    }
    g.gunMask = mask;
    g.gunMaskSet = set;
    if (refusedNow && alive(g.ped)) armNow(g.ped);  // equip a gun it still carries (skips refused guns)
}

// 0.1.23: the game's fear reactions held by ped p, as a mask: 1 fleeing, 2 cowering, 4 intimidated, 8
// responding to threat. Fault-guarded like every other native (a native that faults is off for the session).
int fearMask(const Entity& p) {
    int m = 0;
    if (ncall<bool>(N_FLEEING, "IS_PED_FLEEING", p)) m |= 1;
    if (ncall<int>(N_COWERING, "_IS_PED_COWERING", p) != 0) m |= 2;
    if (ncall<bool>(N_INTIMIDATED, "_IS_PED_INTIMIDATED", p)) m |= 4;
    if (ncall<bool>(N_THREAT_RESPOND, "IS_PED_RESPONDING_TO_THREAT", p)) m |= 8;
    return m;
}

// 0.1.23: field report: guards hired right beside gang or hostile peds show a fear response, drop the guns
// they were just given and run. The log of that session (12:21 spawn in a Ped War fight, 10-13 m from a
// hostile) shows all six losing the Vom Feuer VF5C within 0.2-4 s of a give, in combat 0, the fight task
// never engaging, then "no combat". This samples the fear flags, logs them and reacts: the fear task is
// dropped (clearTasks immediate), the hardening re-applied (harden: blocked events, AlwaysFight and
// DisableFleeFromCombat on) and the tasking clocks reset so think() gives the guard its order again on the
// next tick. Stationed guards and guards in a vehicle are only logged.
// 0.1.26: only the three real fear flags (fleeing, cowering, intimidated) act. A guard that is only
// "responding to threat" was the norm for nearly every guard in the 12/28 Ped War battle, even while
// following; counting it as fear spent the 30-clear budget and cleared/re-tasked fighting guards once a
// second. Threat response alone is now logged only at kThreatLogGap or on a flag change. Clearing is
// budgeted per real-fear episode. While a real fear flag is up, every sample also logs a "flee probe:" line
// (task status, target's combat and shooting, speed, time since the last clear) for kFleeTraceSamples
// samples, so the log shows whether the state survives a clear or comes straight back.
void fearWatch(Guard& g, double now) {
    if (now - g.fearProbeAt < kFearSampleS) return;
    g.fearProbeAt = now;
    const int mask = fearMask(g.ped);
    const int act = mask & kFearActionMask;
    if (g.fearEpisode && !act) {  // real fear over: report and reset the episode budget
        g.fearEpisode = false;
        g.fleeTraceLeft = 0;
        klog(0, "fear cleared: %s is not afraid any more (%d clear(s))", g.name.c_str(), g.fearClears);
        g.fearClears = 0;
    }
    if (!mask) {
        g.lastFearMask = 0;
        return;
    }
    if (act && !g.fearEpisode) {  // fresh real-fear episode: fresh budget and a short probe trace
        g.fearEpisode = true;
        g.fearClears = 0;
        g.fleeTraceLeft = kFleeTraceSamples;
    }
    const Entity gv = ncall<Entity>(N_VEH_USING, "GET_VEHICLE_PED_IS_USING", g.ped, 0);
    const bool blocked = g.station != 0 || gv.valid();
    const bool canClear = act != 0 && !blocked && now - g.fearClearAt >= kFearClearGap && g.fearClears < kFearClears;
    char fl[48] = {};
    if (mask & 1) strcat(fl, "fleeing ");
    if (mask & 2) strcat(fl, "cowering ");
    if (mask & 4) strcat(fl, "intimidated ");
    if (mask & 8) strcat(fl, "responding-to-threat ");
    const Entity t = g.pursueActive ? g.pursue : g.target;
    const float d = t.valid() ? dist(coords(g.ped), coords(t)) : -1.f;
    const long hired = g.bornAt > -1e8 ? long((now - g.bornAt) * 1000.0) : -1L;
    const bool changed = mask != g.lastFearMask;
    // 0.1.26: threat response alone has its own sparse log and never clears anything.
    if (act ? (canClear || now - g.fearLogAt >= kFearLogGap) : (changed || now - g.threatLogAt >= kThreatLogGap)) {
        const char* what = !act ? "threat response only, not clearing"
                          : canClear ? "clearing tasks, calming, hardening and order again"
                          : blocked ? "watching (stationed or in a vehicle)"
                          : g.fearClears >= kFearClears ? "watching (out of clears)" : "watching";
        klog(act ? 1 : 0, "fear: %s [%s] held %08X hp %d, %s phase %d target %.0f m combat %d, %ld ms after hire, last %s: %s",
             g.name.c_str(), fl, unsigned(heldWeapon(g.ped)), health(g.ped),
             g.pursueActive ? "chasing" : g.target.valid() ? "fighting" : "following", g.pursuePhase, d,
             t.valid() && inCombatWith(g.ped, t) ? 1 : 0, hired, g.lastAction[0] ? g.lastAction : "-", what);
        if (act) g.fearLogAt = now; else g.threatLogAt = now;
    }
    g.lastFearMask = mask;
    if (act && g.fleeTraceLeft > 0) {
        --g.fleeTraceLeft;
        const int ts = ncall<int>(N_SCRIPT_TASK_STATUS, "GET_SCRIPT_TASK_STATUS", g.ped, 0x2E85A751u, 1);
        const int thp = t.valid() ? health(t) : -1;
        klog(1, "flee probe: %s [%s] held %08X hp %d, task %d combat %d speed %.1f, target hp %d combat %d shooting %d %.0f m, %ld ms since clear, %d clear(s), action %s",
             g.name.c_str(), fl, unsigned(heldWeapon(g.ped)), health(g.ped), ts,
             t.valid() && inCombatWith(g.ped, t) ? 1 : 0, speed(g.ped), thp,
             t.valid() && inCombatWith(t, g.ped) ? 1 : 0, t.valid() && isShooting(t) ? 1 : 0, d,
             long((now - g.fearClearAt) * 1000.0), g.fearClears, g.lastAction[0] ? g.lastAction : "-");
    }
    if (!canClear) return;
    g.fearClearAt = now;
    ++g.fearClears;
    calmFear(g.ped);  // 0.1.24: flee attributes off, threat tier 0
    clearTasks(g.ped, true);
    harden(g.ped);
    g.taskedAt = 0;  // think() re-tasks on its next tick: follow/climb, fight, pursuit, direct foe
    g.pursueFightAt = 0;
    g.pursueRetried = false;
    g.pursueProvoked = false;
    g.directTaskAt = 0;
    g.directStage = 0;
}

bool breachTo(Guard& g, int& tries, const Entity& p, const Vector3* preferred, double now, const char* what);
bool approachOtherSpace(Guard& g, SpaceWatch& w, const Entity& p, const Vector3* preferred, float walkS,
                        float pace, bool teleportNow, double now, const char* what);

void updatePursuit(Guard& g, bool preempting, double now, const Vector3& here, float radius, Entity gv) {
    if (!g.pursueActive) return;
    Entity p = g.pursue;
    // 0.1.12: the wanted-level end is gone; a pursuit is no longer ended for wanted level alone.
    if (!(g_gangPursue || g_hostilePursue) || g_hold || (g.station != 0) || preempting ||
        !alive(p) || isDown(p) || same(p, playerPed()) || isGuard(p)) {
        endPursuit(g, !alive(p) || isDown(p) ? "target down" : "ended", now);
        return;
    }
    const Vector3 pc = coords(p);
    const Vector3 gc = coords(g.ped);
    // 0.1.22: target and guard in different interiors (a building, a complex, another floor): straight-line
    // distance says nothing across them, so the chase below runs to the target's real position instead.
    const Place gp = placeOf(g.ped), tp = placeOf(p);
    const bool otherSpace = spaceOther(g.pursueSpace, samePlace(gp, tp), now);
    const float gd = dist(gc, pc);
    const float pd = dist(pc, here);
    // 0.1.22: unchanged for targets in another interior too: an interior far from where you are ends the
    // pursuit as "out of range" (no cross-map chases); the indoor approach below is for nearby interiors.
    if (pd > radius * 1.5f) {
        endPursuit(g, "out of range", now);
        return;
    }
    // 0.1.9: the player getting into a car no longer ends an active pursuit. A guard on foot keeps
    // pursuing on foot; a guard sitting in a vehicle does not fight from the seat: think() asks it to
    // leave (it is seated with a pursuit target, so it is a leave candidate there) and the phase-1
    // progress clock is held while it climbs out so the leave delay is not read as a stall.
    if (gv.valid()) {
        g.pursueProgressAt = now;
        g.pursueSpace.since = 0;  // 0.1.22: the indoor walk clock restarts on foot
        if (now - g.ridePursueLogAt > kPursueLogGap) {
            klog(0, "%s keeps pursuing from a vehicle: getting out to fight on foot", g.name.c_str());
            g.ridePursueLogAt = now;
        }
        return;
    }
    const int hp = health(p);
    if (g.pursueHp > 0 && hp < g.pursueHp - 1) g.pursueHurtAt = now;
    g.pursueHp = hp;
    const bool engaged = inCombatWith(p, g.ped) || isShooting(p) || now - g.pursueHurtAt < 2.0;
    // Every fighter engages inside kGangCombatRange: melee guards included. The phase-1 follow had to
    // close to 2.5 m within kPursueStall, and a moving war fighter never let it - "stalled" at 6-11 m,
    // every time (0.1.6 field log). Inside 20 m the game's combat AI closes the last metres itself.
    const float engageRange = g.pursuePhase == 2 ? kGangLeaveRange : float(kGangCombatRange);
    const bool fighting = inCombatWith(g.ped, p);
    const bool guardShooting = isShooting(g.ped);
    if (now - g.chaseLogAt >= kChaseLogGap) {
        g.chaseLogAt = now;
        const uint32_t held = heldWeapon(g.ped);
        klog(0, "chase: %s phase %d, %.0f m, guard in combat %d shooting %d, target in combat %d shooting %d hp %d, holding %08X, set %s",
             g.name.c_str(), g.pursuePhase, gd, fighting ? 1 : 0, guardShooting ? 1 : 0, inCombatWith(p, g.ped) ? 1 : 0,
             isShooting(p) ? 1 : 0, hp, unsigned(held),
             weaponSet() >= 0 && weaponSet() < kSetCount ? (setComplete(g.ped, weaponSet()) ? "complete" : "incomplete") : "-");
    }
    // 0.1.22: never a close fight across interiors: a target inside a building 10 m away is in another room,
    // not within arm's reach (the chase branch below runs in to it first).
    if (!otherSpace && (gd <= engageRange || engaged)) {
        // Only shots and damage count as fighting: the in-combat flags can stay on while both just stand there.
        const bool blows = guardShooting || isShooting(p) || now - g.pursueHurtAt < 2.0;
        if (g.pursuePhase != 2 || g.pursueFoughtAt == 0 || blows) g.pursueFoughtAt = now;
        g.pursuePhase = 2;
        g.pursueSpace.since = 0;  // 0.1.22: a close fight; any indoor walk clock is stale
        // 0.1.20: the chase clocks restart from here. They used to keep running through the close phase, so a target
        // stepping back out of range ended the chase ("stalled" / "timed out") on that very tick.
        g.pursueAt = g.pursueProgressAt = now;
        g.pursueLastDist = gd;
        if (now - g.pursueFoughtAt > kPursueIdleEnd) {
            endPursuit(g, "no combat", now);
            return;
        }
        // 0.1.20: a guard that is fighting is left alone; it used to get a new combat task every 6 s mid-fight.
        const bool retask = !fighting || now - g.pursueFoughtAt > kPursueNoCombatAfter;
        if (!same(g.target, p) || g.pursueFightAt == 0 || (retask && now - g.pursueFightAt > kPursueNoCombatAfter) ||
            (retask && now - g.pursueFightAt > kPursueRetryAfter && !g.pursueRetried)) {
            if (g.pursueFightAt != 0 && now - g.pursueFightAt > kPursueRetryAfter) g.pursueRetried = true;
            g.target = p;
            g.taskedAt = now;
            g.pursueFightAt = now;
            taskFight(g.ped, p);
            applyStyle(g.ped, kChaseStyle);  // 0.1.20: guns too; stand-and-fight kept them from closing in
        }
        if (!engaged && !g.pursueProvoked) {
            provokeTarget(p, g.ped, now);
            g.pursueProvoked = true;
        }
        return;
    }
    // phase 1: chase
    g.pursuePhase = 1;
    if (otherSpace) {
        // 0.1.22: run to the target's real position (go-to paths through doors and stairs); after kIndoorWalkS
        // still in another interior the guard is moved in beside it. The chase clocks are held.
        if (approachOtherSpace(g, g.pursueSpace, p, nullptr, kIndoorWalkS, 3.f, false, now, "target")) {
            g.pursueProgressAt = g.pursueAt = now;
            g.pursueLastDist = gd;
            g.target = Entity{};
            return;
        }
        if (g.pursueSpace.other) {  // moves used up (or no clear spot), still in another interior
            endPursuit(g, "stalled", now);
            return;
        }
        // the verdict flipped to same place this tick: the walk chase below runs
    }
    g.pursueSpace.since = 0;
    if (gd < g.pursueLastDist - 0.5f) g.pursueProgressAt = now;
    g.pursueLastDist = gd;
    if (now - g.pursueAt > kPursueTimeout) {
        endPursuit(g, "timed out", now);
        return;
    }
    if (now - g.pursueProgressAt > kPursueStall) {
        // 0.1.22: a stall can mean the target is out of walking reach (an enclosed complex, a room without a
        // navmesh link, an interior the natives did not name). A move to beside it (breachTo) comes first; a
        // target sitting in a vehicle is never moved to. A stall with no moves left (or no clear spot) gives up.
        const bool targetInCar = ncall<bool>(N_IN_ANY_VEH, "IS_PED_IN_ANY_VEHICLE", p, 0, 0, 0);
        if (!targetInCar && breachTo(g, g.pursueSpace.tries, p, nullptr, now, "target")) {
            g.pursueProgressAt = g.pursueAt = now;
            g.pursueLastDist = gd;
            return;
        }
        endPursuit(g, "stalled", now);
        return;
    }
    timelineFollow(g, p, meleeFighter(g.ped) ? 0.5f : 1.5f, now);
    g.target = Entity{};
}

void timelineFollow(Guard& g, const Entity& target, float behind, double now) {
    if (now - g.taskedAt > 1.0) {
        taskFollow(g.ped, target, v3(0.f, behind, 0.f), 3.f);
        g.taskedAt = now;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// climb & vault (experimental)
// ---------------------------------------------------------------------------------------------------------------
double g_losAt = 0;
bool losProbe(const Vector3& from, const Vector3& to, Entity ignore, Vector3& point, float& distance, bool& answered) {
    answered = false;
    if (gd::off(N_SHAPE_START) || gd::off(N_SHAPE_RESULT)) return false;
    if (g_now - g_losAt < 0.25) return false;
    g_losAt = g_now;
    const int h = ncall<int>(N_SHAPE_START, "START_SHAPE_TEST_LOS_PROBE", from, to, -1, ignore, 7);
    if (h <= 0) return false;
    alignas(16) uint64_t hitRaw[2] = {0, 0}, endRaw[2] = {0, 0}, normalRaw[2] = {0, 0}, entityRaw[2] = {0, 0};
    const int status = ncall<int>(N_SHAPE_RESULT, "GET_SHAPE_TEST_RESULT", h, reinterpret_cast<Any>(hitRaw),
                                  reinterpret_cast<Any>(endRaw), reinterpret_cast<Any>(normalRaw),
                                  reinterpret_cast<Any>(entityRaw), 0);
    answered = status == 2;
    if (status != 2) return false;
    const bool hit = (hitRaw[0] & 0xFF) != 0;
    Vector3 end{};
    memcpy(&end, endRaw, sizeof end);
    point = end;
    distance = dist(from, end);
    return hit;
}

bool tryClimb(Guard& g, const Vector3& at, double now, const Vector3& goal, float goalDist, float pace, Entity gv) {
    if (g_climb == 0 || g_stationed || g.station != 0) return false;
    if (gv.valid() || g.ride.valid() || ncall<bool>(N_IN_ANY_VEH, "IS_PED_IN_ANY_VEHICLE", g.ped, 0, 0, 0))
        return false;
    if (isRagdoll(g.ped) || isFalling(g.ped) || isDown(g.ped)) return false;
    if (goalDist <= 0.1f) return false;
    float gz = 0;
    if (!groundZ(at, gz)) return false;
    const float drop = at.z - gz;
    if (drop > float(g_drop) + 0.05f) return false;
    if (g_avoidWater && inWater(g.ped)) return false;
    const float hag = ncall<float>(N_HEIGHT_AG, "GET_ENTITY_HEIGHT_ABOVE_GROUND", g.ped, 0);
    if (hag < 0.f || hag >= 1.2f) return false;
    if (dist(at, g.climbFrom) > 1.f) {
        g.climbFrom = at;
        g.climbEpisodeAt = now;
        g.climbTries = 0;
        g.climbGivenUp = false;
    }
    if (g.climbTries >= 3 || now - g.climbEpisodeAt > double(g_climbGiveup)) {
        if (!g.climbGivenUp) {
            if (now - g.climbLogAt > 5.0) {
                klog(0, "bg path: %s gave up climbing", g.name.c_str());
                g.climbLogAt = now;
            }
            g.climbGivenUp = true;
        }
        return false;
    }
    if (now - g.climbAt < 2.5) return false;
    Vector3 point{};
    float pdist = 0;
    bool answered = false;
    const bool hit = losProbe(v3(at.x, at.y, at.z + 1.f), v3(goal.x, goal.y, goal.z + 1.f), g.ped, point, pdist, answered);
    g.climbProbeAt = now;
    g.climbHit = hit;
    g.climbDist = pdist;
    const bool obstacle = answered && hit && pdist <= 2.5f;
    ++g.climbTries;
    g.climbAt = now;
    g.taskedAt = now;
    if (obstacle) taskFace(g.ped, point);
    if (obstacle)
        taskClimb(g.ped);
    else
        taskGo(g.ped, goal, pace);
    if (now - g.climbLogAt > 5.0) {
        klog(0, "bg path: %s %s tries %d obstacle %d drop %.1f", g.name.c_str(), obstacle ? "climb" : "straight",
             g.climbTries, obstacle ? 1 : 0, drop);
        g.climbLogAt = now;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// 0.1.22: heading into another interior than the guard
// ---------------------------------------------------------------------------------------------------------------

// A point `r` metres from `target` on the side `from` is on.
Vector3 beside(const Vector3& target, const Vector3& from, float r = 1.4f) {
    const float dx = from.x - target.x, dy = from.y - target.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.01f) return target;
    return v3(target.x + dx / len * r, target.y + dy / len * r, target.z);
}

// One chest-height line test for standSpot. Not throttled (a breach is rare and may need several tries in one
// tick). True when the test completed and hit something; `answered` is false when the natives are off or the
// test is still pending.
bool spotBlocked(const Vector3& from, const Vector3& to, const Entity& ignore, bool& answered) {
    answered = false;
    if (gd::off(N_SHAPE_START) || gd::off(N_SHAPE_RESULT)) return false;
    const int h = ncall<int>(N_SHAPE_START, "START_SHAPE_TEST_LOS_PROBE", from, to, -1, ignore, 7);
    if (h <= 0) return false;
    alignas(16) uint64_t hitRaw[2] = {0, 0}, endRaw[2] = {0, 0}, normalRaw[2] = {0, 0}, entityRaw[2] = {0, 0};
    const int status = ncall<int>(N_SHAPE_RESULT, "GET_SHAPE_TEST_RESULT", h, reinterpret_cast<Any>(hitRaw),
                                  reinterpret_cast<Any>(endRaw), reinterpret_cast<Any>(normalRaw),
                                  reinterpret_cast<Any>(entityRaw), 0);
    answered = status == 2;
    return status == 2 && (hitRaw[0] & 0xFF) != 0;
}

// Where a guard moved to ped p stands: `preferred` when a chest-height line from p reaches it, else the first
// point on a 1.5 m ring around p (45 degree steps, starting toward `from`, the guard's side) the line does
// not hit; false when no point passes (then there is no move). A line test that does not answer counts as
// clear for that point. A ground height more than 0.6 m off the ped's own is ignored (another floor or a low
// roof): the ped's z is kept.
bool standSpot(const Entity& p, const Vector3& preferred, const Vector3& from, Vector3& out) {
    const Vector3 pc = coords(p);
    auto grounded = [&](Vector3 c) {
        float z = 0;
        if (groundZ(c, z) && std::fabs(z - pc.z) <= 0.6f) c.z = z;
        return c;
    };
    auto clear = [&](const Vector3& c) {
        bool answered = false;
        const bool hit = spotBlocked(v3(pc.x, pc.y, pc.z + 0.6f), v3(c.x, c.y, c.z + 0.6f), p, answered);
        return !answered || !hit;
    };
    const Vector3 pref = grounded(preferred);
    if (clear(pref)) { out = pref; return true; }
    const float base = std::atan2(from.y - pc.y, from.x - pc.x);
    for (int i = 1; i <= 8; ++i) {
        const float ang = base + float(i) * 0.78539816f;
        const Vector3 c = grounded(v3(pc.x + std::cos(ang) * 1.5f, pc.y + std::sin(ang) * 1.5f, pc.z));
        if (clear(c)) { out = c; return true; }
    }
    return false;
}

// Move the guard straight to a clear spot beside ped p (standSpot) and drop its current task. Counted in
// `tries`; false when the episode already used kBreachTries moves, or when no spot passed the line tests
// (then the guard is not moved; one log line per kPursueLogGap). `what` names p in the log.
bool breachTo(Guard& g, int& tries, const Entity& p, const Vector3* preferred, double now, const char* what) {
    if (tries >= kBreachTries) return false;
    const Vector3 gc = coords(g.ped), pc = coords(p);
    const Vector3 pref = preferred ? *preferred : beside(pc, gc);
    Vector3 to{};
    if (!standSpot(p, pref, gc, to)) {
        if (now - g.breachLogAt > kPursueLogGap) {
            g.breachLogAt = now;
            klog(0, "bg breach: %s found no clear spot beside %s: not moved", g.name.c_str(), what);
        }
        return false;
    }
    ++tries;
    clearTasks(g.ped, true);
    ncallv(N_SET_COORDS, "SET_ENTITY_COORDS", g.ped, to, 0, 0, 0, 0, 0.f);
    g.taskedAt = 0;
    g.stuckSince = 0;
    klog(0, "bg breach: %s moved beside %s (was %.0f m, now %.0f m, move %d/%d)", g.name.c_str(), what,
         dist(gc, pc), dist(to, pc), tries, kBreachTries);
    return true;
}

// 0.1.22: the debounced verdict in `w` says the ped this guard is heading for (auto-pursue target, direct foe,
// or you while following) is in another interior than the guard. Runs the guard to the ped's real position -
// taskGo, which paths through doors and stairs - refreshed every second for walkS; then moves it beside the
// ped (breachTo). With `teleportNow` (far behind; the walk would not help) the move happens at once. Returns
// true while it owns the guard's movement this tick; false when the verdict is same place or the move did not
// happen (moves used up or no clear spot; the walk clock restarts so spot tests are not repeated each tick).
bool approachOtherSpace(Guard& g, SpaceWatch& w, const Entity& p, const Vector3* preferred, float walkS,
                        float pace, bool teleportNow, double now, const char* what) {
    if (!w.other) return false;
    const Vector3 gc = coords(g.ped), pc = coords(p);
    if (w.since == 0) {
        w.since = now;
        g.taskedAt = 0;
        const Place gp = placeOf(g.ped), tp = placeOf(p);
        klog(0, "indoor chase: %s runs in to %s (guard %d/%d, target %d/%d, %.0f m%s)", g.name.c_str(), what,
             gp.interior, gp.inside ? 1 : 0, tp.interior, tp.inside ? 1 : 0, dist(gc, pc),
             teleportNow ? ", far behind: moved at once" : ", doors and stairs first");
    }
    if (!teleportNow && now - w.since <= walkS) {
        if (now - g.taskedAt > 1.0) {
            taskGo(g.ped, pc, pace);
            g.taskedAt = now;
        }
        return true;
    }
    if (now - w.since < kSpaceRetryS && w.since != now) return false;  // a move just did not happen: no spot tests yet
    if (!breachTo(g, w.tries, p, preferred, now, what)) {
        w.since = now;  // the walk clock restarts (and a far-behind follower waits kSpaceRetryS before the next test)
        return false;
    }
    w.since = now;  // a fresh walk window: still another interior after a move walks again, tries are spent
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// when you go inside (experimental)
// ---------------------------------------------------------------------------------------------------------------

int patrolCount() {
    int n = g_stationPatrol < 0 ? 0 : g_stationPatrol;
    n = std::min(n, std::min(g_count, aliveCount()));
    return n;
}
bool buildPatrolRing(const Vector3& entrance, double now) {
    bool any = false;
    for (int i = 0; i < 4; ++i) {
        const float ang = g_entranceHeading + i * 1.5707963f;
        Vector3 p = entrance;
        p.x += std::sin(ang) * g_stationRadius;
        p.y += std::cos(ang) * g_stationRadius;
        float z = entrance.z;
        if (groundZ(p, z) && std::fabs(z - entrance.z) < 3.f) {
            p.z = z;
            g_patrol[i] = p;
            g_patrolOk[i] = true;
            any = true;
        } else {
            g_patrolOk[i] = false;
        }
    }
    (void)now;
    return any;
}

void nextPatrolPoint(Guard& g) {
    for (int k = 1; k <= 4; ++k) {
        const int i = ((g.wpSlot < 0 ? 0 : g.wpSlot) + k) % 4;
        if (g_patrolOk[i]) {
            g.wpSlot = i;
            return;
        }
    }
    g.wpSlot = -1;
}

void issueStationTask(Guard& g) {
    if (g.station == 2 && g.wpSlot >= 0 && g.wpSlot < 4 && g_patrolOk[g.wpSlot]) {
        taskGo(g.ped, g_patrol[g.wpSlot], 2.5f);
        g.wpDist = dist(coords(g.ped), g_patrol[g.wpSlot]);
    } else {
        taskStand(g.ped);
        if (g_haveEntrance) taskFace(g.ped, g_entrance);
    }
    g.taskedAt = g_now;
    g.wpAt = g_now;
}

void captureEntrance() {
    if (g_insideSamples.empty()) return;
    const Sample& s = g_insideSamples.back();
    float z = s.pos.z;
    if (groundZ(s.pos, z) && z > s.pos.z + 2.5f) return;  // the roof is not the door
    g_entrance = s.pos;
    g_entranceHeading = s.heading;
    g_haveEntrance = true;
}

void enterStation(double now) {
    if (g_stationed || !g_haveEntrance) return;
    g_stationMode = g_station;
    buildPatrolRing(g_entrance, now);
    const int limit = g_station == 2 ? patrolCount() : 0;
    int patrolled = 0;
    for (Guard& g : g_guards) {
        if (g.deadAt != 0 || !alive(g.ped)) continue;
        if (g.standDown) continue;  // standing down: leave it to bleed out or recover (latch is cleared in think)
        endPursuit(g, "station", now);
        endDirect(g);  // 0.1.21
        ncallv(N_LEAVE_GROUP, "REMOVE_PED_FROM_GROUP", g.ped);
        clearTasks(g.ped, true);
        g.target = Entity{};
        g.regrouping = g.stepping = false;
        g.lastDist = 0;
        g.wpSlot = -1;
        if (patrolled < limit) {
            g.station = 2;
            nextPatrolPoint(g);
            ++patrolled;
        } else {
            g.station = 1;
        }
        issueStationTask(g);
        g.stationAt = g.stationLogAt = now;
    }
    g_stationed = true;
    klog(0, "station: guards stay outside (%d patrolling)", patrolled);
}

void exitStation(const char* why, double now) {
    if (!g_stationed) {
        g_stationVisit = g_stationSkipVisit = false;
        return;
    }
    int slot = 0;
    for (Guard& g : g_guards) {
        g.station = 0;
        g.wpSlot = -1;
        if (g.deadAt == 0 && alive(g.ped) && !g.standDown) {
            endPursuit(g, "station ended", now);
            endDirect(g);  // 0.1.21
            g.target = Entity{};
            g.regrouping = g.stepping = false;
            clearTasks(g.ped, false);
            taskFollow(g.ped, playerPed(), slotOffset(slot), 2.f);
            g.taskedAt = g.leashAt = now;
        }
        ++slot;
    }
    g_stationed = false;
    g_stationVisit = g_stationSkipVisit = false;
    g_haveEntrance = false;
    g_stationClearAt = now + 2.0;
    klog(0, "station: guards rejoin you (%s)", why ? why : "");
}

bool foeNearStation(const Entity& p) {
    const Vector3 c = coords(p);
    for (const Guard& g : g_guards)
        if (g.station != 0 && alive(g.ped) && dist(coords(g.ped), c) <= g_stationLeash * 1.5f) return true;
    return false;
}

void stationGuardTick(Guard& g, double now) {
    if (g.station == 1) {
        if (now - g.stationAt > 5.0) {
            issueStationTask(g);
            g.stationAt = now;
        }
        return;
    }
    if (g.wpSlot < 0) {
        nextPatrolPoint(g);
        issueStationTask(g);
        return;
    }
    const Vector3 wp = g_patrol[g.wpSlot];
    const float d = dist(coords(g.ped), wp);
    if (d < 1.5f) {
        nextPatrolPoint(g);
        issueStationTask(g);
        g.stationAt = now;
        return;
    }
    if (speed(g.ped) < 0.3f) {
        if (g.stuckSince == 0) g.stuckSince = now;
    } else {
        g.stuckSince = 0;
    }
    if ((g.stuckSince != 0 && now - g.stuckSince > 2.0) || now - g.stationAt > 8.0) {
        nextPatrolPoint(g);
        issueStationTask(g);
        g.stationAt = now;
        g.stuckSince = 0;
    }
    if (now - g.stationLogAt > 5.0) {
        klog(0, "station: %s walks to point %d (%.1f m)", g.name.c_str(), g.wpSlot, d);
        g.stationLogAt = now;
    }
}

bool interiorPositive() {
    const Entity me = playerPed();
    const int id = ncall<int>(N_INTERIOR, "GET_INTERIOR_FROM_ENTITY", me);
    const bool valid = id > 0 && ncall<bool>(N_VALID_INTERIOR, "IS_VALID_INTERIOR", id);
    const uint32_t room = ncall<uint32_t>(N_ROOM_KEY, "GET_ROOM_KEY_FROM_ENTITY", me);
    const bool scene = ncall<bool>(N_INTERIOR_SCENE, "IS_INTERIOR_SCENE", me);
    const int hits = (valid ? 1 : 0) + (room != 0 ? 1 : 0) + (scene ? 1 : 0);
    return hits >= 2;
}

int g_inHits = 0, g_outHits = 0;
void stationThink(double now) {
    const Entity me = playerPed();
    if (g_station == 0) {
        if (g_stationed) exitStation("mode off", now);
        g_insideSamples.clear();
        g_inside = false;
        return;
    }
    if (g_stationPlayer.valid() && !same(g_stationPlayer, me)) {
        if (g_stationed) exitStation("player changed", now);
        g_insideSamples.clear();
        g_inHits = g_outHits = 0;
    }
    g_stationPlayer = me;
    const bool pos = interiorPositive();
    if (pos) {
        ++g_inHits;
        g_outHits = 0;
    } else {
        ++g_outHits;
        g_inHits = 0;
        if (int(g_insideSamples.size()) >= 40) g_insideSamples.erase(g_insideSamples.begin());
        g_insideSamples.push_back(Sample{coords(me), heading(me)});
    }
    if (!g_inside && pos && g_inHits >= 3) {
        g_inside = true;
        captureEntrance();
        if (g_station != 0 && g_haveEntrance) enterStation(now);
    } else if (g_inside && !pos && g_outHits >= 5) {
        g_inside = false;
        if (g_stationed) exitStation("you came out", now);
    }
    if (g_inside && !g_stationed && g_station != 0 && g_haveEntrance) enterStation(now);
}

// ---------------------------------------------------------------------------------------------------------------
// squad behaviour
// ---------------------------------------------------------------------------------------------------------------

int freeingSeat(const Entity& v) {
    for (int s = 0; s < 8; ++s)
        if (ncall<bool>(N_SEAT_FREE, "IS_VEHICLE_SEAT_FREE", v, s)) return s;
    return -2;
}
void seat(Guard& g, const Entity& v) {
    const int s = freeingSeat(v);
    if (s < 0) return;
    ncallv(N_INTO_VEH, "SET_PED_INTO_VEHICLE", g.ped, v, s);
    g.ride = v;
    g.seatSince = 0;
    g.rideAt = g_now;
}

int pursuingCount() {
    int n = 0;
    for (const Guard& g : g_guards)
        if (g.pursueActive) ++n;
    return n;
}

void fight(Guard& g, const Entity& t, double now, bool clear, bool pursuing) {
    if (clear) clearTasks(g.ped, true);
    g.target = t;
    g.taskedAt = now;
    g.regrouping = false;
    taskFight(g.ped, t);
    applyStyle(g.ped, (pursuing || meleeFighter(g.ped)) ? kChaseStyle : kStandStyle);
}

// ---------------------------------------------------------------------------------------------------------------
// 0.1.21: direct-foe engagement (think()'s foe path)
// A guard ordered onto a foe (ordered Attack from the menu, an auto-marked hostile, an aimed-at direct foe)
// farther than close range runs to it first (the pursuit's approach phase: timelineFollow behind the target,
// with kChaseStyle), then fights when close. Close range: kGangCombatRange to enter the fight, kGangLeaveRange
// to stay in it (hysteresis like updatePursuit); a foe already attacking the player/squad inside
// kGangLeaveRange is fought at once. Hold Position: fights from where it stands (the old stand-and-fight
// task), never runs off. The foe stays in g_foes (squad-wide); when it leaves g_foes (down, too far, ordered
// time-out) think() clears the target and the guard takes another foe or goes back to following.
// A close fight where the guard is not in combat with the target kDirectCombatWait s after the attack task
// escalates instead of repeating the task: re-register target, clear tasks once, re-equip a carried gun,
// re-task (stage 1); provoke the target once, re-task (stage 2); then drop the foe for THIS guard with a
// cooldown (30/90/300 s on repeated drops), one log line, tasks cleared. An approach that stalls
// (kPursueStall) or times out (kPursueTimeout) drops it the same way. Never GET_CURRENT_TARGET_FOR_PED.
// ---------------------------------------------------------------------------------------------------------------
// Put a gun the guard really carries back in its hand (escalation step 1, and after a set-gun refusal).
bool reequipCarried(const Entity& p) {
    uint32_t pick = 0;
    const int set = weaponSet();
    if (set >= 0 && set < kSetCount) pick = firstCarriedSetGun(p, set);
    if (!pick) pick = carriedFirearmHash(p);
    if (!pick || heldWeapon(p) == pick) return false;
    setCurrentWeapon(p, pick);
    return true;
}

bool directDropped(const Guard& g, const Entity& e, double now) {
    for (int i = 0; i < g.droppedN; ++i)
        if (same(g.dropped[i].ped, e) && now < g.dropped[i].until) return true;
    return false;
}

// Drop a foe for this guard only (the squad keeps it in g_foes and other guards keep fighting it): not
// picked again by this guard until the cooldown runs out; dropped again by this guard it cools down longer
// (kPursueCooldown, kPursueCooldown2, kPursueCooldown3; a drop over 60 s after the last cooldown ran out
// starts over). One log line.
void dropDirectFoe(Guard& g, const Entity& t, double now, const char* why) {
    int slot = -1;
    for (int i = 0; i < g.droppedN; ++i)
        if (same(g.dropped[i].ped, t)) {
            slot = i;
            break;
        }
    int prior = 0;
    if (slot >= 0) {
        if (now <= g.dropped[slot].until + 60.0) prior = g.dropped[slot].drops;
    } else if (g.droppedN < 4) {
        slot = g.droppedN++;
    } else {
        slot = 0;  // full: replace the entry that expires first
        for (int i = 1; i < g.droppedN; ++i)
            if (g.dropped[i].until < g.dropped[slot].until) slot = i;
    }
    const int drops = prior + 1;
    const double cool = drops <= 1 ? kPursueCooldown : drops == 2 ? kPursueCooldown2 : kPursueCooldown3;
    g.dropped[slot].ped = t;
    g.dropped[slot].until = now + cool;
    g.dropped[slot].drops = drops;
    klog(0, "%s stops fighting foe %016llX:%016llX for %.0f s (%s; drop %d for this guard)", g.name.c_str(),
         (unsigned long long)t.a, (unsigned long long)t.b, cool, why, drops);
}

void endDirect(Guard& g) {
    g.directActive = false;
    g.directChase = false;
    g.directStage = 0;
    g.directTaskAt = 0;
    g.directSpace = SpaceWatch{};  // 0.1.22
}

// 0.1.21: this guard gives up fighting foe t (bounded failures: could not reach it, or no combat after
// the fight task and the escalation). The foe stays in g_foes for the rest of the squad; this guard
// ignores it until the cooldown runs out, drops its own target and stops attacking, so the next tick it
// takes another foe or goes back to following. Hold Position: back to standing where it is.
void giveUpDirect(Guard& g, const Entity& t, double now, const char* why) {
    dropDirectFoe(g, t, now, why);
    endDirect(g);
    g.target = Entity{};
    g.taskedAt = 0;
    clearTasks(g.ped, false);
    if (g_hold) taskStand(g.ped);
}

// 0.1.21 diagnostics: GET_SCRIPT_TASK_STATUS(ped, taskHash, p2) -> int, id 0x79CD772A880E4147
// (third_party\vicehook\inc\natives.h, "corroborated"). The task hash is joaat("SCRIPT_TASK_COMBAT"),
// the name GTA V uses, and p2 = 1; both are unverified here. Diagnostics only: ncall fault-guards it (-1 = off-list).
int taskStatus(const Entity& p) {
    const Hash th = 0x2E85A751u;
    return ncall<int>(N_SCRIPT_TASK_STATUS, "GET_SCRIPT_TASK_STATUS", p, th, 1);
}

// Engagement diagnostics: guard and target position, distance, in combat, held weapon and the script task
// status, at most one line per guard per kDirectLogGap s.
void logDirect(Guard& g, const Entity& t, double now, const char* mode) {
    if (now - g.directLogAt < kDirectLogGap) return;
    g.directLogAt = now;
    const Vector3 gp = coords(g.ped), tp = coords(t);
    klog(0, "engage: %s %s foe %016llX:%016llX at %.0f m, guard %.1f,%.1f,%.1f target %.1f,%.1f,%.1f, in combat %d, held %08X, task status %d",
         g.name.c_str(), mode, (unsigned long long)t.a, (unsigned long long)t.b, dist(gp, tp), gp.x, gp.y, gp.z,
         tp.x, tp.y, tp.z, inCombatWith(g.ped, t) ? 1 : 0, unsigned(heldWeapon(g.ped)), taskStatus(g.ped));
}

// One tick of the direct-foe engagement on `best` (a live, not-dropped foe picked from g_foes for this guard).
void updateDirect(Guard& g, const Entity& best, const Entity& me, double now, const Vector3& at) {
    if (!g.directActive || !same(g.target, best)) {
        // new engagement: approach clocks from here; the fight task or the approach is issued below
        g.directActive = true;
        g.directChase = true;
        g.directAt = g.directProgressAt = now;
        g.directLastDist = dist(at, coords(best));
        g.directLogAt = -1e9;
        g.directStage = 0;
        g.directTaskAt = 0;
        g.taskedAt = 0;
        g.directSpace = spaceStart(g.ped, best, now);  // 0.1.22: another-interior approach state, per foe engaged
        applyStyle(g.ped, kChaseStyle);  // 0.1.21: chase style while closing on a foe it must reach
    }
    const Vector3 tp = coords(best);
    const float d = dist(at, tp);
    // 0.1.22: a foe in another interior (a building, a complex, another floor) is not in reach just because the
    // straight line to it is short: it is inside, behind walls and a door. Run in to it instead (below).
    const bool otherSpace = spaceOther(g.directSpace, samePlace(placeOf(g.ped), placeOf(best)), now);
    const bool foeAttacking = isShooting(best) || inCombatWith(best, me) || inCombatWithSquad(best);
    const float closeRange = g.directChase ? float(kGangCombatRange) : kGangLeaveRange;
    const bool hold = g_hold;  // Hold Position: fight from where it stands, never run off to a foe
    const bool close = hold || (!otherSpace && (d <= closeRange || (foeAttacking && d <= kGangLeaveRange)));
    if (!close) {
        // Approach: run to the foe (the pursuit's phase 1: follow behind it at pace 3; timelineFollow has
        // its own 1 s throttle, so the movement task is not re-issued every tick). Bounds: kPursueTimeout
        // to arrive, kPursueStall without getting 0.5 m closer; a foe that leaves g_foes ends it sooner.
        if (!g.directChase) {
            g.directChase = true;
            g.directAt = g.directProgressAt = now;
            g.directLastDist = d;
            g.directStage = 0;
            g.taskedAt = 0;
            applyStyle(g.ped, kChaseStyle);
        }
        g.target = best;
        if (otherSpace) {
            // 0.1.22: run to the foe's real position (go-to paths through doors and stairs); after kIndoorWalkS
            // in another interior the guard is moved in beside it. The straight-line clocks are held.
            const Vector3 pref = beside(tp, at);
            if (approachOtherSpace(g, g.directSpace, best, &pref, kIndoorWalkS, 3.f, false, now, "foe")) {
                g.directProgressAt = g.directAt = now;
                g.directLastDist = d;
                logDirect(g, best, now, "closing on foe (another interior)");
                return;
            }
            if (g.directSpace.other) {  // moves used up (or no clear spot), still in another interior
                giveUpDirect(g, best, now, "could not reach it (stalled)");
                return;
            }
            // the verdict flipped to same place this tick: the walk chase below runs
        }
        g.directSpace.since = 0;
        if (d < g.directLastDist - 0.5f) g.directProgressAt = now;
        g.directLastDist = d;
        if (now - g.directAt > kPursueTimeout || now - g.directProgressAt > kPursueStall) {
            const bool timedOut = now - g.directAt > kPursueTimeout;
            giveUpDirect(g, best, now, timedOut ? "could not reach it in time" : "could not reach it (stalled)");
            return;
        }
        timelineFollow(g, best, meleeFighter(g.ped) ? 0.5f : 1.5f, now);
        logDirect(g, best, now, "closing on foe");
        return;
    }
    g.directSpace.since = 0;  // 0.1.22: a close fight; any indoor walk clock is stale
    const bool fightingNow = inCombatWith(g.ped, best) || isShooting(g.ped);
    if (g.directChase || g.directTaskAt == 0) {
        // close fight begins: attack task with the chase style (melee too); Hold keeps the stand-and-fight style
        g.directChase = false;
        g.directAt = now;
        g.directStage = 0;
        g.target = best;
        g.taskedAt = now;
        taskFight(g.ped, best);
        applyStyle(g.ped, hold ? kStandStyle : kChaseStyle);
        g.directTaskAt = now;
        logDirect(g, best, now, hold ? "fights foe (holding position)" : "closes in and fights foe");
        return;
    }
    if (fightingNow) {
        // the fight runs: no escalation while combat is seen, and the wait clock restarts from here
        g.directStage = 0;
        g.directTaskAt = now;
        logDirect(g, best, now, "fights foe");
        return;
    }
    if (now - g.directTaskAt < kDirectCombatWait) return;  // wait before escalating: never repeat the task
    if (g.directStage == 0) {
        // stage 1: re-register the target, clear its tasks once, re-equip a gun it really carries, re-task
        registerTarget(g.ped, best);
        clearTasks(g.ped, true);
        reequipCarried(g.ped);
        g.target = best;
        g.taskedAt = now;
        taskFight(g.ped, best);
        applyStyle(g.ped, hold ? kStandStyle : kChaseStyle);
        g.directTaskAt = now;
        g.directStage = 1;
        logDirect(g, best, now, "fights foe (escalated: target registered, tasks cleared once, carried gun equipped, task fight)");
        return;
    }
    if (g.directStage == 1) {
        // stage 2: provoke the target once (it is told to fight the guard; not added to g_foes), re-task
        provokeTarget(best, g.ped, now);
        g.target = best;
        g.taskedAt = now;
        taskFight(g.ped, best);
        applyStyle(g.ped, hold ? kStandStyle : kChaseStyle);
        g.directTaskAt = now;
        g.directStage = 2;
        logDirect(g, best, now, "fights foe (escalated: target provoked, task fight again)");
        return;
    }
    // bounded failures: drop the foe for this guard, one log line, stop fighting it (follow/next foe)
    giveUpDirect(g, best, now, "not in combat with it after the fight task and escalation");
}

void reclaim(Guard& g, const Entity& me, double now, const char* why) {
    if (g.station != 0) exitStation(why, now);
    g.turns.push_back(now);
    while (!g.turns.empty() && now - g.turns.front() > 30.0) g.turns.erase(g.turns.begin());
    klog(0, "%s %s (%d turn(s) in 30 s)", g.name.c_str(), why, int(g.turns.size()));
    if (int(g.turns.size()) >= kTurnsToBanish) {
        g.banished = true;
        return;
    }
    clearTasks(g.ped, true);
    forgetTarget(g.ped, me);
    makeOurs(g.ped);
    ncallv(N_CLEAR_DAMAGE, "CLEAR_ENTITY_LAST_DAMAGE_ENTITY", me);
    harden(g.ped);
    brace(g.ped);
    applyClimb(g.ped);
    g.target = Entity{};
    g.pursueActive = false;
    g.pursue = Entity{};
    endDirect(g);  // 0.1.21: no direct-foe engagement survives the guard turning on you
    g.taskedAt = 0;
    g.regrouping = g.stepping = false;
    armNow(g.ped);
    g.armAt = now;
    g.fightingYou = g.afterYou = 0;
    g.firingAtYou = false;
    g.hurtYouAt = 0;
}

Entity g_playerRef{};
void regroup() {
    const Entity me = playerPed();
    vector<Entity> repairDueNow;  // 0.1.21: guards whose own automatic-repair backoff is due this pass
    for (Guard& g : g_guards) {
        if (g.deadAt != 0 || !alive(g.ped)) continue;
        // Standing down: nothing at all this pass (harden/makeOurs/member/brace/arm/melee/strip would all
        // cancel the bleed-out and stand it up). think() sets and logs the latch once per wound.
        if (g.standDown) continue;
        // 0.1.20: not while it chases (same rule as Kerosene's own bodyguards): this put stand-and-fight back on a
        // pursuing guard every 2 s.
        if (g_foes.empty() && !g.pursueActive) harden(g.ped);
        makeOurs(g.ped);
        if (g_now - g.climbApplyAt > 0.5) {
            applyClimb(g.ped);
            g.climbApplyAt = g_now;
        }
        if (g_now - g.armAt > 5.0) {
            // 0.1.18: the watchdog checks the chosen loadout and queues the worker re-arm job (armJob), which
            // repairs it through Kerosene's item give; the tick side gives and strips nothing. Melee: no melee
            // item held. Gun set: a set gun missing, or a gun that is not part of the set still carried (the
            // model's default gun that could not be taken off at spawn). No item gives on this host: only a
            // guard with nothing to fight with. Own Weapons is left to the pursuit-time re-arm.
            // 0.1.19: paced by repairDue/noteRepairQueued (a gun lost right after each give backs off and
            // stops); the try count resets only after kStableComplete s complete and clean.
            const int set = weaponSet();
            bool missing = false;
            if (set == kWeaponMelee) missing = meleeHeld(g.ped) == 0;
            else if (set >= 0 && set < kSetCount)
                missing = canGiveItems() ? (!setComplete(g.ped, set) || hasForeignGun(g.ped, set))
                                         : !hasWeaponForFight(g.ped);
            if (!missing) {
                if (g.completeSince < -1e8) g.completeSince = g_now;
                if ((g.repairTries != 0 || g.repairStopped) && g_now - g.completeSince >= kStableComplete)
                    resetAutoRepair(g, false);
            } else {
                g.completeSince = -1e9;
                // 0.1.21: one automatic job serves only the guards whose own backoff is due, not every guard
                // (one guard's loss used to re-arm the whole squad every 6 s and defeat the per-guard pacing).
                if (repairDue(g, g_now)) repairDueNow.push_back(g.ped);
                g.armAt = g_now;
            }
        }
        // Melee hold (tick): the combat AI re-decides the held weapon every regroup, and a firearm it still
        // carries wins over the melee we set at hire (0.1.3). When the Melee setting is on and this guard is
        // holding something that is not melee while it carries a melee item, put the melee back in its hand:
        // at most one re-equip native per guard per second, and one log line per guard per held weapon.
        // No item is given here (gives wait; the tick is the wrong fiber) and no collection either.
        if (weaponSet() == kWeaponMelee && g_now - g.meleeHoldAt >= 1.0) {
            const uint32_t held = heldWeapon(g.ped);
            if (held && !isMeleeHash(held) && meleeHeld(g.ped) > 0) {
                g.meleeHoldAt = g_now;
                uint32_t pick = 0;
                for (int i = 0; i < kMeleeCount; ++i)
                    if (hasWeapon(g.ped, kMelee[i].hash)) {
                        pick = kMelee[i].hash;
                        break;
                    }
                if (pick) {
                    setCurrentWeapon(g.ped, pick);
                    ncallv(N_COMBAT_ABILITY, "SET_PED_COMBAT_ABILITY", g.ped, 2);
                    ncallv(N_COMBAT_RANGE, "SET_PED_COMBAT_RANGE", g.ped, 0);
                    if (g.meleeHoldLoggedFor != held) {
                        g.meleeHoldLoggedFor = held;
                        klog(0, "melee hold: %s switched back to melee %08X (was %08X)", g.name.c_str(), unsigned(pick),
                             unsigned(held));
                    }
                }
                // Take the gun off, not just out of the hand (0.1.4 field report: 35 switch-backs in 2.5 min,
                // the same guards every few seconds). The remove waits, so it runs in a worker post_job:
                // at most one in flight per guard, at most once per guard every ~3 s, and not again for a
                // hash whose class took nothing twice (stripFails/stripFailsHash, cleared by a success).
                const bool exhausted = g.stripFailsHash == held && g.stripFails >= 2;
                if (g_api && KEROSENE_API_HAS(g_api, post_job) && !g_stripParam && !g.stripInFlight && !exhausted &&
                    g_now - g.stripAt >= 3.0 && weaponSet() == kWeaponMelee) {
                    StripJobParam* sp = new StripJobParam{g.ped, held};
                    if (g_api->post_job(g_ctx, "melee strip", stripJob, sp) == KEROSENE_OK) {
                        g.stripInFlight = true;
                        g.stripAt = g_now;
                        g_stripParam = sp;
                    } else delete sp;
                }
            }
        }
        if (g_hold || g_stationed || (g.ride.valid() && !g_foes.empty())) continue;
        if (!g_foes.empty() || g.pursueActive) continue;
        if (!ncall<bool>(N_GROUP_MEMBER, "IS_PED_GROUP_MEMBER", g.ped, me, 0)) {
            ncallv(N_JOIN_GROUP, "SET_PED_AS_GROUP_MEMBER", g.ped, me);
            ncallv(N_GROUP_TELEPORT, "SET_PED_CAN_TELEPORT_TO_GROUP_LEADER", g.ped, me, 0);
        }
    }
    // 0.1.21: one automatic job for the guards whose own backoff is due; only they are counted as repaired.
    if (!repairDueNow.empty() && armAllAsync("watchdog", false, &repairDueNow))
        for (const Entity& e : repairDueNow)
            if (Guard* dg = guardOf(e)) noteRepairQueued(*dg, g_now);
}

void trackAim(double now) {
    if (gd::off(N_FREE_AIM)) return;
    Entity e{};
    bool got = false;
    if (ncall<bool>(N_FREE_AIM, "GET_ENTITY_PLAYER_IS_FREE_AIMING_AT", 0, reinterpret_cast<Any>(&e)) && e.valid())
        got = true;
    else if (ncall<bool>(N_LOCK_TARGET, "GET_PLAYER_TARGET_ENTITY", 0, reinterpret_cast<Any>(&e)) && e.valid())
        got = true;
    if (got && isPed(e) && !same(e, playerPed()) && !isGuard(e) && alive(e)) {
        g_aimed = e;
        g_aimedAt = now;
    }
}
Entity recentAimed(double maxAge) {
    if (g_aimed.valid() && g_now - g_aimedAt <= maxAge && alive(g_aimed) && !isGuard(g_aimed)) return g_aimed;
    return Entity{};
}

void scanFoes(double now, bool hot) {
    if (!scanDue(now, g_nextScanFoes, kScanPhaseFoes, hot)) return;  // not due: foes are left untouched
    const Entity me = playerPed();
    if (!me.valid()) return;
    if (g_assist) {
        trackAim(now);
        if (isShooting(me)) {
            const Entity aimed = recentAimed(2.0);
            if (aimed.valid() && !same(aimed, me) && !isGuard(aimed)) markFoe(aimed, now, false, true, true);
        }
    }
    if (g_defend) {
        ensureSnapshot();
        int scanned = 0;
        for (size_t i = 0; i < g_snapPeds.size(); ++i) {
            if (g_snapDists[i] > kThreatRadius || scanned >= 64) break;  // snapshot is sorted by distance
            ++scanned;
            const Entity& p = g_snapPeds[i];
            if (same(p, me) || isGuard(p) || !cachedAlive(p)) continue;
            if (cachedGroupMember(p, me)) continue;
            const bool attacks = cachedAttacksPlayer(p, me);
            const bool fightsUs = cachedFightsSquad(p);
            if (!attacks && !fightsUs) continue;
            if (!attacks && privateChase(p, me)) continue;
            // Not currentTarget(p): GET_CURRENT_TARGET_FOR_PED crashed Kerosene on this game build (12/15),
            // and direct == attacks was all it ever decided. A ped shooting at someone else is not ours.
            markFoe(p, now, false, true, attacks);
        }
    }
    // prune (runs on the foe-scan cadence: every 0.25 s tick when active, otherwise about once a second, so a
    // gone/far/stale foe can linger up to ~1 s longer than before while the squad is idle)
    for (size_t i = 0; i < g_foes.size();) {
        Foe& f = g_foes[i];
        const bool gone = !cachedAlive(f.ped) || cachedDown(f.ped);
        const float d = gone ? 0.f : dist(cachedCoords(f.ped), cachedCoords(me));
        const bool tooFar = !gone && d > kThreatRadius * 1.5f && !foeNearStation(f.ped);
        const double age = now - f.seen;
        const bool stale = f.ordered ? (now - f.orderedAt > kOrderTimeout) : (age > kForget);
        if (gone || tooFar || stale) {
            g_foes.erase(g_foes.begin() + std::ptrdiff_t(i));
            continue;
        }
        ++i;
    }
}

void markEspAssault(double now, bool hot) {
    if (!g_espAssault) return;
    if (g_playerStealth) return;  // 0.1.11: no proactive foe marking while mirroring your stealth
    if (!scanDue(now, g_nextScanEsp, kScanPhaseEsp, hot)) return;  // not due: foes are left untouched
    const Entity me = playerPed();
    if (!me.valid()) return;
    ensureSnapshot();
    int added = 0;
    int scanned = 0;
    for (size_t i = 0; i < g_snapPeds.size(); ++i) {
        if (g_snapDists[i] > g_gangRadius || scanned >= 24) break;  // same 24-ped cap, own radius
        ++scanned;
        if (added >= 12 || int(g_foes.size()) >= 24) break;
        const Entity& p = g_snapPeds[i];
        if (cachedHostile(p, me) && !isFoe(p) && !privateChase(p, me)) {
            markFoe(p, now, true, false, true);
            ++added;
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// stealth mirroring (0.1.11)
// ---------------------------------------------------------------------------------------------------------------
// While the player is sneaking, Bodyguards+ mirrors what the SDK can actually force: following guards walk at
// pace 1, their move rate is slowed with SET_PED_MOVE_RATE_OVERRIDE, action mode is kept off, and no proactive
// fight or pursuit starts (Defend still engages a ped actually attacking the player/squad, and a fight already
// running is left to finish). The ViceHook SDK has no sneak/crouch setter, so the guard's crouched posture
// itself cannot be forced; the mirror is pace + move rate + holding fire.
constexpr float kStealthEnter = 0.5f;     // sustained sneak time before stealth starts (exit is immediate)
constexpr float kStealthMoveRate = 0.8f;  // SET_PED_MOVE_RATE_OVERRIDE while mirroring (1.0 = normal)
constexpr float kStealthBlendLow = 0.9f;  // desired move blend ratio below this while moving = sneak heuristic
// 0.1.12: stationary-crouch band. A ped standing still reports a desired move blend of exactly 0, while a
// crouched-still ped reports a small non-zero blend. Requiring blend above this small epsilon (and below
// kStealthBlendLow) lets crouched-still count as sneaking without letting still-standing (blend 0) trigger; the
// 0.05 floor also absorbs float noise around 0 without reaching any real walk/crouch-walk blend value.
constexpr float kStealthBlendIdleEps = 0.05f;

// Detection, called from think() every 0.25 s tick. Player is stealthing when (a) on foot and alive/not
// ragdolled, (b) moving below the walk threshold (2.2 m/s, the same threshold followPacePhys uses) and
// (c) the crouch signal says so: GET_PED_CROUCH_MOVEMENT(player, player) answering 0 or 1 (1 = crouched).
// If that native faults (gd::ncall puts it on the session off-list and logs once) or answers anything else,
// the fallback heuristic decides: a low GET_PED_DESIRED_MOVE_BLEND_RATIO either while moving slowly (0.15 m/s+
// with a blend above the 0.01 motion floor) or while standing still/crouch-walking in place (speed at or below
// 0.15 m/s with a blend above the idle epsilon - see kStealthBlendIdleEps). If the native
// silently returns 0 on this build, stealth never triggers through the crouch path (it is a sane answer).
// Enter needs 0.5 s sustained; exit happens on the first tick the candidate goes away.
void updatePlayerStealth(const Entity& me, bool riding, double now) {
    const auto setStealth = [&](bool on, const char* why) {
        if (g_playerStealth == on) return;
        g_playerStealth = on;
        if (now - g_stealthLogAt >= 1.0) {
            g_stealthLogAt = now;
            klog(0, "stealth: %s (%s)", on ? "on" : "off", why);
        }
    };
    if (!g_stealthMirror) {
        g_stealthSince = 0;
        setStealth(false, "option off");
        return;
    }
    const float sp = speed(me);
    const bool onFoot = !riding && alive(me) && !isRagdoll(me);
    const bool slow = sp < 2.2f;
    bool crouchKnown = false, crouch = false;
    if (!gd::off(N_CROUCH_MOVE)) {
        const int cm = ncall<int>(N_CROUCH_MOVE, "GET_PED_CROUCH_MOVEMENT", me, me);
        if (cm == 0 || cm == 1) {
            crouchKnown = true;
            crouch = cm != 0;
        }
    }
    bool candidate = false;
    const char* why = "";
    if (onFoot && slow) {
        if (crouchKnown) {
            candidate = crouch;
            why = "crouched";
        } else {
            const float blend = ncall<float>(N_DESIRED_BLEND, "GET_PED_DESIRED_MOVE_BLEND_RATIO", me);
            // 0.1.12: moving slowly needs a real motion blend (> 0.01); standing still / crouch-walking in
            // place (sp <= 0.15) needs a blend above the idle epsilon so still-standing (blend 0) never fires.
            const bool movingLow = sp > 0.15f && blend > 0.01f;
            const bool stillLow = sp <= 0.15f && blend > kStealthBlendIdleEps;
            if ((movingLow || stillLow) && blend < kStealthBlendLow) {
                candidate = true;
                why = "slow + low move blend";
                if (!g_stealthHeurLogged) {
                    g_stealthHeurLogged = true;
                    klog(0, "stealth: crouch signal unavailable, using slow + move-blend heuristic");
                }
            }
        }
    }
    if (!candidate) {
        g_stealthSince = 0;
        setStealth(false, "stood up or moved");
        return;
    }
    if (g_stealthSince == 0) g_stealthSince = now;
    if (!g_playerStealth && now - g_stealthSince >= kStealthEnter) setStealth(true, why);
}

float followPacePhys(const Entity& me, float behind) {
    const float sp = speed(me);
    int pace = sp < 2.2f ? 1 : sp < 5.f ? 2 : 3;
    // 0.1.11: the catch-up boost (behind > spaced(7)) is skipped while mirroring your stealth; pace stays 1
    // (walk) for the whole squad. Non-stealth spacing behaviour is unchanged.
    if (g_playerStealth) return 1.f;
    if (behind > spaced(7.f)) pace = std::min(3, pace + 1);
    return float(pace);
}

bool inLineOfFire(const Vector3& from, const Vector3& to, const Vector3& you) {
    const float dx = to.x - from.x, dy = to.y - from.y;
    const float len2 = dx * dx + dy * dy;
    if (len2 < 0.001f) return false;
    float t = ((you.x - from.x) * dx + (you.y - from.y) * dy) / len2;
    if (t <= 0.f || t >= 1.f) return false;
    const float px = from.x + dx * t - you.x, py = from.y + dy * t - you.y;
    return (px * px + py * py) < kLineClear * kLineClear && std::fabs(you.z - (from.z + (to.z - from.z) * t)) < 2.f;
}

void stepAside(Guard& g, const Entity& me, const Vector3& at, const Vector3& here, double now) {
    if (now - g.stepAt < 2.5) return;
    const float h = heading(me);
    const float rx = std::cos(h), ry = -std::sin(h);
    const Vector3 go = v3(at.x + rx * kStep, at.y + ry * kStep, at.z);
    taskFollow(g.ped, me, v3(go.x - here.x, go.y - here.y, 0.f), 3.f);
    g.stepping = true;
    g.stepUntil = now + 2.0;
    g.stepAt = now;
}

// ---------------------------------------------------------------------------------------------------------------
// think: the per-tick control loop (4 Hz, cheap: only tasks and reads)
// ---------------------------------------------------------------------------------------------------------------

void think(double now) {
    const Entity me = playerPed();
    if (!me.valid()) return;
    if (!g_playerRef.valid() || !same(g_playerRef, me)) {
        g_playerRef = me;
        g_nextRegroup = 0;
    }
    // 0.1.17 slow-tick instrumentation: qpcStart brackets the whole think() body below.
    const double qpcStart = qpcMs();
    double qpcHealth = qpcStart, qpcScan = qpcStart, qpcCands = qpcStart, qpcGuards = qpcStart;
    int slowestGuard = -1; double slowestGuardMs = 0;
    struct GuardTimer {  // RAII: closes the per-guard bracket on every continue in the loop below;
                         // `go` stays false for a guard that exits at the loop top (dead/down), so such
                         // a guard is never named slowest.
        double t0; int idx; int* slowest; double* slowestMs; bool go = false;
        ~GuardTimer() {
            if (!go) return;
            const double ms = secMs(t0, qpcMs());
            if (ms > *slowestMs) { *slowestMs = ms; *slowest = idx; }
        }
    };
    // guard health / death / down latch. Runs before regroup() so a guard that just went down is skipped
    // there on the same tick.
    for (size_t i = 0; i < g_guards.size();) {
        Guard& g = g_guards[i];
        if (!same(g.ped, Entity{}) && !isPed(g.ped)) {
            g_guards.erase(g_guards.begin() + std::ptrdiff_t(i));
            continue;
        }
        if (g.deadAt == 0 && !alive(g.ped)) {
            g.deadAt = now;
            g.standDown = false;
            g.standDownCritical = false;
            g.standDownClearedHp = 0;
            if (g.pursueActive) endPursuit(g, "guard down", now);
            knote("Bodyguard down (%d left)", aliveCount());
            saveState();
        }
        // Down state (latched). A living guard observed down (guardDownNow: critically low health, or
        // ragdolled with low health) stands down: it gets no tasking, no clearTasks, no regroup, station,
        // arm, health or strip work, so the game's bleed-out is left alone (0.1.6 field report: a mortally
        // wounded guard re-tasked every tick got back up and resumed fighting).
        // Two latch reasons (0.1.15):
        //   - critical-hp latch (hp <= guardDownHp() at latch time, ragdolled or not): clears ONLY on death
        //     or when the guard is back at full configured health and not ragdolled (heal). It never
        //     stability-clears: 4.5 s with a steady hp of 1-10 is a bleed-out waiting to die, and clearing
        //     it resumed tasks that stood the guard back up into combat (field log 12/22).
        //   - ragdoll-only latch (hp above the threshold, ragdolled at <= 100 hp): clears on death, full
        //     heal, or not ragdolled with no hp drop for kStandDownStable (4.5 s) - a false positive.
        // After a ragdoll-only stability clear at hp H, ragdoll alone re-latches only when hp dropped below
        // H or kStandDownRagdollCooldown (10 s) passed since the clear, so a knock-down fight cannot cycle
        // latch -> clear -> resume every 5-15 s. The cleared memory resets once hp is above the threshold
        // and the guard is not ragdolled.
        // Nothing here heals: a guard still below its maximum after a stability clear keeps that health
        // until the player heals it (Toughness change -> applyHealth) or it is reclaimed the normal way.
        // loadState adopts a down guard without healing it, so a reclaim does not clear the latch either.
        if (g.deadAt == 0 && alive(g.ped)) {
            const int hp = health(g.ped);
            const bool ragdolled = isRagdoll(g.ped);
            if (g.standDown) {
                if (hp < g.standDownHp) {
                    g.standDownHp = hp;
                    g.standDownDropAt = now;
                }
                const bool healed = hp >= maxHealth() && !ragdolled;
                const bool stable =
                    !g.standDownCritical && !ragdolled && now - g.standDownDropAt >= kStandDownStable;
                if (healed || stable) {
                    g.standDown = false;
                    g.standDownCritical = false;
                    if (healed) {
                        g.standDownClearedHp = 0;
                        g.standDownRagdollClearAt = -1e9;
                        klog(0, "wounded: %s back to full health (hp %d), standing down cleared", g.name.c_str(), hp);
                    } else {
                        g.standDownClearedHp = hp;
                        g.standDownRagdollClearAt = now;
                        klog(0, "wounded: %s not bleeding out (hp %d stable), standing down cleared", g.name.c_str(), hp);
                    }
                }
            } else {
                if (g.standDownClearedHp > 0 && hp > guardDownHp() && !ragdolled) {
                    g.standDownClearedHp = 0;
                    g.standDownRagdollClearAt = -1e9;
                }
                const bool critical = hp <= guardDownHp();
                const bool ragdollDown = ragdolled && hp <= 100;
                const bool ragdollRelatch = g.standDownClearedHp == 0 || hp < g.standDownClearedHp ||
                                            now - g.standDownRagdollClearAt >= kStandDownRagdollCooldown;
                const bool down = critical || (ragdollDown && ragdollRelatch);
                if (down) {
                    g.standDown = true;
                    g.standDownCritical = critical;
                    g.standDownHp = hp;
                    g.standDownDropAt = now;
                    klog(0, "wounded: %s down (hp %d), standing down until death", g.name.c_str(), hp);
                    // Drop whatever the guard was doing: no stale target, regroup, step-aside or station
                    // assignment survives the latch (think() and regroup() skip the guard from here on).
                    if (g.pursueActive) endPursuit(g, "guard down", now);
                    endDirect(g);
                    g.target = Entity{};
                    g.regrouping = g.stepping = false;
                    g.lastDist = 0;
                    g.station = 0;
                    g.wpSlot = -1;
                }
            }
        }
        if (g.deadAt != 0 && now - g.deadAt > 10.0) {
            g_guards.erase(g_guards.begin() + std::ptrdiff_t(i));
            saveState();
            continue;
        }
        ++i;
    }
    if (now >= g_nextRegroup) {
        regroup();
        g_nextRegroup = now + 2.0;
    }
    qpcHealth = qpcMs();
    if (g_guards.empty()) {
        if (g_stationed) exitStation("no guards", now);
        return;
    }
    // 0.1.17 idle-no-pursuit reasons (counted in the per-guard loop, logged once below when due)
    int nBusy = 0, nVeh = 0, nCap = 0, nNoWeapon = 0, nOther = 0, nCooldown = 0;
    const Entity veh = ncall<Entity>(N_VEH_USING, "GET_VEHICLE_PED_IS_USING", me, 0);
    const bool riding = veh.valid();
    const Vector3 here = coords(me);
    updatePlayerStealth(me, riding, now);  // 0.1.11: sets g_playerStealth for this tick
    // Adaptive scan cadence (0.1.10): think() stays at 4 Hz, the three nearby scans run every 0.25 s tick
    // while anything is hot (scansActive) and once per second at staggered phases (foes 0.00 s, ESP assault
    // marking 0.33 s, candidates 0.66 s after the epoch) while idle. A transition back to idle re-staggers
    // the three so they do not all fire on the same tick.
    const bool hot = scansActive(now, me);
    if (!g_scanInit) {
        g_scanInit = true;
        g_scanEpoch = now;
        g_nextScanFoes = now;
        g_nextScanEsp = now + kScanPhaseEsp;
        g_nextScanCands = now + kScanPhaseCands;
    } else if (g_scanHotPrev && !hot) {
        g_nextScanFoes = nextIdleSlot(now, kScanPhaseFoes);
        g_nextScanEsp = nextIdleSlot(now, kScanPhaseEsp);
        g_nextScanCands = nextIdleSlot(now, kScanPhaseCands);
    }
    g_scanHotPrev = hot;
    beginScanCycle();
    stationThink(now);
    trackAim(now);
    scanFoes(now, hot);
    markEspAssault(now, hot);
    qpcScan = qpcMs();

    vector<Cand> cands;
    collectCands(cands, now, hot);
    qpcCands = qpcMs();
    const float radius = g_gangRadius;
    const bool tell = now >= g_nextRegister;
    if (tell) g_nextRegister = now + 2.0;

    int slot = 0;
    for (Guard& g : g_guards) {
        const int mySlot = slot++;
        // 0.1.17 slow-tick: RAII per-guard bracket (closes on every continue below, not just fall-through).
        GuardTimer guardTimer{qpcMs(), mySlot + 1, &slowestGuard, &slowestGuardMs};
        if (g.deadAt != 0 || !alive(g.ped)) continue;
        // Standing down (latched in the guard health loop above): tell it nothing until it dies or the latch
        // clears (full health and not ragdolled, or health holding steady while not ragdolled for 4.5 s).
        // Every task below (clearTasks, fight, follow, climb, catch-up teleport,
        // vehicle/station work, target registration) would cancel the bleed-out and stand the ped up,
        // so skip the guard entirely; regroup() skips it too.
        if (g.standDown) continue;
        guardTimer.go = true;  // past the skips above: this guard's time counts as slowest candidate
        watchGuns(g);
        fearWatch(g, now);
        const Entity gv = ncall<Entity>(N_VEH_USING, "GET_VEHICLE_PED_IS_USING", g.ped, 0);
        const Vector3 at = coords(g.ped);

        // turned on you?
        if (inCombatWith(g.ped, me)) {
            reclaim(g, me, now, "attacked you");
            if (g.banished) continue;
        }
        if (g.target.valid() && !isFoe(g.target) && !same(g.target, g.pursue)) g.target = Entity{};
        // Stealth mirroring (0.1.11): an eligible following guard gets a slowed move rate and is kept out of
        // action mode while you sneak. Seated (gv valid), stationed, holding, dead/down (standDown),
        // banished and fighting/pursuing guards are skipped: a running fight is not throttled and a seated
        // guard is never re-tasked for stealth. The rate is reset to 1.0 wherever we set it.
        const bool stealthActive = g_playerStealth && !g.banished && !g.standDown && g.deadAt == 0 &&
                                   !gv.valid() && g.station == 0 && !g_stationed && !g_hold &&
                                   !g.pursueActive && !g.target.valid();
        if (stealthActive) {
            if (!g.stealthRateApplied) {
                ncallv(N_MOVE_RATE, "SET_PED_MOVE_RATE_OVERRIDE", g.ped, kStealthMoveRate);
                g.stealthRateApplied = true;
            }
            // Action mode is the combat-ready stance: keep it off while sneaking. Only cleared when it reads
            // as on, so the setter is not called every tick.
            if (!gd::off(N_ACTION_MODE_GET) && !gd::off(N_ACTION_MODE_SET) &&
                ncall<bool>(N_ACTION_MODE_GET, "IS_PED_USING_ACTION_MODE", g.ped))
                ncallv(N_ACTION_MODE_SET, "SET_PED_USING_ACTION_MODE", g.ped, 0, 0);
        } else if (g.stealthRateApplied) {
            ncallv(N_MOVE_RATE, "SET_PED_MOVE_RATE_OVERRIDE", g.ped, 1.f);
            g.stealthRateApplied = false;
        }
        // ride with you
        if (g_ride && !g_hold && !g_stationed && riding) {
            if (same(gv, veh)) {
                g.ride = veh;
                g.rideAt = now;
                g.seatSince = 0;
            } else if (!gv.valid() && !g.pursueActive && !g.target.valid() && g_foes.empty() && g.exitSince == 0) {
                if (g.seatSince == 0) g.seatSince = now;
                else if (now - g.seatSince > 2.5 && dist(at, here) < 60.f) seat(g, veh);
            } else {
                // Seated elsewhere, leaving, or busy on foot (pursuit / fight): do not count toward a seat.
                g.seatSince = 0;
            }
        }
        // leave the ride vehicle (0.1.9). Before 0.1.9 this tested `same(g.ride, veh)` while you were on
        // foot, when veh is empty: g.ride had to be 0 and valid at once, so the leave task was dead code
        // and a guard seated with you never got out. Now:
        //   - the guard is seated (gv valid) in any vehicle while you are not in its remembered ride
        //     vehicle (you are on foot, you switched cars, or the guard was left behind), or
        //   - the guard is seated in your ride vehicle (or any vehicle) while you ride, but it has work
        //     that is done on foot: an active pursuit, a foe, or a pursuit candidate it could take. It
        //     gets out first; fighting/pursuit tasking below is skipped while gv is valid.
        // The leave is asked once and the 4 s fallback moves the ped out; the leave is not re-tasked
        // every tick (re-tasking restarts it).
        const bool inRide = gv.valid() && g.ride.valid() && same(gv, g.ride);
        const bool inYourRide = riding && g.ride.valid() && same(veh, g.ride);
        const bool wantOut = gv.valid() && !g_hold &&
                             (g.pursueActive || !g_foes.empty() ||
                              (!g.target.valid() && !cands.empty() && pursuingCount() < g_gangPoint &&
                               hasWeaponForFight(g.ped)));
        if (inRide) g.rideAt = now;
        if (!g_stationed && gv.valid() && (!inYourRide || wantOut)) {
            if (g.exitSince == 0) {
                ncallv(N_LEAVE_VEH, "TASK_LEAVE_ANY_VEHICLE", g.ped, 0, 0);
                g.exitSince = now;
                if (now - g.rideLogAt > 2.0) {
                    klog(0, "%s leaving the vehicle (%s)", g.name.c_str(),
                         !inYourRide ? (riding ? "you changed vehicles" : "you are on foot") : "to fight on foot");
                    g.rideLogAt = now;
                }
            } else if (now - g.exitSince > 4.0) {
                ncallv(N_SET_COORDS, "SET_ENTITY_COORDS", g.ped, slotPos(me, mySlot), 0, 0, 0, 0, 0.f);
                ncallv(N_SET_HEADING, "SET_ENTITY_HEADING", g.ped, heading(me));
                g.ride = Entity{};
                g.exitSince = 0;
                g.seatSince = 0;
                if (now - g.rideLogAt > 2.0) {
                    klog(0, "%s would not leave the vehicle: moved out", g.name.c_str());
                    g.rideLogAt = now;
                }
            }
        } else if (!gv.valid() && g.exitSince != 0) {
            // Out of the vehicle after a leave: forget the ride so nothing treats it as still seated
            // (ride-with-you may seat it again, regroup/climb no longer see a stale ride).
            if (now - g.rideLogAt > 2.0) {
                klog(0, "%s left the vehicle", g.name.c_str());
                g.rideLogAt = now;
            }
            g.ride = Entity{};
            g.exitSince = 0;
            g.seatSince = 0;
        } else if (!inRide && g.ride.valid() && now - g.rideAt > 3.0) {
            // The remembered ride was never taken (you drove off while the guard was waiting to be seated)
            // or the guard is in some other vehicle: drop the stale ride.
            g.ride = Entity{};
            g.exitSince = 0;
            g.seatSince = 0;
        }

        if (g.station != 0) {
            if (gv.valid() || !alive(g.ped)) {
                exitStation("vehicle or guard gone", now);
                continue;
            }
            Entity local = Entity{};
            for (const Foe& f : g_foes) {
                if (!alive(f.ped)) continue;
                if (dist(coords(f.ped), at) <= g_stationLeash) {
                    local = f.ped;
                    break;
                }
            }
            if (local.valid()) {
                if (!same(g.target, local)) fight(g, local, now, false, false);
            } else {
                if (g.target.valid()) {
                    g.target = Entity{};
                    clearTasks(g.ped, false);
                }
                stationGuardTick(g, now);
            }
            continue;
        }

        if (tell && !g_foes.empty())
            for (const Foe& f : g_foes)
                if (alive(f.ped)) registerTarget(g.ped, f.ped);

        // No fighting from a seat (0.1.9): a guard seated in a vehicle is leaving it above (wantOut covers
        // this foe) and fights on foot once gv is clear.
        if (!g_foes.empty() && !g.pursueActive && !gv.valid()) {
            // pick the nearest live foe, direct (aimed at you) first. 0.1.11: while mirroring your stealth
            // only a ped actually fighting you or the squad is a new pick (Defend keeps working), and a
            // guard already in a fight keeps its target so that fight finishes naturally.
            const bool keepFight = g_playerStealth && g.target.valid() && isFoe(g.target);
            if (!keepFight) {
                // 0.1.21: the nearest direct foe, not the first one listed (it would run past a close attacker);
                // its current target counts as 8 m nearer, so it doesn't swap between two at a similar distance.
                Entity best{};
                float bestD = 1e9f;
                bool bestDirect = false;
                for (const Foe& f : g_foes) {
                    if (!alive(f.ped) || isDown(f.ped)) continue;
                    if (g_playerStealth && !(inCombatWith(f.ped, me) || inCombatWithSquad(f.ped))) continue;
                    if (directDropped(g, f.ped, now)) continue;  // 0.1.21: dropped for this guard only
                    const float d = dist(coords(f.ped), at) - (same(g.target, f.ped) ? 8.f : 0.f);
                    if ((f.direct && !bestDirect) || (f.direct == bestDirect && d < bestD)) {
                        bestDirect = f.direct;
                        bestD = d;
                        best = f.ped;
                    }
                }
                if (best.valid()) {
                    // 0.1.21: from afar it runs to the foe first and fights when close; close it fights at
                    // once; no combat after the attack task escalates and then drops the foe for this guard.
                    updateDirect(g, best, me, now, at);
                } else if (g.directActive) {
                    endDirect(g);  // no eligible foe this tick (down, or its foe left g_foes)
                }
            }
        }

        // A guard's own pursued target never preempts its pursuit, even when it fires (0.1.6 field log:
        // every pursued gang fighter became "hostile" the moment it shot, ending all 7 pursuits).
        const bool pursuingOwn = g.pursueActive && g.target.valid() && same(g.pursue, g.target);
        const bool preempting = g.target.valid() && isFoe(g.target) && !pursuingOwn;
        bool noWeapon = false;
        if (g.pursueActive) {
            updatePursuit(g, preempting, now, here, radius, gv);
            if (g.pursueActive) continue;
        }
        // 0.1.9: no `!riding` gate. An on-foot guard pursues on foot while you are in a vehicle (the old
        // gate meant auto-pursuit never engaged while riding). A guard seated in a vehicle is gated by
        // `!gv.valid()`: it is asked to leave above and starts the pursuit once it is out.
        if (!preempting && !g.target.valid() && !gv.valid() && pursuingCount() < g_gangPoint) {
            if (!hasWeaponForFight(g.ped)) {
                noWeapon = true;
                if (now - g.unarmedLogAt > 30.0) {
                    klog(1, "%s has no weapon for pursuit: arming", g.name.c_str());
                    g.unarmedLogAt = now;
                }
                // 0.1.19: same pacing as the watchdog: an empty-handed guard is not re-armed on every job.
                // 0.1.21: the automatic job serves only this guard (its own backoff is due), not every guard.
                if (repairDue(g, now)) {
                    const vector<Entity> one(1, g.ped);
                    if (armAllAsync("pursuit", false, &one)) noteRepairQueued(g, now);
                }
            } else {
                // One guard per target when targets are available: the candidate list is kind-then-
                // distance sorted, so every guard in the same tick would otherwise mob the nearest one.
                auto beginOne = [&](const Cand& c) -> bool {
                    if (!alive(c.ped)) return false;
                    if (!beginPursuit(g, c, now)) return false;
                    Entity p = g.pursue;
                    const float gd = dist(coords(g.ped), coords(p));
                    g.target = p;
                    g.taskedAt = 0;
                    g.pursueLastDist = gd;
                    timelineFollow(g, p, meleeFighter(g.ped) ? 0.5f : 1.5f, now);
                    if (riding && now - g.rideLogAt > 2.0) {
                        klog(0, "%s: pursuit on foot while you are in a vehicle", g.name.c_str());
                        g.rideLogAt = now;
                    }
                    return true;
                };
                for (const Cand& c : cands) {
                    if (g.pursueActive) break;
                    bool taken = false;
                    for (const Guard& o : g_guards)
                        if (!same(o.ped, g.ped) && o.pursueActive && o.pursue.valid() && same(o.pursue, c.ped)) {
                            taken = true;
                            break;
                        }
                    if (!taken) beginOne(c);
                }
                if (!g.pursueActive)
                    for (const Cand& c : cands) {
                        if (beginOne(c)) break;
                    }
            }
            if (g.pursueActive) continue;
        }
        // 0.1.17: this guard starts no pursuit this tick although there are candidates: count why.
        if (!cands.empty()) {
            bool cooling = false;
            for (const Cand& c : cands) cooling = cooling || coolingMemo(c.ped, now) != nullptr;
            if (g.target.valid()) nBusy++;
            else if (gv.valid()) nVeh++;
            else if (noWeapon) nNoWeapon++;
            else if (pursuingCount() >= g_gangPoint) nCap++;
            else if (cooling) nCooldown++;
            else nOther++;
        }

        // fight over: back to following
        if (g_foes.empty() && !g.pursueActive) {
            if (g.target.valid()) {
                g.target = Entity{};
                g.taskedAt = 0;
                g.regrouping = g.stepping = false;
            }
        }

        // keep up
        bool leaped = false;
        if (g_keep && !g_hold && !g_stationed && now >= g_stationClearAt && !riding && !gv.valid() &&
            g_foes.empty() && !g.pursueActive && g.target.valid() == false) {
            const float d = dist(at, here);
            if (d > spaced(kCatchUp) && now - g.leashAt > 4.0) {
                const Vector3 to = slotPos(me, mySlot);
                ncallv(N_SET_COORDS, "SET_ENTITY_COORDS", g.ped, to, 0, 0, 0, 0, 0.f);
                ncallv(N_SET_HEADING, "SET_ENTITY_HEADING", g.ped, heading(me));
                g.leashAt = now;
                leaped = true;
                klog(0, "%s caught up (was %.0f m)", g.name.c_str(), d);
            }
        }

        // follow (Hold Position guards stay put: 0.1.22)
        if (!g.target.valid() && !g.pursueActive && !g.regrouping && !g.stepping && !gv.valid() && !riding && !g_hold &&
            !leaped) {
            const Vector3 slotHere = slotPos(me, mySlot);
            const float d = dist(at, slotHere);
            const bool bolting = g.lastDist > 1.f && d > g.lastDist + spaced(1.2f) && speed(g.ped) > 3.f;
            const float pace = followPacePhys(me, d);
            bool stalled = false;
            if (d > spaced(6.f) && speed(g.ped) < 0.3f) {
                if (g.stuckSince == 0) g.stuckSince = now;
                stalled = now - g.stuckSince > 1.5;
            } else {
                g.stuckSince = 0;
            }
            // 0.1.22: you are in another interior than this guard (you went inside, or it was left inside): run
            // to your position (go-to paths through doors and stairs); after kIndoorWalkS it is moved to its
            // slot - at once when Keep Up is on and it is over kCatchUp away. Hold and station skip all this.
            const bool otherSpace = spaceOther(g.followSpace, samePlace(placeOf(g.ped), placeOf(me)), now);
            const bool indoors = otherSpace && approachOtherSpace(g, g.followSpace, me, &slotHere, kIndoorWalkS, pace,
                                                                 g_keep && d > spaced(kCatchUp), now, "you");
            if (indoors) {
                // the run in (or the move) was issued this tick; no follow task on top of it
            } else if (stalled && tryClimb(g, at, now, slotHere, d, pace, gv)) {
                // a climb or a straight run was issued
            } else if (now - g.taskedAt > 1.0 || bolting) {
                taskFollow(g.ped, me, slotOffset(mySlot), pace);
                g.taskedAt = now;
            }
            g.lastDist = d;
        } else {
            g.followSpace.since = 0;  // 0.1.22: following is interrupted (fight, pursuit, hold, vehicle): clock off
        }

        // in line of fire: step aside (not from a seat: taskFollow would cancel the leave task).
        // 0.1.17: only when this guard has no task of its own - stepAside issues taskFollow, which cancels
        // the TASK_COMBAT_PED a guard in a direct fight is running.
        if (!g_foes.empty() && !gv.valid() && !g.target.valid() && !g.pursueActive) {
            for (const Foe& f : g_foes) {
                if (!alive(f.ped)) continue;
                if (inLineOfFire(at, coords(f.ped), here)) {
                    stepAside(g, me, at, here, now);
                    break;
                }
            }
        }
    }

    // banish and forget
    for (size_t i = 0; i < g_guards.size();) {
        Guard& g = g_guards[i];
        if (g.banished) {
            knote("%s kept turning on you: sent away", g.name.c_str());
            if (alive(g.ped)) deleteGuardPed(g.ped);
            g_guards.erase(g_guards.begin() + std::ptrdiff_t(i));
            saveState();
            continue;
        }
        ++i;
    }
    qpcGuards = qpcMs();

    // 0.1.17: why idle guards are not pursuing while candidates exist - one squad line, at most every 10 s.
    if (!cands.empty() && nBusy + nVeh + nCap + nNoWeapon + nCooldown + nOther > 0 &&
        now - g_noPursueLogAt >= kPauseLogGap) {
        g_noPursueLogAt = now;
        klog(0, "pursuit: %d idle guard(s) not pursuing (candidates %d): busy/target %d, cap %d, no weapon %d, cooldown %d, vehicle %d, other %d",
             nBusy + nVeh + nCap + nNoWeapon + nCooldown + nOther, int(cands.size()), nBusy, nCap, nNoWeapon,
             nCooldown, nVeh, nOther);
    }

    // 0.1.17 slow tick: whole-tick time over 5 ms -> one breakdown at most every 10 s. Sections are the
    // real think() phases (health loop above qpcStart is not bracketed, so its cost folds into the first
    // section); guards/foes/candidates counts and the slowest guard are named so a stall is attributable.
    {
        const double total = secMs(qpcStart, qpcGuards);
        if (total > 5.0 && now - g_slowTickLogAt >= 10.0) {
            g_slowTickLogAt = now;
            double healthMs = secMs(qpcStart, qpcHealth);
            double scanMs = secMs(qpcHealth, qpcScan);
            double candsMs = secMs(qpcScan, qpcCands);
            double guardsMs = secMs(qpcCands, qpcGuards);
            klog(1, "tick took %.1f ms (limit 5 ms): health %.1f, scan %.1f, cands %.1f, guards %.1f (slowest #%d %.1f ms; guards %d, foes %d, candidates %d)",
                 total, healthMs, scanMs, candsMs, guardsMs, slowestGuard, slowestGuardMs, int(g_guards.size()),
                 int(g_foes.size()), int(cands.size()));
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// spawning, dismissing, persistence
// ---------------------------------------------------------------------------------------------------------------

int g_pending = 0;

string statePath() { return g_dir + "state.ini"; }
string settingsPath() { return g_dir + "settings.ini"; }

void saveState() {
    if (g_dir.empty()) return;
    Ini ini;
    ini.load(statePath());
    string list;
    for (const Guard& g : g_guards) {
        if (!g.ped.valid() || !isPed(g.ped)) continue;
        if (!list.empty()) list += ",";
        list += fmt("%016llX:%016llX", (unsigned long long)g.ped.a, (unsigned long long)g.ped.b);
    }
    ini.set("guards", list);
    ini.seti("pid", int(GetCurrentProcessId()));
    ini.save(statePath());
}

void loadState() {
    if (g_dir.empty()) return;
    Ini ini;
    ini.load(statePath());
    if (ini.geti("pid", 0) != int(GetCurrentProcessId())) {
        klog(0, "state.ini is from another game run: guard handles ignored");
        return;
    }
    const string list = ini.get("guards");
    if (list.empty()) return;
    size_t pos = 0;
    while (pos < list.size()) {
        size_t comma = list.find(',', pos);
        if (comma == string::npos) comma = list.size();
        const string item = list.substr(pos, comma - pos);
        pos = comma + 1;
        unsigned long long a = 0, b = 0;
        if (sscanf_s(item.c_str(), "%llx:%llx", &a, &b) != 2) continue;
        Entity e{};
        e.a = a;
        e.b = b;
        if (!isPed(e) || !alive(e) || ncall<bool>(N_IS_PLAYER, "IS_PED_A_PLAYER", e)) continue;
        Guard g;
        g.ped = e;
        g.name = fmt("Bodyguard %d", int(g_guards.size()) + 1);
        makeOurs(e);
        if (guardDownNow(e)) {
            // Adopt the ped without harden/brace/healing: resetting its health or tasking it would cancel
            // the bleed-out. It stands down until it dies, its health is back at full (heal), or - for a
            // ragdoll-only latch - it holds steady for kStandDownStable not ragdolled (see think()). This
            // does not heal it, so a reclaim does not clear the latch.
            g.standDown = true;
            g.standDownCritical = health(e) <= guardDownHp();
            g.standDownHp = health(e);
            g.standDownDropAt = g_now;
            klog(0, "reclaimed %s already down (hp %d), standing down until death", g.name.c_str(), health(e));
        } else {
            harden(e);
            brace(e);
            setEntityHealth(e, maxHealth());
            applyClimb(e);
        }
        g_guards.push_back(g);
    }
    if (!g_guards.empty()) {
        klog(0, "reclaimed %d bodyguard(s) from state.ini", int(g_guards.size()));
        armAllAsync("reclaim");
    }
}

void loadSettings() {
    if (g_dir.empty()) return;
    Ini ini;
    ini.load(settingsPath());
    g_preset = std::max(0, std::min(ini.geti("hire_preset", g_preset), kPresetCount - 1));
    g_weapon = ini.geti("hire_weapon", g_weapon);
    g_health = std::max(0, std::min(ini.geti("hire_health", g_health), 3));
    g_count = std::max(1, std::min(ini.geti("hire_count", g_count), kMax));
    g_spacing = std::max(0, std::min(ini.geti("spacing", g_spacing), kSpacingCount - 1));
    g_defend = ini.geti("defend", g_defend ? 1 : 0) != 0;
    g_assist = ini.geti("assist", g_assist ? 1 : 0) != 0;
    g_ride = ini.geti("ride", g_ride ? 1 : 0) != 0;
    g_keep = ini.geti("keep", g_keep ? 1 : 0) != 0;
    g_espAssault = ini.geti("esp_assault", 0) != 0;
    g_stealthMirror = ini.geti("stealthMirror", 0) != 0;
    g_gangPursue = ini.geti("gang_pursue", 0) != 0;
    g_hostilePursue = ini.geti("hostile_pursue", 0) != 0;
    g_gangTargets = std::max(0, std::min(ini.geti("gang_targets", g_gangTargets), 2));
    g_gangPoint = std::max(1, std::min(ini.geti("gang_point", g_gangPoint), kMax));
    g_gangRadius = std::max(25.f, std::min(ini.getf("gang_radius", g_gangRadius), 500.f));
    g_station = std::max(0, std::min(ini.geti("station", 0), 2));
    g_stationPatrol = std::max(0, std::min(ini.geti("station_patrol", g_stationPatrol), kMax));
    g_stationRadius = std::max(2.f, std::min(ini.getf("station_radius", g_stationRadius), 15.f));
    g_stationLeash = std::max(10.f, std::min(ini.getf("station_leash", g_stationLeash), 60.f));
    g_climb = ini.geti("climb", 0) != 0 ? 1 : 0;
    g_drop = std::max(0, std::min(ini.geti("drop", g_drop), 3));
    g_avoidWater = ini.geti("avoid_water", g_avoidWater) != 0 ? 1 : 0;
    g_climbGiveup = std::max(2, std::min(ini.geti("climb_giveup", g_climbGiveup), 10));
}

void saveSettings() {
    if (g_dir.empty()) return;
    Ini ini;
    ini.seti("hire_preset", g_preset);
    ini.seti("hire_weapon", g_weapon);
    ini.seti("hire_health", g_health);
    ini.seti("hire_count", g_count);
    ini.seti("spacing", g_spacing);
    ini.seti("defend", g_defend ? 1 : 0);
    ini.seti("assist", g_assist ? 1 : 0);
    ini.seti("ride", g_ride ? 1 : 0);
    ini.seti("keep", g_keep ? 1 : 0);
    ini.seti("esp_assault", g_espAssault ? 1 : 0);
    ini.seti("stealthMirror", g_stealthMirror ? 1 : 0);
    ini.seti("gang_pursue", g_gangPursue ? 1 : 0);
    ini.seti("hostile_pursue", g_hostilePursue ? 1 : 0);
    ini.seti("gang_targets", g_gangTargets);
    ini.seti("gang_point", g_gangPoint);
    ini.setf("gang_radius", g_gangRadius);
    ini.seti("station", g_station);
    ini.seti("station_patrol", g_stationPatrol);
    ini.setf("station_radius", g_stationRadius);
    ini.setf("station_leash", g_stationLeash);
    ini.seti("climb", g_climb);
    ini.seti("drop", g_drop);
    ini.seti("avoid_water", g_avoidWater);
    ini.seti("climb_giveup", g_climbGiveup);
    ini.save(settingsPath());
}

// ABI 1.2 (Kyuhl PR #102): Kerosene's spawn_ped loads the model itself and releases it once created,
// and it marks the new ped a mission entity so the game never despawns it. Kerosene tracks the ped in this
// addon's spawned list, which moves over on reactivate and is not cleared on deactivate; dead or game-removed
// entries are pruned lazily only when the spawn cap is reached (aliveSpawns), and otherwise drained by
// delete_spawned through dismiss, banish or the COP refusal below. delete_spawned only removes entities this
// addon's spawn calls made, from anywhere. So a guard may be deleted natively here AND by delete_spawned
// later without error, and neither path is required: dismissing natively keeps reclaimed guards
// (ViceHook-era spawns, restored from state.ini) working too. Kerosene's World > Clear Area also removes
// Kerosene-spawned peds, which alive() then prunes from the squad.
// Builds without spawn_ped fall back to ViceHook's spawnPed, kept only for the old path.
bool deleteGuardPed(const Entity& ped) {
    if (!g_api || !ped.valid()) return false;
    if (KEROSENE_API_HAS(g_api, delete_spawned)) {
        const uint64_t h[2] = {ped.a, ped.b};
        if (g_api->delete_spawned(g_ctx, h) == KEROSENE_OK) return true;
    }
    if (alive(ped)) ncallv(N_DELETE_PED, "DELETE_PED", ped);
    return !isPed(ped);
}

void spawnJob(void* user) {
    const int n = int(reinterpret_cast<intptr_t>(user));
    const Entity me = playerPed();
    if (!me.valid()) {
        g_pending = std::max(0, g_pending - n);
        return;
    }
    const Entity veh = ncall<Entity>(N_VEH_USING, "GET_VEHICLE_PED_IS_USING", me, 0);
    const int preset = g_preset < 0 || g_preset >= kPresetCount ? 0 : g_preset;
    const Preset& pr = kPresets[preset];
    int variants = 0;
    for (int k = 0; k < 3; ++k)
        if (pr.models[k]) ++variants;
    bool viaKerosene = g_api && KEROSENE_API_HAS(g_api, spawn_ped);
    int made = 0;
    for (int i = 0; i < n && variants > 0; ++i) {
        if (int(g_guards.size()) >= kMax) break;
        const int slot = int(g_guards.size()) + i;
        const char* name = pr.models[slot % variants];
        const uint64_t key = modelKey(name ? name : "");
        if (!key) continue;
        const Vector3 pos = veh.valid() ? ncall<Vector3>(N_OFFSET, "GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS", veh,
                                                         v3(slot % 2 ? 3.f : -3.f, -1.f - float(slot), 0.f))
                                        : slotPos(me, slot);
        Ped ped{};
        bool ok = false;
        int32_t rc = KEROSENE_ERROR;
        if (viaKerosene) {
            // One guard per frame at most: spread a squad over several frames rather than a burst.
            if (i > 0) WAIT(0);
            // WAIT yields the fiber: the addon may have been shut down meanwhile (shutdown clears g_api).
            // Re-check right before the only g_api use on this path; on failure stop cleanly and let the
            // tail below do the pending accounting without touching g_api (knote/klog no-op when it is null).
            if (!g_api || !KEROSENE_API_HAS(g_api, spawn_ped)) {
                viaKerosene = false;
                break;
            }
            klog(1, "spawn %d/%d: model %s requested via kerosene", i + 1, n, name);
            uint64_t h[2] = {0, 0};
            rc = g_api->spawn_ped(g_ctx, key, pos.x, pos.y, pos.z, heading(me), h);
            ped.a = h[0];
            ped.b = h[1];
            ok = rc == KEROSENE_OK && ped.valid();
            if (ok) klog(1, "spawn %d/%d: %s created %016llX:%016llX via kerosene", i + 1, n, name,
                         (unsigned long long)ped.a, (unsigned long long)ped.b);
            else klog(1, "spawn %d/%d: %s via kerosene failed rc=%d", i + 1, n, name, int(rc));
        } else {
            ncallv(N_REQUEST_MODEL, "REQUEST_MODEL", key, 0);
            bool loaded = false;
            bool apiLost = false;
            for (int w = 0; w < 6000; w += 50) {
                if (ncall<bool>(N_MODEL_LOADED, "HAS_MODEL_LOADED", key)) {
                    loaded = true;
                    break;
                }
                WAIT(50);
                // Same shutdown race: WAIT(50) can hand the fiber back after g_api was cleared.
                if (!g_api) {
                    apiLost = true;
                    break;
                }
            }
            if (apiLost) break;
            klog(1, "spawn %d/%d: model %s %s via vicehook", i + 1, n, name, loaded ? "loaded" : "didn't report loaded; creating anyway");
            const bool madePed = spawnPed(key, pos, heading(me), &ped);
            ncallv(N_MODEL_UNNEEDED, "SET_MODEL_AS_NO_LONGER_NEEDED", key);
            ok = madePed && ped.valid();
            if (ok) klog(1, "spawn %d/%d: %s created %016llX:%016llX via vicehook", i + 1, n, name,
                         (unsigned long long)ped.a, (unsigned long long)ped.b);
            else klog(1, "spawn %d/%d: %s via vicehook failed", i + 1, n, name);
            if (i + 1 < n) {
                WAIT(0);
                // The next iteration, if any, re-checks before using g_api; nothing below uses it here.
            }
        }
        if (!ok) continue;
        ncallv(N_SET_VISIBLE, "SET_ENTITY_VISIBLE", ped, 1);
        const uint32_t side = ncall<uint32_t>(N_REL_GROUP, "GET_PED_RELATIONSHIP_GROUP_HASH", ped);
        const uint32_t home = ncall<uint32_t>(N_REL_DEFAULT, "GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH", ped);
        if (side == joaat("COP") || home == joaat("COP")) {
            deleteGuardPed(ped);
            klog(1, "%s is a law model: refused", name);
            continue;
        }
        Guard g;
        g.ped = ped;
        g.name = fmt("%s %d", pr.label, int(g_guards.size()) + 1);
        g.bornAt = g_now;  // 0.1.23: fear diagnostics say how long after the hire a guard was seen afraid
        enlist(ped, true);
        // Items through Kerosene's ped_give_weapon (worker fiber here, inside this post_job): the chosen
        // loadout's missing items. For Melee and for a gun set the guard's own firearms are taken off first
        // (0.1.18: gun sets too, so the loadout is what it carries, not an addition to the model's default
        // guns): the combat AI picks the best weapon it holds, so a melee loses to a gun it also carries
        // (0.1.3), and Heavy plus a default Moreland 850 is not Heavy. A gun that cannot be removed yet at spawn
        // (no body object yet, weapons.cpp:241-245) is cleaned up in play by the re-arm job (armJob). None of
        // this may run on the tick. The gives and the removes wait, so re-check g_api after each of them.
        const int set = weaponSet();
        const bool gunSet = set >= 0 && set < kSetCount;
        int stripped = 0;
        if (canGiveItems() && (set == kWeaponMelee || gunSet)) stripped = removeFirearmsViaKerosene(ped);
        if (!g_api) break;  // shut down during the remove: stop without touching g_api again
        const int given = armItemsViaKerosene(ped);
        if (!g_api) break;  // shut down during the give: stop without touching g_api again
        const CarriedProbe left = probeCarried(ped);
        if (set == kWeaponMelee) {
            // What is still carried decides the log line: a gun that survived the spawn-time strip usually
            // has no body object yet, so the remove skipped it (weapons.cpp:241-245). Say so rather than
            // loop; the re-arm job takes it in play once it is held.
            if (stripped > 0 && left.guns.empty())
                klog(0, "spawn %d/%d: firearms removed %d (kept: %zu melee)", i + 1, n, stripped, left.melee.size());
            else if (stripped > 0)
                klog(0, "spawn %d/%d: firearms removed %d, %zu still carried (no body object yet?)",
                     i + 1, n, stripped, left.guns.size());
            else if (!left.guns.empty())
                klog(0, "spawn %d/%d: firearms none removed, %zu still carried (no body object yet?)",
                     i + 1, n, left.guns.size());
            else klog(0, "spawn %d/%d: firearms none found", i + 1, n);
            if (given > 0) klog(0, "spawn %d/%d: armed melee (%d items via kerosene)", i + 1, n, given);
            else if (left.melee.empty()) klog(1, "spawn %d/%d: NO WEAPON after item gives (set melee)", i + 1, n);
        } else if (gunSet) {
            // 0.1.18: say what the guard really carries now (0.1.17 logged "armed (collection)" even when no
            // set gun had landed); default guns still on it are named and left to armJob to clean up.
            vector<uint32_t> have, missing, extras;
            for (int k = 0; k < 3; ++k) {
                const uint32_t h = kSetWeapons[set][k];
                if (!h) continue;
                if (hasWeapon(ped, h)) have.push_back(h);
                else missing.push_back(h);
            }
            for (uint32_t h : left.guns)
                if (isForeignGun(set, h)) extras.push_back(h);
            const string extraTxt =
                extras.empty() ? string() : fmt("; still carries %s (cleaned up in play)", gunNames(extras).c_str());
            if (missing.empty())
                klog(0, "spawn %d/%d: armed %s: %s%s", i + 1, n, kSetLabels[set], gunNames(have).c_str(), extraTxt.c_str());
            else if (!have.empty())
                klog(1, "spawn %d/%d: %s partly armed: carries %s; missing %s%s", i + 1, n, kSetLabels[set],
                     gunNames(have).c_str(), gunNames(missing).c_str(), extraTxt.c_str());
            else
                klog(1, "spawn %d/%d: %s: no set gun landed (given %d); carries %s%s", i + 1, n, kSetLabels[set], given,
                     gunNames(left.guns).c_str(), extraTxt.c_str());
        } else {
            klog(0, "spawn %d/%d: own weapons: carries %s", i + 1, n, gunNames(left.guns).c_str());
        }
        if (veh.valid() && g_ride) seat(g, veh);
        g_guards.push_back(g);
        ++made;
        saveState();
    }
    g_pending = std::max(0, g_pending - n);
    if (made == 0) knote("No bodyguard could be spawned");
    else if (made == 1) knote("Bodyguard ready");
    else knote("%d bodyguards ready", made);
    klog(0, "spawn: %d hired, %d in the squad", made, int(g_guards.size()));
}

void spawnSquad(int n) {
    if (!g_api) return;
    const int room = kMax - int(g_guards.size()) - g_pending;
    if (room <= 0) {
        knote("Squad is full");
        return;
    }
    n = std::min(n, room);
    if (n <= 0) return;
    g_pending += n;
    if (g_api->post_job(g_ctx, "spawn", spawnJob, reinterpret_cast<void*>(intptr_t(n))) != KEROSENE_OK) {
        g_pending -= n;
        knote("Could not queue the spawn");
    }
}

void dismissAll() {
    if (g_stationed) exitStation("dismissed", g_now);
    for (Guard& g : g_guards)
        if (alive(g.ped)) deleteGuardPed(g.ped);
    g_guards.clear();
    g_foes.clear();
    g_memo.clear();
    saveState();
    knote("Bodyguards dismissed");
}

// 0.1.21: what one arm job serves. allGuards (manual: Arm Now, Rearm, loadout change, recruit, reclaim) =
// every live guard. Automatic (watchdog, pursuit) = only the guard handles the tick listed when it queued
// the job because their own repair backoff was due (repairDue). The handles are copies; the job looks each
// guard up again (guardOf) before touching it, so no Guard* lives across a WAIT. Owned by the job once
// queued (freed by ArmDone); armAllAsync frees it if the job cannot be queued.
struct ArmJobParam {
    bool allGuards = true;
    vector<Entity> peds;
    const char* why = "arm";
};

void armJob(void* user) {
    ArmJobParam* ap = static_cast<ArmJobParam*>(user);
    // Single-flight owner: armAllAsync set g_armInFlight before queueing this job; every exit clears it
    // here (RAII) and frees the job param, mirroring stripJob's in-flight clear. Only one arm job runs at
    // a time (single-flight via g_armInFlight).
    struct ArmDone {
        ArmJobParam* ap;
        ~ArmDone() {
            g_armInFlight = false;
            delete ap;
        }
    };
    ArmDone done{ap};
    const char* const why = ap && ap->why ? ap->why : "arm";  // 0.1.19: trigger of this job, for the logs
    vector<Entity> handles;
    if (!ap || ap->allGuards) {
        for (const Guard& g : g_guards)
            if (alive(g.ped) && !g.standDown) handles.push_back(g.ped);
    } else {
        handles = ap->peds;  // 0.1.21: copies taken when the automatic job was queued (only guards due)
    }
    for (const Entity& e : handles) {
        if (!g_api) break;
        if (!isPed(e) || !alive(e) || guardStandDown(e)) continue;
        const int set = weaponSet();
        int given = 0, stripped = 0;
        if (set == kWeaponMelee) {
            // Melee: re-give every missing item (armItemsViaKerosene equips the first held one), then re-equip.
            given = armItemsViaKerosene(e);
            if (!g_api || !alive(e) || guardStandDown(e)) continue;
            armNow(e);
        } else if (set == kWeaponNone) {
            // Own Weapons: keep what it carries; only when it has nothing to fight with, give the default
            // set's items so it is not left empty-handed.
            if (!hasWeaponForFight(e)) {
                given = armItemsViaKerosene(e, kDefaultWeaponSet);
                if (!g_api || !alive(e) || guardStandDown(e)) continue;
            }
            armNow(e);
        } else if (set >= 0 && set < kSetCount) {
            // Gun set (0.1.18): top up the missing guns of the set through the item give; if the guard still
            // carries a gun that is not its set's (a default gun the spawn-time strip could not take off),
            // take the firearms off and give the set again. A loadout is what it carries, not an addition.
            // 0.1.19: a gun that survives the strip is remembered as stuck (never stripped for again), and
            // the strip only runs while an unknown foreign gun is still there.
            if (canGiveItems()) {
                if (hasForeignGun(e, set)) {
                    const CarriedProbe before = probeCarried(e);
                    vector<uint32_t> foreignBefore;
                    for (uint32_t h : before.guns)
                        if (isForeignGun(set, h) && !foreignIsStuck(e, h)) foreignBefore.push_back(h);
                    stripped = removeFirearmsViaKerosene(e);
                    noteAction(e, "remove firearms");
                    if (!g_api || !alive(e) || guardStandDown(e)) continue;
                    for (uint32_t h : foreignBefore)
                        if (hasWeapon(e, h)) noteStuckForeign(e, h, weaponLabel(h));
                }
                given = armItemsViaKerosene(e);
                if (!g_api || !alive(e) || guardStandDown(e)) continue;
            }
            armNow(e);
        }
        if (!g_api || !alive(e) || guardStandDown(e)) continue;  // dead/down mid-job: no log
        Guard* g = guardOf(e);
        if (!g) continue;
        // 0.1.18: report what it carries now from the tables; repair lines only when something changed or the
        // set is still not right (the "still ..." lines at most once per 10 s per guard).
        const uint32_t heldNow = heldWeapon(e);
        if (set == kWeaponMelee) {
            const int meleeNow = meleeHeld(e);
            if (meleeNow > 0 || given > 0)
                klog(0, "re-armed %s: melee, %d item(s) given, now holding %08X", g->name.c_str(), given, unsigned(heldNow));
            else if (g_now - g->rearmFailLogAt >= 10.0) {
                g->rearmFailLogAt = g_now;
                klog(1, "still unarmed after re-arm: %s (held %08X, meleeHeld %d)", g->name.c_str(), unsigned(heldNow), meleeNow);
            }
        } else if (set == kWeaponNone) {
            if (hasWeaponForFight(e) || given > 0)
                klog(0, "re-armed %s (own weapons, %d item(s) given, now holding %08X)", g->name.c_str(), given, unsigned(heldNow));
            else if (g_now - g->rearmFailLogAt >= 10.0) {
                g->rearmFailLogAt = g_now;
                klog(1, "still unarmed after re-arm: %s (held %08X, meleeHeld %d)", g->name.c_str(), unsigned(heldNow), meleeHeld(e));
            }
        } else if (set >= 0 && set < kSetCount) {
            const CarriedProbe now = probeCarried(e);
            const bool complete = setComplete(e, set);
            const bool foreign = hasForeignGun(e, set);
            // 0.1.19: logs name the trigger (why) and, when a guard is repaired again, how long its last
            // clean loadout lasted: a short time means the gun is lost in use.
            if (complete && !foreign) g->goodAt = g_now;
            if ((given > 0 || stripped > 0) && complete && !foreign)
                klog(0, "re-armed %s %s: %s (%d given, %d removed, %s)", g->name.c_str(), kSetLabels[set],
                     gunNames(now.guns).c_str(), given, stripped, why);
            else if (g_now - g->rearmFailLogAt >= 10.0 && (!complete || foreign)) {
                g->rearmFailLogAt = g_now;
                if (!complete)
                    klog(1, "set %s still incomplete for %s after re-arm: carries %s (given %d, %s, auto try %d, last clean %s)",
                         kSetLabels[set], g->name.c_str(), gunNames(now.guns).c_str(), given, why, g->repairTries,
                         g->goodAt > -1e8 ? fmt("%.1f s ago", g_now - g->goodAt).c_str() : "never");
                else
                    klog(1, "set %s: %s still carries %s (not removed, %s)", kSetLabels[set], g->name.c_str(),
                         gunNames(now.guns).c_str(), why);
            }
        }
    }
}

// 0.1.21: allGuards (default) serves every live guard: manual actions (Arm Now, Rearm), a loadout change,
// recruit and reclaim. allGuards = false with `only` is an automatic repair (watchdog, pursuit): it serves
// only the guard handles listed, the ones whose own backoff was due when it was queued. Handles are
// copied into the job param here, on the tick fiber; the param itself is handed to armJob (or freed here
// when the job cannot be queued). Returns true when the job was queued.
bool armAllAsync(const char* why, bool allGuards, const vector<Entity>* only) {
    if (!g_api) return false;
    if (g_armInFlight || g_now < g_armNextAt) return false;  // one job at a time; quiet while backing off
    if (!allGuards && (!only || only->empty())) return false;
    const char* const w = why ? why : "arm";  // string literal: stays valid for the job's lifetime
    ArmJobParam* ap = new ArmJobParam();
    ap->allGuards = allGuards || !only;
    ap->why = w;
    if (!ap->allGuards) ap->peds = *only;
    g_armInFlight = true;
    snprintf(g_armWhy, sizeof g_armWhy, "%s", w);
    if (g_api->post_job(g_ctx, g_armWhy, armJob, ap) != KEROSENE_OK) {
        delete ap;
        g_armInFlight = false;
        g_armNextAt = g_now + 2.0;
        if (g_now - g_armFailLogAt >= 10.0) {
            g_armFailLogAt = g_now;
            klog(1, "arm job could not be queued");
        }
        return false;
    }
    return true;
}

void dumpState() {
    const uint64_t check = modelKey("player_story000_00");
    klog(0, "Bodyguards+ state: %d guards (%d alive), %d foes, %d pursuing, %d pending, kill %d, off natives %d",
         int(g_guards.size()), aliveCount(), int(g_foes.size()), pursuingCount(), g_pending, gd::g_kill ? 1 : 0,
         gd::g_offCount);
    if (check != 0x6B13B6B43F959856ull) klog(2, "modelKey self-check FAILED: 0x%016llX", (unsigned long long)check);
    for (const Guard& g : g_guards) {
        if (!alive(g.ped)) {
            klog(0, "  %s: down", g.name.c_str());
            continue;
        }
        const Vector3 at = coords(g.ped);
        klog(0, "  %s: hp %d at %.1f,%.1f,%.1f %s%s", g.name.c_str(), health(g.ped), at.x, at.y, at.z,
             g.pursueActive ? "pursuing " : "", g.pursueActive ? (g.pursueKind == kKindGang ? "gang" : "hostile") : "");
    }
    for (const Foe& f : g_foes)
        if (alive(f.ped)) klog(0, "  foe 0x%016llX%s", (unsigned long long)f.ped.a, f.direct ? " (direct)" : "");
    klog(0, "  targeting: hostile %d, gang %d, esp %d, climb %d, station %d", g_hostilePursue ? 1 : 0,
         g_gangPursue ? 1 : 0, g_espAssault ? 1 : 0, g_climb, g_station);
}

// ---------------------------------------------------------------------------------------------------------------
// menus (Kerosene addon API, ABI 1.1)
// ---------------------------------------------------------------------------------------------------------------

KeroMenu g_root = 0, g_status = 0, g_hire = 0, g_orders = 0, g_behaviour = 0, g_targets = 0, g_stationPage = 0,
         g_climbPage = 0, g_guardsPage = 0, g_diag = 0;
bool g_built = false;

void guardText(void* user, char* out, uint32_t cap) {
    const int i = int(reinterpret_cast<intptr_t>(user));
    if (i < 0 || i >= int(g_guards.size())) {
        snprintf(out, cap, "-");
        return;
    }
    const Guard& g = g_guards[i];
    if (g.deadAt != 0 || !alive(g.ped)) {
        snprintf(out, cap, "Down");
        return;
    }
    snprintf(out, cap, "HP %d  %.0f m", health(g.ped), dist(coords(g.ped), coords(playerPed())));
}
void statusOrders(void*, char* out, uint32_t cap) {
    const char* s = g_hold ? "Holding position" : g_stationed ? "Waiting outside" : g_inside ? "You are inside" : "Following you";
    snprintf(out, cap, "%s", s);
}
void statusGuards(void*, char* out, uint32_t cap) { snprintf(out, cap, "%d / %d", aliveCount(), kMax); }
void statusWeapons(void*, char* out, uint32_t cap) {
    const int set = weaponSet();
    const char* s = set == kWeaponNone ? "Own weapons" : set == kWeaponMelee ? "Melee" : kSetLabels[set];
    snprintf(out, cap, "%s", s);
}
void targetsInfo(void*, char* out, uint32_t cap) {
    int count = 0;
    vector<Entity> peds;
    nearbyPeds(g_gangRadius, 32, peds);
    for (const Entity& p : peds)
        if (hostileToUs(p)) ++count;
    const int pursuing = pursuingCount();
    // 0.1.12: when hostiles are near but nobody is pursuing, say why (first matching reason wins).
    const char* why = "";
    char cool[48] = {0};
    if (count > 0 && pursuing == 0) {
        int cooling = 0;
        for (const Memo& m : g_memo)
            if (g_now < m.until) ++cooling;  // same active-memo test as coolingMemo()
        if (g_playerStealth) why = " (paused: mirroring stealth)";
        else if (g_hold) why = " (holding position)";
        else if (g_stationed) why = " (stationed inside)";
        else if (cooling > 0) {
            snprintf(cool, sizeof cool, " (%d cooling down)", cooling);
            why = cool;
        } else why = " (no guards free to pursue)";
    }
    snprintf(out, cap, "%d hostile nearby, %d pursuing%s", count, pursuing, why);
}
void stationInfo(void*, char* out, uint32_t cap) {
    snprintf(out, cap, "%s", g_station == 2 ? "Patrol" : g_station == 1 ? "Wait outside" : "Off");
}
void climbInfo(void*, char* out, uint32_t cap) { snprintf(out, cap, "%s", g_climb ? "On" : "Off"); }
void diagInfo(void*, char* out, uint32_t cap) {
    snprintf(out, cap, "%d off, kill %s", gd::g_offCount, gd::g_kill ? "on" : "off");
}

int weaponListIndex() {
    if (g_weapon == kWeaponNone) return 5;
    if (g_weapon == kWeaponMelee) return 4;
    return g_weapon < 0 || g_weapon >= kSetCount ? 0 : g_weapon;
}

void onWeaponList(void*, int32_t v) {
    if (v < 0 || v > 5) return;
    g_weapon = v < 4 ? v : v == 4 ? kWeaponMelee : kWeaponNone;
    resetAutoRepairAll(true);  // 0.1.19: new loadout gets fresh automatic tries and strip attempts
    armAllAsync("weapons");
    saveSettings();
}

void buildMenus() {
    if (g_built) return;
    const char* const kWeaponOptions[] = {"Basic", "Gunslinger", "Heavy", "Stealth", "Melee", "Own Weapons"};
    const char* const kGangOptions[] = {"All gang", "Threatening only", "By gang label"};
    const char* const kStationOptions[] = {"Off", "Wait outside", "Patrol"};
    const char* const kYesNo[] = {"Off", "On"};
    const char* presetLabels[kPresetCount];
    for (int i = 0; i < kPresetCount; ++i) presetLabels[i] = kPresets[i].label;

    g_root = g_api->menu_create(g_ctx, "Bodyguards+");
    g_status = g_api->menu_create(g_ctx, "Bodyguards+ - Status");
    g_hire = g_api->menu_create(g_ctx, "Bodyguards+ - Hire");
    g_orders = g_api->menu_create(g_ctx, "Bodyguards+ - Orders");
    g_behaviour = g_api->menu_create(g_ctx, "Bodyguards+ - Behaviour");
    g_targets = g_api->menu_create(g_ctx, "Bodyguards+ - Targets & Pursuit");
    g_stationPage = g_api->menu_create(g_ctx, "Bodyguards+ - When You Go Inside");
    g_climbPage = g_api->menu_create(g_ctx, "Bodyguards+ - Climb & Vault");
    g_guardsPage = g_api->menu_create(g_ctx, "Bodyguards+ - Your Guards");
    g_diag = g_api->menu_create(g_ctx, "Bodyguards+ - Diagnostics");

    // root: quick actions first
    g_api->add_action(g_ctx, g_root, "Spawn Squad", "Spawn a full squad with the Hire settings.", [](void*) { spawnSquad(g_count); }, nullptr);
    g_api->add_int(g_ctx, g_root, "Squad Size", "How many guards Spawn Squad hires at once.", g_count, 1, kMax, 1, "%d",
                   [](void*, int32_t v) { g_count = std::max(1, std::min(int(v), kMax)); saveSettings(); }, nullptr);
    g_api->add_list(g_ctx, g_root, "Weapons", "What new guards carry.", kWeaponOptions, 6, weaponListIndex(), onWeaponList, nullptr);
    g_api->add_action(g_ctx, g_root, "Attack Aimed Target", "Send every guard at the ped you are aiming at.", [](void*) {
        const Entity t = recentAimed(20.0);
        if (!t.valid() || !alive(t) || isGuard(t)) {
            knote("No live aimed ped");
            return;
        }
        markFoe(t, g_now, true, true, true);
        for (Guard& g : g_guards)
            if (alive(g.ped) && !g.standDown) fight(g, t, g_now, true, false);
        knote("Guards attack the aimed ped");
    }, nullptr);
    g_api->add_action(g_ctx, g_root, "Follow Me", "Guards drop their orders and follow you again.", [](void*) {
        if (g_stationed) exitStation("follow", g_now);
        g_hold = false;
        g_foes.clear();
        for (size_t i = 0; i < g_guards.size(); ++i) {
            Guard& g = g_guards[i];
            if (!alive(g.ped) || g.standDown) continue;  // standing down: no tasking (menu orders too)
            g.target = Entity{};
            g.pursueActive = false;
            endDirect(g);  // 0.1.21
            clearTasks(g.ped, false);
            taskFollow(g.ped, playerPed(), slotOffset(int(i)), 2.f);
            g.taskedAt = g_now;
        }
        regroup();
        knote("Guards follow you");
    }, nullptr);
    g_api->add_action(g_ctx, g_root, "Hold Position", "Guards stay where they are and stop following.", [](void*) {
        if (g_stationed) exitStation("hold", g_now);
        g_hold = true;
        for (Guard& g : g_guards) {
            if (!alive(g.ped) || g.standDown) continue;  // standing down: no tasking (menu orders too)
            ncallv(N_LEAVE_GROUP, "REMOVE_PED_FROM_GROUP", g.ped);
            clearTasks(g.ped, false);
            taskStand(g.ped);
        }
        knote("Guards hold position");
    }, nullptr);
    g_api->add_action(g_ctx, g_root, "Bring Guards to Me", "Teleport every guard on foot to your formation.", [](void*) {
        if (g_stationed) exitStation("bring", g_now);
        for (size_t i = 0; i < g_guards.size(); ++i) {
            Guard& g = g_guards[i];
            if (!alive(g.ped) || g.standDown) continue;  // standing down: no tasking (menu orders too)
            if (ncall<bool>(N_IN_ANY_VEH, "IS_PED_IN_ANY_VEHICLE", g.ped, 0, 0, 0)) continue;
            ncallv(N_SET_COORDS, "SET_ENTITY_COORDS", g.ped, slotPos(playerPed(), int(i)), 0, 0, 0, 0, 0.f);
            ncallv(N_SET_HEADING, "SET_ENTITY_HEADING", g.ped, heading(playerPed()));
        }
        knote("Guards brought to you");
    }, nullptr);
    g_api->add_action(g_ctx, g_root, "Dismiss All", "Delete every guard and clear the saved squad.", [](void*) { dismissAll(); }, nullptr);

    g_api->add_link(g_ctx, g_root, "Status", "How the squad is doing right now.", g_status);
    g_api->add_link(g_ctx, g_root, "Hire", "Spawn or recruit guards and choose what they carry.", g_hire);
    g_api->add_link(g_ctx, g_root, "Orders", "Attack, follow, hold, come back or dismiss.", g_orders);
    g_api->add_link(g_ctx, g_root, "Behaviour", "Defend, back up your shots, ride along, keep up, spacing.", g_behaviour);
    g_api->add_link(g_ctx, g_root, "Targets & Pursuit", "Auto-attack, pursuit, gang targets and radius.", g_targets);
    g_api->add_link(g_ctx, g_root, "When You Go Inside", "Wait or patrol outside while you are inside (experimental).", g_stationPage);
    g_api->add_link(g_ctx, g_root, "Climb & Vault", "Stuck guards climb, vault and drop (experimental).", g_climbPage);
    g_api->add_link(g_ctx, g_root, "Your Guards", "Every guard's health and distance.", g_guardsPage);
    g_api->add_link(g_ctx, g_root, "Diagnostics", "State dump, arm, rearm and the native kill switch.", g_diag);

    g_api->add_info(g_ctx, g_status, "Orders", "What the squad is doing.", statusOrders, nullptr);
    g_api->add_info(g_ctx, g_status, "Guards", "Alive guards in the squad.", statusGuards, nullptr);
    g_api->add_info(g_ctx, g_status, "Weapons", "The loadout new guards get.", statusWeapons, nullptr);

    g_api->add_list(g_ctx, g_hire, "Guard Type", "Which models Spawn Squad hires.", presetLabels, uint32_t(kPresetCount),
                    g_preset, [](void*, int32_t v) { g_preset = std::max(0, std::min(int(v), kPresetCount - 1)); saveSettings(); }, nullptr);
    g_api->add_list(g_ctx, g_hire, "Weapons", "What new guards carry.", kWeaponOptions, 6, weaponListIndex(), onWeaponList, nullptr);
    g_api->add_list(g_ctx, g_hire, "Toughness", "How much health a guard gets.", kHealthNames, 4, g_health,
                    [](void*, int32_t v) { g_health = std::max(0, std::min(int(v), 3)); applyHealth(); saveSettings(); }, nullptr);
    g_api->add_int(g_ctx, g_hire, "Squad Size", "How many guards Spawn Squad hires at once.", g_count, 1, kMax, 1, "%d",
                   [](void*, int32_t v) { g_count = std::max(1, std::min(int(v), kMax)); saveSettings(); }, nullptr);
    g_api->add_action(g_ctx, g_hire, "Spawn Squad", "Spawn a full squad.", [](void*) { spawnSquad(g_count); }, nullptr);
    g_api->add_action(g_ctx, g_hire, "Spawn One Bodyguard", "Spawn a single guard.", [](void*) { spawnSquad(1); }, nullptr);
    g_api->add_action(g_ctx, g_hire, "Recruit Aimed Ped", "Make the ped you are aiming at join your squad.", [](void*) {
        const Entity t = recentAimed(20.0);
        if (!t.valid() || !alive(t)) {
            knote("No live aimed ped");
            return;
        }
        if (isGuard(t) || same(t, playerPed()) || ncall<bool>(N_IS_PLAYER, "IS_PED_A_PLAYER", t)) {
            knote("That ped can't be recruited");
            return;
        }
        if (int(g_guards.size()) >= kMax) {
            knote("Squad is full");
            return;
        }
        clearTasks(t, true);
        Guard g;
        g.ped = t;
        g.name = fmt("Recruit %d", int(g_guards.size()) + 1);
        enlist(t, true);
        g_guards.push_back(g);
        for (size_t i = 0; i < g_foes.size();) {
            if (same(g_foes[i].ped, t)) g_foes.erase(g_foes.begin() + std::ptrdiff_t(i));
            else ++i;
        }
        armAllAsync("recruit");
        saveState();
        knote("That ped works for you now");
    }, nullptr);

    g_api->add_action(g_ctx, g_orders, "Attack Aimed Target", "Send every guard at the aimed ped.", [](void*) {
        const Entity t = recentAimed(20.0);
        if (!t.valid() || !alive(t) || isGuard(t)) {
            knote("No live aimed ped");
            return;
        }
        markFoe(t, g_now, true, true, true);
        for (Guard& g : g_guards)
            if (alive(g.ped) && !g.standDown) fight(g, t, g_now, true, false);
    }, nullptr);
    g_api->add_action(g_ctx, g_orders, "Follow Me", "Drop their orders and follow you.", [](void*) {
        if (g_stationed) exitStation("follow", g_now);
        g_hold = false;
        for (size_t i = 0; i < g_guards.size(); ++i) {
            Guard& g = g_guards[i];
            if (!alive(g.ped) || g.standDown) continue;  // standing down: no tasking (menu orders too)
            g.target = Entity{};
            endDirect(g);  // 0.1.21
            clearTasks(g.ped, false);
            taskFollow(g.ped, playerPed(), slotOffset(int(i)), 2.f);
            g.taskedAt = g_now;
        }
    }, nullptr);
    g_api->add_action(g_ctx, g_orders, "Hold Position", "Guards stay and stop following.", [](void*) {
        if (g_stationed) exitStation("hold", g_now);
        g_hold = true;
        for (Guard& g : g_guards) {
            if (!alive(g.ped) || g.standDown) continue;  // standing down: no tasking (menu orders too)
            ncallv(N_LEAVE_GROUP, "REMOVE_PED_FROM_GROUP", g.ped);
            clearTasks(g.ped, false);
            taskStand(g.ped);
        }
    }, nullptr);
    g_api->add_action(g_ctx, g_orders, "Bring Guards to Me", "Teleport guards on foot to your formation.", [](void*) {
        if (g_stationed) exitStation("bring", g_now);
        for (size_t i = 0; i < g_guards.size(); ++i) {
            Guard& g = g_guards[i];
            if (!alive(g.ped) || g.standDown || ncall<bool>(N_IN_ANY_VEH, "IS_PED_IN_ANY_VEHICLE", g.ped, 0, 0, 0)) continue;
            ncallv(N_SET_COORDS, "SET_ENTITY_COORDS", g.ped, slotPos(playerPed(), int(i)), 0, 0, 0, 0, 0.f);
        }
    }, nullptr);
    g_api->add_action(g_ctx, g_orders, "Dismiss All", "Delete every guard.", [](void*) { dismissAll(); }, nullptr);

    g_api->add_toggle(g_ctx, g_behaviour, "Defend You", "Attack anyone fighting or shooting you.", g_defend ? 1 : 0,
                      [](void*, int32_t v) { g_defend = v != 0; saveSettings(); }, nullptr);
    g_api->add_toggle(g_ctx, g_behaviour, "Back Up Your Shots", "Treat the ped you shoot at as a foe.", g_assist ? 1 : 0,
                      [](void*, int32_t v) { g_assist = v != 0; saveSettings(); }, nullptr);
    g_api->add_toggle(g_ctx, g_behaviour, "Ride With You", "Guards take free seats in your vehicle.", g_ride ? 1 : 0,
                      [](void*, int32_t v) { g_ride = v != 0; saveSettings(); }, nullptr);
    g_api->add_toggle(g_ctx, g_behaviour, "Keep Up", "Move a guard back to you after a teleport.", g_keep ? 1 : 0,
                      [](void*, int32_t v) { g_keep = v != 0; saveSettings(); }, nullptr);
    g_api->add_toggle(g_ctx, g_behaviour, "Mirror My Stealth",
                      "While you sneak: following guards walk instead of running, move slower, stay out of action mode and start no fights or pursuits on their own (they still defend against real attackers). Crouching itself cannot be forced. Default off.",
                      g_stealthMirror ? 1 : 0,
                      [](void*, int32_t v) { g_stealthMirror = v != 0; saveSettings(); }, nullptr);
    g_api->add_list(g_ctx, g_behaviour, "Formation Spacing",
                    "How wide the formation is (follow slots and spawn positions). Extra Wide spreads guards up to ~14 m to the sides.",
                    kSpacingNames, kSpacingCount, g_spacing,
                    [](void*, int32_t v) { g_spacing = std::max(0, std::min(int(v), kSpacingCount - 1)); saveSettings(); }, nullptr);

    g_api->add_toggle(g_ctx, g_targets, "Auto-attack Hostiles", "Add peds hostile to you to the foe list automatically.",
                      g_espAssault ? 1 : 0, [](void*, int32_t v) { g_espAssault = v != 0; saveSettings(); }, nullptr);
    g_api->add_toggle(g_ctx, g_targets, "Pursue Hostiles", "Chase peds fighting you or your guards.", g_hostilePursue ? 1 : 0,
                      [](void*, int32_t v) { g_hostilePursue = v != 0; saveSettings(); }, nullptr);
    g_api->add_toggle(g_ctx, g_targets, "Pursue Gang Peds", "Chase peds whose group hates you (see README).", g_gangPursue ? 1 : 0,
                      [](void*, int32_t v) { g_gangPursue = v != 0; saveSettings(); }, nullptr);
    g_api->add_list(g_ctx, g_targets, "Gang Targets", "All hated peds, only ones already threatening, or by Kerosene's gang label regardless of relation.", kGangOptions, 3,
                    g_gangTargets, [](void*, int32_t v) { g_gangTargets = std::max(0, std::min(int(v), 2)); saveSettings(); }, nullptr);
    g_api->add_int(g_ctx, g_targets, "Point Guards", "How many guards may chase at once.", g_gangPoint, 1, kMax, 1, "%d",
                   [](void*, int32_t v) { g_gangPoint = std::max(1, std::min(int(v), kMax)); saveSettings(); }, nullptr);
    g_api->add_int(g_ctx, g_targets, "Pursuit Radius", "How far a target may be to start or continue a pursuit.", int(g_gangRadius), 25, 500, 5,
                   "%d m", [](void*, int32_t v) { g_gangRadius = std::max(25.f, std::min(float(v), 500.f)); saveSettings(); }, nullptr);
    g_api->add_info(g_ctx, g_targets, "Pursuit",
                    "Pursuit status; hostile nearby counts peds in combat with you or your guards, not gang targets.",
                    targetsInfo, nullptr);

    g_api->add_list(g_ctx, g_stationPage, "Mode", "What guards do while you are inside.", kStationOptions, 3, g_station,
                    [](void*, int32_t v) { g_station = std::max(0, std::min(int(v), 2)); saveSettings(); }, nullptr);
    g_api->add_int(g_ctx, g_stationPage, "Guards Who Patrol", "How many walk the loop; the rest wait at the door.", g_stationPatrol, 0, kMax, 1, "%d",
                   [](void*, int32_t v) { g_stationPatrol = std::max(0, std::min(int(v), kMax)); saveSettings(); }, nullptr);
    g_api->add_int(g_ctx, g_stationPage, "Patrol Radius", "How far patrolling guards walk from the entrance.", int(g_stationRadius), 2, 15, 1, "%d m",
                   [](void*, int32_t v) { g_stationRadius = std::max(2.f, std::min(float(v), 15.f)); saveSettings(); }, nullptr);
    g_api->add_int(g_ctx, g_stationPage, "Defend Radius", "A stationed guard only fights foes this close to its post.", int(g_stationLeash), 10, 60, 5, "%d m",
                   [](void*, int32_t v) { g_stationLeash = std::max(10.f, std::min(float(v), 60.f)); saveSettings(); }, nullptr);
    g_api->add_info(g_ctx, g_stationPage, "Mode", "Current station mode.", stationInfo, nullptr);

    g_api->add_list(g_ctx, g_climbPage, "Enabled", "Let stuck guards climb and vault. Natives are unverified; every call is guarded.",
                    kYesNo, 2, g_climb, [](void*, int32_t v) { g_climb = v != 0 ? 1 : 0; applyClimbAll(); saveSettings(); }, nullptr);
    g_api->add_int(g_ctx, g_climbPage, "Drop From Ledges", "How far a stuck guard may deliberately drop; 0 never.", g_drop, 0, 3, 1, "%d m",
                   [](void*, int32_t v) { g_drop = std::max(0, std::min(int(v), 3)); saveSettings(); }, nullptr);
    g_api->add_toggle(g_ctx, g_climbPage, "Avoid Water", "Refuse a climb or drop when water is involved.", g_avoidWater ? 1 : 0,
                      [](void*, int32_t v) { g_avoidWater = v != 0 ? 1 : 0; saveSettings(); }, nullptr);
    g_api->add_int(g_ctx, g_climbPage, "Climb Give Up", "How long a stuck guard keeps trying.", g_climbGiveup, 2, 10, 1, "%d s",
                   [](void*, int32_t v) { g_climbGiveup = std::max(2, std::min(int(v), 10)); saveSettings(); }, nullptr);
    g_api->add_info(g_ctx, g_climbPage, "Enabled", "Current climb setting.", climbInfo, nullptr);

    for (int i = 0; i < kMax; ++i) {
        static char labels[kMax][16];
        snprintf(labels[i], sizeof labels[i], "Guard %d", i + 1);
        g_api->add_info(g_ctx, g_guardsPage, labels[i], "Health and distance.", guardText,
                        reinterpret_cast<void*>(intptr_t(i)));
    }

    g_api->add_info(g_ctx, g_diag, "Status", "Native faults and the kill switch.", diagInfo, nullptr);
    g_api->add_action(g_ctx, g_diag, "Dump State", "Log the squad, foes and settings.", [](void*) { dumpState(); }, nullptr);
    g_api->add_action(g_ctx, g_diag, "Arm Now", "Give every guard the selected weapons.", [](void*) { resetAutoRepairAll(false); armAllAsync("arm"); }, nullptr);
    g_api->add_action(g_ctx, g_diag, "Rearm", "Re-give every guard the selected weapons, including missing items (also restarts automatic repairs).", [](void*) { resetAutoRepairAll(true); armAllAsync("rearm"); }, nullptr);
    g_api->add_toggle(g_ctx, g_diag, "Native Kill Switch", "Stop every native call from this addon.", gd::g_kill ? 1 : 0,
                      [](void*, int32_t v) { killSwitch(v != 0); }, nullptr);
    g_api->add_action(g_ctx, g_diag, "Clear Native Faults", "Forget natives marked off and try them again.", [](void*) { resetFaults(); }, nullptr);

    g_built = true;
}

// ---------------------------------------------------------------------------------------------------------------
// tick and exports
// ---------------------------------------------------------------------------------------------------------------

void onTick(void*, double dt) {
    if (!g_api) return;
    if (dt > 0.0) g_now += dt > 1.0 ? 1.0 : dt;
    if (!g_loaded) {
        if (!playerPed().valid()) return;
        loadState();
        g_loaded = true;
    }
    if (g_now < g_nextThink) return;
    g_nextThink = g_now + 0.25;
    think(g_now);
}

}  // namespace

extern "C" KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    if (!out) return KEROSENE_BAD_ARG;
    out->size = sizeof(KeroseneAddonInfoV1);
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    out->abi_minor = kRequiredAbiMinor;
    out->flags = 0;
    snprintf(out->id, sizeof out->id, "io.github.atatotata.bodyguardsplus");
    snprintf(out->name, sizeof out->name, "Bodyguards+");
    snprintf(out->version, sizeof out->version, "%s", kVersion);
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    // old fork host (ABI 1.5 to 1.20): its World API sits at other offsets, so every fork call would be the wrong one
    if (api && api->abi_minor >= 5u && api->abi_minor <= 20u) return KEROSENE_UNSUPPORTED_ABI;
    if (!api) return KEROSENE_BAD_ARG;
    // Require only the stock ABI 1.2 prefix this addon calls unconditionally (register_tick, post_job,
    // the menu builders, notify, log, get_data_dir, spawn_ped, delete_spawned): the vendored header is the
    // World-API fork's ABI 1.21 superset of stock Kerosene 0.14.5-alpha (ABI 1.3), and a full-size check
    // would refuse stock hosts whose table ends at stock 1.3 (or at 1.2 on 0.13.1). The stock prefix is
    // byte-identical in the fork header, so these offsets hold on both hosts. Every fork-only field is
    // behind KEROSENE_API_HAS at its use site. The addon does not read the fork's minor from the header.
    if (api->abi_major != KEROSENE_ADDON_ABI_MAJOR || !KEROSENE_API_HAS(api, register_tick) ||
        !KEROSENE_API_HAS(api, post_job) || !KEROSENE_API_HAS(api, menu_create) ||
        !KEROSENE_API_HAS(api, add_action) || !KEROSENE_API_HAS(api, add_toggle) ||
        !KEROSENE_API_HAS(api, add_int) || !KEROSENE_API_HAS(api, add_list) ||
        !KEROSENE_API_HAS(api, add_link) || !KEROSENE_API_HAS(api, add_info) ||
        !KEROSENE_API_HAS(api, notify) || !KEROSENE_API_HAS(api, log) ||
        !KEROSENE_API_HAS(api, get_data_dir))
        return KEROSENE_UNSUPPORTED_ABI;
    g_api = api;
    g_ctx = api->context;
    char dir[512] = {0};
    if (api->get_data_dir(g_ctx, dir, sizeof dir) == KEROSENE_OK) g_dir = dir;
    if (!g_dir.empty() && g_dir.back() != '\\' && g_dir.back() != '/') g_dir += '\\';
    loadSettings();
    buildMenus();
    api->register_tick(g_ctx, onTick, nullptr);
    klog(0, "Bodyguards+ %s ready (Kerosene %s, ABI %u.%u, game %u)", kVersion,
         api->kerosene_version ? api->kerosene_version : "?", api->abi_major, api->abi_minor, api->game_build);
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown(void) {
    g_api = nullptr;
    g_ctx = nullptr;
}



