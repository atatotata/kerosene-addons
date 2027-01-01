# Vendored header

`kerosene_addon.h` is an unchanged copy of the addon API header from our Kerosene 0.15.6 fork core.

- **Source repo:** https://github.com/atatotata/Kerosene
- **Branch:** `integrate/kerosene-0.15.6`
- **Commit:** `8fd56d110463a4ffc10f88da29ce67c2134afe92`
- **Addon ABI:** 1.22 (official Kerosene addon API 1.4 table first, then the fork's World API tail; 1.21 moved the official 1.4 table above the World API and appended partner_side_relation and ped_indoors; 1.22 appends world_object_scan and world_object_break after ped_indoors)
- **SHA-256 (LF line endings, as committed):** `1D251405C815B691B787F11DF76893A286E211DF28DEFE79FDD087C4790B1FB9`
- **License:** MIT, same as Kerosene

The World API moved in ABI 1.21, so fork builds with ABI 1.5 to 1.20 and addons built for them do not mix with this one.
Do not edit the header by hand.