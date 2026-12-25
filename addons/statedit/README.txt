Stat Editor v0.3.1
==================

A standalone Kerosene addon that edits the player's Health, Stamina and Focus
by hand, with saved values and Lock toggles that can re-apply automatically
after a load. That is all it does: Stat Editor 0.3.1 is stats-only.

Body Shape and Remembered Takeover moved to a separate addon. As of 0.3.0 the
Body Shape editor (non-story Model Changer models), exact NPC body copy, the
Copy Body from Model catalog picker and Remembered Takeover are provided by
BodyShapeTakeover (BodyShapeTakeover.asi, addon id
io.github.atatotata.bodyshape, package kerosene-bodyshape-takeover-v0.1.0.zip).
Install that addon alongside Stat Editor if you want those features. The two
addons are independent, share no files, and Stat Editor no longer shows any
Body Shape or Takeover rows.

WARNING: not yet played in game by the author. The Health calls are the same
ones core Kerosene's Heal uses; the Stamina and Focus setters are estimated
from Kerosene's own natives and may not land exactly on the value you pick.
Each user change logs what the game read back (statedit: ... lines in
ViceHook.log).

Requirements
------------
- Kerosene 0.14.5-alpha or later recommended. Stat Editor 0.3.1 is stats-only
  and loads on stock Kerosene 0.12/0.13/0.14.2/0.14.5 and on World-API fork
  builds. No World API features are used and the World-API fork is not
  required.
- ViceHook, as shipped with Kerosene.
- Windows x64. No other addons needed.

Upgrading from 0.2.x
--------------------
Your saved values and Lock settings in
mods\Kerosene\addons\io.github.atatotata.statedit\values.ini are kept: the
page title and every stat, Lock and auto-apply row label are unchanged. The
Body Shape / Takeover rows are gone from Stat Editor; install
BodyShapeTakeover to get them back in their own menu page ("Body Shape &
Takeover").

Install
-------
1. Close the game.
2. If you are upgrading, delete the old StatEditor.asi from
   mods\Kerosene\addons\io.github.atatotata.statedit\ (keep values.ini).
3. Copy mods\StatEditor.asi from the zip into
   mods\Kerosene\addons\io.github.atatotata.statedit\
   (next to Kerosene's own files in your GTA VI install).
4. Start the game and open Kerosene's menu. The addon adds a "Stat Editor"
   page.

Uninstall
---------
Delete mods\Kerosene\addons\io.github.atatotata.statedit\StatEditor.asi (and
the folder if you do not want to keep values.ini).

Menu
----
Page: Stat Editor
- Health
  - Health Now       (live readout, not saved)
  - Health Value     (0..1000 step 5, saved)
  - Lock Health      (toggle, saved)
- Stamina
  - Stamina Now      (live readout, not saved)
  - Stamina Value    (0..200 step 5, saved)
  - Lock Stamina     (toggle, saved)
- Focus
  - Focus Now        (live readout, not saved)
  - Focus Value      (0..100 step 0.5, saved)
  - Lock Focus       (toggle, saved)
- Load
  - Auto-apply Saved Values & Locks on Load  (toggle, saved)

Health applies immediately when you change the value. Stamina and Focus are
re-applied while their Lock is on (checked about every 0.45 s). "Auto-apply
Saved Values & Locks on Load" re-applies the saved Values and arms the saved
Locks once after a load; switching it off leaves already armed Locks alone
until the next load.

Focus and the full meter: the full Focus meter depends on your character's
Focus level and is learned on the first apply. A Focus Value at or above it
(for example 100 when the meter holds 20) is clamped to the full meter: the
value shown and saved becomes the full meter, it is filled once, and Lock
Focus accepts it at full instead of refilling it while the meter drains. A
Focus Value below the full meter is held at the level reached, as before.
The Focus learn cache is reset only when the player ped really changes
(respawn, model change, character switch, ped swap, a load), not when the
game merely hands back a refreshed ped reference.

Performance
-----------
The addon only reads the Health / Stamina / Focus values for the row readouts
a few times per second and checks armed Locks about every 0.45 s. It makes no
World API calls and has no Body Shape / catalog polling (that lives in
BodyShapeTakeover, with its own UI-activity gating).

Troubleshooting
---------------
Check ViceHook.log in your GTA VI folder for lines starting with "statedit:".
- "statedit: Stat Editor 0.3.1 ready (Kerosene ..., ABI 1.0, game ...)" means
  the addon loaded. If instead you see a rejected-ABI line, your Kerosene is
  older than addon ABI 1.0.
- "statedit: <stat>: set X -> read back Y" is logged for every user change;
  if Y differs from X the game refused or clamped the value.
- "statedit: load settle: auto-apply on/off ..." is logged once per load when
  the saved auto-apply setting is settled.
- "statedit: native <name> faulted: off for this session" means a game native
  threw; the addon switches that one native off for the session.
- "statedit: focus value X is above this character's full meter Y; clamped to
  the full meter" means the Focus Value you picked was higher than this
  character's meter can hold, so the saved value was set to the full meter.
- "statedit: player ped changed; Focus learn cache reset" is logged only on a
  real ped change (respawn, model change, character switch, ped swap, load).

Licence
-------
MIT. See LICENSE. Third-party notices are in THIRD-PARTY.md.
