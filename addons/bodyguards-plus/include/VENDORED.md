# Vendored header

`kerosene_addon.h` is an unchanged copy of the addon API header from our Kerosene fork.

- **Source repo:** https://github.com/atatotata/Kerosene
- **Branch:** `integrate/kerosene-0.15.0`
- **Commit:** `4b7a8961f57a3ec7cb2a33351325d8a45e5410c4`
- **Addon ABI:** 1.21 (official Kerosene 0.15.0-alpha API 1.4 first, then the fork's World API with partner_side_relation and ped_indoors)
- **SHA-256 (LF line endings, as committed):** `8297A7D8EF561EFCDEE0DE4A458E011FF8F593837E677FAC96E6A6533A04098B`
- **License:** MIT, same as Kerosene

The World API moved in ABI 1.21, so fork builds with ABI 1.5 to 1.20 and addons built for them do not mix with this one.
Do not edit the header by hand.
