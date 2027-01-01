# Changelog

All notable changes to Stat Editor are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versions are the
addon's own (`0.1.0` is the first).

## [Unreleased]

- Rebuilt for Kerosene 0.15.6, World API 1.22: re-vendored include/kerosene_addon.h (ABI 1.22, SHA-256 1D251405...) and the ViceHook 0.38.1 SDK from Kerosene 0.15.6. No source changes; version stays 0.3.1.

## [0.3.1] - 2026-12-24

- Compiled only, not tested in game: rebuilt for the Kerosene 0.15.0 fork (addon ABI 1.21, ViceHook SDK 0.33.0). It does not load on older fork builds (ABI 1.5 to 1.20), because the World API moved. Update Kerosene and all addons together.

### Fixed

- **Repeated "player ped changed" during normal play (Focus learn cache reset over and over).**
  In a live session (Kerosene 0.14.5-alpha, 80 minutes) the addon logged `player ped changed; Focus
  learn cache reset` 18 times during ordinary play, paired with `focus lock: re-applied` (339 times
  in the session) every ~10 s near the end. Cause: the ped watch compared the whole 16-byte
  `PLAYER_PED_ID` reference every frame and treated any difference as a new character, so a
  reference the game had merely refreshed for the same ped dropped the learned Focus meter, the
  hold level and the at-full state each time. Now the player ped is followed through Kerosene's
  own `KEROSENE_EVENT_PLAYER_SPAWNED` event (ABI 1.3, `KEROSENE_API_HAS`-gated, subscribed at init
  and dropped at shutdown) plus a poll of `PLAYER_PED_ID` for older hosts. A change counts only
  when it is real: the old reference is no longer a live ped (gone, dead or loading) or its body
  is a different model (`GET_ENTITY_MODEL`); a reference that still points at the live old ped or
  shares a cell with it is adopted silently without a log line or a reset. The Learn cache reset
  and the `statedit: player ped changed; Focus learn cache reset` line now appear only on a
  respawn, model change, character switch, ped swap or load. First sighting at load no longer
  logs a change.
- **Focus lock re-applying a saved value the game cannot reach (saved 100.00, game full meter
  20.00).** `Focus Value` 100 was saved and queued as-is; the apply logged `100.00 -> read back
  20.00 (full 20.00)` and the lock then refilled the meter every time it drained below the
  learned full minus the 0.25 tolerance, which is roughly every 10 s in play. Now a Focus target
  above the character's learned full meter is clamped to that meter: the saved value and the
  editor row are normalised to the full meter (`item_set_float`, which only stores/saves), one
  line `statedit: focus value X is above this character's full meter Y; clamped to the full
  meter` is logged, the read-back of the full meter is accepted as the applied result, and Lock
  Focus leaves an at-full meter alone instead of re-applying on every drain. Changing the value,
  switching the lock on, or a real ped change applies it once again. A Focus target below the
  full meter keeps the old behaviour (lock holds the level reached; value 0 holds the meter empty).
  Health and Stamina handling, their saved values and the lock rules are unchanged.
- Focus Value / Lock Focus row descriptions and the README / README.txt / INSTALL.txt notes now
  describe the clamp, the at-full acceptance and the ped change rule.

### Changed

- Version bumped to 0.3.1; release asset `dist\kerosene-statedit-v0.3.1.zip`. Addon id, name,
  menu page and every row label are unchanged, so `values.ini` restores as before.

### Notes

- Compiled only (MSVC `/W4`, no warnings); not yet tested in game. The 0.3.1 log line
  `statedit: player ped changes: Kerosene player spawned event subscribed` (or `... watching the
  player ped directly (no player spawned event)` on hosts older than addon ABI 1.3) shows which
  ped watch path is active.

## [0.3.0] - 2026-12-22

### Changed

- **BREAKING SPLIT: Body Shape and Remembered Takeover moved out of Stat Editor.** Stat Editor is now stats-only:
  it edits Health, Stamina and Focus, with saved values, Locks and Auto-apply, and nothing else. The Body Shape
  page (World API 1.7/1.8/1.10), the group pages, exact NPC body copy, the Copy Body from Model catalog picker
  and the Remembered Takeover page now live in a separate addon, **BodyShapeTakeover**
  (`BodyShapeTakeover.asi`, addon id `io.github.atatotata.bodyshape`, package
  `kerosene-bodyshape-takeover-v0.1.0.zip`). Install it alongside Stat Editor if you want those features; the
  two addons are independent and share no files. Stat Editor no longer links to Body Shape or Remembered Takeover
  and makes no Kerosene World API calls.
- Removed the World API helpers, SEH-guarded body copy / takeover / catalog picker code, the body sync tick and
  the body/takeover/picker menu rows from Stat Editor. The menu is now one "Stat Editor" page: Health Now / Value
  / Lock, Stamina Now / Value / Lock, Focus Now / Value / Lock, and Load > Auto-apply Saved Values & Locks on
  Load.
- **Saved values are unchanged.** The page title ("Stat Editor") and every stat, lock and auto-apply row label
  are the same as in 0.2.x, so existing `values.ini` entries in
  `mods/Kerosene/addons/io.github.atatotata.statedit/` restore as before. The core-owned `bodyshape.ini` and
  `takeover.ini` files are untouched by this addon (the new addon reads/writes its own values there).
- The vendored `include/kerosene_addon.h` is still the World API fork header (ABI 1.12) as-is; Stat Editor no
  longer needs the fork or its World API. It still compiles against the stock 0.14.2-alpha header, reports
  `abi_major=1, abi_minor=0`, exports the same three functions, and is fully functional on stock Kerosene.
- Version bumped to 0.3.0; release asset `dist\kerosene-statedit-v0.3.0.zip`.

### Rebuild for Kerosene 0.14.5-alpha

- Rebuilt for Kerosene `v0.14.5-alpha` (0.14.5-alpha or later recommended; still
  stats-only, no World API calls). Re-vendored `include/kerosene_addon.h`
  byte-for-byte from the World-API fork `feature/world-api-0.14.5` (`4f592a6`,
  header last changed in `4966583`; fork ABI 1.12, stock ABI 1.3 prefix
  unchanged) and the ViceHook SDK from upstream `v0.14.5-alpha` (ViceHook
  0.29.2, additive-only). The addon still reports addon ABI 1.0
  (`abi_minor = 0`) and gates newer fields with `KEROSENE_API_HAS`, so stock
  Kerosene 0.12/0.13/0.14.2/0.14.5 load it unchanged; stats, saved `values.ini`
  labels, Locks and auto-apply are untouched. Version stays 0.3.0.

## [0.2.3] - 2026-12-21

### Changed

- **Performance: Body Shape / catalog picker sync is gated** (behavior-compatible; the addon's pages, rows and
  actions are unchanged, only when the World API calls run):
  - **Catalog count no longer runs every 0.5 s.** `body_shape_model_count` (which scans the full ~2,540-model
    Model Changer ped catalog) is called only on the first build, when the Filter text or Page changes, when the
    menu opens, and as a stale refresh at most every 30 s while the Body Shape UI is active. The picker caches
    `{filter, count}` and reuses it otherwise. A failing count is retried at most every 30 s (while active), not
    every tick.
  - **Picker page rebuild (`menu_clear` + re-add) only on a real change**: first build, Filter text changed,
    Page changed, selection cleared, or a recount that returned a different model count. Never on a timer when
    nothing changed. Re-committing the same Filter text is a no-op; Clear Selection with nothing selected does
    not rebuild; Clear Selection reuses the cached count (no recount).
  - **Body Shape UI activity** is tracked from the host menu state (`get_state` +
    `KEROSENE_STATE_MENU_OPEN`, ABI 1.1, `KEROSENE_API_HAS`-gated; present in stock 0.14.2) plus a 15 s window
    after the last Body Shape / picker callback (Filter input, Page stepper, List select, Copy/Clear Selection,
    Copy Body from Nearest NPC / Model, Clear Copied Body, Reset actions, body control sliders). The API exposes
    no per-page visibility, so an open menu counts as active.
  - **Body slider sync** (`body_shape_info`, per-slider `body_shape_control`, `item_set_float`,
    `item_set_visible`) runs only while that UI is active; when inactive (menu closed and more than 15 s since
    the last interaction) those World API and item calls are skipped entirely. Opening the menu forces a fresh
    catalog count check and a full body sync on the next active pass.
  - **Exact NPC Copy** info (`body_shape_copy_info`) is polled at most once a second (was every 0.25 s) and
    only while the Body Shape UI is active; the copy/clear actions still refresh it on the next sync.
  - **Unchanged**: Health / Stamina / Focus value reads and Lock maintenance (every ~0.45 s), auto-apply,
    takeover sync/actions, World API 1.7/1.8/1.10 `KEROSENE_API_HAS` + compiled-minor gates, `abi_minor = 0`.
- Version bumped to 0.2.3; release asset `dist\kerosene-statedit-v0.2.3.zip`.

## [0.2.2] - 2026-12-21

### Added

- **Copy Body from Model catalog picker** (Kerosene World API 1.10): the Body
  Shape page has a new **Copy from Model** section with a **Choose a Model**
  link to the **Copy Body from Model** page.
  - **Models** info row: number of models in Kerosene's Model Changer ped
    catalog matching the Filter (`N models`; recounted about every 0.5 s and
    when the filter changes; `unavailable` on failure; `Needs Kerosene World
    API 1.10 (copy from model)` when the host lacks the API).
  - **Filter** saved text input (`add_text_input` + `item_set_text` +
    `item_set_saved`): case-insensitive substring of display label, internal
    name or category; empty shows every model. The callback only updates the
    addon-owned buffer, resets Page to 0 and requests a rebuild on the next
    tick; nothing is applied.
  - **Page** session-only integer stepper 0..25 (not saved, default 0) and
    **Models on page** info row. Each page shows up to 100 matches as
    `<label>  ·  <internal name>` (UTF-8-truncated to Kerosene's 96-byte option
    limit). Selecting an option only remembers the model key, label and
    internal name; the **Selected Model** info row shows label, internal name
    and key in hex.
  - **Copy Body from Model** action: calls
    `body_shape_copy_from_model(ctx, selected_model, NPC Copy Radius, &out)`
    reusing the existing saved **NPC Copy Radius** (1..50 m, default 15 m; no
    second radius setting) and copies the exact body of the nearest live human
    NPC of the selected model onto Jason / Lucia (story character only,
    untransformed only). On success notifies/logs
    `Copied body from <label>: N controls (M clamped, K skipped)`; failures
    (no NPC of that model nearby, story-only/unsupported, bad argument,
    inactive API) notify through the throttled copy notice/log.
  - **Clear Selection** action forgets the picked model.
  - The page is rebuilt with `menu_clear` from the tick when Filter, Page or the
    catalog count changes (never inside a row callback); if the host lacks
    `menu_clear` it degrades to a static first page of 100 models. The Body
    Shape page's **NPC Copy Radius** description and the main **Body Shape**
    link description now mention the model copy and World API 1.10.

### Changed

- Re-vendored `include/kerosene_addon.h` + `include/VENDORED.md` from the
  World-API fork `feature/world-api-0.14.2` commit
  `20cb4b5a47f5646bd49d7a3b2eac929990109fcf` (fork ABI 1.10): the three new
  fields are appended after `world_ped_limit`
  (`body_shape_model_count` @1360, `body_shape_model_info` @1368,
  `body_shape_copy_from_model` @1376); `KeroBodyModelInfoV1` is 256 bytes
  (size 0, index 4, total 8, model 16, state 24, name 28, label 92, category
  188), `KeroBodyCopyV1` is unchanged at 96 bytes and `sizeof(KeroseneApiV1)`
  is 1384.
- All World API 1.10 calls are behind `KEROSENE_API_HAS` for all three fields
  plus the compiled header's `KEROSENE_ADDON_ABI_MINOR >= 10`; the source also
  compiles cleanly against the stock 0.14.2 header and the addon still reports
  `abi_minor = 0`.
- Version bumped to 0.2.2; release asset
  `dist\kerosene-statedit-v0.2.2.zip`.

## [0.2.1] - 2026-12-21

### Added

- **Exact NPC body copy on the Body Shape page** (Kerosene World API 1.8):
  - **Exact NPC Copy** status row (polled with the 0.25 s world sync):
    `Exact copy: N controls from <label>` while playing Jason / Lucia with a
    copy stored, `Exact copy stored: ... (play Jason / Lucia to apply)` while
    transformed, `No copied body (story character)`, `Copy to Jason/Lucia only
    while playing them untransformed`, or `Needs Kerosene World API 1.8
    (exact body copy)` on stock hosts.
  - **NPC Copy Radius** saved integer option: default 15 m, range 1..50 m,
    step 1, format `%d m`, used by the nearest-NPC copy.
  - **Copy Body from Nearest NPC** action: calls
    `body_shape_copy_nearest(ctx, radius, &out)` with `KeroBodyCopyV1
    out{ size = sizeof(out) }`; on success notifies/logs
    `Copied body from <label>: N controls (M clamped, K skipped)` with the
    source model id, on failure notifies/logs the reason (story-only while
    playing Jason/Lucia untransformed, no suitable NPC nearby / source has no
    shared body controls / fault, bad radius, bad handle, not active), with
    repeated failure logs throttled.
  - **Clear Copied Body** action: calls `body_shape_copy_clear(ctx)`,
    notifies/logs and refreshes the status.
  - Copy is **story-character only** (Jason / Lucia, only while actually
    playing them untransformed); it does not work in another model and the
    existing non-story model profile sliders/reset are unchanged.
  - Depends on the fork's **World API 1.8** (`body_shape_copy_from_ped`,
    `body_shape_copy_nearest`, `body_shape_copy_info`, `body_shape_copy_clear`,
    `KEROSENE_BODYCOPY_*`). Stock Kerosene 0.14.2 still loads the addon but the
    copy row/actions are inert and say so.

### Changed

- **Body Shape control rows are sized dynamically** from
  `body_shape_info(...).controls` (capacity 40; only the reported count is
  created), with bounds guards on `body_shape_control` and `body_shape_set` so
  an index outside the host's reported control range is never requested. The
  fork's table has 36 controls in this version; the fallback descriptors are
  only used when `body_shape_info` is unavailable.
- Re-vendored `include/kerosene_addon.h` + `include/VENDORED.md` from the
  World-API fork `feature/world-api-0.14.2` commit
  `1d980e84ac9c6bc1069a43ca9440d784ad1e6616` (fork ABI 1.8): the four new
  fields are appended after `takeover_resume_now`
  (`body_shape_copy_from_ped` @1320, `body_shape_copy_nearest` @1328,
  `body_shape_copy_info` @1336, `body_shape_copy_clear` @1344).
- All World API 1.8 calls are behind `KEROSENE_API_HAS` for all four fields
  plus the compiled header's `KEROSENE_ADDON_ABI_MINOR >= 8`; the source also
  compiles cleanly against the stock 0.14.2 header and the addon still reports
  `abi_minor = 0`.
- Version bumped to 0.2.1; release asset
  `dist\kerosene-statedit-v0.2.1.zip`.

## [0.2.0] - 2026-12-21

### Added

- **Saved Locks and Auto-apply:** `Lock Health`, `Lock Stamina` and
  `Lock Focus` are now saved alongside the three values. A new main-page toggle,
  **Auto-apply Saved Values & Locks on Load** (default off), decides what
  happens after a save or game load once the player ped is alive:
  - **On:** the saved Health, Stamina and Focus values are applied once and the
    saved Locks are switched back on and keep holding them. Switching it on
    mid-session applies the saved values and arms the saved Locks immediately.
  - **Off (default):** the old behaviour — saved values only fill the editors,
    the Locks stay off, and the lock intents restored at load are kept in memory
    for the session (switching Auto on later applies them).
  - Startup restore callbacks from Kerosene are captured before the first tick
    settles them, so a restored saved value/lock is never applied during the
    restore pass and never applies while the ped is missing or dead.
  - The Focus learn cache (full meter, hold level) is reset whenever the player
    ped handle/entity changes, so Lock Focus works on a new character.
- **Body Shape page** (main page link): status of the non-story model you
  became with Model Changer > Become Them (current model, button status,
  controls present, average Body Fat/Muscle), Reset Current Model and Reset All
  Shaped Models actions, and six group pages (Chest, Belly & Waist, Hips & Butt,
  Legs, Arms & Shoulders, Back & Neck) with one `%` slider per control (range
  from the core control descriptor, step 5, `%+.0f%%`). Rows are hidden unless
  the current model is eligible and has that control; saved values sync from
  `bodyshape.ini`. Jason/Lucia (story characters) show a status telling you to
  use `Wardrobe > Body Shape`; the built-in Wardrobe page is untouched.
- **Remembered Takeover page** (main page link): shows the remembered model,
  outfit piece count and takeover status; **Auto-resume Takeover on Load**
  toggle synced with core Kerosene's persisted flag (`takeover_set_auto`; not
  duplicated in `values.ini`), **Remember This Model Takeover** (runs
  `takeover_remember` on Kerosene's worker fiber through `post_job`, because
  capturing can take seconds), **Forget Remembered Takeover** and
  **Resume Now** actions.
- Needs Kerosene **World API 1.7** (fork) for the Body Shape and Takeover
  pages: every new call is gated with `KEROSENE_API_HAS` and the header
  `KEROSENE_ADDON_ABI_MINOR >= 7`. On stock Kerosene 0.14.2 or older hosts the
  pages still open, show "Needs Kerosene World API 1.7 (Body Shape/Takeover)",
  and the actions only notify; nothing crashes or calls a missing field.

### Changed

- Re-vendored `include/kerosene_addon.h` from the World-API fork
  `feature/world-api-0.14.2` commit
  `bf669f71f03135feb64375b24bdb4b7c1537c9d8` (fork ABI 1.7; stock ABI 1.3
  prefix unchanged), rebuilt on upstream Kerosene `v0.14.2-alpha`.
- The addon still reports addon ABI 1.0/0 and loads on stock Kerosene
  0.12/0.13/0.14.2 and on the World-API fork; source also compiles against the
  stock 0.14.2 header.
- Version bumped to 0.2.0; release asset
  `dist\kerosene-statedit-v0.2.0.zip`.

## [0.1.0] - 2026-12-20

### Added

- First release: a standalone Kerosene addon with one page, "Stat Editor".
- Manual value editors and Lock toggles for the player's **Health**,
  **Stamina** and **Focus**, each with a live readout row (throttled 0.5 s).
- Values apply as soon as the editor is changed and when a Lock is switched
  on; a Lock re-checks every ~0.45 s and re-applies the chosen value if it
  drifted, and never touches the player while the player ped is missing or
  dead.
- The chosen values are saved through Kerosene's own saved menu items; Lock
  toggles start off every session.
- Health uses the same calls as core Kerosene's Heal. Stamina and Focus
  setters are experimental: each user change logs what the game read back
  (`statedit: ...` lines in ViceHook.log).
- Loads on stock Kerosene 0.12/0.13 (addon ABI 1.0-1.2) and on the ABI 1.3
  World-API fork; the vendored header is the fork's `feat/ped-ammo` header
  (`f85f5a1`).
