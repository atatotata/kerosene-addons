# Vendored header

`include/kerosene_addon.h` is a verbatim copy of the stock Kerosene addon API
header, vendored so Map ESP Contributor builds without a Kerosene trainer
checkout.

- **Source repo:** https://github.com/ACDevkit/Kerosene
- **Tag:** `v0.12.0-alpha`
- **Commit:** `b7ab6d319d63040d505060cc14e0655363188218`
- **Addon ABI:** 1.1 (stock, no World API)
- **Vendored:** 2026-12-15
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand. The release workflow checks out the commit above
when it needs to build a stock Kerosene for an integration test; it is not
needed to build this addon.
