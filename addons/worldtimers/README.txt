World Timers v0.1.0 - standalone Kerosene addon (PRE-RELEASE SCAFFOLD, NOT FUNCTIONAL YET)
=========================================================================================

NOT FUNCTIONAL YET: the reset backend has no timer mapped for game build
1.0.2.1 (build 1794606036). Every action resets nothing and reports "0 timers
reset; timer map not available for this game build". The addon is the working
menu, wiring and status; a later timer discovery pass makes the actions work.

What it is meant to do
----------------------
Reset the game's open-world cooldown timers from the Kerosene menu
(Addons -> World Timers):
  - Reset Gang Hideout Timers     gang hideout respawn timers
  - Reset Vehicle Fence Timers    vehicle-fence sale cooldown + daily cap
  - Reset Vendor Timers           vendor restock timers
  - Reset All Open-World Timers   all three groups at once
Manual actions only: nothing runs at start-up or on a tick, nothing is saved.

Requires
--------
- Kerosene 0.14.5-alpha or newer with ViceHook to load the addon (it reports
  addon ABI 1.1 and never touches the fork's World API 1.6 field
  `world_timers_reset` unless the host advertises it, so stock 0.14.5-alpha
  [addon ABI minor 3] and older stock builds from 0.11.0-alpha onward load it
  too).
- The reset actions need the custom Kerosene fork (rebased on upstream
  0.14.5-alpha; fork ABI 1.21, minor 21, but `world_timers_reset` is still the
  ABI 1.6 field after item_give with an unchanged contract). On stock
  Kerosene 0.14.5-alpha the addon loads and the page is shown, but Status says
  "Needs Kerosene World API 1.6 (world_timers_reset)" and the actions do
  nothing.
- The World API call was added for GTA VI build 1.0.2.1 (1794606036); other
  builds are refused by the backend.

Install
-------
Unzip this archive into your game folder (next to the game executable) so you
get:

  mods\WorldTimers.asi

Start the game, open the Kerosene menu, go to Addons -> World Timers. While
the backend is unmapped the Status row reads "Actions available; timer map
pending", then "Timer map not available for this game build" after an action.

Uninstall
---------
Close the game, then delete mods\WorldTimers.asi.

Log
---
See mods\ViceHook.log for "worldtimers:" lines: one throttled status line per
reset call from the backend, and the addon's "World Timers addon ready" line.

Licence: MIT (c) 2026 atatotata. See LICENSE and THIRD-PARTY.md.
