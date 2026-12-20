# Vendored header

`kerosene_addon.h` is copied unchanged from the Kerosene **fork** at
atatotata/Kerosene, branch `feat/ped-ammo`:

- **Source repo:** https://github.com/atatotata/Kerosene
- **Branch:** `feat/ped-ammo`
- **Commit:** `f85f5a12538d2161d8c6476115dbdf5d11aa0b48` (`f85f5a1`, "ped_ammo_set: untrack without FINITE needs no weapon (unarmed ped restore path)")
- **Vendored:** 2026-12-20
- **Addon ABI:** 1.3 (fork; the World API fields are appended after the stock ABI 1.2 prefix)
- **License:** MIT (same as Kerosene; see `../LICENSE`)
- **SHA-256 of the vendored file (LF line endings, as committed):** `E1D4ACFA0A43C53477414B5CEF6617F724467AB73E07C6C40C9627FECAC53F6B`

Layout: a **superset** of stock Kerosene 0.13.1's `KeroseneApiV1`. The stock
ABI 1.2 field prefix is byte-identical (all of upstream's fields, in the same
order, ending at `get_player_position`); the fork then appends its World API
(`player_pos` onward) and adds no fields in between. ABI major stays 1, minor
becomes 3.

Stat Editor does not use the World API (it needs no ped-ammo call). It gates on
the **stock prefix** only (see `kerosene_addon_init` in `../src/statedit.cpp`):
init requires only the ABI 1.0 fields the addon calls unconditionally
(`register_tick`, `menu_create`, `add_toggle`, `add_int`, `add_float`,
`add_info`, `log`), and the newer ones it uses when present (`add_header`,
`item_set_saved`, `item_set_badge`) are behind `KEROSENE_API_HAS`. Its
`kerosene_addon_info` reports addon ABI minor 0, so stock Kerosene 0.12/0.13
(1.x) and the fork (1.3) all load it.

Do not edit the header by hand; re-vendor it with `../tools/vendor-header.ps1`.
