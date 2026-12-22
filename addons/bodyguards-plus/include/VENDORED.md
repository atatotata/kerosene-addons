# Vendored header

`kerosene_addon.h` is copied unchanged from the Kerosene **fork** at
atatotata/Kerosene, lane `ker-merged` (World API ABI 1.12):

- Source: `G:\Downloads\Game Mods & Tools\Kerosene\lanes\ker-merged\include\kerosene_addon.h`
- Commit: `4f592a68d0403e425f2c54e3d1cba74c32fa1f87`
  ("build: /MP on the main compile line (local build-speed tweak from the lab-build lane)")
- SHA-256: `487F08ECFB9D40BF9ED37E60A1D79EAA4BD1C8B7C86A465E343197DD6CF6BE7A`
  (byte-identical after the v0.14.5-alpha rebase)
- Layout: a **superset** of stock Kerosene 0.14.5-alpha's `KeroseneApiV1`. The
  stock ABI 1.3 field prefix is byte-identical (all of upstream's fields, in the
  same order); the fork then appends its World API (`player_pos` onward) and
  adds no fields in between. ABI major stays 1, minor becomes 12 (the
  World API grew through 1.6-1.12: Body Shape, Remembered Takeover, model
  catalog body copy, wanted state, crew-model spawns; all additive).

Bodyguards+ therefore gates on the **stock prefix** only (see
`kerosene_addon_init` in `../src/bodyguardsplus.cpp`): init requires only the
ABI-1.2 fields this addon calls unconditionally (no full-size table check), and
reports `abi_minor = 2` (`kRequiredAbiMinor`), never the header's fork minor.
Every fork-only use is behind `KEROSENE_API_HAS` and `#ifdef
KEROSENE_HANDLE_NONE`, so a build against the stock v0.14.5-alpha header
compiles the item gives to the collection-only path and gang labels to the
hate check. Stock builds (0.14.5, ABI 1.3) and the 1.12 fork both load.
