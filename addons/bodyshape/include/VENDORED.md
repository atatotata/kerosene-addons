# Vendored header

`kerosene_addon.h` is an unchanged copy of the addon API header from our Kerosene fork.

- **Source repo:** https://github.com/atatotata/Kerosene
- **Branch:** `integrate/kerosene-0.15.0`
- **Commit:** `590da4e76efdd78d017e1a06f01d8883fba70f99`
- **Addon ABI:** 1.21 (official Kerosene 0.15.0-alpha API 1.4 first, then the fork's World API)
- **SHA-256 (LF line endings, as committed):** `982E8D669F176D8421764DBA078257889BCAE417FB5F97517E9D7C2CC5430B05`
- **License:** MIT, same as Kerosene

The World API moved in ABI 1.21, so fork builds with ABI 1.5 to 1.20 and addons built for them do not mix with this one.
Do not edit the header by hand.
