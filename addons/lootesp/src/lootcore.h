// SPDX-License-Identifier: GPL-3.0-or-later
// The pure-memory half of the Loot ESP: one pass over the game's object pool, loot.txt label rules, the carried-item
// heuristics and the finder list. No native is called here; the addon runs scan() on a post_job worker.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "game.h"

namespace lootcore {

enum { CAT_WEAPON, CAT_AMMO, CAT_CASH, CAT_DRUGS, CAT_PICKUP, CAT_CONTAINER, CAT_OTHER, CAT_COUNT };

struct Item {
    Vec3 pos;
    std::string label;
    std::string text;       // "label  NN m", built once per pass
    std::string shortText;  // "label", for Show distance off
    uint32_t colour = 0xffffff;
    float dist = 0;
    bool looted = false;    // no game call can tell: always false
};

struct Marker {
    Vec3 pos;
    std::string text;
    uint32_t colour = 0xffffff;
    float dist = 0;
};

struct ScanInput {
    Vec3 at;
    float range = 60.f;
    bool finder = false;
    bool hideCarried = true;
    bool showDist = true;
};

struct ScanResult {
    std::vector<Item> items;
    std::vector<Marker> markers;
    int state = 0;  // 0 unknown, 1 usable, -1 unavailable this session
    std::string why;
};

void ensureListFile(const std::string& dir);  // writes a small default loot.txt when the file is missing
bool loadList(const std::string& dir, std::string* err);
size_t nameCount();
bool available(std::string* why);  // binds the game image and the pool; logs the reason once

void scan(const ScanInput& in, const bool cats[CAT_COUNT], ScanResult* out);

// The Tools rows. Both return lines ready for api->log (already prefixed with "Loot ESP: ").
std::vector<std::string> logNearby(const Vec3& at, float radius, int limit);
std::string logLooking(const Vec3& me, uint64_t meA, uint64_t meB, const uint64_t target[2], int modelId);

}  // namespace lootcore
