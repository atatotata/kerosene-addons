# Changelog

All notable changes to Ped War are recorded here. The format is close to
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versions are the
addon's own `addon_info.version`, not a SemVer promise. Ped War is built against
the custom Kerosene World API fork (fork addon ABI 1.16, minor 16, rebased on
upstream Kerosene 0.14.2-alpha); it runs on older World API builds too, where the Finite Ammo rows show as
unavailable, (before World API 1.9) the world-ped cap falls back to the compiled 48, (before 1.11) Wanted back
uses `wanted_get` stars only, (before 1.12) vehicle, aircraft and boat crews keep the category models, (before
1.14) the friendly-fighter hostile-to-player probe is off, and (before 1.13) the police truce scans the nearby list; on
stock Kerosene 0.14.2-alpha it shows only the World API requirement stub and stays inert.

## [Unreleased] - 0.5.13-dev

### Added

- **Gang aircraft engage ambient police helicopters in a truce (0.5.13-dev, unverified in game)**: during a police truce the truce scan marks unadopted ambient law peds riding in a vehicle at least 20 m (up to 5000 m) above ground, and gang aircraft passengers can now pick those ambient law aircraft as targets next to tracked Fighters, using the scan's stored position, while the circle centre also counts them and the 10 s `air N combat` line names `ambient-aircraft`. No new native or host ABI is added, and a host without `entity_height_above_ground` keeps the old Fighter-only targeting. Seated firing remains unverified in game.
- **5-star gang surge (0.5.13-dev, unverified in game)**: new optional **Police > 5-star gang surge** toggle (default off, saved in `values.ini`, snapshotted at war start) makes every partner (gang/local) faction one player-allied coalition against the law while a war runs at 5 or more wanted stars: rival partners become neutral to each other, an active police truce ends at once and no new truce scan starts until the surge is over. Uncapped partner foot waves (6 peds per 1.5 s at 5 stars, 8 per 1.0 s at 6+), armored tier-4 gang cars (every 8 s / 6 s, up to 2) and an armed Valkyrie in circle-and-shoot (every 24 s / 18 s, under 2 active) spawn around the current player/zone centre on their own timers, independent of the Car waves, Aircraft and Escalation settings, up to the host `world_ped_limit()` (default 48; `KEROSENE_MAX_WORLD_PEDS` up to 512, host limit still applies; while surge is active, 9 ped slots are kept free for its armored cars and aircraft, normal foot/car/air waves pause, and Wanted backup's wanted-cop reserve is released, so wanted cops only adopt from room above the vehicle reserve). Partner fighters get tier-4 military gear through an atomic effective-tier override (launcher draw frequency forced to High without changing the saved setting), existing eligible partner fighters are queued for a tier-4 re-arm, and a dedicated budgeted ambient-law scan (radius max(backup radius, 200 m), 4 `ped_info` reads per tick) feeds the existing Manhunt code even with the Manhunt toggle off. The surge deactivates 5 s after wanted drops below 5 stars or at war stop: gear off, war-start caps restored, ambient law list cleared and normal relations/retargeting resume, while spawned fighters and vehicles stay ordinary war units. No new natives or host ABI; normal behavior is unchanged when the toggle is off.
- **CCTV camera sweep (0.5.13-dev, unverified in game)**: new optional **Combat > Shoot CCTV cameras** toggle (default off, saved in `values.ini`, snapshotted at war start) lets partner gang peds spawned inside a premises register that floor and shoot out the 14 known CCTV camera prop models scanned within 24 m of it on the same floor through the host World API 1.22 `world_object_scan`/`world_object_break` calls (shooters within 45 m, up to 2 breaks per pass, no order changes, cameras already gone are skipped; when no tracked-gun shooter is found, an on-foot partner without a launcher or bat/melee state is used as fallback and the host skips the visual shot if his hands hold no weapon, and the logs report handled cameras, break failures and fresh cameras without a shooter). The vendored `kerosene_addon.h` grows to fork ABI 1.22 (minor 22) with `KeroObjectInfoV1` and the two object calls; a host without them logs once and leaves the sweep off. Version stays `0.5.13-dev`.
- Compiled only, not tested in game: rebuilt for Kerosene 0.15.6, World API 1.22 (fork `integrate/kerosene-0.15.6` @ `cc42822`). The vendored `include/kerosene_addon.h` is byte-unchanged from the 1.22 header (upstream 0.15.6 left it alone), and no source changed: Ped War uses no ViceHook SDK. `include/VENDORED.md` and the README header notes now name the 0.15.6 branch, commit and ABI 1.22. Version stays `0.5.13-dev`.
- Compiled only, not tested in game: rebuilt for the Kerosene 0.15.0 fork (addon ABI 1.21). It does not load on older fork builds (ABI 1.5 to 1.20), because the World API moved. Update Kerosene and all addons together.


### Changed

- **Max alive raised to 512 (0.5.13-dev, unverified in game)**: **Reinforcements > Max alive** now accepts 4-512 instead of 4-40, matching the Kerosene world-ped limit range, and saved values above 40 are kept instead of clamped back. The effective alive cap is still the lower of Max alive, Max total and Kerosene's world-ped limit, so raising it above those has no extra effect, and the default stays 32. No host ABI or version change.
- **Truce hunting shield and foreign law-model filter (0.5.13-dev, unverified in game)**: outside the wanted window, an active Manhunt order with a live law target is no longer cleared as a rival-fight suspect just because rival gang peds are closer than the officer: a mode 2 mover at any distance and a same-floor mode 1 fight target within 55 m are spared, while fighters with no live target, a far or other-floor target, a search order or a non-hunt fight are still checked. Handles that `ped_adopt` refuses as another addon's ped (BAD_HANDLE or BAD_ARG, such as bodyguards on the Security model table) are remembered for 5 minutes and filtered from truce police, wanted backup and recruit scans, ambient law counts, Manhunt targets and surge law scans. No host ABI or version change.
- **Indoor wanted truce pressure (0.5.13-dev, unverified in game)**: with a police truce and the wanted alliance active, the truce ceasefire detector no longer clears active hunters (hunt modes 1-3) or fighters already on an indoor exit move just because rival gang peds are nearby, so indoor-spawned gang peds keep running out to law targets instead of being re-cleared and held quiet. Adopted wanted cops are now hunted by Manhunt as law targets while a police truce runs (backup orders are suspended then), so gang peds engage all law on the field, including the wanted cops already shooting at them; outside a truce wanted cops stay with the wanted backup pass. No host ABI or version change.
- **Escalation start tier up to 4 (0.5.13-dev, unverified in game)**: **Start tier** now offers 3 and 4 up to **Max tier**, so a war can open at a higher tier and the timer only climbs from there; saved values and menu changes are clamped to Max tier. Starting at tier 4 skips the timed climb and spawns fighters with tier-4 gear immediately. No host ABI or version change.
- **Slow spawn models and truce arrivals (0.5.13-dev, unverified in game)**: a model that times out or fails to spawn now rests for a while instead of being dropped for the session (only a model the host rejects as invalid is still excluded), and one success clears that. Waves skip a gang whose models are all resting and give the turn to the other side, and a gang that cannot deploy is retried briefly and named once. Long truces now keep tracking every arrival instead of losing count past the first ones. Deployment retries re-check live ped and Max-alive room before taking and per batch, so a wave plus a retry cannot exceed Max alive, and one job spends at most about 13 s probing (one slow model); a wiped-out side that has fielded fighters no longer keeps the war open for its pending peds. A gang whose gendered crew models are all resting skips car, aircraft, transport and moving spawns until a later wave instead of using another gender's look, and retired arrival handles expire after 15 s.
- **Truce ceasefire (0.5.13-dev, unverified in game)**: a truce now clears old fights of on-foot gang fighters and hands each a Manhunt, police or hold order at once. During the truce a fighter is cleared again when a living rival gang fighter is within 30 m and the nearest live police officer (measured in 3D) is at least 8 m farther away than that rival, unless his own live hunt target is on the same floor and no farther than the rival plus 5 m; the old 25 m police-free zone, the blanket 55 m police shield for hunters and the general own-target shield are removed, and the order gate still refuses new orders to attack a rival gang. A corrected fighter is held quiet for 2 s on the addon's wall clock before his next order, the correction line logs the quiet pause, and accidental crossfire and the return fire it causes cannot be prevented; war totals log cleared, corrected and refused counts with an estimated death split near police.
- **Indoor hunt exits (0.5.13-dev, unverified in game)**: on a host whose World API has `ped_indoors` (fork ABI 1.21), a gang fighter inside a building whose target is outside gets a go-to at that target's real position instead of a fight task, so he leaves through the normal door and stair pathing; this applies to law targets only (truce cops, wanted cops, law-type factions and ambient law peds from Manhunt, never rival gang fighters, holdouts, animals, the partner or the player), checked before any indoor probe. While he is inside and the target is outside, Manhunt gives him no fight, search, stuck or close-in order, and wanted backup orders also walk him to the cop first. The target is probed first, reads are cached for 1.5 s per handle and war and capped at 80 host probes per tick; an unknown answer never drops an exit already walking (it only refreshes the go-to), a refused task clear is retried later without issuing a fight, and an older host keeps the previous behaviour, with no host ABI or version change.
- **Manhunt: new arrivals move faster (0.5.13-dev, unverified in game)**: with a police truce and Manhunt on, a new police arrival still gets a first hunter immediately when one can be spared, and can now also take one of two hunters from an effective fight (the old target keeps one) or turn a lone nearby mover. Later hunters come from a free fighter, a nearby mover or an effective fight with three or more hunters, with the fresh window widened to 20 s, the nearby test to 50 m / 10 m nearer, the reassignment pass to 4 pulls, the failed retry to 0.75 s and the hold to 4 s. A zero-hunter arrival is re-served after 3 s doubling to a 60 s cap with its fresh window reopened, moving hunters switch to an officer at least 15 m nearer after a 5 s hold, and the existing totals and batch log line still report first-hunter moves, extras and re-serves separately.
- **Story partner safety (0.5.13-dev, build-validated only, not verified in game)**: on hosts whose World API has `partner_side_relation` (fork minor 21) the war identifies the story partner (Jason or Lucia, the lead model the player is not using) right at war start with one synchronous scan, and the 1 Hz budgeted scan takes over if she is not within 60 m; every owned side gets towards her group the same relation it has towards the player (Watching RESPECT, wanted alliance COMPANION, truce police and law sides as towards the player, NEUTRAL for sides hostile to the player by role), re-applied at once when a side is created, the role or alliance changes, she is found or her group changes, with one log line per side showing side, her group, both levels and result code. Her group being the player's writes nothing (already covered by the player relations); the partner and any vehicle she is in are never adopted, recruited, ordered or targeted; the cache clears on loss, death, distance, character switch and war stop (only one lead model nearby is accepted when the player uses another model, both nearby meaning none). The per-fighter correction (friendly-side fighters in combat within 20 m of her or sharing her vehicle while she is in combat or hurt within 5 s and no enemy fighter within 20 m, shared player-correction tail, Target role excluded) stays as a fallback with enemy-nearby skips counted in the summary, adopted ambient peds have their side read back with mismatches counted, the search also runs during ally calls outside a war, and older hosts get the earlier protections plus one log line and `API missing` in the summary.
- **Air stay drift measured horizontally; Valkyrie keeps its three crew (0.5.13-dev, build-validated only, not verified in game)**: the circle drift leave now uses horizontal distance only (the old 3D distance counted height, so a helicopter orbiting 200 m overhead left as "drifted"), with the bound zone radius plus 150 m (clamped centre + circle radius + one circle radius for capture and wide turns) for 18 s. The timer is held while a living passenger gunner is in combat with a target within 300 m, but only up to the bound plus 300 m horizontally (500 m at the 50 m zone), so a helicopter dragged kilometres away while fighting stragglers still leaves. The leave line and periodic telemetry log horizontal distance and altitude separately, the player line logs horizontal distance, the seat audit counts any seat in the same aircraft, and the Valkyrie keeps its three crew (the host now retries a passenger in another free seat on air crews only; an older host keeps today's behaviour). No addon ABI, header or version (stays 0.5.13-dev) change; the ~200 m circle height at that zone is not changed (inferred game obstacle avoidance).

- **Launchers indoors (0.5.13-dev, build-validated only, not verified in game; not proven in game)**: On a host with World API 1.21 (`ped_indoors`, read-only, any fiber) ground launcher holders (anti-air gunners, vehicle busters, random T4 launcher carriers, for gangs, police and allies; not seated aircrew) switch to an ordinary gun indoors: two agreeing reads 0.75 s apart (holders read every 0.75 s, so the stow normally starts within ~1.5 s of entering) queue a worker that re-reads the launcher's tracked rounds, removes the launcher (`ped_remove_weapon_wait`) and gives an ordinary gun, keeping exactly the rounds read just before removal; two agreeing outdoor reads at least 2 s apart give the launcher back with those real rounds (6 s minimum between switches, unknown changes nothing, stows go ahead of upgrades, one removal per re-arm job). When a stow starts the fighter's queued items (re-equip, launcher resupply, upgrades, resupply, ammo checks, rechecks) are pulled and what they held released, and items already inside a running job are skipped by the worker for a fighter whose stow is pending. Any launcher give through the shared give check is held back while the host reads the ped as inside (spawn, anti-air arm, buster arm, upgrades, repairs, recruit/drop/relocation re-arms); a spawned fighter gets an ordinary gun at once and is owed the launcher with its normal budget (with Finite Ammo off rounds are not tracked, so the re-give uses the normal non-finite amount). With Finite Ammo on, 0 rounds kept means no launcher is given back (no free rocket: the debt and the role end, he keeps the ordinary gun, one log line); a rollback with 0 rounds arms an ordinary gun; once a give landed it is not given twice; a refused stow is decided on the worker's explicit removal verdict (gone / still on the ped / unknown); the remembered ordinary gun is reused with its own tracked rounds (0 stays 0) and is kept until a stow lands. Anti-air does not pick or keep gunners indoors (candidates are tried once per pass with a bounded read budget) and releases them without an arm failure or burning the per-aircraft pick limit; stowed launchers still count for the per-side launcher limit and are skipped by upkeep, vehicle orders, upgrades, launcher resupply, When Empty and repair. Reads are capped at 2 per tick for launcher holders only; an older host keeps today's behaviour with one log line; switch in/out/refused lines are rate-limited to one per second and the war summary reports the totals. No version change.
- **Air approach position fix, bounded orbit, distance-based landing limits (0.5.13-dev, build-validated only, not verified in game)**: Aircraft no longer use the faction anchor as their position before the first vehicle position read, so **Land & rappel** starts its approach from the real spawn point and issues LAND only when the watched position is within 30 m of the anchor. Approach and final-descent limits now scale with distance, height and speed (12-45 s and 12-40 s, extended while altitude really falls, hard caps 55 s and 45 s, worst case 100 s), and the drop still needs below 15 m within 25 m. The circle centre is clamped to the zone radius plus 50 m around the live zone centre (the zone centre with no enemy), and a circling aircraft beyond zone radius plus 100 m for 18 s leaves through the normal leave path and frees its slot. Logs add the real approach distance, LAND altitude and distance, drop or fallback reason, the clamped centre (rate limited) and the drift leave.
- **Launcher hold for ground launcher roles (0.5.13-dev, build-validated only, not verified in game; launchers are not proven fixed)**: a 2026-12-27 log shows every launcher re-equip answering in hand while the weapon-0 read is back to "not the tracked launcher" within a 3 s anti-air pass and tracked launcher rounds never drop (the held hash is not visible to the addon, so the cause stays an inference). Anti-air gunners and vehicle busters therefore keep the role and their tracked launcher, re-equips stop at 3 per role (reset only when tracked launcher rounds drop, i.e. the launcher really fired) and 8 per war (never reset), and a spent budget ends the role after an 8 s grace or two empty-handed pass reads at least 1.5 s apart with a restore and a 120 s cooldown (at most 6 new gunners per aircraft, none at the per-war cap); a buster without the launcher in hand gets his normal foot order, and no repair starts for a live launcher role.
- **Launcher role follow-ups (0.5.13-dev, build-validated only, not verified in game; launchers are not proven fixed)**: a vehicle buster (or any ex-gunner still tracking a launcher outside an anti-air crew) now gets the launcher upkeep from one 3 s periodic pass whatever orders he gets (no vehicle in range, faction targeting the player, hunter, ally assist), and with no vehicle target in range only "nothing in hand" is acted on, so holding a sidearm there never spends his re-equip budget or starts the spent grace. The two empty-handed reads that end a spent role are at least 1.5 s apart, a failed third re-equip uses the 120 s spent-budget cooldown, and the vehicle order still needs the launcher in hand. In approach mode an aircraft with no position read after 10 s gets the circle task once (logged once) and cannot bounce back. Docs corrected: the 8-per-war cap never resets, the worst landing attempt is 100 s, and the aircraft index does not restart between wars. New `launcher hold:` episode lines (at most every 10 s per fighter, with the weapon-0 return code, first-miss delay and distance) and a war summary line (lost, recovered, replaced, re-equip budget spent, launcher rounds fired) settle the next run. No host, ABI, header or version change.
- **Air seat guns and seat check (0.5.13-dev, build-validated only, not verified in game; no claim that shotguns are fixed and no FPS or crash-fix claim)**: Ped War's own paths no longer hand a seated aircraft passenger a shotgun, launcher, sidearm or unmanaged arm-set loadout; any fallback or repair give tries the VF5 SMG first, then the other allowed seat guns (M350, KZ-59, Duke 556), skipping guns seats refused this session. The gun actually given is re-read about every 5 s; a missing gun gets up to three quick re-equips, then one switch to the VF5 if it was another gun, then a quiet slow re-equip every 30 s, and the passenger is never given a finite ammo cap. The 10 s combat line also counts a verified seat gun because the game's armed flag reads 0 for seated passengers holding a gun (this is a flag/display issue, not a proven empty-handed crew). About 2 s after spawn every seat is read again; a living passenger outside the aircraft on two reads at least 1 s apart is despawned and removed from the crew count, while a dead passenger is left to the normal cleanup. A known wrong held gun cannot be removed by the addon because it cannot read which gun is held, and the host's weapon-removal call only confirms the requested gun is gone but may take another weapon of the same carry class on the way, so that needs a host change; no host, ABI, header or version change.
- **Aircraft leave after dropping their crew; Land & rappel lands before dropping (0.5.13-dev, build-validated only, not verified in game)**: **Land & rappel** now flies to the faction anchor and lands only close to it, letting passengers off only below 15 m near the anchor and holding there for a bounded time; if the landing takes too long it drops nobody and falls back to **Circle & shoot** with the gunners aboard. Dropped passengers get no orders or weapon changes until they are off the ropes, and anyone still aboard when the hold times out is despawned where they sit before the aircraft flies off. A leaving aircraft is no longer an anti-air target, and relocate passes leave a dropping passenger alone. Once its passengers are down, or **Circle & shoot** has had no living passenger left for a few seconds, the helicopter flies far away from the zone and the player and is removed when far enough or after a timeout, taking no Max aircraft slot (at most two extra leaving at once) and counting as neither lost nor downed. Unverified in game.
- **Launcher frequency, limited launcher resupplies, anti-air during a truce (0.5.13-dev, build-validated only, not verified in game)**: the Escalation page gains a saved **Launcher frequency** row (Low 10 %, Normal 20 % default, High 30 %) that sets the launcher's exact share of the tier-4 primary draw while ordinary guns keep their proportions, applies to later draws, is also used by police and allied factions, and loads Normal (20 %) for saves that do not have the setting yet. Resupplying an ordinary gun holder can now draw a launcher again, but only while his faction's other living launcher carriers plus queued resupplies stay under the larger of 1 or the configured percentage of its living fighters; repairs and restores never pick a launcher, and a tracked launcher that is not in hand (whatever rounds it has left) gets up to three bounded re-equips of that same launcher before any repair replaces it; the re-equip count carries across repair episodes and no new repair episode starts while a recheck is in flight. During a police truce anti-air crews can also target a rival partner gang's aircraft, while same-camp gangs, player-allied factions and the player's own aircraft stay excluded and ground relations and the truce are unchanged. The war summary reports the configured share, launchers landed by source, resupply refusals at the limit, launchers replaced by a repair and anti-air assignments during a truce, and High means more explosions in game.
- **Spawn stop on `KEROSENE_NOT_ACTIVE`, mixed room/no-safe note, tick indentation (0.5.13-dev, build-validated only, not verified in game)**: `spawnOne` returns `KEROSENE_NOT_ACTIVE` (the host addon was deactivated mid-spawn) without retrying another model and without a blacklist strike; initial deploy, animal and wave jobs stop quietly on it, and an ally spawn batch that hits it is dropped on the worker (its spawned fighters despawned, its in-flight count returned in full, nothing queued) so reservations and `g_allyInFlight` stay exact. When an ally call ends with zero allies after seeing both `NOT_FOUND` and ped-cap shortfall (`g_allyRoomWarned`), the room note is shown instead of "Move outside or to open ground" and the end line says so. Indentation of `g_allyNow += dt` and `g_allyNoSafeSeen = false` fixed; no behaviour change from that. No host, ABI, header or version change. Unverified in game.
- **Lower tick cost (0.5.13-dev, build-validated only, not verified in game)**: polls, scans, aircraft reads, new-fighter setup and retarget orders are spread over ticks under one shared `ped_info` budget of 24/tick (per-pass caps: poll 6, aircraft watch 2 + crew 1, truce 6, wanted 5, recruit 2; holds and the accuracy sweep take the last 2). Caps are maxima taken from what is left in call order, not reserves: aircraft reads and the 0.5 s priority / 2 s idle poll targets (6 reads/tick = 180/s at 30 fps, 120/s at 20 fps) hold only for modest counts; above that the due queue is served oldest first (70 priority + 10 idle at 20 fps: about 0.6 s) and nobody is skipped. Allies are polled every 0.5 s war or not. Scans take handles once, continue through ordinary Follow-mode movement (abandon only on a jump past 80 m or 3/4 of the scan radius) and decide only on a complete scan; wanted also drops on episode close or a player teleport. New fighters configure 2/tick (1-6 ticks for a 3-fighter wave, ceil(N/2) generally); retarget issues 8/tick and the 3 s restart waits for a running pass (role, alliance and relation changes restart at once; war stop clears it). A `warperf` line every 10 s of war time logs tick averages/worst, section averages, `ped_info` calls per tick and live counts; the slow-tick line stays. No host, ABI or header or version change; unverified in game, no FPS or crash-fix claim.
- **Ally calls retry a no-safe stage before ending (0.5.13-dev, build-validated only, not verified in game)**: a `KEROSENE_NOT_FOUND` from a stage no longer ends an ally encounter at once. The remaining planned stages still fire and the peds missing from that stage (all of them when none has spawned yet) are queued as bounded retry stages (groups of at most 3, at the same 1.5 s cadence, at most `kAllyRetryStages` = 2 per encounter, total stages capped by `kAllyStageArray`), the same bound a partial NOT_FOUND already used. The encounter ends with the existing note "Ped War: no safe place to spawn allies here. Move outside or to open ground and try again.", reason "no safe spawn point" and no 30 s cooldown only once every planned and retry stage is used up with zero allies spawned (`g_allyNoSafeSeen`); "nothing spawned" remains for calls that never saw a NOT_FOUND. In-flight counts stay exact: every posted stage reserves its peds in `g_allyInFlight` and every result (live, stale generation or zero size) subtracts exactly what it asked. The warning line now reads `ally: no safe spawn point here (gen, stage of total): spawned, short; stages and retry stages left`, the zero-spawn case logs the retry line `ally: no-safe at stage ...` and the end line is `ally assist: no safe spawn point after every stage and retry; ending with 0 spawned.` The README blip sum notes that vehicle and aircraft blips come out of the same 64 per addon. The vendored header comment now lists the current host method names; no ABI change. Unverified in game.
- **Ally number: larger calls 10 / 15 / 20 (0.5.13-dev, build-validated only, not verified in game)**: the "Ally number" list on the Ally assist page gains 10, 15 and 20 allies after the existing 3, 5 and 7, so saved indices 0-2 keep their meaning and the default stays 5. Stages scale without a burst: 3 = 1+1+1, 5 = 2+2+1, 7 = 2+2+3 (unchanged), 10 = 2+2+2+2+2 (last group at 6.0 s), 15 = 3+3+3+2+2+2 (7.5 s), 20 = 3+3+3+3+2+2+2+2 (10.5 s); first group at once, then a group of at most 3 every 1.5 s (`kAllyStagePlans`, `kAllyMaxStages` 8, `g_allyStages` sized 10). Every stage still uses the shared `spawnRoom(cap)` with the war's effective cap while a war runs (truce/wanted reserve, in-flight waves, crews and in-flight allies subtracted), so war plus 20 allies stays within the ped cap and reserves; when room is short, what fits spawns, one log warning and one corner note say so per encounter, and no reservation leaks. A partial `KEROSENE_NOT_FOUND` after some allies spawned no longer silently drops the rest: up to two bounded retry stages (groups of at most 3, same 1.5 s gap) ask for the missing peds, counted once in `short`. Large calls (10/15/20) trim per-ally breadcrumbs to the before-spawn and before-arming lines (arming carries position and spawn rc) plus one adoption summary per batch; 3/5/7 keep the old breadcrumbs. Manhunt still serves one ally hunter per visit (20 allies cycle in 20 ticks), retarget, cleanup, blips and summaries were checked for large counts. Menu tooltip, README and this entry updated; no host, ABI or header change; no crash-fix claim. Unverified in game.
- **Indoor wars and ally assist (0.5.13-dev, build-validated only, not verified in game)**: on a Kerosene host with World API fork minor 20 (header vendored, ABI 1.20; older hosts ignore the new flag bit and keep their old behaviour), war spawns made while the player is under a roof go through the host's indoor floor search: the player's floor in the building, then points nearer the player with `avoid_player` relaxed to 5 m and then 3 m, then, for wars only, confirmed street-level points outside within 60 m. That covers the war settings that place fighters on foot (factions, formation, radius smallest to largest, Follow and moving wars, waves, relocate passes, animals, reserve, `Spawn near cover` scored on indoor candidates); small rooms fit fewer fighters per batch and later waves top up when there is room (no stacking, no endless retry). Ally assist (`Call local allies`) sets `KEROSENE_SPAWN_NO_STREET_FALLBACK` (feature-detected from the header macro), so an ally is placed on the player's own floor or the call reports "no safe spawn point" when nothing indoors fits; it never falls back to the street. Not indoors by design: car waves (roads and vehicle nodes), boats (water) and aircraft crews (air) keep spawning on roads, water and in the air. Multi-room buildings with different interior ids per room and buildings with no interior id rely on the host's chest-height line-of-sight and roof evidence (host `docs/ADDONS.md`, Placement); a closed door can hide a room. The host's reject log splits rejections into height, interior, no floor and blocked. Unverified in game: whether the host's indoor placement probes work on this build (if the ground native ignores the start height, war spawns fall back to the street and ally calls report "no safe spawn point" as before).
- **`ped_give_weapon` failure on a deleted ped is not a bad weapon (0.5.13-dev, build-validated only, not verified in game)**: a `ped_give_weapon` call that fails because the ped was deleted during the give now comes back as `KEROSENE_BAD_HANDLE` from the host; the addon's give accounting (`weaponGiveAttempt`) counts it only in its failed-give total and leaves that weapon hash's failure count and session blacklist untouched, so a deleted ped cannot walk a weapon hash towards the blacklist (the host's seated-equip diagnostic wait also runs only when its log line will really be logged). Not verified in game.
- **Aircraft seat launchers removed; passengers try a stronger seat gun (0.5.13-dev, build-validated only, not verified in game)**: the 0.5.13-dev aircraft-launcher feature is removed in full (unreleased menu list "Aircraft launchers", designation roll, per-seat launcher state, combat hold, launcher targeting/ordering/maintenance, counters, logs, docs); a saved "Aircraft launchers" value from an older build is ignored harmlessly and other saved settings keep their keys. Ground launchers (anti-air role, vehicle busters, T4 mix, ground re-equip) are untouched, seated aircrew never get a launcher by any path, and every passenger (never the pilot) gets vehicle combat at drain. Seat guns: each passenger tries AdB M350, then Kozlov KZ-59, then Duke 556 (aircraft only spawn at tier 3+), then the normal T2-capped seat gun. Each candidate once per passenger: give, read the held weapon after a 3 s settle, and if not "held" re-equip once (ammo-0 give) and read again about 1 s later. "Held" keeps the gun; only the second read with a successful re-equip can be "no" (another gun is in hand); empty hands give no held value and, like anything else, are "unknown" and never condemn a gun. A refused gun is skipped for later aircraft only after two different aircraft refused it this session (two passengers of one helicopter count once; air seats only, ground weapon blacklist untouched), and the skip is logged. One 25 s deadline per passenger covers the whole walk from spawn; then the normal seat gun is queued once and late trials are dropped. Landing/rappel/despawn, death, war stop, stale epochs and old hosts leave no tracking behind; passengers end untracked with the game's own ammo (Finite Ammo on or off). Logs: one verdict line per candidate (`air N: seat S seat gun <name> (<hash>): held yes|no|unknown (read rc A then B, re-equip rc E, give rc G, track rc T)`), the skip line, and a war summary of held, refused, unknown, normal seat gun and skipped. Pilot and car crews unchanged. Seat use of rifles/MGs is unverified in game.
- **Old gun removed on a Finite Ammo tier-rise upgrade; restores never draw a launcher (0.5.13-dev, build-validated only, not verified in game)**: on a host with World API 1.19 (`ped_remove_weapon_wait`, feature-detected; older hosts keep the previous behaviour, the old gun staying untracked in the inventory) a tier-rise upgrade under Finite Ammo removes the old gun before giving the new tier loadout, because the game's carry-class remove would otherwise also take a new gun of the same class. The planned primary is picked first (`planPrimaryGive`; `giveWeaponsFor` tries it first), the same-hash draw removes nothing, a sidearm of another class stays, and any non-OK removal answer (UNSUPPORTED, BAD_ARG, NOT_FOUND, ERROR) still runs the give as before. If the give or the tracking then fails, the old gun is given back and re-tracked at its old remaining rounds; if it cannot be given back, the existing carry-over repair gives the tier loadout capped at the old rounds with no launcher, and a fighter left unarmed is picked up by the budgeted repair. `ARM_RESTORE` now passes `allowLaunchers = false`, so a restore never draws a launcher from the T4 mix with Finite Ammo on or off; fresh spawns and upgrades keep the full mix. Header refreshed to ABI 1.19. Not verified in game.
- **T4 escalation weapon mix (0.5.13-dev, build-validated only, not verified in game)**: at escalation tier 4 every ordinary fighter used to get the first usable hash of a fixed list (the KZ-59 for everyone except a one-in-four "explosive" roll that gave the M350 LMG the small explosive budget), so nothing else in the list was ever used and nobody got a launcher. T4 primaries are now a weighted random draw from `kT4Guns` with named weight constants totalling 100 (checked by `static_assert`): assault rifles 55 % (KZ-59 40, Duke 556 15), LMG 20 % (M350), marksman/heavy sniper 15 % (M306 10, FF-50 5), launchers 10 % (H-AT). The existing fallback hash `0xBC1A27DB` (not in the item catalogue) has no weight of its own: it only substitutes for the launcher's 10 when the H-AT is blacklisted or its give just failed in the same call, is never picked when launchers are not allowed, and when both launcher hashes are unusable the launcher share is dropped and its 10 redistributed over the other guns. Frag and Molotov stay out of the primary mix (a throwable equipped as primary is unverified as something a ped fights with). The ammo budget follows the weapon chosen: a launcher gets `launcherBudget()` (a twelfth, at least 3), every other gun including the LMG the full `ammoBudget()`. Blacklisted hashes are skipped and their weight redistributed; a failed give falls back to another weighted pick among the remaining usable guns (at most 4 gives per call) before the sidearm / `ped_arm_set` fallback, with per-hash failure/blacklist accounting unchanged. Launchers are kept out of repairs, restores and resupplies of ordinary-gun fighters with Finite Ammo on or off: a carry-over repair (`carryRounds >= 0`) never picks a launcher and still caps at `min(budget, carried)`; the repair paths with no known round count and the arm/recheck fallbacks of a fighter whose last known gun is an ordinary T4 gun pass `allowLaunchers = false` (decided from the caller's `carryRounds` and that flag, not from the Finite-Ammo-adjusted carry value); a normal resupply of a fighter whose tracked gun is an ordinary T4 gun draws no launcher, while a random launcher carrier or unknown hash keeps the full mix. `giveWeaponsFor` keeps its signature (one new trailing defaulted `allowLaunchers = true` parameter, so other callers are unchanged; a tier-rise upgrade deliberately draws the full mix, so an existing fighter can be upgraded to a launcher). A random launcher carrier keeps `launcherHash == 0`: not an anti-air gunner or buster, no vehicle targeting, normal When Empty handling (bat plus tracked T0 sidearm). Tiers 0-3 are unchanged. Because law and gangs share the code, Ped War's own tier 4 police get the same mix; it is not a copy of the game's 5-star police gear (unknown). The war summary logs `escalation: T4 primary mix given: ...` with per-war counts by weapon kind. No host, ABI or header changes for this item (the 0.5.13-dev build as a whole needs host World API 1.19 for the old-gun removal).
- **Tier-4 gang accuracy (0.5.13-dev, build-validated only, not verified in game)**: at escalation tier 4 gang-type factions (`FT_GANG`) get higher per-ped accuracy, 75-88 for Assault/Cover and 60-70 for Stand (named constants, clamped to 0-100), instead of the base 60-75 / 45-55; law, locals, animals, the player's allies and gangs below tier 4 or with Escalation off keep the base ranges. `randomAccuracy` now takes the owning faction type: foot spawns/relocates and airborne/landed transports pass their plan type, car and moving-skirmish crews (and converted crews) `carCrewType`, aircraft crews (and rappelled passengers) `a.type`, boat/transport crews `t.theme`, ambient gang recruits the plan type; police, wanted cops, truce police, animals and ally spawns are never boosted. A new UI-fiber pass (`gangAccuracyBoostPass`, after `updateEscalation`, independent of Upgrade existing fighters) raises living gang fighters already on the field when the tier reaches 4: at most 4 eligible fighters examined per tick (the `ped_info` check and the `ped_accuracy` call each use one slot of that budget), a fighter is raised only when `ped_accuracy` returns OK (`Fighter::accuracyBoosted`), a failed call counts in `g_accuracyFailed`, leaves his accuracy untouched and is retried at most once (2 attempts per fighter per war, `Fighter::accuracyBoostTries`); dead/gone/released peds are skipped and results count in the existing `g_accuracyOk`/`g_accuracyFailed`. Seated crew boosted at conversion time. If the tier falls below 4 mid-war the sweep pauses and already-raised fighters keep their value; sweep state resets at war start and stop (the escalation tier itself is not changed at war stop). One log line per war when the sweep first runs out of work, reporting that first completed sweep's successes and failures (fighters raised by a later returning tier are not added). More accurate gangs are more dangerous to the player when hostile; README updated.

- **Escalation upgrade replaces the old gun with Finite Ammo (0.5.13-dev, build-validated only, not verified in game)**: fixes tier-rise upgrades under Finite Ammo doing nothing (a real tier-4 log ended `upgrades 0, kept old gun 43`); the worker had treated an in-hand tracked gun as "kept" and returned without giving the new tier loadout. Now a living ordinary fighter queued at a tier rise gets the current tier loadout through the existing `giveWeaponsFor` path, with a fresh finite budget tracked on the new primary's hash; `upgrades N` counts LANDED upgrades (primary give OK, not sidearm-only, budget set OK and `ped_ammo_get(newHash)` OK), once per fighter per tier change, and the fighter's `gunHash` follows the new gun. "In hand" (`ped_ammo_get(0)` OK) is separate: the immediate weapon-0 read is not reliable failure evidence, so a landed upgrade is never reverted for it; when it does not read in hand, one bounded delayed `ARM_EQUIP_CHECK` (~1 s, new kind) re-equips newHash at most once with an ammo-0 give (no second budget, no loadout give, no loop), logs confirmed / still not in hand, and holds the budgeted no-weapon repair during that window (5 s safety deadline). Same-hash tier steps are re-budgeted on the same gun. If the give or the tracking failed, the old gun's tracking is restored at exactly its remaining rounds (or the in-hand gun capped at that count if the old-hash set is refused) and it is re-equipped, counted kept. Still not upgraded: launcher roles, seated aircrew, melee/When Empty states, animals, truce police, wanted cops, allies; dry or no-longer-tracked fighters are dropped without a give. Every arm-job exit that posts no result (stale/cancelled job, invalid handle, missing API, ped_info dead/gone, aircrew) now releases the in-flight upgrade mark, so a transient failure no longer blocks later tier rises. Pacing: at most three upgrade items per job, restore items taken ahead of upgrades, and at most one old-gun-removal-capable upgrade per job (so new spawns, resupply and repairs get a turn between removals), upgrade batches 0.5 s apart. A dropped upgrade recheck item also releases its in-flight mark; after the old-gun removal wait one `ped_info` read is made: gone (`KEROSENE_BAD_HANDLE`) or dead drops the upgrade, any other read failure continues while the war is current. An old gun that reads 0 rounds left after the wait (confirmed or unconfirmed removal) is re-given as the dry tracked gun: the ped is untracked first, the old hash tracked at 0 with FINITE only (no STRIP) and the old gun re-equipped, When Empty then owns him; if the re-give fails the entry is untracked again and the melee bat fallback runs. `applyFiniteAmmo` uses STRIP only when the total is above 0 and FINITE only at 0, so a restored or carried count of 0 is not stripped at once. The weapon fallback of `ensureWorkerWeapon` keeps launchers out for an ordinary T4 gun's hash, and the last-resort `ped_arm_set` fallback uses Basic whenever the weapon draw would not pick a launcher (`!(allowLaunchers && carryRounds < 0)`), including a carried count. The last-resort `ped_arm_set` fallback of a call with launchers not allowed uses Basic instead of the Heavy set. Logs: `landed ... confirmed in hand | not yet in hand, delayed check queued` with the rounds actually tracked, delayed-check result, and kept lines with the failure reason. Known limits: the old-gun removal bullet above needs `ped_remove_weapon_wait` (ABI 1.19); on an older host the API cannot remove a weapon, so a different old gun stays in the inventory untracked after a landed upgrade and the game AI switching back to it could bypass the finite cap (unresolved, unverified in game); a failed upgrade can leave the T0 sidearm tried, or weapons from `ped_arm_set` on a total give failure, untracked. No host, ABI, header, version (stays 0.5.13-dev), tier/selection/vehicle/accuracy edits for this item (the host World API 1.19 / header change belongs to the old-gun removal bullet above); README consolidated to one full description under Escalation.
- **Spawn balance for lopsided wars (0.5.13-dev, build-validated only, not verified in game)**: fixes the 0.5.13-dev no-safe-spawn handling when one side's anchor sits inside or behind a building the player is in. The host safety check is unchanged (same query flags, `AVOID_ROOF` kept, no host or ABI change); the addon now (1) gives every faction two alternative anchors on its own sector angle, pulled toward the zone centre (`max(8 m, 0.20 x radius)` and `max(4 m, 0.10 x radius)`, never farther out than the normal anchor); deployment moves a faction to the next anchor after 2 consecutive `KEROSENE_NOT_FOUND` answers, and a reinforcement or relocate wave after each single no-safe answer (3 anchors within the 3-answer wave stop); the 6-consecutive-answer deployment skip is kept and still ends a faction after all three anchors (2 + 2 + 2, static_assert); (2) deploys the factions round-robin, one attempt per turn inside each 3-ped job, so a blocked anchor cannot spend the batch while the other side waits (deployment order and which faction's ped is spawned first change; counts, ped models, query parameters, flags, the 3-ped batch and the 6-answer skip stay as before, and an open-ground war deploys the same number of peds per side); (3) lets reinforcement waves retry the same alternative anchors (an anchor-switch retry does not use up one of the wave's ped slots), keeps the 3-consecutive-answer stop and the 90 s anchor cooldown, and only cools the anchor for a trailing no-safe answer when the wave spawned nothing (`made == 0`); (4) when a side finishes deployment with fewer than half its planned peds, logs `spawn: deployed short: ...` and shows one corner note `Ped War: side deployed short: ...` (worker queues it with the war epoch, the UI tick shows it only for the current war, cleared at war start; no note when deployment stopped on `KEROSENE_LIMIT`); (5) guards the deployment no-safe mask writes with `!stale()` so a stale job cannot set or clear another war's mask. Relocation respawns get the same alternative anchors. Wave selection, wave room (`min(Max alive - alive, spawnRoom)`) and the `wave skipped` behaviour are unchanged: waves never exceed Max alive, Max total, the ped cap or reserves.

- **Menu layout (0.5.13-dev, compiled only, not tested in game)**: the pages are regrouped for scanning, with no
  behaviour, default or key change. Root page: Start War / Stop War, Status, Clean up now (moved from Safety), header
  Quick settings with Intensity and Zone radius, header Pages with one link per page in setup order (War Zone,
  Factions, Combat, Reinforcements, Escalation & aircraft, Police, Ally assist, You & display). New page **Ped War:
  Police** (Police truce, Police needed, Truce holdouts, Truce area; Wanted backup, Backup radius, Vehicle busters).
  War Zone gains the moving war group (Moving war, Skirmish spacing, Skirmish lead); Factions keeps formation, count
  and the gender and model rows under Genders / Models headers; Combat gains Combat style and Spawn near cover at the
  top, with Pursuit and Ammo headers; Escalation gains Tiers and Aircraft headers (Anti-air (gangs) under Aircraft);
  Reinforcements gains Foot waves / Car waves / Recruits (Ambient recruits, Recruit radius) / Transport (link) /
  Population limits (Max total peds, World ped cap) headers; Ally assist puts Call local allies and Stop ally
  assist first under an Ally assist page; You & display (Ped War: You) unchanged in rows. Tooltips shortened to one
  or two plain sentences; technical detail stays in README. Saved settings survive: page titles and row labels are
  unchanged, and each row that moved to another page keeps its old `<page>/<label>` key by leaving a hidden owner
  row on its old page (item_set_visible 0, or the hidden `Ped War: Safety` page for Max total peds) while the
  visible row mirrors it and writes changes back into the owner with item_set_toggle/int/list; the host still
  saves and restores hidden items, so values.ini is read exactly as before on the first start, and no second key
  exists that an old value could overwrite. On a host without item_set_visible (before addon ABI 1.1) the moved
  rows fall back to saving under the new key. Favourites on the moved rows are
  matched by page and row, so add those again. README menu tree and locators, INSTALL and CHANGELOG updated.

- **War-tick cost (0.5.13-dev, compiled only, not yet tested in game)**: staggered the periodic war passes so at most
  one runs per tick (`pickPeriodicPass`: poll+corpses 0.5 s, truce 1 s, wanted 1 s one tick after truce,
  pursuit+stalemate/relocate 1 s, anti-air 3 s, retarget 3 s, animal 2 s, recruit 2 s, backup order 2 s, telemetry
  5 s), with negative first-due offsets in `startWar`; the old multi-pass `peds_near` pre-scan
  (`prewarmNearSnapshot`) is removed because no two scan passes share a tick. Wanted snapshot read every other tick
  (and always on wanted/telemetry ticks); at most 2 `ped_ammo_get` checks per tick (was 3, and the duplicate
  `applyAmmoResults` call in `ammoEmptyPass` is gone); at most 1 `ped_targets_player` probe per tick (was 2); re-arm
  worker jobs carry at most 3 items (was 6) so fewer give-item frames land on one tick. New slow-tick log line
  `tick N ms: fighters= ammo= hostile= pursuit= relocate= truce= wanted= recruit= retarget= antiair= telemetry=` at
  most once per 10 s when a tick took at least 5 ms. Intervals, in-tick ordering (truce before wanted, pursuit
  before the stalemate push) and gameplay behaviour are unchanged; only the tick each pass lands on moved. Not yet
  verified in game.

### Added

- **Tier 4 armoured gangs (0.5.13-dev, build-validated only, not verified in game)**: gang car waves (and the
  transport fallback) at tier 4 now draw from a new armoured table `apc`/`brigade`/`stockade` instead of T2
  burrito/rumpo; gangs at T0-3, police and locals are unchanged, moving-war skirmishes stay on T2 burrito/rumpo,
  and no rhino is given to gangs. Models are plain Emergency & Military names hashed with `modelKey`
  (`carModelKey` gives police and gang `apc` the same plain key); armour, armament and seats are assumed from the
  names/game knowledge because the data has no such fields. The Stockade's assumed 2 seats cap its gang T4 crew to
  2 before the reserve is taken (reserve/release still match; a T2 fallback keeps the smaller crew). If an
  armoured model returns BAD_ARG/ERROR with no vehicle, a non-stale job retries once with the previous gang model
  (burrito/rumpo) and logs `car: <model> could not be spawned (rc); falling back to <model>`; the model is stored
  in the session model-fail memo (second failure blacklists it for the session; the memo copies the name instead
  of keeping a pointer). A job that went stale during the up-to-5 s model load does not retry and releases once;
  a vehicle spawned for a stale war is despawned on drain. After a car/aircraft spawn is drained, one `ped_info`
  per crew member logs `car <n> (<model>): <seated> of <crew> crew seated` / `air <n> (<model>): <seated> of
  <crew> crew seated` once per vehicle, because the host creates every requested crew ped without checking the
  seats. At tier 4 in Circle & shoot gangs use plain `valkyrie` (assumed armed, assumed 4 seats; buzzard not used
  because it is assumed 2 seats for the 3-person crew) with `maverick` as fallback and the same stale check
  before the one-retry fallback log `air: <model> could not be spawned (rc); falling back to maverick`; Land &
  rappel keeps maverick. No addon task makes a pilot or passenger fire mounted helicopter weapons. Archived-log
  facts: plain-named `apc`, `riot` and `rhino` each spawned once in police car waves with "crew 4" reported (the
  reported count, not proof of four seated); no archived log has a `brigade`, `stockade` or `valkyrie` spawn.
  README Escalation updated.
- **Manhunt toggle (0.5.13-dev, build-validated only, not verified in game)**: saved toggle "Manhunt" on the Police page (default off; off = unchanged behaviour). On: during a police truce partner gangs, truce police and law plan fighters hunt enemies via areEnemiesEx (truce police, law factions, holdouts where hostile) plus the unadopted ambient law handles with positions from the existing 1 Hz truce scan (only the chosen ambient target is validated with one ped_info; wanted cops stay with the wanted backup pass); ally assist widens its 1 Hz law scan to 150 m, validates targets against that scan and delays the no-law end to 45 s (180 s timeout and player-left end unchanged; a police truce still ends an ally encounter). One monotonic hunt clock (g_huntNow). Movement with hysteresis: enter fight at 35 m, run again beyond 55 m; ped_go_to (4 m/s) re-issued after 5 s, or once the target moved 8 m (at most every 1.5 s); ped_fight issued once on entering combat and re-issued only when not in combat for 8 s (closing in to 12 m first). Stuck = 7 s without closing 3 m, own movement > 3 m or target movement: he fights from where he is for 8 s, then takes another target if one is known, or the same one again. Unarmed fighters, launcher fighters and factions that are after the player keep their normal orders. A fighter who stands still for 15 s away from his target also closes in, even if the game reports him in combat. Per-target limit max(4, ceil(hunters/targets)) per side; when every target is full he joins the nearest one, so nobody searches while an enemy is known. Search keeps one goal until reached (6 m), stuck or 25 s, starting near that side's last known enemy position and then moving to a different point. Sliced to 2 war hunters + 1 ally hunter per tick; hunters are skipped by retarget/pursuit/push/catch-up/backup/launcher passes. Toggle off / truce end / stop / ally end / shutdown clear state and restore normal orders (allies with no target get an own-position hold). Logs: on/off line, 10 s state line, war summary (hunts, active time, deaths on all sides during hunts, orders) and ally summary (active time, orders). Docs and tooltip updated.

- **Ally assist - player-defence standoff (0.5.13-dev, build-validated only, not verified in-game; off by default, feature fully inert until enabled)**: a standalone encounter (not a Role, independent of startWar) where the player calls 3/5/7 local allies from the plan's gang model pools (staged 1+1+1 / 2+2+1 / 2+2+3 at 16 m on the side away from the law centroid) to fight ambient law enforcement surrounding them, wanted or not. Trigger: menu action Call local allies / Stop ally assist or a rebindable hotkey (default F9); optional off-by-default Auto-offer from a 1 Hz peds_near_wide heuristic (3+ law peds, 3 of 4 quadrants, mean 8-60 m, pre-engagement, 4 s hold), never auto-spawns. Allies get their own lazily created pedwar_ally side (COMPANION to the player with player-side NEUTRAL via player_side_relation_ex when present, HATE to law sides, NEUTRAL to gangs/holdouts; reset on end/shutdown), use the existing spawn/configure/arm/blip path and the finite-ammo snapshot (war snapshot during a war, else the Finite Ammo setting; no When Empty pass standalone), and are skipped by every war pass (retarget, probe, relocate, catch-up, pursuit, push, AA picker, escalation upgrade, wanted backup/buster loops) with deaths not counted in war totals. Targets are only ambient law peds found by the 1 Hz scan (never adopted, never player/civilians/wanted cops), ordered ped_fight every 3 s. Ends on no law target 8 s, player lost, >90 m away or in a vehicle 3 s, 180 s timeout, manual stop, Stop War/Clean up now, police truce or wanted backup starting, or disabling the feature; cleanup despawns allies via a worker job and resets relations; summary log. Limits: no interior/aiming signal (distance/ring/hysteresis heuristic), game law AI reaction to addon NPCs unverified, 1 Hz wide scan cost on the 5 ms budget unverified. README section, menu page tooltips, INSTALL note.

- **Wanted alliance (core behaviour, always on, no setting, 0.5.13-dev, build-validated only, not verified in
  game)**: while the player has any wanted state (wanted stars > 0 incl. white/hollow/flashing, law wanted score
  > 0 or red heat > 0 solid/hollow) every gang (partner, non-law) war faction and its holdout side is
  `KEROSENE_REL_COMPANION` to the player and no gang order targets the player, in every role; Target and Join
  faction A are overridden for gangs. Law factions, truce police, wanted cops and animals keep their normal
  relation; gang-vs-gang fighting and truce rules are unchanged. `wanted_state_get` is now read every war (also
  with Wanted backup off; the backup logic itself stays gated). Starts and ends on the transition (5 s end delay,
  same as backup; a heat LOOKING read never starts it and holds an active alliance at most 8 s), replaces existing
  player orders at once (new target or hold order) and works when a war starts while already wanted. Relations are
  re-applied once a second and on a player ped change, and re-targeted right away on a role change.
- **Friendly-fire-to-player probe (needs World API 1.14 `ped_targets_player`, vendored header 7de845d)**:
  round-robin, at most 2 fighters per tick on the UI fiber; on a hit the side and player relation are re-applied and
  the fighter gets a normal target or a hold order (per-fighter 4 s cooldown, fighters in vehicles counted but not
  re-tasked). Logs rate-limited `hostile:` lines and summary/telemetry counts.
- Logs: `alliance:` on/off/start/ped-change lines, `player alliance: on N, off N; hostile to player: detected N
  (Watching, Join faction A, Target), corrected N, hold orders N` summary, telemetry `ally 0/1 hostile D/C`.
- Review carry-over: `launcherSavedRounds = -1` on both failed-job-post paths (AA arm post, buster arm post).

### Fixed

- **Manhunt peds idle in combat (0.5.13-dev, build-validated only, not verified in game)**: fighters and allies could
  hold `IN_COMBAT` while standing idle under Manhunt (`huntBestAt` was reset on every `IN_COMBAT` tick). A mode 1
  hunter who moves <= 3 m over a window with no fighting evidence is now flagged idle: close-in once per target
  (other floor: the target's real position via stairs, 20 s cap; same floor: never farther than now, 10 s cap), then
  another reachable target preferring a similar height. Tracked rounds falling while the tracked gun is in hand
  (`ped_ammo_get`) reset the 8 s window; other guns or no tracking give 12 s and weak health/movement evidence only.
  Limits: 4 actions per ped per hunt 12 s apart then a 50 s retry. The 10 s log line adds idle-in-combat flagged /
  detected / other-floor, close-ins, switches. Not verified in game; build-validated only. No host, ABI or header changes for this item (the 0.5.13-dev build as a whole needs host World API 1.19 for the old-gun removal).
- **Police helicopter waves that never arrived (0.5.13-dev, build-validated only, not verified in game)**: after
  the first police helicopter the next model was `policebuzzard`, which is not in Kerosene's model catalogue, so the host
  refused it (rc 2). The model rotation only advances when an aircraft spawns, so every later police aircraft wave
  of that war asked for it again and was lost. Police now always use `polmav`, which has spawned in logged wars. The
  catalogue's Police Buzzard is the plain `buzzard` plus a police preset the addon API cannot apply.
- **Police Patriot car model (0.5.13-dev, build-validated only, not verified in game)**: the tier 3+ police car table
  named `patriot`, which is not in Kerosene's vehicle list; the listed model is `patriot3` (Patriot 1992). No spawn
  attempt of the old name was found in the logs that were checked, so the failure was not observed.
- **No-safe wave cooldown and stale deploy mask (0.5.13-dev, build-validated only, not verified in game)**: a
  reinforcement wave that had already spawned peds and only had its last attempt answered `KEROSENE_NOT_FOUND` (no
  alternative anchor left) no longer cools its faction's anchor for 90 s; the trailing no-safe case now requires that
  the wave spawned nothing (`made == 0`) and otherwise ends with an info line. The per-faction
  `g_noSafeDeployMask` writes and clears in `startJob` are guarded by `!stale()`, so a job from a stopped, cancelled
  or restarted war cannot set or clear the new war's mask. (No crash fix is claimed.)

- **No safe spawn point from Kerosene `spawn_ped_placed` (0.5.13-dev, compiled only, not tested ingame; needs a
  future host that returns `KEROSENE_NOT_FOUND` for placement)**: `KEROSENE_NOT_FOUND` now returns from `spawnOne`
  without blacklisting the model and without trying other models. Initial deployment keeps trying a group's
  remaining peds and skips that faction (or the remaining animals) only after 6 consecutive no-safe answers,
  still trying other factions; if nothing could be deployed and no other failure occurred the war stops with "Ped
  War: no safe place to spawn peds here." Reinforcement waves stop after 3 consecutive no-safe answers, skip that
  faction's anchor for 90 s so other factions get waves, and log how many peds were not spawned; relocation
  respawns failing that way log how many reclaimed fighters were lost (they are not restored). Last standing waits
  until no deployment/wave/relocate reserve is in flight, and says when the other side could not be deployed.
  The ally encounter carries `KEROSENE_NOT_FOUND` through `AllySpawnResult`: if no ally has been spawned this
  encounter yet, it ends through `endAllyAssist` (relations restored, counters balanced) without the 30 s cooldown
  and shows "Ped War: no safe place to spawn allies here. Move outside or to open ground and try again."; if
  allies were already spawned they are kept (the normal ending still applies if they later die) and the shortfall
  is counted and logged once. Hosts that never return `KEROSENE_NOT_FOUND` take the same spawn paths as before;
  ally spawns still emit the Info breadcrumbs below and read `ped_info` before arming.
- **Ally spawn breadcrumbs (0.5.13-dev, compiled only)**: ally spawns only log `ally spawn: gen G idx I: ...` Info
  lines before the spawn call, after it (rc, actual position, height difference from the UI-side player snapshot),
  before/after arming (verdict, gun hash) and after adoption (`configured`), at most five per ally.
- **Combined build review fixes (0.5.13-dev, not verified in game)**: the ally police scan lists up to 192 nearby peds instead of 64, so civilians and fighters no longer crowd out police further away; auto-offer confirms 4 s after its first match instead of a full 10 s idle interval later; with Manhunt on, only police within 70 m decide which side allies spawn on; unarmed allies keep hunting; fighters told to hold when Manhunt is turned off hold at their current position.

- **Review follow-up (0.5.13-dev, build-validated only, not verified in-game)**: seated aircraft passengers get the normal non-finite give amounts (300/60) on every give path incl. rechecks while still uncapped and T2-capped (noWeaponFallback too); rappel still gives the ordinary capped, tracked ground loadout; a dead passenger is unmarked from the seat list and cleanupAircraft clears it. Launcher re-equip: the pending-flag check now precedes the total cap so the 8th re-equip can finish. An in-combat passenger on an unchanged target is re-ordered every 15 s (staggered per passenger, kAirCombatRefreshS). Search-circle placement: rotate/shorten search skips candidates within 8 m of any current law target, falling back to the farthest-from-centroid choice with a logged reason if none is clear; docs/tooltip/INSTALL now say the option "tries to" keep allies inside (the host does not strictly enforce max_radius) and point to the inside/outside counts in the log.

- **Ally assist: keep allies in the search circle (0.5.13-dev, build-validated only, not verified in-game; needs Kerosene ABI 1.18 header 495db2b, heat_area_get)**: new saved toggle on the Ally assist page, default OFF (off = behaviour identical to c1cc9f1, no heat calls, no new logs). On: each stage reads heat_area_get fresh and, only with KEROSENE_OK + player_inside + own 2D check, fits the spawn anchor inside the circle reserving 18 m (8 m jitter + 5 m ring + 5 m margin): kept (normal away point fits), rotated (ring at 16 m, farthest from law centroid), shortened (down to 6 m), else fell back to normal with a logged reason; Z stays the player's. One log line per stage (centre, radius, player distance, outcome/reason); after spawn actual positions counted inside/outside (no moving/despawning; spawning only); encounter summary adds circle inside/outside counts. Warm heat_area_get every ~2 s only while toggle on, Ally assist enabled and wanted/score/heat positive or an encounter active. Tooltip, README, INSTALL updated; circle reading is a host hypothesis, unverified in game.

- **Air combat review fixes (0.5.13-dev, build-validated only, not verified in-game)**: seated passengers uncapped (postAmmoResult untracks aircrew handles; rapel removes the marker before ground arming); circle restored to 50 m / 40 m (host maxHeight/minHeight 40 rule; docs no longer claim lower/closer or host-added altitude); passenger re-orders skip dead/gone and failed ped_info, re-order unchanged targets only when not in combat after the staggered 4 s, closer-by-12 m swap at most once per 4 s; T2 seat cap also on deferred rechecks/repairs and with Escalation off + Finite Ammo off (armOrQueue aircrew give path, armItemTier); summary counts living passengers of live aircraft only; launcher re-equips capped at 8 per fighter per war (never reset by confirmation; reaching it ends the role via failLauncherRole, one warning), README re-equip text corrected; no API can clear a seated passenger's old order (limit documented).

- **Aircraft seat combat via ped_vehicle_combat (0.5.13-dev, build-validated only, firing from the seat unverified in-game; needs Kerosene ABI 1.17 header 73ee304)**: header re-vendored (SHA-256 19C29C8B...). For each aircraft passenger (index 1+, never the pilot, so his flight task is untouched), after side/combat style, `ped_vehicle_combat(ctx, ped, 1)` is called behind `KEROSENE_API_HAS`; when the passenger rappels and becomes an ordinary fighter, `ped_vehicle_combat(ctx, pid, 0)` is called before his first ground order. Missing call or failure logs once per war; the war summary adds `aircraft seat combat: N passenger(s) with ped_vehicle_combat on at end, M call(s) failed (firing from the seat unverified in game)`. Car, boat and moving-war crews intentionally not covered (LeaveVehicles off could stop them dismounting; reported only).

- **Air combat, AA-gunner corrections, truce wave gate (0.5.13-dev, build-validated only, not verified in-game)**: (A) aircraft passengers keep one target each and are re-ordered only when the target is gone/no longer an enemy, a clearly closer enemy exists (12 m, 1 s min gap) or after ~4 s, staggered per passenger (ped_fight no longer restarts TASK_COMBAT_PED every tick); the circle stays at 50 m radius / 40 m altitude (a 32/26 trial was reverted: the host's air task uses maxHeight = int(altitude) with a fixed minHeight 40, so 26 gave min > max; no claim of flying lower or closer and the addon does not add altitude above the target); `airOrderPassenger` is the single place where ped_vehicle_combat/ped_drive_by slot in behind KEROSENE_API_HAS once the header exists; seated aircrew are armed via the existing arm queue with the tier capped at T2 (no launcher/MG/marksman); rate-limited per-aircraft combat log (target, distance, orders/failed, crew armed/in combat) and summary `aircraft attack orders N issued, M failed`. Aircrew are not in g_fighters: their arm results are not matched on the UI and When Empty/resupply never reaches them, so seated passengers are kept UNCAPPED (normal game ammo: postAmmoResult untracks any handle still in the seated list, covering give, deferred recheck and repair; on rappel the handle leaves the list before the ground arm queue item and becomes a normally capped, tracked Fighter). nearestEnemyPed targets enemy gangs, plan police, truce police and wanted cops (backup), skipping allies, allyAssist, player and bodyguards; ambient unadopted police are not Fighters and are not targeted. (B) a friendly AA gunner on foot who targets the player is no longer skipped as busy: he is cleared through clearFighterTasks with the same back-off and gets his aircraft order back next tick (or his role ends via the non-failure path when no valid aircraft), keeping vehicle/ammo/pending exclusions, launcher tracking and saved rounds. The repeated "queued re-equip 1/3" every ~12 s is the 10 s launcher-warning throttle hiding attempts 2/3 and 3/3 (three 4 s attempts then a failed-role cycle), not a reset; attempts are bounded as before. (C) aliveWithin (the wave gate only) no longer counts truceCop/wantedCop, so a Max alive of 8 with 8 truce police no longer starves waves; the total ped cap still counts them; no other aliveWithin user exists (relocate/cars/air/transports/recruits use caps/rooms unchanged); a 60 s no-death diagnostic line is logged during an active truce. Docs/tooltip updated.

- **Idle auto-offer scan cadence (0.5.13-dev, compiled only, not yet tested in game)**: the in-game log from the
  previous build showed the idle slow tick was still the single `peds_near(_wide)` snapshot inside the ally-assist
  offer scan (`offer=5.2 … scan=4.8` every ~12 s). The idle auto-offer trigger is now every 10 s
  (`kAllyOfferScanEvery = 10.0`) instead of 1 Hz, so while idle with auto-offer on at most one ~5 ms snapshot is
  taken per 10 s. The offer's 4 s hold (`kAllyOfferHoldS`) is now wall time since the first passing scan
  (`g_allyOfferOkAt`) instead of a count of scans, so the lower cadence does not stretch the hold; the active-encounter
  1 Hz rescan is unchanged, as are the offer heuristic thresholds and detection behaviour. The idle breakdown log
  line is unchanged.

- **Idle-tick cost outside a war (0.5.13-dev, compiled only, not yet tested in game)**: the non-war tick
  (`drainPending`, `drainCars`, `drainMoving`, `drainAircraft`, `drainTransports`, `allyAssistPass`) only makes
  native calls through ally assist, and its 1 Hz law scan (`allyScanLaw`) did the `peds_near(_wide)` call plus up to
  64 `ped_info` calls in one frame (and up to 6 `ped_targets_player` probes for the auto-offer), which put 5-10 ms on
  a single idle tick whenever the nearby list was long. The scan is now an incremental job (`AllyScan`):
  `allyScanBegin` does the one `peds_near(_wide)` call, `allyScanStep` examines at most 6 candidates (at most 6
  `ped_info` calls) per tick from `allyAssistPass`; the auto-offer pass is a three-stage job (1 Hz trigger, candidate
  stepping, then at most 1 `ped_targets_player` probe per tick up to 6 checked) and the active encounter's 1 Hz
  rescan builds into a scratch list that is swapped in when complete (the previous target list stays in use while a
  new one builds). The one-shot `allyScanLaw` remains only for the explicit ally call at encounter start. Intervals
  (scan refresh nominal 1 Hz plus the frames the scan spans), heuristic thresholds, hold timing (still counted per
  completed evaluation) and gameplay behaviour are unchanged; only which tick the native work lands on moved. New
  idle slow-tick log line `tick N ms (idle): drain= pending= cars= moving= air= transports= allyQueue= allyPoll=
  offer= ally= scan=` at most once per 10 s when a non-war tick took at least 5 ms (`scan=` is the part of `offer=`
  / `ally=` spent inside the scan steps; `allyPoll=` is the standalone 0.5 s fighter poll + corpse cleanup, bounded
  to the ally count).

- **Integration review fixes (0.5.13-dev, build-validated only, not verified in-game)**: standalone ally encounters now poll their fighters every 0.5 s and run corpse cleanup from allyAssistPass when no war is active (deaths noticed, positions refreshed, no double polling in a war). Ally-assist uses its own monotonic clock (g_allyNow, advanced every live outer tick) instead of g_elapsed, which startWar resets to 0; g_elapsed is no longer advanced outside a war. startWar always ends an active encounter first and stopWar ends it before its idle early return (in-flight-only case included). The auto-offer refreshes the player handle standalone at its 1 Hz cadence. An encounter ends when all stages are done, nothing is in flight and no ally is alive (note and warning when nothing could be spawned). startTruce skips ally fighters. Early spawn side (spawnOne) is allowed for an ally generation matching g_allyGen even with g_cancelSpawn set (war guard unchanged). Per-encounter reset of spawned/short/law-seen counters; active telemetry logs alive/spawned; ally blip uses the companion style/teal colour (index 2), not faction 5; spawnRoom subtracts g_allyInFlight so in-flight allies count against every room check (stage no longer double-subtracts). Docs: CHANGELOG preamble ABI 1.16, INSTALL trains sentence repaired, garbled "Target center" tooltip text removed, README updated.

- **Fixed-at-start free-camera zone centre (0.5.13-dev, build-validated only, not verified in-game; needs Kerosene ABI 1.16 header f06957f)**: at war start in Fixed at start mode with `freecam_pos` present, the creator/free camera X/Y is used as the zone centre when it answers OK, keeping the player Z (camera height is ignored so anchors, spawn centre and clampToZone stay at ground level), logged once as coming from the creator/free camera X/Y; NOT_FOUND (no free camera) silently keeps the player position, any other rc logs a warning once and falls back. Follow player mode, moving war and every other player read stay on `player_pos`; snapshot at start only. Header re-vendored from ker-wide145 f06957f (ABI 1.16).

- **Ally assist review fixes (0.5.13-dev, build-validated only, not verified in-game)**: H1 the ally pass now runs from the outer tick with its own clock when no war is active (offer, drain, staging, scan/retarget, end checks, timeout, cleanup work standalone; no double call in a war). M1 allies are excluded from every war fighter loop (faction alive/total/aliveWithin/totalHp, telemetry, centroids, enemy queries, chooseTarget/target resolution, vehicle targets, catch-up/relocate, push/pursuit, escalation upgrades, AA picker, wanted backup/buster loops, recruit/truce release paths, war deaths); gang fighters never target them and they get no war orders. M2 each spawn stage uses `spawnRoom(cap)` minus in-flight ally peds, clamps to the room, skips empty stages and counts the shortfall. M3 generation-stamped spawn results: stale or post-shutdown results are despawned on the worker or on drain; queued results are despawned at shutdown. Lows: spawn context copies model names, ally side kept at shutdown (no side-remove API, relations reset), allies never get When Empty/resupply (they hold their war round count when Finite Ammo is on); README updated.

- **Hostile-to-player review round (0.5.13-dev, build-validated only, not verified in-game)**: (1) an ammo-empty melee order on the player sets orderedPlayer, so retargetAll releases him (clear + new order) when the player stops being valid, with melee state/weapon untouched and run-backs, AA gunners and in-vehicle peds unaffected; (2) orders that follow a clear go out only on a later tick (pendingReissueAt stamped at the clear; a 1 s clock stall issues anyway so it cannot stick); (3) retargetAll, stalemate push and pursuit skip pendingReissue fighters (one order per fighter); (4) unsafe-moment (BAD_ARG) retries roll back detection/recurrence counts so they are not counted as new detections; (5) a failed ped_targets_player read (rc != OK) is unknown: neither a clean probe nor a back-off reset; (6) while a non-alliance retaliation window is open on a non-busy on-foot fighter, retargetAll/push/pursuit skip him so he can fight back, and he is ordered normally when it ends (never ped_fight on the player); (7) Role tooltip says gangs are expected to be shootable. **Moving war is effectively newly active**: its player detection needs g_havePlayer, which was always false before player_ped (ABI 1.15), so this is the first build where it can run; the path was re-read with a real player handle (handle cleared each tick on death, stale handles fall to the not-in-vehicle branch, existing room/cap/truce checks apply; moving crews roll no truce holdout and use their faction side, player relations apply by side). Not verified in-game.

- **Retaliation edge cases and host a96eb34 header (0.5.13-dev, build-validated only, not verified in-game)**: ped_forget_player OK now resets Fighter.hurtByPlayerLast to 0 inside clearFighterTasks, so a hit recorded as 1 while busy or during the wanted alliance cannot hide a fresh hit after the record is cleared. The retaliation window is held only when the wanted alliance is inactive and the fighter is not busy: a window open when the alliance starts stops holding, and a busy fighter with an open window still goes through the busy branch (side/relation re-applied, no task change). Host ped_forget_player BAD_ARG text corrected: vehicle, getting in/out, climbing, vaulting, downed, ragdolling or in the air; no height rule. Header re-vendored from ker-wide145 a96eb34 (comment-only).

- **ped_forget_player for hostile corrections (0.5.13-dev, build-validated only, not verified in-game; needs Kerosene ABI 1.15 header c01e22e)**: one clear wrapper (clearFighterTasks) uses ped_forget_player (immediate clear, forget the player as target, clear the damage record) for hostile corrections and orderedPlayer releases while the player is alive; BAD_ARG (unsafe moment) is not replaced by a plain clear and retries 1 s apart up to 5 times without counting a correction or raising the back-off step, then falls back to ped_clear_tasks and the normal back-off; ERROR or a missing call falls back to ped_clear_tasks; the player lost/dead path uses ped_clear_tasks only. New order still goes out next tick. One retaliation window per fighter per war relies on retaliationUntil, so the flag reset by the call cannot reopen it, and hurt-by-player is still counted once per fighter. Never used on police, animals, busy fighters or during the retaliation window; does not touch weapons or the ammo tracker. Logged once per war in the API line; summary adds forget ok N, refused (unsafe) N, failed N. Crosshair effect intended, untested. Header re-vendored from ker-wide145 c01e22e.

- **Hostile probe back-off, counts and labels (0.5.13-dev, build-validated only, not verified in-game)**: the per-fighter back-off (4/8/16/30 s) and the 4 s cooldown for busy and retaliation-window detections are checked before probing, so a returning fighter cannot be reset to the 4 s step by a clean probe and detection counts no longer inflate; only a clean probe after the back-off expires resets the step (counted as held after correction). Hurt-by-player is counted once per fighter. The retaliation window rests on its own timer (retaliationUntil), so a host that clears the player's damage record cannot reopen or extend it. Summary label restored to correction did not hold N plus held after correction N. Partner gangs are probed and corrected in every role during the wanted alliance (wantsPlayer false). Shorter Role tooltip.

-- **Player found, shootable gangs, stronger hostile-to-player correction (0.5.13-dev, build-validated only, not verified in-game; needs Kerosene ABI 1.15 for the new calls, falls back and logs missing calls once per war)**: findPlayer uses player_ped, so the player handle is real for the first time (Watching still never targets the player; Target and Join faction A really order fighters at the player; a dead/respawning player is noticed each tick and clears ordered-player fighters for a new order, a respawn re-applies relations and re-orders them). Every relation write uses player_side_relation_ex (friendly sides RESPECT/COMPANION with the player's side NEUTRAL, HATE both ways for hostile, reset NEUTRAL both ways), expected but not proven to clear the blocked crosshair. The hostile-to-player probe now clears tasks (ped_clear_tasks) for non-busy on-foot friendly fighters and issues the new order next tick, backs off 4/8/16/30 s per fighter (reset by a clean probe), and has one 15 s non-interference window per fighter when ped_hurt_by_player goes 0 -> 1 (Recommended default, isolated in retaliationWindowHolds/g_retaliationEnabled, off during the wanted alliance and for busy fighters). Logs carry the real distance and hurt-by-player yes/no/unknown; summary adds held after correction and a hostile follow-up line (hurt by player, retaliation windows/holds, clears ok/failed, re-orders). ped_combat_style NeverLoseTarget/AlwaysFight is unchanged (no style change proven safe). Header re-vendored from ker-wide145 9a901b8 (ABI 1.15).

 **Wanted alliance follow-up 2 (0.5.13-dev, build-validated only, not verified in-game)**: a spawned wave/relocate fighter gets his army side (or truce holdout side, rolled on the worker from a side snapshot taken when the job was posted) right after spawn, so he never waits in the game's default group until the next UI tick. stopTruce re-applies player relations only while a war is active (g_warActive is already false at that point in stopWar, after resetPlayerRelations). The buster roll no longer checks wantedAssistFaction at creation; the arm and order loops still do. The hostile-to-player probe re-applies side and player relation for busy fighters (vehicle, AA gunner, ammo walk-back, pending arm/resupply) without a task change, with a separate log throttle. Header re-vendored from ker-wide145 bff2892 (comments only, same 1.14 ABI).

- **Wanted alliance review follow-up (0.5.13-dev, build-validated only, not verified in-game)**: wanted police backup with the alliance active now uses every partner gang against wanted cops in all roles (Target and Join faction A included) while Wanted backup is on, with the existing limits; Target/Join A eligibility closes with the alliance. The hostile-to-player probe never touches police (law factions, truce police, wanted cops) or animals, never re-tasks a fighter in a vehicle, an AA gunner, a fighter running back empty or one with a pending arm/resupply (it still counts and logs them), and always arms the per-fighter cooldown. The probe log now carries wanted text, side against expected side, age, spawn kind, alliance and truce flags and a repeat-detection marker; the summary adds `not corrected` and `correction did not hold` counts. The 8 s LOOKING hold for backup and alliance starts only on a real trigger. Player relations are re-applied on every truce change and hold orders use the current ped position. The Wanted backup tooltip and docs state the alliance override. Failed AA and buster arming posts clear `launcherSavedRounds`.

- **Launcher role follow-up (0.5.13-dev, build-validated only, not verified in-game)**:
  - A failed launcher role now turns the buster role off first (`failLauncherRole`): the fighter is no longer a
    buster, is out of the buster arm queue, and is not re-rolled or re-armed as a buster in the same war. Applied
    to every failure path: 3 failed re-equips, an arm that did not land/track, and 3 failed launcher resupplies.
    Non-failure buster ends (crew drop, holdout leaving) keep the buster role.
  - `busterArmJob` reports the launcher role under finite ammo only when tracking succeeded (by hash, or by
    weapon 0 with the launcher hash verified back); otherwise the Heavy fallback runs and tracks the fallback gun
    in hand, so no buster is left untracked/infinite. `aaArmJob`'s Heavy fallback also tracks the gun in hand.
  - `Fighter.launcherFails` counts failed launcher roles (arm failed, exhausted re-equips, 3 failed resupply
    tracking); at 2 the fighter is never picked as an AA gunner again that war. Not incremented for a crew drop,
    melee strip or holdout leaving, and not reset on success.
  - The tracked rounds of the gun held before a launcher role (`launcherSavedRounds`, read by the old `gunHash`)
    are restored exactly when the role ends (busters included); a saved 0 is tracked at 0 rounds and left to
    When Empty. Without a saved value the remaining launcher rounds, else the launcher budget, are carried.
    Cleared when a different gun is accepted or a normal resupply happens. `giveWeaponsFor` now keeps an explicit
    0-round carry, and the `ARM_RESTORE` worker no longer drops the carry when escalation is off.
  - AA crew grace (10 s) now applies only when the aircraft is gone or has no valid pilot. An aircraft that still
    exists but stopped being hostile (truce, alliance) releases the crew at once without counting a failure, and
    the ex-gunners are re-tasked immediately so their old `ped_fight` on that pilot is replaced; crews form again
    once the truce ends.
  - Tooltip: explosive/launcher rounds are a twelfth of the fighter budget (at least 3), not a quarter.
- **Launcher targeting review fixes (0.5.13-dev, build-validated only, not verified in-game)**: a launcher role is
  now bounded and reversible. Re-equips are capped at 3 per role assignment (reset only by a confirmed in-hand
  read), each `ARM_LAUNCHER_EQUIP` result is sequence-stamped so only provably stale items are ignored; a real
  different weapon hash is accepted as `gunHash` and ends the role. "Launcher in hand" requires the tracker to hold
  the launcher hash AND the weapon-0 read to answer OK (a tracked rifle no longer passes). AA gunners are not picked
  while their When Empty state is active or pending (melee bat, resupply in flight) or during a 15 s cooldown after a
  role ended/failed. When an AA role ends on a living fighter the paced arm queue restores the current-tier loadout
  (`ARM_RESTORE`) carrying `min(budget, remaining launcher rounds)` over (never a fresh full budget; dry launchers
  stay with When Empty; a buster who still holds the buster launcher keeps that role). An aircraft that is briefly
  lost holds its crew for a 10 s grace before release. Pilot (aircraft) and driver (addon car) targets must belong to
  that run's own `crew[]`, so the player or a bodyguard in a captured vehicle is never targeted. `aaArmJob` reports
  success only when the explicit-hash tracking succeeded with finite ammo on; a failed `post_job` releases the new
  gunners. Launcher resupply: a by-hash tracking failure after the untrack retries once on the weapon in hand, then
  counts failed; 3 failed resupplies end the role and clear the empty state (no infinite untracked walk-back). The
  vehicle pass is skipped while a fighter's role targets the player (Target, Join A); `catchUpPass` skips AA gunners
  and empty runners only (not every launcher holder); `prewarmNearSnapshot` skips the truce-area disc when
  `peds_near_wide` is available; recruits get the same 15 s post-truce reclaim grace as relocation. New war-summary
  lines: launcher role ends and arm fails, and `ammo: resupply outcomes: queued Q, succeeded S, failed F, died
  before refill D`. Docs and tooltips corrected: a launcher fighter with no vehicle target keeps normal orders and
  launchers may still be fired at people on foot (no holster/switch API); only the buster job and the AA crew create
  launcher roles (a T4 random explosive roll does not).

- **Police truce outside the warzone (0.5.13-dev, build-validated only, not verified in-game)** - `Truce area`
  setting (Warzone only / 100 / 200 / 300 m, default 200 m, snapshotted at war start; effective radius
  `max(live warzone radius, setting)`) with keep/release hysteresis (adopt inside the area, release only beyond
  area + 50 m for 3 consecutive 1 Hz passes; a cop missing from the scan is judged by its `ped_info` position;
  handle gone / `ped_info` fail counts as a miss with `left the truce area (handle gone | position unknown)`).
  Detection and adoption use `peds_near_wide` (vendored header, World API fork ABI 1.13, Kerosene commit
  `cc6c03d`; the host walk is cached and stepped per frame, the truce pass reads `ped_info` at most 128 times at
  1 Hz and the scan is kept separate from the shared nearby snapshot) when `KEROSENE_API_HAS` finds it, else
  fall back to `peds_near` and log once per war that the truce area is limited. Live truce police capped at
  `max(need, 8)`, never above half the ped cap, nearest to the zone first; cops beyond stay ambient. After a
  truce ends the wider reclaim line is kept 15 s; during a truce `releaseRecruitsBeyond` uses at least truce
  area + 50 m. Precaution: during a truce a partner fighter on foot with no target gets one own-position
  `ped_go_to` per truce (not proven to be the cause of gang deaths during truces). Tradeoff: with need 1, a
  wide area means truces start more often and last longer; detection is best effort. Holdout and relation rules
  unchanged.

### Changed

- Compatibility re-vendor for Kerosene v0.14.5-alpha (upstream `b7c8893`; fork `feature/world-api-0.14.5` @ `4f592a6`): the vendored `kerosene_addon.h` is byte-identical to the 0.14.2-alpha rebase above (same SHA256, ABI 1.12, minor 12), so there is no code change - Ped War is compatible with Kerosene v0.14.5-alpha / fork World API 1.12 (stock 0.14.5-alpha ABI stays 1.3, loader unchanged, `abi_minor = 1` and `KEROSENE_API_HAS` gating untouched); only `include/VENDORED.md` provenance was re-pinned.

- Merged 0.5.13-dev: combines the two 0.5.12-dev feature lines (both kept in full below) on one branch, built
  against the merged Kerosene World API 1.12 core (`feature/world-api-merged-0142` @ `c13820a`, World API 1.12,
  minor 12: 1.9 world-ped cap + 1.10 model-catalog body copy + 1.11 `wanted_state_get` + 1.12
  `spawn_*_crew_model`). From the wanted-all line: wanted/heat state gating (`wanted_state_get`, gated to wars
  with Wanted backup armed), gendered crew-model fallback (retry once with the category call, per-faction
  crew-model-failed flag), snapshot gender (`g_plans[slot].gender`), no-weapon melee fallback and arm
  verification. From the performance line: staggered fighter polling (`pollFighters`, 4-slice round robin for
  idle/far fighters, priority for in-combat/pursuing/adopted/animals/recently-damaged/near-player opponents),
  the shared per-tick `peds_near` snapshot (`trucePass`, `adoptWantedPolice`, `recruitPass`, `findPlayer`; one
  native scan per pass group, prewarmed at the widest due disc) and the transport-places rescan throttle (10 s,
  only while a place-using transport kind is enabled). The two sides touch the same functions (`tickWar`,
  `adoptWantedPolice`, `recruitPass`, `startWar`/`stopWar`); the merge keeps both: the wanted snapshot
  (`refreshWantedState`) is taken once per tick before `g_elapsed += dt`, the nearby cycle is reset and
  prewarmed at the top of `tickWar` (before the wanted snapshot), and the wanted-backup prewarm is only a
  pre-scan - adoption still runs through `wantedPass` with its trigger/look-hold gating and `adoptWantedPolice`
  still filters the shared snapshot (now with the wanted-state trigger) by radius. Vendored header re-pinned to
  the merged core commit; no ABI change since 1.12. Version bumped 0.5.12-dev -> 0.5.13-dev (addon_info and the
  init log line). Validation is static/build only (build `/W4` clean, 3 exports, offset probe vs 1.10 header
  identical for all prior fields, new fields appended), not verified in-game.

### Fixed

- 0.5.13-dev toggle-combination pass ("most, if not all combinations of toggles can work with each other"):
  - **Escalation off + Finite Ammo (H1)**: arming no longer stops at the Heavy collection (`ped_arm_set`), which
    in this game build can leave nothing in hand and made the verify/fallback walk the fighter down to a T0 give
    loadout or the bat. With `ped_give_weapon` present the worker now gives the Heavy-equivalent loadout directly
    with `giveWeaponsFor(..., tier 3)` (T0 sidearm + T3 primary, never the T4 explosive), applies the finite cap
    to the primary and starts tracking; the spawn path, arm queue, resupply and T0 recheck all use it. Only
    when every give fails does it fall back to `ped_arm_set(2)` and the existing verify/bat path. Without
    `ped_give_weapon` the old path stays. Tooltip/docs updated.
  - **Aircraft needs Max tier 3+ (M1)**: `g_warEscMaxTier` is snapshotted at war start (gates are no longer
    updateEscalation's only cap); `updateAirWaves` returns before its timer when the snapshot is below 3 (no
    more `air wave skipped: escalation tier below 3` every interval), `updateAntiAir` clears its roles and
    returns, and the war-start log says `aircraft skipped: needs Escalation max tier 3+ (...)` once. The
    Aircraft / Anti-air / Max tier tooltips and README say so.
  - **Ped-slot reservation for the Police truce (M2)**: while a war is armed for the truce, every owned-ped room
    check (foot waves, recruits, car/air/transport waves, moving-war skirmishes, wanted cops, relocate pass)
    subtracts `truceReserveSlots(cap)` = `min(need - trucePoliceAlive(), cap / 2)` slots, so `ped_adopt` for
    truce police does not hit the world-ped cap right after a spawn filled it. Adopted truce police shrink the
    reservation; it is zero once the active truce holds at least `need` live truce police, and clamped to half
    the cap so small wars cannot deadlock. `slotUsageText` shows `reserved for truce`; the war-start log says
    `police truce on (need N, holdouts P%, reserving up to K ped slots for truce police)`.
  - **Wanted backup in any formation with a partner (M3)**: eligibility now needs at least one partner faction
    (non-law gang/local plan, the Police truce rule) instead of gang-vs-gang (no law plan, two gangs). In Gangs
    vs Police the gang partners assist against wanted cops while the law war faction stays outside the backup.
    Role rules unchanged (Watching all partners, Join faction A faction A only, Target none). In Target (no
    partner can be assisted) no wanted cops are adopted and no window opens: one
    `backup: no partner can assist in this role (Target); wanted cops not adopted` line per war. While a backup
    window is active, `recruitPass` leaves ambient law peds for the wanted cops (`recruit scan: N law peds left
    for wanted backup` once per war); otherwise law recruitment is unchanged.
  - **Keep wanted down tooltip (M4)**: says it is paused while Wanted backup is armed for the war and resumes
    next war / when backup is not armed (behaviour unchanged).
  - **Police truce wording for Gangs vs Police (M5, docs only)**: the menu tooltip and README state that a law
    war faction counts as police - partner gangs hold fire against each other, not against police (they keep
    fighting the law war faction and the adopted truce police). Relation matrix unchanged.
  - **Escalation upgrade + Finite Ammo (L2)**: the tier-rise upgrade skips fighters walking back to their
    anchor (`ammoWalkingBack`) and marks its arm items `keepRounds`; the worker leaves a finite fighter whose
    in-hand gun is still tracked by `ped_ammo_get` alone (no re-give, remaining rounds kept - no free refill).
    Untracked/unknown finite fighters and non-finite fighters keep the previous re-arm behaviour.
  - **Double log prefix (L3)**: the trains-disabled warning no longer embeds its own `pedwar: ` prefix.
  - **Crew gender comment/tooltip (L4)**: Factions gender help no longer says category crews are never
    gender-controlled; it reflects 0.5.12+ (crew-model spawns for Female-only/Male-only factions, category
    fallback otherwise).
- 0.5.13-dev live-feedback pass (build-validated only, not verified in-game):
  - **Empty-hand repairs keep the tier (A)**: the no-weapon fallback always gave the T0 give loadout, so an
    Escalation war whose armed fighters read as empty-handed (holstered / not yet in hand) was walked down to
    T0 guns. Every repair route (arm, recheck, resupply, arm-set recheck) now gives the war's current escalation
    tier, or the Heavy-equivalent T3 loadout when Escalation is off with Finite Ammo and `ped_give_weapon`; the
    bat stays the last resort and the log names the loadout given. The gun hash given to each finite-ammo
    fighter is remembered (see the review repair below for how a tracked hash with nothing in hand is handled).
    (Kerosene's `ped_ammo_set/get` accept weapon 0 only for the gun in hand; an explicit hash is tracked even
    while holstered.)
  - **Ped-slot reserve for wanted cops (B)**: while Wanted backup is armed and a partner can assist in the
    current role, `reserveSplit` keeps `min(2 - wantedCopsAlive(), cap / 2 - truce part)` slots free on top of
    the truce reserve (together never more than half the cap); applied at every spawn room check and in
    `slotUsageText` (`reserved for wanted cops`) and the war-start `ped reserves:` line. The wanted-cop pass
    ignores its own part. Recruit scans now check the shared room formula per adoption and log `budget-full N`
    in the recruit scan line.
  - **Boat fallback (C)**: a boat pick that finds no water or no shore near the zone is remembered for that
    zone (cleared when the zone moves materially or a new war starts), boats are skipped by `pickTransport`
    there, and the wave tries one other enabled, eligible transport for the same faction (car only with Car
    waves on, drops/plane under their tier gates, within ped room and the 12-vehicle cap), or logs one line.
  - **Upgrade re-arm pacing (D, precaution)**: tier-rise re-arms are queued once per fighter (later rises
    coalesce), sent in batches of 3 with a 0.5 s gap, dropped for dead/gone fighters, and always behind new
    spawns, resupply and empty-hand repairs in the arm queue. A precaution against many weapon handouts at
    once after a large tier jump - not a fix for any confirmed crash. New spawns, resupply and repairs keep
    their existing priority path.
  - **Review repair (build-validated only, not verified in-game)**:
    - Tracked hash with nothing in hand is "unconfirmed", not armed: `ped_ammo_get(ped, hash)` only reads
      Kerosene's ammo tracker. After a short recheck the worker re-equips that same gun with
      `ped_give_weapon(hash, ammo 0, equip 1)` (Kerosene gives one round for 0 and leaves the tracked count
      alone), bounded; if it still is not in hand the normal current-tier repair runs carrying the remaining
      rounds over (`giveWeaponsFor` carry-rounds cap) instead of a fresh budget. A tracked count of 0 still
      reaches When Empty.
    - In-flight foot-wave, relocate and deploy peds are counted in one shared room formula (`spawnRoom`,
      wave reserve with an epoch guard released exactly once on commit/stop/fail/cancel/stale epoch); recruit
      and wanted-cop room checks use it too. The earlier 49/48 attribution to recruits was wrong: the live log
      shows recruits were 0 all war and a wanted cop was adopted while a 2-ped foot wave was still spawning.
    - With Finite Ammo on, a tier rise keeps tracked fighters on their old gun (holstered or not); they are
      reported as `kept old gun K` in the war summary and not counted as upgraded (upgrades are counted from
      worker results only). Tooltip and README say so.
    - Arm/upgrade pending state and stale in-flight results are cleared/ignored at war stop and shutdown;
      `gunHash` is cleared or updated on melee/bat success, on a give reporting no hash, and follows the
      buster launcher (one tracked gun per ped). A truce needing more than half the ped cap is turned off for
      the war with one log line and holds no slots.
    - **Second review pass (build-validated only, not verified in-game)**: arm steps that carry a tracked gun
      hash read the hash first and never re-set an existing tracker entry to the full budget (a holstered-then-
      drawn gun is not refilled); a read-only armed verdict no longer wipes `gunHash` (only a give loadout
      replaces it). A re-equip counts as armed only once weapon 0 reads in hand (the give answers OK on a
      failed equip) and hands back one real round outside the tracker.
      Escalation-off arm steps with a tracked hash run the same unconfirmed re-equip/carry-over path before the
      Heavy-equivalent give. Each arm item is checked against its own war epoch and results/deferred rechecks
      are stamped with it; upgrade kept/re-armed counts are reported only by final verdicts (including deferred
      rechecks); the buster Heavy fallback reports its new gun hash; the per-adoption recruit room check no
      longer subtracts the cleanup count twice.
    - **Final review pass (build-validated only, not verified in-game)**: a dry tracked gun (tracked count 0,
      nothing in hand) again reaches When Empty in every mode - the unconfirmed repair path is now resolved
      before the not-OK branch in the empty pass. Automatic no-weapon repairs are budgeted per fighter on the
      UI side (`maybeQueueRepair`): exponential back-off between episodes (10 s, 20 s, 40 s, capped) and a hard
      cap of three episodes, after which no more guns are given (one bat attempt at most, logged once); the
      budget resets only when the periodic read confirms weapon 0 in hand with rounds. The earlier
      `reequipTries`/`WPN_RE_EQUIP` deferral state is removed (one re-equip attempt per repair episode, no
      worker-side retry loop). A weapon-0 UNSUPPORTED read still counts as armed; a rate-limited diagnostic
      line now records it when the ped lacks the armed flag. Upgrade recheck finding the old gun in hand counts
      as kept; deferred rechecks with no war epoch are dropped instead of being stamped with the next war;
      re-equip log text corrected (one real round is handed back).
- **Police truce area (0.5.13-dev, build-validated only, not verified in-game):** the truce is no longer limited
  to the warzone radius. New saved row **Truce area** (Warzone only / 100 m / 200 m / 300 m, default 200 m,
  snapshotted at startWar) widens the area used to count, adopt and keep truce police to `max(live warzone
  radius, Truce area)`. Keep/release hysteresis: a truce cop is released only beyond the truce area + 50 m for 3
  consecutive 1 Hz passes, with the distance in the release reason; a cop missing from the 128-ped scan is judged
  by its `ped_info` position (being crowded out no longer counts as leaving; a handle that is gone or whose
  `ped_info` fails counts as a miss and is released as position unknown). `catchUpPass` and `relocatePass` follow
  the truce area while a truce is active so fighters sent at truce police outside the warzone are not pulled
  back or reclaimed mid-fight (engage range and pursuit caps unchanged). The truce-start line, the 10 s
  diagnostic and the war-start `police truce on` line show truce area and warzone radius; ambient counts cover
  the truce area. RecruitPass still leaves ambient law peds for the truce. Tradeoff: with Police needed at 1 a
  wide area means truces start more often and last longer.
- **Launcher targeting, launcher ammo and empty-gun sprint (0.5.13-dev, build-validated only, not verified in-game):**
  - **Anti-air crews:** `updateAntiAir` keeps valid living gunners in their slots and only fills empty slots
    (nearest eligible non-gunner); a re-picked gunner is never re-armed (`aaArmJob` keeps a launcher that is already
    tracked and only adds an arm job for newly added gunners, bounded by the existing wanted count). Hostile aircraft
    are chosen with the truce/holdout-aware `areEnemiesEx`, so a truce that starts mid-engagement stops partner gangs
    from shooting each other's aircraft and the crew drops the aircraft; truce police targets stay valid. The fight
    order is refreshed every 3 s onto the live pilot's ped handle only (the old `air->veh` fallback always answered
    `KEROSENE_BAD_HANDLE`, because `ped_fight` takes a taskable ped), and only while the tracked launcher is the
    weapon in hand: `ped_ammo_get(ped, 0) == OK` proves that with finite tracking; when it does not, the gunner is
    not ordered to fight and a worker re-equip (`ARM_LAUNCHER_EQUIP`, `ped_give_weapon(hash, 0, 1)` only, no
    `ped_ammo_set`) puts the tracked launcher back in hand. Dry gunners are left to When Empty (Melee ends the
    launcher role and the crew refills the slot; Retreat/Resupply keep it and the run back is a sprint).
  - **Anti-vehicle:** a fighter whose buster launcher give landed (`Fighter.launcherHash`, reported back from the
    buster arm job; the buster roll alone is not enough, and no extra fighters are armed) first tries the nearest
    hostile occupied vehicle within 70 m: Fighters riding in a vehicle (wanted cops, truce cops, moving crews), addon
    cars carrying a crew, and aircraft at or below 45 m. The target handed to `ped_fight` is the ped inside
    (driver/occupant) because the World API has no vehicle-target combat task. With no vehicle target the normal
    foot targeting runs (never idle) and, in backup order passes, `backupOrderPass` now skips confirmed launcher
    fighters (they are ordered by the vehicle pass) and dry ones. Rockets hitting the vehicle is up to the game.
  - **Launcher ammo:** the AA launcher is tracked by its explicit hash (`ped_ammo_set(ped, launcherHash, ...)`
    instead of weapon 0, which was skipped whenever the give had not put the launcher in hand) and the hash is
    reported back to `Fighter.gunHash` / `launcherHash`; busters do the same. Neither re-sets a launcher that is
    already tracked (no refill from re-assignment or re-arming). A dry launcher fighter is no longer excluded from
    When Empty (`ammoFighterEligible` no longer skips `aaRole`); Resupply at the anchor queues a launcher resupply
    for a fighter whose launcher role is still confirmed (`ARM_RESUPPLY` with `launcherHash`: re-give that launcher,
    untrack, then track it by hash with a fresh budget - the existing Resupply path, needed in Melee mode because a
    spent and stripped same-hash set is not refilled). A stale loadout result no longer overwrites the launcher
    `gunHash`.
  - **Sprint:** the When Empty run back to the anchor (Resupply and Retreat, including dry AA gunners) uses
    `ped_go_to` at `kAmmoRunSpeed = 4.0f` m/s (same value as catch-up; the host passes the speed straight to
    `TASK_GO_TO_COORD_ANY_MEANS`, so whether the game actually sprints is an in-game check) instead of 1.0. The
    order is only re-issued when there is none (or the last one failed), the anchor moved 3 m, the fighter made no
    progress for 3 s (stuck fallback), or after 6 s (refresh). `updateAntiAir`, `backupOrderPass` and
    `catchUpPass` skip dry fighters (and launcher fighters for the last two) so nothing re-tasks them mid-run. The
    10 s resupply hold runs from when the gun was first found empty (not from arrival); the clock restarts when a
    resupply result comes back. No hold timing changed.
  - **Logs:** the `ped_ammo_set` rc 3 line now says `skipped rc 3 (KEROSENE_BAD_HANDLE: ped is gone or not owned)`
    instead of `failed rc 3; fighter stays infinite`; other failures keep the old text. New rate-limited `launcher:`
    lines (assignment, armed/confirmed hash, not in hand, re-equip confirmed, resupply returned/failed, target
    kind air/vehicle) and a war summary line `launchers: assignments N, confirmed N, aircraft orders N, vehicle
    orders N, foot orders N, re-equip orders N, launcher resupplies N, dry skipped N`. The `aa: faction N assigns`
    line is now rate-limited with the other launcher lines.

## [Unreleased] - 0.5.12-dev (wanted-all line)

### Added

- Wanted backup for every wanted/heat star state (0.5.12-dev, user report: backup should also work with the
  solid red, hollow red and hollow white stars). One `wanted_state_get()` call per tick while this war has Wanted
  backup armed (World API 1.11; UI fiber, cached in a per-tick snapshot used by the backup pass, the
  keep-wanted-down check and telemetry; a war without Wanted backup armed never calls `wanted_state_get()` and
  reads only `wanted_get()`, so Kerosene's heat watch is not started)
  replaces `wanted_get()` as the trigger: the backup holds while `wanted > 0` (hollow white stars included),
  `score > 0` (law wanted score: crime reported, police on the way) or `heat > 0` (solid and hollow red heat
  stars), and adoption runs while that trigger is true instead of only while `wanted > 0`. While the records
  are still being looked for (`heat == -1`, looking flag) an already open window is held for at most 8 s and
  the normal 5 s end delay runs once the look resolves without heat; a lookup alone never opens a window. Hosts
  without `wanted_state_get` fall back to `wanted_get() > 0` exactly as before. The war-start line adds the
  state source, `backup: wanted state (...)` / `backup: over ... (wanted/heat state cleared ...)` include the
  wanted/score/heat values, and the 5 s telemetry backup part becomes
  `backup A wanted W score S heat H cops C busters B` (`score` and `heat` print `n/a` when the war has no Wanted
  backup armed, when `wanted_state_get` is missing or failed, and `heat` also when unsupported; `look` while
  looking). Keep wanted down stays suppressed while the backup is armed; the 5 s end delay, the
  6-cop cap, the role rules, partner orders and vehicle busters are unchanged.
- Gendered vehicle, aircraft and boat crews (0.5.12-dev, user report: vehicle reinforcements did not match the
  faction gender setting). The car wave, moving-war car pairs, aircraft wave, boat transport, parachute drop
  and plane landing spawns now go through World API 1.12 `spawn_vehicle_crew_model` / `spawn_air_crew_model` /
  `spawn_boat_crew_model` when the owning faction's Faction gender setting is Female only or Male only: the
  crew model (driver and passengers together) is picked from that faction's already gender-filtered plan pool
  and rotated per spawn, using the gender snapshotted for the war (`g_plans[slot].gender`, set at war start; a
  mid-war Faction gender change takes effect next war) and the same sex test `filterModels` uses, and the
  standalone police side uses the war's law plan snapshot pool. Mixed settings keep the category call; a Female
  only / Male only faction whose pool has no usable crew model logs a rate-limited `crew: ...` warning and keeps
  the category call; older Kerosene (no `spawn_*_crew_model`) keeps the category call everywhere. If an explicit
  crew-model spawn fails with `BAD_ARG` or `ERROR` and produced no vehicle (for example the crew model did not
  load in time), that spawn is retried once with the category call; when the category call then succeeds the
  faction is marked crew-model-failed for the rest of the war (reset in startWar/addonInit) and later spawns go
  straight to the category call, with a rate-limited `crew: faction F crew model could not be used (rc N); using
  the category model` warning. `KEROSENE_LIMIT`, a negative crew count with a vehicle present and other codes are
  never retried. This fallback path is build-validated only.
- Vendored header re-pinned to `atatotata/Kerosene` `feat/wanted-state` @ `2a71bbc` (World API ABI 1.12,
  minor 12: `wanted_state_get` plus the three `spawn_*_crew_model` calls, superset of the previous 1.9 header).
  Version bumped 0.5.11-dev -> 0.5.12-dev. Validation is static/build only (build `/W4` clean, 3 exports), not
  verified in-game.

### Fixed

- No-weapon fallback review fixes (0.5.11-dev fix carried in 0.5.12-dev):
  - Finite ammo was bypassed while an empty episode was running: the `ped_ammo_get` `BAD_ARG` re-check in the
    empty pass queued an arm check for any finite fighter not on the bat, including one Kerosene had stripped
    mid-episode or one with a melee bat give pending, which could hand out fresh T0 guns and undo When Empty
    Melee/Retreat/Resupply. The check now only runs for a fighter that has not reached the empty state yet
    (`ammoEmptyAction == -1`, no melee bat pending or given, not on the bat), once per episode and then every
    10 s while it is still marked unarmed (the re-check skips the deferral and is not counted again).
  - The bat-only / unarmed flags were sticky: `meleeFallback` was set by the melee bat give and never cleared,
    so a fighter stayed pinned to the Assault (CHASE) style, was skipped by the combat-style refresh and was
    counted as no-gun in telemetry forever. Flags are now cleared when `ped_ammo_get` reads rounds again, when
    a resupply result arrives, or when any arm step reports a real gun (`WPN_ARMED`); the style is refreshed
    again and telemetry shows the current state. The melee bat give (`ARM_MELEE`) only sets the bat-only flag
    (and the Assault pin) when the fighter actually holds the bat.
  - `KEROSENE_PEDFLAG_ARMED` (`IS_PED_ARMED(ped, 2)`, unverified whether it means "gun") was read right after
    `ped_arm_set`, whose collection give can land late, and its "no" marked the fighter unarmed, which made
    `retargetAll` walk it into 6 m instead of shooting. A "yes" is still trusted, but "no" is only evidence
    together with `ped_ammo_set`/`ped_ammo_get` answering `BAD_ARG` on the weapon in hand; dead/gone peds and
    failed reads are unknown and change nothing; without `ped_ammo_get` nothing is marked and normal fight
    orders stay. A positive "nothing in hand" verdict now queues a deferred re-verify on the worker about one
    second later (`ARM_RECHECK`, held in the arm queue until due; the T0 give loadout is not retried when it
    just ran) before the bat is handed out; the bat give failing leaves the fighter positively unarmed
    (walk-to-target, falling back to `ped_fight` when the target position is unknown).
  - The no-weapon summary counter counts arm episodes once, not every 10 s re-check; anti-air gunners and
    vehicle busters that fall back to the Heavy set get the same re-verify / T0 / bat fallback (truce and wanted
    cops still never enter the arm queue), and the README wording on that is corrected.
- 0.5.12-dev combined-review fixes:
  - `wanted_state_get()` was called every tick frame even when Wanted backup was not armed, starting Kerosene's
    heat watch in unrelated wars. The per-tick refresh now calls it only while the war has Wanted backup armed
    (one call per tick, still feeding the 1 Hz backup pass, the keep-wanted-down check and telemetry); otherwise
    only `wanted_get()` is read and telemetry prints `score n/a` / `heat n/a`. `wanted_clear` suppression is
    unchanged.
  - An explicit crew-model spawn failure (for example the crew model not loading) could make every later spawn
    of that faction fail for the whole war. The crew wrappers now retry once with the category call when a
    `spawn_*_crew_model` call returns `BAD_ARG` or `ERROR` without producing a vehicle, and cache a per-faction
    crew-model-failed flag for the rest of the war (reset in startWar and addonInit) when the category retry
    succeeds; `KEROSENE_LIMIT` and other codes are returned unchanged.
  - The crew model pick now reads the per-war gender snapshot (`g_plans[slot].gender`, including locals, which
    did not record their snapshot before) instead of the live Faction gender setting, and keeps the
    `filterModels` sex test; the standalone police side uses the law plan's snapshot pool.

## [Unreleased] - 0.5.12-dev (performance line)

### Changed

- Polling performance pass (0.5.12-dev), behavior-preserving; no change to spawning, relations, truce/recruit logic,
  waves or menus; no new World API calls (everything stays behind the existing `KEROSENE_API_HAS` gates), version
  is now `0.5.12-dev`. Not verified in-game (static/build validation only).
  - **Staggered fighter polling**: `pollFighters()` (0.5 s) no longer calls `ped_info` on every living fighter
    every poll. Priority fighters are still refreshed every poll: in combat (`KEROSENE_PEDFLAG_IN_COMBAT` from
    the last snapshot), pursuing, adopted/wanted cops, animals, anyone damaged or near a death within the last
    `kPursuitIdle` (8 s) and the player's current opponents inside engage range. Idle/far fighters go
    round-robin in 4 slices (`kPollIdleStride`): each is refreshed once every 4 polls (2 s) and about a quarter
    of them are refreshed per poll. `Fighter` keeps the cached snapshot (`pos`, `inVehicle`, `hp`, `inCombat`,
    `lastPolled`). Dead/gone detection for idle fighters and an idle fighter first entering combat can be up to
    3 polls (~1.5 s) late; once a refresh sees damage, death or IN_COMBAT the fighter is priority again. All
    caps (`g_maxTotal`, host `world_ped_limit()`) and combat decisions are unchanged.
  - **Shared nearby snapshot**: `trucePass` (1 Hz, zone, `kTruceScanCap` 128), `adoptWantedPolice` (1 Hz, player,
    `kBackupScanCap` 128), `recruitPass` (2 s, zone, cap 64) and `findPlayer` (3 m, cap 16) reuse one `peds_near`
    snapshot per tick (one native scan plus one `ped_info` per returned handle at the widest radius due that tick;
    each pass filters by its own radius/filter/cap locally) instead of one native scan plus per-handle `ped_info`
    each. A snapshot taken around another centre is only reused when its disc covers the request and its cap did
    not cut it short; otherwise the pass scans for itself as before.
  - **Transport places rescan**: the rescan was already a `post_job` worker with a busy flag; it is now skipped
    while no place-using transport kind (plane, drop, train, boat) is enabled and its throttle is raised from
    2 s to 10 s (a new war still invalidates the cache and scans on the first tick). Results and semantics are
    unchanged.

## [Unreleased] - 0.5.11-dev

### Added

- Configurable host world-ped cap (0.5.11-dev): Ped War now reads Kerosene's active per-addon owned-ped cap
  through the World API 1.9 getter `world_ped_limit` (feature-detected with `KEROSENE_API_HAS(api, world_ped_limit)`;
  header ABI minor 9, final field at offset 1352 after `body_shape_copy_clear`). The getter is called every time
  `worldPedLimit()` is needed (war start, the Safety > World ped cap info row, and every wave room/limit warning),
  so the host setting applies immediately and no value is cached. The answer is accepted only within
  `KEROSENE_WORLD_PEDS_MIN`..`KEROSENE_WORLD_PEDS_MAX` (8..512); a pre-init state, an out-of-range answer or an
  invalid context (0) falls back to the compiled `KEROSENE_MAX_WORLD_PEDS` (48), as do older World API hosts
  without the getter, so stock and older Kerosene still load and run safely. Host setting: Kerosene
  Settings > Advanced > Addon Settings > Limits > Max World Peds (default 48, range 8..512, applied immediately).
- Own **Max total peds** narrowed no more: range widened from 8..48 to `KEROSENE_WORLD_PEDS_MIN`..
  `KEROSENE_WORLD_PEDS_MAX` (8..512) in `onMaxTotal`, the load path and the Safety menu row (step 4); default
  stays 40 and saved values up to 512 now load instead of clamping to 48. `kPursuitRoster` is sized to
  `KEROSENE_WORLD_PEDS_MAX` (was 64) so the pursuit scratch arrays cover the whole range. The effective cap
  formula is unchanged: `g_effectiveCap > 0 ? g_effectiveCap : min(g_maxTotal, worldPedLimit())`, so with the
  host default 48 nothing changes until Max World Peds is raised. Menu descriptions and logs now refer to the
  live host limit (default 48); max alive, cars and other limits are unchanged.
- Header re-vendored to ABI 1.9 from `atatotata/Kerosene` `feature/world-api-0.14.2` @
  `aeb8e62e052597bde479a2e65f21faf7446920ac` (commit `aeb8e62`; `include/kerosene_addon.h` and
  `include/VENDORED.md` refreshed with `tools/vendor-header.ps1`). README/INSTALL updated (ABI 1.9, 8..512,
  host Max World Peds setting, fallback 48). Version bumped 0.5.10-dev -> 0.5.11-dev. Validation is static/build
  only; not verified in-game. The 0.5.10-dev police-truce entries below are unchanged.

### Fixed

- Unarmed gang fighters now pursue and fight (0.5.11-dev, field report "when the gang faction NPCs are unarmed,
  they do not pursue or fight"). Root cause: with Escalation off (or once every weapon-give hash was
  blacklisted) arming fell back to the engine loadout (`ped_arm_set`), which in this game build can leave a
  spawned ped with nothing in hand (`ped_ammo_set` on weapon 0 answers `KEROSENE_BAD_ARG`, "nothing in hand");
  the game does not drive `TASK_COMBAT_PED` for a ped that holds no weapon, so the fighters stood still and
  never closed in or fired. Every worker arm step now verifies its result: `armSpawnedFighter` (spawned
  fighters), `armJob` (queued arm, ammo-cap and resupply items; the arm queue is pumped whenever
  `ped_give_weapon` exists), the anti-air fallback set and the buster fallback set. A living ped with no weapon
  in hand (finite `ped_ammo_set` answered `BAD_ARG`, or `ped_info` `KEROSENE_PEDFLAG_ARMED` clear when no
  finite budget was applied) first gets the T0 give loadout through `ped_give_weapon` (which also starts finite
  tracking when it lands) and, if that lands nothing either, the proven melee weapon (Baseball Bat
  `0x29E48687`, equipped) so it fights on the normal retarget / pursuit orders, pinned to the Assault style
  like the empty-fighter melee path. When even the bat give fails the fighter is marked unarmed and
  `retargetAll` walks it to its target (`ped_go_to`) and orders the fight once within 6 m, so it is never left
  standing. The finite-ammo empty pass queues the no-weapon check again when a finite fighter is found with
  nothing in hand (`KEROSENE_BAD_ARG`): once, and every 10 s while it stays unarmed. Worker outcomes reach the
  UI every tick (`applyAmmoResults` runs in `tickWar`, not only when Finite Ammo is on). Rate-limited logs:
  `armed: no weapon in hand after <step>; trying the T0 give loadout`, `armed: fighter had no weapon in hand;
  gave the melee fallback (baseball bat)`, `armed: fighter has no weapon in hand and the melee fallback give
  failed rc R; it gets walk-to-target orders instead`, and `armed: N no-gun fighter(s) ordered to fight (M
  melee fallback, U unarmed walking to target)`. The 5 s telemetry line adds `no-gun N melee M unarmed U` and
  the war summary adds `armed: no weapon in hand after arming T time(s); melee fallback given G, failed F` when
  an arm check found anything. The intentional anchor walks of When Empty Retreat / Resupply at anchor and the
  Melee mode are unchanged; truce and wanted police are never armed or given the fallback. Version stays
  0.5.11-dev; validation is static/build only, not verified in-game.

## [Unreleased] - 0.5.10-dev

### Added

- Police truce in every formation (0.5.10-dev): the Police truce no longer skips wars with a law plan or with
  fewer than two gang/local plans. Eligibility is now: toggle on, at least one partner faction (any war plan that
  is not `FT_LAW`), `ped_adopt`/`ped_release` present and the holdout sides created; the skip line for the new
  rule is `police truce: skipped this war (no gang or local factions)` (the old law-faction and two-gang skip
  lines are gone). Partners are the gang/local war factions; a law war faction acts as police: its fighters are
  never partners, never roll holdouts and stay on their faction side; during a truce they do not fight the truce
  police (the police sides are neutral to each other). Relations and targeting (`relationLevelFor`,
  `applyRelations`, `areEnemiesEx`, and every holdout-aware caller: `nearestEnemyFaction`, `nearestEnemyPed`,
  `chooseTarget`, `pushFaction`, `pursuitPass`, `updateAntiAir`, `startTruce`, holdout rolls and `fighterSideFor`)
  now use one partner-aware rule: during a truce partner mains are NEUTRAL to each other and to any partner
  holdout, holdouts of different partners HATE each other where the partners are normally enemies (see the
  review-fix bullet below for the allied-camp exception), and every partner main or holdout HATEs the truce
  police side (`kPoliceFaction`) and every law war-faction side (`g_sides[planIdx]`); the police sides and
  animals are HATE to everything. With no truce the matrix is exactly the formation's normal one (Gangs vs Police
  keeps its same-camp NEUTRAL rule). A war with only one partner (e.g. two-faction Gangs vs Police, or Random
  with one gang and a law faction) still arms and runs the truce (ambient unowned police are adopted as before;
  war-owned law-faction peds are still excluded by `isWarOwnedHandle`), it just has no second partner main to
  pause. Zero partners skips with the log line above. The truce start/over format strings no longer repeat the
  `pedwar: ` prefix (`logf` already adds it). Police needed 1/2/4/6/8, holdout rolls, hysteresis, cooldown,
  leave-zone release and release on end/stop are unchanged; player relations are unchanged. Still static
  validation only (not verified in-game); header and VENDORED unchanged.
- Police truce review fixes (0.5.10-dev): (1) while the truce is armed for the war (`g_warPoliceTruce`),
  `recruitPass` no longer adopts ambient law peds into a law faction - they are tallied as `rLawTruce` (the
  `recruit scan: ...` line adds `law left for truce N`, plus one `recruit scan: N law peds left for the police
  truce` note per war) and left to `trucePass`, which counts and adopts them only as truce police; with the truce
  off or the war ineligible for it law recruitment is unchanged, gang-vs-gang wars have no law faction and Wanted
  backup keeps its own eligibility and adoption path; (2) holdouts of two different partner factions are enemies
  only where those partners would normally be enemies: `areEnemiesEx` returns `holdA && holdB && !sameCamp(a, b)`
  and `relationLevelFor` returns NEUTRAL when `sameCamp(aSlot, bSlot)`, so in the allied camp of a Gangs vs Police
  war same-camp allied gangs' holdouts stay NEUTRAL to each other instead of fighting, while in Gangs and Random
  distinct partners' holdouts still HATE each other and holdout-vs-main stays NEUTRAL; (3) during an active truce
  the truce police pseudo-faction (`kPoliceFaction`) and every law war-faction side (`g_sides[planIdx]`) are
  neutral to each other (`areEnemiesEx` returns `isPartnerFaction(other)` for a police-side pair, so law sides are
  non-enemies; `relationLevelFor` returns NEUTRAL for non-partner slots vs `kPoliceFaction`), so law war-faction
  fighters and adopted truce police no longer attack each other; both stay HATE with every partner main/holdout and
  with animals, law war-faction sides stay HATE with each other, and the normal matrix (police HATE everywhere)
  returns when the truce ends. Static validation only (not verified in-game).
- "1 police" option for **Factions > Police needed** (0.5.10-dev): the list is now 1/2/4/6/8 ambient police
  (`kPoliceNeededChoices` = {1, 2, 4, 6, 8}); the default stays 4 (index 2). With need 1 a single recognised
  ambient law ped in the zone is enough to adopt and start the truce (`ambientCount >= g_warTruceNeed` and
  `adopted >= g_warTruceNeed` both hold at 1; holdout rolls, the `police truce on (need 1, holdouts H%)` log line
  and the 3 s end rule are unchanged). Saved settings note: `values.ini` stores the list index, so a
  **Police needed** index saved by 0.5.9-dev or earlier now selects the next-lower count (0 -> 1, 1 -> 2, 2 -> 4,
  3 -> 6; old index 0 = 2 now means 1). Accepted for this development build; no migration is attempted.
  Static validation only (not verified in-game); header and VENDORED unchanged.

## [Unreleased] - 0.5.9-dev

### Added

- Broader police recognition: a single `isLawPed` predicate (`KEROSENE_CATEGORY_LAW`, COP side or home group, or a
  model in the new `kLawSwatModels` / `kLawMilitaryModels` / `kLawSecurityModels` tables) is now the law test for
  the Police truce scan and adoption, Wanted backup adoption and the gang recruit classification. The tables are
  copied from Kerosene's `peds.txt` categories SWAT & Tactical (19 models), Military & Coast Guard (16) and
  Security & Guards (29) - the three categories the Kerosene ESP already labels "Police" next to "Police & Law",
  while `ped_info().category` reports them as `OTHER`. Matching uses the existing `modelKey` hash of the model
  name (same mechanism as the gang fallback table); `peds.txt` is not read at runtime, no new native is used, and
  none of the 64 names overlaps the gang or local model pools. Law still wins over gang classification, and law
  recruits still need a real law faction in the war.
- Truce scan diagnostics: the 1 Hz truce scan now keeps the unadopted ambient law count of the zone (`g_truceAmbient`,
  with on-foot and in-vehicle tallies) whether or not a truce is active, and logs at most once per 10 s
  `truce: ambient law N (F on foot, V in vehicles) unadopted, P truce police live, need K, zone R m`. The 5 s
  telemetry truce fields add `ambient N` and the war-end truce summary adds `ambient peak M` (the war's highest
  unadopted ambient count).
- In-vehicle law peds count for the Police truce: the `in_vehicle` skip is removed from the truce scan, so law peds
  riding in vehicles (e.g. patrol cars) count toward the ambient total and can be adopted as truce police; adopted
  fighters record their `inVehicle` state at adoption and `pollFighters` keeps it fresh, and a `ped_adopt` refusal
  on an in-vehicle ped is handled like any other refusal. Existing targeting already accepts in-vehicle targets.
  The law is explicitly the same four `peds.txt` categories Kerosene's ESP labels "Police" (Police & Law, SWAT &
  Tactical, Military & Coast Guard, Security & Guards); the Security table includes static venue staff, private
  security and bouncers, so the truce and Wanted backup can count them.
- Truce cops that leave the zone: the 1 Hz truce scan now also checks the handle list it already fetched against
  every living truce cop (`Fighter::zoneMiss`, no extra per-ped calls). A cop not found in the zone scan for 3
  consecutive passes (for example one adopted out of a patrol car that drove away, or one that wandered off) is
  released with `ped_release` ("left the area", never despawned); if that empties the truce police the normal 3 s
  hysteresis ends the truce. Wanted cops are untouched, and the 64 law model keys are hashed once on first use
  instead of on every check.
  Existing World API only; header and VENDORED unchanged; static validation only (not verified in-game).

## [Unreleased] - 0.5.8-dev

### Added

- Wanted backup + vehicle busters (**Factions > Wanted backup**, off by default; **Backup radius** 150/200/250 m,
  default 200 m; **Vehicle busters** 0/25/50 %, default 25 %; all saved and snapshotted at war start, "takes effect
  next war"): in a gang-vs-gang war (same eligibility as the Police truce plus `ped_adopt`/`ped_release` and
  `wanted_get`), the war log says `wanted backup on (radius R m, vehicle busters P%, end delay 5 s)` or
  `wanted backup off` (with a `skipped this war (reason)` line when the toggle is on but ineligible). While armed,
  Keep wanted down pauses for the whole war (`wanted_clear` suppression only; the menu setting is untouched).
- Wanted cop adoption: a 1 Hz `wantedPass` on the UI fiber reads `wanted_get()`, adopts ambient law peds inside the
  backup radius with `ped_adopt` (including police already in pursuer cars, up to 6 alive and only with ped-budget
  room) as tracked wanted cops alongside the war's fighters, keeps the backup active for a 5 s end delay after
  wanted drops to 0, then hands them back with `ped_release` (never despawned; dying or vanishing wanted cops use
  the same release path in `pollFighters`). Wanted cops are a separate flag from truce police: the Police truce
  never counts, releases or restarts them, adoption and orders are deferred while a truce is active, and release
  plus expiry always run. Stop war, Clean up now and addon shutdown release all of them before cleanup.
- Partner orders: partner gangs are every gang faction in the war for Watching, faction A only for Join faction A,
  and none for Target. Partner fighters prefer live wanted cops when choosing targets (spawns, waves, pursuit) and
  get direct `ped_fight` orders every 2 s (budget 14, rotated), ignoring Pursue enemies and Engage range, gated
  only by the backup radius around the player and `!g_truceActive`.
- Vehicle busters: the chosen share of partner gang fighters (deterministic per faction: 25 % every 4th, 50 %
  every 2nd) is rolled once at Fighter creation (foot spawns, car/air/transport crews, recruits, moving-war crews).
  A worker job gives them the Hauners H-AT launcher (0x1FEF3CBD) and frag grenades (0xC24E18BF); a give failure
  falls back to `ped_arm_set` tier 2 (Heavy). Under Finite Ammo the launcher is capped with the same in-hand
  launcher ammo as the anti-air gunners. Busters prefer wanted cops that are still in a vehicle and target the ped
  handle, never a vehicle handle.
- Telemetry: the 5 s line adds `backup A wanted W cops C busters B`; the war-end summary adds `wanted backup:
  starts S, active T s, cops adopted A, killed K, released R, buster orders N` when the war started with it armed.
  Telemetry: the 5 s
  line adds `backup A wanted W cops C busters B`; the war-end summary adds `wanted backup: starts S, active T s,
  cops adopted A, killed K, released R, buster orders N` when the war started with it armed. Busters that died or
  vanished before the arm job ran are skipped without a weapon give. Rate-limited `backup: ...` warnings and the
  `backup: orders ...` line reset each war. Existing World API only; header and VENDORED unchanged; static
  validation only (not verified in-game).

## [Unreleased] - 0.5.7-dev

### Added

- Moving war (**Factions > Moving war**, off by default; **Skirmish spacing** 15/20/30 s, default 20 s;
  **Skirmish lead** 140/180/220 m, default 180 m; saved with `item_set_saved` and snapshotted at war start, so
  changes take effect next war). In Follow-player wars, driving a live vehicle at **12 m/s for 2.5 s** starts
  rolling (a worker land probe first requires a road node 20-80 m ahead at road level ahead of the travel
  direction, so boats far from shore and aircraft normally fail it). Rolling stops below **4 m/s for 3 s**, when
  the player leaves the vehicle or it is gone/destroyed, when the mode is no longer Follow, when a **Police truce**
  starts (`moving war off (police truce)`; rolling can restart after the truce, and in-flight spawn results that
  arrive during it are cancelled, despawned and their node reservations released), or on a > 200 m
  position-sample jump (teleport, which also releases the skirmishes). While rolling, at most 2 skirmishes are
  active (2 skirmish slots, including converted prop-only cars until despawned); each spawns two rival cars (one
  per faction, 3 crew each) on road nodes up to **lead** ± 50 m ahead (query range lead ± 40 m), chosen by a
  worker job that spends at most one road
  query per tick (shared budget), validates the node is genuinely ahead (`dot >= 0.3 x distance`, road level,
  rejecting the nearest-node fallback behind), places the rival 8-20 m away, reserves both nodes under the same
  8 m rule but in a separate moving list (checked against car-wave reservations, released on job failure,
  cancellation/dropped results, car despawn and every release without touching car-wave reservations) and uses
  the car-wave model tables. Rival pairs are the two factions with the fewest alive, rotated and
  never the previous pair when another rival pair exists. Crew get side, combat style, accuracy and the car-crew
  loadout like car waves; after 1.4 s both cars `vehicle_unload(veh, 0)` and 2 s later living crew become normal
  `Fighter`s (same conversion as car crews, no holdout side). The cars stay tracked as props and are despawned
  (blip removed) when more than **190 m behind** the player along the travel direction (or > 400 m away in any
  direction), destroyed (`exists == 0` / health <= 0) or the skirmish is older
  than 25 s with the player > 120 m away. Foot, car and transport waves pause while rolling (aircraft keep their
  own timer); existing fighters keep fighting and `relocatePass` handles stragglers. Moving crew are reserved and
  counted as pending in every ped-room calculation (foot/car/air waves, relocate, slot usage) and moving cars count
  in the 12-vehicle world budget before a skirmish is posted. Skirmishes are skipped while the Police truce is
  active. Cleanup (`releaseMovingSkirmishes`) runs in `stopWar`, `onCleanNow`, addon shutdown and on teleport,
  with a moving-generation stamp so in-flight worker results from before a release are dropped without touching
  the counters. Logs: `moving war on (...)` / `moving war off`, `moving war: rolling at X m/s`, `moving war off
  (reason)`, `moving skirmish N: ...` spawn/unload/convert/despawn/done lines, a 5 s rolling telemetry line
  `moving: speed X m/s, skirmishes N, sent T`, rate-limited skip warnings, and a war-end summary
  `moving skirmishes sent N, crews converted M, cars despawned K` when the feature was on for that war. Uses only
  existing World API calls (`ped_info`, `vehicle_info`, `road_node_toward`, `spawn_vehicle_crew`, `vehicle_prepare`,
  `vehicle_unload`, `despawn` and the existing ped/side helpers); header and `include/VENDORED.md` unchanged.
  Static build validation only; not verified in-game.

## [Unreleased] - 0.5.6-dev

### Added

- Police truce (**Factions > Police truce**, off by default; **Police needed** 2/4/6/8 ambient police, default 4;
  **Truce holdouts** 0/10/25/40 %, default 25 %; all snapshotted at war start) for gang-vs-gang wars. With enough
  living ambient law peds on foot inside the zone (category LAW or COP group, not war-owned, not in a vehicle),
  the war adopts them with `ped_adopt` as truce police on the police side (`kPoliceFaction`, never despawned,
  released with `ped_release` on death, truce end, war stop and shutdown; escalation upgrades skip them), and
  starts only when at least **Police needed** were actually adopted. It rolls each gang's fighters against the
  holdout share into per-gang holdout sides (`pedwar_holdout_0..3`, four extra sides created lazily, ten owned in
  total; base sides are never created twice), and applies a truce relation matrix in both directions: gang mains
  are NEUTRAL to each other, holdouts keep fighting other gangs' holdouts, everyone fights the police. New spawns,
  recruits and vehicle/air/transport crews roll holdouts during the truce; every `ped_set_side` site goes through
  one holdout-aware side helper. Targeting, retargeting, squad and individual pursuit, stalemate pushes and crew
  orders use a holdout-aware enemy test, holdout groups get their own pursuit state, pursuit cooldown memos and
  stall episodes are keyed by source and target group, and pursuit state resets at truce start and end. The truce
  ends after 3 s with no living truce police (adoptable ambient police become truce police and hold it open;
  refused or cap-blocked ambient peds do not), then cools down for 20 s; normal relations return and living
  fighters go back to their faction sides. Telemetry adds `truce A police P holdouts H`; the war-end summary adds
  `police truce: starts S, active T s, truce police killed K, released R`; war-start log adds
  `police truce on (need K, holdouts H%)` or `police truce off`. Version is `0.5.6-dev` (not a release).

### Fixed

- Police truce review fixes: a crew that converts after a truce ended no longer inherits a stale holdout flag
  (conversion checks the live truce and truce end/stop clear the per-seat rolls); escalation upgrades no longer
  re-arm truce police; anti-air gunners that turn holdout lose their crew slot immediately at truce start; the
  truce scan reads the nearest 128 peds (was 64) and skips law peds in vehicles; the end hysteresis counts only
  living truce police, so unadoptable or cap-blocked ambient peds cannot hold the truce open; each repetitive
  truce warning has its own 10 s rate limit.

### Changed

- Re-vendored `include/kerosene_addon.h` byte-for-byte from the custom Kerosene World API fork
  (`atatotata/Kerosene` `feature/world-api-0.14.2` @ `212cf01`): fork addon ABI 1.6 (minor 6) rebased on
  upstream Kerosene v0.14.2-alpha. All stock ABI 1.3 fields stay first and unchanged (added stock 1.3 workshop,
  HUD/draw, hotkey/input and services calls are unused by Ped War); the World API fields are appended after them
  and end with `item_give` and `world_timers_reset` (neither used by Ped War). Because the stock fields before
  the World API changed since the previous snapshot, all World API field offsets moved; PedWar.asi is rebuilt
  against the new header. `include/VENDORED.md` updated (2026-12-21).
- Compatibility audit: Ped War still declares explicit addon ABI minor **1** (not the header's 6), gates every
  World API field with `KEROSENE_API_HAS`, and has no `sizeof(KeroseneApiV1)` check, so the rebuilt binary is
  accepted by stock Kerosene 0.14.2-alpha (ABI 1.3 table): every World API check is false there, the menu shows
  only the World API requirement stub row and the addon stays inert. No World API function Ped War uses was
  added, removed or changed by the rebase; no Ped War features or behaviour changed and the version stays 0.5.5.
- Docs: README/INSTALL compatibility requirements now name the custom Kerosene World API 1.6 fork on upstream
  0.14.2-alpha as the full-function host and note the inert stub on stock 0.14.2-alpha.

## [0.5.5] - 2026-12-20

### Added

- Finite Ammo (**Combat > Finite Ammo**, off by default) gives every armed participant a limited ammo budget
  per war through the ABI 1.3 ped-ammo calls `ped_ammo_set` / `ped_ammo_get` (Kerosene emulates the rounds: a
  FINITE set tracks a shot-counted estimate and `ped_ammo_get` reports it, `KEROSENE_UNSUPPORTED` for untracked
  peds). **Ammo per Fighter** picks 60/120/240/480 rounds (default 120; sidearm budget/4, T4 explosive and AA
  launcher budget/12, at least 3-10) and applies to every weapon-give and `ped_arm_set` arm site: spawned
  fighters, car/air/transport crews, recruits (adopted peds), AA gunners and escalation tier upgrades.
- **When Empty**: Melee (budget set with `FINITE | STRIP_WHEN_EMPTY`; at 0 Kerosene strips the gun and the fighter
  gets Baseball Bat `0x29E48687` once via `ped_give_weapon`, pinned to Assault; the T0 sidearm is re-given and
  tracked once so it runs out too), Retreat (`FINITE` only; `ped_go_to` the faction anchor, skipped by
  retargeting, stalemate push and pursuit), or Resupply at anchor (`FINITE` only; after 10 s within 15 m of the
  anchor a worker job re-gives the loadout and sets the budget again). An empty fighter logs `ammo: fighter N empty (faction F) -> melee|retreat|resupply`; the 5 s telemetry
  adds `ammo empty N, resupplied M (budget B)` and the war-end summary `ammo: budget B rounds, empty N,
  resupplied M`. Polling is a round robin of at most 3 `ped_ammo_get` calls per tick and at most one per fighter
  every ~2 s; any non-OK read is unknown, never empty.
- Releases restore the game default: a released adopted recruit untracks and `ped_release`s in one worker job,
  and the cleanup worker job untracks every surviving finite fighter before despawn (stop, shutdown, reclaims).
- On a Kerosene without `ped_ammo_set` the Finite Ammo row becomes a "Needs Kerosene with ped_ammo_set (ABI 1.3)"
  info row, one warning is logged, and ammo stays infinite.
- Per-faction gender: **Factions > All factions / Faction 1-4 gender** (Mixed / Female only / Male only),
  saved. A female-only faction spawns from its female pools (gang `g_f_m_*` flavour models, with the generic
  female gang set for Italian Mafia, which has none in the catalogue; `s_f_x_*_policeambient_00` variants for
  police; `a_f_*` ambient females for locals). Car, air and boat crews are still spawned by category and are
  not sex-controlled. A spawn failure advances to the next model in the pool, and a model that fails twice is
  dropped for the session. Female-only factions only adopt female ambient recruits.

### Fixed

- Finite ammo review fixes:
  - Resupply no longer gets stuck: the worker reports each melee/resupply item's outcome and the UI clears the
    pending flag at the end of the attempt (success or failure), restarting the 10 s hold so a resupply that
    failed or left the ped untracked is retried while the fighter is within 15 m of the anchor. Resupply re-gives
    the loadout first (`ped_give_weapon`, or `ped_arm_set`) and never sets weapon 0 on empty hands. An arm-queue
    item whose `post_job` fails is put back at the front of the queue instead of being dropped.
  - Finite Ammo, Ammo per Fighter and When Empty are snapshotted at war start, and every arm site, the empty pass,
    resupply and the melee queues read only the snapshot; changing them mid-war takes effect next war (stated in
    the menu descriptions and README). `ammoBudget()` and `ammoSetFlags()` no longer fall back to the live
    settings once the war ends, so the war-end summary reports the snapshot budget.
  - Restores untrack peds without a weapon in hand (`ped_ammo_set(ctx, ped, 0, 0, 0)` untracks first and returns
    OK per the Kerosene contract); the cleanup worker job restores only fighters this war tracked (`ammoFinite`
    from the snapshot), always with flags 0.
  - Melee: after the bat (given not equipped) the worker re-gives and equips the T0 sidearm once per fighter and
    sets this war's budget on it (`FINITE | STRIP_WHEN_EMPTY`) so the sidearm also runs out; the bat itself is
    never given a budget. A failed bat give is retried once on a later pass (one warning line).
  - Ammo warnings are rate limited to at most one line per 10 s per reason (`ped_ammo_set` failure, nothing in
    hand, untrack failure, melee give failure); a `KEROSENE_UNSUPPORTED` answer on a set is logged once per
    session.
  - README/CHANGELOG wording: Kerosene tracks one entry per ped (a new set replaces it) and its tracking cap
    counts tracked peds, not entries.

### Notes

- Needs the Kerosene from `feat/ped-ammo` (addon ABI 1.3, same major 1): Ped War still loads on older World API
  builds, but the Finite Ammo / Ammo per Fighter / When Empty rows show as unavailable (the info row `Needs
  Kerosene with ped_ammo_set (ABI 1.3)`) and ammo stays infinite.
- Re-vendored `include/kerosene_addon.h` from `atatotata/Kerosene` `feat/ped-ammo` @ `eac980b`
  (`eac980bff65bac531e783026aca3934bb93367e5`), byte-identical, carrying the ABI 1.3 ped-ammo calls
  `ped_ammo_get` / `ped_ammo_set`, `KEROSENE_UNSUPPORTED = 10`, `KEROSENE_AMMO_FINITE` and
  `KEROSENE_AMMO_STRIP_WHEN_EMPTY`; `include/VENDORED.md` updated (2026-12-20).

## [0.5.4] - 2026-12-16

### Fixed

- Trains are disabled: the saved `Transport/Trains (experimental)` value is ignored, the menu row reads
  "Trains (disabled: unsafe)", and transport picking never chooses a train. The game's train native faults in this
  build, so no train spawn or speed call is made and one `pedwar: trains are disabled (unsafe in this game build)`
  line is logged per war.
- Car and air crews that die before they unload no longer leak Kerosene world-ped slots. `convertCarCrew` and
  `rappelAircraftPassengers` now despawn dead/vanished crew handles instead of marking the vehicle converted and
  skipping them forever; handed-over passengers are cleared so vehicle cleanup cannot double-despawn a fighter.
- A `KEROSENE_LIMIT` now reports where the owned slots went: `slotUsageText` appends `unaccounted = cap - listed`
  so the 33/48 field log no longer hides the gap between Ped War's bookkeeping and Kerosene's real count. Kerosene
  0.12 writes the matching `world: <addon> ped limit: ...` / `vehicle limit: ...` diagnostic.
- Weapon hashes that never give: the 12/16 field run blacklisted eight tier hashes after three failed gives
  each (`23046C43`, `D61F5F2D`, `886950EC`, `47DA1DB2`, `A8E92E55`, `A1A410AF`, `534C170A`, `9A4E3D8B`).
  Kerosene's give task finished while `HAS_PED_GOT_WEAPON` stayed false, so `ped_give_weapon` returned
  `KEROSENE_ERROR`. The tier tables now use hashes from Kerosene's own in-game-checked Loadout presets of
  the same class (Vom Feuer VF5 SMG, Girardi AZ1200 shotgun, Kozlov KZ-59, AdB M350, Fairview FF-50 and
  Hillinger M306), keeping the SMG/shotgun/rifle/heavy/marksman flavour of each faction slot.
- Give status: only `KEROSENE_OK` counts as a successful give. The old `3`/`5` "still running"/"done" codes
  were Kerosene's internal give-item task states in `ViceHook.log`, not `ped_give_weapon` return codes
  (3 is `KEROSENE_BAD_HANDLE`, 5 `KEROSENE_UNSUPPORTED_ABI`).
- Learned weapon blacklist: three failures now blacklist a hash for the whole addon session, not just the
  current war; reload is the only reset. Warnings and the stop summary name the table and slot of origin,
  and a once-per-session summary lists the retired bad hashes and any new ones learned while playing.
- Ambient gang recruits: `ped_info.category` is derived from Kerosene's `peds.txt` model labels and never
  reported GANG for the REL_GANG* ambient peds seen in the field, so all of them were rejected and gang-only
  wars ended with `gang 0`. The recruit scan now classifies gangs by relationship-group hash (the game's
  `REL_GANG*` family, plus the GTA V `GANG_*` / `AMBIENT_GANG_*` names) and keeps the `g_*` model fallback.
  Gang peds map to the war faction of matching gang flavour, then a model match, then the nearest or weakest
  gang-side faction; `Use locals` factions are gang sides too.
- Law recruits: a war with no law plan no longer puts police peds into the police-car pseudo-faction 5.
  Gang-only formations reject law peds; Gangs vs Police still sends them to the real police faction. The
  once-per-war scan summary now counts law-no-faction, gang-no-faction, gang-by-group and gang-by-model
  rejections and logs the first group hash seen.

## [0.5.3] - 2026-12-15

Field fixes from the 12/15 session (6 wars, no crashes).

### Fixed

- Police pseudo-faction: law peds recruited in a war with no police plan (`kPoliceFaction` 5) are now a
  first-class side. Telemetry prints `police alive/dead`, the end summary prints `police N alive/M dead`,
  and `pursuitPass` / `stalematePush` include the police side. Audited every array indexed by a faction
  from a recruit or the police side (`g_plans`/`g_anchor`/`g_sectorAngle` stay guarded by
  `faction < g_planCount`/`kMaxFactions`, `g_sides`/`g_pursuit`/`missing` are sized `kSideCount` 6,
  `configureFighter` now bounds-checks `g_sides[f.faction]`); no out-of-range read remains.
- Gang recruits: ambient gang peds in this build do not report category GANG, so the category-only test
  rejected every one (`gang 0` in every war). A ped whose model is in any known gang model set (`g_*`
  gang models) is now adopted as gang when the category is not LAW. The first scan that finds any ped
  logs once per war `recruit scan: found N, ours .., dead .., flags .., other-category .., no-side ..,
  adopt-failed .., added .. (law .., gang .., gang by model ..); first category C`.
- Recruit numbering: every adopted ped gets a stable sequence number (`recruit N: adopted ...`,
  `recruit N: released/died (...)`), and releases are no longer throttled, so numbers no longer skip
  (W3 logged 1, 2, 4).
- Anti-air launchers: `0x86F4CC1D` (H-AT) and `0xFFE8A461` (Rocket Launcher) are flagged valid in the
  game's weapon table but the item give never lands in `HAS_PED_GOT_WEAPON` in this build, so
  `ped_give_weapon` fails every time (433 failures each in one war). AA now tries `0x1FEF3CBD`
  (Hauners H-AT, the launcher Kerosene's Heavy set hands out) then `0xBC1A27DB` (GLR40), skips any
  hash the blacklist already holds, and falls back to `ped_arm_set` Heavy without retrying. The T4
  random-explosive slot uses `0xD1882243` instead of `0xFFE8A461`.
- Anti-air range and logging: gunners are unassigned when the aircraft is gone from the AA range (no
  target within 300 m, keep radius 400 m) or has left it; `air N left the AA range` logs once per
  loss of target. Re-assignment only happens when the picked set of gunners actually changes, so a
  faction with fewer eligible fighters than `wanted` no longer re-arms and logs every 3 s (382 `aa:`
  lines while air 3 sat ~1 km away).
- Aircraft lost lines: `updateAircraft` owns the single `air N lost` line and the downed count; the AA
  pass no longer logs or counts a second one (duplicate `air 4 lost (destroyed)`). Aircraft destroyed
  while AA gunners were assigned log `air N lost (shot down)`; low-altitude removals log separately.
- Stop paths and summary: recruits released by the stop are counted after `releaseAllRecruits`, so
  `released` includes them (W4 said `released 0`); the escalation summary uses a per-war snapshot
  (`g_warEscalation`) instead of the live toggle (W5 lost its line after escalation was switched off);
  the transport cleanup line is always logged; the start/stop toggle and Clean Now share one stop
  reason (`War stopped; everything cleaned up.`).
- Cars: road nodes are now 60-150 m from the zone centre toward the faction anchor (search centre
  105 m, 45 m ring, band checked) instead of 40-200 m. On give-up a car unloads only within 60 m of
  the goal; otherwise it drives straight at the goal for one more 30 s window and then unloads. A car
  with no driver 3 s after spawn (driver died right after spawn) logs the living crew count and
  unloads them to walk (the World API has no seat/driver-set call). Stage orders keep the 2 s gap.
  Police-pseudo-faction cars target the zone centre (`carGoal`).
- Follow mode: every 2 s fighters beyond 0.6x the radius (not engaged, pursuing, in a vehicle, animal
  or AA gunner) get `ped_go_to` at 4 m/s toward the midpoint of their anchor and the player; the count
  is reported as `catch-ups N` in telemetry instead of a log line per pass. Reclaim (despawn and
  respawn) only happens beyond 2.5x the radius and at most 6 fighters per pass.
- Spawn searches: `PREFER_COVER` (flag 32, part of flags 51) makes Kerosene collect six candidates
  and run placement probes, and the sample count scales with `max_radius`, which made large-radius
  spawns hit the 0.8 s budget. Waves and relocate spawns no longer set PREFER_COVER, and the spawn
  ring is 0.35-0.5 x radius capped at 150 m (105-150 m at radius 300). The pinned header offers no
  fast/ring flags; 51 is PREFER_COVER|USE_PLACEMENT|AVOID_ROOF|AVOID_ROAD.
- Paradrops: the drop triggers on horizontal distance (<= 80 m) regardless of altitude, with a
  timeout fallback after 20 s when the plane is within 250 m of the zone (hard cap 45 s), and the log
  line reports horizontal distance and altitude instead of altitude alone.

### Fixed (war 7 field evidence, 0.5.3 follow-up)

- Slot leak and Endless deadlock: Kerosene's `ped_info` returns `KEROSENE_BAD_HANDLE` for dead or
  killed peds. `pollFighters` treated that as "the game already dropped it", marked the fighter
  `despawned` and never called `despawn`, so every fighter that died between polls kept its slot in
  Kerosene's `world.peds` (limit 48) forever, even across wars. A faction at 0 alive then could not
  get a wave, and cars failed with "vehicle or ped limit reached" at ~21 alive. Dead non-recruit
  fighters now keep `despawned = false` (handle kept) so the corpse cleanup job or stop cleanup
  despawns them; a dead recruit is released with its handle so its adopted slot is freed too. Also,
  `updateWaves` and `updateCarWaves` no longer shut down for the rest of the war after one limit
  hit: that wave ends, the next interval retries, so a faction at 0 alive in Endless gets
  reinforcements as soon as slots are free.
- Slot accounting log: when a wave is blocked (spawn limit hit, wave-skip, or car/air budget skip),
  Ped War logs the owned-slot usage by kind: live fighters (recruited), dead awaiting despawn
  (recruited), pending spawns, cleanup in flight, and car/air/transport crew pending.
- Paradrop crew: a jump that `ped_parachute` refuses (target not yet taskable while still in the
  plane) is retried up to 3 times instead of silently marking the crew member lost; every jump,
  refusal, refusal-as-lost, and landing (chute state or 30 s wait timeout) is logged. State 0 and 1
  crew are converted to fighters only once they are on the ground, and the "over the drop zone" line
  reports horizontal distance.
- Cars when the player teleports: if the new goal is more than 3x the radius away from the car, the
  car unloads its crew where it is (log `car N: goal X m away (> 3x radius R m), unloading crew
  instead of chasing`) and becomes cover; it no longer drives 2 km after the player. The relocate
  pass then reclaims the freed fighters back to the player.
- Telemetry gaps: the 9-19 s gaps in war 7 (05:21:17->26, 05:23:13->32) coincide with MapEsp's
  tick log losing the same wall-seconds; Kerosene's tick did not run for those seconds (game
  paused/focus loss). Not a blocking query in Ped War; no change needed.

## [0.5.2] - 2026-12-14

Review fixes.

### Fixed

- Follow-mode relocate: the >2x reclaim now skips fighters still in a vehicle (car, aircraft or
  transport crew) and animals/AA gunners, exactly like the leash, so crew are only reclaimed once
  on foot; recruits are still released, never despawned.
- Anti-air: recruits are never picked as gunners, released/dead/erased fighters are dropped from
  `crew.gunners` before every re-task, dead gunners are replaced, `aaRole` is cleared on every
  previous gunner not re-picked on an aircraft switch or revert, and the pilot is re-read from the
  aircraft (no pilot: counted as downed and reverted). `g_aaDowned` now counts only aircraft or
  pilots that are actually destroyed, not ones that fly out of the 400 m keep radius.
- Recruit blips: `releaseRecruit` removes the blip, covering every erase path (relocate,
  `releaseRecruitsBeyond`, death, stop).
- Transport places: the worker fills a local `TransportPlaces` and publishes it through a pending
  slot; only the tick swaps it in, and results are discarded when an epoch from a start/stop or
  zone move has superseded them. No more shared-struct race with the worker.
- Recruit scanning: `ped_set_side` and the rest are only called after `ped_adopt` returns
  `KEROSENE_OK`. Limited mode keeps the fallback but skips peds whose side is no longer their home
  group (likely another addon's) in addition to PLAYER/BODYGUARD.
- Follow-mode leash: excludes fighters that are pursuing or already engaged, and the threshold is
  `max(0.9r, Engage range + 20 m)` so pursuit works at small radii.
- Car goal jumps: a >150 m jump that persists for 2 checks or 6 s is a real move/teleport and is
  re-adopted (`car N: goal moved (n m), re-targeting`) instead of being ignored forever.
- Ped budget: `updateWaves` also subtracts air and transport pending crews, and the relocate room
  no longer counts doomed fighters as freed until their cleanup job completes.
- Telemetry: a recruit death counts as died only, adoptions count each unique ped once per war, and
  anti-air downed follows the real-destruction rule above.
- Limited-mode dead recruits: the side is restored even when the ped is dead, skipping only a
  handle that no longer exists. Replaced the raw give status `3`/`5` with named constants
  (`kGiveStillRunning`, `kGiveDone`) documented as Kerosene's async give status.

## [0.5.1] - 2026-12-14

Crash and behaviour fixes from the handoff review.

### Fixed

- Crash: `pollFighters` no longer calls `ped_info` on fighters already known dead or despawned, and
  `findPlayer` and the recruit scan skip `alive == 0` peds before reading or targeting them. This
  was the 12/14 crash (`GET_CURRENT_TARGET_FOR_PED` null deref reached through `api_ped_info`).
- Follow mode has a 1 Hz relocate pass: fighters beyond 0.9x the radius walk back to their
  faction anchor, and beyond 2x they are reclaimed (recruits released) and respawned on the new
  ring within budget. All `kMaxFactions` anchors update, not only the planned ones.
- Waves are gated on fighters alive within 1.5x the radius of the zone, not the global alive
  count; stranded far-away fighters are reclaimed by the relocate pass in both zone modes.
- Radius scaling: `anchorDistance` is 0.4x the radius (floor 20 m) and `perPedRadius` is 0.15x
  (3..45 m), so a 300 m zone actually spreads out; foot spawns use `g_spawnMin`/`g_spawnMax`.
- Removed the per-batch re-centre in `startJob`; each wave takes one zone snapshot and uses it
  for both the spawn anchors and the log line.
- Stalemate push blends its target toward the faction anchor and skips factions already
  engaged near it.
- Transport places rescan only after the zone moved more than 0.5x the radius, throttled and
  posted through `post_job` instead of rescanning synchronously in the tick.
- Telemetry logs the player position and its distance from the zone.

## [0.5.0] - 2026-12-14

Re-implemented after the original 0.5.0 source was lost.

### Added

- **Ambient recruits** (core, on during a war): every 2 s nearby gang and law peds in the
  recruit radius are adopted with `ped_adopt(KEROSENE_ADOPT_MISSION)`, put on the matching
  faction side and armed if unarmed. Law joins the war's police faction, gangs join the
  faction whose models match. Recruits count toward the ped budget (one wave is always kept
  in reserve) and are released with `ped_release` on every stop path, on death, and when
  they leave 1.5x the zone. Without `ped_adopt` the addon falls back to
  `ped_set_side` + `ped_fight` and restores the side on stop.
- Factions page: **Ambient recruits** (0-24, default 12) and **Recruit radius**
  (50-300 m, default = zone radius).
- **Anti-air for gangs**: an air-wave aircraft inside 300 m (kept to 400 m) draws the
  nearest two (three at tier 3) gunners, armed with `86F4CC1D` then `FFE8A461` (Heavy set
  fallback), fighting the pilot and refreshing every 3 s. Escalation toggle
  **Anti-air (gangs)**, default on.
- Telemetry: `recruits a (law l, gang g)` and `aa gunners n, aircraft downed d`, with war
  summaries.

### Changed

- Pursuit re-targets every 3.5 s and counts a failure only when the target did not close
  5 m in 8 s; engaged fighters accrue no failures, and anti-air gunners and in-vehicle
  fighters are excluded.
- Weapon tier tables use the replacement hashes (baseball bat `B6617F6E`, T1 SMG/shotgun
  set, T2 `88996B66`/`D25BA34B`, T3 `A8E92E55`/`A1A410AF`/`534C170A`/`9A4E3D8B`).

## [0.4.1] - 2026-12-14

Re-implemented after the original 0.4.1 source was lost; built from the 0.4.0 tree
plus the surviving installed binary's behaviour.

### Added

- Vehicle accounting separates **kept-as-cover** empty cars from Max cars alive:
  cover cars have their own cap of 4, and when it or the shared 12-vehicle limit
  is hit the oldest cover car is despawned and logged.
- Car goal staging: the goal is the live faction anchor (clamped to the zone
  radius), approached 40-80 m at a time through `road_node_toward`, with a 2 s
  minimum between stage orders and a 10 s re-stage. Logs `car N: stage k -> d m
  (goal g m)`.
- Aircraft waves on their own timer (car interval, offset by half), with their
  own slot vs Max aircraft, gated to escalation tier 3.
- Per-hash weapon give-failure memo: three failures blacklist a hash for the war,
  report it once, and fall back to `ped_arm_set`.
- Re-vendored `include/kerosene_addon.h` from `feature/world-api-0.12` @ `ef8cf3d`
  (adds `ped_adopt`/`ped_release`).

### Changed

- Engage range now reaches 120 m.
- Wave skip logs split `vehicle limit (n/12)` from `ped budget (owned/cap)`.
- Car arrival: 40 m from the anchor, 25 m from the friendly centroid, or stopped
  under 2 m/s for 4 s within 80 m. Give-up at 60 s only when the best distance
  improved under 10 m in 20 s. Goal jumps over 150 m are ignored once per car.
- Weapon tier tables replaced the 11 hashes that never gave (baseball bat and the
  T1/T2/T3 SMG, shotgun and sniper entries).

## [0.4.0] - 2026-12-12

### Added

- **Transport reinforcements**: boats, parachute drops, plane landings and
  (experimental) trains can replace a car in the vehicle-wave scheduler. All
  toggles are off by default and feature-detected against the World API.
- Transport picker with **Auto**, **Cars only** and **Mixed**, using cached
  `places_near` results for airports, marinas and stations.
- Boat crews: water spawn and shore search, beaching drive, anchor and unload.
- Parachute drops from a plane (tier 3, or escalation off), with parachute-state
  tracking until landing.
- Plane runway landings at a nearby airport (tier 4, or escalation off).
- Experimental train crew at a station, off by default because a spawned train
  can crash the game build.
- Transport telemetry: pick, spawn, state, arrival/unload and per-type summaries.
- Re-vendored `include/kerosene_addon.h` from
  `atatotata/Kerosene` `feature/world-api` `6b84ea2` (verbatim; ABI 1.2).

### Changed

- Vehicle waves now ask the transport picker before spawning a car; a transport
  can make a wave transport-only when car waves are off.
- Transport counts against the same 12-vehicle and 48-world-ped limits as cars
  and foot fighters, and every stop path despawns it.

## [0.3.0] - 2026-12-12

### Added

- **Escalation**: raise weapons and vehicles over time, with step interval,
  start tier, max tier and optional re-arming of living fighters.
- Tiered weapon loadouts per faction type and tiered car pools, with `ped_give_weapon`
  when the World API provides it and a `ped_arm_set` fallback when it does not.
- **Aircraft** on every other car wave: helicopter crew spawned out from the
  zone, Circle & shoot or Land & rappel behaviour, max-aircraft setting and
  despawn on pilot death.
- Escalation and aircraft telemetry and a war-end aircraft summary.
- Vendored Kerosene World API header, `tools/vendor-header.ps1`,
  `tools/package.ps1`, MIT LICENSE and release notes in the README.

### Fixed

- Cars and aircraft are cleaned up on every stop path alongside peds and blips.

## [0.2.3] - 2026-12-12

### Added

- **Pursue enemies** for far or idle fighters, in Squad or Individual mode, with
  an engage range, lateral spread, re-targeting, cooldown and failure tracking.
- **Spawn centring** checks: each batch logs its real centroid and spread, and
  stacked spawns are counted.

### Fixed

- Car driver gate: the first drive order waits until a live driver is seated.
- Car drive recovery: re-issues normal, rush and avoid orders when stalled, then
  gives up after a timeout.
- Pursuit is skipped by stalemate pushes while a fighter is already chasing.

## [0.2.2] - 2026-12-12

### Added

- **Spawn near cover** preference, setting `KEROSENE_SPAWN_PREFER_COVER` against
  the nearest hostile faction anchor. The hint never fails a spawn and shows a
  "Needs newer Kerosene" row on an older header.

## [0.2.1] - 2026-12-12

### Added

- Per-faction angular sectors, so each faction deploys as a group in its own
  area instead of around the whole ring.
- Addon-side separation: unique query seeds, pre-jittered query centres and
  minimum spacing, with stacked-spawn telemetry.
- Sector-aware car spawns that try the faction's sector, neighbours and then
  wider angles, and reserve road nodes per wave.

## [0.2.0] - 2026-12-11

### Added

- **Vehicle reinforcement waves**: crewed cars spawn on road nodes, drive to the
  fight, unload and remain as cover. Settings for interval, cars per wave, crew
  per car, max cars alive and police cars.
- Car telemetry (spawn, driver gate, arrival, give-up, unload) and a war-end car
  summary.
- Police cars join the law faction, or a dedicated police side when the war has
  no law faction.

### Fixed

- Car crews count against the shared world-ped cap and wave room.
- Every stop path despawns cars and reports the count in the cleanup line.

## [0.1.2] - 2026-12-11

### Added

- Telemetry through Kerosene's log with the `pedwar:` prefix.
- World-ped cap handling: effective cap, wave room, skip and limit warnings.
- Batched worker spawns (at most a few peds per job, jobs re-post themselves).
- Full cleanup logging on every stop path.
- Stalemate pushes after a period without deaths.
- Distinct local model pools per faction.

### Fixed

- Dead peds are recycled for wave room after their bodies are despawned.

## [0.1.1] - 2026-12-11

### Added

- Player relations for Watching, Join faction A and Target roles, with a
  target-selection fallback on older runtimes.
- Per-ped accuracy and faction blip colours.

## [0.1.0] - 2026-12-11

### Added

- First release: a Kerosene World API faction war addon. 2-4 factions spawn in a
  ring around the player, get relationship sides, weapons and combat styles, and
  fight under Addons > Ped War.
- War zone radius, follow/fixed mode, timer/last-standing/endless end conditions,
  intensity presets, gang or gangs-vs-police formations, locals and animals.
- Foot reinforcement waves, safety caps, clean-up and saved settings.

[0.4.0]: https://github.com/atatotata/kerosene-pedwar/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/atatotata/kerosene-pedwar/compare/v0.2.3...v0.3.0
[0.2.3]: https://github.com/atatotata/kerosene-pedwar/compare/v0.2.2...v0.2.3
[0.2.2]: https://github.com/atatotata/kerosene-pedwar/compare/v0.2.1...v0.2.2
[0.2.1]: https://github.com/atatotata/kerosene-pedwar/compare/v0.2.0...v0.2.1
[0.2.0]: https://github.com/atatotata/kerosene-pedwar/compare/v0.1.2...v0.2.0
[0.1.2]: https://github.com/atatotata/kerosene-pedwar/compare/v0.1.1...v0.1.2
[0.1.1]: https://github.com/atatotata/kerosene-pedwar/compare/v0.1.0...v0.1.1
[0.1.0]: https://github.com/atatotata/kerosene-pedwar/releases/tag/v0.1.0
