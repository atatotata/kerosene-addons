# Changelog

## Unreleased

- Rebased onto Kerosene v0.13.1-alpha: re-vendored `include/kerosene_addon.h`
  (ABI 1.2; the addon still reports and targets ABI 1.1, which the 0.13.1
  loader still accepts) and the ViceHook SDK (`sdk/vicehook` at the tag -
  larger `ViceHook.def` / regenerated `ViceHook.lib`, updated `main.h`,
  `types.h`, `LICENSE`, `NOTICE.md`; `natives.h` and `nativecaller.h` are
  content-identical, only line endings differ). No behaviour change; rebuilt
  and re-packaged as v0.1.0 locally (not published). Game build target is
  unchanged (1.0.2.1, build 1794606036).

## 0.1.0 - 2026-12-12

- First public pre-release of Map ESP as a standalone Kerosene addon (ABI 1.1).
- On-screen markers with categories, range, four styles, opacity and optional
  off-screen edge arrows.
- Game map blips on the minimap and pause map, with per-group styles, range,
  limit and optional bigger-blip scale.
- Marker loading from this addon's `mapmarkers.txt`, with MapContrib's newer or
  larger file preferred when it has more than 1,000 valid markers.
- SEH-guarded natives with a per-native and session-wide kill switch.
- Marked as an untested pre-release: not yet verified in a live game session.
