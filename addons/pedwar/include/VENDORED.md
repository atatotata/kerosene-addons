# Vendored header

`include/kerosene_addon.h` is a verbatim copy of the Kerosene addon API header.
It is vendored so Ped War builds without a Kerosene trainer checkout.

- **Source repo:** https://github.com/otattemita/Kerosene
- **Branch:** `ker-wide145`
- **Commit:** `73ee304744a466808e2f40cdaf03d0601600e9ef` (`73ee304`)
- **Addon ABI:** 1.17 (World API)
- **Vendored:** 2026-12-24
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand. Refresh it with `tools/vendor-header.ps1`, which
copies a current header from a trainer include directory and rewrites this file.
