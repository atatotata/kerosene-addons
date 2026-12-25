// Ped War 0.1: a Kerosene addon that stages a gang war around the player through the ABI 1.2 World API.
// Everything rides Kerosene's addon API: no ViceHook link, no direct natives. Spawns and WAITs happen in
// post_job worker jobs; the tick only reads, re-tasks and books results.
#include "kerosene_addon.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <ctime>
#include <mutex>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

// 0.5.13 perf: QueryPerformanceCounter / QueryPerformanceFrequency (kernel32.lib) declared directly instead of
// including <windows.h>, whose near/far/max/min macros and identifiers clash with this file.
struct QpcCounter {
    long long QuadPart;
};
extern "C" __declspec(dllimport) int __stdcall QueryPerformanceCounter(QpcCounter* counter);
extern "C" __declspec(dllimport) int __stdcall QueryPerformanceFrequency(QpcCounter* frequency);

// 0.5.13 perf: QueryPerformanceCounter helpers for the war tick section timing (slow-tick line in tickWar).
double g_qpcInvFreqMs = 0.0;
long long qpcNow() {
    QpcCounter c{};
    QueryPerformanceCounter(&c);
    return c.QuadPart;
}
double qpcMs(long long from, long long to) {
    if (g_qpcInvFreqMs <= 0.0) {
        QpcCounter f{};
        // 0.5.13 perf: QueryPerformanceFrequency is fixed for the process; read it once.
        g_qpcInvFreqMs = (QueryPerformanceFrequency(&f) && f.QuadPart > 0)
                             ? 1000.0 / static_cast<double>(f.QuadPart)
                             : 0.0;
    }
    if (g_qpcInvFreqMs <= 0.0) return 0.0;
    return static_cast<double>(to - from) * g_qpcInvFreqMs;
}

// 0.5.13 perf (idle ticks): adds the time since construction to *acc on scope exit, so early returns still count.
struct MsAcc {
    long long from;
    double* acc;
    explicit MsAcc(double* a) : from(qpcNow()), acc(a) {}
    ~MsAcc() {
        if (acc) *acc += qpcMs(from, qpcNow());
    }
};
// 0.5.13 perf (idle ticks): non-war path section totals for the idle slow-tick line (pedwar: tick N ms (idle): ...).
// drain= is the sum of the five queue drains; offer= and ally= include the law-scan steps timed again in scan=.
struct IdleTickMs {
    double pending = 0.0, cars = 0.0, moving = 0.0, aircraft = 0.0, transports = 0.0;
    double allyQueue = 0.0, allyPoll = 0.0, offer = 0.0, ally = 0.0, scan = 0.0, hunt = 0.0;
};
// QPC stamp of the last idle slow-tick line (monotonic, independent of g_live / war time): at most one per 10 s.
long long g_idlePerfLogAtQpc = 0;
bool g_idlePerfLogged = false;

constexpr int kMaxFactions = 4;
constexpr int kAnimalFaction = 4;
constexpr int kPoliceFaction = 5;  // own side for police cars when no law faction is in the war
constexpr int kSideCount = 6;
// 0.5.6 police truce: one extra addon-owned side per faction slot for holdout fighters (kHoldoutBase + i). With the
// six base sides that is 10 owned sides, inside Kerosene's KEROSENE_MAX_WORLD_SIDES of 16.
constexpr int kHoldoutBase = kSideCount;
constexpr int kOwnedSideCount = kSideCount + kMaxFactions;
constexpr int kSpawnBatch = 3;  // peds per post_job, so no single job deploys a whole war
constexpr int kNoSafeRunSkip = 6;  // consecutive KEROSENE_NOT_FOUND answers that skip one deployment group
constexpr int kWaveNoSafeBreak = 3;  // consecutive KEROSENE_NOT_FOUND answers that stop one reinforcement wave
constexpr double kWaveAnchorCooldownS = 90.0;  // a faction whose wave anchor had no safe place waits this long
// 0.5.13 spawn balance: every faction anchor gets two alternative anchors on the same side, pulled toward the zone
// centre (see factionAnchorAt). A faction switches to the next anchor after kNoSafeAnchorSwitch consecutive no-safe
// answers at one anchor, and the existing kNoSafeRunSkip run still skips its remaining peds, so the bounded ladder
// uses exactly that run budget (2 + 2 + 2 = 6) instead of loosening it.
constexpr int kAnchorSteps = 3;  // 0 = the normal anchor, 1 and 2 = alternatives closer to the zone centre
constexpr int kNoSafeAnchorSwitch = 2;
static_assert(kAnchorSteps * kNoSafeAnchorSwitch == kNoSafeRunSkip, "anchor ladder must fit the no-safe run budget");
constexpr float kAnchorAlt1Frac = 0.20f;  // alternative 1: 0.20 x radius ...
constexpr float kAnchorAlt1Min = 8.f;     // ... floor 8 m
constexpr float kAnchorAlt2Frac = 0.10f;  // alternative 2: 0.10 x radius ...
constexpr float kAnchorAlt2Min = 4.f;     // ... floor 4 m
constexpr float kPi = 3.14159265358979f;
constexpr double kCorpseDespawnDelay = 8.0;  // dead fighters free their world-ped slot after this many seconds
constexpr int kCoverCarCap = 4;
// empty cars kept as cover, counted apart from Max cars alive
constexpr int kVehicleHardCap = 12;
// cars + aircraft + transports + jobs: KEROSENE_MAX_WORLD_VEHICLES
constexpr int kMaxWeaponHashes = 16;
// per-hash give-failure memo, kept for the whole addon session

// joaat (the game's 32-bit name hash), used for relationship groups, blip styles and colours.
// constexpr so the group table below is built from the game's data/relationships.meta names at compile time.
constexpr uint32_t joaat(const char* text) {
    uint32_t h = 0;
    if (!text) return 0;
    for (const char* p = text; *p; ++p) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        h += uint8_t(c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

// ---- settings (saved by Kerosene) ---------------------------------------------------------------
int g_intensity = 1;
// 0 Skirmish 4v4, 1 Brawl 8v8, 2 Warzone 12v12
int g_radius = 120;
// zone radius, metres
int g_zoneMode = 0;
// 0 fixed at start, 1 follow player
int g_endCondition = 0;
// 0 timer, 1 last standing, 2 endless
int g_duration = 180;
// seconds, 60..600
int g_formation = 0;
// 0 gangs, 1 gangs vs police, 2 random
int g_factionCount = 2;
// 2..4
int g_useLocals = 0;
// local (ambient) models for gang factions
// Per-faction gender (unreleased lane): 0 Mixed, 1 Female only, 2 Male only. Slot N applies to faction N
// whatever type buildPlans() assigns it; animals (FT_ANIMAL) ignore it.
int g_factionGender[kMaxFactions] = {0, 0, 0, 0};
int g_allFactionsGender = 0;  // 0 Mixed, 1 Female only, 2 Male only; switching it sets all four slots
int g_includeAnimals = 0;  // an extra hostile animal pack
int g_combatStyle = 0;
// 0 assault, 1 stand, 2 cover
int g_waves = 0;
// reinforcement waves on/off
int g_waveInterval = 45;   // seconds, 20..120
int g_waveSize = 4;
// peds per wave, 1..8
int g_maxAliveWave = 32;   // reinforcements stop at this many alive, cap 40
int g_maxTotal = 40;
// cap on owned peds at once, own range 8..512; the effective cap is also capped by the host's world-ped limit (default 48)
int g_role = 0;
// 0 watching, 1 join faction A, 2 target
int g_keepWanted = 1;
// clear wanted while the war runs if it was 0 at start
int g_blips = 0;
// faction blips on/off
int g_spawnCover = 0;
// prefer spawn points with line-of-sight cover from the nearest enemy (0.2.2)
int g_pursue = 0;
// auto-pursuit of enemies that spawn too far or go idle (0.2.3)
int g_engageRange = 35;
// metres: stop chasing and fight inside this (20..120)
int g_pursuitMode = 0;
// 0 squad (faction picks a target), 1 individual (each fighter its own)

// Vehicle reinforcement settings (0.2, off by default).
int g_carWaves = 0;
// vehicle waves on/off
int g_carInterval = 60;
// seconds, 30..180
int g_carsPerWave = 1;
// 1..3
int g_crewPerCar = 2;
// 2..4
int g_maxCarsAlive = 3;
// 1..6
int g_policeCars = 0;
// one law car per wave

// Escalation settings (0.3.0, off by default): a timed tier ramp for weapons, vehicles and aircraft.
int g_escalation = 0;
// off/on
int g_escStepMin = 2;
// minutes per tier, 1..10
int g_escMaxTier = 4;
// 1..4
int g_escStartTier = 0;
// 0..2
int g_escUpgrade = 1;
// re-arm living fighters when the tier rises
int g_escAircraft = 0;
// send aircraft on every other car wave
int g_escMaxAir = 1;
// 1..2 aircraft at once
int g_escAirMode = 0;
// 0 Circle & shoot, 1 Land & rappel
int g_aaGangs = 1;
// 0.5.0: non-law factions put gunners on incoming aircraft

// Ambient recruits (0.5.0, core): adopt nearby gang/law peds into the war. 0 turns it off; the cap is the only
// off switch otherwise. A radius of 0 follows the zone radius.
int g_ambientRecruits = 12;  // 0..24
int g_recruitRadius = 0;
// 50..300; 0 = zone radius

// Police truce (0.5.6, off by default): in every formation, enough ambient police in the zone make the gangs
// pause while a share of each gang keeps fighting; law war factions act as police and never roll holdouts.
// Snapshotted at startWar, so changes take effect next war.
int g_policeTruce = 0;
// off/on
int g_policeNeededIdx = 2;  // 0..4 -> 1, 2, 4, 6, 8 ambient police in the area (default index 2 = 4)
int g_truceHoldoutIdx = 2;  // 0..3 -> 0, 10, 25, 40 % holdouts per gang
// 0.5.10: "1 police" added at index 0, shifting the old choices up by one. values.ini saves the list index, so a
// "Police needed" value saved by 0.5.9 or earlier (0..3 -> 2, 4, 6, 8) now selects the next-lower count (0 -> 1,
// 1 -> 2, 2 -> 4, 3 -> 6; old index 0 = 2 now means 1). Accepted for this development build; the default stays 4.
const int kPoliceNeededChoices[5] = {1, 2, 4, 6, 8};
const int kTruceHoldoutChoices[4] = {0, 10, 25, 40};
// 0.5.13 truce area: radius around the zone centre used to detect, adopt and keep truce police. The effective
// radius is max(g_radius, this), so it is never smaller than the warzone; 0 = Warzone only. Snapshotted at startWar.
int g_truceAreaIdx = 2;
// 0..3 -> Warzone only, 100 m, 200 m, 300 m (default 200 m)
const int kTruceAreaChoices[4] = {0, 100, 200, 300};

// Moving war (0.5.7, off by default): rolling road skirmishes while the player drives in Follow-player mode.
// Snapshotted at startWar, so changes take effect next war.
int g_movingWar = 0;
// off/on
int g_movingSpacingIdx = 1;   // 0..2 -> 15, 20, 30 s
int g_movingLeadIdx = 1;
// 0..2 -> 140, 180, 220 m
const int kMovingSpacingChoices[3] = {15, 20, 30};
const int kMovingLeadChoices[3] = {140, 180, 220};

// Wanted backup + vehicle busters (0.5.8, off by default): in a gang-vs-gang war, police that come for the player
// while wanted are adopted as backup targets and partner gangs (and their busters) turn on them. Snapshotted at
// startWar, so changes take effect next war.
int g_wantedBackup = 0;
// off/on
int g_backupRadiusIdx = 1;   // 0..2 -> 150, 200, 250 m
int g_bustersIdx = 1;
// 0..2 -> 0, 25, 50 % of partner gang fighters are vehicle busters
const int kBackupRadiusChoices[3] = {150, 200, 250};
const int kBusterChoices[3] = {0, 25, 50};

// Transport reinforcements (0.4.0, off by default): boats, paradrops, plane landings and trains replace the
// occasional car wave. g_trMode: 0 Auto (terrain), 1 Cars only, 2 Mixed.
int g_trBoatWaves = 0;
int g_trDropWaves = 0;
int g_trPlaneWaves = 0;
int g_trTrainWaves = 0;
int g_trMode = 0;

// Finite ammo (0.5.5): capped rounds per fighter via ped_ammo_set (ABI 1.3, off/fallback when the running
// Kerosene lacks it). Budget list index -> rounds; g_ammoEmpty: 0 melee, 1 retreat to anchor, 2 resupply at anchor.
int g_finiteAmmo = 0;
int g_ammoBudgetIdx = 1;  // 120
int g_ammoEmpty = 0;

// ---- model sets ---------------------------------------------------------------------------------
// Model keys are the low 64 bits of MurmurHash3_x64_128 of the lower-case model name, the same key the
// game uses. Kerosene's own ped catalogue is not exposed to addons, so the names are picked from it.
const char* const kKingfishers[] = {"g_m_m_kingfishers_00", "g_m_m_kingfishers_grd_00",
                                    "g_m_m_kingfishers_ldr_00", "g_f_m_kingfishers_00"};
const char* const kSan4San[] = {"g_m_m_san4san_00", "g_m_m_san4san_grd_00", "g_m_m_san4san_ldr_00",
                                "g_m_m_san4san_cooks_00", "g_f_m_san4san_00"};
const char* const kM7Mara[] = {"g_m_m_m7mara_00", "g_m_m_m7mara_01", "g_m_m_m7mara_grd_00",
                               "g_m_m_m7mara_ldr_00", "g_f_m_m7mara_00"};
const char* const kPolillanegra[] = {"g_m_m_polillanegra_00", "g_m_m_polillanegra_01",
                                     "g_m_m_polillanegra_02", "g_m_m_polillanegra_grd_00",
                                     "g_m_m_polillanegra_ldr_00", "g_f_m_polillanegra_00"};
const char* const kGuardia[] = {"g_m_m_guardia_00", "g_m_m_guardia_grd_00", "g_m_m_guardia_ldr_00",
                                "g_f_m_guardia_00"};
const char* const kItalianMafia[] = {"g_m_m_italian_mafia_00", "g_m_m_italian_mafia_01",
                                     "g_m_m_italian_mafia_02"};
const char* const kCashCity[] = {"g_m_m_cashcity_00", "g_f_m_cashcity_00"};
const char* const kKoltAndAssoc[] = {"g_m_m_koltandassoc_00", "g_m_m_koltandassoc_grd_00",
                                     "g_m_m_koltandassoc_ldr_00", "g_f_m_koltandassoc_00"};
const char* const kFinalChapter[] = {"g_m_m_finalchapter_00", "g_m_m_finalchapter_grd_00",
                                     "g_m_m_finalchapter_ldr_00", "g_f_m_finalchapter_00"};

struct ModelSet {
    const char* label;
    const char* const* models;
    int count;
};
const ModelSet kGangSets[] = {
    {"Kingfishers", kKingfishers, 4},   {"San4San", kSan4San, 5},
    {"M7 Mara", kM7Mara, 5},            {"Polillanegra", kPolillanegra, 6},
    {"Guardia", kGuardia, 4},           {"Italian Mafia", kItalianMafia, 3},
    {"Cash City", kCashCity, 2},        {"Kolt & Associates", kKoltAndAssoc, 4},
    {"Final Chapter", kFinalChapter, 4},
};
constexpr int kGangSetCount = int(sizeof(kGangSets) / sizeof(kGangSets[0]));

const char* const kPoliceModels[] = {"s_m_x_aa_armoredswat_00", "s_m_x_aa_lightarmoredswat_00",
                                     "s_m_x_kc_policeambient_00", "s_m_x_bv_policeambient_00",
                                     "s_m_x_lc_policeambient_00", "s_f_x_vb_policeambient_00"};
// Female-only law pool (unreleased lane): the existing vb entry plus the other *_policeambient_00 variants
// from peds.txt "Police & Law". No s_f_*_swat exists in the catalogue, so female SWAT crew is not offered.
const char* const kPoliceFemaleModels[] = {"s_f_x_vb_policeambient_00", "s_f_x_kc_policeambient_00",
                                           "s_f_x_bv_policeambient_00", "s_f_x_lc_policeambient_00",
                                           "s_f_x_ca_policeambient_00", "s_f_x_ha_policeambient_00",
                                           "s_f_x_lx_policeambient_00", "s_f_x_mc_policeambient_00",
                                           "s_f_x_pg_policeambient_00", "s_f_x_wb_policeambient_00"};
constexpr int kPoliceFemaleCount = int(sizeof(kPoliceFemaleModels) / sizeof(kPoliceFemaleModels[0]));
// 0.5.9: broader law recognition. Kerosene's ESP labels peds from four peds.txt categories "Police" ("Police &
// Law", "SWAT & Tactical", "Military & Coast Guard", "Security & Guards"), but KeroPedInfoV1.category is
// KEROSENE_CATEGORY_LAW only for "Police & Law" (the others are OTHER). The three remaining categories are
// listed here by model name exactly as they appear in Kerosene's peds.txt (19 SWAT & Tactical, 16 Military &
// Coast Guard, 29 Security & Guards = 64 names) and matched against info.model with modelKey(), the same way
// the gang fallback table works. None of these names overlaps kGangSets/kLocalModels or another peds.txt
// category, and "Police & Law" keeps being recognised through category LAW. isLawPed() (recruits block) is the
// single predicate built on these tables.
const char* const kLawSwatModels[] = {
    "s_m_x_aa_armoredswat_00", "s_m_x_aa_lightarmoredswat_00", "s_m_x_bv_tacticallight_00",
    "s_m_x_ca_tacticalheavy_00", "s_m_x_ca_tacticallight_00", "s_m_x_kc_tacticalheavy_00",
    "s_m_x_kc_tacticallight_00", "s_m_x_lc_tacticalheavy_00", "s_m_x_lc_tacticallight_00",
    "s_m_x_lx_policelighttactical_00", "s_m_x_lx_tacticalheavy_00", "s_m_x_mc_tacticalheavy_00",
    "s_m_x_mc_tacticallight_00", "s_m_x_pg_tacticallight_00", "s_m_x_vb_tacticallight_00",
    "s_m_x_vc_tacticallight_00", "s_m_x_vd_policeairporttacticallight_00", "s_m_x_vd_tacticalheavy_00",
    "s_m_x_vd_tacticallight_00",
};
const char* const kLawMilitaryModels[] = {
    "m_coa_helis_m_00", "m_coa_helis_m_01", "m_coa_raid_m_01", "m_rob_boat_m_02", "s_f_x_aa_coastguard_00",
    "s_m_x_aa_coastguard_00", "s_m_x_aa_coastguardboat_00", "s_m_x_aa_coastguardtacticalheavy_00",
    "s_m_x_aa_coastguardtacticallight_00", "s_m_x_aa_elitecoastguard_00", "s_m_x_aa_elitecoastguardheavy_00",
    "s_m_x_aa_elitecoastguardlight_00", "s_m_x_aa_navycasual_00", "s_m_x_aa_navycombat_00",
    "s_m_x_aa_navypilot_00", "s_m_x_kl_navydressuniform_00",
};
const char* const kLawSecurityModels[] = {
    "g_m_m_penthouse_security_00", "g_m_m_penthouse_security_01", "m_clb_party_m_01", "s_f_m_prison_guard_00",
    "s_f_x_aa_privatesecurityhighend_00", "s_f_x_aa_securityguard_00", "s_f_x_aa_securityguardbank_00",
    "s_f_x_aa_securityguardprison_00", "s_f_x_aa_securityguardwarehouse_00", "s_f_x_di_privatesecurity_00",
    "s_m_m_aa_bouncerhigh_00", "s_m_m_guard_prison_00", "s_m_x_aa_bouncerlow_00", "s_m_x_aa_lplsecurity_00",
    "s_m_x_aa_privatesecurityhigh_00", "s_m_x_aa_privatesecurityhighend_00", "s_m_x_aa_securityguard_00",
    "s_m_x_aa_securityguardbank_00", "s_m_x_aa_securityguardgolfmarshal_00", "s_m_x_aa_securityguardprison_00",
    "s_m_x_aa_securityguardwarehouse_00", "s_m_x_aa_securityguardzoo_00", "s_m_x_aa_sprunksecurity_00",
    "s_m_x_cellerica_security", "s_m_x_cellerica_security_01", "s_m_x_di_privatesecurity_00",
    "s_m_x_privatesecuritybodyguard_00", "s_m_x_yh_yhotelstaffsecurityexterior_00",
    "s_m_x_yh_yhotelstaffsecurityinterior_00",
};
const char* const kLocalModels[] = {"a_m_m_myways_00", "a_m_o_aa_genpopcuban_mixed_mixed_mid_00",
                                    "a_m_o_aa_genpopretireecasual_mixed_mixed_mid_00",
                                    "a_m_m_aa_touristhigh_mixed_mixed_high_00"};
// Female-only locals pool (unreleased lane): the a_f_* twins of the four kLocalModels entries (peds.txt
// "Ambient Female"), plus two more general-population a_f_* for variety when a war has several local factions.
const char* const kLocalFemaleModels[] = {"a_f_m_aa_touristhigh_mixed_mixed_high_00",
                                          "a_f_o_aa_genpopcuban_mixed_mixed_mid_00",
                                          "a_f_o_aa_genpopretireecasual_mixed_mixed_mid_00",
                                          "a_f_m_aa_corporate_formal_mixed_high_00",
                                          "a_f_x_aa_genpop_casual_mixed_mid_00",
                                          "a_f_x_aa_genpoppatriots_casual_mixed_mid_00"};
constexpr int kLocalFemaleCount = int(sizeof(kLocalFemaleModels) / sizeof(kLocalFemaleModels[0]));
// Male-only locals pool (unreleased lane): the male half of the mixed kLocalModels set.
const char* const kLocalMaleModels[] = {"a_m_m_myways_00", "a_m_m_aa_touristhigh_mixed_mixed_high_00"};
constexpr int kLocalMaleCount = int(sizeof(kLocalMaleModels) / sizeof(kLocalMaleModels[0]));
// Female-only gang pools (unreleased lane): each gang flavour in kGangSets already ships one g_f_m_* model in
// its mixed set (see the k* arrays above); Italian Mafia has none in peds.txt, so it falls back to the generic
// female gang set kGenericFemaleGangs (the other flavours' g_f_m_* models). g_f_m_fap_02 is included there too.
// Male-only gang pools are simply the mixed sets minus their g_f_m_* entry (see filterModels below).
const char* const kGenericFemaleGangs[] = {"g_f_m_cashcity_00", "g_f_m_finalchapter_00", "g_f_m_guardia_00",
                                           "g_f_m_kingfishers_00", "g_f_m_koltandassoc_00", "g_f_m_m7mara_00",
                                           "g_f_m_polillanegra_00", "g_f_m_san4san_00", "g_f_m_fap_02"};
constexpr int kGenericFemaleGangCount = int(sizeof(kGenericFemaleGangs) / sizeof(kGenericFemaleGangs[0]));
constexpr int kLocalModelCount = int(sizeof(kLocalModels) / sizeof(kLocalModels[0]));
// Per-faction model pools for "Use locals": each local faction gets a distinct subset of the ambient models,
// with its own gang set mixed in if there are fewer local models than factions. Sized for locals + a full set.
constexpr int kLocalPoolMax = kLocalModelCount + 6;
const char* g_localPool[kMaxFactions][kLocalPoolMax];
const char* const kAnimalModels[] = {"crm_coyote_m_00", "crm_bobcat_florida_m_00",
                                     "crm_boar_wild_m_00", "crm_bear_blackamerican_m_00"};

// Vehicle wave models by faction type. tierCarTable() picks the tier's list; pickCarWaveModel() picks the
// car-wave list (tierCarTable plus the 0.5.13 T4 gang armoured table and its fallback); names come from Kerosene's
// vehicles.txt catalogue and are hashed with the same 64-bit model key as the ped models (law lowline =
// 0xE72C86983FEF4C16).
enum FactionType { FT_GANG = 0, FT_LAW = 1, FT_LOCAL = 2, FT_ANIMAL = 3 };

struct FactionPlan {
    int type = FT_GANG;
    int camp = 0;
    const char* label = "";
    const char* const* models = nullptr;
    int modelCount = 0;
    int count = 0;
    int gender = 0;  // 0 Mixed, 1 Female only, 2 Male only (animals: always 0)
};
FactionPlan g_plans[kMaxFactions];
int g_planCount = 0;
FactionPlan g_animalPlan;

// ---- World API / addon state --------------------------------------------------------------------
const KeroseneApiV1* g_api = nullptr;
// ---- 0.5.13-dev perf spread: shared per-tick ped_info budget ---------------------------------------------
// Every spread pass draws from ONE budget of host ped_info calls per UI tick, in call order (poll first, then
// the timed scan/check/adopt steps and configure, then in the untimed work holds/gang accuracy, then aircraft).
// The per-pass caps below are MAXIMA a pass may take from the budget per tick; they are not reserved slots:
// each pass takes only what is still left when its turn comes and may get fewer (or none) if earlier work
// used the budget. The capped passes add up to 22 of the 24:
//   poll 6 + aircraft driver watch 2 (shared per tick)    =  8
//   truce scan/check/adopt 6                               = 14  (while a truce job runs)
//   wanted adoption scan 5                                 = 19  (while a wanted job runs; no truce active)
//   recruit scan 2                                         = 21  (while a recruit job runs)
//   aircraft crew reads 1 (shared across aircraft)         = 22
//   retarget hold position reads + gang accuracy boost     = only the 2 left (hold without budget deferred)
// Aircraft reads are NOT reserved: updateAircraft runs after the timed passes, holds and accuracy, and takes
// only what is left (at most 1 crew seat read and 2 driver watch reads per tick in total), so the "about 4
// reads a second per aircraft" crew cadence and the 1 Hz driver watch hold only on ticks where leftover budget
// reaches them; a busy tick simply has no aircraft read. A new fighter blocked by the queue waits for
// configureStep (2 per tick, no ped_info): "one to six ticks" is for ordinary 3-fighter waves, a queue of N
// takes ceil(N/2) ticks. NOT every UI-fiber ped_info call is on this budget (see below).
// The 0.5 s priority-poll / 2 s idle-poll intervals are targets that hold only for modest counts: poll capacity
// is 6 reads/tick = 180/s at 30 fps and 120/s at 20 fps (minus the idle read reserved while one is due). A
// 68-priority war at 30 fps fits (136/s priority + 34/s idle <= 180/s); 70 priority + 10 idle at 20 fps needs
// about 150/s, over capacity, so due fighters queue oldest-first and each is polled slightly later than its
// target (around 0.6 s instead of 0.5 s), never skipped. Scans progress at their cap (truce 128 handles at
// 6/tick = 22 ticks; wanted 128 at 5/tick = 26 ticks; recruit 64 at 2/tick = 32 ticks) when they get their cap
// each tick, longer on ticks where poll or another job used the shared budget, and land in bounded work per
// tick either way. Scans use handle-only peds_near lists (nearHandles) and read fresh info from the budget;
// only findPlayer's old fallback nearSnapshot (up to 16 handles) still reads ped_info directly.
// UI-fiber ped_info calls that do NOT draw from this budget: Manhunt (huntTargetPos/huntTargetHealth/
// manhuntOne), the player read fallback in findPlayer (nearSnapshot 16 handles), car drain/convert/watch/
// update, aircraft drain/rappel/seat-gun alive check, transport crew convert/update, moving-skirmish
// convert/update, anti-air gunner drop, the stopWar summary, and the ally scan/offer probe (existing
// kAllyScanInfoPerTick = 6/tick). Those keep their own budgets or are single/rare calls; this budget bounds
// only the spread passes above and the war tick's regular work. Worker-fiber calls are not UI ticks.
constexpr int kPedInfoBudgetPerTick = 24;
constexpr int kPollBudgetPerTick = 6;
constexpr int kTruceBudgetPerTick = 6;
constexpr int kWantedBudgetPerTick = 5;
constexpr int kRecruitBudgetPerTick = 2;
constexpr int kAircraftCrewBudgetPerTick = 1;
constexpr int kAircraftWatchBudgetPerTick = 2;
constexpr int kConfigurePerTick = 2;   // newly spawned fighters configured per tick (not ped_info, still spread)
constexpr int kRetargetOrdersPerTick = 8;  // fighter orders issued per tick by the spread retarget pass
int g_pedInfoBudgetLeft = 0;
// UI-fiber call counter for this tick (the timing summary logs its average and worst). Only the UI fiber
// runs the tick, so a thread_local flag keeps worker-fiber host calls out of the count without atomics on
// the hot path of every ped_info call.
thread_local bool tlPedInfoCounting = false;
int g_pedInfoTickCalls = 0;
inline int32_t hostPedInfo(const KeroHandle& h, KeroPedInfoV1* info) {
    if (tlPedInfoCounting) ++g_pedInfoTickCalls;
    return g_api->ped_info(g_api->context, h, info);
}
inline bool pedInfoBudgetTake() {
    if (g_pedInfoBudgetLeft <= 0) return false;
    --g_pedInfoBudgetLeft;
    return true;
}
inline void pedInfoBudgetReset() {
    g_pedInfoBudgetLeft = kPedInfoBudgetPerTick;
    g_pedInfoTickCalls = 0;
}
// 0.5.13-dev perf spread: UI-tick clock for polling schedules. g_elapsed only advances inside tickWar and
// restarts at 0 on war start, so it cannot order polls outside a war (idle ally assist) or across wars;
// g_uiNow advances by dt on every UI tick in the outer tick lambda.
double g_uiNow = 0.0;
// Ambience follows: when the zone centre drifts slowly (Follow mode, a car) a stepped scan keeps its own
// snapshot centre and continues; it is abandoned only when the live centre jumps beyond this distance from
// the scan centre (at least 80 m or 3/4 of the scan radius), where the old disc no longer overlaps the peds
// nearest to the new centre. Freshness at the new centre comes from the next scan.
inline float scanDriftLimit(float radius) {
    const float q = radius * 0.75f;
    return q > 80.f ? q : 80.f;
}
bool g_world = false;
std::atomic<bool> g_live{false};
std::atomic<bool> g_cancelSpawn{false};
std::atomic<bool> g_spawnFailed{false};
std::atomic<bool> g_spawnNoSafe{false};  // why g_spawnFailed was raised: no safe place, not a model/other failure
std::atomic<unsigned> g_noSafeDeployMask{0};  // sides with zero spawned peds whose deployment group hit no-safe answers
std::atomic<double> g_waveAnchorCooldownUntil[kMaxFactions]{};  // per faction; reset in startWar
std::atomic<unsigned> g_warEpoch{0};

KeroMenu g_root = 0, g_zoneMenu = 0, g_factionsMenu = 0, g_reinfMenu = 0, g_youMenu = 0, g_safetyMenu = 0;
KeroMenu g_combatMenu = 0;
KeroMenu g_escMenu = 0;
KeroMenu g_trMenu = 0;
KeroMenu g_allyMenu = 0;  // 0.5.13 ally assist (player-defence standoff)
KeroMenu g_policeMenu = 0;  // 0.5.13 menu layout: Police (truce + wanted backup)
KeroItem g_startItem = 0;

uint32_t g_sides[kSideCount] = {0, 0, 0, 0, 0};
uint32_t g_holdoutSides[kMaxFactions] = {0, 0, 0, 0};  // 0.5.6 police truce: per-gang holdout sides
bool g_sidesMade = false;

struct Fighter {
    KeroHandle h;
    int faction = 0;
    int type = 0;
    // FT_* of the owning faction, for tier loadouts
    bool animal = false;
    bool alive = true;
    bool configured = false;
    bool despawned = false;
    double deadSince = -1.0;
    int accuracy = -1;
    bool accuracyBoosted = false;  // 0.5.13 gear accuracy: already given the tier-4 gang accuracy (on success only)
    int accuracyBoostTries = 0;    // 0.5.13 gear accuracy: failed ped_accuracy attempts from the mid-war sweep
    int blip = 0;
    float hp = 0.f;
    KeroVec3 pos{};
    bool inVehicle = false;
    // read from ped_info each poll
    // 0.5.12 staggered polling: IN_COMBAT from the last ped_info snapshot (priority polling) and the g_elapsed
    // stamp of the last refresh.
    bool inCombat = false;
    double lastPolled = -1e9;
    double lastActivity = 0.0; // last HP drop or nearby death: 8 s idle detection for pursuit (0.2.3)
    bool pursuing = false;
    // ordered to close the distance this pursuit tick; stalemate push skips these
    int spawnPosIndex = -1;
    // slot in g_usedSpawnPositions, so a dead ped's old point stops blocking a spawn
    // 0.5.0 ambient recruits: adopted peds we did not spawn.
    bool recruit = false;
    bool adopted = false;
    // ped_adopt succeeded
    uint32_t homeSide = 0;
    // restored on release in the no-adopt fallback
    uint64_t model = 0;
    int recruitNo = 0;
    // 0.5.3: per-war sequence number for log lines (stable across releases)
    bool aaRole = false;
    // 0.5.0: assigned to a non-law anti-air crew
    // 0.5.6 police truce: truceCop = adopted ambient law ped policing a truce (never despawned); holdout = gang
    // fighter on its faction's holdout side while the truce runs.
    bool truceCop = false;
    int zoneMiss = 0;
    // 0.5.9 M1: consecutive 1 Hz zone scans that did not find this truce cop
    bool holdout = false;
    bool holdoutRolled = false;  // 0.5.13 review 1: spawnOne already rolled the truce holdout and set the side
    // 0.5.8 wanted backup: wantedCop = adopted ambient law ped that came for the wanted player (never despawned);
    // buster = this gang fighter was rolled as a vehicle buster (anti-vehicle launcher), busterArmed = queued.
    bool wantedCop = false;
    bool buster = false;
    bool busterArmed = false;
    // 0.5.5 finite ammo: finite = ped_ammo_set FINITE was applied; emptyAction=-1 not empty yet, else 0/1/2.
    bool ammoFinite = false;
    int ammoEmptyAction = -1;
    double ammoEmptyAt = 0.0;   // resupply: when the empty was first handled
    double ammoLastCheck = -1e9;
    // 0.5.5 review: the worker reports melee/resupply outcomes back (AmmoJobResult); the UI fiber clears these flags and
// decides on a retry. ammoResupplyPending = item in flight; ammoResupplyCounting = the worker's resupply worked,
// count it (g_ammoResupplied) when a read sees rounds again.
bool ammoResupplyPending = false;
bool ammoResupplyCounting = false;
    bool ammoMeleeGiven = false;
    // melee mode: the proven melee weapon give went through after the strip
bool ammoMeleePending = false;
// melee bat give queued on the worker, result not back yet
bool ammoMeleeRetry = false;
// the bat give failed once: retry it on a later pass
bool ammoMeleeSidearm = false;
// melee mode: the sidearm was re-given and tracked once (do not loop it)
int ammoMeleeTries = 0;
// bat give attempts queued this empty episode
    // 0.5.12 no-weapon fallback (current state, not history): meleeFallback = the worker positively found nothing
    // in hand after arming and gave the Baseball Bat (equipped; bat-only, pinned Assault); unarmed = positively
    // nothing in hand and the bat give failed too (the fighter is walked to its target instead). Both are cleared
    // again when a real gun is found (rounds in hand again, or an arm step reports WPN_ARMED). A flag-only "not
    // armed" read never sets either flag (unknown, normal fight orders stay).
    bool meleeFallback = false;
    bool unarmed = false;
    // 0.5.13 (A): hash of the primary gun the last give loadout handed this fighter (0 = unknown). The finite
    // tracker can be read by hash while the gun is holstered (ped_ammo_get with an explicit hash), so a ped that
    // merely put its gun away is not mistaken for an empty-handed one.
    uint32_t gunHash = 0;
    // 0.5.13 lane 1 fix: set while an upgrade LANDED but the immediate weapon-0 read did not show it in hand;
    // the delayed ARM_EQUIP_CHECK (~1 s) owns the confirm until its result arrives or the deadline passes. The
    // budgeted no-weapon repair stays off in that short window so a slow equip is not answered with a loadout give.
    uint32_t upgradeEquipHash = 0;
    double upgradeEquipDeadline = 0.0;
    bool truceGoTo = false;  // 0.5.13: one own-position ped_go_to already issued this truce (old-target precaution)
    // 0.5.13 wanted alliance: orderedPlayer = the last fight order retargetAll gave this fighter was the player,
    // so a hold order is due once the player stops being a valid target; playerFixUntil = cooldown before the
    // hostile-to-player probe corrects this fighter again.
    bool orderedPlayer = false;
    // 0.5.13 ABI 1.15: playerFixUntil = earliest next probe for a busy fighter or one inside a retaliation window
    // (4 s, checked before probing so those counts do not repeat every round-robin visit). playerBackoffUntil =
    // earliest next probe after a correction (4, 8, 16, then 30 s; also checked before probing, so a fighter who
    // keeps returning to the player cannot be reset to the 4 s step). Only a clean probe after the back-off has
    // expired resets the step. pendingReissue = clear issued, new order goes out next tick. hurtByPlayerLast = last
    // ped_hurt_by_player answer (-1 unknown), hurtCounted = hurt counted once per fighter, retaliationUntil = the one
    // 15 s non-interference window (0 = never opened; the rule rests on this value, not on the sticky flag staying 1,
    // so a host that forgets the player's damage record does not reopen the window).
    double playerFixUntil = 0.0;
    double playerBackoffUntil = 0.0;
    int playerBackoffStep = 0;
    bool pendingReissue = false;
    bool pendingAirReissue = false;  // 0.5.13 B: a corrected friendly AA gunner gets his aircraft order next tick
    int launcherEquipTotal = 0;      // 0.5.13 review 8: launcher re-equips this war (never reset by a confirmation)
    // 0.5.13 manhunt toggle: per-fighter hunt state (0 none, 1 fighting, 2 moving to target/close point, 3 searching).
    // All timers use the monotonic g_huntNow clock (never g_elapsed, which is war-only and resets at war start).
    KeroHandle huntTarget{};
    KeroHandle huntAvoid{};
    double huntAvoidUntil = 0.0;
    int huntMode = 0;
    bool huntClose = false;       // mode 2 is a close-in move (wall / not in combat), not a run at the target
    bool huntCloseUp = false;     // 0.5.13: that close-in heads for the target's real position on another floor (stairs)
    double huntOrderAt = -1e9, huntNextAt = -1e9, huntBestAt = 0.0, huntSearchAt = 0.0;
    KeroVec3 huntGoal{}, huntLastPos{}, huntTargetLast{};
    float huntBestDist = 0.f, huntDist = 0.f;
    int huntStuck = 0;
    int huntSearchStep = 0;       // next search point, so a finished search never repeats the same spot
    double huntStillAt = 0.0;     // last time he moved 3 m while in fight mode
    // 0.5.13 idle-in-combat: a mode 1 hunter flagged IN_COMBAT who barely moves over a window and shows no sign of
    // fighting (see huntIdleCheck). huntIdleActs and huntIdleCoolUntil are per ped per hunt (war / ally call) and
    // survive a momentary exclusion (huntResetOrders); the target fields reset when the target changes.
    bool huntIdle = false;          // currently flagged idle-in-combat (window expired without evidence)
    bool huntIdleSwitch = false;    // next target pick prefers a similar height (set by an idle target switch)
    bool huntIdleTrack = false;     // short window armed: tracked gun read in hand at the last sample
    double huntIdleStart = 0.0;     // window start on g_huntNow (0 = no window yet)
    double huntIdleSampleAt = 0.0;  // last rounds / in-hand / target health sample of this window
    double huntIdleCoolUntil = 0.0; // earliest next idle action (close-in / target switch)
    KeroVec3 huntIdlePos{}, huntIdleTgtPos{};  // own position and target position at window start
    int huntIdleWeak = 0;           // weak-evidence resets (target health drop / target moved) used in this window
    int huntIdleRounds = -1;        // last tracked rounds read of this window (-1 = unknown / not tracked / not in hand)
    int huntIdleTgtHp = -1;         // last target health read of this window (-1 = unknown)
    int huntIdleActs = 0;           // full-rate idle actions (close-ins + target switches) this hunt for this ped
    int huntIdleTargetActs = 0;     // close-ins spent on the current target
    double pendingReissueAt = -1.0;  // 0.5.13 review 2: g_elapsed when pendingReissue was set (issue only later)
    int hurtByPlayerLast = -1;
    bool hurtCounted = false;
    double retaliationUntil = 0.0;
    // 0.5.13 review g: diagnostics for the hostile-to-player probe and creation order tracking.
    int spawnKind = 0;
    // 0 wave, 1 car, 2 air, 3 transport, 5 moving, 4 recruit, 6 truce cop, 7 wanted cop, 8 animal
    double spawnAt = 0.0;
    // g_elapsed when configureFighter first configured this fighter
    int hostileFixes = 0;
    // correction attempts for targeting the player while friendly (0 = never detected)
    int forgetRetries = 0;   // ped_forget_player BAD_ARG (unsafe moment) retries for the current correction
    // 0.5.13 ally assist: a locally called ally Fighter (own side, never recruited/relocated/ordered by the war passes).
    bool allyAssist = false;
    int allyIdx = -1;  // ally spawn attempt index (0.5.13 breadcrumbs)
    uint32_t allySide = 0;
    // 0.5.13 final review M-B: repair budget for automatic no-weapon gun handouts (maybeQueueRepair): episodes
    // used, earliest time the next episode may be queued (exponential back-off), and the stop flag set when the
    // episode cap is reached. Reset only when the periodic read finds weapon 0 in hand with rounds again.
    int repairEpisodes = 0;
    double repairNextAt = 0.0;
    bool repairExhausted = false;
    // 0.5.13 launcher targeting: launcherHash = the launcher this fighter's role relies on (anti-air gunner or
    // vehicle buster), set only when the arm job confirmed the give landed (0 = no launcher confirmed). gunHash
    // mirrors it while the launcher is the tracked gun; the launcher is tracked by its explicit hash.
    uint32_t launcherHash = 0;
    bool launcherArmTried = false;
    // launcher arm job result came back (launcherHash 0 from then = no launcher)
    bool launcherInHand = false;
    // last launcher check found the launcher tracked and in hand
    bool launcherEquipPending = false;  // worker re-equip of the launcher queued, result not back yet
    // 0.5.13 ammo sprint: state of the empty-gun run back to the anchor so the ped_go_to order is only re-issued
    // when the anchor moved, the fighter is not making progress, or after a refresh interval (ammoRunAt < 0 = none).
    double ammoRunAt = -1e9;
    KeroVec3 ammoRunTo{};
    float ammoRunStartDist = 0.f;
    double launcherEquipAt = -1e9;  // last launcher re-equip order (retry spacing)
    // 0.5.13 review B1: launcher re-equip attempts spent in this role assignment (bounded, reset only by a
    // confirmed in-hand read); no new launcher role is assigned before launcherCooldownUntil (just failed or
    // ended, restoring the normal loadout); resupplyTrackFails bounds launcher resupplies whose tracking failed.
    int launcherGives = 0;
    double launcherCooldownUntil = 0.0;
    int resupplyTrackFails = 0;
    int launcherFails = 0;
    // 0.5.13 review M1: failed launcher roles this war (2 = never an AA gunner again)
    int launcherSavedRounds = -1;  // 0.5.13 review M2: tracked rounds of the gun held before the launcher role (-1 none)
    // 0.5.13 review B3: arm-queue seq of the launcher role (results with an older seq are provably stale).
    unsigned launcherRoleSeq = 0;
};
int launcherBudget();  // 0.5.13: launcher rounds (max(3, budget/12)); defined with the anti-air block

std::vector<Fighter> g_fighters;
void cleanupNow(std::vector<Fighter>& list);  // defined after the spawn jobs; relocatePass reclaims before it
void resetSpreadJobs();  // 0.5.13-dev perf spread: abandon every stepped scan/order/configure job (war stop/start)
int carCrewPending();
int airCrewPending();
int transportCrewPending();
int movingCrewPending();
int trucePoliceAlive();
float truceAreaRadius();  // 0.5.13: max(live g_radius, Truce area setting), never smaller than the warzone
int truceReserveSlots(int cap);  // 0.5.13 M2/B: ped slots held back from our spawns for truce police + wanted cops
void reserveSplit(int cap, int& truceSlots, int& wantedSlots);  // 0.5.13 B: the truce / wanted-cop parts of that
int wantedCopsAlive();
bool wantedAssistFaction(int faction);
int wantedReserveWant();  // 0.5.13 B
int totalWorldVehicles();  // 0.5.13 (C): boat-fallback budget check
const int kWantedReserveCops = 2;  // 0.5.13 B: wanted-cop slots held back while backup can adopt
bool findPlayer(KeroHandle* out);
float nearestEnemyDistance(const Fighter& f, int* factionOut = nullptr);
KeroHandle chooseTarget(const Fighter& f, bool withPlayer);  // defined with retargetAll
void retargetAll();  // 0.5.13 review M3: updateAntiAir re-tasks released gunners right away
void retargetAllDeferred();  // 0.5.13-dev perf follow-up: restart after a running pass (periodic 3 s tick) or now
Fighter* findFighterByHandle(const KeroHandle& h);  // 0.5.13-dev perf spread: stepped jobs look fighters up by handle
void retargetStep();  // 0.5.13-dev perf spread: one budgeted step of the spread retarget pass
int clearFighterTasks(Fighter& f, bool playerAlive);  // 0.5.13 ABI 1.15: ped_forget_player/ped_clear_tasks wrapper (non-const: forget OK resets hurtByPlayerLast)
bool hasForgetPlayerApi();  // 0.5.13 ABI 1.15: ped_forget_player present (once-per-war API line reads it)
bool retaliationWindowOpen(const Fighter& f);  // 0.5.13 review 6: open non-alliance retaliation window on foot
bool isPartnerFaction(int i);  // defined with the recruit classifier; used by the truce matrix, enemy test and side helper
void releaseTruceCop(Fighter& f, const char* why, bool died);
int releaseAllTrucePolice(const char* why, bool erase = true);
void stopTruce(const char* why);
bool isPartnerFaction(int faction);
// 0.5.8 wanted backup + vehicle busters (defined with the wanted-backup block, after the police truce).
void releaseWantedCop(Fighter& f, const char* why, bool died);
int releaseAllWantedCops(const char* why, bool erase = true);
bool wantedAssistFaction(int faction);
bool backupAssistActive();
KeroHandle chooseWantedCopTarget(const Fighter& f);
bool rollingBusterFor(int faction);
void wantedPass(double sinceLast);
void refreshWantedState();  // 0.5.12: per-tick wanted state snapshot (defined with the wanted backup block)
const char* wantedStateText(char* buf, size_t n);  // 0.5.13: wanted alliance logs
void updateWantedAlliance(bool warStarting);
// 0.5.13: wanted alliance state machine (defined after wantedStateText)
bool hasPedTargetsPlayer();
// 0.5.13: ABI minor 14 ped_targets_player probe (defined with the probe)
bool pedCurrentPos(const Fighter& f, KeroVec3& out);  // 0.5.13 review f: fresh ped position for hold orders
void backupOrderPass();
std::vector<Fighter> g_pending;
std::mutex g_pendingMutex;
// Peds handed to an async cleanup job still hold their world-ped slot until that job despawns them, so budget them.
std::atomic<int> g_cleanupPending{0};

bool g_warActive = false;
double g_elapsed = 0.0;
// 0.5.13 review: separate monotonic ally-assist clock (g_elapsed resets at war start) and early declarations.
double g_allyNow = 0.0;
std::atomic<unsigned> g_allyGen{0};
std::atomic<int> g_allyInFlight{0};
int g_deaths = 0;
int g_perFaction = 8;
int g_animalCount = 0;
int g_warSerial = 0;
int g_rotation = 0;
unsigned g_rndState = 1;
KeroVec3 g_zoneCentre{};
KeroVec3 g_spawnCentre{};
float g_spawnMin = 48.f, g_spawnMax = 96.f;
KeroVec3 g_anchor[kMaxFactions];
float g_sectorAngle[kMaxFactions] = {};  // radians, one angular sector per faction, rotated per war
std::vector<KeroVec3> g_usedSpawnPositions;  // real ped positions spawned this war (addon-side separation)
std::vector<unsigned char> g_usedSpawnAlive;  // parallel: 0 once that ped died, so its old point stops counting
std::mutex g_spawnPosMutex;
std::atomic<unsigned> g_spawnSerial{0};
// Monotonic across wars: every placement query gets a fresh seed/jitter even in the second war's late waves.
std::atomic<unsigned> g_spawnQuerySerial{0};
int g_stackedSpawns = 0;
// Female-only lane: models whose spawn_ped_placed failed twice this session are never tried again. The memo
// survives war restarts (like the weapon-hash blacklist) and is cleared on addon reload (addonInit). Since
// 0.5.13-dev gear lane it also remembers tier 4 gang armoured vehicle / aircraft model names that failed to
// spawn; the name is copied so a worker context's modelName can be recorded safely.
struct ModelFail {
    char name[64] = {};
    int fails = 0;
};
constexpr int kModelFailMax = 32;
ModelFail g_modelFails[kModelFailMax];
int g_modelFailUsed = 0;
int g_modelBlacklisted = 0;
bool g_modelFailSummaryLogged = false;
bool g_genderWarnLogged[kMaxFactions] = {false, false, false, false};  // "no usable female/male model" (per faction, per session)
std::mutex g_modelFailMutex;
bool g_styleDirty = false;
KeroHandle g_player = KEROSENE_HANDLE_NONE;
bool g_havePlayer = false;

double g_pollTimer = 0.0;  // 0.5.13-dev perf spread: corpse-release cadence only (polling itself runs every tick)
double g_retargetTimer = 0.0, g_animalTimer = 0.0, g_wantedTimer = 0.0;
double g_waveTimer = 0.0, g_stalemateTimer = 0.0, g_zoneTimer = 0.0;
// 0.5.13-dev perf spread: newly spawned fighters waiting for configureFighter() (side/style/accuracy/blip), a
// few configured per tick by configureStep() instead of all of them in the drain tick.
std::deque<KeroHandle> g_configureQueue;
// 0.5.0 ambient recruit state (functions live near tickWar).
int g_recruitsAdopted = 0, g_recruitsReleased = 0, g_recruitsDied = 0;
int g_recruitsLaw = 0, g_recruitsGang = 0;
// Unique peds adopted this war, so a ped released and adopted again is not counted twice.
std::vector<KeroHandle> g_recruitAdoptedHandles;
double g_recruitTimer = 0.0, g_recruitLogTimer = -1e9;
bool g_recruitBudgetLogged = false, g_recruitLimitedLogged = false, g_recruitScanLogged = false;
bool g_recruitTruceSkipLogged = false;  // 0.5.10: "law peds left for the police truce" note, once per war
bool g_recruitLawBackupLogged = false;  // 0.5.13 M3: "law peds left for wanted backup" note, once per war
bool g_recruitSexLogged[kMaxFactions] = {false, false, false, false};  // pw-female: "skipping other-sex peds"
int g_recruitSerial = 0;
// 0.5.3: consistent recruit numbering in log lines
int g_catchUpCount = 0;
// 0.5.3: follow-mode catch-up orders since the last telemetry line
double g_catchUpTimer = 0.0;
double g_slotLogTimer = -1e9;     // 0.5.3: rate limit for "spawn still at the limit" usage logs
bool g_warEscalation = false;
// 0.5.3: escalation was on when this war started (summary is per war)
int g_warEscMaxTier = 4;
// 0.5.13 M1: Max tier snapshotted at war start (ramp cap, air waves, anti-air)
bool g_backupNoPartnerLogged = false;  // 0.5.13 M3/L1: "no partner can assist in this role" note logged this war/episode
// 0.5.5 finite ammo state: per-war snapshots + counters; polling cursor lives with the pass itself.
// 0.5.5 review: the snapshot (g_warFiniteAmmo, budget, When Empty) is the ONLY thing arm sites and the empty pass
// read; the live menu settings are copied here by startWar, so changes mid-war apply to the next war.
bool g_warFiniteAmmo = false;
int g_warAmmoBudgetIdx = 1;
int g_warAmmoEmpty = 0;
int g_ammoEmptyCount = 0, g_ammoResupplied = 0;
bool g_ammoUnavailableLogged = false;
bool g_ammoUntrackedLogged = false;  // one line per session if ped_ammo_set answers KEROSENE_UNSUPPORTED
size_t g_ammoCursor = 0;
// 0.5.6 police truce: per-war snapshot (the live menu settings are copied in startWar) and runtime state. Every
// truce transition and API call (side_relation, ped_adopt, ped_set_side, ped_release) runs on the UI fiber in tickWar.
constexpr double kTruceCooldown = 20.0;
// seconds after a truce ends before another may start
constexpr double kTruceEndHysteresis = 3.0;  // seconds with no truce police and no ambient police before it ends
constexpr float kTruceAreaReleaseMargin = 50.0f;  // 0.5.13: truce police are released beyond truce area + this
int g_warTruceArea = 0;
// 0.5.13 snapshot: extra truce area radius in metres (0 = warzone only)
bool g_warPoliceTruce = false;   // setting on and this war qualifies (a partner faction, adopt API and sides present)
// 0.5.13 M2: ped slots our own spawns leave free for truce police. Recomputed each tick from the per-war Max
// Police Needed (g_warTruceNeed) minus the truce police alive now, so adopted truce cops (which are owned
// peds) shrink the reserve while they occupy their slots. Clamped to half the cap so a tiny Max total peds
// still leaves room to spawn; 0 unless the Police truce is armed for this war.
int g_warTruceNeed = 4;
// snapshot: ambient police in the area needed to start
int g_warTruceHoldoutPct = 25;   // snapshot: holdout share per gang, percent
bool g_truceActive = false;
double g_truceTimer = 0.0;
// 1 Hz truce pass timer
double g_truceStartAt = 0.0;
double g_truceCooldownUntil = 0.0;   // war time before which no new truce may start
double g_truceNoPoliceSec = 0.0;
// continuous seconds with no living truce police and 0 ambient police
int g_truceAmbient = 0;
// 0.5.9: unadopted ambient law peds in the zone at the last scan
int g_truceAmbientFoot = 0;
// ... of those, on foot
int g_truceAmbientInVeh = 0;
// ... of those, riding in a vehicle
int g_truceAmbientPeak = 0;
// highest g_truceAmbient seen this war (war summary)
bool g_truceNoWideLogged = false;
// 0.5.13: one line per war when this Kerosene has no peds_near_wide
double g_truceWideReclaimUntil = 0.0; // 0.5.13 M3: wider reclaim line kept 15 s after a truce ends
int g_truceStarts = 0, g_trucePoliceKilled = 0, g_trucePoliceReleased = 0;
double g_truceSeconds = 0.0;
// total active truce time this war
bool g_truceRelFailLogged = false;   // non-OK side_relation result logged once per war
// One 10 s rate limiter per repetitive truce message (ped_release fail, ped_adopt fail, world-ped cap, start
// refused), so one message can never silence another. Returns true (and stamps) when the message is due.
double g_truceReleaseWarnAt = -1e9;
double g_truceAdoptWarnAt = -1e9;
double g_truceCapWarnAt = -1e9;
double g_truceStartWarnAt = -1e9;
double g_truceScanWarnAt = -1e9;
// 0.5.9: 10 s rate limiter for the ambient-law scan diagnostic
// 0.5.8 wanted backup + vehicle busters: snapshot (copied in startWar) and runtime state. Every API call
// (wanted_get, peds_near, ped_adopt, ped_release, ped_fight) runs on the UI fiber in tickWar; only the buster
// re-arm job runs on a worker (ped_give_weapon and ped_arm_set are worker-only there).
constexpr double kBackupEndDelay = 5.0;
// seconds wanted must stay 0 before the backup ends
constexpr int kBackupMaxCops = 6;
// most live wanted cops at once (ped-cap room permitting)
constexpr int kBackupScanCap = 128;
// peds_near cap for the law scan around the player
constexpr int kTruceScanCap = 128;
// peds_near cap for the 1 Hz ambient-law scan around the zone (0.5.12: moved up for the shared snapshot)
constexpr double kBackupOrderInterval = 2.0;  // seconds between partner order passes
constexpr int kBackupOrderBudget = 14;
// most ped_fight orders per order pass
constexpr int kBusterFragAmmo = 4;
constexpr int kBusterBatch = 8;
// busters per worker arm job
constexpr uint32_t kBusterLauncherHash = 0x1FEF3CBDu;  // Hauners H-AT (also in Kerosene's Heavy set)
// 0.5.3: the old 0x86F4CC1D and 0xFFE8A461 hashes are flagged IS_WEAPON_VALID in the game's weapon table
// (weapons_default.inc) but the item give never lands in HAS_PED_GOT_WEAPON in this build, so Kerosene's
// ped_give_weapon reports failure every time. Use launchers known to be giveable to peds (0x1FEF3CBD is what
// Kerosene's own Heavy set hands out); any hash that still fails is blacklisted by weaponGiveAttempt and skipped
// here, and once every candidate is blacklisted the gunner goes straight to ped_arm_set Heavy without retrying.
const uint32_t kAaLaunchers[] = {0x1FEF3CBDu, 0xBC1A27DBu};
constexpr uint32_t kBusterFragHash = 0xC24E18BFu;
// frag grenade
bool g_warWantedBackup = false;  // setting on and this war qualifies (gang-vs-gang, adopt + wanted_get present)
int g_warBackupRadius = 200;
// snapshot: scan / order radius around the player
int g_warBustersPct = 25;
// snapshot: 0, 25 or 50 % of partner gang fighters roll as vehicle busters
double g_backupTimer = 0.0;
// 1 Hz wanted pass timer
double g_backupWantedAt = -1e9;  // g_elapsed when wanted_get was last > 0
bool g_backupEpisode = false;
// assist window open (wanted > 0, or within the 5 s end delay)
double g_backupOrderTimer = 0.0;
size_t g_backupOrderCursor = 0;  // rotates the first fighter of each order pass so nobody starves the budget
int g_backupStarts = 0, g_backupCopsAdopted = 0, g_backupCopsKilled = 0, g_backupCopsReleased = 0;
int g_backupOrders = 0, g_backupBusterOrders = 0;
int g_backupBustersArmed = 0, g_backupBustersFallback = 0;
double g_backupSeconds = 0.0;
// total time the backup was active this war
int g_backupBusterCounter[kMaxFactions] = {};
// deterministic per-faction roll (4th / 2nd)
double g_backupAdoptWarnAt = -1e9, g_backupCapWarnAt = -1e9, g_backupReleaseWarnAt = -1e9;
double g_backupArmWarnAt = -1e9;
// 0.5.12 all-star wanted backup: one wanted_state_get read per tick (UI fiber), used by wantedPass, the
// keep-wanted-down check and the telemetry line. wanted/score/heat are the World API 1.11 wanted state.
constexpr double kBackupLookupMax = 8.0;  // longest a "heat still looking" keeps an open window alive on its own
struct WantedSnapshot {
    int wanted = 0;
    // wanted stars the game shows now (hollow white, flashing, grey included)
    int score = 0;
    // law wanted score (can be > 0 while wanted is still 0: crime reported, police coming)
    int heat = 0;
    // red heat stars 0..6 from the police records; -1 = not known (see looking/unsupported)
    bool looking = false;
    // heat == -1, Kerosene is looking for the records (LOOKING)
    bool unsupported = false;  // heat not available on this game build (UNSUPPORTED)
    bool state = false;
    // wanted_state_get present and answered; false = older Kerosene (wanted_get only)
};
WantedSnapshot g_wantedSnap;
bool g_backupLooking = false;
// an open backup window is being held open by a heat lookup
double g_backupLookStartAt = 0.0;   // g_elapsed when that hold began (bounded by kBackupLookupMax)
// 0.5.13 wanted alliance (core behaviour, always on, no setting): while the player has any wanted state - wanted
// stars > 0 (white/hollow/flashing), law wanted score > 0 or red heat > 0 (solid/hollow) - every partner (non-law)
// war side and its holdout side is the player's KEROSENE_REL_COMPANION and no gang order may target the player, in
// every role (Target and Join faction A included). Law sides, truce police, wanted cops and animals keep their
// normal relation. The alliance ends kWantedAllyEndDelay after the state clears (same delay as wanted backup); a
// heat LOOKING read alone never starts it and holds an active alliance at most kBackupLookupMax.
constexpr double kWantedAllyEndDelay = kBackupEndDelay;
constexpr double kPlayerRelReapplyS = 1.0;  // relations are cheap enough to re-apply once a second while a war runs
bool g_wantedAllyActive = false;
double g_wantedAllyAt = -1e9;
bool g_wantedAllyLooking = false;
double g_wantedAllyLookAt = 0.0;
double g_playerRelTimer = 0.0;
KeroHandle g_allyPlayerPed{};  // player ped the relations were last confirmed for (respawn/model change detect)
int g_allyOnCount = 0, g_allyOffCount = 0;
// 0.5.13 hostile-to-player probe (ABI minor 14 ped_targets_player): detections and corrections for the war summary.
int g_hostileDetected = 0, g_hostileCorrected = 0, g_hostileHold = 0;
int g_hostileByRole[3] = {0, 0, 0};
int g_hostileSkipped = 0;  // detections not re-tasked (vehicle, AA gunner, ammo walk-back, pending arm/resupply)
int g_hostileRecur = 0;
// corrections that did not hold: detected again after a correction
double g_hostileLogAt = -1e9;
double g_hostileBusyLogAt = -1e9;  // 0.5.13 review 4: separate throttle for the busy (relation-only) hostile lines
size_t g_hostileCursor = 0;
// 0.5.13 ABI 1.15: stronger hostile-to-player correction counters and the retaliation switch (item 5).
bool g_retaliationEnabled = true;  // one 15 s window in which the fighter who was hurt by the player is left alone
constexpr double kRetaliationWindowS = 15.0;
int g_hostileHurt = 0, g_retaliationWindows = 0, g_retaliationHeld = 0;
int g_clearOk = 0, g_clearFailed = 0, g_reissued = 0;
int g_hostileHeldOk = 0;  // corrections whose back-off expired and the next probe was clean (the correction held)
int g_forgetOk = 0, g_forgetRefused = 0, g_forgetFailed = 0;  // ped_forget_player outcomes
constexpr int kForgetUnsafeRetries = 5;  // BAD_ARG retries (1 s apart) before the ped_clear_tasks fallback + back-off
constexpr double kHostileProbeCooldownS = 4.0;  // per-fighter probe cooldown for busy / retaliation-window detections
bool g_playerLostLogged = false;
struct BusterArmCtx {
    unsigned epoch = 0;
    unsigned long jobId = 0;
    std::vector<KeroHandle> peds;
};
struct BusterArmResult {
    unsigned epoch = 0;
    unsigned long jobId = 0;
    int armed = 0;
    int fallback = 0;
    int dead = 0;  // skipped: ped gone or dead at arm time (no weapon give attempted)
    // 0.5.13 re-review low: one tracked gun per ped - the hash each buster's tracker entry now holds (the
    // launcher hash when the launcher landed, the fallback loadout hash or 0 after the Heavy fallback).
    std::vector<std::pair<KeroHandle, uint32_t>> gunHashSets;
    // 0.5.13 launcher roles: peds whose buster launcher give landed (not the Heavy fallback).
    std::vector<KeroHandle> launcherPeds;
};
std::vector<KeroHandle> g_busterArmQueued;  // UI fiber only
std::vector<BusterArmResult> g_busterArmResults;
std::mutex g_busterArmMutex;
bool g_busterArmBusy = false;
// one arm job in flight (UI fiber unless noted)
unsigned long g_busterArmJobId = 0;  // 0.5.8 review M2: only the CURRENT job clears busy
unsigned long g_busterArmJobSeq = 0; // UI fiber only: ever-increasing job id source
double g_backupOrderLogAt = -1e9;
// rate limit for the `backup: orders ...` line
void releaseRecruit(Fighter& f, const char* why, bool died = false);
void releaseAllRecruits(const char* why);
void releaseRecruitsBeyond(float factor);
bool aaAssignedTo(int airIndex);  // 0.5.3: any AA crew currently assigned to this aircraft
int g_aaGunners = 0, g_aaDowned = 0;  // anti-air counters (defined here: updateAircraft counts shot-down aircraft)
// 0.5.13 launcher targeting counters (per war): launchers confirmed in hand, orders by target kind, launcher
// re-equip orders, launcher resupplies, dry-launcher skips (When Empty owns them) and crew assignments.
int g_launcherConfirmed = 0, g_launcherAirOrders = 0, g_launcherVehicleOrders = 0, g_launcherFootOrders = 0;
int g_launcherEquipOrders = 0, g_launcherResupplies = 0, g_launcherDrySkips = 0, g_launcherAssigns = 0;
int g_launcherRoleEnds = 0, g_launcherArmFails = 0;
// 0.5.13 review: When Empty resupply outcomes for the war summary (queued, succeeded = g_ammoResupplied, failed
// = worker answered non-OK, died while running back = died with the resupply empty state and not yet counting).
int g_resupplyQueued = 0, g_resupplyFailed = 0, g_resupplyDied = 0;
int g_stalemateDeaths = 0;
float g_stalemateHp = -1.f;
double g_lastDeathTime = 0.0;
double g_lastPushTime = -1.0;
int g_waveIndex = 0;
bool g_wantedWasZero = false;

// Telemetry and bookkeeping (0.1.2).
int g_deathsByFaction[kSideCount] = {};
double g_firstDeathTime = -1.0;
int g_spawnedTotal = 0;
int g_pushes = 0;
int g_wavesSent = 0;
int g_wantedClears = 0;
double g_telemetryTimer = 0.0;
// 0.5.13 perf: slow-tick line rate limit (g_elapsed of the last line) and the wanted-snapshot tick parity.
double g_perfLogAt = -1e9;
// 0.5.13-dev perf spread: unconditional 10 s war-time timing summary accumulators (cheap double adds in
// tickWar; reset when the summary line is logged, at war start and at war stop).
struct WarPerfAcc {
    int ticks = 0;
    double tickSum = 0.0, tickMax = 0.0;
    double poll = 0.0, truce = 0.0, wanted = 0.0, recruit = 0.0, retarget = 0.0, antiair = 0.0, pursuit = 0.0,
           relocate = 0.0, ammo = 0.0, hostile = 0.0, telemetry = 0.0, aircraft = 0.0, waves = 0.0, support = 0.0,
           stalemate = 0.0;
    long long pedCalls = 0;
    int pedMax = 0;
    int livePeds = 0, vehicles = 0, bodies = 0;
    void reset() { *this = WarPerfAcc(); }
};
WarPerfAcc g_perfAcc;
double g_perfSumAt = 0.0;
bool g_wantedPhase = false;
int g_accuracyOk = 0, g_accuracyFailed = 0;
int g_blipColourOk = 0, g_blipColourFailed = 0;
int g_playerRelationCode[kSideCount] = {KEROSENE_OK, KEROSENE_OK, KEROSENE_OK, KEROSENE_OK, KEROSENE_OK};
std::atomic<bool> g_spawnLimitHit{false};
int g_effectiveCap = 0;
// min(Max total, Kerosene world-ped limit) chosen at war start
int g_effectiveMaxAlive = 0;  // g_maxAliveWave clamped to the same cap
bool g_waveSkipLogged = false;
bool g_coverHintLogged = false;

// ---- pursuit state (0.2.3) ----------------------------------------------------------------------
// Auto-pursuit gets out-of-range or idle fighters moving toward the enemy, modelled on Bodyguards'
// pursuit: a per-(faction,target) failure memo with escalating cooldowns, and an episode that counts a
// failure only when a 6 s window makes under 3 m of progress. Orders are capped per tick and the
// starting faction rotates so no faction starves the budget.
// 0.5.6: 40 slots cover the truce worst case (4 gang mains and 4 holdout groups, police, animals) keyed by
// (faction, holdout, target, targetHoldout).
constexpr int kPursuitMemo = 40;
constexpr int kPursuitBudget = 12;
// ped_go_to + ped_fight orders per tick per war
constexpr double kPursuitReissue = 3.5;  // 0.5.0: re-issue a chase order this often while still far
constexpr double kPursuitStall = 8.0;
// failure check window
constexpr float kPursuitProgress = 5.0f; // metres of closing that counts as progress in that window
constexpr double kPursuitBurst = 15.0;   // failures within this window are one burst
constexpr double kPursuitDecay = 60.0;   // a target retried this long after a cooldown starts fresh
constexpr double kPursuitIdle = 8.0;
// no HP drop / nearby death this long: idle
constexpr int kPursuitRoster = KEROSENE_WORLD_PEDS_MAX;  // on-foot member scratch list (max owned peds is 512)

struct PursuitMemo {
    int faction = -1;
    bool holdout = false;
    // 0.5.6 police truce: source group (main body vs holdouts) is part of the key
    int target = -1;
    bool targetHoldout = false; // and so is the target group
    double until = 0.0;
    // cooldown ends here
    double lastFailure = 0.0; // last failure counted in the burst window
    int failures = 0;
};
struct PursuitEpisode {
    bool active = false;
    bool seen = false;
    int faction = -1;
    bool holdout = false;
    // 0.5.6 police truce: same four-part key as PursuitMemo
    int target = -1;
    bool targetHoldout = false;
    double lastCheck = 0.0;
    float checkDist = 1e9f;  // distance at the last 6 s check
};
struct FactionPursuit {
    int target = -1;
    KeroHandle targetPed{};
    double reissue = 0.0;  // accumulates until a fresh chase order is due
};
PursuitMemo g_pursueMemo[kPursuitMemo];
PursuitEpisode g_pursueEpisode[kPursuitMemo];
FactionPursuit g_pursuit[kSideCount];
FactionPursuit g_holdoutPursuit[kMaxFactions];  // 0.5.6 police truce: squad state for each gang's holdout group
double g_pursueTimer = 0.0;
int g_pursuitCursor = 0;
int g_pursuitOrders = 0;   // go_to + fight orders issued this war
int g_pursuitFights = 0;   // ped_fight orders issued by pursuit this war
int g_pursuingCount = 0;   // fighters closing the distance, for the 5 s telemetry
int g_engagedCount = 0;
// fighters in engage range this tick

// ---- vehicle wave state (0.2) -------------------------------------------------------------------
// A car wave is a small state machine per car. Worker jobs only find road nodes and spawn; the tick settles,
// drives, watches and (on arrival) turns the crew into ordinary fighters. Everything is epoch-tagged.
constexpr int kCarCrewCap = 4;
constexpr int kCarHardLimit = 12;  // KEROSENE_MAX_WORLD_VEHICLES
constexpr float kCarSpeed = 18.f;
constexpr float kCarStopRange = 6.f;
constexpr float kCarArriveFactor = 0.6f;
constexpr double kCarSettleSeconds = 3.0;
constexpr double kCarWatchSeconds = 1.0;
constexpr double kCarStallSeconds = 3.0;
constexpr double kCarWanderSeconds = 5.0;
constexpr double kCarGiveUpSeconds = 60.0;   // 0.4.1: only after 20 s with under 10 m of progress
constexpr double kCarUnloadSeconds = 2.0;
constexpr double kCarStageEvery = 10.0;
// re-stage at least this often
constexpr double kCarStageMinGap = 2.0;
// never more than one stage order per car in this window
constexpr float kCarGoalJump = 150.f;
// a goal that moved this far between checks is ignored
constexpr double kCarFinalPushSeconds = 30.0;  // 0.5.3: one straight-to-goal window after the give-up check
constexpr float kCarFinalPushNear = 60.f;
// 0.5.3: unload on give-up only within this distance of the goal

enum CarState { CAR_SETTLE = 0, CAR_DRIVE, CAR_UNLOAD, CAR_EMPTY };

struct CarRun {
    int index = 0;
    int faction = 0;
    KeroHandle veh{};
    KeroHandle crew[kCarCrewCap]{};
    int crewCount = 0;
    bool crewConverted = false;
    bool crewHoldout[kCarCrewCap] = {};  // 0.5.6 police truce: holdout roll per crew, decided when the crew gets its side
    int state = CAR_SETTLE;
    double stateTimer = 0.0, watchTimer = 0.0, stallTimer = 0.0, wanderTimer = 0.0, driveTime = 0.0;
    double stageTimer = 0.0;  // throttles staging-point requests
    int reissues = 0;
    int style = 0;  // 0 normal, 1 rush, 2 avoid
    float bestDist = 1e9f;
    bool wandering = false;
    bool planning = false;
    KeroVec3 target{};
    KeroVec3 goal{};  // the reinforced faction's live anchor: arrive and unload here, not at the zone centre
    bool hasGoal = false;
    KeroVec3 pos{};
    float speed = 0.f;
    bool exists = true;
    bool driverOk = true;
    bool driverLogged = false;
    // one driver-gate line per car
    double arriveLogTimer = 0.0;  // 5 s arrival-distance line while driving
    int blip = 0;
    int emptySeq = 0;
    float spawnDist = 0.f;
    // 0.4.1 staging/arrival bookkeeping.
    int stageIndex = 0;
    double lastStageAt = -1e9;
    bool jumpLogged = false;      // "goal jump ignored" is logged once per car
    int goalJumpChecks = 0;
    // consecutive watches that saw a >kCarGoalJump move (0.5.2)
    double goalJumpSince = 0.0;   // when the current run of jumps started
    float checkDist = 1e9f;
    // best distance 20 s ago, for the 60 s give-up rule
    double checkTime = 0.0;
    double slowTimer = 0.0;
    // stopped under 2 m/s within 80 m
    bool finalPush = false;
    // 0.5.3: gave up far from the goal, driving straight at it for 30 s
    double finalPushAt = 0.0;
    char model[32] = {};
};

struct CarSpawnResult {
    unsigned epoch = 0;
    KeroHandle veh{};
    KeroHandle crew[kCarCrewCap]{};
    int crewCount = 0;
    int reserved = 0;
    int faction = 0;
    float spawnDist = 0.f;
    KeroVec3 pos{};
    KeroVec3 stage{};
    KeroVec3 final{};
    bool useFinal = false;
    char model[32] = {};
};

struct CarStageResult {
    unsigned epoch = 0;
    KeroHandle veh{};
    KeroVec3 target{};
    bool staged = false;  // a road node at least 5 m closer than the car; false means drive straight at the goal
};

std::vector<CarRun> g_cars;
std::vector<CarSpawnResult> g_carQueue;
std::vector<CarStageResult> g_stageQueue;
std::mutex g_carMutex;
std::atomic<int> g_carJobs{0};
// spawn jobs in flight
std::atomic<int> g_carReserve{0};  // crew of those jobs, budgeted before they exist
std::atomic<bool> g_carLimitHit{false};
int g_carSerial = 0, g_carEmptySeq = 0;
std::vector<KeroVec3> g_carNodeUses;  // car road nodes reserved/used this war (>= 8 m apart)
std::vector<KeroVec3> g_movingNodeUses;  // moving-war road nodes, checked with the car ones and released separately
std::mutex g_carNodeMutex;
// One road query per game tick across all car jobs: the search returns its first valid node, so a slow query can no
// longer eat a whole second of the spawn budget several times over.
std::atomic<int> g_carRoadBudget{0};
bool takeCarRoadBudget() {
    int b = g_carRoadBudget.load();
    while (b > 0) {
        if (g_carRoadBudget.compare_exchange_weak(b, b - 1)) return true;
    }
    return false;
}
int g_carsSent = 0, g_carsArrived = 0, g_carsGaveUp = 0, g_carsUnloaded = 0;
int g_carWavesSent = 0;
int g_carStyle[kSideCount] = {};
double g_carTimer = 0.0;
double g_airTimer = 0.0;

// ---- moving war state (0.5.7) -------------------------------------------------------------------
// Rolling road skirmishes while the player drives in Follow-player mode. The live settings are snapshotted in
// startWar; the running war reads only g_warMoving / g_warMovingSpacing / g_warMovingLead.
constexpr int kMovingMaxSkirmishes = 2;
// fixed slots in g_moving, at most two at once
constexpr int kMovingCrewPerCar = 3;
constexpr int kMovingCrewCap = 4;
// handle array size (spawn_vehicle_crew cap)
constexpr float kMovingStartSpeed = 12.f;
// m/s held for kMovingStartHold starts rolling
constexpr double kMovingStartHold = 2.5;
constexpr float kMovingStopSpeed = 4.f;
// m/s held for kMovingStopHold stops rolling
constexpr double kMovingStopHold = 3.0;
constexpr float kMovingTeleportJump = 200.f; // sample jump over the sample window: teleport
constexpr double kMovingSampleEvery = 0.25;
constexpr float kMovingDistPerSec = 9.f;
// distance trigger: spacing seconds x 9 m (20 s -> 180 m)
constexpr double kMovingUnloadAt = 1.4;
// crew unload order this long after the skirmish spawns
constexpr double kMovingConvertAfter = 2.0;  // crew become Fighters this long after the unload order
constexpr double kMovingWatch = 0.5;
constexpr float kMovingBehind = 190.f;
// recycle a skirmish car this far behind the player along travel dir ...
constexpr float kMovingAbsCap = 400.f;
// ... or this far away in any direction (safety cap for props)
constexpr double kMovingMaxAge = 25.0;
// ... or older than this with the player > 120 m away
constexpr float kMovingOldDistance = 120.f;

enum MovingStage { MOVE_SETTLE = 0, MOVE_WAIT_CONVERT, MOVE_EMPTY };

struct MovingSkirmish {
    bool used = false;
    int index = 0;
    int faction[2] = {0, 0};
    uint64_t model[2] = {0, 0};
    char modelName[2][32] = {};
    KeroHandle veh[2] = {};
    bool carPresent[2] = {false, false};
    // true until that car is despawned
    int blip[2] = {0, 0};
    KeroHandle crew[2][kMovingCrewCap] = {};
    int crewCount[2] = {0, 0};
    bool crewConverted = false;
    int stage = MOVE_SETTLE;
    double age = 0.0, stageTimer = 0.0, watchTimer = 0.0;
    KeroVec3 pos[2] = {};
    KeroVec3 node[2] = {};
    // reserved road node per car (released when that car despawns)
    bool hasNode[2] = {false, false};
    float ahead = 0.f;
};

struct MovingSpawnCtx {
    unsigned epoch = 0;
    unsigned gen = 0;
    // moving-generation stamp: results from a released stretch are discarded
    KeroVec3 origin{};
    // player vehicle position when the skirmish was requested
    KeroVec3 dir{};
    // horizontal travel direction (unit)
    float lead = 180.f;
    int faction[2] = {0, 1};
    uint64_t model[2] = {0, 0};
    char modelName[2][32] = {};
    int crew = kMovingCrewPerCar;
    int attempt = 0;
    int step = 0;
    // 0 find nodeA, 1 find the rival node and spawn
    KeroVec3 nodeA{};
    KeroVec3 nodeB{};
    bool resA = false;
    // nodeA / nodeB are reserved in g_movingNodeUses by this job
    bool resB = false;
    float headingA = 0.f;
};

struct MovingProbeCtx {
    unsigned epoch = 0;
    unsigned gen = 0;
    KeroHandle veh{};
    KeroVec3 pos{};
    KeroVec3 dir{};
};

struct MovingSpawnResult {
    unsigned epoch = 0;
    unsigned gen = 0;
    bool ok = false;
    bool limit = false;
    int failReason = 0;
    // 0 none, 1 no node ahead, 2 no rival node, 3 spawn failed
    int faction[2] = {0, 1};
    uint64_t model[2] = {0, 0};
    char modelName[2][32] = {};
    KeroHandle veh[2] = {};
    KeroHandle crew[2][kMovingCrewCap] = {};
    int crewCount[2] = {0, 0};
    int reserved = 0;
    KeroVec3 pos[2] = {};
    KeroVec3 node[2] = {};   // reserved road nodes handed over with an ok result
    bool hasNode[2] = {false, false};
    float ahead = 0.f;
};

struct MovingProbeResult {
    unsigned epoch = 0;
    unsigned gen = 0;
    KeroHandle veh{};
    bool ok = false;
};

struct MovingCleanup {
    int vehicles = 0;
    int blips = 0;
    int crew = 0;
};

bool g_warMoving = false;
// snapshot: moving war on for this war
int g_warMovingSpacing = 20;  // snapshot: seconds between skirmishes
int g_warMovingLead = 180;
// snapshot: metres ahead of the player vehicle
MovingSkirmish g_moving[kMovingMaxSkirmishes];
std::vector<MovingSpawnResult> g_movingQueue;
std::vector<MovingProbeResult> g_movingProbeQueue;
std::mutex g_movingMutex;
std::atomic<int> g_movingJobs{0};
// skirmish spawn jobs in flight (each = 2 cars, 6 crew)
std::atomic<int> g_movingReserve{0};  // crew of those jobs, budgeted before they exist
std::atomic<unsigned> g_movingGen{0}; // bumped when a rolling stretch is released: older job results are dropped
std::atomic<bool> g_movingLimitHit{false};
// Rolling detection (UI tick only).
bool g_movingRolling = false;
double g_movingFastSec = 0.0, g_movingSlowSec = 0.0;
double g_movingSampleTimer = 0.0;
bool g_movingHaveSample = false;
double g_movingSampleTime = 0.0;
KeroVec3 g_movingSamplePos{};
bool g_movingHaveDir = false;
KeroVec3 g_movingDir{};
bool g_movingProbeInFlight = false;
bool g_movingProbeDone = false;
// a probe result is waiting to be consumed
bool g_movingProbeOk = false;
KeroHandle g_movingProbeVeh{};
double g_movingProbeAt = -1e9;
double g_movingPlayerTimer = 0.0;
bool g_movingHaveTickPos = false;
KeroVec3 g_movingLastTickPos{};
double g_movingSinceLastTime = 0.0;
float g_movingSinceLastDist = 0.f;
double g_movingLogTimer = 0.0;
double g_movingNoNodeAt = -1e9, g_movingRivalNodeAt = -1e9, g_movingBudgetAt = -1e9;
double g_movingVehLimitAt = -1e9, g_movingSpawnFailAt = -1e9, g_movingLandAt = -1e9;
double g_movingNoPairAt = -1e9, g_movingTruceCancelAt = -1e9;
int g_movingSerial = 0;
int g_movingSent = 0, g_movingConverted = 0, g_movingCarsGone = 0;
int g_movingLastPair[2] = {-1, -1};
int g_movingPairCursor = 0;
int g_movingCarStyle[kSideCount] = {};

// ---- escalation state (0.3.0) -------------------------------------------------------------------
// 32-bit joaat weapon hashes, one primary list per tier T0-T3 plus a T0 sidearm pool.
// 0.5.4: the 12/16 field run blacklisted eight of these after three gives each. Kerosene's give task
// finished (status 5) but HAS_PED_GOT_WEAPON stayed false, so ped_give_weapon returned KEROSENE_ERROR.
// The replacements are from Kerosene's own in-game-checked Loadout presets (src/weapons.cpp):
// 9B877501 Vom Feuer VF5 (SMG), 2E40179C Girardi AZ1200 (shotgun), 5DD5E66D Kozlov KZ-59,
// D1882243 AdB M350 (MG), F6F083A9 Fairview FF-50 and ACBF3E81 Hillinger M306 (marksman).
// 0.5.13 gear-weapons: T4 no longer has a row here. It uses the weighted kT4Guns mix below (the old row's first
// entry was D1882243, an LMG, so pickWeaponIndex returned it for every T4 primary and nobody ever got a launcher).
const uint32_t kTierWeapons[4][5] = {
    {0x7F0243FEu, 0x5875B5DCu, 0xED6E6008u, 0xB6617F6Eu, 0u},
    {0x9B877501u, 0x9B877501u, 0x2E40179Cu, 0x2E40179Cu, 0u},
    {0xA13BCF8Eu, 0x298D4E30u, 0x88996B66u, 0xD25BA34Bu, 0u},
    {0x5DD5E66Du, 0xD1882243u, 0xF6F083A9u, 0xACBF3E81u, 0xD1882243u},
};
const int kTierWeaponCount[4] = {4, 4, 4, 5};
const char* const kTierNames[5] = {"T0", "T1", "T2", "T3", "T4"};

// 0.5.13 gear-weapons: T4 weighted primary mix (ordinary fighters of every faction, law included, share this
// code). Named weights, total 100 (static_assert below): assault rifles 55 % (KZ-59 40, Duke 556 15), LMG 20 %
// (M350), marksman/heavy sniper 15 % (M306 10, FF-50 5), launchers 10 % (the H-AT share; BC1A27DB is only a
// substitute for this share, it has no weight of its own). Blacklisted entries and entries that already failed a
// give in this call are skipped and their weight is redistributed over the rest.
constexpr int kT4WeightAssaultKz59 = 40;
constexpr int kT4WeightAssaultDuke556 = 15;
constexpr int kT4WeightLmgM350 = 20;
constexpr int kT4WeightMarksmanM306 = 10;
constexpr int kT4WeightSniperFf50 = 5;
constexpr int kT4WeightLauncher = 10;
constexpr int kT4WeightTotal = kT4WeightAssaultKz59 + kT4WeightAssaultDuke556 + kT4WeightLmgM350 +
                                kT4WeightMarksmanM306 + kT4WeightSniperFf50 + kT4WeightLauncher;
enum T4GunKind { T4K_ASSAULT_RIFLE = 0, T4K_LMG, T4K_MARKSMAN, T4K_LAUNCHER, T4K_KIND_COUNT };
struct T4Gun {
    uint32_t hash;
    int weight;
    T4GunKind kind;
    const char* name;
};
// Frag (C24E18BF) and Molotov (517AB3F0) are deliberately NOT in this primary mix: the equipped primary has to be
// a firearm the ped fights with; a throwable given as the primary would leave the fighter holding a throwable, and
// nothing in the code shows a ped fighting with a throwable as its primary (the buster path gives frags unequipped
// beside a launcher).
constexpr T4Gun kT4Guns[] = {
    {0x5DD5E66Du, kT4WeightAssaultKz59, T4K_ASSAULT_RIFLE, "Kozlov KZ-59"},
    {0x298D4E30u, kT4WeightAssaultDuke556, T4K_ASSAULT_RIFLE, "Duke 556"},
    {0xD1882243u, kT4WeightLmgM350, T4K_LMG, "AdB M350"},
    {0xACBF3E81u, kT4WeightMarksmanM306, T4K_MARKSMAN, "Hillinger M306"},
    {0xF6F083A9u, kT4WeightSniperFf50, T4K_MARKSMAN, "Fairview FF-50"},
    {0x1FEF3CBDu, kT4WeightLauncher, T4K_LAUNCHER, "Hauners H-AT"},
};
constexpr int kT4GunCount = int(sizeof(kT4Guns) / sizeof(kT4Guns[0]));
constexpr int t4WeightSum() {
    int s = 0;
    for (int i = 0; i < kT4GunCount; ++i) s += kT4Guns[i].weight;
    return s;
}
static_assert(t4WeightSum() == 100, "T4 primary weights must total 100");
static_assert(kT4WeightTotal == 100, "T4 primary weight constants must total 100");
// 0.5.13 gear-weapons review: BC1A27DB has no share of its own. It is NOT in the item catalogue
// (src/weapons_catalog.inc; only the game's locale names it GLR40), it is the existing launcher fallback from
// kAaLaunchers and it is the AA role's fallback. Here it only substitutes for the launcher share when the H-AT is
// blacklisted or its give just failed in this call (and never when launchers are not allowed). When both are
// unusable the launcher share is dropped and its 10 weight is redistributed over the other guns (so that call
// draws no launcher at all).
constexpr uint32_t kT4LauncherFallbackHash = 0xBC1A27DBu;
constexpr const char* kT4LauncherFallbackName = "launcher fallback (not in the catalogue)";
// True for the ordinary (non-launcher) T4 primary hashes: a fighter known to hold one of these keeps drawing only
// ordinary guns on a repair or resupply (never promoted to a launcher carrier).
bool isOrdinaryT4Gun(uint32_t hash) {
    if (!hash) return false;
    for (int i = 0; i < kT4GunCount; ++i)
        if (kT4Guns[i].hash == hash && kT4Guns[i].kind != T4K_LAUNCHER) return true;
    return false;
}
// Bounded gives per call for the T4 primary: a failed give falls back to another usable gun (weighted again over
// the rest) before the sidearm / ped_arm_set fallback is left to run.
constexpr int kT4GiveAttemptsMax = 4;
// Per-war landed T4 primary counts by weapon kind (worker writes, summary reads).
std::atomic<int> g_t4KindGiven[T4K_KIND_COUNT] = {};

std::atomic<int> g_escTier{-1};
// current weapons/vehicles tier, -1 before the first tick
int g_escTierLogged = -1;
// last tier written to the log
// 0.5.13 gear accuracy: tier-4 gang accuracy boost for fighters already alive when the tier reaches 4. UI fiber
// only; reset at war start and war stop so nothing carries over into the next war.
constexpr int kGangAccuracyBoostPerTick = 4;  // eligible fighters examined per UI tick (spread, never a whole wave at once)
constexpr int kGangAccuracyBoostMaxTries = 2;  // mid-war sweep attempts per fighter (1 retry after a failed ped_accuracy)
int g_gangAccBoosted = 0;    // living fighters the sweep raised this war (for the one log line)
int g_gangAccFailed = 0;     // sweep ped_accuracy calls that failed this war (for the one log line)
bool g_gangAccLogged = false;  // this war's single boost log line has been written
std::atomic<int> g_weaponOk{0}, g_weaponFailed{0};
// 0.5.12 no-weapon fallback counters (worker writes, summary reads): arm checks that found no weapon in hand,
// melee fallback bats given, and fallback gives that failed (the fighter stays unarmed).
std::atomic<int> g_armNoWeaponSeen{0}, g_meleeFallbackGiven{0}, g_meleeFallbackFailed{0};
int g_escUpgrades = 0;
// living fighters re-armed by an upgrade this war
bool g_rhinoSent = false;
// police rhino: at most one per war, T4 only

// 0.4.1: per-hash give-failure memo. A hash that fails three times is blacklisted. Since 0.5.4 the memo is
// session-wide (war start no longer clears it); addonInit clears it on a reload.
void logf(int level, const char* fmt, ...);  // defined below; worker jobs log weapon failures too
void logLine(int level, const char* text);

struct WeaponHashFail {
    uint32_t hash = 0;
    int failures = 0;
    bool blacklisted = false;
    bool reported = false;
    const char* table = "";  // where the hash was picked (T0..T4, AA)
    int slot = -1;
    // index in that table
};
WeaponHashFail g_weaponFails[kMaxWeaponHashes];
int g_weaponFailUsed = 0;
int g_weaponBlacklisted = 0;
std::mutex g_weaponMutex;
bool g_sessionWeaponSummaryLogged = false;
bool g_sessionLearnedSummaryLogged = false;

// Hashes already proven not to give in this build (12/15-16 field logs). The eight tier hashes have been
// replaced above; the two AA hashes were retired in 0.5.3. Listed here for the once-per-session summary.
struct KnownBadWeapon {
    uint32_t hash;
    const char* table;
    int slot;
    const char* name;
};
const KnownBadWeapon kKnownBadWeapons[] = {
    {0x23046C43u, "T1", 0, "Compact Military SMG"}, {0xD61F5F2Du, "T1", 1, "Tactical SMG"},
    {0x886950ECu, "T1", 2, "Auto Shotgun"},        {0x47DA1DB2u, "T1", 3, "Semi-Auto Shotgun"},
    {0xA8E92E55u, "T3", 0, "Assault Machine Gun"}, {0xA1A410AFu, "T3", 1, "M350 LMG"},
    {0x534C170Au, "T3", 2, "Advanced Sniper Rifle"}, {0x9A4E3D8Bu, "T3", 3, "FF-50 Sniper"},
    {0x86F4CC1Du, "AA", 0, "H-AT Launcher (retired in 0.5.3)"},
    {0xFFE8A461u, "AA", 1, "Rocket Launcher (retired in 0.5.3)"},
};
constexpr int kKnownBadCount = int(sizeof(kKnownBadWeapons) / sizeof(kKnownBadWeapons[0]));

bool isKnownBadWeapon(uint32_t hash) {
    for (const KnownBadWeapon& w : kKnownBadWeapons)
        if (w.hash == hash) return true;
    return false;
}

// One summary line per addon reload, naming each retired hash and where Ped War used to pick it.
void logSessionWeaponSummary() {
    if (g_sessionWeaponSummaryLogged) return;
    g_sessionWeaponSummaryLogged = true;
    char msg[1024];
    size_t n = size_t(snprintf(msg, sizeof(msg), "weapon hash session summary: %d known-bad hash(es) retired:",
                               kKnownBadCount));
    for (int i = 0; i < kKnownBadCount && n < sizeof(msg) - 1; ++i) {
        const KnownBadWeapon& w = kKnownBadWeapons[i];
        n += size_t(snprintf(msg + n, sizeof(msg) - n, " %08X (%s slot %d, %s);", unsigned(w.hash), w.table,
                             w.slot, w.name));
    }
    if (n < sizeof(msg) - 1)
        snprintf(msg + n, sizeof(msg) - n, " new failures are learned and kept across wars until addon reload");
    logLine(KEROSENE_LOG_INFO, msg);
}

struct ArmItem {
    KeroHandle h{};
    int type = 0;
    int kind = 0;
    // 0.5.5 finite ammo kinds: 0 = arm (loadout / tier set), 1 = cap the rounds in hand only (no re-give),
    // 2 = resupply (re-give the loadout, then cap), 3 = melee (give the proven bat once after Kerosene strips the
    // gun; type 1 = also re-give and equip the T0 sidearm and track it, 0 = bat only).
    // 0.5.12 review: 4 = deferred re-verify (~1 s after an arm step found nothing in hand, before the bat is
    // handed out); giveTried = the T0 give loadout already ran for this ped (skip it on the re-check);
    // recheckTick = a periodic 10 s re-check of an already unarmed fighter (no deferral, not counted again);
    // notBefore = steady_clock seconds before which the item waits in the queue.
    bool giveTried = false;
    bool recheckTick = false;
    bool keepRounds = false;  // 0.5.13 L2: tier-rise upgrade item; with Finite Ammo the worker gives the new tier loadout and only falls back to keeping the old tracked gun if that give fails
    bool aircrew = false;     // 0.5.13 air combat: seated aircrew get a weapon usable from a seat (tier capped at T2)
    double notBefore = 0.0;
    uint32_t gunHash = 0;  // 0.5.13 (A): the fighter's last known primary hash (0 = unknown), for hash reads
    unsigned epoch = 0;
    // 0.5.13 review low: war the item was created for (0 = fill from the job / queue pump)
    // 0.5.13 launcher roles: launcherHash != 0 on ARM_RESUPPLY = resupply this launcher (re-give it, untrack, then
    // track it again with a fresh launcher budget) instead of the normal loadout; launcherAmmo = that budget.
    uint32_t launcherHash = 0;
    int launcherAmmo = 0;
    // 0.5.13 review B4: ARM_RESTORE = back to the normal current-tier loadout after a launcher role ended;
    // carryRounds = the launcher rounds left that the new gun may keep (its finite cap becomes min(budget, carry)).
    int carryRounds = 0;
    // 0.5.13 gear-weapons: a normal resupply of a fighter known to hold an ordinary T4 gun draws no launcher
    // (noLaunchers). A random launcher carrier (tracked gun is a launcher hash) or an unknown hash keeps the full
    // mix, so the carrier either gets a fresh launcher with launcherBudget() or an ordinary gun.
    bool noLaunchers = false;
    // 0.5.13 review B3: queue sequence number (stamped when the item enters the arm queue). A result whose seq is
    // older than the fighter's launcher-role seq was queued before that role started: provably stale.
    unsigned seq = 0;
    // 0.5.13 seat guns: trial bookkeeping for the seat items (ARM_SEAT_TRY / ARM_SEAT_CHECK / ARM_SEAT_ABANDON).
    // seatTrial = the seat trial token at queueing (the UI drops a result with another token); seatStage 0 = first
    // in-hand read after the settle, 1 = the one read after the ammo-0 re-equip; seatFirstRc = the first read's rc
    // carried into stage 1; expiresAt = steady-clock deadline of the seat's whole candidate walk (TRY only: a TRY
    // that cannot finish before it is dropped, so a late TRY never lands over the fallback).
    unsigned seatTrial = 0;
    int seatStage = 0;
    int32_t seatFirstRc = -1;
    double expiresAt = 0.0;
};
// 0.5.13 launcher roles: ARM_LAUNCHER_EQUIP = put the already tracked launcher back in hand (worker:
// ped_give_weapon(hash, ammo 0, equip) only, never a ped_ammo_set, so no round is refilled);
// ARM_LAUNCHER_ARM = result kind the anti-air arm job posts (launcher hash confirmed or not);
// ARM_RESTORE = normal tier loadout after a launcher role ended (paced like the upgrade items).
enum {
    ARM_ARM = 0,
    ARM_AMMO_ONLY = 1,
    ARM_RESUPPLY = 2,
    ARM_MELEE = 3,
    ARM_RECHECK = 4,
    ARM_LAUNCHER_EQUIP = 5,
    ARM_LAUNCHER_ARM = 6,
    ARM_RESTORE = 7,
    // 0.5.13 seat guns: trial items for seated aircraft passengers (see ArmItem::seatStage).
    ARM_SEAT_TRY = 8,
    ARM_SEAT_CHECK = 9,
    ARM_SEAT_ABANDON = 10,
    // 0.5.13 lane 1 fix: ARM_EQUIP_CHECK = one bounded delayed (~1 s) confirm for an upgrade that already LANDED
    // (keepRounds false; at most one ammo-0 re-equip of gunHash, never a ped_ammo_set or a loadout give).
    ARM_EQUIP_CHECK = 11
};
// 0.5.12: what an arm step found the ped holding (AmmoJobResult.weapon / armSpawnedFighter result).
enum {
    WPN_NOT_CHECKED = -1,  // leave the fighter's no-gun flags alone (melee/plain outcomes without a check)
    WPN_UNARMED = 0,       // positive "nothing in hand" and no fallback could be given: walk-to-target orders
    WPN_ARMED = 1,         // a real gun (finite cap in hand, ped_ammo_get OK, or the armed flag says yes)
    WPN_MELEE = 2,         // the melee fallback (baseball bat) was given: bat-only fighter, pinned Assault
    WPN_UNKNOWN = 3,       // dead, gone or a failed read: change nothing
    WPN_RECHECK = 4        // deferred: a re-verify is queued, nothing to report yet
};
// 0.5.12 review: short re-verify before the bat is handed out (the engine loadout collection may land late).
constexpr double kWeaponRecheckDelay = 1.0;
double steadyNowSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::vector<ArmItem> g_armPending;
std::mutex g_armMutex;
// 0.5.13 lane 1: upgrade items (keepRounds + ARM_ARM) already popped into an in-flight job (or deferred recheck)
// whose result has not been drained yet: handle + arm-queue seq. Guarded by g_armMutex. A tier rise while an
// upgrade is in flight does not queue a second item for that fighter (the in-flight item gives the latest tier
// through armItemTier), so one tier change costs at most one give per fighter.
std::vector<std::pair<KeroHandle, unsigned>> g_upgradeActive;
std::atomic<unsigned> g_armItemSeq{0};  // 0.5.13 B3: arm queue sequence (stamp for ArmItem.seq / Fighter.launcherRoleSeq)
std::atomic<bool> g_armBusy{false};
std::atomic<unsigned> g_armBusyEpoch{0};  // 0.5.13 review low: war the in-flight arm job belongs to
std::atomic<int> g_upgradeKept{0};
// 0.5.13 review M2: tier-rise results: old tracked gun kept (re-equipped)
std::atomic<int> g_upgradeRearmed{0};
// tier-rise results: a new tier loadout landed

// ---- aircraft state (0.3.0) ---------------------------------------------------------------------
constexpr int kAirCrewCap = 4;
// pilot + 3 seats; we carry pilot + 2 gunners
constexpr int kAirCrewWanted = 3;
constexpr float kAirSpawnMin = 150.f, kAirSpawnMax = 250.f;
constexpr float kAirSpawnAlt = 70.f;
constexpr float kAirCircleAlt = 40.f;      // host air_task: maxHeight = int(altitude) with a fixed minHeight 40; 26 broke that
constexpr float kAirCircleRadius = 50.f;   // restored: the host's own task sets the circle, the addon does not fly lower
// 0.5.13-dev air leave: a helicopter that has dropped its passengers (or a Circle & shoot crew with no living
// passenger left) flies GOTO a point well away from the zone centre and the player, then is removed once it is
// far from the player or the hard timeout elapses. Leaving aircraft do not take a Max aircraft slot, but at most
// kAirLeavingCap of them may exist at once on top of the active ones. Distances picked so it never vanishes in
// plain view: the GOTO target is beyond the anti-air keep range (kAaKeep 400 m) and >= 450 m from the player, and
// the despawn only happens 350 m from the player (at ~100 m altitude, slant > 350 m; GTA V streams vehicles
// far closer than that and the model is a speck at that range), unless the 40 s hard timeout runs out first.
constexpr float kAirLeaveAlt = 100.f;          // destination z above the zone ground (host GOTO maxHeight 150 / minHeight 40)
constexpr float kAirLeaveZoneDist = 550.f;     // GOTO point horizontal distance from the zone centre (beyond kAaKeep)
constexpr float kAirLeavePlayerDist = 450.f;   // ... and at least this far horizontally from the player
constexpr float kAirLeaveRemoveDist = 350.f;   // normal removal needs this 3D distance from the player
constexpr double kAirLeaveRefreshS = 10.0;     // re-issue the GOTO this often while leaving (same as kAirTaskSeconds)
constexpr double kAirLeaveTimeoutS = 40.0;     // hard timeout: removed with the timeout reason even if the GOTO failed
constexpr int kAirLeavingCap = 2;              // at most this many leaving aircraft on top of Max aircraft
constexpr double kAirEmptyGraceS = 4.0;        // Circle & shoot: leave after this long with no living passenger left
constexpr double kAirCombatRefreshS = 15.0; // 0.5.13 review 5: forced re-order of an unchanged target while in combat (staggered)
constexpr double kAirOrderRefreshS = 4.0;  // 0.5.13 air combat: passenger re-order interval (ped_fight no longer restarts every tick)
constexpr float kAirCloserSwap = 12.f;     // 0.5.13 air combat: swap a valid target early when the new one is this much closer
constexpr double kAirTaskSeconds = 10.0;
constexpr double kAirLandSeconds = 15.0;
constexpr double kAirLowSeconds = 10.0;

enum AirState { AIR_FLY = 0, AIR_LAND, AIR_RAPPEL, AIR_CIRCLE, AIR_LEAVE };

// ---- 0.5.13 seat guns (better guns tried in the passenger seats) ------------------------------------------------
// A seated passenger (never the pilot) first tries a stronger gun than the seat's usual weapon: the M350 LMG
// first and then the two rifles (KZ-59, Duke 556). All three are catalogue guns already handed out by Ped War
// (kT4Guns). Aircraft only spawn at escalation tier 3+ (updateAirWaves), so the M350's minTier 3 always passes;
// the minTier field is kept as harmless table data. Order = priority; minTier = lowest escalation tier at which a
// passenger tries it. Whether rifles or MGs work in a seat (the game puts them in hand and fires them) is
// unverified in game; a gun refused by two DIFFERENT AIRCRAFT this session is skipped for later aircraft (air
// seats only; two passengers of the same helicopter are one aircraft and cannot rule a gun out together).
struct SeatGunCandidate {
    uint32_t hash;
    const char* name;
    int minTier;
};
constexpr SeatGunCandidate kSeatGunCandidates[] = {
    {0xD1882243u, "AdB M350", 3},
    {0x5DD5E66Du, "Kozlov KZ-59", 2},
    {0x298D4E30u, "Duke 556", 2},
};
constexpr int kSeatGunCandidateCount = int(sizeof(kSeatGunCandidates) / sizeof(kSeatGunCandidates[0]));
// Trial timing (steady clock): the first in-hand read happens kSeatGunSettleS after the candidate give (the game
// needs time to put a gun in a seated passenger's hand; a read in the first seconds after spawn proves nothing).
// If that read is not "held" the candidate is re-equipped once (ammo-0 give) and read again kSeatGunReequipReadS
// later; only that second read can be "refused". kSeatGunTimeoutS is the deadline for the WHOLE candidate walk of
// one passenger, counted from the first candidate queued at drain: it covers worker queueing, the settle and the one
// re-equip read; at the deadline the seat falls back to the normal seat gun and late TRY items are dropped.
constexpr double kSeatGunSettleS = 3.0;
constexpr double kSeatGunReequipReadS = 1.0;
constexpr double kSeatGunTimeoutS = 25.0;
// Temporary tracking of a trial candidate (FINITE only, never STRIP_WHEN_EMPTY): far above any ammo budget, so the
// estimate can never reach 0 and the gunner can never lose the gun to the When Empty strip. It is untracked again
// after the read (restoreGameAmmo: ped_ammo_set without FINITE only drops the tracker entry, no inventory or game
// ammo change), so seated aircrew end on normal, uncapped game ammo as before.
constexpr int32_t kSeatGunTrialRounds = 100000;

struct AircraftRun {
    int index = 0;
    int faction = 0;
    int type = FT_GANG;
    KeroHandle veh{};
    KeroHandle crew[kAirCrewCap]{};
    int crewCount = 0;
    bool crewHoldout[kAirCrewCap] = {};  // 0.5.6 police truce: holdout roll per crew, decided when the crew gets its side
    int state = AIR_FLY;
    double stateTimer = 0.0, taskTimer = 0.0, watchTimer = 0.0, lowTimer = 0.0;
    float altitude = 0.f, dist = 0.f, spawnDist = 0.f;
    bool exists = true;
    bool pilotOk = true;
    bool pilotLogged = false;
    bool crewConverted = false;
    KeroVec3 pos{};
    int blip = 0;
    char model[32] = {};
    // 0.5.13 air combat: per-passenger target kept between orders (staggered), so TASK_COMBAT_PED is not restarted
    // every tick before anyone fires; cached target distance; rate-limited combat log stamp.
    KeroHandle crewTarget[kAirCrewCap]{};
    double crewOrderAt[kAirCrewCap] = {};
    double crewLastOrderAt[kAirCrewCap] = {};
    bool crewSeatCombat[kAirCrewCap] = {};  // 0.5.13 ABI 1.17: ped_vehicle_combat on for this passenger
    float crewTargetDist[kAirCrewCap] = {};
    double airLogAt = -1e9;
    int attackOrders = 0, attackFailed = 0;
    // 0.5.13 seat guns: per-seat trial state (passenger seats 1..). SEAT_GUN_NONE = not started, SEAT_GUN_TRIAL =
    // a candidate trial is in flight (waiting for the worker verdict or the walk deadline), SEAT_GUN_DONE = the
    // seat gun is settled (candidate checked, or the normal seat gun queued). Hash/Deadline/Trial belong to the
    // trial in flight; seatGunAircraft is this aircraft's session-unique serial for the session refusal memory.
    int seatGunPhase[kAirCrewCap] = {};
    uint32_t seatGunHash[kAirCrewCap] = {};
    double seatGunDeadline[kAirCrewCap] = {};
    unsigned seatGunTrial[kAirCrewCap] = {};
    unsigned seatGunAircraft = 0;
    // 0.5.13-dev perf spread: passenger reads are staggered at about 4 ped_info per second per aircraft (the
    // credit accrues in dt, capped at 1 so it can never burst); cached flags feed the 10 s combat log.
    double crewCredit = 0.0;
    int crewCursor = 1;
    bool crewArmed[kAirCrewCap] = {};
    bool crewInCombat[kAirCrewCap] = {};
    // 0.5.13-dev air leave: latest successful passenger alive read per seat (Circle & shoot empty-crew leave; a
    // failed read changes nothing), the no-living-passenger grace timer, and the 1 Hz distance from the player
    // while leaving (-1 = unknown).
    bool crewAliveOk[kAirCrewCap] = {};
    bool crewAlive[kAirCrewCap] = {};
    double emptyTimer = 0.0;
    float playerDist = -1.f;
};
enum { SEAT_GUN_NONE = 0, SEAT_GUN_TRIAL = 1, SEAT_GUN_DONE = 2 };

struct AirSpawnResult {
    unsigned epoch = 0;
    int faction = 0;
    int type = FT_GANG;
    KeroHandle veh{};
    KeroHandle crew[kAirCrewCap]{};
    int crewCount = 0;
    float spawnDist = 0.f;
    float altitude = 0.f;
    KeroVec3 home{};
    char model[32] = {};
};

struct AirSpawnCtx {
    unsigned epoch = 0;
    int faction = 0;
    int type = FT_GANG;
    uint64_t model = 0;
    char modelName[32] = {};
    // 0.5.13-dev gear lane: previous gang model tried once if `model` fails to load or spawn (0 = no fallback).
    uint64_t fallbackModel = 0;
    char fallbackName[32] = {};
    KeroVec3 at{};
    float heading = 0.f;
    float spawnDist = 0.f;
    KeroVec3 home{};
};

std::vector<AircraftRun> g_aircraft;
std::vector<AirSpawnResult> g_airQueue;
std::mutex g_airMutex;
std::atomic<int> g_airJobs{0};
std::atomic<int> g_airReserve{0};  // crew of air spawns in flight
int g_airSerial = 0;
int g_airSent = 0, g_airLost = 0, g_airRappelled = 0;
int g_airAttackOrders = 0, g_airAttackFailed = 0;  // 0.5.13 air combat orders (ped_fight issued / failed)
int g_airSeatCombatEnabled = 0, g_airSeatCombatFailed = 0;  // 0.5.13 ABI 1.17: passengers with ped_vehicle_combat on
bool g_airSeatCombatMissingLogged = false, g_airSeatCombatFailLogged = false;  // once per war each
// 0.5.13 seat guns (UI fiber only, per war unless noted): guns held in the seat / refused by the seat per candidate
// index (swept into the war summary), unknown verdicts, passengers that ended on the normal seat gun, and session
// refusal skips. g_seatGunRefusals records (hash, aircraft serial) refusals for the session; a gun needs refusals
// from two DIFFERENT AIRCRAFT (session-unique serial: two passengers of one helicopter count once) before it
// enters g_seatGunRefusedHashes and later aircraft skip it. That memory is air seats only (never the ground
// weapon blacklist: ground fighters still draw these guns).
int g_seatGunHeld[kSeatGunCandidateCount] = {};
int g_seatGunRefused[kSeatGunCandidateCount] = {};
int g_seatGunUnknown = 0;
int g_seatGunFallback = 0;
int g_seatGunSkipped = 0;
std::vector<uint32_t> g_seatGunRefusedHashes;
std::vector<std::pair<uint32_t, unsigned>> g_seatGunRefusals;
unsigned g_seatGunTrialSerial = 0;    // trial token handed to each ARM_SEAT_TRY, copied into its check and result
unsigned g_seatGunAircraftSerial = 0; // session-unique aircraft id (a.index restarts every war)
double g_truceLastDeathAt = 0.0, g_truceNoDeathWarnAt = -1e9;  // 0.5.13 C: 60 s no-death diagnostic during a truce
int g_airWavesSent = 0;

void refreshStartLabel();
void stopWar(const char* reason);
// 0.5.13 ally assist (player-defence standoff): entry points defined with the ally module before buildMenus.
void endAllyAssist(const char* why, bool cooldown = true);
void registerAllyHotkey();
void allyOnShutdown();
// 0.5.13 manhunt toggle (defined with the manhunt module before buildMenus); early declarations for callers above.
void manhuntPass(double dt);
void manhuntClearAll(bool restoreOrders);
constexpr float kAllyManhuntRadius = 150.f;
constexpr int kHuntAmbientMax = 32;  // unadopted ambient law handles kept from the truce scan for hunting
extern int g_manhunt, g_huntAmbientCount, g_huntOrders, g_huntMoves, g_huntFights, g_huntSearches, g_huntStuckTotal;
extern int g_huntIdlePeds, g_huntIdleDetects, g_huntIdleUp, g_huntIdleCloseIns, g_huntIdleSwitches;  // 0.5.13 idle-in-combat
extern int g_huntWarStarts, g_huntDeathsActive, g_huntAllyBase[9];
extern double g_huntNow, g_huntWarTime, g_huntAllyTime;
extern bool g_huntWarOn, g_huntAllyOn;
extern KeroHandle g_huntAmbient[];
extern KeroVec3 g_huntAmbientPos[], g_huntAllyCentre;
void manhuntResetFighter(Fighter& f);

// ---- small helpers ------------------------------------------------------------------------------
int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
bool handleValid(const KeroHandle& h) { return h.a || h.b; }
bool sameHandle(const KeroHandle& a, const KeroHandle& b) { return a.a == b.a && a.b == b.b; }
float dist3(const KeroVec3& a, const KeroVec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
unsigned rnd() {
    g_rndState = g_rndState * 1664525u + 1013904223u;
    return g_rndState >> 8;
}
float rndAngle() { return float(rnd() % 3600u) * 0.1f * (kPi / 180.f); }
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Kerosene may or may not have the 0.2.1 placement extension yet; use it only when the header declares it, and
// keep q.size = sizeof q so an older engine sees only the fields it knows.
template <typename T, typename = void>
struct HasSpawnSeed : std::false_type {};
template <typename T>
struct HasSpawnSeed<T, std::void_t<decltype(std::declval<T&>().seed)>> : std::true_type {};
template <typename T, typename = void>
struct HasSpawnSeparation : std::false_type {};
template <typename T>
struct HasSpawnSeparation<T, std::void_t<decltype(std::declval<T&>().min_separation)>> : std::true_type {};
template <typename T, typename = void>
struct HasSpawnAvoidPlayer : std::false_type {};
template <typename T>
struct HasSpawnAvoidPlayer<T, std::void_t<decltype(std::declval<T&>().avoid_player)>> : std::true_type {};
// 0.2.2 cover extension: the field is the reliable compile-time witness. Preference is a soft hint.
template <typename T, typename = void>
struct HasSpawnCoverFrom : std::false_type {};
template <typename T>
struct HasSpawnCoverFrom<T, std::void_t<decltype(std::declval<T&>().cover_from)>> : std::true_type {};

#if defined(KEROSENE_SPAWN_PREFER_COVER)
constexpr uint32_t kSpawnPreferCover = KEROSENE_SPAWN_PREFER_COVER;
#else
constexpr uint32_t kSpawnPreferCover = 32u;  // value the 0.2.2 placement extension appends after USE_PLACEMENT
#endif
constexpr bool kSpawnCoverSupported = HasSpawnCoverFrom<KeroSpawnQuery>::value;
// 0.5.13 indoor allies (World API 1.20 fork): with AVOID_ROOF and the player under a roof the NO_STREET_FALLBACK bit
// stops the host falling back to street-level points outside, so an ally is only placed on the player's own floor or
// NOT_FOUND. Older headers lack the bit (0: ignored) and keep the old behaviour.
#if defined(KEROSENE_SPAWN_NO_STREET_FALLBACK)
constexpr uint32_t kSpawnNoStreetFallback = KEROSENE_SPAWN_NO_STREET_FALLBACK;
#else
constexpr uint32_t kSpawnNoStreetFallback = 0u;
#endif

void setSpawnHints(KeroSpawnQuery& q, uint32_t seed) {
    if constexpr (HasSpawnSeed<KeroSpawnQuery>::value) q.seed = seed;
    if constexpr (HasSpawnSeparation<KeroSpawnQuery>::value) q.min_separation = 2.0f;
    if constexpr (HasSpawnAvoidPlayer<KeroSpawnQuery>::value) q.avoid_player = 8.0f;
    (void)q;
    (void)seed;
}

// Added in a template so an older header (no cover_from) still compiles: the discarded branch is never instantiated.
template <typename Q>
void setSpawnCoverHint(Q& q, bool on, const KeroVec3& cover) {
    if constexpr (HasSpawnCoverFrom<Q>::value) {
        if (on) {
            q.flags |= kSpawnPreferCover;
            q.cover_from = cover;
        }
    } else {
        (void)q;
        (void)on;
        (void)cover;
    }
}

// Faction sectors: one slice of the circle per faction, rotated by a random base each war. Anchors scale with
// the radius (0.4 x r, floor 20 m) so a 300 m zone actually spreads the factions out instead of stacking them.
float anchorDistance() { return std::max(20.f, float(g_radius) * 0.4f); }
float perPedRadius() { return clampf(float(g_radius) * 0.15f, 3.f, 45.f); }
KeroVec3 factionAnchor(int faction, const KeroVec3& centre) {
    const float a = g_sectorAngle[faction];
    const float d = anchorDistance();
    KeroVec3 p{};
    p.x = centre.x + std::cos(a) * d;
    p.y = centre.y + std::sin(a) * d;
    p.z = centre.z;
    return p;
}
// 0.5.13 spawn balance: alternative anchors for a faction on its own sector angle, pulled toward the zone centre
// (still its own side; nearest is 4 m from the centre) where the player's floor - and so the host's roof/interior
// check - is most likely to accept ground. Step 0 is the normal anchor; alternatives never move outward. With the
// unchanged spawn ring (at most 0.5 x radius) the farthest query centre stays inside 0.7 x radius of the zone centre.
// UI fiber only (startWar, updateWaves, relocatePass): reads g_sectorAngle and g_radius snapshots taken at war
// start. Worker jobs log the distances stored in their ctx at post time and never call this.
float anchorDistanceForStep(int step) {
    if (step <= 0) return anchorDistance();
    const float r = float(g_radius);
    const float d = step == 1 ? std::max(kAnchorAlt1Min, r * kAnchorAlt1Frac)
                              : std::max(kAnchorAlt2Min, r * kAnchorAlt2Frac);
    return std::min(anchorDistance(), d);
}
KeroVec3 factionAnchorAt(int faction, const KeroVec3& centre, int step) {
    const float a = g_sectorAngle[faction];
    const float d = anchorDistanceForStep(step);
    KeroVec3 p{};
    p.x = centre.x + std::cos(a) * d;
    p.y = centre.y + std::sin(a) * d;
    p.z = centre.z;
    return p;
}

constexpr uint64_t kMurmurC1 = 0x87c37b91114253d5ULL;
constexpr uint64_t kMurmurC2 = 0x4cf5ad432745937fULL;
inline uint64_t rotl64(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
inline uint64_t fmix64(uint64_t k) {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdULL;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ULL;
    k ^= k >> 33;
    return k;
}

// Game model key: low 64 bits of MurmurHash3_x64_128 (seed 0) of the lower-case name.
uint64_t modelKey(const char* name) {
    char buf[128];
    size_t len = 0;
    if (name) {
        while (name[len] && len + 1 < sizeof buf) {
            char c = name[len];
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
            buf[len] = c;
            ++len;
        }
    }
    buf[len] = 0;
    const uint8_t* data = reinterpret_cast<const uint8_t*>(buf);
    const size_t nblocks = len / 16;
    uint64_t h1 = 0, h2 = 0;
    for (size_t i = 0; i < nblocks; ++i) {
        uint64_t k1 = 0, k2 = 0;
        std::memcpy(&k1, data + i * 16, 8);
        std::memcpy(&k2, data + i * 16 + 8, 8);
        k1 *= kMurmurC1;
        k1 = rotl64(k1, 31);
        k1 *= kMurmurC2;
        h1 ^= k1;
        h1 = rotl64(h1, 27);
        h1 += h2;
        h1 = h1 * 5 + 0x52dce729;
        k2 *= kMurmurC2;
        k2 = rotl64(k2, 33);
        k2 *= kMurmurC1;
        h2 ^= k2;
        h2 = rotl64(h2, 31);
        h2 += h1;
        h2 = h2 * 5 + 0x38495ab5;
    }
    const uint8_t* tail = data + nblocks * 16;
    uint64_t k1 = 0, k2 = 0;
    switch (len & 15) {
    case 15: k2 ^= uint64_t(tail[14]) << 48; [[fallthrough]];
    case 14: k2 ^= uint64_t(tail[13]) << 40; [[fallthrough]];
    case 13: k2 ^= uint64_t(tail[12]) << 32; [[fallthrough]];
    case 12: k2 ^= uint64_t(tail[11]) << 24; [[fallthrough]];
    case 11: k2 ^= uint64_t(tail[10]) << 16; [[fallthrough]];
    case 10: k2 ^= uint64_t(tail[9]) << 8; [[fallthrough]];
    case 9:
        k2 ^= uint64_t(tail[8]);
        k2 *= kMurmurC2;
        k2 = rotl64(k2, 33);
        k2 *= kMurmurC1;
        h2 ^= k2;
        [[fallthrough]];
    case 8: k1 ^= uint64_t(tail[7]) << 56; [[fallthrough]];
    case 7: k1 ^= uint64_t(tail[6]) << 48; [[fallthrough]];
    case 6: k1 ^= uint64_t(tail[5]) << 40; [[fallthrough]];
    case 5: k1 ^= uint64_t(tail[4]) << 32; [[fallthrough]];
    case 4: k1 ^= uint64_t(tail[3]) << 24; [[fallthrough]];
    case 3: k1 ^= uint64_t(tail[2]) << 16; [[fallthrough]];
    case 2: k1 ^= uint64_t(tail[1]) << 8; [[fallthrough]];
    case 1:
        k1 ^= uint64_t(tail[0]);
        k1 *= kMurmurC1;
        k1 = rotl64(k1, 31);
        k1 *= kMurmurC2;
        h1 ^= k1;
        break;
    default: break;
    }
    h1 ^= len;
    h2 ^= len;
    h1 += h2;
    h2 += h1;
    h1 = fmix64(h1);
    h2 = fmix64(h2);
    h1 += h2;
    return h1;
}

bool hasWorld(const KeroseneApiV1* api) {
    return api && KEROSENE_API_HAS(api, player_pos) && KEROSENE_API_HAS(api, wanted_get) &&
           KEROSENE_API_HAS(api, wanted_clear) && KEROSENE_API_HAS(api, peds_near) &&
           KEROSENE_API_HAS(api, ped_info) && KEROSENE_API_HAS(api, side_create) &&
           KEROSENE_API_HAS(api, side_relation) && KEROSENE_API_HAS(api, ped_set_side) &&
           KEROSENE_API_HAS(api, ped_fight) && KEROSENE_API_HAS(api, ped_go_to) &&
           KEROSENE_API_HAS(api, ped_combat_style) && KEROSENE_API_HAS(api, ped_arm_set) &&
           KEROSENE_API_HAS(api, spawn_ped_placed) && KEROSENE_API_HAS(api, despawn);
}
bool hasBlips(const KeroseneApiV1* api) {
    return api && KEROSENE_API_HAS(api, blip_attach) && KEROSENE_API_HAS(api, blip_remove);
}
bool hasPlayerRelation() {
    return g_api && (KEROSENE_API_HAS(g_api, player_side_relation) || KEROSENE_API_HAS(g_api, player_side_relation_ex));
}
// 0.5.13 ABI 1.15 feature gates. Each falls back to the pre-1.15 behaviour when missing; startWar logs the missing
// set once per war.
bool hasPlayerRelationEx() {
    return g_api && KEROSENE_API_HAS(g_api, player_side_relation_ex) && g_api->player_side_relation_ex != nullptr;
}
bool hasPlayerPedApi() {
    return g_api && KEROSENE_API_HAS(g_api, player_ped) && g_api->player_ped != nullptr;
}
bool hasClearTasks() {
    return g_api && KEROSENE_API_HAS(g_api, ped_clear_tasks) && g_api->ped_clear_tasks != nullptr;
}
bool hasHurtByPlayer() {
    return g_api && KEROSENE_API_HAS(g_api, ped_hurt_by_player) && g_api->ped_hurt_by_player != nullptr;
}
// One relation write. With player_side_relation_ex the friendly direction (RESPECT/COMPANION) is paired with the
// player's side NEUTRAL, which is expected (not proven) to stop the game blocking the player's shots at them; a
// hostile level (HATE) is written both ways. Older hosts get the old two-way player_side_relation.
int32_t writePlayerRelation(uint32_t side, int32_t level) {
    if (hasPlayerRelationEx()) {
        const bool friendly = level == KEROSENE_REL_RESPECT || level == KEROSENE_REL_COMPANION;
        return g_api->player_side_relation_ex(g_api->context, side, level, friendly ? KEROSENE_REL_NEUTRAL : level);
    }
    if (g_api && KEROSENE_API_HAS(g_api, player_side_relation) && g_api->player_side_relation)
        return g_api->player_side_relation(g_api->context, side, level);
    return KEROSENE_NOT_ACTIVE;
}
bool hasPedAccuracy() { return g_api && KEROSENE_API_HAS(g_api, ped_accuracy); }
bool hasBlipColour() { return g_api && KEROSENE_API_HAS(g_api, blip_colour); }
// Every field the car waves use, so an older Kerosene hides the whole feature instead of half-running it.
bool hasCars() {
    return g_api && KEROSENE_API_HAS(g_api, spawn_vehicle_crew) && KEROSENE_API_HAS(g_api, find_road_spawn) &&
           KEROSENE_API_HAS(g_api, road_node_toward) && KEROSENE_API_HAS(g_api, vehicle_prepare) &&
           KEROSENE_API_HAS(g_api, vehicle_drive_to_ex) && KEROSENE_API_HAS(g_api, vehicle_wander) &&
           KEROSENE_API_HAS(g_api, vehicle_info) && KEROSENE_API_HAS(g_api, vehicle_unload) &&
           KEROSENE_API_HAS(g_api, despawn);
}
bool hasGiveWeapon() { return g_api && KEROSENE_API_HAS(g_api, ped_give_weapon); }
bool hasAmmoSet() { return g_api && KEROSENE_API_HAS(g_api, ped_ammo_set); }
bool hasAmmoGet() { return g_api && KEROSENE_API_HAS(g_api, ped_ammo_get); }
// 0.5.13 lane old-gun (ABI 1.19): the host's waited removal of one weapon hash (ped_remove_weapon_wait: the guarded
// _REMOVE_PED_WEAPONS_OF_TYPE transaction, looped and read back until the hash is confirmed gone). Older hosts lack
// the field; the upgrade then keeps the installed behaviour (old gun left in the inventory untracked).
bool hasRemoveWeaponWait() { return g_api && KEROSENE_API_HAS(g_api, ped_remove_weapon_wait); }

// ---- finite ammo helpers (0.5.5) -------------------------------------------------------------
// 0.5.5 review (M2): the war snapshot is the only rule. startWar copies the live settings into
// g_warFiniteAmmo / g_warAmmoBudgetIdx / g_warAmmoEmpty; every arm site, the empty pass, resupply and the melee
// queues read only those, so turning Finite Ammo on/off or changing the budget mid-war applies to the next war.
const int kAmmoBudgets[4] = {60, 120, 240, 480};
bool g_allyAssistActive = false;
bool g_allyFinite = false;
int g_allyBudgetIdx = 1;
int ammoBudget() { return kAmmoBudgets[clampInt(g_warFiniteAmmo ? g_warAmmoBudgetIdx : g_allyBudgetIdx, 0, 3)]; }
// 0.5.13 ally assist: its own finite-ammo snapshot (standalone when the war is off) honoured by warAmmoOn/ammoBudget.
bool warAmmoOn() { return (g_warFiniteAmmo || (g_allyAssistActive && g_allyFinite)) && hasAmmoSet(); }
// "When Empty" mode in force for this war (0 melee, 1 retreat, 2 resupply).
int ammoEmptyMode() { return clampInt(g_warAmmoEmpty, 0, 2); }
// ABI 1.3 contract: Melee asks Kerosene itself to strip the empty weapon (STRIP_WHEN_EMPTY); Retreat and Resupply
// keep the gun in hand and only use FINITE.
uint32_t ammoSetFlags() {
    return uint32_t(KEROSENE_AMMO_FINITE) | (ammoEmptyMode() == 0 ? uint32_t(KEROSENE_AMMO_STRIP_WHEN_EMPTY) : 0u);
}
// Proven melee weapon from Kerosene's weapons.txt catalog (Bodyguards+ gives it reliably): Baseball Bat.
const uint32_t kAmmoMeleeHash = 0x29E48687u;
void logAmmoUnavailableOnce() {  // setting on but this Kerosene build has no ped_ammo_set: say so once per session
    if (!g_ammoUnavailableLogged) {
        g_ammoUnavailableLogged = true;
        logLine(KEROSENE_LOG_WARNING,
                "ammo: Finite Ammo is on but this Kerosene has no ped_ammo_set; ammo stays infinite this session");
    }
}
// 0.5.5 review (Low): ammo warnings are rate limited: at most one line per 10 s per reason, from either fiber.
enum {
    AMMO_WARN_SET = 0,
    AMMO_WARN_RESTORE = 1,
    AMMO_WARN_MELEE = 2,
    AMMO_WARN_FALLBACK = 3,       // 0.5.12: melee fallback bat given to a fighter with no weapon in hand
    AMMO_WARN_FALLBACK_FAIL = 4,  // 0.5.12: that bat give failed too (fighter stays unarmed)
    AMMO_WARN_NOWEAPON = 5,       // 0.5.12: arm check found no weapon in hand
    AMMO_WARN_FIGHTS = 6,         // 0.5.12: no-gun fighters ordered to fight this retarget pass
    AMMO_WARN_UNSUPPORTED = 7,    // 0.5.13 final review M-C: weapon 0 read UNSUPPORTED without the ARMED flag
    AMMO_WARN_LAUNCHER = 8,       // 0.5.13: launcher assignment / confirm / target-kind / re-equip lines
    AMMO_WARN_UPGRADE = 9,        // 0.5.13 lane 1: tier-rise upgrade gave a new gun / kept the old one
    AMMO_WARN_COUNT = 10
};
std::mutex g_ammoWarnMutex;
double g_ammoWarnAt[AMMO_WARN_COUNT] = {-1e9, -1e9, -1e9, -1e9, -1e9, -1e9, -1e9, -1e9, -1e9, -1e9};
bool ammoWarnDue(int reason) {
    if (reason < 0 || reason >= AMMO_WARN_COUNT) return false;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    std::lock_guard<std::mutex> lock(g_ammoWarnMutex);
    if (now - g_ammoWarnAt[reason] < 10.0) return false;
    g_ammoWarnAt[reason] = now;
    return true;
}

// Worker fiber: make the ped use up `total` rounds of its current weapon (weapon 0) under this war's snapshot
// (g_warFiniteAmmo, budget and When Empty). Returns KEROSENE_OK or the ped_ammo_set error; non-OK is never fatal
// and is logged rate limited (one line per 10 s per reason). KEROSENE_BAD_ARG means nothing is in hand (weapon 0
// with empty hands): callers re-give first (resupply / melee paths) instead of relying on this set.
// 0.5.13 (A): weapon may name the gun hash just given (Kerosene tracks it by hash whether or not it is in hand);
// 0 stays "the weapon in hand now" and keeps the old BAD_ARG-on-empty-hands behaviour.
int32_t applyFiniteAmmo(KeroHandle ped, int total, uint32_t weapon = 0) {
    if (!(g_warFiniteAmmo || (g_allyAssistActive && g_allyFinite)) || !handleValid(ped)) return KEROSENE_ERROR;
    if (!hasAmmoSet()) {
        logAmmoUnavailableOnce();
        return KEROSENE_ERROR;
    }
    if (total < 0) total = 0;
    // 0.5.13 review B2: STRIP_WHEN_EMPTY only on a set with rounds to spend. A set at 0 (carry / restore at 0, a
    // dry-gun re-track) is FINITE only, so the gun stays the dry tracked gun in hand and When Empty takes over
    // (a 0-round STRIP set would be spent at once on a host with the strip-at-0 fix and strip the new gun).
    const uint32_t flags = total > 0 ? ammoSetFlags() : uint32_t(KEROSENE_AMMO_FINITE);
    const char* flagName = (flags & KEROSENE_AMMO_STRIP_WHEN_EMPTY) ? "FINITE|STRIP" : "FINITE";
    const int32_t rc = g_api->ped_ammo_set(g_api->context, ped, weapon, total, flags);
    if (rc == KEROSENE_UNSUPPORTED) {
        // 0.5.5 review (Low): not fatal and not repeated; one "untracked" line per session.
        if (!g_ammoUntrackedLogged) {
            g_ammoUntrackedLogged = true;
            logLine(KEROSENE_LOG_INFO,
                    "ammo: ped_ammo_set answered KEROSENE_UNSUPPORTED (ped not tracked); fighter stays infinite");
        }
    } else if (rc == KEROSENE_BAD_ARG) {
        if (ammoWarnDue(AMMO_WARN_SET))
            logf(KEROSENE_LOG_WARNING, "ammo: ped_ammo_set(%s, %d rounds) skipped: nothing in hand (rc %d)", flagName,
                 total, int(rc));
    } else if (rc == KEROSENE_BAD_HANDLE) {
        // 0.5.13: the old text called every non-OK, non-BAD_ARG answer "fighter stays infinite", but rc 3 is
        // KEROSENE_BAD_HANDLE: the ped is gone, dead or not owned by this addon, not an infinite-ammo verdict.
        if (ammoWarnDue(AMMO_WARN_SET))
            logf(KEROSENE_LOG_WARNING,
                 "ammo: ped_ammo_set(%s, %d rounds) skipped rc 3 (KEROSENE_BAD_HANDLE: ped is gone or not owned)",
                 flagName, total);
    } else if (rc != KEROSENE_OK) {
        if (ammoWarnDue(AMMO_WARN_SET))
            logf(KEROSENE_LOG_WARNING, "ammo: ped_ammo_set(%s, %d rounds) failed rc %d; fighter stays infinite", flagName,
                 total, int(rc));
    }
    // Worker callers never touch g_fighters: Fighter::ammoFinite is set on the UI fiber when the row is pushed.
    return rc;
}

// Worker fiber only (ped_ammo_set is worker-only): a set without FINITE untracks the ped, which restores the game's
// default ammo behaviour. 0.5.5 review (M3): per the Kerosene contract the untrack runs first and returns OK even
// when the ped has no weapon in hand (weapon 0 only resolves what is tracked; it is not a BAD_ARG here), so the
// restore works for stripped/empty hands too. Callers on the UI fiber queue ammoReleaseJob instead.
int32_t restoreGameAmmo(KeroHandle ped) {
    if (!g_api || !handleValid(ped) || !hasAmmoSet()) return KEROSENE_ERROR;
    const int32_t rc = g_api->ped_ammo_set(g_api->context, ped, 0u, 0, 0);
    if (rc != KEROSENE_OK && ammoWarnDue(AMMO_WARN_RESTORE))
        logf(KEROSENE_LOG_WARNING, "ammo: untrack (ped_ammo_set without FINITE) failed rc %d; ped stays tracked", int(rc));
    return rc;
}

// Worker -> UI results for ARM_MELEE / ARM_RESUPPLY. The worker cannot touch g_fighters, so armJob posts the
// outcome here and ammoEmptyPass drains it on the UI fiber: clears the pending flags and decides on a retry.
struct AmmoJobResult {
    KeroHandle h{};
    int kind = 0;
    int32_t rc = KEROSENE_OK;
    // 0.5.12 no-weapon check outcome from the worker: 0 unarmed, 1 armed, 2 melee fallback given, -1 not checked.
    int weapon = -1;
    uint32_t gunHash = 0;  // 0.5.13 (A): hash of the primary gun a give loadout landed (0 = none / not checked)
    unsigned epoch = 0;
    // 0.5.13 review low: war the result belongs to; a result from another war is dropped
    int upgradeOutcome = 0;  // 0.5.13 review M2: tier-rise upgrade item: 1 kept the old gun, 2 re-armed, 3 dropped
    // 0.5.13 re-review M1: true when a give loadout ran and r.gunHash is the authoritative new hash (even 0);
    // false keeps the fighter's existing gunHash (a read-only armed verdict must not wipe it).
    bool gunHashGiven = false;
    // 0.5.13 launcher roles (ARM_LAUNCHER_EQUIP / launcher results): the launcher hash and whether the give landed.
    uint32_t launcherHash = 0;
    bool launcherOk = false;
    unsigned seq = 0;  // 0.5.13 review B3: arm-queue seq of the item / job that produced this result
};
std::vector<AmmoJobResult> g_ammoJobResults;
std::mutex g_ammoResultMutex;
// 0.5.13 review: seated aircraft passengers are NOT Fighters and When Empty/resupply never reaches them, so they
// must stay uncapped (normal game ammo) after every arm step. The UI records the seated passenger handles here
// (mutex-guarded: the worker arm jobs read it) and removes them when they rappel/leave; postAmmoResult untracks any
// handle still in this list, so no arm path (give, deferred recheck, repair) leaves a seated passenger capped.
std::mutex g_airSeatMutex;
std::vector<KeroHandle> g_airSeatPeds;
void airSeatMark(const KeroHandle& h, bool seated) {
    std::lock_guard<std::mutex> lock(g_airSeatMutex);
    for (size_t i = 0; i < g_airSeatPeds.size();) {
        if (sameHandle(g_airSeatPeds[i], h)) g_airSeatPeds.erase(g_airSeatPeds.begin() + std::ptrdiff_t(i));
        else ++i;
    }
    if (seated && handleValid(h)) g_airSeatPeds.push_back(h);
}
bool isAircrewPed(const KeroHandle& h) {
    std::lock_guard<std::mutex> lock(g_airSeatMutex);
    for (const KeroHandle& x : g_airSeatPeds)
        if (sameHandle(x, h)) return true;
    return false;
}
void airSeatClear() {
    std::lock_guard<std::mutex> lock(g_airSeatMutex);
    g_airSeatPeds.clear();
}
// Worker -> UI result for the 0.5.13 seat gun trial: the delayed in-hand verdict for one candidate gun.
// Kept apart from AmmoJobResult, which is routed to Fighters only (seated aircrew are not Fighters).
enum { SEAT_VERDICT_REFUSED = 0, SEAT_VERDICT_HELD = 1, SEAT_VERDICT_UNKNOWN = 2 };
struct SeatGunResult {
    KeroHandle h{};
    uint32_t hash = 0;
    int verdict = SEAT_VERDICT_UNKNOWN;
    int32_t readRc = -1;        // deciding ped_ammo_get(ped, 0) rc (second read if one was taken); -1 = no read
    int32_t read1Rc = -1;       // first held read rc after the settle; -1 = not taken
    int32_t read2Rc = -1;       // held read rc after the one re-equip; -1 = no re-equip / not taken
    int32_t reequipRc = -1;     // ammo-0 re-equip give rc; -1 = not attempted
    int32_t giveRc = KEROSENE_OK;   // ped_give_weapon rc of the candidate
    int32_t trackRc = KEROSENE_OK;  // ped_ammo_set (temporary FINITE-only tracking) rc
    unsigned trial = 0;         // the seat's trial token this result belongs to
    unsigned epoch = 0;         // war the verdict belongs to (stale ones are dropped)
};
std::vector<SeatGunResult> g_seatGunResults;
std::mutex g_seatGunResultMutex;
void postSeatGunResult(const KeroHandle& h, uint32_t hash, int verdict, int32_t readRc, int32_t read1Rc,
                       int32_t read2Rc, int32_t reequipRc, int32_t giveRc, int32_t trackRc, unsigned trial,
                       unsigned epoch) {
    std::lock_guard<std::mutex> lock(g_seatGunResultMutex);
    g_seatGunResults.push_back(SeatGunResult{h, hash, verdict, readRc, read1Rc, read2Rc, reequipRc, giveRc, trackRc,
                                             trial, epoch ? epoch : g_warEpoch.load()});
}
void postAmmoResult(const KeroHandle& h, int kind, int32_t rc, int weapon = -1, uint32_t gunHash = 0,
                    int upgradeOutcome = 0, unsigned epochStamp = 0, bool gunHashGiven = false,
                    uint32_t launcherHash = 0, bool launcherOk = false, unsigned seq = 0) {
    if (!g_api || !g_live) return;
    // 0.5.13 review 1: a seated aircraft passenger is never capped (no When Empty/resupply reaches him).
    if (isAircrewPed(h)) restoreGameAmmo(h);
    std::lock_guard<std::mutex> lock(g_ammoResultMutex);
    g_ammoJobResults.push_back(AmmoJobResult{h, kind, rc, weapon, gunHash, epochStamp ? epochStamp : g_warEpoch.load(),
                                             upgradeOutcome, gunHashGiven, launcherHash, launcherOk, seq});
}
// Worker job: untrack a released adopted recruit (default ammo back), then hand the ped back to the game. Both steps
// must run in that order on the worker: ped_ammo_set is worker-only and needs the ped still owned.
struct AmmoReleaseCtx {
    std::vector<KeroHandle> releaseAdopted;
};
void ammoReleaseJob(void* user) {
    AmmoReleaseCtx* ctx = static_cast<AmmoReleaseCtx*>(user);
    if (!ctx) return;
    if (g_api)
        for (KeroHandle h : ctx->releaseAdopted) {
            if (!handleValid(h)) continue;
            restoreGameAmmo(h);
            if (KEROSENE_API_HAS(g_api, ped_release)) g_api->ped_release(g_api->context, h);
        }
    delete ctx;
}
bool hasAdopt() { return g_api && KEROSENE_API_HAS(g_api, ped_adopt) && KEROSENE_API_HAS(g_api, ped_release); }
bool hasAircraft() {
    return g_api && KEROSENE_API_HAS(g_api, spawn_air_crew) && KEROSENE_API_HAS(g_api, air_task) &&
           KEROSENE_API_HAS(g_api, ped_rappel) && KEROSENE_API_HAS(g_api, entity_height_above_ground);
}

// ---- escalation loadouts ------------------------------------------------------------------------
int armSetForTier(int tier) { return tier <= 1 ? 0 : (tier == 2 ? 1 : 2); }

// Which weapon tier a fighter from this faction draws from. Police skew to rifles at T1-2; gangs and
// locals keep SMGs and shotguns until T3.
int weaponTierFor(int type, int tier) {
    if (tier <= 0) return 0;
    if (tier >= 3) return tier;
    return type == FT_LAW ? 2 : 1;
}

// Worker fiber: a T0 sidearm plus the tier primary (T0-T3: first usable hash of the tier list; T4: weighted mix
// from kT4Guns, see pickT4Weighted).
// 0.4.1: gives are counted per hash; three failures blacklist that hash and the ped falls back to ped_arm_set.
// 0.5.4: only KEROSENE_OK is a success. The old 3/5 "still running"/"done" constants were Kerosene's internal
// give-item task states (ViceHook.log "give item HASH: frame 0/1 status 3/5"), not ped_give_weapon returns:
// the vendored API returns KEROSENE_OK only once HAS_PED_GOT_WEAPON is true, otherwise KEROSENE_ERROR.
bool weaponGiveAttempt(KeroHandle ped, uint32_t hash, int ammo, int equip, const char* table = "?", int slot = -1) {
    if (!hasGiveWeapon()) return false;
    const int32_t rc = g_api->ped_give_weapon(g_api->context, ped, hash, ammo, equip);
    std::lock_guard<std::mutex> lock(g_weaponMutex);
    if (rc == KEROSENE_OK) {
        ++g_weaponOk;
        // A success breaks the failure streak: only consecutive failures blacklist a hash. The learned record and
        // its blacklisted flag stay for the session; clearing failures here starts any later streak from zero.
        for (int i = 0; i < g_weaponFailUsed; ++i)
            if (g_weaponFails[i].hash == hash) {
                g_weaponFails[i].failures = 0;
                break;
            }
        return true;
    }
    if (rc == KEROSENE_BAD_HANDLE) {
        // 0.5.13 review F7: BAD_HANDLE is the ped gone, dead or no longer owned (e.g. deleted during the host's
        // seated-equip diagnostic wait), not a verdict on this weapon hash. The give did not land, but it never counts
        // towards the hash's failure memory or blacklist.
        ++g_weaponFailed;
        return false;
    }
    ++g_weaponFailed;
    WeaponHashFail* slotRec = nullptr;
    for (int i = 0; i < g_weaponFailUsed; ++i)
        if (g_weaponFails[i].hash == hash) slotRec = &g_weaponFails[i];
    if (!slotRec && g_weaponFailUsed < kMaxWeaponHashes) {
        slotRec = &g_weaponFails[g_weaponFailUsed++];
        slotRec->hash = hash;
        slotRec->table = table;
        slotRec->slot = slot;
    }
    if (slotRec) {
        ++slotRec->failures;
        if (slotRec->failures >= 3 && !slotRec->blacklisted) {
            slotRec->blacklisted = true;
            ++g_weaponBlacklisted;
            if (!slotRec->reported) {
                slotRec->reported = true;
                logf(KEROSENE_LOG_WARNING,
                     "weapon hash %08X (%s slot %d): blacklisted after %d failed gives; using ped_arm_set; kept "
                     "for this session",
                     unsigned(hash), slotRec->table, slotRec->slot, slotRec->failures);
            }
        }
    }
    return false;
}

bool weaponHashBlacklisted(uint32_t hash) {
    std::lock_guard<std::mutex> lock(g_weaponMutex);
    for (int i = 0; i < g_weaponFailUsed; ++i)
        if (g_weaponFails[i].hash == hash) return g_weaponFails[i].blacklisted;
    return false;
}

// First usable hash of a list, or -1 when every one is blacklisted.
int pickWeaponIndex(uint32_t const* list, int count) {
    for (int i = 0; i < count; ++i)
        if (!weaponHashBlacklisted(list[i])) return i;
    return -1;
}

// 0.5.13 gear-weapons: weighted T4 primary pick. Skips hashes already tried in this call (triedMask bit i = kT4Guns
// index i; bit kT4GunCount = the launcher fallback hash) and blacklisted hashes; their weight goes to the remaining
// entries (a weighted draw over the usable total). allowLaunchers false (a repair / restore / resupply of a known
// ordinary-gun fighter) drops the launcher share as well, so a rifleman is never turned into a launcher carrier.
// The launcher share resolves to the H-AT unless it is blacklisted or its give already failed in this call, then
// to the fallback hash; when neither is usable the launcher share is dropped and its weight redistributed over the
// other guns. Returns false when nothing is usable at all.
struct T4Pick {
    uint32_t hash = 0;
    T4GunKind kind = T4K_ASSAULT_RIFLE;
    int slot = -1;       // table slot for the failure memo (kT4Guns index, or kT4GunCount for the fallback)
    uint32_t triedBit = 0;
};
// Hash the launcher share resolves to in this call, or 0 when neither launcher hash is usable.
uint32_t t4LauncherHashFor(uint32_t triedMask) {
    for (int i = 0; i < kT4GunCount; ++i) {
        if (kT4Guns[i].kind != T4K_LAUNCHER) continue;
        if (!(triedMask & (1u << i)) && !weaponHashBlacklisted(kT4Guns[i].hash)) return kT4Guns[i].hash;
    }
    const uint32_t fallbackBit = 1u << kT4GunCount;
    if (!(triedMask & fallbackBit) && !weaponHashBlacklisted(kT4LauncherFallbackHash)) return kT4LauncherFallbackHash;
    return 0;
}
bool pickT4Weighted(uint32_t triedMask, bool allowLaunchers, T4Pick& out) {
    const uint32_t launcherHash = allowLaunchers ? t4LauncherHashFor(triedMask) : 0u;  // never the fallback if disallowed
    int total = 0;
    for (int i = 0; i < kT4GunCount; ++i) {
        if (triedMask & (1u << i)) continue;
        if (kT4Guns[i].kind == T4K_LAUNCHER) {
            if (launcherHash != 0) total += kT4Guns[i].weight;
            continue;
        }
        if (kT4Guns[i].weight <= 0 || weaponHashBlacklisted(kT4Guns[i].hash)) continue;
        total += kT4Guns[i].weight;
    }
    if (total <= 0) return false;
    int roll = int(rnd() % unsigned(total));
    for (int i = 0; i < kT4GunCount; ++i) {
        if (triedMask & (1u << i)) continue;
        const bool launcher = kT4Guns[i].kind == T4K_LAUNCHER;
        if (launcher) {
            if (launcherHash == 0) continue;
        } else if (kT4Guns[i].weight <= 0 || weaponHashBlacklisted(kT4Guns[i].hash)) {
            continue;
        }
        if (roll < kT4Guns[i].weight) {
            const bool fallback = launcher && launcherHash != kT4Guns[i].hash;
            out.hash = launcher ? launcherHash : kT4Guns[i].hash;
            out.kind = kT4Guns[i].kind;
            out.slot = fallback ? kT4GunCount : i;
            out.triedBit = fallback ? (1u << kT4GunCount) : (1u << i);
            return true;
        }
        roll -= kT4Guns[i].weight;
    }
    return false;
}

// 0.5.13 lane old-gun (ABI 1.19): the primary a tier-rise upgrade will try FIRST, picked without giving anything, so
// the worker can decide about removing the old gun before the give: the game's class remove would otherwise also
// take a new gun of the same carry class, so it must run before the give - and when the draw is the old gun itself
// there is nothing to remove. giveWeaponsFor then tries exactly this hash as its first attempt (same weights, same
// retry loop, still at most kT4GiveAttemptsMax gives). A null plan keeps the old behaviour.
struct PrimaryPlan {
    uint32_t hash = 0;
    T4GunKind kind = T4K_ASSAULT_RIFLE;
    int slot = -1;       // table slot for the failure memo (kT4Guns index / fallback, or kTierWeapons slot)
    uint32_t triedBit = 0;  // kT4Guns tried mask bit for the T4 mix (0 for tiers 0-3)
    int tier = 0;        // weapon tier of the pick: 4 for the T4 mix, else the kTierWeapons row
};
bool planPrimaryGive(int type, int tier, bool allowLaunchers, PrimaryPlan& out) {
    out = PrimaryPlan();
    if (tier >= 4) {
        T4Pick p;
        if (!pickT4Weighted(0u, allowLaunchers, p)) return false;
        out.hash = p.hash;
        out.kind = p.kind;
        out.slot = p.slot;
        out.triedBit = p.triedBit;
        out.tier = 4;
        return true;
    }
    const int pt = weaponTierFor(type, tier);
    const int s = pickWeaponIndex(kTierWeapons[pt], kTierWeaponCount[pt]);
    if (s < 0) return false;
    out.hash = kTierWeapons[pt][s];
    out.slot = s;
    out.tier = pt;
    return true;
}

// Returns the ped_ammo_set result when a finite budget was applied, else KEROSENE_OK (or KEROSENE_ERROR without
// ped_give_weapon). Resupply uses the result to decide whether the attempt worked. 0.5.12: `gaveOut` (optional)
// reports whether any ped_give_weapon give actually landed (false = everything failed and ped_arm_set ran).
// 0.5.13 (A): gunHashOut (optional) reports the hash of the primary gun the give loadout landed (the gun the finite
// cap was set on); the cap is set BY HASH, so Kerosene tracks that gun whether or not it is in hand at this moment.
// 0.5.13 review H1: carryRounds >= 0 replaces the fresh finite budget with the rounds a repair carries over from
// the fighter's previous tracked gun (never a free refill). Weapon hashes are still given normally (the give API
// cannot add a gun without also adding its own item ammo); only the tracked finite cap becomes the carried count.
// 0.5.13 gear-weapons: allowLaunchers (default true) false keeps a T4 draw to the ordinary guns. It is decided
// from the CALLER's carryRounds (>= 0 = a repair/restore carrying rounds) and from this flag, independent of
// whether Finite Ammo is on: with Finite Ammo off carry is forced to -1, and a restore/repair there must still not
// turn a rifleman into a launcher carrier.
int32_t giveWeaponsFor(KeroHandle ped, int type, int tier, bool* gaveOut = nullptr, uint32_t* gunHashOut = nullptr,
                        int32_t carryRounds = -1, bool allowLaunchers = true, const PrimaryPlan* plan = nullptr) {
    if (gunHashOut) *gunHashOut = 0;
    if (!hasGiveWeapon()) return KEROSENE_ERROR;
    // 0.5.5 finite ammo: this war's snapshot budget replaces the game's big gives (300, explosives 10). Tier-scale:
    // T0-T3: budget; T4 primary: ammoBudget() for an ordinary gun (LMG included) and launcherBudget() (a twelfth,
    // min 3) for a launcher, decided by the weapon chosen (finite off: 300 / 10 as before).
    // 0.5.13 review 1: seated aircraft passengers stay uncapped: normal non-finite give amounts (300 / 60) on
    // every give path (initial give, deferred recheck, repair); postAmmoResult also untracks them.
    const bool finite = warAmmoOn() && !isAircrewPed(ped);
    const int sideAmmo = finite ? std::max(10, ammoBudget() / 4) : 60;
    const int32_t carry = (finite && carryRounds >= 0) ? carryRounds : -1;  // 0 is kept: an explicitly empty gun (When Empty)
    bool any = false;
    const int sideSlot = pickWeaponIndex(kTierWeapons[0], 2);
    const uint32_t sideHash = sideSlot >= 0 ? kTierWeapons[0][sideSlot] : 0u;
    if (sideSlot >= 0)
        any = weaponGiveAttempt(ped, sideHash, sideAmmo, 0, "T0", sideSlot) || any;
    uint32_t primary = 0;
    int primarySlot = -1;
    int primaryTier = 0;
    int ammo = finite ? ammoBudget() : 300;
    bool primaryOk = false;
    if (tier >= 4) {
        // 0.5.13 gear-weapons: T4 weighted mix (kT4Guns). A repair / restore that carries rounds over (the caller's
        // carryRounds >= 0, finite or not) or that says allowLaunchers false picks among the ordinary guns only: it
        // must not turn a rifleman into a launcher carrier; with a carry its cap is still min(chosen budget,
        // carry), so no fresh budget is handed out. Each give counts its own hash result; a failed give is followed
        // by another weighted pick among the remaining usable guns (the launcher share falls from the H-AT to the
        // fallback hash, then is dropped and redistributed), at most kT4GiveAttemptsMax gives per call, before the
        // sidearm / ped_arm_set fallback runs.
        const bool launcherOk = allowLaunchers && carryRounds < 0;
        uint32_t tried = 0;
        int attempts = 0;
        // 0.5.13 lane old-gun: a planned primary (planPrimaryGive) is tried first, as the first of the at most
        // kT4GiveAttemptsMax gives; when it fails the weighted re-picks below run over the remaining guns as before.
        if (plan && plan->hash && plan->tier == 4) {
            tried |= plan->triedBit;
            ++attempts;
            const bool launcher = plan->kind == T4K_LAUNCHER;
            const int giveAmmo = finite ? (launcher ? launcherBudget() : ammoBudget()) : (launcher ? 10 : 300);
            if (weaponGiveAttempt(ped, plan->hash, giveAmmo, 1, "T4", plan->slot)) {
                primary = plan->hash;
                primarySlot = plan->slot;
                primaryTier = 4;
                ammo = giveAmmo;
                primaryOk = true;
                g_t4KindGiven[int(plan->kind)].fetch_add(1);
            }
        }
        for (; !primaryOk && attempts < kT4GiveAttemptsMax; ++attempts) {
            T4Pick p;
            if (!pickT4Weighted(tried, launcherOk, p)) break;
            tried |= p.triedBit;
            const bool launcher = p.kind == T4K_LAUNCHER;
            const int giveAmmo = finite ? (launcher ? launcherBudget() : ammoBudget()) : (launcher ? 10 : 300);
            if (weaponGiveAttempt(ped, p.hash, giveAmmo, 1, "T4", p.slot)) {
                primary = p.hash;
                primarySlot = p.slot;
                primaryTier = 4;
                ammo = giveAmmo;
                primaryOk = true;
                g_t4KindGiven[int(p.kind)].fetch_add(1);
                break;
            }
        }
    } else {
        primaryTier = weaponTierFor(type, tier);
        if (plan && plan->hash && plan->tier == primaryTier) {
            primarySlot = plan->slot;
            primary = plan->hash;
        } else {
            primarySlot = pickWeaponIndex(kTierWeapons[primaryTier], kTierWeaponCount[primaryTier]);
            if (primarySlot >= 0) primary = kTierWeapons[primaryTier][primarySlot];
        }
        if (primarySlot >= 0) {
            primaryOk = weaponGiveAttempt(ped, primary, ammo, 1, kTierNames[primaryTier], primarySlot);
        }
    }
    any = primaryOk || any;
    if (gaveOut) *gaveOut = any;
    if (any && finite) {
        // Cap the gun that landed, by hash (0.5.13 A): the primary when it landed (a T4 launcher keeps its small
        // launcherBudget() cap, every other gun the full budget or the carried count), else the sidearm with its
        // own small budget. Tracking by hash does not depend on a gun being in hand at this instant, so
        // ped_ammo_get(gunHash) can still read the remaining rounds while it is holstered.
        if (primaryOk) {
            if (gunHashOut) *gunHashOut = primary;
            return applyFiniteAmmo(ped, carry >= 0 ? std::min<int32_t>(ammo, carry) : ammo, primary);
        }
        if (sideHash != 0) {
            if (gunHashOut) *gunHashOut = sideHash;
            return applyFiniteAmmo(ped, carry >= 0 ? std::min<int32_t>(sideAmmo, carry) : sideAmmo, sideHash);
        }
        return applyFiniteAmmo(ped, carry >= 0 ? carry : ammo);  // no hash to name: weapon 0 (in hand) as before
    }
    if (!any) {
        // 0.5.13 review F5/follow-up: the Heavy collection (armSetForTier 2, tiers 3+) can include a launcher, so
        // when the weapon draw would not pick one (launcherOk = allowLaunchers && carryRounds < 0 is false: caller
        // said allowLaunchers false, or a carried count is being kept) the last-resort set is Basic (ped_arm_set 0:
        // a pump shotgun and a pistol, no launcher) instead of Heavy. Basic/Gunslinger tiers are unchanged, and the
        // caller's usual verify / melee fallback still follows.
        const int fallbackSet = armSetForTier(tier);
        g_api->ped_arm_set(g_api->context, ped,
                           (fallbackSet == 2 && !(allowLaunchers && carryRounds < 0)) ? 0 : fallbackSet);
        if (finite) return applyFiniteAmmo(ped, carry >= 0 ? carry : ammoBudget());  // arm_set: cap weapon in hand
    }
    return KEROSENE_OK;
}

// ---- 0.5.12 no-weapon fallback (field report: unarmed gang fighters do not pursue or fight) ---------------
// With Escalation off (or once every give hash was blacklisted) the arm paths fall back to ped_arm_set, the
// game's cheat loadout collection. In this build that can leave a spawned ped with nothing in hand
// (ped_ammo_set on weapon 0 answers BAD_ARG "nothing in hand"), and TASK_COMBAT_PED does not drive a ped that
// holds no weapon: it stands still instead of pursuing or fighting. So every worker arm step now verifies the
// result: a ped with no weapon in hand first gets the T0 give loadout (ped_give_weapon, which also starts
// finite tracking when it lands) and, if that lands nothing either, the proven melee weapon (Baseball Bat,
// equipped) so it fights hand-to-hand on the normal retarget / pursuit orders.
// 0.5.12 review: evidence rules. IS_PED_ARMED(ped, 2) (PEDFLAG_ARMED) is a signal Kerosene's notes call
// unverified, and it is read right after ped_arm_set, whose collection give may land a moment later. So "yes"
// is trusted, "no" alone is not: "nothing in hand" is only taken from ped_ammo_set / ped_ammo_get with weapon 0
// answering BAD_ARG (Kerosene's heldWeapon() found no weapon in hand). A dead/gone ped or a failed read is
// unknown and changes nothing; without ped_ammo_get the flag's "no" also stays unknown (the fighter keeps
// normal fight orders and is never marked unarmed on the flag alone).
// Worker fiber: WW_ARMED = a weapon is in hand, WW_NONE = positively nothing in hand, WW_UNKNOWN = no verdict.
enum { WW_ARMED = 1, WW_NONE = 0, WW_UNKNOWN = 2, WW_UNCONFIRMED = 3 };
// 0.5.13 review H1: ped_ammo_get(ped, hash) reads only Kerosene's ammo tracker, which keeps its entry while the
// gun is given away or disarmed. So "tracked rounds > 0 + nothing in hand (weapon 0 = BAD_ARG)" is
// WW_UNCONFIRMED, never WW_ARMED: the worker then re-equips that same gun (bounded, no fresh ammo) or repairs to
// the current tier carrying the remaining rounds over. "Tracked == 0" with nothing in hand is left to the When
// Empty pass (WW_UNKNOWN here), never refilled by a repair.
int workerWeaponState(KeroHandle ped, int32_t ammoRc, uint32_t gunHash = 0) {
    if (!g_api || !handleValid(ped)) return WW_UNKNOWN;
    if (ammoRc == KEROSENE_OK && warAmmoOn()) return WW_ARMED;  // the finite cap tracked the gun in hand
    KeroPedInfoV1 info{};
    info.size = sizeof info;
    // ped_info is a read-only call and allowed on the worker (same use as the buster re-arm job).
    if (hostPedInfo(ped, &info) != KEROSENE_OK || info.alive != 1) return WW_UNKNOWN;
    if (info.flags & KEROSENE_PEDFLAG_ARMED) return WW_ARMED;  // "yes" is trusted
    int32_t tracked = -1;  // -1 = no tracker entry for gunHash (or unknown)
    if (hasAmmoGet() && gunHash) {
        int32_t t = 0;
        if (g_api->ped_ammo_get(g_api->context, ped, gunHash, &t) == KEROSENE_OK) tracked = t;
    }
    if (!hasAmmoGet()) return (ammoRc == KEROSENE_BAD_ARG && tracked < 0) ? WW_NONE : WW_UNKNOWN;
    int32_t total = 0;
    const int32_t rc = g_api->ped_ammo_get(g_api->context, ped, 0u, &total);
    if (rc == KEROSENE_OK) return WW_ARMED;  // a gun in hand with a tracker entry
    if (rc == KEROSENE_UNSUPPORTED) {
        // 0.5.13 final review M-C: the host answers UNSUPPORTED when the weapon in hand has no tracker entry.
        // That can be an untracked gun or the unarmed hash (fists); the ARMED flag above already read "no", so
        // the existing API cannot tell them apart. Keep counting it as armed, and leave one rate-limited line
        // so the next game log can settle which case actually happens (no guessing either way).
        if (ammoWarnDue(AMMO_WARN_UNSUPPORTED))
            logLine(KEROSENE_LOG_INFO,
                    "armed: weapon 0 read is UNSUPPORTED for a fighter without the ARMED flag (in-hand weapon "
                    "untracked, or the unarmed hash); treating it as armed");
        return WW_ARMED;
    }
    if (rc == KEROSENE_BAD_ARG) {  // heldWeapon() found nothing in hand: positive evidence
        if (tracked > 0) return WW_UNCONFIRMED;
        if (tracked == 0) return WW_UNKNOWN;  // tracked dry gun, empty-handed: When Empty handling owns it
        return WW_NONE;
    }
    return WW_UNKNOWN;  // dead, gone or not owned any more: conclude nothing
}

// Worker fiber: give the proven melee weapon, equipped (the ped has no gun to keep in hand). Called directly,
// not through weaponGiveAttempt, so a failed bat give never counts toward a loadout hash blacklist.
int32_t giveMeleeFallback(KeroHandle ped) {
    if (!hasGiveWeapon()) return KEROSENE_UNSUPPORTED;
    const int32_t rc = g_api->ped_give_weapon(g_api->context, ped, kAmmoMeleeHash, 1, 1);
    if (rc == KEROSENE_OK) {
        g_meleeFallbackGiven.fetch_add(1);
        if (ammoWarnDue(AMMO_WARN_FALLBACK))
            logLine(KEROSENE_LOG_INFO, "armed: fighter had no weapon in hand; gave the melee fallback (baseball bat)");
    } else {
        g_meleeFallbackFailed.fetch_add(1);
        if (ammoWarnDue(AMMO_WARN_FALLBACK_FAIL))
            logf(KEROSENE_LOG_WARNING,
                 "armed: fighter has no weapon in hand and the melee fallback give failed rc %d; it gets walk-to-target "
                 "orders instead",
                 int(rc));
    }
    return rc;
}

// 0.5.13 review H1: re-equip a gun the tracker still holds rounds for but the ped no longer has in hand. Host
// code (ker-wantedstate addons.cpp api_ped_give_weapon -> giveWeaponItemAmmo) turns ammo 0 into a 1-item give
// (ammo > 0 ? ammo : 1), so this hands back the same gun with a single round and equips it; it never touches
// Kerosene's pedammo tracker, so the tracked count (and the finite cap) stay exactly as they were.
int32_t reequipTrackedGun(KeroHandle ped, uint32_t gunHash) {
    if (!g_api || !gunHash || !hasGiveWeapon()) return KEROSENE_UNSUPPORTED;
    return g_api->ped_give_weapon(g_api->context, ped, gunHash, 0, 1);
}

// 0.5.13 lane old-gun (ABI 1.19): worker-only waited removal of one weapon hash through the host's
// ped_remove_weapon_wait (guarded _REMOVE_PED_WEAPONS_OF_TYPE, looped and read back: OK only when the hash is confirmed
// gone from the ped; NOT_FOUND when he did not have it; BAD_ARG for a not-limited/unknown class; ERROR when not
// confirmed gone - including a wait cut short because the ped died or the addon stopped). KEROSENE_UNSUPPORTED on a
// host without the field. Any non-OK answer means "not confirmed gone": the upgrade carries on as on an older host.
int32_t removeWeaponWaitFor(KeroHandle ped, uint32_t weaponHash) {
    if (!hasRemoveWeaponWait()) return KEROSENE_UNSUPPORTED;
    return g_api->ped_remove_weapon_wait(g_api->context, ped, weaponHash);
}

// 0.5.13 (A): tier of the give loadout the fallback hands out. Escalation on: the war's current tier at the
// moment the worker processes the item (g_escTier; so a repair never drops a fighter below its tier and an
// upgrade item gives the tier current when it runs). Escalation off with Finite Ammo and ped_give_weapon: the
// Heavy-equivalent tier (kHeavyEquivTier, see armHeavyGive). Anything else: T0.
const int kHeavyEquivTier = 3;  // 0.5.13 (H1)
// 0.5.13 review 6: tier for an arm item; seated aircrew (flag or recorded seat handle) are capped at T2
// on every arm path (give, deferred recheck, repair).
int fallbackGiveTier();
bool isLauncherRoleHash(uint32_t h);  // defined with the anti-air block below
int armItemTier(const ArmItem& it, int ctxTier) {
    const int b = std::max(ctxTier, fallbackGiveTier());
    return (it.aircrew || isAircrewPed(it.h)) ? std::min(b, 2) : b;
}
int fallbackGiveTier() {
    if (g_escalation) return clampInt(g_escTier.load(), 0, 4);
    if (warAmmoOn() && hasGiveWeapon()) return kHeavyEquivTier;
    return 0;
}
// Name of that loadout for the log line ("T0".."T4", or the Heavy equivalent when escalation is off).
const char* fallbackGiveName(int tier) {
    if (!g_escalation && tier == kHeavyEquivTier) return "heavy-equivalent (T3)";
    return kTierNames[clampInt(tier, 0, 4)];
}
// Worker fiber: the ped is alive and has nothing in hand. With tryGive the give loadout for the war tier is tried
// first (skipped when the caller just ran the give loadout and nothing landed), then the melee bat. Returns
// WPN_ARMED (the give loadout landed; gunHashOut = the primary hash it capped), WPN_MELEE (bat given), WPN_UNARMED
// (the bat give failed: nothing could be given) or WPN_UNKNOWN (no ped_give_weapon: nothing tried, no conclusion,
// normal fight orders stay). countSeen: add this sighting to the war summary counter (once per arm episode).
// 0.5.13 review H1: carryRounds >= 0 hands the give loadout the rounds the old tracked gun had left (no refill).
// 0.5.13 gear-weapons: allowLaunchers false keeps a T4 repair draw to the ordinary guns (see giveWeaponsFor).
int noWeaponFallback(KeroHandle ped, int type, const char* why, bool tryGive, bool countSeen, uint32_t* gunHashOut = nullptr,
                     int32_t carryRounds = -1, bool allowLaunchers = true) {
    if (countSeen) g_armNoWeaponSeen.fetch_add(1);
    const int giveTier = isAircrewPed(ped) ? std::min(fallbackGiveTier(), 2) : fallbackGiveTier();  // review 3: T2 cap for seated aircrew
    if (ammoWarnDue(AMMO_WARN_NOWEAPON)) {
        if (!hasGiveWeapon())
            logf(KEROSENE_LOG_INFO, "armed: no weapon in hand after %s; no ped_give_weapon to fall back on, normal fight orders stay", why);
        else if (tryGive)
            logf(KEROSENE_LOG_INFO, "armed: no weapon in hand after %s; trying the %s give loadout", why,
                 fallbackGiveName(giveTier));
        else
            logf(KEROSENE_LOG_INFO, "armed: no weapon in hand after %s; giving the melee fallback", why);
    }
    if (!hasGiveWeapon()) return WPN_UNKNOWN;
    if (tryGive) {
        bool gave = false;
        giveWeaponsFor(ped, type, giveTier, &gave, gunHashOut, carryRounds, allowLaunchers);
        if (gave) return WPN_ARMED;
    }
    return giveMeleeFallback(ped) == KEROSENE_OK ? WPN_MELEE : WPN_UNARMED;
}

// returns the stamped queue seq (0 when the item was not queued).
unsigned pushArmItem(const ArmItem& item);  // defined with the arm-queue helpers below (UI or worker fiber, mutex-guarded)
void noteUpgradeActive(KeroHandle h, unsigned seq);  // defined with pushArmItem (mutex-guarded)
bool isUpgradeActive(const KeroHandle& h);           // defined with pushArmItem (mutex-guarded)
// Worker fiber: defer the verdict once - queue an ARM_RECHECK item for about a second later (the engine
// loadout collection may land late, so the bat is not handed out on the first look). True when queued.
// 0.5.13 review H1: gunHash rides along so a tracked-but-holstered gun is re-equipped later.
// 0.5.13 final review low: a deferral without a war epoch is dropped rather than stamped with the next war's.
bool deferWeaponRecheck(KeroHandle ped, int type, bool giveTried, uint32_t gunHash = 0, unsigned epoch = 0,
                        bool upgrade = false) {
    if (!hasGiveWeapon()) return false;  // no fallback to hand out: nothing to wait for
    if (epoch == 0) return false;
    // late deferral from no war: drop it
    ArmItem it;
    it.h = ped;
    it.type = type;
    it.kind = ARM_RECHECK;
    it.giveTried = giveTried;
    it.gunHash = gunHash;
    it.epoch = epoch;
    it.keepRounds = upgrade;  // 0.5.13 re-review low: an upgrade recheck still reports a final kept/re-armed outcome
    it.notBefore = steadyNowSeconds() + kWeaponRecheckDelay;
    const unsigned recheckSeq = pushArmItem(it);
    if (recheckSeq && upgrade) noteUpgradeActive(ped, recheckSeq);  // lane 1: still an unresolved upgrade for this fighter
    return true;
}

// Worker fiber (H1): the tracker still holds rounds for gunHash but the ped has nothing in hand. One re-equip
// attempt (the give hands back the same gun with a single real round, equip; it never touches the tracker); the
// give answers OK once the ped owns the gun even when the equip failed, so it only counts as armed when weapon 0
// then reads in hand. Otherwise repair to the current-tier give loadout carrying the remaining rounds over, with
// the bat only as the last resort. How often a fighter gets here is budgeted on the UI side (maybeQueueRepair:
// exponential back-off, hard episode cap), not by per-item retry state. Returns a WPN_* code.
int resolveUnconfirmed(KeroHandle ped, int type, const char* why, uint32_t gunHash, bool countSeen,
                       uint32_t* gunHashOut = nullptr) {
    if (gunHash && reequipTrackedGun(ped, gunHash) == KEROSENE_OK) {
        int32_t inhand = 0;
        const int32_t hrc =
            hasAmmoGet() ? g_api->ped_ammo_get(g_api->context, ped, 0u, &inhand) : KEROSENE_UNSUPPORTED;
        if (hrc == KEROSENE_OK) {
            if (gunHashOut) *gunHashOut = gunHash;
            if (ammoWarnDue(AMMO_WARN_NOWEAPON))
                logf(KEROSENE_LOG_INFO,
                     "armed: tracked gun %08X was not in hand; re-equipped it (confirmed in hand; the give hands "
                     "back one round outside the tracker)",
                     gunHash);
            return WPN_ARMED;
        }
    }
    int32_t remaining = 0;
    if (gunHash && hasAmmoGet()) g_api->ped_ammo_get(g_api->context, ped, gunHash, &remaining);
    if (ammoWarnDue(AMMO_WARN_NOWEAPON))
        logf(KEROSENE_LOG_INFO,
             "armed: tracked gun %08X could not be re-equipped; repairing to the %s give loadout with %d round(s) "
             "kept",
             gunHash, fallbackGiveName(fallbackGiveTier()), std::max(0, remaining));
    // 0.5.13 gear-weapons: a repair of a fighter whose tracked gun could not be re-equipped never draws a launcher,
    // even when the remaining rounds are unknown (remaining <= 0 or the read failed, so carryRounds is -1).
    return noWeaponFallback(ped, type, why, true, countSeen, gunHashOut, remaining > 0 ? remaining : -1, false);
}

// Worker fiber: after an arm step that may have applied finite ammo (ammoRc = its ped_ammo_set result, or
// KEROSENE_UNSUPPORTED when none was tried) verify the ped really holds a weapon. deferAllowed: a "nothing in
// hand" verdict queues the ~1 s re-verify instead of giving the bat at once. Returns a WPN_* code.
int ensureWorkerWeapon(KeroHandle ped, int type, int32_t ammoRc, const char* why, bool deferAllowed, bool countSeen,
                       uint32_t* gunHashOut = nullptr, uint32_t gunHash = 0, unsigned epoch = 0,
                       bool upgrade = false) {
    const int st = workerWeaponState(ped, ammoRc, gunHash);
    if (st == WW_ARMED) return WPN_ARMED;
    if (st == WW_UNKNOWN) return WPN_UNKNOWN;
    if (st == WW_UNCONFIRMED) {
        // H1: wait out the short grace period first (the give may have landed, or the ped holstered the gun for
        // climbing/driving); the recheck re-equips the tracked gun once, then runs the carry-over repair.
        if (deferAllowed && gunHash && hasGiveWeapon() && deferWeaponRecheck(ped, type, false, gunHash, epoch, upgrade))
            return WPN_RECHECK;
        return resolveUnconfirmed(ped, type, why, gunHash, countSeen, gunHashOut);
    }
    if (deferAllowed && deferWeaponRecheck(ped, type, false, gunHash, epoch, upgrade)) return WPN_RECHECK;
    // 0.5.13 review follow-up: the fallback repair of a fighter whose last known gun is an ordinary T4 gun draws no
    // launcher (unknown hash 0 keeps the full mix).
    return noWeaponFallback(ped, type, why, true, countSeen, gunHashOut, -1, !isOrdinaryT4Gun(gunHash));
}

// Worker fiber: the engine loadout (ped_arm_set index), the finite cap when the war runs finite, then verify.
int armEngineLoadout(KeroHandle ped, int type, int setIdx, const char* why, uint32_t* gunHashOut = nullptr) {
    if (!g_api) return WPN_UNKNOWN;
    g_api->ped_arm_set(g_api->context, ped, setIdx);
    const int32_t ammoRc = warAmmoOn() ? applyFiniteAmmo(ped, ammoBudget()) : KEROSENE_UNSUPPORTED;
    return ensureWorkerWeapon(ped, type, ammoRc, why, true, true, gunHashOut);
}

// 0.5.13 (H1): escalation off + Finite Ammo must not replace the Heavy loadout with the T0 give loadout or the
// bat. The Heavy set (ped_arm_set 2) can leave nothing in hand, and the 0.5.12 verify path then handed out the
// T0 loadout, so a war with escalation off but a finite budget silently dropped to T0 guns. Now, when
// ped_give_weapon is present, the worker gives the Heavy-equivalent loadout through giveWeaponsFor at tier 3
// (kHeavyEquivTier: armSetForTier(3) == 2 Heavy, weaponTierFor(type, 3) == 3 for every faction type, so it is
// the T0 sidearm + a T3 heavy primary, never the random T4 explosive) and the finite cap lands on the primary
// just given/equipped. Only when every give fails does it fall back to ped_arm_set(2), the finite cap on the
// weapon in hand, the short re-verify and finally the melee bat (the T0 give loadout is not tried again).
int armHeavyGive(KeroHandle ped, int type, const char* why, uint32_t* gunHashOut = nullptr) {
    if (!g_api) return WPN_UNKNOWN;
    bool gave = false;
    uint32_t gh = 0;
    const int32_t rc = giveWeaponsFor(ped, type, kHeavyEquivTier, &gave, &gh);
    if (gave) {
        if (gunHashOut) *gunHashOut = gh;
        return WPN_ARMED;  // Heavy-equivalent guns landed; finite cap already applied to the primary by hash
    }
    // Nothing landed: giveWeaponsFor already ran ped_arm_set(armSetForTier(3)) (the Heavy set) and the finite
    // cap on weapon 0. Verify what the ped really holds, allow one ~1 s re-verify, then the melee bat.
    const int st = workerWeaponState(ped, warAmmoOn() ? rc : KEROSENE_UNSUPPORTED);
    if (st == WW_ARMED) return WPN_ARMED;
    if (st == WW_UNKNOWN) return WPN_UNKNOWN;
    if (deferWeaponRecheck(ped, type, true, 0, g_warEpoch.load())) return WPN_RECHECK;
    return noWeaponFallback(ped, type, why, false, true, gunHashOut);
}

// Arms a fighter spawned on the worker fiber. Escalation on and the API present: tier loadout; escalation
// on without ped_give_weapon: the tier's giveWeaponSet; escalation off: the old heavy set. 0.5.12: every path
// verifies the ped really holds a weapon (short re-verify, T0 give loadout, then the melee bat fallback).
// 0.5.13 (H1): escalation off with a finite budget and ped_give_weapon gives the Heavy-equivalent loadout
// (armHeavyGive) instead of the Heavy set + T0 fallback; without ped_give_weapon the old behaviour stays.
// Returns a WPN_* code (WPN_MELEE = bat given, WPN_UNARMED = nothing could be given).
int armSpawnedFighter(KeroHandle ped, int type, uint32_t* gunHashOut = nullptr) {
    if (!g_api) return WPN_UNKNOWN;
    if (!g_escalation && warAmmoOn() && hasGiveWeapon()) return armHeavyGive(ped, type, "heavy give", gunHashOut);
    if (g_escalation) {
        const int tier = std::max(0, g_escTier.load());
        if (hasGiveWeapon()) {
            bool gave = false;
            uint32_t gh = 0;
            const int32_t rc = giveWeaponsFor(ped, type, tier, &gave, &gh);
            if (gave) {
                if (gunHashOut) *gunHashOut = gh;
                return WPN_ARMED;
            }
            // Nothing landed: giveWeaponsFor ran ped_arm_set. Check what the ped really holds (a gun may still be
            // in hand); the give loadout was already tried, so only the re-check and the melee fallback are left.
            const int st = workerWeaponState(ped, warAmmoOn() ? rc : KEROSENE_UNSUPPORTED);
            if (st == WW_ARMED) return WPN_ARMED;
            if (st == WW_UNKNOWN) return WPN_UNKNOWN;
            if (deferWeaponRecheck(ped, type, true, 0, g_warEpoch.load())) return WPN_RECHECK;
            return noWeaponFallback(ped, type, "tier loadout", false, true, gunHashOut);
        }
        return armEngineLoadout(ped, type, armSetForTier(tier), "tier set", gunHashOut);
    }
    return armEngineLoadout(ped, type, 2, "heavy set", gunHashOut);
}

// ---- finite ammo: empty-fighter pass (0.5.5) -----------------------------------------------
// Kerosene emulates ped ammo (no native reads/writes NPC rounds on this build): ped_ammo_set with FINITE counts
// the rounds down from the shots it sees and reports the estimate back from ped_ammo_get. It holds ONE entry per
// ped (a new set replaces it). With STRIP_WHEN_EMPTY Kerosene itself removes the empty weapon's class at 0. The
// budget was set from this war's snapshot, with FINITE only (retreat/resupply) or FINITE|STRIP_WHEN_EMPTY (melee).
// Round-robin over living on-foot non-animal, non-AA fighters that were given a finite budget, at most a few per
// tick and at most one ped_ammo_get per fighter every ~2 s. On an estimate of 0:
//   0 Melee    -> Kerosene strips the gun; the worker gives the proven melee weapon (Baseball Bat, not equipped)
//                 once via ped_give_weapon, then (once per fighter) re-gives and equips the T0 sidearm and sets the
//                 budget on it with FINITE|STRIP so the sidearm runs out too; the UI pins Assault (CHASE) and
//                 keeps the chosen target. A failed bat give is retried once on a later pass.
//   1 Retreat  -> ped_go_to the faction's anchor and stop pursuit retargeting (retargetAll/pursuit skip it).
//   2 Resupply -> retreat; once within 15 m of the anchor for 10 s, a worker job re-gives the loadout and sets the
//                 budget again. The worker posts its outcome; the UI clears the pending flag either way and
//                 restarts the 10 s hold, so a resupply that leaves reads at 0/UNSUPPORTED is retried.
// Any non-OK read (BAD_HANDLE, UNSUPPORTED = untracked, BAD_ARG = nothing in hand) is "unknown", never "empty".
// A fighter that reads above 0 again clears its empty state (resupply landed, picked a weapon up).
const int kAmmoChecksPerTick = 2;
// at most this many ped_ammo_get calls per tick (UI fiber, cheap). 0.5.13 perf: was 3; the cursor and the 2 s
// recheck mean the steady-state rate is one check per fighter per 2 s either way, this only caps the catch-up burst.
const double kAmmoRecheckS = 2.0;
// at most one check per fighter every 2 s
const float kAmmoResupplyRange = 15.f;  // "within 15 m of the anchor"
const double kAmmoResupplyHoldS = 10.0;
constexpr int kResupplyTrackMax = 3;  // 0.5.13 review B6: failed launcher resupplies (tracking) before the role ends
const int kAmmoMeleeTries = 2;
// bat give: first try + one retry when the worker's give failed

bool ammoFighterEligible(const Fighter& f) {
    // 0.5.13: AA gunners are no longer excluded: a dry launcher goes through When Empty like any other gun. Only
    // the mode the war runs in decides what happens then (Melee bat, Retreat, or Resupply at the anchor, which
    // gives the launcher back when the fighter still has the role).
    if (!f.alive || f.despawned || f.animal || f.inVehicle) return false;
    if (!f.ammoFinite) return false;
    // never got a finite budget (recruits only when adopted)
    if (f.faction < 0 || f.faction >= g_planCount) return false; // only real plan factions have an anchor
    return true;
}
// 0.5.5: an empty fighter walking back to its anchor (retreat or resupply) is left out of retargeting and
// the stalemate push/pursuit orders, which would otherwise turn it back into the fight.
bool ammoWalkingBack(const Fighter& f) { return f.ammoEmptyAction >= 1; }
// 0.5.13: the empty-gun run back to the anchor. The host passes ped_go_to's speed straight through (the API takes
// a speed, not a walk/run flag), so 4.0 m/s is the same pace catchUpPass already uses; whether the game actually
// sprints at that speed needs an in-game check. The order is not re-issued on every ammo check (that would
// restart the task): only when there is no run order yet, the anchor moved (kAmmoRunAnchorMoved), the fighter made
// no progress for kAmmoRunStuckS (stuck fallback: keep re-issuing), or after kAmmoRunRefreshS as a refresh.
constexpr float kAmmoRunSpeed = 4.0f;
constexpr float kAmmoRunAnchorMoved = 3.0f;
constexpr double kAmmoRunStuckS = 3.0;
constexpr double kAmmoRunRefreshS = 6.0;
void orderAmmoRunBack(Fighter& f, const KeroVec3& home) {
    if (!g_api) return;
    const float d = dist3(f.pos, home);
    const double since = g_elapsed - f.ammoRunAt;
    const bool first = f.ammoRunAt < -1e8;
    const bool anchorMoved = !first && dist3(f.ammoRunTo, home) >= kAmmoRunAnchorMoved;
    const bool stuck = !first && since >= kAmmoRunStuckS && d > f.ammoRunStartDist - 1.0f;
    const bool refresh = !first && since >= kAmmoRunRefreshS;
    if (!(first || anchorMoved || stuck || refresh)) return;
    const int32_t rc = g_api->ped_go_to(g_api->context, f.h, home, kAmmoRunSpeed);
    f.ammoRunAt = (rc == KEROSENE_OK) ? g_elapsed : g_elapsed - kAmmoRunRefreshS + 1.0;  // failed order: retry in ~1 s
    f.ammoRunTo = home;
    f.ammoRunStartDist = d;
}

// Arm-queue helpers (pumpArmQueue drains them on the worker; ped_ammo_set and ped_give_weapon are worker-only).
unsigned pushArmItem(const ArmItem& item) {
    if (!g_api || !g_live || !handleValid(item.h)) return 0;
    std::lock_guard<std::mutex> lock(g_armMutex);
    ArmItem copy = item;
    copy.seq = ++g_armItemSeq;
    g_armPending.push_back(copy);
    return copy.seq;
}
// 0.5.13 lane 1: in-flight upgrade tracking (g_upgradeActive, guarded by g_armMutex). noteUpgradeActiveLocked is
// for callers already holding g_armMutex (pumpArmQueue).
void noteUpgradeActiveLocked(const KeroHandle& h, unsigned seq) {
    if (seq) g_upgradeActive.push_back({h, seq});
}
void noteUpgradeActive(KeroHandle h, unsigned seq) {
    if (!seq) return;
    std::lock_guard<std::mutex> lock(g_armMutex);
    noteUpgradeActiveLocked(h, seq);
}
bool isUpgradeActive(const KeroHandle& h) {
    std::lock_guard<std::mutex> lock(g_armMutex);
    for (const auto& e : g_upgradeActive)
        if (sameHandle(e.first, h)) return true;
    return false;
}
// UI drain: the result for this upgrade item (matched by handle and queue seq) has arrived; the fighter may be
// queued for a later tier change again. Stale-war results release nothing (the list is cleared at war stop/start).
void releaseUpgradeActive(const KeroHandle& h, unsigned seq) {
    if (!seq) return;
    std::lock_guard<std::mutex> lock(g_armMutex);
    for (std::size_t i = 0; i < g_upgradeActive.size();) {
        if (g_upgradeActive[i].second == seq && sameHandle(g_upgradeActive[i].first, h))
            g_upgradeActive.erase(g_upgradeActive.begin() + static_cast<std::ptrdiff_t>(i));
        else
            ++i;
    }
}
// Cap the rounds in hand only (no re-give): the armed-recruit path and the UI-fiber arm_set fallbacks. 0.5.12:
// the worker item also verifies the ped really holds a weapon (short re-verify, T0 give loadout, then the melee
// bat fallback). recheckTick = the periodic 10 s re-check of a fighter already marked unarmed: it skips the
// deferral and is not counted in the no-weapon summary counter again.
void queueAmmoOnly(KeroHandle ped, int type = 0, bool recheckTick = false, uint32_t gunHash = 0) {
    ArmItem it;
    it.h = ped;
    it.type = type;
    it.kind = ARM_AMMO_ONLY;
    it.recheckTick = recheckTick;
    it.gunHash = gunHash;
    pushArmItem(it);
}
// Resupply at a retreat anchor: re-give the loadout (ped_give_weapon), then set the finite budget again.
// 0.5.13 launcher roles: launcherHash != 0 asks the worker for the launcher resupply instead (re-give that
// launcher, untrack and track it again with a fresh launcher budget) so a gunner who still has the role gets the
// launcher back; launcherAmmo is that budget.
// 0.5.13 gear-weapons: trackedGun = the fighter's last known primary hash; an ordinary T4 gun sets noLaunchers so
// the resupply draw stays off launchers (a launcher carrier or unknown hash keeps the full mix).
void queueResupply(KeroHandle ped, int type, uint32_t launcherHash = 0, int launcherAmmo = 0, uint32_t trackedGun = 0) {
    ArmItem it;
    it.h = ped;
    it.type = type;
    it.kind = ARM_RESUPPLY;
    it.launcherHash = launcherHash;
    it.launcherAmmo = launcherAmmo;
    it.noLaunchers = isOrdinaryT4Gun(trackedGun);
    pushArmItem(it);
}
// 0.5.13 review B4: clear the launcher role fields only (the caller already has, or gives, another gun).
void clearLauncherRole(Fighter& f) {
    f.launcherHash = 0;
    f.launcherInHand = false;
    f.launcherEquipPending = false;
    f.launcherGives = 0;
}
// 0.5.13 review B4: end a fighter's launcher role and return him to the normal war loadout. A fighter who was
// rolled a buster and still holds the buster launcher (Hauners H-AT) keeps that role. Otherwise the launcher
// hash is cleared and, unless the launcher is dry, one paced ARM_RESTORE item gives the current-tier loadout
// with the launcher's remaining tracked rounds carried over: the new primary is tracked with min(budget,
// remaining), so the role change never hands out a fresh full budget (unknown/untracked: at most the launcher's
// own small budget). A dry launcher (0 left) is left to When Empty (Melee/Retreat/Resupply own him). A short
// cooldown keeps the fighter from being picked for a launcher role again right away.
constexpr double kLauncherFailCooldownS = 15.0;
constexpr int kLauncherEquipMax = 3;        // launcher re-equip attempts per role assignment
constexpr int kLauncherEquipTotalMax = 8;   // 0.5.13 review 8: per-fighter, per-war total re-equip cap (never reset)
void queueArmRestore(KeroHandle ped, int type, int carryRounds) {
    if (!g_api || !g_live || !handleValid(ped)) return;
    ArmItem it;
    it.h = ped;
    it.type = type;
    it.kind = ARM_RESTORE;
    it.carryRounds = carryRounds;
    pushArmItem(it);
}
// 0.5.13 review M2: endLauncherRole restores the saved pre-launcher rifle count exactly when it is known; without
// it the launcher's remaining tracked rounds (or the launcher budget when unknown) are carried. A carry of 0
// (dry launcher, or a saved count of 0) is tracked at 0 rounds and left to When Empty, never turned into a full
// budget. 0.5.13 review H1: failures go through failLauncherRole, which turns the buster role off first so this
// normal restore runs.
void endLauncherRole(Fighter& f, const char* why) {
    const uint32_t old = f.launcherHash;
    const int saved = f.launcherSavedRounds;
    if (!old) {
        f.launcherSavedRounds = -1;
        f.launcherInHand = false;
        f.launcherEquipPending = false;
        return;
    }
    if (f.buster && old == kBusterLauncherHash) {
        // Non-failure end (crew drop, holdout leaving): a buster keeps his buster launcher role, and the saved
        // pre-launcher rounds stay for when the buster role itself ends. Failures clear buster first
        // (failLauncherRole), so they take the normal restore below.
        f.launcherEquipPending = false;
        f.launcherGives = 0;
        f.launcherCooldownUntil = g_elapsed + kLauncherFailCooldownS;
        if (ammoWarnDue(AMMO_WARN_LAUNCHER))
            logf(KEROSENE_LOG_INFO, "launcher: faction %d fighter keeps buster launcher %08X (%s)", f.faction,
                 unsigned(old), why);
        return;
    }
    f.launcherSavedRounds = -1;
    clearLauncherRole(f);
    f.launcherCooldownUntil = g_elapsed + kLauncherFailCooldownS;
    ++g_launcherRoleEnds;
    if (!warAmmoOn()) {
        queueArmRestore(f.h, f.type, -1);  // no finite tracking: plain restore of the normal loadout
        if (ammoWarnDue(AMMO_WARN_LAUNCHER))
            logf(KEROSENE_LOG_INFO, "launcher: faction %d launcher %08X ended (%s); restoring the tier loadout",
                 f.faction, unsigned(old), why);
        return;
    }
    int carry = -1;
    if (saved >= 0) {
        carry = saved;  // the gun he held before the launcher role: restored exactly
    } else {
        int32_t rem = 0;
        if (hasAmmoGet() && g_api && g_api->ped_ammo_get(g_api->context, f.h, old, &rem) == KEROSENE_OK) carry = rem;
        if (carry < 0) carry = launcherBudget();  // untracked or unknown: never more than the launcher's small budget
        if (carry == 0) {
            if (ammoWarnDue(AMMO_WARN_LAUNCHER))
                logf(KEROSENE_LOG_INFO, "launcher: faction %d launcher %08X ended (%s); dry, When Empty takes over",
                     f.faction, unsigned(old), why);
            return;
        }
    }
    queueArmRestore(f.h, f.type, carry);
    if (ammoWarnDue(AMMO_WARN_LAUNCHER))
        logf(KEROSENE_LOG_INFO,
             "launcher: faction %d launcher %08X ended (%s); restoring the tier loadout with %d round(s) carried%s",
             f.faction, unsigned(old), why, carry, carry == 0 ? " (When Empty owns him)" : "");
}
// 0.5.13 review H1/M1: a failed launcher role ends for good this war. The fighter is no longer a buster (no
// re-arm, out of the buster queue), counted in launcherFails (2 = never picked as an AA gunner again this war;
// not reset by success, not counted for a crew drop, melee strip or a holdout leaving), out of the AA crew
// (aaRole off: the next AA pass drops the slot), and endLauncherRole restores the normal loadout.
constexpr int kLauncherFailsMax = 2;
void failLauncherRole(Fighter& f, const char* why) {
    f.buster = false;
    f.busterArmed = false;
    for (std::size_t i = 0; i < g_busterArmQueued.size();) {
        if (sameHandle(g_busterArmQueued[i], f.h))
            g_busterArmQueued.erase(g_busterArmQueued.begin() + static_cast<std::ptrdiff_t>(i));
        else
            ++i;
    }
    f.aaRole = false;
    f.launcherCooldownUntil = g_elapsed + kLauncherFailCooldownS;
    ++f.launcherFails;
    endLauncherRole(f, why);
}
// 0.5.13 launcher roles: put the already tracked launcher back in hand (worker; re-equip only, no ammo set).
// 0.5.13 review B1: at most kLauncherEquipMax attempts per role assignment (reset only by a confirmed in-hand
// read); after the last one the role ends and the fighter returns to normal orders. pending stays set until the
// worker result comes back; if that takes over 4 s (lost item) one retry is queued.
bool queueLauncherEquip(Fighter& f) {
    if (!f.launcherHash || !hasGiveWeapon()) return false;
    // 0.5.13 review 4: an in-flight re-equip is left to finish before the total cap is checked, so the 8th
    // (last allowed) re-equip is not cancelled by its own pending flag.
    if (f.launcherEquipPending && g_elapsed - f.launcherEquipAt < 4.0) return false;
    // 0.5.13 review 8: per-fighter, per-war total re-equip cap (kLauncherEquipTotalMax = 8). It is NOT reset by a
    // confirmed in-hand read, so a gunner who keeps dropping his launcher cannot add one untracked round every
    // ~12 s for the whole war; reaching it ends the launcher role (saved rifle rounds restored, not picked again).
    if (f.launcherEquipTotal >= kLauncherEquipTotalMax) {
        if (ammoWarnDue(AMMO_WARN_LAUNCHER))
            logf(KEROSENE_LOG_WARNING, "launcher: faction %d fighter reached %d re-equips this war; launcher role ended",
                 f.faction, kLauncherEquipTotalMax);
        failLauncherRole(f, "re-equip total cap reached");
        return false;
    }
    if (f.launcherGives >= kLauncherEquipMax) {
        failLauncherRole(f, "re-equip attempts exhausted");
        return false;
    }
    ArmItem it;
    it.h = f.h;
    it.kind = ARM_LAUNCHER_EQUIP;
    it.gunHash = f.launcherHash;
    pushArmItem(it);
    f.launcherEquipPending = true;
    f.launcherEquipAt = g_elapsed;
    ++f.launcherGives;
    ++f.launcherEquipTotal;
    ++g_launcherEquipOrders;
    if (ammoWarnDue(AMMO_WARN_LAUNCHER))
        logf(KEROSENE_LOG_INFO,
             "launcher: faction %d fighter's launcher %08X is not in hand; queued re-equip %d/%d", f.faction,
             unsigned(f.launcherHash), f.launcherGives, kLauncherEquipMax);
    return true;
}
// Melee: give the proven melee weapon after Kerosene strips the empty gun; sidearm also re-gives, equips and tracks
// the T0 sidearm on the same worker item (once per fighter: the caller passes false after the first time).
void queueMeleeGive(KeroHandle ped, bool sidearm) {
    ArmItem it;
    it.h = ped;
    it.type = sidearm ? 1 : 0;
    it.kind = ARM_MELEE;
    pushArmItem(it);
}

// 0.5.12 review: the fighter has a real gun again (rounds in hand again, or an arm step found a weapon): drop
// the bat-only / unarmed flags and release the Assault (CHASE) pin by marking the style dirty, so retargetAll
// re-applies the war's combat preset and the telemetry no-gun counts stay current.
void clearNoGunFlags(Fighter& f) {
    const bool had = f.meleeFallback || f.unarmed;
    f.meleeFallback = false;
    f.unarmed = false;
    if (had) g_styleDirty = true;
}

// 0.5.13 final review M-B: every automatic no-weapon repair (tracked-gun unconfirmed re-equip/carry-over, an
// untracked empty-handed fighter) is queued through here on the UI fiber and budgeted per fighter: exponential
// back-off between repair episodes (10 s, 20 s, 40 s ... capped) and a hard cap of kRepairMaxEpisodes episodes.
// Once the cap is spent no more guns are given: at most one bat attempt, logged once. The budget is reset only
// when the periodic read in ammoEmptyPass confirms weapon 0 in hand with rounds again (never by a give answering
// OK). New-spawn arming, a real Resupply and tier upgrades are not repairs and bypass this.
const int kRepairMaxEpisodes = 3;
const double kRepairBackoffBase = 10.0;
const double kRepairBackoffMax = 120.0;
void maybeQueueRepair(Fighter& f) {
    if (!hasGiveWeapon() || f.repairExhausted) return;
    if (g_elapsed < f.repairNextAt) return;
    if (f.repairEpisodes >= kRepairMaxEpisodes) {
        f.repairExhausted = true;
        logf(KEROSENE_LOG_WARNING,
             "armed: fighter %d still has no weapon in hand after %d repair episode(s); stopping automatic gun gives "
             "(one melee attempt at most)",
             int(f.faction), f.repairEpisodes);
        if (!f.ammoMeleePending && !f.ammoMeleeGiven && !f.meleeFallback) {
            queueMeleeGive(f.h, false);
            f.ammoMeleePending = true;
            f.ammoMeleeTries = kAmmoMeleeTries;  // no bat retry: one attempt at most
        }
        return;
    }
    ++f.repairEpisodes;
    const int shift = std::min(f.repairEpisodes - 1, 4);
    f.repairNextAt = g_elapsed + std::min(kRepairBackoffMax, kRepairBackoffBase * double(1 << shift));
    queueAmmoOnly(f.h, f.type, f.unarmed, f.gunHash);
}

// UI fiber: drain the worker's melee/resupply/no-weapon outcomes into the fighters (clears pending flags, counts
// resupplies, arms the one retry of a failed bat give, records melee-fallback / unarmed state). 0.5.12: called
// every tick while a war is active (tickWar) and at the top of every ammoEmptyPass, so the no-weapon flags
// arrive even when finite ammo is off.
void applyAmmoResults() {
    std::vector<AmmoJobResult> results;
    {
        std::lock_guard<std::mutex> lock(g_ammoResultMutex);
        results.swap(g_ammoJobResults);
    }
    for (const AmmoJobResult& r : results) {
        // 0.5.13 lane 1: an upgrade item's final answer freed this fighter for a later tier rise (seq-matched).
        releaseUpgradeActive(r.h, r.seq);
        Fighter* fp = nullptr;
        for (Fighter& f : g_fighters)
            if (sameHandle(f.h, r.h)) {
                fp = &f;
                break;
            }
        if (r.epoch != g_warEpoch.load()) continue;  // 0.5.13 review low: a result from an earlier war is ignored
        if (!fp || !fp->alive || fp->despawned) continue;
        Fighter& f = *fp;
        // 0.5.13 review M2: upgrades are counted here, from the worker's verdict, not at queue time (a fighter that
        // kept its old tracked gun is "kept", not upgraded).
        if (r.upgradeOutcome == 1) g_upgradeKept.fetch_add(1);  // kept the old tracked gun
        else if (r.upgradeOutcome == 2) {
            g_upgradeRearmed.fetch_add(1);
            ++g_escUpgrades;  // lane 1 fix: counts LANDED upgrades (one per fighter per tier change)
            if (r.weapon == WPN_RECHECK && r.gunHash) {
                // Landed but not yet read in hand: hold the budgeted no-weapon repair during the ~1 s delayed
                // ARM_EQUIP_CHECK window (safety deadline 5 s) so a slow equip is not answered with a loadout give.
                f.upgradeEquipHash = r.gunHash;
                f.upgradeEquipDeadline = g_elapsed + 5.0;
            }
        }
        // 0.5.13 review B3: while a fighter holds a confirmed launcher role, a result whose arm item was queued
        // before the launcher role was confirmed (seq older than launcherRoleSeq) is provably stale and ignored.
        // Any other result that really produced a different weapon (a give loadout hash, the bat, or a
        // "nothing in hand" verdict) is accepted as gunHash and ends the launcher role; the new gun is the
        // loadout, so no restore is queued.
        const bool staleLauncher = f.launcherHash != 0 && r.seq != 0 && r.seq < f.launcherRoleSeq;
        auto noteOtherGun = [&](uint32_t hash) {
            if (!f.launcherHash || hash == f.launcherHash) return;
            f.launcherSavedRounds = -1;  // 0.5.13 review M2: a different gun is accepted; nothing left to restore
            clearLauncherRole(f);
            f.launcherCooldownUntil = g_elapsed + kLauncherFailCooldownS;
            ++g_launcherRoleEnds;
            if (ammoWarnDue(AMMO_WARN_LAUNCHER))
                logf(KEROSENE_LOG_INFO,
                     "launcher: faction %d fighter holds weapon %08X now; launcher role ended", f.faction,
                     unsigned(hash));
        };
        if (!staleLauncher) {
            const bool reported = r.gunHashGiven || r.gunHash != 0;
            if (reported) {
                if (f.launcherHash && !r.launcherHash && r.gunHash != f.launcherHash) noteOtherGun(r.gunHash);
                f.gunHash = r.gunHash;
                if (f.upgradeEquipHash && r.gunHash != f.upgradeEquipHash) f.upgradeEquipHash = 0;
            } else if ((r.kind == ARM_MELEE || r.weapon == WPN_MELEE || r.weapon == WPN_UNARMED)) {
                if (f.launcherHash) noteOtherGun(0);
                f.gunHash = 0;
            }
        }
        if (r.kind == ARM_MELEE) {
            f.ammoMeleePending = false;
            if (r.rc == KEROSENE_OK) {
                f.ammoMeleeGiven = true;
                f.ammoMeleeRetry = false;
                f.ammoMeleeSidearm = true;  // the secondary re-arm ran; never give the sidearm again
                // 0.5.13: Melee stripped the launcher, so the launcher role ends here (no launcher to put back in
                // hand; done above); an AA gunner is dropped from the crew on the next AA pass and the slot is
                // refilled.
                // 0.5.12: holding the bat, not a gun (melee pin). Cleared again by clearNoGunFlags as soon as
                // rounds are in hand again or an arm step finds a real gun.
                f.meleeFallback = true;
                f.unarmed = false;
            } else if (!f.ammoMeleeGiven && f.ammoMeleeTries < kAmmoMeleeTries) {
                f.ammoMeleeRetry = true;  // the bat give failed: retry once on a later pass (one log line)
            }
        } else if (r.kind == ARM_RESUPPLY) {
            // H1: the attempt is over whether it worked or not. Clear pending so the fighter can be retried after
            // another 10 s within 15 m of the anchor, even if the reads stay 0/UNSUPPORTED; restart the hold clock.
            f.ammoResupplyPending = false;
            f.ammoResupplyCounting = (r.rc == KEROSENE_OK);
            f.ammoEmptyAt = g_elapsed;
            if (r.rc != KEROSENE_OK) ++g_resupplyFailed;
            // 0.5.13 launcher roles: a launcher resupply reports the launcher hash and whether it landed. The role
            // is kept on failure so the 10 s retry gives the launcher again, but only kResupplyTrackMax times
            // (0.5.13 review B6): then the role ends and the fighter returns to normal orders and a normal loadout
            // instead of staying untracked (infinite) and walking back for ever.
            if (r.launcherHash && r.launcherOk) {
                f.launcherHash = r.launcherHash;
                f.launcherInHand = (r.weapon == WPN_ARMED);
                f.launcherEquipPending = false;
                f.launcherGives = 0;
                f.launcherRoleSeq = r.seq;
                f.resupplyTrackFails = 0;
                ++g_launcherResupplies;
                ++g_launcherConfirmed;
                f.ammoRunAt = -1e9;  // fresh run state next time the gun runs dry
                if (ammoWarnDue(AMMO_WARN_LAUNCHER))
                    logf(KEROSENE_LOG_INFO, "launcher: resupply returned launcher %08X to a faction %d fighter%s",
                         unsigned(r.launcherHash), f.faction, f.launcherInHand ? " (in hand)" : "");
            } else if (r.launcherHash) {
                f.launcherEquipPending = false;
                f.launcherInHand = false;
                ++f.resupplyTrackFails;
                if (ammoWarnDue(AMMO_WARN_LAUNCHER))
                    logf(KEROSENE_LOG_WARNING,
                         "launcher: resupply of launcher %08X for a faction %d fighter failed rc %d (%d/%d); role "
                         "kept, retried",
                         unsigned(r.launcherHash), f.faction, int(r.rc), f.resupplyTrackFails, kResupplyTrackMax);
                if (f.resupplyTrackFails >= kResupplyTrackMax) {
                    f.resupplyTrackFails = 0;
                    f.ammoEmptyAction = -1;  // stop walking back / waiting: normal orders again
                    f.ammoResupplyPending = false;
                    f.ammoResupplyCounting = false;
                    f.ammoRunAt = -1e9;
                    failLauncherRole(f, "launcher resupply tracking failed repeatedly");
                }
            } else if (r.rc == KEROSENE_OK) {
                // 0.5.13 review M2: a normal (non-launcher) resupply gave a fresh normal loadout: nothing saved.
                f.launcherSavedRounds = -1;
            }
        } else if (r.kind == ARM_LAUNCHER_ARM) {
            // 0.5.13 launcher roles: the anti-air arm job's verdict. launcherOk = the launcher give landed AND the
            // launcher is the tracked weapon (or the ped already had that launcher tracked: re-picked gunners are
            // never refilled); the launcher hash is reported back and becomes the fighter's tracked gunHash.
            f.launcherArmTried = true;
            f.launcherInHand = false;
            f.launcherEquipPending = false;
            f.launcherGives = 0;
            if (r.launcherOk && r.launcherHash) {
                        f.launcherHash = r.launcherHash;
                        f.gunHash = r.launcherHash;
                        f.launcherRoleSeq = r.seq;
                        ++g_launcherConfirmed;
                        if (ammoWarnDue(AMMO_WARN_LAUNCHER))
                            logf(KEROSENE_LOG_INFO, "launcher: faction %d fighter armed with launcher %08X", f.faction,
                                 unsigned(r.launcherHash));
            } else {
                // Heavy fallback (or the arm could not be tracked): failed launcher role (H1/M1), normal orders.
                ++g_launcherArmFails;
                failLauncherRole(f, "launcher arm failed");
            }
        } else if (r.kind == ARM_LAUNCHER_EQUIP) {
            // 0.5.13 launcher roles: the re-equip verdict (never a ped_ammo_set, the tracked rounds are unchanged).
            f.launcherEquipPending = false;
            if (r.launcherOk) {
                f.launcherInHand = true;
                f.launcherGives = 0;  // confirmed in hand: the attempt budget resets (0.5.13 review B1)
                if (ammoWarnDue(AMMO_WARN_LAUNCHER))
                    logf(KEROSENE_LOG_INFO, "launcher: faction %d fighter's launcher %08X confirmed in hand",
                         f.faction, unsigned(r.launcherHash));
            } else if (f.launcherHash && f.launcherGives >= kLauncherEquipMax) {
                // 0.5.13 review B1/H1: the attempts are used up: the role ends for good this war (failed launcher
                // role, buster off, normal loadout restored, out of every launcher role for the cooldown) instead
                // of re-equipping for ever with real rounds.
                failLauncherRole(f, "launcher could not be put in hand");
                if (ammoWarnDue(AMMO_WARN_LAUNCHER))
                    logf(KEROSENE_LOG_WARNING,
                         "launcher: faction %d launcher %08X not in hand after %d re-equip attempts; role ended",
                         f.faction, unsigned(r.launcherHash), kLauncherEquipMax);
            }
        } else if (r.kind == ARM_EQUIP_CHECK) {
            // 0.5.13 lane 1 fix: the delayed in-hand check finished; release the short repair hold either way
            // (normal budgeted repair may take over when it was not confirmed). No upgrade count here.
            if (f.upgradeEquipHash == r.gunHash || r.gunHash == 0) f.upgradeEquipHash = 0;
        }
        // 0.5.12: the arm step's verdict (current state, not history). WPN_ARMED: a real gun - clear the no-gun
        // flags and the CHASE pin. WPN_MELEE: holding the bat - pin Assault (CHASE) like the empty-fighter melee
        // path, so a stale Cover/Stand style cannot freeze it. WPN_UNARMED: positive "nothing in hand" and no
        // fallback could be given - walk-to-target orders in retargetAll. WPN_UNKNOWN / WPN_RECHECK /
        // WPN_NOT_CHECKED: leave the flags as they are. A stale launcher result never touches the gun hash.
        if (r.weapon == WPN_ARMED) {
            clearNoGunFlags(f);
            if (!staleLauncher && (r.gunHashGiven || r.gunHash)) f.gunHash = r.gunHash;
        } else if (r.weapon == WPN_MELEE) {
            if (!staleLauncher) {
                f.meleeFallback = true;
                f.unarmed = false;
                f.gunHash = 0;  // bat only: no gun to read by hash any more
                g_api->ped_combat_style(g_api->context, f.h, KEROSENE_COMBAT_CHASE);
            }
        } else if (r.weapon == WPN_UNARMED) {
            if (!staleLauncher) {
                f.meleeFallback = false;
                f.unarmed = true;
                f.gunHash = 0;
            }
        }
    }
}

void ammoEmptyPass() {
    if (!g_warActive || !g_warFiniteAmmo || !hasAmmoGet()) return;
    // 0.5.13 perf: applyAmmoResults() already ran this tick (tickWar calls it right before ammoEmptyPass); the second
    // call here drained nothing.
    const size_t n = g_fighters.size();
    if (n == 0) return;
    if (g_ammoCursor >= n) g_ammoCursor = 0;
    int checks = 0;
    for (size_t step = 0; step < n && checks < kAmmoChecksPerTick; ++step) {
        const size_t idx = (g_ammoCursor + step) % n;
        Fighter& f = g_fighters[idx];
        if (!ammoFighterEligible(f)) continue;
        if (g_elapsed - f.ammoLastCheck < kAmmoRecheckS) continue;
        f.ammoLastCheck = g_elapsed;
        ++checks;
        int32_t total = 0;
        int32_t rc = g_api->ped_ammo_get(g_api->context, f.h, 0u, &total);
        // 0.5.13 review H1: weapon 0 = "the gun in hand". A ped that holstered its gun reads BAD_ARG even though the
        // tracker still holds rounds for the gun it was given by hash. That read proves only the tracker entry,
        // not that the ped owns the gun: trackedRounds > 0 is handled below as UNCONFIRMED (worker re-equip /
        // carry-over repair), never as armed and never as empty; trackedRounds == 0 is a dry gun and goes to the
        // ordinary When Empty handling.
        int32_t trackedRounds = -1;
        if (rc == KEROSENE_BAD_ARG && f.gunHash && hasAmmoGet()) {
            int32_t tracked = 0;
            if (g_api->ped_ammo_get(g_api->context, f.h, f.gunHash, &tracked) == KEROSENE_OK) trackedRounds = tracked;
        }
        if (rc == KEROSENE_OK && total > 0) {
            // Rounds again (resupply landed, or picked a weapon up): clear the empty state quietly. 0.5.12 review:
            // a real gun is in hand again, so the bat-only / unarmed flags and the CHASE pin go too.
            clearNoGunFlags(f);
            if (f.ammoResupplyCounting) {
                f.ammoResupplyCounting = false;
                ++g_ammoResupplied;  // counted here, on the UI fiber, once the worker's refill is visible
            }
            if (f.ammoEmptyAction != -1) {
                f.ammoEmptyAction = -1;
                f.ammoEmptyAt = 0.0;
                f.ammoMeleeGiven = false;
                f.ammoMeleePending = false;
                f.ammoMeleeRetry = false;
                f.ammoMeleeTries = 0;
                f.ammoRunAt = -1e9;  // 0.5.13: fresh run state next time the gun runs dry
            }
            // 0.5.13 final review M-B: a confirmed gun in hand again resets the repair budget (only this periodic
            // read does that, never a give answering OK).
            f.repairEpisodes = 0;
            f.repairNextAt = 0.0;
            f.repairExhausted = false;
            f.upgradeEquipHash = 0;  // lane 1 fix: tracked gun read in hand, no repair hold needed
            continue;
        }
        // 0.5.13 final review M-A: a dry tracked gun (tracked rounds 0, nothing in hand) is a normal When Empty
        // case for every mode; a tracked gun with rounds left is the unconfirmed repair path; untracked too.
        if (rc == KEROSENE_BAD_ARG && trackedRounds == 0) rc = KEROSENE_OK;
        if (rc != KEROSENE_OK) {
            // Unknown: UNSUPPORTED = untracked/released, BAD_ARG = nothing in hand. Never treated as empty. The one
            // follow-up is the single retry of a failed melee bat give: the fighter may be holding fists by now.
            if (f.ammoMeleeRetry && !f.ammoMeleePending && hasGiveWeapon() && warAmmoOn()) {
                queueMeleeGive(f.h, !f.ammoMeleeSidearm);
                f.ammoMeleePending = true;
                f.ammoMeleeRetry = false;
                ++f.ammoMeleeTries;
            }
            // 0.5.12: BAD_ARG = nothing in hand. 0.5.12 review: only for a fighter that has NOT reached the empty
            // state yet (ammoEmptyAction == -1, no melee bat give pending or given). A fighter Kerosene stripped
            // mid-episode, or one holding the bat / its re-given sidearm, must keep its When Empty Melee / Retreat
            // / Resupply behaviour - queueing an arm check there could hand it fresh T0 guns and undo that. One
            // check per empty episode, then one re-check every 10 s while it is still marked unarmed (the re-check
            // skips the deferral and is not counted again in the summary).
            // 0.5.13 final review M-B: nothing in hand with the fighter never having reached the empty state (tracked
            // gun unconfirmed, or untracked): one budgeted repair episode (exponential back-off, hard cap, then one
            // bat attempt at most). A fighter Kerosene stripped mid-episode or holding the bat / its re-given
            // sidearm keeps its When Empty Melee / Retreat / Resupply behaviour.
            if (rc == KEROSENE_BAD_ARG && f.ammoEmptyAction == -1 && !f.ammoMeleePending && !f.ammoMeleeGiven &&
                !f.meleeFallback && !(f.upgradeEquipHash && g_elapsed < f.upgradeEquipDeadline) &&
                !isUpgradeActive(f.h))  // the upgrade worker may be between removing the old gun and giving the new one
                maybeQueueRepair(f);
            continue;
        }
        // rc == OK here: a dry gun in hand, or a tracked dry gun with nothing in hand (converted above). Both fall
        // through to the When Empty handling (Melee, Retreat or Resupply).
        // ---- estimate at 0 rounds ----------------------------------------------------------------------
        const KeroVec3 home = g_anchor[f.faction];
        const float toAnchor = dist3(f.pos, home);
        const int action = ammoEmptyMode();  // this war's snapshot: 0 melee, 1 retreat, 2 resupply
        if (f.ammoEmptyAction == -1) {
            f.ammoEmptyAction = action;
            f.ammoEmptyAt = g_elapsed;
            ++g_ammoEmptyCount;
            if (f.launcherHash) ++g_launcherDrySkips;  // 0.5.13: dry launcher fighter -> When Empty owns him
            logf(KEROSENE_LOG_INFO, "ammo: fighter %d empty (faction %d) -> %s", int(idx), f.faction,
                 action == 0 ? "melee" : action == 1 ? "retreat" : "resupply");
        }
        if (action == 0) {
            // Melee: the budget was set with FINITE|STRIP_WHEN_EMPTY, so Kerosene removes the empty gun's class at
            // 0 and the ped falls back to its sidearm or fists. Hand it the proven melee weapon once (worker-only
            // give; the worker also re-arms and tracks the sidearm once). A stale Cover/Stand style can freeze an
            // unarmed fighter, so pin this one to Assault (CHASE) and keep its target.
            if (!f.ammoMeleeGiven && !f.ammoMeleePending && !f.ammoMeleeRetry && f.ammoMeleeTries == 0 &&
                hasGiveWeapon() && warAmmoOn()) {
                queueMeleeGive(f.h, !f.ammoMeleeSidearm);
                f.ammoMeleePending = true;
                ++f.ammoMeleeTries;
            }
            g_api->ped_combat_style(g_api->context, f.h, KEROSENE_COMBAT_CHASE);
            const KeroHandle target = chooseTarget(f, g_havePlayer);
            // 0.5.13 review 1: a melee order on the player is remembered so retargetAll releases him (clear + new
            // order) when the player stops being a valid target; the melee state and weapon are untouched.
            f.orderedPlayer = handleValid(target) && sameHandle(target, g_player);
            if (handleValid(target)) g_api->ped_fight(g_api->context, f.h, target);
            continue;
        }
        // Retreat and resupply both walk back to the faction's anchor.
        if (action == 2) {
            if (toAnchor <= kAmmoResupplyRange) {
                // H1: one resupply item in flight at a time; the worker's result clears pending and restarts the
                // 10 s hold, so a resupply that failed or left the ped untracked is retried. 0.5.13: a fighter
                // whose launcher role is still confirmed gets the launcher back (launcher resupply), not a
                // normal loadout.
                if (!f.ammoResupplyPending && g_elapsed - f.ammoEmptyAt >= kAmmoResupplyHoldS) {
                    if (f.launcherHash && warAmmoOn() && hasGiveWeapon())
                        queueResupply(f.h, f.type, f.launcherHash, std::max(3, ammoBudget() / 12));
                    else
                        queueResupply(f.h, f.type, 0, 0, f.gunHash);
                    ++g_resupplyQueued;
                    f.ammoResupplyPending = true;
                    f.ammoEmptyAt = g_elapsed;
                }
            } else {
                orderAmmoRunBack(f, home);
            }
        } else {
            orderAmmoRunBack(f, home);
        }
    }
    g_ammoCursor = (n > 1) ? (g_ammoCursor + 1) % n : 0;  // rotate one slot per tick even when few are eligible
}

// UI-fiber sites (car crews, rappelled passengers) cannot call ped_give_weapon, so they queue a batched job.
void queueArm(KeroHandle ped, int type, bool keepRounds = false, uint32_t gunHash = 0, bool aircrew = false) {
    if (!handleValid(ped)) return;
    ArmItem it{ped, type};
    it.keepRounds = keepRounds;
    it.gunHash = gunHash;
    it.aircrew = aircrew;
    std::lock_guard<std::mutex> lock(g_armMutex);
    it.seq = ++g_armItemSeq;
    g_armPending.push_back(it);
}

void armOrQueue(KeroHandle ped, int type, bool aircrew = false) {
    if (!g_api) return;
    // 0.5.13 review 5/6: seated aircrew always take the give path (giveWeaponsFor via armJob, tier capped at T2 and
    // uncapped ammo restored in postAmmoResult), also with Escalation off and Finite Ammo off, so ped_arm_set's
    // Heavy collection (which can include a launcher) is never used for them.
    if (aircrew && hasGiveWeapon()) {
        queueArm(ped, type, false, 0, true);
        return;
    }
    if (!g_escalation) {
        // 0.5.13 (H1): escalation off with Finite Ammo and ped_give_weapon: the worker gives the Heavy-equivalent
        // loadout and caps it (armHeavyGive); ped_arm_set is only its fallback when every give fails, so the UI
        // fiber does not set the Heavy collection here and the T0 fallback is not reached.
        if (warAmmoOn() && hasGiveWeapon()) {
            queueArm(ped, type, false, 0, aircrew);
            return;
        }
        g_api->ped_arm_set(g_api->context, ped, 2);
        // ped_ammo_set is worker-only: cap weapon 0 in the arm job. 0.5.12: with ped_give_weapon present the
        // worker item also verifies the engine Heavy loadout really left a weapon in hand (the field showed
        // "nothing in hand" here) and falls back to the T0 give loadout, then the melee bat. (Without Finite
        // Ammo, or without ped_give_weapon, this 0.5.12 order is unchanged.)
        if (warAmmoOn() || hasGiveWeapon()) queueAmmoOnly(ped, type);
        return;
    }
    if (!hasGiveWeapon()) {
        g_api->ped_arm_set(g_api->context, ped, armSetForTier(std::max(0, g_escTier.load())));
        if (warAmmoOn()) queueAmmoOnly(ped, type);
        return;
    }
    queueArm(ped, type, false, 0, aircrew);
}

struct ArmJobCtx {
    int tier = 0;
    unsigned epoch = 0;  // 0.5.13 review low: war this job was posted for (stale jobs hand out nothing)
    std::vector<ArmItem> items;
};

// Worker fiber (0.5.13 re-review M1): the finite cap for an arm step that carries the fighter's tracked gun hash.
// The tracker entry for that hash is read FIRST: when it already exists it counts as capped and is never re-set
// to the full budget (a gun that was holstered and drawn again before the worker ran is not a free refill). If
// the gun is back in hand the step reports OK (armed); if not it reports BAD_ARG so the unconfirmed path runs.
// Only when nothing is tracked for that hash does the fresh cap apply to the gun in hand (weapon 0).
int32_t armFiniteCapForItem(const ArmItem& it, int32_t& ammoRcOut) {
    ammoRcOut = KEROSENE_UNSUPPORTED;
    if (!warAmmoOn()) return KEROSENE_UNSUPPORTED;
    if (it.gunHash && hasAmmoGet()) {
        int32_t tracked = -1;
        if (g_api->ped_ammo_get(g_api->context, it.h, it.gunHash, &tracked) != KEROSENE_OK) tracked = -1;
        if (tracked >= 0) {
            int32_t inhand = 0;
            const int32_t hrc = g_api->ped_ammo_get(g_api->context, it.h, 0u, &inhand);
            if (hrc == KEROSENE_OK || hrc == KEROSENE_UNSUPPORTED) {
                ammoRcOut = KEROSENE_OK;
                return KEROSENE_OK;
            }
            ammoRcOut = KEROSENE_BAD_ARG;
            return KEROSENE_BAD_ARG;
        }
    }
    const int32_t rc = applyFiniteAmmo(it.h, ammoBudget());
    ammoRcOut = rc;
    return rc;
}

void armJob(void* user) {
    ArmJobCtx* ctx = static_cast<ArmJobCtx*>(user);
    if (!ctx) return;
    // 0.5.13 review low: a job from an earlier war (or a cancelled spawn) gives nothing and posts no results; it
    // only clears the busy flag when this job still owns it (a new war already reset it).
    if (ctx->epoch != g_warEpoch.load() || g_cancelSpawn || !g_warActive) {
        // 0.5.13 lane 1 fix: these items will never post a result, so release their in-flight upgrade marks here.
        // 0.5.13 review F1: an upgrade recheck (ARM_RECHECK queued by deferWeaponRecheck with upgrade=true) holds a
        // mark too, not only an upgrade ARM_ARM item. releaseUpgradeActive matches the item's own seq and handle, so
        // a newer mark belonging to another item is never released.
        for (const ArmItem& it : ctx->items)
            if (it.keepRounds && (it.kind == ARM_ARM || it.kind == ARM_RECHECK))
                releaseUpgradeActive(it.h, it.seq);
        if (g_armBusyEpoch.load() == ctx->epoch) g_armBusy = false;
        delete ctx;
        return;
    }
    // 0.5.13 lane 1: every exit that posts no result releases the fighter's in-flight upgrade mark (dropUpgrade
    // below and the stale-job return above), without posting a result or counting an outcome. That covers an
    // invalid handle, missing API/g_live, stale epoch/cancel, the ped_info dead/gone check and the aircrew skip.
    const bool armApis = hasGiveWeapon() || warAmmoOn();
    for (const ArmItem& it : ctx->items) {
        const bool upgradeItem = it.keepRounds && it.kind == ARM_ARM;
        // 0.5.13 review F1: the two item kinds that can hold an in-flight upgrade mark are an upgrade ARM_ARM item
        // and an upgrade ARM_RECHECK item (deferWeaponRecheck). A dropped one of either kind must release its mark,
        // or the fighter's weapon repairs stay blocked until the war ends. The release is keyed on the item's own
        // seq + handle, so a newer mark for the same fighter (another item) is left alone.
        const bool holdsUpgradeMark = it.keepRounds && (it.kind == ARM_ARM || it.kind == ARM_RECHECK);
        const auto dropUpgrade = [&]() {
            if (holdsUpgradeMark) releaseUpgradeActive(it.h, it.seq);
        };
        // 0.5.13 re-review low: each item is checked against its own war epoch (a deferred item may outlive
        // its war if the queue was not cleared), and every result is stamped with the item's epoch.
        const unsigned itemEpoch = it.epoch ? it.epoch : ctx->epoch;
        if (!g_live || !armApis || !handleValid(it.h) || itemEpoch != g_warEpoch.load() || g_cancelSpawn ||
            !g_warActive) {
            dropUpgrade();
            continue;
        }
        uint32_t gh = 0;  // 0.5.13 (A): primary hash a give loadout lands in this item (reported to the UI)
        // 0.5.13 (D): tier-rise upgrade items are re-armed only for living, taskable peds; a dead/gone one is
        // dropped here without spending a give on it (and its in-flight mark is released).
        if (upgradeItem) {
            KeroPedInfoV1 upInfo{};
            upInfo.size = sizeof upInfo;
            if (hostPedInfo(it.h, &upInfo) != KEROSENE_OK || upInfo.alive != 1) {
                dropUpgrade();
                continue;
            }
        }
                if (it.kind == ARM_AMMO_ONLY) {
                    // 0.5.12: cap the rounds in hand, no re-give; then verify the ped really holds a weapon (the
                    // UI-fiber arm_set fallback or the finite cap alone ran before this item): short re-verify, T0
                    // give loadout, then the melee bat fallback. The outcome sets the Fighter's flags. A periodic
                    // re-check of an already unarmed fighter skips the deferral and is not counted again.
                    // 0.5.13 re-review M1: the cap goes through armFiniteCapForItem so an already tracked gun is
                    // never reset to the full budget; only an armed / melee verdict from a real give replaces the
                    // fighter's gunHash (gunHashGiven).
                    int32_t rc = KEROSENE_OK;
                    int32_t ammoRc = KEROSENE_UNSUPPORTED;
                    if (warAmmoOn()) rc = armFiniteCapForItem(it, ammoRc);
                    int w;
                    bool gaveRan = false;
                    if (it.recheckTick) {
                        const int st = workerWeaponState(it.h, ammoRc, it.gunHash);
                        if (st == WW_ARMED) w = WPN_ARMED;
                        else if (st == WW_UNKNOWN) w = WPN_UNKNOWN;
                        else if (st == WW_UNCONFIRMED)
                            w = resolveUnconfirmed(it.h, it.type, "arm set", it.gunHash, false, &gh);
                        else if (!g_escalation && warAmmoOn() && hasGiveWeapon()) {
                            gaveRan = true;
                            w = armHeavyGive(it.h, it.type, "arm set", &gh);  // 0.5.13 H1: Heavy-equivalent, not T0
                        } else {
                            gaveRan = true;
                            // 0.5.13 A: war tier; 0.5.13 gear-weapons: a fighter known to hold an ordinary T4 gun
                            // gets no launcher on this no-weapon give.
                            w = noWeaponFallback(it.h, it.type, "arm set", true, false, &gh, -1, !isOrdinaryT4Gun(it.gunHash));
                        }
                    } else if (!g_escalation && warAmmoOn() && hasGiveWeapon()) {
                        // 0.5.13 H1: escalation off + Finite Ammo + ped_give_weapon. A gun already in hand is just
                        // capped (OK); "nothing in hand" (BAD_ARG) gives the Heavy-equivalent loadout and caps it.
                        // 0.5.13 re-review M2: with a tracked hash the unconfirmed re-equip / carry-over runs first.
                        if (rc == KEROSENE_OK) w = WPN_ARMED;
                        else if (rc == KEROSENE_BAD_ARG) {
                            const int st = it.gunHash ? workerWeaponState(it.h, rc, it.gunHash) : WW_NONE;
                            if (st == WW_UNCONFIRMED)
                                w = resolveUnconfirmed(it.h, it.type, "arm set", it.gunHash, true, &gh);
                            else if (st == WW_UNKNOWN) w = WPN_UNKNOWN;
                            else {
                                gaveRan = true;
                                w = armHeavyGive(it.h, it.type, "heavy give", &gh);
                            }
                        } else w = ensureWorkerWeapon(it.h, it.type, rc, "arm set", true, true, &gh, it.gunHash, itemEpoch);
                    } else {
                        w = ensureWorkerWeapon(it.h, it.type, ammoRc, "arm set", true, true, &gh, it.gunHash, itemEpoch);
                    }
                    const bool hashGiven = gaveRan && (w == WPN_ARMED || w == WPN_MELEE || w == WPN_UNARMED);
                    postAmmoResult(it.h, ARM_AMMO_ONLY, rc, w, gh, 0, itemEpoch, hashGiven, 0, false, it.seq);
                } else if (it.kind == ARM_RECHECK) {
                    // 0.5.12 review: the short re-verify (~1 s after the arm step found nothing in hand). The
                    // engine loadout collection may have landed meanwhile. A real gun → armed; still nothing →
                    // the T0 give loadout (unless it just ran: giveTried) and then the melee bat.
                    int32_t rc = KEROSENE_OK;
                    int32_t ammoRc = KEROSENE_UNSUPPORTED;
                    if (warAmmoOn()) rc = armFiniteCapForItem(it, ammoRc);  // 0.5.13 re-review M1
                    const int st = workerWeaponState(it.h, ammoRc, it.gunHash);
                    int w;
                    if (st == WW_ARMED) w = WPN_ARMED;
                    else if (st == WW_UNKNOWN) w = WPN_UNKNOWN;
                    else if (st == WW_UNCONFIRMED)
                        w = resolveUnconfirmed(it.h, it.type, "arm set", it.gunHash, true, &gh);
                    // 0.5.13 A: war tier; 0.5.13 gear-weapons: a fighter whose known gun is an ordinary T4 gun gets
                    // no launcher on this fallback give (unknown hash 0 keeps the full mix).
                    else w = noWeaponFallback(it.h, it.type, "arm set", !it.giveTried, true, &gh, -1, !isOrdinaryT4Gun(it.gunHash));
                    // 0.5.13 re-review low: an upgrade recheck reports its kept / re-armed / dropped outcome only
                    // when final (kept = the same tracked gun confirmed in hand, re-armed = a new gun hash).
                    int outcome = 0;
                    if (it.keepRounds) {
                        if (w == WPN_RECHECK) outcome = 0;
                        else if (w == WPN_ARMED) outcome = (gh == 0 || gh == it.gunHash) ? 1 : 2;  // gh 0: old gun in hand
                        else outcome = 3;
                    }
                    const bool hashGiven = w == WPN_ARMED && gh != 0 && gh != it.gunHash;
                    postAmmoResult(it.h, ARM_RECHECK, rc, w, gh, outcome, itemEpoch, hashGiven, 0, false, it.seq);
                } else if (it.kind == ARM_MELEE) {
                    // 0.5.5 melee: Kerosene stripped the empty primary. Give the proven bat (not equipped: the game
                    // falls back to the sidearm), then, once per fighter (type 1), re-give and equip the T0 sidearm
                    // the loadout used and set this war's budget on it (FINITE|STRIP in Melee mode) so the sidearm
                    // runs out too. Called directly, not via weaponGiveAttempt: a stale handle must not blacklist
                    // the bat for loadouts. The outcome goes back to the UI fiber (counts / one retry on failure).
                    int32_t rc = KEROSENE_ERROR;
                    uint32_t meleeGun = 0;  // 0.5.13 review low: tracker now holds the re-given sidearm (or nothing)
                    if (warAmmoOn() && hasGiveWeapon()) {
                        rc = g_api->ped_give_weapon(g_api->context, it.h, kAmmoMeleeHash, 1, 0);
                        if (rc != KEROSENE_OK) {
                            if (ammoWarnDue(AMMO_WARN_MELEE))
                                logf(KEROSENE_LOG_WARNING,
                                     "ammo: melee weapon give failed rc %d (fighter keeps fists; retried once)",
                                     int(rc));
                        } else if (it.type) {
                            const int sideSlot = pickWeaponIndex(kTierWeapons[0], 2);
                            const int sideAmmo = std::max(10, ammoBudget() / 4);
                            if (sideSlot >= 0 &&
                                g_api->ped_give_weapon(g_api->context, it.h, kTierWeapons[0][sideSlot], sideAmmo,
                                                       1) == KEROSENE_OK) {
                                applyFiniteAmmo(it.h, sideAmmo);  // weapon 0 = the sidearm just equipped
                                meleeGun = kTierWeapons[0][sideSlot];
                            } else if (ammoWarnDue(AMMO_WARN_MELEE))
                                logLine(KEROSENE_LOG_WARNING,
                                        "ammo: melee sidearm re-give failed; the sidearm stays untracked");
                        }
                    }
                    postAmmoResult(it.h, ARM_MELEE, rc, -1, meleeGun, 0, itemEpoch, false, 0, false, it.seq);
                } else if (it.kind == ARM_LAUNCHER_EQUIP) {
                    // 0.5.13 launcher roles: put the already tracked launcher back in hand while engaging. Ammo 0
                    // is the same single-round re-equip as reequipTrackedGun (Kerosene hands out a round for 0);
                    // no ped_ammo_set here, so the tracked launcher rounds are never refilled by a re-equip.
                    // 0.5.13 review B3: "in hand" means the tracker holds the launcher hash AND the weapon in hand
                    // is the tracked one (ped_ammo_get(hash) OK and ped_ammo_get(0) OK): a tracked rifle in hand
                    // must never read as the launcher.
                    int32_t rc = KEROSENE_ERROR;
                    bool inHand = false;
                    if (it.gunHash && hasGiveWeapon()) {
                        rc = reequipTrackedGun(it.h, it.gunHash);
                        if (rc == KEROSENE_OK) {
                            if (!hasAmmoGet()) inHand = true;
                            else {
                                int32_t tracked = 0, total = 0;
                                inHand = g_api->ped_ammo_get(g_api->context, it.h, it.gunHash, &tracked) == KEROSENE_OK &&
                                         g_api->ped_ammo_get(g_api->context, it.h, 0u, &total) == KEROSENE_OK;
                            }
                        }
                    }
                    postAmmoResult(it.h, ARM_LAUNCHER_EQUIP, rc, inHand ? WPN_ARMED : WPN_UNKNOWN, 0, 0, itemEpoch,
                                   false, it.gunHash, inHand, it.seq);
                } else if (it.kind == ARM_EQUIP_CHECK) {
                    // 0.5.13 lane 1 fix: bounded (~1 s, one item) in-hand confirm for an upgrade that already
                    // LANDED. It never sets ammo, never gives a loadout and never loops: at most one ammo-0
                    // re-equip of the same tracked hash, then one log line. If the tracker no longer holds
                    // gunHash (a later tier upgrade moved it) the check does nothing.
                    int32_t tracked = 0;
                    bool confirmed = false;
                    uint32_t hashOut = 0;
                    int32_t rc = KEROSENE_OK;
                    if (it.gunHash &&
                        g_api->ped_ammo_get(g_api->context, it.h, it.gunHash, &tracked) == KEROSENE_OK) {
                        hashOut = it.gunHash;
                        int32_t inhand = 0;
                        confirmed = g_api->ped_ammo_get(g_api->context, it.h, 0u, &inhand) == KEROSENE_OK;
                        if (!confirmed && hasGiveWeapon()) {
                            reequipTrackedGun(it.h, it.gunHash);  // ammo-0 give only: no tracking set, no refill
                            int32_t again = 0;
                            confirmed = g_api->ped_ammo_get(g_api->context, it.h, 0u, &again) == KEROSENE_OK;
                        }
                    } else {
                        rc = KEROSENE_UNSUPPORTED;  // no longer tracked: nothing to confirm or re-equip
                    }
                    if (hashOut)
                        logf(confirmed ? KEROSENE_LOG_INFO : KEROSENE_LOG_WARNING,
                             "escalation upgrade: type %d new gun %08X delayed check: %s (%d round(s) tracked, no "
                             "budget set)",
                             it.type, unsigned(it.gunHash),
                             confirmed ? "confirmed in hand"
                                       : "still not in hand after one re-equip; normal repair may follow",
                             int(tracked));
                    postAmmoResult(it.h, ARM_EQUIP_CHECK, rc, confirmed ? WPN_ARMED : WPN_UNKNOWN, hashOut, 0,
                                   itemEpoch, false, 0, false, it.seq);
                } else if (it.kind == ARM_SEAT_TRY) {
                    // 0.5.13 seat guns: give one candidate gun to a seated aircraft passenger and track it
                    // TEMPORARILY so the delayed check can read whether the game really put it in his hand.
                    // Direct ped_give_weapon call, NOT weaponGiveAttempt: a seat trial never feeds the shared
                    // ground give-failure/blacklist counters, and these hashes are ordinary ground guns too.
                    // Tracking is FINITE only (never STRIP_WHEN_EMPTY) with kSeatGunTrialRounds: the estimate can
                    // never reach 0, so nothing can strip the gun even if the gunner fires during the settle
                    // time. The check (or the abandon item) removes it again with restoreGameAmmo.
                    if (!isAircrewPed(it.h)) continue;  // left the seat before the give ran: nothing to try
                    // Late TRY: the seat's walk deadline is past or too close to finish the settle and the one
                    // re-equip read. The seat has already fallen back (or falls back at the deadline) to the
                    // normal seat gun; a give here would put the candidate over the fallback and leave
                    // tracking behind. Dropped in queue order, no give, no tracking, no result.
                    if (it.expiresAt > 0.0 &&
                        steadyNowSeconds() + kSeatGunSettleS + kSeatGunReequipReadS > it.expiresAt)
                        continue;
                    KeroPedInfoV1 pi{};
                    pi.size = sizeof pi;
                    const bool alive = hostPedInfo(it.h, &pi) == KEROSENE_OK && pi.alive != 0;
                    int32_t giveRc = KEROSENE_ERROR;
                    int32_t trackRc = KEROSENE_ERROR;
                    if (alive && it.gunHash && hasGiveWeapon()) {
                        giveRc = g_api->ped_give_weapon(g_api->context, it.h, it.gunHash, 300, 1);
                        if (giveRc == KEROSENE_OK && hasAmmoSet()) {
                            trackRc = g_api->ped_ammo_set(g_api->context, it.h, it.gunHash, kSeatGunTrialRounds,
                                                          uint32_t(KEROSENE_AMMO_FINITE));
                        } else if (giveRc == KEROSENE_OK) {
                            trackRc = KEROSENE_UNSUPPORTED;
                        }
                    }
                    if (trackRc != KEROSENE_OK) {
                        // not given, dead/gone, or no temporary tracking: cannot judge, never condemn the gun
                        postSeatGunResult(it.h, it.gunHash, SEAT_VERDICT_UNKNOWN, -1, -1, -1, -1, giveRc, trackRc,
                                          it.seatTrial, itemEpoch);
                        continue;
                    }
                    ArmItem chk;
                    chk.h = it.h;
                    chk.type = it.type;
                    chk.kind = ARM_SEAT_CHECK;
                    chk.gunHash = it.gunHash;
                    chk.notBefore = steadyNowSeconds() + kSeatGunSettleS;
                    chk.epoch = itemEpoch;
                    chk.seatTrial = it.seatTrial;
                    chk.expiresAt = it.expiresAt;
                    if (!pushArmItem(chk)) {
                        restoreGameAmmo(it.h);  // no check can clean up: drop the trial tracking right here
                        postSeatGunResult(it.h, it.gunHash, SEAT_VERDICT_UNKNOWN, -1, -1, -1, -1, giveRc, trackRc,
                                          it.seatTrial, itemEpoch);
                    }
                } else if (it.kind == ARM_SEAT_CHECK) {
                    // 0.5.13 seat guns: the delayed in-hand check for one candidate. Stage 0 is the first read
                    // after the settle. If it is not rc 0 the equip may simply have been ignored by the game (a
                    // gun given right after spawn can be ignored even when it works later), so the candidate is
                    // re-equipped ONCE with the existing ammo-0 re-equip give (tracker untouched) and stage 1
                    // reads again kSeatGunReequipReadS later. Only a stage-1 read rc 11 after a successful
                    // re-equip is a refusal; a failed re-equip or anything else is unknown. Only while the ped
                    // is still a seated aircrew handle: after a rappel conversion (or a despawn) the seat state
                    // is gone and the abandon item has removed the trial tracking, so a late check does nothing
                    // and can never untrack the ped's new ground loadout.
                    if (!isAircrewPed(it.h)) continue;
                    int32_t read1Rc = it.seatFirstRc;
                    int32_t read2Rc = -1;
                    int32_t reequipRc = -1;
                    int32_t readRc = -1;  // deciding read (second read when one was taken)
                    int verdict = SEAT_VERDICT_UNKNOWN;
                    bool live = false;
                    if (hasAmmoGet() && hasAmmoSet()) {
                        KeroPedInfoV1 pi{};
                        pi.size = sizeof pi;
                        live = hostPedInfo(it.h, &pi) == KEROSENE_OK && pi.alive != 0;
                        if (live) {
                            int32_t tracked = 0;
                            // the read only means something while the tracker still holds this candidate hash
                            if (g_api->ped_ammo_get(g_api->context, it.h, it.gunHash, &tracked) == KEROSENE_OK) {
                                int32_t total = 0;
                                const int32_t rc = g_api->ped_ammo_get(g_api->context, it.h, 0u, &total);
                                if (it.seatStage == 0) {
                                    read1Rc = rc;
                                    if (rc == KEROSENE_OK) {
                                        readRc = rc;
                                        verdict = SEAT_VERDICT_HELD;
                                    } else {
                                        reequipRc = reequipTrackedGun(it.h, it.gunHash);
                                        if (reequipRc == KEROSENE_OK) {
                                            ArmItem again = it;
                                            again.seatStage = 1;
                                            again.seatFirstRc = read1Rc;
                                            again.notBefore = steadyNowSeconds() + kSeatGunReequipReadS;
                                            if (pushArmItem(again)) continue;  // tracking stays for the stage-1 read
                                        }
                                        readRc = rc;  // no second read: inconclusive, never a refusal
                                    }
                                } else {
                                    read2Rc = rc;
                                    readRc = rc;
                                    if (rc == KEROSENE_OK) verdict = SEAT_VERDICT_HELD;
                                    else if (rc == KEROSENE_UNSUPPORTED)
                                        verdict = SEAT_VERDICT_REFUSED;  // tracked, but another gun is in hand
                                                                         // (empty hands report rc 2 = unknown)
                                }
                            }
                        }
                    }
                    // untrack the trial tracking before the verdict goes out (no inventory or game ammo change:
                    // the gun keeps its rounds and the passenger stays on normal game ammo). Only for a live,
                    // valid ped: untracking a dead or gone ped fails and would only log a misleading warning,
                    // and Kerosene drops a dead/gone ped's entry itself.
                    if (live && handleValid(it.h)) restoreGameAmmo(it.h);
                    postSeatGunResult(it.h, it.gunHash, verdict, readRc, read1Rc, read2Rc, reequipRc, KEROSENE_OK,
                                      KEROSENE_OK, it.seatTrial, itemEpoch);
                } else if (it.kind == ARM_SEAT_ABANDON) {
                    // 0.5.13 seat guns: remove the temporary trial tracking of one candidate. Queued at the
                    // walk timeout (ahead of the fallback seat gun item, passenger still seated) or on rappel
                    // conversion (ahead of his ground loadout item). The ped may still be aircrew or already
                    // converted. Removes the entry ONLY while the tracker holds this trial's candidate hash
                    // (ped_ammo_get(h, gunHash) == OK), and because the item is always queued ahead of the
                    // fallback / ground loadout items for that ped, that entry is the trial's: any later
                    // tracking item is queued after it, and a later trial starts with its own TRY. A pending
                    // check that runs after it finds no entry (no read, no re-equip) and its result is dropped.
                    // No result.
                    if (!handleValid(it.h) || !it.gunHash || !hasAmmoGet() || !hasAmmoSet()) continue;
                    int32_t tracked = 0;
                    if (g_api->ped_ammo_get(g_api->context, it.h, it.gunHash, &tracked) == KEROSENE_OK)
                        restoreGameAmmo(it.h);
                } else if (it.kind == ARM_RESTORE) {
                    // 0.5.13 review B4/M2: normal current-tier loadout after a launcher role ended. carryRounds is
                    // the restored round count (the saved pre-launcher rifle count, else the launcher rounds left,
                    // else the launcher budget): the new primary is tracked with min(budget, carry); carry 0 is
                    // tracked at 0 rounds with FINITE only (no STRIP, review B2: the dry new gun stays in hand and
                    // When Empty owns him, also on a host that strips a 0-round STRIP set at once). -1 = no carry.
                    // carry 0 reaches giveWeaponsFor / applyFiniteAmmo, or the ped_arm_set fallback set at 0.
                    int32_t rc = KEROSENE_OK;
                    int w = WPN_UNKNOWN;
                    bool gaveRan = false;
                    const int32_t carry = it.carryRounds >= 0 ? it.carryRounds : -1;
                    if (g_escalation && hasGiveWeapon()) {
                        bool gave = false;
                        // 0.5.13 lane old-gun: a restore (launcher role ended, or launcher gone) never draws a
                        // launcher from the T4 mix, with Finite Ammo on or off: allowLaunchers false, like the
                        // noWeaponFallback repair below. Fresh spawns and tier-rise upgrades keep the full mix.
                        rc = giveWeaponsFor(it.h, it.type, armItemTier(it, ctx->tier), &gave, &gh, carry, false);
                        gaveRan = true;
                        if (gave) {
                            w = WPN_ARMED;
                        } else {
                            const int st = workerWeaponState(it.h, warAmmoOn() ? rc : KEROSENE_UNSUPPORTED, 0);
                            if (st == WW_ARMED) w = WPN_ARMED;
                            else if (st == WW_UNKNOWN) w = WPN_UNKNOWN;
                            else w = noWeaponFallback(it.h, it.type, "restore", false, true, &gh, carry, false);
                        }
                    } else if (!g_escalation && warAmmoOn() && hasGiveWeapon()) {
                        // Escalation off: the Heavy-equivalent give with the same carry cap (no free full budget).
                        bool gave = false;
                        gaveRan = true;
                        rc = giveWeaponsFor(it.h, it.type, kHeavyEquivTier, &gave, &gh, carry, false);
                        if (gave) w = WPN_ARMED;
                        else {
                            const int st = workerWeaponState(it.h, warAmmoOn() ? rc : KEROSENE_UNSUPPORTED, 0);
                            if (st == WW_ARMED) w = WPN_ARMED;
                            else if (st == WW_UNKNOWN) w = WPN_UNKNOWN;
                            else w = noWeaponFallback(it.h, it.type, "restore", false, true, &gh, carry, false);
                        }
                    } else {
                        if (warAmmoOn()) rc = applyFiniteAmmo(it.h, carry >= 0 ? carry : ammoBudget());
                        w = ensureWorkerWeapon(it.h, it.type, warAmmoOn() ? rc : KEROSENE_UNSUPPORTED, "restore", true,
                                               true, &gh, 0, itemEpoch);
                    }
                    postAmmoResult(it.h, ARM_ARM, rc, w, gh, 0, itemEpoch, gaveRan && w != WPN_UNKNOWN, 0, false,
                                   it.seq);
                } else if (it.kind == ARM_RESUPPLY && it.launcherHash && warAmmoOn() && hasGiveWeapon()) {
                    // 0.5.13 launcher roles: resupply the launcher the fighter's role relies on. Re-give the
                    // launcher (equipped), then untrack and track it again by explicit hash with a fresh launcher
                    // budget: the existing Resupply path, not a refill on re-assignment. Untracking first is what
                    // lets Melee mode restock a launcher that was spent and stripped under the same hash.
                    // 0.5.13 review B6: if the by-hash tracking fails after the untrack, retry once on the weapon
                    // in hand (the launcher just equipped, verified back to the launcher hash) so a ped is never
                    // left untracked (infinite) by a failed set; if that fails too the result is a failure and the
                    // UI counts it and retries a bounded number of times.
                    const int launcherAmmo = std::max(1, it.launcherAmmo);
                    int32_t rc = KEROSENE_ERROR;
                    if (weaponGiveAttempt(it.h, it.launcherHash, launcherAmmo, 1, "resupply", 0)) {
                        restoreGameAmmo(it.h);
                        rc = applyFiniteAmmo(it.h, launcherAmmo, it.launcherHash);
                        if (rc != KEROSENE_OK) {
                            const int32_t rc0 = applyFiniteAmmo(it.h, launcherAmmo, 0u);
                            int32_t t = 0;
                            if (rc0 == KEROSENE_OK && hasAmmoGet() &&
                                g_api->ped_ammo_get(g_api->context, it.h, it.launcherHash, &t) == KEROSENE_OK)
                                rc = KEROSENE_OK;
                        }
                        int32_t tracked = 0, inhand = 0;
                        const bool inHand = rc == KEROSENE_OK && hasAmmoGet() &&
                                            g_api->ped_ammo_get(g_api->context, it.h, it.launcherHash, &tracked) ==
                                                KEROSENE_OK &&
                                            g_api->ped_ammo_get(g_api->context, it.h, 0u, &inhand) == KEROSENE_OK;
                        postAmmoResult(it.h, ARM_RESUPPLY, rc, inHand ? WPN_ARMED : WPN_UNKNOWN, it.launcherHash, 0,
                                       itemEpoch, rc == KEROSENE_OK, it.launcherHash, rc == KEROSENE_OK, it.seq);
                    } else {
                        postAmmoResult(it.h, ARM_RESUPPLY, rc, WPN_UNKNOWN, 0, 0, itemEpoch, false, it.launcherHash,
                                       false, it.seq);
                    }
                } else if (it.kind == ARM_RESUPPLY) {
                    // 0.5.5 resupply: re-give the gun first (the ped may hold nothing after a strip), then set the
                    // finite budget again on the gun in hand. Escalation+ped_give_weapon: full loadout; otherwise
                    // the engine loadout via ped_arm_set. Never sets weapon 0 on empty hands.
                    int32_t rc = KEROSENE_OK;
                    int w;
                    bool gaveRan = false;
                    if (!g_escalation && warAmmoOn() && hasGiveWeapon()) {
                        // 0.5.13 H1: escalation-off resupply gives the Heavy-equivalent loadout itself (capped),
                        // bat only when every give fails, instead of ped_arm_set + a T0 give-loadout fallback.
                        gaveRan = true;
                        w = armHeavyGive(it.h, it.type, "resupply", &gh);
                    } else {
                        if (g_escalation && hasGiveWeapon()) {
                            gaveRan = true;
                            // 0.5.13 gear-weapons: it.noLaunchers (ordinary T4 tracked gun) keeps the resupply draw off
                            // launchers; a launcher carrier or unknown hash keeps the full mix.
                            rc = giveWeaponsFor(it.h, it.type, armItemTier(it, ctx->tier), nullptr, &gh, -1, !it.noLaunchers);
                        } else {
                            g_api->ped_arm_set(g_api->context, it.h, g_escalation ? armSetForTier(ctx->tier) : 2);
                            if (warAmmoOn()) rc = applyFiniteAmmo(it.h, ammoBudget());
                        }
                        // 0.5.12: a resupply that left no gun in hand gets the same verification as any arm step.
                        // No deferral here (the fighter already waited out the resupply hold) and not counted
                        // again in the no-weapon summary counter: a real gun → armed, nothing in hand → the
                        // current-tier give loadout (0.5.13 A) and then the bat.
                        w = ensureWorkerWeapon(it.h, it.type, warAmmoOn() ? rc : KEROSENE_UNSUPPORTED, "resupply", false,
                                                false, &gh, it.gunHash, itemEpoch);
                    }
                    postAmmoResult(it.h, ARM_RESUPPLY, rc, w, gh, 0, itemEpoch, gaveRan && w != WPN_UNKNOWN, 0, false,
                                   it.seq);
                } else {
                    // 0.5.12: plain arm. Escalation + ped_give_weapon: tier loadout, verified (a gun that landed
                    // counts as armed; otherwise the T0 give loadout was already tried, so the short re-verify and
                    // the melee bat come next). Escalation off / no give API: the finite cap only, then the full
                    // verification (short re-verify first).
                    // 0.5.13 lane 1: a tier-rise upgrade (keepRounds) gives a living ordinary finite fighter the
                    // current tier loadout through the normal give path (giveWeaponsFor), equipped, with a fresh
                    // finite budget tracked on the NEW primary hash. Only a give that really landed counts as
                    // upgraded (outcome 2); if it fails the old gun keeps its tracking and remaining rounds and the
                    // fighter is counted as kept (outcome 1). Drivers that must not be re-armed are never listed
                    // by updateEscalation (launcher roles, melee/When Empty, animals, truce/wanted cops, allies);
                    // the worker also drops dry / untracked-old / launcher-hash / aircrew items without a give.
                    const bool upgrade = it.keepRounds;
                    if (upgrade && (it.aircrew || isAircrewPed(it.h))) {  // seated aircrew are never upgraded
                        releaseUpgradeActive(it.h, it.seq);
                        continue;
                    }
                    if (upgrade && g_escalation && warAmmoOn() && hasGiveWeapon() && hasAmmoGet() && it.gunHash) {
                        if (isLauncherRoleHash(it.gunHash)) {
                            postAmmoResult(it.h, ARM_ARM, KEROSENE_OK, WPN_UNKNOWN, 0, 3, itemEpoch, false, 0, false,
                                           it.seq);
                            continue;
                        }
                        int32_t oldRounds = 0;
                        const bool oldTracked =
                            g_api->ped_ammo_get(g_api->context, it.h, it.gunHash, &oldRounds) == KEROSENE_OK;
                        if (!oldTracked || oldRounds <= 0) {
                            // The tracker no longer holds the old gun (it moved to a melee sidearm or another gun)
                            // or the old gun is dry: When Empty / the repair pass owns him. Never a fresh give here.
                            postAmmoResult(it.h, ARM_ARM, KEROSENE_OK, WPN_UNKNOWN, 0, 3, itemEpoch, false, 0, false,
                                           it.seq);
                            continue;
                        }
                        const int upTier = armItemTier(it, ctx->tier);
                        const int upSideSlot = pickWeaponIndex(kTierWeapons[0], 2);
                        const uint32_t upSideHash = upSideSlot >= 0 ? kTierWeapons[0][upSideSlot] : 0u;
                        // 0.5.13 lane old-gun (ABI 1.19): on a host with ped_remove_weapon_wait the old gun is removed
                        // BEFORE the new tier give, because the game's class remove could otherwise also take the
                        // new gun when both are the same carry class (long gun + long gun); a sidearm of another
                        // class survives. The host call takes the first body-carried weapon of the class (which may
                        // be another weapon of the class), loops like core's clearKind and answers OK only when the
                        // old hash is read back gone. The primary is planned first (planPrimaryGive, gives nothing):
                        //  - planned hash == old hash: nothing is removed (the give re-budgets that same gun);
                        //  - no primary usable: nothing is removed, the give runs as before (no new gun to protect);
                        //  - different primary planned: ped_remove_weapon_wait(old hash) runs first.
                        // Any non-OK answer (UNSUPPORTED on an older host, BAD_ARG for a not-limited/unknown class,
                        // NOT_FOUND, ERROR not confirmed - including a wait cut short by the ped dying or the war
                        // stopping) is not a reason to refuse the upgrade: the give runs exactly as on the installed
                        // build and the old gun is at worst left in the inventory untracked (logged).
                        PrimaryPlan plan;
                        const bool planReady = hasRemoveWeaponWait() && planPrimaryGive(it.type, upTier, true, plan);
                        const bool removeOld = planReady && plan.hash != it.gunHash;
                        bool oldRemoved = false;  // the host confirmed the old hash gone by read-back
                        if (removeOld) {
                            oldRemoved = removeWeaponWaitFor(it.h, it.gunHash) == KEROSENE_OK;
                            // The removal waits on the game (seconds at worst). Check again before any give: gives to
                            // a dead ped or after the war stopped would fail and count towards the session weapon
                            // blacklist. The rounds are read again too, so a failed give cannot refund shots.
                            // 0.5.13 review F2/follow-up 5: one ped_info read; KEROSENE_BAD_HANDLE means the ped is
                            // gone and a successful read with alive != 1 means dead: both drop at once. Any other
                            // failure is not a death verdict, so with the war still current the upgrade carries on
                            // (the give below, or its old-gun re-give / dry handling, then leaves him armed).
                            bool goneOrDead = false;
                            if (g_live && itemEpoch == g_warEpoch.load() && !g_cancelSpawn && g_warActive) {
                                KeroPedInfoV1 nowInfo{};
                                nowInfo.size = sizeof nowInfo;
                                const int32_t infoRc = hostPedInfo(it.h, &nowInfo);
                                if (infoRc == KEROSENE_BAD_HANDLE || (infoRc == KEROSENE_OK && nowInfo.alive != 1))
                                    goneOrDead = true;
                            }
                            if (!g_live || itemEpoch != g_warEpoch.load() || g_cancelSpawn || !g_warActive || goneOrDead) {
                                dropUpgrade();
                                continue;
                            }
                            int32_t left = 0;
                            if (g_api->ped_ammo_get(g_api->context, it.h, it.gunHash, &left) == KEROSENE_OK)
                                oldRounds = std::min(oldRounds, left);
                            // 0.5.13 review B1: 0 rounds left after the wait (old gun removed, or removal not
                            // confirmed) is dry. Never drop him without a usable gun and never leave a 0-round
                            // STRIP entry: untrack first (this also neutralises a strip job already queued for the
                            // old gun: the job only runs while the entry is still a spent one for that hash), track
                            // the old hash at 0 with FINITE only so When Empty owns him, then give the old gun back
                            // equipped as that dry tracked gun. If the re-give fails, untrack it again (never track a
                            // gun he lacks) and use the existing melee bat fallback.
                            if (oldRounds <= 0) {
                                restoreGameAmmo(it.h);
                                const int32_t dryRc = applyFiniteAmmo(it.h, 0, it.gunHash);
                                const int32_t eqRc = reequipTrackedGun(it.h, it.gunHash);
                                if (dryRc == KEROSENE_OK && eqRc == KEROSENE_OK) {
                                    // The equip may land late: a weapon-0 read that is not OK yet changes nothing
                                    // (do not untrack). Once the old gun is in hand, ped_ammo_get(0) reads the
                                    // tracked dry gun and When Empty takes over.
                                    int32_t dryInHand = 0;
                                    const bool inHandNow =
                                        hasAmmoGet() &&
                                        g_api->ped_ammo_get(g_api->context, it.h, 0u, &dryInHand) == KEROSENE_OK;
                                    logf(KEROSENE_LOG_INFO,
                                         "escalation upgrade: type %d old gun %08X dry (0 round(s) left) after %s; "
                                         "old gun re-given, tracked at 0 (FINITE only), When Empty owns him%s",
                                         it.type, unsigned(it.gunHash),
                                         oldRemoved ? "the confirmed removal" : "an unconfirmed removal",
                                         inHandNow ? " (confirmed in hand)" : " (equip not yet readable)");
                                    postAmmoResult(it.h, ARM_ARM, KEROSENE_OK, WPN_ARMED, it.gunHash, 1, itemEpoch,
                                                   false, 0, false, it.seq);
                                } else {
                                    restoreGameAmmo(it.h);  // never track a gun he lacks
                                    uint32_t dryHash = 0;
                                    const int wDry =
                                        noWeaponFallback(it.h, it.type, "upgrade dry", false, true, &dryHash, -1, false);
                                    logf(KEROSENE_LOG_WARNING,
                                         "escalation upgrade: type %d old gun %08X dry after %s; dry track rc %d, "
                                         "old-gun re-give rc %d; melee bat fallback: %s",
                                         it.type, unsigned(it.gunHash),
                                         oldRemoved ? "the confirmed removal" : "an unconfirmed removal", int(dryRc),
                                         int(eqRc),
                                         wDry == WPN_MELEE     ? "bat given"
                                         : wDry == WPN_UNARMED ? "bat give failed"
                                                               : "nothing given (no ped_give_weapon)");
                                    postAmmoResult(it.h, ARM_ARM, wDry == WPN_MELEE ? KEROSENE_OK : KEROSENE_ERROR,
                                                   wDry, 0, 3, itemEpoch, false, 0, false, it.seq);
                                }
                                continue;
                            }
                        }
                        const PrimaryPlan* planArg = planReady ? &plan : nullptr;
                        bool upGave = false;
                        uint32_t newHash = 0;
                        const int32_t upRc = giveWeaponsFor(it.h, it.type, upTier, &upGave, &newHash, -1, true, planArg);
                        const bool sameGun = newHash != 0 && newHash == it.gunHash;
                        // 0.5.13 lane 1 fix: "landed" and "in hand" are separate.
                        // Landed = primary give OK (not sidearm-only), budget set OK (upRc) and the tracker really
                        // reads newHash. In hand = weapon 0 reads OK; the immediate read is NOT reliable evidence
                        // of failure (archived logs), so a slow equip never reverts a landed upgrade. Counted as
                        // upgraded exactly once here, on landed.
                        const bool gavePrimary =
                            upRc == KEROSENE_OK && upGave && newHash != 0 && newHash != upSideHash;
                        int32_t trackedNow = -1;
                        const bool landed =
                            gavePrimary &&
                            g_api->ped_ammo_get(g_api->context, it.h, newHash, &trackedNow) == KEROSENE_OK;
                        if (landed) {
                            int32_t inHand = 0;
                            const bool inHandNow =
                                g_api->ped_ammo_get(g_api->context, it.h, 0u, &inHand) == KEROSENE_OK;
                            // WPN_ARMED only when the read confirms the gun in hand; WPN_RECHECK = landed, not yet
                            // read in hand (flags untouched, f.gunHash still follows newHash via gunHashGiven).
                            postAmmoResult(it.h, ARM_ARM, KEROSENE_OK, inHandNow ? WPN_ARMED : WPN_RECHECK, newHash, 2,
                                           itemEpoch, true, 0, false, it.seq);
                            logf(KEROSENE_LOG_INFO,
                                 "escalation upgrade: type %d new gun %08X at %s landed, %d round(s) tracked by hash%s%s",
                                 it.type, unsigned(newHash), fallbackGiveName(upTier), int(trackedNow),
                                 sameGun ? (oldRemoved ? " (same gun removed, given again and re-budgeted)"
                                                       : " (same gun re-budgeted; no second gun added)")
                                         : oldRemoved ? " (old gun removed before the give, confirmed gone by read-back)"
                                                      : removeOld ? " (old gun removal not confirmed; it may stay in the "
                                                                    "inventory untracked)"
                                                                  : " (old gun stays in inventory untracked)",
                                 inHandNow ? "; confirmed in hand" : "; not yet in hand, delayed check queued");
                            if (!inHandNow) {
                                // Bounded delayed check (~1 s, one item): re-equips newHash at most once via an
                                // ammo-0 give; never sets ammo, never gives a loadout, never loops.
                                ArmItem chk;
                                chk.h = it.h;
                                chk.type = it.type;
                                chk.kind = ARM_EQUIP_CHECK;
                                chk.gunHash = newHash;
                                chk.notBefore = steadyNowSeconds() + 1.0;
                                chk.epoch = itemEpoch;
                                pushArmItem(chk);
                            }
                        } else {
                            // Give failed, or the tracking really failed (set not OK / new hash not readable).
                            // Never track a hash the ped is not confirmed to have: the old gun is given (and
                            // equipped) back FIRST through ped_give_weapon, which answers OK only after the host
                            // has read it on the ped; only then is its old remaining count set on it (never a
                            // fresh budget, never untracked). This covers a confirmed removal, an unconfirmed one
                            // that in fact took the old gun, and one that took another gun of the class.
                            int32_t rrc = KEROSENE_OK;
                            bool backInHand = false;
                            uint32_t hashOut = it.gunHash;
                            bool hashOutGiven = false;
                            const int32_t regiveRc = reequipTrackedGun(it.h, it.gunHash);
                            if (regiveRc == KEROSENE_OK) {
                                rrc = applyFiniteAmmo(it.h, oldRounds, it.gunHash);
                                if (rrc == KEROSENE_OK) {
                                    int32_t h0 = 0;
                                    backInHand =
                                        g_api->ped_ammo_get(g_api->context, it.h, 0u, &h0) == KEROSENE_OK;
                                } else {
                                    // Old-hash tracking refused: cap whatever is in hand at the old count instead.
                                    rrc = applyFiniteAmmo(it.h, oldRounds, 0u);
                                    if (rrc == KEROSENE_OK) {
                                        int32_t h0 = 0;
                                        backInHand =
                                            g_api->ped_ammo_get(g_api->context, it.h, 0u, &h0) == KEROSENE_OK;
                                        if (newHash) {
                                            hashOut = newHash;
                                            hashOutGiven = true;
                                        }
                                    }
                                }
                                logf(KEROSENE_LOG_WARNING,
                                     "escalation upgrade: type %d kept old gun %08X at %d round(s)%s after %s%s rc %d",
                                     it.type, unsigned(it.gunHash), int(oldRounds),
                                     backInHand ? " (back in hand)" : "",
                                     gavePrimary ? "tracking failed" : "the new tier give failed",
                                     rrc == KEROSENE_OK
                                         ? ""
                                         : " (old tracking refused; in-hand gun capped at the old count)",
                                     int(rrc));
                                postAmmoResult(it.h, ARM_ARM, rrc, backInHand ? WPN_ARMED : WPN_UNKNOWN, hashOut,
                                               rrc == KEROSENE_OK ? 1 : 0, itemEpoch, hashOutGiven, 0, false,
                                               it.seq);
                            } else {
                                // The old gun could not be put back either: nothing is tracked for it. The existing
                                // carry-over no-weapon repair gives the current tier loadout capped at exactly
                                // oldRounds and never a launcher (the same call resolveUnconfirmed uses), with the
                                // bat as the last resort. If even that leaves nothing in hand the result is
                                // WPN_UNARMED, so ammoEmptyPass queues the budgeted repair.
                                uint32_t repairHash = 0;
                                const int wRepair = noWeaponFallback(it.h, it.type, "upgrade", true, true,
                                                                      &repairHash, oldRounds, false);
                                int32_t repTracked = -1;
                                const bool repairArmed = wRepair == WPN_ARMED && repairHash != 0;
                                const bool repairTracked =
                                    repairArmed && hasAmmoGet() &&
                                    g_api->ped_ammo_get(g_api->context, it.h, repairHash, &repTracked) ==
                                        KEROSENE_OK;
                                logf(KEROSENE_LOG_WARNING,
                                     "escalation upgrade: type %d old gun %08X not re-given (rc %d) after the new "
                                     "tier give failed (%s); carry-over repair capped at %d round(s), no launcher: %s",
                                     it.type, unsigned(it.gunHash), int(regiveRc),
                                     oldRemoved ? "old gun confirmed removed"
                                                : removeOld ? "old gun removal not confirmed"
                                                            : "no removal attempted",
                                     int(oldRounds),
                                     repairTracked ? "new loadout landed and tracked"
                                        : wRepair == WPN_ARMED ? "gun given but its tracking did not read back"
                                        : wRepair == WPN_MELEE ? "melee fallback only"
                                                               : "nothing in hand; budgeted no-weapon repair queued");
                                postAmmoResult(it.h, ARM_ARM, KEROSENE_ERROR, wRepair,
                                               repairArmed ? repairHash : 0u, repairTracked ? 2 : 0, itemEpoch,
                                               repairArmed, 0, false, it.seq);
                            }
                        }
                        continue;
                    }
                    int32_t rc = KEROSENE_OK;
                    int w = WPN_UNKNOWN;
                    bool gaveRan = false;
                    bool giveLanded = false;  // lane 1: the upgrade item's new-gun give really landed
                    const int upSideSlotN = pickWeaponIndex(kTierWeapons[0], 2);
                    const uint32_t upSideHashN = upSideSlotN >= 0 ? kTierWeapons[0][upSideSlotN] : 0u;
                    if ((g_escalation || it.aircrew) && hasGiveWeapon()) {
                        bool gave = false;
                        // 0.5.13 (A): the tier current at processing time (g_escTier), not a tier captured when the
                        // item was queued, so coalesced tier rises give the latest tier.
                        // 0.5.13 air combat: seated aircrew are capped at T2 (no launcher, MG or marksman).
                        const int giveTier = armItemTier(it, ctx->tier);
                        rc = giveWeaponsFor(it.h, it.type, giveTier, &gave, &gh);
                        gaveRan = true;
                        if (gave) {
                            w = WPN_ARMED;  // a gun landed
                            giveLanded = gh != 0 && gh != upSideHashN;
                        } else {
                            const int st = workerWeaponState(it.h, warAmmoOn() ? rc : KEROSENE_UNSUPPORTED, it.gunHash);
                            if (st == WW_ARMED) w = WPN_ARMED;
                            else if (st == WW_UNKNOWN) w = WPN_UNKNOWN;
                            else if (st == WW_UNCONFIRMED) {
                                // 0.5.13 review H1: defer to the recheck, which re-equips or carries rounds over.
                                w = deferWeaponRecheck(it.h, it.type, true, it.gunHash, itemEpoch, upgrade) ? WPN_RECHECK
                                    : resolveUnconfirmed(it.h, it.type, "arm", it.gunHash, true, &gh);
                            } else if (deferWeaponRecheck(it.h, it.type, true, it.gunHash, itemEpoch, upgrade)) {
                                w = WPN_RECHECK;
                            } else w = noWeaponFallback(it.h, it.type, "arm", false, true, &gh);
                        }
                    } else if (!g_escalation && warAmmoOn() && hasGiveWeapon()) {
                        // 0.5.13 H1: escalation off + Finite Ammo + ped_give_weapon: Heavy-equivalent give loadout,
                        // capped on the primary; never the T0 fallback while the heavy give is the first try.
                        gaveRan = true;
                        w = armHeavyGive(it.h, it.type, "heavy give", &gh);
                        giveLanded = w == WPN_ARMED && gh != 0;
                    } else {
                        if (warAmmoOn()) rc = applyFiniteAmmo(it.h, ammoBudget());  // escalation-off fallback: cap weapon 0
                        w = ensureWorkerWeapon(it.h, it.type, warAmmoOn() ? rc : KEROSENE_UNSUPPORTED, "arm", true, true, &gh,
                                               it.gunHash, itemEpoch, upgrade);
                    }
                    // 0.5.13 lane 1: only a final verdict counts; an upgrade is counted as upgraded (2) only when
                    // the new gun give really landed, an armed fighter otherwise kept (1), anything else dropped (3).
                    int outcome = 0;
                    if (upgrade) {
                        if (w == WPN_RECHECK) outcome = 0;
                        else if (w == WPN_ARMED) outcome = giveLanded ? 2 : 1;
                        else outcome = 3;
                    }
                    postAmmoResult(it.h, ARM_ARM, rc, w, gh, outcome, itemEpoch, gaveRan && w != WPN_UNKNOWN, 0, false,
                                   it.seq);
                }
            }
    // 0.5.13 review low: only the job that owns the busy flag clears it (a stale-war job never clears a new job).
    if (g_armBusyEpoch.load() == ctx->epoch) g_armBusy = false;
    delete ctx;
}

// One worker job per tick, at most six peds each. Runs whenever ped_give_weapon is present (0.5.12: the arm
// result verification and melee fallback need the worker) or Finite Ammo does (escalation-off cap items).
// 0.5.13 (D): tier-rise upgrade re-arms are paced (small batches with a short gap between them) as a precaution
// after a large tier jump or several rises close together; this is not a fix for any specific crash. Upgrade
// items (keepRounds) always queue behind new spawns, resupply and empty-hand repairs and never hold them back.
const int kUpgradeBatch = 3;
const double kUpgradeGapS = 0.5;
// 0.5.13 perf: items per "Ped War: re-arm" worker job (was 6). A job's gives all land on the core in the same
// frame(s) ("give item ... frame 0/1 status ..." lines share a tick with the UI tick that follows), so a smaller
// batch caps how many give-item frames one tick can carry. Order, results and how a fighter ends up armed are
// unchanged; the remaining items stay queued for the next job.
constexpr int kArmBatchMax = 3;
double g_upgradeNextAt = 0.0;  // steady_clock seconds before which no upgrade batch is started
void pumpArmQueue() {
    if (!(hasGiveWeapon() || warAmmoOn()) || g_armBusy.load() || !g_api) return;
    ArmJobCtx* ctx = new ArmJobCtx;
    int upgrades = 0;
    bool usedUpgrade = false;
    ctx->epoch = g_warEpoch.load();  // 0.5.13 re-review low: the war the items are collected for
    {
        // 0.5.12 review: a deferred re-verify (ARM_RECHECK) waits in the queue until its ~1 s delay has passed;
        // items behind it that are ready go first so the deferral cannot stall the queue.
        const double now = steadyNowSeconds();
        std::lock_guard<std::mutex> lock(g_armMutex);
        // Pass 1: everything that is not a tier-rise upgrade item.
        for (std::size_t i = 0; i < g_armPending.size() && int(ctx->items.size()) < kArmBatchMax;) {
            const ArmItem& it = g_armPending[i];
            // 0.5.13 seat guns: a late ARM_SEAT_TRY (the seat's walk deadline is past or too close to finish
            // the settle and the one re-equip read) is dropped here, before it takes a batch slot: the seat
            // has fallen back (or falls back at the deadline) to the normal seat gun.
            if (it.kind == ARM_SEAT_TRY && it.expiresAt > 0.0 &&
                now + kSeatGunSettleS + kSeatGunReequipReadS > it.expiresAt) {
                g_armPending.erase(g_armPending.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            if (it.notBefore > now || (it.keepRounds && it.kind == ARM_ARM) || it.kind == ARM_RESTORE) {
                ++i;
                continue;
            }
            ArmItem copy = it;
            if (!copy.epoch) copy.epoch = ctx->epoch;  // UI-queued items carry no epoch: stamp the current war
            ctx->items.push_back(copy);
            g_armPending.erase(g_armPending.begin() + static_cast<std::ptrdiff_t>(i));
        }
        // Pass 2: restore and upgrade items, only in the room left and only in small paced batches. 0.5.13 review
        // F4/follow-up: ARM_RESTORE items go first (a launcher role ended: he needs his normal gun back), then the
        // upgrade items; at most one old-gun-removal-capable upgrade item per job (on a host with
        // ped_remove_weapon_wait it can spend up to 270 frames waiting on the single serial worker). After taking
        // one, the pass stops: any later upgrade / restore item stays queued in its order for the next job, so
        // ordinary spawning and arming jobs get a turn between removals and nothing is dropped or reordered.
        if (int(ctx->items.size()) < kArmBatchMax && now >= g_upgradeNextAt) {
            const bool canRemoveOld = hasRemoveWeaponWait();
            bool stopPass2 = false;
            for (int sub = 0; sub < 2 && !stopPass2; ++sub) {  // 0: ARM_RESTORE, 1: upgrade ARM_ARM
                for (std::size_t i = 0; i < g_armPending.size() && int(ctx->items.size()) < kArmBatchMax &&
                                            upgrades < kUpgradeBatch;) {
                    const ArmItem& it = g_armPending[i];
                    const bool wantRestore = it.kind == ARM_RESTORE;
                    const bool wantUpgrade = it.keepRounds && it.kind == ARM_ARM;
                    if (it.notBefore > now || (sub == 0 ? !wantRestore : !wantUpgrade)) {
                        ++i;
                        continue;
                    }
                    const bool removalCapable = canRemoveOld && wantUpgrade && it.gunHash != 0;
                    ArmItem copy = it;
                    if (!copy.epoch) copy.epoch = ctx->epoch;
                    ctx->items.push_back(copy);
                    g_armPending.erase(g_armPending.begin() + static_cast<std::ptrdiff_t>(i));
                    ++upgrades;
                    usedUpgrade = true;
                    if (removalCapable) {
                        stopPass2 = true;  // one removal-capable upgrade per job; the rest wait for the next job
                        break;
                    }
                }
            }
        }
    }
    if (ctx->items.empty()) {
        delete ctx;
        return;
    }
    ctx->tier = std::max(0, g_escTier.load());
    ctx->epoch = g_warEpoch.load();
    if (g_api->post_job(g_api->context, "Ped War: re-arm", armJob, ctx) != KEROSENE_OK) {
        // 0.5.5 review (H1): post_job failed (queue full). Put the popped items back at the front of the queue in
        // their original order instead of dropping them; the next tick's pump tries again.
        std::lock_guard<std::mutex> lock(g_armMutex);
        g_armPending.insert(g_armPending.begin(), ctx->items.begin(), ctx->items.end());
        delete ctx;
        return;
    }
    // 0.5.13 lane 1: upgrade items now in flight count as unresolved for their fighter until the result is drained.
    {
        std::lock_guard<std::mutex> lock(g_armMutex);
        for (const ArmItem& it : ctx->items)
            if (it.keepRounds && it.kind == ARM_ARM) noteUpgradeActiveLocked(it.h, it.seq);
    }
    if (usedUpgrade) g_upgradeNextAt = steadyNowSeconds() + kUpgradeGapS;
    g_armBusyEpoch.store(ctx->epoch);
    g_armBusy = true;
}

void saveItem(KeroItem item) {
    if (item && g_api && KEROSENE_API_HAS(g_api, item_set_saved))
        g_api->item_set_saved(g_api->context, item, 1);
}

// ---- 0.5.13 menu layout: moved rows keep their old saved keys ---------------------------------------------
// Kerosene builds a saved key from "<page title>/<label>" inside item_set_saved and keeps it on the item
// (host addons.cpp api_item_set_saved); item_set_label afterwards does not change it. An item that is only
// hidden (item_set_visible 0) or sits on a hidden page still saves on change (noteChange checks only
// it.saved) and still gets its saved value back (the host's restore pass checks only that the item was not
// removed). So a row that moved to another page gets a hidden twin on its old page with the old label:
//   owner = hidden twin on the old page: owns the old key, its callback is onSyncedOwner
//   shown = visible row on the new page: its callback is onSyncedShown, it is not saved itself
// A restored old value reaches the owner's callback, which applies it and copies it to the shown row. A
// change in the menu reaches the shown row's callback, which applies it and writes it into the owner with
// item_set_toggle/int/list (that call stores the owner's old key and does not call the owner's callback).
// One key holds each setting, so an old value can never overwrite a newer one, and the first start after
// the update reads the old key exactly as before. Without item_set_visible (ABI 1.1) the shown row is
// saved normally under the new key.
struct SyncedRow {
    KeroItem owner = 0;   // hidden twin on the old page (owns the old saved key)
    KeroItem shown = 0;   // visible row on the new page
    int kind = 0;         // 0 toggle, 1 int, 2 list
    KeroToggleFn fn = nullptr;  // the row's real callback (same signature for toggle, int and list)
    void* user = nullptr;
};
constexpr int kSyncedMax = 32;
SyncedRow g_synced[kSyncedMax];
int g_syncedCount = 0;

bool canKeepOldKeys() {
    return g_api && KEROSENE_API_HAS(g_api, item_set_visible) && KEROSENE_API_HAS(g_api, item_set_toggle) &&
           KEROSENE_API_HAS(g_api, item_set_int) && KEROSENE_API_HAS(g_api, item_set_list);
}
void syncedWrite(KeroItem item, int kind, int32_t value) {
    if (!item || !g_api) return;
    if (kind == 0) g_api->item_set_toggle(g_api->context, item, value);
    else if (kind == 1) g_api->item_set_int(g_api->context, item, value);
    else g_api->item_set_list(g_api->context, item, value);
}
void KEROSENE_CALL onSyncedOwner(void* user, int32_t value) {
    SyncedRow* r = static_cast<SyncedRow*>(user);
    if (r->fn) r->fn(r->user, value);
    syncedWrite(r->shown, r->kind, value);
}
void KEROSENE_CALL onSyncedShown(void* user, int32_t value) {
    SyncedRow* r = static_cast<SyncedRow*>(user);
    if (r->fn) r->fn(r->user, value);
    syncedWrite(r->owner, r->kind, value);
}
SyncedRow* newSynced(int kind, KeroToggleFn fn, void* user) {
    if (g_syncedCount >= kSyncedMax) return nullptr;
    SyncedRow* r = &g_synced[g_syncedCount++];
    *r = SyncedRow{};
    r->kind = kind;
    r->fn = fn;
    r->user = user;
    return r;
}
KeroItem syncedToggle(void* ctx, KeroMenu oldPage, KeroMenu newPage, const char* label, const char* desc,
                      int32_t initial, KeroToggleFn fn, void* user) {
    if (!newPage) return 0;
    if (oldPage && canKeepOldKeys()) {
        if (SyncedRow* r = newSynced(0, fn, user)) {
            r->owner = g_api->add_toggle(ctx, oldPage, label, desc, initial, onSyncedOwner, r);
            saveItem(r->owner);
            if (r->owner) g_api->item_set_visible(ctx, r->owner, 0);
            r->shown = g_api->add_toggle(ctx, newPage, label, desc, initial, onSyncedShown, r);
            return r->shown;
        }
    }
    KeroItem item = g_api->add_toggle(ctx, newPage, label, desc, initial, fn, user);
    saveItem(item);
    return item;
}
KeroItem syncedInt(void* ctx, KeroMenu oldPage, KeroMenu newPage, const char* label, const char* desc,
                   int32_t initial, int32_t mn, int32_t mx, int32_t step, const char* fmt, KeroIntFn fn,
                   void* user) {
    if (!newPage) return 0;
    if (oldPage && canKeepOldKeys()) {
        if (SyncedRow* r = newSynced(1, fn, user)) {
            r->owner = g_api->add_int(ctx, oldPage, label, desc, initial, mn, mx, step, fmt, onSyncedOwner, r);
            saveItem(r->owner);
            if (r->owner) g_api->item_set_visible(ctx, r->owner, 0);
            r->shown = g_api->add_int(ctx, newPage, label, desc, initial, mn, mx, step, fmt, onSyncedShown, r);
            return r->shown;
        }
    }
    KeroItem item = g_api->add_int(ctx, newPage, label, desc, initial, mn, mx, step, fmt, fn, user);
    saveItem(item);
    return item;
}
KeroItem syncedList(void* ctx, KeroMenu oldPage, KeroMenu newPage, const char* label, const char* desc,
                    const char* const* options, int32_t optionCount, int32_t initial, KeroIntFn fn, void* user) {
    if (!newPage) return 0;
    if (oldPage && canKeepOldKeys()) {
        if (SyncedRow* r = newSynced(2, fn, user)) {
            r->owner = g_api->add_list(ctx, oldPage, label, desc, options, optionCount, initial, onSyncedOwner, r);
            saveItem(r->owner);
            if (r->owner) g_api->item_set_visible(ctx, r->owner, 0);
            r->shown = g_api->add_list(ctx, newPage, label, desc, options, optionCount, initial, onSyncedShown, r);
            return r->shown;
        }
    }
    KeroItem item = g_api->add_list(ctx, newPage, label, desc, options, optionCount, initial, fn, user);
    saveItem(item);
    return item;
}
void addHeader(void* ctx, KeroMenu menu, const char* label) {
    if (menu && g_api && KEROSENE_API_HAS(g_api, add_header)) g_api->add_header(ctx, menu, label);
}
void note(const char* text) {
    if (g_api && g_live) g_api->notify(g_api->context, text);
}
// Every diagnostic line from this addon is tagged "pedwar:" so it can be grepped in ViceHook.log.
void logLine(int level, const char* text) {
    if (!g_api) return;
    char buf[704];  // 0.5.13 ABI 1.15: the hostile/summary lines grew; 448 truncated them
    std::snprintf(buf, sizeof buf, "pedwar: %s", text);
    g_api->log(g_api->context, level, buf);
}
void logf(int level, const char* fmt, ...) {
    if (!g_api) return;
    char body[640];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(body, sizeof body, fmt, ap);
    va_end(ap);
    logLine(level, body);
}

// 0.5.13 spawn balance: corner notes raised from the worker fiber (notify is a UI-fiber call). A job queues the
// text with its war epoch; tickWar drains the queue on the UI fiber and calls note() only for notes of the current
// war, so a stale job (war stopped or restarted) can never raise a note, even one queued after startWar cleared the
// list. Capped, and cleared at war start.
std::mutex g_noticeMutex;
std::vector<std::pair<unsigned, std::string>> g_pendingNotices;
void queueNotice(unsigned epoch, const char* text) {
    if (!text || !*text) return;
    std::lock_guard<std::mutex> lock(g_noticeMutex);
    if (g_pendingNotices.size() < 8) g_pendingNotices.emplace_back(epoch, text);
}
void flushPendingNotices() {
    std::vector<std::pair<unsigned, std::string>> out;
    {
        std::lock_guard<std::mutex> lock(g_noticeMutex);
        out.swap(g_pendingNotices);
    }
    const unsigned epoch = g_warEpoch.load();
    if (!g_warActive) return;
    for (const auto& p : out)
        if (p.first == epoch) note(p.second.c_str());
}

// Kerosene enforces a per-addon cap on owned world peds. World API 1.9 adds world_ped_limit(), which returns the
// host's active cap (host setting Addon Settings > Limits > Max World Peds, default 48, range 8..512); it is read
// on every call so host setting changes are never cached. Hosts without the getter, and a pre-init or out-of-range
// answer (0 = invalid ctx), fall back to the compiled legacy default KEROSENE_MAX_WORLD_PEDS (48). Callable from
// the UI or a worker fiber, whichever asks.
int worldPedLimit() {
    if (g_api && KEROSENE_API_HAS(g_api, world_ped_limit)) {
        const int limit = g_api->world_ped_limit(g_api->context);
        if (limit >= KEROSENE_WORLD_PEDS_MIN && limit <= KEROSENE_WORLD_PEDS_MAX) return limit;
    }
    return int(KEROSENE_MAX_WORLD_PEDS);
}
int ownedPedCount() {
    int n = 0;
    for (const Fighter& f : g_fighters)
        if (!f.despawned) ++n;  // includes the dead, which still hold a world slot until despawned
    std::lock_guard<std::mutex> lock(g_pendingMutex);
    n += int(g_pending.size());
    return n;
}
// 0.5.13 review M1: peds a foot-wave / relocate / deploy job still has to spawn are in flight from the moment the
// job is posted until each ped is committed to g_pending (or the job stops, fails, is cancelled, or belongs to an
// earlier war). They are reserved here so the shared room formula never hands their slots to a wanted cop (or any
// other spawn) while the job is between batches. One counter and one epoch: addWaveReserve() adds when a job is
// posted, releaseWaveReserve() removes exactly the number of peds the job just committed, ended or failed with
// (never more than was added, never twice); a new war / stop resets the counter and an old epoch cannot subtract.
std::mutex g_waveReserveMutex;
int g_waveReserveCount = 0;
unsigned g_waveReserveEpoch = 0;
void resetWaveReserve(unsigned epoch) {
    std::lock_guard<std::mutex> lock(g_waveReserveMutex);
    g_waveReserveEpoch = epoch;
    g_waveReserveCount = 0;
}
void addWaveReserve(unsigned epoch, int n) {
    if (n <= 0) return;
    std::lock_guard<std::mutex> lock(g_waveReserveMutex);
    if (g_waveReserveEpoch == epoch) g_waveReserveCount += n;
}
void releaseWaveReserve(unsigned epoch, int n) {
    if (n <= 0) return;
    std::lock_guard<std::mutex> lock(g_waveReserveMutex);
    if (g_waveReserveEpoch == epoch) g_waveReserveCount = std::max(0, g_waveReserveCount - n);
}
int waveReservePending() {
    std::lock_guard<std::mutex> lock(g_waveReserveMutex);
    return g_waveReserveCount;
}
// 0.5.13 review M1: one shared room formula for every spawn / adoption check: cap minus every owned ped (fighters,
// pending spawns), cleanup in flight, pending car/air/transport/moving crews, in-flight foot-wave/relocate peds
// (waveReservePending) and the combined truce + wanted-cop slot reserve.
int spawnRoom(int cap) {
    // 0.5.13 review 10: shared formula also subtracts peds asked of in-flight ally spawn jobs.
    return cap - ownedPedCount() - g_cleanupPending.load() - carCrewPending() - airCrewPending() -
        transportCrewPending() - movingCrewPending() - waveReservePending() - truceReserveSlots(cap) -
        g_allyInFlight.load();
}
const char* intensityName() {
    return g_intensity == 0 ? "Skirmish" : (g_intensity == 1 ? "Brawl" : "Warzone");
}
const char* formationName() {
    return g_formation == 0 ? "Gangs" : (g_formation == 1 ? "Gangs vs Police" : "Random");
}
const char* styleName() { return g_combatStyle == 1 ? "Stand" : (g_combatStyle == 2 ? "Cover" : "Assault"); }
const char* roleName() { return g_role == 1 ? "Join faction A" : (g_role == 2 ? "Target" : "Watching"); }
const char* modeName() { return g_zoneMode == 1 ? "Follow player" : "Fixed at start"; }
const char* pursuitModeName() { return g_pursuitMode == 1 ? "individual" : "squad"; }
const char* endName() { return g_endCondition == 1 ? "Last standing" : (g_endCondition == 2 ? "Endless" : "Timer"); }

int factionAlive(int faction) {
    int n = 0;
    for (const Fighter& f : g_fighters)
        if (!f.allyAssist && f.faction == faction && f.alive) ++n;  // 0.5.13 review M1: allies are not war fighters
    return n;
}
int totalAlive() {
    int n = 0;
    for (const Fighter& f : g_fighters)
        if (!f.allyAssist && f.alive) ++n;
    return n;
}
// Alive inside a radius of the zone: the gate for waves and the follow-mode relocate pass.
int aliveWithin(float factor) {
    int n = 0;
    const float r = float(g_radius) * factor;
    for (const Fighter& f : g_fighters)
        // 0.5.13 C: adopted truce police / wanted cops hold world-ped slots (the total cap still counts them) but
        // are not the war factions' fighting strength: they no longer count against the Max alive wave gate.
        if (!f.allyAssist && !f.truceCop && !f.wantedCop && f.alive && !f.despawned &&
            dist3(f.pos, g_zoneCentre) <= r)
            ++n;
    return n;
}
float totalHp() {
    float hp = 0.f;
    for (const Fighter& f : g_fighters)
        if (!f.allyAssist && f.alive) hp += f.hp;
    return hp;
}
int aliveGroups() {
    int n = 0;
    for (int i = 0; i < g_planCount; ++i)
        if (factionAlive(i) > 0) ++n;
    if (g_animalCount > 0 && factionAlive(kAnimalFaction) > 0) ++n;
    return n;
}
bool sameCamp(int a, int b) { return g_formation == 1 && a < kMaxFactions && b < kMaxFactions && g_plans[a].camp == g_plans[b].camp; }
// Fighter-aware enemy test (0.5.6 police truce). holdout is only set on partner fighters during an active truce.
bool areEnemiesEx(int a, bool holdA, int b, bool holdB) {
    if (a == b) return false;  // same faction: a gang's main body and holdout never fight each other
    if (a == kAnimalFaction || b == kAnimalFaction) return true;   // animals stay hostile to everyone
    if (g_truceActive && g_warPoliceTruce && (a == kPoliceFaction || b == kPoliceFaction)) {
        // 0.5.10: during a truce the truce police and a law war faction are the same police force: they do not
        // fight each other, only partner sides (animals were handled above).
        const int other = (a == kPoliceFaction) ? b : a;
        return isPartnerFaction(other);
    }
    if (a == kPoliceFaction || b == kPoliceFaction) return true;   // the police side fights every gang side
    if (g_truceActive && g_warPoliceTruce) {
        // Truce: partner (non-law war faction) mains are neutral toward partner mains and holdouts; holdouts of two
        // different partners fight only where the partners would normally be enemies (not same-camp allies, e.g.
        // the allied gangs of Gangs vs Police); law war factions fight every partner and each other. Animals and
        // the police sides were handled above; a != b here.
        if (!isPartnerFaction(a) || !isPartnerFaction(b)) return true;
        return holdA && holdB && !sameCamp(a, b);
    }
    return !sameCamp(a, b);
}
bool areEnemies(int a, int b) { return areEnemiesEx(a, false, b, false); }

// ---- factions -----------------------------------------------------------------------------------
// Female-only / Male-only per-faction model selection (unreleased lane: pw-female). Sex is read off the model
// name: female models carry "_f_" (a_f_*, g_f_*, s_f_*); everything else in the mixed sets is male. Italian
// Mafia has no g_f_m_italian_mafia_* in the catalogue, so a female-only Italian faction draws from the generic
// female gang set instead. After filtering, a plan whose pool is empty warns once per faction per session and
// falls back to the mixed set (spawn_one's retry loop still guards a pool that fails at runtime).
bool isFemaleModelName(const char* name) {
    return name && std::strstr(name, "_f_") != nullptr;
}

const char* genderName(int gender) {
    switch (gender) {
        case 1: return "female only";
        case 2: return "male only";
        default: return "mixed";
    }
}

// The scratch pool fillPlan/buildLocalPool write the filtered models into (per faction slot). Rebuilt every
// buildPlans(), so the fallback in buildLocalPool keeps referring to the plan it actually filled.
constexpr int kGenderPoolMax = 12;
const char* g_genderPool[kMaxFactions][kGenderPoolMax];

// Copy `src`[0..count) into dst[0..cap), keeping only the requested sex (gender 0 keeps all). A gang sheet
// passed with gender 1 but no female entry falls back to the generic female gang set. Returns the count kept.
int filterModels(const char* const* src, int count, int gender, const char** dst, int cap) {
    int n = 0;
    for (int i = 0; i < count && n < cap; ++i) {
        const bool female = isFemaleModelName(src[i]);
        if (gender == 1 && !female) continue;
        if (gender == 2 && female) continue;
        dst[n++] = src[i];
    }
    if (gender == 1 && n == 0 && count > 0 && src[0] && src[0][0] == 'g') {
        // A gang set with no female member (Italian Mafia): borrow the generic female gang models.
        for (int i = 0; i < kGenericFemaleGangCount && n < cap; ++i) dst[n++] = kGenericFemaleGangs[i];
    }
    return n;
}

// Apply one faction slot's gender setting to its plan (animals ignore it). Falls back to the mixed set with a
// one-time warning when the filtered pool is empty.
void applyGenderToPlan(FactionPlan& p, int index) {
    p.gender = 0;
    if (index < 0 || index >= kMaxFactions) return;
    const int gender = g_factionGender[index];
    if (gender == 0 || p.type == FT_ANIMAL) return;
    const char* const* src = p.models;
    const int srcCount = p.modelCount;
    if (!src || srcCount <= 0) return;
    const int n = filterModels(src, srcCount, gender, g_genderPool[index], kGenderPoolMax);
    if (n <= 0) {
        if (!g_genderWarnLogged[index]) {
            g_genderWarnLogged[index] = true;
            logf(KEROSENE_LOG_WARNING, "faction %d: no usable %s model for %s; falling back to mixed", index,
                 genderName(gender), p.label);
        }
        return;
    }
    p.models = g_genderPool[index];
    p.modelCount = n;
    p.gender = gender;
}

void fillPlan(FactionPlan& p, int type, int index, int gangStart) {
    p.type = type;
    // Gangs vs Police is a two-camp war: one police faction (the last index) against every gang, so all gangs
    // are neutral to each other instead of the odd/even alternation splitting them into two camps.
    p.camp = (g_formation == 1) ? (type == FT_LAW ? 1 : 0) : index % 2;
    if (type == FT_ANIMAL) {
        p.label = "Animals";
        p.models = kAnimalModels;
        p.modelCount = int(sizeof(kAnimalModels) / sizeof(kAnimalModels[0]));
    } else if (type == FT_LAW) {
        p.label = "Police";
        p.models = kPoliceModels;
        p.modelCount = int(sizeof(kPoliceModels) / sizeof(kPoliceModels[0]));
    } else if (type == FT_LOCAL) {
        p.label = "Locals";
        p.models = kLocalModels;
        p.modelCount = int(sizeof(kLocalModels) / sizeof(kLocalModels[0]));
    } else {
        const ModelSet& set = kGangSets[(gangStart + index) % kGangSetCount];
        p.label = set.label;
        p.models = set.models;
        p.modelCount = set.count;
    }
}

void buildLocalPool(int index, int localIndex, int localTotal, int gangStart) {
    // Each local faction takes a distinct slice of the ambient models; if there are fewer models than factions,
    // append that faction's gang set so no two factions end up with the same pool.
    // A female-only / male-only faction draws from its sex-specific slice (pw-female lane).
    const int gender = g_factionGender[index];
    const char* const* source = kLocalModels;
    int sourceCount = kLocalModelCount;
    int poolCap = kLocalPoolMax;
    if (gender == 1) {
        source = kLocalFemaleModels;
        sourceCount = kLocalFemaleCount;
    } else if (gender == 2) {
        source = kLocalMaleModels;
        sourceCount = kLocalMaleCount;
    }
    const int subset = std::max(1, sourceCount / std::max(1, localTotal));
    int n = 0;
    for (int m = 0; m < subset && n < poolCap; ++m) {
        const int model = (localIndex * subset + m) % sourceCount;
        bool dup = false;
        for (int k = 0; k < n; ++k)
            if (g_localPool[index][k] == source[model]) dup = true;
        if (!dup) g_localPool[index][n++] = source[model];
    }
    if (sourceCount < localTotal) {
        const ModelSet& fallback = kGangSets[(gangStart + index) % kGangSetCount];
        // Filter the gang fallback by sex too, so a female-only locals faction never gains male g_m_* models.
        const int before = n;
        n += filterModels(fallback.models, fallback.count, gender, g_localPool[index] + before,
                          kLocalPoolMax - before);
        (void)before;
    }
    g_plans[index].models = g_localPool[index];
    g_plans[index].modelCount = n;
    // 0.5.12 review: record the per-war snapshot gender on the plan like applyGenderToPlan does, so the crew
    // model pick (crewModelKey) reads the snapshot instead of the live Faction gender setting (0 = mixed).
    g_plans[index].gender = (gender != 0 && n > 0) ? gender : 0;
}

void buildPlans() {
    g_planCount = clampInt(g_factionCount, 2, kMaxFactions);
    const int gangStart = g_rotation % kGangSetCount;
    ++g_rotation;
    int types[kMaxFactions];
    int localTotal = 0;
    for (int i = 0; i < g_planCount; ++i) {
        int type = FT_GANG;
        if (g_formation == 1) {
            // Exactly one law faction, and it is the last index; the rest are distinct gangs.
            type = (i == g_planCount - 1) ? FT_LAW : FT_GANG;
        } else if (g_formation == 2) {
            int pick = int(rnd() % 3u);
            if (i > 0 && pick == g_plans[i - 1].type) pick = (pick + 1) % 3;
            type = pick == 0 ? FT_GANG : (pick == 1 ? FT_LAW : FT_LOCAL);
        }
        if (g_useLocals && type == FT_GANG) type = FT_LOCAL;
        types[i] = type;
        if (type == FT_LOCAL) ++localTotal;
    }
    int localIndex = 0;
    for (int i = 0; i < g_planCount; ++i) {
        fillPlan(g_plans[i], types[i], i, gangStart);
        if (types[i] == FT_LOCAL) {
            buildLocalPool(i, localIndex, localTotal, gangStart);
            ++localIndex;
            // buildLocalPool already sliced by this faction's gender; nothing else to apply.
            continue;
        }
        // Slot i's gender setting filters gang/law pools down to the requested sex (animals ignore it).
        applyGenderToPlan(g_plans[i], i);
    }
    fillPlan(g_animalPlan, FT_ANIMAL, kAnimalFaction, gangStart);
}

int32_t combatPreset() {
    if (g_combatStyle == 1) return KEROSENE_COMBAT_STAND;
    if (g_combatStyle == 2) return KEROSENE_COMBAT_COVER_HOLD;
    return KEROSENE_COMBAT_CHASE;  // assault: WillAdvance, keeps the target, no flee
}

// Per-ped accuracy: Assault and Cover fire 60-75, Stand holds at 45-55. 0.5.13 gear accuracy: gang-type
// factions (FT_GANG) at escalation tier 4 get the boosted ranges (Assault/Cover 75-88, Stand 60-70) instead;
// law, locals, animals, the player's allies and every gang below tier 4 (or with Escalation off, g_escTier < 0)
// keep the base ranges. Every applied value is clamped to 0-100.
constexpr int kGangBoostTier = 4;
constexpr int kAccAssaultMin = 60, kAccAssaultMax = 75;
constexpr int kAccStandMin = 45, kAccStandMax = 55;
constexpr int kGangBoostAssaultMin = 75, kGangBoostAssaultMax = 88;
constexpr int kGangBoostStandMin = 60, kGangBoostStandMax = 70;
int accuracyRoll(int lo, int hi) { return clampInt(lo + int(rnd() % unsigned(hi - lo + 1)), 0, 100); }
int boostedGangAccuracyRoll() {
    if (g_combatStyle == 1) return accuracyRoll(kGangBoostStandMin, kGangBoostStandMax);
    return accuracyRoll(kGangBoostAssaultMin, kGangBoostAssaultMax);
}
// factionType is the FT_* of the ped's owning faction (carCrewType for the standalone police side and anything
// outside the plans); -1 means "not a war faction" (ally assist spawns). *boosted (optional) reports whether the
// roll was the tier-4 gang range, so a Fighter remembers it was already boosted.
bool gangAccuracyBoostFor(int factionType) { return factionType == FT_GANG && g_escTier.load() >= kGangBoostTier; }
int randomAccuracy(int factionType, bool* boosted = nullptr) {
    const bool boost = gangAccuracyBoostFor(factionType);
    if (boosted) *boosted = boost;
    if (boost) return boostedGangAccuracyRoll();
    if (g_combatStyle == 1) return accuracyRoll(kAccStandMin, kAccStandMax);
    return accuracyRoll(kAccAssaultMin, kAccAssaultMax);
}

// ---- sides --------------------------------------------------------------------------------------
// 0.5.6 police truce: owned sides are addressed by a flat index. 0..kSideCount-1 are the six base sides
// (g_sides); kHoldoutBase+i is the holdout side of gang slot i (g_holdoutSides).
uint32_t ownedSide(int idx) {
    if (idx < 0) return 0;
    if (idx < kSideCount) return g_sides[idx];
    if (idx < kOwnedSideCount) return g_holdoutSides[idx - kHoldoutBase];
    return 0;
}
bool isHoldoutSideIndex(int idx) { return idx >= kHoldoutBase && idx < kOwnedSideCount; }
int holdoutGangOf(int idx) { return idx - kHoldoutBase; }

// Base sides (0..kSideCount-1) are created once per addon session. A slot that already holds a side is never
// created again, so a partial failure followed by a retry cannot leak side slots against Kerosene's 16-side cap.
void makeSides() {
    if (g_sidesMade || !g_world) return;
    bool all = true;
    for (int i = 0; i < kSideCount; ++i) {
        if (g_sides[i]) continue;
        char name[32];
        std::snprintf(name, sizeof name, "pedwar_side_%d", i);
        g_sides[i] = g_api->side_create(g_api->context, name);
        if (!g_sides[i]) {
            all = false;
            logLine(KEROSENE_LOG_WARNING, "could not create a relationship side.");
        }
    }
    g_sidesMade = all;
}

// Police truce holdout sides (kHoldoutBase + i): created lazily, only when a war that qualifies for the truce
// starts, and only for the slots still missing (same no-leak rule as the base sides). Returns whether all four
// exist.
bool ensureHoldoutSides() {
    if (!g_world) return false;
    bool all = true;
    for (int i = 0; i < kMaxFactions; ++i) {
        if (!g_holdoutSides[i]) {
            char name[32];
            std::snprintf(name, sizeof name, "pedwar_holdout_%d", i);
            g_holdoutSides[i] = g_api->side_create(g_api->context, name);
            if (!g_holdoutSides[i]) logLine(KEROSENE_LOG_WARNING, "could not create a relationship side.");
        }
        if (!g_holdoutSides[i]) all = false;
    }
    return all;
}

// Relation level for one unordered pair of owned-side indices under the current state (normal or truce).
// Kerosene's side_relation maps to a one-way native SET_RELATIONSHIP_BETWEEN_GROUPS, so applyRelations sets both
// directions for every pair.
int relationLevelFor(int a, int b) {
    const bool aHold = isHoldoutSideIndex(a), bHold = isHoldoutSideIndex(b);
    const int aSlot = aHold ? holdoutGangOf(a) : a;
    const int bSlot = bHold ? holdoutGangOf(b) : b;
    if (a == kAnimalFaction || b == kAnimalFaction) return KEROSENE_REL_HATE;  // animals stay hostile to everyone
    if (g_truceActive && g_warPoliceTruce && (a == kPoliceFaction || b == kPoliceFaction)) {
        // 0.5.10: during a truce the truce police side and any law war-faction side are the same police force: they
        // are NEUTRAL to each other and HATE to every partner main and holdout side.
        const int other = (a == kPoliceFaction) ? b : a;
        const int otherSlot = isHoldoutSideIndex(other) ? holdoutGangOf(other) : other;
        return isPartnerFaction(otherSlot) ? KEROSENE_REL_HATE : KEROSENE_REL_NEUTRAL;
    }
    if (a == kPoliceFaction || b == kPoliceFaction) return KEROSENE_REL_HATE;  // the police side fights everyone
    if (g_truceActive && g_warPoliceTruce) {
        // Truce matrix, for every formation: partner (non-law war faction) main sides are NEUTRAL with each other and
        // with any partner holdout side; holdout sides of two different partners HATE each other only where the
        // partners would normally be enemies (not same-camp allies, e.g. the allied gangs of Gangs vs Police); law
        // war-faction sides fight all partners (they are NEUTRAL with the truce police, handled above) and each other;
        // animals stay HATE (handled above).
        if (!isPartnerFaction(aSlot) || !isPartnerFaction(bSlot)) return KEROSENE_REL_HATE;
        if (aHold && bHold)
            return (aSlot == bSlot || sameCamp(aSlot, bSlot)) ? KEROSENE_REL_NEUTRAL : KEROSENE_REL_HATE;
        return KEROSENE_REL_NEUTRAL;
    }
    // Normal matrix: HATE everywhere except same-camp faction pairs in formation 1 (Gangs vs Police). The holdout
    // sides are unused outside a truce, so they simply read HATE in this state.
    if (!aHold && !bHold && a < kMaxFactions && b < kMaxFactions && g_formation == 1) {
        const int ca = (a < g_planCount) ? g_plans[a].camp : 0;
        const int cb = (b < g_planCount) ? g_plans[b].camp : 0;
        if (ca == cb) return KEROSENE_REL_NEUTRAL;
    }
    return KEROSENE_REL_HATE;
}

// Recomputes the whole owned-side relation matrix for the current state (normal or truce). Called at startWar,
// truce start, truce end and war stop. Non-OK results are logged once per war.
void applyRelations() {
    if (!g_api || !g_world) return;
    int failures = 0;
    for (int i = 0; i < kOwnedSideCount; ++i) {
        const uint32_t si = ownedSide(i);
        if (!si) continue;
        for (int j = i + 1; j < kOwnedSideCount; ++j) {
            const uint32_t sj = ownedSide(j);
            if (!sj) continue;
            const int level = relationLevelFor(i, j);
            const int32_t rc1 = g_api->side_relation(g_api->context, si, sj, level);
            const int32_t rc2 = g_api->side_relation(g_api->context, sj, si, level);
            if (rc1 != KEROSENE_OK || rc2 != KEROSENE_OK) {
                ++failures;
                if (!g_truceRelFailLogged) {
                    g_truceRelFailLogged = true;
                    logf(KEROSENE_LOG_WARNING,
                         "side_relation(%d, %d, level %d) failed (%d, %d); further relation failures are not logged this war",
                         i, j, level, int(rc1), int(rc2));
                }
            }
        }
    }
    (void)failures;
}

// 0.5.13 wanted alliance: is this plan slot a partner (non-law) war faction allied to a wanted player?
bool wantedAllyFaction(int slot) {
    return g_wantedAllyActive && slot >= 0 && slot < g_planCount && isPartnerFaction(slot);
}

// Player relation level for one owned side index under the current role and wanted alliance. The wanted alliance
// overrides every role for partner (non-law) sides and their holdout sides; law, police and animals are unchanged.
int playerRelationLevelFor(int idx) {
    const int slot = isHoldoutSideIndex(idx) ? holdoutGangOf(idx) : idx;
    if (wantedAllyFaction(slot)) return KEROSENE_REL_COMPANION;
    if (g_role == 0) return KEROSENE_REL_RESPECT;
    // Watching: left alone
    if (g_role == 2) return KEROSENE_REL_HATE;
    // Target: everyone hunts the player
    return (slot == 0) ? KEROSENE_REL_RESPECT : KEROSENE_REL_HATE;
    // Join faction A
}

// Role -> relation between each owned side and the player's own group. Only available when the World API has
// player_side_relation; otherwise the target-selection logic is the substitute. A holdout side follows the
// player relation of its own gang slot. Called at war start, on role changes, truce start/end (via the periodic
// re-apply) and once a second while a war runs.
void applyPlayerRelations() {
    if (!hasPlayerRelation()) return;
    for (int i = 0; i < kOwnedSideCount; ++i) {
        const uint32_t side = ownedSide(i);
        if (i < kSideCount) g_playerRelationCode[i] = KEROSENE_NOT_ACTIVE;  // no side to apply
        if (!side) continue;
        const int32_t rc = writePlayerRelation(side, playerRelationLevelFor(i));
        if (i < kSideCount) g_playerRelationCode[i] = rc;
    }
    g_playerRelTimer = 0.0;
}

// Re-apply the player relation of one owned side (hostile-to-player correction; same rule as the full pass).
void applyPlayerRelationToSide(int idx) {
    if (!hasPlayerRelation() || idx < 0 || idx >= kOwnedSideCount) return;
    const uint32_t side = ownedSide(idx);
    if (!side) return;
    writePlayerRelation(side, playerRelationLevelFor(idx));
}

int resetPlayerRelations() {
    if (!hasPlayerRelation()) return 0;
    int n = 0;
    for (int i = 0; i < kOwnedSideCount; ++i) {
        const uint32_t side = ownedSide(i);
        if (side) {
            writePlayerRelation(side, KEROSENE_REL_NEUTRAL);  // both directions NEUTRAL
            ++n;
        }
    }
    return n;
}

// True when a roll of the truce holdout percentage picks the holdout side. 0% never rolls holdout.
bool truceRollHoldout() {
    if (!g_truceActive || !g_warPoliceTruce) return false;
    const int pct = clampInt(g_warTruceHoldoutPct, 0, 100);
    if (pct <= 0) return false;
    return int(rnd() % 100u) < pct;
}

// The side a fighter belongs on right now. EVERY ped_set_side site in the addon goes through this helper (directly
// or via configureFighter), so a holdout fighter lands on its gang's holdout side while the truce runs and on its
// normal faction side otherwise.
uint32_t fighterSideFor(int faction, bool holdout) {
    if (holdout && g_truceActive && g_warPoliceTruce && isPartnerFaction(faction) && g_holdoutSides[faction])
        return g_holdoutSides[faction];
    if (faction >= 0 && faction < kSideCount) return g_sides[faction];
    return 0;
}

// ---- spawning (worker jobs) ---------------------------------------------------------------------
bool coverActive() { return g_spawnCover != 0 && kSpawnCoverSupported; }

// Nearest faction anchor that is actually hostile to `faction` under the current relation rules.
int nearestEnemyFaction(int faction, const KeroVec3& from, const KeroVec3 anchors[kMaxFactions]) {
    int best = -1;
    float bestD = 0.f;
    for (int i = 0; i < g_planCount; ++i) {
        if (i == faction) continue;
        if (!areEnemies(faction, i)) continue;
        const float d = dist3(from, anchors[i]);
        if (best < 0 || d < bestD) {
            best = i;
            bestD = d;
        }
    }
    return best;
}

// Once per war: Assault ignores cover, so point the player at Cover style without changing it for them.
void noteCoverStyleHint() {
    if (g_coverHintLogged || !coverActive() || g_combatStyle != 0) return;
    g_coverHintLogged = true;
    logLine(KEROSENE_LOG_INFO, "spawn near cover on with Assault style; Cover style makes use of it");
}

// ---- spawn failure memo (pw-female lane) ----------------------------------------------------------
// A model whose spawn_ped_placed fails twice this session is dropped from consideration: spawnOne advances to
// the next model in the plan instead of failing the fighter. The memo is session-scoped because addons get
// reloaded when Kerosene reloads, and it is shared by every faction pool because the model name is the key.
bool modelBlacklisted(const char* name) {
    if (!name) return false;
    std::lock_guard<std::mutex> lock(g_modelFailMutex);
    for (int i = 0; i < g_modelFailUsed; ++i)
        if (g_modelFails[i].name[0] && std::strcmp(g_modelFails[i].name, name) == 0) return g_modelFails[i].fails >= 2;
    return false;
}

// Record one more spawn failure for `name`. The second failure blacklists it for the session; once any
// model is blacklisted, one summary line names the count (never the excluded names the player didn't ask
// about). The `g_modelFailSummaryLogged` flag is reset in addonInit so a reload re-arms the summary.
void noteModelBlacklisted(const char* name) {
    if (!name) return;
    std::lock_guard<std::mutex> lock(g_modelFailMutex);
    int entry = -1;
    for (int i = 0; i < g_modelFailUsed; ++i)
        if (g_modelFails[i].name[0] && std::strcmp(g_modelFails[i].name, name) == 0) entry = i;
    bool newlyBlacklisted = false;
    if (entry >= 0) {
        if (g_modelFails[entry].fails < 2) ++g_modelFails[entry].fails;
        newlyBlacklisted = g_modelFails[entry].fails >= 2;
    } else if (g_modelFailUsed < kModelFailMax) {
        std::snprintf(g_modelFails[g_modelFailUsed].name, sizeof g_modelFails[g_modelFailUsed].name, "%s", name);
        g_modelFails[g_modelFailUsed].fails = 1;
        ++g_modelFailUsed;
    }
    if (newlyBlacklisted && !g_modelFailSummaryLogged) {
        g_modelFailSummaryLogged = true;
        int count = 0;
        for (int i = 0; i < g_modelFailUsed; ++i)
            if (g_modelFails[i].fails >= 2) ++count;
        g_modelBlacklisted = count;
        logf(KEROSENE_LOG_WARNING, "spawn model blacklist: %d model(s) failed twice and will not be retried this session",
             count);
    }
}

// 0.5.13 review 1: side snapshot for worker spawns. The UI fiber fills it when the job is posted (fighterSideFor
// incl. the holdout side while a truce runs), so the worker never reads UI-owned side state; the epoch guard and the
// cancel flag are checked before the set, so a stale war or removed side is never written.
struct SpawnSide {
    uint32_t base = 0;
    // faction side (g_sides[faction] at post time)
    uint32_t holdout = 0;  // holdout side while a truce holdout applies, else 0
    int holdoutPct = 0;    // truce holdout percentage at post time (0 = never roll)
    unsigned allyGen = 0;  // 0 = war spawn (needs !g_cancelSpawn); else the ally generation (needs that gen alive)
    int allyIndex = -1;    // ally stage attempt index for the bounded spawn breadcrumbs (-1 = war spawn)
    bool allyCompact = false;  // 0.5.13 large calls (10/15/20 allies): only the before-spawn and before-arming lines
    KeroVec3 playerPos{};  // UI-side player snapshot for the ally breadcrumb height difference
};
SpawnSide spawnSideFor(int faction) {
    SpawnSide s;
    s.base = fighterSideFor(faction, false);
    if (g_truceActive && g_warPoliceTruce && isPartnerFaction(faction) && g_holdoutSides[faction]) {
        s.holdout = fighterSideFor(faction, true);
        s.holdoutPct = clampInt(g_warTruceHoldoutPct, 0, 100);
    }
    return s;
}

// Spawns one fighter on the worker fiber. Returns a KEROSENE_* code: KEROSENE_LIMIT is the world-ped cap,
// which callers must treat as "stop this wave", not "retry".
// allowCover = false for wave/relocate spawns: PREFER_COVER collects six candidates and spends placement probes,
// which is what made large-radius reinforcement waves hit Kerosene's 0.8 s spawn budget (0.5.3).
// On a spawn failure the next model in the plan is tried (starting at modelIndex), up to the whole pool; a
// model that fails twice this session is skipped from then on (pw-female lane). A gender-restricted plan
// whose every model is blacklisted returns KEROSENE_ERROR and the caller stops the wave (logged once there).
int32_t spawnOne(const FactionPlan& plan, int modelIndex, int faction, const KeroVec3& anchor, float minRadius,
                 float maxRadius, const KeroVec3 anchors[kMaxFactions], unsigned epoch, bool allowCover,
                 const SpawnSide& ss, std::vector<Fighter>& out) {
    if (!g_live || !plan.models || plan.modelCount <= 0) return KEROSENE_BAD_ARG;
    (void)epoch;  // seed now comes from the monotonic query serial instead
    const int count = plan.modelCount;
    int32_t lastRc = KEROSENE_ERROR;
    for (int attempt = 0; attempt < count; ++attempt) {
        const int slot = (modelIndex + attempt) % count;
        const char* name = plan.models[slot];
        if (modelBlacklisted(name)) continue;
        // Fresh across wars and waves: the counter never resets, so war 2's late waves cannot replay war 1's seeds.
        const unsigned serial = g_spawnQuerySerial.fetch_add(1);
        // Golden-angle pre-jitter: two peds never send an identical query centre to the placement helper.
        const float jitterAngle = float(serial) * 2.39996323f;
        const float jitterRadius = 3.f + float((serial * 2654435761u) % 5001u) / 1000.f;  // 3-8 m
        KeroSpawnQuery q{};
        q.size = sizeof q;
        q.mode = KEROSENE_SPAWN_FOOT;
        q.flags = KEROSENE_SPAWN_AVOID_ROAD | KEROSENE_SPAWN_AVOID_ROOF | KEROSENE_SPAWN_USE_PLACEMENT;
        q.centre = anchor;
        q.centre.x += std::cos(jitterAngle) * jitterRadius;
        q.centre.y += std::sin(jitterAngle) * jitterRadius;
        // Ally calls (ally assist): never accept the host's street-level fallback while the player is indoors, so the
        // ally arrives where it can reach the player (same floor). War peds keep the street fallback. Older hosts
        // ignore the unknown bit.
        if (ss.allyGen != 0) q.flags |= kSpawnNoStreetFallback;
        q.min_radius = minRadius;
        q.max_radius = maxRadius;
        q.enemy = KEROSENE_HANDLE_NONE;
        setSpawnHints(q, serial * 2654435761u);
        if (allowCover && coverActive()) {
            const int enemy = nearestEnemyFaction(faction, anchor, anchors);
            if (enemy >= 0) setSpawnCoverHint(q, true, anchors[enemy]);
        }
        KeroHandle h = KEROSENE_HANDLE_NONE;
        // 0.5.13 ally breadcrumbs (worker-safe Info lines, ally path only): the last step reached before a crash.
        const bool allyTrace = ss.allyGen != 0;
        if (allyTrace)
            logf(KEROSENE_LOG_INFO, "ally spawn: gen %u idx %d: spawn %s at %.1f %.1f %.1f", ss.allyGen, ss.allyIndex, name,
                 double(q.centre.x), double(q.centre.y), double(q.centre.z));
        const int32_t rc = g_api->spawn_ped_placed(g_api->context, modelKey(name), &q, rndAngle(), &h);
        if (rc == KEROSENE_LIMIT) return rc;  // the cap is not a model problem: stop the wave, do not retry
        if (rc == KEROSENE_NOT_FOUND) {       // no safe place here: not a model problem, do not try other models
            if (allyTrace)
                logf(KEROSENE_LOG_INFO, "ally spawn: gen %u idx %d: %s rc %d no safe point", ss.allyGen, ss.allyIndex, name,
                     int(rc));
            return rc;
        }
        // 0.5.13 perf follow-up: the host addon was deactivated mid-spawn. Not a model problem (no blacklist), and
        // no retry: the caller stops quietly and keeps its reservations and in-flight counts exact.
        if (rc == KEROSENE_NOT_ACTIVE) {
            if (allyTrace)
                logf(KEROSENE_LOG_INFO, "ally spawn: gen %u idx %d: %s rc %d not active; stopping", ss.allyGen,
                     ss.allyIndex, name, int(rc));
            return rc;
        }
        if (rc != KEROSENE_OK || !handleValid(h)) {
            lastRc = rc != KEROSENE_OK ? rc : KEROSENE_ERROR;
            if (allyTrace)
                logf(KEROSENE_LOG_INFO, "ally spawn: gen %u idx %d: %s spawn failed rc %d", ss.allyGen, ss.allyIndex, name,
                     int(rc));
            if (handleValid(h)) g_api->despawn(g_api->context, h);
            noteModelBlacklisted(name);
            continue;
        }
        // Read the real position: the query is a request, placement decides where the ped actually stands.
        KeroPedInfoV1 info{};
        info.size = sizeof info;
        const KeroVec3 spawnedAt = (hostPedInfo(h, &info) == KEROSENE_OK) ? info.pos : q.centre;
        if (allyTrace && !ss.allyCompact)
            logf(KEROSENE_LOG_INFO, "ally spawn: gen %u idx %d: %s ok rc %d at %.1f %.1f %.1f, dz %.1f m from player",
                 ss.allyGen, ss.allyIndex, name, int(rc), double(spawnedAt.x), double(spawnedAt.y), double(spawnedAt.z),
                 double(spawnedAt.z - ss.playerPos.z));
        // 0.5.13 review 1: the ped gets its army side right after spawn, so it never sits in the game's default
        // group until configureFighter (up to one UI tick). Snapshot side from the job context; epoch/cancel guarded.
        const bool holdoutRoll = ss.holdoutPct > 0 && ss.holdout != 0 && int(rnd() % 100u) < ss.holdoutPct;
        const uint32_t earlySide = holdoutRoll ? ss.holdout : ss.base;
        if (earlySide && g_api && epoch == g_warEpoch.load() && (!g_cancelSpawn || (ss.allyGen != 0 && ss.allyGen == g_allyGen.load())))
            g_api->ped_set_side(g_api->context, h, earlySide);
        // Spawned: fall through to the fighter setup below with `name`, `q` and `h` in scope.
        // 0.5.12: arm verdict (WPN_*): WPN_MELEE = nothing in hand was found and the melee bat fallback was given;
        // WPN_UNARMED = nothing in hand and the bat give failed too (walk-to-target orders in retargetAll instead
        // of standing around). WPN_RECHECK (a re-verify is queued), WPN_UNKNOWN (dead/gone or a failed read) and
        // WPN_ARMED leave both flags false: normal fight orders.
        int armStatus = WPN_NOT_CHECKED;
        uint32_t armGun = 0;
        if (allyTrace) {
            // 0.5.13 large calls: the before-arming line carries the actual position and spawn rc so the "ok" line
            // is not needed (still keeps the crash point right before armSpawnedFighter).
            if (ss.allyCompact)
                logf(KEROSENE_LOG_INFO,
                     "ally spawn: gen %u idx %d: %s arming at %.1f %.1f %.1f, dz %.1f m from player (spawn rc %d)",
                     ss.allyGen, ss.allyIndex, name, double(spawnedAt.x), double(spawnedAt.y), double(spawnedAt.z),
                     double(spawnedAt.z - ss.playerPos.z), int(rc));
            else
                logf(KEROSENE_LOG_INFO, "ally spawn: gen %u idx %d: %s arming", ss.allyGen, ss.allyIndex, name);
        }
        if (plan.type != FT_ANIMAL) armStatus = armSpawnedFighter(h, plan.type, &armGun);
        if (allyTrace && !ss.allyCompact)
            logf(KEROSENE_LOG_INFO, "ally spawn: gen %u idx %d: %s armed verdict %d gun %08X", ss.allyGen, ss.allyIndex,
                 name, armStatus, unsigned(armGun));
        Fighter f{};
        f.h = h;
        f.faction = faction;
        f.type = plan.type;
        f.holdout = holdoutRoll;
        // 0.5.13 review 1: rolled on the worker so the early side matches
        f.holdoutRolled = ss.holdoutPct > 0;  // drainPending must not roll a second time
        f.animal = plan.type == FT_ANIMAL;
        f.meleeFallback = armStatus == WPN_MELEE;
        f.unarmed = armStatus == WPN_UNARMED;
        f.gunHash = armGun;  // 0.5.13 (A): primary the give loadout landed (0 = none)
        f.alive = true;
        f.configured = false;
        f.accuracy = randomAccuracy(allyTrace ? -1 : plan.type, &f.accuracyBoosted);  // ally spawns are never boosted
        f.hp = 100.f;
        f.pos = spawnedAt;
        f.allyIdx = ss.allyIndex;
        // Addon-side separation telemetry, independent of any engine-side min_separation support.
        {
            std::lock_guard<std::mutex> lock(g_spawnPosMutex);
            for (size_t i = 0; i < g_usedSpawnPositions.size(); ++i) {
                if (i < g_usedSpawnAlive.size() && !g_usedSpawnAlive[i]) continue;  // that ped is dead: the spot is free
                if (dist3(f.pos, g_usedSpawnPositions[i]) < 1.5f) {
                    ++g_stackedSpawns;
                    logf(KEROSENE_LOG_WARNING, "stacked spawn %d: faction %d within 1.5 m of a living ped",
                         g_stackedSpawns, faction);
                    break;
                }
            }
            g_usedSpawnPositions.push_back(f.pos);
            g_usedSpawnAlive.push_back(1);
            f.spawnPosIndex = int(g_usedSpawnPositions.size()) - 1;
        }
        out.push_back(f);
        return KEROSENE_OK;
    }
    return lastRc;
}

// Per-batch placement telemetry: how many of each faction landed, at what anchor distance and how wide a spread.
void logSpawnBatch(const std::vector<Fighter>& batch, const KeroVec3& zone, const KeroVec3 anchors[kMaxFactions]) {
    for (int fac = 0; fac <= kAnimalFaction; ++fac) {
        KeroVec3 pos[kSpawnBatch];
        int n = 0;
        for (const Fighter& f : batch)
            if (f.faction == fac && n < kSpawnBatch) pos[n++] = f.pos;
        if (n == 0) continue;
        float spread = 0.f;
        KeroVec3 centroid{};
        for (int i = 0; i < n; ++i) {
            centroid.x += pos[i].x;
            centroid.y += pos[i].y;
            centroid.z += pos[i].z;
            for (int j = i + 1; j < n; ++j) spread = std::max(spread, dist3(pos[i], pos[j]));
        }
        centroid.x /= float(n);
        centroid.y /= float(n);
        centroid.z /= float(n);
        const float zoneDist = dist3(centroid, zone);
        const float anchorOff = fac < kMaxFactions ? dist3(centroid, anchors[fac]) : 0.f;
        logf(KEROSENE_LOG_INFO, "faction %d spawned %d, centroid %.0f m from zone (%.0f m off anchor, spread %.1f m), "
                                 "cover %s",
             fac, n, zoneDist, anchorOff, spread, coverActive() ? "requested" : "off");
    }
}

void despawnBatch(const std::vector<Fighter>& batch) {
    if (!g_api) return;
    for (const Fighter& f : batch) {
        if (f.despawned) continue;  // already freed its slot (e.g. the corpse job ran or the handle went bad)
        if (handleValid(f.h)) g_api->despawn(g_api->context, f.h);
        if (f.blip > 0 && hasBlips(g_api)) g_api->blip_remove(g_api->context, f.blip);
    }
}

void commitBatch(std::vector<Fighter>& batch, unsigned epoch) {
    if (!g_live || g_cancelSpawn || epoch != g_warEpoch.load() || batch.empty()) {
        despawnBatch(batch);
        batch.clear();
        return;
    }
    std::lock_guard<std::mutex> lock(g_pendingMutex);
    g_pending.insert(g_pending.end(), batch.begin(), batch.end());
    batch.clear();
}

// 0.5.3 (field evidence A): when a wave is blocked, show where the owned ped slots went. When Kerosene answered
// LIMIT, also show the gap between this sum and the cap: a slot Kerosene still owns but Ped War never booked is the
// leak the field log could not explain (owned 33/48 while Kerosene refused at 48).
void slotUsageText(char* out, size_t cap, bool limitHit = false) {
    int live = 0, dead = 0, recruits = 0, deadRecruits = 0;
    for (const Fighter& f : g_fighters) {
        if (f.despawned) continue;
        if (f.alive) {
            ++live;
            if (f.recruit) ++recruits;
        } else {
            ++dead;
            if (f.recruit) ++deadRecruits;
        }
    }
    int pending = 0;
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        pending = int(g_pending.size());
    }
    const int owned = ownedPedCount();  // fighters (alive and dead) + pending spawn jobs
    const int cleanup = g_cleanupPending.load();
    const int car = carCrewPending(), air = airCrewPending(), transport = transportCrewPending();
    const int moving = movingCrewPending();
    // 0.5.13 M2/B: slots held back for the Police truce and for wanted cops count as set aside in the usage line.
    int reserveTruce = 0, reserveWanted = 0;
    reserveSplit(g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, worldPedLimit()), reserveTruce, reserveWanted);
    // 0.5.13 review M1: peds a foot-wave / relocate / deploy job still has to spawn are counted too.
    const int waveReserve = waveReservePending();
    const int accounted = owned + cleanup + car + air + transport + moving + waveReserve + reserveTruce + reserveWanted;
    std::snprintf(out, cap,
                  "slot usage: accounted %d/%d = fighters %d alive (%d recruited) + %d dead awaiting despawn (%d "
                  "recruited) + %d pending spawns + %d cleanup in flight + %d car crews + %d air crews + %d "
                  "transport crews + %d moving crews + %d wave peds in flight + %d reserved for truce police + %d "
                  "reserved for wanted cops",
                  accounted, worldPedLimit(), live, recruits, dead, deadRecruits, pending, cleanup, car, air,
                  transport, moving, waveReserve, reserveTruce, reserveWanted);
    if (limitHit) {
        char extra[64];
        const int unaccounted = worldPedLimit() - accounted;
        std::snprintf(extra, sizeof extra, ", unaccounted %d", unaccounted);
        const size_t used = std::strlen(out);
        if (used + 1 < cap) std::strncat(out, extra, cap - used - 1);
    }
}

void noteSpawnLimit() {
    // The limit hit is no longer a permanent stop: the wave ends here and the next wave interval retries, so a
    // faction at 0 alive in Endless mode gets reinforcements as soon as slots are free. The first hit logs a
    // warning, later hits log the usage at most every 30 s.
    const bool first = !g_spawnLimitHit.exchange(true);
    if (!first && g_elapsed - g_slotLogTimer < 30.0) return;
    g_slotLogTimer = g_elapsed;
    char usage[384];
    slotUsageText(usage, sizeof usage, true);
    if (first)
        logf(KEROSENE_LOG_WARNING,
             "spawn hit Kerosene's world-ped limit %d; wave stopped, will retry next interval; %s", worldPedLimit(),
             usage);
    else
        logf(KEROSENE_LOG_INFO, "spawn still at Kerosene's world-ped limit %d; %s", worldPedLimit(), usage);
}

// Jobs own a snapshot of the plan, so a stop/start while a spawn is in flight can never mix two wars. A job spawns
// at most kSpawnBatch peds and posts itself again for the rest, so no single job takes the whole deployment.
struct StartCtx {
    unsigned epoch;
    int planCount;
    FactionPlan plans[kMaxFactions];
    FactionPlan animalPlan;
    int animals;
    // 0.5.13 spawn balance: factions deploy round-robin, one attempt per turn, so a blocked anchor on one side can no
    // longer spend the whole batch while the other side waits. All per-faction cursors and anchor state live here and
    // survive the job re-posts; the run-length guards are unchanged.
    int fi = 0;  // rotation cursor: next faction to try
    int k[kMaxFactions] = {};  // peds already attempted per faction
    int anchorStep[kMaxFactions] = {};  // anchor ladder step per faction (0 = the normal anchor)
    int noSafeRun[kMaxFactions] = {};  // consecutive KEROSENE_NOT_FOUND answers per faction (reset on success)
    bool groupMade[kMaxFactions] = {};  // faction has spawned at least one ped this deployment
    bool noSafeBy[kMaxFactions] = {};  // faction saw a no-safe answer this deployment
    int madeBy[kMaxFactions] = {};  // peds this deployment has spawned per faction
    int animalsDone = 0;
    int animalNoSafeRun = 0;  // consecutive KEROSENE_NOT_FOUND answers at the animal anchor (reset on success)
    bool animalMade = false;
    int made = 0;
    // fighters this deployment has spawned in total
    bool noSafeSeen = false;  // any no-safe answer in this deployment
    bool failedOther = false;  // any non-no-safe spawn failure in this deployment
    int reserve = 0;
    // 0.5.13 review M1: peds this job still has to spawn (counted as in flight in the room maths)
    KeroVec3 centre;
    KeroVec3 anchors[kMaxFactions];
    KeroVec3 altAnchors[kMaxFactions][kAnchorSteps];  // [faction][step]; step 0 is anchors[faction]
    float anchorDist[kAnchorSteps];  // distance from the zone centre per anchor step, snapshotted at post time
    SpawnSide sides[kMaxFactions];  // 0.5.13 review 1: early side per faction, snapshotted at post time
    float minRadius;
    float maxRadius;
};

// 0.5.13 spawn balance: when a side finishes the deployment well short (under half its planned peds), say so once in
// a corner note instead of only in the log. The worker cannot call notify(); the text is queued for tickWar.
void reportDeployShortfall(const StartCtx& ctx) {
    if (g_cancelSpawn || ctx.epoch != g_warEpoch.load()) return;  // stale deployment: no log and no note
    char body[320];
    size_t used = 0;
    body[0] = 0;
    for (int i = 0; i < ctx.planCount && i < kMaxFactions; ++i) {
        const int planned = ctx.plans[i].count;
        if (planned <= 0 || ctx.madeBy[i] * 2 >= planned) continue;
        char part[144];
        std::snprintf(part, sizeof part, "%s%s deployed %d of %d%s", used ? "; " : "", ctx.plans[i].label,
                      ctx.madeBy[i], planned, ctx.noSafeBy[i] ? " (no safe spawn)" : "");
        const size_t n = std::strlen(part);
        if (used + n + 1 >= sizeof body) break;
        std::memcpy(body + used, part, n + 1);
        used += n;
    }
    if (!used) return;
    logf(KEROSENE_LOG_WARNING, "spawn: deployed short: %s", body);
    char msg[384];
    std::snprintf(msg, sizeof msg, "Ped War: side deployed short: %s.", body);
    queueNotice(ctx.epoch, msg);
}

void startJob(void* user) {
    StartCtx* ctx = static_cast<StartCtx*>(user);
    if (!ctx) return;
    const unsigned epoch = ctx->epoch;
    std::vector<Fighter> batch;
    const auto stale = [epoch] { return g_cancelSpawn || epoch != g_warEpoch.load(); };
    bool stopped = false;
    int inBatch = 0;
    while (inBatch < kSpawnBatch && !stopped && !stale()) {
        // 0.5.13 spawn balance: round-robin over the factions that still have peds left, one attempt per turn;
        // animals last, as before.
        int fi = -1;
        for (int n = 0; n < ctx->planCount; ++n) {
            const int i = (ctx->fi + n) % std::max(1, ctx->planCount);
            if (i >= 0 && i < kMaxFactions && ctx->k[i] < ctx->plans[i].count) {
                fi = i;
                break;
            }
        }
        if (fi >= 0) {
            ctx->fi = (fi + 1) % std::max(1, ctx->planCount);
            FactionPlan& p = ctx->plans[fi];
            const int step = clampInt(ctx->anchorStep[fi], 0, kAnchorSteps - 1);
            const int32_t rc = spawnOne(p, ctx->k[fi], fi, ctx->altAnchors[fi][step], ctx->minRadius,
                                        ctx->maxRadius, ctx->anchors, epoch, true, ctx->sides[fi], batch);
            ++ctx->k[fi];
            if (rc == KEROSENE_LIMIT) {
                noteSpawnLimit();
                stopped = true;
                break;
            }
            if (rc == KEROSENE_NOT_ACTIVE) {  // addon deactivated mid-deploy: stop quietly, not a model failure
                stopped = true;
                break;
            }
            if (rc == KEROSENE_NOT_FOUND) {
                // The place, not the model: count the attempt as batch work and keep trying the remaining peds.
                // 0.5.13 spawn balance: after kNoSafeAnchorSwitch answers at one anchor try the next alternative
                // anchor for THIS faction (its own side, nearer the zone centre); after kNoSafeRunSkip consecutive
                // answers skip the rest of this faction for this deployment; other factions still try.
                ++inBatch;
                ++ctx->noSafeRun[fi];
                ctx->noSafeSeen = true;
                ctx->noSafeBy[fi] = true;
                if (!ctx->groupMade[fi] && !stale()) g_noSafeDeployMask.fetch_or(1u << unsigned(fi));
                if (ctx->noSafeRun[fi] >= kNoSafeRunSkip) {
                    logf(KEROSENE_LOG_WARNING,
                         "spawn: no safe place near faction %d after %d consecutive tries (%d anchors tried); "
                         "skipping its remaining %d ped(s) for this deployment",
                         fi, ctx->noSafeRun[fi], kAnchorSteps, p.count - ctx->k[fi]);
                    ctx->k[fi] = p.count;
                    ctx->noSafeRun[fi] = 0;
                } else if (step + 1 < kAnchorSteps && ctx->noSafeRun[fi] >= kNoSafeAnchorSwitch * (step + 1)) {
                    ctx->anchorStep[fi] = step + 1;
                    logf(KEROSENE_LOG_INFO,
                         "spawn: no safe place near faction %d anchor; trying anchor %d of %d on its side "
                         "(%.1f m from zone centre)",
                         fi, step + 2, kAnchorSteps, double(ctx->anchorDist[step + 1]));
                }
                continue;
            }
            ctx->noSafeRun[fi] = 0;
            if (rc == KEROSENE_OK) {
                ++inBatch;
                ++ctx->made;
                ++ctx->madeBy[fi];
                ctx->groupMade[fi] = true;
                if (!stale()) g_noSafeDeployMask.fetch_and(~(1u << unsigned(fi)));
            } else {
                ctx->failedOther = true;
            }
        } else if (ctx->animalsDone < ctx->animals) {
            const int32_t rc = spawnOne(ctx->animalPlan, ctx->animalsDone, kAnimalFaction, ctx->centre,
                                        ctx->minRadius, ctx->maxRadius, ctx->anchors, epoch, false, SpawnSide{},
                                        batch);
            ++ctx->animalsDone;
            if (rc == KEROSENE_LIMIT) {
                noteSpawnLimit();
                stopped = true;
                break;
            }
            if (rc == KEROSENE_NOT_ACTIVE) {
                stopped = true;
                break;
            }
            if (rc == KEROSENE_NOT_FOUND) {
                // The place, not the model: count the attempt as batch work and keep trying the remaining animals.
                // The mask write is generation-guarded; kNoSafeRunSkip in a row still skips the rest.
                ++inBatch;
                ++ctx->animalNoSafeRun;
                ctx->noSafeSeen = true;
                if (!ctx->animalMade && !stale()) g_noSafeDeployMask.fetch_or(1u << unsigned(kAnimalFaction));
                if (ctx->animalNoSafeRun >= kNoSafeRunSkip) {
                    logf(KEROSENE_LOG_WARNING,
                         "spawn: no safe place near the animal anchor after %d consecutive tries; skipping the remaining %d animal(s) for this deployment",
                         ctx->animalNoSafeRun, ctx->animals - ctx->animalsDone);
                    ctx->animalsDone = ctx->animals;
                    ctx->animalNoSafeRun = 0;
                }
                continue;
            }
            ctx->animalNoSafeRun = 0;
            if (rc == KEROSENE_OK) {
                ++inBatch;
                ++ctx->made;
                ctx->animalMade = true;
                if (!stale()) g_noSafeDeployMask.fetch_and(~(1u << unsigned(kAnimalFaction)));
            } else {
                ctx->failedOther = true;
            }
        } else {
            break;
        }
    }
    bool more = ctx->animalsDone < ctx->animals;
    for (int i = 0; i < ctx->planCount && !more; ++i)
        if (i >= 0 && i < kMaxFactions && ctx->k[i] < ctx->plans[i].count) more = true;
    logSpawnBatch(batch, ctx->centre, ctx->anchors);
    // 0.5.13 review M1: exactly the committed peds leave the reserve (commitBatch empties the batch).
    const int committed = int(batch.size());
    const bool staleNow = stale();
    commitBatch(batch, epoch);
    releaseWaveReserve(epoch, committed);
    ctx->reserve = std::max(0, ctx->reserve - committed);
    if (staleNow || stopped || !more) {
        releaseWaveReserve(epoch, ctx->reserve);  // peds this job will never spawn
        ctx->reserve = 0;
        if (!staleNow && !stopped) {
            if (ctx->made == 0) {
                if (ctx->noSafeSeen && !ctx->failedOther) g_spawnNoSafe = true;
                g_spawnFailed = true;
            } else {
                reportDeployShortfall(*ctx);  // 0.5.13 spawn balance: one clear note when a side ended well short
            }
        }
        delete ctx;
        return;
    }
    if (g_api->post_job(g_api->context, "Ped War: deploy", startJob, ctx) != KEROSENE_OK) {
        releaseWaveReserve(epoch, ctx->reserve);
        ctx->reserve = 0;
        if (!staleNow && !stopped) {
            if (ctx->made == 0) g_spawnFailed = true;
            else reportDeployShortfall(*ctx);
        }
        delete ctx;
    }
}

struct WaveCtx {
    int faction;
    int count;
    int modelOffset;
    int done = 0;
    FactionPlan plan;
    KeroVec3 anchor;
    KeroVec3 centre;   // one zone snapshot per wave, shared by the spawn anchors and the log
    KeroVec3 anchors[kMaxFactions];
    KeroVec3 anchorsByStep[kAnchorSteps];  // 0.5.13 spawn balance: [0] is anchor, then the alternatives on this side
    float anchorDist[kAnchorSteps];  // 0.5.13 review: distance per step, snapshotted at post time for the job's log
    int anchorStep = 0;  // 0.5.13 spawn balance: anchor ladder step this wave is using
    unsigned epoch;
    SpawnSide side;  // 0.5.13 review 1: side snapshot taken on the UI fiber when this wave was posted
    int reserve = 0;  // 0.5.13 review M1: peds this wave/relocate job still has to spawn (counted in flight)
    int noSafeRun = 0;  // consecutive KEROSENE_NOT_FOUND answers in this job (reset on success)
    int made = 0;  // peds this job has spawned (for the relocate lost-count log)
    bool relocate = false;  // posted by relocatePass after reclaiming fighters
};

void waveJob(void* user) {
    WaveCtx* ctx = static_cast<WaveCtx*>(user);
    if (!ctx) return;
    const unsigned epoch = ctx->epoch;
    std::vector<Fighter> batch;
    bool stopped = false;
    bool stoppedByNoSafe = false;
    int inBatch = 0;
    while (inBatch < kSpawnBatch && ctx->done < ctx->count && !stopped && !g_cancelSpawn &&
           epoch == g_warEpoch.load()) {
        const int32_t rc = spawnOne(ctx->plan, ctx->modelOffset + ctx->done, ctx->faction, ctx->anchor,
                                    float(g_spawnMin), float(g_spawnMax), ctx->anchors, epoch, false, ctx->side,
                                    batch);
        ++ctx->done;
        if (rc == KEROSENE_LIMIT) {
            noteSpawnLimit();
            ctx->noSafeRun = 0;
            stopped = true;
            break;
        }
        if (rc == KEROSENE_NOT_ACTIVE) {  // addon deactivated mid-wave: stop quietly
            stopped = true;
            break;
        }
        if (rc == KEROSENE_NOT_FOUND) {
            // No safe place here: 0.5.13 spawn balance tries the next alternative anchor on this faction's side
            // (bounded to kAnchorSteps, and that retry does not use up one of the wave's ped slots). After
            // kWaveNoSafeBreak consecutive answers stop the wave (reserve released below) and leave this faction out of
            // wave selection for kWaveAnchorCooldownS seconds.
            ++ctx->noSafeRun;
            if (ctx->noSafeRun >= kWaveNoSafeBreak) {
                stopped = true;
                stoppedByNoSafe = true;
                break;
            }
            if (ctx->anchorStep + 1 < kAnchorSteps) {
                ++ctx->anchorStep;
                ctx->anchor = ctx->anchorsByStep[ctx->anchorStep];
                --ctx->done;
                logf(KEROSENE_LOG_INFO,
                     "spawn: no safe place near faction %d anchor; trying anchor %d of %d on its side "
                     "(%.1f m from zone centre)",
                     ctx->faction, ctx->anchorStep + 1, kAnchorSteps, double(ctx->anchorDist[ctx->anchorStep]));
            }
            continue;
        }
        ctx->noSafeRun = 0;
        if (rc == KEROSENE_OK) {
            ++inBatch;
            ++ctx->made;
        }
    }
    logSpawnBatch(batch, ctx->centre, ctx->anchors);
    // 0.5.13 review M1: exactly the committed peds leave the reserve; whatever the job will not spawn (stopped on a
    // limit, cancelled, stale epoch, failed re-post) leaves it here, once.
    const int committed = int(batch.size());
    commitBatch(batch, epoch);
    releaseWaveReserve(epoch, committed);
    ctx->reserve = std::max(0, ctx->reserve - committed);
    const bool stale = g_cancelSpawn || epoch != g_warEpoch.load();
    const bool trailingNoSafe = ctx->done >= ctx->count && ctx->noSafeRun > 0;
    // 0.5.13 spawn balance review fix: the trailing case (the wave's last attempt alone answered no-safe, with no
    // anchor alternatives left) is only a blocked anchor when the wave spawned nothing; a wave that spawned peds
    // ends without cooling its anchor for kWaveAnchorCooldownS.
    const bool noSafeEnded = !stale && (stoppedByNoSafe || (trailingNoSafe && ctx->made == 0));
    if (noSafeEnded) {
        // Remember the bad anchor so wave selection gives other factions a turn (bounded wait, not permanent).
        if (ctx->faction >= 0 && ctx->faction < kMaxFactions)
            g_waveAnchorCooldownUntil[ctx->faction].store(g_elapsed + kWaveAnchorCooldownS);
        const int notSpawned = std::max(0, ctx->count - ctx->made);
        if (ctx->relocate)
            logf(KEROSENE_LOG_WARNING,
                 "relocate: no safe place near faction %d anchor after %d consecutive tries; %d of %d reclaimed fighter(s) could not be respawned (lost)",
                 ctx->faction, ctx->noSafeRun, notSpawned, ctx->count);
        else
            logf(KEROSENE_LOG_WARNING,
                 "spawn: no safe place near faction %d anchor after %d consecutive tries; reinforcement wave stopped (%d of %d not spawned)",
                 ctx->faction, ctx->noSafeRun, notSpawned, ctx->count);
    } else if (!stale && trailingNoSafe && !ctx->relocate) {
        logf(KEROSENE_LOG_INFO,
             "spawn: no safe place for the last %d of %d ped(s) of faction %d wave; wave ended, anchor not cooled "
             "down",
             std::max(0, ctx->count - ctx->made), ctx->count, ctx->faction);
    }
    if (stopped || stale || ctx->done >= ctx->count) {
        releaseWaveReserve(epoch, ctx->reserve);
        ctx->reserve = 0;
        delete ctx;
        return;
    }
    if (g_api->post_job(g_api->context, "Ped War: reinforcements", waveJob, ctx) != KEROSENE_OK) {
        releaseWaveReserve(epoch, ctx->reserve);
        ctx->reserve = 0;
        delete ctx;
    }
}

// ---- follow-mode relocate (0.5.1, softened in 0.5.3) ---------------------------------------------
// Every 2 s catchUpPass() sends on-foot fighters beyond 0.6x the radius (not engaged, pursuing or in a vehicle) at
// a run pace toward a point between their anchor and the player. Reclaiming (despawn + respawn) only happens
// beyond 2.5x the radius, at most 6 fighters per pass, and is logged as relocate: reclaimed ...
constexpr int kReclaimPerPass = 6;
constexpr float kReclaimFactor = 2.5f;
constexpr float kCatchUpFactor = 0.6f;
constexpr float kCatchUpRunSpeed = 4.0f;  // m/s: the API takes a speed, not a walk/run flag

void catchUpPass() {
    // 0.5.13 truce area: during an active truce the catch-up line follows the truce area (max of live warzone
    // radius and the Truce area setting), so fighters sent at truce police outside the warzone are not pulled
    // back to the zone centre mid-fight. Same as before outside a truce and for "Warzone only".
    const float r = (g_truceActive && g_warPoliceTruce) ? truceAreaRadius() : float(g_radius);
    const float limit = r * kCatchUpFactor;
    const float engage = float(g_engageRange);
    for (Fighter& f : g_fighters) {
        // 0.5.6: truce police are adopted ambient peds and are never despawned or reclaimed.
        // 0.5.13 review low: an AA gunner keeps his aircraft target (aaRole, as before); a dry fighter running
        // back to the anchor (When Empty resupply/retreat, kAmmoRunSpeed) is not sent back to the zone centre
        // mid-run. Other launcher fighters catch up like everyone else.
        if (!f.alive || f.despawned || f.inVehicle || f.animal || f.aaRole || f.pursuing || f.truceCop ||
            f.wantedCop || f.allyAssist || f.huntMode != 0 || ammoWalkingBack(f))
            continue;
        if (dist3(f.pos, g_zoneCentre) <= limit) continue;
        if (nearestEnemyDistance(f) <= engage) continue;  // engaged: it is where the fight is
        const KeroVec3 home =
            (f.faction >= 0 && f.faction < g_planCount) ? g_anchor[f.faction] : g_zoneCentre;
        KeroVec3 at{};
        at.x = (home.x + g_zoneCentre.x) * 0.5f;
        at.y = (home.y + g_zoneCentre.y) * 0.5f;
        at.z = (home.z + g_zoneCentre.z) * 0.5f;
        if (g_api->ped_go_to(g_api->context, f.h, at, kCatchUpRunSpeed) == KEROSENE_OK) ++g_catchUpCount;
    }
}

void relocatePass() {
    const float r = float(g_radius);
    // 0.5.13 truce area: during an active truce the reclaim line is never inside the truce area (+ margin): a
    // gang fighter sent at a truce cop outside the warzone would otherwise be reclaimed and respawned mid-fight
    // (chase / reclaim ping-pong). Outside a truce and for "Warzone only" this is the old r * kReclaimFactor.
    // 0.5.13 M3: the wider line is kept for 15 s after a truce ends (g_truceWideReclaimUntil) so fighters that were
    // fighting truce police out there can walk back instead of being reclaimed on the first pass.
    const bool wideTruceLine = (g_truceActive && g_warPoliceTruce) || g_elapsed < g_truceWideReclaimUntil;
    const float reclaimLine = wideTruceLine ? std::max(r * kReclaimFactor, truceAreaRadius() + kTruceAreaReleaseMargin)
                                            : r * kReclaimFactor;
    std::vector<Fighter> doomed;
    int missing[kSideCount] = {};
    int reclaimed = 0;
    for (size_t i = 0; i < g_fighters.size();) {
        Fighter& f = g_fighters[i];
        if (!f.alive || f.despawned) {
            ++i;
            continue;
        }
        const float d = dist3(f.pos, g_zoneCentre);
        // Only reclaim fighters that are actually on foot: crew still in a car/transport/aircraft, animals,
        // AA gunners and truce police (adopted: never despawned) are left alone until they unload. At most
        // kReclaimPerPass per pass (0.5.3).
        if (d > reclaimLine && reclaimed < kReclaimPerPass && !f.inVehicle && !f.animal && !f.aaRole &&
            !f.truceCop && !f.wantedCop && !f.allyAssist) {
            if (f.recruit) {
                releaseRecruit(f, "left the zone");
            } else {
                doomed.push_back(f);
                if (f.faction >= 0 && f.faction < kSideCount) ++missing[f.faction];
            }
            ++reclaimed;
            g_fighters.erase(g_fighters.begin() + std::ptrdiff_t(i));
            continue;
        }
        ++i;
    }
    if (!doomed.empty()) {
        logf(KEROSENE_LOG_INFO, "relocate: reclaimed %d stranded fighter(s)", int(doomed.size()));
        cleanupNow(doomed);
    }
    // Respawn replaces the reclaimed peds on the new ring, one wave job per faction, budget permitting. Doomed
    // fighters are still awaiting their cleanup job, so they keep counting against the cap (0.5.2).
    const int cap = g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, worldPedLimit());
    int room = spawnRoom(cap);  // 0.5.13 review M1: shared formula (pending crews, in-flight waves, reserves)
    for (int faction = 0; faction < g_planCount && room > 0; ++faction) {
        int count = std::min(missing[faction], room);
        if (count <= 0) continue;
        KeroVec3 anchors[kMaxFactions];
        for (int i = 0; i < kMaxFactions; ++i) anchors[i] = factionAnchor(i, g_zoneCentre);
        KeroVec3 anchorsByStep[kAnchorSteps];  // 0.5.13 spawn balance: [0] is the normal anchor, then alternatives
        for (int s = 0; s < kAnchorSteps; ++s) anchorsByStep[s] = factionAnchorAt(faction, g_zoneCentre, s);
        WaveCtx* ctx = new WaveCtx;
        ctx->faction = faction;
        ctx->count = count;
        ctx->modelOffset = g_waveIndex;
        ctx->plan = g_plans[faction];
        ctx->anchor = anchorsByStep[0];
        ctx->centre = g_zoneCentre;
        ctx->side = spawnSideFor(faction);
        for (int i = 0; i < kMaxFactions; ++i) ctx->anchors[i] = anchors[i];
        for (int s = 0; s < kAnchorSteps; ++s) ctx->anchorsByStep[s] = anchorsByStep[s];
        for (int s = 0; s < kAnchorSteps; ++s) ctx->anchorDist[s] = anchorDistanceForStep(s);
        ctx->epoch = g_warEpoch.load();
        ctx->reserve = count;
        ctx->relocate = true;
        addWaveReserve(ctx->epoch, count);  // 0.5.13 review M1: in flight until committed (or released below)
        g_waveIndex += count;
        room -= count;
        if (g_api->post_job(g_api->context, "Ped War: relocate", waveJob, ctx) != KEROSENE_OK) {
            releaseWaveReserve(ctx->epoch, count);
            delete ctx;
        }
    }
}

struct CleanupCtx {
    std::vector<Fighter> fighters;
};

void cleanupJob(void* user) {
    CleanupCtx* ctx = static_cast<CleanupCtx*>(user);
    if (!ctx) return;
    const int n = int(ctx->fighters.size());
    // 0.5.5: peds that still exist get the game's default ammo back before despawn. ped_ammo_set is worker-only
    // and this job is the worker fiber, so war stop, addon shutdown and zone reclaims all restore here. The
    // untrack uses flags 0 (without FINITE) whatever the war snapshot was; f.ammoFinite was set from the snapshot
    // when the fighter was pushed, so only fighters this war actually tracked are restored.
    for (const Fighter& f : ctx->fighters)
        if (f.ammoFinite && f.alive && !f.despawned) restoreGameAmmo(f.h);
    despawnBatch(ctx->fighters);
    g_cleanupPending.fetch_sub(n);
    delete ctx;
}

void cleanupNow(std::vector<Fighter>& list) {
    if (list.empty()) return;
    if (g_api && g_live) {
        CleanupCtx* ctx = new CleanupCtx;
        ctx->fighters.swap(list);
        const int n = int(ctx->fighters.size());
        if (g_api->post_job(g_api->context, "Ped War: cleanup", cleanupJob, ctx) == KEROSENE_OK) {
            g_cleanupPending.fetch_add(n);  // still holding their world slots until the job runs
            return;
        }
        list.swap(ctx->fighters);
        delete ctx;
    }
    despawnBatch(list);
    list.clear();
}

// Dead fighters keep Kerosene's world-ped slot until despawned. Free the corpses in one batched worker job a few
// seconds after death so waves get their room back.
void despawnCorpses() {
    std::vector<Fighter> gone;
    for (Fighter& f : g_fighters) {
        if (f.alive || f.despawned || f.deadSince < 0.0) continue;
        // Ally-assist deaths are stamped with the ally clock: g_elapsed stands still while no war runs.
        if ((f.allyAssist ? g_allyNow : g_elapsed) - f.deadSince < kCorpseDespawnDelay) continue;
        gone.push_back(f);  // copy keeps despawned=false so the worker job actually despawns it
        f.despawned = true;
    }
    if (!gone.empty()) cleanupNow(gone);
}

// ---- blips --------------------------------------------------------------------------------------
uint32_t blipSprite(int faction) {
    static const char* const kStyles[] = {"blip_style_heat_vehicle", "blip_style_cop_persistent",
                                          "blip_style_companion", "blip_style_objective",
                                          "blip_style_mission"};
    return joaat(kStyles[faction % 5]);
}
uint32_t blipColour(int faction) {
    static const char* const kColours[] = {"blip_colour_red", "blip_colour_blue", "blip_colour_teal",
                                           "blip_colour_yellow", "blip_colour_pink"};
    return joaat(kColours[faction % 5]);
}
// Common game blip colour ids: red, green, blue, yellow, purple. Used by blip_colour when available.
uint32_t blipColourId(int faction) {
    static const uint32_t kIds[] = {1u, 2u, 3u, 5u, 4u};
    return kIds[faction % 5];
}
void attachBlip(Fighter& f) {
    if (!g_blips || !hasBlips(g_api) || f.blip > 0 || !handleValid(f.h)) return;
    // 0.5.13 review: ally-assist fighters get their own companion/teal friendly blip, not faction 5's style.
    const int styleSlot = f.allyAssist ? 2 : f.faction;
    const int32_t b = g_api->blip_attach(g_api->context, f.h, blipSprite(styleSlot), blipColour(styleSlot));
    if (b > 0) {
        f.blip = b;
        if (hasBlipColour()) {
            if (g_api->blip_colour(g_api->context, b, blipColourId(styleSlot)) == KEROSENE_OK) ++g_blipColourOk;
            else ++g_blipColourFailed;
        }
    }
}
void removeBlip(Fighter& f) {
    if (f.blip > 0 && g_api && hasBlips(g_api)) g_api->blip_remove(g_api->context, f.blip);
    f.blip = 0;
}

// ---- war lifecycle ------------------------------------------------------------------------------
void configureFighter(Fighter& f) {
    if (f.configured || !g_api) return;
    // 0.5.13 review g: creation diagnostics for the hostile-to-player probe (age since first configuration, kind).
    f.spawnAt = g_elapsed;
    if (f.spawnKind == 0) {
        if (f.animal) f.spawnKind = 8;
        else if (f.recruit) f.spawnKind = 4;
        else if (f.truceCop) f.spawnKind = 6;
        else if (f.wantedCop) f.spawnKind = 7;
    }
    // 0.5.6: every spawned/recruited/gunner/crew Fighter gets its side through fighterSideFor, so holdout fighters
    // land on their gang's holdout side while a truce runs.
    const uint32_t side = f.allyAssist ? f.allySide : fighterSideFor(f.faction, f.holdout);
    if (side) g_api->ped_set_side(g_api->context, f.h, side);
    if (!f.animal) g_api->ped_combat_style(g_api->context, f.h, combatPreset());
    if (!f.animal && hasPedAccuracy() && f.accuracy >= 0) {
        if (g_api->ped_accuracy(g_api->context, f.h, clampInt(f.accuracy, 0, 100)) == KEROSENE_OK)
            ++g_accuracyOk;
        else
            ++g_accuracyFailed;
    }
    f.configured = true;
    if (f.alive) attachBlip(f);
}

void drainPending() {
    std::vector<Fighter> arrived;
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        if (!g_pending.empty()) arrived.swap(g_pending);
    }
    if (arrived.empty()) return;
    if (!g_warActive) {
        despawnBatch(arrived);
        return;
    }
    g_spawnedTotal += int(arrived.size());
    for (Fighter& f : arrived) {
        // 0.5.6 police truce: a partner spawn arriving during a truce rolls the holdout chance before its side is set.
        if (!f.holdoutRolled && g_truceActive && g_warPoliceTruce && !f.holdout && isPartnerFaction(f.faction))
            f.holdout = truceRollHoldout();
        // 0.5.13: rolled on the worker during a truce that has ended since; join the normal gang side.
        if (!g_truceActive || !g_warPoliceTruce) f.holdout = false;
        f.buster = rollingBusterFor(f.faction);  // 0.5.8: vehicle-buster roll, once at Fighter creation
        if (g_warFiniteAmmo && hasAmmoSet()) f.ammoFinite = true;  // 0.5.5: armed with a finite budget
        if (f.faction >= 0 && f.faction <= kAnimalFaction)
            g_noSafeDeployMask.fetch_and(~(1u << unsigned(f.faction)));  // this side did deploy after all
        const KeroHandle h = f.h;
        g_fighters.push_back(f);
        // 0.5.13-dev perf spread: side/style/accuracy/blip are applied a few fighters per tick by configureStep()
        // (the Fighter is already in g_fighters, so owned/reserve counts are unchanged from the drain tick).
        if (!g_fighters.back().configured) g_configureQueue.push_back(h);
    }
}

// 0.5.13-dev perf spread: configure up to maxCount newly spawned fighters per tick. The queue holds handles in
// arrival order; a handle whose Fighter was erased, died or was already configured is dropped. configureFighter()
// can call ped_set_side / ped_combat_style / ped_accuracy / blip natives, so calling it for a whole wave in one
// tick was part of the drain burst. stopWar/startWar/shutdown clear the queue (resetSpreadJobs), so nothing is
// configured after the war or in the next war.
void configureStep(int maxCount) {
    if (!g_api || !g_warActive) {
        g_configureQueue.clear();  // arrivals are despawned by drainPending when no war runs
        return;
    }
    while (maxCount > 0 && !g_configureQueue.empty()) {
        const KeroHandle h = g_configureQueue.front();
        g_configureQueue.pop_front();
        if (!handleValid(h)) continue;
        Fighter* found = nullptr;
        for (Fighter& f : g_fighters) {
            if (!f.despawned && sameHandle(f.h, h)) {
                found = &f;
                break;
            }
        }
        if (!found || found->configured || !found->alive) continue;  // retargetStep may have configured him already
        configureFighter(*found);
        --maxCount;
    }
}

// ---- vehicle waves ------------------------------------------------------------------------------
uint32_t crewCategory(int type) {
    if (type == FT_LAW) return KEROSENE_CATEGORY_LAW;
    if (type == FT_LOCAL) return KEROSENE_CATEGORY_AMBIENT;
    return KEROSENE_CATEGORY_GANG;
}
// Police variants share their display name with the civilian car, so the catalogue key is spelled out here.
uint64_t carModelKey(int type, const char* name) {
    if (type == FT_LAW) {
        if (!std::strcmp(name, "lowline")) return 0xE72C86983FEF4C16ULL;
        if (!std::strcmp(name, "stanierg2")) return 0xBF0A70C52349C98FULL;
        if (!std::strcmp(name, "buffalo6")) return 0x006FB8715D528CAEULL;
        if (!std::strcmp(name, "granger")) return 0x1226EFAFEE3CCE80ULL;
    }
    return modelKey(name);
}

// ---- tiered car tables (0.3.0) ------------------------------------------------------------------
// Names are hashed with carModelKey, so the police catalogue keys above still win for shared names.
const char* const kPoliceCarsT0[] = {"lowline", "stanierg2"};
const char* const kPoliceCarsT1[] = {"buffalo6", "granger"};
const char* const kPoliceCarsT2[] = {"riot", "apc"};
const char* const kPoliceCarsT3[] = {"patriot3", "brigade", "stockade"};
const char* const kGangCarsT0[] = {"emperor", "primo", "stanier"};
const char* const kGangCarsT1[] = {"buccaneer", "tulip", "dominator"};
const char* const kGangCarsT2[] = {"burrito", "rumpo"};
// 0.5.13-dev gear lane: tier 4 gang car waves (parked car waves and the transport fallback only; moving war stays on
// kGangCarsT2). Plain Emergency & Military models, no police catalogue key (carModelKey falls through to modelKey for
// FT_GANG). The rhino is not given to gangs; the plain riot is titled "Police Riot" in vehicles.txt, so it stays in
// the police table. Armour, armament and seat counts are assumed from the model names/game knowledge, not read from
// the game data.
const char* const kGangArmouredCarsT4[] = {"apc", "brigade", "stockade"};
const char* const kLocalCarsT0[] = {"minivan"};
const char* const kLocalCarsT1[] = {"baller2"};
// "policebuzzard" is not in Kerosene's model catalogue (the host refused every spawn). The catalogue's Police Buzzard is the
// plain buzzard key plus a police preset, which the addon API cannot apply, so police fly the polmav only.
const char* const kPoliceAirModels[] = {"polmav"};
const char* const kGangAirModels[] = {"maverick"};
// 0.5.13-dev gear lane: tier 4 gang aircraft in Circle & shoot only (plain Emergency & Military model, no police
// catalogue key; assumed armed and assumed 4 seats for the 3-person crew). Land & rappel keeps maverick, which is
// also the one-retry fallback when the armed model fails to spawn.
const char* const kGangArmedAirT4[] = {"valkyrie"};

// A faction's current tier list, falling back to a lower tier when the tier has no list of its own.
const char* const* tierCarTable(int type, int tier, int* count) {
    if (type == FT_LAW) {
        if (tier >= 3) { *count = int(sizeof kPoliceCarsT3 / sizeof kPoliceCarsT3[0]); return kPoliceCarsT3; }
        if (tier == 2) { *count = int(sizeof kPoliceCarsT2 / sizeof kPoliceCarsT2[0]); return kPoliceCarsT2; }
        if (tier == 1) { *count = int(sizeof kPoliceCarsT1 / sizeof kPoliceCarsT1[0]); return kPoliceCarsT1; }
        *count = int(sizeof kPoliceCarsT0 / sizeof kPoliceCarsT0[0]);
        return kPoliceCarsT0;
    }
    if (type == FT_LOCAL) {
        if (tier <= 0) { *count = 1; return kLocalCarsT0; }
        *count = 1;
        return kLocalCarsT1;
    }
    if (tier >= 2) { *count = int(sizeof kGangCarsT2 / sizeof kGangCarsT2[0]); return kGangCarsT2; }
    if (tier == 1) { *count = int(sizeof kGangCarsT1 / sizeof kGangCarsT1[0]); return kGangCarsT1; }
    *count = int(sizeof kGangCarsT0 / sizeof kGangCarsT0[0]);
    return kGangCarsT0;
}

// 0.5.13-dev gear lane: the previous gang model for a tier 4 armoured pick, taken from the old T2 table so the
// fallback is the model gangs drove before tier 4.
const char* pickGangT2Model(int seedIdx) {
    const int n = int(sizeof kGangCarsT2 / sizeof kGangCarsT2[0]);
    return kGangCarsT2[unsigned(seedIdx) % unsigned(n)];
}
// Tier 4 gang armoured pick: rotates kGangArmouredCarsT4, skips models already blacklisted this session by the
// shared model-fail memo, and sets *fallbackOut to the previous gang model for the worker's one-retry fallback.
// When every armoured model is blacklisted the T2 model is returned directly (fallbackOut equals the result, so
// there is no second retry). Increments the faction's car style counter once per call.
const char* pickGangArmouredCar(int side, const char** fallbackOut) {
    const int n = int(sizeof kGangArmouredCarsT4 / sizeof kGangArmouredCarsT4[0]);
    const int start = int(unsigned(g_carStyle[side % kSideCount]++) % unsigned(n));
    const char* prev = pickGangT2Model(start);
    if (fallbackOut) *fallbackOut = prev;
    for (int k = 0; k < n; ++k) {
        const char* cand = kGangArmouredCarsT4[(start + k) % n];
        if (!modelBlacklisted(cand)) return cand;
    }
    return prev;
}
// Car-wave model pick shared by updateCarWaves and postTransportFallback: tier 4 gang waves use the armoured table
// (with the previous gang model as fallback), all other factions and tiers use tierCarTable unchanged. Moving-war
// skirmishes keep calling tierCarTable directly, so they stay on the T2 gang cars.
const char* pickCarWaveModel(int type, int tier, int side, const char** fallbackOut) {
    if (fallbackOut) *fallbackOut = nullptr;
    if (type == FT_GANG && tier >= 4) return pickGangArmouredCar(side, fallbackOut);
    int count = 0;
    const char* const* table = tierCarTable(type, tier, &count);
    return (table && count > 0) ? table[g_carStyle[side % kSideCount]++ % count] : "lowline";
}

// 0.5.13-dev repair: conservative per-model crew cap for the tier 4 gang armoured cars. ASSUMPTION, not data: the
// game data has no seat counts; the Stockade is assumed 2 seats while apc/brigade are left at kCarCrewCap (4).
// Applied at reserve time in updateCarWaves and postTransportFallback, before g_carReserve is taken, so reserve and
// release still match; a T2 fallback car keeps the same (smaller) crew number.
int gangArmouredCarCrewCap(const char* name) {
    if (name && !std::strcmp(name, "stockade")) return 2;
    return kCarCrewCap;
}
int carWaveCrew(int type, int tier, const char* name) {
    int crew = clampInt(g_crewPerCar, 2, kCarCrewCap);
    if (type == FT_GANG && tier >= 4 && name)
        for (const char* m : kGangArmouredCarsT4)
            if (!std::strcmp(m, name)) {
                crew = std::min(crew, gangArmouredCarCrewCap(name));
                break;
            }
    return crew;
}

int factionTier() { return std::max(0, g_escTier.load()); }
// Police cars reinforce the law faction when the war has one; otherwise they get their own hostile side.
int policeFaction() {
    for (int i = 0; i < g_planCount; ++i)
        if (g_plans[i].type == FT_LAW) return i;
    return kPoliceFaction;
}

// The FT_* theme behind a side index, including the standalone police side.
int carCrewType(int faction) {
    if (faction == kPoliceFaction) return FT_LAW;
    if (faction >= 0 && faction < g_planCount) return g_plans[faction].type;
    return FT_GANG;
}

// ---- 0.5.12: gendered vehicle / air / boat crews ------------------------------------------------------------
// spawn_vehicle_crew / spawn_air_crew / spawn_boat_crew take a category, so their crews always use the
// category's fixed model and ignore the faction gender setting (field report: vehicle reinforcements did not
// match the faction gender). World API 1.12 adds spawn_*_crew_model, which take an explicit crew_model (a
// model key, resolved like the vehicle model). When the owning faction's gender setting is Female only or Male
// only the crew model comes from that faction's already gender-filtered plan pool (the same pool its foot
// spawns use), so driver and passengers all match the faction's gender; Mixed keeps the category call. The key
// is hashed with modelKey(), the same hash Ped War passes for ped models.
std::atomic<unsigned> g_crewModelSeq{0};  // rotates the pick through the filtered pool (worker jobs share it)
std::mutex g_crewWarnMutex;
double g_crewWarnAt[kSideCount] = {-1e9, -1e9, -1e9, -1e9, -1e9, -1e9};
// 0.5.12 review: per-faction "the explicit crew model could not be used this war" cache. Set on the worker when
// the explicit-model call failed and the category retry then produced a vehicle or crew; later spawns for that
// faction go straight to the category call. Reset in startWar (and addonInit).
std::atomic<bool> g_crewModelFailed[kSideCount];
// Side-index into the [0, kSideCount) crew arrays; anything out of range shares slot 0.
int crewFactionSlot(int faction) { return (faction >= 0 && faction < kSideCount) ? faction : 0; }
bool crewWarnDue(int faction) {
    const int slot = crewFactionSlot(faction);
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    std::lock_guard<std::mutex> lock(g_crewWarnMutex);
    if (now - g_crewWarnAt[slot] < 10.0) return false;
    g_crewWarnAt[slot] = now;
    return true;
}

// Plan slot whose per-war gender snapshot and model pool apply to a side index: its own plan, or for the
// standalone police pseudo-faction (kPoliceFaction, no plan of its own) the war's law plan; -1 when neither
// exists. The plans (models, modelCount, gender) are fixed once startWar has built them, so worker jobs can
// read them.
int crewPlanSlot(int faction) {
    if (faction >= 0 && faction < g_planCount && faction < kMaxFactions) return faction;
    if (faction == kPoliceFaction && g_planCount <= kMaxFactions) {
        for (int i = 0; i < g_planCount; ++i)
            if (g_plans[i].type == FT_LAW) return i;
    }
    return -1;
}

// The three 1.12 crew-model calls are appended together in the header; all three must be present.
bool genderCrewApi() {
    return g_api && KEROSENE_API_HAS(g_api, spawn_vehicle_crew_model) &&
           KEROSENE_API_HAS(g_api, spawn_air_crew_model) && KEROSENE_API_HAS(g_api, spawn_boat_crew_model);
}

// Crew model key for a faction's vehicle/air/boat crew, or 0 to keep the category call: needs the 1.12
// spawn_*_crew_model API, a plan slot whose per-war snapshot gender (g_plans[slot].gender, set by
// applyGenderToPlan for gang/law plans and by buildLocalPool for locals at startWar) is Female only or Male
// only, and a model of that sex in the plan's pool. The live Faction gender setting is not read here: changing
// it mid-war takes effect next war. The sex test on the pool names is the one filterModels keeps models with
// (isFemaleModelName: "_f_" = female), so a filtered pool yields exactly the models filterModels kept. Mixed
// plans (or a plan whose filtered pool came out empty and fell back to mixed: applyGenderToPlan already logged
// its one-time warning) and a pseudo faction with no plan keep the category models; a gender setting without
// any usable crew model logs a rate-limited warning and keeps the category call too; a faction whose explicit
// crew model already failed this war (g_crewModelFailed) goes straight to the category call.
uint64_t crewModelKey(int faction) {
    if (!genderCrewApi()) return 0;
    if (g_crewModelFailed[crewFactionSlot(faction)].load()) return 0;
    const int slot = crewPlanSlot(faction);
    if (slot < 0 || slot >= g_planCount || slot >= kMaxFactions) return 0;
    const FactionPlan& plan = g_plans[slot];
    const int gender = plan.gender;  // per-war snapshot: 0 mixed, 1 female only, 2 male only
    if (gender != 1 && gender != 2) return 0;  // Mixed: category path stays
    const char* pick[kGenderPoolMax];
    int n = 0;
    if (plan.type != FT_ANIMAL && plan.models)
        for (int i = 0; i < plan.modelCount && n < kGenderPoolMax; ++i) {
            const char* name = plan.models[i];
            if (!name || isFemaleModelName(name) != (gender == 1)) continue;
            pick[n++] = name;
        }
    if (n <= 0) {
        if (crewWarnDue(faction))
            logf(KEROSENE_LOG_WARNING,
                 "crew: faction %d is %s but its model pool has no usable crew model; the crew keeps the category model",
                 faction, genderName(gender));
        return 0;
    }
    return modelKey(pick[g_crewModelSeq.fetch_add(1) % unsigned(n)]);
}

// 0.5.12 review: is an explicit crew-model failure safe to retry once with the category call? Kerosene's
// spawn_*_crew_model resolves and loads the crew model before it creates the vehicle: BAD_ARG (unknown vehicle
// or crew model key, bad arguments) and ERROR (the crew model did not load in 5 s, the vehicle model did not
// load, or the game made no vehicle) all come back before a vehicle exists and leave out_vehicle at none. Only
// those two codes, and only when no vehicle handle came back, are retried; a negative crew count after the
// vehicle was made keeps its vehicle (never spawn a second one), KEROSENE_LIMIT and every other code are
// returned unchanged.
bool crewModelFailureRetryable(int32_t rc, const KeroHandle* outVeh) {
    if (rc != KEROSENE_BAD_ARG && rc != KEROSENE_ERROR) return false;
    return !outVeh || !handleValid(*outVeh);
}
// Worker: the explicit-model call failed and the category retry ran. The failure is cached for the rest of the
// war when the category call produced a vehicle or crew (rc >= 0): the crew model was the problem, not the
// vehicle model. When the category call failed too nothing is cached (a vehicle-model or cap problem must not
// disable the explicit crew model). One rate-limited warning per faction per 10 s; the caller returns the
// category call's code, so its own failure / cap logs still fire.
void noteCrewModelFallback(int faction, int32_t rcExplicit, int32_t rcCategory) {
    if (rcCategory >= 0) g_crewModelFailed[crewFactionSlot(faction)].store(true);
    if (crewWarnDue(faction))
        logf(KEROSENE_LOG_WARNING, "crew: faction %d crew model could not be used (rc %d); using the category model",
             faction, int(rcExplicit));
}

// Worker: spawn a car with crew - the explicit crew model when the owning faction's per-war plan is Female only
// or Male only (0.5.12), else the category call; one category retry when the explicit crew model could not be
// used (see crewModelFailureRetryable). Same arguments and return code as spawn_vehicle_crew.
int32_t spawnGenderedCarCrew(int faction, int type, uint64_t model, KeroVec3 at, float heading, int crew,
                             KeroHandle* outVeh, KeroHandle* outPeds, int pedsCap) {
    const uint64_t crewModel = crewModelKey(faction);
    if (crewModel) {
        if (outVeh) *outVeh = KEROSENE_HANDLE_NONE;
        const int32_t rc = g_api->spawn_vehicle_crew_model(g_api->context, model, at, heading, crew, crewModel,
                                                            outVeh, outPeds, int32_t(pedsCap));
        if (!crewModelFailureRetryable(rc, outVeh)) return rc;
        if (outVeh) *outVeh = KEROSENE_HANDLE_NONE;
        const int32_t cat = g_api->spawn_vehicle_crew(g_api->context, model, at, heading, crew, crewCategory(type),
                                                       outVeh, outPeds, uint32_t(pedsCap));
        noteCrewModelFallback(faction, rc, cat);
        return cat;
    }
    return g_api->spawn_vehicle_crew(g_api->context, model, at, heading, crew, crewCategory(type), outVeh, outPeds,
                                     uint32_t(pedsCap));
}
// Worker: the same for aircraft (air wave, paradrop plane, landing plane).
int32_t spawnGenderedAirCrew(int faction, int type, uint64_t model, KeroVec3 at, float heading, int crew,
                             KeroHandle* outVeh, KeroHandle* outPeds, int pedsCap) {
    const uint64_t crewModel = crewModelKey(faction);
    if (crewModel) {
        if (outVeh) *outVeh = KEROSENE_HANDLE_NONE;
        const int32_t rc = g_api->spawn_air_crew_model(g_api->context, model, at, heading, crew, crewModel, outVeh,
                                                        outPeds, int32_t(pedsCap));
        if (!crewModelFailureRetryable(rc, outVeh)) return rc;
        if (outVeh) *outVeh = KEROSENE_HANDLE_NONE;
        const int32_t cat = g_api->spawn_air_crew(g_api->context, model, at, heading, crew,
                                                   int32_t(crewCategory(type)), outVeh, outPeds, int32_t(pedsCap));
        noteCrewModelFallback(faction, rc, cat);
        return cat;
    }
    return g_api->spawn_air_crew(g_api->context, model, at, heading, crew, int32_t(crewCategory(type)), outVeh,
                                 outPeds, int32_t(pedsCap));
}
// Worker: the same for boats (`type` is the transport theme, for the category fallback).
int32_t spawnGenderedBoatCrew(int faction, int type, uint64_t model, KeroVec3 at, float heading, uint32_t crew,
                              KeroHandle* outVeh, KeroHandle* outPeds, uint32_t pedsCap) {
    const uint64_t crewModel = crewModelKey(faction);
    if (crewModel) {
        if (outVeh) *outVeh = KEROSENE_HANDLE_NONE;
        const int32_t rc = g_api->spawn_boat_crew_model(g_api->context, model, at, heading, crew, crewModel, outVeh,
                                                         outPeds, pedsCap);
        if (!crewModelFailureRetryable(rc, outVeh)) return rc;
        if (outVeh) *outVeh = KEROSENE_HANDLE_NONE;
        const int32_t cat = g_api->spawn_boat_crew(g_api->context, model, at, heading, crew,
                                                    uint32_t(crewCategory(type)), outVeh, outPeds, pedsCap);
        noteCrewModelFallback(faction, rc, cat);
        return cat;
    }
    return g_api->spawn_boat_crew(g_api->context, model, at, heading, crew, uint32_t(crewCategory(type)), outVeh,
                                  outPeds, pedsCap);
}

void attachCarBlip(CarRun& c) {
    if (!g_blips || !hasBlips(g_api) || c.blip > 0 || !handleValid(c.veh)) return;
    const int32_t b = g_api->blip_attach(g_api->context, c.veh, blipSprite(c.faction), blipColour(c.faction));
    if (b > 0) {
        c.blip = b;
        if (hasBlipColour()) g_api->blip_colour(g_api->context, b, blipColourId(c.faction));
    }
}
void removeCarBlip(CarRun& c) {
    if (c.blip > 0 && g_api && hasBlips(g_api)) g_api->blip_remove(g_api->context, c.blip);
    c.blip = 0;
}

// 0.5.3: a road node 60-150 m from the zone centre toward the faction anchor: the search centre is the
// faction anchor (clamped to 105 m) and the 45 m road ring is checked against the 60-150 m band, so cars never
// spawn 200+ m out and have to cross the whole zone before the fight.
bool findCarNode(const KeroVec3& zone, const KeroVec3& anchor, float sectorAngle, uint32_t seed, KeroVec3* pos,
                 float* heading) {
    const float anchorDist = dist3(anchor, zone);
    const float aim = clampf(anchorDist > 1.f ? anchorDist : 105.f, 75.f, 105.f);
    const float dirX = std::cos(sectorAngle), dirY = std::sin(sectorAngle);
    KeroVec3 at{};
    at.x = zone.x + dirX * aim;
    at.y = zone.y + dirY * aim;
    at.z = zone.z;
    KeroSpawnQuery q{};
    q.size = sizeof q;
    q.mode = KEROSENE_SPAWN_ROAD;
    q.flags = KEROSENE_SPAWN_OUT_OF_SIGHT | KEROSENE_SPAWN_USE_PLACEMENT;
    q.centre = at;
    q.min_radius = 0.f;
    q.max_radius = 45.f;
    q.enemy = KEROSENE_HANDLE_NONE;
    setSpawnHints(q, seed);
    if (g_api->find_road_spawn(g_api->context, &q, pos, heading) != KEROSENE_OK) return false;
    const float dx = pos->x - zone.x, dy = pos->y - zone.y;
    const float d = std::sqrt(dx * dx + dy * dy);
    return d >= 60.f && d <= 150.f;
}

// Cars in one wave must not share (or nearly share) a node: reserve each chosen node until the war ends.
// Moving-war reservations live in g_movingNodeUses (same 8 m rule, checked against both lists) so they can be
// released without ever touching a car wave's reservation.
bool reserveCarNode(const KeroVec3& p) {
    std::lock_guard<std::mutex> lock(g_carNodeMutex);
    for (const KeroVec3& used : g_carNodeUses)
        if (dist3(p, used) < 8.f) return false;
    for (const KeroVec3& used : g_movingNodeUses)
        if (dist3(p, used) < 8.f) return false;
    g_carNodeUses.push_back(p);
    return true;
}
bool reserveMovingNode(const KeroVec3& p) {
    std::lock_guard<std::mutex> lock(g_carNodeMutex);
    for (const KeroVec3& used : g_carNodeUses)
        if (dist3(p, used) < 8.f) return false;
    for (const KeroVec3& used : g_movingNodeUses)
        if (dist3(p, used) < 8.f) return false;
    g_movingNodeUses.push_back(p);
    return true;
}
void releaseMovingNode(const KeroVec3& p) {
    std::lock_guard<std::mutex> lock(g_carNodeMutex);
    for (size_t i = 0; i < g_movingNodeUses.size(); ++i) {
        if (dist3(g_movingNodeUses[i], p) < 0.5f) {
            g_movingNodeUses.erase(g_movingNodeUses.begin() + std::ptrdiff_t(i));
            return;
        }
    }
}

struct CarSpawnCtx {
    unsigned epoch = 0;
    int faction = 0;
    // side index the crew join
    int type = FT_GANG;  // car theme and crew category
    int crew = 2;
    uint64_t model = 0;
    char modelName[32] = {};
    // 0.5.13-dev gear lane: previous gang model tried once if `model` fails to load or spawn (0 = no fallback).
    uint64_t fallbackModel = 0;
    char fallbackName[32] = {};
    KeroVec3 centre{};
    KeroVec3 anchor{};
    float sector = 0.f;
    float sectorStep = 0.f;  // sector width, for trying the two neighbouring sectors
    int attempt = 0;
    // road-query attempt, one per tick
    uint32_t seed = 0;
    float radius = 120.f;
};

void carSpawnJob(void* user) {
    CarSpawnCtx* ctx = static_cast<CarSpawnCtx*>(user);
    if (!ctx) return;
    const unsigned epoch = ctx->epoch;
    const auto stale = [epoch] { return g_cancelSpawn || epoch != g_warEpoch.load(); };
    const auto abandon = [ctx] {
        g_carJobs.fetch_sub(1);
        g_carReserve.fetch_sub(ctx->crew);
        delete ctx;
    };
    if (stale()) {
        abandon();
        return;
    }
    KeroVec3 pos{};
    float heading = 0.f;
    const auto repost = [ctx] {
        if (g_api->post_job(g_api->context, "Ped War: car wave", carSpawnJob, ctx) != KEROSENE_OK) {
            g_carJobs.fetch_sub(1);
            g_carReserve.fetch_sub(ctx->crew);
            delete ctx;
        }
    };
    // One road query per tick: if another car job used this tick's budget, wait for the next frame.
    if (!takeCarRoadBudget()) {
        repost();
        return;
    }
    // Own sector, then the two neighbours (±1), then progressively wider, then any direction.
    float angle = ctx->sector;
    if (ctx->attempt > 0) {
        if (ctx->attempt <= 4) {
            const int k = (ctx->attempt + 1) / 2;
            angle = ctx->sector + ((ctx->attempt & 1) ? 1.f : -1.f) * ctx->sectorStep * float(k);
        } else {
            angle = ctx->sector + float((ctx->seed + unsigned(ctx->attempt) * 7919u) % 628u) * 0.01f;
        }
    }
    // Take the first valid node the search returns; reserveCarNode only rejects a node another car already holds.
    // 0.5.3: node is 60-150 m from the zone centre toward the faction anchor (ctx->anchor).
    const bool gotNode =
        findCarNode(ctx->centre, ctx->anchor, angle, ctx->seed + unsigned(ctx->attempt) * 7919u, &pos, &heading) &&
        reserveCarNode(pos);
    if (!gotNode) {
        ++ctx->attempt;
        if (ctx->attempt < 8 && !stale()) {
            repost();
            return;
        }
        logf(KEROSENE_LOG_WARNING, "car: no free road node 60-150 m from the zone (own/neighbour/any sector)");
        abandon();
        return;
    }
    if (stale()) {
        abandon();
        return;
    }
    KeroHandle veh{};
    KeroHandle peds[kCarCrewCap]{};
    int32_t made = spawnGenderedCarCrew(ctx->faction, ctx->type, ctx->model, pos, heading, ctx->crew, &veh, peds,
                                        kCarCrewCap);
    // 0.5.13-dev gear lane: a tier 4 gang armoured model that failed to load or spawn (the same BAD_ARG/ERROR and no
    // vehicle test the crew-model fallback uses) is remembered in the session model-fail memo and the wave retries
    // once with the previous gang model. Reserve and job counts are not touched here: abandon() or the drained
    // result releases them exactly once on whichever path ends the job.
    if ((made < 0 || !handleValid(veh)) && ctx->fallbackModel != 0 && ctx->fallbackModel != ctx->model &&
        crewModelFailureRetryable(made, &veh)) {
        if (stale()) {
            // 0.5.13-dev repair: the model call can take up to 5 s and the war may have stopped meanwhile; a stale
            // job must not spawn a second vehicle. Release exactly once through abandon().
            for (int i = 0; i < kCarCrewCap; ++i)
                if (handleValid(peds[i])) g_api->despawn(g_api->context, peds[i]);
            if (handleValid(veh)) g_api->despawn(g_api->context, veh);
            abandon();
            return;
        }
        noteModelBlacklisted(ctx->modelName);
        logf(KEROSENE_LOG_WARNING, "car: %s could not be spawned (%d); falling back to %s", ctx->modelName, int(made),
             ctx->fallbackName);
        ctx->model = ctx->fallbackModel;
        std::snprintf(ctx->modelName, sizeof ctx->modelName, "%s", ctx->fallbackName);
        ctx->fallbackModel = 0;  // one retry only
        ctx->fallbackName[0] = '\0';
        veh = KeroHandle{};
        for (int i = 0; i < kCarCrewCap; ++i) peds[i] = KeroHandle{};
        made = spawnGenderedCarCrew(ctx->faction, ctx->type, ctx->model, pos, heading, ctx->crew, &veh, peds,
                                    kCarCrewCap);
    }
    if (made < 0 || !handleValid(veh)) {
        if (made == KEROSENE_LIMIT) {
            if (!g_carLimitHit.exchange(true)) {
                char usage[384];
                slotUsageText(usage, sizeof usage, true);
                logf(KEROSENE_LOG_WARNING, "car: Kerosene's vehicle or ped limit reached; skipping the wave; %s",
                     usage);
            }
        } else {
            logf(KEROSENE_LOG_WARNING, "car spawn failed (%d)", int(made));
        }
        if (handleValid(veh)) g_api->despawn(g_api->context, veh);
        abandon();
        return;
    }
    // First drive order heads toward the reinforced faction's anchor; the car stops and unloads at the anchor.
    KeroVec3 stage = ctx->anchor;
    float nodeHeading = heading;
    if (g_api->road_node_toward(g_api->context, pos, ctx->anchor, 40.f, 80.f, &stage, &nodeHeading) !=
        KEROSENE_OK)
        stage = ctx->anchor;
    const KeroVec3 finalTarget = ctx->anchor;

    if (stale()) {
        g_api->despawn(g_api->context, veh);  // evicts the crew with it
        abandon();
        return;
    }
    CarSpawnResult r;
    r.epoch = epoch;
    r.veh = veh;
    for (int i = 0; i < kCarCrewCap; ++i) r.crew[i] = peds[i];
    r.crewCount = made > kCarCrewCap ? kCarCrewCap : int(made);
    r.reserved = ctx->crew;
    r.faction = ctx->faction;
    r.spawnDist = dist3(pos, ctx->centre);
    r.pos = pos;
    r.stage = stage;
    r.final = finalTarget;
    r.useFinal = false;
    std::snprintf(r.model, sizeof r.model, "%s", ctx->modelName);
    {
        std::lock_guard<std::mutex> lock(g_carMutex);
        g_carQueue.push_back(r);
    }
    delete ctx;  // the tick owns the car now; the job counter is released when it is drained
}

struct CarStageCtx {
    unsigned epoch = 0;
    KeroHandle veh{};
    KeroVec3 from{};
    KeroVec3 centre{};
    float radius = 120.f;
};

void carStageJob(void* user) {
    CarStageCtx* ctx = static_cast<CarStageCtx*>(user);
    if (!ctx) return;
    if (g_cancelSpawn || ctx->epoch != g_warEpoch.load()) {
        delete ctx;
        return;
    }
    CarStageResult r;
    r.epoch = ctx->epoch;
    r.veh = ctx->veh;
    r.target = ctx->centre;
    // 0.4.1: stage 40-80 m toward the goal, but only accept a node that is at least 5 m closer to the goal than the
    // car is. road_node_toward falls back to the nearest node, which can be behind the car; that would loop.
    const float carDist = dist3(ctx->from, ctx->centre);
    float heading = 0.f;
    KeroVec3 node = ctx->centre;
    if (carDist > 40.f &&
        g_api->road_node_toward(g_api->context, ctx->from, ctx->centre, 40.f, 80.f, &node, &heading) ==
            KEROSENE_OK) {
        if (dist3(node, ctx->centre) <= carDist - 5.f) {
            r.target = node;
            r.staged = true;
        }
    }
    {
        std::lock_guard<std::mutex> lock(g_carMutex);
        g_stageQueue.push_back(r);
    }
    delete ctx;
}

void issueCarDrive(CarRun& c, const KeroVec3& at) {
    static const int32_t kStyles[3] = {KEROSENE_DRIVE_NORMAL, KEROSENE_DRIVE_RUSH, KEROSENE_DRIVE_AVOID};
    g_api->vehicle_drive_to_ex(g_api->context, c.veh, at, kCarSpeed, kStyles[c.style % 3], kCarStopRange);
}

void requestCarStage(CarRun& c) {
    if (!g_api || c.planning || !handleValid(c.veh)) return;
    if (g_elapsed - c.lastStageAt < kCarStageMinGap) return;  // 0.4.1: at most one stage order per 2 s per car
    CarStageCtx* ctx = new CarStageCtx;
    ctx->epoch = g_warEpoch.load();
    ctx->veh = c.veh;
    ctx->from = c.pos;
    ctx->centre = c.goal;
    ctx->radius = float(g_radius);
    c.planning = true;
    c.lastStageAt = g_elapsed;
    if (g_api->post_job(g_api->context, "Ped War: car stage", carStageJob, ctx) != KEROSENE_OK) {
        delete ctx;
        c.planning = false;
    }
}

// The crew stop being car crew and become ordinary fighters: same list, telemetry, retarget and cap as the rest.
void convertCarCrew(CarRun& c) {
    if (c.crewConverted) return;
    int added = 0;
    for (int i = 0; i < c.crewCount && i < kCarCrewCap; ++i) {
        if (!handleValid(c.crew[i])) continue;
        KeroPedInfoV1 info{};
        info.size = sizeof info;
        if (hostPedInfo(c.crew[i], &info) != KEROSENE_OK || !info.alive) {
            // Dead/vanished crew never become fighters. Kerosene still owns their world-ped slots, and
            // despawnCar skips them once the car is marked converted, so free the slot here and clear the handle.
            g_api->despawn(g_api->context, c.crew[i]);
            c.crew[i] = KEROSENE_HANDLE_NONE;
            continue;
        }
        Fighter f{};
        f.spawnKind = 1;  // 0.5.13 review g: creation kind for hostile-probe diagnostics
        f.h = c.crew[i];
        f.faction = c.faction;
        f.type = carCrewType(c.faction);
        f.holdout = g_truceActive && g_warPoliceTruce && c.crewHoldout[i];  // 0.5.6: only a live truce keeps a crew holdout
        f.buster = rollingBusterFor(c.faction);  // 0.5.8 vehicle-buster roll
        f.alive = true;
        f.configured = false;
        f.accuracy = randomAccuracy(f.type, &f.accuracyBoosted);
        f.hp = float(info.health);
        f.pos = info.pos;
        configureFighter(f);
        armOrQueue(f.h, f.type);
        if (g_warFiniteAmmo && hasAmmoSet()) f.ammoFinite = true;  // 0.5.5: armed with a finite budget
        g_fighters.push_back(f);
        ++added;
        ++g_spawnedTotal;
    }
    c.crewConverted = true;
    if (added > 0) ++g_carsUnloaded;
    logf(KEROSENE_LOG_INFO, "car %d: unloaded %d/%d", c.index, added, c.crewCount);
}

void despawnCar(CarRun& c, int* blipsOut) {
    if (!g_api) return;
    if (c.blip > 0) {
        if (hasBlips(g_api)) g_api->blip_remove(g_api->context, c.blip);
        c.blip = 0;
        if (blipsOut) ++*blipsOut;
    }
    if (!c.crewConverted)
        for (int i = 0; i < c.crewCount && i < kCarCrewCap; ++i)
            if (handleValid(c.crew[i])) g_api->despawn(g_api->context, c.crew[i]);
    if (handleValid(c.veh)) g_api->despawn(g_api->context, c.veh);  // evicts anyone left inside
}

// Every stop path calls this: cars, their unconverted crew and blips, plus any spawn still queued.
int cleanupCars(int* blipsOut) {
    if (!g_api) {
        g_cars.clear();
        return 0;
    }
    int cars = 0;
    for (CarRun& c : g_cars) {
        if (handleValid(c.veh)) ++cars;
        despawnCar(c, blipsOut);
    }
    g_cars.clear();
    std::vector<CarSpawnResult> queued;
    {
        std::lock_guard<std::mutex> lock(g_carMutex);
        queued.swap(g_carQueue);
        g_stageQueue.clear();
    }
    for (CarSpawnResult& r : queued) {
        g_carJobs.fetch_sub(1);
        g_carReserve.fetch_sub(r.reserved);
        if (handleValid(r.veh)) {
            g_api->despawn(g_api->context, r.veh);
            ++cars;
        }
        for (int i = 0; i < kCarCrewCap; ++i)
            if (handleValid(r.crew[i])) g_api->despawn(g_api->context, r.crew[i]);
    }
    return cars;
}

void drainCars() {
    std::vector<CarSpawnResult> spawned;
    std::vector<CarStageResult> stages;
    {
        std::lock_guard<std::mutex> lock(g_carMutex);
        if (!g_carQueue.empty()) spawned.swap(g_carQueue);
        if (!g_stageQueue.empty()) stages.swap(g_stageQueue);
    }
    const unsigned epoch = g_warEpoch.load();
    for (CarSpawnResult& r : spawned) {
        g_carJobs.fetch_sub(1);
        g_carReserve.fetch_sub(r.reserved);
        if (!g_warActive || g_cancelSpawn || r.epoch != epoch) {
            if (handleValid(r.veh)) g_api->despawn(g_api->context, r.veh);
            for (int i = 0; i < kCarCrewCap; ++i)
                if (handleValid(r.crew[i])) g_api->despawn(g_api->context, r.crew[i]);
            continue;
        }
        CarRun c;
        c.index = ++g_carSerial;
        c.faction = r.faction;
        c.veh = r.veh;
        for (int i = 0; i < kCarCrewCap; ++i) c.crew[i] = r.crew[i];
        c.crewCount = r.crewCount;
        c.state = CAR_SETTLE;
        c.stateTimer = 0.0;
        c.spawnDist = r.spawnDist;
        c.pos = r.pos;
        c.bestDist = r.spawnDist;
        c.target = r.useFinal ? r.final : r.stage;
        c.goal = r.final;
        std::snprintf(c.model, sizeof c.model, "%s", r.model);
        g_api->vehicle_prepare(g_api->context, c.veh);
        // Crew get side, combat style, accuracy and the heavy loadout now; the fight order waits until they
        // step out and become ordinary fighters.
        for (int i = 0; i < c.crewCount && i < kCarCrewCap; ++i) {
            if (!handleValid(c.crew[i])) continue;
            // 0.5.6 police truce: a gang crew joining during a truce rolls the holdout chance once here; the side
            // helper puts it on the holdout side, and convertCarCrew hands the flag to its Fighter entry.
            c.crewHoldout[i] = g_truceActive && isPartnerFaction(c.faction) && truceRollHoldout();
            const uint32_t side = fighterSideFor(c.faction, c.crewHoldout[i]);
            if (side) g_api->ped_set_side(g_api->context, c.crew[i], side);
            g_api->ped_combat_style(g_api->context, c.crew[i], combatPreset());
            if (hasPedAccuracy()) g_api->ped_accuracy(g_api->context, c.crew[i], randomAccuracy(carCrewType(c.faction)));
            armOrQueue(c.crew[i], carCrewType(c.faction));
        }
        attachCarBlip(c);
        logf(KEROSENE_LOG_INFO, "car %d (%s, faction %d, crew %d) spawned on road node %.0f m from zone",
             c.index, c.model, c.faction, c.crewCount, double(c.spawnDist));
        {
            // 0.5.13-dev repair: evidence of how many spawned crew are really in the vehicle (one ped_info per crew
            // member, once per drained car; the host does not check the seat result, so "crew N" only means created).
            int seated = 0;
            for (int i = 0; i < c.crewCount && i < kCarCrewCap; ++i) {
                if (!handleValid(c.crew[i])) continue;
                KeroPedInfoV1 pi{};
                pi.size = sizeof pi;
                if (hostPedInfo(c.crew[i], &pi) == KEROSENE_OK && pi.in_vehicle &&
                    sameHandle(pi.vehicle, c.veh))
                    ++seated;
            }
            logf(KEROSENE_LOG_INFO, "car %d (%s): %d of %d crew seated", c.index, c.model, seated, c.crewCount);
        }
        g_cars.push_back(c);
    }
    for (CarStageResult& s : stages) {
        if (s.epoch != epoch) continue;
        for (CarRun& c : g_cars) {
            if (c.state == CAR_DRIVE && c.planning && c.veh.a == s.veh.a && c.veh.b == s.veh.b) {
                c.planning = false;
                c.stageTimer = 0.0;
                c.target = s.target;
                ++c.stageIndex;
                logf(KEROSENE_LOG_INFO, "car %d: stage %d -> %.0f m (goal %.0f m)", c.index, c.stageIndex,
                     double(dist3(c.pos, c.target)), double(dist3(c.pos, c.goal)));
                issueCarDrive(c, c.target);
                break;
            }
        }
    }
}

bool factionCentroid(int faction, KeroVec3& out);

// Keep a point inside the zone radius around the centre (0.4.1 car goal clamp).
KeroVec3 clampToZone(const KeroVec3& p, float maxDist) {
    const float dx = p.x - g_zoneCentre.x, dy = p.y - g_zoneCentre.y, dz = p.z - g_zoneCentre.z;
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (d <= maxDist || d < 0.001f) return p;
    const float s = maxDist / d;
    KeroVec3 o = p;
    o.x = g_zoneCentre.x + dx * s;
    o.y = g_zoneCentre.y + dy * s;
    o.z = g_zoneCentre.z + dz * s;
    return o;
}

// The car's arrival point: the live faction anchor, clamped to the zone radius from the centre.
KeroVec3 carGoal(int faction) {
    // 0.5.3: the police pseudo-faction (5) has no anchor; its cars drive at the zone centre itself.
    if (faction == kPoliceFaction) return clampToZone(g_zoneCentre, float(g_radius));
    const int f = faction >= 0 && faction < kMaxFactions ? faction : 0;
    return clampToZone(g_anchor[f], float(g_radius));
}

void abandonCar(CarRun& c, const char* why);  // 0.5.3: used by carWatch when the goal is too far away

void carWatch(CarRun& c) {
    KeroVehicleInfoV1 info{};
    info.size = sizeof info;
    if (g_api->vehicle_info(g_api->context, c.veh, &info) != KEROSENE_OK || !info.exists) {
        c.exists = false;
        return;
    }
    c.exists = true;
    c.pos = info.pos;
    c.speed = info.speed;
    c.driverOk = false;
    if (handleValid(info.driver)) {
        KeroPedInfoV1 ped{};
        ped.size = sizeof ped;
        c.driverOk = hostPedInfo(info.driver, &ped) == KEROSENE_OK && ped.alive;
    }
    // 0.4.1: re-read the goal on every watch so follow mode moves the fight, but refuse a >150 m jump.
    // 0.5.2: a jump that persists for 2 checks or 6 s is a real move/teleport, so re-adopt the new goal.
    const KeroVec3 ng = carGoal(c.faction);
    // 0.5.3 (field evidence C): if the player teleported and the new goal is more than 3x radius away from the
    // car, do not chase it: unload the crew here (the car becomes cover and the cover cap retires it) and let the
    // relocate pass reclaim the freed fighters near the player.
    if (c.state == CAR_DRIVE && dist3(c.pos, ng) > 3.f * float(g_radius)) {
        logf(KEROSENE_LOG_INFO, "car %d: goal %.0f m away (> 3x radius %d m), unloading crew instead of chasing",
             c.index, double(dist3(c.pos, ng)), g_radius);
        abandonCar(c, "goal too far");
        return;
    }
    if (c.hasGoal && dist3(ng, c.goal) > kCarGoalJump) {
        if (c.goalJumpChecks == 0) c.goalJumpSince = g_elapsed;
        ++c.goalJumpChecks;
        if (c.goalJumpChecks >= 2 || g_elapsed - c.goalJumpSince >= 6.0) {
            logf(KEROSENE_LOG_INFO, "car %d: goal moved (%.0f m), re-targeting", c.index,
                 double(dist3(ng, c.goal)));
            c.goal = ng;
            c.hasGoal = true;
            c.jumpLogged = false;
            c.goalJumpChecks = 0;
            c.goalJumpSince = 0.0;
            if (c.state == CAR_DRIVE) {
                c.stageTimer = kCarStageEvery;  // re-stage toward the new goal on the next watch
                issueCarDrive(c, c.goal);
            }
        } else if (!c.jumpLogged) {
            c.jumpLogged = true;
            logf(KEROSENE_LOG_WARNING, "car %d: goal jump ignored", c.index);
        }
    } else {
        c.goal = ng;
        c.hasGoal = true;
        c.jumpLogged = false;
        c.goalJumpChecks = 0;
        c.goalJumpSince = 0.0;
    }
    const float dg = dist3(c.pos, c.goal);
    if (dg < c.bestDist) c.bestDist = dg;
}

void endCarDrive(CarRun& c, bool arrived) {
    if (c.state != CAR_DRIVE) return;
    c.state = CAR_UNLOAD;
    c.stateTimer = 0.0;
    if (arrived) ++g_carsArrived;
    else ++g_carsGaveUp;
    logf(KEROSENE_LOG_INFO, "car %d: %s after %.0f s (re-issues %d, best %.0f m)", c.index,
         arrived ? "arrived" : "gave up", c.driveTime, c.reissues,
         c.bestDist < 1e8f ? double(c.bestDist) : 0.0);
    const int32_t n = g_api->vehicle_unload(g_api->context, c.veh, 0);
    if (n < 0) logf(KEROSENE_LOG_WARNING, "car %d: unload refused (%d)", c.index, int(n));
}

void abandonCar(CarRun& c, const char* why) {
    if (c.state == CAR_EMPTY) return;
    logf(KEROSENE_LOG_WARNING, "car %d: %s; the crew leaves the vehicle", c.index, why);
    if (c.exists && handleValid(c.veh)) g_api->vehicle_unload(g_api->context, c.veh, 0);
    convertCarCrew(c);
    c.state = CAR_EMPTY;
    c.emptySeq = ++g_carEmptySeq;
    c.watchTimer = 0.0;
    removeCarBlip(c);
}

// 0.4.1 vehicle accounting: empty "kept as cover" cars are budgeted apart from Max cars alive.
int activeCarCount() {
    int n = 0;
    for (const CarRun& c : g_cars)
        if (c.state != CAR_EMPTY) ++n;
    return n;
}

int coverCarCount() {
    int n = 0;
    for (const CarRun& c : g_cars)
        if (c.state == CAR_EMPTY) ++n;
    return n;
}

bool retireOldestCover(const char* why) {
    int oldest = -1;
    int oldestSeq = 0;
    for (size_t k = 0; k < g_cars.size(); ++k)
        if (g_cars[k].state == CAR_EMPTY && (oldest < 0 || g_cars[k].emptySeq < oldestSeq)) {
            oldest = int(k);
            oldestSeq = g_cars[k].emptySeq;
        }
    if (oldest < 0) return false;
    logf(KEROSENE_LOG_INFO, "car %d: despawned (%s)", g_cars[size_t(oldest)].index, why);
    despawnCar(g_cars[size_t(oldest)], nullptr);
    g_cars.erase(g_cars.begin() + oldest);
    return true;
}

void updateCars(double dt) {
    if (g_cars.empty()) return;
    for (size_t i = 0; i < g_cars.size();) {
        CarRun& c = g_cars[i];
        c.stateTimer += dt;
        if (c.state == CAR_SETTLE) {
            if (c.stateTimer >= kCarSettleSeconds) {
                carWatch(c);
                if (!c.exists) {
                    abandonCar(c, "vehicle gone");
                    ++i;
                    continue;
                }
                if (!c.driverLogged) {
                    c.driverLogged = true;
                    logf(KEROSENE_LOG_INFO, "car %d: driver %s after %.0f s", c.index, c.driverOk ? "ok" : "none",
                         c.stateTimer);
                }
                if (!c.driverOk) {
                    // 0.5.3: the driver died right after spawn. The World API has no seat/driver-set call (only
                    // spawn_vehicle_crew, vehicle_unload, vehicle_info, ped_leave_vehicle), so the next crew member
                    // cannot be put in the seat: log it and unload the living crew to walk the rest of the way.
                    int aliveCrew = 0;
                    for (int k = 0; k < c.crewCount && k < kCarCrewCap; ++k) {
                        if (!handleValid(c.crew[k])) continue;
                        KeroPedInfoV1 pi{};
                        pi.size = sizeof pi;
                        if (hostPedInfo(c.crew[k], &pi) == KEROSENE_OK && pi.alive) ++aliveCrew;
                    }
                    logf(KEROSENE_LOG_INFO,
                         "car %d: no driver after 3 s, %d crew alive; no seat API, unloading to walk", c.index,
                         aliveCrew);
                    abandonCar(c, "driver none after 3 s");
                    ++i;
                    continue;
                }
                c.state = CAR_DRIVE;
                c.stateTimer = 0.0;
                c.watchTimer = kCarWatchSeconds;  // take a reading on the first drive tick
                logf(KEROSENE_LOG_INFO, "car %d: drive (stage %.0f m from the anchor)", c.index,
                     double(dist3(c.target, c.goal)));
                issueCarDrive(c, c.target);
            }
            ++i;
            continue;
        }
        if (c.state == CAR_DRIVE) {
            c.driveTime += dt;
            c.watchTimer += dt;
            c.stageTimer += dt;
            if (c.watchTimer >= kCarWatchSeconds) {
                c.watchTimer = 0.0;
                carWatch(c);
                if (c.state == CAR_EMPTY) {  // 0.5.3: goal too far, crew already unloaded
                    ++i;
                    continue;
                }
                if (!c.exists) {
                    abandonCar(c, "vehicle gone");
                    ++i;
                    continue;
                }
                if (!c.driverOk) {
                    abandonCar(c, "driver down");
                    ++i;
                    continue;
                }
                const float dgoal = dist3(c.pos, c.goal);
                c.arriveLogTimer += kCarWatchSeconds;
                if (c.arriveLogTimer >= 5.0) {
                    c.arriveLogTimer = 0.0;
                    logf(KEROSENE_LOG_INFO, "car %d: arrival %.0f m to goal", c.index, double(dgoal));
                }
                // 60 s give-up is conditional: only when the best distance improved under 10 m in the last 20 s.
                if (c.driveTime - c.checkTime >= 20.0) {
                    c.checkDist = c.bestDist;
                    c.checkTime = c.driveTime;
                }
                // Arrival: 40 m from the anchor, 25 m from the friendly fighter centroid, or stopped within 80 m.
                if (c.speed < 2.f && dgoal <= 80.f) c.slowTimer += kCarWatchSeconds;
                else c.slowTimer = 0.0;
                bool arrived = dgoal <= 40.f;
                KeroVec3 cent{};
                if (!arrived && factionCentroid(c.faction, cent) && dist3(c.pos, cent) <= 25.f) arrived = true;
                if (!arrived && c.slowTimer >= 4.0) arrived = true;
                if (arrived) {
                    endCarDrive(c, true);
                    ++i;
                    continue;
                }
                // 0.5.3: on give-up unload only within 60 m of the goal; otherwise keep driving straight at the goal
                // for one more 30 s window (finalPush) and unload when that window ends.
                if (c.driveTime >= kCarGiveUpSeconds && (c.bestDist - c.checkDist) < 10.f) {
                    if (dgoal <= kCarFinalPushNear) {
                        endCarDrive(c, false);
                        ++i;
                        continue;
                    }
                    if (!c.finalPush) {
                        c.finalPush = true;
                        c.finalPushAt = g_elapsed;
                        c.stageTimer = 0.0;
                        logf(KEROSENE_LOG_INFO,
                             "car %d: gave up %.0f m out; driving straight at the goal for %.0f s more", c.index,
                             double(dgoal), kCarFinalPushSeconds);
                        if (g_elapsed - c.lastStageAt >= kCarStageMinGap) {
                            c.lastStageAt = g_elapsed;
                            c.target = c.goal;
                            issueCarDrive(c, c.goal);
                        }
                        ++i;
                        continue;
                    }
                    if (g_elapsed - c.finalPushAt >= kCarFinalPushSeconds) {
                        endCarDrive(c, false);
                        ++i;
                        continue;
                    }
                }
                // 0.4.1: re-stage every 10 s or once the stage is reached; requestCarStage enforces the 2 s gap.
                if (c.finalPush) {
                    // Straight at the goal, re-issued every 10 s, still at least 2 s apart.
                    if (c.stageTimer >= kCarStageEvery && g_elapsed - c.lastStageAt >= kCarStageMinGap) {
                        c.stageTimer = 0.0;
                        c.lastStageAt = g_elapsed;
                        c.target = c.goal;
                        issueCarDrive(c, c.goal);
                    }
                } else if (!c.planning && (c.stageTimer >= kCarStageEvery || dist3(c.pos, c.target) <= 15.f)) {
                    c.stageTimer = 0.0;
                    requestCarStage(c);
                }
            }
            ++i;
            continue;
        }
        if (c.state == CAR_UNLOAD) {
            if (c.stateTimer >= kCarUnloadSeconds) {
                convertCarCrew(c);
                c.state = CAR_EMPTY;
                c.emptySeq = ++g_carEmptySeq;
                c.watchTimer = 0.0;
                logf(KEROSENE_LOG_INFO, "car %d: empty (kept as cover)", c.index);
            }
            ++i;
            continue;
        }
        // CAR_EMPTY: cover until the war ends, but never more than kCoverCarCap of them.
        c.watchTimer += dt;
        if (c.watchTimer >= 5.0) {
            c.watchTimer = 0.0;
            carWatch(c);
            if (!c.exists) {
                despawnCar(c, nullptr);
                g_cars.erase(g_cars.begin() + long(i));
                continue;
            }
        }
        bool dropped = false;
        if (coverCarCount() > kCoverCarCap) dropped = retireOldestCover("cover cap");
        if (!dropped) ++i;
    }
}

int carCrewPending() {
    int n = std::max(0, g_carReserve.load());
    for (const CarRun& c : g_cars)
        if (!c.crewConverted) n += c.crewCount;
    return n;
}

int airCrewPending() {
    int n = std::max(0, g_airReserve.load());
    for (const AircraftRun& a : g_aircraft) {
        if (!a.crewConverted) n += a.crewCount;
        else if (a.pilotOk && a.crewCount > 0 && handleValid(a.crew[0])) ++n;  // 0.5.13-dev air leave: the living pilot still counts
    }
    return n;
}

// ---- aircraft (0.3.0) ---------------------------------------------------------------------------
KeroHandle nearestEnemyPed(int faction, bool holdout, const KeroVec3& from, KeroVec3* atOut = nullptr) {
    KeroHandle best = KEROSENE_HANDLE_NONE;
    float bestD = 1e9f;
    // 0.5.8 wanted backup: partner factions go for live wanted cops before anything else.
    if (backupAssistActive() && wantedAssistFaction(faction)) {
        for (const Fighter& o : g_fighters) {
            if (!o.alive || o.despawned || !o.wantedCop) continue;
            const float d = dist3(from, o.pos);
            if (d < bestD) {
                bestD = d;
                best = o.h;
                if (atOut) *atOut = o.pos;
            }
        }
        if (handleValid(best)) return best;
    }
    for (const Fighter& o : g_fighters) {
        if (!o.alive || o.despawned || o.allyAssist) continue;
        if (!areEnemiesEx(faction, holdout, o.faction, o.holdout)) continue;
        const float d = dist3(from, o.pos);
        if (d < bestD) {
            bestD = d;
            best = o.h;
            if (atOut) *atOut = o.pos;
        }
    }
    return best;
}

bool enemyCentroid(int faction, KeroVec3& out) {
    KeroVec3 c{};
    int n = 0;
    for (const Fighter& f : g_fighters) {
        if (!f.alive || f.despawned || f.allyAssist) continue;
        // Aircraft of a faction treat it as the main body: during a truce it only circles over police or animals.
        if (!areEnemiesEx(faction, false, f.faction, f.holdout)) continue;
        c.x += f.pos.x;
        c.y += f.pos.y;
        c.z += f.pos.z;
        ++n;
    }
    if (n == 0) return false;
    out.x = c.x / float(n);
    out.y = c.y / float(n);
    out.z = c.z / float(n);
    return true;
}

void airSpawnJob(void* user) {
    AirSpawnCtx* ctx = static_cast<AirSpawnCtx*>(user);
    if (!ctx) return;
    const unsigned epoch = ctx->epoch;
    const auto finish = [ctx] {
        g_airJobs.fetch_sub(1);
        g_airReserve.fetch_sub(kAirCrewWanted);
        delete ctx;
    };
    const auto stale = [epoch] { return g_cancelSpawn || epoch != g_warEpoch.load(); };
    if (stale()) {
        finish();
        return;
    }
    KeroHandle veh{};
    KeroHandle peds[kAirCrewCap]{};
    int32_t made = spawnGenderedAirCrew(ctx->faction, ctx->type, ctx->model, ctx->at, ctx->heading, kAirCrewWanted,
                                        &veh, peds, kAirCrewCap);
    // 0.5.13-dev gear lane: a tier 4 gang armed helicopter that failed to load or spawn is remembered in the session
    // model-fail memo and the wave retries once with the previous gang model (maverick). finish() still releases the
    // job and kAirCrewWanted reserve exactly once on whichever path ends the job.
    if ((made < 0 || !handleValid(veh)) && ctx->fallbackModel != 0 && ctx->fallbackModel != ctx->model &&
        crewModelFailureRetryable(made, &veh)) {
        if (stale()) {
            // 0.5.13-dev repair: the model call can take up to 5 s and the war may have stopped meanwhile; a stale
            // job must not spawn a second aircraft. Release exactly once through finish().
            for (int i = 0; i < kAirCrewCap; ++i)
                if (handleValid(peds[i])) g_api->despawn(g_api->context, peds[i]);
            if (handleValid(veh)) g_api->despawn(g_api->context, veh);
            finish();
            return;
        }
        noteModelBlacklisted(ctx->modelName);
        logf(KEROSENE_LOG_WARNING, "air: %s could not be spawned (%d); falling back to %s", ctx->modelName, int(made),
             ctx->fallbackName);
        ctx->model = ctx->fallbackModel;
        std::snprintf(ctx->modelName, sizeof ctx->modelName, "%s", ctx->fallbackName);
        ctx->fallbackModel = 0;  // one retry only
        ctx->fallbackName[0] = '\0';
        veh = KeroHandle{};
        for (int i = 0; i < kAirCrewCap; ++i) peds[i] = KeroHandle{};
        made = spawnGenderedAirCrew(ctx->faction, ctx->type, ctx->model, ctx->at, ctx->heading, kAirCrewWanted, &veh,
                                    peds, kAirCrewCap);
    }
    if (made < 0 || !handleValid(veh)) {
        logf(KEROSENE_LOG_WARNING, "air: spawn failed (%d)", int(made));
        if (handleValid(veh)) g_api->despawn(g_api->context, veh);
        finish();
        return;
    }
    AirSpawnResult r;
    r.epoch = epoch;
    r.faction = ctx->faction;
    r.type = ctx->type;
    r.veh = veh;
    for (int i = 0; i < kAirCrewCap; ++i) r.crew[i] = peds[i];
    r.crewCount = made > kAirCrewCap ? kAirCrewCap : int(made);
    r.spawnDist = ctx->spawnDist;
    r.altitude = ctx->at.z;
    r.home = ctx->home;
    std::snprintf(r.model, sizeof r.model, "%s", ctx->modelName);
    {
        std::lock_guard<std::mutex> lock(g_airMutex);
        g_airQueue.push_back(r);
    }
    delete ctx;  // the job counters are released when the tick drains the result
}

// 0.5.13 air combat: one place where a seated passenger's attack order is issued (ped_fight, TASK_COMBAT_PED at
// the target ped). Seat firing is enabled separately through ped_vehicle_combat (ABI 1.17, airSetSeatCombat).
bool airOrderPassenger(AircraftRun& a, int c, const KeroHandle& target) {
    const int32_t rc = g_api->ped_fight(g_api->context, a.crew[c], target);
    if (rc == KEROSENE_OK) {
        ++a.attackOrders;
        ++g_airAttackOrders;
        return true;
    }
    ++a.attackFailed;
    ++g_airAttackFailed;
    return false;
}
// Distance from the aircraft to a live enemy ped handle (false when it is gone / no longer an enemy).
bool airEnemyDist(const AircraftRun& a, int c, const KeroHandle& h, float& distOut) {
    for (const Fighter& o : g_fighters) {
        if (!o.alive || o.despawned || o.allyAssist || !sameHandle(o.h, h)) continue;
        if (!areEnemiesEx(a.faction, a.crewHoldout[c], o.faction, o.holdout)) return false;
        distOut = dist3(a.pos, o.pos);
        return true;
    }
    return false;
}
void airIssueCircle(AircraftRun& a) {
    KeroVec3 at{};
    if (!enemyCentroid(a.faction, at)) at = a.pos;
    if (at.z == 0.f) at.z = a.pos.z;
    g_api->air_task(g_api->context, a.veh, KEROSENE_AIR_CIRCLE, at, KEROSENE_HANDLE_NONE, 25.f,
                    kAirCircleRadius, kAirCircleAlt);
    a.taskTimer = 0.0;
}

void airLandingTask(AircraftRun& a) {
    KeroVec3 at{};
    if (a.faction >= 0 && a.faction < g_planCount) at = g_anchor[a.faction];
    else at = a.pos;
    g_api->air_task(g_api->context, a.veh, KEROSENE_AIR_LAND, at, KEROSENE_HANDLE_NONE, 15.f, 0.f, 0.f);
    a.taskTimer = 0.0;
}

// 0.5.13-dev air leave: ground point for the leaving GOTO, far from both the zone centre and the player. It is
// kAirLeaveZoneDist horizontally from the zone centre in the direction away from the player (away from the
// aircraft when the player is at the centre) and, if that is still closer than kAirLeavePlayerDist to the
// player, pushed further along the same ray (the player is behind the zone centre on it, so this only grows).
KeroVec3 airLeavePoint(const KeroVec3& aircraftPos, const KeroVec3* player) {
    KeroVec3 dir{};
    if (player) dir = KeroVec3{g_zoneCentre.x - player->x, g_zoneCentre.y - player->y, 0.f};
    float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
    if (len < 1.f) {
        dir = KeroVec3{aircraftPos.x - g_zoneCentre.x, aircraftPos.y - g_zoneCentre.y, 0.f};
        len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
    }
    if (len < 1.f) {
        dir = KeroVec3{1.f, 0.f, 0.f};
    } else {
        dir.x /= len;
        dir.y /= len;
    }
    float radius = kAirLeaveZoneDist;
    KeroVec3 at{g_zoneCentre.x + dir.x * radius, g_zoneCentre.y + dir.y * radius, g_zoneCentre.z + kAirLeaveAlt};
    if (player) {
        const float dx = at.x - player->x, dy = at.y - player->y;
        const float d = std::sqrt(dx * dx + dy * dy);
        if (d < kAirLeavePlayerDist) {
            radius += kAirLeavePlayerDist - d;
            at.x = g_zoneCentre.x + dir.x * radius;
            at.y = g_zoneCentre.y + dir.y * radius;
        }
    }
    return at;
}

// Re-issue the leaving GOTO (the host KEROSENE_AIR_GOTO path: altitude 0 = host maxHeight 150 / minHeight 40,
// destination 100 m above the zone ground, so the helicopter stays well clear of the low-altitude rule).
void airIssueLeave(AircraftRun& a) {
    KeroVec3 player{};
    const bool havePlayer = g_api->player_pos(g_api->context, &player) == KEROSENE_OK;
    const KeroVec3 at = airLeavePoint(a.pos, havePlayer ? &player : nullptr);
    g_api->air_task(g_api->context, a.veh, KEROSENE_AIR_GOTO, at, KEROSENE_HANDLE_NONE, 30.f, 0.f, 0.f);
    a.taskTimer = 0.0;
}

void airStartLeaving(AircraftRun& a, const char* why) {
    a.state = AIR_LEAVE;
    a.stateTimer = 0.0;
    KeroVec3 player{};
    const bool havePlayer = g_api->player_pos(g_api->context, &player) == KEROSENE_OK;
    const KeroVec3 at = airLeavePoint(a.pos, havePlayer ? &player : nullptr);
    g_api->air_task(g_api->context, a.veh, KEROSENE_AIR_GOTO, at, KEROSENE_HANDLE_NONE, 30.f, 0.f, 0.f);
    a.taskTimer = 0.0;
    const float zoneM = dist3(at, g_zoneCentre);
    logf(KEROSENE_LOG_INFO, "air %d: leaving (%s), GOTO %.0f m from zone, %.0f m from player", a.index, why,
         double(zoneM), havePlayer ? double(dist3(at, player)) : -1.0);
}

bool airSetSeatCombat(KeroHandle ped, int on, int airIndex);  // 0.5.13 ABI 1.17 (defined before drainAircraft)
// 0.5.13 seat guns: state/reset helpers defined after airSetSeatCombat (before drainAircraft).
void resetSeatGun(AircraftRun& a, int c);
void seatGunAbandon(AircraftRun& a, int c);
void rappelAircraftPassengers(AircraftRun& a) {
    for (int i = 1; i < a.crewCount && i < kAirCrewCap; ++i) {
        if (!handleValid(a.crew[i])) continue;
        KeroPedInfoV1 info{};
        info.size = sizeof info;
        if (hostPedInfo(a.crew[i], &info) != KEROSENE_OK || !info.alive) {
            // Dead/vanished passengers never become fighters; free their Kerosene slot here, because the
            // converted aircraft now skips crew despawn and would otherwise leak it.
            resetSeatGun(a, i);
            airSeatMark(a.crew[i], false);  // 0.5.13 review 2: a dead seat passenger is unmarked too
            g_api->despawn(g_api->context, a.crew[i]);
            a.crew[i] = KEROSENE_HANDLE_NONE;
            continue;
        }
        if (g_api->ped_rappel(g_api->context, a.crew[i]) == KEROSENE_OK) ++g_airRappelled;
        // 0.5.13 ABI 1.17: a passenger leaving the aircraft becomes an ordinary fighter: vehicle combat is
        // turned off BEFORE his first ground order (LeaveVehicles stays at the game default for him again).
        // 0.5.13 seat guns: a seat gun candidate trial in flight is abandoned first (queued ahead of his ground
        // loadout item, removing the temporary tracking only), then the seat state is cleared, so the rail
        // below (configureFighter then armOrQueue(f.h, f.type)) gives the normal tracked ground loadout and the
        // late check item can never touch it.
        seatGunAbandon(a, i);
        resetSeatGun(a, i);
        airSeatMark(a.crew[i], false);  // leaving the seat: normal capped, tracked Fighter again
        airSetSeatCombat(a.crew[i], 0, a.index);
        Fighter f{};
        f.spawnKind = 2;  // 0.5.13 review g: creation kind for hostile-probe diagnostics
        f.h = a.crew[i];
        f.faction = a.faction;
        f.type = a.type;
        f.holdout = g_truceActive && g_warPoliceTruce && a.crewHoldout[i];  // 0.5.6: only a live truce keeps a crew holdout
        f.buster = rollingBusterFor(a.faction);  // 0.5.8 vehicle-buster roll
        f.alive = true;
        f.configured = false;
        f.accuracy = randomAccuracy(f.type, &f.accuracyBoosted);
        f.hp = float(info.health);
        f.pos = info.pos;
        configureFighter(f);
        armOrQueue(f.h, f.type);
        if (g_warFiniteAmmo && hasAmmoSet()) f.ammoFinite = true;  // 0.5.5: armed with a finite budget
        g_fighters.push_back(f);
        a.crew[i] = KEROSENE_HANDLE_NONE;  // handed over: never despawned as aircraft crew again
        ++g_spawnedTotal;
    }
    a.crewConverted = true;
}

void despawnAircraft(AircraftRun& a, int* blipsOut, bool lost) {
    if (a.blip > 0) {
        if (hasBlips(g_api)) g_api->blip_remove(g_api->context, a.blip);
        a.blip = 0;
        if (blipsOut) ++*blipsOut;
    }
    // Passengers handed to g_fighters were cleared in rappelAircraftPassengers. Every handle still here (the
    // pilot, plus dead or skipped passengers) is Kerosene-owned and must be freed even after conversion.
    for (int i = 0; i < a.crewCount && i < kAirCrewCap; ++i) {
        // 0.5.13 seat guns: a despawned aircraft clears every seat state; a queued trial item then finds no
        // seated handle (or a gone one) and its result is dropped.
        resetSeatGun(a, i);
        airSeatMark(a.crew[i], false);
        if (handleValid(a.crew[i])) g_api->despawn(g_api->context, a.crew[i]);
    }
    if (handleValid(a.veh)) g_api->despawn(g_api->context, a.veh);
    if (lost) ++g_airLost;
}

// Every stop path includes aircraft: runs, their unconverted crew and blips, plus any spawn still queued.
int cleanupAircraft(int* blipsOut) {
    int n = 0;
    airSeatClear();  // 0.5.13 review 2: no stale seated-passenger marks survive an aircraft cleanup
    if (!g_api) {
        g_aircraft.clear();
        return 0;
    }
    for (AircraftRun& a : g_aircraft) {
        if (handleValid(a.veh)) ++n;
        despawnAircraft(a, blipsOut, false);
    }
    g_aircraft.clear();
    std::vector<AirSpawnResult> queued;
    {
        std::lock_guard<std::mutex> lock(g_airMutex);
        queued.swap(g_airQueue);
    }
    for (AirSpawnResult& r : queued) {
        g_airJobs.fetch_sub(1);
        g_airReserve.fetch_sub(kAirCrewWanted);
        if (handleValid(r.veh)) {
            g_api->despawn(g_api->context, r.veh);
            ++n;
        }
        for (int i = 0; i < kAirCrewCap; ++i)
            if (handleValid(r.crew[i])) g_api->despawn(g_api->context, r.crew[i]);
    }
    return n;
}

// 0.5.13 ABI 1.17: turn vehicle combat on/off for an aircraft passenger (ped_vehicle_combat: DoDrivebys +
// UseVehicle on, LeaveVehicles off; merges with ped_combat_style). NEVER called for the pilot (index 0), so his
// flight task is not disturbed. Firing from a helicopter seat is unverified in game. Gated with KEROSENE_API_HAS:
// a host without the call (or a failure) is logged once per war and passengers keep plain ped_fight orders.
bool airSetSeatCombat(KeroHandle ped, int on, int airIndex) {
    if (!handleValid(ped) || !g_api) return false;
    if (!KEROSENE_API_HAS(g_api, ped_vehicle_combat) || !g_api->ped_vehicle_combat) {
        if (!g_airSeatCombatMissingLogged) {
            g_airSeatCombatMissingLogged = true;
            logLine(KEROSENE_LOG_WARNING, "air: this Kerosene has no ped_vehicle_combat (ABI 1.17); passengers keep ped_fight only (firing from the seat unverified)");
        }
        return false;
    }
    const int32_t rc = g_api->ped_vehicle_combat(g_api->context, ped, on ? 1 : 0);
    if (rc == KEROSENE_OK) return true;
    ++g_airSeatCombatFailed;
    if (!g_airSeatCombatFailLogged) {
        g_airSeatCombatFailLogged = true;
        logf(KEROSENE_LOG_WARNING, "air %d: ped_vehicle_combat(%s) failed rc %d; the passenger keeps ped_fight (firing from the seat unverified)",
             airIndex, on ? "on" : "off", int(rc));
    }
    return false;
}
// ---- 0.5.13 seat guns (UI side) ----------------------------------------------------------------
// A seated aircraft passenger (never the pilot) first tries a stronger gun than the seat's normal weapon:
// kSeatGunCandidates at the current tier (the M350 LMG first, then the two rifles), each tried at most once per
// passenger, then the normal seat gun (today's T2-capped aircrew
// arm item) as the fallback. One deadline per passenger (kSeatGunTimeoutS from drain) covers the whole walk.
// Each candidate is given and temporarily tracked by the worker (ARM_SEAT_TRY), read after kSeatGunSettleS and,
// if that read is not "held", re-equipped once and read again kSeatGunReequipReadS later (ARM_SEAT_CHECK), then
// untracked again; the verdict comes back as a SeatGunResult tagged with the seat's trial token. A gun refused
// by two different AIRCRAFT (session-unique aircraft serial) is remembered for the session in
// g_seatGunRefusedHashes (air seats only: the shared ground weapon blacklist and give-failure counters are never
// touched). State lives on the AircraftRun seat.
void resetSeatGun(AircraftRun& a, int c) {
    if (c < 0 || c >= kAirCrewCap) return;
    a.seatGunPhase[c] = SEAT_GUN_NONE;
    a.seatGunHash[c] = 0;
    a.seatGunDeadline[c] = 0.0;
    a.seatGunTrial[c] = 0;
}
// A passenger's trial has to be abandoned while its tracking may still be in the tracker: either the walk
// timeout fired (the passenger is still seated; the abandon item is queued ahead of the fallback give) or he is
// leaving the seat (rappel conversion; the abandon item is queued ahead of the ground loadout item). The item
// removes only an entry whose tracked hash is the trial's candidate hash. No result: the result for a timeout
// fails the trial token, and the seat state is cleared on rappel.
void seatGunAbandon(AircraftRun& a, int c) {
    if (c < 0 || c >= kAirCrewCap) return;
    if (a.seatGunPhase[c] == SEAT_GUN_TRIAL && a.seatGunHash[c] && handleValid(a.crew[c])) {
        ArmItem it;
        it.h = a.crew[c];
        it.type = a.type;
        it.kind = ARM_SEAT_ABANDON;
        it.gunHash = a.seatGunHash[c];
        it.seatTrial = a.seatGunTrial[c];
        pushArmItem(it);
    }
}
bool seatGunPassengerAlive(const KeroHandle& h) {
    if (!g_api || !handleValid(h)) return false;
    KeroPedInfoV1 pi{};
    pi.size = sizeof pi;
    return hostPedInfo(h, &pi) == KEROSENE_OK && pi.alive != 0;
}
bool seatGunRefusedHash(uint32_t hash) {
    for (uint32_t x : g_seatGunRefusedHashes)
        if (x == hash) return true;
    return false;
}
// A trial needs ped_give_weapon (the candidate give), ped_ammo_get (the in-hand read) and ped_ammo_set (the
// temporary FINITE-only tracking and its removal). An old host lacking any of them keeps the normal seat gun.
bool seatGunTrialAvailable() {
    return hasGiveWeapon() && hasAmmoGet() && hasAmmoSet();
}
// Escalation tier the seat gun is built on (the same base armItemTier uses before the T2 aircrew cap).
int seatGunTier() { return std::max(0, fallbackGiveTier()); }
int seatGunCandidateIndex(uint32_t hash) {
    for (int i = 0; i < kSeatGunCandidateCount; ++i)
        if (kSeatGunCandidates[i].hash == hash) return i;
    return -1;
}
// Hand the passenger the normal seat gun once (today's aircrew arm item: armItemTier caps it at T2, so it is
// the usual seat weapon and never a launcher) and end this seat's candidate walk.
void seatGunQueueFallback(AircraftRun& a, int c, const char* why) {
    a.seatGunPhase[c] = SEAT_GUN_DONE;
    a.seatGunHash[c] = 0;
    ++g_seatGunFallback;
    if (a.crewConverted) return;
    logf(KEROSENE_LOG_INFO, "air %d: seat %d seat gun: normal seat gun (%s)", a.index, c, why);
    armOrQueue(a.crew[c], a.type, true);
}
// Queue the next candidate from candidate index fromIdx on (skipping guns the seat refused this session), or
// the normal seat gun when none is left. fromIdx only moves forward, so each candidate is queued at most once
// per passenger. A candidate that cannot be queued ends the walk with the normal seat gun.
void seatGunNextCandidate(AircraftRun& a, int c, int fromIdx, const char* why) {
    if (a.crewConverted) {
        a.seatGunPhase[c] = SEAT_GUN_DONE;
        a.seatGunHash[c] = 0;
        return;
    }
    const int tier = seatGunTier();
    for (int i = std::max(0, fromIdx); i < kSeatGunCandidateCount; ++i) {
        const SeatGunCandidate& cand = kSeatGunCandidates[i];
        if (cand.minTier > tier) continue;
        if (seatGunRefusedHash(cand.hash)) {
            ++g_seatGunSkipped;
            continue;
        }
        ArmItem it;
        it.h = a.crew[c];
        it.type = a.type;
        it.kind = ARM_SEAT_TRY;
        it.gunHash = cand.hash;
        unsigned trial = ++g_seatGunTrialSerial;
        if (!trial) trial = ++g_seatGunTrialSerial;  // 0 is the "no trial" token
        it.seatTrial = trial;
        it.expiresAt = a.seatGunDeadline[c];
        if (!pushArmItem(it)) break;
        a.seatGunPhase[c] = SEAT_GUN_TRIAL;
        a.seatGunHash[c] = cand.hash;
        a.seatGunTrial[c] = trial;
        return;
    }
    seatGunQueueFallback(a, c, why);
}
// Start a passenger's seat gun at drain: the candidate walk when a trial can be verified, else the normal seat
// gun directly (old host lacking the calls). One deadline covers the whole walk of this passenger.
void startSeatGun(AircraftRun& a, int c) {
    if (!seatGunTrialAvailable()) {
        a.seatGunPhase[c] = SEAT_GUN_DONE;
        armOrQueue(a.crew[c], a.type, true);
        return;
    }
    a.seatGunDeadline[c] = steadyNowSeconds() + kSeatGunTimeoutS;
    seatGunNextCandidate(a, c, 0, "no seat gun candidate at this tier");
}
// Apply the worker's in-hand verdicts for the seat gun trials. A verdict for a seat whose trial is no longer in
// flight, another handle, another war or after a stop is dropped without touching any handle.
void applySeatGunResults() {
    std::vector<SeatGunResult> results;
    {
        std::lock_guard<std::mutex> lock(g_seatGunResultMutex);
        if (g_seatGunResults.empty()) return;
        results.swap(g_seatGunResults);
    }
    const unsigned epoch = g_warEpoch.load();
    for (const SeatGunResult& r : results) {
        if (r.epoch != epoch || g_cancelSpawn || !g_warActive) continue;
        for (AircraftRun& a : g_aircraft) {
            bool found = false;
            for (int c = 1; c < a.crewCount && c < kAirCrewCap; ++c) {
                if (a.seatGunPhase[c] != SEAT_GUN_TRIAL || !sameHandle(a.crew[c], r.h)) continue;
                if (a.seatGunHash[c] != r.hash || a.seatGunTrial[c] != r.trial) continue;
                found = true;
                const int cand = seatGunCandidateIndex(r.hash);
                const char* name = cand >= 0 ? kSeatGunCandidates[cand].name : "?";
                const char* heldText =
                    r.verdict == SEAT_VERDICT_HELD ? "yes" : r.verdict == SEAT_VERDICT_REFUSED ? "no" : "unknown";
                // read rc A then B = first held read after the settle, then the read after the one re-equip
                // (-1 = not taken); re-equip rc -1 = not attempted.
                logf(KEROSENE_LOG_INFO,
                     "air %d: seat %d seat gun %s (%08X): held %s (read rc %d then %d, re-equip rc %d, give rc %d, track rc %d)",
                     a.index, c, name, unsigned(r.hash), heldText, int(r.read1Rc), int(r.read2Rc), int(r.reequipRc),
                     int(r.giveRc), int(r.trackRc));
                if (r.verdict == SEAT_VERDICT_HELD) {
                    if (cand >= 0) ++g_seatGunHeld[cand];
                    a.seatGunPhase[c] = SEAT_GUN_DONE;  // keep this gun; the worker already untracked it
                    a.seatGunHash[c] = 0;
                } else if (!seatGunPassengerAlive(a.crew[c])) {
                    // dead/gone mid-trial: clear the seat, never queue a gun for a dead handle
                    a.seatGunPhase[c] = SEAT_GUN_DONE;
                    a.seatGunHash[c] = 0;
                } else if (r.verdict == SEAT_VERDICT_REFUSED) {
                    if (cand >= 0) {
                        ++g_seatGunRefused[cand];
                        // Session memory needs refusals from two DIFFERENT AIRCRAFT: two passengers of one
                        // helicopter are the same aircraft and one aircraft's read can be unlucky. This
                        // aircraft's first refusal only moves this passenger on to the next candidate.
                        const unsigned aircraft = a.seatGunAircraft;
                        bool known = false;
                        for (const auto& x : g_seatGunRefusals)
                            if (x.first == r.hash && x.second == aircraft) known = true;
                        if (!known && !seatGunRefusedHash(r.hash)) {
                            g_seatGunRefusals.emplace_back(r.hash, aircraft);
                            int aircraftCount = 0;
                            for (const auto& x : g_seatGunRefusals)
                                if (x.first == r.hash) ++aircraftCount;
                            if (aircraftCount >= 2) {
                                g_seatGunRefusedHashes.push_back(r.hash);
                                logf(KEROSENE_LOG_INFO,
                                     "air %d: seat %d seat gun %s (%08X) refused by %d different aircraft this session; later aircraft will skip it",
                                     a.index, c, name, unsigned(r.hash), aircraftCount);
                            }
                        }
                    }
                    seatGunNextCandidate(a, c, cand + 1, "every candidate refused or unknown");
                } else {
                    // inconclusive (give failed, no temporary tracking, no held value twice, tracker gone):
                    // never condemns the gun and is never remembered
                    ++g_seatGunUnknown;
                    seatGunNextCandidate(a, c, cand + 1, "every candidate refused or unknown");
                }
                break;
            }
            if (found) break;
        }
    }
}

void drainAircraft() {
    std::vector<AirSpawnResult> spawned;
    {
        std::lock_guard<std::mutex> lock(g_airMutex);
        if (!g_airQueue.empty()) spawned.swap(g_airQueue);
    }
    const unsigned epoch = g_warEpoch.load();
    for (AirSpawnResult& r : spawned) {
        g_airJobs.fetch_sub(1);
        g_airReserve.fetch_sub(kAirCrewWanted);
        if (!g_warActive || g_cancelSpawn || r.epoch != epoch) {
            if (handleValid(r.veh)) g_api->despawn(g_api->context, r.veh);
            for (int i = 0; i < kAirCrewCap; ++i)
                if (handleValid(r.crew[i])) g_api->despawn(g_api->context, r.crew[i]);
            continue;
        }
        AircraftRun a;
        a.index = ++g_airSerial;
        a.seatGunAircraft = ++g_seatGunAircraftSerial;  // session-unique: a.index restarts every war
        a.faction = r.faction;
        a.type = r.type;
        a.veh = r.veh;
        for (int i = 0; i < kAirCrewCap; ++i) a.crew[i] = r.crew[i];
        a.crewCount = r.crewCount;
        a.state = AIR_FLY;
        a.spawnDist = r.spawnDist;
        a.altitude = r.altitude;
        a.dist = r.spawnDist;
        a.pos = r.home;
        std::snprintf(a.model, sizeof a.model, "%s", r.model);
        for (int i = 0; i < a.crewCount && i < kAirCrewCap; ++i) {
            if (!handleValid(a.crew[i])) continue;
            // 0.5.6 police truce: gang aircrew joining during a truce roll the holdout chance once here.
            a.crewHoldout[i] = g_truceActive && isPartnerFaction(a.faction) && truceRollHoldout();
            const uint32_t side = fighterSideFor(a.faction, a.crewHoldout[i]);
            if (side) g_api->ped_set_side(g_api->context, a.crew[i], side);
            g_api->ped_combat_style(g_api->context, a.crew[i], combatPreset());
            // 0.5.13 ABI 1.17: passengers (not the pilot) get vehicle combat on, after side and combat style, so
            // the game enables DoDrivebys + UseVehicle for them; firing from the seat is unverified in game.
            if (i >= 1) {
                airSeatMark(a.crew[i], true);  // seated: uncapped ammo after every arm step (review 1)
                a.crewSeatCombat[i] = airSetSeatCombat(a.crew[i], 1, a.index);  // every passenger, right at drain
            }
            if (hasPedAccuracy()) g_api->ped_accuracy(g_api->context, a.crew[i], randomAccuracy(a.type));
            if (i >= 1) startSeatGun(a, i);  // 0.5.13 seat guns: better gun if the seat takes it, else the normal one
            else armOrQueue(a.crew[i], a.type, true);  // pilot unchanged: today's aircrew arm item
            // 0.5.13 air combat: initial passenger order times are staggered (was: every passenger every tick).
            a.crewOrderAt[i] = 0.25 * double(i);
        }
        ++g_airSent;
        logf(KEROSENE_LOG_INFO, "air %d (%s, faction %d) spawned at %.0f m, alt %.0f m", a.index, a.model,
             a.faction, double(a.spawnDist), double(a.altitude));
        {
            // 0.5.13-dev repair: evidence of how many spawned crew are really in the aircraft (one ped_info per
            // crew member, once per drained aircraft; an unseated passenger starts at the spawn altitude).
            int seated = 0;
            for (int i = 0; i < a.crewCount && i < kAirCrewCap; ++i) {
                if (!handleValid(a.crew[i])) continue;
                KeroPedInfoV1 pi{};
                pi.size = sizeof pi;
                if (hostPedInfo(a.crew[i], &pi) == KEROSENE_OK && pi.in_vehicle &&
                    sameHandle(pi.vehicle, a.veh))
                    ++seated;
            }
            logf(KEROSENE_LOG_INFO, "air %d (%s): %d of %d crew seated", a.index, a.model, seated, a.crewCount);
        }
        g_aircraft.push_back(a);
    }
}

void updateAircraft(double dt) {
    // 0.5.13 seat guns: worker in-hand verdicts for the passenger seat gun trials, before the order pass.
    applySeatGunResults();
    int watchUsed = 0;  // aircraft driver checks drawn from the shared budget this tick (P0, cap 2)
    int crewReads = 0;  // aircraft crew reads drawn from the shared budget this tick (P3, cap 1; staggers aircraft)
    for (size_t i = 0; i < g_aircraft.size();) {
        AircraftRun& a = g_aircraft[i];
        a.stateTimer += dt;
        a.taskTimer += dt;
        a.watchTimer += dt;
        bool remove = false;
        bool vehicleGone = false;  // 0.5.3: vehicle despawned/destroyed vs pilot death vs low-altitude removal
        bool pilotDead = false;
        // 0.5.13-dev perf spread: the 1 Hz watch spends one budgeted ped_info for the driver (none when the
        // vehicle is gone or has no valid driver). If the shared budget is somehow empty the watch simply
        // retries on the next tick (watchTimer is not reset), so driver-loss detection is never skipped.
        if (a.watchTimer >= 1.0 && watchUsed < kAircraftWatchBudgetPerTick && g_pedInfoBudgetLeft > 0) {
            ++watchUsed;
            a.watchTimer = 0.0;
            KeroVehicleInfoV1 info{};
            info.size = sizeof info;
            if (g_api->vehicle_info(g_api->context, a.veh, &info) != KEROSENE_OK || !info.exists) {
                remove = true;
                vehicleGone = true;
            } else {
                a.exists = true;
                a.pos = info.pos;
                a.dist = dist3(info.pos, g_zoneCentre);
                if (a.state == AIR_LEAVE) {  // 0.5.13-dev air leave: 1 Hz distance from the player for the removal check
                    KeroVec3 pp{};
                    a.playerDist = g_api->player_pos(g_api->context, &pp) == KEROSENE_OK ? dist3(info.pos, pp) : -1.f;
                }
                const float h = g_api->entity_height_above_ground(g_api->context, a.veh);
                a.altitude = h;
                a.pilotOk = false;
                if (handleValid(info.driver)) {
                    KeroPedInfoV1 ped{};
                    ped.size = sizeof ped;
                    pedInfoBudgetTake();
                    a.pilotOk = hostPedInfo(info.driver, &ped) == KEROSENE_OK && ped.alive;
                }
                if (!a.pilotLogged) {
                    a.pilotLogged = true;
                    logf(KEROSENE_LOG_INFO, "air %d: pilot %s", a.index, a.pilotOk ? "ok" : "dead");
                }
                if (!a.pilotOk) {
                    remove = true;  // lost
                    pilotDead = true;
                }
                if (!remove && a.state != AIR_LAND && a.state != AIR_RAPPEL && a.state != AIR_LEAVE && h >= 0.f &&
                    h < 2.f) {
                    a.lowTimer += 1.0;
                    if (a.lowTimer >= kAirLowSeconds) remove = true;
                } else {
                    a.lowTimer = 0.0;
                }
            }
        }
        if (remove) {
            // 0.5.3: one "air N lost" line per aircraft, and the wording says when AA gunners were on it. The
            // anti-air pass no longer logs or counts a lost aircraft itself (it only logs "left the AA range").
            const bool destroyed = vehicleGone || pilotDead;
            const bool shotDown = destroyed && aaAssignedTo(a.index);
            if (shotDown) {
                ++g_aaDowned;
                logf(KEROSENE_LOG_INFO, "air %d lost (shot down)", a.index);
            } else if (destroyed) {
                logf(KEROSENE_LOG_INFO, "air %d lost (destroyed)", a.index);
            } else {
                logf(KEROSENE_LOG_INFO, "air %d: lost (low altitude, pilot %s, alt %.0f m)", a.index,
                     a.pilotOk ? "ok" : "dead", double(a.altitude));
            }
            despawnAircraft(a, nullptr, true);
            g_aircraft.erase(g_aircraft.begin() + long(i));
            continue;
        }
        if (a.state == AIR_FLY) {
            if (g_escAirMode == 1) {
                airLandingTask(a);
                a.state = AIR_LAND;
            } else {
                airIssueCircle(a);
                a.state = AIR_CIRCLE;
            }
            a.stateTimer = 0.0;
        } else if (a.state == AIR_LAND) {
            if (a.taskTimer >= kAirTaskSeconds) airLandingTask(a);
            const bool low = a.altitude >= 0.f && a.altitude < 40.f;
            if (low || a.stateTimer >= kAirLandSeconds) {
                rappelAircraftPassengers(a);
                a.stateTimer = 0.0;
                logf(KEROSENE_LOG_INFO, "air %d: rappelled %d passenger(s) at %.0f m", a.index,
                     a.crewCount > 0 ? a.crewCount - 1 : 0, double(a.altitude));
                airStartLeaving(a, "passengers dropped");  // 0.5.13-dev air leave: no more circling in the way
            }
        } else if (a.state == AIR_CIRCLE) {
            if (a.taskTimer >= kAirTaskSeconds) airIssueCircle(a);
            // 0.5.13 air combat: keep one target per passenger and re-order only when it is gone / no longer an
            // enemy, a clearly closer enemy exists (early swap, at least 1 s after the last order), or the
            // staggered kAirOrderRefreshS interval elapsed. Previously ped_fight ran for every passenger on every
            // tick, restarting TASK_COMBAT_PED before anyone fired.
            // 0.5.13-dev perf spread: one rotating passenger ped_info read at a time, credit dt*4 capped at 1
            // (about 4 reads/s per aircraft, round robin over the passenger seats, staggered per aircraft), drawn
            // from the shared budget. The 10 s combat log reads the cached ARMED / IN_COMBAT flags of the latest
            // read instead of re-reading every seat.
            if (a.crewCount > 1) {
                a.crewCredit += dt * 4.0;
                if (a.crewCredit > 1.0) a.crewCredit = 1.0;
            } else {
                a.crewCredit = 0.0;
            }
            while (a.crewCredit >= 1.0 && g_pedInfoBudgetLeft > 0 && crewReads < kAircraftCrewBudgetPerTick) {
                const int seats = a.crewCount < kAirCrewCap ? a.crewCount : kAirCrewCap;
                if (seats <= 1) {
                    a.crewCredit = 0.0;
                    break;
                }
                int c = -1;
                for (int k = 0; k < seats - 1; ++k) {
                    const int cand = 1 + ((a.crewCursor - 1 + k) % (seats - 1));
                    if (handleValid(a.crew[cand])) {
                        c = cand;
                        break;
                    }
                }
                if (c < 0) {
                    a.crewCredit = 0.0;
                    break;
                }
                a.crewCursor = 1 + (c % (seats - 1));
                if (!pedInfoBudgetTake()) break;
                --a.crewCredit;
                ++crewReads;
                // 0.5.13 review 3/5: dead/gone passengers are skipped (no order, no failed count); a failed
                // ped_info read issues nothing this pass (unknown state).
                KeroPedInfoV1 cpi{};
                cpi.size = sizeof cpi;
                if (hostPedInfo(a.crew[c], &cpi) != KEROSENE_OK) continue;
                const bool alive = cpi.alive != 0;
                a.crewAliveOk[c] = true;  // 0.5.13-dev air leave: last successful passenger alive read
                a.crewAlive[c] = alive;
                a.crewArmed[c] = alive && (cpi.flags & KEROSENE_PEDFLAG_ARMED) != 0;
                a.crewInCombat[c] = alive && (cpi.flags & KEROSENE_PEDFLAG_IN_COMBAT) != 0;
                if (!alive) continue;
                const bool inCombat = (cpi.flags & KEROSENE_PEDFLAG_IN_COMBAT) != 0;
                float nearDist = 1e9f;
                KeroHandle near = nearestEnemyPed(a.faction, a.crewHoldout[c], a.pos, nullptr);
                if (handleValid(near)) {
                    for (const Fighter& o : g_fighters) {
                        if (o.alive && !o.despawned && !o.allyAssist && sameHandle(o.h, near)) {
                            nearDist = dist3(a.pos, o.pos);
                            break;
                        }
                    }
                }
                const double now = g_elapsed;
                KeroHandle& cur = a.crewTarget[c];
                float curDist = 1e9f;
                bool curOk = false;
                if (handleValid(cur)) curOk = airEnemyDist(a, c, cur, curDist);
                if (!curOk) { cur = KEROSENE_HANDLE_NONE; a.crewOrderAt[c] = 0.0; }
                const bool sinceLastOk = now - a.crewLastOrderAt[c] >= kAirOrderRefreshS;
                bool order = false;
                if (handleValid(near)) {
                    if (!curOk) {
                        order = true;  // no target yet / old one gone: new order at once
                    } else if (!sameHandle(near, cur)) {
                        // changed target: the closer-by-12 m switch at most once per kAirOrderRefreshS, otherwise a
                        // different nearest is taken on the staggered refresh
                        if (nearDist + kAirCloserSwap < curDist) {
                            if (sinceLastOk) order = true;
                        } else if (now >= a.crewOrderAt[c]) {
                            order = true;
                        }
                    } else if (!inCombat && now >= a.crewOrderAt[c]) {
                        order = true;  // unchanged target: only re-order when he is NOT in combat and 4 s passed
                    } else if (inCombat && now >= a.crewLastOrderAt[c] + kAirCombatRefreshS + 0.35 * double(c)) {
                        order = true;  // 0.5.13 review 5: in combat on an unchanged target, re-order after 15 s (staggered)
                    }
                }
                if (!order) continue;
                const KeroHandle tgt = handleValid(near) ? near : cur;
                if (!handleValid(tgt)) continue;
                airOrderPassenger(a, c, tgt);
                cur = tgt;
                a.crewLastOrderAt[c] = now;
                a.crewOrderAt[c] = now + kAirOrderRefreshS + 0.35 * double(c);  // stagger per passenger
                a.crewTargetDist[c] = nearDist;
            }
            // Rate-limited per-aircraft combat log: target, distance, orders/failed, crew armed / in combat
            // (cached from the staggered passenger reads, no extra ped_info).
            if (g_elapsed - a.airLogAt >= 10.0) {
                a.airLogAt = g_elapsed;
                int armed = 0, inCombat = 0;
                for (int c = 1; c < a.crewCount && c < kAirCrewCap; ++c) {
                    if (!handleValid(a.crew[c])) continue;
                    if (a.crewArmed[c]) ++armed;
                    if (a.crewInCombat[c]) ++inCombat;
                }
                const KeroHandle t0 = a.crewCount > 1 ? a.crewTarget[1] : KeroHandle{};
                logf(KEROSENE_LOG_INFO,
                     "air %d combat: target %s, dist %.0f m, orders %d/%d failed (war %d/%d), crew armed %d, in combat %d, alt %.0f m",
                     a.index, handleValid(t0) ? "yes" : "none", double(a.crewTargetDist[1]),
                     a.attackOrders, a.attackFailed, g_airAttackOrders, g_airAttackFailed, armed, inCombat,
                     double(a.altitude));
            }
            // 0.5.13-dev air leave: Circle & shoot with no living passenger left can no longer fight. Leave only
            // once every passenger seat is a successful alive read (dead) or its handle is gone, no seat gun trial
            // is still being set up, and that has held for the grace period (not from one failed read; failed
            // reads change nothing above). rappelAircraftPassengers on an all-dead/gone crew only frees their
            // slots and seat state (no living passenger to rappel), then the aircraft flies off.
            if (!a.crewConverted && a.crewCount > 1) {
                bool allDead = true;
                for (int c = 1; c < a.crewCount && c < kAirCrewCap && allDead; ++c) {
                    if (handleValid(a.crew[c]) && !(a.crewAliveOk[c] && !a.crewAlive[c])) allDead = false;
                    if (a.seatGunPhase[c] == SEAT_GUN_TRIAL) allDead = false;
                }
                if (allDead) a.emptyTimer += dt; else a.emptyTimer = 0.0;
                if (allDead && a.emptyTimer >= kAirEmptyGraceS) {
                    rappelAircraftPassengers(a);
                    airStartLeaving(a, "no living passenger");
                }
            }
        } else {  // 0.5.13-dev air leave: AIR_LEAVE
            if (a.taskTimer >= kAirLeaveRefreshS) airIssueLeave(a);
            const bool far = a.playerDist >= 0.f && a.playerDist >= kAirLeaveRemoveDist;
            const bool timedOut = a.stateTimer >= kAirLeaveTimeoutS;
            if (far || timedOut) {
                logf(KEROSENE_LOG_INFO, "air %d: left (%s, %.0f m from player, alt %.0f m)", a.index,
                     far ? "far from player" : "timeout",
                     double(a.playerDist >= 0.f ? a.playerDist : -1.f), double(a.altitude));
                despawnAircraft(a, nullptr, false);  // normal leave: neither lost nor downed
                g_aircraft.erase(g_aircraft.begin() + long(i));
                continue;
            }
        }
        // 0.5.13 seat guns: the walk deadline is checked in EVERY state while the passengers are still seated
        // aircrew (flying in, circling, descending), never for a converted or converting seat (the state
        // machine above converts the passengers on landing/rappel and sets crewConverted). The timeout queues
        // the trial abandon AHEAD of the fallback give, so the tracking entry is removed even if the later
        // rappel/despawn finds the seat already DONE; late TRY items are dropped by the worker and any late
        // verdict fails the trial token. No per-tick retry (the fallback marks the seat DONE).
        if (!a.crewConverted && g_pedInfoBudgetLeft > 0) {
            for (int c = 1; c < a.crewCount && c < kAirCrewCap; ++c) {
                if (a.seatGunPhase[c] != SEAT_GUN_TRIAL || steadyNowSeconds() < a.seatGunDeadline[c]) continue;
                // 0.5.13-dev perf spread: the alive check is one ped_info from the shared budget; with none left the
                // deadline retries on the next tick (phase stays TRIAL, steadyNowSeconds keeps growing).
                if (!pedInfoBudgetTake()) break;
                if (!seatGunPassengerAlive(a.crew[c])) continue;  // dead/gone: the check item or despawn cleans up
                logf(KEROSENE_LOG_INFO, "air %d: seat %d seat gun trial %08X got no verdict within %.0f s",
                     a.index, c, unsigned(a.seatGunHash[c]), kSeatGunTimeoutS);
                seatGunAbandon(a, c);
                seatGunQueueFallback(a, c, "trial deadline passed");
            }
        }
        ++i;
    }
}

// ---- transport reinforcements (0.4.0) ------------------------------------------------------------
// Boats, paradrops, plane landings and trains share one wave slot per type. Worker jobs only find places and
// spawn; the tick drives, unloads and turns the crew into ordinary fighters.
enum TransportType { TR_CAR = 0, TR_BOAT = 1, TR_DROP = 2, TR_LAND = 3, TR_TRAIN = 4 };
enum TransportPhase { TP_DRIVE = 0, TP_JUMP, TP_WAIT, TP_UNLOAD, TP_DONE };

constexpr int kTrCrewCap = 4;
constexpr float kBoatWaterMin = 80.f, kBoatWaterMax = 250.f, kBoatShoreMax = 120.f;
constexpr float kDropAlt = 120.f;
// parachute run altitude (80-150)
constexpr float kLandOffset = 700.f;
// plane spawn distance from the runway point
constexpr float kLandAlt = 150.f;
constexpr double kBoatGiveUp = 50.0, kLandGiveUp = 60.0, kTrainGiveUp = 45.0;
constexpr double kTrWatch = 1.0, kTrUnloadSeconds = 2.0, kDropJumpGap = 0.7;

struct TransportRun {
    int index = 0;
    int type = TR_CAR;
    int faction = 0;
    int theme = FT_GANG;
    KeroHandle veh{};
    KeroHandle crew[kTrCrewCap]{};
    int crewCount = 0;
    bool crewConverted = false;
    int phase = TP_DRIVE;
    double timer = 0.0, watchTimer = 0.0, stallTimer = 0.0, jumpTimer = 0.0, logTimer = 0.0;
    int jumped = 0;
    unsigned char crewState[kTrCrewCap] = {};  // 0 in vehicle, 1 jumping, 4 on the ground, 2 converted, 3 dead
    bool crewHoldout[kTrCrewCap] = {};  // 0.5.6 police truce: holdout roll per crew, decided when the crew gets its side
    int jumpsOk = 0;   // 0.5.3: crew that left the plane under a chute (logged once at the end of TP_JUMP)
    int jumpTries = 0;
    KeroVec3 target{};
    KeroVec3 land{};
    KeroVec3 goal{};
    KeroVec3 pos{};
    float speed = 0.f, height = -1.f;
    bool exists = true;
    char model[32] = {};
};

struct TransportSpawnCtx {
    unsigned epoch = 0;
    int type = TR_BOAT;
    int faction = 0;
    int theme = FT_GANG;
    int crew = 2;
    uint64_t model = 0;
    char modelName[32] = {};
    KeroVec3 centre{};
    KeroVec3 anchor{};
    KeroVec3 place{};
    float angle = 0.f;
    uint32_t seed = 1;
};

struct TransportSpawnResult {
    unsigned epoch = 0;
    int type = TR_BOAT;
    int faction = 0;
    int theme = FT_GANG;
    int crew = 0;
    int crewCount = 0;
    bool ok = false;
    KeroHandle veh{};
    KeroHandle peds[kTrCrewCap]{};
    KeroVec3 pos{};
    KeroVec3 target{};
    KeroVec3 land{};
    KeroVec3 goal{};
    char model[32] = {};
    bool boatNoPlace = false;  // 0.5.13 (C): a boat pick failed because there is no water / shore near the zone
};

std::vector<TransportRun> g_transports;
std::vector<TransportSpawnResult> g_trQueue;
std::mutex g_trMutex;
std::atomic<int> g_trJobs{0};
std::atomic<int> g_trTypeJobs[5] = {};
std::atomic<int> g_trReserve{0};
int g_trSerial = 0;
int g_trRotate = 0;
int g_trSent[5] = {}, g_trArrived[5] = {}, g_trUnloaded[5] = {}, g_trGaveUp[5] = {}, g_trFall[5] = {};

// Places are re-read at most once per zone (or every 100 m the zone moves), never per transport.
struct TransportPlaces {
    KeroVec3 centre{};
    bool valid = false;
    unsigned epoch = 0;  // generation stamp: worker results older than the latest war/zone change are discarded
    KeroPlace airports[8]{};
    int airportCount = 0;
    KeroPlace stations[8]{};
    int stationCount = 0;
    KeroPlace marinas[4]{};
    int marinaCount = 0;
};
TransportPlaces g_trPlaces;
// 0.5.13 (C): zone centre where boats last failed for lack of water/shore. pickTransport skips boats while this is
// valid; cleared when the zone moves materially (see updateCarWaves) or at war start.
bool g_boatFailValid = false;
KeroVec3 g_boatFailPos{};

bool hasBoatsApi() {
    return g_api && KEROSENE_API_HAS(g_api, find_water_spawn) && KEROSENE_API_HAS(g_api, find_shore) &&
           KEROSENE_API_HAS(g_api, spawn_boat_crew) && KEROSENE_API_HAS(g_api, boat_drive_to) &&
           KEROSENE_API_HAS(g_api, boat_anchor) && KEROSENE_API_HAS(g_api, vehicle_info) &&
           KEROSENE_API_HAS(g_api, vehicle_unload) && KEROSENE_API_HAS(g_api, despawn);
}
bool hasDropApi() {
    return g_api && hasAircraft() && KEROSENE_API_HAS(g_api, ped_parachute) &&
           KEROSENE_API_HAS(g_api, ped_parachute_state);
}
bool hasPlaneApi() { return hasAircraft() && hasDropApi(); }
bool hasPlacesApi() { return g_api && KEROSENE_API_HAS(g_api, places_near); }

const char* transportName(int type) {
    switch (type) {
        case TR_BOAT: return "boat";
        case TR_DROP: return "paradrop";
        case TR_LAND: return "plane landing";
        case TR_TRAIN: return "train";
        default: return "car";
    }
}

int transportTypeActive(int type) {
    int n = 0;
    for (const TransportRun& r : g_transports)
        if (r.type == type && r.phase != TP_DONE) ++n;
    n += g_trTypeJobs[type].load();
    return n;
}

int transportCrewPending() {
    int n = 0;
    for (const TransportRun& r : g_transports)
        if (!r.crewConverted) n += r.crewCount;
    return n + std::max(0, g_trReserve.load());
}

// 0.5.1: places are rescanned through post_job, only when the zone moved more than 0.5x the radius, and throttled.
// 0.5.2: the worker fills a local copy and publishes it through a pending slot; only the tick thread swaps it into
// g_trPlaces, so readers never see a half-written cache. Every result carries the epoch it was started under.
struct TransportPlacesCtx {
    KeroVec3 centre{};
    unsigned epoch = 0;
};
std::atomic<bool> g_trPlacesBusy{false};
std::atomic<unsigned> g_trPlacesEpoch{1};  // bumped on start/stop and when a new scan must supersede an old one
std::mutex g_trPlacesMutex;
TransportPlaces g_trPending;
std::atomic<bool> g_trPendingReady{false};
KeroVec3 g_trPlacesScanCentre{};
unsigned g_trPlacesScanEpoch = 0;
double g_trPlacesScanAt = -1e9;

void refreshTransportPlacesJob(void* user) {
    TransportPlacesCtx* ctx = static_cast<TransportPlacesCtx*>(user);
    if (!ctx) return;
    const KeroVec3 centre = ctx->centre;
    const unsigned epoch = ctx->epoch;
    delete ctx;
    TransportPlaces local;
    local.centre = centre;
    local.epoch = epoch;
    if (hasPlacesApi()) {
        local.valid = true;
        if (g_trPlaneWaves || g_trDropWaves) {
            const int n = g_api->places_near(g_api->context, KEROSENE_PLACE_AIRPORT, centre, 600.f,
                                            local.airports, 8);
            local.airportCount = clampInt(n, 0, 8);
        }
        if (g_trTrainWaves) {
            const int n = g_api->places_near(g_api->context, KEROSENE_PLACE_STATION, centre, 300.f,
                                            local.stations, 8);
            local.stationCount = clampInt(n, 0, 8);
        }
        if (g_trBoatWaves) {
            const int n = g_api->places_near(g_api->context, KEROSENE_PLACE_MARINA, centre, 400.f,
                                            local.marinas, 4);
            local.marinaCount = clampInt(n, 0, 4);
        }
    }
    {
        std::lock_guard<std::mutex> lock(g_trPlacesMutex);
        g_trPending = local;
        g_trPendingReady = true;
    }
    g_trPlacesBusy = false;
}

// Tick thread: swap in a finished scan if it still belongs to the current war/zone generation.
void publishTransportPlaces() {
    if (!g_trPendingReady.load()) return;
    TransportPlaces ready;
    {
        std::lock_guard<std::mutex> lock(g_trPlacesMutex);
        if (!g_trPendingReady.load()) return;
        ready = g_trPending;
        g_trPendingReady = false;
    }
    if (ready.epoch != g_trPlacesEpoch.load()) return;  // stale: a start/stop or zone move superseded it
    g_trPlaces = ready;
}

void invalidateTransportPlaces() {
    ++g_trPlacesEpoch;
    g_trPlaces.valid = false;
    g_trPlacesScanAt = -1e9;
    g_trPlacesScanEpoch = 0;
}

// 0.5.12: true when any transport kind actually reads the places cache (airports for plane/drop waves, stations
// for trains, marinas for boats); with all of them off the cache is never consulted, so no rescan is needed.
bool transportsUsePlaces() {
    return g_trPlaneWaves || g_trDropWaves || g_trTrainWaves || g_trBoatWaves;
}

void maybeRefreshTransportPlaces() {
    publishTransportPlaces();
    // 0.5.12: the places rescan already runs as a post_job worker (with the g_trPlacesBusy flag) and is only
    // needed when a transport kind that reads places (plane/drop/train/boat) is enabled; the throttle is raised
    // from 2 s to 10 s so a moving zone cannot queue a rescan every few seconds. A new war still invalidates the
    // cache and scans on the first tick. Results and semantics (airports/stations/marinas within their radii) are
    // unchanged.
    if (!transportsUsePlaces()) return;
    if (!hasPlacesApi()) {
        g_trPlaces.valid = false;
        return;
    }
    const float moved = g_trPlaces.valid ? dist3(g_trPlaces.centre, g_zoneCentre) : 0.f;
    const bool needScan = !g_trPlaces.valid || moved > float(g_radius) * 0.5f;
    if (g_trPlacesBusy.load()) {
        // A scan is in flight: if the zone has since moved far from where it was started, retire that result.
        if (needScan && g_trPlacesScanEpoch == g_trPlacesEpoch.load() &&
            dist3(g_trPlacesScanCentre, g_zoneCentre) > float(g_radius) * 0.5f)
            ++g_trPlacesEpoch;
        return;
    }
    if (!needScan) return;
    if (g_elapsed - g_trPlacesScanAt < 10.0) return;  // 0.5.12: throttle rescans (was 2 s)
    g_trPlacesScanAt = g_elapsed;
    TransportPlacesCtx* ctx = new TransportPlacesCtx;
    ctx->centre = g_zoneCentre;
    ctx->epoch = ++g_trPlacesEpoch;
    g_trPlacesScanCentre = g_zoneCentre;
    g_trPlacesScanEpoch = ctx->epoch;
    g_trPlacesBusy = true;
    if (g_api->post_job(g_api->context, "Ped War: transport places", refreshTransportPlacesJob, ctx) != KEROSENE_OK) {
        g_trPlacesBusy = false;
        delete ctx;
    }
}

// Most terrain-appropriate first. Auto takes it half the time, otherwise a car; Mixed rotates through all
// available options including the car.
int pickTransport(int faction, int tier, char* why, size_t whySize) {
    (void)faction;
    std::snprintf(why, whySize, "car");
    if (g_trMode == 1) return TR_CAR;
    int options[5];
    int count = 0;
    int best = TR_CAR;
    int bestScore = -1;
    auto consider = [&](int type, int score) {
        options[count++] = type;
        if (score > bestScore) {
            bestScore = score;
            best = type;
        }
    };
    const bool dropOk = g_trDropWaves && hasDropApi() && (tier >= 3 || !g_escalation);
    const bool landOk = g_trPlaneWaves && hasPlaneApi() && g_trPlaces.airportCount > 0 &&
                        (tier >= 4 || !g_escalation);
    const bool boatOk = g_trBoatWaves && hasBoatsApi() && !g_boatFailValid;  // 0.5.13 (C): not here, boat had no water/shore
    if (boatOk) consider(TR_BOAT, g_trPlaces.marinaCount > 0 ? 2 : 0);
    if (dropOk) consider(TR_DROP, 1);
    if (landOk) consider(TR_LAND, 3);
    // Trains are never an option: the game's train native is unsafe in this build.
    if (count == 0) return TR_CAR;
    if (g_trMode == 2) {
        const int type = options[g_trRotate++ % count];
        std::snprintf(why, whySize, "mixed rotation");
        return type;
    }
    if ((rnd() % 100u) >= 50u) return TR_CAR;
    switch (best) {
        case TR_BOAT: std::snprintf(why, whySize, "marina within 400 m"); break;
        case TR_DROP: std::snprintf(why, whySize, g_escalation ? "tier %d paradrop" : "escalation off", tier); break;
        case TR_LAND: std::snprintf(why, whySize, "airport within 600 m, tier %d", tier); break;
        case TR_TRAIN: std::snprintf(why, whySize, "station within 300 m"); break;
        default: break;
    }
    return best;
}

const char* boatModelName(int theme, int seq) {
    static const char* const kLawBoat = "lurepredator";
    static const char* const kGangBoats[] = {"squalo", "speeder700gt", "dinghy"};
    static const char* const kLocalBoats[] = {"dinghy", "seashark"};
    if (theme == FT_LAW) return kLawBoat;
    if (theme == FT_LOCAL) return kLocalBoats[seq % 2];
    return kGangBoats[seq % 3];
}

uint64_t boatModelKey(const char* name) {
    // Police Lurepredator is catalogued separately in models_default.inc; the plain key is not the police boat.
    if (std::strcmp(name, "lurepredator") == 0) return 0x4788466D317AC90CULL;
    return modelKey(name);
}

// vehicles.txt Planes that seat four or more; dodo stays for parity with the old air path.
const char* const kPlaneModels[] = {"dodo", "shamal", "nimbus"};

// Queue a failed spawn so drainTransports still releases the job, type and crew reservations.
void pushTransportResult(const TransportSpawnResult& r) {
    std::lock_guard<std::mutex> lock(g_trMutex);
    g_trQueue.push_back(r);
}

void transportSpawnJob(void* user) {
    TransportSpawnCtx* ctx = static_cast<TransportSpawnCtx*>(user);
    if (!ctx) return;
    if (g_cancelSpawn || ctx->epoch != g_warEpoch.load()) {
        delete ctx;
        return;
    }
    TransportSpawnResult r;
    r.epoch = ctx->epoch;
    r.type = ctx->type;
    r.faction = ctx->faction;
    r.theme = ctx->theme;
    r.crew = ctx->crew;
    std::snprintf(r.model, sizeof r.model, "%s", ctx->modelName);
    r.goal = ctx->anchor;
    const uint64_t model = ctx->model;
    if (ctx->type == TR_BOAT) {
        KeroSpawnQuery q{};
        q.size = sizeof q;
        q.mode = KEROSENE_SPAWN_WATER;
        q.flags = KEROSENE_SPAWN_OUT_OF_SIGHT;
        q.centre = g_zoneCentre;
        q.min_radius = kBoatWaterMin;
        q.max_radius = kBoatWaterMax;
        q.seed = ctx->seed;
        KeroVec3 water{};
        float heading = 0.f;
        if (g_api->find_water_spawn(g_api->context, &q, &water, &heading) != KEROSENE_OK) {
            logf(KEROSENE_LOG_INFO, "transport boat: no water %.0f-%.0f m from the zone", kBoatWaterMin,
                 kBoatWaterMax);
            r.boatNoPlace = true;  // 0.5.13 (C): UI drain records the zone and tries one other transport
            pushTransportResult(r);
            delete ctx;
            return;
        }
        KeroVec3 land{}, approach{};
        if (g_api->find_shore(g_api->context, g_zoneCentre, water, kBoatShoreMax, &land, &approach) != KEROSENE_OK) {
            logf(KEROSENE_LOG_INFO, "transport boat: no shore within %.0f m of the zone", kBoatShoreMax);
            r.boatNoPlace = true;  // 0.5.13 (C)
            pushTransportResult(r);
            delete ctx;
            return;
        }
        r.pos = water;
        r.target = approach;
        r.land = land;
        int32_t n = spawnGenderedBoatCrew(ctx->faction, ctx->theme, model, water, heading, uint32_t(ctx->crew), &r.veh,
                                          r.peds, uint32_t(kTrCrewCap));
        if (n < 0 || !handleValid(r.veh)) {
            r.veh = KeroHandle{};
            logLine(KEROSENE_LOG_WARNING, "transport boat: spawn failed.");
        } else {
            r.crewCount = clampInt(n, 0, kTrCrewCap);
            r.ok = true;
        }
    } else if (ctx->type == TR_DROP) {
        KeroVec3 at = ctx->anchor;
        at.x += std::cos(ctx->angle) * 220.f;
        at.y += std::sin(ctx->angle) * 220.f;
        at.z = kDropAlt;
        const float heading = ctx->angle + kPi;
        int32_t n = spawnGenderedAirCrew(ctx->faction, ctx->theme, model, at, heading, ctx->crew, &r.veh, r.peds,
                                         kTrCrewCap);
        if (n < 0 || !handleValid(r.veh)) {
            r.veh = KeroHandle{};
            logLine(KEROSENE_LOG_WARNING, "transport paradrop: plane spawn failed.");
        } else {
            r.crewCount = clampInt(n, 0, kTrCrewCap);
            r.pos = at;
            r.target = ctx->anchor;
            r.land = ctx->anchor;
            r.ok = true;
        }
    } else if (ctx->type == TR_LAND) {
        KeroVec3 dir{ctx->place.x - g_zoneCentre.x, ctx->place.y - g_zoneCentre.y, 0.f};
        const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
        if (len > 1.f) {
            dir.x /= len;
            dir.y /= len;
        } else {
            dir.x = 1.f;
            dir.y = 0.f;
        }
        KeroVec3 at = ctx->place;
        at.x -= dir.x * kLandOffset;
        at.y -= dir.y * kLandOffset;
        at.z = kLandAlt;
        const float heading = std::atan2(dir.y, dir.x);
        int32_t n = spawnGenderedAirCrew(ctx->faction, ctx->theme, model, at, heading, ctx->crew, &r.veh, r.peds,
                                         kTrCrewCap);
        if (n < 0 || !handleValid(r.veh)) {
            r.veh = KeroHandle{};
            logLine(KEROSENE_LOG_WARNING, "transport plane: spawn failed.");
        } else {
            r.crewCount = clampInt(n, 0, kTrCrewCap);
            r.pos = at;
            r.target = ctx->place;
            r.land = ctx->place;
            r.ok = true;
        }
    } else if (ctx->type == TR_TRAIN) {
        // Defensive: transport picking never queues a train, and no train spawn API is called.
        r.veh = KeroHandle{};
        logLine(KEROSENE_LOG_WARNING, "transport train: disabled (unsafe in this game build).");
    }
    {
        std::lock_guard<std::mutex> lock(g_trMutex);
        g_trQueue.push_back(r);
    }
    delete ctx;
}

void transportCrewToFighters(TransportRun& t, const KeroVec3& where) {
    if (t.crewConverted) return;
    int added = 0;
    for (int i = 0; i < t.crewCount && i < kTrCrewCap; ++i) {
        // 0.5.3 fix (field evidence B): crewState 2 (landed / jumped and converted) was skipped here after
        // TP_WAIT had already marked it 2, so every paradrop unloaded 0/N and its crew was despawned with the
        // plane. Now only converted (2), dead (3) and still-airborne (1) members are skipped; a crew member
        // whose chute has landed is in state 4 and is converted and counted as a fighter.
        if (!handleValid(t.crew[i])) continue;
        if (t.crewState[i] == 2 || t.crewState[i] == 3 || t.crewState[i] == 1) continue;
        if (t.type == TR_DROP && t.crewState[i] != 4) continue;
        KeroPedInfoV1 info{};
        info.size = sizeof info;
        if (hostPedInfo(t.crew[i], &info) != KEROSENE_OK || !info.alive) {
            if (t.crewState[i] == 1) {
                t.crewState[i] = 3;
                ++g_trFall[t.type];
                logf(KEROSENE_LOG_WARNING, "transport %d (%s): crew %d died before landing", t.index,
                     transportName(t.type), i);
            }
            continue;
        }
        Fighter f{};
        f.spawnKind = 3;  // 0.5.13 review g: creation kind for hostile-probe diagnostics
        f.h = t.crew[i];
        f.faction = t.faction;
        f.type = t.theme;
        f.holdout = g_truceActive && g_warPoliceTruce && t.crewHoldout[i];  // 0.5.6: only a live truce keeps a crew holdout
        f.buster = rollingBusterFor(t.faction);  // 0.5.8 vehicle-buster roll
        f.alive = true;
        f.configured = false;
        f.accuracy = randomAccuracy(f.type, &f.accuracyBoosted);
        f.hp = float(info.health);
        f.pos = info.pos;
        configureFighter(f);
        armOrQueue(f.h, f.type);
        if (g_warFiniteAmmo && hasAmmoSet()) f.ammoFinite = true;  // 0.5.5: armed with a finite budget
        g_fighters.push_back(f);
        t.crewState[i] = 2;  // handed over to the fighter list: never despawned as transport crew again
        ++added;
        ++g_spawnedTotal;
        g_api->ped_go_to(g_api->context, f.h, where, 1.5f);
        const KeroHandle enemy = nearestEnemyPed(t.faction, f.holdout, info.pos);
        if (handleValid(enemy)) g_api->ped_fight(g_api->context, f.h, enemy);
    }
    t.crewConverted = true;
    if (added > 0) ++g_trUnloaded[t.type];
    logf(KEROSENE_LOG_INFO, "transport %d (%s): unloaded %d/%d at the fight", t.index, transportName(t.type), added,
         t.crewCount);
}

void despawnTransport(TransportRun& t) {
    if (!g_api) return;
    // Unconverted crew are despawned with the plane; dead crew (state 3) are despawned even after conversion so
    // their Kerosene world-ped slot is freed (converted live crew are ordinary fighters now).
    for (int i = 0; i < t.crewCount && i < kTrCrewCap; ++i)
        if (handleValid(t.crew[i]) && (!t.crewConverted || t.crewState[i] == 3))
            g_api->despawn(g_api->context, t.crew[i]);
    if (handleValid(t.veh)) g_api->despawn(g_api->context, t.veh);
    t.veh = KeroHandle{};
}

int cleanupTransports() {
    int vehicles = 0;
    if (!g_api) {
        g_transports.clear();
        return 0;
    }
    for (TransportRun& t : g_transports) {
        if (handleValid(t.veh)) ++vehicles;
        despawnTransport(t);
    }
    g_transports.clear();
    std::vector<TransportSpawnResult> queued;
    {
        std::lock_guard<std::mutex> lock(g_trMutex);
        queued.swap(g_trQueue);
    }
    for (TransportSpawnResult& r : queued) {
        std::lock_guard<std::mutex> lock(g_trMutex);
        g_trJobs.fetch_sub(1);
        g_trTypeJobs[r.type].fetch_sub(1);
        g_trReserve.fetch_sub(r.crew);
        if (handleValid(r.veh)) {
            g_api->despawn(g_api->context, r.veh);
            ++vehicles;
        }
        for (int i = 0; i < kTrCrewCap; ++i)
            if (handleValid(r.peds[i])) g_api->despawn(g_api->context, r.peds[i]);
    }
    return vehicles;
}

// 0.5.13 (C): a boat pick failed for lack of water/shore near the zone. Remember where, so pickTransport stops
// choosing boats there until the zone moves materially (or a new war starts), and try ONE other enabled, eligible
// transport for this same faction and wave. It respects every toggle (Car waves off -> no cars), the tier gates
// pickTransport uses, the ped room and the 12-vehicle cap; when nothing qualifies it logs one line. Never loops:
// this posts a single transport, and its own failure is not answered with another fallback.
void postTransportFallback(int faction) {
    if (!g_api || !g_warActive || g_cancelSpawn) return;
    const int cap = g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, worldPedLimit());
    const int room = spawnRoom(cap);  // 0.5.13 review M1: shared formula
    const int tier = factionTier();
    const int totalVeh = totalWorldVehicles();
    const bool vehRoom = totalVeh < kVehicleHardCap;
    int pick = TR_CAR;
    if (faction < 0 || faction >= g_planCount || faction >= kMaxFactions) return;
    if (g_trDropWaves && hasDropApi() && (tier >= 3 || !g_escalation) && transportTypeActive(TR_DROP) < 1 && room >= 2 &&
        vehRoom) {
        pick = TR_DROP;
    } else if (g_trPlaneWaves && hasPlaneApi() && g_trPlaces.airportCount > 0 && (tier >= 4 || !g_escalation) &&
               transportTypeActive(TR_LAND) < 1 && room >= 2 && vehRoom) {
        pick = TR_LAND;
    } else if (g_carWaves && hasCars()) {
        const int maxCars = std::min(g_maxCarsAlive, kCarHardLimit);
        const int activeCars = activeCarCount() + std::max(0, g_carJobs.load());
        int cars = std::min(g_carsPerWave, std::max(0, maxCars - activeCars));
        cars = std::min(cars, room / std::max(1, g_crewPerCar));
        if (cars > 0 && vehRoom) {
            const int type = (faction < g_planCount) ? g_plans[faction].type : FT_GANG;
            const char* fallback = nullptr;
            const char* name = pickCarWaveModel(type, tier, faction, &fallback);
            CarSpawnCtx* ctx = new CarSpawnCtx;
            ctx->epoch = g_warEpoch.load();
            ctx->faction = faction;
            ctx->type = type;
            ctx->crew = carWaveCrew(type, tier, name);
            ctx->model = carModelKey(type, name);
            std::snprintf(ctx->modelName, sizeof ctx->modelName, "%s", name);
            if (fallback && std::strcmp(fallback, name) != 0) {
                ctx->fallbackModel = carModelKey(type, fallback);
                std::snprintf(ctx->fallbackName, sizeof ctx->fallbackName, "%s", fallback);
            }
            ctx->centre = g_zoneCentre;
            ctx->anchor = g_anchor[faction];
            ctx->sector = g_sectorAngle[faction];
            ctx->sectorStep = 2.f * kPi / float(std::max(1, g_planCount));
            ctx->seed = g_warEpoch.load() * 1000u + unsigned(g_carsSent + 1);
            ctx->radius = float(g_radius);
            g_carJobs.fetch_add(1);
            g_carReserve.fetch_add(ctx->crew);
            ++g_carsSent;
            if (g_api->post_job(g_api->context, "Ped War: car wave", carSpawnJob, ctx) != KEROSENE_OK) {
                g_carJobs.fetch_sub(1);
                g_carReserve.fetch_sub(ctx->crew);
                --g_carsSent;
                delete ctx;
                logf(KEROSENE_LOG_INFO, "transport fallback: no alternative transport could be queued for faction %d",
                     faction);
                return;
            }
            logf(KEROSENE_LOG_INFO, "transport fallback: boat failed near the zone; car wave pick for faction %d, tier %d",
                 faction, tier);
            return;
        }
    }
    if (pick == TR_DROP || pick == TR_LAND) {
        const int crew = 2;
        TransportSpawnCtx* ctx = new TransportSpawnCtx;
        ctx->epoch = g_warEpoch.load();
        ctx->type = pick;
        ctx->faction = faction;
        ctx->theme = g_plans[faction].type;
        ctx->crew = crew;
        ctx->centre = g_zoneCentre;
        ctx->anchor = g_anchor[faction];
        ctx->angle = g_sectorAngle[faction];
        ctx->seed = g_warEpoch.load() * 977u + unsigned(g_trSerial + 1);
        const char* modelName = kPlaneModels[(g_trSent[TR_DROP] + g_trSent[TR_LAND]) % 3];
        ctx->model = modelKey(modelName);
        std::snprintf(ctx->modelName, sizeof ctx->modelName, "%s", modelName);
        if (pick == TR_LAND && g_trPlaces.airportCount > 0) ctx->place = g_trPlaces.airports[0].pos;
        g_trJobs.fetch_add(1);
        g_trTypeJobs[pick].fetch_add(1);
        g_trReserve.fetch_add(crew);
        logf(KEROSENE_LOG_INFO, "transport fallback: boat failed near the zone; %s pick for faction %d (tier %d)",
             transportName(pick), faction, tier);
        if (g_api->post_job(g_api->context, "Ped War: transport", transportSpawnJob, ctx) != KEROSENE_OK) {
            g_trJobs.fetch_sub(1);
            g_trTypeJobs[pick].fetch_sub(1);
            g_trReserve.fetch_sub(crew);
            delete ctx;
            logf(KEROSENE_LOG_INFO, "transport fallback: no alternative transport could be queued for faction %d", faction);
        }
        return;
    }
    logf(KEROSENE_LOG_INFO,
         "transport fallback: boat failed near the zone and no other transport is enabled and eligible for faction %d "
         "(car waves %s, drops %s, plane %s)",
         faction, g_carWaves ? "on" : "off", g_trDropWaves ? "on" : "off", g_trPlaneWaves ? "on" : "off");
}

void drainTransports() {
    std::vector<TransportSpawnResult> spawned;
    {
        std::lock_guard<std::mutex> lock(g_trMutex);
        if (!g_trQueue.empty()) spawned.swap(g_trQueue);
    }
    const unsigned epoch = g_warEpoch.load();
    // 0.5.13 (C): the boat no-water/no-shore memory belongs to the zone it was seen in; a material zone move
    // clears it so boats are picked again there.
    if (g_boatFailValid && g_warActive &&
        dist3(g_boatFailPos, g_zoneCentre) > std::max(40.f, float(g_radius) * 0.5f))
        g_boatFailValid = false;
    for (TransportSpawnResult& r : spawned) {
        g_trJobs.fetch_sub(1);
        g_trTypeJobs[r.type].fetch_sub(1);
        g_trReserve.fetch_sub(r.crew);
        if (!g_warActive || g_cancelSpawn || r.epoch != epoch || !r.ok) {
            if (handleValid(r.veh)) g_api->despawn(g_api->context, r.veh);
            for (int i = 0; i < kTrCrewCap; ++i)
                if (handleValid(r.peds[i])) g_api->despawn(g_api->context, r.peds[i]);
            // 0.5.13 (C): a boat pick that found no water/shore near this zone (and was not simply cancelled):
            // remember the zone and give the wave one other enabled, eligible transport.
            if (r.boatNoPlace && r.type == TR_BOAT && g_warActive && !g_cancelSpawn && r.epoch == epoch && g_api) {
                g_boatFailValid = true;
                g_boatFailPos = g_zoneCentre;
                postTransportFallback(r.faction);
            }
            continue;
        }
        TransportRun t;
        t.index = ++g_trSerial;
        t.type = r.type;
        t.faction = r.faction;
        t.theme = r.theme;
        t.veh = r.veh;
        for (int i = 0; i < kTrCrewCap; ++i) t.crew[i] = r.peds[i];
        t.crewCount = r.crewCount;
        t.phase = TP_DRIVE;
        t.pos = r.pos;
        t.target = r.target;
        t.land = r.land;
        t.goal = r.goal;
        std::snprintf(t.model, sizeof t.model, "%s", r.model);
        for (int i = 0; i < t.crewCount && i < kTrCrewCap; ++i) {
            if (!handleValid(t.crew[i])) continue;
            // 0.5.6 police truce: gang transport crew joining during a truce roll the holdout chance once here.
            t.crewHoldout[i] = g_truceActive && isPartnerFaction(t.faction) && truceRollHoldout();
            const uint32_t side = fighterSideFor(t.faction, t.crewHoldout[i]);
            if (side) g_api->ped_set_side(g_api->context, t.crew[i], side);
            g_api->ped_combat_style(g_api->context, t.crew[i], combatPreset());
            if (hasPedAccuracy()) g_api->ped_accuracy(g_api->context, t.crew[i], randomAccuracy(t.theme));
            armOrQueue(t.crew[i], r.theme);
        }
        if (r.type == TR_BOAT) {
            g_api->boat_drive_to(g_api->context, t.veh, t.target, 15.f, 1);
        } else if (r.type == TR_TRAIN) {
            if (KEROSENE_API_HAS(g_api, train_speed)) g_api->train_speed(g_api->context, t.veh, 6.f);
        } else if (r.type == TR_LAND) {
            KeroVec3 runway = r.target;
            g_api->air_task(g_api->context, t.veh, KEROSENE_AIR_LAND_RUNWAY, runway, KEROSENE_HANDLE_NONE, 30.f, 0.f,
                            0.f);
        } else {
            KeroVec3 above = r.goal;
            above.z += 100.f;
            g_api->air_task(g_api->context, t.veh, KEROSENE_AIR_GOTO, above, KEROSENE_HANDLE_NONE, 40.f, 0.f,
                            0.f);
        }
        ++g_trSent[r.type];
        logf(KEROSENE_LOG_INFO, "transport %d (%s, %s, faction %d, crew %d) spawned %.0f m from the zone", t.index,
             transportName(t.type), t.model, t.faction, t.crewCount, double(dist3(t.pos, g_zoneCentre)));
        g_transports.push_back(t);
    }
}

void updateTransports(double dt) {
    if (!g_api) return;
    for (size_t i = 0; i < g_transports.size();) {
        TransportRun& t = g_transports[i];
        t.timer += dt;
        t.watchTimer += dt;
        t.logTimer += dt;
        if (t.phase != TP_DONE && t.watchTimer >= kTrWatch && handleValid(t.veh)) {
            t.watchTimer = 0.0;
            KeroVehicleInfoV1 info{};
            info.size = sizeof info;
            if (g_api->vehicle_info(g_api->context, t.veh, &info) == KEROSENE_OK) {
                t.exists = info.exists != 0;
                t.pos = info.pos;
                t.speed = info.speed;
            }
            t.height = KEROSENE_API_HAS(g_api, entity_height_above_ground)
                           ? g_api->entity_height_above_ground(g_api->context, t.veh)
                           : -1.f;
        }
        if (t.logTimer >= 5.0 && t.phase == TP_DRIVE) {
            t.logTimer = 0.0;
            logf(KEROSENE_LOG_INFO, "transport %d (%s): %.0f m to target, speed %.1f m/s", t.index,
                 transportName(t.type), double(dist3(t.pos, t.target)), double(t.speed));
        }

        if (t.phase == TP_DRIVE) {
            bool arrived = false, giveUp = false;
            if (t.type == TR_BOAT) {
                if (t.speed < 1.f) t.stallTimer += kTrWatch; else t.stallTimer = 0.0;
                arrived = dist3(t.pos, t.target) <= 10.f || t.stallTimer >= 4.0;
                giveUp = t.timer >= kBoatGiveUp;
                if (arrived) {
                    g_api->boat_anchor(g_api->context, t.veh, 1);
                    g_api->vehicle_unload(g_api->context, t.veh, 0);
                    logf(KEROSENE_LOG_INFO, "transport %d (boat): arrived at shore, unloading", t.index);
                    ++g_trArrived[t.type];
                    t.phase = TP_UNLOAD;
                    t.timer = 0.0;
                } else if (giveUp) {
                    // Unload wherever it is, but only if the stop is near land.
                    if (dist3(t.pos, t.land) <= 60.f) {
                        g_api->vehicle_unload(g_api->context, t.veh, 0);
                        logf(KEROSENE_LOG_INFO, "transport %d (boat): gave up after %.0f s, unloading near land",
                             t.index, t.timer);
                        t.phase = TP_UNLOAD;
                    } else {
                        logf(KEROSENE_LOG_INFO, "transport %d (boat): gave up after %.0f s away from land", t.index,
                             t.timer);
                        t.phase = TP_DONE;
                    }
                    t.timer = 0.0;
                    ++g_trGaveUp[t.type];
                }
            } else if (t.type == TR_DROP) {
                // 0.5.3: the drop triggers on horizontal distance alone (<= 80 m), whatever the altitude; the old
                // 45 m test never matched because the plane orbits/overshoots the goal point. If the plane has not
                // come within 80 m after 20 s but is near the zone (<= 250 m), drop anyway; hard cap 45 s.
                const float dx = t.pos.x - t.goal.x, dy = t.pos.y - t.goal.y;
                const float d = std::sqrt(dx * dx + dy * dy);
                const bool over = d <= 80.f;
                const bool timeoutNear = t.timer >= 20.0 && d <= 250.f;
                const bool hard = t.timer >= 45.0;
                if (over || timeoutNear || hard) {
                    if (over)
                        logf(KEROSENE_LOG_INFO,
                             "transport %d (paradrop): over the drop zone (%.0f m horizontal, alt %.0f m)",
                             t.index, double(d), double(t.height));
                    else
                        logf(KEROSENE_LOG_INFO,
                             "transport %d (paradrop): drop timeout after %.0f s at %.0f m from the zone, "
                             "alt %.0f m; dropping anyway",
                             t.index, t.timer, double(d), double(t.height));
                    ++g_trArrived[t.type];
                    t.phase = TP_JUMP;
                    t.timer = 0.0;
                    t.jumpTimer = kDropJumpGap;
                }
            } else if (t.type == TR_LAND) {
                if (t.speed < 2.f && t.height >= 0.f && t.height < 3.f) {
                    g_api->vehicle_unload(g_api->context, t.veh, 0);
                    logf(KEROSENE_LOG_INFO, "transport %d (plane): touched down and stopped, unloading", t.index);
                    ++g_trArrived[t.type];
                    t.phase = TP_UNLOAD;
                    t.timer = 0.0;
                } else if (t.timer >= kLandGiveUp) {
                    ++g_trGaveUp[t.type];
                    logf(KEROSENE_LOG_INFO, "transport %d (plane): gave up landing after %.0f s", t.index, t.timer);
                    if (hasDropApi() && t.height >= 30.f) {
                        for (int c = 0; c < t.crewCount && c < kTrCrewCap; ++c) {
                            if (!handleValid(t.crew[c]) || t.crewState[c]) continue;
                            if (g_api->ped_parachute(g_api->context, t.crew[c]) == KEROSENE_OK) {
                                t.crewState[c] = 1;
                                ++t.jumped;
                            }
                        }
                        logLine(KEROSENE_LOG_INFO, "transport plane: switching to a paradrop");
                        t.phase = TP_WAIT;
                    } else {
                        t.phase = TP_DONE;
                    }
                    t.timer = 0.0;
                }
            } else if (t.type == TR_TRAIN) {
                if (dist3(t.pos, t.target) <= 150.f || t.timer >= 30.0) {
                    if (KEROSENE_API_HAS(g_api, train_speed)) g_api->train_speed(g_api->context, t.veh, 0.f);
                    logf(KEROSENE_LOG_INFO, "transport %d (train): stopping at the station", t.index);
                    ++g_trArrived[t.type];
                    t.phase = TP_UNLOAD;
                    t.timer = 0.0;
                } else if (t.timer >= kTrainGiveUp) {
                    if (KEROSENE_API_HAS(g_api, train_speed)) g_api->train_speed(g_api->context, t.veh, 0.f);
                    logf(KEROSENE_LOG_INFO, "transport %d (train): gave up after %.0f s", t.index, t.timer);
                    ++g_trGaveUp[t.type];
                    t.phase = TP_UNLOAD;
                    t.timer = 0.0;
                }
            }
        } else if (t.phase == TP_JUMP) {
            t.jumpTimer += dt;
            while (t.jumpTimer >= kDropJumpGap && t.jumped < t.crewCount) {
                t.jumpTimer -= kDropJumpGap;
                const int c = t.jumped;
                ++t.jumped;
                if (!handleValid(t.crew[c])) {
                    t.crewState[c] = 3;
                    logf(KEROSENE_LOG_WARNING, "transport %d (%s): crew %d has no valid handle at the drop",
                         t.index, transportName(t.type), c);
                    continue;
                }
                // 0.5.3: every jump is logged; ped_parachute is the World API call that also takes the ped out of
                // the plane. A refused jump is retried up to 3 times, then the member counts as a fall death.
                const int32_t rc = g_api->ped_parachute(g_api->context, t.crew[c]);
                if (rc == KEROSENE_OK) {
                    t.crewState[c] = 1;
                    ++t.jumpsOk;
                    logf(KEROSENE_LOG_INFO, "transport %d (%s): crew %d jumped at %.0f m from the zone (alt %.0f m)",
                         t.index, transportName(t.type), c, double(dist3(t.pos, t.goal)), double(t.height));
                } else if (++t.jumpTries > 3) {
                    t.crewState[c] = 3;
                    ++g_trFall[t.type];
                    logf(KEROSENE_LOG_WARNING,
                         "transport %d (%s): crew %d could not jump (ped_parachute %d), counted as lost",
                         t.index, transportName(t.type), c, int(rc));
                } else {
                    --t.jumped;  // retry this member on the next gap
                    logf(KEROSENE_LOG_INFO,
                         "transport %d (%s): crew %d jump refused (%d), retrying", t.index,
                         transportName(t.type), c, int(rc));
                    break;
                }
                t.jumpTries = 0;
            }
            if (t.jumped >= t.crewCount) {
                t.phase = TP_WAIT;
                t.timer = 0.0;
                t.jumpTimer = 0.0;
                logf(KEROSENE_LOG_INFO, "transport %d (%s): all crew left the plane (%d jumped, %d refused)",
                     t.index, transportName(t.type), t.jumpsOk, t.crewCount - t.jumpsOk);
            }
        } else if (t.phase == TP_WAIT) {
            // 0.5.3: count each crew member down and convert the fighter as soon as it lands; the transport ends
            // when nobody is still airborne, or after 30 s in the drop zone, and the result is always logged.
            int pending = 0;
            for (int c = 0; c < t.crewCount && c < kTrCrewCap; ++c) {
                if (t.crewState[c] == 2 || t.crewState[c] == 3) continue;
                if (!handleValid(t.crew[c])) {
                    t.crewState[c] = 3;
                    continue;
                }
                KeroPedInfoV1 info{};
                info.size = sizeof info;
                if (hostPedInfo(t.crew[c], &info) != KEROSENE_OK || !info.alive) {
                    t.crewState[c] = 3;
                    ++g_trFall[t.type];
                    logf(KEROSENE_LOG_WARNING, "transport %d (%s): crew %d died in the drop", t.index,
                         transportName(t.type), c);
                    continue;
                }
                const int32_t state = g_api->ped_parachute_state(g_api->context, t.crew[c]);
                // 3 = landed; -1 = not parachuting (never left the plane / already down): both count as landed,
                // and a 30 s timeout in the drop zone converts anyone still reported as airborne.
                if (state == 3 || (state < 0 && t.timer >= 3.0) || t.timer >= 30.0) {
                    t.crewState[c] = 4;  // on the ground, ready to be counted as a fighter
                    transportCrewToFighters(t, t.goal);
                    logf(KEROSENE_LOG_INFO,
                         "transport %d (%s): crew %d on the ground after %.0f s (chute state %d), counted as a fighter",
                         t.index, transportName(t.type), c, t.timer, int(state));
                } else {
                    ++pending;
                }
            }
            if (pending == 0) {
                transportCrewToFighters(t, t.goal);
                t.phase = TP_DONE;
                t.timer = 0.0;
            }
        } else if (t.phase == TP_UNLOAD) {
            if (t.timer >= kTrUnloadSeconds) {
                transportCrewToFighters(t, t.land);
                t.phase = TP_DONE;
            }
        }

        if (t.phase == TP_DONE) {
            if (handleValid(t.veh)) {
                g_api->despawn(g_api->context, t.veh);
                t.veh = KeroHandle{};
            }
            despawnTransport(t);  // unconverted and dead crew + plane; converted crew are fighters now
            g_transports.erase(g_transports.begin() + std::ptrdiff_t(i));
            continue;
        }
        ++i;
    }
}

// ---- moving war (0.5.7) -------------------------------------------------------------------------
// Follow-player mode only: while the player drives fast on a road, rival cars spawn ahead on road nodes, unload
// three crew each and those crew become ordinary Fighters. Foot, car and transport waves pause while rolling;
// aircraft keep their own timer. Everything here uses the existing World API only.
bool hasMovingWarApi() {
    return g_api && hasCars() && KEROSENE_API_HAS(g_api, ped_info) && KEROSENE_API_HAS(g_api, vehicle_info) &&
           KEROSENE_API_HAS(g_api, road_node_toward);
}
bool movingRollingActive() { return g_warActive && g_warMoving && g_movingRolling; }

// Crew that hold world-ped slots without being in g_fighters yet: movings jobs in flight plus unconverted crew
// of active skirmishes. Budgeted everywhere carCrewPending() is.
int movingCrewPending() {
    int n = std::max(0, g_movingReserve.load());
    for (const MovingSkirmish& s : g_moving)
        if (s.used && !s.crewConverted) n += s.crewCount[0] + s.crewCount[1];
    return n;
}

// Vehicles the moving war still owns: two per spawn job in flight plus each tracked skirmish car.
int movingVehicleCount() {
    int n = 2 * std::max(0, g_movingJobs.load());
    for (const MovingSkirmish& s : g_moving)
        if (s.used)
            for (int c = 0; c < 2; ++c)
                if (s.carPresent[c]) ++n;
    return n;
}

// Every vehicle in the 12-vehicle world budget: cars (incl. cover cars), aircraft, transports, moving skirmishes
// and all spawn jobs in flight.
int totalWorldVehicles() {
    return int(g_cars.size()) + std::max(0, g_carJobs.load()) + int(g_aircraft.size()) +
           std::max(0, g_airJobs.load()) + int(g_transports.size()) + std::max(0, g_trJobs.load()) +
           movingVehicleCount();
}

int movingUsedSlots() {
    int n = 0;
    for (const MovingSkirmish& s : g_moving)
        if (s.used) ++n;
    return n;
}

// Skirmishes still in their spawn/unload window (plus jobs in flight), for telemetry and the 2-skirmish cap.
int movingActiveSkirmishes() {
    int n = std::max(0, g_movingJobs.load());
    for (const MovingSkirmish& s : g_moving)
        if (s.used && !s.crewConverted) ++n;
    return n;
}

bool movingWarnDue(double& stamp, double gap = 10.0) {
    if (g_elapsed - stamp < gap) return false;
    stamp = g_elapsed;
    return true;
}

void attachMovingBlip(MovingSkirmish& s, int c) {
    if (!g_blips || !hasBlips(g_api) || s.blip[c] > 0 || !handleValid(s.veh[c])) return;
    const int faction = s.faction[c];
    const int32_t b = g_api->blip_attach(g_api->context, s.veh[c], blipSprite(faction), blipColour(faction));
    if (b > 0) {
        s.blip[c] = b;
        if (hasBlipColour()) g_api->blip_colour(g_api->context, b, blipColourId(faction));
    }
}

bool removeMovingBlip(MovingSkirmish& s, int c) {
    bool removed = false;
    if (s.blip[c] > 0 && g_api && hasBlips(g_api)) {
        g_api->blip_remove(g_api->context, s.blip[c]);
        removed = true;
    }
    s.blip[c] = 0;
    return removed;
}

// Despawn one skirmish car (through g_api->despawn) and forget it. Before conversion its crew go with it; after
// conversion the crew are ordinary Fighters owned by g_fighters and are left alone.
void despawnMovingCar(MovingSkirmish& s, int c, const char* why, MovingCleanup* out) {
    if (!s.carPresent[c]) return;
    if (removeMovingBlip(s, c) && out) ++out->blips;
    if (g_api) {
        if (handleValid(s.veh[c])) g_api->despawn(g_api->context, s.veh[c]);  // evicts anyone still inside
        if (!s.crewConverted) {
            for (int i = 0; i < s.crewCount[c] && i < kMovingCrewCap; ++i) {
                if (handleValid(s.crew[c][i])) {
                    g_api->despawn(g_api->context, s.crew[c][i]);
                    if (out) ++out->crew;
                }
                s.crew[c][i] = KEROSENE_HANDLE_NONE;
            }
            s.crewCount[c] = 0;
        }
    }
    s.veh[c] = KEROSENE_HANDLE_NONE;
    s.carPresent[c] = false;
    if (s.hasNode[c]) {
        releaseMovingNode(s.node[c]);
        s.hasNode[c] = false;
    }
    ++g_movingCarsGone;
    if (out) ++out->vehicles;
    logf(KEROSENE_LOG_INFO, "moving skirmish %d: car %d (%s) despawned (%s)", s.index, c, s.modelName[c], why);
}

// Unloaded skirmish crew become ordinary Fighters, exactly like convertCarCrew: same list, telemetry, retarget,
// cap and finite-ammo rule. Dead or vanished crew are despawned here and their handles cleared so nothing can
// despawn them twice.
void convertMovingCrew(MovingSkirmish& s) {
    if (s.crewConverted) return;
    int added = 0, total = 0;
    for (int c = 0; c < 2; ++c) {
        for (int i = 0; i < s.crewCount[c] && i < kMovingCrewCap; ++i) {
            if (!handleValid(s.crew[c][i])) continue;
            ++total;
            KeroPedInfoV1 info{};
            info.size = sizeof info;
            if (hostPedInfo(s.crew[c][i], &info) != KEROSENE_OK || !info.alive) {
                g_api->despawn(g_api->context, s.crew[c][i]);
                s.crew[c][i] = KEROSENE_HANDLE_NONE;
                continue;
            }
            Fighter f{};
            f.spawnKind = 5;  // 0.5.13 review g: creation kind for hostile-probe diagnostics
            f.h = s.crew[c][i];
            f.faction = s.faction[c];
            f.type = carCrewType(s.faction[c]);
            f.buster = rollingBusterFor(s.faction[c]);  // 0.5.8 vehicle-buster roll
            f.alive = true;
            f.configured = false;
            f.accuracy = randomAccuracy(f.type, &f.accuracyBoosted);
            f.hp = float(info.health);
            f.pos = info.pos;
            configureFighter(f);
            armOrQueue(f.h, f.type);
            if (g_warFiniteAmmo && hasAmmoSet()) f.ammoFinite = true;
            g_fighters.push_back(f);
            s.crew[c][i] = KEROSENE_HANDLE_NONE;  // the fighter list owns this ped from now on
            ++added;
            ++g_spawnedTotal;
        }
        removeMovingBlip(s, c);
    }
    s.crewConverted = true;
    s.stage = MOVE_EMPTY;
    s.stageTimer = 0.0;
    g_movingConverted += added;
    logf(KEROSENE_LOG_INFO, "moving skirmish %d: converted %d/%d crew into fighters", s.index, added, total);
}

// Despawn every tracked skirmish (unconverted crew, cars, blips) plus any spawn still queued, and clear the state.
// Called from stopWar, onCleanNow, addonShutdown and on a teleport jump; converted crew are ordinary Fighters by
// then and are handled by the normal cleanup paths.
MovingCleanup releaseMovingSkirmishes(const char* why = "cleanup") {
    MovingCleanup mc;
    if (g_api) {
        for (MovingSkirmish& s : g_moving) {
            if (!s.used) continue;
            for (int c = 0; c < 2; ++c) {
                if (s.carPresent[c]) despawnMovingCar(s, c, why, &mc);
                else if (removeMovingBlip(s, c)) ++mc.blips;
            }
            s = MovingSkirmish{};
        }
    } else {
        for (MovingSkirmish& s : g_moving) s = MovingSkirmish{};
    }
    std::vector<MovingSpawnResult> queued;
    {
        std::lock_guard<std::mutex> lock(g_movingMutex);
        queued.swap(g_movingQueue);
        g_movingProbeQueue.clear();
    }
    for (MovingSpawnResult& r : queued) {
        if (!g_api) continue;
        for (int c = 0; c < 2; ++c) {
            if (handleValid(r.veh[c])) {
                g_api->despawn(g_api->context, r.veh[c]);
                ++mc.vehicles;
            }
            for (int i = 0; i < kMovingCrewCap; ++i) {
                if (handleValid(r.crew[c][i])) {
                    g_api->despawn(g_api->context, r.crew[c][i]);
                    ++mc.crew;
                }
            }
        }
    }
    // Review M2: moving reservations are tracked separately from the car waves' g_carNodeUses and are all
    // released here; nothing a car job reserved is touched.
    {
        std::lock_guard<std::mutex> lock(g_carNodeMutex);
        g_movingNodeUses.clear();
    }
    // Bump the generation so jobs still in flight from before the release are dropped by drainMoving without
    // touching the counters; queued results were swapped out and despawned above. Counters restart from zero.
    g_movingGen.fetch_add(1);
    g_movingJobs = 0;
    g_movingReserve = 0;
    g_movingLimitHit = false;
    g_movingProbeInFlight = false;
    g_movingProbeDone = false;
    g_movingProbeOk = false;
    g_movingProbeVeh = KEROSENE_HANDLE_NONE;
    g_movingProbeAt = -1e9;
    // Review L3: a cleanup/stop/teleport release also leaves no rolling state behind.
    g_movingRolling = false;
    g_movingFastSec = g_movingSlowSec = 0.0;
    g_movingSampleTimer = 0.0;
    g_movingHaveSample = false;
    g_movingHaveDir = false;
    g_movingDir = KeroVec3{};
    g_movingHaveTickPos = false;
    g_movingSinceLastTime = 0.0;
    g_movingSinceLastDist = 0.f;
    g_movingLogTimer = 0.0;
    return mc;
}

// Worker: land heuristic before rolling starts. A road node 15-95 m ahead at road level (within 8 m of the
// vehicle) means the player is plausibly on a road; boats far from shore and aircraft in the air fail it.
void movingProbeJob(void* user) {
    MovingProbeCtx* ctx = static_cast<MovingProbeCtx*>(user);
    if (!ctx) return;
    const unsigned epoch = ctx->epoch;
    const unsigned gen = ctx->gen;
    const auto post = [ctx](bool ok) {
        if (g_api && !g_cancelSpawn && ctx->epoch == g_warEpoch.load() && ctx->gen == g_movingGen.load()) {
            MovingProbeResult r;
            r.epoch = ctx->epoch;
            r.gen = ctx->gen;
            r.veh = ctx->veh;
            r.ok = ok;
            std::lock_guard<std::mutex> lock(g_movingMutex);
            g_movingProbeQueue.push_back(r);
        }
        delete ctx;
    };
    if (g_cancelSpawn || epoch != g_warEpoch.load() || gen != g_movingGen.load()) {
        delete ctx;
        return;
    }
    if (!takeCarRoadBudget()) {
        if (g_api->post_job(g_api->context, "Ped War: moving probe", movingProbeJob, ctx) == KEROSENE_OK) return;
        post(false);
        return;
    }
    KeroVec3 target{};
    target.x = ctx->pos.x + ctx->dir.x * 80.f;
    target.y = ctx->pos.y + ctx->dir.y * 80.f;
    target.z = ctx->pos.z;
    KeroVec3 node{};
    float heading = 0.f;
    bool ok = false;
    if (g_api->road_node_toward(g_api->context, ctx->pos, target, 20.f, 80.f, &node, &heading) == KEROSENE_OK) {
        const float dx = node.x - ctx->pos.x, dy = node.y - ctx->pos.y;
        const float hd = std::sqrt(dx * dx + dy * dy);
        const float dot = dx * ctx->dir.x + dy * ctx->dir.y;
        const float dl = std::sqrt(ctx->dir.x * ctx->dir.x + ctx->dir.y * ctx->dir.y);
        // Same ahead test as the spawn node (review L1): a road node behind the vehicle, or a direction that is
        // not usable, must not satisfy the land heuristic.
        ok = dl > 0.5f && hd >= 15.f && hd <= 95.f && dot >= 0.3f * hd * dl &&
             std::fabs(node.z - ctx->pos.z) <= 8.f;
    }
    (void)heading;
    post(ok);
}

KeroVec3 rotHorizontal(const KeroVec3& d, float a) {
    const float c = std::cos(a), s = std::sin(a);
    KeroVec3 o{};
    o.x = d.x * c - d.y * s;
    o.y = d.x * s + d.y * c;
    o.z = 0.f;
    return o;
}

// Worker: one road query per tick budget (shared with the car jobs). Step 0 finds and reserves nodeA ahead of
// the player; step 1 finds and reserves the rival node 8-20 m away and spawns one car per faction. Results are
// posted to g_movingQueue and drained on the UI fiber by drainMoving().
void movingSpawnJob(void* user) {
    MovingSpawnCtx* ctx = static_cast<MovingSpawnCtx*>(user);
    if (!ctx) return;
    const unsigned epoch = ctx->epoch;
    const unsigned gen = ctx->gen;
    const auto pushResult = [ctx](bool ok, int reason, bool limit) {
        MovingSpawnResult r;
        r.epoch = ctx->epoch;
        r.gen = ctx->gen;
        r.ok = ok;
        r.limit = limit;
        r.failReason = reason;
        r.reserved = ctx->crew * 2;
        {
            std::lock_guard<std::mutex> lock(g_movingMutex);
            g_movingQueue.push_back(r);
        }
    };
    const auto releaseNodes = [ctx] {
        if (ctx->resA) releaseMovingNode(ctx->nodeA);
        if (ctx->resB) releaseMovingNode(ctx->nodeB);
        ctx->resA = ctx->resB = false;
    };
    const auto fail = [ctx, &pushResult, &releaseNodes](int reason, bool limit) {
        releaseNodes();  // review M2: never leave a moving reservation behind on a failed/skipped job
        pushResult(false, reason, limit);
        delete ctx;
    };
    const auto repost = [ctx, &pushResult, &releaseNodes] {
        if (g_api->post_job(g_api->context, "Ped War: moving skirmish", movingSpawnJob, ctx) != KEROSENE_OK) {
            releaseNodes();
            pushResult(false, 3, false);
            delete ctx;
        }
    };
    // Review M3: a Police Truce starting while the job is in flight also cancels it at the next step.
    const auto stale = [epoch, gen] {
        return g_cancelSpawn || g_truceActive || epoch != g_warEpoch.load() || gen != g_movingGen.load();
    };
    if (stale()) {
        fail(0, false);
        return;
    }
    if (!takeCarRoadBudget()) {
        repost();
        return;
    }

    if (ctx->step == 0) {
        // First car's node: lead-40..lead+40 m ahead along the travel direction, nudged ±11/20 deg on retries.
        static const float kOffsets[5] = {0.f, 0.20f, -0.20f, 0.35f, -0.35f};
        const float off = kOffsets[clampInt(ctx->attempt, 0, 4)];
        const KeroVec3 d = rotHorizontal(ctx->dir, off);
        KeroVec3 target{};
        target.x = ctx->origin.x + d.x * (ctx->lead + 40.f);
        target.y = ctx->origin.y + d.y * (ctx->lead + 40.f);
        target.z = ctx->origin.z;
        KeroVec3 node{};
        float heading = 0.f;
        bool ok = false;
        if (g_api->road_node_toward(g_api->context, ctx->origin, target, ctx->lead - 40.f, ctx->lead + 40.f, &node,
                                    &heading) == KEROSENE_OK) {
            const float dx = node.x - ctx->origin.x, dy = node.y - ctx->origin.y;
            const float hd = std::sqrt(dx * dx + dy * dy);
            const float dot = dx * ctx->dir.x + dy * ctx->dir.y;
            // Reject the nearest-node fallback behind the vehicle and any node off road level.
            ok = hd > 1.f && dot >= 0.3f * hd && hd >= ctx->lead - 50.f && hd <= ctx->lead + 50.f &&
                 std::fabs(node.z - ctx->origin.z) <= 10.f;
            if (ok && reserveMovingNode(node)) {
                ctx->nodeA = node;
                ctx->headingA = heading;
                ctx->resA = true;
                ctx->step = 1;
                ctx->attempt = 0;
                repost();
                return;
            }
        }
        ++ctx->attempt;
        if (ctx->attempt < 5 && !stale()) {
            repost();
            return;
        }
        fail(1, false);
        return;
    }

    // Step 1: the rival node 8-20 m from nodeA, then spawn both cars.
    static const float kRivalAngles[4] = {0.f, 0.6f, -0.6f, 1.2f};
    {
        const float a = kRivalAngles[clampInt(ctx->attempt, 0, 3)];
        const KeroVec3 back = rotHorizontal(ctx->dir, a);
        KeroVec3 toward{};
        toward.x = ctx->nodeA.x - back.x * 20.f;
        toward.y = ctx->nodeA.y - back.y * 20.f;
        toward.z = ctx->nodeA.z;
        KeroVec3 nodeB{};
        float headingB = 0.f;
        bool okB = false;
        if (g_api->road_node_toward(g_api->context, ctx->nodeA, toward, 8.f, 20.f, &nodeB, &headingB) ==
            KEROSENE_OK) {
            const float dx = nodeB.x - ctx->nodeA.x, dy = nodeB.y - ctx->nodeA.y;
            const float hd = std::sqrt(dx * dx + dy * dy);
            // reserveMovingNode keeps every car >= 8 m from the others, so the rival lands 8-20 m from nodeA.
            okB = hd >= 7.f && hd <= 24.f && std::fabs(nodeB.z - ctx->nodeA.z) <= 6.f && reserveMovingNode(nodeB);
        }
        if (okB) {
            ctx->nodeB = nodeB;
            ctx->resB = true;
        }
        if (!okB) {
            ++ctx->attempt;
            if (ctx->attempt < 4 && !stale()) {
                repost();
                return;
            }
            fail(2, false);
            return;
        }

        KeroHandle veh[2]{};
        KeroHandle peds[2][kMovingCrewCap]{};
        int made[2] = {0, 0};
        const KeroVec3 where[2] = {ctx->nodeA, nodeB};
        const float heading[2] = {ctx->headingA, headingB};
        const auto dropSpawned = [&veh, &peds](int upto) {
            for (int k = 0; k <= upto; ++k) {
                if (handleValid(veh[k])) g_api->despawn(g_api->context, veh[k]);
                for (int i = 0; i < kMovingCrewCap; ++i)
                    if (handleValid(peds[k][i])) g_api->despawn(g_api->context, peds[k][i]);
            }
        };
        for (int c = 0; c < 2; ++c) {
            if (stale()) {
                dropSpawned(c - 1);
                fail(0, false);
                return;
            }
            const int type = carCrewType(ctx->faction[c]);
            made[c] = int(spawnGenderedCarCrew(ctx->faction[c], type, ctx->model[c], where[c], heading[c], ctx->crew,
                                               &veh[c], peds[c], kMovingCrewCap));
            if (made[c] <= 0 || !handleValid(veh[c])) {
                const bool limit = made[c] == int(KEROSENE_LIMIT);
                dropSpawned(c);
                fail(3, limit);
                return;
            }
        }
        MovingSpawnResult r;
        r.epoch = epoch;
        r.gen = gen;
        r.ok = true;
        r.reserved = ctx->crew * 2;
        r.ahead = dist3(ctx->nodeA, ctx->origin);
        // The reserved nodes travel with the result; drainMoving releases them if the result is dropped and
        // the skirmish slot releases each one when that car despawns.
        r.node[0] = ctx->nodeA;
        r.node[1] = ctx->nodeB;
        r.hasNode[0] = ctx->resA;
        r.hasNode[1] = ctx->resB;
        ctx->resA = ctx->resB = false;
        for (int c = 0; c < 2; ++c) {
            r.faction[c] = ctx->faction[c];
            r.model[c] = ctx->model[c];
            std::snprintf(r.modelName[c], sizeof r.modelName[c], "%s", ctx->modelName[c]);
            r.veh[c] = veh[c];
            for (int i = 0; i < kMovingCrewCap; ++i) r.crew[c][i] = peds[c][i];
            r.crewCount[c] = made[c] > kMovingCrewCap ? kMovingCrewCap : made[c];
            r.pos[c] = where[c];
        }
        {
            std::lock_guard<std::mutex> lock(g_movingMutex);
            g_movingQueue.push_back(r);
        }
        delete ctx;
    }
}

// UI fiber: drain probe results and spawned skirmishes. The world Ped War list, blips, sides and arm queue are
// only touched here.
void drainMoving() {
    std::vector<MovingSpawnResult> spawned;
    std::vector<MovingProbeResult> probes;
    {
        std::lock_guard<std::mutex> lock(g_movingMutex);
        if (!g_movingQueue.empty()) spawned.swap(g_movingQueue);
        if (!g_movingProbeQueue.empty()) probes.swap(g_movingProbeQueue);
    }
    const unsigned epoch = g_warEpoch.load();
    const unsigned gen = g_movingGen.load();
    for (MovingProbeResult& p : probes) {
        // Results from before a release (teleport/cleanup) carry an older generation: ignore them entirely so a
        // new probe in flight is not cleared by an old result.
        if (p.epoch != epoch || p.gen != gen) continue;
        g_movingProbeInFlight = false;
        if (handleValid(p.veh) && sameHandle(p.veh, g_movingProbeVeh)) {
            g_movingProbeDone = true;
            g_movingProbeOk = p.ok;
            g_movingProbeAt = g_elapsed;
        }
    }
    for (MovingSpawnResult& r : spawned) {
        // Only jobs from the current war and the current moving generation own budget: a release (teleport,
        // stopWar) already zeroed the counters and bumped g_movingGen, so stale results just drop their handles.
        const bool sameWar = r.epoch == epoch && r.gen == gen;
        // Review M3: a result arriving while a Police Truce is active is cancelled like a stale one (the job
        // also stops at its next step once the truce starts); this war still gets its counters back.
        const bool current = sameWar && g_warActive && !g_cancelSpawn && !g_truceActive;
        if (sameWar) {
            g_movingJobs.fetch_sub(1);
            g_movingReserve.fetch_sub(r.reserved);
        }
        if (!current || !r.ok || !g_api) {
            if (g_api) {
                for (int c = 0; c < 2; ++c) {
                    if (handleValid(r.veh[c])) g_api->despawn(g_api->context, r.veh[c]);
                    for (int i = 0; i < kMovingCrewCap; ++i)
                        if (handleValid(r.crew[c][i])) g_api->despawn(g_api->context, r.crew[c][i]);
                }
            }
            // Review M2: a dropped result hands back any node reservation it still owns (cheap no-op after a
            // release, which already cleared g_movingNodeUses).
            for (int c = 0; c < 2; ++c)
                if (r.hasNode[c]) releaseMovingNode(r.node[c]);
            if (current) {
                if (r.failReason == 1) {
                    if (movingWarnDue(g_movingNoNodeAt)) logLine(KEROSENE_LOG_WARNING, "moving: no road node ahead");
                } else if (r.failReason == 2) {
                    if (movingWarnDue(g_movingRivalNodeAt))
                        logLine(KEROSENE_LOG_WARNING, "moving: no road node 8-20 m from the first for the rival car");
                } else if (r.failReason == 3) {
                    if (r.limit) {
                        if (!g_movingLimitHit.exchange(true)) {
                            char usage[384];
                            slotUsageText(usage, sizeof usage, true);
                            logf(KEROSENE_LOG_WARNING,
                                 "moving: Kerosene's vehicle or ped limit reached; skirmish skipped; %s", usage);
                        }
                    } else if (movingWarnDue(g_movingSpawnFailAt)) {
                        logLine(KEROSENE_LOG_WARNING, "moving: skirmish spawn failed");
                    }
                }
            } else if (sameWar && r.ok && g_truceActive && movingWarnDue(g_movingTruceCancelAt)) {
                logLine(KEROSENE_LOG_INFO, "moving: skirmish cancelled (police truce)");
            }
            continue;
        }
        int slot = -1;
        for (int i = 0; i < kMovingMaxSkirmishes; ++i)
            if (!g_moving[i].used) {
                slot = i;
                break;
            }
        if (slot < 0) {
            // No free slot (the spawn gate counts used slots and jobs, so this should not happen): drop cleanly.
            for (int c = 0; c < 2; ++c) {
                if (handleValid(r.veh[c])) g_api->despawn(g_api->context, r.veh[c]);
                for (int i = 0; i < kMovingCrewCap; ++i)
                    if (handleValid(r.crew[c][i])) g_api->despawn(g_api->context, r.crew[c][i]);
                if (r.hasNode[c]) releaseMovingNode(r.node[c]);
            }
            continue;
        }
        MovingSkirmish& s = g_moving[slot];
        s = MovingSkirmish{};
        s.used = true;
        s.index = ++g_movingSerial;
        s.stage = MOVE_SETTLE;
        s.ahead = r.ahead;
        for (int c = 0; c < 2; ++c) {
            s.faction[c] = r.faction[c];
            s.model[c] = r.model[c];
            std::snprintf(s.modelName[c], sizeof s.modelName[c], "%s", r.modelName[c]);
            s.veh[c] = r.veh[c];
            s.carPresent[c] = handleValid(r.veh[c]);
            s.pos[c] = r.pos[c];
            s.node[c] = r.node[c];
            s.hasNode[c] = r.hasNode[c];  // released when this car is despawned (review M2)
            s.crewCount[c] = r.crewCount[c];
            for (int i = 0; i < kMovingCrewCap; ++i) s.crew[c][i] = r.crew[c][i];
            if (handleValid(s.veh[c])) g_api->vehicle_prepare(g_api->context, s.veh[c]);
            // Crew get side, combat style, accuracy and the heavy loadout now, like drainCars. Moving skirmishes
            // never spawn during a police truce, so they never take a holdout side.
            for (int i = 0; i < s.crewCount[c] && i < kMovingCrewCap; ++i) {
                if (!handleValid(s.crew[c][i])) continue;
                const uint32_t side = fighterSideFor(s.faction[c], false);
                if (side) g_api->ped_set_side(g_api->context, s.crew[c][i], side);
                g_api->ped_combat_style(g_api->context, s.crew[c][i], combatPreset());
                if (hasPedAccuracy()) g_api->ped_accuracy(g_api->context, s.crew[c][i], randomAccuracy(carCrewType(s.faction[c])));
                armOrQueue(s.crew[c][i], carCrewType(s.faction[c]));
            }
            attachMovingBlip(s, c);
        }
        ++g_movingSent;
        if (std::strcmp(s.modelName[0], s.modelName[1]) == 0)
            logf(KEROSENE_LOG_INFO,
                 "moving skirmish %d: %s x2 (faction %d vs %d, crew %d each) ahead %.0f m on road node", s.index,
                 s.modelName[0], s.faction[0], s.faction[1], kMovingCrewPerCar, double(s.ahead));
        else
            logf(KEROSENE_LOG_INFO,
                 "moving skirmish %d: %s + %s (faction %d vs %d, crew %d each) ahead %.0f m on road node", s.index,
                 s.modelName[0], s.modelName[1], s.faction[0], s.faction[1], kMovingCrewPerCar, double(s.ahead));
    }
}

void endMovingRolling(const char* why) {
    if (!g_movingRolling) return;
    g_movingRolling = false;
    g_movingFastSec = 0.0;
    g_movingSlowSec = 0.0;
    logf(KEROSENE_LOG_INFO, "moving war off (%s)", why);
}

// Pick two rival factions with plans: fewest alive first, rotated on ties and avoiding the last pair when another
// rival pair exists (four factions alternate between pairs over the drive).
bool pickMovingPair(int* outA, int* outB) {
    int cand[kMaxFactions];
    int n = 0;
    for (int i = 0; i < g_planCount && i < kMaxFactions; ++i)
        if (g_plans[i].type != FT_ANIMAL) cand[n++] = i;
    if (n < 2) return false;
    const int start = n > 0 ? g_movingPairCursor % n : 0;
    int anyPair[2] = {-1, -1}, altPair[2] = {-1, -1};
    long anyScore = 0, altScore = 0;
    for (int ii = 0; ii < n; ++ii) {
        for (int jj = ii + 1; jj < n; ++jj) {
            const int a = cand[(start + ii) % n];
            const int b = cand[(start + jj) % n];
            if (!areEnemies(a, b)) continue;
            const long score = long(factionAlive(a)) + long(factionAlive(b));
            if (anyPair[0] < 0 || score < anyScore) {
                anyPair[0] = a;
                anyPair[1] = b;
                anyScore = score;
            }
            const bool last = (a == g_movingLastPair[0] && b == g_movingLastPair[1]) ||
                              (a == g_movingLastPair[1] && b == g_movingLastPair[0]);
            if (!last && (altPair[0] < 0 || score < altScore)) {
                altPair[0] = a;
                altPair[1] = b;
                altScore = score;
            }
        }
    }
    if (anyPair[0] < 0) return false;
    const int* pick = altPair[0] >= 0 ? altPair : anyPair;
    *outA = pick[0];
    *outB = pick[1];
    g_movingLastPair[0] = pick[0];
    g_movingLastPair[1] = pick[1];
    ++g_movingPairCursor;
    (void)anyScore;
    (void)altScore;
    return true;
}

// Tick the skirmish lifecycles: unload at ~1.4 s, convert crew to Fighters ~2 s later, then keep the empty cars
// as props until destroyed, far behind the player or aged out.
void updateMovingSkirmishes(double dt, const KeroVec3& playerPos, bool havePlayerPos) {
    for (int k = 0; k < kMovingMaxSkirmishes; ++k) {
        MovingSkirmish& s = g_moving[k];
        if (!s.used) continue;
        s.age += dt;
        s.stageTimer += dt;
        s.watchTimer += dt;
        if (!s.crewConverted) {
            if (s.stage == MOVE_SETTLE && s.stageTimer >= kMovingUnloadAt) {
                int ordered = 0, cars = 0;
                for (int c = 0; c < 2; ++c) {
                    if (!s.carPresent[c]) continue;
                    ++cars;
                    const int32_t n = g_api->vehicle_unload(g_api->context, s.veh[c], 0);
                    if (n < 0)
                        logf(KEROSENE_LOG_WARNING, "moving skirmish %d: car %d unload refused (%d)", s.index, c,
                             int(n));
                    else
                        ++ordered;
                }
                s.stage = MOVE_WAIT_CONVERT;
                s.stageTimer = 0.0;
                logf(KEROSENE_LOG_INFO, "moving skirmish %d: unload ordered (%d/%d cars)", s.index, ordered, cars);
            } else if (s.stage == MOVE_WAIT_CONVERT && s.stageTimer >= kMovingConvertAfter) {
                convertMovingCrew(s);
            }
        }
        if (s.watchTimer >= kMovingWatch) {
            s.watchTimer = 0.0;
            for (int c = 0; c < 2; ++c) {
                if (!s.carPresent[c]) continue;
                KeroVehicleInfoV1 vi{};
                vi.size = sizeof vi;
                if (g_api->vehicle_info(g_api->context, s.veh[c], &vi) != KEROSENE_OK || !vi.exists ||
                    (vi.health >= 0.f && vi.health <= 0.f)) {
                    despawnMovingCar(s, c, "destroyed", nullptr);
                    continue;
                }
                s.pos[c] = vi.pos;
                if (!havePlayerPos) continue;
                const float d = dist3(s.pos[c], playerPos);
                // Review H1: "behind" is signed along the current travel direction, so a car spawned up to
                // lead + 50 m ahead is never culled for being far ahead. The absolute distance only acts as a
                // generous safety cap for stranded props; without a direction only that cap and age apply.
                float behind = -1.f;
                if (g_movingHaveDir) {
                    const float rx = s.pos[c].x - playerPos.x, ry = s.pos[c].y - playerPos.y;
                    behind = -(rx * g_movingDir.x + ry * g_movingDir.y);
                }
                if (d > kMovingAbsCap) despawnMovingCar(s, c, "too far away", nullptr);
                else if (behind > kMovingBehind) despawnMovingCar(s, c, "behind", nullptr);
                else if (s.age >= kMovingMaxAge && d > kMovingOldDistance)
                    despawnMovingCar(s, c, "aged out", nullptr);
            }
        }
        if (s.crewConverted && !s.carPresent[0] && !s.carPresent[1]) {
            logf(KEROSENE_LOG_INFO, "moving skirmish %d: done", s.index);
            s = MovingSkirmish{};
        }
    }
}

// Called every UI tick from tickWar while the war runs. Detects driving, drives the rolling state machine and
// posts skirmish jobs; skirmish lifecycles keep ticking even after rolling stops.
void updateMoving(double dt) {
    if (!g_warMoving) return;
    KeroVec3 playerPos = g_zoneCentre;
    const bool havePlayerPos = g_api->player_pos(g_api->context, &playerPos) == KEROSENE_OK;
    const bool apiOk = hasMovingWarApi();
    const bool follow = g_zoneMode == 1;

    // ---- detection: player ped -> vehicle ----
    KeroHandle veh = KEROSENE_HANDLE_NONE;
    KeroVec3 vehPos{};
    float vehSpeed = 0.f;
    float vehHeading = 0.f;
    bool inVehicle = false;
    if (apiOk) {
        if (!g_havePlayer) {
            g_movingPlayerTimer += dt;
            if (g_movingPlayerTimer >= 1.0) {
                g_movingPlayerTimer = 0.0;
                g_havePlayer = findPlayer(&g_player);
            }
        }
        if (g_havePlayer) {
            KeroPedInfoV1 pi{};
            pi.size = sizeof pi;
            if (hostPedInfo(g_player, &pi) == KEROSENE_OK && pi.alive && pi.in_vehicle &&
                handleValid(pi.vehicle)) {
                KeroVehicleInfoV1 vi{};
                vi.size = sizeof vi;
                if (g_api->vehicle_info(g_api->context, pi.vehicle, &vi) == KEROSENE_OK && vi.exists &&
                    !(vi.health >= 0.f && vi.health <= 0.f)) {
                    veh = pi.vehicle;
                    vehPos = vi.pos;
                    vehSpeed = vi.speed;
                    vehHeading = vi.heading;
                    inVehicle = true;
                }
            }
        }
    }
    if (!inVehicle) {
        if (g_movingRolling) endMovingRolling(apiOk ? "player left the vehicle" : "vehicle API missing");
        g_movingFastSec = 0.0;
        g_movingSlowSec = 0.0;
        g_movingHaveSample = false;
        g_movingHaveTickPos = false;
        g_movingProbeDone = false;
        updateMovingSkirmishes(dt, playerPos, havePlayerPos);
        return;
    }
    if (!follow && g_movingRolling) endMovingRolling("fixed zone mode");

    // Distance moved this tick (a jump is ignored as travel).
    float tickDist = 0.f;
    if (g_movingHaveTickPos) {
        const float dx = vehPos.x - g_movingLastTickPos.x, dy = vehPos.y - g_movingLastTickPos.y;
        const float d = std::sqrt(dx * dx + dy * dy);
        if (d < 50.f) tickDist = d;
    }
    g_movingHaveTickPos = true;
    g_movingLastTickPos = vehPos;

    // Travel direction from samples (time, pos): the delta when the vehicle moved > 2 m since the last sample;
    // otherwise the last usable direction, seeded from vehicle_info heading (documented in degrees).
    bool teleport = false;
    g_movingSampleTimer += dt;
    if (g_movingSampleTimer >= kMovingSampleEvery) {
        if (g_movingHaveSample) {
            const double sdt = g_elapsed - g_movingSampleTime;
            const float sx = vehPos.x - g_movingSamplePos.x, sy = vehPos.y - g_movingSamplePos.y;
            const float sh = std::sqrt(sx * sx + sy * sy);
            if (sdt <= 0.6 && dist3(vehPos, g_movingSamplePos) > kMovingTeleportJump) {
                teleport = true;
            } else if (sh > 2.f) {
                g_movingDir.x = sx / sh;
                g_movingDir.y = sy / sh;
                g_movingDir.z = 0.f;
                g_movingHaveDir = true;
            }
        }
        g_movingSampleTimer = 0.0;
        g_movingSampleTime = g_elapsed;
        g_movingSamplePos = vehPos;
        g_movingHaveSample = true;
        if (!g_movingHaveDir) {
            const float rad = vehHeading * (kPi / 180.f);
            const float c = std::cos(rad), s = std::sin(rad);
            if (std::fabs(c) + std::fabs(s) > 0.001f) {
                g_movingDir.x = c;
                g_movingDir.y = s;
                g_movingDir.z = 0.f;
                g_movingHaveDir = true;
            }
        }
    }
    if (teleport) {
        // Teleport / discontinuity: forget the rolling stretch and everything it spawned in the old place.
        if (g_movingRolling) endMovingRolling("teleport");
        const MovingCleanup mc = releaseMovingSkirmishes("teleport");
        (void)mc;
        g_movingFastSec = 0.0;
        g_movingSlowSec = 0.0;
        g_movingHaveDir = false;
        updateMovingSkirmishes(dt, playerPos, havePlayerPos);
        return;
    }

    // Speed holds: >= 12 m/s for 2.5 s to start; < 4 m/s for 3 s while rolling to stop.
    if (vehSpeed >= kMovingStartSpeed) {
        g_movingFastSec += dt;
        g_movingSlowSec = 0.0;
    } else {
        g_movingFastSec = 0.0;
        if (vehSpeed >= kMovingStopSpeed) g_movingSlowSec = 0.0;
        else if (g_movingRolling) g_movingSlowSec += dt;
    }

    // Review M3: an active Police Truce ends rolling at once and holds new rolls back until the truce is over
    // (the speed hold restarts from zero, so a fresh land probe is needed after the truce).
    if (g_truceActive) {
        if (g_movingRolling) endMovingRolling("police truce");
        g_movingFastSec = 0.0;
        g_movingSlowSec = 0.0;
        g_movingProbeDone = false;
    }

    // Consume a land-probe result.
    if (g_movingProbeDone) {
        const bool fresh = g_elapsed - g_movingProbeAt <= 0.6;
        const bool sameVeh = sameHandle(g_movingProbeVeh, veh);
        if (!fresh || g_movingRolling || !follow || !sameVeh || g_movingFastSec < kMovingStartHold - 0.01) {
            if (!g_movingProbeOk && fresh && !g_movingRolling && follow) {
                g_movingFastSec = 0.0;
                if (movingWarnDue(g_movingLandAt, 30.0))
                    logLine(KEROSENE_LOG_INFO, "moving: land check failed (not on a road), holding off");
            }
            g_movingProbeDone = false;
        } else if (g_movingProbeOk) {
            g_movingProbeDone = false;
            g_movingRolling = true;
            g_movingSlowSec = 0.0;
            g_movingSinceLastTime = 0.0;
            g_movingSinceLastDist = 0.f;
            g_movingLogTimer = 0.0;
            logf(KEROSENE_LOG_INFO, "moving war: rolling at %.0f m/s", double(vehSpeed));
        } else {
            g_movingProbeDone = false;
            g_movingFastSec = 0.0;
            if (movingWarnDue(g_movingLandAt, 30.0))
                logLine(KEROSENE_LOG_INFO, "moving: land check failed (not on a road), holding off");
        }
    }

    // Start a land probe once the speed has been held long enough (one probe at a time).
    if (!g_movingRolling && follow && g_movingFastSec >= kMovingStartHold && g_movingHaveDir &&
        !g_movingProbeInFlight && !g_movingProbeDone) {
        MovingProbeCtx* ctx = new MovingProbeCtx;
        ctx->epoch = g_warEpoch.load();
        ctx->gen = g_movingGen.load();
        ctx->veh = veh;
        ctx->pos = vehPos;
        ctx->dir = g_movingDir;
        g_movingProbeInFlight = true;
        g_movingProbeVeh = veh;
        if (g_api->post_job(g_api->context, "Ped War: moving probe", movingProbeJob, ctx) != KEROSENE_OK) {
            delete ctx;
            g_movingProbeInFlight = false;
            g_movingFastSec = 0.0;
        }
    }

    if (g_movingRolling && g_movingSlowSec >= kMovingStopHold) endMovingRolling("slow");

    // ---- rolling: spawn skirmishes when due and the budget allows ----
    if (g_movingRolling) {
        g_movingSinceLastTime += dt;
        g_movingSinceLastDist += tickDist;
        g_movingLogTimer += dt;
        if (g_movingLogTimer >= 5.0) {
            g_movingLogTimer = 0.0;
            logf(KEROSENE_LOG_INFO, "moving: speed %.0f m/s, skirmishes %d, sent %d", double(vehSpeed),
                 movingActiveSkirmishes(), g_movingSent);
        }
        const bool due = g_movingSinceLastTime >= double(g_warMovingSpacing) ||
                         g_movingSinceLastDist >= float(g_warMovingSpacing) * kMovingDistPerSec;
        if (due && !g_truceActive && g_movingHaveDir &&
            movingUsedSlots() + std::max(0, g_movingJobs.load()) < kMovingMaxSkirmishes) {
            const int cap = g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, worldPedLimit());
            const int room = spawnRoom(cap);  // 0.5.13 review M1: shared formula
            const int vehs = totalWorldVehicles();
            int fa = -1, fb = -1;
            if (room < 2 * kMovingCrewPerCar) {
                if (movingWarnDue(g_movingBudgetAt))
                    logf(KEROSENE_LOG_INFO, "moving: skirmish skipped, ped budget (%d/%d)", ownedPedCount(), cap);
            } else if (vehs + 2 > kVehicleHardCap) {
                if (movingWarnDue(g_movingVehLimitAt))
                    logf(KEROSENE_LOG_INFO, "moving: skirmish skipped, vehicle limit (%d/%d)", vehs, kVehicleHardCap);
            } else if (!pickMovingPair(&fa, &fb)) {
                if (movingWarnDue(g_movingNoPairAt))
                    logLine(KEROSENE_LOG_INFO, "moving: skirmish skipped, no rival faction pair");
            } else {
                MovingSpawnCtx* ctx = new MovingSpawnCtx;
                ctx->epoch = g_warEpoch.load();
                ctx->gen = g_movingGen.load();
                ctx->origin = vehPos;
                ctx->dir = g_movingDir;
                ctx->lead = float(g_warMovingLead);
                ctx->faction[0] = fa;
                ctx->faction[1] = fb;
                const int tier = factionTier();
                for (int c = 0; c < 2; ++c) {
                    const int type = g_plans[ctx->faction[c]].type;
                    int count = 0;
                    const char* const* table = tierCarTable(type, tier, &count);
                    const char* name = count > 0 ? table[g_movingCarStyle[ctx->faction[c] % kSideCount]++ % count]
                                                 : "emperor";
                    ctx->model[c] = carModelKey(type, name);
                    std::snprintf(ctx->modelName[c], sizeof ctx->modelName[c], "%s", name);
                }
                ctx->crew = kMovingCrewPerCar;
                ctx->attempt = 0;
                ctx->step = 0;
                g_movingSinceLastTime = 0.0;
                g_movingSinceLastDist = 0.f;
                g_movingJobs.fetch_add(1);
                g_movingReserve.fetch_add(2 * kMovingCrewPerCar);
                if (g_api->post_job(g_api->context, "Ped War: moving skirmish", movingSpawnJob, ctx) != KEROSENE_OK) {
                    g_movingJobs.fetch_sub(1);
                    g_movingReserve.fetch_sub(2 * kMovingCrewPerCar);
                    delete ctx;
                    logLine(KEROSENE_LOG_WARNING, "moving: skirmish job not queued.");
                }
            }
        }
    }

    updateMovingSkirmishes(dt, playerPos, havePlayerPos);
}

void updateCarWaves(double dt) {
    if (movingRollingActive()) return;  // 0.5.7: rolling moving war pauses car and transport waves
    const bool anyTransport =
        g_trBoatWaves || g_trDropWaves || g_trPlaneWaves || g_trTrainWaves;
    if ((!g_carWaves && !anyTransport) || !hasCars()) return;
    // 0.5.3: a limit hit no longer disables car waves for the rest of the war; each interval retries (the
    // warning in carSpawnJob is logged once per war).
    g_carTimer += dt;
    if (g_carTimer < double(g_carInterval)) return;
    g_carTimer = 0.0;

    int faction = 0;
    int fewest = factionAlive(0);
    for (int i = 1; i < g_planCount; ++i) {
        const int n = factionAlive(i);
        if (n < fewest) {
            fewest = n;
            faction = i;
        }
    }

    const int cap = g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, worldPedLimit());
    const int maxCars = std::min(g_maxCarsAlive, kCarHardLimit);
    // 0.4.1: Max cars alive counts non-empty cars only. Cover cars have their own cap, and every vehicle kind
    // shares Kerosene's 12-vehicle world limit; when either bound is hit the oldest cover car makes room.
    const int activeCars = activeCarCount() + std::max(0, g_carJobs.load());
    const int coverCars = coverCarCount();
    int totalVeh = totalWorldVehicles();
    if (coverCars >= kCoverCarCap) {
        retireOldestCover("cover cap");
        totalVeh = totalWorldVehicles();
    }
    const int slots = std::max(0, maxCars - activeCars);
    const int room = spawnRoom(cap);  // 0.5.13 review M1: shared formula
    int cars = std::min(g_carsPerWave, slots);
    cars = std::min(cars, room / std::max(1, g_crewPerCar));
    if (!g_carWaves) cars = 0;  // a transport-only wave brings no cars

    const int tier = factionTier();
    char trWhy[64] = "car";
    int trType = pickTransport(faction, tier, trWhy, sizeof trWhy);
    if (!g_carWaves && trType == TR_CAR) return;  // transports-only wave: nothing to send this time
    if (trType != TR_CAR && (transportTypeActive(trType) >= 1 || slots <= 0 || room < 2)) {
        logf(KEROSENE_LOG_INFO, "transport %s skipped: %s", transportName(trType),
             transportTypeActive(trType) >= 1 ? "one is already active" : "no slot or room");
        trType = TR_CAR;
    }
    if (totalVeh >= kVehicleHardCap) retireOldestCover("vehicle limit 12/12");
    if (trType != TR_CAR && cars > 0) --cars;  // a transport takes one car's place
    if (cars <= 0 && trType == TR_CAR) {
        if (totalVeh >= kVehicleHardCap)
            logf(KEROSENE_LOG_INFO, "car wave skipped: vehicle limit (%d/%d)", totalVeh, kVehicleHardCap);
        else if (slots <= 0)
            logf(KEROSENE_LOG_INFO, "car wave skipped: max cars alive (%d/%d)", activeCars, maxCars);
        else {
            char usage[320];
            slotUsageText(usage, sizeof usage);
            logf(KEROSENE_LOG_INFO, "car wave skipped: ped budget (%d/%d); %s", ownedPedCount(), cap, usage);
        }
        return;
    }

    ++g_carWavesSent;
    char trText[48] = {};
    if (trType != TR_CAR) std::snprintf(trText, sizeof trText, " + 1 %s", transportName(trType));
    logf(KEROSENE_LOG_INFO, "car wave %d: %d car(s)%s for faction %d, tier %d", g_carWavesSent, cars, trText,
         faction, tier);

    if (trType != TR_CAR) {
        const bool airTransport = trType == TR_DROP || trType == TR_LAND;
        const int crew = airTransport ? 2 : clampInt(g_crewPerCar, 2, kTrCrewCap);
        TransportSpawnCtx* ctx = new TransportSpawnCtx;
        ctx->epoch = g_warEpoch.load();
        ctx->type = trType;
        ctx->faction = faction;
        ctx->theme = g_plans[faction].type;
        ctx->crew = crew;
        ctx->centre = g_zoneCentre;
        ctx->anchor = g_anchor[faction];
        ctx->angle = g_sectorAngle[faction];
        ctx->seed = g_warEpoch.load() * 977u + unsigned(g_trSerial + 1);
        const char* modelName = "dinghy";
        if (trType == TR_BOAT) {
            modelName = boatModelName(ctx->theme, g_trSent[TR_BOAT] + g_trTypeJobs[TR_BOAT].load());
            ctx->model = boatModelKey(modelName);
        } else if (trType == TR_DROP || trType == TR_LAND) {
            modelName = kPlaneModels[(g_trSent[TR_DROP] + g_trSent[TR_LAND]) % 3];
            ctx->model = modelKey(modelName);
        } else {
            modelName = (g_trSent[TR_TRAIN] % 2) ? "freight" : "metrotrain2";
            ctx->model = modelKey(modelName);
        }
        std::snprintf(ctx->modelName, sizeof ctx->modelName, "%s", modelName);
        if (trType == TR_LAND) {
            if (g_trPlaces.airportCount > 0) ctx->place = g_trPlaces.airports[0].pos;
        } else if (trType == TR_TRAIN) {
            if (g_trPlaces.stationCount > 0) ctx->place = g_trPlaces.stations[0].pos;
        }
        g_trJobs.fetch_add(1);
        g_trTypeJobs[trType].fetch_add(1);
        g_trReserve.fetch_add(crew);
        logf(KEROSENE_LOG_INFO, "transport pick %s for faction %d (reason %s)", transportName(trType), faction,
             trWhy);
        if (g_api->post_job(g_api->context, "Ped War: transport", transportSpawnJob, ctx) != KEROSENE_OK) {
            g_trJobs.fetch_sub(1);
            g_trTypeJobs[trType].fetch_sub(1);
            g_trReserve.fetch_sub(crew);
            delete ctx;
            logLine(KEROSENE_LOG_WARNING, "transport job not queued.");
        }
    }

    for (int i = 0; i < cars; ++i) {
        // Police cruisers only reinforce a law faction's wave; a gang faction always gets gang cars.
        const bool police = g_policeCars && g_plans[faction].type == FT_LAW && i == 0;
        const int side = police ? policeFaction() : faction;
        const int type = police ? FT_LAW : g_plans[faction].type;
        const char* fallback = nullptr;
        const char* name = pickCarWaveModel(type, tier, side, &fallback);
        if (type == FT_LAW && tier >= 4 && !g_rhinoSent) {
            name = "rhino";  // one armoured rhino per war, police T4 only
            fallback = nullptr;
            g_rhinoSent = true;
        }
        CarSpawnCtx* ctx = new CarSpawnCtx;
        ctx->epoch = g_warEpoch.load();
        ctx->faction = side;
        ctx->type = type;
        ctx->crew = carWaveCrew(type, tier, name);
        ctx->model = carModelKey(type, name);
        std::snprintf(ctx->modelName, sizeof ctx->modelName, "%s", name);
        if (fallback && std::strcmp(fallback, name) != 0) {
            ctx->fallbackModel = carModelKey(type, fallback);
            std::snprintf(ctx->fallbackName, sizeof ctx->fallbackName, "%s", fallback);
        }
        const int sectorFaction = (side >= 0 && side < g_planCount) ? side : faction;
        ctx->centre = g_zoneCentre;
        ctx->anchor = (side >= 0 && side < g_planCount) ? g_anchor[side] : g_anchor[faction];
        ctx->sector = (side >= 0 && side < kMaxFactions) ? g_sectorAngle[side]
                                                         : g_sectorAngle[sectorFaction] + kPi;
        ctx->sectorStep = 2.f * kPi / float(std::max(1, g_planCount));
        ctx->seed = g_warEpoch.load() * 1000u + unsigned(g_carsSent + 1);
        ctx->radius = float(g_radius);
        g_carJobs.fetch_add(1);
        g_carReserve.fetch_add(ctx->crew);
        ++g_carsSent;
        if (g_api->post_job(g_api->context, "Ped War: car wave", carSpawnJob, ctx) != KEROSENE_OK) {
            g_carJobs.fetch_sub(1);
            g_carReserve.fetch_sub(ctx->crew);
            --g_carsSent;
            delete ctx;
            logLine(KEROSENE_LOG_WARNING, "car job not queued.");
        }
    }
}

// 0.4.1: aircraft run on their own timer (the car-wave interval, offset by half an interval), their own slot vs
// Max aircraft, and the ped budget. They no longer piggyback on a car wave, so a car skip cannot starve them.
void updateAirWaves(double dt) {
    if (!g_escAircraft || !g_escalation || !hasAircraft()) return;
    // 0.5.13 M1: the whole air-wave timer is gated on the war's Max tier snapshot. Below 3 the ramp can never
    // reach tier 3, so there is nothing to spawn: no timer, no periodic skip log (startWar notes it once).
    if (g_warEscMaxTier < 3) return;
    g_airTimer += dt;
    if (g_airTimer < double(g_carInterval)) return;
    g_airTimer = 0.0;

    const int tier = factionTier();
    if (tier < 3) return;  // the ramp has not reached tier 3 yet this war; it will (Max tier is 3+)
    const int maxAir = clampInt(g_escMaxAir, 1, 2);
    // 0.5.13-dev air leave: aircraft that already dropped their crew and are flying out (AIR_LEAVE) no longer
    // take a Max aircraft slot, so a new wave can arrive; the total (active + jobs + leaving) is still bounded
    // by maxAir + kAirLeavingCap so a wave cannot race an unbounded number of leaving helicopters.
    int airActive = std::max(0, g_airJobs.load()), airLeaving = 0;
    for (const AircraftRun& a : g_aircraft) {
        if (a.state == AIR_LEAVE) ++airLeaving;
        else ++airActive;
    }
    if (airActive >= maxAir) {
        logf(KEROSENE_LOG_INFO, "air wave skipped: aircraft slots full (%d/%d)", airActive, maxAir);
        return;
    }
    if (airActive + airLeaving >= maxAir + kAirLeavingCap) {
        logf(KEROSENE_LOG_INFO, "air wave skipped: aircraft leaving limit (%d active, %d leaving, cap %d/%d)",
             airActive, airLeaving, maxAir + kAirLeavingCap, maxAir);
        return;
    }
    const int cap = g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, worldPedLimit());
    const int room = spawnRoom(cap);  // 0.5.13 review M1: shared formula
    if (room < kAirCrewWanted) {
        char usage[320];
        slotUsageText(usage, sizeof usage);
        logf(KEROSENE_LOG_INFO, "air wave skipped: ped budget (%d/%d); %s", ownedPedCount(), cap, usage);
        return;
    }
    int totalVeh = totalWorldVehicles();
    if (totalVeh >= kVehicleHardCap && !retireOldestCover("vehicle limit 12/12")) {
        logf(KEROSENE_LOG_INFO, "air wave skipped: vehicle limit (%d/%d)", totalVeh, kVehicleHardCap);
        return;
    }

    // The aircraft reinforces the faction with the fewest fighters alive, like the car waves do.
    int faction = 0;
    int fewest = factionAlive(0);
    for (int i = 1; i < g_planCount; ++i) {
        const int n = factionAlive(i);
        if (n < fewest) {
            fewest = n;
            faction = i;
        }
    }
    const int airType = g_plans[faction].type;
    const bool law = airType == FT_LAW;
    const char* name = nullptr;
    const char* fallback = nullptr;
    if (law) {
        name = kPoliceAirModels[g_airSent % int(sizeof kPoliceAirModels / sizeof kPoliceAirModels[0])];
    } else if (airType == FT_GANG && tier >= 4 && g_escAirMode == 0) {
        // 0.5.13-dev gear lane: tier 4 gang Circle & shoot uses the armed helicopter list (valkyrie), skipping models
        // blacklisted this session; maverick stays the one-retry fallback and is used directly when every armed model
        // is blacklisted. Land & rappel (mode 1) keeps kGangAirModels below.
        const int n = int(sizeof kGangArmedAirT4 / sizeof kGangArmedAirT4[0]);
        const int start = int(unsigned(g_airSent) % unsigned(n));
        fallback = kGangAirModels[0];
        for (int k = 0; k < n; ++k) {
            const char* cand = kGangArmedAirT4[(start + k) % n];
            if (!modelBlacklisted(cand)) {
                name = cand;
                break;
            }
        }
        if (!name) name = fallback;
    } else {
        name = kGangAirModels[g_airSent % int(sizeof kGangAirModels / sizeof kGangAirModels[0])];
    }
    if (!name) name = kGangAirModels[0];

    AirSpawnCtx* ctx = new AirSpawnCtx;
    ctx->epoch = g_warEpoch.load();
    ctx->faction = faction;
    ctx->type = airType;
    ctx->model = modelKey(name);
    std::snprintf(ctx->modelName, sizeof ctx->modelName, "%s", name);
    if (fallback && std::strcmp(fallback, name) != 0) {
        ctx->fallbackModel = modelKey(fallback);
        std::snprintf(ctx->fallbackName, sizeof ctx->fallbackName, "%s", fallback);
    }
    const float angle = (faction >= 0 && faction < kMaxFactions) ? g_sectorAngle[faction] : rndAngle();
    const float dist = kAirSpawnMin + float(rnd() % 101u);  // 150-250 m
    ctx->at.x = g_zoneCentre.x + std::cos(angle) * dist;
    ctx->at.y = g_zoneCentre.y + std::sin(angle) * dist;
    ctx->at.z = kAirSpawnAlt;
    ctx->heading = angle + kPi;
    ctx->spawnDist = dist;
    ctx->home = (faction >= 0 && faction < g_planCount) ? g_anchor[faction] : g_zoneCentre;
    ++g_airWavesSent;
    logf(KEROSENE_LOG_INFO, "air wave %d: %s for faction %d, tier %d", g_airWavesSent, name, faction, tier);
    g_airJobs.fetch_add(1);
    g_airReserve.fetch_add(kAirCrewWanted);
    if (g_api->post_job(g_api->context, "Ped War: air wave", airSpawnJob, ctx) != KEROSENE_OK) {
        g_airJobs.fetch_sub(1);
        g_airReserve.fetch_sub(kAirCrewWanted);
        delete ctx;
        logLine(KEROSENE_LOG_WARNING, "air job not queued.");
    }
}

// ---- anti-air (0.5.0) ---------------------------------------------------------------------------
// Non-law factions put their nearest two (three at tier 3+) gunners on an incoming air-wave aircraft.
constexpr float kAaTrigger = 300.f;
constexpr float kAaKeep = 400.f;
struct AaCrew {
    int airIndex = -1;
    KeroHandle gunners[3] = {};
    int gunnerCount = 0;
    double graceUntil = 0.0;  // 0.5.13 review B4: short grace while the aircraft is briefly lost (no churn)
};
AaCrew g_aa[kMaxFactions];
double g_aaTimer = 0.0;

struct AaArmCtx {
    std::vector<KeroHandle> peds;
    unsigned epoch = 0;  // 0.5.13: war the job was posted for (stale jobs hand out nothing)
    unsigned seq = 0;
    // 0.5.13 review B3: arm item sequence for stale-result filtering
};

// 0.5.13 launcher targeting: launcher budget (a twelfth of the fighter budget, at least 3 rounds) shared by the
// anti-air and buster launcher paths, including the launcher resupply.
int launcherBudget() { return std::max(3, ammoBudget() / 12); }

// the anti-air / buster block uses kAaLaunchers (defined with kBusterLauncherHash) and launcherBudget();
// this forward declaration keeps both usable from the arm queue.
// 0.5.13 review M2: remember the tracked rounds of the gun a fighter holds BEFORE a launcher role replaces
// Kerosene's one tracked gun. Never overwritten while he already holds a launcher role or the value is saved.
bool isLauncherRoleHash(uint32_t h) {
    return h == kAaLaunchers[0] || h == kAaLaunchers[1] || h == kBusterLauncherHash;
}
void savePreLauncherRounds(Fighter& f) {
    if (f.launcherHash != 0 || f.launcherSavedRounds >= 0) return;
    if (f.gunHash == 0 || isLauncherRoleHash(f.gunHash)) return;  // unknown, or already a launcher: keep as is
    if (!warAmmoOn() || !hasAmmoGet() || !g_api) return;
    int32_t t = 0;
    if (g_api->ped_ammo_get(g_api->context, f.h, f.gunHash, &t) == KEROSENE_OK) f.launcherSavedRounds = t;
}

void aaArmJob(void* user) {
    AaArmCtx* ctx = static_cast<AaArmCtx*>(user);
    if (!ctx) return;
    const unsigned epoch = ctx->epoch ? ctx->epoch : g_warEpoch.load();
    for (const KeroHandle& h : ctx->peds) {
        if (!g_live || !g_api || !handleValid(h)) continue;
        if (epoch != g_warEpoch.load() || g_cancelSpawn || !g_warActive) continue;  // stale job: hand out nothing
        bool ok = false;
        bool alreadyTracked = false;
        uint32_t gotHash = 0;
        const bool finite = warAmmoOn();
        const int launcherAmmo = finite ? launcherBudget() : 20;
        // 0.5.13 launcher targeting: a gunner re-picked for a crew keeps the launcher he already has tracked: its
        // rounds are NOT set again (ped_ammo_set on the same hash would reset the estimate, a free refill). The
        // hash is reported back so Fighter.gunHash / launcherHash follow it.
        if (finite && hasAmmoGet()) {
            for (int i = 0; i < int(sizeof(kAaLaunchers) / sizeof(kAaLaunchers[0])); ++i) {
                int32_t tracked = 0;
                if (g_api->ped_ammo_get(g_api->context, h, kAaLaunchers[i], &tracked) == KEROSENE_OK) {
                    ok = true;
                    alreadyTracked = true;
                    gotHash = kAaLaunchers[i];
                    break;
                }
            }
        }
        if (!ok && hasGiveWeapon()) {
            for (int i = 0; i < int(sizeof(kAaLaunchers) / sizeof(kAaLaunchers[0])); ++i) {
                const uint32_t hash = kAaLaunchers[i];
                if (weaponHashBlacklisted(hash)) continue;
                if (weaponGiveAttempt(h, hash, launcherAmmo, 1, "AA", i)) {
                    gotHash = hash;
                    // 0.5.13 review B1: with finite ammo the arm counts only when the explicit-hash tracking
                    // succeeded too; a give that could not be tracked is not reported as an armed gunner.
                    ok = !finite || applyFiniteAmmo(h, launcherAmmo, hash) == KEROSENE_OK;
                    break;
                }
            }
        }
        // 0.5.13: track the launcher by its EXPLICIT hash. The old weapon-0 set was skipped whenever the give had
        // not put the launcher in hand yet ("nothing in hand"), and nothing was reported back to the Fighter.
        if (!ok) {
            g_api->ped_arm_set(g_api->context, h, 2);  // Heavy loadout
            // 0.5.12: the Heavy set can leave the gunner empty-handed; verify (short re-verify, T0 give loadout,
            // then the melee bat). A gunner that ends up with the bat is pinned Assault by applyAmmoResults. 0.5.13:
            // no launcher landed, so the result clears the launcher role (the AA pass drops him from the crew and
            // the slot is refilled; he keeps normal orders).
            // 0.5.13 review H1: with finite ammo the Heavy gun in hand is tracked too (never untracked/infinite).
            if (finite) applyFiniteAmmo(h, ammoBudget(), 0u);
            uint32_t fh = 0;
            ensureWorkerWeapon(h, 0, KEROSENE_UNSUPPORTED, "anti-air fallback set", true, true, &fh);
        }
        // Report the verdict back to the Fighter (gunHash / launcherHash, launcherArmed).
        postAmmoResult(h, ARM_LAUNCHER_ARM, ok ? KEROSENE_OK : KEROSENE_ERROR, -1, 0, 0, epoch, false,
                       ok ? gotHash : 0, ok, ctx->seq);
    }
    delete ctx;
}

// Resolve a stored crew slot back to the fighter it belongs to, or nullptr once released, dead or erased.
Fighter* fighterForHandle(const KeroHandle& h) {
    if (!handleValid(h)) return nullptr;
    for (Fighter& f : g_fighters)
        if (sameHandle(f.h, h)) return &f;
    return nullptr;
}

void clearAaRoles() {
    for (Fighter& f : g_fighters)
        if (f.aaRole) f.aaRole = false;
    for (int i = 0; i < kMaxFactions; ++i) g_aa[i] = AaCrew{};
    g_aaGunners = 0;
}

bool aaAssignedTo(int airIndex) {
    for (int i = 0; i < kMaxFactions; ++i)
        if (g_aa[i].airIndex == airIndex && g_aa[i].gunnerCount > 0) return true;
    return false;
}

// Release a faction's crew and clear aaRole only on the gunners that still exist (0.5.2). 0.5.13 review B4: a
// living ex-gunner's launcher role ends here (paced restore of the normal loadout, remaining launcher rounds
// carried over; a buster keeps his buster role).
void dropAaCrew(AaCrew& crew) {
    for (int k = 0; k < crew.gunnerCount && k < 3; ++k) {
        Fighter* f = fighterForHandle(crew.gunners[k]);
        if (!f) continue;
        f->aaRole = false;
        if (f->alive && !f->despawned) endLauncherRole(*f, "crew dropped");
    }
    crew = AaCrew{};
}

// 0.5.6 police truce: free one fighter's gunner slot right away (used when a gunner turns holdout at truce
// start; updateAntiAir re-picks main-side gunners on its next pass). 0.5.13 review B4: the holdout's gunner
// role ends with his slot.
void dropAaGunner(const KeroHandle& h) {
    for (int i = 0; i < kMaxFactions; ++i) {
        AaCrew& crew = g_aa[i];
        bool removed = false;
        for (int k = 0; k < crew.gunnerCount && k < 3;) {
            if (!sameHandle(crew.gunners[k], h)) {
                ++k;
                continue;
            }
            crew.gunners[k] = crew.gunners[crew.gunnerCount - 1];
            crew.gunners[--crew.gunnerCount] = KeroHandle{};
            removed = true;
        }
        if (removed) {
            if (Fighter* f = fighterForHandle(h)) {
                f->aaRole = false;
                if (f->alive && !f->despawned) endLauncherRole(*f, "left the crew");
            }
        }
    }
}

// 0.5.13: live pilot of an aircraft (vehicle_info driver while alive, else the spawned crew[0]); an invalid
// handle means the aircraft is going down (updateAircraft counts it as lost, this faction lets go of it).
// 0.5.13 review B5: only a ped that belongs to THIS run's own crew[] is a pilot target: a driver in a captured
// vehicle (possibly the player or a bodyguard) is never handed to ped_fight.
KeroHandle aircraftPilot(const AircraftRun& a) {
    KeroHandle pilot{};
    if (!g_api) return pilot;
    bool inCrew = false;
    KeroVehicleInfoV1 vi{};
    vi.size = sizeof vi;
    if (g_api->vehicle_info(g_api->context, a.veh, &vi) == KEROSENE_OK && vi.exists && handleValid(vi.driver)) {
        for (int i = 0; i < a.crewCount && i < kAirCrewCap; ++i)
            if (sameHandle(a.crew[i], vi.driver)) inCrew = true;
        if (inCrew) {
            KeroPedInfoV1 pi{};
            pi.size = sizeof pi;
            if (hostPedInfo(vi.driver, &pi) == KEROSENE_OK && pi.alive) pilot = vi.driver;
        }
    }
    if (!handleValid(pilot) && a.crewCount > 0 && handleValid(a.crew[0])) {
        KeroPedInfoV1 pi{};
        pi.size = sizeof pi;
        if (hostPedInfo(a.crew[0], &pi) == KEROSENE_OK && pi.alive) pilot = a.crew[0];
    }
    return pilot;
}

// 0.5.13 launcher roles: is the launcher the weapon in hand? With finite ammo Kerosene tracks exactly one gun per
// ped, so the launcher is in hand only when the tracker holds the launcher HASH (ped_ammo_get(hash) OK) AND the
// weapon in hand is the tracked one (ped_ammo_get(ped, 0) OK). 0.5.13 review B3: a tracked rifle in hand also
// answers OK to the weapon-0 read alone, so the hash read is required too (never mistake a rifle for the
// launcher). Without finite tracking there is no read: the equipped give of the arm job is trusted.
bool launcherInHandNow(const Fighter& f) {
    if (!warAmmoOn() || !hasAmmoGet() || !f.launcherHash) return true;
    if (!g_api) return false;
    int32_t tracked = 0, total = 0;
    return g_api->ped_ammo_get(g_api->context, f.h, f.launcherHash, &tracked) == KEROSENE_OK &&
           g_api->ped_ammo_get(g_api->context, f.h, 0u, &total) == KEROSENE_OK;
}

// 0.5.13 review B4: an aircraft that is briefly lost (left the keep radius, pilot read failed, going down) does
// not break up the crew at once: the crew and its launcher roles are held for this grace, so a short gap causes
// no churn and no role ends. After the grace the crew is released and the ex-gunners' roles end.
constexpr double kAaCrewGraceS = 10.0;

void updateAntiAir() {
    // 0.5.13 M1: anti-air is inert when the war's Max tier snapshot is below 3 (no air wave can launch).
    if (!g_warActive || !g_aaGangs || !g_escalation || g_warEscMaxTier < 3 || !hasWorld(g_api)) {
        clearAaRoles();
        return;
    }
    int liveGunners = 0;
    bool needRetask = false;  // 0.5.13 review M3: crews released because the aircraft stopped being hostile
    for (int faction = 0; faction < g_planCount; ++faction) {
        AaCrew& crew = g_aa[faction];
        if (g_plans[faction].type == FT_LAW) {
            dropAaCrew(crew);
            continue;
        }
        // Before every re-task, drop any gunner that was released, died or erased since the last pass, any
        // recruit that used to hold a slot (recruits are never gunners; 0.5.2), and (0.5.13) a gunner whose
        // launcher role ended: the arm job found no launcher (Heavy fallback) or Melee stripped it. Valid living
        // gunners keep their slot: only empty slots are filled below, never a re-pick because distances changed.
        // 0.5.13 review B4: a living gunner dropped here has his launcher role ended (paced restore of the normal
        // loadout, remaining rounds carried over).
        for (int k = 0; k < crew.gunnerCount && k < 3;) {
            Fighter* f = fighterForHandle(crew.gunners[k]);
            if (!f || !f->alive || f->despawned || f->recruit || f->truceCop || f->wantedCop || f->holdout ||
                !f->aaRole || (f->launcherArmTried && f->launcherHash == 0)) {
                if (f) {
                    f->aaRole = false;
                    f->launcherInHand = false;
                    f->launcherEquipPending = false;
                    if (f->alive && !f->despawned) endLauncherRole(*f, "crew slot dropped");
                }
                crew.gunners[k] = crew.gunners[crew.gunnerCount - 1];
                crew.gunners[--crew.gunnerCount] = KeroHandle{};
                continue;
            }
            ++k;
        }
        // Keep the current aircraft while it is alive, still hostile and within the keep radius; otherwise pick a
        // new one. 0.5.13: hostile is the truce/holdout-aware rule (areEnemiesEx), so a truce that starts
        // mid-engagement stops partner gangs from shooting each other's aircraft at once.
        const AircraftRun* air = nullptr;
        if (crew.airIndex >= 0)
            for (const AircraftRun& a : g_aircraft)
                if (a.exists && a.index == crew.airIndex && dist3(a.pos, g_zoneCentre) <= kAaKeep &&
                    areEnemiesEx(faction, false, a.faction, a.crewHoldout[0]))
                    air = &a;
        if (!air)
            for (const AircraftRun& a : g_aircraft) {
                if (!a.exists || !areEnemiesEx(faction, false, a.faction, a.crewHoldout[0])) continue;
                if (dist3(a.pos, g_zoneCentre) > kAaTrigger) continue;
                air = &a;
                break;
            }
        // 0.5.13 review M3: the grace only covers an aircraft that is gone or has no valid pilot. If the crew's
        // aircraft still exists but is no longer hostile (truce, alliance), the crew is released at once - not a
        // failure (no launcherFails), and a truce ending lets crews form again - and the ex-gunners are re-tasked
        // now so their old ped_fight on that pilot is replaced (a new target, else the hold/normal retarget).
        if (!air && crew.airIndex >= 0 && crew.gunnerCount > 0) {
            bool ceasedHostile = false;
            for (const AircraftRun& a : g_aircraft)
                if (a.exists && a.index == crew.airIndex && !areEnemiesEx(faction, false, a.faction, a.crewHoldout[0]))
                    ceasedHostile = true;
            if (ceasedHostile) {
                if (ammoWarnDue(AMMO_WARN_LAUNCHER))
                    logf(KEROSENE_LOG_INFO, "aa: faction %d crew released, air %d is no longer hostile", faction,
                         crew.airIndex);
                dropAaCrew(crew);
                needRetask = true;
                continue;
            }
        }
        // Live pilot of the aircraft (vehicle_info driver while alive, else the spawned crew[0]). If there is
        // none, the aircraft is going down: updateAircraft counts it as lost, this faction lets go of it. 0.5.13
        // review B4: a crew with a current aircraft is held for the grace before it is released.
        const KeroHandle pilot = air ? aircraftPilot(*air) : KeroHandle{};
        if (!air || !handleValid(pilot)) {
            const bool hasCrew = crew.airIndex >= 0 && crew.gunnerCount > 0;
            if (hasCrew && crew.graceUntil <= 0.0) {
                crew.graceUntil = g_elapsed + kAaCrewGraceS;
                if (ammoWarnDue(AMMO_WARN_LAUNCHER))
                    logf(KEROSENE_LOG_INFO, "aa: faction %d holds %d gunners up to %.0f s, air %d not available", faction,
                         crew.gunnerCount, kAaCrewGraceS, crew.airIndex);
            }
            if (hasCrew && g_elapsed < crew.graceUntil) {
                liveGunners += crew.gunnerCount;
                continue;
            }
            // Revert when there is no target. updateAircraft owns the "air N lost (...)" line and the downed count;
            // here we only log once that a still-flying aircraft left the keep radius (0.5.3: no duplicate "lost").
            if (crew.airIndex >= 0 && !air) {
                bool stillThere = false;
                for (const AircraftRun& a : g_aircraft)
                    if (a.index == crew.airIndex) stillThere = true;
                if (stillThere) logf(KEROSENE_LOG_INFO, "air %d left the AA range", crew.airIndex);
            }
            dropAaCrew(crew);
            continue;
        }
        crew.graceUntil = 0.0;
        // 0.5.13: keep the crew stable. Valid living gunners keep their slots; only EMPTY slots are filled, with
        // the nearest eligible fighter that is not already a gunner. Only a newly added gunner gets an arm job,
        // so a re-assigned gunner is not re-armed. A dry gunner stays in his slot (When Empty owns him).
        const int wanted = factionTier() >= 3 ? 3 : 2;
        const bool aircraftChanged = crew.airIndex != air->index;
        if (aircraftChanged) crew.airIndex = air->index;
        AaArmCtx* arm = nullptr;
        while (crew.gunnerCount < wanted) {
            size_t pick = size_t(-1);
            float best = 1e9f;
            for (size_t i = 0; i < g_fighters.size(); ++i) {
                const Fighter& f = g_fighters[i];
                // Never pick a recruit: it may be released at any time, so it must not hold a crew slot.
                if (!f.alive || f.despawned || f.recruit || f.truceCop || f.wantedCop || f.holdout ||
                    f.faction != faction || f.inVehicle || f.animal || f.aaRole || f.allyAssist)
                    continue;
                // 0.5.13 review B2/B1: never pick a fighter whose When Empty state is active or pending (melee bat
                // or resupply in flight: a fresh launcher would undercut When Empty), and never re-pick one whose
                // launcher role just ended or failed (cooldown).
                if (f.ammoEmptyAction != -1 || f.ammoMeleePending || f.ammoResupplyPending || f.ammoResupplyCounting)
                    continue;
                if (g_elapsed < f.launcherCooldownUntil) continue;
                if (f.launcherFails >= kLauncherFailsMax) continue;  // 0.5.13 review M1: failed launcher roles
                const float d = dist3(f.pos, air->pos);
                if (d < best) {
                    best = d;
                    pick = i;
                }
            }
            if (pick == size_t(-1)) break;
            Fighter& f = g_fighters[pick];
            savePreLauncherRounds(f);  // 0.5.13 review M2: read the pre-launcher gun before the tracker is replaced
            f.aaRole = true;
            f.launcherArmTried = false;
            f.launcherHash = 0;
            f.launcherInHand = false;
            f.launcherEquipPending = false;
            f.launcherGives = 0;
            f.orderedPlayer = false;  // 0.5.13 wanted alliance: AA gunners are ordered at the pilot, not the player
            crew.gunners[crew.gunnerCount++] = f.h;
            if (!arm) arm = new AaArmCtx;
            arm->epoch = g_warEpoch.load();
            arm->peds.push_back(f.h);  // only newly added gunners are armed
        }
        if (arm) {
            arm->seq = ++g_armItemSeq;
            if (g_api->post_job(g_api->context, "Ped War: aa arm", aaArmJob, arm) != KEROSENE_OK) {
                // 0.5.13 review low: the job could not be posted, so the new gunners would never be armed:
                // release them back to normal orders (short cooldown so the next pass does not spin on them).
                for (const KeroHandle& h : arm->peds) {
                    Fighter* nf = fighterForHandle(h);
                    if (!nf) continue;
                    nf->aaRole = false;
                    nf->launcherArmTried = false;
                    nf->launcherHash = 0;
                    nf->launcherInHand = false;
                    nf->launcherEquipPending = false;
                    nf->launcherSavedRounds = -1;  // 0.5.13 review F: no pre-launcher count kept for an arm that never ran
                    nf->launcherCooldownUntil = g_elapsed + 2.0;
                    for (int k = 0; k < crew.gunnerCount && k < 3; ++k)
                        if (sameHandle(crew.gunners[k], h)) {
                            crew.gunners[k] = crew.gunners[crew.gunnerCount - 1];
                            crew.gunners[--crew.gunnerCount] = KeroHandle{};
                            break;
                        }
                }
                delete arm;
            } else {
                ++g_launcherAssigns;
                if (crew.gunnerCount > 0 && ammoWarnDue(AMMO_WARN_LAUNCHER))
                    logf(KEROSENE_LOG_INFO, "aa: faction %d assigns %d gunners vs air %d", faction, crew.gunnerCount,
                         air->index);
            }
        } else if (aircraftChanged && crew.gunnerCount > 0 && ammoWarnDue(AMMO_WARN_LAUNCHER)) {
            logf(KEROSENE_LOG_INFO, "aa: faction %d keeps %d gunners, now vs air %d", faction, crew.gunnerCount,
                 air->index);
        }
        if (crew.gunnerCount <= 0) {
            crew.airIndex = -1;
            continue;
        }
        liveGunners += crew.gunnerCount;
        // Refresh the fight order every 3 s. 0.5.13: the target is the live pilot's ped handle (ped_fight accepts
        // only a taskable ped; the old air->veh fallback always answered BAD_HANDLE). A dry gunner is left to When
        // Empty (Melee bat, or the run back to the anchor / launcher resupply: ammoWalkingBack). The launcher has
        // to be the weapon in hand: if the tracker says another weapon is held, the gunner is not ordered to
        // fight this pass and a worker re-equip puts the tracked launcher back in hand (no ammo set, no refill);
        // after kLauncherEquipMax unconfirmed attempts the role ends (queueLauncherEquip / applyAmmoResults).
        for (int k = 0; k < crew.gunnerCount; ++k) {
            Fighter* f = fighterForHandle(crew.gunners[k]);
            if (!f || !f->alive || f->despawned) continue;
            if (ammoWalkingBack(*f) || f->ammoEmptyAction == 0) continue;  // dry: When Empty owns him
            if (f->launcherHash == 0) continue;  // arm result not back yet, or no launcher landed
            if (f->launcherEquipPending && g_elapsed - f->launcherEquipAt < 4.0) continue;
            if (!launcherInHandNow(*f)) {
                queueLauncherEquip(*f);
                continue;
            }
            if (!f->launcherInHand) {
                f->launcherInHand = true;
                f->launcherGives = 0;
                if (ammoWarnDue(AMMO_WARN_LAUNCHER))
                    logf(KEROSENE_LOG_INFO, "launcher: faction %d AA gunner has launcher %08X in hand -> aircraft",
                         f->faction, unsigned(f->launcherHash));
            }
            if (g_api->ped_fight(g_api->context, f->h, pilot) == KEROSENE_OK) ++g_launcherAirOrders;
        }
    }
    if (needRetask) retargetAll();  // 0.5.13 review M3 + follow-up: role change -> replace the ex-gunners' old orders now
    g_aaGunners = liveGunners;
}

// ---- 0.5.13 anti-vehicle launcher targeting -------------------------------------------------------------
// A fighter whose vehicle-buster launcher give landed (Fighter.launcherHash != 0, set when the buster arm job
// reports it) prefers occupied hostile vehicles over people on foot. The World API has no vehicle-target combat
// task (ped_fight accepts only a taskable ped), so the order is ped_fight onto the ped INSIDE the vehicle: the
// target is a ped handle for the API, and the game AI decides what the fighter shoots with. Whether a rocket hits
// the vehicle is up to the game (no accuracy, damage or ammo change here).
constexpr float kAvRange = 70.f;
// ground vehicles / low aircraft are preferred inside this range
constexpr float kAvAirAltMax = 45.f;  // aircraft at or below this altitude count as low (landing, low circle)
// A hostile occupied vehicle / low aircraft candidate for the ground anti-vehicle launcher roles (the ped handle
// handed to ped_fight).
struct VehicleTarget {
    KeroHandle h{};   // the ped to hand to ped_fight (occupant)
    int faction = -1;
    bool holdout = false;
    KeroVec3 pos{};
};

// Refresh the occupied-vehicle list once per retarget pass (every 3 s): Fighters riding in a vehicle (wanted
// cops, truce cops, moving-war crews, any car crew that converted), the addon cars currently carrying a crew,
// and low/landing aircraft pilots. Native cost: one vehicle_info per live addon car and aircraft that passes the
// cheap filters, plus aircraftPilot's driver read.
void collectVehicleTargets(std::vector<VehicleTarget>& out) {
    out.clear();
    if (!g_api || !hasWorld(g_api)) return;
    for (const Fighter& o : g_fighters) {
        if (!o.alive || o.despawned || o.animal || !o.inVehicle || o.allyAssist) continue;
        out.push_back(VehicleTarget{o.h, o.faction, o.holdout, o.pos});
    }
    for (const CarRun& c : g_cars) {
        if (!c.exists || c.state == CAR_EMPTY || c.faction < 0 || c.crewCount <= 0) continue;
        KeroVehicleInfoV1 vi{};
        vi.size = sizeof vi;
        if (g_api->vehicle_info(g_api->context, c.veh, &vi) != KEROSENE_OK || !vi.exists || vi.occupants <= 0 ||
            !handleValid(vi.driver))
            continue;
        // 0.5.13 review B5: only the car's own crew is a target (a converted crew is in the list above as
        // inVehicle Fighters; a player or bodyguard who takes a car over is never handed to ped_fight).
        bool inCrew = false;
        for (int i = 0; i < c.crewCount && i < kCarCrewCap; ++i)
            if (sameHandle(c.crew[i], vi.driver)) inCrew = true;
        if (!inCrew) continue;
        out.push_back(VehicleTarget{vi.driver, c.faction, c.crewHoldout[0], c.pos});
    }
    for (const AircraftRun& a : g_aircraft) {
        if (!a.exists || a.altitude < 0.f || a.altitude > kAvAirAltMax) continue;
        const KeroHandle pilot = aircraftPilot(a);
        if (!handleValid(pilot)) continue;
        out.push_back(VehicleTarget{pilot, a.faction, a.crewHoldout[0], a.pos});
    }
}

// Nearest hostile vehicle target within kAvRange, or an invalid handle when there is none (the caller then runs
// the normal foot targeting: a launcher fighter never idles waiting for a vehicle). Hostility is the truce/
// holdout-aware areEnemiesEx rule: paused partner gangs do not shoot each other's vehicles, truce police vehicles
// and wanted cop vehicles stay valid targets. The player and bodyguards are never in this list.
KeroHandle chooseVehicleTarget(const Fighter& f, const std::vector<VehicleTarget>& targets, float* distOut = nullptr) {
    KeroHandle best{};
    float bestD = kAvRange;
    for (const VehicleTarget& t : targets) {
        const float d = dist3(f.pos, t.pos);
        if (d > bestD) continue;
        if (!areEnemiesEx(f.faction, f.holdout, t.faction, t.holdout)) continue;
        bestD = d;
        best = t.h;
    }
    if (distOut) *distOut = bestD;
    return best;
}

// 0.5.13 anti-vehicle preference, called from retargetAll before chooseTarget. Returns true when it ordered the
// fighter onto a vehicle target (the normal foot target is then skipped this pass). Only fighters whose launcher
// is confirmed (launcherHash != 0) take part: the buster roll alone is not enough.
bool launcherVehicleOrderPass(Fighter& f, const std::vector<VehicleTarget>& targets) {
    if (f.aaRole || f.launcherHash == 0 || f.huntMode != 0) return false;  // 0.5.13 manhunt: hunters are ordered by manhuntPass
    float dist = 0.f;
    const KeroHandle vt = chooseVehicleTarget(f, targets, &dist);
    if (!handleValid(vt)) {
        ++g_launcherFootOrders;  // no vehicle in range: normal foot targeting below
        return false;
    }
    if (!launcherInHandNow(f)) {
        // Launcher holstered or another gun in hand: ask the worker to put the tracked launcher back in hand
        // (re-equip only, no ammo set and no refill) and let the normal foot order run this pass.
        queueLauncherEquip(f);
        return false;
    }
    if (g_api->ped_fight(g_api->context, f.h, vt) == KEROSENE_OK) {
        if (!f.launcherInHand) {
            f.launcherInHand = true;
            if (ammoWarnDue(AMMO_WARN_LAUNCHER))
                logf(KEROSENE_LOG_INFO, "launcher: faction %d fighter has launcher %08X in hand -> vehicle (%.0f m)",
                     f.faction, unsigned(f.launcherHash), dist);
        }
        ++g_launcherVehicleOrders;
        f.orderedPlayer = false;  // 0.5.13 wanted alliance: ordered at a vehicle, not the player
        return true;
    }
    return false;
}

// ---- 0.5.13-dev perf spread: stepped job state ------------------------------------------------------------
// The 0.5.13-dev perf pass moved every host-heavy periodic job off "all in one tick" onto small per-tick steps
// that share one ped_info budget (kPedInfoBudgetPerTick, priorities at hostPedInfo). Every stepped job keeps
// HANDLES, not vector indices, and re-finds the Fighter each tick (g_fighters can be erased, appended or
// reallocated between ticks by relocatePass, truce/wanted release, ally handling or stopWar). Each job also
// carries the war epoch and the settings/player it was started with; any change abandons the job cleanly
// (partial scans never make decisions) and the next due tick starts a fresh one.

// Fighter polling needs no job state: pollStep() picks due fighters straight from g_fighters by lastPolled (so
// erased fighters simply disappear and new ones are due at once, nothing to skip or invalidate).

// Truce ambient scan (1 Hz nominal): scan handles -> keep/release check of owned truce cops -> ambient adoption
// (or the adoption attempt that decides whether the truce can start) -> complete-scan decisions.
enum TrucePhase { TR_IDLE = 0, TR_SCAN, TR_CHECK, TR_ADOPT, TR_FINISH };
struct TruceJob {
    int phase = TR_IDLE;
    unsigned epoch = 0;
    bool activeAtStart = false;
    bool starting = false;
    bool havePlayer = false;
    KeroHandle player{};
    KeroVec3 centre{};
    float area = 0.f;
    int need = 0;
    int scanCount = 0, scanCursor = 0;
    KeroHandle scanList[kTruceScanCap];
    int ambientCount = 0;
    float ambientDist[kTruceScanCap];
    KeroVec3 ambientPos[kTruceScanCap];
    KeroHandle ambient[kTruceScanCap];
    int onFoot = 0, inVeh = 0;
    int copCount = 0, copCursor = 0;
    KeroHandle copList[kTruceScanCap];
    int adoptCursor = 0, adoptWant = 0, adopted = 0, adoptFailed = 0;
};
TruceJob g_truceJob;
double g_truceLastRuleAt = 0.0;  // g_elapsed of the last completed end-rule check (sinceLast accumulator)

// Wanted police adoption scan (started from wantedPass at its 1 Hz cadence).
struct WantedJob {
    bool active = false;
    unsigned epoch = 0;
    bool havePlayer = false;
    KeroHandle player{};
    KeroVec3 at{};
    float radius = 0.f;
    int want = 0;
    int scanCount = 0, cursor = 0;
    KeroHandle list[kBackupScanCap];
    int adopted = 0, failed = 0, inCars = 0;
};
WantedJob g_wantedJob;

// Recruit scan (2 s nominal cadence, kRecruitScanCap handles): candidates are validated, considered and adopted
// one budgeted ped_info at a time in the same order as the old single-tick loop; tallies/logs at completion.
constexpr int kRecruitScanCap = 64;
struct RecruitJob {
    bool active = false;
    unsigned epoch = 0;
    bool havePlayer = false;
    KeroHandle player{};
    KeroVec3 centre{};
    float radius = 0.f;
    int ambientSetting = 0;
    bool truceActive = false;
    bool backupActive = false;
    bool policeTruce = false;
    int scanCount = 0, cursor = 0;
    KeroHandle list[kRecruitScanCap];
    int rOwn = 0, rInfo = 0, rDead = 0, rFlags = 0, rLaw = 0, rGang = 0, rGangGroup = 0, rGangModel = 0,
        rOther = 0, rAdoptFail = 0, rNoSide = 0, rLawNoSide = 0, rGangNoSide = 0, rAdded = 0, rGangSex = 0,
        rLawSex = 0, rLawTruce = 0, rLawBackup = 0, rBudgetFull = 0;
    int firstCategory = -1;
    uint32_t firstSide = 0;
};
RecruitJob g_recruitJob;

// Retarget pass: preamble runs once at start, then kRetargetOrdersPerTick fighters per tick from a handle
// snapshot; a hold order whose ped_info read finds the shared budget empty is kept in deferred and retried on
// the next tick. A fighter retargetStep reaches before configureStep is configured here directly
// (configureFighter sets configured = true, so configureStep then skips its queued handle).
struct RetargetJob {
    bool active = false;
    unsigned epoch = 0;
    std::vector<KeroHandle> handles;
    size_t cursor = 0;
    std::vector<KeroHandle> deferred;
    std::vector<VehicleTarget> vehTargets;
    int noGunOrders = 0, noGunMelee = 0, noGunUnarmed = 0;
};
RetargetJob g_retargetJob;
// 0.5.13-dev perf follow-up: a periodic retarget restart that arrived while a pass was running. The running
// pass finishes the tail (never discarded), then starts exactly one fresh pass; cleared by retargetStep, by
// resetSpreadJobs (war stop/start/shutdown) and never set without a running pass. bool, so repeated 3 s ticks
// during a very slow pass (many fighters, low FPS) still start only one follow-up.
bool g_retargetPending = false;

// Abandon a truce job once. A start that already adopted cops (starting == true, truce not active yet) hands
// them back here: nothing else owns them until truceBeginAfterAdopt flips the truce on, so without this they
// would stay adopted truce cops with no truce. An active-truce job never releases here (endTruce/stopTruce
// and stopWar release their own). Called from truceJobStep (invalid job) and resetSpreadJobs (war stop/start,
// shutdown, which run before stopTruce/cleanup release the rest).
void truceJobDrop(TruceJob& j) {
    if (j.phase != TR_IDLE && j.starting && j.adopted > 0)
        releaseAllTrucePolice("truce start abandoned", true);
    j = TruceJob();
}

void resetSpreadJobs() {
    truceJobDrop(g_truceJob);
    g_wantedJob = WantedJob();
    g_recruitJob = RecruitJob();
    g_retargetJob = RetargetJob();
    g_retargetPending = false;
    g_configureQueue.clear();
    g_pedInfoBudgetLeft = 0;
    g_truceLastRuleAt = 0.0;
    g_perfAcc.reset();
    g_perfSumAt = 0.0;
}

void startWar() {
    endAllyAssist("war started");  // 0.5.13 review 2: an active encounter ends before a war starts (even if only in-flight spawns exist)
    if (!g_world) return;
    // A start while one runs is a restart: tear the old war (and its in-flight spawns and cars) down first.
    if (g_warActive || ownedPedCount() > 0 || !g_cars.empty() || !g_aircraft.empty() || !g_transports.empty() ||
        movingUsedSlots() > 0 || g_movingJobs.load() > 0)
        stopWar("War restarted.");
    if (!g_sidesMade) makeSides();
    bool sidesOk = true;
    for (int i = 0; i < kSideCount; ++i)
        if (!g_sides[i]) sidesOk = false;
    if (!sidesOk) {
        note("Ped War: World API sides are not available.");
        return;
    }

    KeroVec3 player{};
    if (g_api->player_pos(g_api->context, &player) != KEROSENE_OK) {
        note("Ped War: no player to build the zone around.");
        return;
    }
    // 0.5.13 ABI 1.16: Fixed at start only, the creator/free camera X/Y (Spooner Mode / Detached Freecam /
    // Ghost Observer) can place the zone centre when this host has freecam_pos. Camera height is ignored: the
    // player Z is kept so anchors, spawn centre and clampToZone stay at ground level. NOT_FOUND (no free camera) or
    // a missing call keeps the player position unchanged; any other failure logs once and falls back. Follow
    // player mode is unchanged, and every other player read stays on player_pos.
    if (g_zoneMode == 0 && KEROSENE_API_HAS(g_api, freecam_pos) && g_api->freecam_pos) {
        KeroVec3 camPos{};
        const int32_t frc = g_api->freecam_pos(g_api->context, &camPos);
        if (frc == KEROSENE_OK) {
            const float groundZ = player.z;
            player.x = camPos.x;  // camera X/Y only; Z stays the player's ground height
            player.y = camPos.y;
            player.z = groundZ;
            logLine(KEROSENE_LOG_INFO, "zone centre: creator/free camera X/Y (freecam_pos) with the player Z used for Fixed at start");
        } else if (frc != KEROSENE_NOT_FOUND) {
            logf(KEROSENE_LOG_WARNING, "zone centre: freecam_pos answered rc %d; falling back to the player position", int(frc));
        }
    }

    g_warSerial++;
    g_rndState = unsigned(std::time(nullptr)) ^ unsigned(g_warSerial * 2654435761u);
    buildPlans();
    // 0.5.7 moving war: snapshot the live settings for this war (Follow mode itself is checked live each tick).
    g_warMoving = g_movingWar != 0 && hasMovingWarApi();
    g_warMovingSpacing = kMovingSpacingChoices[clampInt(g_movingSpacingIdx, 0, 2)];
    g_warMovingLead = kMovingLeadChoices[clampInt(g_movingLeadIdx, 0, 2)];
    // 0.5.6 police truce: snapshot the live settings for this war. 0.5.10: every formation qualifies. A war with
    // at least one partner (non-law: gang or local) faction arms the truce; law war factions act as police and are
    // never partners or holdouts. Only a war with no partner at all, the adopt/release API or the holdout sides
    // missing skips it.
    g_warTruceNeed = kPoliceNeededChoices[clampInt(g_policeNeededIdx, 0, 4)];
    g_warTruceHoldoutPct = kTruceHoldoutChoices[clampInt(g_truceHoldoutIdx, 0, 3)];
    g_warTruceArea = kTruceAreaChoices[clampInt(g_truceAreaIdx, 0, 3)];  // 0.5.13: 0 = Warzone only
    g_warPoliceTruce = false;
    if (g_policeTruce) {
        int partners = 0;
        for (int i = 0; i < g_planCount; ++i)
            if (isPartnerFaction(i)) ++partners;
        if (partners < 1)
            logLine(KEROSENE_LOG_INFO, "police truce: skipped this war (no gang or local factions)");
        else if (!hasAdopt())
            logLine(KEROSENE_LOG_INFO, "police truce: skipped this war (ped_adopt/ped_release not available)");
        else if (!ensureHoldoutSides())
            logLine(KEROSENE_LOG_INFO, "police truce: skipped this war (holdout sides not available)");
        else
            g_warPoliceTruce = true;
    }
    // 0.5.8 wanted backup: snapshot the live settings for this war. 0.5.13 M3: eligibility is now "at least one
    // partner" (non-law: gang or local faction), like the Police truce, plus ped_adopt/ped_release and
    // wanted_get. A law war faction (Gangs vs Police) is not a partner - the gang partners still assist
    // against wanted cops (side 5) while the war's law faction stays an ordinary enemy.
    g_warBackupRadius = kBackupRadiusChoices[clampInt(g_backupRadiusIdx, 0, 2)];
    g_warBustersPct = kBusterChoices[clampInt(g_bustersIdx, 0, 2)];
    g_warWantedBackup = false;
    if (g_wantedBackup) {
        int partners = 0;
        for (int i = 0; i < g_planCount; ++i)
            if (isPartnerFaction(i)) ++partners;
        if (partners < 1)
            logLine(KEROSENE_LOG_INFO, "wanted backup: skipped this war (no partner factions)");
        else if (!hasAdopt())
            logLine(KEROSENE_LOG_INFO, "wanted backup: skipped this war (ped_adopt/ped_release not available)");
        else if (!KEROSENE_API_HAS(g_api, wanted_get))
            logLine(KEROSENE_LOG_INFO, "wanted backup: skipped this war (wanted_get not available)");
        else
            g_warWantedBackup = true;
    }

    const int perBase = 4 + g_intensity * 4;  // 4, 8, 12
    const int animalBase = g_includeAnimals ? 4 : 0;
    int animals = 0;
    if (g_includeAnimals)
        animals = animalBase + (perBase >= 8 ? 1 : 0) + (perBase >= 12 ? 1 : 0);
    const int limit = worldPedLimit();
    const int cap = std::min(g_maxTotal, limit);
    g_effectiveCap = cap;
    g_effectiveMaxAlive = std::min(g_maxAliveWave, cap);
    int per = perBase;
    if (per * g_planCount + animals > cap)
        per = std::max(1, (cap - animals) / std::max(1, g_planCount));
    g_perFaction = per;
    g_animalCount = std::min(animals, std::max(0, cap - per * g_planCount));
    for (int i = 0; i < g_planCount; ++i) g_plans[i].count = g_perFaction;
    if (g_maxTotal > limit || g_maxAliveWave > limit || perBase * g_planCount + animals > cap)
        logf(KEROSENE_LOG_INFO, "capped by Kerosene limit %d: max total %d, max alive %d, deploy %d",
             limit, g_maxTotal, g_maxAliveWave, perBase * g_planCount + animals);
    // 0.5.13 review low: the truce + wanted-cop reserves together never take more than half the ped cap, so a truce
    // that needs more cops than that can never start. Do not hold slots for it: disarm it for the war and say so once.
    if (g_warPoliceTruce && g_warTruceNeed > std::max(1, cap / 2)) {
        g_warPoliceTruce = false;
        logf(KEROSENE_LOG_INFO, "police truce off this war: needs %d truce police, more than half the ped cap (%d)",
             g_warTruceNeed, cap);
    }

    g_zoneCentre = player;
    g_spawnCentre = player;
    // 0.5.3: tighter ring at large radius. The placement helper scales its sample count with max_radius
    // (tries = maxR/10 + 8, up to 40), so 0.4-0.8 x 300 m (120-240 m, 32 samples) kept hitting the 0.8 s budget.
    // Now 0.35-0.5 x radius capped at 150 m: 105-150 m at 300 m radius, 23 samples.
    g_spawnMax = std::max(2.f, std::min(float(g_radius) * 0.5f, 150.f));
    g_spawnMin = std::max(1.f, std::min(float(g_radius) * 0.35f, g_spawnMax - 2.f));
    g_styleDirty = false;
    resetSpreadJobs();  // 0.5.13-dev perf spread: fresh jobs and timing totals for the new war
    g_fighters.clear();
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        despawnBatch(g_pending);
        g_pending.clear();
    }
    g_deaths = 0;
    g_elapsed = 0.0;
    g_pollTimer = 0.0;
    // 0.5.13 perf: staggered first-due offsets for the periodic passes (see pickPeriodicPass). A timer that starts
    // negative becomes due that many seconds later, so the 2/3/5 s passes do not land on the 1 s ticks.
    g_retargetTimer = -0.22;
    g_animalTimer = -0.05;
    g_wantedTimer = 0.0;
    g_waveTimer = 0.0;
    g_stalemateTimer = -0.10;
    g_zoneTimer = 0.0;
    g_stalemateDeaths = 0;
    g_stalemateHp = -1.f;
    g_lastDeathTime = 0.0;
    g_lastPushTime = -1.0;
    g_waveIndex = 0;
    g_waveSkipLogged = false;
    g_spawnFailed = false;
    g_cancelSpawn = false;

    // Fresh telemetry for this war.
    for (int i = 0; i < kSideCount; ++i) g_deathsByFaction[i] = 0;
    g_firstDeathTime = -1.0;
    g_spawnedTotal = 0;
    g_pushes = 0;
    g_wavesSent = 0;
    g_wantedClears = 0;
    g_telemetryTimer = -0.05;  // 0.5.13 perf: staggered first due (see pickPeriodicPass)
    g_perfLogAt = -1e9;
    g_wantedPhase = false;
    g_accuracyOk = g_accuracyFailed = 0;
    g_blipColourOk = g_blipColourFailed = 0;
    g_spawnLimitHit = false;
    g_carsSent = g_carsArrived = g_carsGaveUp = g_carsUnloaded = 0;
    g_carWavesSent = 0;
    g_carTimer = 0.0;
    g_carLimitHit = false;
    // 0.5.7 moving war: fresh runtime state per war; only the snapshot above feeds it.
    for (MovingSkirmish& s : g_moving) s = MovingSkirmish{};
    {
        std::lock_guard<std::mutex> lock(g_movingMutex);
        g_movingQueue.clear();
        g_movingProbeQueue.clear();
    }
    g_movingJobs = 0;
    g_movingReserve = 0;
    g_movingLimitHit = false;
    g_movingRolling = false;
    g_movingFastSec = g_movingSlowSec = 0.0;
    g_movingSampleTimer = 0.0;
    g_movingSampleTime = 0.0;
    g_movingSamplePos = KeroVec3{};
    g_movingHaveSample = false;
    g_movingHaveDir = false;
    g_movingDir = KeroVec3{};
    g_movingProbeInFlight = false;
    g_movingProbeDone = false;
    g_movingProbeOk = false;
    g_movingProbeVeh = KEROSENE_HANDLE_NONE;
    g_movingProbeAt = -1e9;
    g_movingPlayerTimer = 0.0;
    g_movingHaveTickPos = false;
    g_movingLastTickPos = KeroVec3{};
    g_movingSinceLastTime = 0.0;
    g_movingSinceLastDist = 0.f;
    g_movingLogTimer = 0.0;
    g_movingNoNodeAt = g_movingRivalNodeAt = g_movingBudgetAt = -1e9;
    g_movingVehLimitAt = g_movingSpawnFailAt = g_movingLandAt = g_movingNoPairAt = -1e9;
    g_movingTruceCancelAt = -1e9;
    g_movingSerial = 0;
    g_movingSent = g_movingConverted = g_movingCarsGone = 0;
    g_movingLastPair[0] = g_movingLastPair[1] = -1;
    g_movingPairCursor = 0;
    for (int i = 0; i < kSideCount; ++i) g_movingCarStyle[i] = 0;
    // 0.5.0 ambient recruits are per war too.
    g_recruitsAdopted = g_recruitsReleased = g_recruitsDied = 0;
    g_recruitAdoptedHandles.clear();
    g_recruitsLaw = g_recruitsGang = 0;
    g_recruitTimer = -0.12;  // 0.5.13 perf: staggered first due (see pickPeriodicPass)
    g_recruitLogTimer = -1e9;
    g_recruitBudgetLogged = false;
    g_recruitLimitedLogged = false;
    g_recruitScanLogged = false;
    g_recruitTruceSkipLogged = false;
    g_recruitLawBackupLogged = false;
    for (int i = 0; i < kMaxFactions; ++i) g_recruitSexLogged[i] = false;  // pw-female: per-war wrong-sex notes
    g_recruitSerial = 0;
    g_catchUpCount = 0;
    g_catchUpTimer = 0.0;
    g_slotLogTimer = -1e9;
    g_warEscalation = g_escalation != 0;  // per-war snapshot for the summary
    g_warEscMaxTier = clampInt(g_escMaxTier, 1, 4);  // 0.5.13 M1: Max tier snapshot (ramp cap, air waves, anti-air)
    g_backupNoPartnerLogged = false;
    // 0.5.5 finite ammo: per-war snapshot (on/off, budget and When Empty are frozen for the war's duration; every
    // arm site and the empty pass read only g_warFiniteAmmo / g_warAmmoBudgetIdx / g_warAmmoEmpty).
    g_warFiniteAmmo = g_finiteAmmo != 0;
    g_warAmmoBudgetIdx = clampInt(g_ammoBudgetIdx, 0, 3);
    g_warAmmoEmpty = clampInt(g_ammoEmpty, 0, 2);
    g_ammoEmptyCount = 0;
    g_ammoResupplied = 0;
    g_ammoCursor = 0;
    {
        std::lock_guard<std::mutex> lock(g_ammoResultMutex);
        g_ammoJobResults.clear();  // stale worker outcomes from the last war
    }
    {
        std::lock_guard<std::mutex> lock(g_seatGunResultMutex);
        g_seatGunResults.clear();  // 0.5.13 seat guns: stale trial verdicts from the last war
    }
    if (g_warFiniteAmmo && !hasAmmoSet())
        logLine(KEROSENE_LOG_WARNING,
                "ammo: Finite Ammo is on but this Kerosene has no ped_ammo_set; ammo stays infinite this war");
    else if (g_warFiniteAmmo)
        logf(KEROSENE_LOG_INFO, "ammo: finite, budget %d rounds per fighter, when empty: %s",
             ammoBudget(), g_warAmmoEmpty == 0 ? "melee" : g_warAmmoEmpty == 1 ? "retreat" : "resupply");
    // 0.5.6 police truce: fresh runtime state per war; only the snapshot above feeds it.
    g_truceActive = false;
    g_truceTimer = 0.0;
    g_truceStartAt = 0.0;
    g_truceCooldownUntil = 0.0;
    g_truceNoPoliceSec = 0.0;
    g_truceAmbient = 0;
    g_truceAmbientFoot = 0;
    g_truceAmbientInVeh = 0;
    g_truceAmbientPeak = 0;
    g_truceStarts = 0;
    g_trucePoliceKilled = 0;
    g_trucePoliceReleased = 0;
    g_truceSeconds = 0.0;
    g_truceRelFailLogged = false;
    g_truceReleaseWarnAt = g_truceAdoptWarnAt = g_truceCapWarnAt = g_truceStartWarnAt = -1e9;
    g_truceScanWarnAt = -1e9;
    g_truceNoWideLogged = false;
    g_truceWideReclaimUntil = 0.0;
    // 0.5.8 wanted backup: fresh runtime state per war; only the snapshot above feeds it.
    g_backupTimer = 0.0;
    g_backupWantedAt = -1e9;
    g_backupEpisode = false;
    g_backupLooking = false;
    // 0.5.12: heat-lookup hold and the per-tick wanted snapshot start clean
    g_backupLookStartAt = 0.0;
    g_wantedSnap = WantedSnapshot{};
    // 0.5.13 wanted alliance and hostile-to-player probe: fresh per war.
    g_wantedAllyActive = false;
    g_wantedAllyAt = -1e9;
    g_wantedAllyLooking = false;
    g_wantedAllyLookAt = 0.0;
    g_playerRelTimer = 0.0;
    g_allyPlayerPed = KeroHandle{};
    g_allyOnCount = g_allyOffCount = 0;
    g_hostileDetected = g_hostileCorrected = g_hostileHold = 0;
    g_hostileSkipped = g_hostileRecur = 0;
    g_hostileByRole[0] = g_hostileByRole[1] = g_hostileByRole[2] = 0;
    g_hostileLogAt = -1e9;
    g_hostileCursor = 0;
    g_hostileHurt = g_retaliationWindows = g_retaliationHeld = 0;
    g_clearOk = g_clearFailed = g_reissued = 0;
    g_hostileHeldOk = 0;
    g_forgetOk = g_forgetRefused = g_forgetFailed = 0;
    g_playerLostLogged = false;
    g_backupOrderTimer = -0.33;  // 0.5.13 perf: staggered first due (see pickPeriodicPass)
    g_backupOrderCursor = 0;
    g_backupStarts = 0;
    g_backupCopsAdopted = 0;
    g_backupCopsKilled = 0;
    g_backupCopsReleased = 0;
    g_backupOrders = 0;
    g_backupBusterOrders = 0;
    g_backupBustersArmed = 0;
    g_backupBustersFallback = 0;
    g_backupSeconds = 0.0;
    for (int i = 0; i < kMaxFactions; ++i) g_backupBusterCounter[i] = 0;
    g_backupAdoptWarnAt = g_backupCapWarnAt = g_backupReleaseWarnAt = g_backupArmWarnAt = -1e9;
    {
        std::lock_guard<std::mutex> lock(g_busterArmMutex);
        g_busterArmResults.clear();
    }
    g_busterArmQueued.clear();
    // 0.5.8 review M2: a buster job from an earlier war may still be running; its result is dropped because its
    // job id no longer matches (or the results list is empty), so the flag starts clean for this war.
    g_busterArmBusy = false;
    g_busterArmJobId = 0;
    g_backupOrderLogAt = -1e9;
    g_upgradeNextAt = 0.0;  // 0.5.13 (D): upgrade pacing starts fresh
    // 0.5.12 review: every faction tries its explicit (gender-pool) crew model again this war.
    for (int i = 0; i < kSideCount; ++i) g_crewModelFailed[i].store(false);
    clearAaRoles();
    g_aaTimer = -0.30;  // 0.5.13 perf: staggered first due (see pickPeriodicPass)
    g_aaDowned = 0;
    g_launcherConfirmed = g_launcherAirOrders = g_launcherVehicleOrders = g_launcherFootOrders = 0;
    g_launcherEquipOrders = g_launcherResupplies = g_launcherDrySkips = g_launcherAssigns = 0;
    g_launcherRoleEnds = g_launcherArmFails = 0;
    g_resupplyQueued = g_resupplyFailed = g_resupplyDied = 0;
    invalidateTransportPlaces();  // discard any in-flight scan; rescan for the new zone on the first tick
    g_trPlacesScanAt = -1e9;
    // Pursuit history is per war: fresh cooldowns/episodes, no carry-over from the last fight.
    for (int i = 0; i < kSideCount; ++i) g_pursuit[i] = FactionPursuit{};
    for (int i = 0; i < kMaxFactions; ++i) g_holdoutPursuit[i] = FactionPursuit{};
    for (int i = 0; i < kPursuitMemo; ++i) {
        g_pursueMemo[i] = PursuitMemo{};
        g_pursueEpisode[i] = PursuitEpisode{};
    }
    g_pursueTimer = -0.10;  // 0.5.13 perf: staggered first due, in step with g_stalemateTimer (see pickPeriodicPass)
    g_pursuitCursor = 0;
    g_pursuitOrders = 0;
    g_pursuitFights = 0;
    g_pursuingCount = 0;
    g_engagedCount = 0;
    g_carJobs = 0;
    g_carReserve = 0;
    g_spawnSerial = 0;
    g_stackedSpawns = 0;
    // Escalation and aircraft bookkeeping per war.
    g_escUpgrades = 0;
    g_weaponOk = 0;
    g_weaponFailed = 0;
    for (int i = 0; i < T4K_KIND_COUNT; ++i) g_t4KindGiven[i].store(0);  // 0.5.13 gear-weapons: per-war T4 mix counts
    g_armNoWeaponSeen = 0;  // 0.5.12: no-weapon arm checks, melee fallback gives, failed fallback gives
    g_meleeFallbackGiven = 0;
    g_meleeFallbackFailed = 0;
    // 0.5.4: counters are per war; the learned hash blacklist is not. It stays for the whole addon session so
    // the next war does not spend three failed gives rediscovering a bad hash. addonInit clears it on reload.
    g_airSent = g_airLost = g_airRappelled = 0;
    g_huntOrders = g_huntMoves = g_huntFights = g_huntSearches = g_huntStuckTotal = 0;  // 0.5.13 manhunt
    g_huntIdlePeds = g_huntIdleDetects = g_huntIdleUp = g_huntIdleCloseIns = g_huntIdleSwitches = 0;  // 0.5.13 idle-in-combat counters, per war
    if (g_huntAllyOn)  // an ally call already hunting when this war starts: re-base its summary counters (zero now)
        for (int& b : g_huntAllyBase) b = 0;
    g_huntWarStarts = g_huntDeathsActive = 0;
    g_huntWarTime = 0.0;
    g_huntAmbientCount = 0;
    g_airAttackOrders = g_airAttackFailed = 0;  // 0.5.13 air combat counters
    g_seatGunUnknown = g_seatGunFallback = g_seatGunSkipped = 0;  // 0.5.13 seat guns: per war
    for (int i = 0; i < kSeatGunCandidateCount; ++i) g_seatGunHeld[i] = g_seatGunRefused[i] = 0;
    g_airSeatCombatEnabled = g_airSeatCombatFailed = 0;
    g_airSeatCombatMissingLogged = g_airSeatCombatFailLogged = false;
    g_truceLastDeathAt = 0.0;
    g_truceNoDeathWarnAt = -1e9;
    g_airJobs = 0;
    g_airReserve = 0;
    g_airTimer = double(g_carInterval) * 0.5;
    g_airWavesSent = 0;
    g_rhinoSent = false;
    // Transport reinforcement bookkeeping per war; the places cache refreshes on the first wave.
    g_trSent[0] = g_trSent[1] = g_trSent[2] = g_trSent[3] = g_trSent[4] = 0;
    g_trArrived[0] = g_trArrived[1] = g_trArrived[2] = g_trArrived[3] = g_trArrived[4] = 0;
    g_trUnloaded[0] = g_trUnloaded[1] = g_trUnloaded[2] = g_trUnloaded[3] = g_trUnloaded[4] = 0;
    g_trGaveUp[0] = g_trGaveUp[1] = g_trGaveUp[2] = g_trGaveUp[3] = g_trGaveUp[4] = 0;
    g_trFall[0] = g_trFall[1] = g_trFall[2] = g_trFall[3] = g_trFall[4] = 0;
    g_trJobs = 0;
    g_trReserve = 0;
    g_trSerial = 0;
    g_trRotate = 0;
    g_boatFailValid = false;  // 0.5.13 (C): a new war forgets where boats last had no water/shore
    g_boatFailPos = KeroVec3{};
    g_trTrainWaves = 0;  // the saved value is never honoured in this build
    logLine(KEROSENE_LOG_WARNING, "trains are disabled (unsafe in this game build)");  // 0.5.13 L3: logLine adds the prefix
    for (int i = 0; i < 5; ++i) g_trTypeJobs[i] = 0;
    invalidateTransportPlaces();
    g_escTier = g_escalation ? std::min(g_warEscMaxTier, g_escStartTier) : -1;
    g_escTierLogged = -1;
    // 0.5.13 gear accuracy: fresh tier-4 gang boost state for this war (nothing carries over).
    g_gangAccBoosted = 0;
    g_gangAccFailed = 0;
    g_gangAccLogged = false;
    {
        std::lock_guard<std::mutex> lock(g_armMutex);
        g_armPending.clear();
        g_upgradeActive.clear();  // lane 1: no in-flight upgrade mark survives this boundary
    }
    g_armBusy = false;
    g_armBusyEpoch.store(0);  // 0.5.13 review low: an older war's job cannot own (or clear) this war's busy flag
    g_upgradeNextAt = 0.0;
    // 0.5.13 (D): pacing starts fresh
    g_upgradeKept = 0;
    // 0.5.13 review M2: tier-rise outcomes for the summary
    g_upgradeRearmed = 0;
    {
        std::lock_guard<std::mutex> lock(g_spawnPosMutex);
        g_usedSpawnPositions.clear();
        g_usedSpawnAlive.clear();
    }
    {
        std::lock_guard<std::mutex> lock(g_carNodeMutex);
        g_carNodeUses.clear();
        g_movingNodeUses.clear();
    }

    const float step = 2.f * kPi / float(std::max(1, g_planCount));
    const float sectorBase = rndAngle();
    for (int i = 0; i < kMaxFactions; ++i) {
        float raw = sectorBase + step * float(i);
        raw -= 2.f * kPi * std::floor(raw / (2.f * kPi));
        g_sectorAngle[i] = raw;
    }
    for (int i = 0; i < kMaxFactions; ++i) g_anchor[i] = factionAnchor(i, g_zoneCentre);
    for (int i = 0; i < g_planCount; ++i)
        logf(KEROSENE_LOG_INFO, "faction %d: sector %.0f deg, anchor %.0f m from zone", i,
             double(g_sectorAngle[i] * 180.f / kPi), double(dist3(g_anchor[i], g_zoneCentre)));

    // 0.5.13 wanted alliance: read the wanted state first so a war that starts while the player is wanted opens
    // with the gang sides already the player's companions (every role, Target and Join faction A included).
    refreshWantedState();
    g_wantedWasZero = g_wantedSnap.wanted == 0;
    updateWantedAlliance(true);
    applyRelations();
    g_havePlayer = findPlayer(&g_player);  // 0.5.13 ABI 1.15: player_ped (the old scan never found the player)
    if (g_havePlayer) g_allyPlayerPed = g_player;
    applyPlayerRelations();

    // Once per war: the relation result codes, and the fact that ped current target cannot be read.
    if (hasPlayerRelation())
        logf(KEROSENE_LOG_INFO, "player_side_relation codes: %d %d %d %d %d", g_playerRelationCode[0],
             g_playerRelationCode[1], g_playerRelationCode[2], g_playerRelationCode[3], g_playerRelationCode[4]);
    else
        logf(KEROSENE_LOG_INFO, "player_side_relation not available in this Kerosene");
    if (hasPedTargetsPlayer())
        logLine(KEROSENE_LOG_INFO, "ped current target: ped_targets_player probe available (friendly fighters attacking the player are detected and corrected)");
    else
        logLine(KEROSENE_LOG_INFO, "ped current target: the World API has no target getter, so this cannot be checked");
    {
        // Once per war: which ABI 1.15 calls this Kerosene lacks, and the fallback each one uses.
        char miss[320];
        miss[0] = 0;
        if (!hasPlayerPedApi()) strcat_s(miss, sizeof miss, " player_ped(scan fallback)");
        if (!hasPlayerRelationEx()) strcat_s(miss, sizeof miss, " player_side_relation_ex(player_side_relation fallback)");
        if (!hasClearTasks()) strcat_s(miss, sizeof miss, " ped_clear_tasks(no task clear)");
        if (!hasHurtByPlayer()) strcat_s(miss, sizeof miss, " ped_hurt_by_player(no hurt probe)");
        if (!hasForgetPlayerApi()) strcat_s(miss, sizeof miss, " ped_forget_player(ped_clear_tasks fallback)");
        if (miss[0]) logf(KEROSENE_LOG_INFO, "api 1.15 missing:%s", miss);
        else logLine(KEROSENE_LOG_INFO, "api 1.15 calls present: player_ped, player_side_relation_ex, ped_clear_tasks, ped_hurt_by_player, ped_forget_player");
    }

    g_warActive = true;
    g_coverHintLogged = false;
    const unsigned epoch = ++g_warEpoch;
    resetWaveReserve(epoch);  // 0.5.13 review M1: no in-flight wave peds from the last war
    g_spawnNoSafe = false;
    g_noSafeDeployMask = 0;
    for (int i = 0; i < kMaxFactions; ++i) g_waveAnchorCooldownUntil[i].store(0.0);
    {
        std::lock_guard<std::mutex> lock(g_noticeMutex);
        g_pendingNotices.clear();  // 0.5.13 spawn balance: no queued note survives into a new war
    }
    refreshStartLabel();
    char line[160];
    std::snprintf(line, sizeof line, "Ped War: deploying %d x %d fighters%s.", g_planCount, g_perFaction,
                  g_animalCount > 0 ? " (with animals)" : "");
    note(line);

    logf(KEROSENE_LOG_INFO,
         "settings: intensity %s, factions %d, formation %s, style %s, role %s, radius %d m, mode %s, end %s, "
         "duration %d s, waves %s (%d s, %d per wave, max alive %d), max total %d, cap %d",
         intensityName(), g_planCount, formationName(), styleName(), roleName(), g_radius, modeName(), endName(),
         g_duration, g_waves ? "on" : "off", g_waveInterval, g_waveSize, g_effectiveMaxAlive, g_maxTotal,
         g_effectiveCap);
    logf(KEROSENE_LOG_INFO, "pursue %s (%s, engage %d m)", g_pursue ? "on" : "off", pursuitModeName(),
         g_engageRange);
    // 0.5.13 B: what the two ped-slot reserves add up to this war (same split every room check uses).
    {
        int rTruce = 0, rWanted = 0;
        reserveSplit(g_effectiveCap, rTruce, rWanted);
        if (g_warPoliceTruce || rWanted > 0)
            logf(KEROSENE_LOG_INFO,
                 "ped reserves: %d slot(s) for truce police + %d slot(s) for wanted cops = %d of cap %d "
                 "(truce and wanted-cop reserves together never exceed half the cap)",
                 rTruce, rWanted, rTruce + rWanted, g_effectiveCap);
    }
    if (g_warPoliceTruce)
        logf(KEROSENE_LOG_INFO,
             "police truce on (need %d, holdouts %d%%, truce area %.0f m%s, reserving up to %d ped slots for truce police)",
             g_warTruceNeed, g_warTruceHoldoutPct, double(truceAreaRadius()),
             g_warTruceArea > 0 ? "" : " (warzone only)",
             std::min(g_warTruceNeed, std::max(0, (g_effectiveCap > 0 ? g_effectiveCap
                                                                       : std::min(g_maxTotal, worldPedLimit())) /
                                                      2)));  // 0.5.13 M2
    else
        logLine(KEROSENE_LOG_INFO, "police truce off");
    if (g_warWantedBackup)
        logf(KEROSENE_LOG_INFO,
             "wanted backup on (radius %d m, vehicle busters %d%%, end delay %d s, reserving up to %d ped slots for wanted cops; %s)",
             g_warBackupRadius, g_warBustersPct, int(kBackupEndDelay), kWantedReserveCops,
             KEROSENE_API_HAS(g_api, wanted_state_get)
                 ? "wanted + score + heat states (wanted_state_get)"
                 : "wanted stars only (wanted_get, no wanted_state_get)");
    else
        logLine(KEROSENE_LOG_INFO, "wanted backup off");
    if (g_wantedAllyActive) {
        char allyState[96];
        logf(KEROSENE_LOG_INFO,
             "alliance: war starts while the player is wanted (%s, role %s): gang factions are the player's "
             "companions from the first orders",
             wantedStateText(allyState, sizeof allyState), roleName());
    } else {
        logLine(KEROSENE_LOG_INFO, "alliance: player not wanted at war start; role relations apply");
    }
    logf(KEROSENE_LOG_INFO, "car waves %s (%d s, %d per wave, crew %d, max %d alive, police %s)%s",
         g_carWaves ? "on" : "off", g_carInterval, g_carsPerWave, g_crewPerCar, g_maxCarsAlive,
         g_policeCars ? "on" : "off", hasCars() ? "" : "; vehicle World API missing, disabled");
    if (g_warMoving)
        logf(KEROSENE_LOG_INFO, "moving war on (follow mode only, spacing %d s or %d m, lead %d m)",
             g_warMovingSpacing, g_warMovingSpacing * int(kMovingDistPerSec), g_warMovingLead);
    else if (g_movingWar)
        logLine(KEROSENE_LOG_INFO, "moving war off (vehicle World API missing)");
    else
        logLine(KEROSENE_LOG_INFO, "moving war off");
    logf(KEROSENE_LOG_INFO, "escalation %s (step %d min, tier %d->%d, upgrade %s, aircraft %s)",
         g_escalation ? "on" : "off", g_escStepMin, g_escStartTier, g_warEscMaxTier,
         g_escUpgrade ? "on" : "off", g_escAircraft ? "on" : "off");
    if (g_escalation) {
        const int tier = std::min(g_warEscMaxTier, g_escStartTier);
        logf(KEROSENE_LOG_INFO, "escalation tier %d (weapons %d, vehicles %d)", tier, tier, tier);
        g_escTierLogged = tier;
        char esc[96];
        std::snprintf(esc, sizeof esc, "Ped War: escalation tier %d.", tier);
        note(esc);
    }
    // 0.5.13 M1: air waves need the tier ramp to reach 3. With Escalation off or a Max tier below 3 no
    // aircraft will launch and anti-air stays inert this war - say so once here instead of a skip log every
    // car interval.
    if (g_escAircraft && hasAircraft() && (!g_escalation || g_warEscMaxTier < 3))
        logf(KEROSENE_LOG_INFO, "aircraft skipped: needs Escalation max tier 3+ (this war %s)",
             g_escalation ? "max tier below 3" : "escalation off");
    logf(KEROSENE_LOG_INFO, "spawn near cover %s%s", coverActive() ? "on" : "off",
         kSpawnCoverSupported ? "" : " (needs a newer Kerosene header)");
    if (coverActive()) {
        for (int i = 0; i < g_planCount; ++i) {
            const int enemy = nearestEnemyFaction(i, g_anchor[i], g_anchor);
            if (enemy >= 0)
                logf(KEROSENE_LOG_INFO, "spawn near cover on, faction %d facing faction %d anchor (%.0f m)", i,
                     enemy, dist3(g_anchor[i], g_anchor[enemy]));
        }
        if (g_animalCount > 0) {
            const int enemy = nearestEnemyFaction(kAnimalFaction, g_zoneCentre, g_anchor);
            if (enemy >= 0)
                logf(KEROSENE_LOG_INFO, "spawn near cover on, animals facing faction %d anchor", enemy);
        }
        noteCoverStyleHint();
    }
    for (int i = 0; i < g_planCount; ++i) {
        char models[320];
        models[0] = 0;
        for (int k = 0; k < g_plans[i].modelCount; ++k) {
            if (k) std::strncat(models, ", ", sizeof models - std::strlen(models) - 1);
            std::strncat(models, g_plans[i].models[k], sizeof models - std::strlen(models) - 1);
        }
        logf(KEROSENE_LOG_INFO, "faction %d: %s, %d peds, models %s", i, g_plans[i].label, g_plans[i].count, models);
        // pw-female lane: state the sex restriction next to the model list ("female only (M models)").
        if (g_plans[i].gender != 0)
            logf(KEROSENE_LOG_INFO, "faction %d: %s (%d models)", i, genderName(g_plans[i].gender),
                 g_plans[i].modelCount);
    }
    if (g_animalCount > 0) logf(KEROSENE_LOG_INFO, "animals: %d peds, models %s", g_animalCount, kAnimalModels[0]);
    StartCtx* ctx = new StartCtx;
    ctx->epoch = epoch;
    ctx->planCount = g_planCount;
    for (int i = 0; i < g_planCount; ++i) ctx->plans[i] = g_plans[i];
    ctx->animalPlan = g_animalPlan;
    ctx->animals = g_animalCount;
    ctx->centre = g_spawnCentre;
    for (int i = 0; i < kMaxFactions; ++i) ctx->anchors[i] = g_anchor[i];
    for (int i = 0; i < kMaxFactions; ++i)
        for (int s = 0; s < kAnchorSteps; ++s) ctx->altAnchors[i][s] = factionAnchorAt(i, ctx->centre, s);
    for (int s = 0; s < kAnchorSteps; ++s) ctx->anchorDist[s] = anchorDistanceForStep(s);
    for (int i = 0; i < kMaxFactions; ++i) ctx->sides[i] = spawnSideFor(i);
    ctx->minRadius = g_spawnMin;
    ctx->maxRadius = g_spawnMax;
    ctx->reserve = ctx->animals;  // 0.5.13 review M1: every ped this deployment still has to spawn is in flight
    for (int i = 0; i < g_planCount; ++i) ctx->reserve += g_plans[i].count;
    addWaveReserve(epoch, ctx->reserve);
    if (g_api->post_job(g_api->context, "Ped War: deploy", startJob, ctx) != KEROSENE_OK) {
        releaseWaveReserve(epoch, ctx->reserve);
        delete ctx;
        g_warActive = false;
        g_cancelSpawn = true;
        refreshStartLabel();
        note("Ped War: the worker queue is full. Try again.");
    }
}

void stopWar(const char* reason) {
    manhuntClearAll(false);  // 0.5.13 manhunt: no hunt order survives a war stop
    endAllyAssist("war stopped");  // 0.5.13 review 2: before the idle early return as well
    if (!g_warActive && ownedPedCount() == 0 && g_cars.empty() && g_aircraft.empty() && g_transports.empty() &&
        movingUsedSlots() == 0 && g_movingJobs.load() <= 0) {
        // Even an idle stop reports the (empty) cleanup, so every stop path has the same confirmation line.
        logf(KEROSENE_LOG_INFO, "cleanup removed 0 peds, 0 cars, 0 aircraft, 0 blips, 0 sides reset");
        logf(KEROSENE_LOG_INFO, "cleanup also removed 0 transport vehicle(s)");
        if (reason) note(reason);
        return;
    }

    // Capture the result before anything is despawned.
    int alivePer[kSideCount] = {};
    for (int i = 0; i < kSideCount; ++i) alivePer[i] = factionAlive(i);
    int winner = -1, best = 0;
    bool tie = false;
    for (int i = 0; i < g_planCount; ++i) {
        if (alivePer[i] > best) {
            best = alivePer[i];
            winner = i;
            tie = false;
        } else if (alivePer[i] == best && alivePer[i] > 0) {
            tie = true;
        }
    }
    const double duration = g_elapsed;
    const int deaths = g_deaths;
    int deathsPer[kSideCount];
    for (int i = 0; i < kSideCount; ++i) deathsPer[i] = g_deathsByFaction[i];
    const double firstDeath = g_firstDeathTime;
    const int pushes = g_pushes;
    const int wavesSent = g_wavesSent;
    const int spawned = g_spawnedTotal;
    const int carsSent = g_carsSent, carsArrived = g_carsArrived;
    const int carsGaveUp = g_carsGaveUp, carsUnloaded = g_carsUnloaded;
    const int airSent = g_airSent, airLost = g_airLost, airRappelled = g_airRappelled;
    const int airAttackOrd = g_airAttackOrders, airAttackFail = g_airAttackFailed;  // 0.5.13 air combat summary
    int airSeatOn = 0;  // 0.5.13 review 7: only living passengers of live aircraft
    for (const AircraftRun& ar : g_aircraft)
        for (int ac = 1; ac < ar.crewCount && ac < kAirCrewCap; ++ac) {
            if (!ar.crewSeatCombat[ac] || !handleValid(ar.crew[ac])) continue;
            KeroPedInfoV1 api{};
            api.size = sizeof api;
            if (g_api && hostPedInfo(ar.crew[ac], &api) == KEROSENE_OK && api.alive) ++airSeatOn;
        }
    const int airSeatFail = g_airSeatCombatFailed;  // ABI 1.17 seat combat
    int airSeatGunHeld[kSeatGunCandidateCount], airSeatGunRefused[kSeatGunCandidateCount];  // 0.5.13 seat guns summary
    for (int i = 0; i < kSeatGunCandidateCount; ++i) {
        airSeatGunHeld[i] = g_seatGunHeld[i];
        airSeatGunRefused[i] = g_seatGunRefused[i];
    }
    const int airSeatGunUnknown = g_seatGunUnknown, airSeatGunFallback = g_seatGunFallback;
    const int airSeatGunSkipped = g_seatGunSkipped;
    int trSent[5], trArrived[5], trUnloaded[5], trGaveUp[5], trFall[5];
    for (int i = 0; i < 5; ++i) {
        trSent[i] = g_trSent[i];
        trArrived[i] = g_trArrived[i];
        trUnloaded[i] = g_trUnloaded[i];
        trGaveUp[i] = g_trGaveUp[i];
        trFall[i] = g_trFall[i];
    }
    const int maxTier = g_escTierLogged;
    const int upgrades = g_escUpgrades;
    const int ammoEmpty = g_ammoEmptyCount, ammoResupplied = g_ammoResupplied;
    const int weaponOk = g_weaponOk.load(), weaponFailed = g_weaponFailed.load();
    // 0.5.12: no-weapon fallback counters for the summary (arm checks that found no weapon in hand, bat gives).
    const int armNoWeapon = g_armNoWeaponSeen.load(), meleeGiven = g_meleeFallbackGiven.load();
    const int meleeFailed = g_meleeFallbackFailed.load();
    const int aaGunners = g_aaGunners, aaDowned = g_aaDowned;
    const int lConfirmed = g_launcherConfirmed, lAirOrders = g_launcherAirOrders;
    const int lVehOrders = g_launcherVehicleOrders, lFootOrders = g_launcherFootOrders;
    const int lEquips = g_launcherEquipOrders, lResupplies = g_launcherResupplies;
    const int lDrySkips = g_launcherDrySkips, lAssigns = g_launcherAssigns;
    const int lRoleEnds = g_launcherRoleEnds, lArmFails = g_launcherArmFails;
    const int rQueued = g_resupplyQueued, rFailed = g_resupplyFailed, rDied = g_resupplyDied;
    // 0.5.13 wanted alliance and hostile-to-player probe counters for the summary.
    const int allyOn = g_allyOnCount, allyOff = g_allyOffCount;
    const int hostileSeen = g_hostileDetected, hostileFixed = g_hostileCorrected, hostileHoldN = g_hostileHold;
    const int hostileSkipN = g_hostileSkipped, hostileRecurN = g_hostileRecur;
    const int hostileR0 = g_hostileByRole[0], hostileR1 = g_hostileByRole[1], hostileR2 = g_hostileByRole[2];
    const int hostileHurtN = g_hostileHurt, retaliWindows = g_retaliationWindows, retaliHeld = g_retaliationHeld;
    const int clearsOk = g_clearOk, clearsFailed = g_clearFailed, reissuedN = g_reissued;
    const int heldOkN = g_hostileHeldOk;
    const int forgetOkN = g_forgetOk, forgetRefusedN = g_forgetRefused, forgetFailedN = g_forgetFailed;
    const bool truceEligible = g_warPoliceTruce;  // per-war snapshot for the summary line
    const int truceAmbientPeak = g_truceAmbientPeak;  // 0.5.9: peak unadopted ambient law count this war
    const bool movingOn = g_warMoving;
    // 0.5.7: per-war snapshot for the moving summary line
    const int movingSent = g_movingSent, movingConverted = g_movingConverted;
    const int movingCarsBefore = g_movingCarsGone;
    // 0.5.8: wanted backup counters for the summary (released is taken after the release below).
    const bool backupOn = g_warWantedBackup;
    const int backupStarts = g_backupStarts, backupAdopted = g_backupCopsAdopted, backupKilled = g_backupCopsKilled;
    const int backupOrders = g_backupBusterOrders;
    const double backupSeconds = g_backupSeconds;

    g_warActive = false;
    resetSpreadJobs();  // 0.5.13-dev perf spread: abandon every partial scan/order/configure job at once
    g_cancelSpawn = true;
    ++g_warEpoch;
    resetWaveReserve(g_warEpoch.load());  // 0.5.13 review M1: queued waves/relocates will drop on their epoch check
    // 0.5.13 gear accuracy: drop the tier-4 gang boost state at war stop (the next war starts clean). g_escTier
    // is deliberately left alone here (it is not this lane's state; startWar sets it afresh).
    g_gangAccBoosted = 0;
    g_gangAccFailed = 0;
    g_gangAccLogged = false;
    // 0.5.13 review low: drop pending arm/upgrade work at war stop (not only at start); an arm job still in flight
    // belongs to the old epoch, so its results are ignored and it cannot clear the next war's busy flag.
    {
        std::lock_guard<std::mutex> lock(g_armMutex);
        g_armPending.clear();
        g_upgradeActive.clear();  // lane 1: no in-flight upgrade mark survives this boundary
    }
    g_armBusy = false;
    g_armBusyEpoch.store(0);
    g_upgradeNextAt = 0.0;
    {
        std::lock_guard<std::mutex> lock(g_ammoResultMutex);
        g_ammoJobResults.clear();
    }
    {
        std::lock_guard<std::mutex> lock(g_seatGunResultMutex);
        g_seatGunResults.clear();  // 0.5.13 seat guns: drop in-flight trial verdicts at war stop
    }
    const int sidesReset = resetPlayerRelations();
    refreshStartLabel();
    clearAaRoles();
    // 0.5.5: finite-ammo restores are worker-only (ped_ammo_set): spawned fighters are restored in cleanupJob
    // (posted by cleanupNow below), adopted recruits in ammoReleaseJob (posted by releaseRecruit just below).
    releaseAllRecruits("war stopped");  // adopted peds go back to the game, never despawned
    // 0.5.6 police truce: release adopted truce police (never despawned), drop holdout flags and put the normal
    // relation matrix back so the next war starts clean.
    stopTruce("war stopped");
    g_truceAmbient = g_truceAmbientFoot = g_truceAmbientInVeh = 0;  // 0.5.9: no scan runs once the war stops
    g_truceWideReclaimUntil = 0.0;  // 0.5.13 M3
    releaseAllWantedCops("war stopped", false);  // 0.5.8: ped_release, entries kept despawned (cleanup skips them)
    // 0.5.3: snapshot the recruit counters after the release above, so recruits released because the war stopped
    // are counted in the summary (W4 said "released 0" while "recruit released (war stopped)" was logged).
    const int recruitsAdopted = g_recruitsAdopted, recruitsReleased = g_recruitsReleased;
    const int recruitsDied = g_recruitsDied;
    const int truceStarts = g_truceStarts, trucePoliceKilled = g_trucePoliceKilled,
              trucePoliceReleased = g_trucePoliceReleased;
    const int backupReleased = g_backupCopsReleased;
    const double truceSeconds = g_truceSeconds;
    invalidateTransportPlaces();
    // discard an in-flight places scan from this war

    int blips = 0;
    for (Fighter& f : g_fighters) {
        if (f.blip > 0) ++blips;
        removeBlip(f);
    }
    // Cars go on every stop path too; despawn evicts whoever is still inside.
    int carBlips = 0;
    int cars = cleanupCars(&carBlips);
    blips += carBlips;
    int airBlips = 0;
    const int aircraft = cleanupAircraft(&airBlips);
    blips += airBlips;
    const int transportVeh = cleanupTransports();
    // 0.5.7 moving war: unconverted skirmish crew, tracked skirmish cars and queued spawns go here, before the
    // fighter cleanup; converted crew are ordinary Fighters in g_fighters and leave through doomed below.
    const MovingCleanup movingCleanup = releaseMovingSkirmishes("war stopped");
    cars += movingCleanup.vehicles;
    blips += movingCleanup.blips;

    std::vector<Fighter> doomed;
    doomed.swap(g_fighters);
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        for (Fighter& f : g_pending) doomed.push_back(f);
        g_pending.clear();
    }
    int peds = 0;
    for (const Fighter& f : doomed)
        if (handleValid(f.h) && !f.despawned) ++peds;
    cleanupNow(doomed);
    logf(KEROSENE_LOG_INFO, "cleanup removed %d peds, %d cars, %d aircraft, %d blips, %d sides reset", peds, cars,
         aircraft, blips, sidesReset);
    logf(KEROSENE_LOG_INFO, "cleanup also removed %d transport vehicle(s)", transportVeh);

    if (winner >= 0 && !tie)
        logf(KEROSENE_LOG_INFO, "war ended (%s): winner faction %d (%s), duration %.0f s, deaths %d", reason,
             winner, g_plans[winner].label, duration, deaths);
    else
        logf(KEROSENE_LOG_INFO, "war ended (%s): winner none (no clear leader), duration %.0f s, deaths %d", reason,
             duration, deaths);
    // 0.5.3: the police pseudo-faction (recruited law peds when no law plan exists) is in the summary too.
    if (firstDeath >= 0.0)
        logf(KEROSENE_LOG_INFO,
             "summary: first death %.1f s, pushes %d, waves %d, spawned %d, deaths per faction %d/%d/%d/%d, "
             "police %d alive/%d dead, animals %d, near cover: %s",
             firstDeath, pushes, wavesSent, spawned, deathsPer[0], deathsPer[1], deathsPer[2], deathsPer[3],
             alivePer[kPoliceFaction], deathsPer[kPoliceFaction], deathsPer[kAnimalFaction],
             coverActive() ? "on" : "off");
    else
        logf(KEROSENE_LOG_INFO,
             "summary: no deaths, pushes %d, waves %d, spawned %d, deaths per faction %d/%d/%d/%d, "
             "police %d alive/%d dead, animals %d, near cover: %s",
             pushes, wavesSent, spawned, deathsPer[0], deathsPer[1], deathsPer[2], deathsPer[3],
             alivePer[kPoliceFaction], deathsPer[kPoliceFaction], deathsPer[kAnimalFaction],
             coverActive() ? "on" : "off");
    logf(KEROSENE_LOG_INFO, "results: ped_accuracy %d ok/%d failed, blip_colour %d ok/%d failed, wanted_clear %d",
         g_accuracyOk, g_accuracyFailed, g_blipColourOk, g_blipColourFailed, g_wantedClears);
    logf(KEROSENE_LOG_INFO, "cars sent %d, arrived %d, gave up %d, unloaded %d", carsSent, carsArrived, carsGaveUp,
         carsUnloaded);
    logf(KEROSENE_LOG_INFO, "aircraft sent %d, lost %d, rappelled %d", airSent, airLost, airRappelled);
    logf(KEROSENE_LOG_INFO, "aircraft attack orders %d issued, %d failed", airAttackOrd, airAttackFail);
    if (g_huntWarStarts > 0)  // 0.5.13 manhunt war summary (deaths = all sides, while a truce hunt ran)
        logf(KEROSENE_LOG_INFO,
             "manhunt: war summary: truce hunts %d, active %.0f s, deaths during hunts %d; orders %d (moves %d, "
             "fights %d, searches %d), stuck %d; idle-in-combat detected %d (other-floor %d), close-ins %d, switches %d",
             g_huntWarStarts, g_huntWarTime, g_huntDeathsActive, g_huntOrders, g_huntMoves, g_huntFights,
             g_huntSearches, g_huntStuckTotal, g_huntIdleDetects, g_huntIdleUp, g_huntIdleCloseIns, g_huntIdleSwitches);
    logf(KEROSENE_LOG_INFO, "aircraft seat combat: %d passenger(s) with ped_vehicle_combat on at end, %d call(s) failed (firing from the seat unverified in game)",
         airSeatOn, airSeatFail);
    // 0.5.13 seat guns: held = the delayed in-hand read confirmed the candidate gun in the seat; refused = the
    // candidate was tracked but another/no weapon was in hand (remembered for the session, air seats only);
    // unknown = inconclusive (never condemns a gun); normal seat gun = passengers that ended on the usual seat
    // weapon; refused this session = candidates skipped from that session memory. Seat use of rifles/MGs is
    // unverified in game.
    if (!seatGunTrialAvailable())
        logLine(KEROSENE_LOG_INFO,
                "aircraft seat guns: not tried (this Kerosene lacks ped_give_weapon, ped_ammo_get or ped_ammo_set); passengers keep the normal seat gun");
    logf(KEROSENE_LOG_INFO,
         "aircraft seat guns: held %d (AdB M350 %d, Kozlov KZ-59 %d, Duke 556 %d), refused %d (AdB M350 %d, Kozlov KZ-59 %d, Duke 556 %d), unknown %d, normal seat gun %d, refused this session %d",
         airSeatGunHeld[0] + airSeatGunHeld[1] + airSeatGunHeld[2], airSeatGunHeld[0], airSeatGunHeld[1],
         airSeatGunHeld[2], airSeatGunRefused[0] + airSeatGunRefused[1] + airSeatGunRefused[2], airSeatGunRefused[0],
         airSeatGunRefused[1], airSeatGunRefused[2], airSeatGunUnknown, airSeatGunFallback, airSeatGunSkipped);
    for (int i = 1; i < 5; ++i) {
        if (trSent[i] > 0 || trArrived[i] > 0 || trGaveUp[i] > 0 || trFall[i] > 0)
            logf(KEROSENE_LOG_INFO, "transport %s: sent %d, arrived %d, unloaded %d, gave up %d, fall deaths %d",
                 transportName(i), trSent[i], trArrived[i], trUnloaded[i], trGaveUp[i], trFall[i]);
    }
    // 0.5.7 moving war summary (per-war snapshot): only when Moving war was on for this war.
    if (movingOn)
        logf(KEROSENE_LOG_INFO, "moving skirmishes sent %d, crews converted %d, cars despawned %d", movingSent,
             movingConverted, movingCarsBefore + movingCleanup.vehicles);
    // 0.5.3: per-war snapshot (g_warEscalation), not the live menu toggle: W5 had escalation on during the war,
    // was switched off before stopping, and lost its escalation summary line.
    if (g_warEscalation) {
        // 0.5.13 review M2: "upgrades" counts fighters that got the new tier loadout from a landed give; fighters
        // that kept their old tracked gun (give failed or skipped) are reported separately as "kept".
        logf(KEROSENE_LOG_INFO, "escalation: max tier %d, upgrades %d, kept old gun %d, weapon gives %d ok/%d failed",
             maxTier, upgrades, g_upgradeKept.load(), weaponOk, weaponFailed);
        // 0.5.13 gear-weapons: per-war T4 primary mix actually landed, by weapon kind (one line per war, not per
        // fighter). Assault rifles / LMG / marksman+sniper / launchers.
        const int t4Assault = g_t4KindGiven[T4K_ASSAULT_RIFLE].load();
        const int t4Lmg = g_t4KindGiven[T4K_LMG].load();
        const int t4Marksman = g_t4KindGiven[T4K_MARKSMAN].load();
        const int t4Launcher = g_t4KindGiven[T4K_LAUNCHER].load();
        if (t4Assault + t4Lmg + t4Marksman + t4Launcher > 0)
            logf(KEROSENE_LOG_INFO,
                 "escalation: T4 primary mix given: %d primary(s) landed: assault rifle %d, LMG %d, "
                 "marksman/sniper %d, launcher %d",
                 t4Assault + t4Lmg + t4Marksman + t4Launcher, t4Assault, t4Lmg, t4Marksman, t4Launcher);
    }
    // 0.5.5: finite-ammo end summary (per-war snapshot), independent of the escalation line above.
    if (g_warFiniteAmmo)
        logf(KEROSENE_LOG_INFO, "ammo: budget %d rounds, empty %d, resupplied %d", ammoBudget(), ammoEmpty,
             ammoResupplied);
    // 0.5.12: no-weapon fallback summary (only when an arm check found a fighter without a weapon in hand).
    if (armNoWeapon > 0)
        logf(KEROSENE_LOG_INFO, "armed: no weapon in hand after arming %d time(s); melee fallback given %d, failed %d",
             armNoWeapon, meleeGiven, meleeFailed);
    // 0.4.1: report every hash that failed a give once per war, and what was blacklisted. 0.5.4: name the
    // table/slot and log a once-per-session summary of hashes learned bad during play.
    {
        std::lock_guard<std::mutex> lock(g_weaponMutex);
        char learned[512];
        size_t learnedLen = size_t(snprintf(learned, sizeof(learned), "weapon hash session summary (learned):"));
        for (int i = 0; i < g_weaponFailUsed; ++i) {
            const WeaponHashFail& f = g_weaponFails[i];
            if (f.failures > 0)
                logf(KEROSENE_LOG_INFO, "weapon hash %08X (%s slot %d): %d failed give(s) this session%s",
                     unsigned(f.hash), f.table, f.slot, f.failures, f.blacklisted ? ", blacklisted" : "");
            if (f.blacklisted && !isKnownBadWeapon(f.hash) && learnedLen < sizeof(learned) - 1)
                learnedLen += size_t(snprintf(learned + learnedLen, sizeof(learned) - learnedLen,
                                              " %08X (%s slot %d);", unsigned(f.hash), f.table, f.slot));
        }
        if (!g_sessionLearnedSummaryLogged && learnedLen > size_t(strlen("weapon hash session summary (learned):"))) {
            g_sessionLearnedSummaryLogged = true;
            if (learnedLen < sizeof(learned) - 1)
                snprintf(learned + learnedLen, sizeof(learned) - learnedLen,
                         " kept across wars; reset on addon reload");
            logLine(KEROSENE_LOG_INFO, learned);
        }
    }
    if (g_weaponBlacklisted > 0)
        logf(KEROSENE_LOG_INFO,
             "weapon hashes blacklisted: %d (ped_arm_set fallback; kept for this session until addon reload)",
             g_weaponBlacklisted);
    logf(KEROSENE_LOG_INFO, "recruits adopted %d, released %d, died %d", recruitsAdopted, recruitsReleased,
         recruitsDied);
    if (truceEligible)
        logf(KEROSENE_LOG_INFO,
             "police truce: starts %d, active %.0f s, truce police killed %d, released %d, ambient peak %d",
             truceStarts, truceSeconds, trucePoliceKilled, trucePoliceReleased, truceAmbientPeak);
    if (backupOn)
        logf(KEROSENE_LOG_INFO,
             "wanted backup: starts %d, active %.0f s, cops adopted %d, killed %d, released %d, buster orders %d",
             backupStarts, backupSeconds, backupAdopted, backupKilled, backupReleased, backupOrders);
    logf(KEROSENE_LOG_INFO, "aa gunners %d, aircraft downed %d", aaGunners, aaDowned);
    logf(KEROSENE_LOG_INFO,
         "launchers: assignments %d, confirmed %d, aircraft orders %d, vehicle orders %d, foot orders %d, "
         "re-equip orders %d, launcher resupplies %d, dry skipped %d, role ends %d, arm fails %d",
         lAssigns, lConfirmed, lAirOrders, lVehOrders, lFootOrders, lEquips, lResupplies, lDrySkips, lRoleEnds,
         lArmFails);
    if (ammoEmpty > 0)
        logf(KEROSENE_LOG_INFO,
             "ammo: resupply outcomes: queued %d, succeeded %d, failed %d, died before refill %d", rQueued,
             ammoResupplied, rFailed, rDied);
    logf(KEROSENE_LOG_INFO,
         "player alliance: on %d, off %d; hostile to player: detected %d (Watching %d, Join faction A %d, Target "
         "%d), corrected %d, hold orders %d, not corrected (vehicle/aa/ammo busy) %d, correction did not hold %d, "
         "held after correction %d",
         allyOn, allyOff, hostileSeen, hostileR0, hostileR1, hostileR2, hostileFixed, hostileHoldN, hostileSkipN,
         hostileRecurN, heldOkN);
    logf(KEROSENE_LOG_INFO,
         "hostile follow-up: hurt by player %d, retaliation windows %d, retaliation holds %d, clears ok %d, failed %d, "
         "re-orders next tick %d; forget ok %d, refused (unsafe) %d, failed %d",
         hostileHurtN, retaliWindows, retaliHeld, clearsOk, clearsFailed, reissuedN, forgetOkN, forgetRefusedN,
         forgetFailedN);
    logf(KEROSENE_LOG_INFO, "pursuit orders %d, fights started %d", g_pursuitOrders, g_pursuitFights);
    if (reason) note(reason);
}

void refreshStartLabel() {
    if (g_startItem && g_api)
        g_api->item_set_label(g_api->context, g_startItem, g_warActive ? "Stop War" : "Start War");
}

// ---- 0.5.12 shared nearby snapshot -------------------------------------------------------------------------
// 0.5.13-dev perf spread: now only findPlayer's fallback uses the snapshot (16 handles, 3 m); the stepped
// scans (truce, wanted backup, recruit) take handle-only peds_near lists via nearHandles and read ped_info
// from the shared budget. One snapshot per tick holds the widest requested disc: one peds_near call plus one
// ped_info per returned handle, and each caller filters the cached info by its own radius/filter/cap locally.
// The native call keeps
// the exact peds_near semantics (caller cap; results nearest to the scan centre first), and a caller with a
// smaller radius/cap takes the first `cap` entries of the cached list inside its radius, which is the same
// list a direct call would have returned when the centre matches. A snapshot around another centre is only
// reused while its disc contains the requested disc and it was not cut short by its cap.
constexpr int kNearSnapMax = 128;  // largest scan cap any caller asks for (kTruceScanCap == kBackupScanCap)
static_assert(kTruceScanCap <= kNearSnapMax && kBackupScanCap <= kNearSnapMax, "near snapshot cap is too small");
struct NearSnapEntry {
    KeroHandle h = KEROSENE_HANDLE_NONE;
    bool infoOk = false;
    KeroPedInfoV1 info{};
};
struct NearSnapshot {
    bool valid = false;
    KeroVec3 centre{};
    float radius = 0.f;
    int cap = 0;
    int count = 0;
    NearSnapEntry entries[kNearSnapMax];
};
NearSnapshot g_nearSnap;

// Start of a UI tick: drop the previous tick's snapshot so the next scan is fresh.
void beginNearCycle() { g_nearSnap.valid = false; }

// 0.5.13-dev perf spread: handle-only peds_near list for the stepped scans (wanted backup, recruit, truce
// fallback on hosts without peds_near_wide). No ped_info is called here: the job reads each handle when its
// budgeted turn comes, so starting a scan is one native query and never a burst. Returns the handle count.
int nearHandles(const KeroVec3& centre, float radius, int cap, KeroHandle* out, int maxOut) {
    if (!g_api || !out || maxOut <= 0) return 0;
    cap = clampInt(cap, 0, maxOut);
    if (cap <= 0) return 0;
    const uint32_t n = g_api->peds_near(g_api->context, centre, radius, out, uint32_t(cap));
    return clampInt(int(n), 0, cap);
}

// Returns the cycle's snapshot for (centre, radius, cap), taking a fresh native scan when the cached one does not
// cover the request. Only findPlayer's old fallback (16 handles, 3 m) still uses this snapshot; it reads
// ped_info for the returned handles (unbudgeted, up to 16, only on hosts without player_ped).
const NearSnapshot* nearSnapshot(const KeroVec3& centre, float radius, int cap) {
    cap = clampInt(cap, 0, kNearSnapMax);
    if (g_nearSnap.valid) {
        const float centreGap = dist3(g_nearSnap.centre, centre);
        const bool sameCentre = centreGap <= 0.01f;
        const bool covered = sameCentre ? (g_nearSnap.radius >= radius)
                                        : (g_nearSnap.count < g_nearSnap.cap &&
                                           centreGap + radius <= g_nearSnap.radius + 0.01f);
        if (covered && g_nearSnap.cap >= cap) return &g_nearSnap;
    }
    NearSnapshot& s = g_nearSnap;
    s.valid = true;
    s.centre = centre;
    s.radius = radius;
    s.cap = cap;
    KeroHandle list[kNearSnapMax] = {};
    const uint32_t n = cap > 0 ? g_api->peds_near(g_api->context, centre, radius, list, uint32_t(cap)) : 0;
    s.count = clampInt(int(n), 0, cap);
    for (int i = 0; i < s.count; ++i) {
        s.entries[i].h = list[i];
        s.entries[i].infoOk = false;
        if (!handleValid(list[i])) continue;
        KeroPedInfoV1 info{};
        info.size = sizeof info;
        if (hostPedInfo(list[i], &info) != KEROSENE_OK) continue;
        s.entries[i].info = info;
        s.entries[i].infoOk = true;
    }
    return &s;
}

bool findPlayer(KeroHandle* out) {
    if (!g_world || !out) return false;
    // 0.5.13 ABI 1.15: player_ped is the direct player handle. The old scan below looked for PEDFLAG_PLAYER in
    // peds_near, which always excludes the player, so it never found anyone.
    if (hasPlayerPedApi()) {
        KeroHandle h{};
        const int32_t rc = g_api->player_ped(g_api->context, &h);
        if (rc == KEROSENE_OK && handleValid(h)) {
            *out = h;
            return true;
        }
        if (rc != KEROSENE_NOT_ACTIVE) return false;  // BAD_HANDLE: no living player ped
    }
    KeroVec3 at{};
    if (g_api->player_pos(g_api->context, &at) != KEROSENE_OK) return false;
    // 0.5.12: share the tick's nearby snapshot (3 m, cap 16 preserved, order irrelevant here).
    const NearSnapshot* snap = nearSnapshot(at, 3.f, 16);
    int seen = 0;
    for (int i = 0; i < snap->count && seen < 16; ++i) {
        const NearSnapEntry& e = snap->entries[i];
        if (!e.infoOk) continue;
        if (dist3(e.info.pos, at) > 3.f + 0.01f) continue;
        ++seen;
        if (e.info.alive != 1) continue;  // a corpse still nearby is not the player (crash guard)
        if (e.info.flags & KEROSENE_PEDFLAG_PLAYER) {
            *out = e.h;
            return true;
        }
    }
    return false;
}

// Does this fighter ignore the player (an ally under "Join faction A", or any gang while the wanted alliance is
// active) or hunt them?
bool wantsPlayer(int faction) {
    if (wantedAllyFaction(faction)) return false;  // 0.5.13 wanted alliance: gangs never target the wanted player
    if (g_role == 2) return true;  // Target
    if (g_role != 1) return false; // Watching
    if (faction == 0 || faction == kAnimalFaction) return faction == kAnimalFaction;
    if (g_formation == 1 && sameCamp(faction, 0)) return false;
    return true;
}

KeroHandle chooseTarget(const Fighter& f, bool withPlayer) {
    if (wantsPlayer(f.faction) && withPlayer) return g_player;
    // 0.5.8 wanted backup: partner-faction fighters prefer live wanted cops (busters: cops still in a vehicle).
    const KeroHandle cop = chooseWantedCopTarget(f);
    if (handleValid(cop)) return cop;
    KeroHandle best = KEROSENE_HANDLE_NONE;
    float bestDist = 1e9f;
    for (const Fighter& other : g_fighters) {
        if (!other.alive || other.despawned || other.allyAssist) continue;  // 0.5.13 M1: never target an ally
        // 0.5.6 police truce: a truce police ped is a valid target for every gang side; holdout-aware.
        if (!areEnemiesEx(f.faction, f.holdout, other.faction, other.holdout)) continue;
        const float d = dist3(f.pos, other.pos);
        if (d < bestDist) {
            bestDist = d;
            best = other.h;
        }
    }
    return best;
}

// 0.5.12: position of a chosen target (the player, or a fighter in g_fighters). False when it is unknown.
bool targetPositionFor(const KeroHandle& target, KeroVec3& at) {
    if (sameHandle(target, g_player)) return g_api->player_pos(g_api->context, &at) == KEROSENE_OK;
    for (const Fighter& other : g_fighters)
        if (!other.allyAssist && other.alive && sameHandle(other.h, target)) {
            at = other.pos;
            return true;
        }
    return false;
}

// 0.5.13-dev perf spread: retargetAll() keeps its signature and entry semantics (preamble: player lookup,
// player-relation refresh, dirty combat style, vehicle-target list) but the per-fighter order loop is now
// retargetStep(): a handle snapshot is taken once and kRetargetOrdersPerTick fighters are processed per tick
// (the old pass could issue ped_fight/ped_go_to for every fighter in one tick). The 3 s cadence is unchanged;
// a full 102-fighter pass now spans ceil(102/8) = 13 ticks (~0.43 s at 30 ticks/s), still far inside 3 s.
// Order: retargetAll() starts at once and replaces a running pass; retargetAllDeferred() used by the periodic
// 3 s timer only sets g_retargetPending when a pass runs, and the pass starts one fresh pass on completion
// (so large wars at low FPS finish their tail instead of being discarded every 3 s). Immediate callers are
// role changes (menu role onRole, anti-air gunner release in updateAntiAir, manhunt off restoring orders in
// manhuntClearAll), alliance flips (updateWantedAlliance) and relation re-application; none of those can run
// more than once per state change. A fighter erased mid-pass is simply not found; one added mid-pass is
// picked up by the next pass, exactly like the old instant pass (which also could not see spawns after it).
void retargetStep() {
    RetargetJob& j = g_retargetJob;
    if (!j.active) return;
    if (!g_api || !g_warActive || j.epoch != unsigned(g_warEpoch)) {
        j = RetargetJob();
        g_retargetPending = false;  // war stopped/invalid: a pending restart must not outlive the war
        return;
    }
    int budget = kRetargetOrdersPerTick;
    while (budget > 0 && j.cursor < j.handles.size()) {
        const KeroHandle h = j.handles[j.cursor++];
        --budget;
        if (!handleValid(h)) continue;
        Fighter* fp = findFighterByHandle(h);
        if (!fp || !fp->alive) continue;
        Fighter& f = *fp;
        if (!f.configured) configureFighter(f);
        if (f.allyAssist) continue;  // 0.5.13 ally assist: ordered only by allyAssistPass
        if (f.huntMode != 0) continue;  // 0.5.13 manhunt: ordered by manhuntPass while hunting
        if (f.animal) continue;
        if (f.aaRole) continue;  // anti-air crews keep the target set by updateAntiAir
        // 0.5.5: empty and walking to the anchor (retreat/resupply). 0.5.13 review 3/6: a fighter waiting for the
        // order after a clear, or inside his open retaliation window, is left to that one order / window.
        if (ammoWalkingBack(f) || f.pendingReissue || retaliationWindowOpen(f)) continue;
        // 0.5.13 review low: a fighter whose role targets the player (Target, Join A) keeps the player as target;
        // the vehicle pass only runs when the player is not the chosen target.
        if (!(g_havePlayer && wantsPlayer(f.faction)) && launcherVehicleOrderPass(f, j.vehTargets)) continue;
        const KeroHandle target = chooseTarget(f, g_havePlayer);
        if (!handleValid(target)) {
            // 0.5.13 precaution (it is not proven to be the cause of gang deaths during truces): a partner fighter on
            // foot with no target gets one walk-to-its-own-position order per truce, which drops any combat task
            // still aimed at another gang after the relations flipped. Never repeated each tick, and not for
            // gunners, ammo walkers, holdouts, animals, crews still in vehicles or cops.
            // 0.5.13 wanted alliance: the same hold order is issued when this fighter's last fight order was the
            // player and the player is no longer a valid target (role change to Watching / Join faction A, or the
            // wanted alliance starting or ending): ped_go_to (TASK_GO_TO_COORD_ANY_MEANS) replaces the old
            // TASK_COMBAT_PED so he stops fighting the player and holds. A new target below replaces it instead.
            const bool truceHold = g_truceActive && g_warPoliceTruce && isPartnerFaction(f.faction) && !f.holdout &&
                                   !f.inVehicle && !f.animal && !f.aaRole && !f.truceCop && !f.wantedCop &&
                                   !f.truceGoTo && !ammoWalkingBack(f) && handleValid(f.h);
            const bool playerHold = f.orderedPlayer && !f.inVehicle && !f.animal && !f.aaRole && !f.truceCop &&
                                    !f.wantedCop && !ammoWalkingBack(f) && handleValid(f.h);
            if (truceHold || playerHold) {
                // 0.5.13-dev perf spread: the fresh position read is one ped_info and draws from the shared budget
                // too. With no budget left the hold is put in deferred and retried on the next tick of this pass
                // (bounded: every handle is processed at most once per tick and deferred retries come first).
                if (!pedInfoBudgetTake()) {
                    j.deferred.push_back(h);
                    continue;
                }
                // 0.5.13 ABI 1.15: when the role change or the wanted alliance made the player invalid, clear the
                // old fight task before the hold order (on-foot friendly fighters only; never a busy one).
                if (playerHold && !f.inVehicle) clearFighterTasks(f, g_havePlayer);
                KeroVec3 here{};
                pedCurrentPos(f, here);  // 0.5.13 review f: hold at the current ped position, not a stale poll
                g_api->ped_go_to(g_api->context, f.h, here, 1.0f);
                if (truceHold) f.truceGoTo = true;
                if (playerHold) {
                    f.orderedPlayer = false;
                    if (ammoWarnDue(AMMO_WARN_FIGHTS))
                        logf(KEROSENE_LOG_INFO, "alliance: faction %d fighter no longer targets the player; hold order (%s)",
                             f.faction, roleName());
                }
            }
            continue;
        }
        const bool wasOnPlayer = f.orderedPlayer;
        f.orderedPlayer = sameHandle(target, g_player);  // 0.5.13: remember an order placed on the player
        // 0.5.13 ABI 1.15: was fighting the player and now has a normal target: clear the old task first.
        if (wasOnPlayer && !f.orderedPlayer && !f.inVehicle) clearFighterTasks(f, g_havePlayer);
        if (f.unarmed) {
            // 0.5.12: positive "nothing in hand" and even the bat give failed (flag-only "not armed" reads never
            // set this). A weaponless ped is not driven by TASK_COMBAT_PED in this build, so walk it to its target
            // and order the fight once it is close: it is never left standing. Unknown target position (0.5.12
            // review): fall back to the normal fight order rather than skipping it.
            KeroVec3 at{};
            if (targetPositionFor(target, at) && dist3(f.pos, at) > 6.f) {
                g_api->ped_go_to(g_api->context, f.h, at, 2.0f);
            } else {
                g_api->ped_fight(g_api->context, f.h, target);
            }
            ++j.noGunOrders;
            ++j.noGunUnarmed;
            continue;
        }
        if (f.meleeFallback) {
            // Bat-only fighter: pin Assault (CHASE) so a stale Cover/Stand style cannot freeze it (same reason as
            // the empty-fighter melee path), then the normal fight order.
            g_api->ped_combat_style(g_api->context, f.h, KEROSENE_COMBAT_CHASE);
            ++j.noGunOrders;
            ++j.noGunMelee;
        }
        g_api->ped_fight(g_api->context, f.h, target);
    }
    if (j.cursor >= j.handles.size()) {
        if (!j.deferred.empty()) {
            // Holds that found no ped_info budget this pass: retry them from the front on the next tick instead of
            // finishing; the pass still ends when the deferred list is empty (each entry either spends budget or
            // is skipped as gone/dead/non-hold next time).
            j.handles.swap(j.deferred);
            j.cursor = 0;
            j.deferred.clear();
            return;
        }
        // 0.5.12: rate-limited field diagnostic showing the no-gun fighters are being ordered to fight.
        if (j.noGunOrders > 0 && ammoWarnDue(AMMO_WARN_FIGHTS))
            logf(KEROSENE_LOG_INFO,
                 "armed: %d no-gun fighter(s) ordered to fight (%d melee fallback, %d unarmed walking to target)",
                 j.noGunOrders, j.noGunMelee, j.noGunUnarmed);
        // 0.5.13-dev perf follow-up: a periodic 3 s restart that arrived while this pass ran starts one fresh
        // pass here, after the last handles were ordered; role/alliance/relation restarts did not set it (they
        // call retargetAll directly). War stop clears it and the check below refuses to start without a war.
        const bool again = g_retargetPending;
        g_retargetPending = false;
        j = RetargetJob();
        if (again && g_api && g_warActive) retargetAll();
    }
}

// Deferred restart (periodic 3 s retarget tick): if a pass is still running, let it finish its tail and start
// one fresh pass at completion; otherwise start now. Used where discarding an unfinished pass would starve
// the tail at low FPS; role (updateAntiAir, onRole, manhuntClearAll restore), alliance (updateWantedAlliance)
// and relation changes call retargetAll() directly and restart at once.
void retargetAllDeferred() {
    if (!g_api) return;
    if (g_retargetJob.active) {
        g_retargetPending = true;
        return;
    }
    retargetAll();
}

void retargetAll() {
    if (!g_api) return;
    const KeroHandle prevPlayer = g_player;
    g_havePlayer = findPlayer(&g_player);
    // 0.5.13: a new player ped (respawn, character swap, model change) gets the player relations re-applied at
    // once instead of waiting for the 1 Hz re-apply, which also covers the same ped landing in a new group.
    if (hasPlayerRelation() && (!g_havePlayer || !sameHandle(g_player, g_allyPlayerPed))) {
        g_allyPlayerPed = g_havePlayer ? g_player : KeroHandle{};
        applyPlayerRelations();
        if (g_havePlayer && !sameHandle(prevPlayer, g_player))
            logLine(KEROSENE_LOG_INFO, "alliance: player ped changed; role relations re-applied");
    }
    if (g_styleDirty) {
        g_styleDirty = false;
        const int preset = combatPreset();
        for (Fighter& f : g_fighters)
            if (f.alive && !f.animal && !f.meleeFallback) g_api->ped_combat_style(g_api->context, f.h, preset);
    }
    // 0.5.13-dev perf spread: fresh handle snapshot + one vehicle-target collection for the whole stepped pass.
    RetargetJob& j = g_retargetJob;
    j = RetargetJob();
    j.active = true;
    j.epoch = g_warEpoch;
    // 0.5.13: occupied hostile vehicles for the launcher fighters, collected once per retarget pass.
    collectVehicleTargets(j.vehTargets);
    j.handles.reserve(g_fighters.size());
    for (const Fighter& f : g_fighters)
        if (f.alive) j.handles.push_back(f.h);
    // 0.5.13-dev perf spread: the orders themselves are issued by retargetStep() at kRetargetOrdersPerTick per
    // tick from tickWar (also on the tick this pass starts), so a multi-fighter war no longer orders everyone at
    // once; callers outside tickWar (menu role change, wanted alliance, manhunt) just start the pass.
// 0.5.13-dev perf follow-up: the 3 s periodic tick calls retargetAllDeferred() (waits for a running pass and
// then starts one new pass); role, alliance and relation changes still call retargetAll() for an instant restart.
}

void animalPass() {
    for (Fighter& f : g_fighters) {
        if (!f.alive || !f.animal) continue;
        const KeroHandle target = chooseTarget(f, g_havePlayer);
        if (!handleValid(target)) continue;
        KeroVec3 at{};
        if (sameHandle(target, g_player)) {
            if (g_api->player_pos(g_api->context, &at) != KEROSENE_OK) continue;
        } else {
            bool found = false;
            for (const Fighter& other : g_fighters)
                if (other.alive && sameHandle(other.h, target)) {
                    at = other.pos;
                    found = true;
                    break;
                }
            if (!found) continue;
        }
        g_api->ped_go_to(g_api->context, f.h, at, 2.0f);
        if (dist3(f.pos, at) <= 6.f) g_api->ped_fight(g_api->context, f.h, target);
    }
}

// 0.5.13 C: friendly fighters that attack the player. Round-robin probe with the ABI minor 14
// ped_targets_player call (UI fiber, a couple of fighters per tick), for every living non-animal fighter who
// should be friendly under the current role and wanted alliance (wantsPlayer false; AA gunners are handled by
// their crew). On a hit: re-apply the side and that side's player relation, then give a normal new target or a
// hold order (ped_go_to to the fighter's own position replaces the old TASK_COMBAT_PED), with a per-fighter
// cooldown. A fighter in a vehicle (crew/pilot/driver) is counted and logged but never re-tasked.
constexpr int kHostileProbePerTick = 1;
// 0.5.13 perf: was 2. Each ped_targets_player is a chain of natives; one probe per tick keeps a full sweep of a
// 30-40 fighter war inside ~1.1-1.4 s, well inside the 4 s per-fighter probe cooldown that actually paces it.
bool hasPedTargetsPlayer() {
#if defined(KEROSENE_ADDON_ABI_MINOR) && KEROSENE_ADDON_ABI_MINOR >= 14u
    return g_api && KEROSENE_API_HAS(g_api, ped_targets_player);
#else
    return false;
#endif
}
bool isLawTypeFaction(int faction) {
    return faction == kPoliceFaction || (faction >= 0 && faction < g_planCount && g_plans[faction].type == FT_LAW);
}
const char* spawnKindName(int kind) {
    switch (kind) {
        case 1: return "car crew";
        case 2: return "air crew";
        case 3: return "transport";
        case 4: return "recruit";
        case 5: return "moving";
        case 6: return "truce cop";
        case 7: return "wanted cop";
        case 8: return "animal";
        default: return "wave";
    }
}
bool pedCurrentPos(const Fighter& f, KeroVec3& out) {
    out = f.pos;
    if (!g_api || !handleValid(f.h)) return false;
    KeroPedInfoV1 info{};
    info.size = sizeof info;
    if (hostPedInfo(f.h, &info) != KEROSENE_OK) return false;
    out = info.pos;
    return true;
}
// 0.5.13 ABI 1.15: ONE clear wrapper for hostile corrections and orderedPlayer releases. While the player is alive
// and the host has ped_forget_player (immediate clear + forget the player as target + clear the damage record),
// that call is used; BAD_ARG means an unsafe moment for an immediate clear (in a vehicle, getting in or out, climbing,
// vaulting, downed, ragdolling or in the air; no height rule since host a96eb34):
// it is reported as REFUSED so the caller can retry shortly, never replaced by a plain clear. ERROR (no living
// player, native faulted) or a missing API falls back to ped_clear_tasks; the player lost/dead path passes
// playerAlive false and uses ped_clear_tasks only. Never called for the player's ped, a ped in a vehicle or a busy
// fighter (callers check). Neither call touches weapons or the finite-ammo tracker. On forget OK the host's
// ped_hurt_by_player record is 0, so f.hurtByPlayerLast is reset to 0 too: a later hit is then a fresh 0 -> 1 edge
// even if the old hit had been recorded as 1 while busy or during the wanted alliance.
enum { CLEAR_RESULT_OK = 0, CLEAR_RESULT_REFUSED = 1, CLEAR_RESULT_FAILED = 2 };
bool hasForgetPlayerApi() {
    return g_api && KEROSENE_API_HAS(g_api, ped_forget_player) && g_api->ped_forget_player != nullptr;
}
int clearFighterTasksOnly(const Fighter& f) {
    if (!hasClearTasks()) return CLEAR_RESULT_FAILED;
    const int32_t rc = g_api->ped_clear_tasks(g_api->context, f.h);
    if (rc == KEROSENE_OK) {
        ++g_clearOk;
        return CLEAR_RESULT_OK;
    }
    ++g_clearFailed;
    return CLEAR_RESULT_FAILED;
}
int clearFighterTasks(Fighter& f, bool playerAlive) {
    if (!g_api || f.inVehicle || !handleValid(f.h)) return CLEAR_RESULT_FAILED;
    // Never on police (law-type factions, truce police, wanted cops) or animals (0.5.13 ABI 1.15 rule).
    if (f.truceCop || f.wantedCop || isLawTypeFaction(f.faction) || f.animal) return CLEAR_RESULT_FAILED;
    if (playerAlive && hasForgetPlayerApi()) {
        const int32_t rc = g_api->ped_forget_player(g_api->context, f.h);
        if (rc == KEROSENE_OK) {
            ++g_forgetOk;
            f.hurtByPlayerLast = 0;  // host damage record cleared: keep the edge detector in sync
            return CLEAR_RESULT_OK;
        }
        if (rc == KEROSENE_BAD_ARG) {
            ++g_forgetRefused;
            return CLEAR_RESULT_REFUSED;
        }
        ++g_forgetFailed;  // ERROR / BAD_HANDLE: fall through to the plain clear
    }
    return clearFighterTasksOnly(f);
}
// One order for a non-busy on-foot fighter: a normal new target, or a hold order at his own position. Returns the
// short kind used in the log. Never used for pilots/drivers (callers exclude vehicles).
const char* issueFighterOrder(Fighter& f) {
    const KeroHandle target = chooseTarget(f, g_havePlayer);
    if (handleValid(target)) {
        g_api->ped_fight(g_api->context, f.h, target);
        f.orderedPlayer = sameHandle(target, g_player);
        return "normal target";
    }
    KeroVec3 here{};
    pedCurrentPos(f, here);
    g_api->ped_go_to(g_api->context, f.h, here, 1.0f);
    f.orderedPlayer = false;
    ++g_hostileHold;
    return "hold order";
}
// 0.5.13 ABI 1.15: the order that follows a ped_clear_tasks goes out on the next UI tick, so the game has dropped
// the old combat task before the new task is issued (a clear and a task in the same frame can leave the clear
// winning or the task being discarded depending on native ordering). A fighter pending here is skipped by the probe.
void processPlayerReissues() {
    if (!g_api || g_fighters.empty()) return;
    int done = 0;
    for (Fighter& f : g_fighters) {
        if (!f.pendingReissue) continue;
        // 0.5.13 review 2: only on a tick AFTER the clear was issued (g_elapsed strictly later). If the clock stalls
        // (elapsed unchanged for 1 s) the order goes out anyway, so pendingReissue can never stick.
        if (g_elapsed <= f.pendingReissueAt && g_elapsed - f.pendingReissueAt < 1.0) continue;
        f.pendingReissue = false;
        if (!f.alive || f.despawned || f.animal || f.inVehicle || !handleValid(f.h)) continue;
        // 0.5.13 B: a corrected friendly AA gunner gets his aircraft order back next tick (instead of a ground
        // order); when no valid enemy aircraft exists his role ends through the non-failure path.
        if (f.pendingAirReissue) {
            f.pendingAirReissue = false;
            if (f.aaRole) {
                const AircraftRun* air = nullptr;
                if (f.faction >= 0 && f.faction < kMaxFactions) {
                    const int wantIdx = g_aa[f.faction].airIndex;
                    for (const AircraftRun& a : g_aircraft)
                        if (a.exists && a.index == wantIdx) { air = &a; break; }
                }
                const KeroHandle pilot = air ? aircraftPilot(*air) : KeroHandle{};
                if (air && handleValid(pilot) && g_api->ped_fight(g_api->context, f.h, pilot) == KEROSENE_OK) {
                    ++g_reissued;
                    if (done++ < 4 && ammoWarnDue(AMMO_WARN_FIGHTS))
                        logf(KEROSENE_LOG_INFO, "hostile: faction %d AA gunner re-ordered after a clear -> aircraft %d",
                             f.faction, air->index);
                    continue;
                }
                f.aaRole = false;
                f.launcherInHand = false;
                dropAaGunner(f.h);
                endLauncherRole(f, "no aircraft for corrected AA gunner");
            }
            // role ended: fall through to the normal order below
        }
        if (f.aaRole || ammoWalkingBack(f)) continue;
        if (!wantsPlayer(f.faction) && f.ammoMeleePending) continue;
        const char* how = issueFighterOrder(f);
        ++g_reissued;
        if (done++ < 4 && ammoWarnDue(AMMO_WARN_FIGHTS))
            logf(KEROSENE_LOG_INFO, "hostile: faction %d re-ordered after a clear -> %s (role %s)", f.faction, how,
                 roleName());
    }
}
const char* hurtByPlayerText(int v) { return v < 0 ? "unknown" : (v ? "yes" : "no"); }
// 0.5.13 ABI 1.15: called every tick while a war runs (when player_ped exists). A BAD_HANDLE (player dead or
// respawning) clears g_havePlayer at once; a new handle re-applies the relations and puts the fighters that were
// ordered at the player back through a clear + next-tick order (hold if nothing is valid, the new player in Target
// or Join faction A). One tick-time native call.
void refreshPlayerHandle() {
    if (!hasPlayerPedApi()) return;
    KeroHandle h{};
    const int32_t rc = g_api->player_ped(g_api->context, &h);
    if (rc != KEROSENE_OK || !handleValid(h)) {
        if (g_havePlayer) {
            g_havePlayer = false;
            g_player = KEROSENE_HANDLE_NONE;
            for (Fighter& f : g_fighters) {
                if (!f.alive || f.despawned || f.animal || f.inVehicle || f.aaRole || ammoWalkingBack(f)) continue;
                if (!f.orderedPlayer) continue;
                f.orderedPlayer = false;
                clearFighterTasks(f, false);  // player lost/dead: ped_clear_tasks only
                f.pendingReissue = true;
                f.pendingReissueAt = g_elapsed;
            }
            if (!g_playerLostLogged) {
                g_playerLostLogged = true;
                logLine(KEROSENE_LOG_INFO, "alliance: player ped lost (dead or respawning); fighters ordered at the player cleared for a new order");
            }
        }
        return;
    }
    if (g_havePlayer && sameHandle(h, g_player)) return;
    const bool hadOld = g_havePlayer && handleValid(g_player);
    g_player = h;
    g_havePlayer = true;
    g_playerLostLogged = false;
    if (hasPlayerRelation()) {
        g_allyPlayerPed = h;
        applyPlayerRelations();
    }
    for (Fighter& f : g_fighters) {
        if (!f.alive || f.despawned || f.animal || f.inVehicle || f.aaRole || ammoWalkingBack(f)) continue;
        if (!f.orderedPlayer) continue;
        f.orderedPlayer = false;
        clearFighterTasks(f, true);  // new living player: ped_forget_player (clears the old damage record too)
        f.pendingReissue = true;
        f.pendingReissueAt = g_elapsed;
    }
    if (hadOld)
        logLine(KEROSENE_LOG_INFO, "alliance: player ped changed (respawn/swap); relations re-applied, fighters ordered at the player re-ordered");
}
// 0.5.13 ABI 1.15 item 5 (recommended default, isolated here and switched by g_retaliationEnabled): when
// ped_hurt_by_player goes 0 -> 1 for a friendly fighter (called only for detections on friendly, non-busy fighters),
// open ONE 15 s window in which the hostile-to-player correction does not interfere; the flag is sticky, so no
// second window is ever opened. The fighter is not ordered to attack; his side and relations are unchanged, and the
// wanted alliance disables the window (the player shooting an ally is still corrected at once).
// 0.5.13 ABI 1.15 fix: hurtByPlayerLast is updated HERE, once, after the 0 -> 1 comparison (it used to be written
// before this call, so was == now and the window could never open). Called on every hostile detection with a hurt
// answer, busy or in the alliance included, with allowWindow false there: a hit first seen while busy or during
// the alliance is recorded in hurtByPlayerLast, so the same stale sticky flag can never open a window later; a
// fresh 0 -> 1 after ped_forget_player cleared the record may open the one window if none was used yet
// (retaliationUntil == 0.0). A first-ever read of 1 (hurtByPlayerLast == -1) counts as that 0 -> 1 edge: he was
// shot before he was first detected, which is the normal case since the flag is only read on a detection.
bool retaliationWindowHolds(Fighter& f, int hurt, bool allowWindow, bool countThisHold) {
    if (!g_retaliationEnabled || hurt < 0) return false;
    const bool now = hurt == 1;
    const bool was = f.hurtByPlayerLast == 1;
    f.hurtByPlayerLast = hurt;  // the only update site
    if (allowWindow && now && !was && f.retaliationUntil == 0.0) {
        f.retaliationUntil = g_elapsed + kRetaliationWindowS;
        ++g_retaliationWindows;
        if (ammoWarnDue(AMMO_WARN_FIGHTS))
            logf(KEROSENE_LOG_INFO, "hostile: faction %d was hurt by the player; retaliation window %.0f s, not corrected until it ends",
                 f.faction, kRetaliationWindowS);
    }
    // The window rests on retaliationUntil alone (set once when retaliationUntil == 0.0), so a host that forgets
    // the player's damage record does not reopen it or end it early; only the timer does. It is never held during the
    // wanted alliance or for a busy fighter (allowWindow): no gang member fights the wanted player, and a busy
    // fighter with an open window still goes through the busy branch (side/relation re-applied, no task change).
    if (allowWindow && f.retaliationUntil > 0.0 && g_elapsed < f.retaliationUntil) {
        if (countThisHold) ++g_retaliationHeld;
        return true;
    }
    return false;
}
// 0.5.13 review 6: an open retaliation window on a non-busy on-foot friendly fighter (not during the wanted
// alliance, not AA, not in a vehicle, not running back or empty, no arm/resupply pending). retargetAll, the
// stalemate push and pursuit skip him while this holds so he can fight back without being re-tasked at a gang
// member; when the window ends (or on any detection after it) the normal passes order him again.
bool retaliationWindowOpen(const Fighter& f) {
    if (!g_retaliationEnabled || g_wantedAllyActive) return false;
    if (f.retaliationUntil <= 0.0 || g_elapsed >= f.retaliationUntil) return false;
    if (f.inVehicle || f.aaRole || ammoWalkingBack(f) || f.ammoEmptyAction != -1) return false;
    if (f.ammoMeleePending || f.ammoResupplyPending || f.ammoResupplyCounting || f.launcherEquipPending) return false;
    return true;
}
// Back-off after a correction that did not hold: 4, 8, 16, then 30 s. Step advances only on a repeat detection
// after a correction; a clean probe resets it.
double hostileBackoffFor(int step) {
    static const double kBackoff[4] = {4.0, 8.0, 16.0, 30.0};
    return kBackoff[clampInt(step, 0, 3)];
}
// 0.5.13 reasoned hostile-to-player pass. Round-robin over living non-law fighters (2 per tick). For a friendly
// fighter (wantsPlayer false; AA gunners are handled by their crew) that ped_targets_player says is fighting the
// player: re-apply the side and the side's player relation; count/log the detection with the real distance and the
// hurt-by-player answer. Busy fighters (vehicle, AA, ammo walk-back/resupply, pending arm) are never cleared or
// re-tasked. Non-busy on-foot fighters: retaliation window first (no interference), then back-off, then
// ped_clear_tasks and the new order on the next tick. Per-fighter back-off 4/8/16/30 s, checked before probing and
// reset only by a clean probe after the back-off expired; busy and retaliation-window detections wait 4 s too.
void hostilePlayerPass() {
#if defined(KEROSENE_ADDON_ABI_MINOR) && KEROSENE_ADDON_ABI_MINOR >= 14u
    if (!g_api || g_fighters.empty()) return;
    processPlayerReissues();  // the orders that follow last tick's clears go out first
    if (!hasPedTargetsPlayer()) return;
    const size_t total = g_fighters.size();
    KeroVec3 playerAt{};
    const bool havePos = g_havePlayer && g_api->player_pos(g_api->context, &playerAt) == KEROSENE_OK;
    const bool hasGetSide = KEROSENE_API_HAS(g_api, ped_get_side) && g_api->ped_get_side != nullptr;
    int checked = 0;
    size_t last = g_hostileCursor % total;
    for (size_t k = 0; k < total && checked < kHostileProbePerTick; ++k) {
        const size_t idx = (g_hostileCursor + k) % total;
        last = idx;
        Fighter& f = g_fighters[idx];
        if (!f.alive || f.despawned || f.animal || !handleValid(f.h)) continue;
        // 0.5.13 review a: police are never re-sided or re-tasked. Truce police, wanted cops and every law-type
        // faction keep their normal relation (the probe does not even read them).
        if (f.truceCop || f.wantedCop || isLawTypeFaction(f.faction)) continue;
        if (wantsPlayer(f.faction)) continue;  // the role wants the player: not a friendly
        if (f.allyAssist) continue;
        // 0.5.13 ally assist: allies are never probed as hostiles
        if (f.pendingReissue) continue;
        // the new order goes out before he is probed again
        // Per-fighter cooldown BEFORE probing: correction back-off (4/8/16/30 s) and the 4 s throttle for busy and
        // retaliation-window detections. A returning fighter is therefore not probed again until his back-off ends,
        // and a clean probe before that can never reset the step.
        if (g_elapsed < f.playerFixUntil || g_elapsed < f.playerBackoffUntil) continue;
        ++checked;
        int32_t out = 0;
        const int32_t probeRc = g_api->ped_targets_player(g_api->context, f.h, &out);
        if (probeRc != KEROSENE_OK) continue;  // 0.5.13 review 5: a failed read is unknown: not clean, not a detection
        if (out != 1) {
            // Clean probe after the back-off expired: the correction held; reset to the 4 s step for a later slip.
            if (f.playerBackoffUntil > 0.0) ++g_hostileHeldOk;
            f.forgetRetries = 0;
            f.playerBackoffStep = 0;
            f.playerBackoffUntil = 0.0;
            f.playerFixUntil = 0.0;
            continue;
        }
        ++g_hostileDetected;
        if (g_role >= 0 && g_role < 3) ++g_hostileByRole[g_role];
        const bool recur = f.hostileFixes > 0;
        if (recur) ++g_hostileRecur;  // detected again after a correction (held after correction)
        KeroVec3 here{};
        pedCurrentPos(f, here);
        const float d = havePos ? dist3(here, playerAt) : -1.f;  // 0.5.13 ABI 1.15: real distance (was 0 m)
        char state[96];
        const uint32_t expectedSide = fighterSideFor(f.faction, f.holdout);
        const uint32_t actualSide = hasGetSide ? g_api->ped_get_side(g_api->context, f.h) : 0u;
        const char* busy = nullptr;
        if (f.inVehicle) busy = "in a vehicle";
        // 0.5.13 B: an AA gunner on foot is NOT skipped as busy any more. A friendly gunner who targets the
        // player goes through the normal correction (clear/forget via clearFighterTasks, same back-off) and gets
        // his aircraft order re-issued next tick in processPlayerReissues (or the role ends via the non-failure
        // path when no valid aircraft). Vehicle, ammo and pending-arm/resupply exclusions stay unchanged.
        else if (ammoWalkingBack(f) || f.ammoEmptyAction != -1) busy = "ammo walk-back";
        else if (f.ammoMeleePending || f.ammoResupplyPending || f.ammoResupplyCounting || f.launcherEquipPending)
            busy = "pending arm/resupply";
        const uint32_t side = expectedSide;
        const bool holdoutNow = f.holdout && g_truceActive && g_warPoliceTruce;
        // Always re-apply side and the player relation (busy or not, before any other decision).
        if (side) g_api->ped_set_side(g_api->context, f.h, side);
        applyPlayerRelationToSide(holdoutNow ? kHoldoutBase + f.faction : f.faction);
        // Read hurt-by-player only on a hostile detection (never for clean probes, never for police/animals).
        int hurt = -1;
        if (hasHurtByPlayer()) {
            int32_t hv = 0;
            if (g_api->ped_hurt_by_player(g_api->context, f.h, &hv) == KEROSENE_OK) hurt = hv ? 1 : 0;
        }
        if (hurt == 1 && !f.hurtCounted) {  // counted once per fighter, not per detection
            f.hurtCounted = true;
            ++g_hostileHurt;
        }
        // hurtByPlayerLast is updated inside retaliationWindowHolds below (one place, after the 0 -> 1 comparison),
        // with allowWindow false for a busy fighter or during the wanted alliance (recorded, no window).
        const bool windowAllowed = !g_wantedAllyActive && !busy;
        const bool windowHeld = retaliationWindowHolds(f, hurt, windowAllowed, true);
        // Every detection (busy, window, correction) waits at least 4 s before this fighter is probed again, so the
        // counts stay comparable with logs from builds that had a fixed 4 s cooldown.
        f.playerFixUntil = g_elapsed + kHostileProbeCooldownS;
        if (busy) {
            ++g_hostileSkipped;
            if (g_elapsed - g_hostileBusyLogAt >= 10.0) {  // own throttle for the busy (relation-only) lines
                g_hostileBusyLogAt = g_elapsed;
                logf(KEROSENE_LOG_INFO,
                     "hostile: faction %d role %s targets the player at %.0f m (hurt by player %s); side and player "
                     "relation re-applied, not re-tasked (%s)%s; wanted %s; side %08X expected %08X; age %.0f s (%s); "
                     "alliance %d truce %d; fix #%d",
                     f.faction, roleName(), double(d), hurtByPlayerText(hurt), busy,
                     recur ? "; correction did not hold" : "", wantedStateText(state, sizeof state), unsigned(actualSide),
                     unsigned(expectedSide), g_elapsed - f.spawnAt, spawnKindName(f.spawnKind),
                     g_wantedAllyActive ? 1 : 0, g_truceActive ? 1 : 0, f.hostileFixes);
            }
            continue;
        }
        // No window while the wanted alliance is active, or for busy fighters (handled above).
        if (windowHeld) {
            if (g_elapsed - g_hostileBusyLogAt >= 10.0) {
                g_hostileBusyLogAt = g_elapsed;
                logf(KEROSENE_LOG_INFO,
                     "hostile: faction %d role %s targets the player at %.0f m (hurt by player %s); retaliation window, "
                     "not corrected (%.0f s left); wanted %s; age %.0f s (%s)",
                     f.faction, roleName(), double(d), hurtByPlayerText(hurt),
                     double(std::max(0.0, f.retaliationUntil - g_elapsed)), wantedStateText(state, sizeof state),
                     g_elapsed - f.spawnAt, spawnKindName(f.spawnKind));
            }
            continue;
        }
        // Non-busy, on foot, friendly: clear now (ped_forget_player while the player is alive, ped_clear_tasks
        // fallback), issue the new order next tick. BAD_ARG (unsafe moment) is not replaced by a plain clear: retry
        // in 1 s without counting a correction or raising the back-off step, bounded, then the plain clear + back-off.
        int crc = clearFighterTasks(f, g_havePlayer);
        if (crc == CLEAR_RESULT_REFUSED) {
            if (f.forgetRetries < kForgetUnsafeRetries) {
                ++f.forgetRetries;
                f.playerFixUntil = g_elapsed + 1.0;
                // 0.5.13 review 4: an unsafe-moment retry is the same detection, not a new detection/recurrence.
                --g_hostileDetected;
                if (g_role >= 0 && g_role < 3) --g_hostileByRole[g_role];
                if (recur) --g_hostileRecur;
                if (g_elapsed - g_hostileBusyLogAt >= 10.0) {
                    g_hostileBusyLogAt = g_elapsed;
                    logf(KEROSENE_LOG_INFO,
                         "hostile: faction %d role %s still targets the player; ped_forget_player refused (unsafe "
                         "moment), retry %d/%d in 1 s",
                         f.faction, roleName(), f.forgetRetries, kForgetUnsafeRetries);
                }
                continue;
            }
            crc = clearFighterTasksOnly(f);  // retries exhausted: plain clear, then the normal correction/back-off
        }
        f.forgetRetries = 0;
        const bool cleared = crc == CLEAR_RESULT_OK;
        f.pendingReissue = true;
        f.pendingReissueAt = g_elapsed;
        if (f.aaRole) f.pendingAirReissue = true;  // 0.5.13 B: re-issue his aircraft order next tick
        if (recur) f.playerBackoffStep = std::min(f.playerBackoffStep + 1, 3);
        f.playerBackoffUntil = g_elapsed + std::max(hostileBackoffFor(f.playerBackoffStep), kHostileProbeCooldownS);
        f.playerFixUntil = f.playerBackoffUntil;
        ++f.hostileFixes;
        ++g_hostileCorrected;
        if (g_elapsed - g_hostileLogAt >= 10.0) {
            g_hostileLogAt = g_elapsed;
            logf(KEROSENE_LOG_INFO,
                 "hostile: faction %d role %s targets the player at %.0f m (hurt by player %s); side and player "
                 "relation re-applied, %s, order next tick%s; wanted %s; side %08X expected %08X; age %.0f s (%s); "
                 "alliance %d truce %d; fix #%d",
                 f.faction, roleName(), double(d), hurtByPlayerText(hurt),
                 cleared ? "tasks cleared" : (hasClearTasks() ? "clear failed" : "no task clear"),
                 recur ? " (correction did not hold)" : "", wantedStateText(state, sizeof state), unsigned(actualSide),
                 unsigned(expectedSide), g_elapsed - f.spawnAt, spawnKindName(f.spawnKind),
                 g_wantedAllyActive ? 1 : 0, g_truceActive ? 1 : 0, f.hostileFixes);
        }
    }
    g_hostileCursor = (last + 1) % total;
#else
    (void)g_fighters;
#endif
}
void recordDeath(int faction) {
    ++g_deaths;
    if (faction >= 0 && faction < kSideCount) ++g_deathsByFaction[faction];
    if (g_firstDeathTime < 0.0) g_firstDeathTime = g_elapsed;
    g_lastDeathTime = g_elapsed;
    if (g_truceActive) g_truceLastDeathAt = g_elapsed;  // 0.5.13 C: diagnostic only (no behaviour change)
    if (g_huntWarOn) ++g_huntDeathsActive;
}

// A death this close means these fighters were in the fight: reset their idle clock so pursuit does not
// pull them away from an ongoing exchange.
void markCombatActivityNear(const KeroVec3& at) {
    for (Fighter& f : g_fighters) {
        if (!f.alive || f.despawned) continue;
        if (dist3(f.pos, at) <= float(g_engageRange)) f.lastActivity = g_elapsed;
    }
}

// A dead ped's spawn point no longer blocks a later wave: the slot is kept but marked free.
void freeSpawnSlot(const Fighter& f) {
    if (f.spawnPosIndex < 0) return;
    std::lock_guard<std::mutex> lock(g_spawnPosMutex);
    if (size_t(f.spawnPosIndex) < g_usedSpawnAlive.size()) g_usedSpawnAlive[size_t(f.spawnPosIndex)] = 0;
}

// 0.5.12 staggered polling: a full ped_info refresh for every living fighter every poll (0.5 s) was the addon's
// largest per-tick native cost at high world-ped caps. Priority fighters are still refreshed every poll:
// in combat (KEROSENE_PEDFLAG_IN_COMBAT from the last snapshot), pursuing, adopted/wanted cops and animals,
// recently damaged or near a death (lastActivity within kPursuitIdle), or a player opponent inside engage range.
// All other (idle/far) fighters go round-robin in kPollIdleStride slices: each one is refreshed once every
// kPollIdleStride polls (2 s at stride 4), and every poll touches about 1/kPollIdleStride of them. A dead/gone
// idle fighter or an idle fighter that enters combat can therefore be noticed up to (kPollIdleStride - 1) polls
// (~1.5 s) late; the moment a refresh sees damage, death or IN_COMBAT the fighter is priority again. The
// snapshot fields (pos, inVehicle, hp, lastActivity, alive) keep their meaning; nothing else changes.
constexpr int kPollIdleStride = 4;
constexpr double kPollPriorityInterval = 0.5;  // priority fighters: every 0.5 s poll step (0.5.13-dev perf spread)
constexpr double kPollIdleInterval = 0.5 * double(kPollIdleStride);  // idle fighters: every 2 s, old 1-in-4 rate

bool pollPriority(const Fighter& f, const KeroVec3& playerPos, bool havePlayerPos) {
    if (f.allyAssist) return true;  // 0.5.13 perf follow-up: ally-assist fighters poll every 0.5 s with or without a war
    if (f.inCombat || f.pursuing) return true;
    if (f.animal || f.truceCop || f.wantedCop) return true;
    if (g_elapsed - f.lastActivity < kPursuitIdle) return true;  // recently damaged / engaged near a death
    if (havePlayerPos && wantsPlayer(f.faction) && dist3(f.pos, playerPos) <= float(g_engageRange))
        return true;  // one of the player's current opponents
    return false;
}

void pollFighter(Fighter& f) {
    KeroPedInfoV1 info{};
    info.size = sizeof info;
    const int32_t rc = hostPedInfo(f.h, &info);
    f.lastPolled = g_uiNow;  // UI clock: advances outside wars too (ally assist) and never resets
    if (rc == KEROSENE_BAD_HANDLE) {
        // Kerosene 0.12 @ 630b9e2: api_ped_info returns BAD_HANDLE only when entity::exists(p) is false or the
        // handle is not a ped. A dead-but-existing ped still returns KEROSENE_OK with info.alive == 0 (its
        // identity is kept), and pruneWorldPeds() drops vanished handles before the next cap check. So the
        // handle is already gone/untracked: do not hand it to despawnCorpses(), which could despawn a reused
        // handle. Release recruits through their normal path, then free our bookkeeping slot now.
        f.inCombat = false;
        if (f.alive) {
            if (f.wantedCop) {
                // Adopted wanted cop: hand the (gone) handle back to Kerosene's release path, never despawn.
                releaseWantedCop(f, "lost", true);
            } else if (f.truceCop) {
                // Adopted truce police: hand the (gone) handle back to Kerosene's release path, never despawn.
                releaseTruceCop(f, "lost", true);
            } else if (f.recruit && !f.despawned) {
                // Keep the handle: releaseRecruit calls ped_release, which drops the adopted ped from
                // Kerosene's adopted list (skipping it leaked adopted slots too). A gone adopted ped is not
                // despawned; releaseRecruit skips ped_release when the handle no longer exists.
                releaseRecruit(f, "lost", true);
            }
            f.alive = false;
            f.hp = 0.f;
            f.deadSince = f.allyAssist ? g_allyNow : g_elapsed;
            f.despawned = true;  // Kerosene prunes the gone handle; no later despawn of a possibly reused handle
            if (!f.allyAssist) recordDeath(f.faction);  // 0.5.13: ally assist deaths are not war deaths
            markCombatActivityNear(f.pos);
            removeBlip(f);
            freeSpawnSlot(f);
        }
        return;
    }
    if (rc != KEROSENE_OK) return;
    f.pos = info.pos;
    f.inVehicle = info.in_vehicle != 0;
    f.inCombat = (info.flags & KEROSENE_PEDFLAG_IN_COMBAT) != 0;
    if (f.alive && float(info.health) < f.hp - 0.5f) f.lastActivity = g_elapsed;
    f.hp = float(info.health);
    if (f.alive && !info.alive) {
        f.alive = false;
        f.inCombat = false;
        f.hp = 0.f;
        f.deadSince = f.allyAssist ? g_allyNow : g_elapsed;
        // 0.5.13 review: When Empty resupply outcome: died while running back / waiting for the refill (queued,
        // worker had not confirmed rounds again yet).
        if (f.ammoEmptyAction == 2 && !f.ammoResupplyCounting) ++g_resupplyDied;
        if (f.wantedCop) {
            // Adopted wanted cops are never despawned: hand them back to the game on death too.
            releaseWantedCop(f, "died", true);
        } else if (f.truceCop) {
            // Adopted truce police are never despawned: hand them back to the game on death too.
            releaseTruceCop(f, "died", true);
        } else if (f.recruit) {
            // Adopted peds are never despawned: hand them back on death too. A death counts as died only,
            // not also as a release (0.5.2).
            releaseRecruit(f, "died", true);
        }
        if (!f.allyAssist) recordDeath(f.faction);  // 0.5.13: ally assist deaths are not war deaths
        markCombatActivityNear(f.pos);
        removeBlip(f);
        freeSpawnSlot(f);
    }
}

// 0.5.13-dev perf spread: pollStep() runs on EVERY tick and spends at most kPollBudgetPerTick ped_info reads
// from the shared per-tick budget. A fighter is due when g_uiNow - lastPolled reaches the interval for its
// class: priority fighters (ally-assist, in combat, pursuing, cops/animals, recently hit, player opponents in
// range) every kPollPriorityInterval = 0.5 s and idle/far ones every kPollIdleInterval =
// kPollIdleStride * 0.5 s = 2 s (the old 1-in-4 per 0.5 s poll rate). g_uiNow advances on every UI tick, war
// or not, and is not reset by startWar. One of the tick's reads is RESERVED for the oldest due idle fighter:
// while any idle fighter is due, the last read of the tick goes to the oldest idle one (priority fighters get
// the other reads); when no idle fighter is due that read is given back to priority fighters. Among fighters
// of the chosen class the oldest lastPolled goes first. State is read from g_fighters itself (no stored
// indices) and a fighter read this tick is stamped with g_uiNow so it cannot be counted twice. No fighter is
// skipped by an erase, an append or another fighter's polling.
// The 0.5 s (priority) and 2 s (idle) intervals are targets for modest counts. Capacity is 6*FPS reads/s
// (minus the occasional reserved idle read); at 30 fps that is ~180/s, enough for about 75-85 priority
// fighters at 2/s with a few idle due, or for fewer at lower FPS (20 fps = 120/s). Above that the due queue
// is served oldest-first, so each fighter is still polled, just later: a priority fighter waits roughly
// N_priority / (reads per second) from the moment it becomes due (e.g. 70 priority + 10 idle at 20 fps:
// about 0.6 s instead of 0.5 s; idle ones still get their reserved read and clear in due order). The 2 s
// idle interval likewise holds only while the due idle queue clears within 2 s. Death/relocation/win checks
// read the same alive/pos fields and simply see a death up to that queueing delay later. There is no "poll
// finished" gate anywhere in this file; despawnCorpses() keeps its old 0.5 s cadence.
void pollStep() {
    KeroVec3 playerPos{};
    const bool havePlayerPos = g_api->player_pos(g_api->context, &playerPos) == KEROSENE_OK;
    const double now = g_uiNow;
    int budget = kPollBudgetPerTick;
    while (budget > 0 && g_pedInfoBudgetLeft > 0) {
        size_t bestPrio = g_fighters.size(), bestIdle = g_fighters.size();
        double bestPrioAge = 0.0, bestIdleAge = 0.0;
        for (size_t i = 0; i < g_fighters.size(); ++i) {
            const Fighter& f = g_fighters[i];
            if (!f.alive || f.despawned) continue;  // never call ped_info on a ped we already know is dead
            if (f.lastPolled >= now) continue;  // already read this tick
            const bool prio = pollPriority(f, playerPos, havePlayerPos);
            const double age = now - f.lastPolled;
            if (age < (prio ? kPollPriorityInterval : kPollIdleInterval)) continue;
            if (prio) {
                if (bestPrio == g_fighters.size() || age > bestPrioAge) {
                    bestPrio = i;
                    bestPrioAge = age;
                }
            } else if (bestIdle == g_fighters.size() || age > bestIdleAge) {
                bestIdle = i;
                bestIdleAge = age;
            }
        }
        size_t pick = g_fighters.size();
        if (bestIdle != g_fighters.size() && (budget <= 1 || bestPrio == g_fighters.size()))
            pick = bestIdle;  // the last read of the tick is reserved for the oldest due idle fighter
        else if (bestPrio != g_fighters.size())
            pick = bestPrio;
        else if (bestIdle != g_fighters.size())
            pick = bestIdle;  // no priority due: idle reads may use the whole budget
        if (pick == g_fighters.size()) break;
        if (!pedInfoBudgetTake()) break;
        --budget;
        pollFighter(g_fighters[pick]);
    }
}

bool factionCentroid(int faction, KeroVec3& out) {
    KeroVec3 c{};
    int n = 0;
    for (const Fighter& f : g_fighters) {
        if (!f.alive || f.despawned || f.allyAssist || f.faction != faction) continue;
        c.x += f.pos.x;
        c.y += f.pos.y;
        c.z += f.pos.z;
        ++n;
    }
    if (n == 0) return false;
    out.x = c.x / float(n);
    out.y = c.y / float(n);
    out.z = c.z / float(n);
    return true;
}

// 0.5.6 police truce: centroid of one tactical group, a faction's main body (holdout=false) or its holdout
// fighters (holdout=true). Outside a truce every fighter has holdout=false, so (faction, false) == factionCentroid.
bool groupCentroid(int faction, bool holdout, KeroVec3& out) {
    KeroVec3 c{};
    int n = 0;
    for (const Fighter& f : g_fighters) {
        if (!f.alive || f.despawned || f.allyAssist || f.faction != faction || f.holdout != holdout) continue;
        c.x += f.pos.x;
        c.y += f.pos.y;
        c.z += f.pos.z;
        ++n;
    }
    if (n == 0) return false;
    out.x = c.x / float(n);
    out.y = c.y / float(n);
    out.z = c.z / float(n);
    return true;
}

// Faction list used by the push and pursuit passes: the war's plans, optional animals and the standalone police
// pseudo-faction (recruited law peds / truce police; 0.5.3).
int tacticalFactions(int* out, int cap) {
    int n = 0;
    for (int i = 0; i < g_planCount && n < cap; ++i) out[n++] = i;
    if (g_animalCount > 0 && n < cap) out[n++] = kAnimalFaction;
    if (factionAlive(kPoliceFaction) > 0 && n < cap) out[n++] = kPoliceFaction;
    return n;
}

// Send half of a faction 60% of the way toward the nearest enemy group's centroid, then fight the nearest enemy.
// 0.5.6 police truce: a partner faction's main body and its holdout group are pushed separately, each toward its
// own enemies.
float nearestEnemyDistance(const Fighter& f, int* factionOut);
void pushFaction(int faction) {
    int list[kMaxFactions + 2];
    const int listCount = tacticalFactions(list, kMaxFactions + 2);
    const bool truceGroups = g_truceActive && g_warPoliceTruce && isPartnerFaction(faction);
    for (int gi = 0; gi < (truceGroups ? 2 : 1); ++gi) {
        const bool holdout = gi == 1;
        KeroVec3 own{};
        if (!groupCentroid(faction, holdout, own)) continue;
        KeroVec3 target{};
        bool have = false;
        float bestDist = 1e9f;
        for (int li = 0; li < listCount; ++li) {
            const int other = list[li];
            for (int ti = 0; ti < 2; ++ti) {
                const bool otherHoldout = ti == 1;
                if (otherHoldout && !isPartnerFaction(other)) continue;
                if (other == faction && otherHoldout == holdout) continue;
                if (!areEnemiesEx(faction, holdout, other, otherHoldout)) continue;
                KeroVec3 c{};
                if (!groupCentroid(other, otherHoldout, c)) continue;
                const float d = dist3(own, c);
                if (d < bestDist) {
                    bestDist = d;
                    target = c;
                    have = true;
                }
            }
        }
        if (!have) {
            if (faction < g_planCount) target = g_anchor[faction];
            else continue;
        }
        // 0.5.1: blend the push target toward the faction anchor so pushes do not drag factions across the whole
        // zone, and skip entirely when the group is already engaged near its anchor.
        if (faction >= 0 && faction < kMaxFactions) {
            const KeroVec3& home = g_anchor[faction];
            if (dist3(own, home) <= float(g_engageRange)) {
                bool engaged = false;
                for (size_t i = 0; i < g_fighters.size() && !engaged; ++i) {
                    const Fighter& f = g_fighters[i];
                    if (f.faction != faction || f.holdout != holdout || !f.alive || f.despawned || f.allyAssist) continue;
                    if (nearestEnemyDistance(f) <= float(g_engageRange)) engaged = true;
                }
                if (engaged) continue;  // already fighting at the anchor
            }
            target.x = target.x * 0.6f + home.x * 0.4f;
            target.y = target.y * 0.6f + home.y * 0.4f;
            target.z = target.z * 0.6f + home.z * 0.4f;
        }
        std::vector<size_t> members;
        for (size_t i = 0; i < g_fighters.size(); ++i)
            // 0.5.8 review L2: wanted cops follow the player's chase; the stalemate push never moves them.
            // 0.5.13 review M1: ally-assist fighters are not war fighters and never get push orders.
            if (g_fighters[i].faction == faction && g_fighters[i].holdout == holdout && g_fighters[i].alive &&
                !g_fighters[i].despawned && !g_fighters[i].wantedCop && !g_fighters[i].allyAssist)
                members.push_back(i);
        for (size_t k = 0; k < members.size(); k += 2) {
            Fighter& f = g_fighters[members[k]];
            if (f.pursuing) continue;  // pursuit already moved it; the stalemate push skips it
            if (f.huntMode != 0) continue;  // 0.5.13 manhunt: ordered by manhuntPass
            if (ammoWalkingBack(f) || f.pendingReissue || retaliationWindowOpen(f)) continue;  // 0.5.5; 0.5.13 review 3/6
            KeroVec3 point{};
            point.x = f.pos.x + (target.x - f.pos.x) * 0.6f;
            point.y = f.pos.y + (target.y - f.pos.y) * 0.6f;
            point.z = f.pos.z + (target.z - f.pos.z) * 0.6f;
            g_api->ped_go_to(g_api->context, f.h, point, 1.0f);
            const KeroHandle enemy = chooseTarget(f, false);
            if (handleValid(enemy)) g_api->ped_fight(g_api->context, f.h, enemy);
        }
    }
}

void stalematePush() {
    for (int faction = 0; faction < g_planCount; ++faction) pushFaction(faction);
    if (g_animalCount > 0) pushFaction(kAnimalFaction);
    if (factionAlive(kPoliceFaction) > 0) pushFaction(kPoliceFaction);  // 0.5.3: police pseudo-faction pushes too
    ++g_pushes;
    g_lastPushTime = g_elapsed;
    const double without = g_elapsed - g_lastDeathTime;
    logf(KEROSENE_LOG_INFO, "stalemate push #%d after %.0f s without deaths", g_pushes,
         without < 0.0 ? 0.0 : without);
}

// ---- pursuit (0.2.3) ----------------------------------------------------------------------------
float nearestEnemyDistance(const Fighter& f, int* factionOut) {
    float best = 1e9f;
    int bf = -1;
    for (const Fighter& o : g_fighters) {
        if (!o.alive || o.despawned || o.allyAssist) continue;
        if (!areEnemiesEx(f.faction, f.holdout, o.faction, o.holdout)) continue;
        const float d = dist3(f.pos, o.pos);
        if (d < best) { best = d; bf = o.faction; }
    }
    if (factionOut) *factionOut = bf;
    return best;
}

// 0.5.6 police truce: cooldowns and episodes are keyed by (faction, holdout group, target, target group), so a
// holdout group stalling on the police never puts the gang's main body on cooldown (or the other way round).
PursuitMemo* pursueMemoFor(int faction, bool holdout, int target, bool targetHoldout) {
    for (PursuitMemo& m : g_pursueMemo)
        if (m.faction == faction && m.holdout == holdout && m.target == target && m.targetHoldout == targetHoldout)
            return &m;
    return nullptr;
}
bool pursueCooling(int faction, bool holdout, int target, bool targetHoldout, double now) {
    PursuitMemo* m = pursueMemoFor(faction, holdout, target, targetHoldout);
    return m && m->until > now;
}
void rememberPursuit(int faction, bool holdout, int target, bool targetHoldout, double now) {
    PursuitMemo* carry = pursueMemoFor(faction, holdout, target, targetHoldout);
    const bool burst = carry && now - carry->lastFailure <= kPursuitBurst;
    int failures = carry ? carry->failures : 0;
    if (!burst) {
        if (carry && carry->until < now - kPursuitDecay) failures = 0;
        ++failures;
    }
    const double cooldown = failures >= 3 ? 90.0 : failures == 2 ? 45.0 : 20.0;
    PursuitMemo* slot = carry;
    if (!slot) {
        slot = &g_pursueMemo[0];
        for (PursuitMemo& m : g_pursueMemo) {
            if (m.until <= now) { slot = &m; break; }
            if (m.until < slot->until) slot = &m;
        }
    }
    slot->faction = faction;
    slot->holdout = holdout;
    slot->target = target;
    slot->targetHoldout = targetHoldout;
    slot->until = now + cooldown;
    slot->lastFailure = now;
    slot->failures = failures;
    logf(KEROSENE_LOG_INFO, "pursuit cooldown faction %d%s target %d%s %.0f s (%d failures)", faction,
         holdout ? " (holdouts)" : "", target, targetHoldout ? " (holdouts)" : "", cooldown, failures);
}

PursuitEpisode* pursueEpisodeFor(int faction, bool holdout, int target, bool targetHoldout) {
    for (PursuitEpisode& e : g_pursueEpisode)
        if (e.active && e.faction == faction && e.holdout == holdout && e.target == target &&
            e.targetHoldout == targetHoldout)
            return &e;
    return nullptr;
}
PursuitEpisode* beginEpisode(int faction, bool holdout, int target, bool targetHoldout, double now, float d) {
    PursuitEpisode* e = pursueEpisodeFor(faction, holdout, target, targetHoldout);
    if (e) { e->seen = true; return e; }
    e = nullptr;
    for (PursuitEpisode& s : g_pursueEpisode)
        if (!s.active) { e = &s; break; }
    if (!e) e = &g_pursueEpisode[0];
    *e = PursuitEpisode{};
    e->active = true;
    e->seen = true;
    e->faction = faction;
    e->holdout = holdout;
    e->target = target;
    e->targetHoldout = targetHoldout;
    e->lastCheck = now;
    e->checkDist = d;
    logf(KEROSENE_LOG_INFO, "pursuit: faction %d%s -> faction %d%s (%.0f m)", faction, holdout ? " (holdouts)" : "",
         target, targetHoldout ? " (holdouts)" : "", double(d));
    return e;
}

// One 1 Hz pass. Orders are budgeted and the starting faction rotates, so the work spreads across
// ticks instead of favouring faction 0 every second.
void pursuitPass(double dt) {
    if (!g_pursue || !g_warActive || !g_api) return;
    const double now = g_elapsed;
    const float engage = float(g_engageRange);

    for (Fighter& f : g_fighters) f.pursuing = false;
    g_pursuingCount = 0;
    g_engagedCount = 0;
    for (PursuitEpisode& e : g_pursueEpisode) e.seen = false;

    // Faction list this war, animals and the standalone police pseudo-faction (recruited law peds when no law
    // plan exists; 0.5.3; truce police during a police truce) included. Every index used with g_plans/g_anchor
    // below stays guarded by faction < g_planCount / faction < kMaxFactions, and g_pursuit is sized kSideCount = 6.
    int factions[kMaxFactions + 2];
    const int factionCount = tacticalFactions(factions, kMaxFactions + 2);

    struct PairDist { int faction; bool holdout; int target; bool targetHoldout; float dist; };
    PairDist pairs[kPursuitMemo];
    int pairCount = 0;
    const auto notePair = [&](int faction, bool holdout, int target, bool targetHoldout, float d) {
        for (int i = 0; i < pairCount; ++i)
            if (pairs[i].faction == faction && pairs[i].holdout == holdout && pairs[i].target == target &&
                pairs[i].targetHoldout == targetHoldout) {
                if (d < pairs[i].dist) pairs[i].dist = d;
                return;
            }
        if (pairCount < kPursuitMemo) pairs[pairCount++] = PairDist{faction, holdout, target, targetHoldout, d};
    };

    int orders = 0;
    const int start = factionCount > 0 ? (g_pursuitCursor++ % factionCount) : 0;
    for (int oi = 0; oi < factionCount; ++oi) {
        const int faction = factions[(start + oi) % factionCount];
        if (factionAlive(faction) <= 0) continue;
        // 0.5.6 police truce: a partner runs two tactical groups, its main body and its holdout fighters. Each group
        // has its own enemies, squad target and reissue timer (g_pursuit / g_holdoutPursuit). Without a truce every
        // fighter has holdout=false, so there is only the main group.
        const bool truceGroups = g_truceActive && g_warPoliceTruce && isPartnerFaction(faction);
        for (int gi = 0; gi < (truceGroups ? 2 : 1); ++gi) {
            const bool holdout = gi == 1;
            KeroVec3 own{};
            if (!groupCentroid(faction, holdout, own)) continue;

            FactionPursuit& fp = holdout ? g_holdoutPursuit[faction] : g_pursuit[faction];
            fp.reissue += dt;
            bool reissue = fp.reissue >= kPursuitReissue;

            // Gather on-foot living members of this group.
            int members[kPursuitRoster];
            int memberCount = 0;
            for (size_t i = 0; i < g_fighters.size() && memberCount < kPursuitRoster; ++i) {
                const Fighter& f = g_fighters[i];
                if (f.allyAssist || f.faction != faction || f.holdout != holdout || !f.alive || f.despawned || f.inVehicle ||
                    f.aaRole)
                    continue;
                // 0.5.5: empty fighters retreat to the anchor instead of pursuing; 0.5.13 review 3/6: pending re-order
                // or an open retaliation window also leaves the fighter alone until it ends.
                if (f.huntMode != 0 || ammoWalkingBack(f) || f.pendingReissue || retaliationWindowOpen(f)) continue;
                members[memberCount++] = int(i);
            }
            if (memberCount == 0) continue;
            if (reissue) fp.reissue = 0.0;

            // Squad target: nearest enemy group's nearest ped. Individual: chosen per fighter.
            int squadTarget = -1;
            bool squadHoldout = false;
            KeroHandle squadPed{};
            KeroVec3 squadPos{};
            if (g_pursuitMode == 0) {
                float best = 1e9f;
                for (int j = 0; j < factionCount; ++j) {
                    const int other = factions[j];
                    for (int ti = 0; ti < 2; ++ti) {
                        const bool otherHoldout = ti == 1;
                        if (otherHoldout && !isPartnerFaction(other)) continue;
                        if (other == faction && otherHoldout == holdout) continue;
                        if (!areEnemiesEx(faction, holdout, other, otherHoldout)) continue;
                        if (pursueCooling(faction, holdout, other, otherHoldout, now)) continue;
                        KeroVec3 c{};
                        if (!groupCentroid(other, otherHoldout, c)) continue;
                        const float d = dist3(own, c);
                        if (d < best) { best = d; squadTarget = other; squadHoldout = otherHoldout; }
                    }
                }
                if (squadTarget >= 0) {
                    float bestPed = 1e9f;
                    for (const Fighter& o : g_fighters) {
        if (!o.alive || o.despawned || o.allyAssist || o.faction != squadTarget || o.holdout != squadHoldout) continue;
                        const float d = dist3(own, o.pos);
                        if (d < bestPed) { bestPed = d; squadPed = o.h; squadPos = o.pos; }
                    }
                }
                if (squadTarget != fp.target && squadTarget >= 0) reissue = true;  // fresh target chases now
                fp.target = squadTarget;
                fp.targetPed = squadPed;
            }

            // Cover style keeps about a quarter of the group (at least one) as anchors holding the line.
            bool anchor[kPursuitRoster] = {};
            if (g_pursuitMode == 0 && g_combatStyle == 2 && memberCount > 0) {
                const KeroVec3 holdAt = faction < kMaxFactions ? g_anchor[faction] : g_zoneCentre;
                const int anchorCount = std::max(1, (memberCount + 3) / 4);
                int chosen[kPursuitRoster] = {};
                for (int a = 0; a < anchorCount; ++a) {
                    int pick = -1;
                    float pickD = 1e9f;
                    for (int mi = 0; mi < memberCount; ++mi) {
                        if (chosen[mi]) continue;
                        const float d = dist3(g_fighters[members[mi]].pos, holdAt);
                        if (d < pickD) { pickD = d; pick = mi; }
                    }
                    if (pick < 0) break;
                    chosen[pick] = 1;
                    anchor[pick] = true;
                }
            }

            if (g_pursuitMode == 0 && squadTarget < 0) continue;  // every enemy group is cooling or empty

            for (int mi = 0; mi < memberCount; ++mi) {
                if (anchor[mi]) continue;
                Fighter& f = g_fighters[members[mi]];
                const float nearest = nearestEnemyDistance(f);
                const bool idle = nearest > engage || (now - f.lastActivity) >= kPursuitIdle;
                if (!idle) continue;

                int tFac = -1;
                bool tHold = false;  // 0.5.6: whether the target ped belongs to a holdout group
                KeroHandle tPed{};
                KeroVec3 tPos{};
                if (g_pursuitMode == 0) {
                    tFac = squadTarget;
                    tHold = squadHoldout;
                    tPed = squadPed;
                    tPos = squadPos;
                } else {
                    float best = 1e9f;
                    for (const Fighter& o : g_fighters) {
        if (!o.alive || o.despawned || o.allyAssist) continue;
        if (!areEnemiesEx(faction, holdout, o.faction, o.holdout)) continue;
        if (pursueCooling(faction, holdout, o.faction, o.holdout, now)) continue;
                        const float d = dist3(f.pos, o.pos);
                        if (d < best) { best = d; tFac = o.faction; tHold = o.holdout; tPed = o.h; tPos = o.pos; }
                    }
                    if (tFac < 0) continue;  // every nearby enemy is cooling
                }
                if (!handleValid(tPed)) continue;

                const float d = dist3(f.pos, tPos);
                if (d <= engage) {
                    ++g_engagedCount;  // engaged fighters accrue no pursuit failures
                    if (orders < kPursuitBudget) {
                        g_api->ped_fight(g_api->context, f.h, tPed);
                        ++orders;
                        ++g_pursuitOrders;
                        ++g_pursuitFights;
                        // Assault/Cover as selected; Cover keeps the ped using cover once it is close.
                        g_api->ped_combat_style(g_api->context, f.h, combatPreset());
                    }
                } else {
                    ++g_pursuingCount;
                    f.pursuing = true;
                    notePair(faction, holdout, tFac, tHold, d);
                    if (reissue && orders < kPursuitBudget) {
                        // Standoff point engaged-range short of the target, with a +/-6 m lateral spread so
                        // members don't walk single-file.
                        float dx = f.pos.x - tPos.x, dy = f.pos.y - tPos.y;
                        float len = std::sqrt(dx * dx + dy * dy);
                        if (len < 0.5f) { dx = 1.f; dy = 0.f; len = 1.f; }
                        const float ux = dx / len, uy = dy / len;
                        const float lateral = float((mi % 3) - 1) * 6.f;
                        KeroVec3 point{};
                        point.x = tPos.x + ux * engage - uy * lateral;
                        point.y = tPos.y + uy * engage + ux * lateral;
                        point.z = tPos.z;
                        g_api->ped_go_to(g_api->context, f.h, point, 1.0f);
                        ++orders;
                        ++g_pursuitOrders;
                    }
                }
            }
        }
    }

    // Episode progress: a chase that closes under 3 m in 6 s counts one failure and cools the target.
    for (int i = 0; i < pairCount; ++i) {
        const int faction = pairs[i].faction;
        const bool holdout = pairs[i].holdout;
        const int target = pairs[i].target;
        const bool targetHoldout = pairs[i].targetHoldout;
        if (pursueCooling(faction, holdout, target, targetHoldout, now)) continue;
        PursuitEpisode* e = beginEpisode(faction, holdout, target, targetHoldout, now, pairs[i].dist);
        if (now - e->lastCheck >= kPursuitStall) {
            if (e->checkDist - pairs[i].dist < kPursuitProgress) {
                rememberPursuit(faction, holdout, target, targetHoldout, now);
                e->active = false;
                e->seen = false;
                continue;
            }
            e->checkDist = pairs[i].dist;
            e->lastCheck = now;
        }
    }
    for (PursuitEpisode& e : g_pursueEpisode)
        if (e.active && !e.seen) e.active = false;
}

void updateWaves(double dt) {
    if (!g_waves) return;
    if (movingRollingActive()) return;  // 0.5.7: rolling moving war pauses foot waves
    // 0.5.3: hitting Kerosene's ped limit only ended that wave; the next interval retries (the old permanent
    // g_spawnLimitHit return here deadlocked Endless wars with one faction at 0 alive).
    g_waveTimer += dt;
    if (g_waveTimer < double(g_waveInterval)) return;
    g_waveTimer = 0.0;

    const int alive = aliveWithin(1.5f);
    const int owned = ownedPedCount();  // live owned peds; dead ones are despawned a few seconds after death
    const int roomWave = g_effectiveMaxAlive - alive;
    // Car, air, transport and moving-war crews still seated hold ped slots too (0.5.2, 0.5.7).
    const int roomTotal = spawnRoom(g_effectiveCap);  // 0.5.13 review M1: shared formula (owned already counted)

    int count = std::min(g_waveSize, std::min(roomWave, roomTotal));
    if (count <= 0) {
        if (!g_waveSkipLogged || g_elapsed - g_slotLogTimer >= 30.0) {
            g_waveSkipLogged = true;
            g_slotLogTimer = g_elapsed;
            char usage[320];
            slotUsageText(usage, sizeof usage);
            logf(KEROSENE_LOG_INFO, "wave skipped: alive %d/%d, owned %d/%d; %s", alive, g_effectiveMaxAlive, owned,
                 g_effectiveCap, usage);
        }
        return;
    }

    // Skip an anchor whose recent wave met no safe spawn point (kWaveAnchorCooldownS); if every faction is waiting,
    // skip this interval and try again next time. The faction with the fewest fighters alive goes first, so a side
    // that fell short gets the first reinforcement. Waves never exceed Max alive, Max total, the ped cap or reserves.
    int faction = -1;
    int fewest = 0;
    const double now = g_elapsed;
    for (int i = 0; i < g_planCount; ++i) {
        if (now < g_waveAnchorCooldownUntil[i].load()) continue;
        const int n = factionAlive(i);
        if (faction < 0 || n < fewest) {
            faction = i;
            fewest = n;
        }
    }
    if (faction < 0) return;

    KeroVec3 centre = g_zoneCentre;
    if (g_zoneMode == 1 && g_api->player_pos(g_api->context, &centre) != KEROSENE_OK) centre = g_zoneCentre;

    KeroVec3 anchors[kMaxFactions];
    for (int i = 0; i < kMaxFactions; ++i) anchors[i] = factionAnchor(i, centre);
    KeroVec3 anchorsByStep[kAnchorSteps];  // 0.5.13 spawn balance: [0] is the normal anchor, then alternatives
    for (int s = 0; s < kAnchorSteps; ++s) anchorsByStep[s] = factionAnchorAt(faction, centre, s);

    WaveCtx* ctx = new WaveCtx;
    ctx->faction = faction;
    ctx->count = count;
    ctx->modelOffset = g_waveIndex;
    ctx->plan = g_plans[faction];
    ctx->anchor = anchorsByStep[0];
    ctx->centre = centre;
    ctx->side = spawnSideFor(faction);
    for (int i = 0; i < kMaxFactions; ++i) ctx->anchors[i] = anchors[i];
    for (int s = 0; s < kAnchorSteps; ++s) ctx->anchorsByStep[s] = anchorsByStep[s];
    for (int s = 0; s < kAnchorSteps; ++s) ctx->anchorDist[s] = anchorDistanceForStep(s);
    ctx->epoch = g_warEpoch.load();
    ctx->reserve = count;
    addWaveReserve(ctx->epoch, count);  // 0.5.13 review M1: in flight until committed (or released below)
    g_waveIndex += count;
    if (g_api->post_job(g_api->context, "Ped War: reinforcements", waveJob, ctx) != KEROSENE_OK) {
        releaseWaveReserve(ctx->epoch, count);
        delete ctx;
        logLine(KEROSENE_LOG_WARNING, "reinforcement job not queued.");
    } else {
        ++g_wavesSent;
    }
}

void updateStatusEnd(double dt) {
    if (g_endCondition == 0 && g_elapsed >= double(g_duration)) {
        stopWar("War over: time.");
        return;
    }
    // Last standing waits until no deployment/wave/relocate reserve is in flight, so a side still deploying cannot
    // look eliminated; if a side never deployed because of no-safe answers, say so instead of blaming the war.
    if (g_endCondition == 1 && !g_fighters.empty() && aliveGroups() <= 1 && waveReservePending() == 0) {
        const int groups = aliveGroups();
        const unsigned noSafeMask = g_noSafeDeployMask.load();
        bool sideNeverDeployed = false;
        for (int i = 0; i < g_planCount && i < kMaxFactions; ++i)
            if (noSafeMask & (1u << unsigned(i))) sideNeverDeployed = true;
        if (g_animalCount > 0 && (noSafeMask & (1u << unsigned(kAnimalFaction)))) sideNeverDeployed = true;
        if (groups == 0)
            stopWar("War over: no side left standing.");
        else if (sideNeverDeployed)
            stopWar("War over: one side left standing; the other side could not be deployed (no safe spawn point).");
        else
            stopWar("War over: one side left standing.");
        return;
    }
    (void)dt;
}

// Timed tier ramp. Runs on the UI fiber; the tier is published atomically so worker jobs read it.
void updateEscalation() {
    if (!g_escalation || !g_warActive) return;
    const int step = clampInt(g_escStepMin, 1, 10);
    const int tier = std::min(g_warEscMaxTier, g_escStartTier + int(g_elapsed / (double(step) * 60.0)));  // 0.5.13: snapshot
    if (tier == g_escTierLogged) return;
    g_escTier = tier;
    g_escTierLogged = tier;
    logf(KEROSENE_LOG_INFO, "escalation tier %d (weapons %d, vehicles %d)", tier, tier, tier);
    char line[96];
    std::snprintf(line, sizeof line, "Ped War: escalation tier %d.", tier);
    note(line);
    if (g_escUpgrade && hasGiveWeapon()) {
        // 0.5.13 (D): coalesce tier rises. Any upgrade items still waiting from an earlier rise are dropped first,
        // then every eligible fighter is queued once; each item gives the tier current g_escTier when the worker
        // runs it (a jump 1 -> 4 therefore hands out T4, not T2 then T3 then T4).
        {
            std::lock_guard<std::mutex> lock(g_armMutex);
            g_armPending.erase(std::remove_if(g_armPending.begin(), g_armPending.end(),
                                              [](const ArmItem& it) { return it.keepRounds && it.kind == ARM_ARM; }),
                               g_armPending.end());
        }
        int n = 0;
        for (Fighter& f : g_fighters) {
            if (!f.alive || f.despawned || f.animal || f.truceCop || f.wantedCop || f.allyAssist) continue;  // 0.5.6: truce police keep their own loadout
            // 0.5.13 lane 1: launcher roles keep their launcher; a dry / melee / When Empty fighter is owned by
            // the empty-fighter pass and is never re-armed by an upgrade.
            if (f.aaRole || f.buster || f.launcherHash != 0) continue;
            if (f.ammoEmptyAction != -1 || f.ammoMeleeGiven || f.ammoMeleePending || f.ammoMeleeRetry ||
                f.meleeFallback || f.unarmed)
                continue;
            // 0.5.13 L2: an empty fighter walking back to its anchor (When Empty Retreat/Resupply) is already
            // being handled by the empty pass.
            if (ammoWalkingBack(f)) continue;
            // lane 1: an upgrade item still in flight already gives the latest tier; queue nothing twice for him.
            if (isUpgradeActive(f.h)) continue;
            queueArm(f.h, f.type, true, f.gunHash);
            ++n;
        }
        if (n > 0) {
            // 0.5.13 review M2: g_escUpgrades is counted from the worker results (re-armed only), not here.
            logf(KEROSENE_LOG_INFO,
                 "escalation upgrade: queued %d fighters for tier %d (re-arming %d at a time, %.1f s apart; "
                 "new spawns, resupply and no-weapon repairs go first)",
                 n, tier, kUpgradeBatch, kUpgradeGapS);
        }
    }
}

// 0.5.13 gear accuracy: raise living gang fighters to the tier-4 ranges when the tier reaches 4 mid-war (new
// spawns at tier 4 already roll the boosted ranges in randomAccuracy and carry f.accuracyBoosted). UI fiber only
// (ped_accuracy is a UI-fiber call) and only while a war runs. Each tick examines at most
// kGangAccuracyBoostPerTick eligible fighters: every examination uses one slot of that budget, whether it ends at
// the ped_info read (dead/gone ped) or goes on to ped_accuracy, so gone peds cannot cause an unbounded run of
// calls in one tick. Dead, gone and released peds are skipped (f.alive, f.despawned, handleValid, and a live
// ped_info read before the call). A ped_accuracy failure counts in g_accuracyFailed, leaves f.accuracy at the
// value actually applied, and is retried at most kGangAccuracyBoostMaxTries - 1 more times (2 attempts per
// fighter per war); a fighter is marked boosted only when ped_accuracy returns OK. Independent of "Upgrade
// existing fighters" (that setting is about guns). If the tier falls below 4 the sweep pauses: fighters already
// raised keep the boosted value for the rest of the war, the rest stay on their base roll and are picked up if
// the tier returns to 4 (fighters spawned while below 4 included). One log line per war when the sweep first
// runs out of work; it reports that first completed sweep's successes and failures (fighters raised by a later
// returning tier are not added to it).
bool gangAccuracyBoostEligible(const Fighter& f) {
    return f.type == FT_GANG && !f.animal && !f.truceCop && !f.wantedCop && !f.allyAssist && !f.accuracyBoosted &&
           f.accuracyBoostTries < kGangAccuracyBoostMaxTries && f.alive && !f.despawned && handleValid(f.h);
}
void gangAccuracyBoostPass() {
    if (!g_warActive || !g_api || !hasPedAccuracy()) return;
    if (!gangAccuracyBoostFor(FT_GANG)) return;  // Escalation off or tier below 4: nothing to do
    int done = 0;
    bool more = false;
    for (Fighter& f : g_fighters) {
        if (!gangAccuracyBoostEligible(f)) continue;
        if (done >= kGangAccuracyBoostPerTick) {
            more = true;  // an eligible living gang fighter is left for the next tick
            break;
        }
        // 0.5.13-dev perf spread: lowest priority (P4): only what is left of the shared ped_info budget after the
        // always-on passes is used; an empty budget simply leaves the fighter for the next tick.
        if (!pedInfoBudgetTake()) {
            more = true;
            break;
        }
        ++done;  // every examined fighter uses one slot of this tick's budget (ped_info failure included)
        KeroPedInfoV1 info{};
        info.size = sizeof info;
        if (hostPedInfo(f.h, &info) != KEROSENE_OK || !info.alive) continue;  // dead/gone: poll clears it
        const int value = clampInt(boostedGangAccuracyRoll(), 0, 100);
        if (g_api->ped_accuracy(g_api->context, f.h, value) == KEROSENE_OK) {
            ++g_accuracyOk;
            f.accuracy = value;
            f.accuracyBoosted = true;  // once per fighter, on success only
            ++g_gangAccBoosted;
        } else {
            ++g_accuracyFailed;
            ++g_gangAccFailed;
            ++f.accuracyBoostTries;  // bounded retry; f.accuracy stays the value that was really applied
        }
    }
    if (!more && !g_gangAccLogged && (g_gangAccBoosted > 0 || g_gangAccFailed > 0)) {
        g_gangAccLogged = true;
        logf(KEROSENE_LOG_INFO,
             "accuracy boost: tier %d raised %d living gang fighter(s) to %d-%d (Assault/Cover) / %d-%d (Stand); "
             "%d call(s) failed",
             kGangBoostTier, g_gangAccBoosted, kGangBoostAssaultMin, kGangBoostAssaultMax, kGangBoostStandMin,
             kGangBoostStandMax, g_gangAccFailed);
    }
}

// ---- ambient recruits (0.5.0) ---------------------------------------------------------------------
// Adopt nearby gang and law peds into the war. Core and always on during a war while the cap is above zero; the
// cap is the only off switch. Adopted peds are released with ped_release, never despawned.

int recruitRadius() {
    return g_recruitRadius >= 50 ? clampInt(g_recruitRadius, 50, 300) : clampInt(g_radius, 50, 300);
}

int lawFactionIndex() {
    for (int i = 0; i < g_planCount; ++i)
        if (g_plans[i].type == FT_LAW) return i;
    return -1;
}

// 0.5.4: Kerosene's ped_info.category comes from peds.txt's model labels, not the game's relationship groups,
// and ambient gang peds in this build rarely carry a "Gangs" model label. The game's data/relationships.meta
// has named REL_GANG* groups (Kerosene's own relationship research confirms group hashes are joaat names),
// so the group hash on ped_info is the reliable gang signal. flavour is the matching kGangSets index, or -1
// for a named gang with no matching Ped War set. GTA V's GANG_* / AMBIENT_GANG_* names are kept as well: the
// game still uses GTA V group hashes for PLAYER and COP.
struct GangGroup {
    uint32_t hash;
    int flavour;
};
constexpr GangGroup kGangGroups[] = {
    {joaat("REL_GANG"), -1},
    {joaat("REL_GANG_KOLT_AND_ASSOCIATES"), 7},
    {joaat("REL_GANG_FAP"), -1},
    {joaat("REL_GANG_KINGFISHERS"), 0},
    {joaat("REL_GANG_M7"), 2},
    {joaat("REL_GANG_CASHCITY"), 6},
    {joaat("REL_GANG_LA_POLILLA_NEGRA"), 3},
    {joaat("REL_GANG_GUARDIA"), 4},
    {joaat("REL_GANG_GRAVELLIS"), -1},
    {joaat("REL_GANG_RUSSIANMAFIA"), -1},
    {joaat("REL_GANG_PTT"), -1},
    {joaat("REL_GANG_FINAL_CHAPTER"), 8},
    {joaat("REL_GANG_3AM_CLUB"), -1},
    {joaat("REL_GANG_SAN_4_SAN"), 1},
    {joaat("REL_PILL_GANG"), -1},
    {joaat("REL_BILL_MAFIA"), -1},
    {joaat("GANG_1"), -1}, {joaat("GANG_2"), -1}, {joaat("GANG_3"), -1}, {joaat("GANG_4"), -1},
    {joaat("GANG_5"), -1}, {joaat("GANG_6"), -1}, {joaat("GANG_7"), -1}, {joaat("GANG_8"), -1},
    {joaat("GANG_9"), -1}, {joaat("GANG_10"), -1},
    {joaat("AMBIENT_GANG_LOST"), -1}, {joaat("AMBIENT_GANG_MEXICAN"), -1},
    {joaat("AMBIENT_GANG_FAMILY"), -1}, {joaat("AMBIENT_GANG_BALLAS"), -1},
    {joaat("AMBIENT_GANG_CULT"), -1}, {joaat("AMBIENT_GANG_SALVA"), -1},
    {joaat("AMBIENT_GANG_WECHANG"), -1}, {joaat("AMBIENT_GANG_EMPIRE"), -1},
    {joaat("AMBIENT_GANG_HILLBILLY"), -1}, {joaat("AMBIENT_GANG_MARABABU"), -1},
};
constexpr uint32_t kCopGroup = joaat("COP");
constexpr int kGangGroupUnknown = -2;
constexpr int kGangGroupGeneric = -1;

int gangGroupFlavour(uint32_t group) {
    if (!group) return kGangGroupUnknown;
    for (const GangGroup& g : kGangGroups)
        if (g.hash == group) return g.flavour;
    return kGangGroupUnknown;
}

// A ped's current side may already have been changed by another addon; the default side is the model's home
// group, so either one identifying a gang (or COP) is enough to classify it.
int gangFlavourOf(const KeroPedInfoV1& info) {
    const int side = gangGroupFlavour(info.side);
    const int home = gangGroupFlavour(info.home_side);
    if (side >= 0) return side;
    if (home >= 0) return home;
    return side != kGangGroupUnknown ? side : home;
}

bool isLawGroup(const KeroPedInfoV1& info) {
    return info.side == kCopGroup || info.home_side == kCopGroup;
}

// 0.5.9: model-key fallback for the three peds.txt categories Kerosene's ESP already labels "Police" but
// ped_info.category reports as OTHER (SWAT & Tactical, Military & Coast Guard, Security & Guards).
bool isLawModelKey(uint64_t model) {
    // 0.5.9 review L1: the 64 model keys are hashed once on first use instead of on every check (modelKey is a
    // plain name hash; this runs on the UI fiber only, and the static initialisation is thread-safe anyway).
    static_assert(sizeof(kLawSwatModels) / sizeof(kLawSwatModels[0]) +
                          sizeof(kLawMilitaryModels) / sizeof(kLawMilitaryModels[0]) +
                          sizeof(kLawSecurityModels) / sizeof(kLawSecurityModels[0]) ==
                      64,
                  "law model tables changed size; update the key cache");
    static uint64_t keys[64] = {};
    static bool ready = false;
    if (!ready) {
        int n = 0;
        for (const char* name : kLawSwatModels) keys[n++] = modelKey(name);
        for (const char* name : kLawMilitaryModels) keys[n++] = modelKey(name);
        for (const char* name : kLawSecurityModels) keys[n++] = modelKey(name);
        ready = true;
    }
    for (int i = 0; i < 64; ++i)
        if (keys[i] == model) return true;
    return false;
}

// The single law predicate used by the Police Truce, Wanted backup and gang recruit classification: peds.txt
// "Police & Law" (category LAW), the COP relationship group, or a model from the SWAT/Military/Security tables.
bool isLawPed(const KeroPedInfoV1& info) {
    return info.category == KEROSENE_CATEGORY_LAW || isLawGroup(info) || isLawModelKey(info.model);
}

// FT_LOCAL factions are partner factions too: "Use locals" converts every gang plan to FT_LOCAL, and the old
// FT_GANG-only scan then had nowhere to put a recruited gang ped. Never branch to kPoliceFaction here.
// Partners = every war faction plan that is not FT_LAW (gangs and locals). The Police Truce pauses partner mains
// against each other, rolls holdouts only for partner fighters and treats law war factions as police.
bool isPartnerFaction(int i) {
    return i >= 0 && i < g_planCount && g_plans[i].type != FT_LAW;
}

int gangFactionFor(const KeroPedInfoV1& info, int flavour) {
    int match = -1, byModel = -1, nearest = -1, fewest = -1;
    float best = 1e9f;
    int least = 1 << 29;
    for (int i = 0; i < g_planCount; ++i) {
        if (!isPartnerFaction(i)) continue;
        if (flavour >= 0 && std::strcmp(g_plans[i].label, kGangSets[flavour].label) == 0) match = i;
        if (byModel < 0)
            for (int m = 0; m < g_plans[i].modelCount; ++m)
                if (modelKey(g_plans[i].models[m]) == info.model) {
                    byModel = i;
                    break;
                }
        const float d = dist3(info.pos, g_anchor[i]);
        if (d < best) {
            best = d;
            nearest = i;
        }
        const int alive = factionAlive(i);
        if (alive < least) {
            least = alive;
            fewest = i;
        }
    }
    if (match >= 0) return match;
    if (byModel >= 0) return byModel;
    return nearest >= 0 ? nearest : fewest;
}

// 0.5.3: the g_* gang-model fallback is kept for ped models the group table does not name (mission peds in
// gang kits may not carry a gang relationship group). The group table above is the primary classifier.
bool isGangModel(uint64_t model) {
    for (int s = 0; s < kGangSetCount; ++s)
        for (int m = 0; m < kGangSets[s].count; ++m)
            if (modelKey(kGangSets[s].models[m]) == model) return true;
    return false;
}

// Female-only lanes (pw-female): is this ambient ped's model a known female model? ped_info carries only a
// model key, so the check is key equality against the female names in the catalogue pools. A key we do not
// recognise as female fails the female-only gate (safe default); a male-only gate passes only when the model
// is not provably female, so an unknown ambient ped is never blocked from a male-only faction by ignorance.
bool modelIsFemaleKey(uint64_t model) {
    for (const char* name : kPoliceFemaleModels)
        if (modelKey(name) == model) return true;
    for (int s = 0; s < kGangSetCount; ++s)
        for (int m = 0; m < kGangSets[s].count; ++m)
            if (isFemaleModelName(kGangSets[s].models[m]) && modelKey(kGangSets[s].models[m]) == model) return true;
    for (const char* name : kGenericFemaleGangs)
        if (modelKey(name) == model) return true;
    for (const char* name : kLocalFemaleModels)
        if (modelKey(name) == model) return true;
    return false;
}

bool recruitMatchesGender(const KeroPedInfoV1& info, int gender) {
    if (gender == 1) return modelIsFemaleKey(info.model);  // female only: only provably female peds
    if (gender == 2) return !modelIsFemaleKey(info.model); // male only: provably female are excluded
    return true;
}

bool isOurPed(KeroHandle h) {
    for (const Fighter& f : g_fighters)
        if (!f.despawned && sameHandle(f.h, h)) return true;
    return false;
}

int recruitCount() {
    int n = 0;
    for (const Fighter& f : g_fighters)
        if (f.recruit && f.alive && !f.despawned) ++n;
    return n;
}

// Release one recruit: ped_release when adopted, side restore in the no-adopt fallback. It never despawns.
// 0.5.2: drop the blip here so every erase path is covered; a death counts as died, not as a release; the side is
// restored even when the ped is already dead (only a handle that no longer exists is skipped).
void releaseRecruit(Fighter& f, const char* why, bool died) {
    if (!f.recruit || f.despawned) return;
    // 0.5.5: a released adopted recruit goes back to the game's default ammo. ped_ammo_set is worker-only and
    // must run while the ped is still ours, so the untrack and the ped_release both happen in one worker job.
    bool deferredRelease = false;
    if (f.ammoFinite && f.adopted && handleValid(f.h) && hasAmmoSet() && hasAdopt() && g_api && g_live) {
        AmmoReleaseCtx* ctx = new AmmoReleaseCtx;
        ctx->releaseAdopted.push_back(f.h);
        if (g_api->post_job(g_api->context, "Ped War: ammo restore", ammoReleaseJob, ctx) == KEROSENE_OK)
            deferredRelease = true;
        else
            delete ctx;
    }
    if (f.adopted && hasAdopt() && handleValid(f.h)) {
        if (!deferredRelease) g_api->ped_release(g_api->context, f.h);
    } else if (handleValid(f.h) && f.homeSide && g_api) {
        g_api->ped_set_side(g_api->context, f.h, f.homeSide);
    }
    removeBlip(f);
    f.despawned = true;
    f.alive = false;
    if (died)
        ++g_recruitsDied;
    else
        ++g_recruitsReleased;
    // 0.5.3: every release is logged with the recruit's own number (no 2 s throttle, so no skipped numbers).
    logf(KEROSENE_LOG_INFO, "recruit %d: %s (%s)", f.recruitNo, died ? "died" : "released", why);
}

// Reap recruits that walked out of the war or (later) died; called from the 1 Hz pass.
void releaseRecruitsBeyond(float factor) {
    float limit = float(g_radius) * factor;
    // 0.5.13 M1: during a truce recruits are kept out to at least the truce area + release margin, so a recruit
    // fighting truce police beyond the warzone is not released mid-fight. 0.5.13 review low: the same 15 s
    // reclaim grace as relocatePass after the truce ends (and the truce-area line during it).
    if ((g_truceActive && g_warPoliceTruce) || g_elapsed < g_truceWideReclaimUntil)
        limit = std::max(limit, truceAreaRadius() + kTruceAreaReleaseMargin);
    for (size_t i = 0; i < g_fighters.size();) {
        Fighter& f = g_fighters[i];
        if (f.recruit && f.alive && dist3(f.pos, g_zoneCentre) > limit) {
            releaseRecruit(f, "left the zone");  // releaseRecruit drops the blip before we erase
            g_fighters.erase(g_fighters.begin() + std::ptrdiff_t(i));
            continue;
        }
        ++i;
    }
}

void releaseAllRecruits(const char* why) {
    for (Fighter& f : g_fighters)
        if (f.recruit) releaseRecruit(f, why);
}

// ---- police truce (0.5.6) -----------------------------------------------------------------------
// Truce police are adopted ambient law peds (ped_adopt) tracked as Fighter entries with faction =
// kPoliceFaction and truceCop set. They are handed back with ped_release (side and tasks restored) and are NEVER
// despawned: Kerosene refuses despawn on adopted peds. They do not touch the recruit counters or the ammo system.
bool truceWarnDue(double& stamp) {
    if (g_elapsed - stamp < 10.0) return false;
    stamp = g_elapsed;
    return true;
}

void releaseTruceCop(Fighter& f, const char* why, bool died) {
    if (!f.truceCop || f.despawned) return;
    if (g_api && handleValid(f.h)) {
        if (hasAdopt()) {
            const int32_t rc = g_api->ped_release(g_api->context, f.h);
            if (rc != KEROSENE_OK && truceWarnDue(g_truceReleaseWarnAt)) {
                logf(KEROSENE_LOG_WARNING, "truce: ped_release failed rc %d; the truce police entry is dropped anyway",
                     int(rc));
            }
        } else if (f.homeSide) {
            g_api->ped_set_side(g_api->context, f.h, f.homeSide);
        }
    }
    removeBlip(f);
    f.despawned = true;  // never handed to cleanupNow/despawnBatch
    f.alive = false;
    if (died) ++g_trucePoliceKilled; else ++g_trucePoliceReleased;
    logf(KEROSENE_LOG_INFO, "truce police: %s (%s)", died ? "died" : "released", why);
}

// Release every truce police entry still in the fighter list (never despawns) and, with erase, drop those
// entries from the list. Dead ones already went through releaseTruceCop in pollFighters; erasing them too keeps
// the list clean for what follows.
int releaseAllTrucePolice(const char* why, bool erase) {
    int released = 0;
    for (size_t i = 0; i < g_fighters.size();) {
        Fighter& f = g_fighters[i];
        if (!f.truceCop) { ++i; continue; }
        if (!f.despawned) {
            releaseTruceCop(f, why, false);
            ++released;
        }
        if (erase) {
            g_fighters.erase(g_fighters.begin() + std::ptrdiff_t(i));
            continue;
        }
        ++i;
    }
    return released;
}

// 0.5.13 truce area radius: the wider of the live warzone radius (g_radius can change mid-war) and the
// "Truce area" setting snapshotted for this war (0 = Warzone only). Never smaller than the warzone.
float truceAreaRadius() {
    const float setting = float(g_warTruceArea);
    return setting > float(g_radius) ? setting : float(g_radius);
}

int trucePoliceAlive() {
    int n = 0;
    for (const Fighter& f : g_fighters)
        if (f.truceCop && f.alive && !f.despawned) ++n;
    return n;
}
// 0.5.13 M2: ped slots kept free for the Police truce so ped_adopt does not hit KEROSENE_LIMIT at the 48-ped
// world cap. Rule (same in every room check and in slotUsageText): when this war has the Police truce armed,
// want max(0, Max Police Needed - truce police alive) slots. Not armed (or no shortfall) -> 0.
int truceReserveWant() {
    if (!g_warActive || !g_warPoliceTruce) return 0;
    return std::max(0, g_warTruceNeed - trucePoliceAlive());
}
// 0.5.13 (B): the same idea for Wanted backup. While this war has Wanted backup armed, a partner can assist in
// the current role (Watching / Join faction A with faction A a partner), and fewer than kWantedReserveCops wanted
// cops are live, want max(0, kWantedReserveCops - wanted cops alive) slots held back from new spawns so the
// adoption pass does not hit the world cap after a wave filled it (seen live: 49/48 owned, backup adopted one
// cop). Adopted wanted cops are owned peds, so each adoption lowers the want by one; Target role, no partner,
// backup off -> 0.
int wantedReserveWant() {
    if (!g_warActive || !g_warWantedBackup) return 0;
    bool partner = false;
    for (int i = 0; i < g_planCount && i < kMaxFactions; ++i)
        if (wantedAssistFaction(i)) { partner = true; break; }
    if (!partner) return 0;
    return std::max(0, kWantedReserveCops - wantedCopsAlive());
}
// 0.5.13 (B): the two reserves share ONE budget, both capped together at half the war cap (so a tiny Max total
// peds still leaves room to spawn and nothing deadlocks): truce takes what it wants up to cap/2, wanted cops get
// what is left of cap/2. truceSlots = slots this war sets aside for truce police; wantedSlots = the wanted-cop
// part on top. The value returned by truceReserveSlots(cap) is the total the shared spawn room formula subtracts.
// Wanted-cop adoption (wantedPass) holds back only the truce part, never its own reserve. Truce adoption
// (adoptTrucePolice) has no reserve check of its own (the reserve exists to keep Kerosene below its cap for it).
// When the truce need is more than half the cap the truce cannot be armed (startWar turns it off and logs once).
void reserveSplit(int cap, int& truceSlots, int& wantedSlots) {
    truceSlots = 0;
    wantedSlots = 0;
    if (!g_warActive || cap <= 1) return;
    const int budget = cap / 2;
    truceSlots = std::min(truceReserveWant(), budget);
    wantedSlots = std::min(wantedReserveWant(), budget - truceSlots);
}
int truceReserveSlots(int cap) {
    int truceSlots = 0, wantedSlots = 0;
    reserveSplit(cap, truceSlots, wantedSlots);
    return truceSlots + wantedSlots;
}
int truceHoldoutsAlive() {
    int n = 0;
    for (const Fighter& f : g_fighters)
        if (f.holdout && f.alive && !f.despawned) ++n;
    return n;
}

// Any ped the war already owns or holds: fighters (including dead entries not yet cleared, recruits and truce
// police), pending spawns, and car/air/transport crews still seated. Such peds are not "ambient" police.
bool isWarOwnedHandle(const KeroHandle& h) {
    for (const Fighter& f : g_fighters)
        if (!f.despawned && sameHandle(f.h, h)) return true;
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        for (const Fighter& f : g_pending)
            if (sameHandle(f.h, h)) return true;
    }
    for (const CarRun& c : g_cars)
        for (int i = 0; i < c.crewCount && i < kCarCrewCap; ++i)
            if (handleValid(c.crew[i]) && sameHandle(c.crew[i], h)) return true;
    for (const AircraftRun& a : g_aircraft)
        for (int i = 0; i < a.crewCount && i < kAirCrewCap; ++i)
            if (handleValid(a.crew[i]) && sameHandle(a.crew[i], h)) return true;
    for (const TransportRun& t : g_transports)
        for (int i = 0; i < t.crewCount && i < kTrCrewCap; ++i)
            if (handleValid(t.crew[i]) && sameHandle(t.crew[i], h)) return true;
    return false;
}

// Drop every pursuit cooldown, stalled episode and squad target so a truce start or end is not blocked by a
// chase from the previous state.
void resetPursuitState() {
    for (int i = 0; i < kSideCount; ++i) g_pursuit[i] = FactionPursuit{};
    for (int i = 0; i < kMaxFactions; ++i) g_holdoutPursuit[i] = FactionPursuit{};
    for (int i = 0; i < kPursuitMemo; ++i) {
        g_pursueMemo[i] = PursuitMemo{};
        g_pursueEpisode[i] = PursuitEpisode{};
    }
    for (Fighter& f : g_fighters) f.pursuing = false;
    g_pursuingCount = 0;
    g_engagedCount = 0;
}

// 0.5.6: forget the per-seat holdout roll of every car, aircraft and transport still under way, so a crew that
// converts after the truce ended (or in a later truce started with other rolls) cannot inherit a stale flag.
void clearCrewHoldoutFlags() {
    for (CarRun& c : g_cars)
        for (int i = 0; i < kCarCrewCap; ++i) c.crewHoldout[i] = false;
    for (AircraftRun& a : g_aircraft)
        for (int i = 0; i < kAirCrewCap; ++i) a.crewHoldout[i] = false;
    for (TransportRun& t : g_transports)
        for (int i = 0; i < kTrCrewCap; ++i) t.crewHoldout[i] = false;
}

// Adopt ambient law peds as truce police (Fighter entries on kPoliceFaction, truceCop set). Stops when the list
// runs out or ped_adopt answers KEROSENE_LIMIT (the world-ped cap). Returns how many were adopted.
// 0.5.13 M2: live truce police limit = max(need, 8), never above half the ped cap and never below the need (so a
// truce can still start; startWar disarms Police truce when the need is above half the cap). Cops found beyond the
// limit stay ambient: they still count in the diagnostic and may be adopted later when slots free up.
int truceCopLimit() {
    const int cap = g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, worldPedLimit());
    int lim = std::max(g_warTruceNeed, 8);
    const int half = cap / 2;
    if (lim > half) lim = half;
    if (lim < g_warTruceNeed) lim = g_warTruceNeed;
    return lim;
}

// 0.5.13-dev perf spread: find a Fighter by handle (handles stay stable across g_fighters erases/appends, indices
// do not). Returns nullptr when the entry was erased or marked despawned.
Fighter* findFighterByHandle(const KeroHandle& h) {
    for (Fighter& f : g_fighters)
        if (!f.despawned && sameHandle(f.h, h)) return &f;
    return nullptr;
}

// 0.5.13-dev perf spread: truce adoption runs a few ped_info / ped_adopt calls per tick inside the shared budget.
// Same predicates, order (nearest first) and limits as the old single-tick adoptTrucePolice; adopted fighters are
// pushed to g_fighters at once (so reserve/owned counts and poll find them immediately) and configured through
// configureFighter as before (adoption is rare and small: <= 8 per truce).
// Returns the number adopted so far in j.adopted; sets j.phase = TR_FINISH when done.
void truceAdoptStep(TruceJob& j, int& budget) {
    while (budget > 0 && g_pedInfoBudgetLeft > 0) {
        if (j.adoptCursor >= j.ambientCount) {
            j.phase = TR_FINISH;
            return;
        }
        // truceCopLimit() - trucePoliceAlive() already counts the cops adopted earlier in this job (they are in
        // g_fighters at once), so stop only when no room is left.
        const int room = truceCopLimit() - trucePoliceAlive();
        if (room <= 0) {
            j.phase = TR_FINISH;
            return;
        }
        const KeroHandle h = j.ambient[j.adoptCursor];
        if (!handleValid(h) || isWarOwnedHandle(h)) {
            ++j.adoptCursor;
            continue;
        }
        if (!pedInfoBudgetTake()) return;
        --budget;
        ++j.adoptCursor;
        KeroPedInfoV1 info{};
        info.size = sizeof info;
        if (hostPedInfo(h, &info) != KEROSENE_OK || info.alive != 1) continue;
        if (info.flags & (KEROSENE_PEDFLAG_PLAYER | KEROSENE_PEDFLAG_BODYGUARD)) continue;
        // A follow-mode zone may have moved since the scan centre was taken: adopt only a cop still inside the
        // truce area around the CURRENT zone centre.
        if (dist3(info.pos, g_zoneCentre) > j.area) continue;
        // 0.5.9: law peds riding in a vehicle are adopted too; ped_adopt may refuse (counted as failed below).
        const int32_t rc = g_api->ped_adopt(g_api->context, h, KEROSENE_ADOPT_MISSION);
        if (rc == KEROSENE_LIMIT) {
            if (truceWarnDue(g_truceCapWarnAt)) {
                logf(KEROSENE_LOG_INFO, "truce: world-ped cap reached (%d owned); %d police adopted this pass",
                     ownedPedCount(), j.adopted);
            }
            j.phase = TR_FINISH;
            return;
        }
        if (rc != KEROSENE_OK) {
            ++j.adoptFailed;
            if (truceWarnDue(g_truceAdoptWarnAt))
                logf(KEROSENE_LOG_WARNING, "truce: ped_adopt failed rc %d for an ambient police ped", int(rc));
            continue;
        }
        Fighter f{};
        f.h = h;
        f.faction = kPoliceFaction;
        f.type = FT_LAW;
        f.alive = true;
        f.configured = false;
        f.accuracy = randomAccuracy(f.type);
        f.hp = float(info.health);
        f.pos = info.pos;
        f.inVehicle = info.in_vehicle != 0;  // 0.5.9: may be a cop still riding in a patrol car
        f.adopted = true;
        f.truceCop = true;
        f.recruit = false;
        f.homeSide = info.home_side;
        f.model = info.model;
        f.lastActivity = g_elapsed;
        // Side -> g_sides[kPoliceFaction], war combat style, war accuracy, blip. Truce police keep their own
        // weapons: no loadout, no finite-ammo cap, no ammo tracking, no recruit number.
        configureFighter(f);
        g_fighters.push_back(f);
        ++j.adopted;
    }
}

// Start the truce once the stepped adoption finished with enough police: split every partner into main body and
// holdout group, flip the relation matrix and drop stale pursuit state so the police (and holdouts) become the
// targets at once. Same body as the old startTruce after its adoptTrucePolice call.
void truceBeginAfterAdopt(int ambientCount, int adopted) {
    if (g_truceActive) return;
    if (adopted < g_warTruceNeed) {
        // Fewer adoptable police than needed (the rest are refused by ped_adopt or the world-ped cap is full):
        // hand back whatever was adopted and stay out of the truce.
        if (adopted > 0) releaseAllTrucePolice("not enough adoptable police to start the truce", true);
        if (truceWarnDue(g_truceStartWarnAt))
            logf(KEROSENE_LOG_WARNING,
                 "truce: %d ambient police in the area (need %d) but only %d could be adopted; truce not started",
                 ambientCount, g_warTruceNeed, adopted);
        return;
    }
    g_truceActive = true;
    g_truceStartAt = g_elapsed;
    g_truceLastDeathAt = g_elapsed;  // 0.5.13 C: 60 s no-death diagnostic counts from truce start
    g_truceNoDeathWarnAt = -1e9;
    g_truceNoPoliceSec = 0.0;
    g_truceLastRuleAt = g_elapsed;
    ++g_truceStarts;
    int holdouts = 0, gangs = 0;
    for (int i = 0; i < g_planCount; ++i)
        if (isPartnerFaction(i)) ++gangs;
    for (Fighter& f : g_fighters) {
        // 0.5.8: wanted cops keep their police side and loadout through a truce too (holdout never applies).
        // 0.5.10: law plan fighters are not partners, so they never roll holdouts either.
        if (!f.alive || f.despawned || f.animal || f.truceCop || f.wantedCop || f.allyAssist) continue;  // review 5
        f.holdout = isPartnerFaction(f.faction) && truceRollHoldout();
        if (f.holdout) {
            ++holdouts;
            if (f.aaRole) {  // 0.5.6: an anti-air gunner that turns holdout leaves its crew slot at once
                f.aaRole = false;
                dropAaGunner(f.h);
            }
        }
        const uint32_t side = fighterSideFor(f.faction, f.holdout);
        if (side && handleValid(f.h)) g_api->ped_set_side(g_api->context, f.h, side);
        f.lastActivity = g_elapsed;  // fresh idle clock for the new target set
        f.truceGoTo = false;
        // 0.5.13: one own-position order per truce at most
    }
    applyRelations();
    applyPlayerRelations();  // 0.5.13 review f: player relations stay current across truce changes
    resetPursuitState();
    g_retargetTimer = 3.0;  // fresh fight orders on the next tick
    g_pursueTimer = 1.0;
    // and a pursuit pass right away
    logf(KEROSENE_LOG_INFO,
         "truce: %d ambient police in the area (need %d, truce area %.0f m, warzone %.0f m): %d gangs pause, %d holdouts keep fighting",
         ambientCount, g_warTruceNeed, double(truceAreaRadius()), double(g_radius), gangs, holdouts);
}

// End the truce: normal relations, holdout flags cleared and fighters back on their faction sides, surviving
// truce police released, stale pursuit state dropped, cooldown started.
void endTruce(const char* why) {
    if (!g_truceActive) return;
    manhuntClearAll(false);  // 0.5.13 manhunt: truce over clears every hunt order
    const double held = g_elapsed - g_truceStartAt;
    const int holdouts = truceHoldoutsAlive();
    g_truceSeconds += held;
    g_truceActive = false;
    g_truceCooldownUntil = g_elapsed + kTruceCooldown;
    g_truceWideReclaimUntil = g_elapsed + 15.0;  // 0.5.13 M3: keep the wider reclaim line so fighters can walk back
    g_truceNoPoliceSec = 0.0;
    clearCrewHoldoutFlags();
    const int released = releaseAllTrucePolice(why, true);  // ped_release, never despawn
    for (Fighter& f : g_fighters) {
        f.truceGoTo = false;  // next truce gets its own single order
        if (!f.holdout) continue;
        f.holdout = false;
        if (f.alive && !f.despawned && handleValid(f.h)) {
            const uint32_t side = fighterSideFor(f.faction, false);
            if (side) g_api->ped_set_side(g_api->context, f.h, side);
        }
        f.lastActivity = g_elapsed;
    }
    applyRelations();
    applyPlayerRelations();  // 0.5.13 review f: player relations stay current across truce changes
    resetPursuitState();
    g_retargetTimer = 3.0;
    g_pursueTimer = 1.0;
    logf(KEROSENE_LOG_INFO,
         "truce over after %.0f s: %s; %d truce police released, %d killed this war, %d holdouts back to "
         "their gangs, cooldown %.0f s",
         held, why, released, g_trucePoliceKilled, holdouts, kTruceCooldown);
}

// War stop / shutdown: finish an active truce without UI choreography. Truce police are released (entries kept
// and marked despawned so the cleanup paths skip them), holdout flags are dropped and the normal relation matrix
// is restored for the next war.
void stopTruce(const char* why) {
    if (g_truceActive) g_truceSeconds += g_elapsed - g_truceStartAt;
    g_truceActive = false;
    g_truceNoPoliceSec = 0.0;
    g_truceWideReclaimUntil = 0.0;  // 0.5.13 M3: war over, no grace line
    clearCrewHoldoutFlags();
    releaseAllTrucePolice(why, false);
    for (Fighter& f : g_fighters) {
        f.holdout = false;
        f.truceGoTo = false;
    }
    resetPursuitState();
    applyRelations();  // g_truceActive is false: normal matrix
    if (g_warActive) applyPlayerRelations();  // 0.5.13: not after resetPlayerRelations during stopWar (g_warActive false)
}

// 1 Hz pass on the UI fiber, 0.5.13-dev perf spread: the pass is a stepped job (g_truceJob) that spends
// kTruceBudgetPerTick ped_info reads per tick from the shared budget:
//   TR_SCAN   peds_near_wide (or the shared near snapshot handles) once into a handle list, then ped_info one
//             handle per budget unit, re-validating each handle and filtering law ped in the truce area
//   TR_CHECK  owned truce cops missing from the snapshot: one budgeted ped_info each for the keep/release edge
//   TR_ADOPT  ambient law peds adopted nearest first (cap / room / ped_adopt rules unchanged)
//   TR_FINISH complete scan only: hunt ambient list, ambient counters, diagnostics, then the start decision
//             (start when enough adoptable police and cooldown elapsed) or, for an active truce, the end rule
//             (kTruceEndHysteresis without live truce police). Partial scans never reach TR_FINISH, so they can
//             never start/end a truce or release police. The job is abandoned (no decisions) when the war stops,
//             the truce state it snapshotted changes, the area/centre/need changes or the player changes.
//
// Scan window: peds_near(zone, radius, near, kTruceScanCap) returns the nearest kTruceScanCap peds of ANY kind
// (Kerosene does not clamp the cap; the game's own nearby-ped list is read once and the API keeps at most cap
// entries sorted by distance to the player), so the law filter runs after that cut. 0.5.9: law peds on foot AND
// riding in vehicles are counted and adopted (the law predicate is isLawPed: category LAW, COP group, or a
// SWAT & Tactical / Military & Coast Guard / Security & Guards model). g_truceAmbient holds the unadopted
// ambient law count of the last completed scan (war-owned/adopted peds are filtered out by isWarOwnedHandle), on
// top of which the 10 s diagnostic below reports why a truce did or did not start.
//
// End rule: the truce ends after kTruceEndHysteresis seconds with no living truce police. Ambient peds are
// adopted first in the same pass, so ambient police that can be adopted become live truce police and hold the
// truce open; ambient peds that ped_adopt refuses (another addon's ped, the player's group) or that do not fit
// the active world-ped cap (KEROSENE_LIMIT) do not block the end, since releasing the truce cannot free a slot for
// them either.
constexpr int kTruceZoneMisses = 3;

void startTruceScan() {
    TruceJob& j = g_truceJob;
    j = TruceJob();
    j.epoch = g_warEpoch;
    j.activeAtStart = g_truceActive;
    j.havePlayer = g_havePlayer;
    j.player = g_player;
    j.centre = g_zoneCentre;
    j.area = truceAreaRadius();
    j.need = g_warTruceNeed;
    // 0.5.13 C: diagnostic only (no behaviour change): note a truce that has had no deaths for 60 s.
    if (g_truceActive && g_elapsed - std::max(g_truceStartAt, g_truceLastDeathAt) >= 60.0 &&
        g_elapsed - g_truceNoDeathWarnAt >= 60.0) {
        g_truceNoDeathWarnAt = g_elapsed;
        logf(KEROSENE_LOG_INFO, "truce: no deaths for %.0f s while active (truce police %d alive, need %d)",
             double(g_elapsed - std::max(g_truceStartAt, g_truceLastDeathAt)), trucePoliceAlive(), g_warTruceNeed);
    }
    if (KEROSENE_API_HAS(g_api, peds_near_wide)) {
        KeroHandle list[kTruceScanCap] = {};
        const int n = clampInt(
            int(g_api->peds_near_wide(g_api->context, j.centre, j.area, list, uint32_t(kTruceScanCap))), 0,
            kTruceScanCap);
        for (int i = 0; i < n; ++i) j.scanList[j.scanCount++] = list[i];
    } else {
        if (!g_truceNoWideLogged) {
            g_truceNoWideLogged = true;
            logLine(KEROSENE_LOG_INFO,
                    "truce: this Kerosene has no peds_near_wide; the truce area is limited to the player's own nearby list (keep Truce area small)");
        }
        // Fallback: one handle-only peds_near list (no ped_info burst); the scan step reads and filters each
        // handle from the shared budget. peds_near already limits to the radius, so no snapshot wider filter.
        j.scanCount = nearHandles(j.centre, j.area, kTruceScanCap, j.scanList, kTruceScanCap);
    }
    j.phase = TR_SCAN;
}

void truceJobStep() {
    TruceJob& j = g_truceJob;
    if (j.phase == TR_IDLE) return;
    // Follow mode moves g_zoneCentre every 0.5 s: the scan keeps its own centre and continues through ordinary
    // movement; only a jump beyond scanDriftLimit (80 m or 3/4 of the scan radius) abandons it.
    const bool valid = g_warActive && g_warPoliceTruce && g_api && hasAdopt() && j.epoch == unsigned(g_warEpoch) &&
                       j.activeAtStart == g_truceActive && j.havePlayer == g_havePlayer &&
                       (!j.havePlayer || sameHandle(j.player, g_player)) && j.need == g_warTruceNeed &&
                       j.area == truceAreaRadius() && dist3(j.centre, g_zoneCentre) <= scanDriftLimit(j.area);
    if (!valid) {
        // War stopped, truce ended/started underneath the scan, setting or player changed: abandon cleanly
        // (a part-way truce start hands its adopted cops back).
        truceJobDrop(j);
        return;
    }
    int budget = kTruceBudgetPerTick;
    while (budget > 0 && g_pedInfoBudgetLeft > 0 && j.phase != TR_IDLE) {
        if (j.phase == TR_SCAN) {
            if (j.scanCursor >= j.scanCount) {
                // 0.5.13 M2: nearest to the zone first, so the truce police limit keeps the cops closest to the fight.
                for (int a = 1; a < j.ambientCount; ++a) {
                    const KeroHandle h = j.ambient[a];
                    const float d = j.ambientDist[a];
                    const KeroVec3 p = j.ambientPos[a];
                    int b = a - 1;
                    while (b >= 0 && j.ambientDist[b] > d) {
                        j.ambient[b + 1] = j.ambient[b];
                        j.ambientDist[b + 1] = j.ambientDist[b];
                        j.ambientPos[b + 1] = j.ambientPos[b];
                        --b;
                    }
                    j.ambient[b + 1] = h;
                    j.ambientDist[b + 1] = d;
                    j.ambientPos[b + 1] = p;
                }
                // 0.5.13 truce area keep/release hysteresis: snapshot the owned truce cops for TR_CHECK. Handles,
                // not indices: the Fighter is looked up again for every check (entries may be erased meanwhile).
                j.copCount = 0;
                j.copCursor = 0;
                for (const Fighter& f : g_fighters) {
                    if (!f.truceCop || f.despawned || !f.alive) continue;
                    if (j.copCount < kTruceScanCap) j.copList[j.copCount++] = f.h;
                }
                j.phase = TR_CHECK;
                continue;
            }
            const KeroHandle h = j.scanList[j.scanCursor++];
            if (!handleValid(h) || isWarOwnedHandle(h)) continue;
            if (!pedInfoBudgetTake()) {
                --j.scanCursor;  // retry this handle next tick
                break;
            }
            --budget;
            KeroPedInfoV1 info{};
            info.size = sizeof info;
            if (hostPedInfo(h, &info) != KEROSENE_OK) continue;
            if (info.alive != 1) continue;
            if (info.flags & (KEROSENE_PEDFLAG_PLAYER | KEROSENE_PEDFLAG_BODYGUARD)) continue;
            if (!isLawPed(info)) continue;
            const float d = dist3(info.pos, j.centre);
            if (d > j.area) continue;  // peds_near_wide already filters by position; the snapshot path needs the cut
            // 0.5.9: law peds riding in vehicles count and are adopted too (truceAdoptStep handles refusal).
            if (info.in_vehicle) ++j.inVeh;
            else ++j.onFoot;
            if (j.ambientCount < kTruceScanCap) {
                j.ambient[j.ambientCount] = h;
                j.ambientDist[j.ambientCount] = d;
                j.ambientPos[j.ambientCount] = info.pos;
                ++j.ambientCount;
            }
            continue;
        }
        if (j.phase == TR_CHECK) {
            if (j.copCursor >= j.copCount) {
                if (j.activeAtStart) {
                    if (j.ambientCount > 0) {
                        j.phase = TR_ADOPT;
                        j.adoptCursor = 0;
                        j.adopted = 0;
                        j.adoptFailed = 0;
                        j.starting = false;
                        continue;
                    }
                    j.phase = TR_FINISH;
                    continue;
                }
                if (j.ambientCount >= j.need && g_elapsed >= g_truceCooldownUntil) {
                    j.phase = TR_ADOPT;
                    j.adoptCursor = 0;
                    j.adopted = 0;
                    j.adoptFailed = 0;
                    j.starting = true;
                    continue;
                }
                j.phase = TR_FINISH;
                continue;
            }
            const KeroHandle h = j.copList[j.copCursor];
            Fighter* fp = findFighterByHandle(h);
            if (!fp || !fp->truceCop || !fp->alive) {
                ++j.copCursor;
                continue;
            }
            bool seen = false;
            for (int i = 0; i < j.scanCount; ++i)
                if (sameHandle(j.scanList[i], h)) {
                    seen = true;
                    break;
                }
            if (seen) {
                fp->zoneMiss = 0;
                ++j.copCursor;
                continue;
            }
            if (!handleValid(h)) {
                ++j.copCursor;
                if (++fp->zoneMiss >= kTruceZoneMisses) releaseTruceCop(*fp, "left the truce area (handle gone)", false);
                continue;
            }
            if (budget <= 0) break;
            if (!pedInfoBudgetTake()) break;
            --budget;
            ++j.copCursor;
            // A valid handle whose ped_info fails (or reports it dead/dying) counts as a miss so it cannot hold
            // the truce open forever; pollStep releases dead handles through releaseTruceCop("died"/"lost") as usual.
            KeroPedInfoV1 fi{};
            fi.size = sizeof fi;
            const int32_t irc = hostPedInfo(h, &fi);
            if (irc == KEROSENE_OK && fi.alive == 1) {
                // Re-check the release edge against the current zone centre (Follow mode may have moved it).
                const float d = dist3(fi.pos, g_zoneCentre);
                if (d <= j.area + kTruceAreaReleaseMargin) {
                    fp->zoneMiss = 0;
                    continue;
                }
                if (++fp->zoneMiss >= kTruceZoneMisses) {
                    char why[128];
                    snprintf(why, sizeof why, "left the truce area (%.0f m from the zone, edge %.0f m)", double(d),
                             double(j.area + kTruceAreaReleaseMargin));
                    releaseTruceCop(*fp, why, false);
                }
                continue;
            }
            if (++fp->zoneMiss >= kTruceZoneMisses) releaseTruceCop(*fp, "left the truce area (position unknown)", false);
            continue;
        }
        if (j.phase == TR_ADOPT) {
            truceAdoptStep(j, budget);
            continue;
        }
        // TR_FINISH: complete scan reached. Ambient counters, hunt list, diagnostics, then the decisions.
        // 0.5.13 manhunt: keep the scan's unadopted ambient law handles (no extra scan) as hunt targets.
        g_huntAmbientCount = 0;
        for (int i = 0; i < j.ambientCount && g_huntAmbientCount < kHuntAmbientMax; ++i) {
            g_huntAmbientPos[g_huntAmbientCount] = j.ambientPos[i];
            g_huntAmbient[g_huntAmbientCount++] = j.ambient[i];
        }
        g_truceAmbient = j.ambientCount;
        g_truceAmbientFoot = j.onFoot;
        g_truceAmbientInVeh = j.inVeh;
        if (j.ambientCount > g_truceAmbientPeak) g_truceAmbientPeak = j.ambientCount;
        if (j.adopted > 0)
            logf(KEROSENE_LOG_INFO, "truce: adopted %d ambient police as truce police%s (%d alive)", j.adopted,
                 j.adoptFailed ? " (some ped_adopt calls failed)" : "", trucePoliceAlive());
        // 0.5.9 diagnostics: at most one line per 10 s (1 Hz pass), in both states, so a log shows the unadopted
        // ambient law peds in the area against the live (adopted) truce police and the number needed to start.
        if (truceWarnDue(g_truceScanWarnAt)) {
            logf(KEROSENE_LOG_INFO,
                 "truce: ambient law %d (%d on foot, %d in vehicles) unadopted, %d truce police live, need %d, zone %.0f m, truce area %.0f m",
                 g_truceAmbient, g_truceAmbientFoot, g_truceAmbientInVeh, trucePoliceAlive(), g_warTruceNeed,
                 double(g_radius), double(j.area));
        }
        if (j.starting) {
            if (j.adopted >= j.need) {
                truceBeginAfterAdopt(j.ambientCount, j.adopted);
            } else {
                // Fewer adoptable police than needed (the rest are refused by ped_adopt or the world-ped cap is
                // full): hand back whatever was adopted and stay out of the truce.
                if (j.adopted > 0) releaseAllTrucePolice("not enough adoptable police to start the truce", true);
                if (truceWarnDue(g_truceStartWarnAt))
                    logf(KEROSENE_LOG_WARNING,
                         "truce: %d ambient police in the area (need %d) but only %d could be adopted; truce not started",
                         j.ambientCount, j.need, j.adopted);
            }
        } else if (j.activeAtStart) {
            // Active truce: newcomers were adopted as extra truce police while the ped cap allows. Only living
            // truce police keep the truce going (see the end rule above); the rule only runs on a complete scan.
            // 0.5.13-dev perf spread: add at most one nominal scan period per completed scan, so a first scan
            // after abandoned scans can never cover the whole 3 s hysteresis in one step.
            const double since = std::min(g_elapsed - g_truceLastRuleAt, 1.0);
            const int live = trucePoliceAlive();
            if (live == 0) {
                g_truceNoPoliceSec += since;
                if (g_truceNoPoliceSec >= kTruceEndHysteresis) endTruce("no truce police left in the area");
            } else {
                g_truceNoPoliceSec = 0.0;
            }
        }
        g_truceLastRuleAt = g_elapsed;
        j.phase = TR_IDLE;
        return;
    }
}

// ---- wanted backup + vehicle busters (0.5.8) -----------------------------------------------------
// In a gang-vs-gang war, while the player is wanted, ambient law peds that come near the player (on foot or in a
// pursuing car) are adopted as "wanted cops": Fighter entries on kPoliceFaction with wantedCop set, handed back
// with ped_release and NEVER despawned (like truce police, but with their own counters and lifecycle). Partner
// factions (wantedAssistFaction) go for wanted cops regardless of pursue/engage range while the backup is active;
// vehicle busters prefer wanted cops still riding in a vehicle. Everything runs on the UI fiber in tickWar except
// the buster re-arm job (worker: ped_give_weapon / ped_arm_set / ped_ammo_set).
int wantedCopsAlive() {
    int n = 0;
    for (const Fighter& f : g_fighters)
        if (f.wantedCop && f.alive && !f.despawned) ++n;
    return n;
}

int wantedBustersAlive() {
    int n = 0;
    for (const Fighter& f : g_fighters)
        if (f.buster && f.alive && !f.despawned && wantedAssistFaction(f.faction)) ++n;
    return n;
}

// 0.5.13 review d: partners against wanted police. Watching -> every gang-type plan. Join faction A -> faction 0
// only, Target -> none, EXCEPT while the wanted alliance is active: then every partner (non-law) gang may assist
// against wanted cops in every role, still only with the existing Wanted backup setting on and the same limits
// (radius, kBackupMaxCops, ped cap, busters share). With Wanted backup off gangs only stay friendly to the player.
// Police and animals are never partners (kPoliceFaction/kAnimalFaction are not gang plans).
bool wantedAssistFaction(int faction) {
    if (!g_warWantedBackup || !isPartnerFaction(faction)) return false;
    if (wantedAllyFaction(faction)) return true;
    if (g_role == 2) return false;
    if (g_role == 1) return faction == 0;
    return true;
}

// Backup active = assist window open (wanted > 0 or within the 5 s end delay) and no Police truce running.
bool backupAssistActive() {
    return g_warActive && g_warWantedBackup && g_backupEpisode && !g_truceActive;
}

void releaseWantedCop(Fighter& f, const char* why, bool died) {
    if (!f.wantedCop || f.despawned) return;
    if (g_api && handleValid(f.h)) {
        if (hasAdopt()) {
            const int32_t rc = g_api->ped_release(g_api->context, f.h);
            if (rc != KEROSENE_OK && truceWarnDue(g_backupReleaseWarnAt)) {
                logf(KEROSENE_LOG_WARNING, "backup: ped_release failed rc %d; the wanted cop entry is dropped anyway",
                     int(rc));
            }
        } else if (f.homeSide) {
            g_api->ped_set_side(g_api->context, f.h, f.homeSide);
        }
    }
    removeBlip(f);
    f.despawned = true;  // never handed to cleanupNow/despawnBatch
    f.alive = false;
    if (died) ++g_backupCopsKilled; else ++g_backupCopsReleased;
    logf(KEROSENE_LOG_INFO, "backup: wanted cop %s (%s)", died ? "died" : "released", why);
}

// Release every wanted cop entry still in the fighter list (never despawns) and, with erase, drop the entries.
int releaseAllWantedCops(const char* why, bool erase) {
    int released = 0;
    for (size_t i = 0; i < g_fighters.size();) {
        Fighter& f = g_fighters[i];
        if (!f.wantedCop) { ++i; continue; }
        if (!f.despawned) {
            releaseWantedCop(f, why, false);
            ++released;
        }
        if (erase) {
            g_fighters.erase(g_fighters.begin() + std::ptrdiff_t(i));
            continue;
        }
        ++i;
    }
    return released;
}

// Buster roll (deterministic per faction): 25 % -> every 4th gang fighter, 50 % -> every 2nd. Called once at
// Fighter creation on the UI fiber, so the flag persists for that fighter's whole life. Cops and animals never roll.
bool rollingBusterFor(int faction) {
    if (!g_warWantedBackup || g_warBustersPct <= 0) return false;
    if (!isPartnerFaction(faction) || faction < 0 || faction >= kMaxFactions) return false;
    // 0.5.8 review L4: only partner-faction gang fighters roll as busters. 0.5.13: the role is no longer consulted
    // here (the arm and order loops check wantedAssistFaction, so a Target / Join A war can still use busters once
    // the wanted alliance makes partners eligible); Watching count is unchanged.
    ++g_backupBusterCounter[faction];
    const int every = g_warBustersPct >= 50 ? 2 : 4;
    return (g_backupBusterCounter[faction] % every) == 0;
}

// Target pick for a partner fighter: nearest live wanted cop; busters first look among cops still in a vehicle.
KeroHandle chooseWantedCopTarget(const Fighter& f) {
    if (!wantedAssistFaction(f.faction) || !backupAssistActive()) return KEROSENE_HANDLE_NONE;
    KeroHandle best = KEROSENE_HANDLE_NONE;
    float bestD = 1e9f;
    for (int pass = 0; pass < (f.buster ? 2 : 1); ++pass) {
        for (const Fighter& o : g_fighters) {
            if (!o.alive || o.despawned || !o.wantedCop) continue;
            if (pass == 0 && f.buster && !o.inVehicle) continue;  // buster pass 0: cops in vehicles only
            if (pass == 1 && o.inVehicle) continue;
            // pass 1: cops on foot (pass 0 had none in cars)
            const float d = dist3(f.pos, o.pos);
            if (d < bestD) {
                bestD = d;
                best = o.h;
            }
        }
        if (handleValid(best)) return best;
    }
    return best;
}

// Order-pass variant: wanted cops inside the backup radius of the player only (a cop beyond it is not newly
// ordered). Busters still prefer cops in vehicles.
KeroHandle chooseWantedCopInRadius(const Fighter& f, const KeroVec3& playerAt, float radius) {
    KeroHandle best = KEROSENE_HANDLE_NONE;
    float bestD = 1e9f;
    for (int pass = 0; pass < (f.buster ? 2 : 1); ++pass) {
        for (const Fighter& o : g_fighters) {
            if (!o.alive || o.despawned || !o.wantedCop) continue;
            if (dist3(o.pos, playerAt) > radius) continue;
            if (pass == 0 && f.buster && !o.inVehicle) continue;
            if (pass == 1 && o.inVehicle) continue;
            const float d = dist3(f.pos, o.pos);
            if (d < bestD) {
                bestD = d;
                best = o.h;
            }
        }
        if (handleValid(best)) return best;
    }
    return best;
}

// Adopt ambient law peds around the player as wanted cops (on foot AND in vehicles: a pursuing cop car is the
// point). Stops at `want`, the ped cap (KEROSENE_LIMIT) or the end of the scan.
// 0.5.13-dev perf spread: wanted police adoption is a stepped scan (g_wantedJob) that spends at most
// kWantedBudgetPerTick ped_info reads per tick from the shared budget. The handle list comes from the tick's
// shared nearby snapshot around the player (g_warBackupRadius, kBackupScanCap) once at start; every handle is
// re-validated and re-read when its turn comes (fresh ped_info, so the old cached-info filter of the snapshot is
// returned by same radius/law checks on fresh info, against the current player position).
// The scan only starts from wantedPass after g_backupEpisode is true, sees the flag and the current
// player position on every step, keeps its own centre through ordinary movement (abandoned only on a jump
// beyond scanDriftLimit), and finishes with the ped room / wanted-cop limit re-checked before each adoption.
void wantedJobFinish() {
    WantedJob& j = g_wantedJob;
    if (j.adopted > 0)
        logf(KEROSENE_LOG_INFO, "backup: adopted %d law peds as wanted cops (%d in vehicles%s), %d alive", j.adopted,
             j.inCars, j.failed ? ", some ped_adopt calls failed" : "", wantedCopsAlive());
    j = WantedJob();
}

void startWantedJob(const KeroVec3& at, int want) {
    WantedJob& j = g_wantedJob;
    j = WantedJob();
    j.active = true;
    j.epoch = g_warEpoch;
    j.havePlayer = g_havePlayer;
    j.player = g_player;
    j.at = at;
    j.radius = float(g_warBackupRadius);
    j.want = want;
    // 0.5.13-dev perf spread: one handle-only peds_near query (no ped_info burst); each handle is re-validated
    // and read fresh when its budgeted turn comes in wantedJobStep().
    j.scanCount = nearHandles(at, j.radius, kBackupScanCap, j.list, kBackupScanCap);
}

void wantedJobStep() {
    WantedJob& j = g_wantedJob;
    if (!j.active) return;
    // 0.5.13-dev perf follow-up: the episode may close (wantedPass releases its cops) while this scan runs, so
    // g_backupEpisode is part of the validity check. The scan keeps its own centre; the current player position
    // (zone centre when player_pos fails, as at scan start) is re-read each tick and the job is abandoned only
    // on a jump beyond scanDriftLimit: ordinary Follow-mode movement continues.
    KeroVec3 nowAt{};
    if (g_api->player_pos(g_api->context, &nowAt) != KEROSENE_OK) nowAt = g_zoneCentre;
    const bool valid = g_warActive && g_warWantedBackup && g_backupEpisode && !g_truceActive && g_api &&
                       hasAdopt() && j.epoch == unsigned(g_warEpoch) && j.havePlayer == g_havePlayer &&
                       (!j.havePlayer || sameHandle(j.player, g_player)) &&
                       j.radius == float(g_warBackupRadius) && dist3(j.at, nowAt) <= scanDriftLimit(j.radius);
    if (!valid) {
        j = WantedJob();
        return;
    }
    int budget = kWantedBudgetPerTick;
    while (budget > 0 && g_pedInfoBudgetLeft > 0 && j.active) {
        if (j.adopted >= j.want || j.cursor >= j.scanCount) {
            wantedJobFinish();
            return;
        }
        // Slots can fill while the scan runs: re-check the wanted-cop limit and the ped room (same formula as
        // wantedPass: shared spawn room plus the wanted share of the reserve) before each adoption.
        const int liveNow = wantedCopsAlive();
        if (liveNow >= kBackupMaxCops) {
            wantedJobFinish();
            return;
        }
        const int cap = g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, worldPedLimit());
        int reserveTruce = 0, reserveWanted = 0;
        reserveSplit(cap, reserveTruce, reserveWanted);
        if (spawnRoom(cap) + reserveWanted <= 0) {
            if (truceWarnDue(g_backupCapWarnAt))
                logf(KEROSENE_LOG_INFO,
                     "backup: no ped room for wanted cops (%d/%d owned, %d held for truce police), %d alive",
                     ownedPedCount(), cap, reserveTruce, liveNow);
            wantedJobFinish();
            return;
        }
        const KeroHandle h = j.list[j.cursor];
        if (!handleValid(h) || isWarOwnedHandle(h)) {
            ++j.cursor;
            continue;
        }
        if (!pedInfoBudgetTake()) return;
        --budget;
        ++j.cursor;
        KeroPedInfoV1 info{};
        info.size = sizeof info;
        if (hostPedInfo(h, &info) != KEROSENE_OK) continue;
        // Candidate is checked against the CURRENT player position (nowAt), not the scan-start position.
        if (dist3(info.pos, nowAt) > j.radius) continue;
        if (info.alive != 1) continue;
        if (info.flags & (KEROSENE_PEDFLAG_PLAYER | KEROSENE_PEDFLAG_BODYGUARD)) continue;
        if (!isLawPed(info)) continue;  // 0.5.9: same broader law predicate as the Police Truce
        const int32_t rc = g_api->ped_adopt(g_api->context, h, KEROSENE_ADOPT_MISSION);
        if (rc == KEROSENE_LIMIT) {
            if (truceWarnDue(g_backupCapWarnAt)) {
                logf(KEROSENE_LOG_INFO, "backup: world-ped cap reached (%d owned); %d wanted cops adopted this pass",
                     ownedPedCount(), j.adopted);
            }
            wantedJobFinish();
            return;
        }
        if (rc != KEROSENE_OK) {
            ++j.failed;
            if (truceWarnDue(g_backupAdoptWarnAt))
                logf(KEROSENE_LOG_WARNING, "backup: ped_adopt failed rc %d for an ambient law ped%s", int(rc),
                     info.in_vehicle ? " in a vehicle" : "");
            continue;
        }
        Fighter f{};
        f.h = h;
        f.faction = kPoliceFaction;
        f.type = FT_LAW;
        f.alive = true;
        f.configured = false;
        f.accuracy = randomAccuracy(f.type);
        f.hp = float(info.health);
        f.pos = info.pos;
        f.inVehicle = info.in_vehicle != 0;
        f.adopted = true;
        f.truceCop = false;
        f.wantedCop = true;
        f.recruit = false;
        f.buster = false;
        f.homeSide = info.home_side;
        f.model = info.model;
        f.lastActivity = g_elapsed;
        // Side -> g_sides[kPoliceFaction], war combat style, war accuracy, blip. Wanted cops keep their own
        // weapons: no loadout, no finite-ammo cap, no ammo tracking, no recruit number.
        configureFighter(f);
        g_fighters.push_back(f);
        ++j.adopted;
        ++g_backupCopsAdopted;  // 0.5.8 review M1: per-cop counter for the war summary
        if (info.in_vehicle) ++j.inCars;
    }
}

// UI fiber: read the player's wanted state once per tick into g_wantedSnap. 0.5.13: wanted_state_get is called
// every war when the API has it (Wanted backup on or off), because the wanted alliance is core behaviour and reads
// the same wanted/heat star trigger: the wanted stars (hollow white included, wanted > 0), the law's wanted score
// (score > 0, which can be above 0 before the stars show: crime reported, suspect unknown) and the red heat stars
// (heat > 0: solid while the stars are up, hollow as the heat drains). heat == -1 with LOOKING means the records
// are still being looked for; with UNSUPPORTED heat is not available and wanted/score decide. Each
// wanted_state_get call stamps Kerosene's heat look-on-demand. Older Kerosene (no wanted_state_get, or the call
// fails): wanted_get() only, no score or heat. One call per tick, and wantedPass, the wanted alliance state and
// the telemetry read the same snapshot.
void refreshWantedState() {
    // 0.5.13 wanted alliance: wanted_state_get is called whenever a war runs (startWar and every tick) and the
    // API has it, whether or not Wanted backup is armed: the wanted alliance reads the wanted stars, the law
    // wanted score and the red heat stars from this snapshot. Older Kerosene (no wanted_state_get, or the call
    // fails): wanted_get() only, no score or heat. One call per tick; wantedPass and the telemetry read the same
    // snapshot.
    WantedSnapshot s;
    if (g_api && KEROSENE_API_HAS(g_api, wanted_state_get) && KEROSENE_API_HAS(g_api, wanted_get)) {
        KeroWantedStateV1 ws{};
        ws.size = sizeof ws;
        if (g_api->wanted_state_get(g_api->context, &ws) == KEROSENE_OK) {
            s.state = true;
            s.wanted = ws.wanted;
            s.score = ws.score;
            s.heat = ws.heat;
            s.looking = (ws.flags & KEROSENE_WANTED_HEAT_LOOKING) != 0;
            s.unsupported = (ws.flags & KEROSENE_WANTED_HEAT_UNSUPPORTED) != 0;
        }
    }
    if (!s.state && g_api && KEROSENE_API_HAS(g_api, wanted_get)) s.wanted = g_api->wanted_get(g_api->context);
    g_wantedSnap = s;
}

// Wanted-state predicates shared by the wanted backup window and the wanted alliance: any wanted/heat star state
// (wanted > 0 hollow white stars included, score > 0 police on the way, heat > 0 solid or hollow red stars) and
// the heat LOOKING state (records still being looked for, heat == -1).
bool wantedTriggerOn(const WantedSnapshot& ws) {
    const bool heatKnown = ws.state && !ws.unsupported && ws.heat >= 0;
    return ws.wanted > 0 || ws.score > 0 || (heatKnown && ws.heat > 0);
}
bool wantedLookingOn(const WantedSnapshot& ws) {
    return ws.state && !ws.unsupported && ws.looking && ws.heat < 0;
}

// Wanted/heat state as short log text: "wanted W, score S, heat H" ("heat looking" while the records are still
// being looked for, "heat unsupported" when the game build has no heat, or "wanted W (wanted_get only)").
const char* wantedStateText(char* buf, size_t n) {
    const WantedSnapshot& ws = g_wantedSnap;
    if (!ws.state)
        std::snprintf(buf, n, "wanted %d (wanted_get only, no score/heat)", ws.wanted);
    else if (ws.unsupported)
        std::snprintf(buf, n, "wanted %d, score %d, heat unsupported", ws.wanted, ws.score);
    else if (ws.heat < 0)
        std::snprintf(buf, n, "wanted %d, score %d, heat looking", ws.wanted, ws.score);
    else
        std::snprintf(buf, n, "wanted %d, score %d, heat %d", ws.wanted, ws.score, ws.heat);
    return buf;
}

// 0.5.13 wanted alliance state machine (UI fiber, every tick from the per-tick wanted snapshot, and at war
// start). Trigger: wanted > 0 (white/hollow/flashing stars), score > 0 (police on the way) or heat > 0 (solid or
// hollow red heat) in g_wantedSnap. While the alliance is active every partner (non-law) side and its holdout
// side is the player's COMPANION in every role; it ends kWantedAllyEndDelay after the trigger clears. A heat
// LOOKING read never starts it and holds an already active alliance for at most kBackupLookupMax. On a change the
// relations are re-applied at once and retargetAll replaces any order still on the player (hold order if no
// other target exists). warStarting sets the state from the snapshot without the transition side effects
// (startWar applies the relations right after).
void updateWantedAlliance(bool warStarting) {
    const WantedSnapshot& ws = g_wantedSnap;
    const bool trigger = wantedTriggerOn(ws);
    const bool looking = wantedLookingOn(ws);
    if (trigger) {
        g_wantedAllyAt = g_elapsed;
        g_wantedAllyLooking = false;
        g_wantedAllyLookAt = g_elapsed;  // 0.5.13 review e: look budget starts only on a real trigger
    } else if (looking && g_wantedAllyActive) {
        g_wantedAllyLooking = true;
        if (g_elapsed - g_wantedAllyLookAt <= kBackupLookupMax) g_wantedAllyAt = g_elapsed;
    } else {
        g_wantedAllyLooking = false;
    }
    const bool active = trigger || ((g_elapsed - g_wantedAllyAt) <= kWantedAllyEndDelay);
    if (warStarting) {
        g_wantedAllyActive = active;
        g_wantedAllyLooking = false;
        return;
    }
    if (active == g_wantedAllyActive) return;
    g_wantedAllyActive = active;
    char state[96];
    if (active) {
        ++g_allyOnCount;
        logf(KEROSENE_LOG_INFO,
             "alliance: gang factions become the player's companions (%s, role %s); Target / Join faction A "
             "overridden for gangs, old player orders replaced",
             wantedStateText(state, sizeof state), roleName());
    } else {
        ++g_allyOffCount;
        logf(KEROSENE_LOG_INFO, "alliance: off, wanted state cleared (%s, role %s); role relations restored",
             wantedStateText(state, sizeof state), roleName());
    }
    applyPlayerRelations();
    if (g_warActive) {
        retargetAll();  // alliance/relation flip: restart immediately (new player relations must win now)
        g_retargetTimer = 0.0;
    }
}

// 1 Hz on the UI fiber (after trucePass). The backup trigger is any wanted/heat star state read this tick:
// wanted > 0 (hollow white stars included), score > 0 (hollow white / police on the way) or heat > 0 (solid or
// hollow red heat stars). While the trigger holds, g_backupWantedAt is stamped; the window stays open until
// kBackupEndDelay seconds pass with the trigger false. While heat is still being looked up (heat == -1, LOOKING)
// and wanted/score are 0, an already open window stays open (never opened by a look alone) for at most
// kBackupLookupMax, then the normal end delay runs; if the look resolves to heat > 0 the trigger holds again.
// Adoption runs while the trigger holds (not during the look-only hold or the end-delay tail), outside a Police
// truce and below kBackupMaxCops / the ped cap; existing wanted cops stay during a truce (no orders either) and
// are always released when the window closes.
void wantedPass(double sinceLast) {
    if (!g_warActive || !g_warWantedBackup || !g_api || !hasAdopt()) return;
    // 0.5.13 L1: with no partner faction able to assist in the current role (Target always; Join faction A
    // when faction 0 is the law plan) there is nobody for wanted cops to fight, so no episode opens and no
    // wanted cops are adopted. An episode already open (role changed mid-war) is closed and its cops released.
    int assistFactions = 0;
    for (int i = 0; i < g_planCount; ++i)
        if (wantedAssistFaction(i)) ++assistFactions;
    if (assistFactions == 0) {
        if (!g_backupNoPartnerLogged) {
            g_backupNoPartnerLogged = true;
            logf(KEROSENE_LOG_INFO, "backup: no partner can assist in this role (%s); wanted cops not adopted",
                 roleName());
        }
        if (g_backupEpisode) {
            g_backupEpisode = false;
            const int released = releaseAllWantedCops("no partner can assist in this role", true);
            logf(KEROSENE_LOG_INFO,
                 "backup: over after %.0f s: no partner can assist in this role (%s), %d wanted cops released, buster orders %d",
                 g_backupSeconds, roleName(), released, g_backupBusterOrders);
        }
        g_backupLooking = false;
        return;
    }
    g_backupNoPartnerLogged = false;
    const WantedSnapshot& ws = g_wantedSnap;
    const bool trigger = wantedTriggerOn(ws);
    const bool looking = wantedLookingOn(ws);
    if (trigger) {
        g_backupWantedAt = g_elapsed;
        g_backupLooking = false;
        g_backupLookStartAt = g_elapsed;  // 0.5.13 review e: the look budget starts only on a real trigger
    } else if (looking && g_backupEpisode) {
        g_backupLooking = true;
        if (g_elapsed - g_backupLookStartAt <= kBackupLookupMax) g_backupWantedAt = g_elapsed;
    } else {
        g_backupLooking = false;
    }
    const bool grace = (g_elapsed - g_backupWantedAt) <= kBackupEndDelay;
    if (grace && !g_backupEpisode) {
        g_backupEpisode = true;
        ++g_backupStarts;
        int partners = 0, busters = 0;
        for (const Fighter& f : g_fighters) {
            if (!f.alive || f.despawned || f.wantedCop || f.truceCop) continue;
            if (f.allyAssist || f.huntMode != 0 || !wantedAssistFaction(f.faction)) continue;  // 0.5.13 manhunt
            ++partners;
            if (f.buster) ++busters;
        }
        char state[96];
        logf(KEROSENE_LOG_INFO,
             "backup: wanted state (%s): partner fighters (%s) engage wanted cops (radius %d m, %d partners, %d busters)",
             wantedStateText(state, sizeof state), roleName(), g_warBackupRadius, partners, busters);
    }
    if (!g_backupEpisode) return;
    g_backupSeconds += sinceLast;
    if (!grace) {
        g_backupEpisode = false;
        const int released = releaseAllWantedCops("wanted/heat state cleared", true);
        char state[96];
        logf(KEROSENE_LOG_INFO, "backup: over after %.0f s: wanted/heat state cleared (%s), %d wanted cops released, buster orders %d",
             g_backupSeconds, wantedStateText(state, sizeof state), released, g_backupBusterOrders);
        return;
    }
    // End-delay tail, look-only hold or Police truce: keep the cops, adopt and order nothing new.
    if (!trigger || g_truceActive) return;
    const int live = wantedCopsAlive();
    if (live >= kBackupMaxCops) return;
    const int cap = g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, worldPedLimit());
    // 0.5.13 (B): adoption is never blocked by its own reserve - only the truce part is held back here. The
    // shared formula also counts pending crews, in-flight wave/relocate peds and both reserves; add the wanted
    // part back so it cannot block wanted-cop adoption.
    int reserveTruce = 0, reserveWanted = 0;
    reserveSplit(cap, reserveTruce, reserveWanted);
    const int room = spawnRoom(cap) + reserveWanted;
    if (room <= 0) {
        if (truceWarnDue(g_backupCapWarnAt))
            logf(KEROSENE_LOG_INFO, "backup: no ped room for wanted cops (%d/%d owned, %d held for truce police), %d alive",
                 ownedPedCount(), cap, reserveTruce, live);
        return;
    }
    KeroVec3 at{};
    if (g_api->player_pos(g_api->context, &at) != KEROSENE_OK) at = g_zoneCentre;
    // 0.5.13-dev perf spread: one scan per 1 Hz pass; wantedJobStep() drains it over the next ticks from the
    // shared budget. A scan still running is left to finish (never restarted or duplicated).
    if (!g_wantedJob.active) startWantedJob(at, std::min(kBackupMaxCops - live, room));
}

// Worker: arm one batch of partner-faction busters. Frag grenades first (slot 0), then the Hauners H-AT launcher
// in hand (slot 1, capped under finite ammo like the AA launchers); if the launcher give fails or its hash is
// blacklisted the ped falls back to ped_arm_set Heavy (which carries the launcher and stickies).
void busterArmJob(void* user) {
    BusterArmCtx* ctx = static_cast<BusterArmCtx*>(user);
    if (!ctx) return;
    BusterArmResult res;
    res.epoch = ctx->epoch;
    res.jobId = ctx->jobId;
    for (const KeroHandle& h : ctx->peds) {
        if (!g_live || !g_api || !handleValid(h)) continue;
        // 0.5.8 review L1: never give weapons to - and never let the give attempts count toward the shared hash
        // blacklist for - a buster that died or vanished while the job was queued. ped_info is a read-only call
        // that is allowed on a worker fiber; a gone or dead ped is skipped before any weaponGiveAttempt.
        KeroPedInfoV1 info{};
        info.size = sizeof info;
        const int32_t prc = hostPedInfo(h, &info);
        if (prc != KEROSENE_OK || info.alive != 1) {
            ++res.dead;
            continue;
        }
        bool got = false;
        const bool finite = warAmmoOn();
        const int launcherAmmo = finite ? std::max(3, ammoBudget() / 12) : 20;
        // 0.5.13 launcher roles: never refill a launcher this ped already has tracked (re-armed buster): keep the
        // tracked rounds and report the hash back only.
        uint32_t trackedLauncher = 0;
        if (finite && hasAmmoGet()) {
            int32_t t = 0;
            if (g_api->ped_ammo_get(g_api->context, h, kBusterLauncherHash, &t) == KEROSENE_OK) trackedLauncher = kBusterLauncherHash;
        }
        if (trackedLauncher) {
            got = true;
        } else {
            if (hasGiveWeapon() && !weaponHashBlacklisted(kBusterLauncherHash)) {
                if (!weaponHashBlacklisted(kBusterFragHash))
                    weaponGiveAttempt(h, kBusterFragHash, kBusterFragAmmo, 0, "Buster", 1);
                got = weaponGiveAttempt(h, kBusterLauncherHash, launcherAmmo, 1, "Buster", 0);
            }
        }
        // 0.5.13 review H1: with finite ammo the launcher role is reported only when the launcher really got
        // tracked (explicit hash; if that set fails, retry on the weapon in hand - the launcher just equipped -
        // and require the launcher hash to read back). Otherwise the fallback below runs and tracks the fallback
        // gun in hand, so no buster is left untracked/infinite.
        bool trackedOk = got;
        if (got && finite && !trackedLauncher) {
            trackedOk = applyFiniteAmmo(h, launcherAmmo, kBusterLauncherHash) == KEROSENE_OK;
            if (!trackedOk) {
                int32_t t = 0;
                trackedOk = applyFiniteAmmo(h, launcherAmmo, 0u) == KEROSENE_OK && hasAmmoGet() &&
                            g_api->ped_ammo_get(g_api->context, h, kBusterLauncherHash, &t) == KEROSENE_OK;
            }
        }
        if (got && trackedOk) {
            // 0.5.13 review low: one tracked gun per ped - the launcher replaces the primary in Kerosene's tracker,
            // so the fighter's gunHash follows it (a holstered stale gun must not read the launcher's rounds).
            // 0.5.13 launcher roles: the launcher is tracked by its explicit hash (works whether or not it is in
            // hand); a launcher already tracked above is never set again (no free refill).
            res.gunHashSets.push_back({h, kBusterLauncherHash});
            res.launcherPeds.push_back(h);
            ++res.armed;
        } else {
            g_api->ped_arm_set(g_api->context, h, 2);  // Heavy loadout fallback
            // 0.5.13 review H1: with finite ammo track the fallback gun in hand too (full budget after a plain
            // give failure, the small launcher cap when only the launcher tracking failed): never untracked.
            if (finite) applyFiniteAmmo(h, got ? launcherAmmo : ammoBudget(), 0u);
            // 0.5.12: verify the fallback really armed the buster (short re-verify, T0 give loadout, then the
            // melee bat fallback - a buster that ends up bat-only is pinned Assault by applyAmmoResults).
            // 0.5.13 re-review low: the fallback replaces the tracker entry too, so its gun hash is reported
            // back (0 when nothing was tracked) instead of leaving the old launcher hash behind.
            uint32_t fh = 0;
            ensureWorkerWeapon(h, 0, KEROSENE_UNSUPPORTED, "buster fallback set", true, true, &fh);
            res.gunHashSets.push_back({h, fh});
            ++res.fallback;
        }
    }
    {
        std::lock_guard<std::mutex> lock(g_busterArmMutex);
        g_busterArmResults.push_back(res);
    }
    delete ctx;
}

// Every kBackupOrderInterval seconds on the UI fiber: drain buster arm results, queue partner busters that still
// need their launcher (one worker batch at a time), then issue ped_fight orders from partner fighters onto wanted
// cops. Orders are gated by the backup radius around the player (the partner fighter AND the wanted cop must be
// inside it) and ignore pursue/engage range; at most kBackupOrderBudget orders per pass, rotating the start.
void backupOrderPass() {
    {
        std::vector<BusterArmResult> results;
        {
            std::lock_guard<std::mutex> lock(g_busterArmMutex);
            results.swap(g_busterArmResults);
        }
        for (const BusterArmResult& r : results) {
            // 0.5.8 review M2: only the job currently marked in flight may clear the busy flag; a late result from
            // a previous job (old war or old job id) cannot unlock a newer job that is still running.
            if (!g_busterArmBusy || r.jobId == 0 || r.jobId != g_busterArmJobId) continue;
            g_busterArmBusy = false;
            g_busterArmJobId = 0;
            if (!g_live || r.epoch != g_warEpoch.load()) continue;  // stale job from an earlier war/episode
            g_backupBustersArmed += r.armed;
            g_backupBustersFallback += r.fallback;
            for (const auto& gs : r.gunHashSets) {
                bool launcher = false;
                for (const KeroHandle& h : r.launcherPeds)
                    if (sameHandle(h, gs.first)) launcher = true;
                for (Fighter& f : g_fighters) {
                    if (f.despawned || !sameHandle(f.h, gs.first)) continue;
                    f.gunHash = gs.second;  // the tracker entry for this buster now holds this hash (0 = none)
                    // 0.5.13 review H1/M1: a buster whose launcher did not land (Heavy fallback) had a failed
                    // launcher role: he is no longer a buster, counted in launcherFails, not re-armed or re-rolled
                    // this war; the saved pre-launcher rounds are dropped (his new loadout replaces them).
                    if (!launcher && f.buster && f.busterArmed) failLauncherRole(f, "buster launcher give failed");
                    break;
                }
            }
            // 0.5.13 launcher roles: busters whose launcher give landed and got tracked (finite) are confirmed
            // launcher fighters (anti-vehicle priority in retargetAll); the Heavy-fallback ones stay normal
            // fighters. 0.5.13 review H1: a buster role already turned off (failLauncherRole) is not re-armed.
            for (const KeroHandle& h : r.launcherPeds) {
                for (Fighter& f : g_fighters) {
                    if (f.despawned || !sameHandle(f.h, h)) continue;
                    if (!f.buster) break;
                    f.launcherHash = kBusterLauncherHash;
                    f.launcherArmTried = true;
                    f.launcherInHand = false;
                    f.launcherEquipPending = false;
                    break;
                }
            }
            if (r.armed > 0)
                logf(KEROSENE_LOG_INFO, "backup: armed %d busters (Hauners H-AT + frag grenades)", r.armed);
            if (r.fallback > 0 && truceWarnDue(g_backupArmWarnAt))
                logf(KEROSENE_LOG_WARNING, "backup: %d buster(s) fell back to the Heavy loadout (launcher give failed)",
                     r.fallback);
        }
    }
    if (!backupAssistActive() || !g_api) return;
    KeroVec3 playerAt{};
    if (g_api->player_pos(g_api->context, &playerAt) != KEROSENE_OK) playerAt = g_zoneCentre;
    const float radius = float(g_warBackupRadius);
    for (Fighter& f : g_fighters) {
        if (!f.alive || f.despawned || f.inVehicle || f.animal || f.aaRole || f.truceCop || f.wantedCop) continue;
        if (f.allyAssist || !f.buster || f.busterArmed || !wantedAssistFaction(f.faction)) continue;
        f.busterArmed = true;
        savePreLauncherRounds(f);  // 0.5.13 review M2: read the pre-launcher gun before the tracker is replaced
        g_busterArmQueued.push_back(f.h);
    }
    if (!g_busterArmBusy && !g_busterArmQueued.empty()) {
        const size_t n = std::min(g_busterArmQueued.size(), size_t(kBusterBatch));
        BusterArmCtx* ctx = new BusterArmCtx;
        ctx->epoch = g_warEpoch.load();
        ctx->jobId = ++g_busterArmJobSeq;
        ctx->peds.assign(g_busterArmQueued.begin(), g_busterArmQueued.begin() + std::ptrdiff_t(n));
        if (g_api->post_job(g_api->context, "Ped War: arm busters", busterArmJob, ctx) == KEROSENE_OK) {
            g_busterArmQueued.erase(g_busterArmQueued.begin(), g_busterArmQueued.begin() + std::ptrdiff_t(n));
            g_busterArmBusy = true;
            g_busterArmJobId = ctx->jobId;
        } else {
            for (Fighter& f : g_fighters) {
                for (const KeroHandle& h : ctx->peds)
                    if (!f.despawned && sameHandle(f.h, h)) {
                        f.busterArmed = false;
                        f.launcherSavedRounds = -1;  // 0.5.13 review F: no pre-launcher count kept for an arm that never ran
                        break;
                    }
            }
            delete ctx;
            g_busterArmQueued.clear();
            if (truceWarnDue(g_backupArmWarnAt))
                logLine(KEROSENE_LOG_WARNING, "backup: buster arm job not queued (worker queue full)");
        }
    }
    if (wantedCopsAlive() <= 0) return;
    const size_t total = g_fighters.size();
    if (total == 0) return;
    int orders = 0;
    size_t lastIdx = g_backupOrderCursor % total;
    for (size_t k = 0; k < total && orders < kBackupOrderBudget; ++k) {
        const size_t idx = (g_backupOrderCursor + k) % total;
        Fighter& f = g_fighters[idx];
        // 0.5.13: a confirmed launcher fighter is ordered by retargetAll's vehicle pass (wanted cops in vehicles are
        // in its vehicle list), a dry one running back to the anchor is not interrupted.
        if (!f.alive || f.despawned || f.inVehicle || f.animal || f.aaRole || f.truceCop || f.wantedCop ||
            f.launcherHash || ammoWalkingBack(f))
            continue;
        if (f.allyAssist || f.huntMode != 0 || !wantedAssistFaction(f.faction)) continue;  // 0.5.13 manhunt
        if (dist3(f.pos, playerAt) > radius) continue;
        const KeroHandle target = chooseWantedCopInRadius(f, playerAt, radius);
        if (!handleValid(target)) continue;
        g_api->ped_fight(g_api->context, f.h, target);
        f.orderedPlayer = false;  // 0.5.13 wanted alliance: ordered at a wanted cop, not the player
        ++orders;
        ++g_backupOrders;
        lastIdx = idx;
        if (f.buster) {
            for (const Fighter& o : g_fighters)
                if (o.alive && !o.despawned && o.wantedCop && sameHandle(o.h, target)) {
                    if (o.inVehicle) ++g_backupBusterOrders;  // buster order onto a cop still in a vehicle
                    break;
                }
        }
    }
    if (orders > 0) g_backupOrderCursor = (lastIdx + 1) % total;
    // 0.5.8 review L4: rate-limited order log (10 s) so the documented `backup: orders ...` line exists.
    if (orders > 0 && truceWarnDue(g_backupOrderLogAt))
        logf(KEROSENE_LOG_INFO, "backup: orders %d this pass (%d total, %d onto cops in vehicles)", orders,
             g_backupOrders, g_backupBusterOrders);
}

// 0.5.13-dev perf spread: the recruit scan is a stepped job (g_recruitJob). recruitPass() keeps the old entry
// guards and cadence (2 s timer) but only takes a handle-only peds_near list (nearHandles, kRecruitScanCap 64,
// no ped_info); recruitJobStep() then reads at most kRecruitBudgetPerTick handles per tick from the shared
// budget and applies the exact per-candidate rules in the old order (same tallies, logs, caps, holdout roll,
// reserve/room accounting, adopt/side/loadout/config). A handle is re-validated and re-read when its turn
// comes, and its position is checked against the CURRENT zone centre. The job keeps its own centre and
// continues through ordinary Follow-mode movement; it is abandoned on a jump beyond scanDriftLimit, and on
// war stop, nearby radius/player change, a change of the recruit setting, truce state, wanted backup activity
// or police truce flag; the next 2 s tick starts a fresh scan.
void recruitPass() {
    if (!g_warActive || g_ambientRecruits <= 0 || !hasWorld(g_api)) return;
    if (g_recruitJob.active) return;
    const int cap = g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, worldPedLimit());
    // 0.5.13 M2: recruits count against the room our spawns may use (the Police truce reservation is kept free).
    if (std::max(1, g_waveSize) > spawnRoom(cap)) {  // 0.5.13 review M1: shared formula
        if (!g_recruitBudgetLogged) {
            g_recruitBudgetLogged = true;
            logf(KEROSENE_LOG_INFO, "recruits: holding back to keep room for a wave (%d/%d owned)",
                 ownedPedCount(), cap);
        }
        return;
    }
    const int limit = clampInt(g_ambientRecruits, 0, 24);
    if (recruitCount() >= limit) return;

    RecruitJob& j = g_recruitJob;
    j = RecruitJob();
    j.active = true;
    j.epoch = g_warEpoch;
    j.havePlayer = g_havePlayer;
    j.player = g_player;
    j.centre = g_zoneCentre;
    j.radius = float(recruitRadius());
    j.ambientSetting = g_ambientRecruits;
    j.truceActive = g_truceActive;
    j.backupActive = backupAssistActive();
    j.policeTruce = g_warPoliceTruce;
    // 0.5.12: cap 64 preserved; 0.5.13-dev perf spread: handle-only peds_near list (no ped_info here).
    j.scanCount = nearHandles(j.centre, j.radius, kRecruitScanCap, j.list, kRecruitScanCap);
}

void recruitJobFinish() {
    RecruitJob& j = g_recruitJob;
    if (!g_recruitTruceSkipLogged && j.rLawTruce > 0) {
        g_recruitTruceSkipLogged = true;
        logf(KEROSENE_LOG_INFO, "recruit scan: %d law peds left for the police truce", j.rLawTruce);
    }
    if (!g_recruitLawBackupLogged && j.rLawBackup > 0) {
        g_recruitLawBackupLogged = true;
        logf(KEROSENE_LOG_INFO, "recruit scan: %d law peds left for wanted backup", j.rLawBackup);
    }
    if (!g_recruitScanLogged && j.scanCount > 0) {
        g_recruitScanLogged = true;
        logf(KEROSENE_LOG_INFO,
             "recruit scan: found %d, ours %d, info-failed %d, dead %d, flags %d, other-category %d, no-side %d, "
             "law-no-faction %d, gang-no-faction %d, adopt-failed %d, added %d (law %d, gang %d, "
             "gang by group %d, gang by model %d, wrong-sex gang %d, wrong-sex law %d, law left for truce %d, "
             "budget-full %d); "
             "first category %d, first side %08X",
             j.scanCount, j.rOwn, j.rInfo, j.rDead, j.rFlags, j.rOther, j.rNoSide, j.rLawNoSide, j.rGangNoSide,
             j.rAdoptFail, j.rAdded, j.rLaw, j.rGang, j.rGangGroup, j.rGangModel, j.rGangSex, j.rLawSex, j.rLawTruce,
             j.rBudgetFull, j.firstCategory, j.firstSide);
    }
    j = RecruitJob();
}

void recruitJobStep() {
    RecruitJob& j = g_recruitJob;
    if (!j.active) return;
    const bool valid = g_warActive && g_api && hasWorld(g_api) && g_ambientRecruits > 0 &&
                       j.epoch == unsigned(g_warEpoch) && j.havePlayer == g_havePlayer &&
                       (!j.havePlayer || sameHandle(j.player, g_player)) &&
                       dist3(j.centre, g_zoneCentre) <= scanDriftLimit(j.radius) &&
                       j.radius == float(recruitRadius()) && j.ambientSetting == g_ambientRecruits &&
                       j.truceActive == g_truceActive && j.backupActive == backupAssistActive() &&
                       j.policeTruce == g_warPoliceTruce;
    if (!valid) {
        j = RecruitJob();
        return;
    }
    const int cap = g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, worldPedLimit());
    const int limit = clampInt(j.ambientSetting, 0, 24);
    const bool adoptable = hasAdopt();
    if (!adoptable && !g_recruitLimitedLogged) {
        g_recruitLimitedLogged = true;
        logLine(KEROSENE_LOG_INFO,
                "recruits: ped_adopt is missing; limited mode (ped_set_side + ped_fight, side restored on stop)");
    }
    int budget = kRecruitBudgetPerTick;
    while (budget > 0 && g_pedInfoBudgetLeft > 0) {
        if (j.cursor >= j.scanCount) {
            recruitJobFinish();
            return;
        }
        const KeroHandle h = j.list[j.cursor];
        if (!handleValid(h) || isOurPed(h)) {
            ++j.rOwn;
            ++j.cursor;
            continue;
        }
        if (recruitCount() >= limit) {
            // Old loop checked this right after the flags test; checking it before the read just skips reads
            // for candidates that could no longer be added anyway.
            recruitJobFinish();
            return;
        }
        if (!pedInfoBudgetTake()) return;
        --budget;
        ++j.cursor;
        KeroPedInfoV1 info{};
        info.size = sizeof info;
        if (hostPedInfo(h, &info) != KEROSENE_OK) {
            ++j.rInfo;
            continue;
        }
        // Re-check the candidate against the CURRENT zone centre (Follow mode may have moved since the scan).
        if (dist3(info.pos, g_zoneCentre) > j.radius) continue;
        if (j.firstCategory < 0) {
            j.firstCategory = int(info.category);
            j.firstSide = info.side;
        }
        if (info.alive != 1) {  // dead, dying or despawned: nothing else may be called on it
            ++j.rDead;
            continue;
        }
        // LAW wins over GANG: a law ped wearing a gang kit is still police. The group is read as well as the
        // model label, because Kerosene's category is derived from peds.txt and does not know REL_GANG*.
        // 0.5.9: isLawPed also accepts the SWAT / Military / Security model tables the ESP labels "Police".
        const bool law = isLawPed(info);
        const int flavour = law ? kGangGroupUnknown : gangFlavourOf(info);
        const bool byGroup = flavour != kGangGroupUnknown;
        const bool byModel = !law && !byGroup && info.category != KEROSENE_CATEGORY_GANG && isGangModel(info.model);
        if (!law && info.category != KEROSENE_CATEGORY_GANG && !byGroup && !byModel) {
            ++j.rOther;
            continue;
        }
        if (info.flags & (KEROSENE_PEDFLAG_PLAYER | KEROSENE_PEDFLAG_BODYGUARD)) {
            ++j.rFlags;
            continue;
        }

        int faction = -1;
        if (law) {
            // 0.5.10 police truce: while the truce is armed for this war, ambient law peds are left for the truce
            // scan (counted and adopted only as truce police once Police needed is met or a truce is active).
            // Recruiting them here would make them war-owned and starve the truce count.
            if (j.policeTruce) {
                ++j.rLawTruce;
                continue;
            }
            // 0.5.13 M3: while Wanted backup is actually running an episode (partners engaging wanted cops),
            // ambient law peds are left for wantedPass to adopt as wanted cops; recruiting them here would make
            // them war-owned and starve the wanted adoption. Outside an episode (backup not armed, tonic, or no
            // partner can assist in this role) law recruitment is unchanged.
            if (j.backupActive) {
                ++j.rLawBackup;
                continue;
            }
            // Only a real law faction may take law recruits. kPoliceFaction is the 0.5.3 police-car side;
            // recruiting into it was how gang-only wars ended up with a fifth "police" faction.
            faction = lawFactionIndex();
            if (faction < 0) {
                ++j.rLawNoSide;
                continue;
            }
        } else {
            faction = gangFactionFor(info, flavour);
            if (faction < 0) {
                ++j.rGangNoSide;
                continue;
            }
        }
        if (faction < 0 || faction >= kSideCount || !g_sides[faction]) {
            ++j.rNoSide;
            continue;
        }
        // Female-only lanes (pw-female): a restricted faction only adopts peds of the requested sex. Sex is
        // inferred from the ped's model key against the known *female* model names; anything we cannot prove
        // female is skipped and tallied as rGangSex/rLawSex. The one-time note covers the whole skip reason.
        {
            const int pg = faction < g_planCount ? g_plans[faction].gender : 0;
            if (pg == 1 || pg == 2) {
                if (!recruitMatchesGender(info, pg)) {
                    if (law) ++j.rLawSex; else ++j.rGangSex;
                    if (!g_recruitSexLogged[faction]) {
                        g_recruitSexLogged[faction] = true;
                        logf(KEROSENE_LOG_INFO, "recruits: faction %d is %s; skipping peds of the other sex", faction,
                             genderName(pg));
                    }
                    continue;
                }
            }
        }
        // 0.5.6 police truce: a partner recruit joining during a truce rolls the holdout chance; fighterSideFor puts
        // it on the holdout side for the ped_set_side calls below, and configureFighter re-applies the same side.
        const bool hold = j.truceActive && j.policeTruce && isPartnerFaction(faction) && truceRollHoldout();
        const uint32_t side = fighterSideFor(faction, hold);
        // 0.5.13 gear accuracy: the recruit's plan type decides the accuracy range (law and local recruits stay base).
        const int recType = faction < g_planCount ? g_plans[faction].type : FT_LAW;

        bool adopted = false;
        if (adoptable) {
            // 0.5.13 (B): one adoption at a time against the war cap - the same room every spawn uses (cap minus
            // owned, cleanup and pending crews, keeping the truce / wanted-cop reserves free). Without this a
            // single pass could adopt up to 24 peds past the cap (seen live: 49/48 owned), leaving the next
            // wanted-cop or truce adoption without room in Kerosene.
            if (1 > spawnRoom(cap)) {  // 0.5.13 review M1: shared formula (spawnRoom already subtracts cleanupPending)
                ++j.rBudgetFull;
                recruitJobFinish();
                return;
            }
            // Never touch a ped we failed to adopt: no ped_set_side, no fight order, no entry in g_fighters.
            if (g_api->ped_adopt(g_api->context, h, KEROSENE_ADOPT_MISSION) != KEROSENE_OK) {
                ++j.rAdoptFail;
                continue;
            }
            adopted = true;
            g_api->ped_set_side(g_api->context, h, side);
            g_api->ped_combat_style(g_api->context, h, combatPreset());
            if (hasPedAccuracy()) g_api->ped_accuracy(g_api->context, h, randomAccuracy(recType));
            if (!(info.flags & KEROSENE_PEDFLAG_ARMED)) armOrQueue(h, recType);
            else if (warAmmoOn()) queueAmmoOnly(h, recType);  // armed: cap the rounds in hand only, keep its weapons
        } else {
            // Limited fallback (no ped_adopt). Skip peds another addon appears to own: a side that is no longer the
            // ped's home group means someone else changed it. PLAYER and BODYGUARD were skipped above.
            if (info.side && info.home_side && info.side != info.home_side) {
                ++j.rOwn;
                continue;
            }
            g_api->ped_set_side(g_api->context, h, side);
            const KeroHandle target = nearestEnemyPed(faction, hold, info.pos);
            if (handleValid(target)) g_api->ped_fight(g_api->context, h, target);
        }

        Fighter f{};
        f.h = h;
        f.faction = faction;
        f.type = recType;
        f.alive = true;
        f.configured = adopted;
        f.accuracy = randomAccuracy(f.type, &f.accuracyBoosted);
        f.hp = float(info.health);
        f.pos = info.pos;
        f.recruit = true;
        f.adopted = adopted;
        f.homeSide = info.home_side;
        f.model = info.model;
        f.lastActivity = g_elapsed;
        f.recruitNo = ++g_recruitSerial;  // 0.5.3: every adopted ped gets a stable, gap-free number
        f.holdout = hold;
        f.buster = rollingBusterFor(f.faction);  // 0.5.8 vehicle-buster roll (gang recruits only; law/animal never)
        if (adopted) configureFighter(f);
        if (adopted && g_warFiniteAmmo && hasAmmoSet()) f.ammoFinite = true;  // 0.5.5: adopted recruit ran with a budget
        g_fighters.push_back(f);
        ++j.rAdded;
        if (law) {
            ++j.rLaw;
        } else {
            ++j.rGang;
            if (byGroup) ++j.rGangGroup;
            if (byModel) ++j.rGangModel;
        }
        // Count each unique ped once per war, even if it is released and adopted again (0.5.2).
        bool firstAdopt = true;
        for (const KeroHandle& old : g_recruitAdoptedHandles)
            if (sameHandle(old, h)) {
                firstAdopt = false;
                break;
            }
        if (firstAdopt) {
            g_recruitAdoptedHandles.push_back(h);
            ++g_recruitsAdopted;
            if (law) ++g_recruitsLaw; else ++g_recruitsGang;
        }
        logf(KEROSENE_LOG_INFO, "recruit %d: adopted %s ped for faction %d (%s, group %08X)", f.recruitNo,
             law ? "law" : "gang", faction, adopted ? "ped_adopt" : "limited", info.side);
    }
}

// 0.5.13 perf (war ticks): staggered periodic passes. Each periodic pass keeps its own timer and nominal interval
// (0.5/1/2/3/5 s); the old tick ran every due pass on the same tick (all timers started at 0, so the 2/3/5 s passes
// piled onto the same second), and its 0.5.12 pre-scan (prewarmNearSnapshot) tried to share one peds_near across
// them. Now at most ONE periodic pass runs per tick, picked by due time with a fixed priority: poll, truce, wanted,
// pursuit/stalemate+relocate, anti-air, retarget, animal, recruit, backup order, telemetry. A pass that is due but
// not picked keeps its timer and runs on the next free tick: its nominal interval is unchanged and it can only be
// delayed by the few ticks the other due passes take (never skipped). Each scan pass takes its own fresh nearby
// snapshot in its own tick (beginNearCycle below), so the pre-scan is gone.
// Ordering kept: truce before wanted (wantedPass skips adoption while g_truceActive, so it must see a truce that
// starts in the same second; both are 1 s and start at phase 0, so the wanted run lands one tick after the truce
// run), and pursuit in the same unit as the stalemate block (the push reads f.pursuing, which pursuitPass sets).
// startWar starts the timers with small negative offsets so the 2/3/5 s passes do not line up with the 1 s ones.
enum PeriodicPass {
    PP_NONE = 0,
    PP_POLL,
    PP_TRUCE,
    PP_WANTED,
    PP_PURSUIT,
    PP_ANTIAIR,
    PP_RETARGET,
    PP_ANIMAL,
    PP_RECRUIT,
    PP_BACKUP_ORDER,
    PP_TELEMETRY
};
int pickPeriodicPass() {
    // 0.5.13-dev perf spread: fighter polling runs every tick (pollStep), so there is no PP_POLL here any more;
    // g_pollTimer only paces despawnCorpses(). A stepped job that is still running is not restarted: the truce and
    // recruit entries wait for the active scan to end (their timers keep running).
    if (g_warPoliceTruce && hasAdopt() && g_truceTimer >= 1.0 && g_truceJob.phase == TR_IDLE) return PP_TRUCE;
    if (g_warWantedBackup && hasAdopt() && g_backupTimer >= 1.0) return PP_WANTED;
    if ((g_pursue && g_pursueTimer >= 1.0) || g_stalemateTimer >= 1.0) return PP_PURSUIT;
    if (g_aaTimer >= 3.0) return PP_ANTIAIR;
    if (g_retargetTimer >= 3.0) return PP_RETARGET;
    if (g_animalTimer >= 2.0) return PP_ANIMAL;
    if (g_ambientRecruits > 0 && g_recruitTimer >= 2.0 && !g_recruitJob.active) return PP_RECRUIT;
    if (g_warWantedBackup && g_backupOrderTimer >= kBackupOrderInterval) return PP_BACKUP_ORDER;
    if (g_telemetryTimer >= 5.0) return PP_TELEMETRY;
    return PP_NONE;
}

void tickWar(double dt) {
    const long long tickStart = qpcNow();
    struct TickMs {
        double fighters = 0, ammo = 0, hostile = 0, pursuit = 0, relocate = 0, truce = 0, wanted = 0, recruit = 0,
               retarget = 0, antiair = 0, telemetry = 0;
        // 0.5.13-dev perf spread: sections that used to be untimed in the slow-tick line.
        double aircraft = 0, waves = 0, support = 0, stalemate = 0;
    } tms;
    // 0.5.13 perf: fresh nearby snapshot for this tick's scan (each periodic scan pass runs, and scans, in its own
    // tick; the old shared pre-scan for several passes in one tick is gone).
    beginNearCycle();
    // One road-spawn query per tick across all car jobs; the next frame tops it up.
    g_carRoadBudget.store(1);
    // 0.5.13 perf: advance every periodic timer, then pick at most one periodic pass for this tick (pickPeriodicPass
    // above). A timer only resets when its pass actually runs, so a due pass that is not picked this tick lands on
    // the next free tick.
    g_elapsed += dt;
    {
        const long long t0 = qpcNow();
        flushPendingNotices();  // 0.5.13 spawn balance: corner notes queued by worker jobs, shown on the UI fiber
        tms.support += qpcMs(t0, qpcNow());
    }
    g_pollTimer += dt;
    g_retargetTimer += dt;
    g_animalTimer += dt;
    g_wantedTimer += dt;
    g_stalemateTimer += dt;
    g_zoneTimer += dt;
    g_recruitTimer += dt;
    g_aaTimer += dt;
    g_truceTimer += dt;
    g_backupTimer += dt;
    if (g_warWantedBackup) g_backupOrderTimer += dt;
    if (g_pursue) g_pursueTimer += dt;
    g_telemetryTimer += dt;
    const int sched = pickPeriodicPass();
    if (!g_pursue) {
        // Auto-pursuit off: flags cleared every tick as before (pure CPU); with it on, pursuitPass sets them.
        for (Fighter& f : g_fighters) f.pursuing = false;
        g_pursuingCount = 0;
        g_engagedCount = 0;
    }
    // 0.5.12/0.5.13: wanted snapshot on the UI fiber: wantedPass, the keep-wanted-down check, the wanted alliance
    // state machine and the telemetry line all read this snapshot. wanted_state_get (wanted stars, law score, red
    // heat) runs whenever the API has it, also with Wanted backup off; wanted_get is the fallback on older Kerosene.
    // 0.5.13 perf: read every other tick (about 15 Hz at 30 ticks/s) and always on a tick that runs wantedPass or
    // telemetry, so the snapshot a pass reads is at most one tick (~33 ms) old.
    g_wantedPhase = !g_wantedPhase;
    if (g_wantedPhase || sched == PP_WANTED || sched == PP_TELEMETRY) {
        const long long t0 = qpcNow();
        refreshWantedState();
        tms.support += qpcMs(t0, qpcNow());
    }

    // 0.5.13-dev perf spread: fighter polling is spread over every tick with the P0 share of the shared ped_info
    // budget (kPollBudgetPerTick per tick). despawnCorpses keeps its old 0.5 s cadence on g_pollTimer.
    {
        const long long t0 = qpcNow();
        pollStep();
        if (g_pollTimer >= 0.5) {
            g_pollTimer = 0.0;
            despawnCorpses();
        }
        tms.fighters = qpcMs(t0, qpcNow());
    }

    if (g_zoneMode == 1 && g_zoneTimer >= 0.5) {
        const long long t0 = qpcNow();
        g_zoneTimer = 0.0;
        KeroVec3 at{};
        if (g_api->player_pos(g_api->context, &at) == KEROSENE_OK) {
            g_zoneCentre = at;
            for (int i = 0; i < kMaxFactions; ++i) g_anchor[i] = factionAnchor(i, g_zoneCentre);
        }
        tms.support += qpcMs(t0, qpcNow());
    }

    if (sched == PP_RETARGET) {
        g_retargetTimer = 0.0;
        const long long t0 = qpcNow();
        // 0.5.13-dev perf spread: preamble (player, style, snapshot); retargetStep below issues orders.
        // 0.5.13-dev perf follow-up: periodic restart waits for a running pass instead of discarding its tail.
        retargetAllDeferred();
        tms.retarget += qpcMs(t0, qpcNow());
    }
    if (sched == PP_ANIMAL) {
        g_animalTimer = 0.0;
        if (!g_havePlayer) g_havePlayer = findPlayer(&g_player);
        animalPass();
    }
    if (g_warActive) {
        {
            const long long t0 = qpcNow();
            // 0.5.13-dev perf spread: configure a few newly spawned fighters per tick (queue filled by drainPending).
            configureStep(kConfigurePerTick);
            // 0.5.13 ABI 1.15: player_ped every tick while a war runs, so a dead/respawning player clears g_havePlayer
            // at once and a respawn/character swap re-applies the relations and re-targets the fighters on the player.
            refreshPlayerHandle();
            // 0.5.13 wanted alliance: state machine from this tick's wanted snapshot, then the cheap 1 Hz re-apply of
            // the role relations (also restores them if the player ped or its group changed).
            updateWantedAlliance(false);
            g_playerRelTimer += dt;
            if (g_playerRelTimer >= kPlayerRelReapplyS) {
                g_playerRelTimer = 0.0;
                if (hasPlayerRelation()) applyPlayerRelations();
            }
            tms.support += qpcMs(t0, qpcNow());
        }
        if (sched == PP_RECRUIT) {
            g_recruitTimer = 0.0;
            const long long t0 = qpcNow();
            recruitPass();
            tms.recruit += qpcMs(t0, qpcNow());
        }
        if (sched == PP_ANTIAIR) {
            g_aaTimer = 0.0;
            const long long t0 = qpcNow();
            updateAntiAir();
            tms.antiair = qpcMs(t0, qpcNow());
        }
        // 0.5.6 police truce: 1 Hz scan/state machine on the UI fiber; picked before wantedPass (pickPeriodicPass).
        // 0.5.13-dev perf spread: this only starts the scan job; truceJobStep() below advances it from the shared
        // budget and makes the complete-scan decisions.
        if (sched == PP_TRUCE) {
            g_truceTimer = 0.0;
            const long long t0 = qpcNow();
            startTruceScan();
            tms.truce += qpcMs(t0, qpcNow());
        }
        // 0.5.8 wanted backup: 1 Hz wanted pass after the truce pass (a truce starting this tick defers it), and
        // the partner order / buster arm pass every kBackupOrderInterval seconds.
        if (sched == PP_WANTED) {
            const double backupDt = g_backupTimer;
            g_backupTimer = 0.0;
            const long long t0 = qpcNow();
            wantedPass(backupDt);
            tms.wanted += qpcMs(t0, qpcNow());
        }
        if (sched == PP_BACKUP_ORDER) {
            g_backupOrderTimer = 0.0;
            const long long t0 = qpcNow();
            backupOrderPass();
            tms.wanted += qpcMs(t0, qpcNow());
        }
        // 0.5.13-dev perf spread: advance the stepped jobs every tick from the shared ped_info budget (each takes
        // at most its own per-tick cap; see the budget block at the top of the file).
        {
            const long long t0 = qpcNow();
            truceJobStep();
            tms.truce += qpcMs(t0, qpcNow());
        }
        {
            const long long t0 = qpcNow();
            wantedJobStep();
            tms.wanted += qpcMs(t0, qpcNow());
        }
        {
            const long long t0 = qpcNow();
            recruitJobStep();
            tms.recruit += qpcMs(t0, qpcNow());
        }
        {
            const long long t0 = qpcNow();
            retargetStep();
            tms.retarget += qpcMs(t0, qpcNow());
        }
        // 0.5.12: drain worker arm outcomes every tick, so a fighter's melee-fallback / unarmed flags arrive even
        // when finite ammo is off (armJob posts them for ARM_ARM / ARM_AMMO_ONLY / ARM_RESUPPLY).
        {
            const long long t0 = qpcNow();
            applyAmmoResults();
            // 0.5.5 finite ammo: every tick, at most kAmmoChecksPerTick cheap ped_ammo_get calls (round robin).
            if (g_warFiniteAmmo) ammoEmptyPass();
            tms.ammo = qpcMs(t0, qpcNow());
        }
        // 0.5.13 hostile-to-player probe: at most kHostileProbePerTick ped_targets_player calls per tick.
        {
            const long long t0 = qpcNow();
            hostilePlayerPass();
            tms.hostile = qpcMs(t0, qpcNow());
        }
    }

    // 0.5.8: Keep wanted down is suppressed for the whole war when the wanted backup is armed: clearing wanted
    // would close the backup window the war is built around. The menu setting itself is untouched.
    if (g_keepWanted && g_wantedWasZero && !g_warWantedBackup && g_wantedTimer >= 1.0) {
        const long long t0 = qpcNow();
        g_wantedTimer = 0.0;
        g_api->wanted_clear(g_api->context);
        ++g_wantedClears;
        tms.support += qpcMs(t0, qpcNow());
    }

    if (sched == PP_TELEMETRY) {
        g_telemetryTimer = 0.0;
        const long long telT0 = qpcNow();
        char per[kSideCount][32];
        char perText[200];
        perText[0] = 0;
        for (int i = 0; i < g_planCount; ++i) {
            std::snprintf(per[i], sizeof per[i], "f%d %d/%d", i, factionAlive(i), g_deathsByFaction[i]);
            if (i) std::strncat(perText, ", ", sizeof perText - std::strlen(perText) - 1);
            std::strncat(perText, per[i], sizeof perText - std::strlen(perText) - 1);
        }
        // 0.5.3: the standalone police pseudo-faction (no police plan) is tracked like any other side.
        std::snprintf(per[kPoliceFaction], sizeof per[kPoliceFaction], "police %d/%d", factionAlive(kPoliceFaction),
                      g_deathsByFaction[kPoliceFaction]);
        if (g_planCount) std::strncat(perText, ", ", sizeof perText - std::strlen(perText) - 1);
        std::strncat(perText, per[kPoliceFaction], sizeof perText - std::strlen(perText) - 1);
        const int catchUps = g_catchUpCount;
        g_catchUpCount = 0;
        int activeCars = 0;
        for (const CarRun& c : g_cars)
            if (c.state != CAR_EMPTY) ++activeCars;
        // 0.5.12: wanted stars, law wanted score and heat from the per-tick snapshot. score and heat print "n/a"
        // when the API is missing or the call failed, or for heat when the game build has no heat; heat prints
        // "look" while the records are being looked for. 0.5.13: also filled with Wanted backup off.
        const int wanted = g_wantedSnap.wanted;
        char scoreText[12], heatText[12];
        if (!g_wantedSnap.state || g_wantedSnap.unsupported)
            std::snprintf(heatText, sizeof heatText, "n/a");
        else if (g_wantedSnap.heat < 0)
            std::snprintf(heatText, sizeof heatText, "look");
        else
            std::snprintf(heatText, sizeof heatText, "%d", g_wantedSnap.heat);
        if (!g_wantedSnap.state)
            std::snprintf(scoreText, sizeof scoreText, "n/a");
        else
            std::snprintf(scoreText, sizeof scoreText, "%d", g_wantedSnap.score);
        // 0.5.6 police truce: active flag, living truce police, holdout fighters alive.
        const int truceOn = g_truceActive ? 1 : 0;
        const int trucePol = trucePoliceAlive();
        const int truceHold = truceHoldoutsAlive();
        // 0.5.8 wanted backup: active flag, live wanted cops, live partner-faction busters.
        const int backupTelOn = (g_warWantedBackup && g_backupEpisode) ? 1 : 0;
        const int backupTelCops = wantedCopsAlive();
        const int backupTelBusters = wantedBustersAlive();
        // 0.5.12: living fighters with no gun in hand (melee fallback bat, or still unarmed and walked to target).
        int meleeTel = 0, unarmedTel = 0;
        for (const Fighter& f : g_fighters)
            if (f.alive && !f.despawned && !f.allyAssist) {  // 0.5.13 M1: allies are not war telemetry
                if (f.meleeFallback) ++meleeTel;
                if (f.unarmed) ++unarmedTel;
            }
        if (g_warEscalation)
            logf(KEROSENE_LOG_INFO,
                 "telemetry t=%.0f s: %s (alive/dead), animals %d; spawned %d, pushes %d, waves %d, cars %d/%d, "
                 "wanted %d, pursuing %d, engaged %d, catch-ups %d, tier %d, truce %d police %d holdouts %d ambient %d, "
                 "backup %d wanted %d score %s heat %s cops %d busters %d, ally %d hostile %d/%d, "
                 "no-gun %d melee %d unarmed %d",
                 g_elapsed, perText, factionAlive(kAnimalFaction), g_spawnedTotal, g_pushes, g_wavesSent, activeCars,
                 g_carsSent, wanted, g_pursuingCount, g_engagedCount, catchUps, factionTier(), truceOn, trucePol,
                 truceHold, g_truceAmbient, backupTelOn, wanted, scoreText, heatText, backupTelCops, backupTelBusters,
                 g_wantedAllyActive ? 1 : 0, g_hostileDetected, g_hostileCorrected, meleeTel + unarmedTel, meleeTel,
                 unarmedTel);
        else
            logf(KEROSENE_LOG_INFO,
                 "telemetry t=%.0f s: %s (alive/dead), animals %d; spawned %d, pushes %d, waves %d, cars %d/%d, "
                 "wanted %d, pursuing %d, engaged %d, catch-ups %d, truce %d police %d holdouts %d ambient %d, "
                 "backup %d wanted %d score %s heat %s cops %d busters %d, ally %d hostile %d/%d, "
                 "no-gun %d melee %d unarmed %d",
                 g_elapsed, perText, factionAlive(kAnimalFaction), g_spawnedTotal, g_pushes, g_wavesSent, activeCars,
                 g_carsSent, wanted, g_pursuingCount, g_engagedCount, catchUps, truceOn, trucePol, truceHold,
                 g_truceAmbient, backupTelOn, wanted, scoreText, heatText, backupTelCops, backupTelBusters,
                 g_wantedAllyActive ? 1 : 0, g_hostileDetected, g_hostileCorrected, meleeTel + unarmedTel, meleeTel,
                 unarmedTel);
        for (const AircraftRun& a : g_aircraft)
            logf(KEROSENE_LOG_INFO, "air %d alt %.0f m dist %.0f m pilot %s", a.index, double(a.altitude),
                 double(a.dist), a.pilotOk ? "ok" : "dead");
        // 0.5.5 finite ammo: only when the war runs with a finite budget.
        if (g_warFiniteAmmo)
            logf(KEROSENE_LOG_INFO, "ammo empty %d, resupplied %d (budget %d)", g_ammoEmptyCount, g_ammoResupplied,
                 ammoBudget());
        logf(KEROSENE_LOG_INFO, "recruits %d (law %d, gang %d)", recruitCount(), g_recruitsLaw, g_recruitsGang);
        KeroVec3 playerAt{};
        if (g_api->player_pos(g_api->context, &playerAt) == KEROSENE_OK)
            logf(KEROSENE_LOG_INFO, "player at %.0f, %.0f, %.0f (%.0f m from zone)", double(playerAt.x),
                 double(playerAt.y), double(playerAt.z), double(dist3(playerAt, g_zoneCentre)));
        tms.telemetry = qpcMs(telT0, qpcNow());
    }

    {
        const long long t0 = qpcNow();
        updateMoving(dt);  // 0.5.7: rolling detection, skirmish lifecycle and spawn posts (before the wave gates)
        updateWaves(dt);
        updateCarWaves(dt);
        updateAirWaves(dt);
        tms.waves += qpcMs(t0, qpcNow());
    }
    {
        const long long t0 = qpcNow();
        updateEscalation();
        gangAccuracyBoostPass();  // 0.5.13 gear accuracy: tier-4 gang accuracy for fighters already alive (<= 4 per tick)
        pumpArmQueue();
        updateCars(dt);
        manhuntPass(dt);  // 0.5.13 manhunt: bounded slice (<= 2 war hunters + 1 ally hunter per tick)
        updateTransports(dt);
        tms.support += qpcMs(t0, qpcNow());
    }
    {
        const long long t0 = qpcNow();
        updateAircraft(dt);
        tms.aircraft += qpcMs(t0, qpcNow());
    }

    // Auto-pursuit runs at 1 Hz in the pursuit/stalemate unit below (sched == PP_PURSUIT), so its flags are fresh
    // for the stalemate push in the same tick. 0.5.13 perf: the unit runs in its own scheduled tick.
    if (sched == PP_PURSUIT) {
        const long long t0 = qpcNow();
        if (g_pursue) {
            g_pursueTimer = 0.0;
            pursuitPass(dt);
            tms.pursuit = qpcMs(t0, qpcNow());
        }
        // Stalemate: no deaths for 15 s and less than a 5% drop in total HP over that window, at most one push
        // every 12 s. 0.5.13 perf: this block runs on the same scheduled ticks as before it did (both were 1 s,
        // both timers start at 0 in startWar), so the push still saw this tick's pursuit flags.
        if (g_stalemateTimer >= 1.0) {
            const long long stT0 = qpcNow();
            g_stalemateTimer = 0.0;
            releaseRecruitsBeyond(1.5f);
            const long long relT0 = qpcNow();
            relocatePass();
            const double relMs = qpcMs(relT0, qpcNow());
            tms.relocate += relMs;
            // 0.5.3: follow-mode catch-up every 2 s; only the count goes to telemetry, no log line per pass.
            g_catchUpTimer += 1.0;
            if (g_catchUpTimer >= 2.0) {
                g_catchUpTimer = 0.0;
                catchUpPass();
            }
            maybeRefreshTransportPlaces();
            const float hp = totalHp();
            if (g_stalemateHp < 0.f || g_deaths != g_stalemateDeaths) {
                g_stalemateDeaths = g_deaths;
                g_stalemateHp = hp;
            }
            const double sinceDeath = g_elapsed - g_lastDeathTime;
            const double sincePush = g_lastPushTime < 0.0 ? 1e9 : g_elapsed - g_lastPushTime;
            const bool hpStalled = g_stalemateHp > 0.f && (g_stalemateHp - hp) < 0.05f * g_stalemateHp;
            if (sinceDeath >= 15.0 && sincePush >= 12.0 && hpStalled) {
                stalematePush();
                g_stalemateDeaths = g_deaths;
                g_stalemateHp = hp;
            }
            const double stBlockMs = qpcMs(stT0, qpcNow());
            tms.stalemate += stBlockMs > relMs ? stBlockMs - relMs : 0.0;
        }
    }

    {
        const long long t0 = qpcNow();
        if (g_spawnFailed && g_fighters.empty()) {
            g_spawnFailed = false;
            const bool noSafe = g_spawnNoSafe.exchange(false);
            stopWar(noSafe ? "Ped War: no safe place to spawn peds here."
                           : "Ped War: no peds could be spawned here.");
            return;
        }
        updateStatusEnd(dt);
        tms.support += qpcMs(t0, qpcNow());
    }

    // 0.5.13 perf: slow-tick line: the tick's total and section times when this tick took at least 5 ms, at most one
    // line every 10 s (g_elapsed is war time, so the window restarts with each war).
    const double tickMs = qpcMs(tickStart, qpcNow());
    if (tickMs >= 5.0 && g_elapsed - g_perfLogAt >= 10.0) {
        g_perfLogAt = g_elapsed;
        logf(KEROSENE_LOG_INFO,
             "tick %.1f ms: fighters=%.1f ammo=%.1f hostile=%.1f pursuit=%.1f relocate=%.1f truce=%.1f wanted=%.1f "
             "recruit=%.1f retarget=%.1f antiair=%.1f telemetry=%.1f",
             tickMs, tms.fighters, tms.ammo, tms.hostile, tms.pursuit, tms.relocate, tms.truce, tms.wanted, tms.recruit,
             tms.retarget, tms.antiair, tms.telemetry);
    }

    // 0.5.13-dev perf spread: unconditional 10 s war-time summary (bounded single line): tick count, average and
    // worst tick ms, average ms per section (all sections, including the ones the slow-tick line does not show),
    // ped_info calls per tick (average and worst, all UI-fiber call sites) and live peds / vehicles / bodies.
    {
        WarPerfAcc& pa = g_perfAcc;
        pa.ticks += 1;
        pa.tickSum += tickMs;
        if (tickMs > pa.tickMax) pa.tickMax = tickMs;
        pa.poll += tms.fighters;
        pa.truce += tms.truce;
        pa.wanted += tms.wanted;
        pa.recruit += tms.recruit;
        pa.retarget += tms.retarget;
        pa.antiair += tms.antiair;
        pa.pursuit += tms.pursuit;
        pa.relocate += tms.relocate;
        pa.stalemate += tms.stalemate;
        pa.aircraft += tms.aircraft;
        pa.waves += tms.waves;
        pa.support += tms.support;
        pa.ammo += tms.ammo;
        pa.hostile += tms.hostile;
        pa.telemetry += tms.telemetry;
        pa.pedCalls += g_pedInfoTickCalls;
        if (g_pedInfoTickCalls > pa.pedMax) pa.pedMax = g_pedInfoTickCalls;
        if (g_elapsed - g_perfSumAt >= 10.0) {
            g_perfSumAt = g_elapsed;
            const double inv = pa.ticks > 0 ? 1.0 / double(pa.ticks) : 0.0;
            int livePeds = 0, bodies = 0;
            for (const Fighter& f : g_fighters) {
                if (f.despawned) continue;
                if (f.alive) ++livePeds; else ++bodies;
            }
            int vehicles = 0;
            for (const CarRun& c : g_cars)
                if (c.state != CAR_EMPTY) ++vehicles;
            vehicles += int(g_aircraft.size() + g_transports.size());
            logf(KEROSENE_LOG_INFO,
                 "warperf t=%.0f s: ticks=%d tick avg=%.2f max=%.2f ms; poll=%.2f truce=%.2f wanted=%.2f "
                 "recruit=%.2f retarget=%.2f antiair=%.2f pursuit=%.2f relocate=%.2f stalemate=%.2f aircraft=%.2f "
                 "waves=%.2f support=%.2f ammo=%.2f hostile=%.2f telemetry=%.2f; ped_info avg=%.1f max=%d; "
                 "live peds=%d vehicles=%d bodies=%d",
                 g_elapsed, pa.ticks, pa.tickSum * inv, pa.tickMax, pa.poll * inv, pa.truce * inv, pa.wanted * inv,
                 pa.recruit * inv, pa.retarget * inv, pa.antiair * inv, pa.pursuit * inv, pa.relocate * inv,
                 pa.stalemate * inv, pa.aircraft * inv, pa.waves * inv, pa.support * inv, pa.ammo * inv,
                 pa.hostile * inv, pa.telemetry * inv, double(pa.pedCalls) * inv, pa.pedMax, livePeds, vehicles,
                 bodies);
            pa.reset();
        }
    }
}

// ---- menu text ----------------------------------------------------------------------------------
void KEROSENE_CALL statusText(void*, char* out, uint32_t capacity) {
    char line[128];
    if (!g_world) {
        std::snprintf(line, sizeof line, "Needs Kerosene with World API (addon API 1.2)");
    } else if (!g_warActive) {
        std::snprintf(line, sizeof line, "No war. %s, %d faction%s, %d m.", g_intensity == 0 ? "Skirmish" :
                      (g_intensity == 1 ? "Brawl" : "Warzone"), g_factionCount, g_factionCount == 1 ? "" : "s",
                      g_radius);
    } else {
        std::snprintf(line, sizeof line, "War: %d alive, %d dead, %d s, %d side%s.", totalAlive(), g_deaths,
                      int(g_elapsed), aliveGroups(), aliveGroups() == 1 ? "" : "s");
    }
    std::snprintf(out, capacity, "%s", line);
}

void KEROSENE_CALL missingWorldText(void*, char* out, uint32_t capacity) {
    std::snprintf(out, capacity, "%s", "Needs Kerosene with World API (addon API 1.2)");
}

// 0.5.5 finite ammo: shown instead of the toggle when the running Kerosene has no ped_ammo_set.
void KEROSENE_CALL ammoInfoText(void*, char* out, uint32_t capacity) {
    if (g_finiteAmmo)
        std::snprintf(out, capacity, "%s", "Finite Ammo is on but unavailable: this Kerosene has no ped_ammo_set (ABI 1.3)");
    else
        std::snprintf(out, capacity, "%s", "Needs Kerosene with ped_ammo_set (ABI 1.3)");
}

void KEROSENE_CALL carInfoText(void*, char* out, uint32_t capacity) {
    std::snprintf(out, capacity, "%s", "Needs Kerosene with vehicle World API");
}

void KEROSENE_CALL coverInfoText(void*, char* out, uint32_t capacity) {
    std::snprintf(out, capacity, "%s", "Needs newer Kerosene");
}

void KEROSENE_CALL transportInfoText(void*, char* out, uint32_t capacity) {
    std::snprintf(out, capacity, "%s", "Needs newer Kerosene");
}

void KEROSENE_CALL capText(void*, char* out, uint32_t capacity) {
    const int limit = worldPedLimit();
    const int eff = g_warActive && g_effectiveCap > 0 ? g_effectiveCap : std::min(g_maxTotal, limit);
    std::snprintf(out, capacity, "%d peds (Kerosene limit %d)", eff, limit);
}

// ---- menu callbacks -----------------------------------------------------------------------------
void KEROSENE_CALL onStartStop(void*) {
    if (!g_world) return;
    if (g_warActive) {
        // 0.5.3: the start/stop toggle and Clean Now share one stop path, reason text and summary (W5/W6 printed
        // "War stopped." without the cleanup confirmation).
        stopWar("War stopped; everything cleaned up.");
        return;
    }
    startWar();
}

void KEROSENE_CALL onCleanNow(void*) {
    endAllyAssist("clean up now");  // 0.5.13 ally assist
    if (g_warActive) {
        stopWar("War stopped; everything cleaned up.");
        return;
    }
    int blips = 0;
    for (Fighter& f : g_fighters) {
        if (f.blip > 0) ++blips;
        removeBlip(f);
    }
    // 0.5.6 police truce: defensive - an idle Clean Now must never hand adopted truce police to cleanupNow.
    g_truceActive = false;
    releaseAllTrucePolice("cleanup", false);
    releaseAllWantedCops("cleanup", false);  // 0.5.8: ped_release, entries kept despawned (never despawned here)
    for (Fighter& f : g_fighters) f.holdout = false;
    std::vector<Fighter> leftovers;
    leftovers.swap(g_fighters);
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        for (Fighter& f : g_pending) leftovers.push_back(f);
        g_pending.clear();
    }
    int peds = 0;
    for (const Fighter& f : leftovers)
        if (handleValid(f.h) && !f.despawned) ++peds;
    const int sides = resetPlayerRelations();
    int carBlips = 0;
    const int cars = cleanupCars(&carBlips);
    blips += carBlips;
    int airBlips = 0;
    const int aircraft = cleanupAircraft(&airBlips);
    blips += airBlips;
    const int transportVeh = cleanupTransports();
    // 0.5.7 moving war: tracked skirmish cars, unconverted crew and queued spawns, before the fighter cleanup.
    const MovingCleanup movingCleanup = releaseMovingSkirmishes("cleanup");
    cleanupNow(leftovers);
    logf(KEROSENE_LOG_INFO, "cleanup removed %d peds, %d cars, %d aircraft, %d blips, %d sides reset", peds,
         cars + movingCleanup.vehicles, aircraft, blips + movingCleanup.blips, sides);
    logf(KEROSENE_LOG_INFO, "cleanup also removed %d transport vehicle(s)", transportVeh);
    note("Ped War: cleanup done.");
}

void KEROSENE_CALL onIntensity(void*, int32_t value) { g_intensity = clampInt(value, 0, 2); }
void KEROSENE_CALL onRadius(void*, int32_t value) { g_radius = clampInt(value, 50, 300); }
void KEROSENE_CALL onZoneMode(void*, int32_t value) { g_zoneMode = clampInt(value, 0, 1); }
void KEROSENE_CALL onEndCondition(void*, int32_t value) { g_endCondition = clampInt(value, 0, 2); }
void KEROSENE_CALL onDuration(void*, int32_t value) { g_duration = clampInt(value, 60, 600); }
void KEROSENE_CALL onFormation(void*, int32_t value) { g_formation = clampInt(value, 0, 2); }
void KEROSENE_CALL onFactionCount(void*, int32_t value) { g_factionCount = clampInt(value, 2, 4); }
void KEROSENE_CALL onUseLocals(void*, int32_t value) { g_useLocals = value ? 1 : 0; }
// Per-faction gender (pw-female lane). A slot's setting applies to whichever type lands in it; the "All
// factions" shortcut is a global that, when switched, overwrites all four slot values.
void KEROSENE_CALL onFactionGender0(void*, int32_t value) { g_factionGender[0] = clampInt(value, 0, 2); }
void KEROSENE_CALL onFactionGender1(void*, int32_t value) { g_factionGender[1] = clampInt(value, 0, 2); }
void KEROSENE_CALL onFactionGender2(void*, int32_t value) { g_factionGender[2] = clampInt(value, 0, 2); }
void KEROSENE_CALL onFactionGender3(void*, int32_t value) { g_factionGender[3] = clampInt(value, 0, 2); }
void KEROSENE_CALL onAllFactionsGender(void*, int32_t value) {
    g_allFactionsGender = clampInt(value, 0, 2);
    for (int i = 0; i < kMaxFactions; ++i) g_factionGender[i] = g_allFactionsGender;
}
void KEROSENE_CALL onAmbientRecruits(void*, int32_t value) { g_ambientRecruits = clampInt(value, 0, 24); }
void KEROSENE_CALL onRecruitRadius(void*, int32_t value) { g_recruitRadius = clampInt(value, 50, 300); }
// 0.5.6 police truce rows (snapshotted in startWar, so changes take effect next war).
void KEROSENE_CALL onPoliceTruce(void*, int32_t value) { g_policeTruce = value ? 1 : 0; }
void KEROSENE_CALL onPoliceNeeded(void*, int32_t value) { g_policeNeededIdx = clampInt(value, 0, 4); }
void KEROSENE_CALL onTruceHoldouts(void*, int32_t value) { g_truceHoldoutIdx = clampInt(value, 0, 3); }
void KEROSENE_CALL onTruceArea(void*, int32_t value) { g_truceAreaIdx = clampInt(value, 0, 3); }
void KEROSENE_CALL onManhunt(void*, int32_t value);
// 0.5.7 moving war rows (snapshotted in startWar, so changes take effect next war).
void KEROSENE_CALL onMovingWar(void*, int32_t value) { g_movingWar = value ? 1 : 0; }
void KEROSENE_CALL onMovingSpacing(void*, int32_t value) { g_movingSpacingIdx = clampInt(value, 0, 2); }
void KEROSENE_CALL onMovingLead(void*, int32_t value) { g_movingLeadIdx = clampInt(value, 0, 2); }
// 0.5.8 wanted backup + vehicle busters rows (snapshotted in startWar, so changes take effect next war).
void KEROSENE_CALL onWantedBackup(void*, int32_t value) { g_wantedBackup = value ? 1 : 0; }
void KEROSENE_CALL onBackupRadius(void*, int32_t value) { g_backupRadiusIdx = clampInt(value, 0, 2); }
void KEROSENE_CALL onBusters(void*, int32_t value) { g_bustersIdx = clampInt(value, 0, 2); }
void KEROSENE_CALL onAaGangs(void*, int32_t value) { g_aaGangs = value ? 1 : 0; }
// 0.5.5 finite ammo rows. 0.5.5 review (M2): the settings are frozen for a war (snapshot in startWar), so
// changing Finite Ammo, Ammo per Fighter or When Empty mid-war takes effect next war; nothing in a running war
// reads these live values.
void KEROSENE_CALL onFiniteAmmo(void*, int32_t value) {
    g_finiteAmmo = value ? 1 : 0;
    if (g_finiteAmmo) {
        if (!hasAmmoSet())
            logAmmoUnavailableOnce();
    }
}
void KEROSENE_CALL onAmmoBudget(void*, int32_t value) { g_ammoBudgetIdx = clampInt(value, 0, 3); }
void KEROSENE_CALL onAmmoEmpty(void*, int32_t value) { g_ammoEmpty = clampInt(value, 0, 2); }
void KEROSENE_CALL onAnimals(void*, int32_t value) { g_includeAnimals = value ? 1 : 0; }
void KEROSENE_CALL onCombatStyle(void*, int32_t value) {
    g_combatStyle = clampInt(value, 0, 2);
    g_styleDirty = true;
    if (g_warActive) noteCoverStyleHint();
}
void KEROSENE_CALL onSpawnCover(void*, int32_t value) {
    g_spawnCover = value ? 1 : 0;
    if (g_warActive) noteCoverStyleHint();
}
void KEROSENE_CALL onWaves(void*, int32_t value) { g_waves = value ? 1 : 0; }
void KEROSENE_CALL onWaveInterval(void*, int32_t value) { g_waveInterval = clampInt(value, 20, 120); }
void KEROSENE_CALL onWaveSize(void*, int32_t value) { g_waveSize = clampInt(value, 1, 8); }
void KEROSENE_CALL onMaxAliveWave(void*, int32_t value) { g_maxAliveWave = clampInt(value, 4, 40); }
void KEROSENE_CALL onMaxTotal(void*, int32_t value) { g_maxTotal = clampInt(value, KEROSENE_WORLD_PEDS_MIN, KEROSENE_WORLD_PEDS_MAX); }
void KEROSENE_CALL onCarWaves(void*, int32_t value) { g_carWaves = value ? 1 : 0; }
void KEROSENE_CALL onCarInterval(void*, int32_t value) { g_carInterval = clampInt(value, 30, 180); }
void KEROSENE_CALL onCarsPerWave(void*, int32_t value) { g_carsPerWave = clampInt(value, 1, 3); }
void KEROSENE_CALL onCrewPerCar(void*, int32_t value) { g_crewPerCar = clampInt(value, 2, 4); }
void KEROSENE_CALL onTrBoats(void*, int32_t value) { g_trBoatWaves = value ? 1 : 0; }
void KEROSENE_CALL onTrDrops(void*, int32_t value) { g_trDropWaves = value ? 1 : 0; }
void KEROSENE_CALL onTrPlanes(void*, int32_t value) { g_trPlaneWaves = value ? 1 : 0; }
void KEROSENE_CALL onTrTrains(void*, int32_t) {
    // Saved value is ignored: trains are disabled in this game build (unsafe native).
    g_trTrainWaves = 0;
}
void KEROSENE_CALL onTrMode(void*, int32_t value) { g_trMode = clampInt(value, 0, 2); }
void KEROSENE_CALL onMaxCarsAlive(void*, int32_t value) { g_maxCarsAlive = clampInt(value, 1, 6); }
void KEROSENE_CALL onPoliceCars(void*, int32_t value) { g_policeCars = value ? 1 : 0; }
void KEROSENE_CALL onEscalation(void*, int32_t value) {
    g_escalation = value ? 1 : 0;
    if (!g_escalation) {
        g_escTier = -1;
        g_escTierLogged = -1;
    }
}
void KEROSENE_CALL onEscStep(void*, int32_t value) { g_escStepMin = clampInt(value, 1, 10); }
void KEROSENE_CALL onEscMaxTier(void*, int32_t value) {
    g_escMaxTier = clampInt(value, 1, 4);
    if (g_escStartTier > g_escMaxTier) g_escStartTier = g_escMaxTier;
}
void KEROSENE_CALL onEscStartTier(void*, int32_t value) {
    g_escStartTier = clampInt(value, 0, std::min(2, g_escMaxTier));
}
void KEROSENE_CALL onEscUpgrade(void*, int32_t value) { g_escUpgrade = value ? 1 : 0; }
void KEROSENE_CALL onEscAircraft(void*, int32_t value) { g_escAircraft = value ? 1 : 0; }
void KEROSENE_CALL onEscMaxAir(void*, int32_t value) { g_escMaxAir = clampInt(value, 1, 2); }
void KEROSENE_CALL onEscAirMode(void*, int32_t value) { g_escAirMode = clampInt(value, 0, 1); }
void KEROSENE_CALL onPursue(void*, int32_t value) { g_pursue = value ? 1 : 0; }
void KEROSENE_CALL onEngageRange(void*, int32_t value) { g_engageRange = clampInt(value, 20, 120); }
void KEROSENE_CALL onPursuitMode(void*, int32_t value) { g_pursuitMode = clampInt(value, 0, 1); }
void KEROSENE_CALL onRole(void*, int32_t value) {
    g_role = clampInt(value, 0, 2);
    if (g_warActive) {
        // 0.5.13: re-apply at once and re-target right away so orders on the player are replaced (hold order if
        // the fighter has no other target) instead of lingering from the previous role.
        applyPlayerRelations();
        retargetAll();
        g_retargetTimer = 0.0;
    } else {
        g_retargetTimer = 3.0;  // apply the new role on the next tick
    }
}
void KEROSENE_CALL onKeepWanted(void*, int32_t value) { g_keepWanted = value ? 1 : 0; }
void KEROSENE_CALL onBlips(void*, int32_t value) {
    g_blips = value ? 1 : 0;
    if (!g_world) return;
    for (Fighter& f : g_fighters) {
        if (!f.alive) continue;
        if (g_blips) attachBlip(f);
        else removeBlip(f);
    }
}

void KEROSENE_CALL onEffectsOff(void*, const KeroEventV1* event) {
    if (event && event->type == KEROSENE_EVENT_EFFECTS_OFF) stopWar("War stopped: effects off.");
}

// ---- init ---------------------------------------------------------------------------------------
const char* const kIntensityOptions[] = {"Skirmish (4 v 4)", "Brawl (8 v 8)", "Warzone (12 v 12)"};
const char* const kZoneOptions[] = {"Fixed at start", "Follow player"};
const char* const kEndOptions[] = {"Timer", "Last standing", "Endless"};
const char* const kFormationOptions[] = {"Gangs", "Gangs vs Police", "Random"};
const char* const kGenderOptions[] = {"Mixed", "Female only", "Male only"};
const char* const kCombatOptions[] = {"Assault", "Stand", "Cover"};
const char* const kRoleOptions[] = {"Watching", "Join faction A", "Target"};
const char* const kPursuitOptions[] = {"Squad", "Individual"};
const char* const kAirModeOptions[] = {"Circle & shoot", "Land & rappel"};
const char* const kTrModeOptions[] = {"Auto", "Cars only", "Mixed"};
// 0.5.5 finite ammo option lists (counts passed to add_list must match these sizes: 4 and 3).
const char* const kAmmoBudgetOptions[] = {"60 rounds", "120 rounds", "240 rounds", "480 rounds"};
const char* const kAmmoEmptyOptions[] = {"Melee", "Retreat", "Resupply at anchor"};
// 0.5.6 police truce option lists (counts passed to add_list must match these sizes: 5 and 4).
const char* const kPoliceNeededOptions[] = {"1 police", "2 police", "4 police", "6 police", "8 police"};
const char* const kTruceHoldoutOptions[] = {"0%", "10%", "25%", "40%"};
const char* const kTruceAreaOptions[] = {"Warzone only", "100 m", "200 m", "300 m"};  // 0.5.13 truce area
const char* const kMovingSpacingOptions[] = {"15 s", "20 s", "30 s"};
const char* const kMovingLeadOptions[] = {"140 m", "180 m", "220 m"};
const char* const kBackupRadiusOptions[] = {"150 m", "200 m", "250 m"};
const char* const kBusterOptions[] = {"0%", "25%", "50%"};

// ---- 0.5.13 ally assist (player-defence standoff) -------------------------------------------------
// A separate mini-encounter (not a Role, independent of startWar): when law enforcement surrounds the player
// (standoff / pre-engagement, wanted or not), the player calls local NPCs (gang model pools of the plan) who fight
// only ambient law peds around the player. Ambient law peds are NOT adopted and NOT owned: allies are ordered with
// ped_fight(target ped) directly (ped_fight only needs a taskable target). Known limits: the API has no interior
// or aiming signal (the offer uses a distance/ring/hysteresis heuristic), whether the game's law AI reacts to our
// non-law armed NPCs is unverified in game, and the 1 Hz scan + 3 s retarget cost one wide nearby walk + one
// ped_info per officer while active (and only the offer scan while enabled).
int g_allyAssistEnabled = 0;  // default off: fully inert
int g_allyHeatCircle = 0;  // 0.5.13 ABI 1.18: "Keep allies in the search circle" (default OFF; off = old behaviour)
constexpr float kAllySpawnJitterMax = 8.f;  // spawnOne jitterRadius 3..8 m around the anchor
constexpr float kAllySpawnRingMax = 5.f;    // allySpawnJob passes spawnOne maxRadius 5 m around the jittered centre
constexpr float kAllyCircleMargin = 5.f;    // small margin
constexpr float kAllyCircleSpread = kAllySpawnJitterMax + kAllySpawnRingMax + kAllyCircleMargin;  // 18 m
constexpr float kAllyCircleMinDist = 6.f;   // shortest fallback distance from the player when 16 m does not fit
int g_allyAutoOffer = 0;
// default off
int g_allyCountIdx = 1;
// 3 / 5 / 7 / 10 / 15 / 20, default index 1 = 5 allies. The large options are appended after the original three so
// saved index values keep their meaning.
constexpr int kAllyCountOptions[6] = {3, 5, 7, 10, 15, 20};  // mirrored in kAllyCountNames
constexpr int kAllyCountOptionCount = int(sizeof(kAllyCountOptions) / sizeof(kAllyCountOptions[0]));
const char* const kAllyCountNames[] = {"3 allies", "5 allies", "7 allies", "10 allies", "15 allies", "20 allies"};
static_assert(sizeof(kAllyCountNames) / sizeof(kAllyCountNames[0]) == kAllyCountOptionCount,
              "kAllyCountNames must mirror kAllyCountOptions");
// 0.5.13 large calls: staged spawn plan per kAllyCountOptions row. Small groups of at most 3 peds every
// kAllyStageGapS seconds, first group immediately, so no stage is one large burst. The 3/5/7 rows are the original
// stages (1+1+1, 2+2+1, 2+2+3 every 1.5 s). 10: 5 groups of 2 (last at 6.0 s); 15: 3+3+3+2+2+2 (last at 7.5 s);
// 20: 3+3+3+3+2+2+2+2 (last at 10.5 s).
constexpr int kAllyMaxStages = 8;       // planned stages of the largest option (20 allies)
constexpr int kAllyRetryStages = 2;     // bounded extra stages for peds missing after a partial NOT_FOUND
constexpr int kAllyStageArray = kAllyMaxStages + kAllyRetryStages;
constexpr int kAllyStageMaxGroup = 3;   // most peds one spawn job asks for
constexpr double kAllyStageGapS = 1.5;  // gap between spawn stages
constexpr int kAllyVerboseMax = 7;      // calls above this (10/15/20) use the trimmed breadcrumb set
struct AllyStagePlan {
    int stages;
    int sizes[kAllyMaxStages];
};
constexpr AllyStagePlan kAllyStagePlans[kAllyCountOptionCount] = {
    {3, {1, 1, 1, 0, 0, 0, 0, 0}},  // 3 allies: t = 0, 1.5, 3.0 s
    {3, {2, 2, 1, 0, 0, 0, 0, 0}},  // 5 allies: t = 0, 1.5, 3.0 s
    {3, {2, 2, 3, 0, 0, 0, 0, 0}},  // 7 allies: t = 0, 1.5, 3.0 s
    {5, {2, 2, 2, 2, 2, 0, 0, 0}},  // 10 allies: t = 0 .. 6.0 s
    {6, {3, 3, 3, 2, 2, 2, 0, 0}},  // 15 allies: t = 0 .. 7.5 s
    {8, {3, 3, 3, 3, 2, 2, 2, 2}},  // 20 allies: t = 0 .. 10.5 s
};
constexpr int allyStageSum(const AllyStagePlan& p) {
    int s = 0;
    for (int i = 0; i < p.stages && i < kAllyMaxStages; ++i) s += p.sizes[i];
    return s;
}
constexpr bool allyStageTablesOk() {
    for (int i = 0; i < kAllyCountOptionCount; ++i) {
        if (kAllyStagePlans[i].stages < 1 || kAllyStagePlans[i].stages > kAllyMaxStages) return false;
        if (allyStageSum(kAllyStagePlans[i]) != kAllyCountOptions[i]) return false;
        for (int j = 0; j < kAllyMaxStages; ++j) {
            if (kAllyStagePlans[i].sizes[j] < 0 || kAllyStagePlans[i].sizes[j] > kAllyStageMaxGroup) return false;
            if (j >= kAllyStagePlans[i].stages && kAllyStagePlans[i].sizes[j] != 0) return false;
        }
    }
    return true;
}
static_assert(allyStageTablesOk(), "ally stage plans must sum to the ally count options, groups <= 3, no trailing stages");
constexpr float kAllyAssistRadius = 70.f;
constexpr float kAllySpawnDist = 16.f;
constexpr float kAllyEndDist = 90.f;
constexpr double kAllyTimeoutS = 180.0;
constexpr double kAllyCooldownS = 30.0;
constexpr double kAllyRetargetS = 3.0;
constexpr double kAllyNoTargetEndS = 8.0;
constexpr double kAllyOfferHoldS = 4.0;
// 0.5.13 perf (idle ticks): the idle auto-offer scan takes a peds_near(_wide) snapshot (~5 ms in game); one scan
// every 10 s instead of 1 Hz caps that idle cost. The active-encounter rescan stays at 1 Hz (allyAssistPass).
constexpr double kAllyOfferScanEvery = 10.0;
constexpr double kAllyDriveOffS = 3.0;
KeroHotkey g_allyHotkey = 0;
struct AllyTarget { KeroHandle h; KeroVec3 pos; };
constexpr int kAllyModelsMax = 8;
struct AllySpawnCtx {
    // 0.5.13 review low 1: own copy of the model names (the plan's pointer can be rebuilt by a war start).
    char modelNames[kAllyModelsMax][48];
    int modelCount = 0;
    int planType = FT_GANG;
    int planIdx = 0;
    KeroVec3 anchor;
    KeroVec3 anchors[kMaxFactions];
    unsigned epoch = 0;
    SpawnSide ss;
    int count = 0;
    unsigned gen = 0;
    // 0.5.13 ABI 1.18: search circle snapshot of this stage (valid when the player was inside a readable circle).
    bool areaValid = false;
    float areaCx = 0.f, areaCy = 0.f, areaR = 0.f;
};
struct AllySpawnResult {
    std::vector<Fighter> fs;
    int asked = 0;
    unsigned gen = 0;
    bool areaValid = false;
    float areaCx = 0.f, areaCy = 0.f, areaR = 0.f;
    bool noSafe = false;  // the host returned KEROSENE_NOT_FOUND: no safe place to spawn the rest of this stage
};
struct AllyCleanCtx {
    std::vector<KeroHandle> handles;
    std::vector<int> finite;
};
std::mutex g_allyQMutex;
std::deque<AllySpawnResult> g_allySpawnedQ;
bool g_allyRoomWarned = false;
bool g_allyNoSafeNoted = false;
bool g_allyNoSafeSeen = false;  // a stage answered NOT_FOUND this encounter (kept: a call retries before it ends)
double g_allyPollTimer = 0.0;
bool g_allyActive = false;
uint32_t g_allySide = 0;
int g_allyPlanIdx = 0;
int g_allyPlanned = 0;
int g_allyStages[kAllyStageArray] = {};
int g_allyStageTotal = 0;  // stages queued for this encounter (plan + bounded retry stages), <= kAllyStageArray
int g_allyStage = 0;
int g_allyRetryStagesLeft = 0;  // bounded retry stages left for peds missing after a partial NOT_FOUND
double g_allyStartAt = 0.0, g_allyStageTimer = 0.0, g_allyScanTimer = 0.0, g_allyRetargetTimer = 0.0;
double g_allyNoTargetSince = 0.0, g_allyVehSec = 0.0, g_allyCooldownUntil = 0.0;
KeroVec3 g_allyStartPos{};
std::vector<AllyTarget> g_allyTargets;
int g_allyCalls = 0, g_allySpawned = 0, g_allyShort = 0, g_allyLawSeen = 0, g_allyEnds = 0, g_allyEngaged = 0;
// auto-offer heuristic state
double g_allyOfferTimer = 0.0, g_allyOfferHold = 0.0, g_allyOfferOkAt = 0.0, g_allyOfferLogAt = -1e9;
double g_allyHeatPollTimer = 0.0;  // 0.5.13 ABI 1.18 warm-up poll (~2 s) while the toggle is on
int g_allySpawnInCircle = 0, g_allySpawnOutCircle = 0;  // per encounter: actual spawn positions in / out of the circle
bool g_allyOffered = false;
int g_allyOffers = 0;

int allySelectedCount() { return kAllyCountOptions[clampInt(g_allyCountIdx, 0, kAllyCountOptionCount - 1)]; }
bool hasOwnSideApi() { return g_api && KEROSENE_API_HAS(g_api, side_create) && g_api->side_create != nullptr; }
void writeAllyPlayerRelation(int level, bool pairNeutral) {
    if (!g_allySide || !g_api) return;
    if (KEROSENE_API_HAS(g_api, player_side_relation_ex) && g_api->player_side_relation_ex) {
        g_api->player_side_relation_ex(g_api->context, g_allySide, level,
                                       pairNeutral ? KEROSENE_REL_NEUTRAL : level);
        return;
    }
    if (KEROSENE_API_HAS(g_api, player_side_relation) && g_api->player_side_relation)
        g_api->player_side_relation(g_api->context, g_allySide, level);
}
void applyAllyRelations() {
    if (!g_allySide || !g_api) return;
    writeAllyPlayerRelation(KEROSENE_REL_COMPANION, true);  // player->ally NEUTRAL: player can still shoot them
    if (!(KEROSENE_API_HAS(g_api, side_relation) && g_api->side_relation)) return;
    for (int i = 0; i < kOwnedSideCount; ++i) {
        const uint32_t s = ownedSide(i);
        if (!s || s == g_allySide) continue;
        // HATE to every law side (police pseudo-faction and law war factions); NEUTRAL to gangs, locals, holdouts.
        const bool law = (i == kPoliceFaction) ||
                         (i < kSideCount && i < g_planCount && g_plans[i].type == FT_LAW);
        g_api->side_relation(g_api->context, g_allySide, s, law ? KEROSENE_REL_HATE : KEROSENE_REL_NEUTRAL);
    }
}
void resetAllyRelations() {
    if (!g_allySide || !g_api) return;
    writeAllyPlayerRelation(KEROSENE_REL_NEUTRAL, true);  // both directions NEUTRAL
    if (KEROSENE_API_HAS(g_api, side_relation) && g_api->side_relation) {
        for (int i = 0; i < kOwnedSideCount; ++i) {
            const uint32_t s = ownedSide(i);
            if (s && s != g_allySide) g_api->side_relation(g_api->context, g_allySide, s, KEROSENE_REL_NEUTRAL);
        }
    }
}
void allySpawnJob(void* user) {
    AllySpawnCtx* ctx = static_cast<AllySpawnCtx*>(user);
    if (!ctx) return;
    const char* names[kAllyModelsMax] = {};
    for (int i = 0; i < ctx->modelCount && i < kAllyModelsMax; ++i) names[i] = ctx->modelNames[i];
    FactionPlan plan{};
    plan.type = ctx->planType;
    plan.models = names;
    plan.modelCount = ctx->modelCount;
    std::vector<Fighter> out;
    bool noSafe = false;
    bool notActive = false;  // addon deactivated mid-spawn: drop this batch without queueing or counting it
    if (plan.modelCount > 0) {
        for (int i = 0; i < ctx->count; ++i) {
            SpawnSide ss = ctx->ss;
            ss.allyIndex = i;  // breadcrumb tag; playerPos was snapshotted on the UI side
            const int32_t rc = spawnOne(plan, i, ctx->planIdx, ctx->anchor, 1.f, 5.f, ctx->anchors, ctx->epoch,
                                        false, ss, out);
            if (rc == KEROSENE_NOT_FOUND) {
                noSafe = true;
                break;
            }
            if (rc == KEROSENE_LIMIT) break;
            if (rc == KEROSENE_NOT_ACTIVE) {
                notActive = true;
                break;
            }
        }
    }
    // 0.5.13 review M3: a spawn that returns after its encounter ended (or shutdown) is despawned on the worker
    // and never queued, so no orphaned ped survives the encounter. The same holds when the addon went inactive
    // mid-batch: the batch is dropped and its full in-flight count returned, so the counters stay exact.
    if (notActive || ctx->gen != g_allyGen.load()) {
        for (const Fighter& f : out) {
            if (!handleValid(f.h)) continue;
            if (f.ammoFinite) restoreGameAmmo(f.h);
            g_api->despawn(g_api->context, f.h);
        }
        g_allyInFlight.fetch_sub(ctx->count);
        delete ctx;
        return;
    }
    {
        std::lock_guard<std::mutex> lock(g_allyQMutex);
        AllySpawnResult r;
        r.fs.swap(out);
        r.asked = ctx->count;
        r.gen = ctx->gen;
        r.areaValid = ctx->areaValid;
        r.areaCx = ctx->areaCx;
        r.areaCy = ctx->areaCy;
        r.areaR = ctx->areaR;
        r.noSafe = noSafe;
        g_allySpawnedQ.push_back(std::move(r));
    }
    delete ctx;
}
void allyCleanupJob(void* user) {
    AllyCleanCtx* ctx = static_cast<AllyCleanCtx*>(user);
    if (!ctx) return;
    for (size_t i = 0; i < ctx->handles.size(); ++i) {
        if (!handleValid(ctx->handles[i])) continue;
        if (i < ctx->finite.size() && ctx->finite[i]) restoreGameAmmo(ctx->handles[i]);
        g_api->despawn(g_api->context, ctx->handles[i]);
    }
    delete ctx;
}
void allyQueueCleanup(const std::vector<KeroHandle>& hs, const std::vector<int>& fin) {
    if (hs.empty() || !g_api) return;
    AllyCleanCtx* c = new AllyCleanCtx;
    c->handles = hs;
    c->finite = fin;
    if (g_api->post_job(g_api->context, "Ped War: ally cleanup", allyCleanupJob, c) != KEROSENE_OK) {
        for (size_t i = 0; i < c->handles.size(); ++i) {
            if (!handleValid(c->handles[i])) continue;
            if (i < c->finite.size() && c->finite[i]) restoreGameAmmo(c->handles[i]);
            g_api->despawn(g_api->context, c->handles[i]);
        }
        delete c;
    }
}
bool allyPlayerPos(KeroVec3& at) {
    if (!g_api) return false;
    return g_api->player_pos(g_api->context, &at) == KEROSENE_OK;
}
// 0.5.13 perf (idle ticks): the old allyScanLaw did the one peds_near(_wide) call and then up to 64 ped_info calls
// in the same tick, which put 5-10 ms on a single idle frame whenever the nearby list was long. The scan is now a
// job: peds_near(_wide) fills the candidate list once (allyScanBegin), then the per-candidate loop examines at most
// kAllyScanInfoPerTick candidates per tick (allyScanStep, each at most one ped_info) from allyAssistPass. `out` is
// only consumed once the scan is complete, so the previous target list stays in use while a new one builds.
// The list is nearest first and holds every kind of ped, so a short one fills up with civilians and fighters before any
// police further out; the longer list is still examined a few candidates per tick.
constexpr int kAllyScanCap = 192;
constexpr int kAllyScanOneShot = 64;  // candidates examined at once when an ally call starts (nearest first)
constexpr int kAllyScanInfoPerTick = 6;
constexpr int kAllyOfferProbePerTick = 1;  // ped_targets_player checks per tick for the auto-offer heuristic
struct AllyScan {
    bool active = false;  // candidate loop still running
    KeroHandle list[kAllyScanCap] = {};
    uint32_t count = 0;
    uint32_t cursor = 0;
    std::vector<AllyTarget> out;  // law targets found so far (complete when active turns false)
    void reset() {
        active = false;
        count = 0;
        cursor = 0;
        for (int i = 0; i < kAllyScanCap; ++i) list[i] = KEROSENE_HANDLE_NONE;
        out.clear();
    }
};
// Starts a scan: clears the job, then the one peds_near(_wide) call. Returns true when no candidate needs examining
// (out stays empty and the scan is already complete).
bool allyScanBegin(AllyScan& s, const KeroVec3& centre, float radius = kAllyAssistRadius) {
    s.reset();
    if (!g_api || !hasWorld(g_api)) return true;
    const uint32_t cap = uint32_t(kAllyScanCap);
    uint32_t n = 0;
    if (KEROSENE_API_HAS(g_api, peds_near_wide) && g_api->peds_near_wide)
        n = g_api->peds_near_wide(g_api->context, centre, radius, s.list, cap);
    else
        n = g_api->peds_near(g_api->context, centre, radius, s.list, cap);
    s.count = n < cap ? n : cap;
    s.cursor = 0;
    s.active = s.count > 0;
    return !s.active;
}
// Examines at most `budget` candidates (each at most one ped_info). Returns true when the scan is complete.
bool allyScanStep(AllyScan& s, int budget) {
    if (!s.active) return true;
    int examined = 0;
    while (s.cursor < s.count && examined < budget) {
        const KeroHandle h = s.list[s.cursor++];
        ++examined;
        if (!handleValid(h) || isOurPed(h)) continue;
        KeroPedInfoV1 info{};
        info.size = sizeof info;
        if (hostPedInfo(h, &info) != KEROSENE_OK || !info.alive) continue;
        if (info.flags & (KEROSENE_PEDFLAG_PLAYER | KEROSENE_PEDFLAG_BODYGUARD)) continue;
        if (!isLawPed(info)) continue;
        s.out.push_back({h, info.pos});
    }
    if (s.cursor >= s.count) s.active = false;
    return !s.active;
}
// Scans ambient law peds around centre: not ours, not player/bodyguard. Never adopts them.
// One-shot form (ally call start only): the nearest kAllyScanOneShot candidates are examined in the calling tick.
int allyScanLaw(const KeroVec3& centre, std::vector<AllyTarget>& out) {
    out.clear();
    AllyScan s;
    if (allyScanBegin(s, centre)) return 0;
    allyScanStep(s, kAllyScanOneShot);
    out.swap(s.out);
    return int(out.size());
}
// Auto-offer heuristic (no interior/aiming signal): >=3 law peds, 3 of 4 quadrants occupied, mean distance 8-60 m,
// at most a quarter of the checked ones already targeting the player (pre-engagement), held 4 s. Offer only, never
// auto-spawns.
// 0.5.13 perf (idle ticks): the offer evaluation is a three-stage job stepped from allyAssistPass: 0 = waiting for
// the kAllyOfferScanEvery trigger, 1 = scanning candidates (kAllyScanInfoPerTick per tick), 2 = ped_targets_player
// checks (kAllyOfferProbePerTick per tick, up to 6 checked).
AllyScan g_offerScan;
AllyScan g_activeScan;  // 0.5.13 perf (idle ticks): incremental 1 Hz scan while an ally encounter is active
int g_offerStage = 0;
KeroVec3 g_offerPos{};
int g_offerCursor = 0, g_offerChecked = 0, g_offerAiming = 0;
void finishAllyOffer(bool ok, int n) {
    g_offerStage = 0;
    g_offerScan.reset();
    if (!ok) {
        g_allyOfferHold = 0.0;
        g_allyOfferOkAt = 0.0;
        g_allyOffered = false;
        return;
    }
    if (g_allyOffered) return;
    // 0.5.13 perf (idle ticks): the hold is wall time since the first passing scan, not a count of scans, so the
    // kAllyOfferScanEvery cadence does not stretch the 4 s hold proportionally (same rule, same threshold).
    if (g_allyOfferOkAt <= 0.0) g_allyOfferOkAt = g_allyNow;
    // confirm just after the hold, not a full idle interval later
    g_allyOfferTimer = kAllyOfferScanEvery - kAllyOfferHoldS - 0.1;
    g_allyOfferHold = g_allyNow - g_allyOfferOkAt;
    if (g_allyOfferHold >= kAllyOfferHoldS) {
        g_allyOffered = true;
        ++g_allyOffers;
        note("Ped War: law is surrounding you - locals are ready to help (press the Call local allies hotkey or use Ally assist menu).");
        if (g_allyNow - g_allyOfferLogAt >= 10.0) {
            g_allyOfferLogAt = g_allyNow;
            logf(KEROSENE_LOG_INFO, "ally: offer (law %d within %.0f m, 3+ quadrants, pre-engagement; wanted %d)", n,
                 double(kAllyAssistRadius), g_wantedSnap.wanted);
        }
    }
}
void allyOfferPass(double dt, IdleTickMs* ms) {
    if (!g_allyAutoOffer || g_allyActive || (g_backupEpisode && g_warWantedBackup) || g_truceActive ||
        (g_warMoving && g_movingRolling) || g_allyNow < g_allyCooldownUntil) {
        g_allyOfferHold = 0.0;
        g_allyOfferOkAt = 0.0;
        g_offerStage = 0;
        g_offerScan.reset();
        return;
    }
    if (g_offerStage == 0) {
        g_allyOfferTimer += dt;
        if (g_allyOfferTimer < kAllyOfferScanEvery) return;
        g_allyOfferTimer = 0.0;
        if (!g_warActive) {
            // 0.5.13 review 3: offer runs standalone, so refresh the player handle here at the offer's scan cadence.
            KeroHandle ph{};
            if (findPlayer(&ph)) { g_player = ph; g_havePlayer = true; }
            else { g_havePlayer = false; g_player = KEROSENE_HANDLE_NONE; }
        }
        KeroVec3 pp{};
        if (!allyPlayerPos(pp) || !g_havePlayer) { g_allyOfferHold = 0.0; g_allyOfferOkAt = 0.0; return; }
        g_offerPos = pp;
        {
            MsAcc scanMs(ms ? &ms->scan : nullptr);
            allyScanBegin(g_offerScan, pp);  // one peds_near(_wide); candidates are examined below, 6 per tick
        }
        g_offerStage = 1;
    }
    if (g_offerStage == 1) {
        bool done = true;
        {
            MsAcc scanMs(ms ? &ms->scan : nullptr);
            done = allyScanStep(g_offerScan, kAllyScanInfoPerTick);
        }
        if (!done) return;
        const int n = int(g_offerScan.out.size());
        bool ok = n >= 3;
        if (ok) {
            const KeroVec3& pp = g_offerPos;
            int quad = 0;
            float sum = 0.f, minD = 1e9f, maxD = 0.f;
            for (const AllyTarget& t : g_offerScan.out) {
                const float dx = t.pos.x - pp.x, dy = t.pos.y - pp.y;
                const float d = std::sqrt(dx * dx + dy * dy);
                sum += d;
                minD = std::min(minD, d);
                maxD = std::max(maxD, d);
                quad |= 1 << ((dx < 0 ? 0 : 1) + (dy < 0 ? 0 : 2));
            }
            int q = 0;
            for (int b = 0; b < 4; ++b) if (quad & (1 << b)) ++q;
            const float mean = n > 0 ? sum / float(n) : 0.f;
            ok = q >= 3 && mean >= 8.f && mean <= 60.f && maxD <= kAllyAssistRadius && minD >= 4.f;
            if (ok && KEROSENE_API_HAS(g_api, ped_targets_player)) {
                g_offerStage = 2;
                g_offerCursor = 0;
                g_offerChecked = 0;
                g_offerAiming = 0;
            } else {
                finishAllyOffer(ok, n);
                return;
            }
        } else {
            finishAllyOffer(false, n);
            return;
        }
    }
    if (g_offerStage == 2) {
        {
            MsAcc scanMs(ms ? &ms->scan : nullptr);
            int probes = 0;
            while (g_offerCursor < int(g_offerScan.out.size()) && g_offerChecked < 6 &&
                   probes < kAllyOfferProbePerTick) {
                const AllyTarget& t = g_offerScan.out[g_offerCursor++];
                ++probes;
                int32_t tp = 0;
                if (g_api->ped_targets_player(g_api->context, t.h, &tp) == KEROSENE_OK) {
                    ++g_offerChecked;
                    if (tp == 1) ++g_offerAiming;
                }
            }
        }
        if (g_offerChecked < 6 && g_offerCursor < int(g_offerScan.out.size())) return;
        const bool ok = !(g_offerChecked > 0 && g_offerAiming * 4 > g_offerChecked);
        finishAllyOffer(ok, int(g_offerScan.out.size()));
    }
}
void allyPickPlan() {
    g_allyPlanIdx = 0;
    for (int i = 0; i < g_planCount; ++i) {
        if (isPartnerFaction(i) && g_plans[i].models && g_plans[i].modelCount > 0) {
            g_allyPlanIdx = i;
            return;
        }
    }
}
bool hasHeatAreaApi() {
    return g_api && KEROSENE_API_HAS(g_api, heat_area_get) && g_api->heat_area_get != nullptr;
}
// 0.5.13 ABI 1.18: fresh read of the police search circle. UI fiber only. The centre/radius are a host hypothesis
// (expected to match the minimap search circle) and unverified in game; Z is never used.
bool allyReadHeatArea(KeroHeatAreaV1& out, const char*& why) {
    why = "";
    if (!hasHeatAreaApi()) { why = "host has no heat_area_get"; return false; }
    KeroHeatAreaV1 a{};
    a.size = sizeof a;
    const int32_t rc = g_api->heat_area_get(g_api->context, &a);
    if (rc == KEROSENE_NOT_FOUND) {
        why = (a.flags & KEROSENE_HEAT_AREA_LOOKING) ? "circle not known yet (look under way)" : "circle not known";
        return false;
    }
    if (rc == KEROSENE_UNSUPPORTED) { why = "heat unsupported on this game build"; return false; }
    if (rc != KEROSENE_OK) { why = "heat_area_get failed"; return false; }
    if (!(a.radius > 0.f)) { why = "circle radius invalid"; return false; }
    out = a;
    return true;
}
float allyLawCentroidDist2D(float x, float y) {
    if (g_allyTargets.empty()) return 0.f;
    float cx = 0.f, cy = 0.f;
    for (const AllyTarget& t : g_allyTargets) { cx += t.pos.x; cy += t.pos.y; }
    cx /= float(g_allyTargets.size());
    cy /= float(g_allyTargets.size());
    return std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
}
void allySpawnStage(const KeroVec3& pp) {
    if (g_allyStage >= g_allyStageTotal || g_allyStage >= kAllyStageArray || !g_api) return;
    const int want = g_allyStages[g_allyStage++];
    if (want <= 0) return;
    // 0.5.13 review M2: shared room formula (cap minus owned/pending/cleanup/reserves), also minus ally peds
    // already asked of in-flight jobs. Spawn what fits; a shortfall is accumulated for the summary.
    // 0.5.13 large calls: during a war the cap is the war's effective cap (min of Max total and the host limit) so
    // allies and the war together never sit above it; standalone it is the current Max total / host limit.
    const int limit = worldPedLimit();
    const int baseCap = (g_warActive && g_effectiveCap > 0) ? g_effectiveCap
                        : (g_maxTotal > 0 ? g_maxTotal : limit);
    const int hostCap = std::min(baseCap, limit);
    const int room = spawnRoom(hostCap);  // review 10: includes g_allyInFlight in the shared formula
    const int cnt = std::min(want, std::max(0, room));
    if (cnt < want) {
        g_allyShort += want - cnt;
        if (!g_allyRoomWarned) {
            g_allyRoomWarned = true;
            logf(KEROSENE_LOG_WARNING, "ally: stage wants %d, room only %d (owned %d, cap %d); spawning %d, %d short",
                 want, std::max(0, room), ownedPedCount(), hostCap, cnt, want - cnt);
            // 0.5.13 large calls: tell the player once per encounter that the ped cap / reserves leave less room.
            char msg[192];
            std::snprintf(msg, sizeof msg,
                          "Ped War: room for only %d of %d allies this stage (ped cap %d); spawning what fits.", cnt,
                          want, hostCap);
            note(msg);
        }
        if (cnt <= 0) return;
    }
    // Spawn ring on the side of the player away from the law centroid (rejects the law side in one shot).
    KeroVec3 away{1.f, 0.f, 0.f};
    // Only police within the normal ally radius steer the spawn side: Manhunt also lists police up to 150 m away.
    KeroVec3 lawMid{0.f, 0.f, 0.f};
    int nearbyLaw = 0;
    for (const AllyTarget& t : g_allyTargets) {
        if (dist3(pp, t.pos) > kAllyAssistRadius) continue;
        lawMid.x += t.pos.x; lawMid.y += t.pos.y; lawMid.z += t.pos.z;
        ++nearbyLaw;
    }
    if (nearbyLaw > 0) {
        const float inv = 1.f / float(nearbyLaw);
        lawMid.x *= inv; lawMid.y *= inv; lawMid.z *= inv;
        float ax = pp.x - lawMid.x, ay = pp.y - lawMid.y;
        const float al = std::sqrt(ax * ax + ay * ay);
        if (al > 0.5f) { away.x = ax / al; away.y = ay / al; } else { away.x = 1.f; away.y = 0.f; }
    }
    away.z = 0.f;
    const float lateral = (g_allyStage % 2 == 0) ? 5.f : -5.f;
    // 0.5.13 ABI 1.18: optional "Keep allies in the search circle" (default off: the block below does nothing and
    // the placement is exactly the old away-from-police point). Reads heat_area_get fresh per stage; only an OK
    // with player_inside and our own 2D player check uses the circle. Everything else is the old behaviour + log.
    KeroVec3 sp{};
    sp.x = pp.x + away.x * kAllySpawnDist - away.y * lateral;
    sp.y = pp.y + away.y * kAllySpawnDist + away.x * lateral;
    sp.z = pp.z;
    bool areaUsed = false;
    bool areaKnown = false;  // player inside a readable circle: actual spawn positions are counted, fallback included
    KeroHeatAreaV1 ha{};
    if (g_allyHeatCircle) {
        const char* why = "";
        const bool have = allyReadHeatArea(ha, why);
        bool inside = false;
        if (have) {
            const float dxp = pp.x - ha.centre.x, dyp = pp.y - ha.centre.y;
            const float dp = std::sqrt(dxp * dxp + dyp * dyp);
            inside = ha.player_inside == 1 && dp <= ha.radius;
            if (!inside) why = ha.player_inside != 1 ? "player outside (host)" : "player outside (own 2D check)";
        }
        const char* mode = "none";
        areaKnown = have && inside;
        if (areaKnown) {
            const float fitR = ha.radius - kAllyCircleSpread;  // radius minus full spawn spread (13 m) minus 5 m margin
            auto fits = [&](float x, float y) {
                const float dx = x - ha.centre.x, dy = y - ha.centre.y;
                return std::sqrt(dx * dx + dy * dy) <= fitR;
            };
            if (fitR > 0.f && fits(sp.x, sp.y)) {
                mode = "kept";  // the normal away-from-police point already fits inside
                areaUsed = true;
            } else if (fitR > 0.f) {
                // 0.5.13 review 6: rotate around the player at 16 m; among fitting points prefer those clear of law
                // (8 m from any current law target) and farthest from the law centroid; if none is clear, fall back
                // to the old centroid-only choice and say so in the log.
                const float base = std::atan2(away.y, away.x);
                auto nearLaw = [&](float x, float y) {
                    for (const AllyTarget& t : g_allyTargets) {
                        const float dx = x - t.pos.x, dy = y - t.pos.y;
                        if (std::sqrt(dx * dx + dy * dy) < 8.f) return true;
                    }
                    return false;
                };
                struct Pick { float x = 0.f, y = 0.f, score = -1.f; };
                auto scanRing = [&](float dist, int firstStep, Pick& clear, Pick& any) {
                    for (int step = firstStep; step < 24; ++step) {
                        const float ang = base + float(step) * (2.f * kPi / 24.f);
                        const float px = pp.x + std::cos(ang) * dist;
                        const float py = pp.y + std::sin(ang) * dist;
                        if (!fits(px, py)) continue;
                        const float sc = allyLawCentroidDist2D(px, py);
                        if (sc > any.score) { any.x = px; any.y = py; any.score = sc; }
                        if (!nearLaw(px, py) && sc > clear.score) { clear.x = px; clear.y = py; clear.score = sc; }
                    }
                };
                Pick clear, any;
                scanRing(kAllySpawnDist, 1, clear, any);
                if (any.score < 0.f) {
                    // shorten the distance step by step down to kAllyCircleMinDist
                    for (float dist = 12.f; dist >= kAllyCircleMinDist - 0.01f; dist -= 2.f) {
                        Pick c2, a2;
                        scanRing(dist, 0, c2, a2);
                        if (a2.score >= 0.f) { clear = c2; any = a2; break; }
                    }
                    if (any.score >= 0.f) mode = "shortened";
                } else {
                    mode = "rotated";
                }
                if (any.score >= 0.f) {
                    if (clear.score < 0.f)
                        why = "no fitting point clear of law within 8 m; used the farthest from the law centroid";
                    const Pick& p = clear.score >= 0.f ? clear : any;
                    sp.x = p.x; sp.y = p.y; sp.z = pp.z;
                    areaUsed = true;
                } else {
                    why = "no point fits (circle too small for the spawn spread)";
                    mode = "none";
                }
            } else {
                why = "no point fits (circle too small for the spawn spread)";
            }
        }
        // One line per stage: centre, radius, player distance and what happened (kept/rotated/shortened/fallback).
        logf(KEROSENE_LOG_INFO,
             "ally: spawn stage %d circle: centre %.0f,%.0f radius %.0f m, player %.0f m from centre, %s%s%s",
             g_allyStage, have ? double(ha.centre.x) : 0.0, have ? double(ha.centre.y) : 0.0,
             have ? double(ha.radius) : 0.0, have ? double(ha.player_distance) : 0.0,
             areaUsed ? mode : "normal spawn",
             (why[0] != 0) ? " - " : "", why);
    }
    AllySpawnCtx* c = new AllySpawnCtx;
    {
        const FactionPlan& src = g_plans[clampInt(g_allyPlanIdx, 0, kMaxFactions - 1)];
        c->planType = src.type;
        c->modelCount = std::min(src.modelCount, kAllyModelsMax);
        for (int i = 0; i < c->modelCount; ++i) {
            const char* mn = (src.models && src.models[i]) ? src.models[i] : "";
            std::snprintf(c->modelNames[i], sizeof c->modelNames[i], "%s", mn);
        }
    }
    c->planIdx = g_allyPlanIdx;
    c->gen = g_allyGen.load();
    c->anchor = sp;  // 0.5.13 ABI 1.18: circle-fitted point when used, else the old away-from-police point
    c->areaValid = areaKnown;
    c->areaCx = ha.centre.x;
    c->areaCy = ha.centre.y;
    c->areaR = ha.radius;
    for (int i = 0; i < kMaxFactions; ++i) c->anchors[i] = (g_anchor[i].x == 0.f && g_anchor[i].y == 0.f) ? c->anchor : g_anchor[i];
    c->epoch = g_warEpoch.load();
    c->ss.base = g_allySide;  // early side right after spawn
    c->ss.holdout = 0;
    c->ss.holdoutPct = 0;
    c->ss.allyGen = g_allyGen.load();  // review 6: early side allowed on the worker when no war is cancel-flagged
    c->ss.allyCompact = g_allyPlanned > kAllyVerboseMax;  // 0.5.13 large calls: trimmed breadcrumbs
    c->ss.playerPos = pp;  // UI-side player snapshot for the ally spawn breadcrumb height difference
    c->count = cnt;
    g_allyInFlight.fetch_add(cnt);
    if (g_api->post_job(g_api->context, "Ped War: ally spawn", allySpawnJob, c) != KEROSENE_OK) {
        g_allyInFlight.fetch_sub(cnt);
        delete c;
        g_allyShort += cnt;
        logf(KEROSENE_LOG_WARNING, "ally: spawn stage %d not queued (job queue full); %d short", g_allyStage, cnt);
    }
}
KeroHandle allyNearestTarget(const Fighter& f) {
    KeroHandle best = KEROSENE_HANDLE_NONE;
    float bestD = 1e9f;
    for (const AllyTarget& t : g_allyTargets) {
        if (!handleValid(t.h)) continue;
        const float d = dist3(f.pos, t.pos);
        if (d < bestD) { bestD = d; best = t.h; }
    }
    return best;
}
void allyRetargetAll() {
    if (!g_api) return;
    int engaged = 0;
    for (Fighter& f : g_fighters) {
        if (!f.alive || f.despawned || !f.allyAssist || !handleValid(f.h)) continue;
        if (f.huntMode != 0) continue;  // 0.5.13 manhunt: ally hunters are ordered by manhuntPass
        const KeroHandle t = allyNearestTarget(f);
        if (handleValid(t)) {
            g_api->ped_fight(g_api->context, f.h, t);
            ++engaged;
        }
    }
    g_allyEngaged = engaged;
}
void allyDrainSpawnResults(bool adopt);
void endAllyAssist(const char* why, bool cooldown) {
    if (!g_allyActive) return;
    ++g_allyGen;  // in-flight spawn results from this encounter are stale from now on and drained into cleanup
    g_allyActive = false;
    g_allyAssistActive = false;
    std::vector<KeroHandle> hs;
    std::vector<int> fin;
    for (size_t i = 0; i < g_fighters.size();) {
        Fighter& f = g_fighters[i];
        if (!f.allyAssist) { ++i; continue; }
        if (f.blip > 0) removeBlip(f);
        if (handleValid(f.h) && !f.despawned) {
            hs.push_back(f.h);
            fin.push_back(f.ammoFinite ? 1 : 0);
        }
        g_fighters.erase(g_fighters.begin() + std::ptrdiff_t(i));
    }
    allyQueueCleanup(hs, fin);
    // Any spawn job results still in flight are dropped and despawned when they arrive.
    allyDrainSpawnResults(false);
    resetAllyRelations();
    g_allyTargets.clear();
    g_activeScan.reset();
    g_allyStage = 0;
    g_allyStageTotal = 0;
    g_allyRetryStagesLeft = 0;
    g_allyOfferHold = 0.0;
    g_allyOfferOkAt = 0.0;
    if (cooldown) g_allyCooldownUntil = g_allyNow + kAllyCooldownS;
    g_allyFinite = false;
    ++g_allyEnds;
    logf(KEROSENE_LOG_INFO, "ally assist: ended (%s) after %.0f s: calls total %d, this encounter spawned %d (short %d), law seen %d, last engaged %d, allies cleaned %d",
         why ? why : "end", double(g_allyNow - g_allyStartAt), g_allyCalls, g_allySpawned, g_allyShort, g_allyLawSeen,
         g_allyEngaged, int(hs.size()));
    if (g_allyHeatCircle)
        logf(KEROSENE_LOG_INFO, "ally assist: search-circle spawns inside %d, outside %d (counts of actual positions)",
             g_allySpawnInCircle, g_allySpawnOutCircle);
    if (g_huntAllyTime > 0.0)  // 0.5.13 manhunt encounter summary (counts since this encounter's hunt began)
        logf(KEROSENE_LOG_INFO,
             "manhunt: ally summary: active %.0f s; orders %d (moves %d, fights %d, searches %d), stuck %d; "
             "idle-in-combat detected %d (other-floor %d), close-ins %d, switches %d",
             g_huntAllyTime, g_huntOrders - g_huntAllyBase[0], g_huntMoves - g_huntAllyBase[1],
             g_huntFights - g_huntAllyBase[2], g_huntSearches - g_huntAllyBase[3],
             g_huntStuckTotal - g_huntAllyBase[4], g_huntIdleDetects - g_huntAllyBase[5],
             g_huntIdleUp - g_huntAllyBase[6], g_huntIdleCloseIns - g_huntAllyBase[7],
             g_huntIdleSwitches - g_huntAllyBase[8]);
    g_huntAllyTime = 0.0;
    g_huntAllyOn = false;  // idle-in-combat counters are shared with a running war hunt: not zeroed here
    note("Ped War: ally assist ended.");
}
void allyAdoptSpawnBatch(std::vector<Fighter>& got, bool areaValid = false, float acx = 0.f, float acy = 0.f, float ar = 0.f);
void allyDrainSpawnResults(bool adopt) {
    std::deque<AllySpawnResult> got;
    {
        std::lock_guard<std::mutex> lock(g_allyQMutex);
        got.swap(g_allySpawnedQ);
    }
    if (got.empty()) return;
    for (AllySpawnResult& r : got) {
        const int fif = g_allyInFlight.fetch_sub(r.asked);
        if (fif < r.asked) g_allyInFlight.store(0);
        const int missing = r.asked - int(r.fs.size());
        if (missing > 0) g_allyShort += missing;  // host LIMIT / failed spawns / no-safe cut
        const bool live = adopt && g_allyActive && r.gen == g_allyGen.load();
        if (!live) {
            std::vector<KeroHandle> hs;
            std::vector<int> fin;
            for (const Fighter& f : r.fs)
                if (handleValid(f.h)) { hs.push_back(f.h); fin.push_back(f.ammoFinite ? 1 : 0); }
            allyQueueCleanup(hs, fin);
            continue;
        }
        allyAdoptSpawnBatch(r.fs, r.areaValid, r.areaCx, r.areaCy, r.areaR);
        if (r.noSafe) {
            g_allyNoSafeSeen = true;
            // 0.5.13 indoor allies: one NOT_FOUND no longer ends the encounter by itself. Planned stages still run
            // and the missing peds of this stage are queued as bounded retry stages, like any partial NOT_FOUND
            // (a walking player or a host state change can interrupt one search without the place being hopeless).
            // allyAssistPass ends the encounter with the "no safe place" note and no cooldown only once every
            // planned and retry stage is used up with zero allies spawned.
            if (g_allySpawned == 0) {
                logf(KEROSENE_LOG_WARNING,
                     "ally: no safe spawn point here (gen %u, stage %d of %d): %d spawned, %d short; %d stage(s) and %d retry stage(s) left",
                     r.gen, g_allyStage, g_allyStageTotal, g_allySpawned, g_allyShort,
                     std::max(0, g_allyStageTotal - g_allyStage), g_allyRetryStagesLeft);
            } else if (!g_allyNoSafeNoted) {
                g_allyNoSafeNoted = true;
                logLine(KEROSENE_LOG_WARNING,
                        "ally: no safe spawn point for the remaining allies; keeping those already spawned");
            }
            // 0.5.13 large calls: a partial NOT_FOUND must not silently drop the rest of a large call. Keep the
            // allies already spawned and queue the missing peds of this stage as bounded retry stages (groups of at
            // most kAllyStageMaxGroup, fired at the normal stage gap). Their shortfall leaves `short` now; the retry
            // result adds back only what still fails, so nothing is counted twice. g_allyStageTotal never grows past
            // kAllyStageArray and at most kAllyRetryStages retry stages are ever appended per encounter.
            if (missing > 0) {
                int todo = missing;
                int queued = 0;
                while (todo > 0 && g_allyRetryStagesLeft > 0 && g_allyStageTotal < kAllyStageArray) {
                    const int grp = std::min(todo, kAllyStageMaxGroup);
                    g_allyStages[g_allyStageTotal++] = grp;
                    --g_allyRetryStagesLeft;
                    todo -= grp;
                    ++queued;
                    g_allyShort = std::max(0, g_allyShort - grp);
                }
                if (queued > 0)
                    logf(KEROSENE_LOG_INFO,
                         "ally: no-safe at stage %d (asked %d, spawned %d, missing %d): retrying %d in %d later stage(s), %d left short",
                         g_allyStage, r.asked, int(r.fs.size()), missing, missing - todo, queued, todo);
                else
                    logf(KEROSENE_LOG_INFO,
                         "ally: no-safe at stage %d (asked %d, spawned %d, missing %d): retry stages used up, %d short",
                         g_allyStage, r.asked, int(r.fs.size()), missing, todo);
            }
        }
    }
}
void allyAdoptSpawnBatch(std::vector<Fighter>& got, bool areaValid, float acx, float acy, float ar) {
    const bool compact = g_allyPlanned > kAllyVerboseMax;  // 0.5.13 large calls: one summary line per batch
    int adopted = 0, configured = 0, gunArmed = 0, melee = 0, unarmed = 0, idxFirst = -1, idxLast = -1;
    KeroVec3 firstPos{};
    for (Fighter& nf : got) {
        if (!handleValid(nf.h)) continue;
        nf.allyAssist = true;
        nf.allySide = g_allySide;
        nf.faction = kPoliceFaction;  // never a war plan faction: not counted alive/dead in war totals or ends
        nf.type = FT_GANG;
        nf.homeSide = g_allySide;
        nf.holdout = false;
        nf.animal = false;
        nf.buster = false;
        nf.busterArmed = false;
        nf.configured = false;
        nf.recruit = false;
        nf.adopted = false;
        nf.truceCop = false;
        nf.wantedCop = false;
        g_fighters.push_back(nf);
        Fighter& f = g_fighters.back();
        // 0.5.13 ABI 1.18: compare each ally's actual spawn position with the circle (counts only; strays are
        // never moved or despawned - the option governs spawning only).
        if (areaValid && ar > 0.f) {
            const float dx = f.pos.x - acx, dy = f.pos.y - acy;
            if (std::sqrt(dx * dx + dy * dy) <= ar) ++g_allySpawnInCircle;
            else ++g_allySpawnOutCircle;
        }
        configureFighter(f);
        if (g_allyFinite && !g_warFiniteAmmo && hasAmmoGet() && hasAmmoSet()) {
            if (applyFiniteAmmo(f.h, ammoBudget(), 0) == KEROSENE_OK) f.ammoFinite = true;
        }
        if (!compact)
            logf(KEROSENE_LOG_INFO, "ally spawn: gen %u idx %d: adopted at %.1f %.1f %.1f, configured %d",
                 g_allyGen.load(), f.allyIdx, double(f.pos.x), double(f.pos.y), double(f.pos.z), int(f.configured));
        ++g_allySpawned;
        ++adopted;
        if (f.configured) ++configured;
        if (f.meleeFallback) ++melee;
        if (f.unarmed) ++unarmed;
        if (f.gunHash != 0) ++gunArmed;
        if (idxFirst < 0) { idxFirst = f.allyIdx; firstPos = f.pos; }
        idxLast = f.allyIdx;
    }
    if (compact && adopted > 0)
        logf(KEROSENE_LOG_INFO,
             "ally spawn: gen %u: adopted %d (idx %d-%d) at %.1f %.1f %.1f, configured %d/%d, gun %d, melee %d, unarmed %d",
             g_allyGen.load(), adopted, idxFirst, idxLast, double(firstPos.x), double(firstPos.y), double(firstPos.z),
             configured, adopted, gunArmed, melee, unarmed);
    allyRetargetAll();
}
void allyStagesText(char* out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = 0;
    size_t n = 0;
    int shown = 0;
    for (int i = 0; i < g_allyStageTotal && i < kAllyStageArray; ++i) {
        if (g_allyStages[i] <= 0) continue;
        const int w = std::snprintf(out + n, cap - n, "%s%d", shown ? "+" : "", g_allyStages[i]);
        if (w <= 0 || size_t(w) >= cap - n) break;
        n += size_t(w);
        ++shown;
    }
}
void startAllyAssist(const char* how) {
    if (!g_api || !g_live) return;
    if (!g_allyAssistEnabled) {
        note("Ped War: Ally assist is off (enable it under Addons > Ped War > Ally assist).");
        return;
    }
    if (g_allyActive) return;
    if (!hasWorld(g_api)) { note("Ped War: the World API is not available."); return; }
    if (g_truceActive) { note("Ped War: a police truce is active; try again after it ends."); return; }
    if (g_warActive && g_warWantedBackup && g_backupEpisode) {
        note("Ped War: wanted backup is handling the police right now.");
        return;
    }
    if (g_warMoving && g_movingRolling) { note("Ped War: moving war is rolling; stop driving first."); return; }
    if (g_allyNow < g_allyCooldownUntil) {
        logf(KEROSENE_LOG_INFO, "ally: call ignored, %.0f s cooldown left", double(g_allyCooldownUntil - g_allyNow));
        return;
    }
    KeroVec3 pp{};
    if (!allyPlayerPos(pp)) { note("Ped War: no player position."); return; }
    if (g_planCount <= 0 || !g_plans[0].models) buildPlans();  // standalone: build the pools from current settings
    if (g_planCount <= 0) { note("Ped War: no faction plans for ally models."); return; }
    if (!g_allySide) {
        if (!hasOwnSideApi()) { note("Ped War: side_create is not available."); return; }
        g_allySide = g_api->side_create(g_api->context, "pedwar_ally");
        if (!g_allySide) { note("Ped War: could not create the ally side."); return; }
    }
    allyPickPlan();
    // Snapshot for this encounter: finite ammo snapshot, count and stages, side relations.
    g_allyFinite = hasAmmoSet() && hasAmmoGet() && (g_warFiniteAmmo || (g_finiteAmmo != 0));
    g_allyBudgetIdx = g_warFiniteAmmo ? g_warAmmoBudgetIdx : clampInt(g_ammoBudgetIdx, 0, 3);
    g_allyPlanned = allySelectedCount();
    // 0.5.13 large calls: stage table per option (see kAllyStagePlans). Retry stages for a partial NOT_FOUND are
    // appended to the same array later, bounded by kAllyRetryStages and kAllyStageArray.
    {
        const AllyStagePlan& plan = kAllyStagePlans[clampInt(g_allyCountIdx, 0, kAllyCountOptionCount - 1)];
        int stageTotal = 0;
        for (int i = 0; i < kAllyStageArray; ++i) g_allyStages[i] = 0;
        for (int i = 0; i < plan.stages && i < kAllyMaxStages; ++i) {
            g_allyStages[i] = plan.sizes[i];
            if (plan.sizes[i] > 0) ++stageTotal;
        }
        g_allyStageTotal = stageTotal;
        g_allyRetryStagesLeft = kAllyRetryStages;
        g_allyNoSafeSeen = false;
    }
    ++g_allyGen;  // new encounter generation: any stale in-flight spawn result is despawned, never adopted
    g_allyRoomWarned = false;
    g_allyNoSafeNoted = false;
    g_allySpawned = 0;  // 0.5.13 review 7: per-encounter counters
    g_allyShort = 0;
    g_allyLawSeen = 0;
    g_allyEngaged = 0;
    g_allySpawnInCircle = 0;
    g_allySpawnOutCircle = 0;
    g_allyHeatPollTimer = 0.0;
    g_allyPollTimer = 0.0;
    g_allyCooldownUntil = 0.0;
    g_allyActive = true;
    g_allyAssistActive = true;
    g_allyStartAt = g_allyNow;
    g_allyStartPos = pp;
    g_allyStage = 0;
    g_allyStageTimer = 0.0;
    g_allyScanTimer = 0.0;
    g_activeScan.reset();
    g_allyRetargetTimer = 0.0;
    g_allyNoTargetSince = 0.0;
    g_allyVehSec = 0.0;
    g_allyOffered = false;
    g_allyOfferHold = 0.0;
    g_allyOfferOkAt = 0.0;
    ++g_allyCalls;
    applyAllyRelations();
    allyScanLaw(pp, g_allyTargets);
    g_allyLawSeen = std::max(g_allyLawSeen, int(g_allyTargets.size()));
    char stages[64];
    allyStagesText(stages, sizeof stages);
    logf(KEROSENE_LOG_INFO,
         "ally assist: called (%s): faction plan %d, up to %d allies (stages %s, every %.1f s), %d law peds within %.0f m, finite %s (budget %d)",
         how ? how : "call", g_allyPlanIdx, g_allyPlanned, stages, kAllyStageGapS, int(g_allyTargets.size()),
         double(kAllyAssistRadius), (g_allyFinite && hasAmmoSet()) ? "on" : "off",
         (g_allyFinite && hasAmmoSet()) ? ammoBudget() : 0);
    allySpawnStage(pp);  // first stage immediately
}
int allyAliveCount() {
    int n = 0;
    for (const Fighter& f : g_fighters)
        if (f.allyAssist && f.alive && !f.despawned) ++n;
    return n;
}
// 0.5.13 perf (idle ticks): a finished active-encounter scan swaps its law list in and updates law-seen and the
// no-target end timer (same rules as the old synchronous 1 Hz scan). Returns false when the encounter ended here.
bool allyActiveScanDone() {
    g_allyTargets.swap(g_activeScan.out);
    g_activeScan.reset();
    if (int(g_allyTargets.size()) > g_allyLawSeen) g_allyLawSeen = int(g_allyTargets.size());
    if (g_allyTargets.empty()) {
        if (g_allyNoTargetSince <= 0.0) g_allyNoTargetSince = g_allyNow;
        else if (g_allyNow - g_allyNoTargetSince >= (g_manhunt ? 45.0 : kAllyNoTargetEndS)) {
            endAllyAssist("no law targets");
            return false;
        }
    } else {
        g_allyNoTargetSince = 0.0;
    }
    return true;
}
void allyAssistPass(double dt, IdleTickMs* ms) {
    if (!g_api || !g_live) return;
    // 0.5.13 ABI 1.18: while the circle toggle is on and Ally assist is enabled, warm the host look with a ~2 s
    // heat_area_get only when wanted/score/heat is positive or an encounter is active (nothing when the toggle is off).
    if (g_allyHeatCircle && g_allyAssistEnabled) {
        g_allyHeatPollTimer += dt;
        if (g_allyHeatPollTimer >= 2.0) {
            g_allyHeatPollTimer = 0.0;
            if (!g_warActive) refreshWantedState();
            const WantedSnapshot& ws = g_wantedSnap;
            const bool positive = ws.wanted > 0 || ws.score > 0 || (ws.state && !ws.unsupported && ws.heat > 0);
            if (positive || g_allyActive) {
                KeroHeatAreaV1 a{};
                a.size = sizeof a;
                if (hasHeatAreaApi()) g_api->heat_area_get(g_api->context, &a);
            }
        }
    } else {
        g_allyHeatPollTimer = 0.0;
    }
    {
        MsAcc q(ms ? &ms->allyQueue : nullptr);
        allyDrainSpawnResults(g_allyActive && g_allyAssistEnabled);
    }
    // 0.5.13 review 1: standalone (no war) allies are polled here every 0.5 s like tickWar does in a war:
    // alive/pos/hp refresh, deaths, and corpse cleanup. No double polling in a war (tickWar polls).
    {
        MsAcc p(ms ? &ms->allyPoll : nullptr);
        if (!g_warActive) {
            // 0.5.13-dev perf spread: stepped polling every tick from the shared budget; corpses still release
            // on the old 0.5 s cadence.
            g_allyPollTimer += dt;
            pollStep();
            if (g_allyPollTimer >= 0.5) { g_allyPollTimer = 0.0; despawnCorpses(); }
        } else {
            g_allyPollTimer = 0.0;
        }
    }
    if (g_allyAssistEnabled && !g_allyActive) {  // offer only; inert when disabled
        MsAcc o(ms ? &ms->offer : nullptr);
        allyOfferPass(dt, ms);
    }
    if (!g_allyActive) return;
    MsAcc act(ms ? &ms->ally : nullptr);
    // 0.5.13 review H1: outside a war nothing else refreshes the player handle for the ally pass.
    if (!g_warActive) {
        KeroHandle ph{};
        if (findPlayer(&ph)) { g_player = ph; g_havePlayer = true; }
        else { g_havePlayer = false; g_player = KEROSENE_HANDLE_NONE; }
    }
    KeroVec3 pp{};
    if (!g_havePlayer || !allyPlayerPos(pp)) { endAllyAssist("player lost"); return; }
    g_huntAllyCentre = pp;  // 0.5.13 manhunt: search points for allies stay around the player
    KeroPedInfoV1 pi{};
    pi.size = sizeof pi;
    if (hostPedInfo(g_player, &pi) == KEROSENE_OK && pi.in_vehicle) {
        g_allyVehSec += dt;
        if (g_allyVehSec >= kAllyDriveOffS) { endAllyAssist("player drove off"); return; }
    } else {
        g_allyVehSec = 0.0;
        if (dist3(pp, g_allyStartPos) > kAllyEndDist) { endAllyAssist("player left the area"); return; }
    }
    if (g_allyNow - g_allyStartAt >= kAllyTimeoutS) { endAllyAssist("timeout"); return; }
    if (g_truceActive) { endAllyAssist("police truce started"); return; }
    if (g_warActive && g_warWantedBackup && g_backupEpisode) { endAllyAssist("wanted backup started"); return; }
    // Staged spawn.
    if (g_allyStage < g_allyStageTotal) {
        g_allyStageTimer += dt;
        if (g_allyStageTimer >= kAllyStageGapS) {
            g_allyStageTimer = 0.0;
            allySpawnStage(pp);
        }
    }
    // 1 Hz law target scan around the player (0.5.13 perf (idle ticks): the candidate loop is spread over ticks,
    // kAllyScanInfoPerTick candidates per tick; the timer only advances while no scan is running).
    if (g_activeScan.active) {
        MsAcc scanMs(ms ? &ms->scan : nullptr);
        if (allyScanStep(g_activeScan, kAllyScanInfoPerTick) && !allyActiveScanDone()) return;
    } else {
        g_allyScanTimer += dt;
        if (g_allyScanTimer >= 1.0) {
            g_allyScanTimer = 0.0;
            MsAcc scanMs(ms ? &ms->scan : nullptr);
            // 0.5.13 manhunt: with the toggle on the scan reaches 150 m (and the no-law end waits 45 s, see
            // allyActiveScanDone) so the hunters can search first.
            if (allyScanBegin(g_activeScan, pp, g_manhunt ? kAllyManhuntRadius : kAllyAssistRadius) &&
                !allyActiveScanDone())
                return;
        }
    }
    // ~3 s retarget.
    g_allyRetargetTimer += dt;
    if (g_allyRetargetTimer >= kAllyRetargetS) {
        g_allyRetargetTimer = 0.0;
        if (!(g_manhunt && g_allyActive)) allyRetargetAll();  // 0.5.13 manhunt: hunters are ordered by manhuntPass
    }
    // 0.5.13 review 4: every stage done, nothing in flight and no living ally -> end (clear note if none spawned).
    if (g_allyStage >= g_allyStageTotal && g_allyInFlight.load() <= 0 && allyAliveCount() == 0) {
        if (g_allySpawned <= 0) {
            if (g_allyNoSafeSeen) {
                // Every planned stage and retry stage was used up with zero allies: the no-safe end, through the
                // normal path with relations and counters restored, and no cooldown so a retry is possible at once.
                // 0.5.13 perf follow-up: when a stage also hit the ped cap (g_allyRoomWarned) the room message is
                // preferred: "Move outside" would be wrong advice for a call that was short of room.
                if (g_allyRoomWarned) {
                    logLine(KEROSENE_LOG_WARNING,
                            "ally assist: no safe spawn point after every stage and retry, with the ped cap short of room; ending with 0 spawned.");
                    note("Ped War: the ped cap left little room for allies and no safe place was found for the rest - no allies came.");
                } else {
                    logLine(KEROSENE_LOG_WARNING,
                            "ally assist: no safe spawn point after every stage and retry; ending with 0 spawned.");
                    note("Ped War: no safe place to spawn allies here. Move outside or to open ground and try again.");
                }
                endAllyAssist("no safe spawn point", false);
            } else {
                logLine(KEROSENE_LOG_WARNING, "ally assist: no allies could be spawned (room or spawn failure); ending.");
                note("Ped War: no room or the spawn failed - no allies came.");
                endAllyAssist("nothing spawned");
            }
        } else {
            endAllyAssist("all allies down");
        }
        return;
    }
    // Telemetry every 5 s while active (rate limited): alive of spawned this encounter.
    if (g_allyNow - g_allyOfferLogAt >= 5.0) {
        g_allyOfferLogAt = g_allyNow;
        logf(KEROSENE_LOG_INFO, "ally: active %.0f s, allies alive %d/%d spawned, law targets %d, engaged %d, stage %d",
             double(g_allyNow - g_allyStartAt), allyAliveCount(), g_allySpawned, int(g_allyTargets.size()),
             g_allyEngaged, g_allyStage);
    }
}
void KEROSENE_CALL onAllyCallAction(void*) { startAllyAssist("menu"); }
void KEROSENE_CALL onAllyStopAction(void*) { endAllyAssist("manual stop"); }
void KEROSENE_CALL onAllyEnable(void*, int32_t value) {
    g_allyAssistEnabled = value ? 1 : 0;
    if (!g_allyAssistEnabled) endAllyAssist("disabled");
}
void KEROSENE_CALL onAllyHeatCircle(void*, int32_t value) { g_allyHeatCircle = value ? 1 : 0; }
void KEROSENE_CALL onAllyAutoOffer(void*, int32_t value) { g_allyAutoOffer = value ? 1 : 0; }
void KEROSENE_CALL onAllyCount(void*, int32_t value) { g_allyCountIdx = clampInt(value, 0, kAllyCountOptionCount - 1); }
void KEROSENE_CALL onAllyHotkey(void*, KeroHotkey hotkey, uint32_t event) {
    if (hotkey != g_allyHotkey || event != KEROSENE_HOTKEY_DOWN) return;
    if (!g_allyAssistEnabled) return;
    if (g_allyActive) endAllyAssist("hotkey stop");
    else startAllyAssist("hotkey");
}
void registerAllyHotkey() {
    if (!g_api || !KEROSENE_API_HAS(g_api, register_hotkey) || !g_api->register_hotkey) return;
    KeroHotkeyDescV1 d{};
    d.size = sizeof d;
    d.id = "pedwar.ally_assist";
    d.name = "Call local allies";
    d.description = "Ped War Ally assist: call local NPCs to fight surrounding law (or stop an active ally encounter).";
    d.key = 0x78;  // VK_F9, rebindable in Settings > Hotkeys
    d.mods = 0;
    d.pad = 0;
    d.flags = 0;
    d.callback = onAllyHotkey;
    d.user = nullptr;
    g_allyHotkey = g_api->register_hotkey(g_api->context, &d);
}
void allyOnShutdown() {
    if (g_api && g_allySide) resetAllyRelations();
    if (g_api && g_allyHotkey && KEROSENE_API_HAS(g_api, hotkey_remove) && g_api->hotkey_remove)
        g_api->hotkey_remove(g_api->context, g_allyHotkey);
    g_allyHotkey = 0;
    g_allyActive = false;
    g_allyAssistActive = false;
    ++g_allyGen;  // 0.5.13 review M3: in-flight spawn jobs despawn their own peds instead of queuing them
    // Despawn anything already queued directly (no worker job at shutdown).
    std::deque<AllySpawnResult> got;
    {
        std::lock_guard<std::mutex> lock(g_allyQMutex);
        got.swap(g_allySpawnedQ);
    }
    if (g_api) {
        for (AllySpawnResult& r : got) {
            for (const Fighter& f : r.fs) {
                if (!handleValid(f.h)) continue;
                if (f.ammoFinite) restoreGameAmmo(f.h);
                g_api->despawn(g_api->context, f.h);
            }
        }
    }
    g_allyTargets.clear();
    g_activeScan.reset();
    g_offerStage = 0;
    g_offerScan.reset();
    // The pedwar_ally side is kept: the addon API has no side-remove call; its relations are reset to NEUTRAL
    // and the side handle is reused on the next call in this session.
}
// ---- 0.5.13 manhunt toggle ---------------------------------------------------------------------------
// Saved toggle "Manhunt" (default off; off = no code here runs and behaviour is identical to before). On:
//  - police truce: partner gang fighters, truce police and law plan fighters hunt enemies via areEnemiesEx
//    (truce police, law factions, holdouts where the truce rules make them hostile) plus the
//    unadopted ambient law handles (with positions) the 1 Hz truce scan already read - no extra scan; wanted cops
//    stay with the wanted backup pass (not hunted here). Gangs still do not fight each other, relations unchanged.
//  - ally assist: the existing 1 Hz law scan widens to 150 m; allies hunt hostile law from g_allyTargets and the
//    no-law end waits 45 s (search time); 180 s timeout and player-left ends stay; a police truce still ends the
//    encounter as before.
//  - movement: run (ped_go_to 4 m/s) while farther than 35 m (hysteresis: keep fighting until 55 m, then run; while
//    closing in from far, fight once within 35 m), re-issue the move only when the target moved >= 8 m or after 5 s;
//    ped_fight is issued once on entering combat (re-issued only when the fighter is not in combat after 8 s, then
//    he closes in to 12 m first). Stuck = 7 s without closing 3 m and without own displacement > 3 m / target move:
//    he fights from where he is for 8 s, then takes another target if one is known. Cap per target = max(4, ceil(hunters / targets)). Search
//    keeps one goal until reached (6 m), stuck or 25 s; the last known enemy position is tried first.
//  - idle-in-combat: a mode 1 hunter whose ped_info says IN_COMBAT but who barely moves (<= 3 m) over a window and
//    shows no fighting evidence is flagged idle. Evidence: tracked rounds falling (ped_ammo_get, only while Finite
//    Ammo tracks the ped AND the tracked gun is the weapon in hand, ped_ammo_get(ped, 0) OK; Kerosene's own shot
//    count) = strong; target health falling or target moved > 5 m = weak, at most 2 weak resets per window. Without
//    a tracked-gun-in-hand read the window is longer (12 s), not 8 s. First he closes in once per target (another
//    floor |dz| > 3 m: the target's real position so navigation can use stairs, 20 s cap; same floor: the 12 m point
//    when farther, 5 m short of the target when closer, never farther away, 10 s cap), then takes another target
//    preferring a similar height (cost adds 4 per metre of height difference over 3 m), avoided 16 s, next order
//    after 1.5 s. Samples at most every 2 s (two ped_ammo_get for a tracked ped in hand, one ped_info for
//    ambient/ally targets) plus one baseline sample at window start. Budget: 1 close-in per target; 4 full-rate
//    actions per ped per hunt 12 s apart, then a slow retry every 50 s (never a full stop; budget and back-off
//    survive a momentary exclusion). State resets at war start/stop, truce hunt clear, ally call end, target change
//    (per-target fields) and off; every fighter's hunt state is reset, also those in mode 0. Counters: flagged now
//    (current state, cleared with the hunt); detection episodes (a ped flagged again after a close-in or switch
//    counts again), of those other-floor, close-ins, switches - cumulative per war like g_huntOrders, zeroed only at
//    war start, so truce end / ally end never wipe them.
//  - slicing: each tick while serving: one O(n) claims scan, <= 2 war hunters + 1 ally hunter round robin, no
//    ped_info for target picking (ambient positions come from the truce scan; only the chosen ambient target is
//    validated with one ped_info), one O(n) state line every 10 s.
int g_manhunt = 0;  // saved toggle, default off
constexpr float kHuntFightIn = 35.f, kHuntFightOut = 55.f;  // hysteresis: enter fight / go back to running
constexpr float kHuntCloseDist = 12.f;                       // close-in point when walled / not in combat
constexpr double kHuntMoveRefreshS = 5.0, kHuntMoveMinS = 1.5;
constexpr float kHuntMoveMoved = 8.f;
constexpr double kHuntStuckS = 7.0, kHuntStuckProgress = 3.0;
constexpr double kHuntCombatStallS = 8.0, kHuntStandStillS = 15.0, kHuntSearchTimeoutS = 25.0;
// 0.5.13 idle-in-combat: a mode 1 hunter with KEROSENE_PEDFLAG_IN_COMBAT who barely moves (<= 3 m) over the window
// and shows no sign of fighting. Evidence: tracked rounds falling (ped_ammo_get, only when Finite Ammo tracks the
// ped AND the tracked gun is in hand: ped_ammo_get(ped, 0) OK) = strong; target health falling or target moved
// > 5 m = weak. Without a tracked-gun-in-hand read the window is longer and only weak resets apply.
constexpr double kHuntIdleWindowS = 8.0;       // window while the tracked gun is read in hand (slow-firing guns)
constexpr double kHuntIdleNoTrackS = 12.0;     // window otherwise (no tracked read, or the tracked gun is not in hand)
constexpr double kHuntIdleSampleS = 2.0;       // rounds / in-hand / target health sample spacing inside a window
constexpr int kHuntIdleWeakMax = 2;            // weak-evidence resets per window before it counts as idle anyway
constexpr int kHuntIdlePedMax = 4;             // full-rate idle actions per ped per hunt before the slow retry
constexpr double kHuntIdleCoolS = 12.0;        // minimum time between two full-rate idle actions for one ped
constexpr double kHuntIdleBackoffS = 50.0;     // slow retry once kHuntIdlePedMax is spent (never stops for the hunt)
constexpr int kHuntIdleTargetMax = 1;          // close-in moves per target; the next expiry switches target
constexpr float kHuntIdleMoved = 3.0f;         // own displacement that restarts the window
constexpr float kHuntIdleTgtMoved = 5.0f;      // target displacement that counts as weak evidence
constexpr float kHuntIdleSwitchBias = 4.0f;    // height preference on an idle target switch (cost per metre over 3 m)
constexpr float kHuntIdleFloorDz = 3.0f;       // |dz| above this = another floor (close-in goal, switch preference, log)
constexpr float kHuntCloseNear = 5.f;          // same-floor close-in goal when already within kHuntCloseDist
constexpr double kHuntCloseCapS = 10.0;        // same-floor close-in cap (arrival or re-issue ped_fight)
constexpr double kHuntCloseFloorCapS = 20.0;   // other-floor close-in cap (stairs route)
constexpr double kHuntIdleSwitchDelayS = 1.5;  // pace to the next order after an idle target switch
constexpr int kHuntPerTargetMin = 4;
constexpr float kHuntBandMargin = 50.f;
double g_huntNow = 0.0;
KeroHandle g_huntAmbient[kHuntAmbientMax];
KeroVec3 g_huntAmbientPos[kHuntAmbientMax];
int g_huntAmbientCount = 0;
KeroVec3 g_huntAllyCentre{};
enum HuntSide { HS_GANG = 0, HS_POLICE = 1, HS_ALLY = 2 };
KeroVec3 g_huntLastEnemyPos[3];  // last known enemy, per hunting side
double g_huntLastEnemyAt[3] = {-1e9, -1e9, -1e9};
size_t g_huntCursorWar = 0, g_huntCursorAlly = 0;
int g_huntOrders = 0, g_huntMoves = 0, g_huntFights = 0, g_huntSearches = 0, g_huntStuckTotal = 0;
int g_huntIdlePeds = 0;        // currently flagged idle-in-combat (set by the 10 s log line)
int g_huntIdleDetects = 0;     // idle-in-combat detection episodes (flag events, NOT distinct peds: a ped flagged again after a close-in or switch counts again) since the counters were cleared
int g_huntIdleUp = 0;          // of those detection episodes: target another floor (|dz| > 3 m) at flag time
int g_huntIdleCloseIns = 0, g_huntIdleSwitches = 0;  // 0.5.13 idle-in-combat cumulative counters
int g_huntWarStarts = 0, g_huntDeathsActive = 0;
int g_huntAllyBase[9] = {};    // order and idle-in-combat counters when the current ally hunt began
double g_huntWarTime = 0.0, g_huntAllyTime = 0.0;
bool g_huntWarOn = false, g_huntAllyOn = false, g_huntServing = false;
double g_huntLogAt = -1e9;
struct HuntClaims {
    KeroHandle h[96];
    int n[96];
    int count = 0;
    void add(const KeroHandle& t) {
        if (!handleValid(t)) return;
        for (int i = 0; i < count; ++i)
            if (sameHandle(h[i], t)) { ++n[i]; return; }
        if (count < 96) { h[count] = t; n[count] = 1; ++count; }
    }
    int get(const KeroHandle& t) const {
        for (int i = 0; i < count; ++i)
            if (sameHandle(h[i], t)) return n[i];
        return 0;
    }
};
bool manhuntExcluded(const Fighter& f) {
    if (!f.alive || f.despawned || f.animal || f.inVehicle || f.aaRole || f.wantedCop) return true;
    if (ammoWalkingBack(f) || f.ammoEmptyAction != -1) return true;
    if (f.ammoMeleePending || f.ammoResupplyPending || f.ammoResupplyCounting || f.launcherEquipPending) return true;
    if (f.pendingReissue || f.pendingAirReissue) return true;
    if (retaliationWindowOpen(f)) return true;
    // The normal passes own these: unarmed fighters walk into contact, launcher fighters look for vehicles first, and
    // factions that are after the player (Target role, hostile factions in Join) keep their orders on him.
    // Allies have no such passes, so they stay with the hunt.
    if (!f.allyAssist && (f.unarmed || f.launcherHash != 0)) return true;
    if (!f.allyAssist && g_havePlayer && wantsPlayer(f.faction)) return true;
    return false;
}
// Order-state reset only: a ped who is momentarily excluded (pending re-issue, retaliation window, crew/role state)
// or no longer on a hunting side. The per-ped idle budget (huntIdleActs) and the back-off (huntIdleCoolUntil) are
// kept on purpose, so a brief exclusion cannot refill the budget and bypass the idle cap.
void huntResetOrders(Fighter& f) {
    f.huntMode = 0;
    f.huntClose = false;
    f.huntCloseUp = false;
    f.huntTarget = KeroHandle{};
    f.huntAvoid = KeroHandle{};
    f.huntAvoidUntil = 0.0;
    f.huntStuck = 0;
    f.huntNextAt = 0.0;
    f.huntBestAt = 0.0;
    f.huntSearchStep = 0;
    f.huntIdle = false;
    f.huntIdleSwitch = false;
    f.huntIdleTrack = false;
    f.huntIdleStart = 0.0;
    f.huntIdleSampleAt = 0.0;
    f.huntIdlePos = KeroVec3{};
    f.huntIdleTgtPos = KeroVec3{};
    f.huntIdleWeak = 0;
    f.huntIdleRounds = -1;
    f.huntIdleTgtHp = -1;
    f.huntIdleTargetActs = 0;
}
// Full per-fighter hunt reset: order state, idle window and the per-ped idle budget / back-off.
void manhuntResetFighter(Fighter& f) {
    huntResetOrders(f);
    f.huntIdleActs = 0;
    f.huntIdleCoolUntil = 0.0;
}
// Clears every hunt state. restoreOrders: normal orders resume at once (retargetAll for war fighters; for allies
// the normal 70 m retarget plus an own-position hold when no ally target is left, so a hunt task cannot linger).
void manhuntClearAll(bool restoreOrders) {
    bool anyWar = false, anyAlly = false;
    for (Fighter& f : g_fighters) {
        if (f.huntMode == 0) {
            // No hunt order to restore, but the fighter may still hold idle state from this hunt (just switched
            // target, cooling, budget spent): reset every fighter's hunt state, not only those in a hunt mode.
            manhuntResetFighter(f);
            continue;
        }
        const bool wasAlly = f.allyAssist;
        const bool running = f.huntMode != 1 && !manhuntExcluded(f);
        manhuntResetFighter(f);
        if (wasAlly) {
            anyAlly = true;
            if (restoreOrders && handleValid(f.h)) {
                const KeroHandle t = allyNearestTarget(f);
                if (!handleValid(t)) {
                    KeroVec3 here{};
                    pedCurrentPos(f, here);
                    g_api->ped_go_to(g_api->context, f.h, here, 1.0f);
                }
            }
        } else {
            anyWar = true;
            // drop the old run or search order; retargetAll below replaces this for everyone who has a target
            if (restoreOrders && running && handleValid(f.h)) {
                KeroVec3 here{};
                pedCurrentPos(f, here);
                g_api->ped_go_to(g_api->context, f.h, here, 1.0f);
            }
        }
    }
    g_huntWarOn = false;
    g_huntAllyOn = false;
    for (double& at : g_huntLastEnemyAt) at = -1e9;
    if (g_huntServing) {
        g_huntServing = false;
        logLine(KEROSENE_LOG_INFO, "manhunt: off; hunt orders cleared");
    }
    g_huntIdlePeds = 0;  // current-state count only: the cumulative idle counters are per war, like g_huntOrders
    if (restoreOrders) {
        if (g_warActive && anyWar) { retargetAll(); g_retargetTimer = 0.0; }  // manhunt off = role/order change, immediate
        if (g_allyActive && anyAlly) allyRetargetAll();
    }
}
void KEROSENE_CALL onManhunt(void*, int32_t value) {
    const int v = value ? 1 : 0;
    if (v == g_manhunt) return;
    g_manhunt = v;
    if (!g_manhunt) manhuntClearAll(true);  // off mid-hunt: hunt orders cleared, normal orders resume at once
}
// Target validation. ally: only g_allyTargets (the 1 Hz law scan). war: enemy fighters (g_fighters state) or the
// stored ambient law handles; only the chosen ambient target is validated with one ped_info call.
bool huntTargetPos(const Fighter& f, bool ally, const KeroHandle& t, KeroVec3& pos, bool validateAmbient) {
    if (!handleValid(t)) return false;
    if (ally) {
        for (const AllyTarget& a : g_allyTargets)
            if (sameHandle(a.h, t)) { pos = a.pos; return true; }
        return false;
    }
    for (const Fighter& o : g_fighters) {
        if (!o.alive || o.despawned || o.allyAssist || !sameHandle(o.h, t)) continue;
        if (o.wantedCop || !areEnemiesEx(f.faction, f.holdout, o.faction, o.holdout)) return false;
        pos = o.pos;
        return true;
    }
    for (int i = 0; i < g_huntAmbientCount; ++i) {
        if (!sameHandle(g_huntAmbient[i], t)) continue;
        if (isOurPed(t)) return false;
        if (!validateAmbient) { pos = g_huntAmbientPos[i]; return true; }
        KeroPedInfoV1 pi{};
        pi.size = sizeof pi;
        if (!g_api || hostPedInfo(t, &pi) != KEROSENE_OK || !pi.alive) return false;
        if (pi.flags & (KEROSENE_PEDFLAG_PLAYER | KEROSENE_PEDFLAG_BODYGUARD)) return false;
        if (!isLawPed(pi)) return false;
        pos = pi.pos;
        return true;
    }
    return false;
}
bool huntIsEnemyProc(const Fighter& o, const Fighter& f, bool ally) {
    if (!o.alive || o.despawned || o.allyAssist || o.wantedCop) return false;  // wanted cops: backup pass
    if (ally) return false;  // allies only take g_allyTargets
    return areEnemiesEx(f.faction, f.holdout, o.faction, o.holdout);
}
void huntOrderMove(Fighter& f, const KeroVec3& to, bool close, bool up = false) {
    if (g_api->ped_go_to(g_api->context, f.h, to, 4.0f) == KEROSENE_OK) { ++g_huntOrders; ++g_huntMoves; }
    f.huntMode = 2;
    f.huntClose = close;
    f.huntCloseUp = close && up;
    f.huntGoal = to;
    f.huntOrderAt = g_huntNow;
    f.huntIdle = false;      // 0.5.13 idle-in-combat: a move breaks the watching window
    f.huntIdleStart = 0.0;
}
float huntFlatDist(const KeroVec3& a, const KeroVec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}
void huntSearch(Fighter& f, int idx, HuntSide side, const KeroVec3& pp) {
    // One goal is kept until reached (6 m), stuck (7 s without moving) or 25 s old. First the last known enemy
    // position of this side, then varied points; the step makes the next point differ from the one just searched.
    const bool ally = side == HS_ALLY;
    if (f.huntMode == 3 && huntFlatDist(f.pos, f.huntGoal) > 6.f && g_huntNow - f.huntSearchAt < kHuntSearchTimeoutS) {
        if (dist3(f.huntLastPos, f.pos) > 3.f) { f.huntLastPos = f.pos; f.huntBestAt = g_huntNow; return; }
        if (g_huntNow - f.huntBestAt < kHuntStuckS) return;
    }
    const KeroVec3 mid = ally ? pp : g_zoneCentre;
    const float lim = ally ? 130.f : std::max(10.f, truceAreaRadius() - 5.f);
    const int step = f.huntSearchStep++;
    const float ang = 2.f * kPi * float(((idx / 3) * 5 + step * 7) % 12) / 12.f;  // small groups share a point
    KeroVec3 goal = mid;
    if (step == 0 && g_huntNow - g_huntLastEnemyAt[side] < 60.0) {
        // spread the group around the spot instead of stacking everyone on it
        goal.x = g_huntLastEnemyPos[side].x + std::cos(ang) * 10.f;
        goal.y = g_huntLastEnemyPos[side].y + std::sin(ang) * 10.f;
        const float d = huntFlatDist(goal, mid);
        if (d > lim) { goal.x = mid.x + (goal.x - mid.x) / d * lim; goal.y = mid.y + (goal.y - mid.y) / d * lim; }
    } else {
        const float r = (ally ? 80.f : std::max(10.f, truceAreaRadius() * 0.6f)) * (step % 2 ? 0.6f : 1.f);
        goal.x = mid.x + std::cos(ang) * r;
        goal.y = mid.y + std::sin(ang) * r;
    }
    if (g_api->ped_go_to(g_api->context, f.h, goal, 4.0f) == KEROSENE_OK) { ++g_huntOrders; ++g_huntSearches; }
    f.huntMode = 3;
    f.huntClose = false;
    f.huntCloseUp = false;
    f.huntGoal = goal;
    f.huntOrderAt = g_huntNow;
    f.huntSearchAt = g_huntNow;
    f.huntBestAt = g_huntNow;
    f.huntLastPos = f.pos;
}
// ---- 0.5.13 idle-in-combat (mode 1 hunter flagged IN_COMBAT who barely moves and shows no sign of fighting) ----
// The addon API has no shooting flag and no ped-to-ped line-of-sight call (IN_COMBAT is IS_PED_IN_COMBAT(ped, 0),
// ARMED only says a weapon is carried). What exists: ped_ammo_get (Kerosene's own count of shots, ONLY while the ped
// is tracked with ped_ammo_set = Finite Ammo on AND the tracked gun is the weapon in hand; a sidearm or old untracked
// gun in hand shows a flat count), target health from ped_info (or the polled hp of a war enemy Fighter), and
// positions. Signals: tracked rounds fell while read in hand = strong (he fired); target health fell or the target
// moved > 5 m = weak (someone else can drop the health; the target moves on its own).
// Close-in goal shared by the old no-fight / standing close-in and the idle-in-combat close-in. Another floor
// (|dz| > 3 m): the target's real position, so navigation can take stairs (up = true). Same floor: the 12 m point
// when farther than that, 5 m short of the target when closer - never a point farther from the target than he
// already is. Returns false when there is nothing to close (same floor and already within 5 m).
bool huntCloseGoal(const Fighter& f, const KeroVec3& tpos, KeroVec3& goal, bool& up) {
    up = std::fabs(tpos.z - f.pos.z) > kHuntIdleFloorDz;
    if (up) { goal = tpos; return true; }
    float dx = f.pos.x - tpos.x, dy = f.pos.y - tpos.y;
    float l = std::sqrt(dx * dx + dy * dy);
    if (l <= kHuntCloseNear + 0.5f) return false;
    const float to = l > kHuntCloseDist ? kHuntCloseDist : kHuntCloseNear;
    goal.x = tpos.x + dx / l * to;
    goal.y = tpos.y + dy / l * to;
    goal.z = f.pos.z;
    return true;
}
// Issues the close-in move for tpos with the shared goal helper and the close-in bookkeeping. False = nothing to close.
bool huntOrderCloseIn(Fighter& f, const KeroVec3& tpos) {
    KeroVec3 goal{};
    bool up = false;
    if (!huntCloseGoal(f, tpos, goal, up)) return false;
    huntOrderMove(f, goal, true, up);
    f.huntBestAt = g_huntNow;
    f.huntLastPos = f.pos;
    f.huntStillAt = g_huntNow;
    return true;
}
// Tracked rounds of the tracked gun, only while it is the weapon in hand. The host counts only the tracked gun's
// shots and answers ped_ammo_get(ped, 0) OK only when a tracked gun is in hand; anything else in hand (sidearm, old
// untracked gun) gives no round evidence and therefore the long window. Two ped_ammo_get at most per sample.
// Returns the count (>= 0) when readable, else -1; inHand = the tracked gun was read as the weapon in hand.
int huntTrackedRounds(const Fighter& f, bool& inHand) {
    inHand = false;
    if (!g_api || !f.ammoFinite || f.gunHash == 0 || !hasAmmoGet()) return -1;
    int32_t t = 0;
    if (g_api->ped_ammo_get(g_api->context, f.h, 0u, &t) != KEROSENE_OK) return -1;
    int32_t r = -1;
    if (g_api->ped_ammo_get(g_api->context, f.h, f.gunHash, &r) != KEROSENE_OK) return -1;
    inHand = true;
    return int(r);
}
int huntTargetHealth(bool ally, const KeroHandle& tgt) {
    if (!g_api || !handleValid(tgt)) return -1;
    if (!ally) {
        for (const Fighter& o : g_fighters)  // war enemy Fighter: health from the existing polling snapshot
            if (!o.allyAssist && sameHandle(o.h, tgt)) return (o.alive && !o.despawned && o.hp > 0.f) ? int(o.hp) : -1;
    }
    KeroPedInfoV1 pi{};  // ambient law target / ally law target: one ped_info
    pi.size = sizeof pi;
    if (hostPedInfo(tgt, &pi) != KEROSENE_OK || !pi.alive) return -1;
    return int(pi.health);
}
void huntIdleRestart(Fighter& f, const KeroVec3& tpos, int weak = 0) {
    f.huntIdle = false;
    f.huntIdleStart = g_huntNow;
    f.huntIdleSampleAt = g_huntNow - kHuntIdleSampleS;  // first sample on the next visit: baseline at window start
    f.huntIdlePos = f.pos;
    f.huntIdleTgtPos = tpos;
    f.huntIdleWeak = weak;
    f.huntIdleTgtHp = -1;
    f.huntIdleRounds = -1;
    f.huntIdleTrack = false;
}
void huntIdleForgetTarget(Fighter& f) {  // target changed: per-target retries restart, the per-ped budget does not
    f.huntIdle = false;
    f.huntIdleStart = 0.0;
    f.huntIdleSampleAt = 0.0;
    f.huntIdleWeak = 0;
    f.huntIdleTgtHp = -1;
    f.huntIdleRounds = -1;
    f.huntIdleTrack = false;
    f.huntIdleTargetActs = 0;
}
// Called for a mode 1 hunter within fight distance whose ped_info says IN_COMBAT (and who is not on the old
// 15 s/18 m standing path). Returns true when an idle action (close-in move or target switch) was issued.
// Bounded per visit: one sample every kHuntIdleSampleS (never per visit, also while due and cooling), two
// ped_ammo_get for a tracked ped, one ped_info for ambient/ally targets.
bool huntIdleCheck(Fighter& f, bool ally, const KeroHandle& tgt, const KeroVec3& tpos) {
    if (!handleValid(tgt)) return false;
    if (f.huntIdleStart <= 0.0) huntIdleRestart(f, tpos);
    // own displacement > 3 m: he is doing something, the window restarts (no API calls)
    if (dist3(f.huntIdlePos, f.pos) > kHuntIdleMoved) { huntIdleRestart(f, tpos); return false; }
    const bool canTrack = f.ammoFinite && f.gunHash != 0 && hasAmmoGet();
    if (g_huntNow - f.huntIdleSampleAt >= kHuntIdleSampleS) {
        f.huntIdleSampleAt = g_huntNow;
        if (canTrack) {
            bool inHand = false;
            const int r = huntTrackedRounds(f, inHand);
            if (r >= 0) {
                if (f.huntIdleTrack && f.huntIdleRounds >= 0 && r < f.huntIdleRounds) {
                    // strong: the tracked gun in hand fired during this window. Restart with the count just read as
                    // the new baseline, so shots right after this sample are seen too.
                    huntIdleRestart(f, tpos);
                    f.huntIdleRounds = r;
                    f.huntIdleTrack = true;
                    return false;
                }
                f.huntIdleRounds = r;
                f.huntIdleTrack = true;
            } else {  // tracked gun not in hand (or unreadable): no round evidence, long window
                f.huntIdleRounds = -1;
                f.huntIdleTrack = false;
            }
        }
        const int hp = huntTargetHealth(ally, tgt);
        if (hp >= 0) {
            if (f.huntIdleTgtHp < 0 || hp > f.huntIdleTgtHp) f.huntIdleTgtHp = hp;
            else if (hp < f.huntIdleTgtHp) {  // weak: target health fell (someone else can do that too)
                f.huntIdleTgtHp = hp;
                if (f.huntIdleWeak < kHuntIdleWeakMax) {
                    const int keepRounds = f.huntIdleRounds;
                    const bool keepTrack = f.huntIdleTrack;
                    huntIdleRestart(f, tpos, f.huntIdleWeak + 1);
                    f.huntIdleTgtHp = hp;
                    f.huntIdleRounds = keepRounds;
                    f.huntIdleTrack = keepTrack;
                    f.huntIdleSampleAt = g_huntNow;  // keep the 2 s sample spacing across a weak reset
                    return false;
                }
            }
        }
    }
    // Short window only while the tracked gun was read in hand; otherwise (no tracking, or another gun in hand) 12 s.
    const double window = (f.huntIdleTrack && f.huntIdleRounds >= 0) ? kHuntIdleWindowS : kHuntIdleNoTrackS;
    if (g_huntNow - f.huntIdleStart < window) return false;
    // weak: the target moved away during the window (capped like the health drops)
    if (dist3(f.huntIdleTgtPos, tpos) > kHuntIdleTgtMoved && f.huntIdleWeak < kHuntIdleWeakMax) {
        const int keepRounds = f.huntIdleRounds;
        const int keepHp = f.huntIdleTgtHp;
        const bool keepTrack = f.huntIdleTrack;
        huntIdleRestart(f, tpos, f.huntIdleWeak + 1);
        f.huntIdleRounds = keepRounds;
        f.huntIdleTgtHp = keepHp;
        f.huntIdleTrack = keepTrack;
        f.huntIdleSampleAt = g_huntNow;  // keep the 2 s sample spacing across a weak reset
        return false;
    }
    if (!f.huntIdle) {  // newly flagged idle: one detection episode (not a distinct-ped count); other-floor tells
        f.huntIdle = true;  // whether the diagnosis holds in game
        ++g_huntIdleDetects;
        if (std::fabs(tpos.z - f.pos.z) > kHuntIdleFloorDz) ++g_huntIdleUp;
    }
    if (g_huntNow < f.huntIdleCoolUntil) return false;  // cooling: keep sampling at 2 s spacing, no action
    if (f.huntIdleActs < kHuntIdlePedMax) {  // full-rate budget
        ++f.huntIdleActs;
        f.huntIdleCoolUntil = g_huntNow + kHuntIdleCoolS;
    } else {  // budget spent: slow retry for the rest of the hunt instead of stopping
        f.huntIdleCoolUntil = g_huntNow + kHuntIdleBackoffS;
    }
    if (f.huntIdleTargetActs < kHuntIdleTargetMax && huntOrderCloseIn(f, tpos)) {
        ++f.huntIdleTargetActs;
        ++g_huntIdleCloseIns;
        return true;
    }
    // close-in already failed on this target (or same floor and already within 5 m): take another reachable target,
    // preferring a similar height
    ++g_huntIdleSwitches;
    f.huntAvoid = tgt;  // existing avoid window; only used when nothing else is known
    f.huntAvoidUntil = g_huntNow + 16.0;
    f.huntTarget = KeroHandle{};
    f.huntMode = 0;
    f.huntClose = false;
    f.huntCloseUp = false;
    f.huntIdleSwitch = true;
    f.huntIdle = false;
    f.huntIdleStart = 0.0;
    f.huntIdleTargetActs = 0;
    f.huntNextAt = g_huntNow + kHuntIdleSwitchDelayS;  // a short pace only: he was idle, nothing to let him shoot
    return true;
}
void manhuntOne(Fighter& f, size_t idx, HuntSide side, HuntClaims& claims, int perLimit, const KeroVec3& pp) {
    const bool ally = side == HS_ALLY;
    if (manhuntExcluded(f)) { if (f.huntMode != 0) huntResetOrders(f); return; }  // order state only: the idle budget survives
    if (g_huntNow < f.huntNextAt) return;
    const float band = truceAreaRadius() + kHuntBandMargin;
    KeroVec3 tpos{};
    bool have = false;
    if (handleValid(f.huntTarget)) {
        have = huntTargetPos(f, ally, f.huntTarget, tpos, false);
        if (have && !ally && dist3(tpos, g_zoneCentre) > band) have = false;
        if (have && ally) {
            bool inScan = false;
            for (const AllyTarget& a : g_allyTargets)
                if (sameHandle(a.h, f.huntTarget)) { inScan = true; tpos = a.pos; break; }
            if (!inScan) have = false;
        }
        if (have && !ally) {
            // one validation call, only for a chosen ambient law target
            for (int i = 0; i < g_huntAmbientCount && have; ++i)
                if (sameHandle(g_huntAmbient[i], f.huntTarget)) { KeroVec3 vp{}; have = huntTargetPos(f, false, f.huntTarget, vp, true); tpos = vp; }
        }
    }
    if (have) { g_huntLastEnemyPos[side] = tpos; g_huntLastEnemyAt[side] = g_huntNow; }
    if (!have) {
        if (handleValid(f.huntTarget) || f.huntMode == 1 || f.huntMode == 2) huntIdleForgetTarget(f);
        f.huntTarget = KeroHandle{};
        f.huntClose = false;
        f.huntCloseUp = false;
        if (f.huntMode == 1 || f.huntMode == 2) f.huntMode = 0;
        KeroHandle best{};
        KeroVec3 bpos{};
        float bestD = 1e9f;
        // Nearest target that still has room; when every target is full, the nearest one anyway: nobody
        // searches while an enemy is known.
        KeroHandle over{};
        KeroVec3 overPos{};
        float overD = 1e9f;
        KeroHandle avoided{};  // just given up on: only when nothing else is known
        KeroVec3 avoidedPos{};
        const auto consider = [&](const KeroHandle& h, const KeroVec3& p) {
            if (!handleValid(h)) return;
            if (g_huntNow < f.huntAvoidUntil && sameHandle(h, f.huntAvoid)) { avoided = h; avoidedPos = p; return; }
            const float d = dist3(f.pos, p);
            // 0.5.13 idle-in-combat switch: prefer a target at a similar height (another floor is the usual cause)
            const float cost = f.huntIdleSwitch
                                   ? d + kHuntIdleSwitchBias * std::max(0.f, std::fabs(p.z - f.pos.z) - 3.f)
                                   : d;
            if (d < overD) { overD = d; over = h; overPos = p; }
            if (cost < bestD && claims.get(h) < perLimit) { bestD = cost; best = h; bpos = p; }
        };
        if (ally) {
            for (const AllyTarget& a : g_allyTargets) consider(a.h, a.pos);
        } else {
            for (const Fighter& o : g_fighters) {
                if (!huntIsEnemyProc(o, f, false)) continue;
                if (dist3(o.pos, g_zoneCentre) > band) continue;
                consider(o.h, o.pos);
            }
            // ambient police are enemies of the gangs only, never of truce police or a law faction
            for (int i = 0; side == HS_GANG && i < g_huntAmbientCount; ++i) {
                if (dist3(g_huntAmbientPos[i], g_zoneCentre) > band) continue;
                consider(g_huntAmbient[i], g_huntAmbientPos[i]);  // stored position: no ped_info during the pick
            }
        }
        if (!handleValid(best)) { best = over; bpos = overPos; }
        if (!handleValid(best)) { best = avoided; bpos = avoidedPos; }
        if (handleValid(best)) {
            if (!ally) {
                // validate the chosen ambient target once (fighters need no extra call)
                bool inF = false;
                for (const Fighter& o : g_fighters) if (o.alive && !o.despawned && sameHandle(o.h, best)) { inF = true; break; }
                if (!inF) {
                    KeroVec3 vp{};
                    if (!huntTargetPos(f, false, best, vp, true)) { f.huntNextAt = g_huntNow + 0.5; return; }
                    bpos = vp;
                }
            }
            f.huntTarget = best;
            tpos = bpos;
            have = true;
            claims.add(best);
            const float d0 = dist3(f.pos, tpos);
            f.huntBestDist = d0;
            f.huntBestAt = g_huntNow;
            f.huntTargetLast = tpos;
            f.huntLastPos = f.pos;
            f.huntStuck = 0;
            f.huntMode = 0;
            f.huntClose = false;
            f.huntCloseUp = false;
            f.huntSearchStep = 0;
            huntIdleForgetTarget(f);  // 0.5.13 idle-in-combat: target change restarts the per-target state
            f.huntIdleSwitch = false;
        }
    }
    if (!have) { huntSearch(f, int(idx), side, pp); f.huntDist = -1.f; return; }
    const float d = dist3(f.pos, tpos);
    f.huntDist = d;
    bool near = (f.huntMode == 1) ? (d <= kHuntFightOut) : (d <= kHuntFightIn);  // hysteresis 35 / 55 m
    // arrival: same floor within 6 m of the goal; another floor (stairs route) on the goal's floor within 6 m flat
    if (f.huntMode == 2 && f.huntClose &&
        (f.huntCloseUp ? (std::fabs(f.pos.z - f.huntGoal.z) <= 2.f && huntFlatDist(f.pos, f.huntGoal) <= 6.f)
                       : dist3(f.pos, f.huntGoal) <= 6.f)) {
        f.huntMode = 0;
        f.huntClose = false;
        f.huntCloseUp = false;
        near = d <= kHuntFightIn;
    }
    if (!near) {
        // progress: own displacement, target movement, or closing 3 m since the best sample
        if (dist3(f.huntLastPos, f.pos) > 3.f) { f.huntLastPos = f.pos; f.huntBestAt = g_huntNow; }
        else if (dist3(f.huntTargetLast, tpos) > 5.f) { f.huntTargetLast = tpos; f.huntBestAt = g_huntNow; }
        else if (d < f.huntBestDist - 3.f) { f.huntBestDist = d; f.huntBestAt = g_huntNow; }
        if (f.huntMode == 2 && !f.huntClose && g_huntNow - f.huntBestAt >= kHuntStuckS) {
            ++g_huntStuckTotal;
            ++f.huntStuck;
            g_api->ped_fight(g_api->context, f.h, f.huntTarget);  // fallback: fight from here
            ++g_huntOrders; ++g_huntFights;
            f.huntAvoid = f.huntTarget;
            f.huntAvoidUntil = g_huntNow + 16.0;
            f.huntTarget = KeroHandle{};
            f.huntMode = 1;
            f.huntOrderAt = g_huntNow;
            f.huntBestAt = g_huntNow;
            f.huntNextAt = g_huntNow + 8.0;  // let him shoot before the next order
            return;
        }
        const double since = g_huntNow - f.huntOrderAt;
        const bool fresh = f.huntMode != 2 || f.huntClose;
        if (fresh) {  // a new run starts its own stuck timer
            f.huntBestAt = g_huntNow;
            f.huntBestDist = d;
            f.huntLastPos = f.pos;
            f.huntTargetLast = tpos;
        }
        const bool need = fresh || since >= kHuntMoveRefreshS ||
                          (since >= kHuntMoveMinS && dist3(f.huntGoal, tpos) >= kHuntMoveMoved);
        if (need) huntOrderMove(f, tpos, false);
        return;
    }
    // Within fight distance.
    if (f.huntMode == 2 && f.huntClose &&
        g_huntNow - f.huntOrderAt < (f.huntCloseUp ? kHuntCloseFloorCapS : kHuntCloseCapS))
        return;  // still closing the last metres (longer cap for a stairs route to another floor)
    KeroPedInfoV1 pi{};
    pi.size = sizeof pi;
    const bool infoOk = hostPedInfo(f.h, &pi) == KEROSENE_OK && pi.alive;
    const bool inCombat = infoOk && (pi.flags & KEROSENE_PEDFLAG_IN_COMBAT);
    if (f.huntMode == 1) {
        // The game can report "in combat" for someone who just stands there, so he also closes in after 15 s
        // without moving when the target is not near.
        if (dist3(f.huntLastPos, f.pos) > 3.f) { f.huntLastPos = f.pos; f.huntStillAt = g_huntNow; }
        const bool standing = d > kHuntCloseDist + 6.f && g_huntNow - f.huntStillAt >= kHuntStandStillS;
        if (inCombat) f.huntBestAt = g_huntNow;
        else { f.huntIdle = false; f.huntIdleStart = 0.0; }  // not in combat: the old no-fight path below owns him
        if (inCombat && !standing) {
            // 0.5.13 idle-in-combat: IN_COMBAT alone is not proof he fights (IS_PED_IN_COMBAT(ped, 0) can stay set
            // while he stands there, e.g. target on another floor); a window without movement or fighting evidence
            // first closes in, then switches target (see huntIdleCheck for the evidence and caps).
            huntIdleCheck(f, ally, f.huntTarget, tpos);
            return;
        }
        if (standing || g_huntNow - f.huntBestAt >= kHuntCombatStallS) {
            // no fight for 8 s, or standing still for 15 s (wall or distance): close in first. Shared helper: the
            // target's real position on another floor (stairs), the 12 m point when farther, 5 m short when closer.
            if (huntOrderCloseIn(f, tpos)) return;
            // same floor and already within 5 m: nothing to close, re-issue ped_fight in place on the next visit
            f.huntMode = 0;
            f.huntClose = false;
            f.huntCloseUp = false;
            f.huntBestAt = g_huntNow;
        }
        return;
    }
    if (g_api->ped_fight(g_api->context, f.h, f.huntTarget) == KEROSENE_OK) { ++g_huntOrders; ++g_huntFights; }
    f.huntMode = 1;
    f.huntClose = false;
    f.huntCloseUp = false;
    f.huntOrderAt = g_huntNow;
    f.huntBestAt = g_huntNow;
    f.huntBestDist = d;
    f.huntTargetLast = tpos;
    f.huntLastPos = f.pos;
    f.huntStillAt = g_huntNow;
    f.huntIdle = false;      // a fresh idle-in-combat window starts on the next IN_COMBAT visit
    f.huntIdleStart = 0.0;
}
int huntLimit(int hunters, int targets) {
    return targets > 0 ? std::max(kHuntPerTargetMin, (hunters + targets - 1) / targets) : kHuntPerTargetMin;
}
void manhuntPass(double dt) {
    if (!g_manhunt || !g_api) return;
    const bool warSrv = g_warActive && g_truceActive && g_warPoliceTruce && g_live;
    const bool allySrv = g_allyActive && g_live;
    if (!warSrv && !allySrv) {
        if (g_huntServing) manhuntClearAll(false);
        return;
    }
    if (warSrv && !g_huntWarOn) { g_huntWarOn = true; ++g_huntWarStarts; }
    if (!warSrv) g_huntWarOn = false;
    if (allySrv && !g_huntAllyOn) {
        g_huntAllyOn = true;
        // order counters plus the idle-in-combat counters (detected, other-floor, close-ins, switches): diffs for the
        // ally summary, so an ally call ending never zeroes counters a running war hunt still reports
        const int now[9] = {g_huntOrders,        g_huntMoves,       g_huntFights,   g_huntSearches, g_huntStuckTotal,
                            g_huntIdleDetects,   g_huntIdleUp,      g_huntIdleCloseIns, g_huntIdleSwitches};
        for (int i = 0; i < 9; ++i) g_huntAllyBase[i] = now[i];
        g_huntAllyTime = 0.0;
    }
    if (!allySrv) g_huntAllyOn = false;
    if (warSrv) g_huntWarTime += dt;
    if (allySrv) g_huntAllyTime += dt;
    if (!g_huntServing) {
        g_huntServing = true;
        logf(KEROSENE_LOG_INFO, "manhunt: on (war truce hunters %s, ally hunters %s)", warSrv ? "on" : "off",
             allySrv ? "on" : "off");
    }
    const size_t total = g_fighters.size();
    if (total == 0) return;
    // One O(n) scan: claims, and hunters and targets per side (a side's targets are the other side).
    HuntClaims claims;
    int gangs = 0, gangHunters = 0, police = g_huntAmbientCount, policeHunters = 0, allyHunters = 0;
    const auto lawSide = [](const Fighter& o) {
        if (o.wantedCop) return false;
        return o.truceCop || o.faction == kPoliceFaction ||
               (o.faction >= 0 && o.faction < g_planCount && g_plans[o.faction].type == FT_LAW);
    };
    const auto gangSide = [](const Fighter& o) {
        return !o.truceCop && !o.wantedCop && o.faction >= 0 && o.faction < g_planCount && isPartnerFaction(o.faction);
    };
    for (const Fighter& o : g_fighters) {
        if (o.huntMode != 0 && handleValid(o.huntTarget)) claims.add(o.huntTarget);
        if (!o.alive || o.despawned) continue;
        const bool can = !manhuntExcluded(o);
        if (o.allyAssist) {
            if (can) ++allyHunters;
        } else if (lawSide(o)) {
            ++police;
            if (can) ++policeHunters;
        } else if (gangSide(o)) {
            ++gangs;
            if (can) ++gangHunters;
        }
    }
    const int limGang = huntLimit(gangHunters, police);
    const int limPolice = huntLimit(policeHunters, gangs);
    const int limAlly = huntLimit(allyHunters, int(g_allyTargets.size()));
    if (warSrv) {
        int done = 0;
        const size_t start = g_huntCursorWar % total;
        for (size_t k = 0; k < total && done < 2; ++k) {
            const size_t idx = (start + k) % total;
            Fighter& f = g_fighters[idx];
            g_huntCursorWar = (idx + 1) % total;
            if (f.allyAssist) continue;
            const bool gang = gangSide(f);
            if (!gang && !lawSide(f)) { if (f.huntMode != 0) huntResetOrders(f); continue; }
            // only fighters who can act now use up one of the two visits
            if (manhuntExcluded(f)) { if (f.huntMode != 0) huntResetOrders(f); continue; }
            if (g_huntNow < f.huntNextAt) continue;
            ++done;
            manhuntOne(f, idx, gang ? HS_GANG : HS_POLICE, claims, gang ? limGang : limPolice, KeroVec3{});
        }
    }
    if (allySrv) {
        int done = 0;
        const size_t start = g_huntCursorAlly % total;
        for (size_t k = 0; k < total && done < 1; ++k) {
            const size_t idx = (start + k) % total;
            Fighter& f = g_fighters[idx];
            if (!f.allyAssist) continue;
            ++done;
            g_huntCursorAlly = (idx + 1) % total;
            manhuntOne(f, idx, HS_ALLY, claims, limAlly, g_huntAllyCentre);
        }
    }
    if (allySrv) {  // allyRetargetAll does not run while hunting, so keep its engaged count current here
        int engaged = 0;
        for (const Fighter& f : g_fighters)
            if (f.allyAssist && f.alive && f.huntMode == 1) ++engaged;
        g_allyEngaged = engaged;
    }
    if (g_huntNow - g_huntLogAt >= 10.0) {
        g_huntLogAt = g_huntNow;
        int moving = 0, fighting = 0, searching = 0, idleInCombat = 0, targets = 0, totalHunt = 0;
        float sumD = 0.f;
        int nD = 0;
        HuntClaims tset;
        for (const Fighter& f : g_fighters) {
            if (f.huntMode == 0) {
                if (f.huntIdle) ++idleInCombat;  // flagged idle just before a target switch (mode 0 now)
                continue;
            }
            ++totalHunt;
            if (f.huntMode == 1) ++fighting;
            else if (f.huntMode == 2) ++moving;
            else if (f.huntMode == 3) ++searching;
            if (f.huntIdle) ++idleInCombat;
            if (f.huntDist >= 0.f) { sumD += f.huntDist; ++nD; }
            if (handleValid(f.huntTarget) && tset.get(f.huntTarget) == 0) { tset.add(f.huntTarget); ++targets; }
        }
        g_huntIdlePeds = idleInCombat;
        logf(KEROSENE_LOG_INFO,
             "manhunt: moving %d, fighting %d, searching %d, stuck so far %d, hunters %d, targets %d, avg dist %.0f m, "
             "orders %d, idle-in-combat %d flagged, detected %d (other-floor %d), close-ins %d, target switches %d",
             moving, fighting, searching, g_huntStuckTotal, totalHunt, targets, nD ? double(sumD / float(nD)) : -1.0,
             g_huntOrders, idleInCombat, g_huntIdleDetects, g_huntIdleUp, g_huntIdleCloseIns, g_huntIdleSwitches);
    }
}
void buildMenus() {
    void* ctx = g_api->context;
    g_syncedCount = 0;
    g_root = g_api->menu_create(ctx, "Ped War");
    if (!g_root) return;

    // 0.5.13 menu layout: existing page titles are kept because every saved key starts with the page title.
    // Rows that stay on their page keep their key. Rows that moved to another page leave a hidden owner on
    // their old page (see syncedToggle / syncedInt / syncedList above).
    g_zoneMenu = g_api->menu_create(ctx, "Ped War: War Zone");
    g_factionsMenu = g_api->menu_create(ctx, "Ped War: Factions");
    g_reinfMenu = g_api->menu_create(ctx, "Ped War: Reinforcements");
    g_youMenu = g_api->menu_create(ctx, "Ped War: You");
    // Hidden and never linked: this title is kept only so the hidden owner of "Max total peds" still builds
    // the old key "Ped War: Safety/Max total peds".
    g_safetyMenu = g_api->menu_create(ctx, "Ped War: Safety");
    g_combatMenu = g_api->menu_create(ctx, "Ped War: Combat");
    g_escMenu = g_api->menu_create(ctx, "Ped War: Escalation");
    g_trMenu = g_api->menu_create(ctx, "Ped War: Transport");
    g_allyMenu = g_api->menu_create(ctx, "Ped War: Ally assist");
    g_policeMenu = g_api->menu_create(ctx, "Ped War: Police");
    if (g_safetyMenu && KEROSENE_API_HAS(g_api, menu_set_visible))
        g_api->menu_set_visible(ctx, g_safetyMenu, 0);

    // ---- Ped War (root) ----
    g_startItem = g_api->add_action(ctx, g_root, "Start War",
                                    "Deploy the factions around you. Turns into Stop War while one runs.",
                                    onStartStop, nullptr);
    g_api->add_info(ctx, g_root, "Status", "Alive fighters, deaths and war time.", statusText, nullptr);
    g_api->add_action(ctx, g_root, "Clean up now", "Despawn everything this addon spawned.", onCleanNow, nullptr);
    addHeader(ctx, g_root, "Quick settings");
    saveItem(g_api->add_list(ctx, g_root, "Intensity", "How many fighters each faction starts with.",
                             kIntensityOptions, 3, g_intensity, onIntensity, nullptr));
    saveItem(g_api->add_int(ctx, g_root, "Zone radius", "War zone size in metres (50-300).",
                            g_radius, 50, 300, 10, "%d m", onRadius, nullptr));
    addHeader(ctx, g_root, "Pages");
    if (g_zoneMenu)
        g_api->add_link(ctx, g_root, "War Zone", "Zone mode, end condition, timer and moving war.", g_zoneMenu);
    if (g_factionsMenu)
        g_api->add_link(ctx, g_root, "Factions", "Who fights, how many and their models.", g_factionsMenu);
    if (g_combatMenu)
        g_api->add_link(ctx, g_root, "Combat", "Combat style, pursuit and finite ammo.", g_combatMenu);
    if (g_reinfMenu)
        g_api->add_link(ctx, g_root, "Reinforcements", "Waves, recruits, transport and ped limits.", g_reinfMenu);
    if (g_escMenu)
        g_api->add_link(ctx, g_root, "Escalation & aircraft",
                        "Timed weapon and vehicle tiers, aircraft and anti-air.", g_escMenu);
    if (g_policeMenu)
        g_api->add_link(ctx, g_root, "Police", "Police truce and wanted backup.", g_policeMenu);
    if (g_allyMenu)
        g_api->add_link(ctx, g_root, "Ally assist",
                        "Call local NPCs to fight surrounding law enforcement (off by default).", g_allyMenu);
    if (g_youMenu)
        g_api->add_link(ctx, g_root, "You & display", "Your role in the war and map blips.", g_youMenu);

    // ---- War Zone ----
    if (g_zoneMenu) {
        saveItem(g_api->add_list(ctx, g_zoneMenu, "Mode",
                                 "Keep the zone where it started, or move it with you. Fixed at start uses the "
                                 "creator or free camera's map position, at your height, when one is on (unverified in game).",
                                 kZoneOptions, 2, g_zoneMode, onZoneMode, nullptr));
        saveItem(g_api->add_list(ctx, g_zoneMenu, "End condition",
                                 "What finishes the war: the timer, the last side standing, or endless.",
                                 kEndOptions, 3, g_endCondition, onEndCondition, nullptr));
        saveItem(g_api->add_int(ctx, g_zoneMenu, "Duration", "War time in seconds when End condition is Timer.",
                                g_duration, 60, 600, 30, "%d s", onDuration, nullptr));
        addHeader(ctx, g_zoneMenu, "Moving war");
        syncedToggle(ctx, g_factionsMenu, g_zoneMenu, "Moving war",
                     "Follow mode only: while you drive, rival cars and crews clash on the road ahead and foot, "
                     "car and transport waves pause. Takes effect next war.",
                     g_movingWar, onMovingWar, nullptr);
        syncedList(ctx, g_factionsMenu, g_zoneMenu, "Skirmish spacing",
                   "Seconds (or distance driven) between rolling skirmishes. Takes effect next war.",
                   kMovingSpacingOptions, 3, g_movingSpacingIdx, onMovingSpacing, nullptr);
        syncedList(ctx, g_factionsMenu, g_zoneMenu, "Skirmish lead",
                   "How far ahead of your vehicle skirmishes spawn. Takes effect next war.",
                   kMovingLeadOptions, 3, g_movingLeadIdx, onMovingLead, nullptr);
    }

    // ---- Factions ----
    if (g_factionsMenu) {
        saveItem(g_api->add_list(ctx, g_factionsMenu, "Formation",
                                 "Which camps fight: gangs only, gangs against police, or random.",
                                 kFormationOptions, 3, g_formation, onFormation, nullptr));
        saveItem(g_api->add_int(ctx, g_factionsMenu, "Factions", "How many factions fight (2-4).",
                                g_factionCount, 2, 4, 1, "%d", onFactionCount, nullptr));
        // Per-faction gender (pw-female lane). Slot N applies to faction N whatever type fills it; animals
        // ignore it. 0.5.12+: vehicle, aircraft and boat crews spawned for a Female-only or Male-only faction
        // use a model from the faction's filtered pool (spawn_*_crew_model); Mixed, an empty pool, a host
        // without that API or a crew-model failure falls back to the category spawn.
        addHeader(ctx, g_factionsMenu, "Genders");
        saveItem(g_api->add_list(ctx, g_factionsMenu, "All factions",
                                 "Set every faction's gender at once. Mixed leaves each faction as it is below.",
                                 kGenderOptions, 3, g_allFactionsGender, onAllFactionsGender, nullptr));
        saveItem(g_api->add_list(ctx, g_factionsMenu, "Faction 1 gender",
                                 "Who fights for faction 1: mixed, female only or male only.",
                                 kGenderOptions, 3, g_factionGender[0], onFactionGender0, nullptr));
        saveItem(g_api->add_list(ctx, g_factionsMenu, "Faction 2 gender",
                                 "Who fights for faction 2: mixed, female only or male only.",
                                 kGenderOptions, 3, g_factionGender[1], onFactionGender1, nullptr));
        saveItem(g_api->add_list(ctx, g_factionsMenu, "Faction 3 gender",
                                 "Who fights for faction 3: mixed, female only or male only.",
                                 kGenderOptions, 3, g_factionGender[2], onFactionGender2, nullptr));
        saveItem(g_api->add_list(ctx, g_factionsMenu, "Faction 4 gender",
                                 "Who fights for faction 4: mixed, female only or male only.",
                                 kGenderOptions, 3, g_factionGender[3], onFactionGender3, nullptr));
        addHeader(ctx, g_factionsMenu, "Models");
        saveItem(g_api->add_toggle(ctx, g_factionsMenu, "Use locals",
                                   "Use ambient local models instead of gang members. Each faction gets its own pool.",
                                   g_useLocals, onUseLocals, nullptr));
        saveItem(g_api->add_toggle(ctx, g_factionsMenu, "Include animals",
                                   "Add a hostile animal pack to the war.", g_includeAnimals, onAnimals, nullptr));
    }

    // ---- Combat ----
    if (g_combatMenu) {
        syncedList(ctx, g_factionsMenu, g_combatMenu, "Combat style",
                   "How spawned fighters fight: Assault, Stand or Cover.",
                   kCombatOptions, 3, g_combatStyle, onCombatStyle, nullptr);
        if (kSpawnCoverSupported)
            syncedToggle(ctx, g_factionsMenu, g_combatMenu, "Spawn near cover",
                         "Prefer spawn spots shielded from the nearest enemy; may be slightly slower.",
                         g_spawnCover, onSpawnCover, nullptr);
        else
            g_api->add_info(ctx, g_combatMenu, "Spawn near cover",
                            "Prefer spawn spots shielded from the nearest enemy.", coverInfoText, nullptr);
        addHeader(ctx, g_combatMenu, "Pursuit");
        saveItem(g_api->add_toggle(ctx, g_combatMenu, "Pursue enemies",
                                   "Move out-of-range or idle fighters toward the enemy so distant factions engage.",
                                   g_pursue, onPursue, nullptr));
        saveItem(g_api->add_int(ctx, g_combatMenu, "Engage range",
                                "Pursuit stops and the fighter fights at this distance (20-120 m).", g_engageRange, 20,
                                120, 5, "%d m", onEngageRange, nullptr));
        saveItem(g_api->add_list(ctx, g_combatMenu, "Pursuit",
                                 "Squad: the faction picks a target. Individual: each fighter chases its own.",
                                 kPursuitOptions, 2, g_pursuitMode, onPursuitMode, nullptr));
        // 0.5.5 finite ammo: self-contained rows. Without ped_ammo_set the toggle shows off and logs once;
        // the budget/empty rows stay visible so the saved values survive a Kerosene without the ABI.
        addHeader(ctx, g_combatMenu, "Ammo");
        if (hasAmmoSet())
            saveItem(g_api->add_toggle(ctx, g_combatMenu, "Finite Ammo",
                                       "Every fighter gets a fixed ammo budget per war and runs out of it. Off by default. Takes effect next war.",
                                       g_finiteAmmo, onFiniteAmmo, nullptr));
        else
            g_api->add_info(ctx, g_combatMenu, "Finite Ammo", "Needs a newer Kerosene (ped_ammo_set).",
                            ammoInfoText, nullptr);
        saveItem(g_api->add_list(ctx, g_combatMenu, "Ammo per Fighter",
                                 "Rounds each fighter starts a war with. Explosive launchers get a twelfth (at least 3). Takes effect next war.",
                                 kAmmoBudgetOptions, 4, g_ammoBudgetIdx, onAmmoBudget, nullptr));
        saveItem(g_api->add_list(ctx, g_combatMenu, "When Empty",
                                 "What a fighter does with an empty gun: Melee, Retreat to the anchor, or Resupply at the anchor. Takes effect next war.",
                                 kAmmoEmptyOptions, 3, g_ammoEmpty, onAmmoEmpty, nullptr));
    }

    // ---- Escalation (Escalation & aircraft) ----
    if (g_escMenu) {
        addHeader(ctx, g_escMenu, "Tiers");
        saveItem(g_api->add_toggle(ctx, g_escMenu, "Escalation",
                                   "Raise the war's weapons and vehicles every step minutes. Off by default.",
                                   g_escalation, onEscalation, nullptr));
        saveItem(g_api->add_int(ctx, g_escMenu, "Step every", "Minutes per tier (1-10).", g_escStepMin, 1, 10, 1,
                                "%d min", onEscStep, nullptr));
        saveItem(g_api->add_int(ctx, g_escMenu, "Max tier",
                                "Highest tier the war reaches (1-4). Aircraft needs 3 or more. Snapshotted at war start.",
                                g_escMaxTier, 1, 4, 1, "%d", onEscMaxTier, nullptr));
        saveItem(g_api->add_int(ctx, g_escMenu, "Start tier", "Tier the war begins at (0-2).", g_escStartTier, 0, 2,
                                1, "%d", onEscStartTier, nullptr));
        saveItem(g_api->add_toggle(ctx, g_escMenu, "Upgrade existing fighters",
                                   "Re-arm living fighters with the new tier's weapons when the tier rises. With "
                                   "Finite Ammo on, fighters that still have their gun keep it.",
                                   g_escUpgrade, onEscUpgrade, nullptr));
        addHeader(ctx, g_escMenu, "Aircraft");
        if (hasAircraft()) {
            saveItem(g_api->add_toggle(ctx, g_escMenu, "Aircraft",
                                       "Send air waves on their own timer once the war reaches tier 3. Needs "
                                       "Escalation on and Max tier 3 or more. Off by default.",
                                       g_escAircraft, onEscAircraft, nullptr));
            saveItem(g_api->add_int(ctx, g_escMenu, "Max aircraft", "How many aircraft may be alive at once (1-2).",
                                    g_escMaxAir, 1, 2, 1, "%d", onEscMaxAir, nullptr));
            saveItem(g_api->add_list(ctx, g_escMenu, "Aircraft behaviour",
                                     "Circle & shoot: orbit the fight and fire. Land & rappel: drop fighters off. "
                                     "Passengers also try a stronger seat gun (T2 rifles, T3/T4 M350 then rifles) "
                                     "before the normal seat gun; seat use of rifles/MGs is unverified in game. "
                                     "Firing from the seats needs a newer Kerosene and is unverified in game.",
                                     kAirModeOptions, 2, g_escAirMode, onEscAirMode, nullptr));
        } else {
            g_api->add_info(ctx, g_escMenu, "Aircraft",
                            "Needs a newer Kerosene with the World API air extension.", missingWorldText, nullptr);
        }
        saveItem(g_api->add_toggle(ctx, g_escMenu, "Anti-air (gangs)",
                                   "Gang factions put rocket gunners on incoming aircraft while Escalation is on and "
                                   "Max tier is 3 or more. A gunner without a launcher in hand is re-armed (up to "
                                   "3 tries), then returns to normal orders. A dry gunner follows When Empty.",
                                   g_aaGangs, onAaGangs, nullptr));
    }

    // ---- Reinforcements ----
    if (g_reinfMenu) {
        addHeader(ctx, g_reinfMenu, "Foot waves");
        saveItem(g_api->add_toggle(ctx, g_reinfMenu, "Foot waves", "Send a reinforcement wave now and then.",
                                   g_waves, onWaves, nullptr));
        saveItem(g_api->add_int(ctx, g_reinfMenu, "Wave interval", "Seconds between reinforcement waves.",
                                g_waveInterval, 20, 120, 5, "%d s", onWaveInterval, nullptr));
        saveItem(g_api->add_int(ctx, g_reinfMenu, "Peds per wave", "How many peds each wave brings.",
                                g_waveSize, 1, 8, 1, "%d", onWaveSize, nullptr));
        saveItem(g_api->add_int(ctx, g_reinfMenu, "Max alive", "Waves stop while this many fighters are alive (cap 40).",
                                g_maxAliveWave, 4, 40, 1, "%d", onMaxAliveWave, nullptr));
        addHeader(ctx, g_reinfMenu, "Car waves");
        if (hasCars()) {
            saveItem(g_api->add_toggle(ctx, g_reinfMenu, "Car waves",
                                       "Send cars with an armed crew toward the fighting now and then.",
                                       g_carWaves, onCarWaves, nullptr));
            saveItem(g_api->add_int(ctx, g_reinfMenu, "Car interval", "Seconds between car waves.",
                                    g_carInterval, 30, 180, 10, "%d s", onCarInterval, nullptr));
            saveItem(g_api->add_int(ctx, g_reinfMenu, "Cars per wave", "How many cars each wave brings (1-3).",
                                    g_carsPerWave, 1, 3, 1, "%d", onCarsPerWave, nullptr));
            saveItem(g_api->add_int(ctx, g_reinfMenu, "Crew per car", "Armed crew in each car (2-4).",
                                    g_crewPerCar, 2, 4, 1, "%d", onCrewPerCar, nullptr));
            saveItem(g_api->add_int(ctx, g_reinfMenu, "Max cars alive",
                                    "Stop sending cars at this many (cap 12).", g_maxCarsAlive, 1, 6, 1, "%d",
                                    onMaxCarsAlive, nullptr));
            saveItem(g_api->add_toggle(ctx, g_reinfMenu, "Police cars",
                                       "One car per wave is a police car with law crew.", g_policeCars,
                                       onPoliceCars, nullptr));
        } else {
            g_api->add_info(ctx, g_reinfMenu, "Car waves", "Vehicle reinforcements.", carInfoText, nullptr);
        }
        addHeader(ctx, g_reinfMenu, "Recruits");
        syncedInt(ctx, g_factionsMenu, g_reinfMenu, "Ambient recruits",
                  "Adopt nearby gang and law peds into the war; 0 turns it off (0-24).",
                  g_ambientRecruits, 0, 24, 1, "%d", onAmbientRecruits, nullptr);
        syncedInt(ctx, g_factionsMenu, g_reinfMenu, "Recruit radius",
                  "How far around the zone recruits are taken (50-300 m; 0 follows the zone radius).",
                  g_recruitRadius >= 50 ? g_recruitRadius : g_radius, 50, 300, 10, "%d m",
                  onRecruitRadius, nullptr);
        addHeader(ctx, g_reinfMenu, "Transport");
        if (g_trMenu)
            g_api->add_link(ctx, g_reinfMenu, "Transport", "Boats, parachute drops, plane landings and trains.",
                            g_trMenu);
        addHeader(ctx, g_reinfMenu, "Population limits");
        syncedInt(ctx, g_safetyMenu, g_reinfMenu, "Max total peds",
                  "Cap on peds owned at once (8-512). Also limited by Kerosene's Max World Peds setting (default 48).",
                  g_maxTotal, KEROSENE_WORLD_PEDS_MIN, KEROSENE_WORLD_PEDS_MAX, 4, "%d", onMaxTotal, nullptr);
        g_api->add_info(ctx, g_reinfMenu, "World ped cap",
                        "Effective cap: the smaller of Max total peds and Kerosene's Max World Peds setting (default 48).",
                        capText, nullptr);
    }

    // ---- Transport ----
    if (g_trMenu) {
        if (hasBoatsApi())
            saveItem(g_api->add_toggle(ctx, g_trMenu, "Boats",
                                       "Land a boat crew at the nearest shore. Off by default.", g_trBoatWaves,
                                       onTrBoats, nullptr));
        else
            g_api->add_info(ctx, g_trMenu, "Boats", "Boat transport.", transportInfoText, nullptr);
        if (hasDropApi())
            saveItem(g_api->add_toggle(ctx, g_trMenu, "Parachute drops",
                                       "Drop a plane crew on the faction at tier 3 or with Escalation off.",
                                       g_trDropWaves, onTrDrops, nullptr));
        else
            g_api->add_info(ctx, g_trMenu, "Parachute drops", "Aircraft paradrops.", transportInfoText, nullptr);
        if (hasPlaneApi())
            saveItem(g_api->add_toggle(ctx, g_trMenu, "Plane landings",
                                       "Land a plane at an airport within 600 m at tier 4 and drop the crew. Off by default.",
                                       g_trPlaneWaves, onTrPlanes, nullptr));
        else
            g_api->add_info(ctx, g_trMenu, "Plane landings", "Airport landings.", transportInfoText, nullptr);
        saveItem(g_api->add_list(ctx, g_trMenu, "Choose transport by area",
                                 "Auto: the most terrain-appropriate option half the time, otherwise a car. Cars "
                                 "only: always a car. Mixed: rotate the available options.",
                                 kTrModeOptions, 3, g_trMode, onTrMode, nullptr));
        g_api->add_info(ctx, g_trMenu, "Trains (disabled: unsafe)",
                        "Disabled: the train native is unsafe in this game build.",
                        transportInfoText, nullptr);
        g_api->add_info(ctx, g_trMenu, "Limits",
                        "Transport counts against the vehicle cap; at most one of each transport type at a time.",
                        transportInfoText, nullptr);
    }

    // ---- Police ----
    if (g_policeMenu) {
        // 0.5.6 police truce: saved rows, snapshotted at startWar. Works in every formation; a law war faction acts
        // as police, partners are the gang/local factions. Moved from the Factions page; the hidden owners stay
        // there under the old key.
        addHeader(ctx, g_policeMenu, "Police truce");
        syncedToggle(ctx, g_factionsMenu, g_policeMenu, "Police truce",
                     "Enough ambient police in the area make the partner gangs hold fire against each other while "
                     "a share keeps fighting. A law faction counts as police; truce police take ped slots. Takes "
                     "effect next war.",
                     g_policeTruce, onPoliceTruce, nullptr);
        syncedList(ctx, g_factionsMenu, g_policeMenu, "Police needed",
                   "Ambient police in the area needed to start a truce. Takes effect next war.",
                   kPoliceNeededOptions, 5, g_policeNeededIdx, onPoliceNeeded, nullptr);
        syncedList(ctx, g_factionsMenu, g_policeMenu, "Truce holdouts",
                   "Share of each gang that keeps fighting during a truce. Takes effect next war.",
                   kTruceHoldoutOptions, 4, g_truceHoldoutIdx, onTruceHoldouts, nullptr);
        saveItem(g_api->add_toggle(ctx, g_policeMenu, "Manhunt",
                                   "Truce gangs and truce police run at their enemies instead of waiting, and Ally assist "
                                   "allies look for police up to 150 m away. Unverified in game.",
                                   g_manhunt, onManhunt, nullptr));
        syncedList(ctx, g_factionsMenu, g_policeMenu, "Truce area",
                   "Area around the zone where police count for the truce, never smaller than the war zone. A "
                   "wider area starts truces more often and keeps them longer; beyond your nearby list it needs a "
                   "newer Kerosene. Takes effect next war.",
                   kTruceAreaOptions, 4, g_truceAreaIdx, onTruceArea, nullptr);
        // 0.5.7 moving war rows moved to War Zone; the wanted backup rows (0.5.8) moved here from Factions.
        addHeader(ctx, g_policeMenu, "Wanted backup");
        syncedToggle(ctx, g_factionsMenu, g_policeMenu, "Wanted backup",
                     "While you are wanted, nearby police become targets for your partner gangs (needs at least "
                     "one gang or local faction). Takes effect next war.",
                     g_wantedBackup, onWantedBackup, nullptr);
        syncedList(ctx, g_factionsMenu, g_policeMenu, "Backup radius",
                   "How far around you police are adopted and partners engage them. Takes effect next war.",
                   kBackupRadiusOptions, 3, g_backupRadiusIdx, onBackupRadius, nullptr);
        syncedList(ctx, g_factionsMenu, g_policeMenu, "Vehicle busters",
                   "Share of partner gang fighters that carry a launcher for police cars. They may also fire it at "
                   "people on foot. Takes effect next war.",
                   kBusterOptions, 3, g_bustersIdx, onBusters, nullptr);
    }

    // ---- Ally assist ----
    if (g_allyMenu) {
        g_api->add_action(ctx, g_allyMenu, "Call local allies",
                          "Spawn the local ally group around you to fight surrounding ambient law. Same as the hotkey.",
                          onAllyCallAction, nullptr);
        g_api->add_action(ctx, g_allyMenu, "Stop ally assist", "End the ally encounter now and clean up the allies.",
                          onAllyStopAction, nullptr);
        addHeader(ctx, g_allyMenu, "Settings");
        saveItem(g_api->add_toggle(ctx, g_allyMenu, "Ally assist",
                                   "Off by default. On: the hotkey or Call local allies spawns local NPCs to fight "
                                   "ambient law around you, in or out of a war. Whether the game's law AI reacts to "
                                   "them is unverified in game.",
                                   g_allyAssistEnabled, onAllyEnable, nullptr));
        saveItem(g_api->add_toggle(ctx, g_allyMenu, "Auto-offer",
                                   "When ambient law keeps you surrounded (checked every few seconds), a corner note "
                                   "offers to press the call hotkey (it never spawns on its own). Skipped during a police truce, wanted "
                                   "backup, moving war or cooldown.",
                                   g_allyAutoOffer, onAllyAutoOffer, nullptr));
        saveItem(g_api->add_list(ctx, g_allyMenu, "Ally number",
                                 "How many locals one call spawns: 3, 5, 7, 10, 15 or 20 in small groups (up to 3) "
                                 "1.5 s apart. Shares the ped cap and war reserves with a war: when there is less "
                                 "room, only what fits spawns and a note says so. Large calls are unverified in game.",
                                 kAllyCountNames, 6, g_allyCountIdx, onAllyCount, nullptr));
        saveItem(g_api->add_toggle(ctx, g_allyMenu, "Keep allies in the search circle",
                                   "While you are inside a police search area, spawn allies near you inside it when "
                                   "possible. Some may still land outside it, and they may leave while fighting. "
                                   "Unverified in game; needs a newer Kerosene.",
                                   g_allyHeatCircle, onAllyHeatCircle, nullptr));
    }

    // ---- You (You & display) ----
    if (g_youMenu) {
        saveItem(g_api->add_list(ctx, g_youMenu, "Role",
                                 "Watching keeps you out of the fight; Target makes you the enemy. While you are "
                                 "wanted, every gang faction is your ally in every role.",
                                 kRoleOptions, 3, g_role, onRole, nullptr));
        saveItem(g_api->add_toggle(ctx, g_youMenu, "Keep wanted down",
                                   "Clear the wanted level about once a second, only if it was 0 when the war began. "
                                   "Paused while Wanted backup is armed for the war; it resumes next war.",
                                   g_keepWanted, onKeepWanted, nullptr));
        saveItem(g_api->add_toggle(ctx, g_youMenu, "Faction blips", "Blips above the fighters.",
                                   g_blips, onBlips, nullptr));
    }
    // "Ped War: Safety" has no visible rows any more: Clean up now is on the root page, World ped cap is on
    // Reinforcements and Max total peds is there with its hidden owner on the Safety page.
}

int32_t addonInit(const KeroseneApiV1* api) {
    if (!api) return KEROSENE_BAD_ARG;
    g_api = api;
    registerAllyHotkey();
    g_live = false;
    g_cancelSpawn = true;
    ++g_warEpoch;
    // 0.5.4: a reload starts a new session: forget learned hash failures and reset both once-per-session
    // summary guards. War start/ stop no longer touch this memo.
    {
        std::lock_guard<std::mutex> lock(g_weaponMutex);
        for (int i = 0; i < g_weaponFailUsed; ++i) g_weaponFails[i] = WeaponHashFail{};
        g_weaponFailUsed = 0;
        g_weaponBlacklisted = 0;
    }
    g_sessionWeaponSummaryLogged = false;
    g_sessionLearnedSummaryLogged = false;
    for (int i = 0; i < T4K_KIND_COUNT; ++i) g_t4KindGiven[i].store(0);  // 0.5.13 gear-weapons: T4 mix counts
    // 0.5.12: no-weapon fallback counters start at zero on a reload (rate stamps are steady-clock, session-wide).
    g_armNoWeaponSeen = 0;
    g_meleeFallbackGiven = 0;
    g_meleeFallbackFailed = 0;
    logSessionWeaponSummary();
    // pw-female lane: the model-fail memo and the per-faction gender warnings are session-scoped too.
    {
        std::lock_guard<std::mutex> lock(g_modelFailMutex);
        for (int i = 0; i < g_modelFailUsed; ++i) g_modelFails[i] = ModelFail{};
        g_modelFailUsed = 0;
        g_modelBlacklisted = 0;
        g_modelFailSummaryLogged = false;
    }
    for (int i = 0; i < kMaxFactions; ++i) g_genderWarnLogged[i] = false;
    g_warActive = false;
    g_startItem = 0;
    g_fighters.clear();
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        g_pending.clear();
    }
    g_sidesMade = false;
    for (int i = 0; i < kSideCount; ++i) g_sides[i] = 0;
    for (int i = 0; i < kMaxFactions; ++i) g_holdoutSides[i] = 0;
    // 0.5.6 police truce runtime state starts clean; the saved settings are clamped below.
    g_truceActive = false;
    g_truceTimer = 0.0;
    g_truceStartAt = 0.0;
    g_truceCooldownUntil = 0.0;
    g_truceNoPoliceSec = 0.0;
    g_truceAmbient = 0;
    g_truceAmbientFoot = 0;
    g_truceAmbientInVeh = 0;
    g_truceAmbientPeak = 0;
    g_truceStarts = g_trucePoliceKilled = g_trucePoliceReleased = 0;
    g_truceSeconds = 0.0;
    g_truceRelFailLogged = false;
    g_truceReleaseWarnAt = g_truceAdoptWarnAt = g_truceCapWarnAt = g_truceStartWarnAt = -1e9;
    g_truceScanWarnAt = -1e9;
    g_truceNoWideLogged = false;
    g_truceWideReclaimUntil = 0.0;
    g_warPoliceTruce = false;
    g_warTruceNeed = 4;
    g_warTruceHoldoutPct = 25;
    g_warTruceArea = 0;
    g_warEscMaxTier = 4;  // 0.5.13 M1
    g_backupNoPartnerLogged = false;
    g_recruitLawBackupLogged = false;
    // 0.5.8 wanted backup runtime state starts clean; the saved settings are clamped below.
    g_warWantedBackup = false;
    g_warBackupRadius = 200;
    g_warBustersPct = 25;
    g_backupTimer = 0.0;
    g_backupWantedAt = -1e9;
    g_backupEpisode = false;
    g_backupLooking = false;
    g_backupLookStartAt = 0.0;
    g_wantedSnap = WantedSnapshot{};
    g_backupOrderTimer = 0.0;
    g_backupOrderCursor = 0;
    g_backupStarts = g_backupCopsAdopted = g_backupCopsKilled = g_backupCopsReleased = 0;
    g_backupOrders = g_backupBusterOrders = 0;
    g_backupBustersArmed = g_backupBustersFallback = 0;
    g_backupSeconds = 0.0;
    for (int i = 0; i < kMaxFactions; ++i) g_backupBusterCounter[i] = 0;
    g_backupAdoptWarnAt = g_backupCapWarnAt = g_backupReleaseWarnAt = g_backupArmWarnAt = -1e9;
    {
        std::lock_guard<std::mutex> lock(g_busterArmMutex);
        g_busterArmResults.clear();
    }
    g_busterArmQueued.clear();
    g_busterArmBusy = false;  // a result still in flight from before is dropped by its stale job id / epoch
    g_busterArmJobId = 0;
    g_backupOrderLogAt = -1e9;
    g_upgradeNextAt = 0.0;
    // 0.5.13 (D)
    g_boatFailValid = false;  // 0.5.13 (C)
    g_boatFailPos = KeroVec3{};
    for (int i = 0; i < kSideCount; ++i) g_crewModelFailed[i].store(false);
    {
        // 0.5.13 review low: no pending arm/upgrade work survives a re-init.
        std::lock_guard<std::mutex> lock(g_armMutex);
        g_armPending.clear();
        g_upgradeActive.clear();  // lane 1: no in-flight upgrade mark survives this boundary
    }
    g_armBusy = false;
    g_armBusyEpoch.store(0);
    g_upgradeKept = 0;
    g_upgradeRearmed = 0;
    resetWaveReserve(g_warEpoch.load());  // 0.5.13 review M1
    // 0.5.7 moving war runtime state starts clean; the saved settings are clamped below.
    for (MovingSkirmish& s : g_moving) s = MovingSkirmish{};
    {
        std::lock_guard<std::mutex> lock(g_movingMutex);
        g_movingQueue.clear();
        g_movingProbeQueue.clear();
    }
    g_movingJobs = 0;
    g_movingReserve = 0;
    g_movingLimitHit = false;
    g_warMoving = false;
    g_warMovingSpacing = 20;
    g_warMovingLead = 180;
    g_movingRolling = false;
    g_movingFastSec = g_movingSlowSec = 0.0;
    g_movingSampleTimer = 0.0;
    g_movingSampleTime = 0.0;
    g_movingSamplePos = KeroVec3{};
    g_movingHaveSample = false;
    g_movingHaveDir = false;
    g_movingDir = KeroVec3{};
    g_movingProbeInFlight = false;
    g_movingProbeDone = false;
    g_movingProbeOk = false;
    g_movingProbeVeh = KEROSENE_HANDLE_NONE;
    g_movingProbeAt = -1e9;
    g_movingPlayerTimer = 0.0;
    g_movingHaveTickPos = false;
    g_movingLastTickPos = KeroVec3{};
    g_movingSinceLastTime = 0.0;
    g_movingSinceLastDist = 0.f;
    g_movingLogTimer = 0.0;
    {
        std::lock_guard<std::mutex> lock(g_carNodeMutex);
        g_movingNodeUses.clear();
    }
    g_movingSerial = 0;
    g_movingSent = g_movingConverted = g_movingCarsGone = 0;
    g_movingLastPair[0] = g_movingLastPair[1] = -1;
    g_movingPairCursor = 0;
    for (int i = 0; i < kSideCount; ++i) g_movingCarStyle[i] = 0;
    g_movingNoNodeAt = g_movingRivalNodeAt = g_movingBudgetAt = -1e9;
    g_movingVehLimitAt = g_movingSpawnFailAt = g_movingLandAt = g_movingNoPairAt = -1e9;
    g_movingTruceCancelAt = -1e9;
    g_movingProbeAt = -1e9;
    g_world = hasWorld(api);

    if (!KEROSENE_API_HAS(api, menu_create) || !KEROSENE_API_HAS(api, add_info) ||
        !KEROSENE_API_HAS(api, register_tick) || !KEROSENE_API_HAS(api, post_job) ||
        !KEROSENE_API_HAS(api, add_action) || !KEROSENE_API_HAS(api, add_list) ||
        !KEROSENE_API_HAS(api, add_int) || !KEROSENE_API_HAS(api, add_toggle) ||
        !KEROSENE_API_HAS(api, add_link) || !KEROSENE_API_HAS(api, item_set_label) ||
        !KEROSENE_API_HAS(api, item_set_saved))
        return KEROSENE_UNSUPPORTED_ABI;

    g_radius = clampInt(g_radius, 50, 300);
    g_engageRange = clampInt(g_engageRange, 20, 120);
    g_maxTotal = clampInt(g_maxTotal, KEROSENE_WORLD_PEDS_MIN, KEROSENE_WORLD_PEDS_MAX);
    g_escStepMin = clampInt(g_escStepMin, 1, 10);
    g_escMaxTier = clampInt(g_escMaxTier, 1, 4);
    g_escStartTier = clampInt(g_escStartTier, 0, std::min(2, g_escMaxTier));
    g_escMaxAir = clampInt(g_escMaxAir, 1, 2);
    g_escAirMode = clampInt(g_escAirMode, 0, 1);
    g_ambientRecruits = clampInt(g_ambientRecruits, 0, 24);
    g_allFactionsGender = clampInt(g_allFactionsGender, 0, 2);
    for (int i = 0; i < kMaxFactions; ++i) g_factionGender[i] = clampInt(g_factionGender[i], 0, 2);
    if (g_recruitRadius != 0) g_recruitRadius = clampInt(g_recruitRadius, 50, 300);
    g_aaGangs = g_aaGangs ? 1 : 0;
    g_trMode = clampInt(g_trMode, 0, 2);
    g_trBoatWaves = g_trBoatWaves ? 1 : 0;
    g_trDropWaves = g_trDropWaves ? 1 : 0;
    g_trPlaneWaves = g_trPlaneWaves ? 1 : 0;
    g_trTrainWaves = 0;  // ignore the saved value: train spawn is unsafe in this game build
    // 0.5.5 finite ammo: clamp the saved values; a Kerosene without ped_ammo_set shows the row as unavailable.
    g_finiteAmmo = g_finiteAmmo ? 1 : 0;
    g_ammoBudgetIdx = clampInt(g_ammoBudgetIdx, 0, 3);
    g_ammoEmpty = clampInt(g_ammoEmpty, 0, 2);
    // 0.5.6 police truce: clamp the saved values (indices into kPoliceNeededChoices / kTruceHoldoutChoices).
    // 0.5.10: kPoliceNeededChoices has 5 entries; a saved index from 0..3 now maps to 1/2/4/6 (see the table at the top).
    g_policeTruce = g_policeTruce ? 1 : 0;
    g_policeNeededIdx = clampInt(g_policeNeededIdx, 0, 4);
    g_truceHoldoutIdx = clampInt(g_truceHoldoutIdx, 0, 3);
    g_truceAreaIdx = clampInt(g_truceAreaIdx, 0, 3);  // 0.5.13 truce area: 0 = Warzone only .. 300 m
    // 0.5.7 moving war: clamp the saved values (indices into kMovingSpacingChoices / kMovingLeadChoices).
    g_movingWar = g_movingWar ? 1 : 0;
    g_movingSpacingIdx = clampInt(g_movingSpacingIdx, 0, 2);
    g_movingLeadIdx = clampInt(g_movingLeadIdx, 0, 2);
    g_wantedBackup = g_wantedBackup ? 1 : 0;
    g_backupRadiusIdx = clampInt(g_backupRadiusIdx, 0, 2);
    g_bustersIdx = clampInt(g_bustersIdx, 0, 2);
    // 0.5.13 large calls: old saved indices 0-2 (3/5/7 allies) keep their meaning; 3-5 are 10/15/20.
    g_allyCountIdx = clampInt(g_allyCountIdx, 0, kAllyCountOptionCount - 1);
    g_rndState = unsigned(std::time(nullptr)) | 1u;

    void* ctx = api->context;
    if (!g_world) {
        const KeroMenu page = api->menu_create(ctx, "Ped War");
        if (!page) return KEROSENE_ERROR;
        api->add_info(ctx, page, "Ped War", "World API required.", missingWorldText, nullptr);
        g_live = true;
        logLine(KEROSENE_LOG_WARNING, "this Kerosene has no World API; showing the requirement row.");
        return KEROSENE_OK;
    }

    buildMenus();
    if (!g_root) return KEROSENE_ERROR;
    refreshStartLabel();

    if (api->register_tick(ctx, [](void*, double dt) {
            // 0.5.13 perf (idle ticks): QPC timing of the non-war path and its sections. When no war runs, the slow-tick
            // breakdown `pedwar: tick N ms (idle): ...` is logged when the tick took at least 5 ms, at most once per 10 s.
            const long long tickStart = qpcNow();
            const bool warThisTick = g_live && g_warActive;
            IdleTickMs ms;
            // 0.5.13-dev perf spread: one shared ped_info budget per UI tick, and the UI fiber's ped_info calls
            // are counted for the 10 s war summary (worker-fiber calls stay out via tlPedInfoCounting).
            pedInfoBudgetReset();
            tlPedInfoCounting = true;
            {
                MsAcc a(&ms.pending);
                drainPending();
            }
            {
                MsAcc a(&ms.cars);
                drainCars();
            }
            {
                MsAcc a(&ms.moving);
                drainMoving();
            }
            {
                MsAcc a(&ms.aircraft);
                drainAircraft();
            }
            {
                MsAcc a(&ms.transports);
                drainTransports();
            }
            // 0.5.13 review H1: the ally-assist clock runs with no war active too, and the pass is called from
            // this outer tick regardless of the war state (no double call: tickWar no longer calls it).
            if (g_live) g_uiNow += dt;  // 0.5.13-dev perf spread: poll schedule clock, runs with or without a war
            if (g_live) g_allyNow += dt;  // 0.5.13 review 2: separate monotonic ally clock (g_elapsed stays war-only)
            if (g_live) g_huntNow += dt;  // 0.5.13 manhunt: one monotonic clock for all hunt timers (standalone + war)
            if (g_warActive && g_live) tickWar(dt);
            if (g_live) allyAssistPass(dt, &ms);
            if (g_live && !g_warActive) {  // standalone ally hunters (no war tick runs)
                MsAcc h(&ms.hunt);
                manhuntPass(dt);
            }
            tlPedInfoCounting = false;
            if (!warThisTick) {
                const double idleMs = qpcMs(tickStart, qpcNow());
                if (idleMs >= 5.0 && (!g_idlePerfLogged || qpcMs(g_idlePerfLogAtQpc, qpcNow()) >= 10000.0)) {
                    g_idlePerfLogged = true;
                    g_idlePerfLogAtQpc = qpcNow();
                    logf(KEROSENE_LOG_INFO,
                         "tick %.1f ms (idle): drain=%.1f pending=%.1f cars=%.1f moving=%.1f air=%.1f transports=%.1f allyQueue=%.1f allyPoll=%.1f offer=%.1f ally=%.1f scan=%.1f hunt=%.1f",
                         idleMs, ms.pending + ms.cars + ms.moving + ms.aircraft + ms.transports, ms.pending, ms.cars,
                         ms.moving, ms.aircraft, ms.transports, ms.allyQueue, ms.allyPoll, ms.offer, ms.ally, ms.scan, ms.hunt);
                }
            }
        }, nullptr) != KEROSENE_OK)
        return KEROSENE_ERROR;

    if (KEROSENE_API_HAS(api, subscribe))
        api->subscribe(ctx, KEROSENE_EVENT_EFFECTS_OFF, onEffectsOff, nullptr);

    makeSides();
    g_live = true;
    logLine(KEROSENE_LOG_INFO, "Ped War 0.5.13-dev: World API found; menus ready.");
    return KEROSENE_OK;
}

void addonShutdown() {
    allyOnShutdown();
    resetSpreadJobs();  // 0.5.13-dev perf spread: drop partial jobs and the configure queue before cleanup
    g_live = false;
    g_cancelSpawn = true;
    if (g_api) {
        int blips = 0;
        for (Fighter& f : g_fighters) {
            if (f.blip > 0) ++blips;
            removeBlip(f);
        }
        // 0.5.6 police truce: hand adopted truce police back (ped_release, never despawned) and drop holdout flags
        // before the remaining fighters go through cleanupNow.
        g_truceActive = false;
        releaseAllTrucePolice("addon shutdown", false);
        releaseAllWantedCops("addon shutdown", false);  // 0.5.8: ped_release, entries kept despawned
        for (Fighter& f : g_fighters) f.holdout = false;
        std::vector<Fighter> doomed;
        doomed.swap(g_fighters);
        {
            std::lock_guard<std::mutex> lock(g_pendingMutex);
            for (Fighter& f : g_pending) doomed.push_back(f);
            g_pending.clear();
        }
        int peds = 0;
        for (const Fighter& f : doomed)
            if (handleValid(f.h) && !f.despawned) ++peds;
        const int sides = resetPlayerRelations();
        int carBlips = 0;
        const int cars = cleanupCars(&carBlips);
        blips += carBlips;
        int airBlips = 0;
        const int aircraft = cleanupAircraft(&airBlips);
        blips += airBlips;
        const int transportVeh = cleanupTransports();
        // 0.5.7 moving war: tracked skirmish cars, unconverted crew and queued spawns.
        const MovingCleanup movingCleanup = releaseMovingSkirmishes("addon shutdown");
        cleanupNow(doomed);
        logf(KEROSENE_LOG_INFO, "cleanup removed %d peds, %d cars, %d aircraft, %d blips, %d sides reset", peds,
             cars + movingCleanup.vehicles, aircraft, blips + movingCleanup.blips, sides);
        if (transportVeh > 0) logf(KEROSENE_LOG_INFO, "cleanup also removed %d transport vehicle(s)", transportVeh);
    }
    g_fighters.clear();
    {
        // 0.5.13 review low: pending arm/upgrade work is dropped at shutdown too.
        std::lock_guard<std::mutex> lock(g_armMutex);
        g_armPending.clear();
        g_upgradeActive.clear();  // lane 1: no in-flight upgrade mark survives this boundary
    }
    g_armBusy = false;
    g_armBusyEpoch.store(0);
    g_upgradeNextAt = 0.0;
    g_upgradeKept = 0;
    g_upgradeRearmed = 0;
    resetWaveReserve(g_warEpoch.load());  // 0.5.13 review M1
    {
        std::lock_guard<std::mutex> lock(g_ammoResultMutex);
        g_ammoJobResults.clear();
    }
    {
        std::lock_guard<std::mutex> lock(g_seatGunResultMutex);
        g_seatGunResults.clear();  // 0.5.13 seat guns: drop in-flight trial verdicts on addon reset
    }
    g_seatGunRefusedHashes.clear();  // 0.5.13 seat guns: the session refusal memory ends with the addon session
    g_seatGunRefusals.clear();
    g_seatGunTrialSerial = 0;
    g_seatGunAircraftSerial = 0;
    g_warActive = false;
    g_warWantedBackup = false;
    g_backupNoPartnerLogged = false;
    g_backupEpisode = false;
    g_backupTimer = 0.0;
    g_backupOrderTimer = 0.0;
    g_busterArmQueued.clear();
    g_warEscMaxTier = 4;
    g_warPoliceTruce = false;
    g_warMoving = false;
    g_movingRolling = false;
    g_truceActive = false;
    g_truceTimer = 0.0;
    g_truceNoPoliceSec = 0.0;
    g_truceAmbient = 0;
    g_truceAmbientFoot = 0;
    g_truceAmbientInVeh = 0;
    g_truceAmbientPeak = 0;
    g_truceWideReclaimUntil = 0.0;
    g_world = false;
    g_api = nullptr;
}

}  // namespace

extern "C" {

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    if (!out) return KEROSENE_BAD_ARG;
    std::memset(out, 0, sizeof *out);
    out->size = sizeof(KeroseneAddonInfoV1);
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    // Declared minor 1 on purpose: release Kerosene 0.10.2 rejects a higher minor, while the loader only
    // rejects a major mismatch. World API functions are feature-detected with KEROSENE_API_HAS.
    out->abi_minor = 1;
    out->flags = 0;
    std::snprintf(out->id, sizeof out->id, "otattemita.pedwar");
    std::snprintf(out->name, sizeof out->name, "Ped War");
    std::snprintf(out->version, sizeof out->version, "0.5.13-dev");
    return KEROSENE_OK;
}

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    return addonInit(api);
}

KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown() { addonShutdown(); }

}  // extern "C"
