# Vendored header

`include/kerosene_addon.h` is a verbatim copy of the Kerosene addon API header.
It is vendored so Ped War builds without a Kerosene trainer checkout.

- **Source repo:** https://github.com/ACDevkit/Kerosene.git
- **Branch:** `integrate/partner-air-host`
- **Commit:** `37e1357c6690a5bef9deeb3ec40d8599126bbd14` (`37e1357`)
- **Addon ABI:** 1.21 (World API)
- **Vendored:** 2026-12-27
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand. Refresh it with `tools/vendor-header.ps1`, which
copies a current header from a trainer include directory and rewrites this file.

