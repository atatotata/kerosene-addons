/* Kerosene addon API, version 1.3 (Kerosene 0.13.5 and later; 1.2: 0.12.1 and later; 1.0 and 1.1: 0.10.0 and later). See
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
 * An addon exports kerosene_addon_info and kerosene_addon_init (required) and kerosene_addon_shutdown (optional).
 * Everything runs on Kerosene's UI fiber: return quickly and never wait. Use post_job for work that must wait. */
/* This fork (ABI 1.21, minor 21) keeps all upstream 1.2 and 1.3 fields first, then appends the World API after
 * addon_info: everything from player_pos down (ABI 1.7 appends Body Shape and Remembered Takeover after
 * world_timers_reset; 1.8 appends body_shape_copy_* after takeover_resume_now; 1.9 appends world_ped_limit after
 * body_shape_copy_clear; 1.10 appends the model-catalog body copy calls body_shape_model_count,
 * body_shape_model_info and body_shape_copy_from_model after world_ped_limit; 1.11 appends wanted_state_get after
 * body_shape_copy_from_model; 1.12 appends spawn_vehicle_crew_model, spawn_air_crew_model and spawn_boat_crew_model
 * after wanted_state_get; 1.13 appends peds_near_wide after spawn_boat_crew_model; 1.14 appends ped_targets_player
 * after peds_near_wide; 1.15 appends ped_clear_tasks, player_ped, ped_hurt_by_player, player_side_relation_ex and
 * ped_forget_player after ped_targets_player; 1.16 appends freecam_pos after ped_forget_player; 1.17 appends
 * ped_vehicle_combat after freecam_pos; 1.18 appends heat_area_get after ped_vehicle_combat; 1.19 appends
 * ped_remove_weapon_wait after heat_area_get; 1.20 adds no field or table entry: it is the indoor floor placement
 * behaviour behind KEROSENE_SPAWN_AVOID_ROOF and the new KEROSENE_SPAWN_NO_STREET_FALLBACK flag bit, which older
 * hosts ignore; 1.21 appends partner_side_relation after ped_remove_weapon_wait, then ped_indoors, a read-only
 * any-fiber indoor read for any ped). Check KEROSENE_API_HAS(api, field)
 * before using it; an upstream
 * 0.14.2-alpha host has the shorter official table (minor 3) and the check is false there. */
#ifndef KEROSENE_ADDON_H
#define KEROSENE_ADDON_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The API table only grows within a major version; check api->size before using newer fields. */
#define KEROSENE_ADDON_ABI_MAJOR 1u
#define KEROSENE_ADDON_ABI_MINOR 21u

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
    KEROSENE_DUPLICATE_ID = 6,  /* another addon already uses this id */
    KEROSENE_LIMIT = 7,  /* a size or count limit was reached */
    KEROSENE_NOT_ACTIVE = 8,  /* the addon is off, faulted or going away */
    KEROSENE_NOT_IN_JOB = 9,  /* (ABI 1.2) the call must be made from inside one of your own post_job jobs */
    KEROSENE_NOT_FOUND = 10,  /* (ABI 1.3) no such service or addon (or it isn't running) */
    KEROSENE_WRONG_FIBER = KEROSENE_NOT_IN_JOB,  /* World API spelling of the same code */
    KEROSENE_UNSUPPORTED = 11  /* this game build or call can't do it (e.g. ped_ammo_get on a ped that isn't tracked) */
};

/* Why kerosene_addon_init is being called (api->init_reason). */
enum {
    KEROSENE_INIT_FIRST_START = 0,
    KEROSENE_INIT_KEROSENE_RELOAD = 1,   /* reserved: not sent yet */
    KEROSENE_INIT_OWNERSHIP_CHANGE = 2,  /* reserved: not sent yet */
    KEROSENE_INIT_REENABLED = 3,         /* the user switched the addon (or all addons) back on */
    KEROSENE_INIT_DEPENDENCY = 4         /* (ABI 1.3) started again: an addon it requires stopped and is back */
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
    KEROSENE_EVENT_VEHICLE_EXITED = 13,       /* data: KeroVehicleEventV1: the one they left (entity 0 if Kerosene didn't see them get in) */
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
    KEROSENE_EVENT_SERVICE_REMOVED = 23       /* data: KeroServiceEventV1: ... and can't any more */
};
/* KEROSENE_ENTITY_OBJECT (ABI 1.2) is for model_kind and spawn_object only: KEROSENE_EVENT_ENTITY_SPAWNED is never sent for an object. */
enum { KEROSENE_ENTITY_PED = 0, KEROSENE_ENTITY_VEHICLE = 1, KEROSENE_ENTITY_OBJECT = 2 };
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
 * the plugin reload that starts the new version stops this one (your kerosene_addon_shutdown runs first). */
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
 * and that Kerosene checks against kerosene_addon_info. Put this once in one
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
 * At the end (a plugin reload) addons stop in the reverse order they started. */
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

/* Draw the widget: only here do the draw_* calls draw (anywhere else they do nothing). Return quickly. */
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
    KEROSENE_TEXT_SHADOW = 16,     /* a soft drop shadow */
    KEROSENE_TEXT_OUTLINE = 32,    /* an outline all round (reads on any background) */
    KEROSENE_TEXT_WRAP = 64,       /* KeroTextStyleV1.max_width: broken into lines that fit */
    KEROSENE_TEXT_ELLIPSIS = 128   /* KeroTextStyleV1.max_width: cut to fit, with "..." */
};

/* Fonts. The first six are Windows' (any language); the two Pricedown ones are Kerosene's heading font (Latin letters,
 * drawn in their own colours: the colour's alpha still fades them). font_load adds your own. */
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
    float line_height;        /* WRAP: line to line, times font_size (0: 1.25) */
    uint32_t effect_color;    /* SHADOW / OUTLINE colour (0: black, as see-through as the text) */
    float effect_size;        /* units: the shadow's offset or the outline's width (0: font_size / 14, at least 1) */
    float letter_spacing;     /* units between letters: Pricedown and font_load fonts */
} KeroTextStyleV1;
/* A style with everything else at its default, for C and C++: KeroTextStyleV1 s = KEROSENE_TEXT_STYLE(32, 0xFFFFFFFF); */
#define KEROSENE_TEXT_STYLE(font_size_, color_) {sizeof(KeroTextStyleV1), KEROSENE_FONT_DEFAULT, (font_size_), (color_), 0, 0, 0, 0, 0, 0, 0}

/* draw_box: a panel in one call. Every field but size may be 0 (nothing of that part). */
typedef struct KeroBoxStyleV1 {
    uint32_t size;            /* sizeof(KeroBoxStyleV1) */
    uint32_t fill;            /* the inside (0: none) */
    uint32_t fill_to;         /* not 0: a gradient from fill to fill_to */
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
 * way. A pad combo is two of them: the first held, the second pressed (RB + d-pad left opens Kerosene's menu). */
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
    uint32_t connected;       /* 1 when a pad is read (and the game's window is in front) */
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

/* ---- World API (fork extension; this fork ABI 1.6, minor 6; official 1.2 and 1.3 fields come first) --------- */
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

    /* Change an item after creation. item_remove hides it; handles are never reused. */
    int32_t(KEROSENE_CALL* item_set_label)(void* ctx, KeroItem item, const char* label);
    int32_t(KEROSENE_CALL* item_set_badge)(void* ctx, KeroItem item, int32_t badge);
    int32_t(KEROSENE_CALL* item_set_toggle)(void* ctx, KeroItem item, int32_t value);
    int32_t(KEROSENE_CALL* item_set_int)(void* ctx, KeroItem item, int32_t value);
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
     * NULL: "Other"). For vehicles and peds `name` is the model name and `key` its 64-bit key (0: Kerosene hashes the name);
     * for scenarios `name` is the label and `key` the hash (0: Kerosene hashes the label). The same entries can be put in
     * vehicles.txt, peds.txt and scenarios.txt in your data folder. They are removed when your addon stops. */
    int32_t(KEROSENE_CALL* add_data)(void* ctx, int32_t kind, const char* category, const char* name, uint64_t key);

    /* A place for Teleport > Locations. x, y, z are game coordinates (z 0: find the ground). region and district may be NULL;
     * category is shown as "<your name>: <category>". The same can be a locations.txt in your data folder (Kerosene's
     * format: id|x|y|z|region|district|category|flags|name|area). A themes folder in your data folder adds themes to
     * Settings > Appearance > Accent Color, named "<your name>: <theme name>". */
    int32_t(KEROSENE_CALL* add_location)(void* ctx, const char* name, float x, float y, float z, const char* region, const char* district, const char* category);

    /* A heading on a page: shown as "---- label ----". An empty label gives a plain separator line. */
    KeroItem(KEROSENE_CALL* add_header)(void* ctx, KeroMenu menu, const char* label);

    /* A row that shows `initial` on the right; selecting it opens a text prompt (`prompt`, or the label when NULL) and, once
     * the user confirms, fn(user, text) is called with up to KEROSENE_MAX_TEXT characters. Cancelling does nothing.
     * item_set_text changes the shown text (fn is not called). */
    KeroItem(KEROSENE_CALL* add_text_input)(void* ctx, KeroMenu menu, const char* label, const char* description, const char* prompt,
                                            const char* initial, KeroStringFn fn, void* user);
    int32_t(KEROSENE_CALL* item_set_text)(void* ctx, KeroItem item, const char* text);

    /* Keep the value of a toggle, number, list or text item between sessions (call it right after creating the item).
     * Kerosene stores it in values.ini in your data folder under "<page title>/<label>", so give saved items a label that is
     * unique on their page and don't rename them. If a value was saved, it replaces the one you created the item with,
     * and your callback is called with it on the next tick (not inside init). The user can turn this off in Addon Settings. */
    int32_t(KEROSENE_CALL* item_set_saved)(void* ctx, KeroItem item, int32_t saved);

    /* Spawning (ABI 1.2, Kyuhl's pull request #102): check KEROSENE_API_HAS(api, spawn_vehicle) first.
     * Creates a vehicle or ped the way Kerosene's own Vehicle and Ped Spawners do (the model is loaded, made, retried once,
     * released): model_key is the 64-bit model key (model_key() gives it for a name), x, y, z game coordinates, heading in
     * radians (GTA VI's unit; facing heading h, ahead is (-sin h, cos h)). The entity is a mission entity (it doesn't
     * despawn), counts as Kerosene's (World > Clear Area removes it) and is yours: delete it with delete_spawned.
     * On KEROSENE_OK out_handle gets the game's 16-byte entity reference {a, b}, as in KeroEntitySpawnedV1; on any other
     * result it is zeroed.
     * Only from inside a job you posted with post_job: creating waits frames on the worker fiber, and the call returns
     * once the entity exists (or with KEROSENE_ERROR when the game won't make it). Anywhere else: KEROSENE_NOT_IN_JOB,
     * nothing done. KEROSENE_BAD_ARG: no out_handle, a coordinate that isn't a number, or a key that isn't a model of that
     * kind in this game build. KEROSENE_LIMIT: you already have Max Spawned Entities alive (Addon Settings > Limits).
     * Other addons get KEROSENE_EVENT_ENTITY_SPAWNED for a vehicle or ped; the addon that called is not told (it has the handle). */
    int32_t(KEROSENE_CALL* spawn_vehicle)(void* ctx, uint64_t model_key, float x, float y, float z, float heading, uint64_t out_handle[2]);
    int32_t(KEROSENE_CALL* spawn_ped)(void* ctx, uint64_t model_key, float x, float y, float z, float heading, uint64_t out_handle[2]);
    /* The same for an object (a prop, the create behind Spawn by Hash and the Spooner), placed exactly at x, y, z. */
    int32_t(KEROSENE_CALL* spawn_object)(void* ctx, uint64_t model_key, float x, float y, float z, float heading, uint64_t out_handle[2]);

    /* Deletes an entity your spawn calls made (from anywhere: no job needed). KEROSENE_OK when it is gone (or already was),
     * KEROSENE_BAD_HANDLE when it isn't one of yours, KEROSENE_ERROR when the game kept it. */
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
     * KEROSENE_ERROR when it has never heard of it (not listed, not installed by it, or the Workshop is off). From anywhere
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
     * Kerosene's own Pricedown (Kerosene\pricedown, made by tools\make_pricedown_glyphs.py). Glyphs are drawn in their
     * own colours. 0 when the folder has no usable font. */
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
     * Kerosene's own text box is open (the keys are its), or while the game's window isn't in front. ----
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
     * service sent back ("null" if none or on an error), valid until you call again or this callback returns: copy what you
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
} KeroseneApiV1;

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


typedef int32_t(KEROSENE_CALL* KeroseneAddonInfoFn)(KeroseneAddonInfoV1* out);
typedef int32_t(KEROSENE_CALL* KeroseneAddonInitFn)(const KeroseneApiV1* api);
typedef void(KEROSENE_CALL* KeroseneAddonShutdownFn)(void);

#ifdef __cplusplus
}
#endif
#endif
