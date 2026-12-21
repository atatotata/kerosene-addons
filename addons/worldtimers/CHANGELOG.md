# Changelog

## Unreleased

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
- Feature-detects `world_timers_reset` with `KEROSENE_API_HAS`: on stock
  Kerosene 0.13.1 (no World API 1.5) the addon loads and the page shows
  `Needs Kerosene World API 1.5 (world_timers_reset)`; the field is never
  touched there.
- Vendored `include/kerosene_addon.h` from the Kerosene World API 1.5 fork
  (ABI minor 5) and the ViceHook SDK (`third_party/vicehook`, `ViceHook.lib`
  generated from `ViceHook.def` by `build.bat`). `package.ps1` builds
  `dist\kerosene-worldtimers-v0.1.0.zip` (forward-slash entries) plus
  `.sha256` and ASCII `dist\RELEASE_NOTES.md`.
