BodyShapeTakeover v0.1.0
=========================

A standalone Kerosene addon for the Body Shape and Remembered Takeover features
that used to live in Stat Editor (Stat Editor 0.3.0 is stats-only). It adds one
root page, "Body Shape & Takeover", with: a Body Shape editor for non-story
Model Changer models (Model Changer > Become Them; Jason / Lucia use core
Kerosene's Wardrobe > Body Shape), exact NPC body copy onto Jason / Lucia
(World API 1.8), a Copy Body from Model catalog picker (World API 1.10) and a
Remembered Takeover section with auto-resume (World API 1.7).

WARNING: not yet played in game by the author. The addon only calls Kerosene
World API functions; the World API 1.7/1.8/1.10 calls follow the fork's header
and docs. On a host without the World API the page opens, shows what is missing
and the actions only notify (stock-host inertness - nothing crashes).

Requirements
------------
- Kerosene 0.14.5-alpha or later recommended. Loads on stock Kerosene
  0.12/0.13/0.14.2/0.14.5 (addon ABI 1.0-1.3; stock 0.14.5's addon header is
  unchanged from 0.14.2) and on the World-API fork (ABI 1.7, 1.8, 1.10 and
  newer; the fork rebased on 0.14.5 is ABI minor 21).
- Body Shape and Remembered Takeover need Kerosene World API 1.7; exact NPC
  body copy needs World API 1.8; the Copy Body from Model catalog picker needs
  World API 1.10. On stock Kerosene - 0.14.5-alpha included, it ships no World
  API - the page still opens and says "Needs Kerosene World API 1.7 (...)",
  the copy rows/actions say "Needs Kerosene World API 1.8 (exact body copy)",
  and the model picker says "Needs Kerosene World API 1.10 (copy from model)":
  the addon is loaded but inert for those features. The World-API fork (ABI
  minor 21) enables Body Shape, Takeover and copy.
- ViceHook, as shipped with Kerosene.
- Windows x64. No other addons needed (Stat Editor is separate).

Install
-------
1. Close the game.
2. Copy mods\BodyShapeTakeover.asi from the zip into
   mods\Kerosene\addons\io.github.atatotata.bodyshape\ under your GTA VI
   install.
3. Start the game, open the Kerosene menu -> Addons -> BodyShapeTakeover.

Uninstall
---------
Delete mods\Kerosene\addons\io.github.atatotata.bodyshape\. Nothing else is
modified. Body Shape profiles (core bodyshape.ini) and the remembered takeover
(core Kerosene\takeover.ini) are kept by Kerosene itself.

Menu
----
---- Body Shape & Takeover ----
Current Model / Body Shape Status / Controls Present / Body Fat / Body Muscle
---- Exact NPC Copy ----
Exact NPC Copy     status: copy stored / controls / source, or needs 1.8
NPC Copy Radius    number 1..50 (step 1, "%d m", default 15, saved)
Copy Body from Nearest NPC   action (Jason / Lucia untransformed only)
Clear Copied Body            action
Reset Current Model          action
Reset All Models             action
---- Copy from Model ----
Choose a Model     link -> Copy Body from Model page (World API 1.10)
Chest, Belly & Waist, Hips & Butt, Legs, Arms & Shoulders, Back & Neck
                   links -> group pages (World API 1.7)
---- Remembered Takeover ----
Remembered Model / Remembered Outfit / Takeover Status
Auto-resume Takeover on Load toggle (persisted by core Kerosene, not values.ini)
Remember This Model Takeover action (worker fiber, can take a few seconds)
Forget Remembered Takeover   action
Resume Takeover Now          action

Body Shape group pages: one % slider per control the current model has (range
and label from the core descriptor, step 5, format "%+.0f%%"). Rows are sized
from body_shape_info(...).controls (capacity 40) and only controls the model
has are shown. Jason / Lucia cannot be edited here: use Wardrobe > Body Shape.

Copy Body from Model page (World API 1.10):
Models         N models matching the Filter
Filter         saved text input; changes reset Page to 0
Page           integer 0..25 (session only); 100 models per page
Models on page e.g. "1-100 of 2540 (page 0)"
Model List     "<label>  .  <internal name>"; picking only remembers the model
Selected Model label, internal name and hex key
Copy Body from Model    action: copies the body of the nearest live NPC of the
                        Selected Model within the NPC Copy Radius onto Jason /
                        Lucia (untransformed only; no spawn)
Clear Selection         action

Exact NPC copy / Copy Body from Model are story-character only (Jason / Lucia
untransformed). The NPC Copy Radius (1..50 m, default 15) is shared by both.

Performance: the Body Shape world sync, Exact NPC Copy status poll (at most
once a second) and catalog recount are gated on the Body Shape UI being active
(Kerosene menu open, or within 15 s of the last Body Shape / picker action).
The catalog is recounted on first use, on Filter/Page changes, on menu open and
at most every 30 s while active; the picker page is rebuilt only when the
count, Filter, Page or selection actually changed.

Troubleshooting
---------------
Look in ViceHook.log for "bodyshape: BodyShapeTakeover 0.1.0 ready (...)" to
confirm the addon loaded. "Needs Kerosene World API 1.7/1.8/1.10" rows mean the
running Kerosene does not have that World API version; the affected rows and
actions are inert there and the rest keeps working.

Licence
-------
MIT. See LICENSE and THIRD-PARTY.md. Not affiliated with Rockstar Games,
Take-Two, the VIctory authors, ScriptHook VI, ViceHook, or the Kerosene
authors.
