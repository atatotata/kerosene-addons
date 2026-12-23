# Vendored header

`include/kerosene_addon.h` is a verbatim copy of the Kerosene addon API header.
It is vendored so Ped War builds without a Kerosene trainer checkout.

- **Source repo:** https://github.com/otattemita/Kerosene
- **Branch:** `ker-wide145`
- **Commit:** `c01e22ef3f743f095812251a83c5ad22c1e33a74` (`c01e22e`)
- **Addon ABI:** 1.15 (World API)
- **Vendored:** 2026-12-22
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand. Refresh it with `tools/vendor-header.ps1`, which
copies a current header from a trainer include directory and rewrites this file.
