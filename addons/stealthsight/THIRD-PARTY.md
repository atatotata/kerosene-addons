# Third-party components

Stealth Sight is MIT-licensed (see `LICENSE`). It builds against two vendored SDKs; neither is modified by
this addon, and neither is redistributed beyond what this repository already vendors.

## Kerosene addon API header

`include/kerosene_addon.h` — the Kerosene addon API (ABI 1.22 in this vendored copy). It declares the addon
manifest, the `KeroseneApiV1` entry points (menu, settings persistence, World API), and the event/handle
types the addon uses. Copyright belongs to the Kerosene project; used under the terms in that header.

## ViceHook SDK

`third_party/vicehook/` — the ViceHook SDK headers (`inc/nativecaller.h`, `inc/natives.h`, `inc/main.h`,
`inc/types.h`) and the import library definition used to link `ViceHook.lib`; ViceHook 0.38.1 from Kerosene 0.15.6. Native ids and signatures
come from `natives.h`; typed calls go through `vh::invoke` in `nativecaller.h`. Copyright belongs to the
ViceHook project; used under the terms in those headers.

The addon probes that informed the design (`see-base`, lanes `see_probe`/`see_rays`/`see_react`) are
read-only references and are not part of this build.
