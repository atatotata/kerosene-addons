# LootEsp — copyright, licence and third-party material

## Copyright and licence

- Copyright (c) 2026 atatotata.
- Licensed under the **GNU General Public License, version 3 or (at your option) any later version**
  (**GPL-3.0-or-later**). The full licence text is in `LICENSE` (verbatim copy of
  <https://www.gnu.org/licenses/gpl-3.0.txt>).
- Source code for every release is published at
  <https://github.com/atatotata/kerosene-addons/tree/main/addons/lootesp>. Shipping this file and `LICENSE` next to the
  binary, with the source available there, satisfies the GPL's source-offer requirement for the
  release zip.

LootEsp is GPL-3.0-or-later because it contains code ported from worldsmith, which is
GPL-3.0-or-later. It also contains code ported from Kerosene (MIT) and vendors the ViceHook SDK
(MIT, plus a generated header under CC BY 4.0). Each part keeps its own notice, reproduced below.

## worldsmith (GPL-3.0-or-later)

- Upstream: <https://github.com/worldsmithh/WorldSmithTrainerVI>
- Licence: GNU General Public License, version 3 or later.
- Ported: the object-pool scan approach, the `loot.txt` model-key/label format and rules, and the
  looted-container check that this addon keeps as informational rows. `src/lootcore.cpp`,
  `src/game.cpp`, `data/loot.txt` and the Tools page derive from it, through Kerosene.

## Kerosene (MIT)

- Upstream: <https://github.com/ACDevkit/Kerosene> (mirror: <https://git.kerosene.gg/ACDevKit/Kerosene>)
- Licence: MIT, copyright (c) 2026 ACDevkit and the Kerosene contributors.
- Ported files: `src/lootesp.cpp`, `src/lootcore.cpp`, `src/lootcore.h`, `src/game.cpp`,
  `src/game.h`, `src/util.h` carry the Loot ESP module of Kerosene (`src/loot.cpp` and its
  visuals/menu wiring), rewritten against the public addon API.

Full Kerosene MIT notice, kept as the MIT licence requires:

```
MIT License

Copyright (c) 2026 ACDevkit and the Kerosene contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Kerosene addon API header (MIT)

- `include/kerosene_addon.h` is vendored unchanged (byte copy) from the Kerosene fork's 0.14.2 tree
  (`kerosene-worldapi`, branch `feature/world-api-0.14.2`, commit `212cf01`, SHA-256
  `C46C112F2D8C751F71A1B07E814297EBDFD2EA71685557763B69374F3975122E`; previously Kerosene
  0.13.1-alpha's ABI 1.2 header). It carries upstream Kerosene 0.14.2-alpha's public ABI 1.3 fields
  first (the Workshop manifest/workshop calls, HUD widgets and drawing, hotkeys/input, named events,
  addon requirements and services) and then appends the fork's World API tail, for fork ABI 1.6
  (minor 6). This addon still declares and uses only stock ABI 1.1 calls, so stock hosts accept it.
  Upstream header by NaVAWU (pull request #30; the 1.2 spawning calls are by Kyuhl, pull request
  #102; 1.3 additions by the Kerosene contributors), MIT-licensed as part of Kerosene (notice
  above). Its own comments are kept intact.

## ViceHook SDK (MIT; `inc/natives.h` CC BY 4.0)

Vendored under `third_party/vicehook/` from the ViceHook **0.28.1** SDK that ships with Kerosene
0.14.2-alpha (previously the 0.13.0-based SDK shipped with Kerosene 0.13.1-alpha, and before that
0.11.0-alpha), including its `VERSION` file. The SDK's own `LICENSE` and `NOTICE.md` are copied
verbatim into that folder.

- ViceHook: <https://github.com/0x000NULL/vicehook>, MIT, copyright (c) 2026 Ethan Aldrich. The
  MIT licence covers ViceHook's own code.
- `third_party/vicehook/inc/natives.h` is generated from the GTA VI NativeDB, which is CC BY 4.0:
  `nativedb/db/1794606036/native_table_full.json` from ScriptHook VI
  (<https://github.com/modpapi/scripthook-vi>, commit `505c54a`), included/adapted unchanged in
  substance. Attribution: GTA VI NativeDB by ScriptHook VI contributors, CC BY 4.0
  (<https://creativecommons.org/licenses/by/4.0/>). The licence covers only the rights its
  contributors hold in the database, not GTA VI or any Rockstar Games / Take-Two material.
- `third_party/vicehook/lib/ViceHook.lib` is an import library generated from
  `third_party/vicehook/ViceHook.def` with `lib.exe /def`; it contains only import stubs for
  ViceHook's exported functions and is covered by the same MIT licence. `build.bat` regenerates it
  if you delete it. (Regenerated for 0.28.1; LootEsp imports only `nativeInit`, `nativeCall`,
  `nativePush64`, `drawRect`, `drawText`, `logLine`, `getGameBase` and `getGameVersion`, all present
  since ViceHook 0.13.0.)
- ViceHook links MinHook (BSD 2-Clause, copyright (C) 2009-2017 Tsuda Kageyu) at build time. No
  MinHook code is included in this repository, and LootEsp does not link MinHook itself.

Why vendoring is allowed: ViceHook's `LICENSE` grants the usual MIT rights ("to deal in the
Software without restriction, including without limitation the rights to use, copy, modify, merge,
publish, distribute, sublicense, and/or sell copies"), and the CC BY 4.0 licence on `natives.h`
permits redistribution with attribution, which is given above. Kerosene itself ships the SDK in its
release zips on the same terms.

## Game

This addon contains no Rockstar Games or Take-Two code, data or assets. It reads the memory of a
locally running copy of GTA VI (Xbox Series build 1.0.2.1, title build `1794606036`) and requires
Kerosene and ViceHook to be installed. GTA VI is a trademark of Take-Two Interactive. This project
is not affiliated with Rockstar Games, Take-Two, the Kerosene authors, the ViceHook authors or the
worldsmith authors.
