# Vendored header

`kerosene_addon.h` is an unchanged copy of the addon API header from our Kerosene fork.

- **Source repo:** https://github.com/atatotata/Kerosene
- **Branch:** `integrate/kerosene-0.15.6`
- **Commit:** `8fd56d110463a4ffc10f88da29ce67c2134afe92`
- **Addon ABI:** 1.22 (official Kerosene 0.15.6-alpha API 1.4 first, then the fork's World API with partner_side_relation, ped_indoors and the object calls)
- **SHA-256 (as vendored):** `1D251405C815B691B787F11DF76893A286E211DF28DEFE79FDD087C4790B1FB9`
- **License:** MIT, same as Kerosene

Upstream 0.15.6 left the addon header unchanged; the fork moved the World API on in ABI 1.22 (object scan/break).
The World API moved in ABI 1.21, so fork builds with ABI 1.5 to 1.20 and addons built for them do not mix with this one.
Do not edit the header by hand.

## Vendored ViceHook SDK

`third_party/vicehook/` holds the parts of the ViceHook SDK this addon builds against: `inc/main.h`,
`inc/nativecaller.h`, `inc/natives.h`, `inc/types.h`, `ViceHook.def`, `LICENSE`, `NOTICE.md` and `VERSION`, copied
unchanged from Kerosene 0.15.6's `sdk/vicehook/` (ViceHook 0.38.1, up from 0.33.0).
