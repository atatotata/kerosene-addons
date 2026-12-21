// SPDX-License-Identifier: GPL-3.0-or-later
#define NOMINMAX
#include "lootcore.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "util.h"

namespace lootcore {
namespace {

// The object pool and archetype layout used by Kerosene 0.11.0-alpha on game build 1.0.2.1.
constexpr uint64_t kPoolRva = 0x0ABBE7C0ull + 4 * 8;
constexpr uint64_t kWeaponVtRva = 0x06505580ull;
constexpr uint64_t kEntityFromHandleRva = 0x050AB0D0ull;
constexpr uint32_t kGameBuild = 1794606036u;  // getGameVersion() of 1.0.2.1

constexpr uint32_t kSlots = 40000;
constexpr uint32_t kBlock = 64;
constexpr uint32_t kMemoCap = 27500;
constexpr int kMostLoot = 40;
constexpr int kMostObjects = 160;
constexpr float kLogRadius = 200.f;
constexpr int kLogCount = 30;

constexpr uint64_t kOrange = 0xff7406;
constexpr uint64_t kWhite = 0xffffff;
constexpr uint64_t kGrey = 0xb0b0b0;

const uint64_t kCatColours[CAT_COUNT] = {kOrange, 0xf5b93f, 0x62d26f, 0xe05bd8, 0x4fd6e0, 0xd8b04a, kWhite};
const char* const kCatNames[CAT_COUNT] = {"Weapon", "Ammo", "Cash", "Drugs", "Pickup", "Container", "Other"};

constexpr float kCarriedXySq = 1.2f * 1.2f;
constexpr float kCarriedZ = 1.2f;
constexpr float kMovedSq = 0.5f * 0.5f;
constexpr size_t kSeenCap = 256;

// ---- guarded reads -----------------------------------------------------------------------------
struct RegionInfo {
    uint64_t end = 0;
    bool ok = false;
};

std::map<uint64_t, RegionInfo> g_regions;

bool readable(uint64_t p, size_t n) {
    if (p < 0x10000 || !n || p + n < p) return false;
    const uint64_t end = p + n;
    uint64_t q = p;
    while (q < end) {
        auto it = g_regions.upper_bound(q);
        if (!g_regions.empty() && it != g_regions.begin()) --it;
        if (it != g_regions.end() && it->first <= q && q < it->second.end) {
            if (!it->second.ok) return false;
            q = it->second.end;
            continue;
        }
        MEMORY_BASIC_INFORMATION mi = {};
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || !mi.RegionSize) return false;
        const uint64_t regionBase = uint64_t(mi.BaseAddress);
        const uint64_t next = regionBase + mi.RegionSize;
        if (next <= q) return false;
        const bool ok = mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
                        (mi.Protect & 0xEE) != 0;
        if (g_regions.size() >= 256) g_regions.erase(g_regions.begin());
        g_regions[regionBase] = RegionInfo{next, ok};
        if (!ok) return false;
        q = next;
    }
    return true;
}

bool copy(uint64_t p, void* out, size_t n) {
    __try {
        memcpy(out, reinterpret_cast<const void*>(p), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool peek(uint64_t p, void* out, size_t n) {
    if (!readable(p, n)) return false;
    return copy(p, out, n);
}

template <typename T>
bool peek(uint64_t p, T* out) {
    return peek(p, out, sizeof(T));
}

// ---- the pool ----------------------------------------------------------------------------------
struct Pool {
    uint64_t storage = 0, flags = 0;
    uint32_t elem = 0, cap = 0, occ = 0;
};

bool readPool(Pool* p) {
    const uint64_t base = game::base();
    if (!base) return false;
    uint64_t pool = 0, storage = 0, flags = 0;
    uint32_t elem = 0, cap = 0, occ = 0;
    if (!peek(base + kPoolRva, &pool) || !pool) return false;
    if (!peek(pool, &storage) || !peek(pool + 0x08, &elem) || !peek(pool + 0x0C, &cap) || !peek(pool + 0x28, &flags) ||
        !peek(pool + 0x30, &occ))
        return false;
    if (!storage || !flags || !occ || !cap || elem < 0x80 || elem > 0x1000) return false;
    if (!readable(storage, elem) || !readable(flags, 4)) return false;
    p->storage = storage;
    p->flags = flags;
    p->elem = elem;
    p->cap = std::min(cap, kSlots);
    p->occ = occ;
    return true;
}

bool validateRanges(const Pool& p) {
    return p.cap && readable(p.flags, size_t(p.cap) * 4) && readable(p.storage, size_t(p.cap) * p.elem);
}

struct Raw {
    float d2 = 0;
    uint32_t slot = 0, flag = 0;
    int vindex = -1;  // index in g_verdicts, -1: not loot
    uint64_t ent = 0, hash = 0, vt = 0;
    uint32_t typeByte = 0;
    bool weapon = false;
    Vec3 pos;
};

struct Kind {
    std::string label;
    int cat = CAT_OTHER;
    uint64_t colour = kWhite;
};
struct Verdict : Kind {
    bool weapon = false;
};

std::vector<Verdict> g_verdicts;
std::unordered_map<uint64_t, int> g_kindIndex;  // dedupes verdicts across passes (the finder skips the slot memo)

// One 32-byte record per pool slot: same entity address, flag word and archetype -> same verdict.
struct SlotMemo {
    uint64_t ent = 0, arch = 0, hash = 0;
    uint32_t flag = 0, verdict = 0;
};
static_assert(sizeof(SlotMemo) == 32, "keep the per-slot memo compact");

std::vector<SlotMemo> g_memo;
Pool g_memoBound;

void clearMemoLocked() {
    g_memo.clear();
    g_verdicts.clear();
    g_kindIndex.clear();
    g_memoBound = Pool{};
}

int verdictFor(bool weapon, uint64_t hash, const Kind& k) {
    const uint64_t key = hash ^ (weapon ? 0x8000000000000000ull : 0ull);
    const auto it = g_kindIndex.find(key);
    if (it != g_kindIndex.end() && it->second >= 0 && size_t(it->second) < g_verdicts.size()) return it->second;
    Verdict v;
    v.label = k.label;
    v.cat = k.cat;
    v.colour = k.colour;
    v.weapon = weapon;
    g_verdicts.push_back(v);
    const int index = int(g_verdicts.size()) - 1;
    g_kindIndex[key] = index;
    return index;
}

void bindMemoLocked(const Pool& p) {
    if (g_memoBound.storage == p.storage && g_memoBound.flags == p.flags && g_memoBound.elem == p.elem &&
        g_memoBound.cap == p.cap && g_memoBound.occ == p.occ)
        return;
    g_memo.assign(size_t(std::min(p.cap, kMemoCap)), SlotMemo{});
    g_verdicts.clear();
    g_memoBound = p;
}

// ---- archetypes --------------------------------------------------------------------------------
struct Arch {
    uint64_t hash = 0;
    uint64_t vt = 0;
    bool weapon = false;
    bool ok = false;
};

std::unordered_map<uint64_t, Arch> g_arch;

Arch archOf(uint64_t arch) {
    auto it = g_arch.find(arch);
    if (it != g_arch.end()) return it->second;
    Arch a;
    uint64_t vt = 0;
    if (arch && readable(arch, 0x68) && copy(arch, &vt, sizeof(vt)) && copy(arch + 0x60, &a.hash, sizeof(a.hash))) {
        a.ok = true;
        a.vt = vt;
        a.weapon = vt == game::base() + kWeaponVtRva;
    }
    if (g_arch.size() >= 2048) g_arch.clear();  // bounded; a rebind rebuilds it in a pass or two
    g_arch.emplace(arch, a);
    return a;
}

// ---- one copied block of the pool --------------------------------------------------------------
struct Block {
    std::vector<uint32_t> flags;
    std::vector<uint8_t> ents;
    uint32_t n = 0;
    uint64_t mask = 0;
};

Block g_block;

bool readBlock(const Pool& p, uint32_t b0, bool validated) {
    Block& b = g_block;
    b.mask = 0;
    b.n = b0 < p.cap ? std::min<uint32_t>(kBlock, p.cap - b0) : 0;
    if (!b.n) return false;
    b.flags.resize(size_t(b.n));
    const size_t flagBytes = size_t(b.n) * 4;
    const bool gotFlags = validated ? copy(p.flags + uint64_t(b0) * 4, b.flags.data(), flagBytes)
                                    : peek(p.flags + uint64_t(b0) * 4, b.flags.data(), flagBytes);
    if (!gotFlags) return false;
    for (uint32_t i = 0; i < b.n; ++i)
        if ((b.flags[i] & p.occ) == p.occ) b.mask |= uint64_t(1) << i;
    if (!b.mask) return true;
    b.ents.resize(size_t(b.n) * p.elem);
    return validated ? copy(p.storage + uint64_t(b0) * p.elem, b.ents.data(), b.ents.size())
                     : peek(p.storage + uint64_t(b0) * p.elem, b.ents.data(), b.ents.size());
}

void addRaw(std::vector<Raw>* out, const Raw& r, size_t cap) {
    if (out->size() >= cap && r.d2 >= out->back().d2) return;
    const auto at = std::lower_bound(out->begin(), out->end(), r,
                                     [](const Raw& a, const Raw& b) { return a.d2 < b.d2; });
    if (out->size() >= cap) out->pop_back();
    out->insert(at, r);
}

bool lootKind(bool weapon, uint64_t hash, Kind* out);

// Turns the occupied slots of the copied block into in-range candidates. Positions and distance come first, so a slot
// outside the range never pays for an archetype or a name lookup.
void parseBlock(const Pool& p, uint32_t b0, const Vec3& at, float r2, bool finder, std::vector<Raw>* loot,
                std::vector<Raw>* all) {
    const Block& b = g_block;
    for (uint32_t i = 0; i < b.n; ++i) {
        if (!(b.mask & (uint64_t(1) << i))) continue;
        const uint8_t* e = b.ents.data() + size_t(i) * p.elem;
        float x, y, z;
        int16_t ox, oy;
        memcpy(&x, e + 0x70, 4);
        memcpy(&y, e + 0x74, 4);
        memcpy(&z, e + 0x78, 4);
        memcpy(&ox, e + 0x7C, 2);
        memcpy(&oy, e + 0x7E, 2);
        const Vec3 pos{x + float(ox) * 32.f, y + float(oy) * 32.f, z};
        const float dx = pos.x - at.x, dy = pos.y - at.y, dz = pos.z - at.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (!std::isfinite(d2) || d2 > r2) continue;

        const uint32_t slot = b0 + i;
        const uint64_t ent = p.storage + uint64_t(slot) * p.elem;
        const uint32_t flag = b.flags[i];
        uint64_t arch = 0;
        memcpy(&arch, e + 0x20, 8);

        Raw r;
        r.d2 = d2;
        r.slot = slot;
        r.flag = flag;
        r.ent = ent;
        r.pos = pos;

        bool haveKind = false;
        Kind kind;
        SlotMemo* memo = !finder && slot < g_memo.size() ? &g_memo[slot] : nullptr;
        if (memo && memo->ent == ent && memo->flag == flag && memo->arch == arch && memo->verdict != 0) {
            r.hash = memo->hash;
            if (memo->verdict >= 2 && memo->verdict - 1 < g_verdicts.size()) {
                r.vindex = int(memo->verdict - 2);
                r.weapon = g_verdicts[memo->verdict - 1].weapon;
                haveKind = true;
            }
        } else {
            const Arch info = archOf(arch);
            if (info.ok) {
                r.hash = info.hash;
                r.weapon = info.weapon;
                r.vt = info.vt;
                uint8_t tb = 0;
                memcpy(&tb, e + 0x30, 1);
                r.typeByte = tb;
                if (lootKind(info.weapon, info.hash, &kind)) {
                    haveKind = true;
                    r.vindex = verdictFor(info.weapon, info.hash, kind);
                }
            }
            if (memo) {
                memo->ent = ent;
                memo->flag = flag;
                memo->arch = arch;
                memo->hash = r.hash;
                memo->verdict = haveKind ? uint32_t(r.vindex) + 2 : 1;
            }
        }

        if (all) addRaw(all, r, size_t(kMostObjects));
        if (haveKind && loot) addRaw(loot, r, size_t(kMostLoot));
    }
}

// ---- names: loot.txt and the worldsmith label rules --------------------------------------------
struct Entry {
    std::string name;
    std::string label;
    int cat = -1;
    bool named = false;
};

std::unordered_map<uint64_t, Entry> g_names;

std::wstring listPath(const std::string& dir) { return util::widen(dir) + L"loot.txt"; }

int catFromName(const std::string& raw) {
    const std::string c = util::lower(util::trim(raw));
    if (c == "weapon") return CAT_WEAPON;
    if (c == "ammo") return CAT_AMMO;
    if (c == "cash") return CAT_CASH;
    if (c == "drugs") return CAT_DRUGS;
    if (c == "pickup") return CAT_PICKUP;
    if (c == "container") return CAT_CONTAINER;
    if (c == "other") return CAT_OTHER;
    return -1;
}

int propLabel(const std::string& n, std::string* label) {
    auto has = [&n](std::initializer_list<const char*> words) {
        for (const char* w : words)
            if (n.find(w) != std::string::npos) return true;
        return false;
    };
    if (has({"cash", "money", "dollar", "banknote"})) {
        *label = "cash";
        return CAT_CASH;
    }
    if (has({"coke", "weed", "meth", "drug", "molly", "heroin", "crack", "pills"})) {
        *label = "drugs";
        return CAT_DRUGS;
    }
    if (n.find("pickup") != std::string::npos) {
        *label = "pickup";
        return CAT_PICKUP;
    }
    return -1;
}

std::string weaponLabel(const std::string& full) {
    std::string n = full;
    if (n.rfind("w_", 0) == 0) n = n.substr(2);
    const std::vector<std::string> t = util::split(n, '_');
    if (t.empty()) return std::string();
    const std::string& c = t[0];
    const char* cls = nullptr;
    if (c == "ar") cls = "rifle";
    else if (c == "pi") cls = "pistol";
    else if (c == "rv") cls = "revolver";
    else if (c == "sg") cls = "shotgun";
    else if (c == "smg") cls = "SMG";
    else if (c == "sr") cls = "sniper";
    else if (c == "mg") cls = "MG";
    else if (c == "lr") cls = "launcher";
    else if (c == "tr") cls = "rifle";
    else if (c == "ex") return t.size() > 1 ? t[1] : std::string("throwable");
    else if (c == "me") return t.size() > 1 ? t[1] : std::string("melee");
    else if (c == "ammo") return std::string("ammo");
    if (!cls || t.size() != 3) return std::string();
    return util::fmt("%s (%s)", cls, t[1].c_str());
}

bool lootKind(bool weapon, uint64_t hash, Kind* k) {
    const auto it = g_names.find(hash);
    const bool listed = it != g_names.end();
    if (weapon) {
        std::string label;
        if (!listed) {
            label = util::fmt("weapon %08X", static_cast<uint32_t>(hash));
        } else if (it->second.named) {
            label = weaponLabel(it->second.name);
            if (label.empty()) return false;
        } else {
            label = it->second.label.empty() ? util::fmt("weapon %08X", static_cast<uint32_t>(hash))
                                             : it->second.label;
        }
        k->label = label;
        k->cat = listed && it->second.cat >= 0 ? it->second.cat : label == "ammo" ? CAT_AMMO : CAT_WEAPON;
        k->colour = kCatColours[k->cat];
        return true;
    }
    if (!listed) return false;
    const Entry& e = it->second;
    if (e.cat >= 0) {
        k->cat = e.cat;
        k->label = !e.label.empty() ? e.label : !e.name.empty() ? e.name : kCatNames[e.cat];
        k->colour = kCatColours[e.cat];
        return true;
    }
    std::string label;
    int cat = e.named ? propLabel(e.name, &label) : -1;
    if (cat < 0) cat = propLabel(util::lower(!e.label.empty() ? e.label : e.name), &label);
    if (cat >= 0) {
        k->cat = cat;
        k->label = label;
        k->colour = kCatColours[cat];
        return true;
    }
    k->label = !e.label.empty() ? e.label : e.name;
    if (k->label.empty()) return false;
    k->cat = CAT_OTHER;
    k->colour = kWhite;
    return true;
}

void loadListLocked(const std::string& dir) {
    g_names.clear();
    clearMemoLocked();
    std::ifstream f(listPath(dir), std::ios::binary);
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        line = util::trim(line);
        if (line.empty() || line[0] == '#') continue;
        const std::vector<std::string> fields = util::split(line, '|');
        const std::string left = util::trim(fields[0]);
        if (left.empty()) continue;
        Entry e;
        if (fields.size() > 1) e.label = util::trim(fields[1]);
        if (fields.size() > 2) e.cat = catFromName(fields[2]);
        e.named = !(left.size() > 2 && left[0] == '0' && (left[1] == 'x' || left[1] == 'X'));
        const uint64_t key =
            e.named ? util::modelKey(left) : std::strtoull(left.c_str() + 2, nullptr, 16);
        if (!key) continue;
        if (e.named) e.name = left;
        g_names[key] = e;
    }
}

// ---- state -------------------------------------------------------------------------------------
std::mutex g_mu;
uint64_t g_base = 0;
int g_state = 0;
std::string g_why;
bool g_faultedEntityFn = false;

const char* const kDefaultList =
    "# Loot ESP model list (Kerosene addon)\r\n"
    "#\r\n"
    "# One model per line: name_or_0xHASH | label | category. The last two fields are optional.\r\n"
    "# Categories: weapon, ammo, cash, drugs, pickup, container, other.\r\n"
    "# A bare model name is hashed with the game's 64-bit model key.\r\n"
    "# Weapon pickups are always drawn; other objects are drawn only when this file names their hash.\r\n"
    "#\r\n"
    "# Format and label rules ported from worldsmithh's loot list (GPL-3.0-or-later).\r\n"
    "\r\n"
    "prop_am_com_cash_pile_pocket_01d|cash|cash\r\n"
    "prop_am_com_drugs_coke_bagged_07a|coke|drugs\r\n"
    "w_pi_duke_01\r\n"
    "w_ammo_9mm_01\r\n"
    "w_me_knife_01\r\n";

struct SeenPos {
    Vec3 pos;
    uint32_t gen = 0;
};

std::unordered_map<uint64_t, SeenPos> g_seen;
uint32_t g_seenGen = 0;

bool carriedByPlayer(const Vec3& p, const Vec3& me) {
    const float dx = p.x - me.x, dy = p.y - me.y;
    return dx * dx + dy * dy <= kCarriedXySq && std::fabs(p.z - me.z) <= kCarriedZ;
}

bool movedSinceLastPass(uint64_t ent, const Vec3& p) {
    auto it = g_seen.find(ent);
    bool moved = false;
    if (it != g_seen.end() && it->second.gen + 1 == g_seenGen) {
        const Vec3& old = it->second.pos;
        const float dx = p.x - old.x, dy = p.y - old.y, dz = p.z - old.z;
        moved = dx * dx + dy * dy + dz * dz > kMovedSq;
    }
    if (it == g_seen.end()) {
        if (g_seen.size() >= kSeenCap) {
            auto victim = g_seen.begin();
            for (auto v = g_seen.begin(); v != g_seen.end(); ++v)
                if (v->second.gen < victim->second.gen) victim = v;
            g_seen.erase(victim);
        }
        SeenPos s;
        s.pos = p;
        s.gen = g_seenGen;
        g_seen.emplace(ent, s);
    } else {
        it->second.pos = p;
        it->second.gen = g_seenGen;
    }
    return moved;
}

bool ensureLocked() {
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = game::base();
    Pool p;
    if (!g_base)
        g_why = "the game image can't be read";
    else if (game::build() != kGameBuild)
        g_why = util::fmt("needs game build 1.0.2.1 (this one is %u)", game::build());
    else if (!readPool(&p))
        g_why = "the object pool doesn't have the layout the Loot ESP expects";
    if (!g_why.empty()) {
        g_state = -1;
        return false;
    }
    g_state = 1;
    return true;
}

std::vector<Raw> collectAllLocked(const Pool& p, const Vec3& at, float radius) {
    std::vector<Raw> raw;
    bindMemoLocked(p);
    const float r2 = radius * radius;
    for (uint32_t b0 = 0; b0 < p.cap; b0 += kBlock) {
        if (!readBlock(p, b0, false)) continue;
        if (g_block.mask) parseBlock(p, b0, at, r2, true, nullptr, &raw);
    }
    std::sort(raw.begin(), raw.end(), [](const Raw& a, const Raw& b) { return a.d2 < b.d2; });
    return raw;
}

using EntityFn = uint64_t(__fastcall*)(uint32_t handle);

uint64_t callEntityFromHandle(uint32_t id) {
    __try {
        return reinterpret_cast<EntityFn>(game::base() + kEntityFromHandleRva)(id);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        game::nativeFault(kEntityFromHandleRva, "entity_from_handle game function");
        return 0;
    }
}

uint64_t entityFromHandle(const uint64_t target[2]) {
    if (g_faultedEntityFn) return 0;
    for (int half = 0; half < 2; ++half) {
        const uint32_t id = half == 0 ? uint32_t(target[0]) : uint32_t(target[1]);
        if (!id) continue;
        const uint64_t before = uint64_t(game::faultCount());
        const uint64_t ent = callEntityFromHandle(id);
        if (uint64_t(game::faultCount()) != before) {
            g_faultedEntityFn = true;
            return 0;
        }
        if (ent) return ent;
    }
    return 0;
}

}  // namespace

void ensureListFile(const std::string& dir) {
    const std::wstring path = listPath(dir);
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    std::ofstream f(path, std::ios::binary);
    if (f) f << kDefaultList;
}

bool loadList(const std::string& dir, std::string* err) {
    std::lock_guard<std::mutex> lock(g_mu);
    loadListLocked(dir);
    if (g_names.empty()) {
        if (err) *err = "loot.txt is empty or missing";
        return false;
    }
    if (err) err->clear();
    return true;
}

size_t nameCount() {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_names.size();
}

bool available(std::string* why) {
    std::lock_guard<std::mutex> lock(g_mu);
    const bool ok = ensureLocked();
    if (why) *why = g_why;
    return ok;
}

void scan(const ScanInput& in, const bool cats[CAT_COUNT], ScanResult* out) {
    std::lock_guard<std::mutex> lock(g_mu);
    out->items.clear();
    out->markers.clear();
    out->state = g_state;
    out->why = g_why;
    if (!ensureLocked()) {
        out->state = g_state;
        out->why = g_why;
        return;
    }
    Pool p;
    if (!readPool(&p)) {
        out->state = -1;
        out->why = "the object pool can't be read";
        return;
    }
    bindMemoLocked(p);
    const bool validated = validateRanges(p);
    const float r2 = in.range * in.range;
    std::vector<Raw> loot, all;
    for (uint32_t b0 = 0; b0 < p.cap; b0 += kBlock) {
        if (!readBlock(p, b0, validated)) continue;
        if (g_block.mask) parseBlock(p, b0, in.at, r2, in.finder, &loot, in.finder ? &all : nullptr);
    }
    out->state = 1;

    if (++g_seenGen == 0) {
        g_seen.clear();
        g_seenGen = 1;
    }

    if (in.finder) {
        for (const Raw& r : all) {
            uint32_t flags = 0;
            if (!copy(p.flags + uint64_t(r.slot) * 4, &flags, 4) || flags != r.flag) continue;
            Marker m;
            m.pos = r.pos;
            m.dist = std::sqrt(r.d2);
            const bool draw = r.vindex >= 0 && r.vindex < int(g_verdicts.size());
            if (draw) {
                const Verdict& v = g_verdicts[size_t(r.vindex)];
                m.colour = uint32_t(v.colour);
                m.text = util::fmt("0x%016llX  %s  %.0f m", static_cast<unsigned long long>(r.hash),
                                   v.label.c_str(), m.dist);
            } else {
                m.colour = uint32_t(kWhite);
                m.text = util::fmt("0x%016llX  %.0f m", static_cast<unsigned long long>(r.hash), m.dist);
            }
            out->markers.push_back(std::move(m));
        }
    }

    for (const Raw& r : loot) {
        uint32_t flags = 0;
        if (!copy(p.flags + uint64_t(r.slot) * 4, &flags, 4) || flags != r.flag) continue;
        if (r.vindex < 0 || r.vindex >= int(g_verdicts.size())) continue;
        const Verdict& v = g_verdicts[size_t(r.vindex)];
        const bool moved = movedSinceLastPass(r.ent, r.pos);
        if (in.hideCarried && (carriedByPlayer(r.pos, in.at) || moved)) continue;
        if (v.cat < 0 || v.cat >= CAT_COUNT || !cats[v.cat]) continue;
        Item it;
        it.pos = r.pos;
        it.label = v.label;
        it.text = util::fmt("%s  %.0f m", v.label.c_str(), std::sqrt(r.d2));
        it.shortText = v.label;
        it.colour = uint32_t(v.colour);
        it.dist = std::sqrt(r.d2);
        out->items.push_back(std::move(it));
    }
}

std::vector<std::string> logNearby(const Vec3& at, float radius, int limit) {
    std::vector<std::string> lines;
    std::lock_guard<std::mutex> lock(g_mu);
    if (!ensureLocked()) {
        lines.push_back("Loot ESP: " + g_why);
        return lines;
    }
    Pool p;
    if (!readPool(&p)) {
        lines.push_back("Loot ESP: the object pool can't be read");
        return lines;
    }
    const std::vector<Raw> raw = collectAllLocked(p, at, radius);
    const int shown = int(std::min<size_t>(raw.size(), size_t(limit > 0 ? limit : kLogCount)));
    lines.push_back(util::fmt("Loot ESP: %d object%s in the pool within %.0f m, by distance:", shown,
                              shown == 1 ? "" : "s", radius));
    for (int i = 0; i < shown; ++i) {
        const Raw& r = raw[size_t(i)];
        Kind k;
        const bool draw = lootKind(r.weapon, r.hash, &k);
        const std::string vt =
            r.vt >= g_base ? util::fmt("base+0x%llX", static_cast<unsigned long long>(r.vt - g_base))
                           : util::fmt("0x%llX", static_cast<unsigned long long>(r.vt));
        lines.push_back(util::fmt(
            "Loot ESP: %2d. 0x%016llX  weapon %s  %4.0f m  rel %+6.1f,%+6.1f,%+6.1f  vt %s  type 0x%02X  %s", i + 1,
            static_cast<unsigned long long>(r.hash), r.weapon ? "yes" : "no ", std::sqrt(r.d2),
            r.pos.x - at.x, r.pos.y - at.y, r.pos.z - at.z, vt.c_str(), unsigned(r.typeByte),
            draw ? k.label.c_str() : "(not shown)"));
    }
    return lines;
}

std::string logLooking(const Vec3& me, uint64_t meA, uint64_t meB, const uint64_t target[2], int modelId) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!ensureLocked()) return "Loot ESP: " + g_why;
    const uint64_t ent = entityFromHandle(target);
    uint64_t hash = 0, arch = 0;
    bool weapon = false;
    Arch info;
    const bool haveHash = ent && peek(ent + 0x20, &arch) && arch && (info = archOf(arch)).ok;
    if (haveHash) {
        hash = info.hash;
        weapon = info.weapon;
    }
    float dist = -1.f;
    Vec3 itemPos{};
    bool havePos = false;
    if (ent) {
        float x = 0, y = 0, z = 0;
        int16_t ox = 0, oy = 0;
        if (peek(ent + 0x70, &x) && peek(ent + 0x74, &y) && peek(ent + 0x78, &z) && peek(ent + 0x7C, &ox) &&
            peek(ent + 0x7E, &oy)) {
            itemPos = Vec3{x + float(ox) * 32.f, y + float(oy) * 32.f, z};
            const float dx = itemPos.x - me.x, dy = itemPos.y - me.y, dz = itemPos.z - me.z;
            dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            havePos = true;
        }
    }
    Kind k;
    const bool match = haveHash && lootKind(weapon, hash, &k);
    std::string los = "?";
    if (havePos && meA) los = game::clearLoS(me, itemPos, meA, meB) ? "yes" : "no";
    return util::fmt(
        "Loot ESP: looking at handle %016llX:%016llX  entity %s  model id %s  hash %s  weapon %s  %s  LOS %s  %s",
        static_cast<unsigned long long>(target[0]), static_cast<unsigned long long>(target[1]),
        ent ? util::fmt("0x%llX", static_cast<unsigned long long>(ent)).c_str() : "(no map from handle)",
        modelId ? util::fmt("0x%08X", unsigned(modelId)).c_str() : "?",
        haveHash ? util::fmt("0x%016llX", static_cast<unsigned long long>(hash)).c_str() : "(none)",
        weapon ? "yes" : "no ", dist >= 0 ? util::fmt("%.0f m", dist).c_str() : "? m", los.c_str(),
        match ? k.label.c_str() : "(not in loot.txt)");
}

}  // namespace lootcore
