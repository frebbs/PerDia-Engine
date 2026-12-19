/* =============================================================================
 * game/level.c: the halls, built in code (see level.h)
 *
 * Seen from above (x east, z north; metres):
 *
 *        z 28  +--------------- courtyard wall ----------------+
 *              |   trees, lamps, rocks          [EXIT]          |
 *              |        walkers        arch                     |
 *        z  2  +-------------+==RED DOOR==+---------------------+
 *                            |  store room |----+
 *                            |  barrels    |alc.| key
 *        z -12               +==PLAIN DOOR=+----+
 *                       +----+ entry hall  |
 *                closet |    D  (switch)   |
 *        z -28          +----+-------------+
 *                      x -12 x -8         x 8   x 16
 *
 * The LOOKOUT stands in the courtyard's north-east corner, 3 m up; its
 * lift (data/halls.level) rises beside its south face.
 *
 * The rooms are 4 m tall under a ceiling; the courtyard has walls 6 m tall
 * and the sky. Everything here is fixed: the same level every game.
 * ============================================================================= */
#include "game/level.h"

#include <SDL3/SDL.h>
#include "render3d/props3d.h"   /* props3_tree_default: a trunk's solid matches its drawing */

static const float ROOM_H = 4.0f, YARD_H = 6.0f, WALL = 0.2f, DOOR_W = 1.25f, DOOR_H = 3.0f;

static Brush3 *box(Level *l, Vec3 lo, Vec3 hi, Material m)
{
    if (l->brush_count >= LEVEL_MAX_BRUSHES) {
        l->dropped++;
        return NULL;
    }
    Brush3 *b = &l->brushes[l->brush_count++];
    brush3_box(b, lo, hi, (int)m);
    return b;
}

/* A wall along z at x = 'x' from z0 to z1, 'h' tall. */
static void wall_x(Level *l, float x, float z0, float z1, float h, Material m)
{
    (void)box(l, vec3(x - WALL, 0.0f, z0 - WALL), vec3(x + WALL, h, z1 + WALL), m);
}

/* A wall along x at z = 'z' from x0 to x1, 'h' tall. */
static void wall_z(Level *l, float z, float x0, float x1, float h, Material m)
{
    (void)box(l, vec3(x0 - WALL, 0.0f, z - WALL), vec3(x1 + WALL, h, z + WALL), m);
}

/* The same with a doorway from x = g0 to g1, DOOR_H tall, a lintel over it. */
static void wall_z_gap(Level *l, float z, float x0, float x1, float h, float g0, float g1, Material m)
{
    (void)box(l, vec3(x0 - WALL, 0.0f, z - WALL), vec3(g0, h, z + WALL), m);
    (void)box(l, vec3(g1, 0.0f, z - WALL), vec3(x1 + WALL, h, z + WALL), m);
    (void)box(l, vec3(g0, DOOR_H, z - WALL), vec3(g1, h, z + WALL), MAT_TRIM);
}

/* A wall along z with an opening from z = g0 to g1. */
static void wall_x_gap(Level *l, float x, float z0, float z1, float h, float g0, float g1, Material m)
{
    (void)box(l, vec3(x - WALL, 0.0f, z0 - WALL), vec3(x + WALL, h, g0), m);
    (void)box(l, vec3(x - WALL, 0.0f, g1), vec3(x + WALL, h, z1 + WALL), m);
    (void)box(l, vec3(x - WALL, DOOR_H, g0), vec3(x + WALL, h, g1), MAT_TRIM);
}

static LevelThing *thing(Level *l, ThingType type, float x, float z, float yaw, float size, int kind, Uint32 seed)
{
    if (l->thing_count >= LEVEL_MAX_THINGS) {
        l->dropped++;
        return NULL;
    }
    LevelThing *t = &l->things[l->thing_count++];
    *t = (LevelThing){ type, vec3(x, 0.0f, z), yaw, size, kind, seed };
    return t;
}

/* A thing with an invisible square solid round its foot, 'half' wide, 'h' tall. */
static void solid_thing(Level *l, ThingType type, float x, float z, float yaw, float size, int kind, Uint32 seed, float half,
                        float h)
{
    (void)thing(l, type, x, z, yaw, size, kind, seed);
    (void)box(l, vec3(x - half, 0.0f, z - half), vec3(x + half, h, z + half), MAT_CLIP);
}

static void tree(Level *l, float x, float z, Props3TreeKind kind, float height, Uint32 seed)
{
    Props3Tree t = props3_tree_default(kind);
    t.height = height;
    (void)thing(l, THING_TREE, x, z, 0.0f, height, (int)kind, seed);
    if (l->brush_count < LEVEL_MAX_BRUSHES) {
        brush3_prism(&l->brushes[l->brush_count++], vec3(x, 0.0f, z), props3_tree_trunk_radius(&t) + 0.05f, 3.0f, 6, MAT_CLIP);
    }
}

/* The shell: floors, walls, ceilings, the two doors. */
static void build_rooms(Level *l, Doors3 *doors)
{
    (void)box(l, vec3(-18, -1, -30), vec3(18, 0, 2), MAT_FLOOR);
    (void)box(l, vec3(-18, -1, 2), vec3(18, 0, 30), MAT_GROUND);
    wall_z(l, -28.0f, -8.0f, 8.0f, ROOM_H, MAT_WALL);                                  /* the hall's south wall */
    wall_x_gap(l, -8.0f, -28.0f, 2.0f, ROOM_H, -21.0f, -19.0f, MAT_WALL);              /* the hall's and the store's west wall, the closet's door */
    wall_z(l, -23.0f, -12.0f, -8.0f, ROOM_H, MAT_WALL);                                /* the closet */
    wall_z(l, -17.0f, -12.0f, -8.0f, ROOM_H, MAT_WALL);
    wall_x(l, -12.0f, -23.0f, -17.0f, ROOM_H, MAT_WALL);
    (void)box(l, vec3(-12.4f, ROOM_H, -23.4f), vec3(-7.6f, ROOM_H + 0.4f, -16.6f), MAT_CEILING);
    wall_x(l, 8.0f, -28.0f, -12.0f, ROOM_H, MAT_WALL);                                 /* the hall's east wall */
    wall_z_gap(l, -12.0f, -8.0f, 8.0f, ROOM_H, -DOOR_W, DOOR_W, MAT_WALL);             /* hall | store, the plain door */
    wall_x_gap(l, 8.0f, -12.0f, 2.0f, ROOM_H, -8.0f, -4.0f, MAT_WALL);                 /* store | alcove, an opening */
    wall_z(l, -10.0f, 8.0f, 16.0f, ROOM_H, MAT_WALL);                                  /* the alcove */
    wall_z(l, -2.0f, 8.0f, 16.0f, ROOM_H, MAT_WALL);
    wall_x(l, 16.0f, -10.0f, -2.0f, ROOM_H, MAT_WALL);
    (void)box(l, vec3(-8.4f, ROOM_H, -28.4f), vec3(8.4f, ROOM_H + 0.4f, 2.0f), MAT_CEILING);
    (void)box(l, vec3(8.0f, ROOM_H, -10.4f), vec3(16.4f, ROOM_H + 0.4f, -1.6f), MAT_CEILING);
    wall_z_gap(l, 2.0f, -16.0f, 16.0f, YARD_H, -DOOR_W, DOOR_W, MAT_STONE);             /* store | courtyard, the red door */
    wall_x(l, -16.0f, 2.0f, 28.0f, YARD_H, MAT_STONE);
    wall_x(l, 16.0f, 2.0f, 28.0f, YARD_H, MAT_STONE);
    wall_z(l, 28.0f, -16.0f, 16.0f, YARD_H, MAT_STONE);
    /* The doors: slabs filling the doorways, thinner than the walls. */
    (void)doors3_add(doors, vec3(-DOOR_W, 0.0f, -12.1f), vec3(DOOR_W, DOOR_H, -11.9f), vec3(0, DOOR_H - 0.1f, 0), 0, MAT_DOOR);
    (void)doors3_add(doors, vec3(-DOOR_W, 0.0f, 1.9f), vec3(DOOR_W, DOOR_H, 2.1f), vec3(DOOR_W * 2.0f - 0.1f, 0, 0),
                     LEVEL_RED_KEY, MAT_DOOR);
    (void)doors3_add(doors, vec3(-8.1f, 0.0f, -21.0f), vec3(-7.9f, DOOR_H, -19.0f), vec3(0, DOOR_H - 0.1f, 0), 0, MAT_DOOR);
    /* The lookout in the courtyard: a block of stone 3 m tall (its lift is the level text's). */
    (void)box(l, vec3(11.0f, 0.0f, 24.0f), vec3(16.0f, 3.0f, 28.0f), MAT_STONE);
}

/* What stands in the rooms. */
static void build_inside(Level *l)
{
    /* The lights are the level text's (data/halls.level). The entry hall: panels on its walls (none
     * over the closet's door), a health box and an ammo box; the closet: a health box. */
    for (int i = 0; i < 3; i++) {
        if (i != 1) (void)thing(l, THING_PANEL, -7.8f, -25.0f + 4.5f * (float)i, SDL_PI_F * 0.5f, 0.0f, 0, 0);
        (void)thing(l, THING_PANEL, 7.8f, -25.0f + 4.5f * (float)i, -SDL_PI_F * 0.5f, 0.0f, 0, 0);
    }
    (void)thing(l, THING_HEALTH, -10.5f, -20.0f, 0, 0, 0, 0);
    (void)thing(l, THING_HEALTH, 5.0f, -20.0f, 0, 0, 0, 0);
    (void)thing(l, THING_AMMO, -5.0f, -20.0f, 0, 0, 0, 0);
    /* The store room: a row of hazard barrels on the west wall, crates, two pillars, two walkers. */
    for (int i = 0; i < 4; i++) (void)thing(l, THING_BARREL, -6.8f, -10.2f + 1.0f * (float)i, 0, 0, 1, 0);
    (void)thing(l, THING_BARREL, 6.4f, 0.6f, 0, 0, 0, 0);
    (void)thing(l, THING_BARREL, 5.6f, 1.0f, 0, 0, 0, 0);
    solid_thing(l, THING_CRATE, -6.4f, -1.0f, 0.2f, 1.0f, 0, 0, 0.6f, 1.0f);
    solid_thing(l, THING_CRATE, -5.0f, -0.6f, -0.3f, 1.0f, 0, 0, 0.6f, 1.0f);
    solid_thing(l, THING_CRATE, 5.8f, -10.6f, 0.0f, 1.0f, 0, 0, 0.6f, 1.0f);
    solid_thing(l, THING_PILLAR, -3.0f, -5.0f, 0, 0, 0, 0, 0.45f, ROOM_H);
    solid_thing(l, THING_PILLAR, 3.0f, -5.0f, 0, 0, 0, 0, 0.45f, ROOM_H);
    (void)thing(l, THING_HEALTH, -6.0f, -3.0f, 0, 0, 0, 0);
    (void)thing(l, THING_WALKER, -4.5f, -7.0f, SDL_PI_F, 0, 0, 11);
    (void)thing(l, THING_WALKER, 4.5f, -2.0f, SDL_PI_F, 0, 0, 12);
    /* The alcove: the red key, an ammo box, a hound. */
    (void)thing(l, THING_KEY, 14.5f, -8.0f, 0, 0, LEVEL_RED_KEY, 0);
    (void)thing(l, THING_AMMO, 14.5f, -3.5f, 0, 0, 0, 0);
    (void)thing(l, THING_WALKER, 13.0f, -5.0f, -SDL_PI_F * 0.5f, 0, 1, 13);
    solid_thing(l, THING_CRATE, 15.0f, -6.2f, 0.4f, 0.8f, 0, 0, 0.5f, 0.8f);
}

/* What stands in the courtyard. */
static void build_courtyard(Level *l)
{
    tree(l, -11.0f, 7.0f, PROPS3_TREE_BROADLEAF, 8.5f, 101);
    tree(l, 10.5f, 8.0f, PROPS3_TREE_PINE, 10.0f, 102);
    tree(l, -12.0f, 20.0f, PROPS3_TREE_PINE, 11.0f, 103);
    tree(l, 9.5f, 20.5f, PROPS3_TREE_BROADLEAF, 9.0f, 104);
    tree(l, -6.0f, 16.0f, PROPS3_TREE_PALM, 8.0f, 105);
    tree(l, 6.5f, 13.5f, PROPS3_TREE_DEAD, 6.0f, 106);
    tree(l, 13.0f, 15.0f, PROPS3_TREE_PALM, 7.5f, 107);
    static const float BUSHES[5][2] = { { -14, 4 }, { -9, 11 }, { 9, 4.5f }, { 14, 11 }, { -13, 25 } };
    for (int i = 0; i < 5; i++) (void)thing(l, THING_BUSH, BUSHES[i][0], BUSHES[i][1], 0, 0, 0, 200u + (Uint32)i);
    for (int i = 0; i < 14; i++) {
        const float a = (float)i * 2.4f, r = 3.0f + 0.7f * (float)i;
        (void)thing(l, THING_GRASS, SDL_clamp(SDL_cosf(a) * r, -14.5f, 14.5f), 15.0f + SDL_sinf(a) * r * 0.9f, 0, 0, 0, 300u + (Uint32)i);
    }
    static const float SHROOMS[4][2] = { { -14.5f, 14 }, { 14.6f, 18 }, { -7, 26.5f }, { 3.5f, 9.5f } };
    for (int i = 0; i < 4; i++) (void)thing(l, THING_MUSHROOM, SHROOMS[i][0], SHROOMS[i][1], 0, 0, 0, 400u + (Uint32)i);
    solid_thing(l, THING_ROCK, -9.0f, 22.5f, 0, 1.6f, 0, 501, 0.7f, 1.0f);
    solid_thing(l, THING_ROCK, 8.5f, 25.0f, 0, 1.2f, 0, 502, 0.5f, 0.8f);
    solid_thing(l, THING_ROCK, 3.5f, 18.5f, 0, 0.9f, 0, 503, 0.4f, 0.6f);
    static const float LAMPS[4][2] = { { -3.5f, 6 }, { 3.5f, 6 }, { -3.5f, 21 }, { 3.5f, 21 } };
    for (int i = 0; i < 4; i++) solid_thing(l, THING_LAMP, LAMPS[i][0], LAMPS[i][1], LAMPS[i][0] < 0 ? SDL_PI_F * 0.5f : -SDL_PI_F * 0.5f, 0, 0, 0, 0.12f, 3.0f);
    /* An arch over the path, its posts solid. */
    (void)thing(l, THING_ARCH, 0.0f, 12.0f, 0, 0, 0, 0);
    for (int s = -1; s <= 1; s += 2) (void)box(l, vec3((float)s * 1.8f - 0.3f, 0, 11.65f), vec3((float)s * 1.8f + 0.3f, 2.6f, 12.35f), MAT_CLIP);
    (void)thing(l, THING_BARREL, -12.0f, 26.0f, 0, 0, 1, 0);
    (void)thing(l, THING_BARREL, -11.0f, 26.5f, 0, 0, 1, 0);
    (void)thing(l, THING_BARREL, 12.0f, 4.0f, 0, 0, 0, 0);
    solid_thing(l, THING_CRATE, -13.5f, 18.0f, 0.5f, 1.2f, 0, 0, 0.7f, 1.2f);
    (void)thing(l, THING_HEALTH, 10.0f, 26.0f, 0, 0, 0, 0);
    LevelThing *top = thing(l, THING_AMMO, 13.5f, 26.0f, 0, 0, 0, 0);   /* on the lookout */
    if (top != NULL) top->pos.y = 3.0f;
    (void)thing(l, THING_AMMO, -10.0f, 10.0f, 0, 0, 0, 0);
    (void)thing(l, THING_WALKER, -8.0f, 14.0f, 0, 0, 0, 21);
    (void)thing(l, THING_WALKER, 8.0f, 18.0f, SDL_PI_F, 0, 1, 22);
    (void)thing(l, THING_WALKER, 1.0f, 23.0f, SDL_PI_F, 0, 0, 23);
}

const AudioRoom LEVEL_OUTSIDE_ROOM = { .wet = 0.08f, .decay = 0.7f, .damp = 0.6f };

/* The rooms' sound: the entry hall and the store room are bare stone under
 * a ceiling, a long bright tail; the key's alcove is small and close. By
 * ear: a reverb's numbers are a taste, not a measurement. */
static void build_zones(Level *l)
{
    static const AudioRoomZone ZONES[] = {
        { { -8.0f, 0.0f, -28.0f }, { 8.0f, ROOM_H, 2.0f }, { .wet = 0.32f, .decay = 1.6f, .damp = 0.25f } },
        { { 8.0f, 0.0f, -12.0f }, { 16.0f, ROOM_H, -2.0f }, { .wet = 0.22f, .decay = 0.8f, .damp = 0.4f } },
        { { -12.0f, 0.0f, -23.0f }, { -8.0f, ROOM_H, -17.0f }, { .wet = 0.2f, .decay = 0.6f, .damp = 0.45f } },   /* the closet */
    };
    l->zone_count = (int)SDL_arraysize(ZONES);
    for (int i = 0; i < l->zone_count; i++) l->zones[i] = ZONES[i];
}

void level_build(Level *l, Doors3 *doors)
{
    SDL_memset(l, 0, sizeof *l);   /* sizeof *l: the whole Level, not the pointer */
    doors3_init(doors, NULL);
    build_rooms(l, doors);
    build_inside(l);
    build_courtyard(l);
    build_zones(l);
    l->spawn = vec3(0.0f, 0.0f, -24.0f);
    l->spawn_yaw = 0.0f;
    l->exit_lo = vec3(-2.0f, -0.5f, 24.5f);
    l->exit_hi = vec3(2.0f, 1.0f, 27.5f);
    static const float ROUTE[][2] = { { 0, -20 }, { 0, -14 }, { 0, -9 }, { 5.5f, -6 }, { 11, -6 }, { 14.2f, -7.6f },
                                      { 11, -6 }, { 5, -4 }, { 0, -1 }, { 0, 4 }, { 0, 10 }, { 0, 18 }, { 0, 26 } };
    l->route_count = (int)SDL_arraysize(ROUTE);
    for (int i = 0; i < l->route_count; i++) l->route[i] = vec3(ROUTE[i][0], 0.0f, ROUTE[i][1]);
}

void level_trace_brushes(const Level *l, Vec3 start, Vec3 end, Vec3 half, Trace3 *t)
{
    for (int i = 0; i < l->brush_count && !t->all_solid; i++) {
        if (brush3_trace_may_touch(&l->brushes[i], start, end, half)) brush3_trace_clip(t, &l->brushes[i], i, start, end, half);
    }
}

int level_floors(const Level *l, float x, float z, float min_normal_y, float *tops, int max)
{
    (void)min_normal_y;   /* every top here is flat */
    int n = 0;
    for (int i = 0; i < l->brush_count && n < max; i++) {
        const Brush3 *b = &l->brushes[i];
        if (x >= b->mins.x && x <= b->maxs.x && z >= b->mins.z && z <= b->maxs.z) tops[n++] = b->maxs.y;
    }
    return n;
}

Color level_key_color(int key)
{
    static const Color COLORS[2] = { { 0.30f, 0.90f, 0.95f, 1 }, { 1.00f, 0.08f, 0.05f, 1 } };   /* plain: teal; red */
    return COLORS[SDL_clamp(key, 0, 1)];
}
