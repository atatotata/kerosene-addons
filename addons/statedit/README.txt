Stat Editor v0.1.0 - UNTESTED PRE-RELEASE
=========================================

A standalone Kerosene addon for manually editing the player's Health, Stamina
and Focus, with a Lock toggle for each that keeps the chosen value in place.

WARNING: this is the first build and has not been played in game yet. The
Health calls are the same ones core Kerosene's Heal uses; the Stamina and
Focus setters are estimated from Kerosene's own natives and may not land
exactly on the value you pick. Each user change logs what the game read back
(statedit: ... lines in ViceHook.log).

Requirements
------------
- Kerosene 0.14.2-alpha or later recommended. Loads on stock Kerosene
  0.12/0.13/0.14.2 and on the ABI 1.6 World-API fork.
- ViceHook, as shipped with Kerosene.
- Windows x64. No other addons needed.

Install
-------
1. Close the game.
2. Copy mods\StatEditor.asi from the zip into
   mods\Kerosene\addons\io.github.atatotata.statedit\ under your GTA VI
   install.
3. Start the game, open the Kerosene menu -> Addons -> Stat Editor.

Uninstall
---------
Delete mods\Kerosene\addons\io.github.atatotata.statedit\. Nothing else is
modified.

Menu
----
---- Stat Editor: manual player Health, Stamina and Focus ----
---- Health ----
Health Now       live readout: current / max
Health Value     number 1..1000 (step 5, saved)
Lock Health      toggle (not saved, starts off)
---- Stamina ----
Stamina Now      live readout: current / max
Stamina Value    number 0..200 (step 5, saved)
Lock Stamina     toggle (not saved, starts off)
---- Focus ----
Focus Now        live readout: current [/ full], or "off" when Focus is off
Focus Value      number 0..100 (step 0.5, saved; marked N/A while Focus is off)
Lock Focus       toggle (not saved, starts off)

A value applies as soon as you change it and when its Lock is switched on.
Lock re-checks every ~0.45 s and re-applies the chosen value if it drifted,
never while the player ped is missing or dead. Health is clamped to your
character's current maximum; Stamina to the maximum Stamina; Focus 0 empties
the meter and a value at or above the full meter fills it (the meter is
charged in steps and "full" is learned per character: about 13 at Focus
level 1).

Troubleshooting
---------------
Look in ViceHook.log for "statedit: Stat Editor 0.1.0 ready (...)" to confirm
the addon loaded, and for "statedit: <stat>: set X -> read back Y" lines,
which show what the game reported after a setter ran.

Licence
-------
MIT. See LICENSE and THIRD-PARTY.md. Not affiliated with Rockstar Games,
Take-Two, the VIctory authors, ScriptHook VI, ViceHook, or the Kerosene
authors.
