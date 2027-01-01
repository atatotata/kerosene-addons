/* Kerosene addon API, version 1.4 (1.3: Kerosene 0.13.5 and later; 1.2: 0.12.1 and later; 1.0 and 1.1: 0.10.0 and later). See
 * docs/ADDONS.md. By NaVAWU (github.com/NaVAWU), pull request #30. 1.2, spawning through Kerosene: Kyuhl
 * (github.com/Kyuhl), pull request #102. 1.3: the Workshop (KEROSENE_ADDON_MANIFEST, get_workshop_info, open_workshop_page,
 * KEROSENE_EVENT_ADDON_UPDATE_READY), and drawing on the screen: HUD widgets the player places, with rectangles, boxes,
 * lines, shapes, text in eight fonts or your own, and pictures from files or pixels (hud_create, draw_*, texture_*); and
 * hotkeys the player can rebind in Settings > Hotkeys, reading keys, typed text, the pad and the mouse, and keeping input
 * from the game while your own screen is open (register_hotkey, key_state, pad_state, mouse_state, input_capture); and
 * events: the game's (player spawned or died, vehicles, wanted level, missions, saves) and named events with JSON
 * between addons, ViceHook plugins and Lua mods (emit_event, subscribe_named, json_get); and an ecosystem: addons that
 * need other addons (KEROSENE_ADDON_REQUIRES: started in order, held back with the reason when something is missing),
 * and services, functions one addon offers and others call (publish, call, publish_interface, get_interface).
 * 1.4 (Kerosene 0.15.0 and later): the game's folder and a shared tools folder (get_game_dir, get_tools_dir): Yannam-Builds
 * (github.com/Yannam-Builds), pull request #381; asking whether something works here before you use it (has_feature);
 * one car's handling, plate and siren traffic (vehicle_*); markers on the game's own map (marker_*); and the game's own
 * messages: objective, hint, subtitle, notice, button prompt and pop-up (game_show); any ped's body, bones and clothes
 * (ped_*); live values of the game by name (game_value_*); and apps on the in-game phone (phone_app_*).
 * examples/street-race is a whole game made with 1.4: start there to see the calls work together.
 * An addon exports kerosene_addon_info and kerosene_addon_init (required) and kerosene_addon_shutdown (optional).
 * Everything runs on Kerosene's UI fiber: return quickly and never wait. Use post_job for work that must wait. */
/* This fork (ABI 1.22, minor 22) keeps the whole official 1.0..1.4 table first, byte for byte, then appends the
 * World API after the official 1.4 fields (draw_gradient, draw_image_part). Its own layout grew in fork minors:
 * 1.6 World API; 1.7 Body Shape and Remembered Takeover; 1.8 exact body copy; 1.9 world_ped_limit; 1.10 model
 * catalog body copy; 1.11 wanted_state_get; 1.12 *_crew_model spawns; 1.13 peds_near_wide; 1.14 ped_targets_player;
 * 1.15 ped_clear_tasks, player_ped, ped_hurt_by_player, player_side_relation_ex, ped_forget_player; 1.16 freecam_pos;
 * 1.17 ped_vehicle_combat; 1.18 heat_area_get; 1.19 ped_remove_weapon_wait; 1.20 no field (indoor floor placement
 * behind KEROSENE_SPAWN_AVOID_ROOF and KEROSENE_SPAWN_NO_STREET_FALLBACK); 1.21 moves the whole official 1.4 table
 * above the World API and moves KEROSENE_UNSUPPORTED from 11 to 12 (11 is official KEROSENE_BUSY); 1.21 also appends partner_side_relation, then ped_indoors, after ped_remove_weapon_wait; 1.22 appends world_object_scan, then world_object_break, after ped_indoors. Check
 * KEROSENE_API_HAS(api, field) before using a call. */
#ifndef KEROSENE_ADDON_H
#define KEROSENE_ADDON_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The API table only grows within a major version; check api->size before using newer fields. */
#define KEROSENE_ADDON_ABI_MAJOR 1u
#define KEROSENE_ADDON_ABI_MINOR 22u

#if defined(_WIN32)
#define KEROSENE_CALL __cdecl
#define KEROSENE_EXPORT __declspec(dllexport)
#else
#define KEROSENE_CALL
#define KEROSENE_EXPORT
#endif

/* Return codes. Zero is success. */
enum {
    KEROSENE_OK = 0,
    KEROSENE_ERROR = 1,  /* something failed; see ViceHook.log */
    KEROSENE_BAD_ARG = 2,  /* null or out-of-range argument */
    KEROSENE_BAD_HANDLE = 3,  /* the handle isn't yours or is gone */
    KEROSENE_QUEUE_FULL = 4,  /* too many pending jobs; try later */
    KEROSENE_UNSUPPORTED_ABI = 5,  /* built for an ABI Kerosene doesn't support */
    KEROSENE_DUPLICATE_ID = 6,  /* publish, publish_interface: another addon has that name already */
    KEROSENE_LIMIT = 7,  /* a size or count limit was reached */
    KEROSENE_NOT_ACTIVE = 8,  /* the addon is off, faulted or going away */
    KEROSENE_NOT_IN_JOB = 9,  /* (ABI 1.2) the call must be made from inside one of your own post_job jobs */
    KEROSENE_NOT_FOUND = 10,  /* (ABI 1.3) no such service or addon (or it isn't running); (ABI 1.4) the game's folder isn't known yet, or a car has no plate text, a
                                 sound file or a folder of songs isn't there, nobody owns that, or the game has no such picture name, bone or piece, or there's no game value of that name */
    KEROSENE_BUSY = 11,       /* (ABI 1.4) the player's own setting in Kerosene has it now, and that one wins */
    /* Fork additions (not official): */
    KEROSENE_WRONG_FIBER = KEROSENE_NOT_IN_JOB,  /* World API spelling of the same code */
    KEROSENE_UNSUPPORTED = 12  /* fork: this game build or call cannot do it (e.g. ped_ammo_get on a ped that is not tracked); 11 is official KEROSENE_BUSY */
};

/* Why kerosene_addon_init is being called (api->init_reason). */
enum {
    KEROSENE_INIT_FIRST_START = 0,
    KEROSENE_INIT_KEROSENE_RELOAD = 1,   /* reserved: not sent yet */
    KEROSENE_INIT_OWNERSHIP_CHANGE = 2,  /* reserved: not sent yet */
    KEROSENE_INIT_REENABLED = 3,         /* the user switched the addon (or all addons) back on */
    KEROSENE_INIT_DEPENDENCY = 4         /* (ABI 1.3) started again: an addon it requires stopped and is back */
};

/* has_feature's answers (ABI 1.4). Only NO is 0, so if (api->has_feature(...)) is the whole check. */
enum {
    KEROSENE_FEATURE_NO = 0,      /* don't call it: this Kerosene hasn't got it, or this ViceHook or game can't do it */
    KEROSENE_FEATURE_YES = 1,     /* it's there, and ViceHook says it works in this game */
    KEROSENE_FEATURE_UNKNOWN = 2  /* it's there and safe to call, but only trying tells if it works */
};

/* Item badges for item_set_badge. */
enum { KEROSENE_BADGE_NONE = 0, KEROSENE_BADGE_EXP = 1, KEROSENE_BADGE_NA = 2 };

/* Levels for log. */
enum { KEROSENE_LOG_INFO = 0, KEROSENE_LOG_WARNING = 1, KEROSENE_LOG_ERROR = 2 };

/* Text limits (fixed): longer text is cut. The MAX_MENUS, MAX_ITEMS_PER_MENU and MAX_SUBSCRIPTIONS values are the defaults of
 * limits the user can change in Addon Settings > Limits; a call over a limit returns 0 and a line is logged once. */
enum {
    KEROSENE_MAX_ID = 64,
    KEROSENE_MAX_LABEL = 96,
    KEROSENE_MAX_DESCRIPTION = 512,
    KEROSENE_MAX_OPTION = 96,
    KEROSENE_MAX_OPTIONS = 128,
    KEROSENE_MAX_MENUS = 32,
    KEROSENE_MAX_ITEMS_PER_MENU = 128,
    KEROSENE_MAX_TEXT = 128
};

/* Events (ABI 1.1). Advisory: an addon is told, and cannot cancel or change anything. Delivered on the UI fiber. */
enum {
    KEROSENE_EVENT_MENU_OPENED = 1,
    KEROSENE_EVENT_MENU_CLOSED = 2,
    KEROSENE_EVENT_ENTITY_SPAWNED = 3,        /* data: KeroEntitySpawnedV1, for a ped or vehicle Kerosene created */
    KEROSENE_EVENT_PLAYER_MODEL_CHANGED = 4,  /* data: KeroModelChangedV1 */
    KEROSENE_EVENT_EFFECTS_OFF = 5,           /* "Turn Everything Off" was pressed: switch off what your addon applies */
    KEROSENE_EVENT_DATA_RELOADED = 6,         /* "Reload Data Files" finished (vehicle, ped, bookmark and location lists) */
    KEROSENE_EVENT_TELEPORTED = 7,            /* data: KeroTeleportedV1, after Kerosene moved the player to a place and landed */
    KEROSENE_EVENT_CLEAN_MODE_CHANGED = 8,    /* data: KeroCleanModeV1 */
    KEROSENE_EVENT_ADDON_UPDATE_READY = 9,    /* (ABI 1.3) data: KeroAddonUpdateV1: the Workshop put a new version of an addon in
                                                 place; it starts at the next plugin reload. Check the id: it may be another's */
    /* (ABI 1.3) The game's own: Kerosene watches for them while an addon subscribes (any ViceHook; the saves need ViceHook's
     * autosaveRunning, 0.9.1 and later). They come at the next frame after the game did it. */
    KEROSENE_EVENT_PLAYER_SPAWNED = 10,       /* data: KeroPlayerEventV1: a new player ped (a model change, Jason / Lucia), or alive again */
    KEROSENE_EVENT_PLAYER_DIED = 11,          /* data: KeroPlayerEventV1 */
    KEROSENE_EVENT_VEHICLE_ENTERED = 12,      /* data: KeroVehicleEventV1: the vehicle the player got into */
    KEROSENE_EVENT_VEHICLE_EXITED = 13,       /* data: KeroVehicleEventV1: the vehicle they left */
    KEROSENE_EVENT_WANTED_CHANGED = 14,       /* data: KeroWantedEventV1: stars now and before */
    KEROSENE_EVENT_MISSION_STARTED = 15,      /* a story mission began: game build 1.0.2.1 and ViceHook 0.14.1 or later only. While
                                                 anyone subscribes, ViceHook searches the game's scripts for it (a short hitch
                                                 every few seconds): subscribe only while you need it */
    KEROSENE_EVENT_MISSION_ENDED = 16,        /* ... and ended, passed or not (the same) */
    KEROSENE_EVENT_SAVE_STARTED = 17,         /* the free-roam autosave began (not a save from the pause menu): save your own data */
    KEROSENE_EVENT_SAVE_DONE = 18,            /* ... and finished */
    /* (ABI 1.3) A named event with JSON, from another addon (emit_event), or from another ViceHook plugin or Lua mod
     * (ViceHook's event bus, 0.14.1 and later). data: KeroNamedEventV1. subscribe_named picks names; subscribe(KEROSENE_EVENT_NAMED) is
     * every name. */
    KEROSENE_EVENT_NAMED = 19,
    /* (ABI 1.3) The ecosystem: other addons and their services coming and going. What goes away is told at once, before
     * Kerosene does anything else (drop what you kept of it: get_interface's pointer); what comes is told on the next frame. */
    KEROSENE_EVENT_ADDON_STARTED = 20,        /* data: KeroAddonEventV1: another addon started (its init is done: its services are there) */
    KEROSENE_EVENT_ADDON_STOPPED = 21,        /* data: KeroAddonEventV1: another addon stopped (its services are gone), with why */
    KEROSENE_EVENT_SERVICE_ADDED = 22,        /* data: KeroServiceEventV1: a service of another addon can be called now */
    KEROSENE_EVENT_SERVICE_REMOVED = 23,      /* data: KeroServiceEventV1: ... and can't any more */
    /* (ABI 1.4) has_feature says if they can come here: "wheel_item_chosen", "phone_select", "ped_dressed" */
    KEROSENE_EVENT_WHEEL_ITEM_CHOSEN = 24,    /* data: KeroWheelItemEventV1: the player took a weapon of wheel_item_add's in hand */
    KEROSENE_EVENT_PHONE_SELECT = 25,         /* data: KeroPhoneSelectEventV1: the player chose something on the in-game phone */
    KEROSENE_EVENT_PED_DRESSED = 26           /* data: KeroPedDressedEventV1: the game dressed a ped, one event for each. There are
                                                 many while you drive through the city: return quickly */
};
/* KEROSENE_ENTITY_OBJECT (ABI 1.2) is for model_kind, spawn_object, world_list and spawn_budget: KEROSENE_EVENT_ENTITY_SPAWNED is
 * never sent for an object. KEROSENE_ENTITY_PICKUP (ABI 1.4) is for world_list only. */
enum { KEROSENE_ENTITY_PED = 0, KEROSENE_ENTITY_VEHICLE = 1, KEROSENE_ENTITY_OBJECT = 2, KEROSENE_ENTITY_PICKUP = 3 };
enum { KEROSENE_MAX_SUBSCRIPTIONS = 32 };

typedef struct KeroEventV1 {
    uint32_t size;       /* sizeof(KeroEventV1) */
    uint32_t type;       /* KEROSENE_EVENT_* */
    double time;         /* seconds, the clock Kerosene uses */
    const void* data;    /* the event's struct, or null; valid only during the callback */
    uint32_t data_size;
} KeroEventV1;

typedef struct KeroEntitySpawnedV1 {
    uint32_t kind;       /* KEROSENE_ENTITY_* */
    uint64_t model;      /* the 64-bit model key */
    uint64_t entity[2];  /* the game's 16-byte entity reference; check it still exists before using it later */
} KeroEntitySpawnedV1;

typedef struct KeroModelChangedV1 {
    uint64_t old_model, new_model;
} KeroModelChangedV1;

/* (ABI 1.3) KEROSENE_EVENT_ADDON_UPDATE_READY's data: which addon, and the version now in place. Save what you need to:
 * the plugin reload that starts the new version unloads this one, without calling your kerosene_addon_shutdown. */
typedef struct KeroAddonUpdateV1 {
    char id[64 + 1];
    char version[32 + 1];
} KeroAddonUpdateV1;

/* (ABI 1.3) get_workshop_info's answer about your addon. */
enum {
    KEROSENE_WORKSHOP_INSTALLED = 1,         /* the Workshop installed this addon (not copied in by hand) */
    KEROSENE_WORKSHOP_LISTED = 2,            /* the Workshop's catalog lists it */
    KEROSENE_WORKSHOP_UPDATE_AVAILABLE = 4,  /* a newer version is on the Workshop */
    KEROSENE_WORKSHOP_UPDATE_STAGED = 8,     /* a newer version is in place: it starts at the next plugin reload */
    KEROSENE_WORKSHOP_REVOKED = 16           /* the version installed was taken off the Workshop */
};
typedef struct KeroWorkshopInfoV1 {
    uint32_t size;                   /* set it to sizeof(KeroWorkshopInfoV1) before the call */
    uint32_t flags;                  /* KEROSENE_WORKSHOP_* */
    char installed_version[32 + 1];  /* what the Workshop installed ("" if it didn't) */
    char latest_version[32 + 1];     /* the latest on the Workshop ("" if it isn't listed, or the list hasn't loaded) */
} KeroWorkshopInfoV1;

/* (ABI 1.3) A static description of your addon that tools can read from the .asi file without running it (kws inspect),
 * and whose id Kerosene checks against kerosene_addon_info's. Put this once in one
 * source file, at file scope, with the same id and version kerosene_addon_info gives:
 *     KEROSENE_ADDON_MANIFEST("io.github.you.hello", "Hello", "1.0.0", 0);
 * The last argument is the oldest addon API minor version the addon needs (as abi_minor in kerosene_addon_info). */
typedef struct KeroseneAddonManifestV1 {
    uint32_t magic;                  /* KEROSENE_MANIFEST_MAGIC */
    uint32_t size;                   /* sizeof(KeroseneAddonManifestV1) */
    uint32_t abi_major, abi_minor;
    char id[64 + 1];
    char name[96 + 1];
    char version[32 + 1];
} KeroseneAddonManifestV1;
#define KEROSENE_MANIFEST_MAGIC 0x314D414Bu /* "KAM1" */
#ifdef __cplusplus
#define KEROSENE_MANIFEST_LINKAGE extern "C" KEROSENE_EXPORT
#else
#define KEROSENE_MANIFEST_LINKAGE KEROSENE_EXPORT
#endif
#define KEROSENE_ADDON_MANIFEST(id, name, version, abi_minor_)                                                           \
    KEROSENE_MANIFEST_LINKAGE const KeroseneAddonManifestV1 kerosene_addon_manifest = {                                  \
        KEROSENE_MANIFEST_MAGIC, sizeof(KeroseneAddonManifestV1), KEROSENE_ADDON_ABI_MAJOR, (abi_minor_), id, name, version}

typedef struct KeroTeleportedV1 {
    float x, y, z;       /* where the player was put */
    uint32_t water;      /* 1: on a water surface */
} KeroTeleportedV1;

typedef struct KeroCleanModeV1 {
    uint32_t on;         /* 1: clean recording mode is on: Kerosene draws nothing */
} KeroCleanModeV1;

/* (ABI 1.3) KEROSENE_EVENT_PLAYER_SPAWNED and _PLAYER_DIED: the player's ped and its model. */
typedef struct KeroPlayerEventV1 {
    uint64_t ped[2];     /* the game's 16-byte entity reference */
    uint64_t model;      /* its 64-bit model key */
} KeroPlayerEventV1;

/* (ABI 1.3) KEROSENE_EVENT_VEHICLE_ENTERED and _VEHICLE_EXITED. */
typedef struct KeroVehicleEventV1 {
    uint64_t vehicle[2]; /* the game's 16-byte entity reference (exited: it may be gone already) */
    uint64_t model;      /* its model key (0 if not known) */
    uint32_t driver;     /* entered: 1 in the driver's seat; exited: 1 if they were the driver */
} KeroVehicleEventV1;

/* (ABI 1.3) KEROSENE_EVENT_WANTED_CHANGED. */
typedef struct KeroWantedEventV1 {
    int32_t level;       /* stars now, 0 to 6 */
    int32_t was;         /* stars before */
} KeroWantedEventV1;

/* (ABI 1.4) KEROSENE_EVENT_WHEEL_ITEM_CHOSEN. Every subscriber hears it, also about another addon's: compare the weapon. */
typedef struct KeroWheelItemEventV1 {
    uint32_t weapon;     /* what wheel_item_add was given */
} KeroWheelItemEventV1;

/* (ABI 1.4) KEROSENE_EVENT_PHONE_SELECT. */
typedef struct KeroPhoneSelectEventV1 {
    uint32_t app;        /* the tile that last had focus on the home screen: KEROSENE_PHONE_APP_*, or another one's number (an addon's). 0: none yet */
    int32_t home;        /* 1: that tile was chosen, so its app opens. 0: something inside an app was */
    uint32_t item;       /* the game's own number of what was chosen. Its meaning isn't known: only good to compare */
} KeroPhoneSelectEventV1;
/* The game's own apps (game build 1.0.2.1). */
#define KEROSENE_PHONE_APP_MESSAGES 0xDE4C1007u
#define KEROSENE_PHONE_APP_CONTACTS 0xDAAF4950u
#define KEROSENE_PHONE_APP_CAMERA 0x25584DB6u
#define KEROSENE_PHONE_APP_FITNESS 0x00945AD8u
#define KEROSENE_PHONE_APP_GALLERY 0x1A7E17BCu
#define KEROSENE_PHONE_APP_SOCIAL 0x590C3B27u
#define KEROSENE_PHONE_APP_NEWS 0x6EAF6B7Du
#define KEROSENE_PHONE_APP_WEATHER 0x5E18DE2Bu
#define KEROSENE_PHONE_APP_SETTINGS 0xA4FEB6F7u

/* (ABI 1.4) KEROSENE_EVENT_PED_DRESSED: when the game makes a ped, streams one in, or its scripts change what one wears. Not for
 * clothes that Kerosene or an addon puts on, so you may call ped_worn_equip in it. */
typedef struct KeroPedDressedEventV1 {
    uint64_t ped[2];     /* the game's 16-byte entity reference */
    uint64_t model;      /* its 64-bit model key */
} KeroPedDressedEventV1;

/* (ABI 1.3) KEROSENE_EVENT_NAMED: every string is UTF-8, NUL-terminated, valid only during the callback (copy what you
 * keep). json_get reads values out of the JSON. */
typedef struct KeroNamedEventV1 {
    const char* name;    /* "multiplayer.player_joined" */
    const char* json;    /* its JSON text, as sent ("null" when it had none) */
    uint32_t json_length;
    const char* sender;  /* the addon id that sent it, or "" for another ViceHook plugin or a Lua mod */
} KeroNamedEventV1;

/* (ABI 1.3) KEROSENE_EVENT_ADDON_STARTED and _ADDON_STOPPED: which addon. */
enum {
    KEROSENE_STOPPED_OFF = 0,      /* the player switched it off (or all addons), or the Workshop removed it */
    KEROSENE_STOPPED_FAULTED = 1,  /* switched off after too many faults */
    KEROSENE_STOPPED_WAITING = 2,  /* an addon it requires stopped: it starts again when that one is back */
    KEROSENE_STOPPED_GONE = 3      /* its .asi was unloaded, or it called unregister_addon */
};
typedef struct KeroAddonEventV1 {
    char id[64 + 1];
    char name[96 + 1];
    char version[32 + 1];
    uint32_t reason;               /* ADDON_STOPPED: KEROSENE_STOPPED_*; ADDON_STARTED: 0 */
} KeroAddonEventV1;

/* (ABI 1.3) KEROSENE_EVENT_SERVICE_ADDED and _SERVICE_REMOVED. */
enum { KEROSENE_SERVICE_FUNCTION = 1, KEROSENE_SERVICE_INTERFACE = 2 };
typedef struct KeroServiceEventV1 {
    char name[128 + 1];            /* "multiplayer.send" */
    char provider[64 + 1];         /* the addon id that published it */
    uint32_t kind;                 /* KEROSENE_SERVICE_* */
} KeroServiceEventV1;

/* ---- Services and dependencies (ABI 1.3) ---------------------------------------------------------------------------
 * Needing another addon: say so once, at file scope, beside KEROSENE_ADDON_MANIFEST (tools and the Workshop read it from
 * the .asi file; Kerosene reads it before your init):
 *     KEROSENE_ADDON_REQUIRES("io.github.you.multiplayer >= 1.2", "? io.github.you.voice", "! io.github.x.oldchat");
 * One string each: an addon id, then any versions it must match: >= 1.2, > 1.2, <= 2.0, < 2, = 1.4.1, ^1.2 (1.2 or later
 * before 2.0; ^0.3: 0.3.x), several all at once (">= 1.2 < 2"), none: any version. Versions compare part by part
 * (1.10 after 1.9); 1.2.0-beta comes before 1.2.0. A leading "?" makes it optional: if it's installed, you start after
 * it, else without it. A leading "!" means you can't run beside it (with a version: only beside those versions). The id
 * "kerosene" is Kerosene itself ("kerosene >= 0.13.5"). At most KEROSENE_MAX_REQUIRES lines, each under KEROSENE_MAX_REQUIRE.
 * Kerosene starts what you need first, and holds you back (Waiting) while something you need isn't installed, is switched
 * off, too old or waiting itself, saying why in Settings > Advanced > Addon Settings and the log, with a link to the
 * Workshop page of one it lists; you start the moment you can. When something you need stops, you stop first (your
 * kerosene_addon_shutdown runs while it still works) and start again when it's back (init_reason KEROSENE_INIT_DEPENDENCY).
 * On Unload Kerosene addons stop in the reverse order they started. A plugin reload unloads them all at once, without
 * kerosene_addon_shutdown. */
enum { KEROSENE_MAX_REQUIRE = 128, KEROSENE_MAX_REQUIRES = 32 };
#define KEROSENE_ADDON_REQUIRES(...)                                                                                     \
    KEROSENE_MANIFEST_LINKAGE const char kerosene_addon_requires[][KEROSENE_MAX_REQUIRE] = {__VA_ARGS__, ""}

/* A call to one of your services: every string UTF-8, valid only during the call. */
typedef struct KeroCallV1 {
    uint32_t size;                 /* sizeof(KeroCallV1) */
    const char* name;              /* the service called: "multiplayer.send" */
    const char* json;              /* its arguments, valid JSON ("null" when none): json_get reads them */
    uint32_t json_length;
    const char* caller;            /* the calling addon's id, or "" for a ViceHook plugin or Lua mod (kerosene.call) */
} KeroCallV1;
/* Your service: return KEROSENE_OK, a KEROSENE_* error, or a code of your own of 100 or more; call_reply sends JSON back. */
typedef int32_t(KEROSENE_CALL* KeroServiceFn)(void* user, const KeroCallV1* call);

/* What service_info says about a service. */
typedef struct KeroServiceInfoV1 {
    uint32_t size;                 /* set it to sizeof(KeroServiceInfoV1) */
    uint32_t kind;                 /* KEROSENE_SERVICE_* */
    char provider[64 + 1];         /* the addon id that published it */
    char version[32 + 1];          /* that addon's version */
} KeroServiceInfoV1;

/* What addon_info says about an addon. */
enum { KEROSENE_ADDON_RUNNING = 1, KEROSENE_ADDON_WAITING = 2, KEROSENE_ADDON_OFF = 3, KEROSENE_ADDON_FAILED = 4 };
typedef struct KeroAddonStatusV1 {
    uint32_t size;                 /* set it to sizeof(KeroAddonStatusV1) */
    uint32_t state;                /* KEROSENE_ADDON_*: FAILED is faulted, or its init failed */
    char name[96 + 1];
    char version[32 + 1];
} KeroAddonStatusV1;

/* (ABI 1.3) json_get's answer: what is at the path (NONE: nothing there, or the text isn't JSON). */
enum {
    KEROSENE_JSON_NONE = -1, KEROSENE_JSON_NULL = 0, KEROSENE_JSON_BOOL = 1, KEROSENE_JSON_NUMBER = 2,
    KEROSENE_JSON_STRING = 3, KEROSENE_JSON_ARRAY = 4, KEROSENE_JSON_OBJECT = 5
};

enum { KEROSENE_DATA_VEHICLE = 0, KEROSENE_DATA_PED = 1, KEROSENE_DATA_SCENARIO = 2 };

enum { KEROSENE_STATE_MENU_OPEN = 1, KEROSENE_STATE_CLEAN_MODE = 2, KEROSENE_STATE_HIDDEN_FROM_CAPTURE = 4 };

typedef void(KEROSENE_CALL* KeroEventFn)(void* user, const KeroEventV1* event);

/* ---- Drawing and HUD widgets (ABI 1.3) ----------------------------------------------------------------------------------
 * Everything an addon draws on the screen is in a HUD widget: a box of its own that the player can show, hide, move,
 * resize and fade in Settings > HUD Widgets, and that Kerosene hides in clean recording mode. You give it a size and a
 * draw function; Kerosene calls draw (as often as you ask) and you draw into the box with the draw_* calls, in UNITS:
 * one unit is one pixel of a 1080-pixel-tall window at 100% size, origin the box's top left, x right, y down. Kerosene
 * scales and places the drawing, so a widget looks the same at any resolution, wherever the player puts it.
 * Colours are 0xRRGGBBAA (alpha FF opaque, 00 invisible). Between two draws Kerosene keeps showing your last drawing, so
 * a widget that draws 10 times a second (redraw_hz 10) costs a tenth of one that draws every frame. */
typedef uint32_t KeroHud;      /* a widget; 0 is none */
typedef uint32_t KeroTexture;  /* a picture; 0 is none */
typedef uint32_t KeroFont;     /* KEROSENE_FONT_*, or one font_load gave */

/* Where a widget keeps to: the point of the window its matching point sits on (BOTTOM_RIGHT: its bottom right corner
 * at the window's bottom right corner, then moved by x, y). */
enum {
    KEROSENE_ANCHOR_TOP_LEFT = 0, KEROSENE_ANCHOR_TOP = 1, KEROSENE_ANCHOR_TOP_RIGHT = 2,
    KEROSENE_ANCHOR_LEFT = 3, KEROSENE_ANCHOR_CENTER = 4, KEROSENE_ANCHOR_RIGHT = 5,
    KEROSENE_ANCHOR_BOTTOM_LEFT = 6, KEROSENE_ANCHOR_BOTTOM = 7, KEROSENE_ANCHOR_BOTTOM_RIGHT = 8
};

/* KeroHudDescV1.flags */
enum {
    KEROSENE_HUD_FULLSCREEN = 1,      /* the whole window, never moved or resized (markers over the world): width and height
                                         are ignored, the frame says the window's size in units */
    KEROSENE_HUD_OFF_BY_DEFAULT = 2,  /* hidden until the player turns it on in Settings > HUD Widgets */
    KEROSENE_HUD_HIDE_IN_MENU = 4,    /* hidden while Kerosene's menu is open (the player can change it) */
    KEROSENE_HUD_ON_DEMAND = 8        /* draw is called only after hud_redraw, and when the player changes its size: a still
                                         picture that costs nothing between changes */
};

/* KeroHudFrameV1.flags */
enum {
    KEROSENE_FRAME_EDITING = 1,    /* the player has this widget's settings open: draw what it looks like even if there's
                                      nothing to show now (a speedometer on foot), so they can place it */
    KEROSENE_FRAME_MENU_OPEN = 2,  /* Kerosene's menu is open */
    KEROSENE_FRAME_RECORDING = 4   /* clean recording mode is on (the player chose to show this widget in recordings) */
};

typedef struct KeroHudFrameV1 {
    uint32_t size;         /* sizeof(KeroHudFrameV1) */
    KeroHud hud;
    uint32_t flags;        /* KEROSENE_FRAME_* */
    float width, height;   /* your box in units (a FULLSCREEN widget: the whole window, height 1080) */
    float scale;           /* window pixels per unit now (the player's size included): 1 unit = scale pixels */
    float window_width, window_height;  /* the game window, pixels */
    double time;           /* Kerosene's clock, seconds */
    double dt;             /* seconds since this widget last drew */
} KeroHudFrameV1;

/* Draw the widget (or the phone app): only here do the draw_* calls draw (anywhere else they do nothing). Return quickly. */
typedef void(KEROSENE_CALL* KeroHudDrawFn)(void* user, const KeroHudFrameV1* frame);

typedef struct KeroHudDescV1 {
    uint32_t size;            /* sizeof(KeroHudDescV1) */
    const char* id;           /* yours alone among your widgets, [A-Za-z0-9._-], at most 64: the player's layout is saved
                                 under it, so don't change it */
    const char* name;         /* shown in Settings > HUD Widgets ("Speedometer") */
    const char* description;  /* one line about it, or NULL */
    float width, height;      /* the box, units (a speedometer: 260 x 120) */
    uint32_t anchor;          /* KEROSENE_ANCHOR_*: where it starts (another value: the top left, logged) */
    float x, y;               /* how far it is moved from there, units: + right, + down (BOTTOM_RIGHT, -40, -40) */
    float scale;              /* its size at first: 1 (or 0) is 100% */
    float redraw_hz;          /* draws a second: 0 every frame, 30 smooth, 10 for numbers, ignored with ON_DEMAND */
    uint32_t flags;           /* KEROSENE_HUD_* */
    KeroHudDrawFn draw;
    void* user;
} KeroHudDescV1;

/* What hud_get_info says about one of your widgets. */
typedef struct KeroHudInfoV1 {
    uint32_t size;            /* set it to sizeof(KeroHudInfoV1) */
    uint32_t enabled;         /* the player's switch is on */
    uint32_t on_screen;       /* it was drawn on the last frame */
    float x, y, width, height;  /* where it is on the window, in fractions of the window (0..1) */
    float scale, opacity;     /* the player's size (1 = 100%) and opacity (0..1) */
} KeroHudInfoV1;

/* Text: draw_text's flags, and KeroTextStyleV1.flags. One horizontal and one vertical alignment, then any effects. */
enum {
    KEROSENE_TEXT_LEFT = 0, KEROSENE_TEXT_CENTER = 1, KEROSENE_TEXT_RIGHT = 2,  /* x is the text's left edge, middle or right edge */
    KEROSENE_TEXT_TOP = 0,         /* y is the top of the line */
    KEROSENE_TEXT_MIDDLE = 4,      /* y is the middle of the capital letters: centre text in a box with y = box middle */
    KEROSENE_TEXT_BASELINE = 8,    /* y is the line the letters sit on */
    KEROSENE_TEXT_BOTTOM = 12,     /* y is the bottom of the (last) line */
    KEROSENE_TEXT_SHADOW = 16,     /* a shadow: the text once more, down and to the right */
    KEROSENE_TEXT_OUTLINE = 32,    /* an outline all round (reads on any background) */
    KEROSENE_TEXT_WRAP = 64,       /* KeroTextStyleV1.max_width: broken into lines that fit */
    KEROSENE_TEXT_ELLIPSIS = 128   /* KeroTextStyleV1.max_width: cut to fit, with "..." */
};

/* Fonts. The first six are Windows' (any language); the two Pricedown ones are the game's own (Latin letters with accents and Cyrillic,
 * drawn in their own colours: the colour's alpha still fades them). They come from the player's game files through
 * ViceHook (0.32.0 or later): until they're there, and when they can't be read, the text is in KEROSENE_FONT_DEFAULT. font_load adds your own. */
enum {
    KEROSENE_FONT_DEFAULT = 0,         /* Segoe UI Semibold: the menu's */
    KEROSENE_FONT_IMPACT = 1,          /* Impact */
    KEROSENE_FONT_CONDENSED = 2,       /* Bahnschrift Bold Condensed: numbers, speedometers */
    KEROSENE_FONT_SEMICONDENSED = 3,   /* Bahnschrift SemiBold SemiCondensed */
    KEROSENE_FONT_LIGHT = 4,           /* Bahnschrift Light */
    KEROSENE_FONT_SERIF = 5,           /* Georgia */
    KEROSENE_FONT_PRICEDOWN = 6,       /* Pricedown, white */
    KEROSENE_FONT_PRICEDOWN_GOLD = 7   /* Pricedown, gold */
};

typedef struct KeroTextStyleV1 {
    uint32_t size;            /* sizeof(KeroTextStyleV1) */
    KeroFont font;            /* KEROSENE_FONT_* or font_load's */
    float font_size;          /* units (24: a menu row's text) */
    uint32_t color;
    uint32_t flags;           /* KEROSENE_TEXT_* */
    float max_width;          /* units, for WRAP and ELLIPSIS (0: no limit) */
    uint32_t max_lines;       /* WRAP: at most this many lines, the last cut with "..." (0: no limit) */
    float line_height;        /* line to line, times font_size (0: 1.25 with WRAP, else the font's own) */
    uint32_t effect_color;    /* SHADOW / OUTLINE colour (0: black, a little more see-through than the text) */
    float effect_size;        /* units: the shadow's offset or the outline's width (0: font_size / 14, at least 1) */
    float letter_spacing;     /* units between letters: Pricedown and font_load fonts */
} KeroTextStyleV1;
/* A style with everything else at its default, for C and C++: KeroTextStyleV1 s = KEROSENE_TEXT_STYLE(32, 0xFFFFFFFF); */
#define KEROSENE_TEXT_STYLE(font_size_, color_) {sizeof(KeroTextStyleV1), KEROSENE_FONT_DEFAULT, (font_size_), (color_), 0, 0, 0, 0, 0, 0, 0}

/* draw_box: a panel in one call. Every field but size may be 0 (nothing of that part). */
typedef struct KeroBoxStyleV1 {
    uint32_t size;            /* sizeof(KeroBoxStyleV1) */
    uint32_t fill;            /* the inside (0: none) */
    uint32_t fill_to;         /* a gradient from fill to fill_to, if its alpha isn't 00 (to fade to nothing: alpha 01) */
    uint32_t horizontal;      /* the gradient goes left to right (0: top to bottom) */
    float radius;             /* rounded corners, units */
    uint32_t border;          /* the border's colour (0: none) */
    float border_width;       /* units (0 with a border: 1) */
    uint32_t shadow;          /* a soft shadow under the box (0: none) */
    float shadow_size;        /* units it spreads (0 with a shadow: 8) */
    float shadow_x, shadow_y; /* its offset, units */
} KeroBoxStyleV1;

/* ---- Hotkeys and input (ABI 1.3) ---------------------------------------------------------------------------------------
 * register_hotkey: a key (with Ctrl / Alt / Shift if you like) or a pad combo that runs your code. It's listed in Kerosene's
 * Settings > Hotkeys > Addon Hotkeys, where the player can change it, clear it or put your default back, and it's kept in
 * settings.ini. Kerosene refuses a key that's already taken (its own hotkeys, Key Bindings, another addon's), so your
 * default never steals one: it starts with no key instead, and the log says so. Reading input: key_state, pad_state and
 * mouse_state, any time on the UI fiber. While your own screen is open, input_capture keeps the keyboard, the pad or the
 * mouse from the game (call it every tick while open), and block_key keeps a single key from it.
 * Keys are Windows virtual-key codes: 'A'..'Z', '0'..'9' and VK_* (VK_F6 = 0x75, VK_SPACE = 0x20). */
typedef uint32_t KeroHotkey;  /* a hotkey; 0 is none */

/* Ctrl, Alt and Shift: KeroHotkeyDescV1.mods, key_modifiers, input_name. */
enum { KEROSENE_MOD_CTRL = 1, KEROSENE_MOD_ALT = 2, KEROSENE_MOD_SHIFT = 4 };

/* Pad buttons: XInput's bits, for every pad Kerosene reads (Xbox, PlayStation, Switch), plus LT and RT pulled past half
 * way. A pad combo is two of them pressed together, within Pad Combo Window (150 ms; RB + d-pad left opens Kerosene's menu). Since
 * Kerosene 0.15.0 the player can also put your hotkey on one button alone; your default is still two. */
enum {
    KEROSENE_PAD_UP = 0x0001, KEROSENE_PAD_DOWN = 0x0002, KEROSENE_PAD_LEFT = 0x0004, KEROSENE_PAD_RIGHT = 0x0008,
    KEROSENE_PAD_START = 0x0010, KEROSENE_PAD_BACK = 0x0020, KEROSENE_PAD_L3 = 0x0040, KEROSENE_PAD_R3 = 0x0080,
    KEROSENE_PAD_LB = 0x0100, KEROSENE_PAD_RB = 0x0200, KEROSENE_PAD_LT = 0x0400, KEROSENE_PAD_RT = 0x0800,
    KEROSENE_PAD_A = 0x1000, KEROSENE_PAD_B = 0x2000, KEROSENE_PAD_X = 0x4000, KEROSENE_PAD_Y = 0x8000
};

/* KeroHotkeyDescV1.flags. With neither ON_FOOT nor IN_VEHICLE it works both ways. */
enum {
    KEROSENE_HOTKEY_IN_MENU = 1,         /* also while Kerosene's menu is open (it doesn't by default: the menu has the keys) */
    KEROSENE_HOTKEY_KEEP_FROM_GAME = 2,  /* its key doesn't reach the game (a combination: while its modifiers are held) */
    KEROSENE_HOTKEY_ON_FOOT = 4,         /* only on foot */
    KEROSENE_HOTKEY_IN_VEHICLE = 8,      /* only in a vehicle */
    KEROSENE_HOTKEY_RELEASE = 16,        /* the callback is told when it's let go too (KEROSENE_HOTKEY_UP) */
    KEROSENE_HOTKEY_REPEAT = 32,         /* held, it runs again, as a held key types (KEROSENE_HOTKEY_REPEATED) */
    KEROSENE_HOTKEY_OFF_BY_DEFAULT = 64  /* starts with no key and no combo until the player picks one; Right on its row
                                            in Settings puts your key and combo on it */
};

/* The hotkey callback's event. */
enum { KEROSENE_HOTKEY_DOWN = 1, KEROSENE_HOTKEY_UP = 2, KEROSENE_HOTKEY_REPEATED = 3 };

typedef void(KEROSENE_CALL* KeroHotkeyFn)(void* user, KeroHotkey hotkey, uint32_t event);

typedef struct KeroHotkeyDescV1 {
    uint32_t size;            /* sizeof(KeroHotkeyDescV1) */
    const char* id;           /* unique in your addon, [A-Za-z0-9._-]: the player's choice is kept under it */
    const char* name;         /* its row in Settings > Hotkeys ("Toggle Radar") */
    const char* description;  /* the row's help line (may be NULL) */
    uint32_t key;             /* the default key, a virtual-key code (0: none) */
    uint32_t mods;            /* ... with these held: KEROSENE_MOD_* (0: the key alone) */
    uint32_t pad;             /* the default pad combo: two KEROSENE_PAD_* (0: none) */
    uint32_t flags;           /* KEROSENE_HOTKEY_* */
    KeroHotkeyFn callback;    /* may be NULL: then read it with hotkey_state */
    void* user;
} KeroHotkeyDescV1;

/* hotkey_get_info: what the player has it on now, and its name to show ("Press F6", "Hold RB, press Left"). */
typedef struct KeroHotkeyInfoV1 {
    uint32_t size;            /* sizeof(KeroHotkeyInfoV1) */
    uint32_t key, mods, pad;  /* 0: none */
    int32_t enabled;          /* your switch (hotkey_set_enabled) */
    char key_text[32];        /* "Ctrl+F6", "" with no key */
    char pad_text[48];        /* "RB + Left" in the labels of the pad in use ("R1 + Left" on a PlayStation pad), "" none */
} KeroHotkeyInfoV1;

/* key_state, hotkey_state, and the pressed / released bits of the pad and mouse. PRESSED and RELEASED are for this frame
 * only; REPEATED: a held key's typing repeat. A press and release within one frame give PRESSED | RELEASED. */
enum { KEROSENE_INPUT_DOWN = 1, KEROSENE_INPUT_PRESSED = 2, KEROSENE_INPUT_RELEASED = 4, KEROSENE_INPUT_REPEATED = 8 };

enum { KEROSENE_PAD_KIND_NONE = 0, KEROSENE_PAD_KIND_XBOX = 1, KEROSENE_PAD_KIND_PLAYSTATION = 2, KEROSENE_PAD_KIND_NINTENDO = 3 };

typedef struct KeroPadStateV1 {
    uint32_t size;            /* sizeof(KeroPadStateV1) */
    uint32_t connected;       /* 1 when a pad is read (the game is in front, or in plain view behind another program) */
    uint32_t kind;            /* KEROSENE_PAD_KIND_*: which labels to show (A or Cross) */
    uint32_t in_use;          /* 1 when the player's last press was on the pad: show pad prompts, else key prompts */
    uint32_t buttons;         /* KEROSENE_PAD_* held */
    uint32_t pressed;         /* ... went down this frame */
    uint32_t released;        /* ... came up this frame */
    float left_x, left_y;     /* sticks, -1..1, right and up positive, small movements (the dead zone) read as 0 */
    float right_x, right_y;
    float left_trigger, right_trigger;  /* 0..1 */
} KeroPadStateV1;

enum { KEROSENE_MOUSE_LEFT = 1, KEROSENE_MOUSE_RIGHT = 2, KEROSENE_MOUSE_MIDDLE = 4 };

typedef struct KeroMouseStateV1 {
    uint32_t size;            /* sizeof(KeroMouseStateV1) */
    uint32_t inside;          /* 1: the game's window is in front and the pointer is over it */
    float x, y;               /* the pointer, 0..1 of the window (outside: past those) */
    float dx, dy;             /* how far it moved since the last frame, window pixels */
    uint32_t buttons;         /* KEROSENE_MOUSE_* held */
    uint32_t pressed;         /* ... went down this frame */
    uint32_t released;        /* ... came up this frame */
    float wheel;              /* notches turned this frame, + away from you */
} KeroMouseStateV1;

/* input_capture: what to keep from the game this frame (and a moment after; call it every tick while your screen is
 * open). Returns the KEROSENE_CAPTURE_* bits that took. */
enum {
    KEROSENE_CAPTURE_KEYBOARD = 1,  /* every key. Key Bindings and other addons' hotkeys pause; yours and Kerosene's work */
    KEROSENE_CAPTURE_PAD = 2,       /* every button, both sticks and the triggers (the camera stays still) */
    KEROSENE_CAPTURE_PAD_NAV = 4,   /* only the d-pad, A and B (the player can still look around and drive) */
    KEROSENE_CAPTURE_MOUSE = 8      /* clicks and the wheel over the game's window (ViceHook 0.12.0 and later) */
};

/* ---- Vehicles and map markers (ABI 1.4) ------------------------------------------------------------------------------
 * What vehicle_handling_get, _set and _reset change on one car (others of its model stay as they are). In brackets: what
 * vehicle_handling_set takes, both ends included. A number outside it is KEROSENE_BAD_ARG. */
enum {
    KEROSENE_HANDLING_ALL = 0,           /* only for vehicle_handling_reset: all the handling you set on that car */
    KEROSENE_HANDLING_MASS = 1,          /* its weight in kg [10 to 500000]. A sports car has about 1500 */
    KEROSENE_HANDLING_GRIP = 2,          /* its tyres' grip [0.01 to 9]. Usually about 1; lower slides more and stops later */
    KEROSENE_HANDLING_GRIP_BALANCE = 3,  /* how the grip is split front to back [0 to 1]. Usually about 0.5 */
    KEROSENE_HANDLING_BRAKES = 4,        /* the brakes' strength [0.01 to 9]. Usually about 0.5 */
    KEROSENE_HANDLING_BRAKE_BALANCE = 5, /* how the brakes are split front to back [0 to 1] (needs ViceHook 0.30.0) */
    KEROSENE_HANDLING_HANDBRAKE = 6,     /* the handbrake's strength [0.01 to 9]. Usually about 0.5 */
    KEROSENE_HANDLING_STEERING = 7,      /* how far the front wheels turn, in radians [0.01 to 1.5]. Usually about 0.7 */
    KEROSENE_HANDLING_GEAR_COUNT = 8,    /* how many gears it has, reverse included. Can only be read */
    KEROSENE_HANDLING_GEAR_RATIO = 100   /* the first of the gears: use KEROSENE_HANDLING_GEAR(n) */
};
/* The ratio of gear n: 0 is reverse, 1 the first gear, up to the gear count less 1. Reverse is below 0 [-50 to -0.05], the
 * others are above it [0.05 to 50]. A higher ratio pulls harder and runs out of revs sooner. */
#define KEROSENE_HANDLING_GEAR(n) (KEROSENE_HANDLING_GEAR_RATIO + (int32_t)(n))

typedef uint32_t KeroMarker;  /* a marker on the game's map; 0 is none */

/* What a marker is (KIND of marker_add and marker_add_entity). It can't be changed later; its icon and colour can (marker_look). */
enum {
    KEROSENE_MARKER_KIND_PIN = 0,        /* the green pin */
    KEROSENE_MARKER_KIND_DOT = 1,        /* a small blue dot. On the minimap it stays a dot whatever icon you give it */
    KEROSENE_MARKER_KIND_OBJECTIVE = 2,  /* the pink dot of a mission's objective */
    KEROSENE_MARKER_KIND_ICON = 3        /* the one to give an icon with marker_look; a house until then. The big map lists it with
                                       the safehouses */
};
/* A marker's colour (marker_look). */
enum {
    KEROSENE_MARKER_COLOR_KEEP = 0,  /* as it is now */
    KEROSENE_MARKER_COLOR_OWN = 1,   /* back to the one it was made with */
    KEROSENE_MARKER_COLOR_RED = 2,
    KEROSENE_MARKER_COLOR_GREEN = 3,
    KEROSENE_MARKER_COLOR_LIGHT_BLUE = 4,
    KEROSENE_MARKER_COLOR_YELLOW = 5,
    KEROSENE_MARKER_COLOR_GOLD = 6,
    KEROSENE_MARKER_COLOR_ORANGE = 7,
    KEROSENE_MARKER_COLOR_PURPLE = 8,
    KEROSENE_MARKER_COLOR_PINK = 9,
    KEROSENE_MARKER_COLOR_WHITE = 10,
    KEROSENE_MARKER_COLOR_GREY = 11
};
/* A marker's icon (marker_look): one of the game's own map icons, as the joaat of its name in lower case. These are some of
 * them; you can try any other the same way. The game doesn't say when it has none of that name. */
#define KEROSENE_MARKER_ICON_KEEP 0u               /* as it is now */
#define KEROSENE_MARKER_ICON_ATTENTION 0xD1D3320Fu /* blip_attention */
#define KEROSENE_MARKER_ICON_BANK 0x8A7166BCu      /* blip_location_bank */
#define KEROSENE_MARKER_ICON_BOAT 0x525CC367u      /* blip_boat */
#define KEROSENE_MARKER_ICON_CAR 0x682549AAu       /* blip_car */
#define KEROSENE_MARKER_ICON_CASH 0x84B5D2CCu      /* blip_cash */
#define KEROSENE_MARKER_ICON_GARAGE 0x79B23F08u    /* blip_garage */
#define KEROSENE_MARKER_ICON_HOUSE 0x9386A142u     /* blip_house */
#define KEROSENE_MARKER_ICON_LOCK 0x13184D2Bu      /* blip_lock */
#define KEROSENE_MARKER_ICON_PLANE 0x41A03275u     /* blip_plane */
#define KEROSENE_MARKER_ICON_TAXI 0xB937A2EFu      /* blip_taxi */

/* ---- The game's own messages (ABI 1.4) --------------------------------------------------------------------------------
 * What game_show shows. It looks like the game's, because the game draws it. */
enum {
    KEROSENE_GAME_ALL = 0,        /* only for game_hide: everything of yours */
    KEROSENE_GAME_OBJECTIVE = 1,  /* the line at the bottom that says what to do */
    KEROSENE_GAME_HINT = 2,       /* the box in the corner, with or without a title */
    KEROSENE_GAME_SUBTITLE = 3,   /* a line of speech */
    KEROSENE_GAME_NOTICE = 4,     /* a short line, like the game's tips */
    KEROSENE_GAME_PROMPT = 5,     /* a button and what it does ("Open the door"), which the player can press */
    KEROSENE_GAME_ALERT = 6       /* a pop-up in the middle of the screen with 1 to 4 buttons. The game goes on behind it */
};
/* Which prompt (place in KeroGameOptionsV1, and PLACE of game_hide, game_poll and game_info): its button, by its name on a pad.
 * On a keyboard the game uses its own key for it: E for A. */
enum { KEROSENE_GAME_BUTTON_A = 1, KEROSENE_GAME_BUTTON_B = 2, KEROSENE_GAME_BUTTON_X = 3, KEROSENE_GAME_BUTTON_Y = 4 };
/* What a notice looks like (KeroGameOptionsV1's look). */
enum {
    KEROSENE_GAME_LOOK_TIP = 0,   /* a line like the game's tips. The one to use */
    KEROSENE_GAME_LOOK_TOAST = 1  /* a small pop-up line. The game doesn't always take one: KEROSENE_ERROR then */
};
/* The longest texts, in bytes of UTF-8 (an accented letter is 2, a Chinese one 3). Longer is KEROSENE_BAD_ARG: nothing is cut. */
enum {
    KEROSENE_GAME_TEXT_MAX = 255,          /* an objective, hint, notice or prompt, and a hint's title */
    KEROSENE_GAME_SUBTITLE_MAX = 511,
    KEROSENE_GAME_ALERT_MAX = 4095,        /* a pop-up's text */
    KEROSENE_GAME_ALERT_TITLE_MAX = 127,
    KEROSENE_GAME_ALERT_BUTTON_MAX = 63    /* each of its buttons */
};
/* The options of game_show, all of them optional: KeroGameOptionsV1 o = {sizeof o}; then set what you need. 0 and NULL are the
 * usual way. An option that isn't for that kind of message is ignored. It can get more fields at its end; yours keeps working. */
typedef struct KeroGameOptionsV1 {
    uint32_t size;       /* sizeof(KeroGameOptionsV1) */
    float seconds;       /* how long it stays. 0: an objective, a prompt and a pop-up stay until you hide them, the others long
                            enough to be read (4 to 15 s, by their length). Else 1 to 3600, but a hint or a notice up to 60 and
                            a subtitle up to 30 */
    const char* title;   /* a hint's: NULL is none. A pop-up's: NULL is your addon's name */
    const char* buttons; /* a pop-up's, 1 to 4 lines: "Yes\nNo". NULL is one that says Back */
    int32_t place;       /* only to have several at once: a prompt's button (0 is A), or a notice's place, 1 to 3 (0: a free
                            one, else your oldest one's) */
    int32_t look;        /* a notice's: KEROSENE_GAME_LOOK_* */
    uint32_t action;     /* EXPERIMENTAL, a prompt's: another control of the game than its button's, as the joaat of its name in
                            lower case. 0 is the button's own. Only the four buttons are known to work */
} KeroGameOptionsV1;
/* What game_info tells. */
typedef struct KeroGameInfoV1 {
    uint32_t size;       /* sizeof(KeroGameInfoV1): set it before the call */
    int32_t up;          /* 1: you have one there */
    int32_t covered;     /* 1: another addon's is shown instead. Yours is back when that one goes */
    int32_t in_game;     /* 1: the game says it has it. 0: it doesn't (yet, or any more). -1: it can't be asked (a subtitle) */
    float seconds_left;  /* 0: it stays until you hide it, or you have none */
    char line[256];      /* KEROSENE_GAME_OBJECTIVE: what the objective line says now, the game's own too, UTF-8. "" for the others */
} KeroGameInfoV1;

/* ---- Sound and radio (ABI 1.4) ---------------------------------------------------------------------------------------- */
typedef uint32_t KeroSound;  /* a sound of yours; 0 is none */
#define KEROSENE_SOUND_EVERYWHERE (-1.0f)  /* KeroSoundOptionsV1's range: the same everywhere, as for a menu */
/* The options of sound_play_at, all of them optional: KeroSoundOptionsV1 o = {sizeof o}; then set what you need. 0 is the usual
 * way. It can get more fields at its end; yours keeps working. */
typedef struct KeroSoundOptionsV1 {
    uint32_t size;       /* sizeof(KeroSoundOptionsV1) */
    float volume;        /* at the place itself, above 0 to 1. 0 is full volume (sound_volume makes it silent) */
    float range;         /* metres to where it can't be heard any more, 1 to 1000. 0 is 40. Or KEROSENE_SOUND_EVERYWHERE */
    int32_t loop;        /* 1: again and again, until you stop it */
    uint64_t entity[2];  /* a vehicle, ped or object: the sound comes from it and moves along with it, and x, y and z aren't used.
                            It stops within about a second once that one is gone. Zeros: none */
} KeroSoundOptionsV1;

/* A radio station: the joaat of its id, the game's own or yours. 0 is none. */
typedef uint32_t KeroStation;
#define KEROSENE_STATION_SYMPHONY 0x52D5C2C4u  /* radio_symphony_fm, one of the game's own */

/* ---- The whole world (ABI 1.4) ----------------------------------------------------------------------------------------
 * The options of world_list, all of them optional: KeroWorldOptionsV1 o = {sizeof o}; then set what you need. */
typedef struct KeroWorldOptionsV1 {
    uint32_t size;       /* sizeof(KeroWorldOptionsV1) */
    float radius;        /* metres: only those this near to AT. 0: all of them */
    const float* at;     /* x, y, z. NULL: where the player is */
    const char* owner;   /* only those that this one owns (entity_owner_get): an addon's id, "kerosene", or another mod's name. NULL: any */
} KeroWorldOptionsV1;
/* What spawn_budget tells. */
typedef struct KeroSpawnBudgetV1 {
    uint32_t size;       /* sizeof(KeroSpawnBudgetV1): set it before the call */
    int32_t left;        /* how many more of that kind you can spawn now */
    int32_t yours;       /* how many of that kind you have now, */
    int32_t share;       /* and the most you may have. The player can change it */
    int32_t all;         /* how many there are of everyone's: all addons', Kerosene's and other mods', counted a few seconds ago at most.
                          * Objects, and every kind on an older ViceHook: only all addons' */
    int32_t most;        /* where addons are stopped. 0: nowhere (objects) */
} KeroSpawnBudgetV1;

/* ---- Picture and weather (ABI 1.4) ------------------------------------------------------------------------------------
 * Some names for picture_value_get, _set and _clear. They're the game's own time-cycle names; any other can be tried the same way,
 * and one that this game hasn't got is KEROSENE_NOT_FOUND. */
#define KEROSENE_PICTURE_EXPOSURE "postfx_exposure"  /* how bright the whole picture is, in stops: 1 more should be twice as bright */
#define KEROSENE_PICTURE_SUNLIGHT "light_dir_mult"   /* how strong the sun (or the moon) is */
/* picture_preset_state's answers. */
enum {
    KEROSENE_PRESET_NONE = 0,     /* you have none on. The game hasn't got the one you asked for, if you had just set it */
    KEROSENE_PRESET_WAITING = 1,  /* it's coming: the game takes a moment, or a mission has one of its own on */
    KEROSENE_PRESET_ON = 2,       /* it's on */
    KEROSENE_PRESET_COVERED = 3   /* somebody else's is on over it: another addon's, or Kerosene's rain or snow. Yours is back when it goes */
};

/* ---- Bodies and looks (ABI 1.4) -------------------------------------------------------------------------------------- */
/* ped_body_info: one part of a body that can be shaped. */
typedef struct KeroBodyPartV1 {
    uint32_t size;   /* set it to sizeof(KeroBodyPartV1) first */
    float low, high; /* what ped_body_set takes, both ends included */
    char name[64];   /* "belly_fat" */
} KeroBodyPartV1;
/* ped_worn_list: one piece a ped wears. (An array of these: the struct never grows.) */
typedef struct KeroWornV1 {
    uint32_t item;     /* the piece: what ped_worn_equip and ped_worn_remove take */
    uint32_t category; /* its slot as a number: the joaat of the slot's name */
    char slot[24];     /* where it's worn: "hats", "jackets", "pants". "" when Kerosene has no name for it */
} KeroWornV1;

/* ---- Live game values (ABI 1.4) -------------------------------------------------------------------------------------- */
/* What a value belongs to (KeroGameValueV1.on). */
enum { KEROSENE_VALUE_WORLD = 0, KEROSENE_VALUE_VEHICLE = 1, KEROSENE_VALUE_PED = 2 };
/* game_value_info: one value there is. */
typedef struct KeroGameValueV1 {
    uint32_t size;    /* set it to sizeof(KeroGameValueV1) first */
    int32_t on;       /* KEROSENE_VALUE_*: what to pass as the entity. The world: NULL */
    int32_t can_set;  /* 0: it can only be read */
    int32_t whole;    /* 1: it's always a whole number, and game_value_set takes no other */
    double low, high; /* what game_value_set takes, both ends included. 0 and 0 when it can only be read */
    char name[64];    /* "vehicle.rpm" */
} KeroGameValueV1;

/* ---- Apps on the in-game phone (ABI 1.4) ----------------------------------------------------------------------------- */
typedef uint32_t KeroPhoneApp; /* an app of yours; 0 is none */
/* The phone's screen, in units: draw between 0, 0 (top left) and these. It's black until you draw on it. */
#define KEROSENE_PHONE_WIDTH 512
#define KEROSENE_PHONE_HEIGHT 1024
/* An app's icon: one of the game's own, as the name64 of a UI picture. These are some of them. */
#define KEROSENE_PHONE_ICON_PLAIN 0x7F76BAFA77B67264ull    /* a plain gray tile (0 is this one too) */
#define KEROSENE_PHONE_ICON_CAMERA 0xC25D6A6B7CA1E49Full
#define KEROSENE_PHONE_ICON_GALLERY 0xFBC21C2FEC307055ull
#define KEROSENE_PHONE_ICON_NEWS 0x7B83E24910C3369Eull
#define KEROSENE_PHONE_ICON_WEATHER 0x45259314ED0862B0ull
/* What phone_is_open says. */
enum {
    KEROSENE_PHONE_IS_CLOSED = 0,
    KEROSENE_PHONE_IS_OPEN = 1,   /* the phone is in the player's hand */
    KEROSENE_PHONE_IS_YOURS = 2   /* and one of your apps is on its screen */
};
/* What happened to your app (KeroPhoneEventV1.event). */
enum {
    KEROSENE_PHONE_OPENED = 1, /* it's on the phone's screen: the player opened it, or phone_app_open did */
    KEROSENE_PHONE_CLOSED = 2, /* it isn't any more: the player went back or put the phone away, phone_app_close, or another app came */
    /* A button, while it's open */
    KEROSENE_PHONE_UP = 3, KEROSENE_PHONE_DOWN = 4, KEROSENE_PHONE_LEFT = 5, KEROSENE_PHONE_RIGHT = 6,
    KEROSENE_PHONE_SELECT = 7, /* A, or Enter */
    KEROSENE_PHONE_BACK = 8    /* B, or Backspace. Return 1 to stay open (to go back a page of your own), 0 to close.
                                  Held for a second it closes the app whatever you return */
};
typedef struct KeroPhoneEventV1 {
    uint32_t size;    /* sizeof(KeroPhoneEventV1) */
    KeroPhoneApp app;
    int32_t event;    /* KEROSENE_PHONE_* */
} KeroPhoneEventV1;
/* What it returns only counts for KEROSENE_PHONE_BACK. More events can come later: return 0 for one you don't know. */
typedef int32_t(KEROSENE_CALL* KeroPhoneEventFn)(void* user, const KeroPhoneEventV1* event);
typedef struct KeroPhoneAppDescV1 {
    uint32_t size;          /* sizeof(KeroPhoneAppDescV1) */
    uint32_t flags;         /* 0 */
    const char* id;         /* a short name of your own, 1 to 32 of A-Z a-z 0-9 . _ -. It can be the same as another addon's.
                               Capitals don't count: "Test" and "test" are one app */
    const char* name;       /* shown under its icon while the tile has focus, UTF-8, up to 63 bytes */
    uint64_t icon;          /* KEROSENE_PHONE_ICON_*, or another UI picture's name64. 0: the plain one */
    float redraw_hz;        /* draws a second while it's open, as hud_create's: 0 every frame */
    KeroHudDrawFn draw;     /* as a widget's: the same draw_* calls, on a screen of 512 x 1024 units (scale 1). frame->hud is 0 */
    KeroPhoneEventFn event; /* may be NULL */
    void* user;             /* given to draw and event */
} KeroPhoneAppDescV1;

/* ---- Weapons (ABI 1.4) ----------------------------------------------------------------------------------------------- */
/* weapon_list and weapon_ammo_get: one weapon a ped has on its body. (weapon_list fills an array of these: the struct never grows.) */
typedef struct KeroWeaponV1 {
    uint32_t weapon;     /* what the other weapon calls take */
    int32_t in_hand;     /* 1: the ped holds it now */
    int32_t magazine;    /* how many rounds its magazine holds */
    int32_t rounds;      /* how many are in it now */
    int32_t total;       /* those and the spare ones together: the game shows rounds / total - rounds */
    char name[64];       /* "Duke 1922", in the player's language; "" when Kerosene has no name for it */
} KeroWeaponV1;
/* weapon_give's flags. */
enum {
    KEROSENE_WEAPON_IN_HAND = 1, /* put it in the ped's hands too */
    KEROSENE_WEAPON_REPLACE = 2  /* no room for one more of its kind: the game takes one away for it, for good */
};
/* weapon_ammo_set: leave this number as it is. */
#define KEROSENE_AMMO_KEEP (-1)
/* weapon_stat_*: how a weapon shoots. All go from 0 to 100, in the game's own numbers: take a weapon's own from weapon_stat_get and
 * multiply it. */
enum {
    KEROSENE_WEAPON_SPREAD = 1,        /* how far the bullets scatter. 0: they go where you aim */
    KEROSENE_WEAPON_BLOOM = 2,         /* how wide the aim circle can get while you shoot */
    KEROSENE_WEAPON_BLOOM_TIME = 3,    /* how long it stays wide */
    KEROSENE_WEAPON_RECOVERY = 4       /* how fast it gets small again */
};

/* ---- Screenshots (ABI 1.4) ------------------------------------------------------------------------------------------- */
/* What screenshot_state says. */
enum {
    KEROSENE_SHOT_WAITING = 0,
    KEROSENE_SHOT_SAVED = 1,     /* the file is complete */
    KEROSENE_SHOT_FAILED = -1    /* it wasn't written, or that's no screenshot of yours */
};

/* Handles. 0 is invalid. They stop being valid when Kerosene reloads. */
typedef uint32_t KeroMenu;
typedef uint32_t KeroItem;

typedef void(KEROSENE_CALL* KeroTickFn)(void* user, double dt_seconds);
typedef void(KEROSENE_CALL* KeroActionFn)(void* user);
typedef void(KEROSENE_CALL* KeroToggleFn)(void* user, int32_t value);
typedef void(KEROSENE_CALL* KeroIntFn)(void* user, int32_t value);
typedef void(KEROSENE_CALL* KeroFloatFn)(void* user, float value);

typedef void(KEROSENE_CALL* KeroStringFn)(void* user, const char* value); /* the text the user typed */
/* Writes UTF-8, NUL-terminated, at most capacity bytes. */
typedef void(KEROSENE_CALL* KeroTextFn)(void* user, char* out, uint32_t capacity);
typedef void(KEROSENE_CALL* KeroJobFn)(void* user);

/* Filled in by the addon in kerosene_addon_info. id must be unique: [A-Za-z0-9._-], e.g. "io.github.you.chaos". */
typedef struct KeroseneAddonInfoV1 {
    uint32_t size;
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t flags;
    char id[KEROSENE_MAX_ID + 1];
    char name[KEROSENE_MAX_LABEL + 1];
    char version[32 + 1];
} KeroseneAddonInfoV1;

/* True when this Kerosene's table has the field (newer fields are missing on an older Kerosene). */
#define KEROSENE_API_HAS(api, field) ((api)->size >= offsetof(KeroseneApiV1, field) + sizeof((api)->field))

/* Pass api->context as the first argument of every call. Callbacks run on the UI fiber and must not wait. */
/* ---- World API (fork extension; this fork ABI 1.22, minor 22; official 1.2, 1.3 and 1.4 fields come first) ------- */
/* An opaque world entity (ped, vehicle or blip). All zero is invalid; a handle stops being valid when the entity is
 * gone, when Kerosene reloads, or when your addon stops. The game's entity reference is two 64-bit cells, so a handle
 * carries both without narrowing. Initialize one with KEROSENE_HANDLE_NONE. */
typedef struct KeroHandle { uint64_t a, b; } KeroHandle;
#define KEROSENE_HANDLE_NONE {0u, 0u}

typedef struct KeroVec3 { float x, y, z; } KeroVec3;

/* ped_info: what a ped is and where. size = sizeof(KeroPedInfoV1). */
typedef struct KeroPedInfoV1 {
    uint32_t size;
    uint64_t model;      /* the game's 64-bit model key */
    uint32_t kind;       /* KEROSENE_KIND_*: human or animal */
    uint32_t alive;      /* 1 alive, 0 dead or dying */
    uint32_t in_vehicle; /* 1 in or using one now */
    KeroHandle vehicle;  /* the vehicle in use, else all zero */
    uint32_t side;       /* relationship group hash (ped::side) */
    uint32_t home_side;  /* the group the game puts it back in */
    uint32_t category;   /* KEROSENE_CATEGORY_*: law, gang, service, ambient, animal, other */
    uint32_t flags;      /* KEROSENE_PEDFLAG_* */
    KeroVec3 pos;
    float heading;
    int32_t health, max_health;
} KeroPedInfoV1;

enum { KEROSENE_KIND_PED = 0, KEROSENE_KIND_ANIMAL = 1 };
enum { KEROSENE_CATEGORY_OTHER = 0, KEROSENE_CATEGORY_LAW = 1, KEROSENE_CATEGORY_GANG = 2,
       KEROSENE_CATEGORY_SERVICE = 3, KEROSENE_CATEGORY_AMBIENT = 4, KEROSENE_CATEGORY_ANIMAL = 5 };
enum { KEROSENE_PEDFLAG_PLAYER = 1, KEROSENE_PEDFLAG_BODYGUARD = 2, KEROSENE_PEDFLAG_ARMED = 4,
       KEROSENE_PEDFLAG_IN_COMBAT = 8 };  /* IN_COMBAT: set from IS_PED_IN_COMBAT(ped, 0); a dead ped never has it */
/* Relationship levels, as SET_RELATIONSHIP_BETWEEN_GROUPS takes them. */
enum { KEROSENE_REL_COMPANION = 0, KEROSENE_REL_RESPECT = 1, KEROSENE_REL_LIKE = 2,
       KEROSENE_REL_NEUTRAL = 3, KEROSENE_REL_DISLIKE = 4, KEROSENE_REL_HATE = 5 };
/* Combat presets: hold position and fight, advance on the target, or use cover (hold / advance). */
enum { KEROSENE_COMBAT_STAND = 0, KEROSENE_COMBAT_CHASE = 1,
       KEROSENE_COMBAT_COVER_HOLD = 2,    /* cover on, Defensive movement, sphere defensive area at the ped */
       KEROSENE_COMBAT_COVER_ADVANCE = 3  /* cover on, WillAdvance movement */ };

/* A placement request for find_spawn_point / spawn_ped_placed (worker fiber). size = sizeof(KeroSpawnQuery). */
typedef struct KeroSpawnQuery {
    uint32_t size;
    uint32_t mode;       /* KEROSENE_SPAWN_FOOT or KEROSENE_SPAWN_ROAD */
    uint32_t flags;      /* KEROSENE_SPAWN_* below; KEROSENE_SPAWN_USE_PLACEMENT is for spawn_ped_placed */
    KeroVec3 centre;
    float min_radius, max_radius;
    KeroHandle enemy;    /* near_cover / out_of_sight reference; all zero means the player */
    /* Appended (ABI 1.2, minor stays 2): older addons have a shorter struct and get the defaults below. Only read
     * when query->size covers the field; Kerosene checks the size before reading. */
    uint32_t seed;           /* 0 = Kerosene picks a rotating per-addon value; otherwise the search start */
    float min_separation;    /* 0 = default 2.0 m: reject a point this close to a recent result of this addon */
    float avoid_player;      /* 0 = default 5.0 m: reject a point this close to the player */
    KeroVec3 cover_from;     /* PREFER_COVER / NEAR_COVER look toward this point (e.g. the enemy area); zero = the enemy
                              * handle when set, otherwise the player. Only read when the struct size covers it. */
} KeroSpawnQuery;

enum { KEROSENE_SPAWN_FOOT = 0, KEROSENE_SPAWN_ROAD = 1, KEROSENE_SPAWN_WATER = 2 };
enum { KEROSENE_SPAWN_AVOID_ROAD = 1, KEROSENE_SPAWN_AVOID_ROOF = 2,
       KEROSENE_SPAWN_OUT_OF_SIGHT = 4, KEROSENE_SPAWN_NEAR_COVER = 8,
       KEROSENE_SPAWN_USE_PLACEMENT = 16,
       KEROSENE_SPAWN_PREFER_COVER = 32,  /* soft: score cover, but never fail the query when there is none */
       /* Fork minor 20: with AVOID_ROOF and the player under a roof, never fall back to street-level points outside.
        * An ally call sets it so the allies are only placed on the player's floor inside the building; a war leaves it
        * clear and may fall back to confirmed street-level points outside (still KEROSENE_NOT_FOUND when none
        * qualifies). Older hosts ignore the bit, so the call behaves as before there. */
       KEROSENE_SPAWN_NO_STREET_FALLBACK = 64 };

/* vehicle_info: what a vehicle is and where. size = sizeof(KeroVehicleInfoV1); it may be read on any vehicle. */
typedef struct KeroVehicleInfoV1 {
    uint32_t size;          /* caller sets sizeof(KeroVehicleInfoV1) */
    int32_t  exists;        /* 0/1 */
    KeroVec3 pos;
    float    heading;       /* degrees */
    float    speed;         /* m/s */
    float    health;        /* engine/body health, -1 if unknown */
    KeroHandle driver;      /* seat -1, 0 if empty */
    int32_t  occupants;     /* count seats -1..10 */
    int32_t  frozen;        /* 0/1, -1 unknown */
    int32_t  drive_task;    /* GET_SCRIPT_TASK_STATUS of the drive-to task: raw value, -1 unknown */
} KeroVehicleInfoV1;

/* places_near: a known airport, marina, helipad or train station. size = sizeof(KeroPlace). */
typedef struct KeroPlace {
    uint32_t size;          /* caller sets sizeof(KeroPlace) */
    uint32_t kind;          /* 0 airport, 1 marina, 2 helipad, 3 train station */
    KeroVec3 pos;
    float heading;          /* 0 unless the data names a runway heading */
    char name[48];
} KeroPlace;

/* The kind values places_near takes (fixed for addons: check KEROSENE_API_HAS before using the call). */
enum { KEROSENE_PLACE_AIRPORT = 0, KEROSENE_PLACE_MARINA = 1, KEROSENE_PLACE_HELIPAD = 2,
       KEROSENE_PLACE_STATION = 3 };

enum { KEROSENE_DRIVE_NORMAL = 786603, KEROSENE_DRIVE_RUSH = 1074528293, KEROSENE_DRIVE_AVOID = 6 };

/* Flags for ped_adopt. KEROSENE_ADOPT_MISSION marks the ped as a mission entity while you hold it. */
enum { KEROSENE_ADOPT_MISSION = 1 };

/* Per-addon world limits. A call over one returns KEROSENE_LIMIT. KEROSENE_MAX_WORLD_PEDS is the legacy compiled
 * default (48); the host's active per-addon ped cap is returned by world_ped_limit (default 48, configurable
 * 8..512 in Addon Settings > Limits > Max World Peds). */
enum { KEROSENE_MAX_WORLD_PEDS = 48, KEROSENE_MAX_WORLD_VEHICLES = 12,
       KEROSENE_MAX_WORLD_SIDES = 16, KEROSENE_MAX_WORLD_BLIPS = 64,
       KEROSENE_WORLD_PEDS_MIN = 8, KEROSENE_WORLD_PEDS_MAX = 512, KEROSENE_WORLD_PEDS_DEFAULT = 48 };

/* Body Shape for the player's current non-story model (World API fork ABI 1.7, minor 7): filled by body_shape_info.
 * flags are KEROSENE_BODYSHAPE_*. model is the ped model key (game::modelOf); model_name is its name (peds::nameOf).
 * controls is how many controls body_shape_control takes (0 .. controls-1), controls_present how many of them the
 * player's ped body store has now. active is 1 when a profile is on the ped now; body_fat and body_muscle are the
 * averages of the profile's fat-kind and muscle-kind controls in percent (0 when there is no profile). Profiles are
 * settings in bodyshape.ini (at most 256 models; kept on Unload, cleared by body_shape_reset all and Reset Kerosene). */
typedef struct KeroBodyShapeInfoV1 {
    uint32_t size;
    uint32_t flags;
    uint64_t model;
    char model_name[64];
    int32_t controls;
    int32_t controls_present;
    int32_t active;
    int32_t reserved;
    float body_fat;
    float body_muscle;
} KeroBodyShapeInfoV1;

/* One Body Shape control, filled by body_shape_control: index 0..KeroBodyShapeInfoV1.controls-1. game_id is the
 * control's "more" game id (its "less" id is in body_shape's own table). has_less is 1 when the control has a
 * less pair and the player's ped body store carries it now (the table's entry otherwise). group is
 * 0..5 (Chest, Belly & Waist, Hips & Butt, Legs, Arms & Shoulders, Back & Neck); kind is 0 shape, 1 fat, 2 muscle.
 * present is 1 when the player's ped body store has the control now (0 on a story character or no profile ped);
 * value is the profile's percent for the control now (0 when none), clamped to lo..hi: -100..150 paired controls
 * (has_less 1), -50..150 single ones. label is the menu label (always filled). */
typedef struct KeroBodyControlV1 {
    uint32_t size;
    uint32_t index;
    uint32_t game_id;
    uint32_t group;
    uint32_t kind;
    uint32_t has_less;
    uint32_t present;
    int32_t reserved;
    float value;
    float lo;
    float hi;
    char label[48];
} KeroBodyControlV1;

/* The remembered Model Changer takeover, filled by takeover_info (World API fork ABI 1.7, minor 7). flags are
 * KEROSENE_TAKEOVER_*. model is the remembered model key (0 when none); model_label is its display name (empty when
 * none). outfit_pieces is how many outfit pieces were remembered (0: a model change only, its own look).
 * auto_resume is 1 when Auto-Resume is on. */
typedef struct KeroTakeoverInfoV1 {
    uint32_t size;
    uint32_t flags;
    uint64_t model;
    char model_label[96];
    int32_t outfit_pieces;
    int32_t auto_resume;
} KeroTakeoverInfoV1;

/* Exact body copy onto the story character (World API fork ABI 1.8, minor 8): filled by body_shape_copy_from_ped,
 * body_shape_copy_nearest and body_shape_copy_info. flags are KEROSENE_BODYCOPY_*; copied is how many body controls
 * the story character's stored exact copy holds (for the copy calls: how many were set by this call), clamped how
 * many source values were clamped into -0.5..1.5 and skipped how many source controls the story character's store
 * lacks (both only from the copy calls; 0 in copy_info). The copy call captures the source ped's live raw control
 * values at the moment of the call, so only copy a ped that is standing normally and not ragdolling/dead (both are
 * refused) or in an animation that does not move these controls; a value the game later resets and Body Shape
 * leaves to the game (let-go, repeated fights) stays stored and counted in copied. source_model is the copied
 * ped's model key (game::modelOf; 0 when none) and source_label its display name (peds::nameOf, at most 63 chars). */
typedef struct KeroBodyCopyV1 {
    uint32_t size;
    uint32_t flags;
    uint32_t copied;
    uint32_t clamped;
    uint32_t skipped;
    uint32_t reserved;
    uint64_t source_model;
    char source_label[64];
} KeroBodyCopyV1;

/* One Model Changer ped catalog entry and its body-copy state (World API fork ABI 1.10, minor 10): filled by
 * body_shape_model_info. size is sizeof(KeroBodyModelInfoV1); index is the entry's 0-based place in the filtered
 * catalog list and total how many entries the filter matches (the same number body_shape_model_count returns; both
 * are filled on every return once out is valid, even when index is out of range). model is the ped model key (never
 * 0; each key is listed once). state is 1 when the game accepts the model, 0 when the catalog hasn't checked it yet
 * (-1 rejected exists in the catalog's own state but rejected models are never enumerated: a listed entry is 0 or 1).
 * name is the catalog's internal model name (e.g. "a_m_m_beach_00"), label its display name (peds::nameOf: the
 * game language's name when there is one, else the catalog's), category its Model Changer category (e.g. "Ambient
 * Male", "Addon: ..."). Text is cut to fit its array (UTF-8 character boundaries kept) and always NUL-terminated. */
typedef struct KeroBodyModelInfoV1 {
    uint32_t size;
    uint32_t index;
    uint32_t total;
    uint32_t reserved;
    uint64_t model;
    int32_t state;
    char name[64];
    char label[96];
    char category[64];
} KeroBodyModelInfoV1;

/* True when this Kerosene's table has the field (newer fields are missing on an older Kerosene). */
#define KEROSENE_API_HAS(api, field) ((api)->size >= offsetof(KeroseneApiV1, field) + sizeof((api)->field))

/* Pass api->context as the first argument of every call. Callbacks run on the UI fiber and must not wait. */
/* Flags for KeroHeatAreaV1.flags and heat_area_get (fork ABI 1.18, minor 18).
 * KEROSENE_HEAT_AREA_LOOKING: no area is known yet; the police-record look is under way or comes next.
 * KEROSENE_HEAT_AREA_UNSUPPORTED: heat is not available on this game build (heat_area_get returns KEROSENE_UNSUPPORTED). */
enum {
    KEROSENE_HEAT_AREA_LOOKING = 1,
    KEROSENE_HEAT_AREA_UNSUPPORTED = 2
};
/* What the police (heat) records currently say about the police search area (fork ABI 1.18, minor 18). This is read
 * from fields of the game's heat records that no game observation has confirmed yet: the centre is read from
 * record+0x100 (x, y, z; the notes' copy+0xD0) and the radius from record+0x110 (copy+0xE0). It is EXPECTED TO MATCH
 * THE SEARCH CIRCLE the minimap draws, UNVERIFIED IN GAME; treat it as a hypothesis. The z value is range-checked but
 * its meaning is not evidenced and it is not used for the inside test (2D distance only). */
typedef struct KeroHeatAreaV1 {
    uint32_t size;            /* sizeof(KeroHeatAreaV1); in: 0 or at least the struct size */
    KeroVec3 centre;          /* x, y from record+0x100; z from record+0x108 (checked finite/in range, unused) */
    float radius;             /* metres, record+0x110; plausible range 20..2000 */
    int32_t tier;             /* heat tier 1..6 of the chosen record; 0 when no area is known */
    int32_t records;          /* police records known now; valid_records = those holding a plausible area */
    int32_t valid_records;
    int32_t player_inside;    /* 1 when the player is within radius of the centre, 2D distance; else 0 */
    float player_distance;    /* 2D metres from the player to the centre; 0 when no area is known */
    uint32_t flags;           /* KEROSENE_HEAT_AREA_LOOKING / KEROSENE_HEAT_AREA_UNSUPPORTED */
} KeroHeatAreaV1;

/* ped_indoors state (fork ABI 1.21, minor 21). Three-valued: unknown changes nothing for a caller. */
enum {
    KEROSENE_INDOOR_UNKNOWN = 0,  /* no usable evidence (probes faulted, unavailable or disagreed without a roof read) */
    KEROSENE_INDOOR_INSIDE = 1,
    KEROSENE_INDOOR_OUTSIDE = 2
};
/* Which evidence the verdict used (bit flags). */
enum {
    KEROSENE_INDOOR_EV_NATIVES = 1,  /* interior id + valid interior, room key and interior scene natives (2 of 3) */
    KEROSENE_INDOOR_EV_ROOF = 2,     /* ground probe from z=1000 found a surface more than 2.5 m above the ped (roof overhead) */
    KEROSENE_INDOOR_EV_FAULT = 4     /* a probe faulted; the state is UNKNOWN */
};
/* Read-only indoor state of one ped (fork ABI 1.21, minor 21). Same trough as the player's indoor spawn check, but
 * for THIS ped and WITHOUT the player-only validation: a non-player read never turns the interior natives off. */
typedef struct KeroPedIndoorsV1 {
    uint32_t size;        /* sizeof(KeroPedIndoorsV1); in: 0 or at least the struct size */
    int32_t state;        /* KEROSENE_INDOOR_UNKNOWN / INSIDE / OUTSIDE */
    uint32_t evidence;    /* KEROSENE_INDOOR_EV_* bits: which evidence decided the state */
    int32_t interior_id;  /* diagnostic: GET_INTERIOR_FROM_ENTITY value read (0 = none) */
    float roof_z;         /* diagnostic: ground z from the z=1000 roof probe (0 when the probe did not answer) */
    uint32_t reserved;    /* 0 */
} KeroPedIndoorsV1;

/* world_object_scan flags (fork ABI 1.22, minor 22). */
#define KEROSENE_OBJECT_FLAG_HANDLE 1u  /* a live entity handle was resolved for this object */
#define KEROSENE_OBJECT_FLAG_BROKEN 2u  /* HAS_OBJECT_BEEN_BROKEN is true for the resolved handle */
/* One object prop found by world_object_scan (fork ABI 1.22, minor 22), passed back to world_object_break. */
typedef struct KeroObjectInfoV1 {
    uint32_t size;        /* sizeof(KeroObjectInfoV1); in: 0 or at least the struct size */
    uint32_t flags;       /* KEROSENE_OBJECT_FLAG_HANDLE / _BROKEN */
    uint64_t model_key;   /* the game's 64-bit model key */
    KeroHandle handle;    /* live object entity handle when flags has HANDLE; else zeros */
    KeroVec3 pos;         /* world position of the object */
    float distance;       /* metres from the scan point */
    uint32_t object_id;   /* object-pool entity id when known; else 0 */
    uint32_t reserved;    /* 0 */
} KeroObjectInfoV1;


/* (fork ABI 1.11, minor 11) The player's wanted state, from wanted_state_get: the wanted stars, the law's wanted
 * score and the red heat stars (Heat: the police know who you are and keep looking after the stars are gone).
 *   wanted  PLAYER::GET_PLAYER_WANTED_LEVEL: the stars the game shows now (white, flashing, grey, hollow white
 *           included), 0 none. The player ped is asked first, the player index as a fallback.
 *   score   LAW::GET_WANTED_SCORE: the law's points against you now, 0 none. This can be above 0 while wanted is
 *           still 0 (a crime reported, the suspect unknown, police on the way: hollow white stars, the state the
 *           wanted level doesn't count yet), and while the stars are up.
 *   heat    the highest red heat tier in the police records known now, 0..6 (up to 6; the game shows them in red
 *           while the stars are on, solid, and as the heat drains, hollow); 0 none known; -1 heat is not known:
 *           see flags.
 *   flags   KEROSENE_WANTED_* below. */
typedef struct KeroWantedStateV1 {
    uint32_t size;
    int32_t wanted;
    int32_t score;
    int32_t heat;
    uint32_t flags;
} KeroWantedStateV1;

/* Flags for ped_ammo_set. */
enum {
    KEROSENE_AMMO_FINITE = 1,             /* count the rounds down and switch the ped's infinite clip off */
    KEROSENE_AMMO_STRIP_WHEN_EMPTY = 2    /* at 0 rounds, remove the ped's carry class for that weapon */
};

/* Modes for air_task. */
enum { KEROSENE_AIR_GOTO = 0, KEROSENE_AIR_CIRCLE = 1, KEROSENE_AIR_CHASE = 2, KEROSENE_AIR_LAND = 3,
       KEROSENE_AIR_LAND_RUNWAY = 4 };  /* planes only: TASK_PLANE_MISSION mission 20 to a runway point */

/* Flags for KeroBodyShapeInfoV1.flags. */
enum {
    KEROSENE_BODYSHAPE_SUPPORTED = 1,    /* the Body Shape body-control runtime works on this game build */
    KEROSENE_BODYSHAPE_STORY = 2,        /* the player is the story character (Jason/Lucia): use Wardrobe > Body Shape */
    KEROSENE_BODYSHAPE_ELIGIBLE = 4,     /* the player is a non-story human ped model Body Shape can shape */
    KEROSENE_BODYSHAPE_PROFILE = 8,      /* a non-zero profile is remembered for this model */
    KEROSENE_BODYSHAPE_APPLIED = 16,     /* that profile is on the player's ped now */
    KEROSENE_BODYSHAPE_UNSUPPORTED = 32, /* the model has no body-control store or controls (animals too) */
    KEROSENE_BODYSHAPE_LOADING = 64      /* no player ped yet */
};

/* Flags for KeroTakeoverInfoV1.flags. */
enum {
    KEROSENE_TAKEOVER_REMEMBERED = 1,    /* a takeover is remembered (model and outfit saved) */
    KEROSENE_TAKEOVER_AUTO = 2,          /* Auto-Resume is on */
    KEROSENE_TAKEOVER_TRANSFORMED = 4,   /* the player is in a non-story model now */
    KEROSENE_TAKEOVER_PLAYING = 8        /* ... and it is the remembered model */
};

/* Flags for KeroBodyCopyV1.flags. */
enum {
    KEROSENE_BODYCOPY_SUPPORTED = 1,    /* the Body Shape game runtime is usable */
    KEROSENE_BODYCOPY_READY = 2,        /* the player is the story character now and can be copied onto */
    KEROSENE_BODYCOPY_ACTIVE = 4,       /* an exact body copy is stored for the story character */
    KEROSENE_BODYCOPY_EXACT = 8         /* ... and it is stored as exact absolute control targets */
};

/* Flags for KeroWantedStateV1.flags (fork ABI 1.11, minor 11). With neither set, heat is known (0..6).
 * KEROSENE_WANTED_HEAT_LOOKING: the heat records are not known yet; a look is under way or comes next (heat -1).
 * KEROSENE_WANTED_HEAT_UNSUPPORTED: heat is not available on this game build (heat -1; no look is started). */
enum {
    KEROSENE_WANTED_HEAT_LOOKING = 1,     /* looking for the police records now (heat is -1 until they're known) */
    KEROSENE_WANTED_HEAT_UNSUPPORTED = 2  /* game build without heat support (heat is -1) */
};

typedef struct KeroseneApiV1 {
    uint32_t size;
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t init_reason;
    uint32_t kerosene_major, kerosene_minor, kerosene_patch;
    uint32_t game_build;
    const char* kerosene_version;
    void* context;

    /* Runs fn every frame (one tick per addon; null removes it). */
    int32_t(KEROSENE_CALL* register_tick)(void* ctx, KeroTickFn fn, void* user);

    /* Stop being called now. Don't call this from DllMain: Kerosene may already be unloaded (Insert reloads every plugin). */
    int32_t(KEROSENE_CALL* unregister_addon)(void* ctx);

    /* Runs fn on the worker fiber, where it may wait. KEROSENE_QUEUE_FULL when too many are pending. */
    int32_t(KEROSENE_CALL* post_job)(void* ctx, const char* label, KeroJobFn fn, void* user);

    /* Your first page is your entry on the Addons page. */
    KeroMenu(KEROSENE_CALL* menu_create)(void* ctx, const char* title);
    int32_t(KEROSENE_CALL* menu_set_visible)(void* ctx, KeroMenu menu, int32_t visible);

    /* Items. Kerosene keeps each value and calls fn on every change. Each returns 0 on failure. */
    KeroItem(KEROSENE_CALL* add_action)(void* ctx, KeroMenu menu, const char* label, const char* description,
                                        KeroActionFn fn, void* user);
    KeroItem(KEROSENE_CALL* add_toggle)(void* ctx, KeroMenu menu, const char* label, const char* description,
                                        int32_t initial, KeroToggleFn fn, void* user);

    /* fmt: one printf conversion for the number (%d / %i; for add_float %f %g %e), flags, a width and a precision of
     * up to two digits, any text and %% around it ("%d s", "%d%%", "x%.1f"). Anything else shows as %d / %.2f. */
    KeroItem(KEROSENE_CALL* add_int)(void* ctx, KeroMenu menu, const char* label, const char* description,
                                     int32_t initial, int32_t min, int32_t max, int32_t step, const char* fmt,
                                     KeroIntFn fn, void* user);

    KeroItem(KEROSENE_CALL* add_float)(void* ctx, KeroMenu menu, const char* label, const char* description,
                                       float initial, float min, float max, float step, const char* fmt,
                                       KeroFloatFn fn, void* user);
    KeroItem(KEROSENE_CALL* add_list)(void* ctx, KeroMenu menu, const char* label, const char* description,
                                      const char* const* options, uint32_t option_count, int32_t initial,
                                      KeroIntFn fn, void* user);

    KeroItem(KEROSENE_CALL* add_link)(void* ctx, KeroMenu menu, const char* label, const char* description,
                                      KeroMenu target);

    /* Read-only row; fn supplies the right-hand text each time it is drawn, so keep it fast. */
    KeroItem(KEROSENE_CALL* add_info)(void* ctx, KeroMenu menu, const char* label, const char* description,
                                      KeroTextFn fn, void* user);

    /* Change an item after creation. item_remove takes it away for good; its handle isn't used
     * again until your addon is stopped and started. */
    int32_t(KEROSENE_CALL* item_set_label)(void* ctx, KeroItem item, const char* label);
    int32_t(KEROSENE_CALL* item_set_badge)(void* ctx, KeroItem item, int32_t badge);
    int32_t(KEROSENE_CALL* item_set_toggle)(void* ctx, KeroItem item, int32_t value);
    int32_t(KEROSENE_CALL* item_set_int)(void* ctx, KeroItem item, int32_t value);
    /* Past the row's range it stops at the end. Not a number: KEROSENE_BAD_ARG (from Kerosene 0.15.0). */
    int32_t(KEROSENE_CALL* item_set_float)(void* ctx, KeroItem item, float value);
    int32_t(KEROSENE_CALL* item_set_list)(void* ctx, KeroItem item, int32_t index);

    int32_t(KEROSENE_CALL* item_remove)(void* ctx, KeroItem item);

    /* A corner message. log writes to ViceHook.log tagged with your id. */
    void(KEROSENE_CALL* notify)(void* ctx, const char* utf8);
    void(KEROSENE_CALL* log)(void* ctx, int32_t level, const char* utf8);

    /* Events (ABI 1.1): check KEROSENE_API_HAS(api, subscribe) first. Returns a handle (above 0), or 0 on failure. */
    int32_t(KEROSENE_CALL* subscribe)(void* ctx, uint32_t event_type, KeroEventFn fn, void* user);
    int32_t(KEROSENE_CALL* unsubscribe)(void* ctx, int32_t handle);

    /* Dynamic pages (ABI 1.1). menu_clear removes every item of a page at once; their handles stop working. */
    int32_t(KEROSENE_CALL* menu_clear)(void* ctx, KeroMenu menu);
    int32_t(KEROSENE_CALL* item_set_visible)(void* ctx, KeroItem item, int32_t visible);
    int32_t(KEROSENE_CALL* item_set_description)(void* ctx, KeroItem item, const char* description);

    /* Your own folder, mods\Kerosene\addons\<id>\ (made if missing): UTF-8 with a closing backslash. KEROSENE_LIMIT if too small. */
    int32_t(KEROSENE_CALL* get_data_dir)(void* ctx, char* out, uint32_t capacity);

    /* KEROSENE_STATE_* flags now. An addon that draws its own overlay should draw nothing while CLEAN_MODE is set. */
    uint32_t(KEROSENE_CALL* get_state)(void* ctx);

    /* Data for Kerosene's lists. kind: KEROSENE_DATA_*. Shown under the category "<your name>: <category>" (category may be
     * NULL: "Other"); scenarios have no categories and show only their label. For vehicles and peds `name` is the model name and `key` its 64-bit key (0: Kerosene hashes the name);
     * for scenarios `name` is the label and `key` the hash (0: Kerosene hashes the label). The same entries can be put in
     * vehicles.txt, peds.txt and scenarios.txt in your data folder. They are removed when your addon stops.
     * KEROSENE_BAD_ARG: a name over 64 bytes or a category over 48, one with a | or a new line, a blank name, or (it would be a
     * comment in those files) a scenario's name or the others' category that starts with #. */
    int32_t(KEROSENE_CALL* add_data)(void* ctx, int32_t kind, const char* category, const char* name, uint64_t key);

    /* A place for Teleport > Locations. x, y, z are game coordinates (z 1 or less: find the ground). region and district may be NULL;
     * category is shown as "<your name>: <category>". The same can be a locations.txt in your data folder (Kerosene's
     * format: id|x|y|z|region|district|category|flags|name|area). A themes folder in your data folder adds themes to
     * Settings > Appearance > Theme, named "<your name>: <theme name>". KEROSENE_BAD_ARG: names as for add_data, or a
     * coordinate past 100,000. */
    int32_t(KEROSENE_CALL* add_location)(void* ctx, const char* name, float x, float y, float z, const char* region, const char* district, const char* category);

    /* A heading on a page: shown as "---- label ----". An empty label gives a plain separator line. */
    KeroItem(KEROSENE_CALL* add_header)(void* ctx, KeroMenu menu, const char* label);

    /* A row that shows `initial` on the right; selecting it opens a text prompt (`prompt`, or the label when NULL) and, once
     * the user confirms, fn(user, text) is called. The player can type up to 40 characters. Cancelling does nothing.
     * item_set_text changes the shown text, up to KEROSENE_MAX_TEXT bytes, as `initial` (fn is not called). */
    KeroItem(KEROSENE_CALL* add_text_input)(void* ctx, KeroMenu menu, const char* label, const char* description, const char* prompt,
                                            const char* initial, KeroStringFn fn, void* user);
    int32_t(KEROSENE_CALL* item_set_text)(void* ctx, KeroItem item, const char* text);

    /* Keep the value of a toggle, number, list or text item between sessions (call it right after creating the item).
     * Kerosene stores it in values.ini in your data folder under "<page title>/<label>", so give saved items a label that is
     * unique on their page and don't rename them. If another value than the one you created the item with was saved, it replaces
     * that one, and your callback is called with it on the next tick (not inside init). The same value: no call. The user can turn this off in Addon Settings. */
    int32_t(KEROSENE_CALL* item_set_saved)(void* ctx, KeroItem item, int32_t saved);

    /* Spawning (ABI 1.2, Kyuhl's pull request #102): check KEROSENE_API_HAS(api, spawn_vehicle) first.
     * Creates a vehicle or ped the way Kerosene's own Vehicle and Ped Spawners do (the model is loaded, made, retried once,
     * released): model_key is the 64-bit model key (model_key() gives it for a name), x, y, z game coordinates, heading in
     * radians (GTA VI's unit; facing heading h, ahead is (-sin h, cos h)). The entity is a mission entity (it doesn't
     * despawn), counts as Kerosene's (World > Clear Area removes a vehicle or ped, not an object) and is yours: delete it with delete_spawned.
     * On KEROSENE_OK out_handle gets the game's 16-byte entity reference {a, b}, as in KeroEntitySpawnedV1; on any other
     * result it is zeroed.
     * Only from inside a job you posted with post_job: creating waits frames on the worker fiber, and the call returns
     * once the entity exists (or with KEROSENE_ERROR when the game won't make it). Anywhere else: KEROSENE_NOT_IN_JOB,
     * nothing done. KEROSENE_BAD_ARG: no out_handle, a coordinate that isn't a number, or a key that isn't a model of that
     * kind in this game build. KEROSENE_LIMIT: you already have Max Spawned Entities alive, or
     * (0.15.0) your share of vehicles or peds, or all addons together have used them up (Addon Settings > Limits, Shared Limits).
     * Other addons get KEROSENE_EVENT_ENTITY_SPAWNED for a vehicle or ped; the addon that called is not told (it has the handle). */
    int32_t(KEROSENE_CALL* spawn_vehicle)(void* ctx, uint64_t model_key, float x, float y, float z, float heading, uint64_t out_handle[2]);
    int32_t(KEROSENE_CALL* spawn_ped)(void* ctx, uint64_t model_key, float x, float y, float z, float heading, uint64_t out_handle[2]);
    /* The same for an object (a prop, the create behind Spawn by Hash and the Spooner), placed exactly at x, y, z. */
    int32_t(KEROSENE_CALL* spawn_object)(void* ctx, uint64_t model_key, float x, float y, float z, float heading, uint64_t out_handle[2]);

    /* Deletes an entity your spawn calls made (from anywhere: no job needed). KEROSENE_OK when it is gone,
     * KEROSENE_BAD_HANDLE when it isn't one of yours or was gone already, KEROSENE_ERROR when the game kept it: it can let go of one a moment late, so
     * (0.15.0) Kerosene then keeps trying for 2 seconds by itself. */
    int32_t(KEROSENE_CALL* delete_spawned)(void* ctx, const uint64_t handle[2]);

    /* The 64-bit model key of a model name, as Kerosene's lists have it ("buffalo", "player_story000_00"); a name its lists
     * don't have is hashed the way the game hashes model names. 0 for an empty or over-long name. From anywhere. */
    uint64_t(KEROSENE_CALL* model_key)(void* ctx, const char* name);

    /* What a model key is: KEROSENE_ENTITY_VEHICLE, _PED or _OBJECT (Kerosene's lists, else the game), or -1 when this game
     * build has no such model. From anywhere (nothing is loaded). A few ped models are only known to the game once they've
     * been requested: they answer -1 here, and spawn_ped still loads and makes them. */
    int32_t(KEROSENE_CALL* model_kind)(void* ctx, uint64_t model_key);

    /* Where the ped you control stands: out[0..2] x, y, z and out[3] its heading in radians. KEROSENE_ERROR when there is no
     * player ped yet (a loading screen). From anywhere. */
    int32_t(KEROSENE_CALL* get_player_position)(void* ctx, float out[4]);

    /* The Workshop (ABI 1.3): check KEROSENE_API_HAS(api, get_workshop_info) first.
     * get_workshop_info: what the Workshop knows about your addon, found by its .asi's file name (out->size must be set first). KEROSENE_OK with the flags;
     * KEROSENE_ERROR when it has never heard of it (not listed and not installed by it). From anywhere
     * on the UI fiber; nothing is downloaded by the call. */
    int32_t(KEROSENE_CALL* get_workshop_info)(void* ctx, KeroWorkshopInfoV1* out);
    /* Opens the menu on a Workshop item's page: id null or "" for your own, or another id (a theme made for your addon, an
     * addon yours works with). KEROSENE_ERROR when the Workshop doesn't list it; KEROSENE_NOT_ACTIVE when the player hasn't
     * turned the Workshop on (the menu opens on its first page, which asks). */
    int32_t(KEROSENE_CALL* open_workshop_page)(void* ctx, const char* id);

    /* ---- HUD widgets (ABI 1.3): check KEROSENE_API_HAS(api, hud_create) first. See "Drawing and HUD widgets" above. ----
     * hud_create: a widget, shown from the next frame (unless OFF_BY_DEFAULT, or the player turned it off before). 0 on a
     * bad desc (logged), a second widget with the same id, or past Max HUD Widgets (Addon Settings > Limits, 16). It goes
     * when your addon stops. hud_set_visible: your own switch (a speedometer only in a vehicle); the player's is separate,
     * and both must be on. hud_set_size: a new box size (a list that grew). hud_redraw: draw again on the next frame (for
     * ON_DEMAND, or sooner than redraw_hz). hud_get_info: where the player put it, and whether it shows. */
    KeroHud(KEROSENE_CALL* hud_create)(void* ctx, const KeroHudDescV1* desc);
    int32_t(KEROSENE_CALL* hud_remove)(void* ctx, KeroHud hud);
    int32_t(KEROSENE_CALL* hud_set_visible)(void* ctx, KeroHud hud, int32_t visible);
    int32_t(KEROSENE_CALL* hud_set_size)(void* ctx, KeroHud hud, float width, float height);
    int32_t(KEROSENE_CALL* hud_redraw)(void* ctx, KeroHud hud);
    int32_t(KEROSENE_CALL* hud_get_info)(void* ctx, KeroHud hud, KeroHudInfoV1* out);

    /* ---- Drawing (ABI 1.3): only inside your widget's draw function; units and 0xRRGGBBAA colours. Drawn in the order
     * called, later on top. Nothing is clipped to the box unless you clip_begin. ----
     * draw_rect: a filled rectangle. draw_box: a panel (KeroBoxStyleV1: fill, gradient, rounded corners, border, shadow). */
    void(KEROSENE_CALL* draw_rect)(void* ctx, float x, float y, float w, float h, uint32_t color);
    void(KEROSENE_CALL* draw_box)(void* ctx, float x, float y, float w, float h, const KeroBoxStyleV1* style);
    /* A straight, smooth line `width` units wide (0: the thinnest), flat ends. draw_lines: a line through `count` points
     * (xy: x0, y0, x1, y1...), with round joins; closed 1 joins the last point to the first. */
    void(KEROSENE_CALL* draw_line)(void* ctx, float x0, float y0, float x1, float y1, float width, uint32_t color);
    void(KEROSENE_CALL* draw_lines)(void* ctx, const float* xy, uint32_t count, float width, uint32_t color, int32_t closed);
    /* A filled shape of 3 to 64 points (xy pairs); one that crosses itself fills even-odd. */
    void(KEROSENE_CALL* draw_poly)(void* ctx, const float* xy, uint32_t count, uint32_t color);
    /* A circle round cx, cy: filled when width is 0, else a ring `width` units wide (inside the radius). */
    void(KEROSENE_CALL* draw_circle)(void* ctx, float cx, float cy, float radius, float width, uint32_t color);
    /* Part of a ring (a gauge): from start_deg to end_deg, degrees clockwise from 12 o'clock (-120 to 120: a speedometer's
     * dial). width 0: a filled slice (a pie chart). */
    void(KEROSENE_CALL* draw_arc)(void* ctx, float cx, float cy, float radius, float width, float start_deg, float end_deg, uint32_t color);
    /* Text at x, y (flags: KEROSENE_TEXT_*, alignment and effects) in the default font; draw_text_ex with a full style. */
    void(KEROSENE_CALL* draw_text)(void* ctx, float x, float y, const char* utf8, float font_size, uint32_t color, uint32_t flags);
    void(KEROSENE_CALL* draw_text_ex)(void* ctx, float x, float y, const char* utf8, const KeroTextStyleV1* style);
    /* How wide (returned) and tall (*out_height, may be NULL) text is in that style, units: WRAP and max_width included.
     * Anywhere, not only in draw. Windows' fonts other than the default are measured closely, not exactly. */
    float(KEROSENE_CALL* measure_text)(void* ctx, const char* utf8, const KeroTextStyleV1* style, float* out_height);
    /* A picture stretched over x, y, w, h. w or h 0 (or below) keeps its shape from the other; both 0: its own size, one
     * unit a pixel. opacity 0..1. draw_image_glow adds its light to what's under it (a glow, a light): color tints it,
     * and alpha 0x80 adds it as it is (0xFF about twice); not inside clip_begin. */
    void(KEROSENE_CALL* draw_image)(void* ctx, KeroTexture texture, float x, float y, float w, float h, float opacity);
    void(KEROSENE_CALL* draw_image_glow)(void* ctx, KeroTexture texture, float x, float y, float w, float h, uint32_t color);
    /* What is drawn until clip_end shows only inside x, y, w, h (radius: rounded; w = h = 2 * radius: a circle, for a round
     * minimap). The edge is soft (a few pixels). Clips nest; one left open ends with the draw. */
    void(KEROSENE_CALL* clip_begin)(void* ctx, float x, float y, float w, float h, float radius);
    void(KEROSENE_CALL* clip_end)(void* ctx);
    /* Where a point of the game world is in your box, units (in draw only). KEROSENE_ERROR when it's behind the camera or
     * off the screen. Use a FULLSCREEN widget to mark things in the world. */
    int32_t(KEROSENE_CALL* world_to_screen)(void* ctx, const float world[3], float out_xy[2]);

    /* ---- Pictures and fonts (ABI 1.3); anywhere on the UI fiber. They go when your addon stops. ----
     * texture_load: a PNG, JPEG, BMP, GIF or TIFF file; a relative path is in your data folder. 0 if there's no such
     * file (or past Max Textures, Addon Settings > Limits). Decoded when first drawn. texture_create: a picture from
     * pixels, width * height of 0xRRGGBBAA, row after row from the top (copied; at most 4096 a side). texture_update:
     * new pixels for one texture_create made (any size): a live picture, such as a minimap you draw yourself. */
    KeroTexture(KEROSENE_CALL* texture_load)(void* ctx, const char* path);
    KeroTexture(KEROSENE_CALL* texture_create)(void* ctx, uint32_t width, uint32_t height, const uint32_t* rgba);
    int32_t(KEROSENE_CALL* texture_update)(void* ctx, KeroTexture texture, uint32_t width, uint32_t height, const uint32_t* rgba);
    /* Its size in pixels (out[0] width, out[1] height). KEROSENE_ERROR when a file's size can't be read (TIFF). */
    int32_t(KEROSENE_CALL* texture_size)(void* ctx, KeroTexture texture, uint32_t out[2]);
    int32_t(KEROSENE_CALL* texture_release)(void* ctx, KeroTexture texture);
    /* A font of pictures: a folder (relative: in your data folder) with metrics.txt and one PNG per character, as
     * tools\make_font_glyphs.py makes from a font file. Glyphs are drawn in their own colours. 0 when the folder has no usable font. */
    KeroFont(KEROSENE_CALL* font_load)(void* ctx, const char* folder);

    /* ---- Hotkeys (ABI 1.3); on the UI fiber. They go when your addon stops. ----
     * register_hotkey: listed in Settings > Hotkeys > Addon Hotkeys from now on. 0 on a bad id or no name (logged), a
     * second hotkey with the same id, or past Max Hotkeys (Addon Settings > Limits, 32). A default key or combo that
     * can't be one (taken, a mouse button, a pad combo that isn't two buttons) is left off, and logged. The callback runs on the UI fiber when its key
     * or combo is pressed (not while the player types in a text box or picks a key, nor in Spooner Mode). hotkey_state:
     * KEROSENE_INPUT_* for it this frame, the same rules: poll it in your tick instead of a callback if you like.
     * hotkey_set_enabled: your own switch (0: it does nothing, and its key stays its own). hotkey_get_info: its key and
     * combo now, and their names. add_hotkey_row: a row on one of your pages that shows the hotkey and changes it (the
     * same as its row in Settings > Hotkeys). */
    KeroHotkey(KEROSENE_CALL* register_hotkey)(void* ctx, const KeroHotkeyDescV1* desc);
    int32_t(KEROSENE_CALL* hotkey_remove)(void* ctx, KeroHotkey hotkey);
    uint32_t(KEROSENE_CALL* hotkey_state)(void* ctx, KeroHotkey hotkey);
    int32_t(KEROSENE_CALL* hotkey_set_enabled)(void* ctx, KeroHotkey hotkey, int32_t enabled);
    int32_t(KEROSENE_CALL* hotkey_get_info)(void* ctx, KeroHotkey hotkey, KeroHotkeyInfoV1* out);
    KeroItem(KEROSENE_CALL* add_hotkey_row)(void* ctx, KeroMenu menu, KeroHotkey hotkey);

    /* ---- Reading input (ABI 1.3); any time on the UI fiber, this frame's state. Nothing reads as held or pressed while
     * the game's window isn't in front, and no key or typed text while Kerosene's own text box is open (the keys are its;
     * the pad and the mouse still read). The pad is also read while the game is in plain view behind another program. ----
     * key_state: KEROSENE_INPUT_* for one virtual-key code (VK_LBUTTON, VK_RBUTTON and VK_MBUTTON: the mouse's). With the
     * menu open its keys move the menu as well: use KEROSENE_STATE_MENU_OPEN (get_state) to leave them alone then.
     * key_modifiers: KEROSENE_MOD_* held now. text_typed: the characters typed since the last frame, UTF-8, in the
     * player's keyboard layout (Shift, AltGr), NUL-terminated in at most capacity bytes; returns the length (0: none).
     * Backspace, Enter and the arrows type nothing: read them with key_state. It starts collecting at your first call. */
    uint32_t(KEROSENE_CALL* key_state)(void* ctx, uint32_t vk);
    uint32_t(KEROSENE_CALL* key_modifiers)(void* ctx);
    uint32_t(KEROSENE_CALL* text_typed)(void* ctx, char* out, uint32_t capacity);
    /* The pad (KEROSENE_ERROR with connected 0 when there is none) and the mouse (KEROSENE_ERROR with inside 0 while the
     * game's window isn't in front). Under larp, Vodka and SHADDER the game holds the pointer still in the middle for
     * looking around (their cursor lock, F6, lets it go): x and y then stay put; buttons and wheel still work. */
    int32_t(KEROSENE_CALL* pad_state)(void* ctx, KeroPadStateV1* out);
    int32_t(KEROSENE_CALL* mouse_state)(void* ctx, KeroMouseStateV1* out);
    /* Where the mouse pointer is in one of your widgets, units (out_xy may be NULL): 1 over it, 0 not (out_xy still
     * set, past its edges), -1 when the widget isn't on the screen or there's no pointer. For clickable widgets. */
    int32_t(KEROSENE_CALL* mouse_in_hud)(void* ctx, KeroHud hud, float out_xy[2]);
    /* A name to show for a key, a combination, a pad combo or one pad button ("Ctrl+F6", "RB + Left", "Cross"): key and
     * mods, or pad, or both ("F6 / RB + Left"). Returns its length; out gets it NUL-terminated, cut to capacity. */
    uint32_t(KEROSENE_CALL* input_name)(void* ctx, uint32_t key, uint32_t mods, uint32_t pad, char* out, uint32_t capacity);

    /* ---- Keeping input from the game (ABI 1.3): for this frame and a moment after, so call it every tick while it should
     * hold (while your own screen is open) and simply stop when it closes. ----
     * input_capture: KEROSENE_CAPTURE_*; returns those that took (MOUSE needs ViceHook 0.12.0; with no per-key filter in
     * this setup KEYBOARD still takes, through ViceHook). block_key: one key, the rest still reach the game; KEROSENE_ERROR
     * when this setup can't keep a single key from the game. */
    uint32_t(KEROSENE_CALL* input_capture)(void* ctx, uint32_t what);
    int32_t(KEROSENE_CALL* block_key)(void* ctx, uint32_t vk);

    /* ---- Named events (ABI 1.3): addons, ViceHook plugins and Lua mods talking to each other ----
     * emit_event: sends NAME with JSON (NULL or "": null) to every addon that subscribed to it, delivered on the next
     * frame on the UI fiber (never back to you, never inside this call), and on ViceHook's event bus, where other
     * plugins and Lua mods hear it (vh.on in Lua). NAME: 1 to 128 of A-Z a-z 0-9 _ : . - ; start it with your addon's
     * name ("multiplayer.player_joined"). The JSON must be valid, at most 32 KiB. The game's event names (player_died,
     * ...), ViceMenu's (menu_opened, mod_loaded, ...) and kerosene.* are taken. KEROSENE_BAD_ARG for a bad name or
     * JSON, KEROSENE_QUEUE_FULL when too many wait. subscribe_named: a name, "prefix*" (every name that starts so:
     * "multiplayer.*") or "*" (every one); unsubscribe drops it. Kerosene sends its own events on to the bus too, as
     * kerosene.menu_opened, kerosene.teleported ({"x","y","z","water"}) and so on (docs/ADDONS.md), for plugins and mods. */
    int32_t(KEROSENE_CALL* emit_event)(void* ctx, const char* name, const char* json);
    int32_t(KEROSENE_CALL* subscribe_named)(void* ctx, const char* name, KeroEventFn fn, void* user);
    /* JSON for C: json_get finds the value at PATH in JSON and returns its KEROSENE_JSON_* kind; out gets it as text
     * (a string unescaped, a number as "12" or "0.5", true / false / null, an array or object as compact JSON), cut to
     * capacity at a whole character. PATH: members by name and array items by number, joined with dots
     * ("players.0.name", "pos.x"; "" is the whole value); a last "#" gives a count ("players.#": how many players; of a
     * string, its bytes). JSON nested more than 64 levels deep isn't read (NONE).
     * json_quote writes TEXT as a JSON string with its quotes ("Jo \"Jay\""), for building JSON with snprintf; it
     * returns the whole length (more than capacity - 1: out was too small and is cut). Anywhere, any time. */
    int32_t(KEROSENE_CALL* json_get)(void* ctx, const char* json, const char* path, char* out, uint32_t capacity);
    uint32_t(KEROSENE_CALL* json_quote)(void* ctx, const char* text, char* out, uint32_t capacity);

    /* ---- Services (ABI 1.3): functions one addon offers and others call. See "Services and dependencies" above. ----
     * publish: NAME (as an event name: 1 to 128 of A-Z a-z 0-9 _ : . - ; start it with your addon's name,
     * "multiplayer.send") can be called from now until you unpublish it or stop. KEROSENE_DUPLICATE_ID when another addon
     * (or you) has it, KEROSENE_BAD_ARG for a bad name or kerosene.*, KEROSENE_LIMIT past Max Services (Addon Settings >
     * Limits, 64). unpublish: takes away a service or interface of yours (KEROSENE_NOT_FOUND: you have none of that name).
     * call: runs the service now, in your call, and returns its result: KEROSENE_NOT_FOUND when no running addon has
     * it, KEROSENE_BAD_ARG for JSON that isn't JSON (JSON NULL or "": null), KEROSENE_ERROR when the service faulted (its
     * addon is blamed, not you), KEROSENE_LIMIT past 16 calls inside each other. *reply (may be NULL) gets the JSON the
     * service sent back ("null" if none, or when Kerosene gave the error), valid until you call again or this callback returns: copy what you
     * keep. From anywhere on the game's thread, a job too. Arguments and replies: at most 1 MiB. The built-in
     * kerosene.addons, kerosene.services and kerosene.version list what's there.
     * call_reply: inside your service, the JSON to send back (the last one counts). KEROSENE_BAD_ARG for JSON that isn't,
     * KEROSENE_BAD_HANDLE outside that call. */
    int32_t(KEROSENE_CALL* publish)(void* ctx, const char* name, KeroServiceFn fn, void* user);
    int32_t(KEROSENE_CALL* unpublish)(void* ctx, const char* name);
    int32_t(KEROSENE_CALL* call)(void* ctx, const char* name, const char* json, const char** reply);
    int32_t(KEROSENE_CALL* call_reply)(void* ctx, const KeroCallV1* call, const char* json);
    /* Interfaces, for speed: publish_interface offers a pointer under NAME, usually a struct of your functions that your
     * own header describes (start it with a uint32_t size, and only add to its end, as KeroseneApiV1 does). get_interface
     * returns it, or NULL. Calls through it go straight to the other addon: no JSON, no checks, its faults are yours. Keep
     * the pointer only while you require its addon (KEROSENE_ADDON_REQUIRES: you stop before it does), or drop it on
     * KEROSENE_EVENT_SERVICE_REMOVED / _ADDON_STOPPED, which come at once; else get it again each time (it's quick). */
    int32_t(KEROSENE_CALL* publish_interface)(void* ctx, const char* name, const void* table);
    const void*(KEROSENE_CALL* get_interface)(void* ctx, const char* name);
    /* service_info: who offers NAME (out->size set first): KEROSENE_OK, or KEROSENE_NOT_FOUND. */
    int32_t(KEROSENE_CALL* service_info)(void* ctx, const char* name, KeroServiceInfoV1* out);
    /* has_addon: 1 when an addon matching a requirement line is running ("io.github.you.voice >= 2", "kerosene >= 0.13.5"),
     * else 0: for an optional dependency. addon_info: an addon's state, name and version (out->size set first):
     * KEROSENE_OK, or KEROSENE_NOT_FOUND when it isn't installed (or Kerosene hasn't found it yet). */
    int32_t(KEROSENE_CALL* has_addon)(void* ctx, const char* requirement);
    int32_t(KEROSENE_CALL* addon_info)(void* ctx, const char* id, KeroAddonStatusV1* out);

    /* ---- Paths (ABI 1.4): check KEROSENE_API_HAS(api, get_game_dir) first. ----
     * get_game_dir: the game's root folder (holding data\ttdb\ui\ttdb_ui.ttpf), UTF-8 with a closing backslash.
     * Uses settings.ini game_folder= when set, else Kerosene's live discovery across runners and layers.
     * KEROSENE_NOT_FOUND while it isn't known yet: the first call starts looking on another thread, so ask again from your
     * tick, not only once in your init. It's quick to call at any time. KEROSENE_LIMIT if capacity is too small.
     * get_tools_dir: Kerosene's shared optional tools folder, mods\Kerosene\tools\ (made if missing), UTF-8 with a
     * closing backslash. Addons can look here for shared external tools (such as ffmpeg or yt-dlp) installed by a
     * launcher or by the player, without bundling or downloading them. KEROSENE_LIMIT if capacity is too small. */
    int32_t(KEROSENE_CALL* get_game_dir)(void* ctx, char* out, uint32_t capacity);
    int32_t(KEROSENE_CALL* get_tools_dir)(void* ctx, char* out, uint32_t capacity);

    /* ---- Does it work here? (ABI 1.4): check KEROSENE_API_HAS(api, has_feature) first. ----
     * has_feature: ask before you use a newer call, and show the player why not instead of failing. NAME is one from
     * the list in docs/ADDONS.md, exactly ("vehicle_handling", "marker"; not "marker_add").
     * Returns KEROSENE_FEATURE_*. NO is 0, and also the answer for a name this Kerosene doesn't know, NULL, or an addon that
     * isn't running. Anything else means every call of that name is in this table, so you needn't check each with
     * KEROSENE_API_HAS. YES isn't a promise: a call can still fail (no car, a limit), so look at what it returns.
     * WHY gets the reason as one sentence for the player, in their language, NUL-terminated and cut to CAPACITY bytes at a
     * whole character (256 is enough); "" for YES, and when your addon isn't running. It may be NULL (CAPACITY 0).
     * The answer stays the same while your addon runs: ask once in your init, or every frame if you like. Any time on the
     * UI fiber or in a job; it never waits. */
    int32_t(KEROSENE_CALL* has_feature)(void* ctx, const char* name, char* why, uint32_t capacity);

    /* ---- Vehicles (ABI 1.4): check KEROSENE_API_HAS(api, vehicle_siren_traffic), or ask has_feature. ----
     * VEHICLE is the game's 16-byte reference, as spawn_vehicle and the vehicle events give it. KEROSENE_BAD_HANDLE when it's
     * gone or isn't a vehicle, KEROSENE_BAD_ARG for none (NULL or zeros). Any time on the UI fiber or in a job; none of these waits.
     *
     * One car's handling. FIELD is a KEROSENE_HANDLING_*. Kerosene puts back what you set when your addon stops.
     * vehicle_handling_get: NOW gets what the car has now, whoever set it. OWN gets what it had before any addon changed it:
     * set a factor of that one, or it adds up with your own last value and other addons'. One of the two may be NULL. Both are 0
     * unless it returns KEROSENE_OK. KEROSENE_ERROR: this car or this ViceHook hasn't got it.
     * vehicle_handling_set: KEROSENE_BAD_ARG for a number outside the field's range, the gear count, or a gear the car doesn't
     * have. When two addons set the same field of a car, the last one wins; when that one stops, the other's comes back.
     * KEROSENE_LIMIT past your share of changed cars (16; 32 for all addons): each car counts once, whatever you change on it.
     * vehicle_handling_reset: takes back your own value of FIELD, or all of yours with KEROSENE_HANDLING_ALL. Another addon's
     * stay. KEROSENE_OK too when you had set nothing. */
    int32_t(KEROSENE_CALL* vehicle_handling_get)(void* ctx, const uint64_t vehicle[2], int32_t field, float* now, float* own);
    int32_t(KEROSENE_CALL* vehicle_handling_set)(void* ctx, const uint64_t vehicle[2], int32_t field, float value);
    int32_t(KEROSENE_CALL* vehicle_handling_reset)(void* ctx, const uint64_t vehicle[2], int32_t field);
    /* License plates. A PLATE CAN ONLY BE SET IN THE FIRST SECOND AFTER THE CAR IS MADE, and only once: then the game draws
     * it, and nothing can change it any more. So call vehicle_plate_set right after spawn_vehicle returns, in the same job,
     * with no WAIT in between. The plate stays when your addon stops, until the car is gone.
     * vehicle_plate_set: TEXT is 1 to 8 of A-Z, 0-9 and space, not only spaces (a-z becomes A-Z; anything else is
     * KEROSENE_BAD_ARG). The game's logo covers the middle: leave the 4th and 5th blank, as in "ABC  123".
     * KEROSENE_ERROR: too late, or it has a plate already. KEROSENE_OK means the game took the text: to be sure of what's on the
     * car, read it back a second or two later.
     * vehicle_plate_get: the text, without the spaces at its end. 9 bytes are enough; KEROSENE_LIMIT when capacity is less.
     * KEROSENE_NOT_FOUND, and "", while the car has no plate text: it was just made (ask again a second later), or it has no
     * plate. */
    int32_t(KEROSENE_CALL* vehicle_plate_get)(void* ctx, const uint64_t vehicle[2], char* out, uint32_t capacity);
    int32_t(KEROSENE_CALL* vehicle_plate_set)(void* ctx, const uint64_t vehicle[2], const char* text);
    /* vehicle_siren_traffic: ON 1: drivers ahead treat the car as if its siren were on, and stop for it. They aren't known to
     * pull over neatly. It makes no sound or light. ON 0: takes yours back (KEROSENE_OK too when it wasn't on); it stays on
     * while another addon wants it. Kerosene takes it back when your addon stops. KEROSENE_LIMIT as for handling: it's the
     * same share, and a car with both counts once. */
    int32_t(KEROSENE_CALL* vehicle_siren_traffic)(void* ctx, const uint64_t vehicle[2], int32_t on);

    /* ---- Markers on the game's own map and minimap (ABI 1.4): check KEROSENE_API_HAS(api, marker_remove), or ask has_feature. ----
     * Any time on the UI fiber or in a job; none of these waits. Kerosene removes your markers when your addon stops.
     * marker_add: at a place, in game coordinates. KIND is a KEROSENE_MARKER_KIND_*. *out is 0 unless it
     * returns KEROSENE_OK. KEROSENE_LIMIT past your share of markers (32; 128 for all addons), KEROSENE_ERROR when the game
     * made none.
     * marker_add_entity: on a vehicle or a ped (anything else is KEROSENE_BAD_HANDLE), and it moves along. When that
     * one is gone, Kerosene removes the marker within about a second, and its handle is KEROSENE_BAD_HANDLE from then on.
     * marker_move: puts it somewhere else and keeps its look. One that was on a vehicle or ped lets go of it and stays there.
     * marker_look: ICON is a KEROSENE_MARKER_ICON_* or another icon's hash, COLOR a KEROSENE_MARKER_COLOR_*, SIZE above 0 up to
     * 10 (1 is normal). 0 leaves that one as it is. An icon can be changed for another, but the first one doesn't come back:
     * make a new marker for that. The map names the marker after its icon. The size isn't known to change what you see.
     * After KEROSENE_ERROR a part of it can have changed.
     * marker_remove: takes it off the map. */
    int32_t(KEROSENE_CALL* marker_add)(void* ctx, float x, float y, float z, uint32_t kind, KeroMarker* out);
    int32_t(KEROSENE_CALL* marker_add_entity)(void* ctx, const uint64_t entity[2], uint32_t kind, KeroMarker* out);
    int32_t(KEROSENE_CALL* marker_move)(void* ctx, KeroMarker marker, float x, float y, float z);
    int32_t(KEROSENE_CALL* marker_look)(void* ctx, KeroMarker marker, uint32_t icon, uint32_t color, float size);
    int32_t(KEROSENE_CALL* marker_remove)(void* ctx, KeroMarker marker);

    /* ---- The game's own messages (ABI 1.4): check KEROSENE_API_HAS(api, game_info), or ask has_feature for each kind. ----
     * api->game_show(ctx, KEROSENE_GAME_HINT, "Press H for help.", NULL) is all it takes. KIND is a KEROSENE_GAME_* and works the
     * same way for each. Any time on the UI fiber or in a job; none of these waits. Kerosene takes yours down when your
     * addon stops.
     * game_show: TEXT is UTF-8, not empty, without control characters ("\n" starts a new line in a pop-up's text), at most
     * KEROSENE_GAME_*_MAX bytes. OPTIONS may be NULL. The same again while it's up does nothing and doesn't start its time
     * again, so you may call it in every frame. Do that for an objective or a prompt; call it once for the others, which come back
     * when their time is over or the player answered. Other words, or other options, take the place of yours; only a notice without a
     * place goes beside yours, as long as you have a place free.
     * You have one of each kind, but up to 4 prompts (one for each button) and 3 notices. Everyone shares one objective line and
     * the four buttons: the last one shown is the one you see, and the one before is back when it goes.
     *   KEROSENE_BAD_ARG: a text or an option that can't be used. Nothing is cut.
     *   KEROSENE_LIMIT: too many new messages of that kind (8 at once, then 4 a second), or 4 pop-ups of all addons are up. Try again later.
     *   KEROSENE_ERROR: this ViceHook or the game refused it, and nothing changed. A first objective is refused while the game
     * shows one of its own, which is never replaced; new words for one you have wait until the game's goes. Try again a few seconds later: until then (1 second, longer each time, up to 10)
     * you get the same answer and the game isn't asked. That goes for this kind, look and button only: a refused toast can be shown
     * as a tip at once.
     * KEROSENE_OK means the game took it. You may still not see it in the pause menu, in a cutscene or with the HUD off. When the
     * game puts its own objective over yours later, yours is back a few seconds after that one goes.
     * A pop-up opened by a row of your page closes Kerosene's menu, so the player can answer it. Don't put anything on its first
     * button that can't be undone: the game was seen to press it by itself.
     * game_hide: takes yours down early. PLACE 0 is all of that kind, else that button or notice. KEROSENE_OK also when there
     * was none. Never refused for a limit.
     * game_poll: what became of it: -1 you have none there (it's over), 0 it's up, and for a prompt or a
     * pop-up 1 to 4, the button the player pressed: a pop-up's in your order, a prompt's place. PLACE 0 is any of yours, so
     * prompts on two buttons are a choice. A pop-up is gone once you got its answer, which waits for
     * you for about 10 seconds. If the game itself drops a pop-up, a loading screen may do that, it can stay 0: give it seconds, or
     * hide it. A prompt stays up, and a press is
     * only seen in its own frame: ask in your tick (register_tick), not in a job. It's 0 while Kerosene's menu is open and
     * just after it closes. The button can do its usual thing in the game as well.
     * game_info: more about it, in OUT. PLACE 0 is the first you have. KEROSENE_OK also when you have none. */
    int32_t(KEROSENE_CALL* game_show)(void* ctx, int32_t kind, const char* text, const KeroGameOptionsV1* options);
    int32_t(KEROSENE_CALL* game_hide)(void* ctx, int32_t kind, int32_t place);
    int32_t(KEROSENE_CALL* game_poll)(void* ctx, int32_t kind, int32_t place);
    int32_t(KEROSENE_CALL* game_info)(void* ctx, int32_t kind, int32_t place, KeroGameInfoV1* out);

    /* ---- Sounds in the world (ABI 1.4): check KEROSENE_API_HAS(api, sound_is_playing), or ask has_feature. ----
     * api->sound_play_at(ctx, "horn.wav", x, y, z, NULL, &sound) is all it takes. Any time on the UI fiber or in a job; none of
     * these waits. Kerosene stops yours when your addon stops.
     * sound_play_at: FILE is in your own folder (get_data_dir), or in a folder in it: "sounds/horn.wav". Anywhere else is
     * KEROSENE_BAD_ARG, and no such file is KEROSENE_NOT_FOUND. WAV, MP3, FLAC, WMA, M4A and AAC, up to about 12 minutes. OPTIONS may be
     * NULL: once, at full volume, heard up to 40 m away. OUT gets the sound, and may be NULL for one you never touch again.
     * It starts once the file is read, a moment for a long one. It takes about 10 MB of memory for each minute, while it plays.
     * The first one after the game starts holds the game up for a moment (Windows' sound starts). It only gets louder and softer with the
     * distance: it has no left or right.
     *   KEROSENE_LIMIT: your share of sounds is playing (16; 64 for all addons), or too many new ones (16 at once, then 8 a second).
     *   KEROSENE_BAD_HANDLE: OPTIONS' entity is gone. KEROSENE_ERROR: this PC can't play sounds.
     * The game's volume settings don't change it: the player has Addon Sound Volume, in Addon Settings. It plays on in the pause menu, as
     * loud as it was when that opened.
     * sound_move: from now on it comes from there. One that was on an entity lets go of it. KEROSENE_ERROR for one that's
     * everywhere.
     * sound_volume: 0 (silent) to 1.
     * sound_stop: KEROSENE_BAD_HANDLE when it's over already: nothing to worry about.
     * sound_is_playing: 1 while it plays or is still being read, else 0. A file that isn't a sound turns 0 soon, and ViceHook.log
     * says why (its line is empty when the file's name has letters outside English). About a second after a sound is over, its handle is KEROSENE_BAD_HANDLE for the others. */
    int32_t(KEROSENE_CALL* sound_play_at)(void* ctx, const char* file, float x, float y, float z, const KeroSoundOptionsV1* options, KeroSound* out);
    int32_t(KEROSENE_CALL* sound_move)(void* ctx, KeroSound sound, float x, float y, float z);
    int32_t(KEROSENE_CALL* sound_volume)(void* ctx, KeroSound sound, float volume);
    int32_t(KEROSENE_CALL* sound_stop)(void* ctx, KeroSound sound);
    int32_t(KEROSENE_CALL* sound_is_playing)(void* ctx, KeroSound sound);

    /* ---- Radio stations (ABI 1.4): check KEROSENE_API_HAS(api, radio_station_remove), or ask has_feature. ----
     * A folder of songs as a station of the car's radio, next to the game's own. Any time on the UI fiber or in a job; none of these
     * waits. Kerosene removes yours when your addon stops, and the car gets its own station back.
     * radio_station_add: ID is a short name of your own (1 to 32 of a-z, 0-9, _ and -). It can be the same as another addon's.
     * NAME is what the radio shows, UTF-8, up to 63 bytes. FOLDER is in your own folder: "radio". Its songs (WAV, MP3, FLAC, WMA,
     * M4A, AAC; up to about 12 minutes each) play by file name, one after the other, and start with the first each time the player picks the station; folders in
     * it aren't looked in. ICON is a UI picture's name64, or 0 for the game's Symphony FM's. OUT gets the station, and may be NULL.
     * The same again does nothing. Another name, folder or icon for the same ID makes the station anew. After you've put
     * songs in the folder, remove the station and add it again. Call it once, not in every frame: it looks for the folder each time.
     * Only the song that plays is in memory, about 10 MB for each minute of it. A file that can't be played is left out.
     *   KEROSENE_NOT_FOUND: no such folder, or no songs in it. KEROSENE_LIMIT: your share of stations (4; 16 for all addons), or too
     * many new ones (4 at once, then one every 10 seconds). KEROSENE_ERROR: the game's radio isn't there yet, try again later.
     * radio_station_tune: puts the radio of the player's car on STATION, yours or the game's. Call it once, not in every frame: the
     * player may pick another one. 0 gives the car its own choice back. KEROSENE_ERROR: the player isn't in a car with a radio, or there's
     * no such station. It doesn't switch the radio on.
     * radio_station_now: the station that the radio of the player's car is on, also while it's switched off. 0: there's none.
     * radio_station_remove: KEROSENE_BAD_HANDLE when it isn't yours, or is gone. */
    int32_t(KEROSENE_CALL* radio_station_add)(void* ctx, const char* id, const char* name, const char* folder, uint64_t icon, KeroStation* out);
    int32_t(KEROSENE_CALL* radio_station_tune)(void* ctx, KeroStation station);
    KeroStation(KEROSENE_CALL* radio_station_now)(void* ctx);
    int32_t(KEROSENE_CALL* radio_station_remove)(void* ctx, KeroStation station);

    /* ---- The whole world (ABI 1.4): check KEROSENE_API_HAS(api, spawn_budget), or ask has_feature. ----
     * Any time on the UI fiber or in a job; none of these waits.
     * world_list: the peds, vehicles, objects or pickups that are loaded, whoever made them. It has what the game gave a script
     * handle: what mods made always, some traffic and most of the world's own objects not. KIND is a KEROSENE_ENTITY_*. OUT gets up to
     * CAPACITY of them, the nearest first, and *COUNT how many there are, which can be more; both may be NULL (0) if you only want
     * the other. The player's own ped and vehicle are among them. OPTIONS may be NULL.
     *     uint64_t cars[64][2]; uint32_t n;
     *     if (api->world_list(ctx, KEROSENE_ENTITY_VEHICLE, NULL, cars, 64, &n) == KEROSENE_OK) ...
     * All addons and Kerosene share one look at the world, done again every quarter of a second (seldomer on a slow PC). So you may
     * call it in every frame (objects and pickups are looked at every few seconds only: there are many), one that was just made can be missing that long, and each of them was there a moment ago: they're all
     * checked again before you get them. Some can't be seen: the game has peds ready for a mission. Pickups only work with the
     * game's pickup calls (DOES_PICKUP_EXIST), have no owner, and one whose place isn't known isn't found with a radius.
     * KEROSENE_ERROR: it can't be read now.
     * entity_owner_get: which mod a vehicle, ped or object belongs to. What your addon spawned has its id, what Kerosene's menu made has
     * "kerosene", and other mods can write their own name there. OUT gets it, 65 bytes are enough; KEROSENE_LIMIT when CAPACITY is
     * less. KEROSENE_NOT_FOUND, and "": nobody's, as the game's own are. KEROSENE_BAD_HANDLE: it's gone.
     * entity_owner_set: ON 1 writes your addon's id on it, so other mods can see that you need it; they can still change or
     * delete it. ON 0 takes it off. KEROSENE_ERROR: it's another mod's. KEROSENE_LIMIT past your share (128; 512 for all addons).
     * What you spawned is yours already and stays it: KEROSENE_OK, and nothing changes. Kerosene takes the others off when your
     * addon stops.
     * spawn_budget: how many more vehicles, peds or objects (KIND) you can spawn, in OUT. Ask before you spawn a crowd. */
    int32_t(KEROSENE_CALL* world_list)(void* ctx, int32_t kind, const KeroWorldOptionsV1* options, uint64_t (*out)[2], uint32_t capacity, uint32_t* count);
    int32_t(KEROSENE_CALL* entity_owner_set)(void* ctx, const uint64_t entity[2], int32_t on);
    int32_t(KEROSENE_CALL* entity_owner_get)(void* ctx, const uint64_t entity[2], char* out, uint32_t capacity);
    int32_t(KEROSENE_CALL* spawn_budget)(void* ctx, int32_t kind, KeroSpawnBudgetV1* out);

    /* ---- The picture (ABI 1.4): check KEROSENE_API_HAS(api, picture_value_clear), or ask has_feature. ----
     * Over the weather and the time of day. Any time on the UI fiber or in a job; none of these waits. Kerosene takes yours back when
     * your addon stops.
     * picture_preset_set: one of the game's own looks, by its name ("EquipmentNightVision"; capitals don't matter). STRENGTH is
     * 0 to 1 (full), SECONDS the time it fades in over, 0 to 60. There's one for everyone: the last one set is on, and the one before
     * is back when it goes. Kerosene's own rain and snow use it too, so they can't be seen under yours. The same again does nothing, so
     * you may call it in every frame. KEROSENE_OK means the game was asked: picture_preset_state tells what came of it a few frames later.
     * KEROSENE_ERROR: a mission has its own on (yours isn't kept), or this game can't.
     * picture_preset_clear: takes yours off. KEROSENE_OK too when you had none.
     * KEROSENE_NOT_FOUND: the game hasn't got it, as it turned out in the last 10 seconds.
     * picture_preset_state: a KEROSENE_PRESET_*.
     *
     * One number of the picture. NAME is a KEROSENE_PICTURE_* or another time-cycle name; capitals don't matter.
     * picture_value_get: what it is in this frame, whoever set it, in *out. Add to it or multiply it, then set that: the usual one changes
     * with the weather and the time of day. Read it before you set it: afterwards it's yours.
     * picture_value_set: holds it at VALUE (-1000000 to 1000000), whatever the weather does, until you clear it. A number that's
     * far off can turn the screen black or white. For a slow change set it in every frame. The last addon that sets one wins, and the
     * one before is back when that goes; the same number again does nothing. KEROSENE_LIMIT past your share of names (32; 192 for all addons).
     * picture_value_clear: gives it back. NULL gives back all of yours. KEROSENE_OK too when you had none.
     * KEROSENE_NOT_FOUND: this game has no such name. */
    int32_t(KEROSENE_CALL* picture_preset_set)(void* ctx, const char* name, float strength, float seconds);
    int32_t(KEROSENE_CALL* picture_preset_clear)(void* ctx);
    int32_t(KEROSENE_CALL* picture_preset_state)(void* ctx);
    int32_t(KEROSENE_CALL* picture_value_get)(void* ctx, const char* name, float* out);
    int32_t(KEROSENE_CALL* picture_value_set)(void* ctx, const char* name, float value);
    int32_t(KEROSENE_CALL* picture_value_clear)(void* ctx, const char* name);

    /* ---- Bodies and looks (ABI 1.4): check KEROSENE_API_HAS(api, ped_worn_clear), or ask has_feature. ----
     * Any ped, the player's own too. Any time on the UI fiber or in a job; none of these waits. Kerosene takes yours back when your addon
     * stops, and forgets it when the ped is gone. When two addons change the same thing the last one wins, and the one before is back when
     * that goes. The same again does nothing, so you may call the _set, _turn, _move and _scale ones in every frame.
     *   KEROSENE_BAD_HANDLE: no such ped (any more). KEROSENE_NOT_FOUND: this ped hasn't got that part or bone. Always when
     * you change a child: a child's body can only be read. And ped_body_set for a ped whose body Kerosene doesn't know, such as an animal.
     * KEROSENE_BUSY: the player uses just this in Kerosene's Body Shape, which wins; nothing
     * of yours was changed. If the player does that later, yours waits, and is back when they stop. KEROSENE_LIMIT: past your share.
     *
     * The shape of a body. PART is one of Kerosene's names, the same as the sliders in Body Shape: "belly_fat", "biceps", "butt_size" (all
     * of them: ped_body_info, and the list in docs/ADDONS.md). Capitals don't matter. The value is how much of it there is: 0 is an average
     * body, 1 is a lot, and the game's own people are mostly between 0 and 0.6. Below 0 is less than average. The range is -1 to 1.5, or
     * -0.5 to 1.5 for a part that the game can only make bigger; ped_body_info says which. Outside it: KEROSENE_BAD_ARG.
     * For experts: any other text is tried as the game's own name for a body control, or its number ("0x1234ABCD"), from -10 to 10.
     * The number of a part that has a name here is that part, with its range.
     * ped_body_get: NOW is what the ped has now, OWN what it has without any addon's change, the same when nobody changed it.
     * Either may be NULL, but not both.
     * ped_body_set: for a slow change set it in every frame. A part that the game's animation keeps setting back is left to the game after
     * a few seconds, with a line in ViceHook.log. KEROSENE_LIMIT: you may change 32 peds' bodies at once (128 for all addons).
     * KEROSENE_ERROR: the game didn't take it.
     * ped_body_clear: gives it back. PART NULL: all of yours on that ped. KEROSENE_OK too when you had none.
     * ped_body_info: the part at INDEX, from 0. KEROSENE_NOT_FOUND past the last. Keep the name, not the index. A ped may not have all of
     * them: ask ped_body_get. */
    int32_t(KEROSENE_CALL* ped_body_get)(void* ctx, const uint64_t ped[2], const char* part, float* now, float* own);
    int32_t(KEROSENE_CALL* ped_body_set)(void* ctx, const uint64_t ped[2], const char* part, float value);
    int32_t(KEROSENE_CALL* ped_body_clear)(void* ctx, const uint64_t ped[2], const char* part);
    int32_t(KEROSENE_CALL* ped_body_info)(void* ctx, uint32_t index, KeroBodyPartV1* out);
    /* One bone, on top of the ped's animation, until you clear it. What hangs on it goes along: a turned upper arm takes the hand with it.
     * BONE is "head", "neck", "chest", "belly", "hips", "jaw", or "left_" or "right_" with "shoulder", "upper_arm", "forearm", "hand",
     * "thigh", "calf", "foot", "toes" or "eye". Or the game's own name for it ("SKEL_HEAD"), or its number ("0x5226"). Capitals don't matter.
     * The directions are the bone's own, and not the same for each bone: try them out.
     * ped_bone_turn: X, then Y, then Z, in degrees. An elbow bends with Z.
     * ped_bone_move: in meters, -1 to 1 each.
     * ped_bone_scale: 0.1 to 4 each, 1 is as it is.
     * These three are separate: a new move keeps your turn and your scale of that bone.
     * ped_bone_clear: gives a bone back, all three. BONE NULL: all of yours on that ped. KEROSENE_OK too when you had none.
     * KEROSENE_LIMIT: you may change 32 bones at once, and all mods together 64. KEROSENE_ERROR: another mod has taken them, or the
     * game's animation code is busy just now; try again a moment later. */
    int32_t(KEROSENE_CALL* ped_bone_turn)(void* ctx, const uint64_t ped[2], const char* bone, float x, float y, float z);
    int32_t(KEROSENE_CALL* ped_bone_move)(void* ctx, const uint64_t ped[2], const char* bone, float x, float y, float z);
    int32_t(KEROSENE_CALL* ped_bone_scale)(void* ctx, const uint64_t ped[2], const char* bone, float x, float y, float z);
    int32_t(KEROSENE_CALL* ped_bone_clear)(void* ctx, const uint64_t ped[2], const char* bone);
    /* What a ped wears, Jason and Lucia too. Any time on the UI fiber or in a job; none of these waits.
     * ped_worn_list: OUT gets up to CAPACITY pieces, *COUNT how many there are. NULL and 0 only count. 64 is enough for anyone.
     *
     * ped_worn_equip: puts a piece on: api->ped_worn_equip(ctx, ped, hat.item). Items come from ped_worn_list on somebody who wears it.
     * It takes the place of what's in the same slot; the other slots stay, so take a hoodie off yourself before you put a jacket on.
     * ped_worn_remove: takes that ITEM off, with SLOT NULL; or ITEM 0 and all that's in a SLOT: api->ped_worn_remove(ctx, ped, 0, "hats").
     * Exactly one of the two, else KEROSENE_BAD_ARG.
     * KEROSENE_OK means it was asked for: the game loads a piece first, and it shows within a few seconds. Look with ped_worn_list. One
     * that doesn't load is dropped, with a line in ViceHook.log. The same call again does nothing, so you may call it in every frame.
     * ped_worn_clear: undoes your changes on this ped, and NULL on everyone. KEROSENE_OK too when you had none. Kerosene does that itself
     * when your addon stops. If two addons change one slot, the last one wins, and the one before is back when that goes.
     * When the game dresses a ped anew, your change in a slot it touched is over: call again if you still want it.
     *
     * The player's own choice wins. KEROSENE_BUSY: Kerosene is dressing the player, or keeps a look on (Wear Their Look, another model,
     * Stay Undressed), or the game's own wardrobe is open. What you had on them comes off meanwhile, and is back afterwards. When the player changes clothes in the
     * Wardrobe, yours are gone for good. Your changes on Jason and Lucia aren't written into the save by Kerosene.
     * KEROSENE_BAD_ARG: also a part of the body (a head, skin, eyes): those stay. KEROSENE_NOT_FOUND: there's no such piece for this
     * body (a man's shirt on a woman), Kerosene has never seen it (only for the player, Jason and Lucia), or it isn't worn. Always
     * for a child, and for a ped whose body Kerosene doesn't know: what they wear can only be read. KEROSENE_LIMIT: your share of changes (32; 128 for all addons), or too many
     * new ones (32 at once, then 4 a second). KEROSENE_ERROR: it couldn't be put back afterwards, there's no body under it, or the
     * piece didn't load in the last 10 seconds. */
    int32_t(KEROSENE_CALL* ped_worn_list)(void* ctx, const uint64_t ped[2], KeroWornV1* out, uint32_t capacity, uint32_t* count);
    int32_t(KEROSENE_CALL* ped_worn_equip)(void* ctx, const uint64_t ped[2], uint32_t item);
    int32_t(KEROSENE_CALL* ped_worn_remove)(void* ctx, const uint64_t ped[2], uint32_t item, const char* slot);
    int32_t(KEROSENE_CALL* ped_worn_clear)(void* ctx, const uint64_t ped[2]);

    /* ---- Live game values (ABI 1.4): check KEROSENE_API_HAS(api, game_value_info), or ask has_feature. ----
     * Numbers inside the running game, by name: a car's engine revs and gear, how fast a ped walks, snow, the police's heat.
     * docs/ADDONS.md has all the names; capitals don't matter. ENTITY is the car or ped it's of, and NULL (or 0, 0) for a value of the
     * world, whose names start with "weather.", "police.", "relationship." or "carry.". Any time on the UI fiber or in a job; none waits.
     *     double rpm;
     *     if (api->game_value_get(ctx, "vehicle.rpm", car, &rpm, NULL) == KEROSENE_OK) ...
     *     api->game_value_set(ctx, "ped.move_speed", ped, 2);     // this ped is twice as fast
     *     api->game_value_clear(ctx, "ped.move_speed", ped);      // and as it was again
     * game_value_get: *now is what it is now, *own what it would be without any addon's change (the same when nobody changed it). Either may be
     * NULL, not both. You may ask in every frame; for the "police." ones once a second is enough, they take longer to look up.
     * game_value_set: Kerosene holds a value you set until you clear it or your addon stops, also when the game writes its own again (it looks
     * four times a second). Then the game's own is back. It goes with its car or ped too. The last addon that sets one wins, and the one before
     * is back when that goes. The same again does nothing. Only a few can be set: those that are known to go back cleanly. game_value_info says
     * which, and from what to what.
     * game_value_clear: NAME and ENTITY: that one. NAME and NULL: that name, wherever you set it. NULL and ENTITY: all of yours on that car or
     * ped. NULL and NULL: all of yours. KEROSENE_OK too when you had none.
     * game_value_info: INDEX from 0 up, until it's KEROSENE_NOT_FOUND. It says what there is, not if this game has it: get tells that. The order
     * can change between versions: keep the name, not the index.
     * KEROSENE_NOT_FOUND: there's no such name (a typing mistake?), or no such index.
     * KEROSENE_ERROR: the name is right, but there's nothing to read now: this game or this ViceHook can't, the vehicle has no gears or no
     * engine, or the story isn't loaded.
     * KEROSENE_BAD_ARG: a number that's too low or too high, 2.5 for a whole one, a ped for a car's value or the other way round, no car or ped where one is
     * needed, one where none is, or one that can only be read (ViceHook.log says why).
     * KEROSENE_BAD_HANDLE: that car or ped is gone.
     * KEROSENE_BUSY: a setting of the player's in Kerosene has it now (Top Speed Boost, Run Speed...), and that wins: nothing was kept. When
     * the player turns one on later, yours waits, and is back when it's off.
     * KEROSENE_LIMIT: past your share, 32 at once (128 for all addons). Each car or ped counts, and each name. */
    int32_t(KEROSENE_CALL* game_value_get)(void* ctx, const char* name, const uint64_t entity[2], double* now, double* own);
    int32_t(KEROSENE_CALL* game_value_set)(void* ctx, const char* name, const uint64_t entity[2], double value);
    int32_t(KEROSENE_CALL* game_value_clear)(void* ctx, const char* name, const uint64_t entity[2]);
    int32_t(KEROSENE_CALL* game_value_info)(void* ctx, uint32_t index, KeroGameValueV1* out);

    /* ---- Apps on the in-game phone (ABI 1.4): check KEROSENE_API_HAS(api, phone_is_open), or ask has_feature. ----
     * Any time on the UI fiber or in a job; none of these waits. Your app is a tile on the phone's home screen. When the player
     * opens it, your draw function draws the phone's screen and your event function gets the buttons, which the game doesn't get then.
     * One app is on the screen at a time, of all addons. Kerosene takes yours away when your addon stops; then nothing is called.
     * phone_app_add: puts the tile there. Do it when your addon starts: a new tile shows the next time the phone is opened. OUT gets
     * the app, and may be NULL. The same ID again changes its name, icon and functions, and gives the same app.
     *   KEROSENE_LIMIT: your share of apps (4; 14 for all addons). KEROSENE_ERROR: it can't work here (has_feature says why).
     * has_feature's yes can turn into a no while the game runs, if the phone's screen stops taking pictures.
     * phone_app_remove: takes the app away, also while it's open. None of its functions is called any more, not for CLOSED either.
     * On a phone that's open its tile can stay until the phone is closed; choosing it does nothing.
     * phone_app_open: opens the app without the player choosing its tile. OPENED comes with the next frame, and CLOSED for another app
     * of yours that was open. KEROSENE_ERROR: the phone is closed, or another addon's app is on its screen.
     * phone_app_close: back to the home screen; the phone stays open. CLOSED comes with the next frame. Not open: KEROSENE_OK.
     * phone_app_redraw: draw again in the next frame, whatever redraw_hz is. Kerosene does that by itself after each event.
     * phone_is_open: a KEROSENE_PHONE_IS_*. It can stay open for a second after the player has put the phone away.
     * After the player's Turn Everything Off an app is gone (KEROSENE_BAD_HANDLE): add it again when you want it back.
     * On the phone world_to_screen answers KEROSENE_ERROR. */
    int32_t(KEROSENE_CALL* phone_app_add)(void* ctx, const KeroPhoneAppDescV1* desc, KeroPhoneApp* out);
    int32_t(KEROSENE_CALL* phone_app_remove)(void* ctx, KeroPhoneApp app);
    int32_t(KEROSENE_CALL* phone_app_open)(void* ctx, KeroPhoneApp app);
    int32_t(KEROSENE_CALL* phone_app_close)(void* ctx, KeroPhoneApp app);
    int32_t(KEROSENE_CALL* phone_app_redraw)(void* ctx, KeroPhoneApp app);
    int32_t(KEROSENE_CALL* phone_is_open)(void* ctx);

    /* ---- Weapons (ABI 1.4): check KEROSENE_API_HAS(api, wheel_item_remove), or ask has_feature. ----
     * WEAPON is a number: weapon_find gives it. PED is a ped, or NULL for the player. Any time on the UI fiber or in a job, but weapon_give
     * and wheel_item_add wait some frames: only in a job of yours (post_job), else KEROSENE_NOT_IN_JOB.
     *     uint32_t gun = api->weapon_find(ctx, "Duke 1922");
     *     api->weapon_give(ctx, NULL, gun, KEROSENE_WEAPON_IN_HAND);                 // in a job
     *     api->weapon_ammo_set(ctx, NULL, gun, 9999, 9999);                          // all the ammo it can have
     *     api->weapon_stat_set(ctx, gun, KEROSENE_WEAPON_SPREAD, 0);                 // it shoots straight, for everyone who has one
     * weapon_find: a weapon by the name Kerosene's Give Weapon page shows (English or the player's language), or the game's own
     * ("WEAPONSPEC_PISTOL_SERVICE_DEFAULT"). Capitals don't matter. Part of a name is enough when only one weapon has it. 0: none.
     * weapon_give: gives it with full ammo, and it stays: Kerosene doesn't take it back when your addon stops, and it's saved with the
     * game. (For one that goes when your addon stops: wheel_item_add.) A ped carries 2 long guns, 2 handguns, 1 melee weapon and a throwable.
     * KEROSENE_LIMIT: no room for one more of its kind, and FLAGS has no KEROSENE_WEAPON_REPLACE. KEROSENE_OK too when the ped had
     * it on its body. KEROSENE_BUSY: they own it, but it's in
     * their weapon locker, and the game doesn't give a second one. One that wheel_item_add lent the player becomes theirs, and stays.
     * weapon_list: the weapons on a ped's body with their ammo. OUT, CAPACITY and COUNT work as world_list's.
     * weapon_ammo_get, weapon_ammo_set: one of them. WEAPON 0: the one in the ped's hands. ROUNDS is what's in the magazine (more than it
     * holds: it's full), TOTAL is those and the spare ones together; KEROSENE_AMMO_KEEP leaves one as it is (TOTAL is never less than ROUNDS). Each up to 100000, but the game
     * has a most for each gun (100 for a pistol): past it you get that most. Nothing is put back when your addon stops. A throwable with 0 left is gone. The player's own Infinite Ammo fills it up again.
     * KEROSENE_NOT_FOUND: the ped has no such weapon on its body, or empty hands.
     * weapon_stat_set: changes how a weapon shoots, from the next shot. It's for that sort of weapon: EVERYONE who holds one, not only the
     * player. STAT is a KEROSENE_WEAPON_* (SPREAD to RECOVERY). It goes back when you clear it or your addon stops. The last addon that sets one
     * wins, and the one before is back when that goes. weapon_stat_get: *now is what it is now, *own what it is without any addon's change;
     * either may be NULL, not both. KEROSENE_BUSY: the player's own No Spread or a Gunplay slider is on. While it is, SPREAD, BLOOM and
     * RECOVERY are theirs, for all weapons; what you had set comes back after it. BLOOM_TIME stays yours.
     * weapon_stat_clear: WEAPON 0: every weapon you changed. STAT 0: every stat. KEROSENE_OK too when you had none.
     * wheel_item_add: puts a weapon in the player's weapon wheel for as long as your addon runs; it's in their hands at first. Kerosene
     * takes it out when your addon stops, and gives it again when the game takes it away (after a death, a load). One the player
     * has already stays theirs: KEROSENE_OK, and it isn't taken out later. KEROSENE_BUSY: they own it, but it's in
     * their weapon locker. The game doesn't give a second one, so nothing was done. Try another weapon. It needs a free place of its
     * kind: with two other handguns on them a pistol is KEROSENE_ERROR. A lent one is saved with the game like any other; Kerosene
     * remembers it and takes it back the next time, if no addon asks for it again. Jason and Lucia each keep what's their own. KEROSENE_EVENT_WHEEL_ITEM_CHOSEN says when the player takes it in hand.
     * wheel_item_remove: takes it out again, a moment later. WEAPON 0: all of yours. KEROSENE_BAD_HANDLE: that isn't one of yours.
     * KEROSENE_NOT_FOUND: the game has no such weapon, or no numbers for how it shoots. KEROSENE_BAD_HANDLE: that ped is gone.
     * KEROSENE_LIMIT: past your share, 32 stats (128 for all addons) and 4 wheel items (16).
     * KEROSENE_ERROR: the game refused it (ViceHook.log says why), or the ammo changed in the same moment: try again. */
    uint32_t(KEROSENE_CALL* weapon_find)(void* ctx, const char* name);
    int32_t(KEROSENE_CALL* weapon_give)(void* ctx, const uint64_t ped[2], uint32_t weapon, uint32_t flags);
    int32_t(KEROSENE_CALL* weapon_list)(void* ctx, const uint64_t ped[2], KeroWeaponV1* out, uint32_t capacity, uint32_t* count);
    int32_t(KEROSENE_CALL* weapon_ammo_get)(void* ctx, const uint64_t ped[2], uint32_t weapon, KeroWeaponV1* out);
    int32_t(KEROSENE_CALL* weapon_ammo_set)(void* ctx, const uint64_t ped[2], uint32_t weapon, int32_t rounds, int32_t total);
    int32_t(KEROSENE_CALL* weapon_stat_get)(void* ctx, uint32_t weapon, int32_t stat, float* now, float* own);
    int32_t(KEROSENE_CALL* weapon_stat_set)(void* ctx, uint32_t weapon, int32_t stat, float value);
    int32_t(KEROSENE_CALL* weapon_stat_clear)(void* ctx, uint32_t weapon, int32_t stat);
    int32_t(KEROSENE_CALL* wheel_item_add)(void* ctx, uint32_t weapon);
    int32_t(KEROSENE_CALL* wheel_item_remove)(void* ctx, uint32_t weapon);

    /* ---- Screenshots (ABI 1.4): check KEROSENE_API_HAS(api, screenshot_state), or ask has_feature. ----
     * Any time on the UI fiber or in a job; neither waits.
     *     int32_t shot;
     *     api->screenshot(ctx, NULL, 0, &shot);                                      // the next frame, without Kerosene's menu
     *     if (api->screenshot_state(ctx, shot, path, sizeof path) == KEROSENE_SHOT_SAVED) ...   // later, once a tick
     * screenshot: saves the next frame as a PNG. PATH is a file in your data folder ("shots/one.png"), or a whole path to a folder that's there; it ends in ".png", and a file of
     * that name is replaced. A folder in your data folder is made for you. NULL: "screenshots/" and the date and time. OVERLAY 1: with
     * Kerosene's menu, the addons' widgets and other mods' drawing, but only on a PC whose ViceHook.ini has in_frame=1 under [overlay] (it's
     * off at first): else they're in a window over the game, and aren't in the file. 0: only the game. OUT gets its number, above 0.
     *   KEROSENE_LIMIT: 2 of yours, or 6 of all addons, are still being saved: wait for one. KEROSENE_BAD_ARG: a path that can't be, or
     *   no OUT. KEROSENE_ERROR: the folder can't be made, or ViceHook refused (ViceHook.log says why).
     * screenshot_state: a KEROSENE_SHOT_*. PATH gets where the file goes, UTF-8, and may be NULL. Kerosene remembers your last 16. */
    int32_t(KEROSENE_CALL* screenshot)(void* ctx, const char* path, int32_t overlay, int32_t* out);
    int32_t(KEROSENE_CALL* screenshot_state)(void* ctx, int32_t shot, char* path, uint32_t capacity);

    /* ---- Better drawing (ABI 1.4): check KEROSENE_API_HAS(api, draw_image_part). Only in a draw function, like the other draw_* calls. ----
     * draw_gradient: a rectangle that fades from FROM to TO, top to bottom, or left to right with ACROSS 1. radius: rounded corners, in units. line: above 0
     * draws only its outline, that wide. For a panel with a border and a shadow use draw_box.
     * draw_image_part: the rectangle SX, SY, SW, SH of an image, in the image's own pixels from its top left, drawn into x, y, w, h: one
     * picture can hold all your icons. h 0 keeps the part's shape, and w 0 too. What lies outside the image isn't drawn: a part that's
     * only half in it draws that half, in its place. */
    void(KEROSENE_CALL* draw_gradient)(void* ctx, float x, float y, float w, float h, uint32_t from, uint32_t to, int32_t across, float radius, float line);
    void(KEROSENE_CALL* draw_image_part)(void* ctx, KeroTexture texture, float sx, float sy, float sw, float sh, float x, float y, float w, float h, float opacity);
    /* ---- World API (ABI 1.6 in this fork): follows the official 1.2 and 1.3 fields above; all take api->context first. Feature-detect each one with KEROSENE_API_HAS. ---- */
    /* World API spawn_ped (KeroVec3 form) is NOT here: upstream 1.2's spawn_ped (same name, different
     * signature) sits above; this fork's placement spawn is spawn_ped_placed below (null query = at the
     * query centre / player). Dropped in the 0.13.1 rebase; existing callers use spawn_ped_placed. */
    /* Reads (UI fiber). Return values are counts / levels, or a KEROSENE_* code. */
    int32_t(KEROSENE_CALL* player_pos)(void* ctx, KeroVec3* out);
    int32_t(KEROSENE_CALL* wanted_get)(void* ctx);
    int32_t(KEROSENE_CALL* wanted_clear)(void* ctx);
    /* Peds within radius of pos (all-zero pos: the player), nearest first; the count written, at most cap. */
    uint32_t(KEROSENE_CALL* peds_near)(void* ctx, KeroVec3 pos, float radius, KeroHandle* out, uint32_t cap);
    int32_t(KEROSENE_CALL* ped_info)(void* ctx, KeroHandle ped, KeroPedInfoV1* out);

    /* Relationship groups / sides (UI fiber). side_create gives a hash you own; it is removed when your addon stops.
     * Only addon-owned sides may be changed: relations on a game-owned group are refused (KEROSENE_BAD_ARG). */
    uint32_t(KEROSENE_CALL* side_create)(void* ctx, const char* name);
    int32_t(KEROSENE_CALL* side_relation)(void* ctx, uint32_t a, uint32_t b, int32_t level);
    int32_t(KEROSENE_CALL* ped_set_side)(void* ctx, KeroHandle ped, uint32_t side);
    uint32_t(KEROSENE_CALL* ped_get_side)(void* ctx, KeroHandle ped);

    /* Tasks and combat (UI fiber). */
    int32_t(KEROSENE_CALL* ped_fight)(void* ctx, KeroHandle ped, KeroHandle target);
    int32_t(KEROSENE_CALL* ped_go_to)(void* ctx, KeroHandle ped, KeroVec3 at, float speed);
    int32_t(KEROSENE_CALL* ped_combat_style)(void* ctx, KeroHandle ped, int32_t preset);
    int32_t(KEROSENE_CALL* ped_arm_set)(void* ctx, KeroHandle ped, int32_t set);   /* giveWeaponSet index */

    /* Spawning: worker fiber only (call from post_job), else KEROSENE_WRONG_FIBER. A model of 0 is KEROSENE_BAD_ARG;
     * 1..KEROSENE_CATEGORY_ANIMAL picks a default model for that category. Spawned entities are owned by the calling
     * addon and cleaned up for it. */
    /* Spawns a vehicle with up to crew peds in its seats (category picks their model). Fills out_vehicle and up to
     * peds_cap handles in out_peds; returns the number of crew made, or a KEROSENE_* code. */
    int32_t(KEROSENE_CALL* spawn_vehicle_crew)(void* ctx, uint64_t model, KeroVec3 at, float heading, int32_t crew,
                                               uint32_t category, KeroHandle* out_vehicle, KeroHandle* out_peds,
                                               uint32_t peds_cap);
    int32_t(KEROSENE_CALL* despawn)(void* ctx, KeroHandle entity);  /* your own entities only */
    int32_t(KEROSENE_CALL* vehicle_drive_to)(void* ctx, KeroHandle vehicle, KeroVec3 at, float speed, int32_t style);

    /* Blips (UI fiber). sprite and colour are the game's hashes; blip_attach leaves the style's own colour, and
     * blip_colour (appended below) overrides it. */
    int32_t(KEROSENE_CALL* blip_attach)(void* ctx, KeroHandle entity, uint32_t sprite, uint32_t colour);
    int32_t(KEROSENE_CALL* blip_remove)(void* ctx, int32_t blip);

    int32_t(KEROSENE_CALL* ped_leave_vehicle)(void* ctx, KeroHandle ped);

    /* Placement (worker fiber). find_spawn_point samples rings around query->centre, asking the game for collision,
     * pavement/road nodes, roofs, line of sight and cover; it falls back to a ground snap. Returns KEROSENE_OK and
     * fills out, KEROSENE_NOT_FOUND when AVOID_ROOF is set and the player is known but no ring fallback within 60 m
     * of the player passed the roof/interior check (nothing placed, remembered or logged beyond a rate-limited
     * "no safe spawn point" line), or KEROSENE_ERROR for other failures. spawn_ped_placed finds a point first when
     * KEROSENE_SPAWN_USE_PLACEMENT is set, otherwise it spawns at query->centre (a null query means the player);
     * it is spawn_ped with placement, returns KEROSENE_NOT_FOUND the same way without spawning anything, and
     * checks its fallback nudge with the same rule.
     * Fork minor 20: with AVOID_ROOF and the player under a roof, a foot query looks for the player's own floor
     * inside the building: the requested ring, then near-player steps with falling clearance, then for a war
     * (KEROSENE_SPAWN_NO_STREET_FALLBACK clear) confirmed street-level points outside within 60 m of the player;
     * with the flag set (ally calls) the street fallback is skipped. Methods: "indoor floor", "indoor floor+cover",
     * "indoor floor (open)", "indoor floor (near player, N m clear)", "level floor in view" (a confirmed floor at
     * the player's level with a clear line from him; KEROSENE_SPAWN_NO_STREET_FALLBACK only), "street fallback",
     * "street fallback (open)". KEROSENE_NOT_ACTIVE if the addon was deactivated during the search; a search
     * interrupted by the player changing floor or building returns KEROSENE_NOT_FOUND and logs an "interrupted"
     * line instead of "no safe spawn point". Outdoor queries are unchanged. */
    int32_t(KEROSENE_CALL* find_spawn_point)(void* ctx, const KeroSpawnQuery* query, KeroVec3* out);
    int32_t(KEROSENE_CALL* spawn_ped_placed)(void* ctx, uint64_t model, const KeroSpawnQuery* query, float heading,
                                             KeroHandle* out);

    /* Sets the relation both ways between one of your own sides and the player's relationship group (UI fiber).
     * `side` must have come from your own side_create: a game-owned or another addon's group is refused with
     * KEROSENE_BAD_ARG and never written. Only your side and the player's group are touched. The owned->player
     * relation is set back to KEROSENE_REL_NEUTRAL when the side is removed (that is, when the addon stops or is
     * reloaded). `relation` is KEROSENE_REL_*. Returns KEROSENE_OK or a KEROSENE_* code. */
    int32_t(KEROSENE_CALL* player_side_relation)(void* ctx, uint32_t side, int32_t relation);

    /* Accuracy 0-100 for one of your own peds (UI fiber), via a guarded SET_PED_ACCURACY. A ped the addon does
     * not own, or one that is gone, gives KEROSENE_BAD_HANDLE; a value outside 0-100 gives KEROSENE_BAD_ARG. */
    int32_t(KEROSENE_CALL* ped_accuracy)(void* ctx, KeroHandle ped, int32_t accuracy);

    /* Overrides the colour of one of your blips (UI fiber); `colour` is the game's hash (blip_colour_red ...) and
     * 0 is KEROSENE_BAD_ARG. Uses the guarded _BLIP_OVERRIDE_COLOUR (0xB8122E322D15FD34). KEROSENE_BAD_HANDLE for
     * a blip the addon does not own. */
    int32_t(KEROSENE_CALL* blip_colour)(void* ctx, int32_t blip, uint32_t colour);

    /* ---- World API vehicle extension (fork ABI 1.6, minor 6) ---- */
    /* Worker fiber only: a road node near query->centre between min_radius and max_radius, obeying
     * KEROSENE_SPAWN_OUT_OF_SIGHT. Fills the node position and its heading. */
    int32_t(KEROSENE_CALL* find_road_spawn)(void* ctx, const KeroSpawnQuery* query, KeroVec3* out_pos, float* out_heading);
    /* Worker fiber only: a road node between min_d and max_d from `from` in the direction of `toward`, falling back to
     * the nearest node. out_heading may be NULL. */
    int32_t(KEROSENE_CALL* road_node_toward)(void* ctx, KeroVec3 from, KeroVec3 toward, float min_d, float max_d,
                                              KeroVec3* out_pos, float* out_heading);
    /* Your own vehicle: unfreeze and switch the engine on. It does not wait; wait at least 600 ms before driving. */
    int32_t(KEROSENE_CALL* vehicle_prepare)(void* ctx, KeroHandle vehicle);
    /* Your own vehicle: TASK_VEHICLE_DRIVE_TO_COORD(driver, vehicle, at, speed, 0, model hash, style, stop_range, -1). */
    int32_t(KEROSENE_CALL* vehicle_drive_to_ex)(void* ctx, KeroHandle vehicle, KeroVec3 at, float speed, int32_t style,
                                                 float stop_range);
    /* Your own vehicle: TASK_VEHICLE_DRIVE_WANDER. */
    int32_t(KEROSENE_CALL* vehicle_wander)(void* ctx, KeroHandle vehicle, float speed, int32_t style);
    /* Read-only on any vehicle: fills out (set out->size first). */
    int32_t(KEROSENE_CALL* vehicle_info)(void* ctx, KeroHandle vehicle, KeroVehicleInfoV1* out);
    /* Your own vehicle: TASK_LEAVE_VEHICLE(occupant, vehicle, flags) for every occupant. Returns the number ordered
     * out (0 or more), or the KEROSENE_* error code negated (a negative value) on failure. */
    int32_t(KEROSENE_CALL* vehicle_unload)(void* ctx, KeroHandle vehicle, int32_t flags);

    /* ---- World API air extension (fork ABI 1.6, minor 6) ---- */
    /* Your own ped: give a weapon item (a 32-bit joaat hash as in src/weapons_default.inc). Worker fiber only: the
     * item give waits. Returns KEROSENE_OK once HAS_PED_GOT_WEAPON is true, or KEROSENE_ERROR. `equip` also makes it
     * the current weapon (SET_CURRENT_PED_WEAPON). */
    int32_t(KEROSENE_CALL* ped_give_weapon)(void* ctx, KeroHandle ped, uint32_t weapon_hash, int32_t ammo,
                                             int32_t equip);
    /* Worker fiber only: spawn an aircraft (helicopter or plane) with crew seated directly. `at.z` is the altitude
     * above the ground, at least 30 m. No collision wait or ground snap; the engine starts at once, a plane gets
     * forward velocity so it does not stall. Returns the crew made, or a KEROSENE_* code; a non-aircraft model is
     * KEROSENE_BAD_ARG. Same caps and ownership as spawn_vehicle_crew. */
    int32_t(KEROSENE_CALL* spawn_air_crew)(void* ctx, uint64_t model, KeroVec3 at, float heading, int32_t crew,
                                            int32_t category, KeroHandle* out_vehicle, KeroHandle* out_peds,
                                            int32_t peds_cap);
    /* Your own aircraft: give its pilot (seat -1) an air task. mode is KEROSENE_AIR_*; `at` is the destination (goto
     * / circle / land), `target` the entity to chase, `speed` m/s, `radius` m (circle; 0 uses 60), `altitude` m (chase
     * height offset / minimum cruise height). Helicopter or plane is chosen by the model. LAND is a helicopter only. */
    int32_t(KEROSENE_CALL* air_task)(void* ctx, KeroHandle vehicle, int32_t mode, KeroVec3 at, KeroHandle target,
                                      float speed, float radius, float altitude);
    /* Your own ped in one of your helicopters: TASK_RAPPEL_FROM_HELI(ped, 10.0). KEROSENE_ERROR when the ped is not
     * in a helicopter. */
    int32_t(KEROSENE_CALL* ped_rappel)(void* ctx, KeroHandle ped);
    /* This build's GET_ENTITY_HEIGHT_ABOVE_GROUND for any entity, or -1 when the native is missing or faulted. */
    float(KEROSENE_CALL* entity_height_above_ground)(void* ctx, KeroHandle entity);

    /* ---- Transport (fork ABI 1.6, minor 6): worker-only finds and spawns, UI commands. ---- */
    /* Worker. Finds water (GET_WATER_HEIGHT > groundZ + 1.5) in a seeded ring [min_radius, max_radius] around
     * query->centre, honouring seed, min_separation and OUT_OF_SIGHT. out_pos.z is the water surface. KEROSENE_OK or
     * KEROSENE_ERROR when there is no water. */
    int32_t(KEROSENE_CALL* find_water_spawn)(void* ctx, const KeroSpawnQuery* q, KeroVec3* out_pos, float* out_heading);
    /* Worker. Finds a shore: land within 6 m of water, nearest to `toward`, within max_d of `from`. out_land is on
     * land, out_water the approach point on the water. */
    int32_t(KEROSENE_CALL* find_shore)(void* ctx, KeroVec3 from, KeroVec3 toward, float max_d, KeroVec3* out_land,
                                        KeroVec3* out_water);
    /* Worker. Like spawn_vehicle_crew for boats: at (z = surface + 0.3), no ground snap, mission entity, engine on.
     * A non-boat model is KEROSENE_BAD_ARG. Returns crew made; KEROSENE_ERROR with *out_vehicle = 0 on failure. */
    int32_t(KEROSENE_CALL* spawn_boat_crew)(void* ctx, uint64_t model, KeroVec3 at, float heading, uint32_t crew,
                                             uint32_t category, KeroHandle* out_vehicle, KeroHandle* out_peds,
                                             uint32_t peds_cap);
    /* Your own boat: drive to `at`; beach ignores land probes and disables avoidance so it can run aground. */
    int32_t(KEROSENE_CALL* boat_drive_to)(void* ctx, KeroHandle boat, KeroVec3 at, float speed, int32_t beach);
    int32_t(KEROSENE_CALL* boat_anchor)(void* ctx, KeroHandle boat, int32_t on);
    /* Your own ped: leave the vehicle if seated, then TASK_PARACHUTE + FORCE_PED_TO_OPEN_PARACHUTE. A parachute item
     * is given first when the build has one. */
    int32_t(KEROSENE_CALL* ped_parachute)(void* ctx, KeroHandle ped);
    /* GET_PED_PARACHUTE_STATE: -1 none, 0 free fall, 1 deploying, 2 gliding, 3 landing. */
    int32_t(KEROSENE_CALL* ped_parachute_state)(void* ctx, KeroHandle ped);
    /* Known places from the data files (kind: 0 airport, 1 marina, 2 helipad, 3 train station), within max_d of
     * `from`, nearest first. Returns the count. UI or worker; z is 0 on the UI fiber. */
    int32_t(KEROSENE_CALL* places_near)(void* ctx, uint32_t kind, KeroVec3 from, float max_d, KeroPlace* out,
                                         uint32_t cap);
    /* EXPERIMENTAL, worker only. Creates a train at the nearest station or `at`, sets its coords, waits for the
     * train to load, checks the track and seats crew. Runs only when flags & 1; otherwise KEROSENE_ERROR. */
    int32_t(KEROSENE_CALL* spawn_train_crew)(void* ctx, uint64_t model, KeroVec3 at, uint32_t crew, uint32_t category,
                                              uint32_t flags, KeroHandle* out_train, KeroHandle* out_peds,
                                              uint32_t peds_cap);
    int32_t(KEROSENE_CALL* train_speed)(void* ctx, KeroHandle train, float speed);  /* cruise + current; 0 stops */

    /* ---- World API adoption (fork ABI 1.6, minor 6): an ambient ped you did not spawn. ---- */
    /* Adopts a ped that already exists: alive, not the player, in no player group, no bodyguard, owned by no addon.
     * flags is KEROSENE_ADOPT_MISSION or 0. It records the ped's group and mission state and puts it in your owned
     * list, so every owned-ped call works on it; it counts toward the active per-addon owned-ped cap (world_ped_limit,
     * default 48; KEROSENE_LIMIT when full). Returns
     * KEROSENE_OK, KEROSENE_BAD_HANDLE for a ped that is gone, dead, the player's or another addon's, KEROSENE_BAD_ARG
     * for the player's group or a bodyguard. despawn refuses an adopted ped; release it instead. */
    int32_t(KEROSENE_CALL* ped_adopt)(void* ctx, KeroHandle ped, uint32_t flags);
    /* Gives an adopted ped back: its group and tasks are restored, a mission entity you made is no longer needed, and
     * it leaves your owned list. Kerosene never deletes an adopted ped, not even when your addon stops or reloads.
     * KEROSENE_BAD_HANDLE when the ped is not one you adopted. */
    int32_t(KEROSENE_CALL* ped_release)(void* ctx, KeroHandle ped);

    /* ---- Ped ammo (fork ABI 1.6, minor 6) ---- */
    /* Rounds an owned ped is estimated to carry for `weapon` (0 = the weapon in hand). This game build has no ammo
     * native that reads or sets a ped's rounds, so Kerosene counts them itself while the ped is tracked with
     * ped_ammo_set: the returned number is that estimate (KEROSENE_OK and *out_total), not the game's count.
     * KEROSENE_BAD_HANDLE (not yours / dead), KEROSENE_UNSUPPORTED when the ped or weapon isn't tracked, KEROSENE_BAD_ARG
     * for a null out_total or `weapon` 0 with nothing in hand. UI or worker. */
    int32_t(KEROSENE_CALL* ped_ammo_get)(void* ctx, KeroHandle ped, uint32_t weapon, int32_t* out_total);
    /* Starts (or resets) the finite-ammo estimate for an owned ped: `total` rounds for `weapon` (0 = the weapon in
     * hand at the time of the call), counted down from the shots Kerosene sees the ped fire (an estimate). One entry
     * per ped: a new set for the same ped replaces the earlier one, whatever weapon it counted. With
     * KEROSENE_AMMO_FINITE the ped stops getting an infinite clip; with KEROSENE_AMMO_STRIP_WHEN_EMPTY its carry class
     * for that weapon is removed once the estimate reaches 0 (it falls back to its other weapons, or to melee), and a
     * set for that same gun does not refill the spent entry. Without KEROSENE_AMMO_FINITE the ped is untracked (a
     * weapon is not needed) and the game is left alone: call that, give the gun again, then set again to resupply.
     * Returns KEROSENE_OK,
     * KEROSENE_LIMIT when this addon already tracks 64 peds (nothing is changed), KEROSENE_WRONG_FIBER from the UI
     * fiber. Worker only. */
    int32_t(KEROSENE_CALL* ped_ammo_set)(void* ctx, KeroHandle ped, uint32_t weapon, int32_t total, uint32_t flags);

    /* ---- Giving items (fork ABI 1.6, minor 6) ---- */
    /* Worker fiber (post_job) only. Gives `count` (1..99) of the game item `item` (its hash) to the player's
     * inventory through the same transaction as the Item Spawner (items::giveNow) and marks it found in the game's
     * collection. Returns KEROSENE_OK, KEROSENE_NOT_IN_JOB when called outside a worker job, KEROSENE_BAD_ARG for
     * a count outside 1..99 or an unknown item, KEROSENE_ERROR if the game refused. Waits: post it, do not call it
     * from the UI fiber or a tick. */
    int32_t(KEROSENE_CALL* item_give)(void* ctx, uint32_t item, int32_t count);

    /* ---- World timers (fork ABI 1.6, minor 6) ---- */
    /* Resets open-world cooldown timers. `mask` is a non-zero combination of these bits (only 1, 2, 4 and 8 are
     * accepted; anything else is KEROSENE_BAD_ARG):
     *   1  gang hideouts        (hideout respawn timers)
     *   2  vehicle fences       (the vehicle-fence sale cooldown and the daily cap)
     *   4  vendor restock       (vendor restock timers)
     *   8  all groups           (1 | 2 | 4; any mask that includes 8 resets every group)
     * Bits may be combined (3 = hideouts + fences). A mask of 0 or one with any other bit set is KEROSENE_BAD_ARG.
     * Returns the number of timers/counters reset (>= 0; 0 when nothing needed resetting or nothing was touched), or a
     * negative KEROSENE_* code: -KEROSENE_NOT_ACTIVE (bad ctx or addon off), -KEROSENE_BAD_ARG (bad mask),
     * -KEROSENE_NOT_IN_JOB (called outside a post_job worker job), -KEROSENE_ERROR when the timer map is not
     * available for this game build or the reset could not be done. Like vehicle_unload, errors are negated: test for
     * a negative value. Worker fiber only; post it. The fork that carries this call (ABI minor 6) ships it with an
     * inert backend (no timer addresses mapped yet): it logs one line, touches nothing and returns -KEROSENE_ERROR
     * for every mask until a discovery pass fills the timer tables in. */
    int32_t(KEROSENE_CALL* world_timers_reset)(void* ctx, uint32_t mask);

    /* ---- Body Shape for the player's non-story model (fork ABI 1.7, minor 7) ---- */
    /* Body Shape (Wardrobe > Body Shape) is for Jason and Lucia. For the other human ped models the player can become
     * through the Model Changer (Become Them), Kerosene keeps a per-model body profile (same percent controls, in
     * bodyshape.ini as model.<model key>.body.<control>). A profile is read against that ped's own body values before
     * the first write and only changes controls the ped's body store actually has (clamps: percent -100..+150 for
     * paired controls, -50..+150 for single ones). Zero or no profile: nothing is shaped. The story character is never
     * shaped by these calls: use Wardrobe > Body Shape for Jason and Lucia. All four are UI-fiber calls (menu callbacks,
     * ticks, callbacks; they do not wait or block; a setting is applied to the ped on the next frame).
     *
     * body_shape_info: fills out (out->size 0 or at least sizeof(KeroBodyShapeInfoV1), else KEROSENE_BAD_ARG) and returns
     * KEROSENE_OK. flags: KEROSENE_BODYSHAPE_SUPPORTED (1, the body-shape runtime works on this game build),
     * KEROSENE_BODYSHAPE_STORY (2, the story character is played: show "use Wardrobe > Body Shape"),
     * KEROSENE_BODYSHAPE_ELIGIBLE (4, a non-story human ped model Body Shape can shape), KEROSENE_BODYSHAPE_PROFILE
     * (8, a non-zero profile is remembered for this model), KEROSENE_BODYSHAPE_APPLIED (16, that profile is on the
     * player's ped now), KEROSENE_BODYSHAPE_UNSUPPORTED (32, the model has no body-control store/controls: an animal
     * or a ped this build doesn't expose them on), KEROSENE_BODYSHAPE_LOADING (64, no player ped yet). */
    int32_t(KEROSENE_CALL* body_shape_info)(void* ctx, KeroBodyShapeInfoV1* out);

    /* body_shape_control: fills out with control `index` (out->size 0 or at least sizeof(KeroBodyControlV1)).
     * KEROSENE_BAD_ARG for a null out, a short out->size or an index outside 0..controls-1; otherwise KEROSENE_OK and
     * the descriptor is always filled (label, group, kind, game_id, has_less, lo, hi); has_less and lo are the pair
     * actually present on the player's ped store when there is one (paired -100..150, single -50..150). present and
     * value report the player's ped/profile and are 0 when the player is the story character, loading, unsupported,
     * or no profile is remembered for the model. */
    int32_t(KEROSENE_CALL* body_shape_control)(void* ctx, int32_t index, KeroBodyControlV1* out);

    /* body_shape_set: sets the control `index` of the profile for the current eligible non-story model. `percent` must
     * be a finite number and is clamped to the control's lo..hi (see body_shape_control); it is remembered in memory
     * and saved to bodyshape.ini about a second later (and on Unload). Returns KEROSENE_OK, KEROSENE_BAD_ARG for a bad
     * index or a NaN/infinite percent, KEROSENE_UNSUPPORTED when the body-shape runtime is not available on this game
     * build, the player is the story character, or the model is not an eligible human ped with a body-control store
     * that has this control, KEROSENE_ERROR when there is no player ped yet (loading), the core faulted, or a new
     * profile would be the 257th (256 models kept at most). Setting all controls to 0 drops the profile on the next
     * frame (the ped's own body goes back). */
    int32_t(KEROSENE_CALL* body_shape_set)(void* ctx, int32_t index, float percent);

    /* body_shape_reset: all == 0 clears the profile of the current non-story model (KEROSENE_UNSUPPORTED on the story
     * character or an ineligible model); all != 0 clears every remembered model profile (story settings in Wardrobe >
     * Body Shape are not touched; Reset Kerosene does this too). The ped's own body goes back on the next frame;
     * returns KEROSENE_OK, or KEROSENE_UNSUPPORTED / KEROSENE_ERROR as for body_shape_set. */
    int32_t(KEROSENE_CALL* body_shape_reset)(void* ctx, int32_t all);

    /* ---- Remembered Model Changer takeover (fork ABI 1.7, minor 7) ---- */
    /* One remembered takeover (Kerosene\takeover.ini, never a Saved NPC slot): the model and exact outfit of the
     * non-story ped the player became with the Model Changer (Become Them). Auto-Resume (default off) brings it back
     * at most once per save load: a load is a loading screen (faded out) that ends with the player ped gone or
     * replaced, or the first player ped of a Kerosene start. It tries once when the story character is in control
     * and the game has been settled for 4 s (not loading or switching, not in a cutscene, a mission or an activity
     * that can be read, not on the phone, not dead). Kerosene's own restores (Phone Guard, death, Failsafe, recovery,
     * swap) are not loads and never start a second try. Turning Auto-Resume on mid-session marks the current load as
     * handled: it applies from the next save load only. takeover_resume_now works any time, not tied to a load.
     * Consecutive failed automatic tries (the switch fails or the game undoes it right away, e.g. Failsafe) switch
     * Auto-Resume off and are logged. Explicit Restore Original Character and takeover_forget clear the remembered
     * record; Auto-Resume stays a setting. Reset Kerosene / Reset Settings to Defaults clears takeover.ini too (record
     * and Auto-Resume). Restores the game does on its own (the Phone Guard, death, Failsafe, the story's own
     * switches) do not clear the remembered record. */
    /* takeover_info: UI fiber, any fiber. Fills out (out->size 0 or at least sizeof(KeroTakeoverInfoV1)) and returns
     * KEROSENE_OK; KEROSENE_BAD_ARG for a null or short out. flags: KEROSENE_TAKEOVER_REMEMBERED (1), _AUTO (2, the
     * Auto-Resume setting is on), _TRANSFORMED (4, the player is in a non-story model now), _PLAYING (8, and it is the
     * remembered model). */
    int32_t(KEROSENE_CALL* takeover_info)(void* ctx, KeroTakeoverInfoV1* out);

    /* takeover_remember: worker fiber only (post it with post_job; KEROSENE_NOT_IN_JOB from the UI fiber or a tick).
     * Captures the player's current non-story human ped model and its exact outfit (the same capture Saved NPCs use;
     * it may learn the model's looks and take a few seconds). KEROSENE_OK and the profile is written to
     * takeover.ini; KEROSENE_UNSUPPORTED when the player is the story character (Jason/Lucia), an animal or not a
     * non-story ped model, or the ped/model changed while the capture ran (nothing is remembered then);
     * KEROSENE_ERROR when the game isn't ready (no player ped) or the file could not be written. Notifies the
     * player of what was remembered. */
    int32_t(KEROSENE_CALL* takeover_remember)(void* ctx);

    /* takeover_forget: UI fiber (the file is tiny, written at once; also fine from a worker job). Clears the
     * remembered model and outfit and writes takeover.ini; the Auto-Resume setting is kept. Returns KEROSENE_OK
     * (also when nothing was remembered) or KEROSENE_ERROR when the file could not be written. Notifies the player
     * only when a remembered record was actually cleared (nothing to forget is logged only). */
    int32_t(KEROSENE_CALL* takeover_forget)(void* ctx);

    /* takeover_set_auto: UI fiber (also fine from a worker job). on is 0 or 1 (anything else KEROSENE_BAD_ARG). Saves
     * the Auto-Resume setting in takeover.ini and returns KEROSENE_OK, or KEROSENE_ERROR when the file could not be
     * written (the setting is rolled back then). It does not resume anything now: turning it on applies from the
     * next save load (call takeover_resume_now to resume at once). */
    int32_t(KEROSENE_CALL* takeover_set_auto)(void* ctx, int32_t on);

    /* takeover_resume_now: UI fiber (also fine from a worker job). Queues a worker job that brings the remembered
     * model (and its outfit, when one was remembered) back now through the Model Changer's own switch (the story ped
     * stays hidden, so Restore Original Character brings the player back). Works any time, not tied to a save load,
     * and uses up this load's automatic try; manual resumes are not counted as Auto-Resume failures. Returns
     * KEROSENE_OK once queued (the job does nothing if the player is already that model), or KEROSENE_ERROR when
     * nothing is remembered, the model is not a ped model in this game build, or the job queue is full. */
    int32_t(KEROSENE_CALL* takeover_resume_now)(void* ctx);

    /* ---- Exact body copy for the story character (fork ABI 1.8, minor 8) ---- */
    /* Copies the absolute raw body-control values of another living human ped (the source) onto the story
     * character the player is now (Jason or Lucia only): what the character's body sliders set on the controls the
     * source store carries is replaced by the source's own control values (clamped -0.5..1.5); source controls
     * the character's body store lacks are skipped. The character's own body values (base) and own size are kept,
     * so Reset Body / Reset Everything / Reset Kerosene / Unload put the character's own body back.
     * Stored like the body sliders and model profiles (settings, per story character): saved in bodyshape.ini
     * (<who>.abs.<control id>, copy_source, copy_model) with the usual debounce, and kept across relaunch, save
     * load, death/respawn/rebuild and Jason<->Lucia switches (coming back to a character re-applies its copy; the
     * ped left gets its own body back when it is still the same live ped, including the hidden lead). Cleared
     * only by Reset Body / Reset Everything in the Body Shape menu, bodyshape::resetAll() (Reset Kerosene, which
     * moves bodyshape.ini aside), or per control by moving a body slider on that control (a macro / Random Body
     * clears the controls it sets); bodyshape::off() (Unload) restores the ped's own body but keeps the stored
     * copy. All are UI-fiber calls (like the other body_shape_* calls; no waits); KEROSENE_NOT_ACTIVE when the
     * addon is not running.
     * Output buffers: KEROSENE_NOT_ACTIVE is returned first, before out is read or written: out is left
     * untouched (even a null or stale out). Otherwise, whenever out is non-null with out->size 0 or at least
     * sizeof(KeroBodyCopyV1), it is left a valid zeroed KeroBodyCopyV1 (size = sizeof) on every other return
     * (BAD_ARG, BAD_HANDLE included); the success paths fill it as described. A null out, or out->size not 0
     * and smaller, returns KEROSENE_BAD_ARG without writing it (in copy_from_ped before the source is looked at).
     * Return codes:
     *  - KEROSENE_OK: done; the out fields are filled (copy_info: the stored state, the call changes nothing;
     *    it returns only KEROSENE_OK or KEROSENE_BAD_ARG);
     *  - KEROSENE_NOT_ACTIVE: the addon is not running (checked before out is read or written, and before
     *    arguments are looked at);
     *  - KEROSENE_BAD_HANDLE (copy_from_ped): source isn't a live ped now;
     *  - KEROSENE_BAD_ARG: a null/short out, or a bad radius (copy_nearest: finite, 1..50 m);
     *  - KEROSENE_UNSUPPORTED: the body-shape runtime isn't available on this game build (copy_from_ped,
     *    copy_nearest, copy_clear), or (copy_from_ped, copy_nearest) the player isn't the story character right
     *    now (transformed model, loading, switching, cutscene-faded, dead); copy_info never returns it (its
     *    SUPPORTED and READY flags are clear instead);
     *  - KEROSENE_ERROR: the source is you / your hidden story character, dead or dying, ragdolling, not human,
     *    or has no body controls the story character also has (nothing to copy), a body-shape call faulted, or a
     *    changed copy arrived within 0.25 s of the last changed one (throttled).
     * Repeated polling: a copy whose values, source label and model are already stored (with no slider set) is a
     * no-op returning KEROSENE_OK (no save, no touch, no fight/let-go reset, no log). A changed copy is stored at
     * most once per 0.25 s (inside that gap KEROSENE_ERROR; manual calls are far apart). Failure logs are written
     * at most once per 2 s per call; no notification is raised by these calls.
     * The copy calls read the source's live raw control values at the moment of the call (not a rest-pose
     * snapshot): a mid-animation value is copied as seen; ragdolling and dead sources are refused (skipped by
     * copy_nearest). A copied control that the game keeps resetting and Body Shape leaves to the game (let-go
     * after repeated fights) stays stored and counted as copied, just not held.
     * copy_from_ped: copy the given ped's body controls (source is left untouched).
     * copy_nearest: copy the nearest living, non-ragdolling human ped (not you, your hidden story character or a
     * bodyguard) within radius metres; KEROSENE_ERROR when there is none.
     * copy_info: fills out with the stored copy of the story character played now and returns KEROSENE_OK (or
     * KEROSENE_BAD_ARG for a null/short out; never KEROSENE_UNSUPPORTED or KEROSENE_ERROR). SUPPORTED is set
     * while the body-shape runtime is available (clear when it isn't or after a fault); READY is set when the
     * player is the story character and can be copied onto now, else clear. While transformed, loading, dead or
     * switching READY is clear and the stored copy reported is the one of the story ped known (game::basePed),
     * else of the last story character identified this session (ACTIVE/EXACT and copied/source_model/
     * source_label when one is stored, none otherwise; after a fault only the last known).
     * copy_clear: state-only, needs no live target (works while dead, loading, transformed, faded or switching):
     * drops the stored exact copy and source of the same story character copy_info names; when no story
     * character can be named at all (never identified this session) both characters' stored copies are dropped.
     * The character's own body goes back on the next frame. KEROSENE_UNSUPPORTED when the body-shape runtime
     * isn't available on this build; otherwise KEROSENE_OK, also when nothing was stored.
     * Menu note: while a copy is active the Body Shape percent sliders for the copied controls have no effect on
     * the body (they are zeroed and the copy's exact values win); the open menu is not refreshed and may show
     * those sliders at 0 or their previous position until reopened, while body_shape_copy_info reports
     * ACTIVE/EXACT the whole time (poll it to know a copy is active). */
    int32_t(KEROSENE_CALL* body_shape_copy_from_ped)(void* ctx, KeroHandle source, KeroBodyCopyV1* out);
    int32_t(KEROSENE_CALL* body_shape_copy_nearest)(void* ctx, float radius, KeroBodyCopyV1* out);
    int32_t(KEROSENE_CALL* body_shape_copy_info)(void* ctx, KeroBodyCopyV1* out);
    int32_t(KEROSENE_CALL* body_shape_copy_clear)(void* ctx);
    /* ---- Per-addon World API limit (fork ABI 1.9, minor 9): appended after body_shape_copy_clear. ----
     * world_ped_limit(): returns the active configured per-addon owned-ped cap (default 48, configurable 8..512 in
     * Settings > Advanced > Addon Settings > Limits > Max World Peds), or 0 when ctx isn't an active addon. The cap
     * counts every ped one addon may own at once through the World API: spawned peds, vehicle/boat/air crews and
     * adopted peds (KEROSENE_LIMIT over it). Callable from the UI fiber or a worker job; no out pointer, never waits,
     * never returns KEROSENE_LIMIT. Check KEROSENE_API_HAS(api, world_ped_limit) first. */
    int32_t(KEROSENE_CALL* world_ped_limit)(void* ctx);

    /* ---- Model catalog body copy (fork ABI 1.10, minor 10): appended after world_ped_limit. ----
     * The Model Changer's ped catalog (models::list(PEDS): Kerosene\peds.txt, its built-in copy, and active addons'
     * added ped lines) with a body copy onto the story character from a live nearby NPC of a chosen model.
     * Catalog semantics for body_shape_model_count and body_shape_model_info: entries are the catalog's ped models in
     * a deterministic order: lowercased internal name, then lowercased label, then model key. Each model key is
     * listed once (first occurrence wins), key 0 is skipped and models the game rejected (state -1) are never
     * enumerated. filter is a null-terminated UTF-8 string: null or empty matches every model; otherwise it matches
     * (case-insensitive substring, ASCII case folding) against the internal model name, the display label
     * (peds::nameOf) and the category. The list is read live from the catalog on each call (a model check the game
     * accepts or rejects while the catalog is validated changes what is listed).
     *
     * body_shape_model_count: UI fiber (also fine from a worker job; no waits). KEROSENE_NOT_ACTIVE when the addon is
     * not running, checked before out_count is read or written (out_count left untouched, even null). A null
     * out_count is KEROSENE_BAD_ARG and untouched. Otherwise *out_count is set to the number of entries the filter
     * matches and KEROSENE_OK is returned. */
    int32_t(KEROSENE_CALL* body_shape_model_count)(void* ctx, const char* filter, uint32_t* out_count);

    /* body_shape_model_info: UI fiber (also fine from a worker job; no waits). Fills out with entry `index`
     * (0-based, in the filter's order) of the catalog list. KEROSENE_NOT_ACTIVE is returned first, before out is
     * read or written (out left untouched, even null or stale). Otherwise out must be non-null with out->size 0 or
     * at least sizeof(KeroBodyModelInfoV1); a null or short out returns KEROSENE_BAD_ARG and is left untouched.
     * From then on out is always a valid zeroed KeroBodyModelInfoV1 with out->size set and out->total (the filter's
     * match count) and out->index filled: an index outside 0..total-1 returns KEROSENE_BAD_ARG (model 0, state 0,
     * empty text). A valid index fills out->model, out->state, out->name, out->label and out->category and returns
     * KEROSENE_OK. */
    int32_t(KEROSENE_CALL* body_shape_model_info)(void* ctx, const char* filter, int32_t index, KeroBodyModelInfoV1* out);

    /* body_shape_copy_from_model: UI fiber (like body_shape_copy_from_ped / _nearest; no waits, no hidden ped is
     * spawned). Copies the absolute body-control values of the nearest live human NPC ped of model `model` within
     * radius metres onto the story character played now (Jason or Lucia only), exactly as body_shape_copy_from_ped
     * copies a given ped: a fresh look at that NPC's live body-control store at the moment of the call (not default
     * or rest-pose values), clamped -0.5..1.5, controls the character's store lacks skipped, the character's own base
     * and size kept, stored in bodyshape.ini as that character's exact copy (source_model = model, source_label =
     * peds::nameOf(model)), replacing its body sliders. Only NPCs already standing nearby are used: you, your hidden
     * story character, bodyguards, dead or dying peds, ragdolling peds and non-human peds are not candidates.
     * radius 0 means the default 50 m; otherwise it must be finite and 1..100 m.
     * Output buffer: same contract as the other copy calls: KEROSENE_NOT_ACTIVE is returned first, before out is
     * read or written (out left untouched, even null or stale). Otherwise out must be non-null with out->size 0 or
     * at least sizeof(KeroBodyCopyV1) (a null or short out returns KEROSENE_BAD_ARG untouched); from then on out is
     * a valid zeroed KeroBodyCopyV1 (size = sizeof) on every return, filled on KEROSENE_OK.
     * Return codes:
     *  - KEROSENE_OK: copied (out filled: flags, copied > 0, clamped, skipped, source_model, source_label);
     *  - KEROSENE_NOT_ACTIVE: the addon is not running (checked before out is read or written);
     *  - KEROSENE_BAD_ARG: a null/short out, model 0, or radius not 0 and not finite 1..100;
     *  - KEROSENE_UNSUPPORTED: the body-shape runtime isn't available on this game build, the model key isn't a ped
     *    model in this build, or the player isn't the story character right now (transformed model, loading,
     *    switching, cutscene-faded, dead);
     *  - KEROSENE_ERROR: no live human NPC of that model is within radius, no such NPC has body controls this story
     *    character also has (each matching ped, nearest first, is tried and one without a shared control / store is
     *    skipped for the next), a body-shape call faulted, or a changed copy arrived within 0.25 s of the last
     *    changed one (throttled, same as the other copy calls).
     * Polling and failure logs behave like body_shape_copy_from_ped (an identical copy already stored is a
     * KEROSENE_OK no-op; failure log at most once per 2 s; no notification). Calling it again after moving closer to
     * an NPC of the model copies that NPC's current values. */
    int32_t(KEROSENE_CALL* body_shape_copy_from_model)(void* ctx, uint64_t model, float radius, KeroBodyCopyV1* out);

    /* wanted_state_get (fork ABI 1.11, minor 11): appended after body_shape_copy_from_model. UI fiber or a worker job
     * (no waits, never blocks; a worker job gets the last state the UI fiber read, at most a frame or two old).
     * Returns the player's wanted state in KeroWantedStateV1: `wanted` (stars, PLAYER::GET_PLAYER_WANTED_LEVEL),
     * `score` (LAW::GET_WANTED_SCORE), `heat` (the red heat stars from Kerosene's police records) and `flags`.
     * Out contract as body_shape_copy_*: KEROSENE_NOT_ACTIVE is returned first, before out is read or written (out
     * left untouched, even null or stale). Otherwise out must be non-null with out->size 0 or at least
     * sizeof(KeroWantedStateV1); a null or short out returns KEROSENE_BAD_ARG and is left untouched. From then on
     * out is zeroed, out->size set to sizeof(KeroWantedStateV1) and all fields filled, returning KEROSENE_OK.
     * Heat look on demand: while an addon keeps calling this, Kerosene looks for the police records on its own (the
     * same low-priority search of the pages in memory as Clear Heat, on its own thread): every few seconds while
     * wanted or score is above 0 and for a few seconds after they drop to 0 (the records appear as the stars turn
     * red), and stops when the addon stops calling or there is nothing to find. The call itself never waits: while
     * the records are not known yet heat is -1 with KEROSENE_WANTED_HEAT_LOOKING. Once the records are known heat is
     * read live on every call (0 when the heat has ended). On a game build without heat support (not 1.0.2.1) heat
     * is -1 with KEROSENE_WANTED_HEAT_UNSUPPORTED and no look is started. */
    int32_t(KEROSENE_CALL* wanted_state_get)(void* ctx, KeroWantedStateV1* out);

    /* spawn_vehicle_crew_model (fork ABI 1.12, minor 12): appended after wanted_state_get. Worker: like
     * spawn_vehicle_crew, but every crew ped uses `crew_model` (a model key, not a category) instead of the
     * category's model; 0/unknown is KEROSENE_BAD_ARG. Same caps, checks, outputs and ownership. */
    int32_t(KEROSENE_CALL* spawn_vehicle_crew_model)(void* ctx, uint64_t model, KeroVec3 at, float heading,
                                                     int32_t crew, uint64_t crew_model, KeroHandle* out_vehicle,
                                                     KeroHandle* out_peds, int32_t peds_cap);
    /* Worker: like spawn_air_crew, but every crew ped uses `crew_model` (a model key, not a category) instead of the
     * category's model; 0/unknown is KEROSENE_BAD_ARG. Same caps, checks, outputs and ownership. */
    int32_t(KEROSENE_CALL* spawn_air_crew_model)(void* ctx, uint64_t model, KeroVec3 at, float heading, int32_t crew,
                                                 uint64_t crew_model, KeroHandle* out_vehicle, KeroHandle* out_peds,
                                                 int32_t peds_cap);
    /* Worker: like spawn_boat_crew, but every crew ped uses `crew_model` (a model key, not a category) instead of the
     * category's model; 0/unknown is KEROSENE_BAD_ARG. Same caps, checks, outputs and ownership. */
    int32_t(KEROSENE_CALL* spawn_boat_crew_model)(void* ctx, uint64_t model, KeroVec3 at, float heading, uint32_t crew,
                                                  uint64_t crew_model, KeroHandle* out_vehicle, KeroHandle* out_peds,
                                                  uint32_t peds_cap);

    /* peds_near_wide (fork ABI 1.13, minor 13): appended after spawn_boat_crew_model. UI fiber only, like peds_near.
     * Same arguments and rules as peds_near (an all-zero pos means the player, entries are within `radius` of pos,
     * nearest first, at most `cap`), but it is not limited to the player's own short nearby list: a cached walk
     * starts from that list, expands the nearby lists of the peds found (farthest from the player first) and adds
     * the occupants of nearby vehicles, a couple of lists per frame while callers keep asking. Best effort: the
     * walk covers a bounded number of lists per cycle, results are reused for a short time and filtered again on
     * every call, so a crowd can keep distant peds out. Returns the number of handles written. */
    uint32_t(KEROSENE_CALL* peds_near_wide)(void* ctx, KeroVec3 pos, float radius, KeroHandle* out, uint32_t cap);

    /* ped_targets_player (fork ABI 1.14, minor 14): appended after peds_near_wide. UI fiber only, read-only. Sets *out
     * to 1 when `ped` is in combat with the player's ped (IS_PED_IN_COMBAT(ped, player), the guarded route core uses)
     * and 0 otherwise; *out is set to 0 on every failure when out is not NULL. Returns KEROSENE_OK, KEROSENE_BAD_ARG
     * (out is NULL), KEROSENE_BAD_HANDLE (gone, dead or not a ped), KEROSENE_NOT_ACTIVE (addon not active) or
     * KEROSENE_ERROR (no player ped). It never uses GET_CURRENT_TARGET_FOR_PED, which faulted on fresh peds. */
    int32_t(KEROSENE_CALL* ped_targets_player)(void* ctx, KeroHandle ped, int32_t* out);

    /* ped_clear_tasks (fork ABI 1.15, minor 15): appended after ped_targets_player. UI fiber only. Clears the ped's
     * tasks with the guarded CLEAR_PED_TASKS core already uses (not the immediate variant). Same taskable rules as
     * ped_fight. Refuses the player's own ped and any ped sitting in a vehicle (KEROSENE_BAD_ARG), so it cannot be
     * used to empty a vehicle; a task such as a combat task left on a fighter can be dropped without touching the
     * game's relationship groups. Returns KEROSENE_OK, KEROSENE_BAD_ARG (player's ped or in a vehicle),
     * KEROSENE_BAD_HANDLE (gone, dead or not a ped), KEROSENE_NOT_ACTIVE or KEROSENE_ERROR (native faulted or not
     * available in this build). */
    int32_t(KEROSENE_CALL* ped_clear_tasks)(void* ctx, KeroHandle ped);

    /* player_ped (fork ABI 1.15, minor 15): appended after ped_clear_tasks. UI fiber only, read-only. *out is set to
     * the zero handle first; on success it receives the player's ped handle. Returns KEROSENE_OK, KEROSENE_BAD_ARG
     * (out is NULL), KEROSENE_BAD_HANDLE (no living player ped) or KEROSENE_NOT_ACTIVE. The handle is the same one
     * ped_info, ped_targets_player and the ped_* calls accept; ped_fight accepts it as the
     * target. Do not give the player's own ped orders. */
    int32_t(KEROSENE_CALL* player_ped)(void* ctx, KeroHandle* out);

    /* ped_hurt_by_player (fork ABI 1.15, minor 15): appended after player_ped. UI fiber only, read-only. Sets *out to
     * 1 when the game records that `ped` has been damaged by the player's ped (guarded
     * HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(ped, player, TRUE, FALSE)), else 0; *out is zero on every failure when out
     * is not NULL. Kerosene never clears the game's damage record here, but core code does clear damage records itself
     * (the guard reclaim in Bodyguards, the sandbox helpers), and a dead or downed ped gives KEROSENE_BAD_HANDLE, so
     * a lethal hit cannot be read back. The answer is sticky until the game clears the record (it does not say when
     * the hit happened), and it may not cover near misses or splash damage the game does not attribute to the
     * player. Returns KEROSENE_OK, KEROSENE_BAD_ARG (out is NULL), KEROSENE_BAD_HANDLE
     * (gone, dead, not a ped or the player's own ped), KEROSENE_NOT_ACTIVE or KEROSENE_ERROR (no player ped, or the
     * native faulted / is not available in this build). */
    int32_t(KEROSENE_CALL* ped_hurt_by_player)(void* ctx, KeroHandle ped, int32_t* out);

    /* player_side_relation_ex (fork ABI 1.15, minor 15): appended after ped_hurt_by_player. Like
     * player_side_relation, but the two directions are written separately: `side_to_player` is how your side feels
     * about the player's relationship group, `player_to_side` how the player's group feels about your side. Same
     * validation and ownership as player_side_relation (your own side only; each level is KEROSENE_REL_*;
     * KEROSENE_BAD_ARG for a bad level, a side you do not own, or the player's own group). Writing the player's
     * side NEUTRAL while the side stays RESPECT/COMPANION is intended to let the player aim at and shoot the
     * side's peds while they stay friendly towards the player; that crosshair effect is intended but untested in
     * game (no Kerosene code reads either direction for its friendly-target checks). player_side_relation still
     * writes both ways with one level. Returns KEROSENE_OK when both writes succeed, KEROSENE_ERROR when either
     * write fails (for example the relation native is unavailable or faulted). On addon stop/reload both directions
     * with the player's group are set back to KEROSENE_REL_NEUTRAL before the side is removed. */
    int32_t(KEROSENE_CALL* player_side_relation_ex)(void* ctx, uint32_t side, int32_t side_to_player,
                                                    int32_t player_to_side);

    /* ped_forget_player (fork ABI 1.15, minor 15): appended after player_side_relation_ex. UI fiber only. The
     * reclaim sequence core uses for a guard that turned on the player (bodyguards.cpp reclaim), without the side
     * reset (the addon owns its sides): guarded CLEAR_PED_TASKS_IMMEDIATELY (not CLEAR_PED_TASKS), guarded
     * PED::_REMOVE_TARGET(ped, player) and guarded CLEAR_ENTITY_LAST_DAMAGE_ENTITY(ped). After it, an order such as
     * ped_fight or ped_go_to may follow in the same tick; ped_targets_player reads 0 once combat ends and
     * ped_hurt_by_player reads 0 (its damage record is cleared). Side effects of the immediate clear: the ped drops
     * its current task at once (any animation in progress snaps or blends out, a weapon in hand stays in hand, and
     * nothing is returned to the inventory). Living, non-player, on-foot ped only. Refuses the player's own ped,
     * any ped in a vehicle or getting in or out of one, and a ped in an unsafe state for an immediate clear
     * (climbing, vaulting, downed, ragdolling or in the air) with KEROSENE_BAD_ARG. Returns KEROSENE_OK, KEROSENE_BAD_ARG,
     * KEROSENE_BAD_HANDLE (gone, dead or not a ped), KEROSENE_NOT_ACTIVE or KEROSENE_ERROR (no living player ped,
     * or a native faulted or is unavailable). */
    int32_t(KEROSENE_CALL* ped_forget_player)(void* ctx, KeroHandle ped);

    /* freecam_pos (fork ABI 1.16, minor 16): appended after ped_forget_player. UI fiber only, read-only; reads
     * positions the host already holds in memory (no natives). *out is set to the position of the active creator /
     * free camera: the Spooner Mode camera while Spooner Mode is on, otherwise Detached Freecam / Ghost Observer
     * (it is the character's own position while the camera is in its no-clip fallback). Returns KEROSENE_OK with
     * *out = that position; KEROSENE_NOT_FOUND when no free camera is active right now (a non-error: the player is
     * on the normal gameplay camera), with *out zeroed; KEROSENE_BAD_ARG when out is NULL (nothing is written);
     * KEROSENE_NOT_ACTIVE when the addon context is not yours. *out is zeroed on every failure when out is not
     * NULL. */
    int32_t(KEROSENE_CALL* freecam_pos)(void* ctx, KeroVec3* out);
    /* ped_vehicle_combat (fork ABI 1.17, minor 17): appended after freecam_pos. UI fiber; an owned-style ped that is
     * not the player's own ped. Sets the game's combat attributes behind firing from a vehicle: on != 0 turns
     * DoDrivebys and UseVehicle on and LeaveVehicles off; on == 0 turns DoDrivebys and UseVehicle off and
     * LeaveVehicles on. Only those three SET_PED_COMBAT_ATTRIBUTES flags are written (fault-guarded, through the
     * build's own attribute ids); the ped's combat style from ped_combat_style is not disturbed, and the two calls
     * can be made in either order because ped_combat_style does not touch these three flags. Whether the game then
     * actually fires from a vehicle seat (a helicopter passenger seat in particular) is unverified in game.
     * Returns KEROSENE_OK; KEROSENE_BAD_HANDLE when ped is gone, dead or not a ped; KEROSENE_BAD_ARG for the
     * player's own ped; KEROSENE_NOT_ACTIVE; KEROSENE_ERROR when the attribute native is unusable or faults. */
    int32_t(KEROSENE_CALL* ped_vehicle_combat)(void* ctx, KeroHandle ped, int32_t on);
    /* heat_area_get (fork ABI 1.18, minor 18): appended after ped_vehicle_combat. UI fiber only; read-only. *out is
     * zeroed first (size filled in), then filled from the police heat records the wanted_state_get watch already
     * knows (no new scan, no writes, no memory search; each record is re-checked with the same record test and a
     * fault-guarded read of record+0x100..0x117). It keeps the same record look going as wanted_state_get (the
     * watch is stamped with the wanted level and score read now). The centre and radius are EXPECTED TO MATCH THE
     * SEARCH CIRCLE the minimap draws, UNVERIFIED IN GAME (z is read and range-checked only). Records with
     * non-finite values, coordinates outside the world bounds, a centre at (0,0) or a radius outside 20..2000 m are
     * ignored; with several usable records the one containing the player wins, else the nearest centre; the chosen
     * area is logged (at most every 10 s, or when it changes) with the offsets read, x/y/z, radius, tier, player
     * distance, inside yes/no and any usable records that disagree.
     * Returns KEROSENE_OK with a usable area; KEROSENE_NOT_FOUND when no record holds a usable area (flags say
     * whether a look is under way: KEROSENE_HEAT_AREA_LOOKING); KEROSENE_UNSUPPORTED on a game build without heat
     * (flags KEROSENE_HEAT_AREA_UNSUPPORTED); KEROSENE_BAD_ARG (null out, or a non-zero size smaller than the
     * struct; nothing written); KEROSENE_NOT_ACTIVE. *out is otherwise zeroed except size and flags on failure. */
    int32_t(KEROSENE_CALL* heat_area_get)(void* ctx, KeroHeatAreaV1* out);
    /* ped_remove_weapon_wait (fork ABI 1.19, minor 19): appended after heat_area_get. WORKER FIBER ONLY (the same
     * fiber rule as ped_give_weapon; it WAITs on the game, as pedammo's strip does). Asks the game to remove the ped's
     * weapon_hash through its carry-class remove transaction (_REMOVE_PED_WEAPONS_OF_TYPE: one body-carried weapon of
     * the class of weapon_hash per call, 3 long gun, 2 handgun, 1 one-of-a-kind) and waits, bounded (at most 6 calls,
     * at most 45 frames each; worst case 270 frames, about 4.5 s at 60 fps), until weapon_hash is read back gone from
     * BOTH guarded reads: IS_PED_CARRYING_WEAPON (the body-carried set the removal takes from) and HAS_PED_GOT_WEAPON
     * (has it at all, body or stored). The game's removal takes the FIRST body-carried weapon of the class, which may
     * be ANOTHER weapon of the same class than weapon_hash (the call loops, like core's clearKind, to reach
     * weapon_hash, and other weapons of that class may also be taken); a sidearm in another class stays, nothing is
     * dropped or stored, only body-carried weapons are touched (a stored-only copy is not removed and counts as not
     * gone). The ped must be alive and owned or spawned by this addon; after every WAIT the addon must still be active
     * and the ped still taskable and owned, else the call stops touching it. Whether the game's own removal behaves
     * for every NPC ped in game is unverified.
     * Returns KEROSENE_OK only when the read-back confirmed weapon_hash is no longer on the ped; KEROSENE_NOT_FOUND
     * when the ped did not have weapon_hash before any call (nothing removed); KEROSENE_BAD_ARG when weapon_hash is 0
     * or its carry class is not one of the three (not limited, e.g. melee/throwables, or an unknown hash; nothing
     * removed); KEROSENE_BAD_HANDLE (gone, dead, not a ped, or not this addon's ped); KEROSENE_WRONG_FIBER outside the
     * worker fiber; KEROSENE_ERROR when removal is NOT confirmed gone (reads unavailable/faulted, the removal native
     * unusable or faulted, a call took nothing away, weapon_hash was still read on the ped when the bound ran out, or
     * the wait stopped because the addon stopped or the ped was no longer taskable/owned); KEROSENE_NOT_ACTIVE. */
    int32_t(KEROSENE_CALL* ped_remove_weapon_wait)(void* ctx, KeroHandle ped, uint32_t weapon_hash);
    /* partner_side_relation (fork ABI 1.21, minor 21): appended after ped_remove_weapon_wait. UI fiber; sets how one
     * of the caller's own sides and the story partner's own relationship group feel about each other, both
     * directions with their own levels (KEROSENE_REL_COMPANION..KEROSENE_REL_HATE), like player_side_relation_ex.
     * The target group is never named by the addon: it is read from `partner`, and only `side` (an owned side) and
     * that ped's group are written, through the same guarded SET_RELATIONSHIP_BETWEEN_GROUPS write as
     * side_relation. `partner` must be a living ped on a story lead model (game::leadOfModel: Jason's or Lucia's own
     * or story body) and not the player's own ped. side_to_partner is the side's attitude towards her group,
     * partner_to_side her group's attitude towards the side.
     * Returns KEROSENE_OK when both writes succeeded, or, writing NOTHING, when her group is already the player's
     * relationship group (player_side_relation / player_side_relation_ex already cover it; the call can never
     * override their levels); KEROSENE_ERROR when her group reads as 0 or either write fails; KEROSENE_BAD_ARG for
     * a bad level, a side the caller does not own, the player's own ped, a ped that is not on a story lead model,
     * or her group being the side itself; KEROSENE_BAD_HANDLE when the ped does not exist, is not a ped, or is dead
     * or killed; KEROSENE_NOT_ACTIVE.
     * Each {side, her group} pair is remembered per addon (at most one per owned side): when the call names a
     * different group for that side, or her group is the player's group, the old pair goes back to NEUTRAL in both
     * directions; and on addon stop/reload every remembered pair is returned to NEUTRAL in both directions before
     * the side is removed. The relation is not read back; whether the game's AI honours it for every gang is
     * unverified in game. */
    int32_t(KEROSENE_CALL* partner_side_relation)(void* ctx, uint32_t side, KeroHandle partner, int32_t side_to_partner,
                                                  int32_t partner_to_side);
    /* ped_indoors (fork ABI 1.21, minor 21): appended after partner_side_relation. ANY FIBER; read-only; no writes,
     * no tracking, no order: tells the addon whether one ped is indoors. Three-valued and honest: INSIDE, OUTSIDE or
     * UNKNOWN. Evidence, in order: (1) the interior natives for THIS ped (GET_INTERIOR_FROM_ENTITY, IS_VALID_INTERIOR
     * when id > 0, GET_ROOM_KEY_FROM_ENTITY, IS_INTERIOR_SCENE; guarded per call; 2 of 3 positive votes = natives
     * say inside, otherwise natives say outside); (2) a roof-overhead test: the ground probe from z=1000 above the ped
     * (guarded GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD, a non-latching read: a fault fails only this call, no shape test): a
     * surface more than 2.5 m above the ped = roof overhead. A native vote of inside = INSIDE; otherwise roof
     * overhead = INSIDE (this also catches buildings reporting no interior id, but an awning, bridge, tunnel or tree
     * canopy also counts as a roof: a false "inside", never a false "outdoors"); otherwise a native vote of outside
     * = OUTSIDE; otherwise roof clear = OUTSIDE; otherwise UNKNOWN. Cost per call: at most 3 interior natives (the
     * valid-interior call only when the id is above 0) plus 1 ground probe; no shape test, no ped_info. A fault in
     * a non-player read (interior native or ground probe) is caught and answered KEROSENE_OK with state UNKNOWN
     * and evidence containing KEROSENE_INDOOR_EV_FAULT, never outdoors. No probe here latches a fault: it never
     * calls nativeFaulted, so neither the interior natives nor the ground probe are switched off for the player's
     * search or anyone else; the player-only indoor validation state is untouched. UNSUPPORTED when none of those
     * probes is usable (out zeroed with size). After argument validation *out is zeroed (size filled) before
     * anything else, so it is zeroed on every error too (including BAD_HANDLE). Returns KEROSENE_OK with a state
     * (maybe UNKNOWN; a fault included, with EV_FAULT); KEROSENE_BAD_ARG (null out, or non-zero size smaller than
     * the struct; nothing written); KEROSENE_BAD_HANDLE (not a ped, or gone; out zeroed); KEROSENE_NOT_ACTIVE;
     * KEROSENE_UNSUPPORTED (no probe usable; out zeroed). */
    int32_t(KEROSENE_CALL* ped_indoors)(void* ctx, KeroHandle ped, KeroPedIndoorsV1* out);
    /* world_object_scan (fork ABI 1.22, minor 22): appended after ped_indoors. UI fiber only. Finds object props
     * whose model key is in `model_keys` within `radius` metres of `at` (all-zero `at`: the player's position),
     * nearest first. `radius` must be > 0 and <= 80; `model_keys` non-null; `model_count` 1..64; every key nonzero;
     * `count` non-null; `out` non-null when `capacity` > 0 (0 asks for the total only). `*count` is the total number
     * of matches even beyond `capacity`; up to `capacity` entries are written, each with size = sizeof(KeroObjectInfoV1),
     * flags (KEROSENE_OBJECT_FLAG_HANDLE when a live entity handle was resolved, KEROSENE_OBJECT_FLAG_BROKEN when
     * HAS_OBJECT_BEEN_BROKEN), model_key, handle, pos, distance, object_id (pool entity id when known, else 0) and
     * reserved = 0. The camera model keys must come from the addon. The main scan reads the 1.0.2.1 object pool
     * (guarded, with the model-info routine signature checked first; disabled for this session on a fault or
     * mismatch); when the pool layout is unusable, script-handled objects from the world list are tried as a
     * fallback. `*count` is 0 on every error. Returns KEROSENE_OK; KEROSENE_BAD_ARG; KEROSENE_UNSUPPORTED (pool
     * layout/signature unavailable and no fallback; also after a pool fault); KEROSENE_NOT_ACTIVE; KEROSENE_ERROR
     * (no player for the all-zero `at`). */
    int32_t(KEROSENE_CALL* world_object_scan)(void* ctx, KeroVec3 at, float radius, const uint64_t* model_keys,
                                              uint32_t model_count, KeroObjectInfoV1* out, uint32_t capacity,
                                              uint32_t* count);
    /* world_object_break (fork ABI 1.22, minor 22): appended after world_object_scan. UI fiber only. Takes out one
     * object prop found by world_object_scan, as one living ped `by_ped`: fires one visual shot toward the object
     * centre with the ped's held weapon when it has one (failure is not fatal), then sets it targettable, sets its
     * health to 0 with `by_ped` as the source and deletes it (all guarded). `object` must be non-null, with
     * `size` 0 or at least sizeof(KeroObjectInfoV1), a nonzero `model_key`, a finite `pos`; `by_ped` must exist, be
     * a ped and not be dead, else KEROSENE_BAD_HANDLE (any living ped is accepted). The live entity is the stored
     * handle when flags has HANDLE and it still exists, is an object of that model and is within about 3 m of
     * `pos`; otherwise the pool object is found again by object_id/model/pos (about 2 m) and its handle resolved
     * with GET_CLOSEST_OBJECT_OF_TYPE. Returns KEROSENE_OK when the object was broken, deleted or is already gone;
     * KEROSENE_BAD_ARG (bad arguments); KEROSENE_BAD_HANDLE (by_ped); KEROSENE_NOT_FOUND (no object found at that
     * place); KEROSENE_NOT_ACTIVE; KEROSENE_ERROR (still present, or a native unavailable/faulted). Unverified in
     * game. */
    int32_t(KEROSENE_CALL* world_object_break)(void* ctx, const KeroObjectInfoV1* object, KeroHandle by_ped);
} KeroseneApiV1;

typedef int32_t(KEROSENE_CALL* KeroseneAddonInfoFn)(KeroseneAddonInfoV1* out);
typedef int32_t(KEROSENE_CALL* KeroseneAddonInitFn)(const KeroseneApiV1* api);
typedef void(KEROSENE_CALL* KeroseneAddonShutdownFn)(void);

#ifdef __cplusplus
}
#endif
#endif
