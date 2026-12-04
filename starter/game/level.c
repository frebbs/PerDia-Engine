/* =============================================================================
 * game/level.c: the room, built in code (see level.h)
 *
 * Seen from above (x east, z north; metres), the room is 16 m square, its
 * walls 4 m tall, with no ceiling:
 *
 *     z  8  +----------------------+
 *           |   lamp               |
 *           |                      |
 *           |  pillar   crates     |
 *           |                      |
 *     z -8  +----------o-----------+      o = where the player starts
 *         x -8                    x 8
 * ============================================================================= */
#include "game/level.h"

#include <SDL3/SDL.h>

static const float HALF = 8.0f, WALL_H = 4.0f, WALL = 0.2f;

static void box(Level *l, Vec3 lo, Vec3 hi, Material m)
{
    if (l->brush_count >= LEVEL_MAX_BRUSHES) return;   /* full: refused (the tests count the brushes) */
    brush3_box(&l->brushes[l->brush_count++], lo, hi, (int)m);
}

/* A prop at (x, z) with an invisible square solid round its foot: 'half' wide, 'h' tall. */
static void solid_thing(Level *l, ThingType type, float x, float z, float size, float half, float h)
{
    if (l->thing_count >= LEVEL_MAX_THINGS) return;
    l->things[l->thing_count++] = (LevelThing){ type, vec3(x, 0.0f, z), size };
    box(l, vec3(x - half, 0.0f, z - half), vec3(x + half, h, z + half), MAT_CLIP);
}

void level_build(Level *l)
{
    SDL_memset(l, 0, sizeof *l);   /* sizeof *l: the whole Level, not the pointer */
    l->half = HALF;
    box(l, vec3(-HALF - 1, -1, -HALF - 1), vec3(HALF + 1, 0, HALF + 1), MAT_FLOOR);
    box(l, vec3(-HALF - WALL, 0, -HALF - WALL), vec3(-HALF, WALL_H, HALF + WALL), MAT_WALL);   /* west */
    box(l, vec3(HALF, 0, -HALF - WALL), vec3(HALF + WALL, WALL_H, HALF + WALL), MAT_WALL);     /* east */
    box(l, vec3(-HALF, 0, -HALF - WALL), vec3(HALF, WALL_H, -HALF), MAT_WALL);                  /* south */
    box(l, vec3(-HALF, 0, HALF), vec3(HALF, WALL_H, HALF + WALL), MAT_WALL);                    /* north */
    solid_thing(l, THING_PILLAR, -3.0f, -3.0f, 0.0f, 0.45f, WALL_H);
    solid_thing(l, THING_CRATE, 3.0f, -3.0f, 0.8f, 0.4f, 0.8f);    /* too high to step onto: jump */
    solid_thing(l, THING_CRATE, 3.0f, -2.0f, 0.4f, 0.2f, 0.4f);    /* a step beside it */
    solid_thing(l, THING_LAMP, -3.0f, 3.0f, 0.0f, 0.12f, 3.0f);
    l->spawn = vec3(0.0f, 0.0f, -6.0f);
    l->spawn_yaw = 0.0f;   /* facing north, into the room */
}

void level_trace(const Level *l, Vec3 start, Vec3 end, Vec3 half, Trace3 *t)
{
    brush3_trace_begin(t);
    for (int i = 0; i < l->brush_count && !t->all_solid; i++) {
        if (brush3_trace_may_touch(&l->brushes[i], start, end, half)) brush3_trace_clip(t, &l->brushes[i], i, start, end, half);
    }
    brush3_trace_finish(t, start, end);
}
