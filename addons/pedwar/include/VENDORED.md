# Vendored header

`include/kerosene_addon.h` is a verbatim copy of the Kerosene addon API header.
It is vendored so Ped War builds without a Kerosene trainer checkout.

- **Source repo:** https://github.com/otattemita/Kerosene
- **Branch:** `ker-wide145`
- **Commit:** `9a901b803848267a60f58860bae84af1475c8153` (`9a901b8`)
- **Addon ABI:** 1.15 (World API)
- **Vendored:** 2026-12-22
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand. Refresh it with `tools/vendor-header.ps1`, which
copies a current header from a trainer include directory and rewrites this file.
