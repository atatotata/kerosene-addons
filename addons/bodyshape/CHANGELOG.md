# Changelog

All notable changes to BodyShapeTakeover are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versions are the
addon's own (`0.1.0` is the first).

## [Unreleased]

- Rebuilt for Kerosene 0.15.6, World API 1.22: re-vendored include/kerosene_addon.h (ABI 1.22, SHA-256 1D251405...) and the ViceHook 0.38.1 SDK from Kerosene 0.15.6. No source changes; version stays 0.1.0.

## [0.1.0] - 2026-12-22

- Compiled only, not tested in game: rebuilt for the Kerosene 0.15.0 fork (addon ABI 1.21, ViceHook SDK 0.33.0). It does not load on older fork builds (ABI 1.5 to 1.20), because the World API moved. Update Kerosene and all addons together.

### Added

- **BodyShapeTakeover**, a standalone Kerosene addon (addon id
  `io.github.atatotata.bodyshape`, `BodyShapeTakeover.asi`, log prefix
  `bodyshape:`) that takes the Body Shape / Takeover functionality out of Stat
  Editor, which is stats-only from 0.3.0. It has its own root page,
  **Body Shape & Takeover** (not a link from Stat Editor), and exports only
  `kerosene_addon_info` / `kerosene_addon_init` / `kerosene_addon_shutdown`.
- Root page rows: Current Model, Body Shape Status, Controls Present, Body Fat,
  Body Muscle; 6 group pages (Chest, Belly & Waist, Hips & Butt, Legs, Arms &
  Shoulders, Back & Neck) with one `%` slider per control reported by
  `body_shape_info(...).controls` (cap 40, bounds-checked).
- **Exact NPC Copy** section (World API 1.8): Exact NPC Copy status row, saved
  **NPC Copy Radius** (1..50 m, default 15), **Copy Body from Nearest NPC**,
  **Clear Copied Body**.
- **Copy from Model** section (World API 1.10): **Choose a Model** link to the
  **Copy Body from Model** picker page with saved **Filter** text input,
  session-only **Page** (0..25), **Models on page**, **Model List** (up to 100
  per page), **Selected Model**, **Copy Body from Model**, **Clear Selection**.
- **Reset Current Model** / **Reset All Models** actions.
- **Remembered Takeover** section (World API 1.7): Remembered Model, Remembered
  Outfit and Takeover Status rows, **Auto-resume Takeover on Load** toggle
  synced from core (never `item_set_saved`), **Remember This Model Takeover**
  (worker job via `post_job`), **Forget Remembered Takeover**, **Resume Takeover
  Now**.
- Performance gating carried over unchanged from Stat Editor 0.2.3: the body
  sync (every 0.25 s), Exact NPC Copy poll (at most once a second) and catalog
  recount (30 s stale refresh) run only while the Body Shape UI is active (menu
  open per `get_state` or within 15 s of the last Body Shape / picker callback);
  the picker page is rebuilt only when the count, Filter, Page or selection
  changed.
- All World API calls are behind compiled-header ABI minor gates
  (`KEROSENE_ADDON_ABI_MINOR >= 7/8/10`) and runtime `KEROSENE_API_HAS` checks;
  the addon compiles cleanly against the stock Kerosene 0.14.2 header (ABI 1.3)
  and degrades to "Needs Kerosene World API 1.7/1.8/1.10" rows and notify-only
  actions there. It reports `abi_major = 1, abi_minor = 0`.
- Re-vendored `include/kerosene_addon.h` + `include/VENDORED.md` from the merged
  World-API lane (`lanes/ker-merged`, branch `feature/world-api-merged-0142`,
  commit `c13820a17a06b16d3e8c88a51889432a7b40a33e`, World API 1.12) with
  `tools/vendor-header.ps1`.
- Scaffolding copied from Stat Editor: `build.bat` (`/W4`, `KEROSENE_INCLUDE` /
  `VICEHOOK_SDK` overrides), `package.ps1` (`dist\kerosene-bodyshape-takeover-v0.1.0.zip`
  with `mods/BodyShapeTakeover.asi`, README.txt, LICENSE, THIRD-PARTY.md and
  `.sha256`), vendored ViceHook 0.28.1 SDK, CI/release workflows, MIT LICENSE.
- Not yet played in game by the author; on stock hosts without the World API the
  addon is inert and only reports the requirement.

### Rebuild for Kerosene 0.14.5-alpha

- **Re-vendored for Kerosene 0.14.5-alpha; same 0.1.0 addon, no source or
  behaviour changes.** `third_party/vicehook/` is now the ViceHook 0.29.2 SDK
  shipped with Kerosene 0.14.5-alpha (`VERSION`, `ViceHook.def`, `inc/main.h`,
  `inc/natives.h`; the 0.28.1 → 0.29.2 change is additive, the addon still
  exports only `kerosene_addon_info` / `kerosene_addon_init` /
  `kerosene_addon_shutdown` and reports `abi_major = 1, abi_minor = 0`).
- Re-vendor check: the Kerosene World-API fork rebased onto 0.14.5-alpha kept
  `include/kerosene_addon.h` byte-identical (ABI 1.12), so the vendored header
  is unchanged. Upstream 0.14.5 did not touch core `src/bodyshape.cpp` and the
  stock addon header is still ABI 1.3.
- Compatibility notes (README, README.txt, INSTALL.txt, THIRD-PARTY.md): on
  stock Kerosene 0.14.5-alpha the addon loads but stays inert for the
  World-API-only features (Body Shape, Takeover, exact body copy, Copy Body
  from Model); the World-API fork (ABI minor 12) enables Body Shape, Takeover
  and copy. Clean `/W4` build against the 0.14.5-alpha ViceHook SDK and a clean
  compile against the stock 0.14.5-alpha addon header.
