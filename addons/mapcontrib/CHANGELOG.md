# Changelog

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
