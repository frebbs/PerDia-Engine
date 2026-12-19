/* =============================================================================
 * game/world_desc.c: the halls' World described field by field
 * (core/describe.h), for its dumps, its "why" and its fingerprint
 *
 * Named in game/game_info.h as GAME_WORLD_DESC. The engine's parts the World
 * holds (the walkers, doors, pickups, barrels, the walking map, the level's
 * living parts, a body) describe themselves (systems/describe3d.h): each is
 * one line here. The halls' own structs follow, each in the order it is
 * declared in game/world.h and game/level.h, so a field added there and not
 * here is found by the halls.world_open test (desc_check) and by
 * tools/check_describe.py (engine.describe_names).
 *
 * Left out of the default dump (core/dump.h), still in the fingerprint: the
 * level, its brushes and things, set up by world_start and never changed
 * (DESC_SETUP: "--part level" shows it). The walking map's arrays are
 * caches (systems/describe3d.h).
 * ============================================================================= */
#include "core/describe.h"

#include "core/world_open.h"     /* desc_event_queue */
#include "systems/describe3d.h"
#include "game/game_info.h"      /* halls_world_desc, declared for the engine */
#include "game/world.h"

/* ---- Names ------------------------------------------------------------------------- */

static const char *const PHASE_NAMES[] = { "PHASE_PLAYING", "PHASE_WAVE_CLEAR", "PHASE_GAME_OVER" };
_Static_assert(sizeof PHASE_NAMES / sizeof PHASE_NAMES[0] == PHASE_GAME_OVER + 1, "a name for every WorldPhase");
static const DescNames PHASES = DESC_NAMES(PHASE_NAMES);

static const char *const SHIP_NAMES[] = { "SHIP_BALANCED", "SHIP_FAST", "SHIP_HEAVY" };
_Static_assert(sizeof SHIP_NAMES / sizeof SHIP_NAMES[0] == SHIP_COUNT, "a name for every ShipType");
static const DescNames SHIPS = DESC_NAMES(SHIP_NAMES);

static const char *const MESSAGE_NAMES[] = { "MSG_NONE", "MSG_NEED_KEY", "MSG_GOT_KEY", "MSG_EXIT" };
_Static_assert(sizeof MESSAGE_NAMES / sizeof MESSAGE_NAMES[0] == MSG_EXIT + 1, "a name for every HallsMessage");
static const DescNames MESSAGES = DESC_NAMES(MESSAGE_NAMES);

static const char *const IMPACT_NAMES[] = { "IMPACT_SURFACE", "IMPACT_WALKER" };
_Static_assert(sizeof IMPACT_NAMES / sizeof IMPACT_NAMES[0] == IMPACT_WALKER + 1, "a name for every ImpactKind");
static const DescNames IMPACTS = DESC_NAMES(IMPACT_NAMES);

static const char *const THING_NAMES[] = {
    "THING_KEY", "THING_HEALTH", "THING_AMMO", "THING_BARREL", "THING_WALKER", "THING_TREE", "THING_BUSH", "THING_GRASS",
    "THING_MUSHROOM", "THING_ROCK", "THING_CRATE", "THING_LAMP", "THING_PILLAR", "THING_PANEL", "THING_ARCH",
};
_Static_assert(sizeof THING_NAMES / sizeof THING_NAMES[0] == THING_ARCH + 1, "a name for every ThingType");
static const DescNames THINGS = DESC_NAMES(THING_NAMES);

/* ---- The level --------------------------------------------------------------------- */

static const DescField THING_FIELDS[] = {
    DESC_ENUM(LevelThing, type, &THINGS),
    DESC_FIELD(LevelThing, pos),
    DESC_FIELD(LevelThing, yaw),
    DESC_FIELD(LevelThing, size),
    DESC_FIELD(LevelThing, kind),
    DESC_FIELD(LevelThing, seed),
};
static const DescType DESC_THING = DESC_TYPE(LevelThing, THING_FIELDS);

static const DescField ROOM_FIELDS[] = {
    DESC_FIELD(AudioRoom, wet), DESC_FIELD(AudioRoom, decay), DESC_FIELD(AudioRoom, damp),
};
static const DescType DESC_ROOM = DESC_TYPE(AudioRoom, ROOM_FIELDS);

static const DescField ZONE_FIELDS[] = {
    DESC_FIELD(AudioRoomZone, lo),
    DESC_FIELD(AudioRoomZone, hi),
    DESC_STRUCT(AudioRoomZone, room, AudioRoom, &DESC_ROOM),
};
static const DescType DESC_ZONE = DESC_TYPE(AudioRoomZone, ZONE_FIELDS);

static const DescField LEVEL_FIELDS[] = {
    DESC_STRUCTS_COUNTED(Level, brushes, Brush3, &desc_brush3, brush_count),
    DESC_FIELD(Level, brush_count),
    DESC_STRUCTS_COUNTED(Level, things, LevelThing, &DESC_THING, thing_count),
    DESC_FIELD(Level, thing_count),
    DESC_FIELD(Level, spawn),
    DESC_FIELD(Level, spawn_yaw),
    DESC_FIELD(Level, exit_lo),
    DESC_FIELD(Level, exit_hi),
    DESC_ARRAY_COUNTED(Level, route, route_count),
    DESC_FIELD(Level, route_count),
    DESC_STRUCTS_COUNTED(Level, zones, AudioRoomZone, &DESC_ZONE, zone_count),
    DESC_FIELD(Level, zone_count),
    DESC_FIELD(Level, dropped),
};
static const DescType DESC_LEVEL = DESC_TYPE(Level, LEVEL_FIELDS);

/* ---- The World --------------------------------------------------------------------- */

static const DescField SETUP_FIELDS[] = {
    DESC_ENUM(GameSetup, mode, &desc_game_modes),
    DESC_ENUM(GameSetup, difficulty, &desc_difficulties),
    DESC_FIELD(GameSetup, seed),
    DESC_FIELD(GameSetup, infinite_lives),
    DESC_FIELD(GameSetup, demo),
    DESC_FIELD(GameSetup, speed_percent),
    DESC_ENUM(GameSetup, ship, &SHIPS),
    DESC_FIELD(GameSetup, cheat_ship),
};
static const DescType DESC_SETUP_TYPE = DESC_TYPE(GameSetup, SETUP_FIELDS);

static const DescField FLASH_FIELDS[] = {
    DESC_FIELD(BlastFlash, active), DESC_FIELD(BlastFlash, pos), DESC_FIELD(BlastFlash, radius), DESC_FIELD(BlastFlash, age),
};
static const DescType DESC_FLASH = DESC_TYPE(BlastFlash, FLASH_FIELDS);

static const DescField IMPACT_FIELDS[] = {
    DESC_FIELD(ShotImpact, active),
    DESC_ENUM(ShotImpact, kind, &IMPACTS),
    DESC_FIELD(ShotImpact, pos),
    DESC_FIELD(ShotImpact, dir),
    DESC_FIELD(ShotImpact, tick),
};
static const DescType DESC_IMPACT = DESC_TYPE(ShotImpact, IMPACT_FIELDS);

static const DescField PLAYER_FIELDS[] = {
    DESC_STRUCT(Player, body, PmoveBody, &desc_pmove_body),
    DESC_FIELD(Player, health),
    DESC_FIELD(Player, ammo),
    DESC_FLAGS(Player, keys, NULL),
    DESC_FIELD(Player, fire_cooldown),
    DESC_FIELD(Player, alive),
    DESC_FIELD(Player, dead_time),
    DESC_FIELD(Player, hurt_flash),
    DESC_FIELD(Player, pickup_flash),
};
static const DescType DESC_PLAYER = DESC_TYPE(Player, PLAYER_FIELDS);

static const DescField WORLD_FIELDS[] = {
    DESC_STRUCT(World, setup, GameSetup, &DESC_SETUP_TYPE),
    DESC_ENUM(World, mode, &desc_game_modes),
    DESC_ENUM(World, difficulty, &desc_difficulties),
    DESC_ENUM(World, ship, &SHIPS),
    DESC_FIELD(World, seed),
    DESC_STRUCT(World, rng, Rng, &desc_rng),
    DESC_ENUM(World, phase, &PHASES),
    DESC_FIELD(World, phase_time),
    DESC_FIELD(World, time),
    DESC_FIELD(World, ticks),
    DESC_FIELD(World, wave),
    DESC_FIELD(World, score),
    DESC_FIELD(World, lives),
    DESC_FIELD(World, hi_score),
    DESC_FIELD(World, next_extra_life),
    DESC_FIELD(World, wave_life_lost),
    DESC_FIELD(World, wave_misses),
    DESC_FIELD(World, kills),
    DESC_FIELD(World, cheated),
    DESC_FIELD(World, cheat_infinite_lives),
    DESC_FIELD(World, cheat_immortal),
    DESC_FIELD(World, demo),
    DESC_FIELD(World, speed_percent),
    DESC_FIELD(World, shake_strength),
    DESC_STRUCT(World, shake, Shake, &desc_shake),
    DESC_STRUCT(World, player, Player, &DESC_PLAYER),
    DESC_STRUCT_F(World, level, Level, &DESC_LEVEL, DESC_SETUP),
    DESC_STRUCT(World, doors, Doors3, &desc_doors3),
    DESC_STRUCT(World, pickups, Pickups3, &desc_pickups3),
    DESC_STRUCT(World, hazards, Hazards3, &desc_hazards3),
    DESC_STRUCT(World, walkers, Walkers3, &desc_walkers3),
    DESC_STRUCT(World, nav, Nav3d, &desc_nav3d),
    DESC_STRUCT(World, lamps, Lamps3, &desc_lamps3),
    DESC_STRUCT(World, switches, Switches3, &desc_switches3),
    DESC_STRUCT(World, lifts, Lifts3, &desc_lifts3),
    DESC_STRUCT(World, areas, Areas3, &desc_areas3),
    DESC_STRUCT(World, links, Links3, &desc_links3),
    DESC_FIELD(World, carry),
    DESC_STRUCT_F(World, move, PmoveTuning, &desc_pmove_tuning, DESC_SETUP),
    DESC_ENUM(World, message, &MESSAGES),
    DESC_FIELD(World, message_age),
    DESC_FIELD(World, shot_from),
    DESC_FIELD(World, shot_to),
    DESC_FIELD(World, shot_age),
    DESC_FIELD(World, shot_tick),
    DESC_SLOTS(World, impacts, ShotImpact, &DESC_IMPACT, active),
    DESC_FIELD(World, next_impact),
    DESC_SLOTS(World, flashes, BlastFlash, &DESC_FLASH, active),
    DESC_FIELD(World, next_flash),
    DESC_STRUCT(World, events, EventQueue, &desc_event_queue),
};
const DescType halls_world_desc = DESC_TYPE(World, WORLD_FIELDS);
