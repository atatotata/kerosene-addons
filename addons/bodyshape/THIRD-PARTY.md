# Third-party material

BodyShapeTakeover is MIT licensed (see `LICENSE`). It includes or links the
following third-party material, which keeps its own terms.

## Kerosene (MIT)

- `src/bodyshape.cpp` follows the standalone-addon shape of Kerosene's addon
  API and calls the fork's World API 1.7 functions for Body Shape
  (`body_shape_info`, `body_shape_control`, `body_shape_set`,
  `body_shape_reset`) and remembered takeover (`takeover_info`,
  `takeover_remember`, `takeover_forget`, `takeover_set_auto`,
  `takeover_resume_now`), the World API 1.8 exact body copy functions
  (`body_shape_copy_from_ped`, `body_shape_copy_nearest`,
  `body_shape_copy_info`, `body_shape_copy_clear`), the World API 1.10 Model
  Changer catalog / model copy functions (`body_shape_model_count`,
  `body_shape_model_info`, `body_shape_copy_from_model`), plus the 36-control
  label/range fallback list from core Kerosene's `bodyshape.cpp`, only when the
  compiled header and the running host both provide them.
- `include/kerosene_addon.h` is vendored unchanged from the Kerosene World-API
  fork (atatotata/Kerosene, branch `feature/world-api-merged-0142`, commit
  `c13820a17a06b16d3e8c88a51889432a7b40a33e`; see `include/VENDORED.md`). The
  fork rebased onto Kerosene 0.14.5-alpha kept that header byte-identical, so the
  vendored file is unchanged for 0.14.5. It is a superset of stock Kerosene's
  addon API header (0.14.2-alpha and 0.14.5-alpha are the same bytes; version
  1.3 by NaVAWU; 1.2 spawning by Kyuhl): the stock 1.3 fields come first,
  unchanged, and the fork's World API (ABI 1.12) is appended after them.

Copyright (c) 2026 ACDevkit and the Kerosene contributors
(https://github.com/ACDevkit/Kerosene, https://kerosene.gg).
Licensed under the MIT License; the full text is included at the end of
`LICENSE`.

## ViceHook SDK (MIT; generated headers CC BY 4.0)

`third_party/vicehook/` contains the parts of the ViceHook SDK this addon needs
to build against: `inc/main.h`, `inc/nativecaller.h`, `inc/natives.h`,
`inc/types.h`, `ViceHook.def`, `VERSION`, `LICENSE` and `NOTICE.md`, copied
unchanged from the SDK shipped with Kerosene 0.14.5-alpha (ViceHook 0.29.2;
the 0.28.1 → 0.29.2 update is additive, so the addon's own export list is
unchanged).

- ViceHook's own code is MIT, Copyright (c) 2026 Ethan Aldrich
  (https://github.com/0x000NULL/vicehook). See `third_party/vicehook/LICENSE`.
- The generated `inc/natives.h` and the underlying native database are under
  CC BY 4.0. See `third_party/vicehook/NOTICE.md`.

## GTA VI NativeDB from ScriptHook VI (CC BY 4.0)

The native ids and signatures declared through
`third_party/vicehook/inc/natives.h` come from the GTA VI NativeDB published by
ScriptHook VI (https://github.com/modpapi/scripthook-vi), licensed under
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). The shared SEH
native guard in `BodyShapeTakeover.asi` is compiled against them; the Body
Shape / Takeover features themselves call Kerosene World API functions.

The licence covers only the rights its contributors hold in the database. It
grants nothing over GTA VI or other Rockstar Games / Take-Two material or
trademarks. This project is not affiliated with Rockstar Games, Take-Two, the
VIctory authors, ScriptHook VI, ViceHook, or the Kerosene authors.
