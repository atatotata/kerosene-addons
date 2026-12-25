// Stealth Sight: which object models are lamps, and how far each one lights the ground. Data only (lamps.cpp).
#pragma once
#include <cstdint>

namespace sight {
struct Lamp {
    uint64_t key;     // the game's 64-bit model key (MurmurHash3_x64_128 lo64 of the lower-case name)
    float    radius;  // metres around the lamp's foot that count as lit: a guess per kind
};
const Lamp* findLamp(uint64_t modelKey);  // null: not a lamp. Binary search, cheap
int lampModels();                         // how many are known
}  // namespace sight