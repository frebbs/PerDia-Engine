/* =============================================================================
 * tests/test_level3d_text.c: a level as text (systems/level3d_text.h) and
 *                            the file watch (core/filewatch.h), no window
 *
 * Levels are read from strings with the word tables of a made-up game:
 * every statement, every mistake the reader reports (with its line), the
 * limits (arrays too small, lines too long), the promise that a mistake
 * leaves the level that was loaded untouched, and bytes of nonsense that
 * must never crash it. The watch is tried on a real file beside the test
 * program, with a made-up clock (filewatch_poll is handed the time).
 *
 * The level's arrays are 'static': a Brush3 is about 680 bytes, so a few
 * hundred of them are too much for the stack.
 * ============================================================================= */

#include <SDL3/SDL.h>
#include "core/filewatch.h"
#include "core/paths.h"
#include "systems/level3d_text.h"
#include "test_common.h"

/* ---- A made-up game's words ---------------------------------------------- */

enum { TMAT_WALL = 10, TMAT_FLOOR, TMAT_CEIL, TMAT_TRIM, TMAT_STONE };
static const Level3Word MATERIALS[] = { { "wall", TMAT_WALL }, { "floor", TMAT_FLOOR }, { "ceiling", TMAT_CEIL }, { "trim", TMAT_TRIM }, { "stone", TMAT_STONE } };
enum { KIND_WALKER = 100, KIND_DOOR, KIND_PICKUP };
static const Level3Kind KINDS[] = { { "walker", KIND_WALKER, NULL, 0 }, { "door", KIND_DOOR, NULL, 0 }, { "pickup", KIND_PICKUP, NULL, 0 } };
enum { KEY_BREED = 200, KEY_SIZE, KEY_LOCK, KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G };
static const Level3Word BREEDS[] = { { "hound", 1 } }, LOCKS[] = { { "red", 1 }, { "blue", 2 } }, SKIES[] = { { "dusk", 3 } };
static const Level3Key KEYS[] = { LEVEL3_KEY_WORD("breed", KEY_BREED, BREEDS), LEVEL3_KEY_NUMBERS("size", KEY_SIZE, 3, 3), LEVEL3_KEY_WORD("lock", KEY_LOCK, LOCKS),
                                  LEVEL3_KEY_NUMBERS("a", KEY_A, 1, 1),        LEVEL3_KEY_NUMBERS("b", KEY_B, 1, 1),      LEVEL3_KEY_NUMBERS("c", KEY_C, 1, 1),
                                  LEVEL3_KEY_NUMBERS("d", KEY_D, 1, 1),        LEVEL3_KEY_NUMBERS("e", KEY_E, 1, 1),      LEVEL3_KEY_NUMBERS("f", KEY_F, 1, 1),
                                  LEVEL3_KEY_NUMBERS("g", KEY_G, 4, 4) };
enum { SET_FOG = 300, SET_SUN, SET_SKY, SET_TITLE };
static const Level3Key SETTINGS[] = { LEVEL3_KEY_NUMBERS("fog", SET_FOG, 1, 1), LEVEL3_KEY_NUMBERS("sun", SET_SUN, 3, 3), LEVEL3_KEY_WORD("sky", SET_SKY, SKIES),
                                      LEVEL3_KEY_TEXT("title", SET_TITLE) };

static const Level3Words WORDS = {
    .materials = MATERIALS, .material_count = (int)SDL_arraysize(MATERIALS),
    .kinds = KINDS,         .kind_count = (int)SDL_arraysize(KINDS),
    .keys = KEYS,           .key_count = (int)SDL_arraysize(KEYS),
    .settings = SETTINGS,   .setting_count = (int)SDL_arraysize(SETTINGS),
};

/* ---- The level every test reads into -------------------------------------- */

enum { MAX_BRUSHES = 256, MAX_THINGS = 32, MAX_LIGHTS = 16, MAX_POINTS = 16, MAX_AREAS = 16, MAX_SETTINGS = 8 };
static Brush3        g_brushes[MAX_BRUSHES];
static Level3Surface g_surfaces[MAX_BRUSHES];
static Level3Thing   g_things[MAX_THINGS];
static Level3Light   g_lights[MAX_LIGHTS];
static Level3Point   g_points[MAX_POINTS];
static Level3Area    g_areas[MAX_AREAS];
static Level3Setting g_settings[MAX_SETTINGS];
static Level3        g_level;
static Level3Error   g_err;

/* g_level with all its arrays lent and nothing in it. */
static void fresh_level(void)
{
    SDL_zero(g_level);
    g_level.brushes = g_brushes;
    g_level.surfaces = g_surfaces;
    g_level.brush_max = MAX_BRUSHES;
    g_level.things = g_things;
    g_level.thing_max = MAX_THINGS;
    g_level.lights = g_lights;
    g_level.light_max = MAX_LIGHTS;
    g_level.points = g_points;
    g_level.point_max = MAX_POINTS;
    g_level.areas = g_areas;
    g_level.area_max = MAX_AREAS;
    g_level.settings = g_settings;
    g_level.setting_max = MAX_SETTINGS;
}

/* Reads 'text' into a fresh g_level; prints the mistake if there is one. */
static bool parse(const char *text)
{
    fresh_level();
    const bool ok = level3_parse(&g_level, text, &WORDS, &g_err);
    if (!ok) fprintf(stderr, "  (parse: %s)\n", g_err.message);
    return ok;
}

/* True if 'text' is refused on line 'line' with a message holding 'part'. */
static bool refused(const char *text, int line, const char *part)
{
    fresh_level();
    if (level3_parse(&g_level, text, &WORDS, &g_err)) {
        fprintf(stderr, "  (not refused: %s)\n", text);
        return false;
    }
    const bool ok = g_err.line == line && strstr(g_err.message, part) != NULL;
    if (!ok) fprintf(stderr, "  (wanted line %d with '%s', got line %d: %s)\n", line, part, g_err.line, g_err.message);
    return ok;
}

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-4f;
}

static bool vec_near(Vec3 a, Vec3 b)
{
    return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z);
}

/* The index of the brush that is exactly this box of this material, or -1. */
static int find_box(Vec3 lo, Vec3 hi, int material)
{
    for (int i = 0; i < g_level.brush_count; i++) {
        if (g_brushes[i].plane_count == 6 && g_brushes[i].material == material && vec_near(g_brushes[i].mins, lo) && vec_near(g_brushes[i].maxs, hi)) return i;
    }
    return -1;
}

/* ---- Solids ---------------------------------------------------------------- */

static void test_solids(void)
{
    REQUIRE(parse("# a comment line\n"
                  "\n"
                  "box 4 3 2  1 0 -1  mat wall top floor bottom ceiling   # corners in any order\r\n"
                  "block 10 1 20  2 3 4 mat stone\n"
                  "prism 0 0 0  0.5 4 8 mat trim\n"
                  "box 10 0 9  14 2 12 mat stone\n"
                  "cut 10 0 9  -1 2 0\n"));
    CHECK(g_level.brush_count == 4 && level3_dropped(&g_level) == 0);
    CHECK(find_box(vec3(1, 0, -1), vec3(4, 3, 2), TMAT_WALL) == 0);
    CHECK(g_surfaces[0].side == TMAT_WALL && g_surfaces[0].top == TMAT_FLOOR && g_surfaces[0].bottom == TMAT_CEIL && g_surfaces[0].line == 3);
    CHECK(level3_surface_material(&g_level, 0, vec3(0, 1, 0)) == TMAT_FLOOR);
    CHECK(level3_surface_material(&g_level, 0, vec3(0, -1, 0)) == TMAT_CEIL);
    CHECK(level3_surface_material(&g_level, 0, vec3(1, 0, 0)) == TMAT_WALL);
    CHECK(level3_surface_material(&g_level, 99, vec3(1, 0, 0)) == 0);
    CHECK(find_box(vec3(9, 1, 18), vec3(11, 4, 22), TMAT_STONE) == 1);      /* a block stands on its foot's middle */
    CHECK(g_surfaces[1].top == TMAT_STONE && g_surfaces[1].bottom == TMAT_STONE);
    CHECK(g_brushes[2].plane_count == 10 && g_brushes[2].material == TMAT_TRIM && near(g_brushes[2].maxs.y, 4.0f));
    /* The ramp: the box and one more plane; the corner above the slope is gone. */
    CHECK(g_brushes[3].plane_count == 7 && g_surfaces[3].line == 6);
    CHECK(brush3_contains(&g_brushes[3], vec3(13.5f, 0.5f, 10), 0.0f) && !brush3_contains(&g_brushes[3], vec3(10.5f, 1.5f, 10), 0.0f));
    /* Without a surfaces array the brush's own material answers. */
    g_level.surfaces = NULL;
    CHECK(level3_parse(&g_level, "box 0 0 0 1 1 1 mat wall top floor\n", &WORDS, NULL));
    CHECK(level3_surface_material(&g_level, 0, vec3(0, 1, 0)) == TMAT_WALL);
    /* 'default mat' serves a solid with no 'mat'. */
    REQUIRE(parse("default mat stone\nbox 0 0 0 1 1 1\nbox 0 0 0 1 1 1 top floor\n"));
    CHECK(g_brushes[0].material == TMAT_STONE && g_surfaces[1].side == TMAT_STONE && g_surfaces[1].top == TMAT_FLOOR);
}

static void test_steps(void)
{
    REQUIRE(parse("steps 0 0 0  2 1 4  4 north mat stone\n"
                  "steps 0 0 0  2 1 4  4 south mat stone\n"
                  "steps 0 0 0  4 1 2  2 east mat stone\n"
                  "steps 0 0 0  4 1 2  2 west mat stone top floor\n"));
    CHECK(g_level.brush_count == 12);
    /* Towards north: the first step is the lowest and the most southern. */
    CHECK(find_box(vec3(0, 0, 0), vec3(2, 0.25f, 1), TMAT_STONE) == 0 && find_box(vec3(0, 0, 3), vec3(2, 1, 4), TMAT_STONE) == 3);
    /* Towards south: the lowest is the most northern. */
    CHECK(find_box(vec3(0, 0, 3), vec3(2, 0.25f, 4), TMAT_STONE) == 4 && find_box(vec3(0, 0, 0), vec3(2, 1, 1), TMAT_STONE) == 7);
    CHECK(find_box(vec3(0, 0, 0), vec3(2, 0.5f, 2), TMAT_STONE) == 8 && find_box(vec3(2, 0, 0), vec3(4, 1, 2), TMAT_STONE) == 9);
    CHECK(find_box(vec3(2, 0, 0), vec3(4, 0.5f, 2), TMAT_STONE) == 10 && find_box(vec3(0, 0, 0), vec3(2, 1, 2), TMAT_STONE) == 11);
    CHECK(g_surfaces[11].top == TMAT_FLOOR && g_surfaces[11].line == 4);
}

/* ---- Rooms ------------------------------------------------------------------ */

static void test_room_plain(void)
{
    REQUIRE(parse("room -6 0 -12  6 4 0  walls wall floor floor ceil ceiling\n"));
    CHECK(g_level.brush_count == 6);
    CHECK(find_box(vec3(-6.25f, -0.25f, -12.25f), vec3(6.25f, 0, 0.25f), TMAT_FLOOR) >= 0);
    CHECK(find_box(vec3(-6.25f, 4, -12.25f), vec3(6.25f, 4.25f, 0.25f), TMAT_CEIL) >= 0);
    CHECK(find_box(vec3(-6.25f, 0, 0), vec3(6.25f, 4, 0.25f), TMAT_WALL) >= 0);         /* north, with the corners */
    CHECK(find_box(vec3(-6.25f, 0, -12.25f), vec3(6.25f, 4, -12), TMAT_WALL) >= 0);     /* south */
    CHECK(find_box(vec3(6, 0, -12), vec3(6.25f, 4, 0), TMAT_WALL) >= 0);                /* east, between them */
    CHECK(find_box(vec3(-6.25f, 0, -12), vec3(-6, 4, 0), TMAT_WALL) >= 0);              /* west */
    /* The space inside is free; the walls are not. */
    for (int i = 0; i < g_level.brush_count; i++) CHECK(!brush3_contains(&g_brushes[i], vec3(0, 2, -6), 0.0f));
    /* 'mat' alone, a thickness, corners in any order, and sides left out. */
    REQUIRE(parse("room 2 3 2  0 0 0  mat stone thick 1\n  open ceil north\n  open floor\n"));
    CHECK(g_level.brush_count == 3);
    CHECK(find_box(vec3(-1, 0, -1), vec3(3, 3, 0), TMAT_STONE) >= 0 && find_box(vec3(2, 0, 0), vec3(3, 3, 2), TMAT_STONE) >= 0);
    CHECK(find_box(vec3(-1, 0, 0), vec3(0, 3, 2), TMAT_STONE) >= 0);
}

static void test_room_gaps(void)
{
    REQUIRE(parse("default thick 0.25 walls wall floor floor ceil ceiling trim trim\n"
                  "room -6 0 -12  6 4 0\n"
                  "  gap north 0 2.5 3          # a doorway\n"
                  "  gap west -6 3 1.5 1.2      # a window\n"
                  "  gap south -3 2             # the wall's full height\n"
                  "  gap south 3 2 4\n"));
    /* floor, ceiling; north 2 + lintel; west 2 + sill + lintel; south 3; east 1. */
    CHECK(g_level.brush_count == 2 + 3 + 4 + 3 + 1);
    CHECK(find_box(vec3(-6.25f, 0, 0), vec3(-1.25f, 4, 0.25f), TMAT_WALL) >= 0 && find_box(vec3(1.25f, 0, 0), vec3(6.25f, 4, 0.25f), TMAT_WALL) >= 0);
    CHECK(find_box(vec3(-1.25f, 3, 0), vec3(1.25f, 4, 0.25f), TMAT_TRIM) >= 0);                      /* the lintel is trim */
    CHECK(find_box(vec3(-6.25f, 0, -12), vec3(-6, 4, -7.5f), TMAT_WALL) >= 0 && find_box(vec3(-6.25f, 0, -4.5f), vec3(-6, 4, 0), TMAT_WALL) >= 0);
    CHECK(find_box(vec3(-6.25f, 0, -7.5f), vec3(-6, 1.2f, -4.5f), TMAT_WALL) >= 0);                  /* the sill is wall */
    CHECK(find_box(vec3(-6.25f, 2.7f, -7.5f), vec3(-6, 4, -4.5f), TMAT_TRIM) >= 0);
    CHECK(find_box(vec3(-6.25f, 0, -12.25f), vec3(-4, 4, -12), TMAT_WALL) >= 0 && find_box(vec3(-2, 0, -12.25f), vec3(2, 4, -12), TMAT_WALL) >= 0);
    CHECK(find_box(vec3(4, 0, -12.25f), vec3(6.25f, 4, -12), TMAT_WALL) >= 0);
    /* A body's middle fits through the doorway and not through the wall beside it. */
    bool door_free = true, wall_solid = false;
    for (int i = 0; i < g_level.brush_count; i++) {
        if (brush3_contains(&g_brushes[i], vec3(0, 1.5f, 0.125f), 0.0f)) door_free = false;
        if (brush3_contains(&g_brushes[i], vec3(3, 1.5f, 0.125f), 0.0f)) wall_solid = true;
    }
    CHECK(door_free && wall_solid);
    /* The line's words beat the defaults; a later 'default' changes only what it names. */
    REQUIRE(parse("default mat stone thick 1\n"
                  "room 0 0 0 2 2 2 floor floor\n"
                  "default walls wall\n"
                  "room 10 0 0 12 2 2 mat trim\n"
                  "room 20 0 0 22 2 2\n"));
    CHECK(g_level.brush_count == 18);
    CHECK(find_box(vec3(-1, -1, -1), vec3(3, 0, 3), TMAT_FLOOR) >= 0 && find_box(vec3(-1, 2, -1), vec3(3, 3, 3), TMAT_STONE) >= 0);
    CHECK(find_box(vec3(9, -1, -1), vec3(13, 0, 3), TMAT_TRIM) >= 0 && find_box(vec3(12, 0, 0), vec3(13, 2, 2), TMAT_TRIM) >= 0);
    CHECK(find_box(vec3(22, 0, 0), vec3(23, 2, 2), TMAT_WALL) >= 0 && find_box(vec3(19, -1, -1), vec3(23, 0, 3), TMAT_STONE) >= 0);
    /* Two gaps side by side leave no sliver of wall between them. */
    REQUIRE(parse("room 0 0 0 4 2 4 mat wall\n gap north 1 2\n gap north 3 2\n"));
    CHECK(g_level.brush_count == 5 + 2);   /* the north wall: only its two corner pieces */
}

/* ---- Things, lights, places, settings ------------------------------------- */

static void test_things(void)
{
    REQUIRE(parse("walker 12 0 4 yaw 90 breed hound\n"
                  "door 0 0 -12 size 2.5 3 0.2 lock red name gate_a\n"
                  "pickup 1 2 3\n"
                  "door 5 0 5 name gate_a lock blue\n"));
    CHECK(g_level.thing_count == 4);
    const Level3Thing *w = &g_things[0];
    CHECK(w->kind == KIND_WALKER && vec_near(w->pos, vec3(12, 0, 4)) && near(w->yaw, SDL_PI_F * 0.5f) && w->line == 1 && w->name[0] == '\0');
    CHECK(w->value_count == 1 && near(level3_thing_number(w, KEY_BREED, 0, -1.0f), 1.0f));
    CHECK(near(level3_thing_number(w, KEY_LOCK, 0, -1.0f), -1.0f) && level3_thing_value(w, KEY_LOCK) == NULL);
    const Level3Thing *d = &g_things[1];
    CHECK(d->kind == KIND_DOOR && d->value_count == 2 && strcmp(d->name, "gate_a") == 0);
    const Level3Value *size = level3_thing_value(d, KEY_SIZE);
    REQUIRE(size != NULL);
    CHECK(size->count == 3 && near(size->v[0], 2.5f) && near(size->v[1], 3.0f) && near(size->v[2], 0.2f));
    CHECK(near(level3_thing_number(d, KEY_SIZE, 2, 9.0f), 0.2f) && near(level3_thing_number(d, KEY_SIZE, 3, 9.0f), 9.0f));
    CHECK(near(level3_thing_number(d, KEY_LOCK, 0, 0.0f), 1.0f));
    CHECK(g_things[2].kind == KIND_PICKUP && g_things[2].value_count == 0 && near(g_things[2].yaw, 0.0f));
    /* Names: the first, then the next of the same name, then none. */
    CHECK(level3_find_thing(&g_level, "gate_a", 0) == 1 && level3_find_thing(&g_level, "gate_a", 2) == 3);
    CHECK(level3_find_thing(&g_level, "gate_a", 4) == -1 && level3_find_thing(&g_level, "nobody", 0) == -1);
    CHECK(level3_find_thing(&g_level, "", 99) == -1);
}

static void test_lights(void)
{
    REQUIRE(parse("light 0 3.5 -24 radius 11\n"
                  "light 1 2 3 color 1 0.5 0.25 strength 1.5 radius 8\n"
                  "spot 0 5 0 radius 12\n"
                  "spot 0 5 0 radius 12 dir 0 0 3 cone 10 30 color 0 1 0 strength 2\n"
                  "spot 0 5 0 aim 4 5 0 radius 6\n"));
    CHECK(g_level.light_count == 5);
    const Level3Light *a = &g_lights[0];
    CHECK(!a->spot && vec_near(a->pos, vec3(0, 3.5f, -24)) && near(a->radius, 11) && near(a->r, 1) && near(a->g, 1) && near(a->b, 1) && near(a->strength, 1));
    const Level3Light *b = &g_lights[1];
    CHECK(near(b->r, 1) && near(b->g, 0.5f) && near(b->b, 0.25f) && near(b->strength, 1.5f) && near(b->radius, 8) && b->line == 2);
    const Level3Light *c = &g_lights[2];
    CHECK(c->spot && vec_near(c->dir, vec3(0, -1, 0)) && near(c->cone_inner, 20.0f * SDL_PI_F / 180.0f) && near(c->cone_outer, 35.0f * SDL_PI_F / 180.0f));
    const Level3Light *d = &g_lights[3];
    CHECK(d->spot && vec_near(d->dir, vec3(0, 0, 1)) && near(d->cone_inner, 10.0f * SDL_PI_F / 180.0f) && near(d->cone_outer, 30.0f * SDL_PI_F / 180.0f));
    CHECK(near(d->g, 1) && near(d->r, 0) && near(d->strength, 2));
    CHECK(vec_near(g_lights[4].dir, vec3(1, 0, 0)));
}

static void test_places_and_settings(void)
{
    REQUIRE(parse("spawn 0 0 -24 yaw 180\n"
                  "point overlook 16 0 12 yaw -90\n"
                  "point patrol 1 0 1\n"
                  "point patrol 2 0 2\n"
                  "area exit 2 1 27  -2 -0.5 24.5\n"
                  "area ambush 0 0 0 1 1 1\n"
                  "area ambush 5 0 5 6 1 6\n"
                  "set fog 0.02\n"
                  "set sun 0.3 -1 0.2\n"
                  "set sky dusk\n"
                  "set title \"CRASH SITE # 1\"   # a '#' in quotes is text\n"));
    CHECK(g_level.has_spawn && vec_near(g_level.spawn, vec3(0, 0, -24)) && near(g_level.spawn_yaw, SDL_PI_F));
    CHECK(g_level.point_count == 3 && level3_find_point(&g_level, "overlook", 0) == 0 && near(g_points[0].yaw, -SDL_PI_F * 0.5f));
    CHECK(level3_find_point(&g_level, "patrol", 0) == 1 && level3_find_point(&g_level, "patrol", 2) == 2 && level3_find_point(&g_level, "patrol", 3) == -1);
    CHECK(vec_near(g_points[2].pos, vec3(2, 0, 2)) && g_points[2].line == 4 && near(g_points[2].yaw, 0.0f));
    const int exit_area = level3_find_area(&g_level, "exit", 0);
    REQUIRE(exit_area == 0);
    CHECK(vec_near(g_areas[0].lo, vec3(-2, -0.5f, 24.5f)) && vec_near(g_areas[0].hi, vec3(2, 1, 27)));   /* sorted */
    CHECK(level3_area_contains(&g_areas[0], vec3(0, 0, 25)) && level3_area_contains(&g_areas[0], vec3(2, 1, 27)));
    CHECK(!level3_area_contains(&g_areas[0], vec3(0, 0, 24)) && !level3_area_contains(&g_areas[0], vec3(0, 1.1f, 25)));
    CHECK(level3_find_area(&g_level, "ambush", 0) == 1 && level3_find_area(&g_level, "ambush", 2) == 2 && level3_find_area(&g_level, "none", 0) == -1);
    CHECK(g_level.setting_count == 4);
    CHECK(near(level3_setting_number(&g_level, SET_FOG, 0, 9.0f), 0.02f) && near(level3_setting_number(&g_level, SET_FOG, 1, 9.0f), 9.0f));
    CHECK(near(level3_setting_number(&g_level, SET_SUN, 1, 9.0f), -1.0f) && near(level3_setting_number(&g_level, SET_SKY, 0, 9.0f), 3.0f));
    const Level3Setting *title = level3_setting(&g_level, SET_TITLE);
    REQUIRE(title != NULL);
    CHECK(strcmp(title->text, "CRASH SITE # 1") == 0 && title->count == 0 && title->line == 11);
    /* A level with none of them. */
    REQUIRE(parse("box 0 0 0 1 1 1 mat wall\n"));
    CHECK(!g_level.has_spawn && level3_setting(&g_level, SET_FOG) == NULL && near(level3_setting_number(&g_level, SET_FOG, 0, 7.0f), 7.0f));
}

/* 'origin' moves everything read after it, and is not added to itself. */
static void test_origin(void)
{
    REQUIRE(parse("origin 100 10 1000\n"
                  "box 0 0 0 1 1 1 mat wall\n"
                  "cut 0 0 0  -1 1 0\n"
                  "prism 0 0 0 1 2 6 mat wall\n"
                  "room 0 0 0 4 2 4 mat wall thick 1\n"
                  "  gap north 2 2\n"
                  "  gap east 2 2\n"
                  "walker 1 0 1\n"
                  "light 1 1 1 radius 2\n"
                  "spot 0 5 0 aim 0 0 0 radius 9\n"
                  "spawn 1 0 1\n"
                  "point p 1 0 1\n"
                  "area a 0 0 0 1 1 1\n"
                  "steps 0 0 0 2 1 2 1 east mat wall\n"
                  "origin 1 0 0\n"
                  "walker 0 0 0\n"
                  "origin 0 0 0\n"
                  "walker 0 0 0\n"));
    CHECK(vec_near(g_brushes[0].mins, vec3(100, 10, 1000)) && g_brushes[0].plane_count == 7);
    CHECK(brush3_contains(&g_brushes[0], vec3(100.8f, 10.2f, 1000.5f), 0.0f) && !brush3_contains(&g_brushes[0], vec3(100.2f, 10.8f, 1000.5f), 0.0f));
    CHECK(near(g_brushes[1].mins.y, 10) && near(g_brushes[1].maxs.y, 12));
    CHECK(find_box(vec3(99, 10, 1004), vec3(101, 12, 1005), 10) >= 0 && find_box(vec3(103, 10, 1004), vec3(105, 12, 1005), 10) >= 0);   /* north, round its gap */
    CHECK(find_box(vec3(104, 10, 1000), vec3(105, 12, 1001), 10) >= 0 && find_box(vec3(104, 10, 1003), vec3(105, 12, 1004), 10) >= 0); /* east */
    CHECK(vec_near(g_things[0].pos, vec3(101, 10, 1001)) && vec_near(g_lights[0].pos, vec3(101, 11, 1001)));
    CHECK(vec_near(g_lights[1].dir, vec3(0, -1, 0)) && vec_near(g_level.spawn, vec3(101, 10, 1001)));
    CHECK(vec_near(g_points[0].pos, vec3(101, 10, 1001)) && vec_near(g_areas[0].lo, vec3(100, 10, 1000)) && vec_near(g_areas[0].hi, vec3(101, 11, 1001)));
    CHECK(find_box(vec3(100, 10, 1000), vec3(102, 11, 1002), 10) >= 0);
    CHECK(vec_near(g_things[1].pos, vec3(1, 0, 0)) && vec_near(g_things[2].pos, vec3(0, 0, 0)));
}

/* ---- Mistakes ------------------------------------------------------------- */

static void test_bad_solids(void)
{
    CHECK(refused("box 0 0 0 1 1 1 mat wall\nfrobnicate 1 2 3\n", 2, "unknown statement or kind of thing 'frobnicate'"));
    CHECK(refused("box 0 0 0 1 1\n", 1, "is missing"));
    CHECK(refused("box 0 0 0 1 1 x mat wall\n", 1, "must be a number, not 'x'"));
    CHECK(refused("box 0 0 0 1 1 1e9 mat wall\n", 1, "must be a number"));
    CHECK(refused("box 0 0 0 1 1 nan mat wall\n", 1, "must be a number"));
    CHECK(refused("\n\nbox 0 0 0 1 1 1\n", 3, "needs 'mat <material>'"));
    CHECK(refused("box 0 0 0 1 1 1 mat marble\n", 1, "unknown material 'marble'"));
    CHECK(refused("box 0 0 0 1 1 1 mat\n", 1, "a material is missing after 'mat'"));
    CHECK(refused("box 0 0 0 1 1 1 mat wall walls wall\n", 1, "'box' does not take 'walls'"));
    CHECK(refused("box 0 0 0 1 0 1 mat wall\n", 1, "no size along y"));
    CHECK(refused("block 0 0 0 1 -1 1 mat wall\n", 1, "every size must be above 0"));
    CHECK(refused("prism 0 0 0 1 2 2 mat wall\n", 1, "whole number, 3 to 22"));
    CHECK(refused("prism 0 0 0 1 2 6.5 mat wall\n", 1, "whole number"));
    CHECK(refused("prism 0 0 0 1 2 23 mat wall\n", 1, "whole number"));
    CHECK(refused("prism 0 0 0 0 2 6 mat wall\n", 1, "must be above 0"));
    CHECK(refused("cut 0 0 0 1 0 0\n", 1, "'cut' needs a 'box', 'block', 'prism' or 'ramp'"));
    CHECK(refused("box 0 0 0 1 1 1 mat wall\nlight 0 0 0 radius 1\ncut 0 0 0 1 0 0\n", 3, "'cut' needs"));
    CHECK(refused("box 0 0 0 1 1 1 mat wall\ncut 0 0 0 0 0 0\n", 2, "is zero"));
    CHECK(refused("box 0 0 0 1 1 1 mat wall\ncut 0 0 0 1 0\n", 2, "is missing"));
    CHECK(refused("box 0 0 0 1 1 1 mat wall\ncut 0 0 0 1 0 0 mat wall\n", 2, "'cut' does not take 'mat'"));
    CHECK(refused("box 0 0 0 1 1 1 mat wall\ncut -5 0 0 1 0 0\n", 2, "nothing of the solid is left"));
    CHECK(refused("steps 0 0 0 2 1 4 0 north mat wall\n", 1, "whole number, 1 to 64"));
    CHECK(refused("steps 0 0 0 2 1 4 65 north mat wall\n", 1, "whole number, 1 to 64"));
    CHECK(refused("steps 0 0 0 2 1 4 4 mat wall\n", 1, "the way up"));
    CHECK(refused("steps 0 0 0 2 1 4 4 ceil mat wall\n", 1, "the way up"));
    CHECK(refused("steps 0 0 0 2 0 4 4 north mat wall\n", 1, "no size"));
    CHECK(refused("steps 0 0 0 2 1 4 4 north\n", 1, "needs 'mat <material>'"));
    /* A brush takes 24 planes: a prism of 22 sides is full, and a cut more is refused. */
    CHECK(refused("prism 0 0 0 1 2 22 mat wall\ncut 0 1 0 0 1 0\n", 2, "already has 24 planes"));
}

static void test_bad_rooms(void)
{
    CHECK(refused("room 0 0 0 4 2 4\n", 1, "'room' needs its materials"));
    CHECK(refused("room 0 0 0 4 2 4 walls wall floor floor\n", 1, "'room' needs its materials"));
    CHECK(refused("room 0 0 0 4 0 4 mat wall\n", 1, "no size"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall thick 0\n", 1, "'thick' must be above 0"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall top floor\n", 1, "'room' does not take 'top'"));
    CHECK(refused("gap north 0 1\n", 1, "'gap' needs a 'room' or a 'wall' before it"));
    CHECK(refused("open ceil\n", 1, "'open' needs a 'room' before it"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\nbox 0 0 0 1 1 1 mat wall\ngap north 2 1\n", 3, "'gap' needs a 'room'"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\ngap up 2 1\n", 2, "the side (north, south, east, west, floor or ceil) is missing"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\ngap floor 2 1\n", 2, "its size along x is missing"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\ngap north 2\n", 2, "its width is missing"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\ngap north 2 0\n", 2, "must be above 0"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\ngap north 2 1 1 -1\n", 2, "sill not negative"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\ngap north 2 1 x\n", 2, "'gap' does not take 'x'"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\ngap north 2 1 1 0 9\n", 2, "'gap' does not take '9'"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\ngap north 4 2\n", 2, "3 to 5 is outside the north wall (0 to 4)"));
    CHECK(refused("origin 10 0 10\nroom 0 0 0 4 2 4 mat wall\ngap east -1 4\n", 3, "-3 to 1 is outside the east wall (0 to 4)"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\ngap north 2 1 2 0.5\n", 2, "above the top of the north wall"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\ngap north 2 1\ngap north 2.5 1\n", 3, "overlaps another gap of the north wall"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\nopen north\ngap north 2 1\n", 3, "the north wall is left out by 'open'"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\ngap north 2 1\nopen north\n", 3, "the north wall has a gap"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\nopen\n", 2, "a side (north"));
    CHECK(refused("room 0 0 0 4 2 4 mat wall\nopen ceil roof\n", 2, "'roof' is not a side"));
    CHECK(refused("default\n", 1, "'default' needs"));
    CHECK(refused("default top wall\n", 1, "'default' does not take 'top'"));
    CHECK(refused("default thick -1\n", 1, "'thick' must be above 0"));
    CHECK(refused("default walls\n", 1, "a material is missing after 'walls'"));
    CHECK(refused("origin 1 2\n", 1, "is missing"));
    CHECK(refused("origin 1 2 3 4\n", 1, "'origin' does not take '4'"));
    /* More gaps than a room keeps. */
    char text[1024] = "room 0 0 0 100 2 4 mat wall\n";
    for (int i = 0; i < LEVEL3_ROOM_GAPS + 1; i++) {
        char line[48];
        SDL_snprintf(line, sizeof line, "gap north %d 1\n", 2 + i * 3);
        SDL_strlcat(text, line, sizeof text);
    }
    CHECK(refused(text, LEVEL3_ROOM_GAPS + 2, "more than 16 gaps"));
}

static void test_bad_things_and_places(void)
{
    CHECK(refused("walker 1 2\n", 1, "'walker': its place (x y z) is missing"));
    CHECK(refused("walker 1 2 3 yaw\n", 1, "the yaw in degrees is missing"));
    CHECK(refused("walker 1 2 3 speed 4\n", 1, "'walker' does not take 'speed'"));
    CHECK(refused("walker 1 2 3 breed\n", 1, "'breed': a word is missing (one of: hound)"));
    CHECK(refused("walker 1 2 3 breed wolf\n", 1, "'breed': 'wolf' is not one of: hound"));
    CHECK(refused("door 1 2 3 size 1 2\n", 1, "'size' takes 3 numbers: one is missing"));
    CHECK(refused("door 1 2 3 size 1 2 lock\n", 1, "'size' takes 3 numbers: 'lock' is not a number"));
    CHECK(refused("door 1 2 3 lock red lock blue\n", 1, "'lock' is given twice"));
    CHECK(refused("door 1 2 3 name\n", 1, "a name is missing"));
    CHECK(refused("door 1 2 3 name a+b\n", 1, "'a+b' is not a name"));
    CHECK(refused("door 1 2 3 name abcdefghijklmnopqrstuvwxyz0123456\n", 1, "is not a name"));
    CHECK(refused("walker 0 0 0 a 1 b 1 c 1 d 1 e 1 f 1 breed hound lock red size 1 1 1\n", 1, "more than 8 named values"));
    CHECK(refused("light 0 0 0\n", 1, "'light' needs 'radius <metres>'"));
    CHECK(refused("light 0 0 0 radius 0\n", 1, "the radius must be above 0"));
    CHECK(refused("light 0 0 0 radius 5 color 1 1\n", 1, "the colour (r g b) is missing"));
    CHECK(refused("light 0 0 0 radius 5 color 1 -1 1\n", 1, "no negative part"));
    CHECK(refused("light 0 0 0 radius 5 strength -1\n", 1, "must not be negative"));
    CHECK(refused("light 0 0 0 radius 5 cone 10 20\n", 1, "'light' does not take 'cone'"));
    CHECK(refused("spot 0 0 0 radius 5 dir 0 0 0\n", 1, "'dir' gives no direction"));
    CHECK(refused("spot 0 0 0 radius 5 aim 0 0 0\n", 1, "'aim' gives no direction"));
    CHECK(refused("spot 0 0 0 radius 5 cone 30 20\n", 1, "0 < inner <= outer < 180"));
    CHECK(refused("spot 0 0 0 radius 5 cone 30\n", 1, "outer angle is missing"));
    CHECK(refused("spot 0 0 0 radius 5 beam 3\n", 1, "'spot' does not take 'beam'"));
    CHECK(refused("spawn 0 0\n", 1, "is missing"));
    CHECK(refused("spawn 0 0 0 facing 90\n", 1, "'spawn' does not take 'facing'"));
    CHECK(refused("spawn 0 0 0 yaw 90 more\n", 1, "'spawn' does not take 'more'"));
    CHECK(refused("spawn 0 0 0\nspawn 1 1 1\n", 2, "a second 'spawn'"));
    CHECK(refused("point 1 2 3\n", 1, "is missing"));   /* '1' is taken as the name */
    CHECK(refused("point a/b 1 2 3\n", 1, "'a/b' is not a name"));
    CHECK(refused("point\n", 1, "a name is missing"));
    CHECK(refused("area exit 0 0 0 1 1\n", 1, "the second corner (x y z) is missing"));
    CHECK(refused("area exit 0 0 0 1 1 1 1\n", 1, "'area' does not take '1'"));
    CHECK(refused("set\n", 1, "a setting's name is missing"));
    CHECK(refused("set gravity 9.8\n", 1, "unknown setting 'gravity'"));
    CHECK(refused("set fog\n", 1, "'fog' takes 1 number: one is missing"));
    CHECK(refused("set fog 1 2\n", 1, "'2' is one value too many"));
    CHECK(refused("set sun 1 2\n", 1, "'sun' takes 3 numbers"));
    CHECK(refused("set fog 1\nset fog 2\n", 2, "'fog' is set twice"));
    CHECK(refused("set title CRASH\n", 1, "'title' takes a text in"));
    CHECK(refused("set title \"CRASH\n", 1, "closing quote is missing"));
    CHECK(refused("set title \"A\" B\n", 1, "'B' is one value too many"));
    CHECK(refused("", 0, "the level is empty"));
    CHECK(refused("# only a comment\n\n   \n", 0, "the level is empty"));
}

/* ---- Limits --------------------------------------------------------------- */

/* A mistake on the last line leaves the level that was loaded exactly as it was. */
static void test_mistake_keeps_level(void)
{
    static Brush3 brushes_before[MAX_BRUSHES];
    static Level3Thing things_before[MAX_THINGS];
    REQUIRE(parse("room 0 0 0 4 2 4 mat wall\nwalker 1 0 1 breed hound\nlight 0 1 0 radius 3\nspawn 1 0 1\nset fog 0.5\n"));
    SDL_memcpy(brushes_before, g_brushes, sizeof g_brushes);   /* sizeof an ARRAY: all of its bytes */
    SDL_memcpy(things_before, g_things, sizeof g_things);
    /* Copies by SDL_memcpy, not '=': the bytes are compared below, and only
     * a byte copy is sure to carry a struct's padding too. */
    Level3 before;
    Level3Light light_before;
    Level3Setting setting_before;
    SDL_memcpy(&before, &g_level, sizeof before);
    SDL_memcpy(&light_before, &g_lights[0], sizeof light_before);
    SDL_memcpy(&setting_before, &g_settings[0], sizeof setting_before);
    /* Many good lines that would overwrite everything, then one bad one. */
    Level3Error err;
    CHECK(!level3_parse(&g_level,
                        "box 50 0 50 60 9 60 mat stone\nbox 0 0 0 1 1 1 mat stone\nwalker 9 9 9\nlight 9 9 9 radius 9\nspawn 9 9 9\nset fog 0.9\n"
                        "point p 0 0 0\narea a 0 0 0 1 1 1\nbox 0 0 0 1 1 1 mat nothing\n",
                        &WORDS, &err));
    CHECK(err.line == 9 && strcmp(err.message, "line 9: unknown material 'nothing'") == 0);
    CHECK(same_bytes(&before, &g_level, sizeof before));
    CHECK(same_bytes(brushes_before, g_brushes, sizeof g_brushes) && same_bytes(things_before, g_things, sizeof g_things));
    CHECK(same_bytes(&light_before, &g_lights[0], sizeof light_before) && same_bytes(&setting_before, &g_settings[0], sizeof setting_before));
    /* A NULL error is allowed, and the same text read twice gives the same bytes. */
    CHECK(!level3_parse(&g_level, "nonsense\n", &WORDS, NULL));
    REQUIRE(level3_parse(&g_level, "room 0 0 0 4 2 4 mat wall\nwalker 1 0 1 breed hound\nlight 0 1 0 radius 3\nspawn 1 0 1\nset fog 0.5\n", &WORDS, NULL));
    CHECK(same_bytes(brushes_before, g_brushes, sizeof g_brushes) && same_bytes(things_before, g_things, sizeof g_things));
    /* level3_clear empties the counts and keeps the arrays. */
    level3_clear(&g_level);
    CHECK(g_level.brush_count == 0 && g_level.thing_count == 0 && !g_level.has_spawn && g_level.brushes == g_brushes && g_level.brush_max == MAX_BRUSHES);
}

/* Arrays smaller than the file: what fits is written, the rest counted, nothing past the end. */
static void test_small_arrays(void)
{
    const char *text = "room 0 0 0 4 2 4 mat wall\nwalker 0 0 0\nwalker 1 0 0\nwalker 2 0 0\nlight 0 0 0 radius 1\nlight 1 0 0 radius 1\n"
                       "point a 0 0 0\npoint b 0 0 0\narea a 0 0 0 1 1 1\narea b 0 0 0 1 1 1\nset fog 1\nset sky dusk\nspawn 1 0 1\n";
    fresh_level();
    g_level.brush_max = 4;
    g_level.thing_max = 2;
    g_level.light_max = 1;
    g_level.point_max = 1;
    g_level.area_max = 1;
    g_level.setting_max = 1;
    SDL_memset(g_brushes, 0x5A, sizeof g_brushes);
    SDL_memset(g_things, 0x5A, sizeof g_things);
    REQUIRE(level3_parse(&g_level, text, &WORDS, &g_err));
    CHECK(g_level.brush_count == 4 && g_level.brush_dropped == 2 && g_level.thing_count == 2 && g_level.thing_dropped == 1);
    CHECK(g_level.light_count == 1 && g_level.light_dropped == 1 && g_level.point_count == 1 && g_level.point_dropped == 1);
    CHECK(g_level.area_count == 1 && g_level.area_dropped == 1 && g_level.setting_count == 1 && g_level.setting_dropped == 1);
    CHECK(level3_dropped(&g_level) == 7 && g_level.has_spawn);
    /* The record after the last one that fits still holds the bytes put there. */
    const unsigned char *after_brushes = (const unsigned char *)&g_brushes[4], *after_things = (const unsigned char *)&g_things[2];
    CHECK(after_brushes[0] == 0x5A && after_brushes[sizeof(Brush3) - 1] == 0x5A && after_things[0] == 0x5A);
    CHECK(vec_near(g_things[1].pos, vec3(1, 0, 0)) && level3_setting(&g_level, SET_FOG) != NULL && level3_setting(&g_level, SET_SKY) == NULL);
    /* No arrays at all: everything is counted as dropped, nothing is written. */
    Level3 none;
    SDL_zero(none);
    REQUIRE(level3_parse(&none, text, &WORDS, &g_err));
    CHECK(none.brush_count == 0 && none.brush_dropped == 6 && none.thing_dropped == 3 && none.setting_dropped == 2 && none.has_spawn);
    /* An array with room and no pointer is the caller's mistake. */
    none.thing_max = 4;
    CHECK(!level3_parse(&none, text, &WORDS, &g_err) && g_err.line == 0 && strstr(g_err.message, "array of things") != NULL);
    none.thing_max = -1;
    CHECK(!level3_parse(&none, text, &WORDS, &g_err) && g_err.line == 0);
    CHECK(!level3_parse(NULL, text, &WORDS, &g_err) && !level3_parse(&g_level, NULL, &WORDS, &g_err) && !level3_parse(&g_level, text, NULL, &g_err));
}

static void test_long_lines(void)
{
    /* A line of exactly the most bytes is read; one more is refused. */
    static char text[LEVEL3_MAX_LINE * 2];
    const char *start = "box 0 0 0 1 1 1 mat wall ";
    const size_t n = SDL_strlen(start);
    SDL_memset(text, ' ', sizeof text);
    SDL_memcpy(text, start, n);
    text[LEVEL3_MAX_LINE - 1] = '\n';
    text[LEVEL3_MAX_LINE] = '\0';
    CHECK(parse(text));
    text[LEVEL3_MAX_LINE - 1] = ' ';
    text[LEVEL3_MAX_LINE] = '\n';
    text[LEVEL3_MAX_LINE + 1] = '\0';
    CHECK(refused(text, 1, "the line is longer than 511 bytes"));
    /* A comment may be as long as it likes. */
    SDL_memset(text, 'x', sizeof text);
    SDL_memcpy(text, start, n);
    text[n] = '#';
    text[sizeof text - 2] = '\n';
    text[sizeof text - 1] = '\0';
    CHECK(parse(text));
    /* A text setting has its own limit. */
    static char set[LEVEL3_TEXT_LEN + 32];
    SDL_memset(set, 'A', sizeof set);
    SDL_memcpy(set, "set title \"", 11);
    set[11 + LEVEL3_TEXT_LEN - 1] = '"';
    set[11 + LEVEL3_TEXT_LEN] = '\0';
    CHECK(parse(set) && SDL_strlen(g_settings[0].text) == (size_t)LEVEL3_TEXT_LEN - 1);
    set[11 + LEVEL3_TEXT_LEN - 1] = 'A';
    set[11 + LEVEL3_TEXT_LEN] = '"';
    set[11 + LEVEL3_TEXT_LEN + 1] = '\0';
    CHECK(refused(set, 1, "the text is longer than 95 bytes"));
    /* A level of many brushes: 64 steps in one line, four lines. */
    REQUIRE(parse("steps 0 0 0 64 8 2 64 east mat stone\nsteps 0 0 2 64 8 4 64 east mat stone\n"
                  "steps 0 0 4 64 8 6 64 west mat stone\nsteps 0 0 6 64 8 8 64 west mat stone\n"));
    CHECK(g_level.brush_count == 256 && g_level.brush_dropped == 0);
}

/* Tables with a mistake of the game's are refused before the text is read (line 0). */
static void test_bad_tables(void)
{
    const char *text = "box 0 0 0 1 1 1 mat wall\n";
    fresh_level();
    Level3Words w = WORDS;
    static const Level3Kind kinds_statement[] = { { "walker", 1, NULL, 0 }, { "room", 2, NULL, 0 } };
    w.kinds = kinds_statement;
    w.kind_count = 2;
    CHECK(!level3_parse(&g_level, text, &w, &g_err) && g_err.line == 0 && strstr(g_err.message, "kind 'room' is a statement") != NULL);
    w = WORDS;
    static const Level3Word twice[] = { { "wall", 1 }, { "wall", 2 } };
    w.materials = twice;
    w.material_count = 2;
    CHECK(!level3_parse(&g_level, text, &w, &g_err) && g_err.line == 0 && strstr(g_err.message, "materials has 'wall' twice") != NULL);
    static const Level3Word bad_word[] = { { "two words", 1 } }, null_word[] = { { NULL, 1 } };
    w.materials = bad_word;
    w.material_count = 1;
    CHECK(!level3_parse(&g_level, text, &w, &g_err) && strstr(g_err.message, "word 0 is not a name") != NULL);
    w.materials = null_word;
    CHECK(!level3_parse(&g_level, text, &w, &g_err) && g_err.line == 0);
    w.materials = NULL;
    CHECK(!level3_parse(&g_level, text, &w, &g_err) && strstr(g_err.message, "table of materials is NULL") != NULL);
    w = WORDS;
    static const Level3Key key_yaw[] = { LEVEL3_KEY_NUMBERS("yaw", 1, 1, 1) }, key_count[] = { LEVEL3_KEY_NUMBERS("size", 1, 1, 5) };
    static const Level3Key key_text[] = { { "say", 1, LEVEL3_WORD, 0, 0, NULL, 0 } };   /* a word key with no list of words */
    w.key_count = 1;
    w.keys = key_yaw;
    CHECK(!level3_parse(&g_level, text, &w, &g_err) && strstr(g_err.message, "key 'yaw' is a word of the level format") != NULL);
    w.keys = key_count;
    CHECK(!level3_parse(&g_level, text, &w, &g_err) && strstr(g_err.message, "'size' must take 1 to 4 numbers") != NULL);
    w.keys = key_text;
    CHECK(!level3_parse(&g_level, text, &w, &g_err) && g_err.line == 0 && strstr(g_err.message, "'say' has no list of words") != NULL);
    w = WORDS;
    static const Level3Key set_count[] = { LEVEL3_KEY_NUMBERS("fog", 1, 0, 0) };
    w.settings = set_count;
    w.setting_count = 1;
    CHECK(!level3_parse(&g_level, text, &w, &g_err) && strstr(g_err.message, "settings: 'fog' must take") != NULL);
    w.setting_count = LEVEL3_MAX_SETTING_WORDS + 1;
    static Level3Key many[LEVEL3_MAX_SETTING_WORDS + 1];
    static char names[LEVEL3_MAX_SETTING_WORDS + 1][8];
    for (int i = 0; i <= LEVEL3_MAX_SETTING_WORDS; i++) {
        SDL_snprintf(names[i], sizeof names[i], "s%d", i);
        many[i] = (Level3Key)LEVEL3_KEY_NUMBERS(names[i], i, 1, 1);
    }
    w.settings = many;
    CHECK(!level3_parse(&g_level, text, &w, &g_err) && strstr(g_err.message, "more than 64 settings") != NULL);
    w.setting_count = LEVEL3_MAX_SETTING_WORDS;   /* exactly the most: read, and the last one usable */
    CHECK(level3_parse(&g_level, "set s63 5\n", &w, &g_err) && near(level3_setting_number(&g_level, 63, 0, 0.0f), 5.0f));
    /* A game with no tables at all can still read the reader's own statements. */
    const Level3Words nothing = { 0 };
    CHECK(level3_parse(&g_level, "light 0 0 0 radius 1\nspawn 0 0 0\n", &nothing, &g_err) && g_level.light_count == 1);
    CHECK(!level3_parse(&g_level, "box 0 0 0 1 1 1 mat wall\n", &nothing, &g_err) && g_err.line == 1);
}

/* Nonsense never crashes the reader, and a refusal always says why. */
static void test_garbage_never_crashes(void)
{
    static const char *const PIECES[] = { "box", "block", "prism", "cut", "steps", "room", "gap", "open", "default", "origin", "light", "spot", "spawn",
                                          "point", "area", "set", "walker", "door", "mat", "wall", "floor", "north", "east", "ceil", "thick", "yaw",
                                          "name", "size", "lock", "breed", "hound", "radius", "color", "cone", "aim", "dir", "fog", "sun", "title",
                                          "ramp", "turn", "repeat", "step", "define", "end", "place", "g1", "lintel", "roof", "\"q\"", "\"", "#", "\n", "\n", "\n", "0", "1", "-2.5", "4", "1e30", "x", "\\", "\t", "\r\n" };
    Uint32 seed = 12345u;
    for (int round = 0; round < 3000; round++) {
        char text[1200];
        size_t n = 0;
        const int words = 1 + (int)((seed >> 8) % 80u);
        for (int w = 0; w < words && n + 40 < sizeof text; w++) {
            seed = seed * 1664525u + 1013904223u;   /* a small generator of the test's own: the same nonsense every run */
            const char *piece = PIECES[(seed >> 10) % SDL_arraysize(PIECES)];
            if ((seed >> 28) == 0) {
                text[n++] = (char)(1 + ((seed >> 16) % 255u));   /* any byte but 0 */
            } else {
                const size_t len = SDL_strlen(piece);
                SDL_memcpy(text + n, piece, len);
                n += len;
            }
            if (piece[0] != '\n') text[n++] = ' ';
        }
        text[n] = '\0';
        fresh_level();
        g_level.brush_max = 8;   /* small, so room for a write past the end to be caught by a sanitizer */
        g_err.message[0] = '\0';
        if (!level3_parse(&g_level, text, &WORDS, &g_err)) CHECK(g_err.message[0] != '\0');
        CHECK(g_level.brush_count <= 8);
    }
}

/* A good level with one byte changed or its end cut off: read or refused,
 * never a crash, and a refusal always names a line of the text. */
static void test_damaged_level(void)
{
    static const char GOOD[] = "default thick 0.25 walls wall floor floor ceil ceiling\n"
                               "room -6 0 -12 6 4 0   # the hall\n"
                               "  gap north 0 2.5 3\n"
                               "  open ceil\n"
                               "box 0 0 0 1 1 1 mat stone top floor\n"
                               "cut 0 0 0 -1 1 0\n"
                               "steps 0 0 0 2 1 4 4 north mat stone\n"
                               "door 0 0 0 size 2.5 3 0.2 lock red name gate\n"
                               "spot 0 5 0 aim 1 0 0 radius 6 cone 20 30\n"
                               "spawn 0 0 -9 yaw 90\n"
                               "area exit 0 0 0 1 1 1\n"
                               "set title \"A # B\"\n";
    static const char BYTES[] = "0123456789 .-\n\"#xw";
    REQUIRE(parse(GOOD));
    Uint32 seed = 777u;
    int read = 0, refused_count = 0;
    for (int round = 0; round < 4000; round++) {
        char text[sizeof GOOD];   /* sizeof an array: its bytes, the '\0' included */
        SDL_memcpy(text, GOOD, sizeof GOOD);
        seed = seed * 1664525u + 1013904223u;
        const size_t at = (seed >> 8) % (sizeof GOOD - 1);
        if ((seed >> 30) == 0) text[at] = '\0';                                   /* the file cut off here: half written */
        else text[at] = BYTES[(seed >> 20) % (sizeof BYTES - 1)];
        fresh_level();
        if (level3_parse(&g_level, text, &WORDS, &g_err)) {
            read++;
        } else {
            refused_count++;
            CHECK(g_err.message[0] != '\0' && g_err.line >= 0 && g_err.line <= 12 && g_level.brush_count == 0);
        }
    }
    CHECK(read > 0 && refused_count > 0);
}

/* ---- Files and the watch -------------------------------------------------- */

/* Writes 'text' to 'path', replacing what was there. */
static bool write_file(const char *path, const char *text)
{
    return SDL_SaveFile(path, text, SDL_strlen(text));
}

static void test_load_file(void)
{
    char path[1024];   /* asset_path writes at most sizeof path bytes */
    REQUIRE(asset_path(path, sizeof path, "test_level3d.level"));
    REQUIRE(write_file(path, "room 0 0 0 4 2 4 mat wall\nspawn 1 0 1\n"));
    fresh_level();
    CHECK(level3_load(&g_level, path, &WORDS, &g_err) && g_level.brush_count == 6 && g_level.has_spawn && g_err.message[0] == '\0');
    /* A mistake: the file's name, the line, the reason; the level is kept. */
    REQUIRE(write_file(path, "room 0 0 0 4 2 4 mat wall\nwalker 1 0 1 breed wolf\n"));
    CHECK(!level3_load(&g_level, path, &WORDS, &g_err) && g_err.line == 2);
    CHECK(strcmp(g_err.message, "test_level3d.level: line 2: 'breed': 'wolf' is not one of: hound") == 0);
    CHECK(g_level.brush_count == 6 && g_level.has_spawn);
    /* A file emptied by an editor on its way to a save is not a level. */
    REQUIRE(write_file(path, ""));
    CHECK(!level3_load(&g_level, path, &WORDS, &g_err) && strstr(g_err.message, "test_level3d.level: the level is empty") != NULL && g_level.brush_count == 6);
    /* A zero byte: not a text. */
    REQUIRE(SDL_SaveFile(path, "box 0 0 0\0 1 1 1 mat wall\n", 25));
    CHECK(!level3_load(&g_level, path, &WORDS, &g_err) && strstr(g_err.message, "a zero byte") != NULL);
    SDL_RemovePath(path);
    CHECK(!level3_load(&g_level, path, &WORDS, &g_err) && g_err.line == 0 && strstr(g_err.message, "test_level3d.level: cannot read the file") != NULL);
    CHECK(!level3_load(&g_level, NULL, &WORDS, &g_err) && !level3_load(&g_level, path, &WORDS, NULL));
    CHECK(g_level.brush_count == 6);
}

static void test_filewatch(void)
{
    char path[1024];
    REQUIRE(asset_path(path, sizeof path, "test_filewatch.level"));
    SDL_RemovePath(path);
    FileWatch w;
    /* Paths that cannot be watched. */
    static char too_long[FILEWATCH_PATH_SIZE + 8];
    SDL_memset(too_long, 'a', sizeof too_long - 1);
    CHECK(!filewatch_init(&w, NULL, 100) && !filewatch_poll(&w, 0));
    CHECK(!filewatch_init(&w, too_long, 100) && w.path[0] == '\0' && !filewatch_poll(&w, 0));
    /* A file that is not there yet: no change until it is, and then once. */
    REQUIRE(filewatch_init(&w, path, 100));
    CHECK(!w.heard.exists && !filewatch_poll(&w, 0) && !filewatch_poll(&w, 100));
    REQUIRE(write_file(path, "one\n"));
    CHECK(filewatch_stamp(path).exists && filewatch_stamp(path).size == 4 && !filewatch_stamp("").exists && !filewatch_stamp(NULL).exists);
    CHECK(!filewatch_poll(&w, 150));   /* not due: the last look was at 100 */
    CHECK(!filewatch_poll(&w, 200));   /* seen for the first time: not settled */
    CHECK(filewatch_poll(&w, 300));    /* the same on two looks: changed */
    CHECK(!filewatch_poll(&w, 400) && !filewatch_poll(&w, 500));   /* said once */
    /* A save in two steps (emptied, then written) between looks: one change. */
    REQUIRE(write_file(path, ""));
    CHECK(!filewatch_poll(&w, 600));
    REQUIRE(write_file(path, "one two three\n"));
    CHECK(!filewatch_poll(&w, 700));   /* it changed again since the last look */
    CHECK(filewatch_poll(&w, 800) && w.heard.size == 14);
    CHECK(!filewatch_poll(&w, 900));
    /* Removed (an editor that writes a new file and renames it): never "changed" while missing. */
    SDL_RemovePath(path);
    CHECK(!filewatch_poll(&w, 1000) && !filewatch_poll(&w, 1100) && !filewatch_poll(&w, 1200) && !w.heard.exists);
    REQUIRE(write_file(path, "one two three\n"));   /* back, with the bytes it had */
    CHECK(!filewatch_poll(&w, 1300) && filewatch_poll(&w, 1400) && !filewatch_poll(&w, 1500));
    /* A watch started on a file that is there hears nothing until a save. */
    REQUIRE(filewatch_init(&w, path, 0));   /* 0: a look at every poll */
    CHECK(w.heard.exists && !filewatch_poll(&w, 0) && !filewatch_poll(&w, 0));
    REQUIRE(write_file(path, "four\n"));
    CHECK(!filewatch_poll(&w, 0) && filewatch_poll(&w, 0) && !filewatch_poll(&w, 0));
    /* A folder is not a file. */
    const char *folder = SDL_GetBasePath();   /* SDL's own string: not ours to free */
    CHECK(folder == NULL || !filewatch_stamp(folder).exists);
    SDL_RemovePath(path);
}

/* The two together, as a game uses them: a bad save keeps the level and
 * shows the mistake; the next good save is loaded. */
static void test_reload_on_save(void)
{
    char path[1024];
    REQUIRE(asset_path(path, sizeof path, "test_reload.level"));
    REQUIRE(write_file(path, "room 0 0 0 4 2 4 mat wall\n"));
    fresh_level();
    FileWatch w;
    REQUIRE(level3_load(&g_level, path, &WORDS, &g_err) && filewatch_init(&w, path, 0));
    int loads = 1, mistakes = 0;
    /* Each save has another length: a watch tells files apart by time and
     * size, and two saves in one tick of the disc's clock have the same time. */
    static const char *const SAVES[] = { "room 0 0 0 4 2 4 mat wall\n  gap north 2 1 1\n",                /* 8 brushes */
                                         "room 0 0 0 4 2 4 mat wall\n  gap north 99 1 1\n",               /* a mistake */
                                         "room 0 0 0 4 2 4 mat wall\n  gap north 2 1 1\n  open ceil\n" };   /* 7 brushes */
    static const int BRUSHES[] = { 8, 8, 7 };   /* after each save: the bad one keeps what was there */
    for (int s = 0; s < 3; s++) {
        REQUIRE(write_file(path, SAVES[s]));
        int changes = 0;
        for (int look = 0; look < 4; look++) {
            if (!filewatch_poll(&w, 0)) continue;
            changes++;
            if (level3_load(&g_level, path, &WORDS, &g_err)) loads++;
            else mistakes++;
        }
        CHECK(changes == 1 && g_level.brush_count == BRUSHES[s]);
    }
    CHECK(loads == 3 && mistakes == 1);
    SDL_RemovePath(path);
}

int main(void)
{
    printf("test_level3d_text\n");
    test_solids();
    test_steps();
    test_room_plain();
    test_room_gaps();
    test_things();
    test_lights();
    test_places_and_settings();
    test_origin();
    test_bad_solids();
    test_bad_rooms();
    test_bad_things_and_places();
    test_mistake_keeps_level();
    test_small_arrays();
    test_long_lines();
    test_bad_tables();
    test_garbage_never_crashes();
    test_damaged_level();
    test_load_file();
    test_filewatch();
    test_reload_on_save();
    return test_finish();
}
