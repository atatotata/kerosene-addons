# Vendored header

`include/kerosene_addon.h` is a verbatim (byte-for-byte, SHA-256
`C46C112F2D8C751F71A1B07E814297EBDFD2EA71685557763B69374F3975122E`) copy of
the Kerosene addon API header from the atatotata fork, vendored so Map ESP
Contributor builds without a Kerosene trainer checkout.

- **Source repo:** https://github.com/atatotata/Kerosene (fork of
  https://github.com/ACDevkit/Kerosene)
- **Branch:** `feature/world-api-0.14.2`
- **Commit:** `212cf011b6fb3f4ece6897baf0f57a0c166067e0` (rebase on upstream
  `v0.14.2-alpha`, `0d799f49cad295bd611cc6bdcd93ab3e604b825d`)
- **Header ABI:** 1.6 (fork minor 6): the stock ABI 1.3 table (Kerosene
  `0.13.5` and later, by NaVAWU and Kyuhl) followed by the fork's World API
  tail.
- **What the addon reports and uses:** ABI **1.1** explicitly (hard-coded
  literals in `kerosene_addon_info`, not `KEROSENE_ADDON_ABI_MINOR`, which is
  6 in this header). The addon calls only ABI 1.1 stock fields (menu, items,
  tick, job, log, notify, `get_data_dir`, `subscribe`) and no fork-only
  World API field; those remain gated behind `KEROSENE_API_HAS`.
- **Vendored:** 2026-12-21
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand; replace it only by a byte-copy from the source
commit above.
