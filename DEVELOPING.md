# Developing Kerosene addons

Developer notes for the kerosene-addons monorepo. For installing and using the addons, see [README.md](README.md).

Each addon is its own `.asi` built from the [Kerosene addon API](https://github.com/atatotata/Kerosene) headers vendored in its folder; this repository is where the addons are developed, built and released together, with each addon's full git history preserved under `addons/<short>/`.

## Repository layout

- `addons/<short>/` holds one addon each: `src/`, `include/`, `third_party/`, `build.bat`, `package.ps1`, READMEs, CHANGELOG, LICENSE and the addon's original `.github/` files. The nested `.github/workflows` are kept as history only; GitHub runs the root workflows.
- `main` contains every addon's chosen release branch, merged with `--allow-unrelated-histories` (the paths are disjoint), plus the root README, `.gitignore` and workflows.
- Every other imported branch is namespaced `<addon>/<branch>`: `pedwar/main`, `pedwar/feat/law-scan`, `bodyguards-plus/master`, `bodyguards-plus/fix/writhe-fault`, `mapesp/update/kerosene-0.14.2`, and so on. History was rewritten per addon with `git filter-repo --to-subdirectory-filter addons/<short>`; tags from the old repos were not imported.
- Branch in `main` per addon:

  | Addon | Folder | Branch in `main` | Version |
  | --- | --- | --- | --- |
  | Ped War | `addons/pedwar` | `feat/wanted-5star-surge` | 0.5.13-dev |
  | Bodyguards+ | `addons/bodyguards-plus` | `bodyguards-plus/fix/indoor-pursue-0122` | 0.1.27 |
  | Map ESP | `addons/mapesp` | `mapesp/feat/container-collect-020` | 0.2.0 |
  | Loot ESP | `addons/lootesp` | `update/kerosene-0.14.2` | 0.1.0 |
  | MapContrib | `addons/mapcontrib` | `update/kerosene-0.14.5` | 1.1.0 |
  | Stat Editor | `addons/statedit` | `statedit/fix/focus-loop-030` | 0.3.1 |
  | Body Shape Takeover | `addons/bodyshape` | `update/kerosene-0.14.5` | 0.1.0 |
  | World Timers | `addons/worldtimers` | `update/kerosene-0.14.5` | 0.1.0 |
  | Stealth Sight | `addons/stealthsight` | `stealthsight/feat/lights-calm-020` | 0.2.0 |

  The 0.14.5 rebuilds of Map ESP, Stat Editor, MapContrib and World Timers, and the first import of Body Shape Takeover and Stealth Sight, were applied as `git apply --directory=addons/<short>` patches from the standalone working copies (`kerosene-mapesp` etc.), not merged as git histories.

## Kerosene builds and addon ABI

- Kerosene builds: [atatotata/Kerosene](https://github.com/atatotata/Kerosene) is the World API fork. **Ped War needs that fork, branch [`integrate/kerosene-0.15.6`](https://github.com/atatotata/Kerosene/tree/integrate/kerosene-0.15.6)** (fork addon ABI 1.22, on official Kerosene v0.15.6-alpha with ViceHook 0.38.1); on stock Kerosene it shows its World API requirement stub and stays inert.
- All addons except Loot ESP are built against the ABI 1.22 header. The World API moved in ABI 1.21, so they refuse fork builds with ABI 1.5 to 1.20, and the fork refuses addons built for those. Update Kerosene and the addons together.
- Map ESP's Auto-Collect, World Timers' reset actions, and the Body Shape Takeover and Stealth Sight addons also need the World API fork; the rest of those addons run on stock Kerosene.
- Bodyguards+ targets stock Kerosene 0.13.1 or later (addon ABI 1.2). Map ESP, Loot ESP, MapContrib and Stat Editor report ABI 1.1 and load on stock Kerosene 0.14.2-alpha and later. Check each addon's README before installing.

## Building

Each addon builds on its own from its folder; no addon's build scripts depend on the monorepo root. On Windows with MSVC (Visual Studio C++ x64 toolset) installed:

```bat
cd addons\pedwar
build.bat
```

`build.bat` in each addon finds MSVC itself (or uses an already-set-up developer prompt) and builds against the headers and ViceHook SDK vendored in that addon's `include\` and `third_party\vicehook\`. `package.ps1` (Ped War: `tools\package.ps1`) builds the release zip(s) into the addon's `dist\` folder. Ped War's `tools\package.ps1 -KeroseneDir <built Kerosene checkout>` additionally produces the with-Kerosene-WorldAPI zip.

CI (`.github/workflows/ci.yml`) runs on `windows-latest` for `main` and pull requests: a matrix builds every addon with its own `build.bat`, checks that the `.asi` exports the three Kerosene addon entry points (`kerosene_addon_info`, `kerosene_addon_init`, `kerosene_addon_shutdown`) and nothing else except the optional Workshop export `kerosene_addon_manifest`, runs MapContrib's URL-construction self-check, packages the addon and uploads the build and zip artifacts.

## Releases and tags

Releases are cut by pushing a tag named `<prefix>-v<version>` on a commit reachable from `main`:

| Tag prefix | Addon folder | Example |
| --- | --- | --- |
| `pedwar-v*` | `addons/pedwar` | `pedwar-v0.5.9-dev` |
| `bodyguardsplus-v*` | `addons/bodyguards-plus` | `bodyguardsplus-v0.1.8` |
| `mapesp-v*` | `addons/mapesp` | `mapesp-v0.1.0` |
| `lootesp-v*` | `addons/lootesp` | `lootesp-v0.1.0` |
| `mapcontrib-v*` | `addons/mapcontrib` | `mapcontrib-v1.1.0` |
| `statedit-v*` | `addons/statedit` | `statedit-v0.3.0` |
| `bodyshape-v*` | `addons/bodyshape` | `bodyshape-v0.1.0` |
| `worldtimers-v*` | `addons/worldtimers` | `worldtimers-v0.1.0` |
| `stealthsight-v*` | `addons/stealthsight` | `stealthsight-v0.1.0` |

`.github/workflows/release.yml` triggers on those tags, maps the prefix to the addon folder, builds the addon with its own `build.bat`, checks its exports, packages it with its own packaging script and publishes a GitHub Release for the tag with `GITHUB_TOKEN`: the zip(s) from `addons/<short>/dist/` plus a `.sha256` checksum file for every zip. The release body is the top `## ` section of that addon's `CHANGELOG.md`. Ped War's release attaches two zips: `PedWar-<version>.zip` (addon only) and `PedWar-<version>-with-Kerosene-WorldAPI.zip`, built from the Kerosene repo and commit pinned in [`addons/pedwar/include/VENDORED.md`](addons/pedwar/include/VENDORED.md).

## Old standalone repositories

Five of the addons used to live in their own GitHub repositories: [`kerosene-pedwar`](https://github.com/atatotata/kerosene-pedwar), [`kerosene-bodyguards-plus`](https://github.com/atatotata/kerosene-bodyguards-plus), [`kerosene-mapesp`](https://github.com/atatotata/kerosene-mapesp), [`kerosene-lootesp`](https://github.com/atatotata/kerosene-lootesp) and [`kerosene-mapcontrib`](https://github.com/atatotata/kerosene-mapcontrib). Those standalone repositories are left online so their existing releases and links keep working; Stat Editor, Body Shape Takeover, World Timers and Stealth Sight never had a published standalone GitHub repository. New development and releases happen in this monorepo.

## Future cleanup

The Kerosene addon header (`include/kerosene_addon.h`) and the ViceHook SDK (`third_party/vicehook/`) are still vendored separately in each addon, at whatever version that addon was last built against. Deduplicating them into a shared root folder (`shared/`) is planned as a follow-up and is not part of this pass; no addon source or build logic was changed when consolidating.
