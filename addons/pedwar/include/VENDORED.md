# Vendored header

`include/kerosene_addon.h` is a verbatim copy of the Kerosene addon API header.
It is vendored so Ped War builds without a Kerosene trainer checkout.

- **Source repo:** https://github.com/ACDevkit/Kerosene.git
- **Branch:** `feat/ped-indoors`
- **Commit:** `c5e44c1d0a2eb1a43ff58cde10d10bb989efc4da` (`c5e44c1`)
- **Addon ABI:** 1.21 (World API)
- **Vendored:** 2026-12-27
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand. Refresh it with `tools/vendor-header.ps1`, which
copies a current header from a trainer include directory and rewrites this file.
