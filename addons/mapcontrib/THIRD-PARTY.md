# Third-party material

Map ESP Contributor is a standalone Kerosene addon. It contains code and data
from the projects below. Their licences apply to the named files, not to the
whole repository.

## Kerosene (MIT)

- Upstream: https://github.com/ACDevkit/Kerosene (https://kerosene.gg)
- Copyright (c) 2026 ACDevkit and the Kerosene contributors.
- Licence: MIT. The full notice is also appended to `LICENSE`.
- Used material:
  - `include/kerosene_addon.h` is the stock Kerosene 0.12.0-alpha addon API
    header (ABI 1.1), by NaVAWU (https://github.com/NaVAWU), from Kerosene pull
    request #30. See `include/VENDORED.md` for the exact commit.
  - The addon API (menus, items, ticks, jobs, log, notify) is called only
    through this public header.

## ViceHook SDK (MIT, with CC BY 4.0 native data)

- Upstream: https://github.com/0x000NULL/vicehook, built from the
  `larp-support` branch (https://github.com/ACDevkit/vicehook/tree/larp-support).
- Licence: MIT for ViceHook's own code, copyright (c) 2026 Ethan Aldrich.
  The full licence is in `third_party/vicehook/LICENSE`.
- Vendored files: `third_party/vicehook/inc/main.h`,
  `inc/nativecaller.h`, `inc/natives.h`, `inc/types.h`, `ViceHook.def` and
  the import library `lib/ViceHook.lib` generated from that `.def`.
- Only `nativeInit`, `nativePush64` and `nativeCall` are used, to read the
  player ped and its coordinates. No `natives.h` entries are compiled in.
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
