# Changelog

## 1.1.0 (Kerosene 0.14.5 rebuild) - 2026-12-22

- Compiled only, not tested in game: rebuilt for Kerosene 0.15.6, World API 1.22 (addon ABI 1.22, ViceHook SDK 0.38.1). No source change: the API and SDK changes are additive only. It does not load on older fork builds (ABI 1.5 to 1.20), because the World API moved.

- Compiled only, not tested in game: rebuilt for the Kerosene 0.15.0 fork (addon ABI 1.21, ViceHook SDK 0.33.0). It does not load on older fork builds (ABI 1.5 to 1.20), because the World API moved. Update Kerosene and all addons together.

- Re-vendored for upstream Kerosene **v0.14.5-alpha** (`b7c8893`), no
  behaviour change:
  - `include/kerosene_addon.h` replaced byte-for-byte (SHA-256
    `487F08ECFB9D40BF9ED37E60A1D79EAA4BD1C8B7C86A465E343197DD6CF6BE7A`) from the fork branch `feature/world-api-0.14.5`
    (`4966583`): stock addon ABI 1.3 prefix plus the fork's World API tail
    (fork ABI 1.12, minor 12).
  - `kerosene_addon_info` still reports `abi_major = 1`, `abi_minor = 1` as
    explicit literals, not `KEROSENE_ADDON_ABI_MINOR` (which is 12 in the fork
    header). No fork-only World API field is used.
  - `third_party/vicehook` re-vendored from `sdk/vicehook` at tag
    `v0.14.5-alpha`: ViceHook **0.29.2** official release (additive-only;
    `inc/main.h`, `inc/natives.h`, `VERSION` and `ViceHook.def` updated;
    `LICENSE`, `NOTICE.md`, `inc/nativecaller.h` and `inc/types.h` unchanged).
    `ViceHook.def` now lists 306 exports (was 265, 41 added, 0 removed);
    `lib/ViceHook.lib` regenerated from it with `lib.exe`.
  - `nativeInit(uint64_t)`, `nativePush64(uint64_t)` and
    `uint64_t* nativeCall()` are unchanged; the two raw-hash natives are
    called as before. Builds clean with `/W4` and still exports exactly the
    three addon entry points.

## 1.1.0 - 2026-12-15

Rewritten from scratch after the original 1.0 source was lost. The behaviour
was recovered from the installed `MapContrib.asi` (read-only); see
`SPEC-recovered.md` for the recovered spec, the feature/evidence table and the
deviations.

- Same addon id `io.github.atatotata.mapcontrib` and name
  "Map ESP Contributor"; Kerosene treats it as the same addon and the data
  folder is reused.
- Same single page with the recovered rows, labels, tooltips, right-hand texts
  and log/notify messages: **Marker data** (header), **Map data**,
  **Update markers**, **Update**, **Reporting** (header),
  **Report a missing location here**, **Report nearest marker as wrong** and
  **Credit**.
- **Update markers**: non-blocking `post_job` worker downloads
  `locations.json` from the Open GTA 6 Map with WinHTTP (`If-None-Match` /
  `If-Modified-Since`, HTTP 304 -> `Up to date`, 32 MB cap, redirects followed),
  parses it with a JSON parser, converts to `group|kind|x|y|type|name|id`,
  rejects 1,000 markers or fewer, writes `mapmarkers.txt.tmp` ->
  `mapmarkers.prev.txt` -> `mapmarkers.txt` -> `mapmarkers.meta`, and reports
  `Updated: +N / -M markers` or `download failed after N ms: <reason>`.
- **Reporting**: missing-location and nearest-marker-within-50 m wrong-location
  forms for `fbritoferreira/gta6`, built from the player position read through
  ViceHook natives `0x6471f11ff69d8a77` and `0x6c660bb25792a0f9`. The browser is
  opened with `ShellExecuteW` on a worker thread, so the tick never blocks, and
  only GitHub issue-form URLs are opened.
- **Deviations**: inserted URL values are now percent-encoded (RFC 3986), which
  the original did not do; version is 1.1.0; notifications are flushed from the
  tick on the UI fiber; timeouts and the `post_job` label are chosen, not
  recovered. Full list in `SPEC-recovered.md`.
- Stock Kerosene ABI 1.1 only (no World API); exactly the three exports
  `kerosene_addon_info`, `kerosene_addon_init`, `kerosene_addon_shutdown`.
- Build and release automation: `build.bat` (MSVC x64, `/W4`), `package.ps1`,
  `tools/selfcheck.bat` (prints the generated URLs), GitHub Actions CI and a
  release workflow on `v*` tags.

## 1.0

- Original release. Source lost; behaviour recorded in `SPEC-recovered.md`.
