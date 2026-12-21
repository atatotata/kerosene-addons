# Changelog

All notable changes to Stat Editor are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versions are the
addon's own (`0.1.0` is the first).

## [Unreleased]

### Changed

- Rebased on upstream Kerosene `v0.14.2-alpha` (addon ABI 1.3, game build
  `1794606036` unchanged): re-vendored `include/kerosene_addon.h` from the
  World-API fork `feature/world-api-0.14.2` (`212cf01`, stock ABI 1.3 prefix +
  World API tail, fork ABI 1.6) and the ViceHook SDK from `v0.14.2-alpha`
  (ViceHook 0.28.1). The addon still reports addon ABI 1.0 and gates every
  newer field with `KEROSENE_API_HAS`, so stock 0.14.2 (minor 3) loads it.
  No behaviour change.

## [0.1.0] - 2026-12-20

### Added

- First release: a standalone Kerosene addon with one page, "Stat Editor".
- Manual value editors and Lock toggles for the player's **Health**,
  **Stamina** and **Focus**, each with a live readout row (throttled 0.5 s).
- Values apply as soon as the editor is changed and when a Lock is switched
  on; a Lock re-checks every ~0.45 s and re-applies the chosen value if it
  drifted, and never touches the player while the player ped is missing or
  dead.
- The chosen values are saved through Kerosene's own saved menu items; Lock
  toggles start off every session.
- Health uses the same calls as core Kerosene's Heal. Stamina and Focus
  setters are experimental: each user change logs what the game read back
  (`statedit: ...` lines in ViceHook.log).
- Loads on stock Kerosene 0.12/0.13 (addon ABI 1.0-1.2) and on the ABI 1.3
  World-API fork; the vendored header is the fork's `feat/ped-ammo` header
  (`f85f5a1`).
