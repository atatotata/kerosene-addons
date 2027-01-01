# Third-party material

Map ESP is a standalone Kerosene addon. It contains code and data from the
projects below. Their licences apply to the named files, not to the whole
repository.

## Kerosene (MIT)

- Upstream: https://github.com/ACDevkit/Kerosene (https://kerosene.gg)
- Copyright (c) 2026 ACDevkit and the Kerosene contributors.
- Licence: MIT. The full notice is also appended to `LICENSE`.
- Ported material:
  - `MapEsp_Addon.cpp` is a port and rework of Kerosene's `src/mapesp.cpp`
    and `src/mapesp_link.h` (the built-in Map ESP feature) against the public
    addon API.
  - `include/kerosene_addon.h` is the Kerosene World API fork header: the stock
    Kerosene addon API table (ABI 1.4; its 1.3 part by NaVAWU,
    https://github.com/NaVAWU, from Kerosene pull request #30; 1.2 spawning by
    Kyuhl, https://github.com/Kyuhl, pull request #102) with the fork's extended
    World API tail appended after it (fork ABI minor 22, which adds
    `world_object_scan` and `world_object_break` after `ped_indoors`). This
    addon still reports ABI 1.1 and feature-detects every World API call.

## ViceHook SDK (MIT, with CC BY 4.0 native data)

- Upstream: https://github.com/0x000NULL/vicehook, release 0.38.1
  (https://github.com/0x000NULL/vicehook/releases/tag/v0.38.1), as shipped in
  Kerosene 0.15.6's `sdk/vicehook` (see `third_party/vicehook/VERSION`).
- Licence: MIT for ViceHook's own code, copyright (c) 2026 Ethan Aldrich.
  The full licence is in `third_party/vicehook/LICENSE`.
- Vendored files: `third_party/vicehook/inc/main.h`,
  `inc/nativecaller.h`, `inc/natives.h`, `inc/types.h`, `VERSION`,
  `LICENSE`, `NOTICE.md`, `ViceHook.def`. `build.bat` generates the import library from that `.def`.
- `inc/natives.h` is generated from the GTA VI NativeDB from ScriptHook VI
  (https://github.com/modpapi/scripthook-vi, commit `505c54a`), licensed
  CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/). Names, ids,
  argument types and confidence values come from that database. The licence
  covers only the rights its contributors hold in the database and grants
  nothing over GTA VI or other Rockstar Games / Take-Two material.
- `third_party/vicehook/NOTICE.md` keeps the upstream third-party notes,
  including the NativeDB attribution and the MinHook (BSD 2-Clause) note.
  MinHook is linked into ViceHook.dll at its own build time; no MinHook code
  is included here.

## Map marker data (CC BY 4.0)

- `mapmarkers.txt` is derived from the **Open GTA 6 Map** by fbritoferreira,
  https://fbritoferreira.github.io/gta6/, licensed CC BY 4.0
  (https://creativecommons.org/licenses/by/4.0/).
- Underlying landmark data: gtadb.org and contributors, https://map.gtadb.org,
  CC BY 4.0.
- Changes: the source data was reformatted to one marker per line as
  `group|kind|x|y|type|name`, grouped into loot, collectible, weapon,
  activity and other, and converted to game world X/Y with
  `gx = 32*x - 16384`, `gy = 16384 - 32*y`. No Z height is stored.

## Game

Kerosene and this addon contain no game code, data or assets. GTA VI, Grand
Theft Auto and Vice City are trademarks of Take-Two Interactive. This project
is not affiliated with or endorsed by Rockstar Games or Take-Two.
