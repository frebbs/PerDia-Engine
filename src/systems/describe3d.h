/* =============================================================================
 * systems/describe3d.h: the descriptions (core/describe.h) of the 3D world
 * toolset's own structs, so a game that holds them describes none of them
 *
 * A game whose World holds the engine's pools (the walkers, doors, pickups,
 * barrels, lamps, switches, lifts, areas, links, a walking map, a player's
 * body) names them in its own description with one line each, and the
 * engine's description of the pool, its slots and its events comes with it:
 *
 *     DESC_STRUCT(World, walkers, Walkers3, &desc_walkers3),
 *
 * What each leaves out, and why (core/describe.h's flags):
 *   - a pool's configs (Walkers3.kinds, Doors3.cfg ...) are DESC_SETUP:
 *     hashed, but dumped only when asked for by name;
 *   - a walking map's columns and nodes, its search's working rows and its
 *     own queue are DESC_CACHE: made from the level and the doors (which are
 *     described) and from the walkers' questions, so a dump or a print of
 *     them would add megabytes and say nothing new. Its sizes, its counts,
 *     its build's progress and its search's targets and budget are described:
 *     two runs whose searches went differently show it there.
 * Every element type is offered too (desc_walker3 for one walker's slot).
 *
 * Ownership: static const tables, made at compile time.
 *
 * Example (from halls/game/world_desc.c):
 *     DESC_STRUCT(World, doors, Doors3, &desc_doors3),
 *     DESC_STRUCT(World, pickups, Pickups3, &desc_pickups3),
 * ============================================================================= */
#pragma once

#include "core/describe.h"

extern const DescType desc_color;          /* render/renderer.h: Color */
extern const DescType desc_plane3;         /* physics/brush3d.h: Plane3 */
extern const DescType desc_brush3;         /* physics/brush3d.h: Brush3 (its planes and bevels counted) */
extern const DescType desc_mover3;         /* physics/mover3d.h: Mover3 */
extern const DescType desc_pmove_tuning;   /* physics/pmove3d.h: PmoveTuning */
extern const DescType desc_pmove_body;     /* physics/pmove3d.h: PmoveBody */
extern const DescType desc_door3;          /* systems/doors3d.h: one door */
extern const DescType desc_doors3;         /* ... the pool */
extern const DescType desc_pickup3;        /* systems/pickups3d.h */
extern const DescType desc_pickups3;
extern const DescType desc_barrel3;        /* systems/hazards3d.h */
extern const DescType desc_hazards3;
extern const DescType desc_lamp3;          /* systems/lamps3d.h */
extern const DescType desc_lamps3;
extern const DescType desc_switch3;        /* systems/switches3d.h */
extern const DescType desc_switches3;
extern const DescType desc_lift3;          /* systems/lifts3d.h */
extern const DescType desc_lifts3;
extern const DescType desc_area3;          /* systems/areas3d.h */
extern const DescType desc_areas3;
extern const DescType desc_link3;          /* systems/links3d.h */
extern const DescType desc_links3;
extern const DescType desc_walker3_config; /* systems/walker3d.h */
extern const DescType desc_walker3;
extern const DescType desc_walkers3;
extern const DescType desc_nav3d;          /* systems/nav3d.h (the map's arrays as caches: see above) */
extern const DescType desc_blocklight3_config; /* physics/blocklight3d.h: a block light's config */
extern const DescType desc_blocklight3;   /* ... its header (the light summed up in its hash: systems/describe3d_blocklight.c) */
extern const DescType desc_block3_config;  /* physics/block3d.h: a block grid's config */
extern const DescType desc_block3_grid;    /* ... its header (the cells summed up in its hash: systems/describe3d_blocks.c) */
extern const DescType desc_block3_face_look;   /* physics/block3d_kinds.h: the look of some of a kind's faces */
extern const DescType desc_block3_look;    /* physics/block3d_kinds.h */
extern const DescType desc_block3_kind;
/* The day clock and the spawner (systems/describe3d_day.c): */
extern const DescType desc_day_clock;      /* systems/dayclock.h */
extern const DescType desc_spawn3_rule;    /* systems/spawn3d.h: one rule */
extern const DescType desc_spawn3_thing;   /* ... one thing of its pool */
extern const DescType desc_spawn3;         /* ... the spawner (its numbers and rules DESC_SETUP) */
extern const DescType desc_block3_stream_point;   /* physics/block3d_stream.h: a point the rings follow */
extern const DescType desc_block3_stream_state;   /* ... the streamer's World state (systems/describe3d_stream.c) */
