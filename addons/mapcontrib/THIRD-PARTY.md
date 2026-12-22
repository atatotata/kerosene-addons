# Third-party material

Map ESP Contributor is a standalone Kerosene addon. It contains code and data
from the projects below. Their licences apply to the named files, not to the
whole repository.

## Kerosene (MIT)

- Upstream: https://github.com/ACDevkit/Kerosene (https://kerosene.gg)
- Copyright (c) 2026 ACDevkit and the Kerosene contributors.
- Licence: MIT. The full notice is also appended to `LICENSE`.
- Used material:
  - `include/kerosene_addon.h` is the Kerosene v0.14.5-alpha addon API header
    from the atatotata fork (`feature/world-api-0.14.5`, commit `4966583`):
    the stock ABI 1.3 table (Kerosene 0.13.5 and later), by NaVAWU
    (https://github.com/NaVAWU, pull request #30) with ABI 1.2 spawn calls by
    Kyuhl (https://github.com/Kyuhl, pull request #102), plus the fork's
    World API tail (fork ABI 1.12, minor 12). See `include/VENDORED.md` for the
    exact commits and hash. The addon reports and calls only stock ABI 1.1.
  - The addon API (menus, items, ticks, jobs, log, notify) is called only
    through this public header.

## ViceHook SDK (MIT, with CC BY 4.0 native data)

- Re-vendored for Kerosene **v0.14.5-alpha** from upstream tag
  `v0.14.5-alpha` (commit `b7c8893`), `sdk/vicehook` at **ViceHook 0.29.2**
  (the official release, https://github.com/0x000NULL/vicehook/releases/tag/v0.29.2);
  no longer the `larp-support` branch.
- Licence: MIT for ViceHook's own code, copyright (c) 2026 Ethan Aldrich.
  The full licence is in `third_party/vicehook/LICENSE`.
- Vendored files: `third_party/vicehook/LICENSE`, `NOTICE.md`, `VERSION`,
  `ViceHook.def`, `inc/main.h`, `inc/nativecaller.h`, `inc/natives.h`,
  `inc/types.h`, and the import library `lib/ViceHook.lib` generated from that
  `.def` with `lib.exe` (306 exports).
- Only `nativeInit`, `nativePush64` and `nativeCall` are used, to read the
  player ped and its coordinates. Their `main.h` signatures are unchanged
  (`void nativeInit(uint64_t id)`, `void nativePush64(uint64_t cell)`,
  `uint64_t* nativeCall()`). No `natives.h` entries are compiled in.
- `inc/natives.h` is generated from the GTA VI NativeDB from ScriptHook VI
  (https://github.com/modpapi/scripthook-vi, commit `505c54a`), licensed
  CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/). Names, ids,
  argument types and confidence values come from that database. The licence
  covers only the rights its contributors hold in the database and grants
  nothing over GTA VI or other Rockstar Games / Take-Two material.
- `third_party/vicehook/NOTICE.md` keeps the upstream third-party notes,
  including the NativeDB attribution, MinHook (BSD 2-Clause), VISE plugin
  headers (MIT), gta6-mod-sdk (MIT), QuickJS (MIT), Roslyn (MIT), Lua 5.4.7
  (MIT), Luau 0.750 (MIT), vicerpf (MIT) and bcpack-rs. None of those
  components is compiled into this addon; they are linked into ViceHook.dll at
  its own build time.

## Map marker data (CC BY 4.0)

Map ESP Contributor does not ship marker data. At the user's request it
downloads `locations.json` from the **Open GTA 6 Map** by fbritoferreira,
https://fbritoferreira.github.io/gta6/, licensed CC BY 4.0
(https://creativecommons.org/licenses/by/4.0/), and converts it to
`mapmarkers.txt` in the addon's data folder.

- Underlying landmark data: gtadb.org and contributors, https://map.gtadb.org,
  CC BY 4.0.
- Changes made by the addon: reformatting to one marker per line as
  `group|kind|x|y|type|name|id`, grouping into loot, collectible, weapon,
  activity and other, and converting to game world X/Y with
  `gx = 32*x - 16384`, `gy = 16384 - 32*y`. No Z height is stored.
- The generated file keeps attribution headers naming Open GTA 6 Map
  (fbritoferreira), gtadb.org and contributors, and CC BY 4.0.
- The reporting actions build links to the Open GTA 6 Map's own GitHub issue
  forms at https://github.com/fbritoferreira/gta6/issues/new; nothing is
  submitted without the user reviewing it in the browser.

## Game

Kerosene and this addon contain no game code, data or assets. GTA VI, Grand
Theft Auto and Vice City are trademarks of Take-Two Interactive. This project
is not affiliated with or endorsed by Rockstar Games or Take-Two.
