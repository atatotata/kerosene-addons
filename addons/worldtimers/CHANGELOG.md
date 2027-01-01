# Changelog

## 0.1.0 - 2026-12-22

- Compiled only, not tested in game: rebuilt for Kerosene 0.15.6, World API 1.22 (addon ABI 1.22, ViceHook SDK 0.38.1). No source change: the API and SDK changes are additive only. It does not load on older fork builds (ABI 1.5 to 1.20), because the World API moved.

- Compiled only, not tested in game: rebuilt for the Kerosene 0.15.0 fork (addon ABI 1.21, ViceHook SDK 0.33.0). It does not load on older fork builds (ABI 1.5 to 1.20), because the World API moved. Update Kerosene and all addons together.

- First scaffold of **World Timers** as a standalone Kerosene addon (v0.1.0,
  addon ABI 1.1, pre-release, not functional yet). A `World Timers` page under
  Addons with a Status row and four manual actions: Reset Gang Hideout Timers
  (mask 1), Reset Vehicle Fence Timers (mask 2: sale cooldown + daily cap),
  Reset Vendor Timers (mask 4) and Reset All Open-World Timers (mask 1|2|4).
  Each action posts one `post_job` worker job that calls the Kerosene World
  API `world_timers_reset`; one job in flight at a time; the result is shown
  by notification and a throttled log line. Nothing runs automatically and no
  options are saved.
- The reset backend is **not mapped yet** for game build 1.0.2.1
  (`1794606036`): no timer address, offset or signature is known, so the API
  answers `-KEROSENE_ERROR` and touches nothing. Every action therefore
  reports `0 timers reset; timer map not available for this game build` and
  the Status row says so. It has not been tested in a live game session.
- Feature-detects `world_timers_reset` with `KEROSENE_API_HAS` (which checks
  `api->size` against the field's offset in `KeroseneApiV1`): on stock
  Kerosene 0.14.5-alpha (addon ABI minor 3, table ends at `addon_info`, no
  World API field) the addon loads and the page shows `Needs Kerosene World
  API 1.6 (world_timers_reset)`; the field is never touched there. On the
  custom fork (ABI 1.12 overall, minor 12; `world_timers_reset` is still the
  ABI 1.6 field after `item_give`, with later fork fields appended after it)
  the check is true and the call is made; its unmapped backend still answers
  `-KEROSENE_ERROR`.
- Updated for Kerosene 0.14.5-alpha: re-vendored `include/kerosene_addon.h`
  byte-for-byte from the fork (`kerosene-worldapi` lane `ker-merged`, ABI
  1.12, minor 12; stock ABI 1.3 prefix plus the World API fields,
  `world_timers_reset` unchanged after `item_give`) and re-vendored
  `third_party/vicehook` from Kerosene tag `v0.14.5-alpha` `sdk/vicehook`
  (ViceHook 0.29.2; `ViceHook.lib` is still generated from `ViceHook.def` by
  `build.bat`). No behaviour change: the addon still reports addon ABI 1.1 and
  stays inert with the unmapped backend.
- Rebased on Kerosene 0.14.2-alpha (previous update): re-vendored
  `include/kerosene_addon.h` byte-for-byte from `kerosene-worldapi` branch
  `feature/world-api-0.14.2` (ABI 1.6, minor 6; stock ABI 1.3 prefix plus the
  World API tail, `world_timers_reset` appended last) and re-vendored
  `third_party/vicehook` from Kerosene tag `v0.14.2-alpha` `sdk/vicehook`
  (ViceHook 0.28.1, now with `VERSION`; `ViceHook.lib` is still generated
  from `ViceHook.def` by `build.bat`). No behaviour change: the addon still
  reports addon ABI 1.1 and stays inert with the unmapped backend.
- `package.ps1` builds `dist\kerosene-worldtimers-v0.1.0.zip` (forward-slash
  entries) plus `.sha256` and ASCII `dist\RELEASE_NOTES.md`.
