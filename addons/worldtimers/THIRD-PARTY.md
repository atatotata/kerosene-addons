# Third-party material

World Timers is a standalone Kerosene addon. It contains material from the
projects below. Their licences apply to the named files, not to the whole
repository.

## Kerosene (MIT)

- Upstream: https://github.com/ACDevkit/Kerosene (https://kerosene.gg)
- Copyright (c) 2026 ACDevkit and the Kerosene contributors.
- Licence: MIT. The full notice is also appended to `LICENSE`.
- Vendored material:
  - `include/kerosene_addon.h` is the addon API header of the Kerosene fork
    with the World API (`kerosene-worldapi`, ABI 1.5 in that fork). Its stock
    part is the Kerosene 0.13.1-alpha addon API header (ABI 1.2 table) by
    NaVAWU (https://github.com/NaVAWU), from Kerosene pull request #30 (1.2
    spawning by Kyuhl, pull request #102); the fork's World API fields are
    appended after it. This addon reports addon ABI 1.1 and only expects the
    `world_timers_reset` field (ABI minor 5), feature-detected at run time.
  - `src/worldtimers_addon.cpp` is original code written against that public
    header; it calls no game native and includes no Kerosene source.

## ViceHook SDK (MIT, with CC BY 4.0 native data)

- Upstream: https://github.com/0x000NULL/vicehook, built from the
  `larp-support` branch (https://github.com/ACDevkit/vicehook/tree/larp-support).
- Licence: MIT for ViceHook's own code, copyright (c) 2026 Ethan Aldrich.
  The full licence is in `third_party/vicehook/LICENSE`.
- Vendored files: `third_party/vicehook/inc/main.h`, `inc/nativecaller.h`,
  `inc/natives.h`, `inc/types.h` and `ViceHook.def`. `build.bat` generates
  `ViceHook.lib` from that `.def` when building. The addon makes no native
  calls and imports no ViceHook functions; the SDK ships so the build works
  the same way as Kerosene's other addons and links cleanly.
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

## Game

Kerosene and this addon contain no game code, data or assets. GTA VI, Grand
Theft Auto and Vice City are trademarks of Take-Two Interactive. This project
is not affiliated with or endorsed by Rockstar Games or Take-Two.
