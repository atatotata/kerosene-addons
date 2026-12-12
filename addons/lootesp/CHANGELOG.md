# Changelog

## 0.1.0 — 2026-12-12

First public build. **Pre-release: not tested in game yet.**

- Loot ESP as a standalone Kerosene addon (ABI 1.1), built for GTA VI build 1.0.2.1 (title build
  `1794606036`). Other game builds show "Unavailable: needs game build 1.0.2.1" and do not scan.
- Ported from Kerosene's Loot ESP: pure-memory object-pool walk, `loot.txt` labels, categories and
  colours, carry/hide-on-me heuristics, marker styles (Dot / Corners / Frame / Label only), opacity,
  distance fade, labels, off-screen arrows and the status row.
- Loot ESP page: toggle, range 20–200 m, style, opacity, hide items on me, off-screen arrows, show
  distance, seven category toggles, status.
- Tools page: Log nearby objects, Log what I'm looking at, Object Finder, model list count.
- Settings persist in the addon's `values.ini`.
- The addon data folder gets a default `loot.txt` if none is installed.
- Licensed **GPL-3.0-or-later** (c) 2026 atatotata: the scan, label rules and loot check are ported
  from worldsmith (GPL-3.0-or-later), which sets the licence of the whole addon. Source:
  <https://github.com/atatotata/kerosene-lootesp>.
- Vendored ViceHook SDK headers and import library (`third_party/vicehook/`, MIT and CC BY 4.0) and
  the Kerosene addon header (`include/`, MIT), so the build needs only Visual Studio.
- `package.ps1` builds and packs `dist/kerosene-lootesp-v0.1.0.zip` with a SHA-256 file.
- Known limits at this version: unverified in game, game-build locked, "hide/grey looted" are
  informational only, synchronous pool scan on `post_job`, English only.
