# Loot ESP — a standalone Kerosene addon

> **Untested pre-release (v0.1.0, re-vendored for Kerosene 0.14.2-alpha).** Nobody has run this build
> in the game yet. It compiles cleanly and exports the right addon entry points, but the drawing, the
> memory offsets and the menu rows have only been checked against Kerosene 0.14.2-alpha's source (and,
> unchanged, 0.11.0-alpha's) and the ViceHook 0.28.1 SDK. Expect rough edges; treat it as a test build, not a
> finished mod.

> **Game build requirement.** This addon reads game memory at **fixed offsets for GTA VI build
> 1.0.2.1 (title build `1794606036`)**. It refuses to scan on any other game build and shows
> "Unavailable: needs game build 1.0.2.1" instead of reading the wrong memory. It will need a code
> update, not a config change, when the game patches.

LootEsp carries Kerosene's Loot ESP as an addon, so it runs on **stock Kerosene 0.11.0-alpha and
later (verified against 0.14.2-alpha)** with no core patches and keeps working across new alphas. It
builds only against the addon header (`include/kerosene_addon.h`; the vendored copy is the fork's 0.14.2
header, ABI 1.6 = stock 1.3 fields plus a World API tail, but this addon declares and uses only stock ABI
1.1, which a stock 1.3 host accepts) and the vendored ViceHook 0.28.1 SDK; it includes no Kerosene
internal header and links nothing from `Kerosene.exe`. It draws a marker and a label over weapon
pickups and the props listed in its own editable `loot.txt`, around the player, with categories,
marker styles and a Tools page for finding new object names.

- Addon id: `io.github.atatotata.lootesp`
- ABI: 1.1 declared (exports `kerosene_addon_info`, `kerosene_addon_init`, `kerosene_addon_shutdown`); header above says 1.6 (stock 0.14.2 is 1.3)
- Binary: `LootEsp.asi`
- Author: otattemita <otakun@outlook.com>
- Licence: GPL-3.0-or-later (see `LICENSE` and `THIRD-PARTY.md`)

## Requirements

- **GTA VI build 1.0.2.1** (title build `1794606036`), story mode, running under a supported
  emulator (VIctory, foxhound, Ocean Drive, darner, larp and its forks, Vodka). Offline only.
- **Kerosene 0.11.0-alpha or newer** with **addon ABI 1.1** (verified against **0.14.2-alpha**, stock ABI
  1.3: a 1.1 addon is still accepted, and Kerosene 0.14.2-alpha still targets only game build 1.0.2.1,
  so the fixed memory offsets stand). An older Kerosene ignores the file or logs an
  unsupported-ABI error.
- **ViceHook**, which Kerosene already loads. This addon talks to the game only through ViceHook.
- No other requirements: no SDK, no compiler and no extra files are needed to *run* it.

## Install

1. Close the game.
2. Unzip the release into your game folder so the files land like this:

   ```
   mods\
     Kerosene.asi
     LootEsp.asi                                  <- from the zip
     Kerosene\
       addons\
         io.github.atatotata.lootesp\
           loot.txt                               <- from the zip
   ```

   `LootEsp.asi` goes next to `Kerosene.asi`, not inside `Kerosene\`.
3. Start the game. If `loot.txt` is missing, the addon writes a small default one on first load.

## Uninstall

Delete `mods\LootEsp.asi` and, if you want your settings gone, the folder
`mods\Kerosene\addons\io.github.atatotata.lootesp\` (it holds `loot.txt` and your `values.ini`).
Nothing else is touched.

## Where the menu appears

**Kerosene menu → Addons → Loot ESP**. The addon adds two pages: **Loot ESP** and **Tools**.
It can be switched off entirely in **Settings → Advanced → Addon Settings**.

## Features

**Loot ESP page**

- Loot ESP (toggle), Loot range (20–200 m, step 10), Marker style (Dot / Corners / Frame / Label
  only), Marker opacity (20–100 %)
- Hide looted containers, Grey out instead of hide — shown as unavailable (see limits)
- Hide items on me, Off-screen arrows, Show distance, Status
- Weapon / Ammo / Cash / Drugs / Pickup / Container / Other category toggles
- Link to Tools

**Tools page**

- Log nearby objects — walks the object pool within 200 m and writes the 30 nearest to
  `mods\ViceHook.log` (hash, weapon flag, distance, relative position, vtable RVA, `+0x30` type
  byte, `loot.txt` label). Also reloads `loot.txt`.
- Log what I'm looking at — uses `GET_PLAYER_INTERACTION_TARGET_ENTITY`, the handle-to-entity
  function, the archetype hash, model id, distance and line of sight; writes one line to the log.
- Object Finder (toggle) — draws a dot and the 64-bit model hash of every object in range, loot or
  not. Works with Loot ESP off.
- Model List — the number of names loaded from the addon's `loot.txt`.

Defaults: Loot ESP off, range 60 m, all seven categories on, hide items on me on, off-screen arrows
off, show distance on, style Dot, opacity 60 %. Settings persist in the addon's `values.ini`
(Kerosene's per-addon save store, in the addon data folder).

## Known limits and differences from the built-in Kerosene feature

- **Game build locked.** The object-pool, archetype and vtable offsets are for build 1.0.2.1 only.
  A new game build disables the scan with "Unavailable: needs game build 1.0.2.1" rather than
  reading wrong memory. The built-in feature in your Kerosene build has the same problem, but this
  addon will not be fixed by a Kerosene update — it needs a rebuild.
- **Hide looted / grey out looted are informational.** The game call they need
  (`_IS_ENTITY_FULLY_LOOTED`) faulted in 0.11.0-alpha, and no native replaces it. The rows show an NA
  badge and default off.
- **Scanning is one synchronous pass on `post_job`**, not a 0.30 ms/tick time slice. The render tick
  never walks the pool, but a full 40,000-slot pool can cost a few milliseconds in one go.
- **Drawing uses raw ViceHook helpers** (`drawRect` / `drawText`) instead of Kerosene's
  `visuals::look()` / `ui::*`. Text size, outline and distance fade are fixed to the core's
  small/text defaults, and there is no Visuals page integration from inside an addon.
- **Settings live in the addon's `values.ini`** through `item_set_saved`, not in `settings.ini`.
- **English only.** Addons ship no locale files. Labels go through Kerosene 0.14.2-alpha's translation
  lookup, so a label that happens to be exactly one of Kerosene's own strings may show translated;
  everything else stays English.
- **Carried items are hidden without natives:** within 1.2 m of the player, or moved more than
  0.5 m since the previous pass (items on other peds/vehicles). The Object Finder ignores those
  filters on purpose.
- **Untested runtime assumptions:** drawing from an addon tick, the own-projection fallback (it
  needs a correct camera rotation unit, learned at runtime, and the game window's aspect), and the
  `loot.txt` model hashes (MurmurHash3 lo64 of the lower-case name; the seed names have not been
  checked against a live game).

## Coexistence with the built-in Loot ESP

**Keep only one Loot ESP on.** If your Kerosene build still has its own Loot ESP, turn the built-in
one off before enabling this addon: two overlays draw every marker twice and walk the object pool
twice per pass. Switching this addon off in **Settings → Advanced → Addon Settings** is the other
option.

## Troubleshooting

- **Menu entry missing.** Check `mods\ViceHook.log` for the addon load line. A healthy start logs:

  ```
  Loot ESP 0.1.0 ready (ABI 1.3); loot.txt: <n> names
  ```

  The `ABI` in that line is the host's API version (1.3 on stock Kerosene 0.14.2-alpha; 1.6 on the
  fork that ships the World API header).
  An unsupported-ABI error means Kerosene is older than 0.11.0-alpha. If the file is not mentioned
  at all, it is not in `mods\` next to `Kerosene.asi`.
- **"loot.txt: <error>"** in that line means the data file could not be read; delete it and restart
  to get the default one back.
- **Nothing drawn.** Check Status on the page. "Unavailable: needs game build 1.0.2.1 (this one is
  …)" means the game build is not the one this addon was built for.
- **Markers flicker or stick.** Drawing from an addon tick is one of the untested assumptions; note
  it in a report.
- **Repeat crashes / kill switch.** Kerosene disables an addon that keeps crashing, for that session
  and in Addon Settings. Turning on Clean Recording Mode or hiding the overlay (`EFFECTS_OFF`)
  stops all drawing, and the addon's own three-strike native guard disables a native that faults
  (three distinct faults disable every native until restart).

## Building from source

Requirements: Visual Studio 2022 (or the Build Tools) with **Desktop development with C++**, x64.
Nothing else: the Kerosene addon header and the ViceHook SDK are vendored in this repo.

```
build.bat
```

It finds `cl.exe` through vswhere, compiles with `/W4`, and writes `build\LootEsp.asi`. The link
uses `/Brepro`, so the same sources give a byte-identical binary and a matching zip SHA-256.
Overrides:

- `KEROSENE_INCLUDE` — folder containing `kerosene_addon.h` (default `include\` in this repo)
- `VICEHOOK_SDK` — ViceHook SDK root with `inc\natives.h` and `lib\ViceHook.lib` or
  `ViceHook.def` (default `third_party\vicehook\`). The import library is regenerated from
  `ViceHook.def` if it is missing.

To make the release zip (build + `dist\kerosene-lootesp-v0.1.0.zip` + `.sha256`):

```
powershell -ExecutionPolicy Bypass -File package.ps1
```

## Credits and licence

- **LootEsp is licensed GPL-3.0-or-later**, copyright (c) 2026 atatotata. The full licence text is
  in `LICENSE`; third-party notices are in `THIRD-PARTY.md`.
- **Source:** <https://github.com/atatotata/kerosene-addons/tree/main/addons/lootesp>. The source for every release is
  published there, which satisfies the GPL's source-offer requirement for the release zip.
- Code ported from **worldsmith** by worldsmithh
  (<https://github.com/worldsmithh/WorldSmithTrainerVI>, GPL-3.0-or-later): the object-pool scan,
  the `loot.txt` model-key/label rules and the looted-container check. This is why the addon is
  GPL-3.0-or-later.
- Code ported from **Kerosene** by ACDevkit and the Kerosene contributors (MIT): the marker
  styles, the menu and Tools page wiring, and the addon API header (by NaVAWU). The full MIT
  notice is kept in `THIRD-PARTY.md`.
- **ViceHook** by Ethan Aldrich (MIT) and its generated `natives.h` from the GTA VI NativeDB via
  ScriptHook VI (CC BY 4.0), vendored under `third_party\vicehook\`.
- Not affiliated with Rockstar Games or Take-Two. Story mode only; no online play.
