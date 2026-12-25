# Third-party material

Stat Editor is MIT licensed (see `LICENSE`). It includes or links the following
third-party material, which keeps its own terms.

## Kerosene (MIT)

- `src/statedit.cpp` follows the standalone-addon shape of Kerosene's addon
  API and copies the call shapes of core Kerosene's Health (Heal), Stamina
  (Unlimited Stamina) and Focus features. From 0.3.0 Stat Editor is stats-only
  and makes no World API calls; the Body Shape / exact NPC copy / catalog
  model copy / remembered takeover code and the 36-control fallback list moved
  to the separate BodyShapeTakeover addon (see its `THIRD-PARTY.md`).
- `include/kerosene_addon.h` is kept vendored unchanged from the Kerosene
  World-API fork (atatotata/Kerosene, branch `integrate/kerosene-0.15.0`, commit
  `590da4e76efdd78d017e1a06f01d8883fba70f99`; see `include/VENDORED.md`). It is a
  superset of stock Kerosene 0.15.0-alpha's addon API header (version 1.4; 1.3 by
  NaVAWU, 1.2 spawning by Kyuhl): the stock 1.4 fields come first, unchanged,
  and the fork's World API (ABI 1.21) is appended after them. From 0.3.0 Stat Editor
  uses only the stock fields, so the fork header is not needed any more; it is
  left as-is and the source still compiles against the stock 0.14.2 and
  0.15.0-alpha headers.

Copyright (c) 2026 ACDevkit and the Kerosene contributors
(https://github.com/ACDevkit/Kerosene, https://kerosene.gg).
Licensed under the MIT License; the full text is included at the end of
`LICENSE`.

## ViceHook SDK (MIT; generated headers CC BY 4.0)

`third_party/vicehook/` contains the parts of the ViceHook SDK this addon needs
to build against: `inc/main.h`, `inc/nativecaller.h`, `inc/natives.h`,
`inc/types.h`, `ViceHook.def`, `VERSION`, `LICENSE` and `NOTICE.md`, copied
unchanged from the SDK shipped with Kerosene 0.15.0-alpha (ViceHook 0.33.0). The
import library is not committed; `build.bat` generates it in `build\ViceHook.lib`
from `ViceHook.def`.

- ViceHook's own code is MIT, Copyright (c) 2026 Ethan Aldrich
  (https://github.com/0x000NULL/vicehook). See `third_party/vicehook/LICENSE`.
- The generated `inc/natives.h` and the underlying native database are under
  CC BY 4.0. See `third_party/vicehook/NOTICE.md`.

## GTA VI NativeDB from ScriptHook VI (CC BY 4.0)

The native ids and signatures used through `third_party/vicehook/inc/natives.h`
come from the GTA VI NativeDB published by ScriptHook VI
(https://github.com/modpapi/scripthook-vi), licensed under
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). They are compiled
into `StatEditor.asi`; the addon binds each id to the running game through
ViceHook.

The licence covers only the rights its contributors hold in the database. It
grants nothing over GTA VI or other Rockstar Games / Take-Two material or
trademarks. This project is not affiliated with Rockstar Games, Take-Two, the
VIctory authors, ScriptHook VI, ViceHook, or the Kerosene authors.
