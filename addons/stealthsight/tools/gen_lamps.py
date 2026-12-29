#!/usr/bin/env python3
"""Generate addons/stealthsight/src/lamps.cpp from Kerosene's objects.txt.

Usage:
  python addons/stealthsight/tools/gen_lamps.py [--objects PATH] [--out PATH]

Reads the sibling lanes/see-base/data/objects.txt (read-only), selects object models that
cast light on the ground, hashes their lower-case names with MurmurHash3_x64_128 (seed 0,
low 64 bits, as util::modelKey does), sorts by key, rejects duplicate keys, and writes the
table used by sight::findLamp / sight::lampModels.
"""
from __future__ import annotations

import argparse
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_OBJECTS = ROOT.parents[2] / "see-base" / "data" / "objects.txt"
DEFAULT_OUT = ROOT / "src" / "lamps.cpp"

# Radii are untested guesses, not measurements. First matching include rule wins.
INCLUDE_RULES = [
    ("street lights", 14.0, r"streetlight"),
    ("flood, stage, search and light-tower lamps", 18.0,
     r"floodlight|stage_light|light_stage|light_search|lighttower|utilitypole_floodlight|_dj_light_"),
    ("lit billboards", 10.0, r"light_billboard"),
    ("work, industrial and high-bay lights", 10.0, r"worklight|ind_light|light_highbay"),
    ("chandeliers", 8.0, r"chandelier"),
    ("ceiling, wall, panel, track and emergency lights", 6.0,
     r"ceilinglight|light_ceiling_recessed|light_panel_|light_utility_|light_wall_|"
     r"light_fan_|light_kitchen_fan|light_flush_|light_track_|light_sconce_|"
     r"walllight|light_emergency|lighting_emergency"),
    ("floor, path, garden, table, pendant and lantern lights", 4.0,
     r"floorlight|light_floor_|pathlight|garden_light|light_garden|light_table_|"
     r"light_pendant_|lantern|torch_tiki|light_globe_lamp|parasol_03a_lights"),
]

# Deliberate non-lamp or too-small entries. Kept explicit so a new object model that looks
# like a lamp cannot slip through silently.
EXCLUDE_RULES = [
    # words that merely contain "light" or "lamp"
    (r"flightcase", "flight cases are not lights"),
    (r"_tool_clamp_", "tool clamps merely contain 'lamp'"),
    (r"roof_lightningrod", "lightning rod is not a lamp"),
    (r"soda_.*_light", "soda 'light' cans/packs are not lamps"),
    (r"_lighter_", "cigarette lighters are too small"),
    # small or non-ground-lighting fixtures
    (r"roadcone_light", "lit road cones are excluded"),
    (r"exitlight", "exit signs are excluded"),
    (r"fairylight|festoonlight|ropelight|rope_light", "fairy/festoon/rope lights are excluded"),
    (r"candle|candlestick", "candles and candle lanterns are excluded"),
    (r"light_bulb|lighthouse_bulb|light_socket", "bare bulbs and sockets are excluded"),
    (r"light_beacon|beacon_navigation|navlight", "beacons/navigation lights are excluded"),
    (r"airport_", "airport runway/taxiway/warning lights are excluded"),
    (r"helipad", "helipad marker/rig lights are excluded"),
    (r"trafficlight|rail_signals", "traffic and rail signals are excluded"),
    (r"light_highway_sign", "highway sign lights illuminate signs, not the ground"),
    (r"light_under_cabinet", "under-cabinet lights are too small"),
    (r"sconce_picture", "picture lights are too small and aim at walls"),
    (r"lamp_salt", "salt lamps are too small"),
    (r"light_love_lamp|light_pineapple_lamp", "novelty table lamps are judged too small"),
    # hand-held light sources
    (r"_torch_0[12]a$|blowtorch|weldingtorch", "hand torches and welding tools are excluded"),
    (r"_ped_flare_", "hand flares are excluded"),
    # not lit / not a lamp
    (r"parasol_(?!03a_lights)", "unlit parasols are excluded (only prop_am_parasol_03a_lights is lit)"),
    (r"inflatable_billboard|billboard_pontoon", "unlit inflatable/pontoon billboards are excluded"),
    (r"sign_aframe_voodootiki", "tiki signs are not tiki torches"),
]

INCLUDE_RULES = [(what, radius, re.compile(pattern, re.I)) for what, radius, pattern in INCLUDE_RULES]
EXCLUDE_RULES = [(re.compile(pattern, re.I), why) for pattern, why in EXCLUDE_RULES]
AUDIT_RE = re.compile(r"light|lamp|torch|lantern|parasol|chandel|sconce|tiki|fluoro", re.I)

MASK64 = (1 << 64) - 1


def rotl64(x: int, r: int) -> int:
    return ((x << r) | (x >> (64 - r))) & MASK64


def fmix64(k: int) -> int:
    k ^= k >> 33
    k = (k * 0xFF51AFD7ED558CCD) & MASK64
    k ^= k >> 33
    k = (k * 0xC4CEB9FE1A85EC53) & MASK64
    k ^= k >> 33
    return k


def model_key(name: str) -> int:
    """MurmurHash3_x64_128(seed 0), low 64 bits, lower-case name (port of util::modelKey)."""
    data = name.lower().encode("utf-8")
    length = len(data)
    nblocks = length // 16
    h1 = h2 = 0
    c1, c2 = 0x87C37B91114253D5, 0x4CF5AD432745937F

    for i in range(nblocks):
        k1, k2 = struct.unpack_from("<QQ", data, i * 16)
        k1 = (k1 * c1) & MASK64
        k1 = rotl64(k1, 31)
        k1 = (k1 * c2) & MASK64
        h1 ^= k1
        h1 = rotl64(h1, 27)
        h1 = (h1 + h2) & MASK64
        h1 = (h1 * 5 + 0x52DCE729) & MASK64
        k2 = (k2 * c2) & MASK64
        k2 = rotl64(k2, 33)
        k2 = (k2 * c1) & MASK64
        h2 ^= k2
        h2 = rotl64(h2, 31)
        h2 = (h2 + h1) & MASK64
        h2 = (h2 * 5 + 0x38495AB5) & MASK64

    tail = data[nblocks * 16:]
    k1 = k2 = 0
    rem = length & 15
    if rem >= 15:
        k2 ^= tail[14] << 48
    if rem >= 14:
        k2 ^= tail[13] << 40
    if rem >= 13:
        k2 ^= tail[12] << 32
    if rem >= 12:
        k2 ^= tail[11] << 24
    if rem >= 11:
        k2 ^= tail[10] << 16
    if rem >= 10:
        k2 ^= tail[9] << 8
    if rem >= 9:
        k2 ^= tail[8]
        k2 = (k2 * c2) & MASK64
        k2 = rotl64(k2, 33)
        k2 = (k2 * c1) & MASK64
        h2 ^= k2
    if rem >= 8:
        k1 ^= tail[7] << 56
    if rem >= 7:
        k1 ^= tail[6] << 48
    if rem >= 6:
        k1 ^= tail[5] << 40
    if rem >= 5:
        k1 ^= tail[4] << 32
    if rem >= 4:
        k1 ^= tail[3] << 24
    if rem >= 3:
        k1 ^= tail[2] << 16
    if rem >= 2:
        k1 ^= tail[1] << 8
    if rem >= 1:
        k1 ^= tail[0]
        k1 = (k1 * c1) & MASK64
        k1 = rotl64(k1, 31)
        k1 = (k1 * c2) & MASK64
        h1 ^= k1

    h1 ^= length
    h2 ^= length
    h1 = (h1 + h2) & MASK64
    h2 = (h2 + h1) & MASK64
    h1 = fmix64(h1)
    h2 = fmix64(h2)
    h1 = (h1 + h2) & MASK64
    return h1


def load_objects(path: Path):
    """Return [(category, name, override_key_or_None)] from objects.txt."""
    rows = []
    seen = {}
    for lineno, raw in enumerate(path.read_text(encoding="utf-8-sig").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split("|")
        if len(parts) < 2:
            raise SystemExit(f"{path}:{lineno}: expected category|name")
        category, name = parts[0].strip(), parts[1].strip()
        if not name:
            raise SystemExit(f"{path}:{lineno}: empty model name")
        override = None
        if len(parts) >= 3 and parts[2].strip():
            override = int(parts[2].strip(), 16)
        if name in seen:
            if seen[name] != override:
                raise SystemExit(f"{path}:{lineno}: conflicting duplicate {name}")
            continue
        seen[name] = override
        rows.append((category, name, override))
    return rows


def select_lamps(rows):
    lamps = []
    unclassified = []
    excluded = 0
    for category, name, override in rows:
        why = next((why for pattern, why in EXCLUDE_RULES if pattern.search(name)), None)
        if why is not None:
            excluded += 1
            continue
        hit = next(((what, radius) for what, radius, pattern in INCLUDE_RULES if pattern.search(name)), None)
        if hit is not None:
            lamps.append((override if override is not None else model_key(name), name, hit[1]))
            continue
        if AUDIT_RE.search(name):
            unclassified.append(f"{category}|{name}")
    if unclassified:
        raise SystemExit("unclassified lamp-like objects (add an include or exclude rule):\n  " +
                         "\n  ".join(unclassified))
    return lamps, excluded


def render(lamps):
    lines = [
        "// Stealth Sight: lamp model table, generated by tools/gen_lamps.py from lanes/see-base/data/objects.txt.",
        "// Key = MurmurHash3_x64_128 lo64 of the lower-case model name. Rows are sorted by key for binary search.",
        "// Every radius below is an untested guess in metres around the lamp's foot, not a measurement.",
        '#include "lamps.h"',
        "#include <cstddef>",
        "",
        "namespace sight {",
        "namespace {",
        "constexpr Lamp kLamps[] = {",
    ]
    for key, name, radius in lamps:
        lines.append(f"    {{0x{key:016X}ULL, {radius:.1f}f}},  // {name}")
    lines += [
        "};",
        "constexpr size_t kLampCount = sizeof(kLamps) / sizeof(kLamps[0]);",
        "}  // namespace",
        "",
        "const Lamp* findLamp(uint64_t modelKey) {",
        "    size_t lo = 0, hi = kLampCount;",
        "    while (lo < hi) {",
        "        const size_t mid = lo + (hi - lo) / 2;",
        "        if (kLamps[mid].key < modelKey) lo = mid + 1;",
        "        else hi = mid;",
        "    }",
        "    return lo < kLampCount && kLamps[lo].key == modelKey ? &kLamps[lo] : nullptr;",
        "}",
        "",
        "int lampModels() { return static_cast<int>(kLampCount); }",
        "}  // namespace sight",
        "",
    ]
    return "\r\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--objects", type=Path, default=DEFAULT_OBJECTS)
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    args = ap.parse_args()

    rows = load_objects(args.objects)
    lamps, excluded = select_lamps(rows)
    seen = {}
    for key, name, _radius in lamps:
        if key in seen:
            raise SystemExit(f"duplicate key 0x{key:016X}: {seen[key]} and {name}")
        seen[key] = name
    lamps.sort(key=lambda row: row[0])
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(render(lamps).encode("utf-8"))
    print(f"{args.out}: {len(lamps)} lamps ({excluded} lamp-like objects deliberately excluded)")


if __name__ == "__main__":
    sys.exit(main())
