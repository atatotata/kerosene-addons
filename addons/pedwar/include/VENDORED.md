# Vendored header

`include/kerosene_addon.h` is a verbatim copy of the Kerosene addon API header.
It is vendored so Ped War builds without a Kerosene trainer checkout.

- **Source repo:** https://github.com/atatotata/Kerosene
- **Branch:** `feature/world-api-0.14.2`
- **Commit:** `aeb8e62e052597bde479a2e65f21faf7446920ac` (`aeb8e62`)
- **Addon ABI:** 1.9 (World API; fork ABI minor 9 on upstream Kerosene v0.14.2-alpha `4ca0a3c`; stock ABI 1.3 fields unchanged and first, World API appended after them, ending with `world_ped_limit`)
- **Vendored:** 2026-12-21
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand. Refresh it with `tools/vendor-header.ps1`, which
copies a current header from a trainer include directory and rewrites this file.

