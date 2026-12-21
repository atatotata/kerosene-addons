# Vendored header

`kerosene_addon.h` is copied unchanged from the Kerosene **fork** at
atatotata/Kerosene, branch `feature/world-api-0.14.2`:

- **Source repo:** https://github.com/atatotata/Kerosene
- **Branch:** `feature/world-api-0.14.2`
- **Commit:** `212cf011b6fb3f4ece6897baf0f57a0c166067e0` (`212cf01`, "Rebase fix: fork ABI 1.6 (minor 6) on upstream 0.14.2, restore World API helpers")
- **Vendored:** 2026-12-21
- **Addon ABI:** 1.6 (fork; the stock ABI 1.3 fields come first, the World API is appended after `addon_info`)
- **License:** MIT (same as Kerosene; see `../LICENSE`)
- **SHA-256 of the vendored file (LF line endings, as committed):** `3E3BB2DBADA37412D18C0EA6C254DCD0C898274331233AD914DB972602DC83D1`

Layout: a **superset** of stock Kerosene 0.14.2's `KeroseneApiV1` (ABI 1.3).
The stock ABI 1.3 field prefix is byte-identical (all of upstream's fields, in
the same order, ending at `addon_info`); the fork then appends its World API
(`player_pos` onward) and adds no fields in between. ABI major stays 1, minor
becomes 6.

Stat Editor does not use the World API (it needs no ped-ammo, World or
spawn call). It gates on the **stock prefix** only (see `kerosene_addon_init`
in `../src/statedit.cpp`): init requires only the ABI 1.0 fields the addon
calls unconditionally (`register_tick`, `menu_create`, `add_toggle`, `add_int`,
`add_float`, `add_info`, `log`), and the newer ones it uses when present
(`add_header`, `item_set_saved`, `item_set_badge`) are behind
`KEROSENE_API_HAS`. Its `kerosene_addon_info` reports addon ABI minor 0, so
stock Kerosene 0.12/0.13/0.14.2 (1.x) and the ABI 1.6 fork all load it.

Do not edit the header by hand; re-vendor it with `../tools/vendor-header.ps1`.
