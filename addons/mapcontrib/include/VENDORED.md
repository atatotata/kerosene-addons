# Vendored header

`include/kerosene_addon.h` is a verbatim (byte-for-byte, SHA-256
`487F08ECFB9D40BF9ED37E60A1D79EAA4BD1C8B7C86A465E343197DD6CF6BE7A`) copy of
the Kerosene addon API header from the atatotata fork, vendored so Map ESP
Contributor builds without a Kerosene trainer checkout.

- **Source repo:** https://github.com/atatotata/Kerosene (fork of
  https://github.com/ACDevkit/Kerosene)
- **Branch:** `feature/world-api-0.14.5`
- **Commit:** `496658349f3d39a286157d521cddf6e22872bcb2` (rebase on upstream
  `v0.14.5-alpha`, `b7c889337af42b31fd467815cd65faa8f42b17cd`)
- **Header ABI:** 1.12 (fork minor 12): the stock ABI 1.3 table (Kerosene
  `0.13.5` and later, by NaVAWU and Kyuhl) followed by the fork's World API
  tail. The header is byte-identical to the fork HEAD `4f592a68d0403e425f2c54e3d1cba74c32fa1f87`.
- **What the addon reports and uses:** ABI **1.1** explicitly (hard-coded
  literals in `kerosene_addon_info`, not `KEROSENE_ADDON_ABI_MINOR`, which is
  12 in this header). The addon calls only ABI 1.1 stock fields (menu, items,
  tick, job, log, notify, `get_data_dir`, `subscribe`) and no fork-only
  World API field; those remain gated behind `KEROSENE_API_HAS`.
- **Vendored:** 2026-12-22
- **License:** MIT (same as Kerosene; see `../LICENSE`)

Do not edit the header by hand; replace it only by a byte-copy from the source
commit above.
