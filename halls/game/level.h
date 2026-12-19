/* =============================================================================
 * game/level.h: the halls, a level made of brushes, and what stands in it
 *
 * One fixed level, built in code (level_build): an ENTRY HALL with a
 * CLOSET behind a door its switch opens, a STORE ROOM behind a plain door
 * with a side ALCOVE, and a COURTYARD under the sky behind a door locked
 * with the red key (which lies in the alcove), with a LOOKOUT a lift goes
 * up to. Its
 * walls, floors and ceilings are convex BRUSHES (physics/brush3d.h); what
 * stands in it (the player's spawn, the key, pickups, barrels, walkers,
 * trees, crates, lamps...) is a list of THINGS the World and the drawing
 * read. What RESPONDS (the lights, the switch, the lift, the areas and the
 * links between them) is the level's text, data/halls.level, baked into
 * the program and read by game/level_text.c. Things that block bodies (a trunk, a crate, a rock, a post) also
 * get an invisible CLIP brush, so the player, the walkers and the walking
 * map (systems/nav3d.h) all go round them.
 *
 * The level is part of the rules: the same build every time, no
 * randomness (a prop's shape comes from its seed, written here).
 * Ownership: plain fixed arrays inside the World; nothing to free.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "audio/sound3d.h"    /* AudioRoomZone: the rooms' reverb */
#include "physics/brush3d.h"
#include "render/renderer.h"   /* Color */
#include "render3d/math3d.h"
#include "systems/doors3d.h"

enum { LEVEL_MAX_BRUSHES = 128, LEVEL_MAX_THINGS = 96, LEVEL_MAX_ROUTE = 16, LEVEL_MAX_ZONES = 4 };

/* What a brush is made of: how it is drawn (game/world_draw.c). */
typedef enum Material {
    MAT_FLOOR,       /* the rooms' floors: plates with a grating */
    MAT_WALL,        /* the rooms' walls: panels */
    MAT_CEILING,
    MAT_GROUND,      /* the courtyard's sand */
    MAT_STONE,       /* the courtyard's walls */
    MAT_TRIM,        /* lintels and edges: hull plating */
    MAT_CLIP,        /* invisible: the solid round a prop */
    MAT_DOOR,        /* a door's slab (systems/doors3d.h: drawn as props3_door) */
    MAT_LIFT,        /* a lift's platform (systems/lifts3d.h: drawn as props3_platform) */
    MAT_COUNT
} Material;

typedef enum ThingType {
    THING_KEY,              /* the red keycard */
    THING_HEALTH,
    THING_AMMO,
    THING_BARREL,           /* kind 0 plain, 1 hazard */
    THING_WALKER,           /* kind 0 a shambler (humanoid), 1 a hound (quadruped) */
    THING_TREE,             /* kind: a Props3TreeKind */
    THING_BUSH,
    THING_GRASS,
    THING_MUSHROOM,
    THING_ROCK,
    THING_CRATE,
    THING_LAMP,
    THING_PILLAR,
    THING_PANEL,            /* a wall panel standing against a wall, facing its yaw */
    THING_ARCH,
} ThingType;

typedef struct LevelThing {
    ThingType type;
    Vec3      pos;          /* its foot */
    float     yaw;          /* the way it faces */
    float     size;         /* metres (a tree's height, a rock's size); 0: the default */
    int       kind;         /* see ThingType */
    Uint32    seed;         /* its shape */
} LevelThing;

typedef struct Level {
    Brush3     brushes[LEVEL_MAX_BRUSHES];
    int        brush_count;
    LevelThing things[LEVEL_MAX_THINGS];
    int        thing_count;
    Vec3       spawn;
    float      spawn_yaw;
    Vec3       exit_lo, exit_hi;          /* the exit pad: standing on it ends the level */
    Vec3       route[LEVEL_MAX_ROUTE];    /* the demo bot's way through (feet) */
    int        route_count;
    AudioRoomZone zones[LEVEL_MAX_ZONES];  /* how the rooms sound (reverb); the courtyard is LEVEL_OUTSIDE_ROOM */
    int        zone_count;
    int        dropped;                   /* brushes, things or zones refused (full): should stay 0 */
} Level;

/* How the courtyard sounds: open to the sky, a short faint tail off its
 * walls. Where no zone of the level is. */
extern const AudioRoom LEVEL_OUTSIDE_ROOM;

/* The key colour of the locked door (systems/doors3d.h's key 1). */
enum { LEVEL_RED_KEY = 1 };

/* The doors in the order level_build adds them (the level text names them). */
enum { LEVEL_HALL_DOOR, LEVEL_RED_DOOR, LEVEL_CLOSET_DOOR };

/* Builds the halls into 'l' and their doors into 'doors' (emptied first). */
void level_build(Level *l, Doors3 *doors);

/* Sweeps a box (centre start..end, half size) through the level's brushes only. */
void level_trace_brushes(const Level *l, Vec3 start, Vec3 end, Vec3 half, Trace3 *t);

/* The floors under (x, z): the tops of walkable brushes there (systems/nav3d.h's question). */
int level_floors(const Level *l, float x, float z, float min_normal_y, float *tops, int max);

/* The colour of a key, for its door, its card and the HUD. */
Color level_key_color(int key);
