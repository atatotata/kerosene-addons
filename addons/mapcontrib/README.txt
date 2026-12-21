Map ESP Contributor (MapContrib) v1.1.0 - standalone Kerosene addon
==================================================================

Requires Kerosene 0.10.0 or newer (addon ABI 1.1) with ViceHook.

This 1.1.0 release is a rewrite from scratch: the original 1.0 source was lost
and the behaviour was recovered from the installed MapContrib.asi. The addon
id (io.github.atatotata.mapcontrib) and name (Map ESP Contributor) are
unchanged. See SPEC-recovered.md and CHANGELOG.md.

Install
-------
Unzip this archive into your game folder (next to the game executable) so you
get:

  mods\MapContrib.asi

Start the game, open the Kerosene menu, go to Addons -> Map ESP Contributor.
Press "Update markers" once to download the Open GTA 6 Map marker data into

  mods\Kerosene\addons\io.github.atatotata.mapcontrib\

Uninstall
---------
Close the game, then delete mods\MapContrib.asi and the folder
mods\Kerosene\addons\io.github.atatotata.mapcontrib\.

What it does
------------
- Update markers: downloads locations.json from the Open GTA 6 Map
  (fbritoferreira) in a background Kerosene job, converts it to
  mapmarkers.txt (group|kind|x|y|type|name|id) and keeps the old file as
  mapmarkers.prev.txt. Up to date checks use ETag / Last-Modified.
- Report a missing location here: opens the Open GTA 6 Map missing-location
  form with your game coordinates, map units and details.
- Report nearest marker as wrong: opens the wrong-location form for the
  nearest marker within 50 m (needs marker ids, so update first).
- Credit: Open GTA 6 Map (fbritoferreira) and gtadb.org - CC BY 4.0.

Troubleshooting
---------------
See mods\ViceHook.log for "Map ESP Contributor:" lines and
"addon io.github.atatotata.mapcontrib: ready, data folder ...".

Licence: MIT (c) 2026 atatotata. See LICENSE and THIRD-PARTY.md.
Marker data: Open GTA 6 Map (fbritoferreira) and gtadb.org, CC BY 4.0.
