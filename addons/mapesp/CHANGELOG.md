# Changelog

## 0.1.0 (Kerosene 0.14.5 rebuild) - 2026-12-22

- Rebased onto Kerosene **v0.14.5-alpha**: re-vendored `include/kerosene_addon.h`
  byte-for-byte from the Kerosene World API fork (`feature/world-api-0.14.5`,
  commit `4966583`, World API 1.12): the stock 1.3 ABI prefix is unchanged and
  the fork World API tail grows to fork ABI minor 12 (1.7-1.12 append Body
  Shape, Remembered Takeover, `world_ped_limit`, the model-catalog body copy
  calls, `wanted_state_get` and the explicit-crew-model spawns after the 1.6
  calls; `item_give` stays at offset 1232, `sizeof KeroseneApiV1` 1248 -> 1416).
  The stock 0.14.5-alpha addon header is unchanged (ABI 1.3). Re-vendored
  `third_party/vicehook` from upstream tag `v0.14.5-alpha` (commit `b7c8893`):
  ViceHook 0.29.2 (`VERSION` and `ViceHook.def` updated, additive-only: 41 new
  exports, none removed; `inc/main.h`, `inc/natives.h` updated;
  `inc/nativecaller.h`, `inc/types.h`, `LICENSE`, `NOTICE.md` unchanged) and
  regenerated `lib/ViceHook.lib` from the new `.def` (52,428 -> 60,218 bytes).
  The addon still reports ABI minor 1 and gates `item_give` behind
  `KEROSENE_API_HAS`, so stock Kerosene 0.14.5-alpha loads it and Auto-Collect
  stays inert with its status row and log line saying a fork World API is
  needed. Auto-Collect is unchanged (including the 150 m radius); no behaviour
  change, version stays 0.1.0 (not re-packaged or published).

- Rebased onto Kerosene **v0.14.2-alpha**: re-vendored `include/kerosene_addon.h`
  byte-for-byte from the Kerosene World API fork (`feature/world-api-0.14.2`,
  commit `212cf01`): the stock 1.3 ABI prefix is unchanged and the fork World
  API tail is appended after it (fork ABI minor 6; `item_give` moved to the end
  of the table, after the stock 1.3 fields). Re-vendored
  `third_party/vicehook` from upstream tag `v0.14.2-alpha`: ViceHook 0.28.1
  (`VERSION`, updated `LICENSE`, `NOTICE.md`, `ViceHook.def`, `inc/main.h`,
  `inc/natives.h`, `inc/types.h`, `inc/nativecaller.h`) and regenerated
  `lib/ViceHook.lib` from the new `.def` via `build.bat`. The addon still
  reports ABI minor 1 and gates `item_give` behind `KEROSENE_API_HAS`, so stock
  Kerosene 0.14.2-alpha loads it and Auto-Collect stays inert with its status
  row and log line saying a fork World API is needed. No behaviour change;
  version stays 0.1.0 (not re-packaged or published).

- Rebased onto Kerosene v0.13.1-alpha: re-vendored `include/kerosene_addon.h`
  (ABI 1.2; the addon still reports and targets ABI 1.1, which the 0.13.1
  loader still accepts) and the ViceHook SDK (`sdk/vicehook` at the tag -
  larger `ViceHook.def` / regenerated `ViceHook.lib`, updated `main.h`,
  `types.h`, `LICENSE`, `NOTICE.md`; `natives.h` and `nativecaller.h` are
  content-identical, only line endings differ). No behaviour change; rebuilt
  and re-packaged as v0.1.0 locally (not published). Game build target is
  unchanged (1.0.2.1, build 1794606036).

- Added **Auto-Collect** (Map ESP -> Auto-Collect subpage, default off):
  gives nearby `collectible` markers to the inventory through World API 1.4
  `item_give` (worker-fiber only, one job in flight, 250 ms sweep, 5 s
  backoff, 1 item per marker), with a collect radius (default 8 m, 3..150; raised
  from 25 m so nearby collectibles can be swept from farther away),
  collected counter, "Collect nearby now" action and persistent
  `collect_state.txt` keyed by a stable FNV-1a 64 of `kind|x|y|name`.
  Kind-to-item pools come from the fork's `data/items.txt` via
  `tools/gen_collect_items.py` -> `include/collect_items.inc`.
- Re-vendored `include/kerosene_addon.h` from the Kerosene World API 1.4
  fork (appends `item_give` at the end of `KeroseneApiV1`; header's
  `KEROSENE_ADDON_ABI_MINOR` is 4). The addon still exports ABI minor 1
  and gates every use of `item_give` with `KEROSENE_API_HAS`, so stock
  Kerosene 0.13.1 loads it and the auto-collect option stays inert (status
  row and one log line say it needs World API 1.4).
- Auto-collect is untested in game. Version stays 0.1.0.

## 0.1.0 - 2026-12-12

- First public pre-release of Map ESP as a standalone Kerosene addon (ABI 1.1).
- On-screen markers with categories, range, four styles, opacity and optional
  off-screen edge arrows.
- Game map blips on the minimap and pause map, with per-group styles, range,
  limit and optional bigger-blip scale.
- Marker loading from this addon's `mapmarkers.txt`, with MapContrib's newer or
  larger file preferred when it has more than 1,000 valid markers.
- SEH-guarded natives with a per-native and session-wide kill switch.
- Marked as an untested pre-release: not yet verified in a live game session.
