# Changelog

## Unreleased (re-vendored for Kerosene 0.14.2-alpha) - 2026-12-21

Rebuilt against Kerosene **0.14.2-alpha** (still **pre-release: not tested in game yet**, version
remains 0.1.0). No feature change; compatibility facts only:

- Re-vendored `include/kerosene_addon.h` byte-for-byte from the Kerosene fork's 0.14.2 header
  (`kerosene-worldapi`, branch `feature/world-api-0.14.2`, commit `212cf01`, SHA-256
  `C46C112F2D8C751F71A1B07E814297EBDFD2EA71685557763B69374F3975122E`): upstream 1.3 fields (Workshop,
  HUD widgets/drawing, hotkeys/input, named events, services) plus the fork World API tail, fork ABI
  1.6 (minor 6). The addon still **declares ABI 1.1** explicitly in `kerosene_addon_info` (it no
  longer derives the value from `KEROSENE_ADDON_ABI_MINOR`, which is 6 in the fork header) and uses
  only stock ABI 1.0/1.1 calls. `kerosene_addon_init` now checks `api->size` only up to the last
  field it uses (`item_set_saved`, offset 312) instead of `sizeof(KeroseneApiV1)`, so a stock
  0.14.2-alpha host with its shorter official table (832 bytes vs the fork header's 1248) is
  accepted.
- Re-vendored `third_party/vicehook/` from the ViceHook **0.28.1** SDK shipped with Kerosene
  0.14.2-alpha (`sdk/vicehook` at tag `v0.14.2-alpha`, `0d799f4`): new `VERSION`, updated
  `ViceHook.def` (+165 exports, none removed), `inc/main.h` (GIF/font/atlas/styled-text APIs) and
  `NOTICE.md`, and a one-line `inc/natives.h` signature change for `OBJECT::GET_CLOSEST_OBJECT_OF_TYPE`
  (not used by LootEsp). `LICENSE` (MIT), `inc/nativecaller.h` and `inc/types.h` are byte-identical
  to before; the GPL-3.0-or-later SPDX headers stay. `third_party/vicehook/lib/ViceHook.lib` was
  regenerated from the new `ViceHook.def`. LootEsp's 8 imported ViceHook functions (`nativeInit`,
  `nativeCall`, `nativePush64`, `drawRect`, `drawText`, `logLine`, `getGameBase`, `getGameVersion`)
  are unchanged.
- **Game-build lock unchanged.** Kerosene 0.14.2-alpha still targets only game build 1.0.2.1
  (`1794606036`); `src/builds/b1794606036.h` and `src/builds/builds.h` are unchanged from
  0.13.1-alpha, so LootEsp's fixed object-pool/archetype/vtable offsets remain valid.
- Verified: clean `/W4` build rc 0 with no warnings or errors, exactly 3 exports
  (`kerosene_addon_info/init/shutdown`), byte-identical `/Brepro` output, `package.ps1` rc 0.

## 0.1.0 (re-vendored for Kerosene 0.13.1-alpha) — 2026-12-18

Rebuilt against Kerosene **0.13.1-alpha** (still **pre-release: not tested in game yet**). No feature
change; compatibility facts only:

- Re-vendored `include/kerosene_addon.h` and `third_party/vicehook/` from the Kerosene 0.13.1-alpha
  tag (additive: ABI 1.1 → 1.2 spawn calls; ViceHook gained exports, removed none; `natives.h`
  unchanged). `third_party/vicehook/lib/ViceHook.lib` regenerated from the new `ViceHook.def`.
- The addon still **declares ABI 1.1** and uses only 1.1 calls. Kerosene 0.13.1-alpha accepts that:
  it refuses only an addon built for a newer ABI than it has.
- **Game-build lock unchanged.** Kerosene 0.13.1-alpha still targets only game build 1.0.2.1
  (`1794606036`); `src/builds/b1794606036.h` and `src/builds/builds.h` are byte-identical to
  0.11.0-alpha, and no new build table supersedes it. The object-pool/vtable/handle offsets in
  `src/lootcore.cpp` therefore still stand.
- Verified: clean `/W4` build rc 0 with no warnings, exactly 3 exports
  (`kerosene_addon_info/init/shutdown`), byte-identical `/Brepro` output, reproducible zip.

## 0.1.0 — 2026-12-12

First public build. **Pre-release: not tested in game yet.**

- Loot ESP as a standalone Kerosene addon (ABI 1.1), built for GTA VI build 1.0.2.1 (title build
  `1794606036`). Other game builds show "Unavailable: needs game build 1.0.2.1" and do not scan.
- Ported from Kerosene's Loot ESP: pure-memory object-pool walk, `loot.txt` labels, categories and
  colours, carry/hide-on-me heuristics, marker styles (Dot / Corners / Frame / Label only), opacity,
  distance fade, labels, off-screen arrows and the status row.
- Loot ESP page: toggle, range 20–200 m, style, opacity, hide items on me, off-screen arrows, show
  distance, seven category toggles, status.
- Tools page: Log nearby objects, Log what I'm looking at, Object Finder, model list count.
- Settings persist in the addon's `values.ini`.
- The addon data folder gets a default `loot.txt` if none is installed.
- Licensed **GPL-3.0-or-later** (c) 2026 atatotata: the scan, label rules and loot check are ported
  from worldsmith (GPL-3.0-or-later), which sets the licence of the whole addon. Source:
  <https://github.com/atatotata/kerosene-addons/tree/main/addons/lootesp>.
- Vendored ViceHook SDK headers and import library (`third_party/vicehook/`, MIT and CC BY 4.0) and
  the Kerosene addon header (`include/`, MIT), so the build needs only Visual Studio.
- `package.ps1` builds and packs `dist/kerosene-lootesp-v0.1.0.zip` with a SHA-256 file.
- Known limits at this version: unverified in game, game-build locked, "hide/grey looted" are
  informational only, synchronous pool scan on `post_job`, English only.
