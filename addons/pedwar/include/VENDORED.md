# Vendored header

`include/kerosene_addon.h` is a verbatim copy of the Kerosene addon API header.
It is vendored so Ped War builds without a Kerosene trainer checkout.

- **Source repo:** https://github.com/ACDevkit/Kerosene.git
- **Branch:** `integrate/partner-air-host`
- **Commit:** `ab6e85a1d4096f079b0475ac9e4a80371a61fde6` (`ab6e85a`)
- **Addon ABI:** 1.21 (World API)
- **Vendored:** 2026-12-27
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand. Refresh it with `tools/vendor-header.ps1`, which
copies a current header from a trainer include directory and rewrites this file.
