/* =============================================================================
 * game/level.h: the room, a level made of brushes, and what stands in it
 *
 * One fixed room, built in code (level_build): a floor and four walls under
 * the open sky, with a pillar, two crates (a step and a stair) and a lamp
 * post standing in it. The floor and walls are convex BRUSHES
 * (physics/brush3d.h): boxes the player's body is swept through. A prop that
 * blocks the player also gets an invisible CLIP brush, so it is solid.
 *
 * The level is part of the rules: the same build every time, no randomness.
 * Ownership: plain fixed arrays inside the World; nothing to free.
 * ============================================================================= */
#pragma once

#include "physics/brush3d.h"
#include "render3d/math3d.h"

enum { LEVEL_MAX_BRUSHES = 16, LEVEL_MAX_THINGS = 8 };

/* What a brush is made of: how it is drawn (game/world_draw.c). */
typedef enum Material {
    MAT_FLOOR,
    MAT_WALL,
    MAT_CLIP,   /* invisible: the solid round a prop */
    MAT_COUNT
} Material;

typedef enum ThingType { THING_CRATE, THING_PILLAR, THING_LAMP } ThingType;

/* A prop: what it is, where its foot stands, and its size in metres (a crate's side). */
typedef struct LevelThing {
    ThingType type;
    Vec3      pos;
    float     size;
} LevelThing;

typedef struct Level {
    Brush3     brushes[LEVEL_MAX_BRUSHES];
    int        brush_count;
    LevelThing things[LEVEL_MAX_THINGS];
    int        thing_count;
    Vec3       spawn;        /* where the player starts (feet) */
    float      spawn_yaw;
    float      half;         /* the room reaches this far from the middle, x and z, metres */
} Level;

/* Builds the room into 'l' (emptied first). */
void level_build(Level *l);

/* Sweeps a box (centre start..end, half size) through the level's brushes (the World's trace). */
void level_trace(const Level *l, Vec3 start, Vec3 end, Vec3 half, Trace3 *t);
