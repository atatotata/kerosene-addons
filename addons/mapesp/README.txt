Map ESP v0.2.0 - standalone Kerosene addon (UNTESTED PRE-RELEASE)
=================================================================

Requires Kerosene 0.14.5-alpha or newer (this addon reports addon ABI 1.1 and
still loads on 0.11.0-alpha or newer) with ViceHook.
Auto-collect (collectibles, plus stand-in rewards for yellow loot boxes, SCOOP
containers and safes) additionally needs a fork with the extended World API
(item_give). Container rewards are chosen by the addon, once per marker, and
do not open or empty the real container.
Made against GTA VI build 1.0.2.1 (build 1794606036).

Install
-------
Unzip this archive into your game folder (next to the game executable) so you
get:

  mods\MapEsp.asi
  mods\Kerosene\addons\io.github.atatotata.mapesp\mapmarkers.txt

Start the game, open the Kerosene menu, go to Addons -> Map ESP, and turn on
Map ESP. Everything is off by default; the Auto-Collect page has the
collectible auto-collect and the three container toggles (loot boxes, SCOOP
containers, safes).

Uninstall
---------
Close the game, then delete mods\MapEsp.asi and the folder
mods\Kerosene\addons\io.github.atatotata.mapesp\.

Coexistence
-----------
If your Kerosene build has a built-in Map ESP, keep that one off. This addon
cannot detect it and both will draw and fight over blips.

Troubleshooting
---------------
See mods\ViceHook.log for "Map ESP addon ready (v0.2.0)" and native-fault messages.
Three native faults disable all guarded natives for the session (kill switch).

This is an untested pre-release: it has not been played in game yet.

Licence: MIT (c) 2026 atatotata. See LICENSE and THIRD-PARTY.md.
Map data: Open GTA 6 Map (fbritoferreira) and gtadb.org, CC BY 4.0.
