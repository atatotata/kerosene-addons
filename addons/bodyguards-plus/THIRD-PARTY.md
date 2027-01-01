# Third-party material

Bodyguards+ is MIT licensed (see `LICENSE`). It includes or links the following
third-party material, which keeps its own terms.

## Kerosene (MIT)

- `src/bodyguardsplus.cpp` is ported from Kerosene's bodyguard code.
- `include/kerosene_addon.h` is vendored unchanged from the Kerosene World-API
  fork (atatotata/Kerosene, branch `integrate/kerosene-0.15.6`, commit
  `cc42822fecf49f7658b6c0edb46b29e1464d7573`; see `include/VENDORED.md`). It is a
  superset of stock Kerosene 0.15.6-alpha's addon API header (version 1.4; 1.3 by NaVAWU, 1.2
  spawning by Kyuhl): the stock 1.4 fields come first, unchanged,
  and the fork's World API (ABI 1.22) is appended after them.

Copyright (c) 2026 ACDevkit and the Kerosene contributors
(https://github.com/ACDevkit/Kerosene, https://kerosene.gg).
Licensed under the MIT License; the full text is included at the end of
`LICENSE`.

## ViceHook SDK (MIT; generated headers CC BY 4.0)

`third_party/vicehook/` contains the parts of the ViceHook SDK this addon needs
to build against: `inc/main.h`, `inc/nativecaller.h`, `inc/natives.h`,
`inc/types.h`, `ViceHook.def`, `LICENSE`, `NOTICE.md` and `VERSION`, copied
unchanged from Kerosene 0.15.6's `sdk/vicehook/` (ViceHook 0.38.1, up from 0.33.0); see
`include/VENDORED.md`.

- ViceHook's own code is MIT, Copyright (c) 2026 Ethan Aldrich
  (https://github.com/0x000NULL/vicehook). See `third_party/vicehook/LICENSE`.
- The generated `inc/natives.h` and the underlying native database are under
  CC BY 4.0. See `third_party/vicehook/NOTICE.md`.

## GTA VI NativeDB from ScriptHook VI (CC BY 4.0)

The native ids and signatures used through `third_party/vicehook/inc/natives.h`
come from the GTA VI NativeDB published by ScriptHook VI
(https://github.com/modpapi/scripthook-vi), licensed under
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). They are compiled
into `BodyguardsPlus.asi`; the addon binds each id to the running game through
ViceHook.

The licence covers only the rights its contributors hold in the database. It
grants nothing over GTA VI or other Rockstar Games / Take-Two material or
trademarks. This project is not affiliated with Rockstar Games, Take-Two, the
VIctory authors, ScriptHook VI, ViceHook, or the Kerosene authors.
