# MapContrib ("Map ESP Contributor") - recovered specification

This document records what was recovered from the surviving `MapContrib.asi`
(version 1.0, addon id `io.github.atatotata.mapcontrib`, 411,648 bytes) before
it was rewritten from scratch as version 1.1.0. The original source is lost.
Everything below comes from read-only inspection of the binary, its imports and
exports, the installed addon data folder and Kerosene / ViceHook logs.

## 1. Identity and ABI

| Field | Recovered value |
| --- | --- |
| Addon id | `io.github.atatotata.mapcontrib` |
| Addon name | `Map ESP Contributor` |
| Version | `1.0` (imported/exported string `"1.0"`) |
| ABI | Kerosene addon ABI 1.1, stock header (init rejects tables smaller than `0x140` bytes = `sizeof(KeroseneApiV1)` at 1.1) |
| Exports | exactly `kerosene_addon_info`, `kerosene_addon_init`, `kerosene_addon_shutdown` |
| Output name | `MapContrib.asi` |

`kerosene_addon_info` fills size, abi 1.1, flags 0, id, name and version.
`kerosene_addon_init` returns `KEROSENE_UNSUPPORTED_ABI` (5) when the API table
is too small. `kerosene_addon_shutdown` clears the stored API pointer.

## 2. Kerosene API functions used

Offsets in the `KeroseneApiV1` table called by the original init / callbacks:

| Offset | Function | Use in MapContrib |
| --- | --- | --- |
| `0x30` | `register_tick` | Tick for status-change notifications / logging |
| `0x38` | `unregister_addon` | Present in the addon's own thread/exit code |
| `0x40` | `post_job` | Worker job for the non-blocking marker download |
| `0x48` | `menu_create` | One page: "Map ESP Contributor" |
| `0x58` | `add_action` | "Update markers", "Report a missing location here", "Report nearest marker as wrong" |
| `0x88` | `add_info` | "Map data", "Update", "Credit" |
| `0xc8` | `notify` | Corner messages |
| `0xd0` | `log` | `ViceHook.log` lines tagged with the addon id |
| `0xd8` | `subscribe` | Event 5 = `KEROSENE_EVENT_EFFECTS_OFF` (no-op handler) |
| `0x100` | `get_data_dir` | `mods\Kerosene\addons\io.github.atatotata.mapcontrib\` |
| `0x120` | `add_header` | "Marker data", "Reporting" |

No saved items: `item_set_saved` (`0x138`) is never called and there are no
keys in Kerosene's `settings.ini` / `values.ini` for this addon. The only
persistent state is the addon's own data folder.

## 3. Menu

One page, title `Map ESP Contributor` (shows as **Addons -> Map ESP Contributor**).

| Row | Type | Label | Tooltip / description | Right-hand text or action |
| --- | --- | --- | --- | --- |
| header | header | `Marker data` | - | - |
| 1 | info | `Map data` | `The markers file this addon keeps: its own copy in the addon's data folder. Kerosene's Map ESP uses it when it is newer than Kerosene's own mapmarkers.txt.` | `no file yet - press Update markers`, or `<N> markers - updated <YYYY-MM-DD> - source Open GTA 6 Map` |
| 2 | action | `Update markers` | `Downloads locations.json from the Open GTA 6 Map, converts it, and replaces mapmarkers.txt in this addon's folder. Nothing blocks while it runs; the old file is kept as mapmarkers.prev.txt.` | starts the worker job; status becomes `Checking...` |
| 3 | info | `Update` | `Progress of the last update.` | `Not checked yet` initially, then `Checking...`, `Downloading...`, `Up to date`, `Cancelled`, `Updated: +<n> / -<n> markers`, `Updated: ... (meta not saved)`, or `download failed after <ms> ms: <reason>` |
| header | header | `Reporting` | - | - |
| 4 | action | `Report a missing location here` | `Opens the Open GTA 6 Map missing-location form with your game position and map units.` | opens the missing-location issue form |
| 5 | action | `Report nearest marker as wrong` | `Opens the wrong-location form for the nearest marker within 50 m. Needs marker ids, so run Update markers first.` | opens the wrong-location issue form |
| 6 | info | `Credit` | `Opens the issue form in your browser; you review and submit. Contributions are CC BY 4.0.` | `Open GTA 6 Map (fbritoferreira) and gtadb.org - CC BY 4.0` |

Status/notification strings recovered from the binary:

- `Checking...`
- `Downloading...`
- `Up to date`
- `Cancelled`
- `Updated: +%d / -%d markers%s` with suffix ` (meta not saved)`
- `download failed after %u ms: %s`
- `the new file has too few markers`
- `the temporary file could not be written`
- `mapmarkers.prev.txt could not be written`
- `the marker file could not be replaced`
- `Map ESP Contributor: an update is already running`
- `Map ESP Contributor: no player character yet`
- `Update markers first`
- `No marker within 50 m`
- `Map ESP Contributor: opening the missing-location form`
- `Map ESP Contributor: opening the wrong-location form`
- `ready, data folder <dir>`

## 4. Data folder and marker file

Data folder: `mods\Kerosene\addons\io.github.atatotata.mapcontrib\` (from
`get_data_dir`). Files used: `mapmarkers.txt`, `mapmarkers.txt.tmp`,
`mapmarkers.prev.txt`, `mapmarkers.meta`.

`mapmarkers.meta` keys (ASCII, one per line):

```
etag=<ETag from the server>
last_modified=<Last-Modified from the server>
updated=<YYYY-MM-DD>
count=<number of markers>
```

`mapmarkers.txt` header lines (recovered verbatim):

```
# Kerosene map markers. Generated from Open GTA 6 Map (fbritoferreira), https://fbritoferreira.github.io/gta6/ - data CC BY 4.0.
# Underlying landmark data: gtadb.org and contributors, CC BY 4.0. Converted to game X/Y: gx = 32*x - 16384, gy = 16384 - 32*y. No Z (ground it in game).
# Updated <YYYY-MM-DD>: refreshed from locations.json (<N> markers).
# Format: group|kind|x|y|type|name|id     groups: loot, collectible, weapon, activity, other
```

Rows: `group|kind|gx|gy|type|name|id`, where `gx = 32*x - 16384`,
`gy = 16384 - 32*y`, and numbers are printed with up to 4 decimals and trailing
zeros stripped (`-0` becomes `0`). Group per `kind` (recovered from the
binary's lookup tables and verified against the installed marker file):

- `loot`: loot, scoop, safe, smash, towatm
- `collectible`: bottle, card, clothing, doubloon, easteregg, flamingo, magazine, meteorite, mural, package, streetart, treasure, underwater, waink, watch
- `weapon`: weapon
- `activity`: arcade, bank, basejump, bookswap, drone, fence, fishing, gang, hoop, hunting, kittylab, knife, leisure, meditation, payday, playlist, race, range, safehouse, shop, store, stunt
- `other`: everything else (bridge, building, civic, event, food, other, transport, vehicle, ...)

## 5. Update (download) behaviour

- URL: `http://`/`https://` `fbritoferreira.github.io` + `/gta6/data/locations.json` (WinHTTP; the host currently redirects to `gta6.fbritoferreira.com`, which WinHTTP follows).
- User agent: `Kerosene Map ESP Contributor/1.0`.
- Request headers: `Accept: application/json`, `Accept-Encoding: identity`, and conditional `If-None-Match: <etag>` / `If-Modified-Since: <last_modified>` when present in the meta file.
- HTTP 304 -> status `Up to date` and the marker file is left untouched.
- Any other non-200 -> `download failed after <ms> ms: server answered HTTP <code>`.
- Download cap: 32 MB (`the download is larger than 32 MB`), empty body rejected (`the download was empty`), WinHTTP timeouts set, errors mapped to text such as `timeout`, `name not resolved`, `cannot connect`, `connection error`, `secure failure`, `certificate name invalid`, `certificate date invalid`, `certificate authority invalid`, `invalid server response`, `cancelled`, ...
- The body is `locations.json`: a JSON array of objects with `id`, `kind`, `x`, `y`, `name`, `type`, and extra ignored fields. A custom recursive-descent JSON parser is used (messages: `the file is not a JSON array`, `an entry is not a JSON object`, `a JSON entry is not separated by ','`, `data after the end of the JSON array`, `a string does not start with '"'`, `a string is not closed`, `an escape is not closed`, `a \u escape is truncated`, `a \u escape has a bad digit`, `an unknown JSON escape`, `a number is missing`, `a number is not a finite JSON number`, `a JSON key is not followed by ':'`, `a JSON object is not separated by ','`, `a nested JSON object is not separated by ','`, `a nested JSON array is not separated by ','`).
- Fewer than/equal to 1,000 markers -> rejected (`the new file has too few markers`).
- Write sequence: `mapmarkers.txt.tmp` -> existing `mapmarkers.txt` moved to `mapmarkers.prev.txt` (replaced) -> tmp moved to `mapmarkers.txt` -> `mapmarkers.meta` written. Each failure has its own message listed above.
- Diff: marker ids present in the new file but not old (`+`) and old but not new (`-`), reported as `Updated: +<added> / -<removed> markers`.
- The download runs in a `post_job` worker; the UI tick is never blocked. An update already running shows `Map ESP Contributor: an update is already running`.
- Log lines: `Map ESP Contributor: <status>` on completion (notify + log through Kerosene), and `download failed after %u ms: %s` (warning) on failure.

## 6. Reporting behaviour and URLs

All URLs target `https://github.com/fbritoferreira/gta6/issues/new`.

Constants (recovered verbatim):

- `https://github.com/fbritoferreira/gta6/issues/new`
- `https://github.com/fbritoferreira/gta6/issues/new?template=missing-location.yml&title=Missing:%20&game-coords=`
- `https://github.com/fbritoferreira/gta6/issues/new?template=wrong-location.yml&title=Wrong:%20`
- `Reported from in game via Kerosene Map ESP Contributor` (details text for missing-location reports)
- Query parameters in order: `template`, `title`, `game-coords`, `position`, `details`, `location-id`, `name`.

Player position comes from two ViceHook natives (called through `nativeInit`,
`nativePush64`, `nativeCall`):

1. hash `0x6471f11ff69d8a77` -> player ped handle (two 64-bit cells); if both are zero: `Map ESP Contributor: no player character yet`.
2. hash `0x6c660bb25792a0f9` with the ped handle and `1` -> entity coordinates `(x, y, z)`.

Map-unit conversion: `mapX = (16384 - gy) / 32`, `mapY = (gx + 16384) / 32`
(0.03125 = 1/32, 16384.0 in the binary), formatted `%.1f`.

### Missing location

- `title` stays `Missing: ` (already in the base URL as `Missing:%20`).
- `game-coords` = `gx,gy,gz` of the player, each `%.1f`.
- `position` = `mapY,mapX` of the player, each `%.1f`.
- `details` = `Reported from in game via Kerosene Map ESP Contributor`.
- Log/notify: `Map ESP Contributor: opening the missing-location form`.

### Nearest marker as wrong

- If no markers are loaded: `Update markers first`.
- If no player: `Map ESP Contributor: no player character yet`.
- Nearest marker by 2D distance to the player; if none within 50 m: `No marker within 50 m`.
- `title` suffix and `name` parameter = marker `name` (fallback `kind`).
- `location-id` = marker `id` (7th field of the marker line).
- `details` =
  `player <gx>,<gy>,<gz> (map <playerMapY>,<playerMapX>); marker <mx>,<my> (map <markerMapY>,<markerMapX>), <dist> m away`
  with every number `%.1f` and `<mx>,<my>` the marker's stored game X/Y.
- Log/notify: `Map ESP Contributor: opening the wrong-location form`.

### Opening the browser

The original imports only `SHELL32.dll!ShellExecuteW` for opening URLs (no
`ShellExecuteA`). It launches a thread that calls
`ShellExecuteW(NULL, L"open", url, NULL, NULL, SW_SHOW)`; the URL must start
with `https://github.com/fbritoferreira/gta6/issues/new` (else it is ignored).
Import list: `ViceHook.dll` (`nativeInit`, `nativePush64`, `nativeCall`),
`SHELL32.dll`, `WINHTTP.dll`, `KERNEL32.dll` and the static CRT.

## 7. Attribution

- `Open GTA 6 Map (fbritoferreira) and gtadb.org - CC BY 4.0` (Credit row).
- Marker file headers credit Open GTA 6 Map (fbritoferreira), gtadb.org and contributors, CC BY 4.0.

## 8. Runtime evidence (ViceHook.log)

```
plugin MapContrib.asi loaded
addon io.github.atatotata.mapcontrib: ready, data folder C:\Users\Ota\AppData\Local\CNF-Larp-Community\mods\Kerosene\addons\io.github.atatotata.mapcontrib\
init took 12.1 ms (limit 5 ms)
addon io.github.atatotata.mapcontrib 1.0 (MapContrib.asi): loaded, 1 page(s)
Map ESP Contributor: Updated: +508 / -0 markers
addon io.github.atatotata.mapcontrib: update: Updated: +508 / -0 markers
```

The installed data folder holds the result of a 1.0 update: 9,305 markers
dated 2026-12-15 (previous file 8,797 markers dated 2026-12-10), matching
`locations.json` from `https://gta6.fbritoferreira.com/data/locations.json`
(which `fbritoferreira.github.io/gta6/data/locations.json` redirects to).

## 9. Recovered feature table

| # | Evidence string / behaviour from the original | Implemented in 1.1.0 |
| --- | --- | --- |
| 1 | Addon id `io.github.atatotata.mapcontrib`, name `Map ESP Contributor` | yes |
| 2 | Exports `kerosene_addon_info`, `kerosene_addon_init`, `kerosene_addon_shutdown` | yes |
| 3 | One page `Map ESP Contributor` via `menu_create` | yes |
| 4 | Header `Marker data` | yes |
| 5 | Info `Map data` + tooltip about the addon's own copy of mapmarkers.txt | yes |
| 6 | Map data text: `no file yet - press Update markers`, `<N> markers - updated <date> - source Open GTA 6 Map` | yes |
| 7 | Action `Update markers` + non-blocking download tooltip | yes |
| 8 | Info `Update` + tooltip `Progress of the last update.` and status strings | yes |
| 9 | Header `Reporting` | yes |
| 10 | Action `Report a missing location here` + tooltip | yes |
| 11 | Action `Report nearest marker as wrong` + tooltip | yes |
| 12 | Info `Credit` + tooltip and text `Open GTA 6 Map (fbritoferreira) and gtadb.org - CC BY 4.0` | yes |
| 13 | `register_tick` + `subscribe(EFFECTS_OFF)`; notifications/logs delivered on the UI tick | yes |
| 14 | `post_job` worker for the download (non-blocking) | yes (label `Map ESP Contributor: update markers`) |
| 15 | Download `fbritoferreira.github.io/gta6/data/locations.json` with WinHTTP, UA `Kerosene Map ESP Contributor/1.0` | yes |
| 16 | Conditional request headers `If-None-Match` / `If-Modified-Since`, HTTP 304 -> `Up to date` | yes |
| 17 | 32 MB cap, empty-download check, WinHTTP error texts, `server answered HTTP <code>` | yes |
| 18 | JSON parser with the recovered error messages | yes |
| 19 | Marker conversion `gx = 32*x - 16384`, `gy = 16384 - 32*y`, `group\|kind\|x\|y\|type\|name\|id`, kind->group table | yes |
| 20 | Marker file headers, `# Updated <date>: refreshed from locations.json (<N> markers).` | yes |
| 21 | Reject <= 1,000 markers (`the new file has too few markers`) | yes |
| 22 | `mapmarkers.txt.tmp` -> `mapmarkers.prev.txt` -> `mapmarkers.txt` -> `mapmarkers.meta` with the three write-failure messages | yes |
| 23 | Meta keys `etag`, `last_modified`, `updated`, `count` | yes |
| 24 | Diff `Updated: +%d / -%d markers` (+ ` (meta not saved)`), `download failed after %u ms: %s`, `Cancelled`, `Checking...`, `Downloading...` | yes |
| 25 | `Map ESP Contributor: an update is already running` | yes |
| 26 | Player natives `0x6471f11ff69d8a77` and `0x6c660bb25792a0f9`, `Map ESP Contributor: no player character yet` | yes |
| 27 | Missing-location URL base and query order (`game-coords`, `position`, `details`), `Reported from in game via Kerosene Map ESP Contributor` | yes (values percent-encoded, see Deviations) |
| 28 | `Update markers first`, `No marker within 50 m`, nearest marker within 50 m, wrong-location URL (`title`, `location-id`, `name`, `details`) | yes (values percent-encoded, see Deviations) |
| 29 | Details strings `player ... (map ...); marker ... (map ...), <dist> m away` | yes |
| 30 | `Map ESP Contributor: opening the missing-location form` / `... wrong-location form` | yes |
| 31 | URL opened with `ShellExecuteW(NULL, "open", url, ...)` off the game thread, only for `https://github.com/fbritoferreira/gta6/issues/new...` | yes (`CreateThread` + `ShellExecuteW`) |
| 32 | Log `ready, data folder <dir>` | yes |

## 10. Deviations from the original

1. **Percent-encoding (intentional, required).** The original concatenated the
   raw strings into the URL (no encoder was present in the binary), so names
   with `&`, `#`, `+`, `%`, spaces or non-ASCII text broke the form. 1.1.0
   encodes every inserted value (`game-coords`, `position`, `details`, title
   suffix/`name`, `location-id`) with RFC 3986 percent-encoding (unreserved
   `A-Z a-z 0-9 - . _ ~` stay literal, everything else `%XX`). The static URL
   prefixes, including `Missing:%20` and `Wrong:%20`, are unchanged. The
   GitHub form receives the same decoded values as the original intended.
2. **Version strings.** Addon version is `1.1.0` (original `1.0`); the HTTP
   user agent is kept as the recovered `Kerosene Map ESP Contributor/1.0`.
3. **Notifications from the worker.** The original worker set a status that the
   tick picked up and announced. 1.1.0 queues notification/log text from the
   worker and flushes it from the tick on Kerosene's UI fiber, which is the same
   observable result without calling the Kerosene API off the UI thread.
4. **`post_job` label.** Not recoverable from the binary; 1.1.0 uses
   `Map ESP Contributor: update markers` (the log shows
   `addon io.github.atatotata.mapcontrib: update: ...` for the finished job).
5. **Timeout values.** The original called `WinHttpSetTimeouts`; the exact
   numbers are not in the strings. 1.1.0 uses 15 s resolve, 15 s connect, 30 s
   send, 30 s receive. The original also called `WinHttpSetOption`; 1.1.0 sets
   no extra options beyond the headers and timeouts.
6. **Thread for `ShellExecuteW`.** The original used a C++ thread wrapper
   (MSVC runtime `CreateThread` + `FreeLibraryAndExitThread`); 1.1.0 uses a
   plain `CreateThread` worker that frees its argument and exits. Same
   non-blocking behaviour.
7. **Redirect handling.** The original passed through WinHTTP defaults; 1.1.0
   explicitly enables automatic redirects (the download host now 301-redirects
   to `gta6.fbritoferreira.com`), which is what the installed 1.0 data shows it
   already achieved.
8. **Tick / event callbacks.** Recovered tick only announced status changes and
   the `EFFECTS_OFF` handler was empty; 1.1.0's tick drains pending
   notifications and the event handler is a no-op.
9. **Marker file parsing on startup.** The original loaded `mapmarkers.txt` and
   `mapmarkers.meta` at init (the Map data row and nearest-marker lookup work
   before any update in the session). 1.1.0 does the same; malformed lines are
   skipped, and ids missing from older files fall back to an empty id.
10. **No saved settings.** Confirmed absent in the original; nothing was added.
