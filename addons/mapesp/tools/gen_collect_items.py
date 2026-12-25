#!/usr/bin/env python3
"""Generates include/collect_items.inc for Map ESP Auto-Collect.

Reads Kerosene's item catalog (data/items.txt, one "0xHASH|name|category|group" per
line) and writes one deterministic pool of uint32 item hashes per collectible marker
kind found in mapmarkers.txt, plus the "" fallback pool used for unknown kinds.

It also writes the container auto-collect pools (marker kinds "loot", "scoop" and
"safe" in group "loot"), each as aligned hash and name arrays so a payout can be
logged by item name.

Usage:
    python tools/gen_collect_items.py [items.txt] [collect_items.inc] [mapmarkers.txt]

Defaults are relative to this repository:
    ../kerosene-worldapi/data/items.txt
    include/collect_items.inc
    addons/io.github.atatotata.mapesp/mapmarkers.txt
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_ITEMS = ROOT.parent / "kerosene-worldapi" / "data" / "items.txt"
DEFAULT_OUT = ROOT / "include" / "collect_items.inc"
DEFAULT_MARKERS = ROOT / "addons" / "io.github.atatotata.mapesp" / "mapmarkers.txt"

# "Collectible-like" categories: the fallback pool for a kind we do not know.
ANY_CATEGORIES = [
    "STAKS Cards",
    "Treasures & Relics",
    "Valuables & Watches",
    "Notes, Photos & Letters",
    "Magazines & Comics",
    "Books & Movies",
    "Hidden & Unused",
    "Contraband & Cash",
]


def parse_items(path):
    items = []
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split("|")
        if len(parts) != 4:
            raise SystemExit(f"bad items.txt line: {raw!r}")
        items.append((int(parts[0], 16), parts[1], parts[2]))
    return items


def pick(items, pred):
    seen = set()
    out = []
    for h, name, cat in items:
        if h not in seen and pred(name, cat):
            seen.add(h)
            out.append(h)
    return out


def build_pools(items):
    notes = "Notes, Photos & Letters"
    contraband = "Contraband & Cash"
    hidden = "Hidden & Unused"

    def flamingo(name, cat):
        return cat == contraband and "Cocaine" in name

    pools = {
        "card": pick(items, lambda n, c: c == "STAKS Cards"),
        "magazine": pick(items, lambda n, c: c in ("Magazines & Comics", "Books & Movies")),
        "bottle": pick(items, lambda n, c: "Bottle" in n),
        "doubloon": pick(items, lambda n, c: "Doubloon" in n),
        "meteorite": pick(items, lambda n, c: "Meteorite" in n),
        "watch": pick(items, lambda n, c: c == "Valuables & Watches"),
        "treasure": pick(items, lambda n, c: c == "Treasures & Relics"),
        "package": pick(items, lambda n, c: c == contraband),
        "flamingo": pick(items, flamingo) or pick(items, lambda n, c: c == contraband),
        "waink": pick(items, lambda n, c: c == hidden),
        "easteregg": pick(items, lambda n, c: c == hidden),
        "underwater": pick(items, lambda n, c: c == hidden),
        "streetart": pick(items, lambda n, c: c == notes),
        "mural": pick(items, lambda n, c: c == notes),
        "clothing": pick(items, lambda n, c: c == "Supplies & Salvage"),
        "any": pick(items, lambda n, c: c in ANY_CATEGORIES),
    }
    return pools


def marker_kinds(path):
    if not path.exists():
        return None
    kinds = {}
    for raw in path.read_text(encoding="utf-8", errors="replace").splitlines():
        parts = raw.split("|")
        if len(parts) < 6 or parts[0] != "collectible":
            continue
        k = parts[1].strip()
        kinds[k] = kinds.get(k, 0) + 1
    return kinds


# ---- container auto-collect pools -------------------------------------------------------------
# Marker kinds in group "loot" that pay a stand-in reward. Other loot kinds (towatm, smash) are not included.
CONTAINER_KINDS = ("loot", "scoop", "safe")

# Valuables & Watches entries left out of the container pools: data items (progress-like), phones and a credit
# card (key/tool-like) and Gold Blammer (weapon-like). Everything else in the category is jewellery and watches.
CONTAINER_VALUABLES_EXCLUDE = [
    "Blackmail Data",
    "Cell Phone",
    "Credit Card",
    "Data",
    "Financial Data",
    "Gold Blammer",
    "Personal Data",
    "Smart Phone",
    "VIP Data",
]


def pick_named(items, pred):
    seen = set()
    out = []
    for h, name, cat in items:
        if h not in seen and pred(name, cat):
            seen.add(h)
            out.append((h, name))
    return out


def build_container_pools(items):
    valuables = "Valuables & Watches"
    excluded = set(CONTAINER_VALUABLES_EXCLUDE)

    def card(name, cat):
        return cat == "STAKS Cards"

    def relic(name, cat):
        return cat == "Treasures & Relics"

    def valuable(name, cat):
        return cat == valuables and name not in excluded

    return {
        # Yellow loot boxes: collectible cards and relics.
        "loot": pick_named(items, lambda n, c: card(n, c) or relic(n, c)),
        # SCOOP containers: collectible cards plus jewellery and watches.
        "scoop": pick_named(items, lambda n, c: card(n, c) or valuable(n, c)),
        # Safes: relics plus jewellery and watches.
        "safe": pick_named(items, lambda n, c: relic(n, c) or valuable(n, c)),
    }


def loot_marker_kinds(path):
    if not path.exists():
        return None
    kinds = {}
    for raw in path.read_text(encoding="utf-8", errors="replace").splitlines():
        parts = raw.split("|")
        if len(parts) < 6 or parts[0] != "loot":
            continue
        k = parts[1].strip()
        kinds[k] = kinds.get(k, 0) + 1
    return kinds


def c_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main(argv):
    items_path = pathlib.Path(argv[1]) if len(argv) > 1 else DEFAULT_ITEMS
    out_path = pathlib.Path(argv[2]) if len(argv) > 2 else DEFAULT_OUT
    markers_path = pathlib.Path(argv[3]) if len(argv) > 3 else DEFAULT_MARKERS

    items = parse_items(items_path)
    known = {h for h, _, _ in items}
    pools = build_pools(items)

    problems = []
    for kind, pool in pools.items():
        if not pool:
            problems.append(f"pool {kind!r} is empty")
        for h in pool:
            if h not in known:
                problems.append(f"pool {kind!r} hash 0x{h:08X} not in items.txt")

    container_pools = build_container_pools(items)
    for kind, entries in container_pools.items():
        if not entries:
            problems.append(f"container pool {kind!r} is empty")
        for h, _ in entries:
            if h not in known:
                problems.append(f"container pool {kind!r} hash 0x{h:08X} not in items.txt")
    valuables_now = {name for _, name, cat in items if cat == "Valuables & Watches"}
    for name in CONTAINER_VALUABLES_EXCLUDE:
        if name not in valuables_now:
            problems.append(f"container exclusion {name!r} is no longer in Valuables & Watches in items.txt")

    kinds = marker_kinds(markers_path)
    if kinds is not None:
        for kind, count in sorted(kinds.items(), key=lambda kv: (-kv[1], kv[0])):
            if kind not in pools:
                problems.append(f"marker kind {kind!r} ({count} markers) has no pool")
        print(f"markers: {sum(kinds.values())} collectible markers, {len(kinds)} kinds")
    loot_kinds = loot_marker_kinds(markers_path)
    if loot_kinds is not None:
        for kind in CONTAINER_KINDS:
            if not loot_kinds.get(kind, 0):
                problems.append(f"container marker kind {kind!r} has no markers")
        print("container markers: " + ", ".join(f"{k}={loot_kinds.get(k, 0)}" for k in CONTAINER_KINDS)
              + " (other loot kinds ignored: " + ", ".join(
                  f"{k}={v}" for k, v in sorted(loot_kinds.items()) if k not in CONTAINER_KINDS) + ")")
    if problems:
        raise SystemExit("FAILED:\n  " + "\n  ".join(problems))

    lines = [
        "// collect_items.inc - generated by tools/gen_collect_items.py from Kerosene's data/items.txt; do not edit by hand.",
        f"// Source: {len(items)} items. Pools are deduplicated uint32 item hashes in items.txt order; the last table entry",
        '// (kind "") is the fallback for a collectible kind that has no pool of its own.',
    ]
    for kind in sorted(pools):
        pool = pools[kind]
        lines.append(f"static const uint32_t kPool_{kind}[] = {{")
        for i in range(0, len(pool), 8):
            lines.append("    " + ", ".join(f"0x{h:08X}u" for h in pool[i:i + 8]) + ",")
        lines.append("};")
    lines.append("")
    lines.append("struct CollectPool {")
    lines.append("    const char* kind;")
    lines.append("    const uint32_t* items;")
    lines.append("    uint32_t count;")
    lines.append("};")
    lines.append("static const CollectPool kCollectPools[] = {")
    for kind in sorted(k for k in pools if k != "any"):
        lines.append(f'    {{"{kind}", kPool_{kind}, {len(pools[kind])}u}},')
    lines.append(f'    {{"", kPool_any, {len(pools["any"])}u}},  // unknown kind: collectible-like categories')
    lines.append("};")
    lines.append("")
    lines.append("// Container auto-collect pools (marker kinds loot, scoop, safe in group loot), from the same catalog.")
    lines.append("// Curated to collectibles (STAKS Cards, Treasures & Relics) and suitable valuables (Valuables & Watches")
    lines.append("// without data, phone, card and weapon-like entries). Names are aligned with the hashes for the payout log.")
    lines.append("struct ContainerPool {")
    lines.append("    const char* kind;")
    lines.append("    const uint32_t* items;")
    lines.append("    const char* const* names;")
    lines.append("    uint32_t count;")
    lines.append("};")
    for kind in sorted(container_pools):
        entries = container_pools[kind]
        lines.append(f"static const uint32_t kContainer_{kind}_items[] = {{")
        for i in range(0, len(entries), 8):
            lines.append("    " + ", ".join(f"0x{h:08X}u" for h, _ in entries[i:i + 8]) + ",")
        lines.append("};")
        lines.append(f"static const char* const kContainer_{kind}_names[] = {{")
        for i in range(0, len(entries), 4):
            lines.append("    " + ", ".join(c_string(name) for _, name in entries[i:i + 4]) + ",")
        lines.append("};")
    lines.append("static const ContainerPool kContainerPools[] = {")
    for kind in sorted(container_pools):
        lines.append(f'    {{"{kind}", kContainer_{kind}_items, kContainer_{kind}_names, {len(container_pools[kind])}u}},')
    lines.append("};")
    lines.append("")
    out_path.write_text("\n".join(lines), encoding="utf-8", newline="\n")

    print(f"wrote {out_path} ({out_path.stat().st_size} bytes)")
    for kind in sorted(pools):
        extra = ""
        if kinds is not None:
            extra = f"  [{kinds.get(kind, 0)} markers]" if kind != "any" else f"  [fallback for {len([k for k in (kinds or {}) if k not in pools])} unknown kinds]"
        print(f"  {kind:<10} {len(pools[kind]):>4}{extra}")
    print("container pools:")
    for kind in sorted(container_pools):
        extra = f"  [{loot_kinds.get(kind, 0)} markers]" if loot_kinds is not None else ""
        print(f"  {kind:<10} {len(container_pools[kind]):>4}{extra}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
