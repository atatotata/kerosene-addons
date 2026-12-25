# Vendored header

`include/kerosene_addon.h` is a verbatim copy of the Kerosene addon API header.
It is vendored so Ped War builds without a Kerosene trainer checkout.

- **Source repo:** https://github.com/ACDevkit/Kerosene.git
- **Branch:** `feat/indoor-spawn-host`
- **Commit:** `b638a326f4500ad3403f75eb46310134a67d604c` (`b638a32`)
- **Addon ABI:** 1.20 (World API)
- **Vendored:** 2026-12-25
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand. Refresh it with `tools/vendor-header.ps1`, which
copies a current header from a trainer include directory and rewrites this file.

