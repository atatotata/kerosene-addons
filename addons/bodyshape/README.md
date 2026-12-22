# BodyShapeTakeover

A standalone [Kerosene](https://kerosene.gg) addon that owns the **Body Shape** and
**Remembered Takeover** features split out of Stat Editor (which is stats-only from
0.3.0). On Kerosene's World API it adds one root page, **Body Shape & Takeover**, with:

- a **Body Shape** editor for the non-story model you became with Model Changer >
  Become Them (Jason / Lucia use core Kerosene's built-in Wardrobe > Body Shape),
- an **exact NPC body copy** (World API 1.8) that copies the nearest living human
  ped's absolute body shape onto Jason / Lucia,
- a **Copy Body from Model** catalog picker (World API 1.10) that copies the body of
  the nearest live NPC of a chosen Kerosene Model Changer catalog model onto
  Jason / Lucia,
- a **Remembered Takeover** section (World API 1.7) that remembers the model you
  became and its exact outfit, and can resume it after a load (auto-resume).

> **Test status.** v0.1.0 builds cleanly and the World API 1.7/1.8/1.10 calls follow
> the fork's header and docs, but the pages and the exact body copy (nearest NPC and
> chosen catalog model) have not been played in game by the author yet. The addon
> only calls Kerosene World API functions; it makes no game natives of its own.

## Requirements

- **Kerosene 0.14.5-alpha or later recommended.** The addon loads on stock Kerosene
  0.12/0.13/0.14.2/0.14.5 (addon ABI 1.0-1.3; stock 0.14.5's addon header is
  unchanged from 0.14.2) and on the World-API fork (ABI 1.7, 1.8, 1.10 and newer:
  the vendored header is ABI 1.12). It reports addon ABI 1.0 to Kerosene and only
  calls newer API fields when they exist (`KEROSENE_API_HAS`).
- **Kerosene World API 1.7** (the `feature/world-api-0.14.2` / merged World-API fork,
  ABI minor 7) is needed for the Body Shape editor and Remembered Takeover,
  **World API 1.8** (ABI minor 8) for exact NPC body copy, and **World API 1.10**
  (ABI minor 10) for the Copy Body from Model catalog picker. On stock Kerosene
  (0.14.5-alpha included - it ships no World API; the fork rebased on 0.14.5 is
  ABI minor 12 and enables Body Shape, Takeover and copy) the page still opens,
  shows "Needs Kerosene World API 1.7
  (Body Shape/Takeover)" (and "Needs Kerosene World API 1.8 (exact body copy)" for
  the copy row, "Needs Kerosene World API 1.10 (copy from model)" for the model
  picker), and its actions only notify - nothing crashes and the addon stays inert.
- ViceHook, as shipped with Kerosene.
- Windows x64. No other addons are needed and nothing else is modified. Stat Editor
  is independent; this addon does not need it.

## Install

1. Close the game.
2. Copy `mods\BodyShapeTakeover.asi` from the release zip into
   `mods\Kerosene\addons\io.github.atatotata.bodyshape\` under your GTA VI install
   (the same folder layout Kerosene uses for addons).
3. Start the game and open the Kerosene menu. **BodyShapeTakeover** is listed under
   **Addons**; its root page is **Body Shape & Takeover**.

Upgrade by replacing `BodyShapeTakeover.asi`. Uninstall by deleting the
`io.github.atatotata.bodyshape` folder. Body Shape profiles live in core Kerosene's
`bodyshape.ini` and the remembered takeover in core Kerosene's `takeover.ini`;
deleting this addon does not delete those. The addon's own saved values (Filter,
NPC Copy Radius) live in its `values.ini` inside the addon folder.

## Where the menu is

Kerosene menu -> **Addons** -> **BodyShapeTakeover** -> **Body Shape & Takeover**.

### Root page: Body Shape & Takeover

Status rows:

| Row | Shows |
|---|---|
| Current Model | The non-story model Body Shape works on, "Jason / Lucia (story character)", "not supported", "loading..." or "Needs Kerosene World API 1.7 (Body Shape)" |
| Body Shape Status | Available / active / profile saved / story character hint / not available |
| Controls Present | "N of M present" |
| Body Fat / Body Muscle | Average of the fat / muscle controls in the saved profile (percent) |

Group links: **Chest**, **Belly & Waist**, **Hips & Butt**, **Legs**, **Arms & Shoulders**,
**Back & Neck** - each opens a group page with one `%` slider per control the model
has (range and label from the core control descriptor, step 5, format `%+.0f%%`).
Only controls the current model has are shown. Row count is sized from
`body_shape_info(...).controls` at init (capacity 40) and every set/query is
bounds-checked against the reported count. Jason / Lucia cannot be edited here: the
page says to use the built-in Wardrobe > Body Shape.

### Exact NPC Copy section (World API 1.8)

- **Exact NPC Copy** status row: "Exact copy: N controls from <label>", "Exact
  copy stored: ... (play Jason / Lucia to apply)", "No copied body (story
  character)", "Copy to Jason/Lucia only while playing them untransformed", or
  "Needs Kerosene World API 1.8 (exact body copy)". Polled at most once a second
  while the Body Shape UI is active.
- **NPC Copy Radius**: saved integer, 1..50 m, step 1, default 15 m, format `"%d m"`.
  Used by both Copy Body from Nearest NPC and Copy Body from Model (there is only
  this one radius setting).
- **Copy Body from Nearest NPC**: copies the exact body of the nearest living human
  ped within the radius onto the story character (Jason or Lucia only, only while
  actually playing them untransformed).
- **Clear Copied Body**: drops the copied body so the character's own body returns.

### Copy from Model section (World API 1.10)

**Choose a Model** opens the **Copy Body from Model** page:

- **Models**: how many catalog models match the Filter ("N models").
- **Filter**: saved text input (case-insensitive substring of model label, internal
  name or category; empty shows all). Changing it resets Page to 0.
- **Page**: integer 0..25 (session only, not saved). 100 models per page, shown as
  `<label>  <middle dot>  <internal name>`. Models on page shows e.g. "1-100 of 2540
  (page 0)".
- **Model List** (up to 100 options): picking an option only remembers the model.
- **Selected Model**: label, internal name and hex key of the remembered model.
- **Copy Body from Model**: copies the exact body of the nearest live human NPC of
  the Selected Model within the NPC Copy Radius onto Jason / Lucia (only while
  playing them untransformed; no spawn, so it fails politely when no NPC of that
  model is nearby). Success shows "Copied body from <label>: N controls (M clamped,
  K skipped)".
- **Clear Selection**: forgets the picked model.

### Reset actions

- **Reset Current Model**: clears this model's saved Body Shape profile.
- **Reset All Models**: clears every model's saved Body Shape profile
  (`bodyshape.ini`); Jason / Lucia's Wardrobe > Body Shape is untouched.

### Remembered Takeover section (World API 1.7)

- **Remembered Model**, **Remembered Outfit**, **Takeover Status** info rows.
- **Auto-resume Takeover on Load** toggle: synced from core Kerosene's
  `takeover_info` and written with `takeover_set_auto`. It is never saved with
  `item_set_saved`: core persists it in `takeover.ini` and the toggle always shows
  core's state.
- **Remember This Model Takeover**: runs on Kerosene's worker fiber via `post_job`
  (capture can take a few seconds while the game learns the model's looks).
- **Forget Remembered Takeover** and **Resume Takeover Now**.
- Core auto-resume fires once after ~4 s of settled play when no mission, phone
  call, fade or other job is active; Model Changer > Restore Original Character
  clears the remembered takeover.

### Performance

Carried over unchanged from Stat Editor 0.2.3:

- The Body Shape world sync (`body_shape_info`, per-slider `body_shape_control`,
  `item_set_float` / `item_set_visible`, the takeover sync, and the Exact NPC Copy
  info at most once a second) runs only while the Body Shape UI is active: Kerosene's
  menu open (`get_state` + `KEROSENE_STATE_MENU_OPEN`, ABI 1.1) or within 15 s of the
  last Body Shape / picker callback. While inactive those World API calls do not run.
- The catalog count (`body_shape_model_count`) is not called every tick: the picker
  caches `{filter, count}`; a recount happens on the first build, when the Filter or
  Page changes, when the menu opens, and as a stale refresh at most every 30 s while
  active. A failing count backs off 30 s.
- The picker page is rebuilt with `menu_clear` only when the count, Filter, Page or
  selection actually changed; never inside a row callback.

## Compatibility

- All World API calls are behind both a compiled-header ABI minor gate
  (`KEROSENE_ADDON_ABI_MINOR >= 7/8/10`, the vendored header is 1.12) and a runtime
  `KEROSENE_API_HAS` check, so the addon compiles cleanly against the stock Kerosene
  0.14.5-alpha (and 0.14.2) header (ABI 1.3) and degrades to "Needs Kerosene World
  API 1.7/1.8/1.10" rows and notify-only actions on hosts without the World API.
  Stock Kerosene 0.14.5-alpha therefore loads the addon inert for every World-API
  feature (Body Shape, Takeover, the copy actions); the World-API fork rebased on
  0.14.5 (ABI minor 12) enables Body Shape, Takeover and copy. Core Body Shape in
  0.14.5 is unchanged from the version this addon was written against.
- Built against the ViceHook 0.29.2 SDK shipped with Kerosene 0.14.5-alpha (0.28.1
  → 0.29.2 is additive; the addon still needs only the stock ABI 1.0 fields).
- It reports `abi_major = 1, abi_minor = 0` (the oldest addon API it needs) and
  requires only the stock ABI 1.0 fields (`register_tick`, `menu_create`,
  `add_toggle`, `add_int`, `add_float`, `add_info`, `log`).
- Exports only `kerosene_addon_info`, `kerosene_addon_init`,
  `kerosene_addon_shutdown`.
- Log lines use the `bodyshape:` prefix.

## Known limits

- Not yet played in game by the author (see Test status above).
- Body Shape editing and Remembered Takeover need a non-story human model from
  Model Changer > Become Them; Jason / Lucia use Wardrobe > Body Shape.
- Exact NPC copy and Copy Body from Model are story-character only and only while
  actually playing Jason or Lucia untransformed; Copy Body from Model never spawns an
  NPC, it only uses one already standing within the NPC Copy Radius.
- The API exposes no per-page visibility, so an open Kerosene menu counts as active
  Body Shape UI.

## Troubleshooting

Look in `ViceHook.log` for `bodyshape: BodyShapeTakeover 0.1.0 ready (...)` to confirm
the addon loaded. "Needs Kerosene World API 1.7" on the page means the running
Kerosene does not have World API 1.7; "Needs Kerosene World API 1.8 (exact body
copy)" on the copy rows/actions means it does not have World API 1.8; "Needs
Kerosene World API 1.10 (copy from model)" on the model picker means it does not
have World API 1.10. Actions that need a missing API only notify and log; the rest of
the addon keeps working.

## Building from source

Needs MSVC (x64) and the ViceHook SDK headers/lib (`third_party\vicehook\` is
vendored). Run `build.bat` (honours `KEROSENE_INCLUDE` and `VICEHOOK_SDK` overrides,
`/W4`). `package.ps1` builds and produces
`dist\kerosene-bodyshape-takeover-v0.1.0.zip` (+ `.sha256`). The addon header in
`include\kerosene_addon.h` is vendored from the Kerosene World-API fork (ABI 1.12,
see `include\VENDORED.md`) with `tools\vendor-header.ps1`.

## Credits and licence

MIT. See `LICENSE` and `THIRD-PARTY.md`. Not affiliated with Rockstar Games,
Take-Two, the VIctory authors, ScriptHook VI, ViceHook, or the Kerosene authors.
