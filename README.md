# Kerosene addons

Standalone addons for the [Kerosene](https://kerosene.gg) trainer for **GTA VI** on the **LarpCity** (LCP) emulator. Every addon is a single `.asi` file that you drop into your game's `mods\` folder.

## Addons

| Addon | What it does | Special requirement |
| --- | --- | --- |
| **[Ped War](addons/pedwar/README.md)** | Starts faction fights between NPCs — gangs, police, locals or animals — around you, from small skirmishes to escalating wars with vehicles. | Needs the Kerosene **World API fork**. |
| **[Bodyguards+](addons/bodyguards-plus/README.md)** | Hires, tasks and keeps a squad of bodyguards. | Works on normal (stock) Kerosene. |
| **[Map ESP](addons/mapesp/README.md)** | Shows nearby loot, collectibles, weapons and activities on screen and on the map, and can auto-collect collectibles. | Auto-Collect needs the World API fork; the rest works on stock Kerosene. |
| **[Loot ESP](addons/lootesp/README.md)** | Shows loot around you as an on-screen overlay. | — (discontinued; no new releases) |
| **[MapContrib](addons/mapcontrib/README.md)** | Keeps Kerosene's map marker data up to date and lets you report missing or wrong markers. | — |
| **[Stat Editor](addons/statedit/README.md)** | Edits your Health, Stamina and Focus, with a lock toggle for each stat. | — |
| **[Body Shape Takeover](addons/bodyshape/README.md)** | Changes your character's body shape, copies a body from an NPC, and can remember a takeover between loads. | Needs the Kerosene **World API fork**. |
| **[World Timers](addons/worldtimers/README.md)** | Adds a page for resetting open-world cooldown timers (gang hideouts, vehicle fence, vendors). | Reset actions need the World API fork; the backend is not working yet (see its README). |
| **[Stealth Sight](addons/stealthsight/README.md)** | Makes peds aim worse when they cannot see you (or each other) well, can make a ped that loses sight of you search for you, and (experimental) can make calm peds ignore you while they can hardly see you. Lamps and headlights can count at night. | Needs the Kerosene **World API fork**. |

## How to install

1. Download the zip for the addon you want from the [Releases](https://github.com/atatotata/kerosene-addons/releases) page.
2. Unzip it into your GTA VI folder — the one that already contains `mods\` — so the `.asi` lands next to `Kerosene.asi`.
3. Start the game and use the addon from Kerosene's menu.

To check the install, look in `mods\` for a file such as `PedWar.asi`, `MapEsp.asi`, `BodyguardsPlus.asi`, `StatEditor.asi`, `BodyShapeTakeover.asi`, `MapContrib.asi`, `WorldTimers.asi`, `StealthSight.asi` or `LootEsp.asi`. The zip's `README.txt` (or `README.md` and `INSTALL.txt` for some addons) has uninstall and troubleshooting steps.

## What you need

- Windows GTA VI with the LarpCity emulator and [Kerosene](https://github.com/atatotata/Kerosene) installed (ViceHook ships with a normal Kerosene install).
- The **World API fork** of Kerosene for Ped War and the features marked above. Ped War also has a release zip that includes that fork.

Most addons are untested pre-releases; each addon's README lists its exact requirements and known limits.

## Help and options

- Found a problem or want to request a feature? Open an issue on this repository's [Issues](https://github.com/atatotata/kerosene-addons/issues) page.
- Addon options are documented in each addon's README (linked in the table above).

Building, repo layout and release process: see [DEVELOPING.md](DEVELOPING.md).
