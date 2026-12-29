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
    with the World API (`kerosene-worldapi` branch `integrate/kerosene-0.15.0`, rebased on
    upstream 0.15.0-alpha; ABI 1.21 overall in that fork), byte-copied from
    that fork. Its stock part is the
    Kerosene 0.15.0-alpha addon API header (ABI 1.4 table; 1.0 to 1.2 kept
    first) by NaVAWU (https://github.com/NaVAWU), from Kerosene pull request
    #30 (1.2 spawning by Kyuhl, pull request #102); the fork's World API
    fields follow, starting with `world_timers_reset` (the fork's ABI 1.6
    field, after `item_give`; its contract is unchanged in ABI 1.21). This
    addon reports addon ABI 1.1 and only expects the `world_timers_reset` field
    (fork ABI minor 6, still present in minor 21), feature-detected at run
    time with `KEROSENE_API_HAS`.
  - `src/worldtimers_addon.cpp` is original code written against that public
    header; it calls no game native and includes no Kerosene source.

## ViceHook SDK (MIT, with CC BY 4.0 native data)

- Upstream: https://github.com/0x000NULL/vicehook. Re-vendored from Kerosene
  tag `v0.15.0-alpha`, `sdk/vicehook` (the official ViceHook release 0.33.0;
  see `third_party/vicehook/VERSION`).
- Licence: MIT for ViceHook's own code, copyright (c) 2026 Ethan Aldrich.
  The full licence is in `third_party/vicehook/LICENSE`.
- Vendored files: `third_party/vicehook/inc/main.h`, `inc/nativecaller.h`,
  `inc/natives.h`, `inc/types.h`, `ViceHook.def`, `VERSION`, `LICENSE` and
  `NOTICE.md`. `build.bat` generates `ViceHook.lib` from that `.def` when
  building. The addon makes no native calls and imports no ViceHook functions;
  the SDK ships so the build works the same way as Kerosene's other addons and
  links cleanly.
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
