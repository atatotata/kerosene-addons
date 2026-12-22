# Vendored header

`include/kerosene_addon.h` is a verbatim copy of the Kerosene addon API header.
It is vendored so Ped War builds without a Kerosene trainer checkout.

- **Source repo:** https://github.com/atatotata/Kerosene
- **Branch:** `feature/world-api-merged-0142`
- **Commit:** `c13820a17a06b16d3e8c88a51889432a7b40a33e` (`c13820a`)
- **Addon ABI:** 1.12 (World API; fork ABI minor 12 on upstream Kerosene v0.14.2-alpha `4ca0a3c`; stock ABI 1.3 fields unchanged and first, World API appended after them: 1.9 `world_ped_limit`; 1.10 `body_shape_model_count` / `body_shape_model_info` / `body_shape_copy_from_model`; 1.11 `wanted_state_get`; 1.12 `spawn_vehicle_crew_model` / `spawn_air_crew_model` / `spawn_boat_crew_model`)
- **Vendored:** 2026-12-21
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand. Refresh it with `tools/vendor-header.ps1`, which
copies a current header from a trainer include directory and rewrites this file.
