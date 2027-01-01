# Vendored header

`kerosene_addon.h` is an unchanged copy of the addon API header from our Kerosene fork.

- **Source repo:** https://github.com/atatotata/Kerosene
- **Branch:** `integrate/kerosene-0.15.6`
- **Commit:** `cc42822fecf49f7658b6c0edb46b29e1464d7573` (Kerosene 0.15.6)
- **Addon ABI:** 1.22 (official Kerosene 0.15.0-alpha API 1.4 first, then the fork's World API: partner_side_relation, ped_indoors from 1.21, world_object_scan and world_object_break in 1.22)
- **SHA-256 (LF line endings, as committed):** `1D251405C815B691B787F11DF76893A286E211DF28DEFE79FDD087C4790B1FB9`
- **License:** MIT, same as Kerosene

The World API moved in ABI 1.21 and grew in 1.22, so fork builds with ABI 1.5 to 1.20 and addons built for them do not mix with this one.
Do not edit the header by hand.

## Vendored ViceHook SDK (`third_party\vicehook`)

Unchanged copy of the ViceHook SDK shipped with Kerosene 0.15.6: ViceHook 0.38.1
(`VERSION`, `LICENSE`, `NOTICE.md`, `ViceHook.def`, `inc\main.h`, `inc\nativecaller.h`, `inc\natives.h`, `inc\types.h`).
It replaces the 0.33.0 SDK from 0.15.0-alpha; all ViceHook exports and all native ids and signatures this addon uses are unchanged.
