# Kerosene addons

Standalone addons for the [Kerosene](https://kerosene.gg) trainer for **GTA VI** on the **LarpCity** (LCP) emulator, all in one monorepo. Each addon is its own `.asi` built from the [Kerosene addon API](https://github.com/atatotata/Kerosene) headers vendored in its folder; this repository is where the seven Kerosene addons are developed, built and released together, with each addon's full git history preserved under `addons/<short>/`.

## Addons

| Addon | Folder | Version | What it does |
| --- | --- | --- | --- |
| **Ped War** | [`addons/pedwar`](addons/pedwar) | 0.5.10-dev | NPC faction war: spawns gangs, police, locals or animals as rival factions around the player and lets them fight, from skirmishes to escalating wars with vehicles. Needs the Kerosene World API fork. |
| **Bodyguards+** | [`addons/bodyguards-plus`](addons/bodyguards-plus) | 0.1.7 | Hires, tasks and persists a squad of bodyguards. Built against stock Kerosene (addon ABI 1.2, Kerosene 0.13.1 or later). |
| **Map ESP** | [`addons/mapesp`](addons/mapesp) | 0.1.0 | Draws nearby loot, collectible, weapon, activity and other map markers on screen, mirrors them as minimap / pause-map blips and can auto-collect collectibles (Auto-Collect needs the World API fork). |
| **Loot ESP** | [`addons/lootesp`](addons/lootesp) | 0.1.0 | Loot ESP overlay as a standalone addon. Locks to GTA VI build 1.0.2.1 (title build 1794606036). |
| **Map ESP Contributor (MapContrib)** | [`addons/mapcontrib`](addons/mapcontrib) | 1.1.0 | Keeps Kerosene's Map ESP marker data up to date from the Open GTA 6 Map and opens pre-filled GitHub issue forms to report missing or wrong markers. |
| **Stat Editor** | [`addons/statedit`](addons/statedit) | 0.1.0 | Edits the player's Health, Stamina and Focus, with a Lock toggle for each stat. |
| **World Timers** | [`addons/worldtimers`](addons/worldtimers) | 0.1.0 | Adds a World Timers page for resetting open-world cooldown timers (gang hideouts, vehicle fence, vendors). Backend is still an inert scaffold; see its README. |

Most addons are currently untested pre-releases; the README of each addon states its exact requirements, status and limits.

## Installing

Download the zip for an addon from the [Releases](../../releases) page and unzip it into your game folder (the one that contains `mods\`), so the `.asi` lands next to `Kerosene.asi` (`mods\PedWar.asi`, `mods\MapEsp.asi`, ...). Each zip carries its own `README.txt` (plus `INSTALL.txt` where the addon has one) with install, uninstall and troubleshooting steps, and each addon's folder here has the same documentation.

Requirements common to all seven addons: a Windows GTA VI install with Kerosene and ViceHook (both ship with a normal Kerosene install) on the LarpCity emulator.

- Kerosene builds: [atatotata/Kerosene](https://github.com/atatotata/Kerosene) is the World API fork. **Ped War needs that fork, branch [`feature/world-api-0.14.2`](https://github.com/atatotata/Kerosene/tree/feature/world-api-0.14.2)** (fork addon ABI 1.6, rebased on upstream Kerosene v0.14.2-alpha); on stock Kerosene it shows its World API requirement stub and stays inert.
- Map ESP's Auto-Collect and World Timers' reset actions also need the World API fork; the rest of those addons run on stock Kerosene.
- Bodyguards+ targets stock Kerosene 0.13.1 or later (addon ABI 1.2). Map ESP, Loot ESP, MapContrib and Stat Editor report ABI 1.1 and load on stock Kerosene 0.14.2-alpha and later. Check each addon's README before installing.

## Repository layout

- `addons/<short>/` holds one addon each: `src/`, `include/`, `third_party/`, `build.bat`, `package.ps1`, READMEs, CHANGELOG, LICENSE and the addon's original `.github/` files. The nested `.github/workflows` are kept as history only; GitHub runs the root workflows.
- `main` contains every addon's chosen release branch, merged with `--allow-unrelated-histories` (the paths are disjoint), plus the root README, `.gitignore` and workflows.
- Every other imported branch is namespaced `<addon>/<branch>`: `pedwar/main`, `pedwar/feat/law-scan`, `bodyguards-plus/master`, `bodyguards-plus/fix/writhe-fault`, `mapesp/update/kerosene-0.14.2`, and so on. History was rewritten per addon with `git filter-repo --to-subdirectory-filter addons/<short>`; tags from the old repos were not imported.
- Branch in `main` per addon:

  | Addon | Folder | Branch in `main` | Version |
  | --- | --- | --- | --- |
  | Ped War | `addons/pedwar` | `main` | 0.5.10-dev |
  | Bodyguards+ | `addons/bodyguards-plus` | `master` | 0.1.7 (`fix/writhe-fault`, 0.1.8, is a branch only) |
  | Map ESP | `addons/mapesp` | `update/kerosene-0.14.2` | 0.1.0 |
  | Loot ESP | `addons/lootesp` | `update/kerosene-0.14.2` | 0.1.0 |
  | MapContrib | `addons/mapcontrib` | `update/kerosene-0.14.2` | 1.1.0 |
  | Stat Editor | `addons/statedit` | `update/kerosene-0.14.2` | 0.1.0 |
  | World Timers | `addons/worldtimers` | `update/kerosene-0.14.2` | 0.1.0 |

## Building

Each addon builds on its own from its folder; no addon's build scripts depend on the monorepo root. On Windows with MSVC (Visual Studio C++ x64 toolset) installed:

```bat
cd addons\pedwar
build.bat
```

`build.bat` in each addon finds MSVC itself (or uses an already-set-up developer prompt) and builds against the headers and ViceHook SDK vendored in that addon's `include\` and `third_party\vicehook\`. `package.ps1` (Ped War: `tools\package.ps1`) builds the release zip(s) into the addon's `dist\` folder. Ped War's `tools\package.ps1 -KeroseneDir <built Kerosene checkout>` additionally produces the with-Kerosene-WorldAPI zip.

CI (`.github/workflows/ci.yml`) runs on `windows-latest` for `main` and pull requests: a matrix builds every addon with its own `build.bat`, checks that the `.asi` exports exactly the three Kerosene addon entry points (`kerosene_addon_info`, `kerosene_addon_init`, `kerosene_addon_shutdown`), runs MapContrib's URL-construction self-check, packages the addon and uploads the build and zip artifacts.

## Releases and tags

Releases are cut by pushing a tag named `<prefix>-v<version>` on a commit reachable from `main`:

| Tag prefix | Addon folder | Example |
| --- | --- | --- |
| `pedwar-v*` | `addons/pedwar` | `pedwar-v0.5.10-dev` |
| `bodyguardsplus-v*` | `addons/bodyguards-plus` | `bodyguardsplus-v0.1.8` |
| `mapesp-v*` | `addons/mapesp` | `mapesp-v0.1.0` |
| `lootesp-v*` | `addons/lootesp` | `lootesp-v0.1.0` |
| `mapcontrib-v*` | `addons/mapcontrib` | `mapcontrib-v1.1.0` |
| `statedit-v*` | `addons/statedit` | `statedit-v0.1.0` |
| `worldtimers-v*` | `addons/worldtimers` | `worldtimers-v0.1.0` |

`.github/workflows/release.yml` triggers on those tags, maps the prefix to the addon folder, builds the addon with its own `build.bat`, checks its exports, packages it with its own packaging script and publishes a GitHub Release for the tag with `GITHUB_TOKEN`: the zip(s) from `addons/<short>/dist/` plus a `.sha256` checksum file for every zip. The release body is the top `## ` section of that addon's `CHANGELOG.md`. Ped War's release attaches two zips: `PedWar-<version>.zip` (addon only) and `PedWar-<version>-with-Kerosene-WorldAPI.zip`, built from the Kerosene repo and commit pinned in [`addons/pedwar/include/VENDORED.md`](addons/pedwar/include/VENDORED.md).

## Old standalone repositories

Five of the addons used to live in their own GitHub repositories: [`kerosene-pedwar`](https://github.com/atatotata/kerosene-pedwar), [`kerosene-bodyguards-plus`](https://github.com/atatotata/kerosene-bodyguards-plus), [`kerosene-mapesp`](https://github.com/atatotata/kerosene-mapesp), [`kerosene-lootesp`](https://github.com/atatotata/kerosene-lootesp) and [`kerosene-mapcontrib`](https://github.com/atatotata/kerosene-mapcontrib). Those standalone repositories are left online so their existing releases and links keep working; Stat Editor and World Timers never had a standalone GitHub repository. New development and releases happen in this monorepo.

## Future cleanup

The Kerosene addon header (`include/kerosene_addon.h`) and the ViceHook SDK (`third_party/vicehook/`) are still vendored separately in each addon, at whatever version that addon was last built against. Deduplicating them into a shared root folder (`shared/`) is planned as a follow-up and is not part of this pass; no addon source or build logic was changed when consolidating.
