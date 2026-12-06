/* =============================================================================
 * game/lab_city_plan.c: the CITY PLAN lab: a town's plan from a seed
 *
 * What it shows: systems/cityplan.h, a generator that lays out a town (its
 * roads, the blocks they enclose and the lots along them, each with a use)
 * from a seed, as DATA. Here the data is drawn flat from above in the lit
 * pass: the ground green, water blue, the roads grey by kind (main roads
 * darkest, footpaths palest) with pale pavements, and every lot a quad in
 * its use's colour (terraces red, semi-detached light green, detached
 * green, shops orange, offices blue, apartments purple, industry browns,
 * parks dark green, schools gold, the square pale grey). Some seeds have a
 * coast to the east or a lake, which the town keeps off.
 *
 * FIRE: the next seed. ALT: the next size (village, town, large town,
 * city). MOVE pans, the wheel zooms; left alone the view turns slowly.
 *
 * The state is only the seed, the size and the camera. The plan itself
 * (about 4 MB) lives on the DRAW side (a file-scope static), made again
 * when the seed or size it was made for differs from the state's: making
 * it is a pure function of the two, so the rules stay pure and the state
 * small. The self-check plays the lab and then checks the plan the lab
 * ends on: counts, every lot fronting its road on the pavement's edge,
 * inside the radius and off the water.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/math.h"
#include "render/font.h"
#include "render3d/orient3d.h"
#include "systems/cityplan.h"
#include "game/labs_gpu.h"

typedef struct LabCityPlan {
    Uint64 seed;                    /* the plan shown */
    int    size;                    /* a CitySize */
    float  x, z, prev_x, prev_z;    /* the point looked at, metres (prev_: last tick's, for smooth drawing) */
    float  zoom, prev_zoom;         /* the eye's distance, in town radii */
    float  turn, prev_turn;         /* the view's turn about the up axis, radians */
    int    presses;                 /* FIRE and ALT presses (the tests read it) */
} LabCityPlan;

/* Starts the lab: the first seed, a town, the whole of it in view. */
static void lab_city_plan_start(LabCityPlan *s, Uint64 seed);

/* One tick: FIRE and ALT change the plan, MOVE and the wheel the view. */
static void lab_city_plan_update(LabCityPlan *s, const LabTick *t);

/* Makes the plan when the state names another, draws it from above in the
 * lit pass, and its counts over it. */
static void lab_city_plan_draw(const LabCityPlan *s, Renderer *r, float alpha, float time);

/* Pans round in a slow circle, and changes the seed and the size now and then. */
static void lab_city_plan_bot(const LabCityPlan *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const Uint64 FIRST_SEED = 1;
static const float PAN_RATE    = 0.6f;     /* a full push pans this many town radii a second, at zoom 1 */
static const float TURN_DRIFT  = 0.04f;    /* the view's own turn, radians a second */
static const float ZOOM_START  = 2.1f;
static const float ZOOM_MIN    = 0.12f;
static const float ZOOM_MAX    = 3.0f;
static const float ZOOM_RATE   = 0.12f;    /* a wheel notch changes the distance by this share */
static const float PITCH       = 1.3f;     /* how steeply the view looks down */
static const float VIEW_FOV    = 1.0f;
static const float LIFT_LOT    = 0.4f;     /* lots, pavements and carriageways stand this far over the ground */
static const float LIFT_WALK   = 0.8f;     /* (whole metres: they are seen from a kilometre up) */
static const float LIFT_ROAD   = 1.2f;
static const float LOT_INSET   = 0.6f;     /* lots are drawn this much smaller, so their edges show */
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 960.0f;
static const float HUD_SIZE    = 22.0f;
static const float HUD_STEP    = 34.0f;

/* Colours: art direction, so they stay in code. */
static const Color GROUND = { 0.30f, 0.42f, 0.22f, 1 };
static const Color WATER  = { 0.16f, 0.32f, 0.52f, 1 };
static const Color WALK   = { 0.62f, 0.62f, 0.60f, 1 };
static const Color ROADS[CITYPLAN_ROAD_KIND_COUNT] = {
    { 0.16f, 0.16f, 0.17f, 1 }, { 0.22f, 0.21f, 0.20f, 1 }, { 0.32f, 0.32f, 0.33f, 1 },
    { 0.40f, 0.39f, 0.37f, 1 }, { 0.28f, 0.27f, 0.25f, 1 }, { 0.70f, 0.66f, 0.55f, 1 },
};
static const Color USES[CITYPLAN_USE_COUNT] = {
    { 0.36f, 0.62f, 0.30f, 1 }, { 0.62f, 0.80f, 0.45f, 1 }, { 0.78f, 0.36f, 0.32f, 1 }, { 0.58f, 0.38f, 0.70f, 1 },
    { 0.95f, 0.62f, 0.22f, 1 }, { 0.30f, 0.62f, 0.90f, 1 }, { 0.95f, 0.92f, 0.70f, 1 }, { 0.90f, 0.45f, 0.60f, 1 },
    { 0.95f, 0.80f, 0.25f, 1 }, { 0.62f, 0.52f, 0.45f, 1 }, { 0.50f, 0.40f, 0.34f, 1 }, { 0.34f, 0.25f, 0.20f, 1 },
    { 0.14f, 0.40f, 0.16f, 1 }, { 0.80f, 0.80f, 0.78f, 1 }, { 0.48f, 0.48f, 0.50f, 1 }, { 0.45f, 0.58f, 0.20f, 1 },
};
static const Color HUD_TEXT = { 0.85f, 0.92f, 1.0f, 1.0f };

/* ---- The water some seeds have ------------------------------------------------- */

/* A coast to the east (x past 'coast') and a round lake; 0 for none. */
typedef struct LabWater {
    float coast;      /* metres east of the centre; 0: no coast */
    Vec2  lake;       /* the lake's centre ... */
    float lake_r;     /* ... and radius; 0: no lake */
} LabWater;

static LabWater water_for(Uint64 seed, float radius)
{
    LabWater w = { 0.0f, vec2(0.0f, 0.0f), 0.0f };
    if (seed % 3 == 0) w.coast = radius * 0.75f;
    if (seed % 3 == 1) {
        w.lake = vec2(radius * 0.35f, -radius * 0.3f);
        w.lake_r = radius * 0.12f;
    }
    return w;
}

static bool lab_water(const void *ctx, float x, float z)
{
    const LabWater *w = ctx;
    const float dx = x - w->lake.x, dz = z - w->lake.y;
    return (w->coast > 0.0f && x > w->coast) || (w->lake_r > 0.0f && dx * dx + dz * dz < w->lake_r * w->lake_r);
}

/* ---- The plan: the draw side's own ------------------------------------------------ */

static CityPlan g_plan;        /* about 4 MB: static, never in the state */
static LabWater g_water;
static bool     g_made;
static Uint64   g_seed;
static int      g_size;

/* Makes the plan for (seed, size) unless it is the one already made. */
static void plan_make(Uint64 seed, int size)
{
    if (g_made && g_seed == seed && g_size == size) return;
    static const float RADII[CITYPLAN_SIZE_COUNT] = { 350.0f, 800.0f, 1300.0f, 2000.0f };   /* the lab's, one for each size */
    CityPlanDesc d = cityplan_desc_default(seed);
    d.size = (CitySize)size;
    d.radius = RADII[size];
    g_water = water_for(seed, d.radius);
    d.water = lab_water;
    d.water_ctx = &g_water;
    if (g_water.coast > 0.0f) {
        d.has_coast = true;
        d.coast = vec2(1.0f, 0.0f);
    }
    (void)cityplan_generate(&d, &g_plan);
    g_made = true;
    g_seed = seed;
    g_size = size;
}

/* ---- The rules ------------------------------------------------------------------ */

static void lab_city_plan_start(LabCityPlan *s, Uint64 seed)
{
    (void)seed;   /* the lab's own seeds count up from FIRST_SEED, so the first picture is always the same */
    s->seed = FIRST_SEED;
    s->size = CITYPLAN_SIZE_TOWN;
    s->zoom = s->prev_zoom = ZOOM_START;
}

static void lab_city_plan_update(LabCityPlan *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_x = s->x;
    s->prev_z = s->z;
    s->prev_zoom = s->zoom;
    s->prev_turn = s->turn;
    if (input_pressed(in, ACTION_FIRE)) {
        s->seed++;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->size = (s->size + 1) % CITYPLAN_SIZE_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, 1, (float)GAME_WIDTH * 0.5f);
    }
    /* MOVE pans across the picture (up is away from the eye), scaled by the zoom. */
    const float reach = 800.0f * s->zoom * PAN_RATE * t->dt;
    const Vec2 right = vec2(SDL_cosf(s->turn), -SDL_sinf(s->turn)), ahead = vec2(SDL_sinf(s->turn), SDL_cosf(s->turn));
    s->x += (right.x * in->move_x - ahead.x * in->move_y) * reach;
    s->z += (right.y * in->move_x - ahead.y * in->move_y) * reach;
    s->x = SDL_clamp(s->x, -2000.0f, 2000.0f);
    s->z = SDL_clamp(s->z, -2000.0f, 2000.0f);
    s->zoom = SDL_clamp(s->zoom * (1.0f - in->wheel * ZOOM_RATE), ZOOM_MIN, ZOOM_MAX);
    s->turn += TURN_DRIFT * t->dt;
    if (s->turn > 2.0f * SDL_PI_F) {   /* within one turn, both moved so the blend never jumps */
        s->turn -= 2.0f * SDL_PI_F;
        s->prev_turn -= 2.0f * SDL_PI_F;
    }
}

/* ---- The drawing ------------------------------------------------------------------ */

static Vec3 at_lift(Vec2 p, float lift)
{
    return vec3(p.x, lift, p.y);   /* the plan's y is north: the world's z */
}

/* A flat quad along a-b, 'half' wide each side and reaching 'half' past both ends. */
static void flat_strip(Depth3 *d, Vec2 a, Vec2 b, float half, float lift, Color color)
{
    const Vec2 u = vec2_normalise(vec2_sub(b, a), vec2(1.0f, 0.0f)), n = vec2_scale(vec2_perp(u), half);
    const Vec2 a2 = vec2_sub(a, vec2_scale(u, half)), b2 = vec2_add(b, vec2_scale(u, half));
    const Vec3 q[4] = { at_lift(vec2_sub(a2, n), lift), at_lift(vec2_sub(b2, n), lift), at_lift(vec2_add(b2, n), lift), at_lift(vec2_add(a2, n), lift) };
    depth3_polygon(d, q, 4, vec3(0.0f, 1.0f, 0.0f), color, 0.0f, DEPTH3_PATTERN_PLAIN);
}

/* The ground, the water, then every road and lot of the plan. */
static void draw_plan(Depth3 *d)
{
    const float big = g_plan.radius * 3.0f;
    const Vec3 up = vec3(0.0f, 1.0f, 0.0f);
    const Vec3 ground[4] = { vec3(-big, 0, -big), vec3(big, 0, -big), vec3(big, 0, big), vec3(-big, 0, big) };
    depth3_polygon(d, ground, 4, up, GROUND, 0.0f, DEPTH3_PATTERN_PLAIN);
    if (g_water.coast > 0.0f) {
        const Vec3 sea[4] = { vec3(g_water.coast, 0.1f, -big), vec3(big, 0.1f, -big), vec3(big, 0.1f, big), vec3(g_water.coast, 0.1f, big) };
        depth3_polygon(d, sea, 4, up, WATER, 0.0f, DEPTH3_PATTERN_PLAIN);
    }
    if (g_water.lake_r > 0.0f) {
        Vec3 lake[24];
        for (int i = 0; i < 24; i++) {
            const float a = 2.0f * SDL_PI_F * (float)i / 24.0f;
            lake[i] = vec3(g_water.lake.x + SDL_cosf(a) * g_water.lake_r, 0.1f, g_water.lake.y + SDL_sinf(a) * g_water.lake_r);
        }
        depth3_polygon(d, lake, 24, up, WATER, 0.0f, DEPTH3_PATTERN_PLAIN);
    }
    for (int i = 0; i < g_plan.road_count; i++) {
        const CityRoad *r = &g_plan.roads[i];
        const Vec2 a = g_plan.junctions[r->a].pos, b = g_plan.junctions[r->b].pos;
        if (r->pavement > 0.0f) flat_strip(d, a, b, r->width * 0.5f + r->pavement, LIFT_WALK, WALK);
        flat_strip(d, a, b, r->width * 0.5f, LIFT_ROAD, ROADS[r->kind]);
    }
    for (int i = 0; i < g_plan.lot_count; i++) {
        const CityLot *l = &g_plan.lots[i];
        const Vec2 c = cityplan_lot_centre(l);
        Vec3 q[CITYPLAN_LOT_CORNERS];
        for (int k = 0; k < l->corner_count; k++) {   /* each corner moved towards the middle */
            const Vec2 in = vec2_sub(c, l->corners[k]);
            const float len = vec2_length(in);
            q[k] = at_lift(len > LOT_INSET * 2.0f ? vec2_add(l->corners[k], vec2_scale(in, LOT_INSET / len)) : l->corners[k], LIFT_LOT);
        }
        depth3_polygon(d, q, l->corner_count, up, USES[l->use], 0.0f, DEPTH3_PATTERN_PLAIN);
    }
}

static void lab_city_plan_draw(const LabCityPlan *s, Renderer *r, float alpha, float time)
{
    plan_make(s->seed, s->size);
    Depth3 *d = lab_depth3(r);
    if (d != NULL && depth3_begin(d, r)) {
        Depth3Scene scene;
        depth3_scene_default(&scene);
        scene.time = time;
        scene.fov_x = VIEW_FOV;
        scene.near = 1.0f;
        scene.fog_density = 0.0f;
        scene.shadow_map_size = 0;   /* flat quads: nothing to shade */
        scene.sun = (Color){ 0.75f, 0.72f, 0.66f, 1 };   /* softer than the default: a map, not a noon street */
        scene.ambient = (Color){ 0.18f, 0.18f, 0.20f, 1 };
        scene.cloud_cover = 0.0f;    /* no cloud shadows over the map */
        const float turn = s->prev_turn + (s->turn - s->prev_turn) * alpha;
        const float dist = g_plan.radius * (s->prev_zoom + (s->zoom - s->prev_zoom) * alpha);
        const Vec3 target = vec3(s->prev_x + (s->x - s->prev_x) * alpha, 0.0f, s->prev_z + (s->z - s->prev_z) * alpha);
        scene.view = basis3_from_yaw_pitch_roll(turn, PITCH, 0.0f);
        scene.eye = vec3_sub(target, vec3_scale(scene.view.forward, dist));
        draw_plan(d);
        depth3_end(d, r, &scene);
    }
    char line[160];   /* snprintf never writes past 'sizeof line' bytes */
    static const char *const SIZES[CITYPLAN_SIZE_COUNT] = { "VILLAGE", "TOWN", "LARGE TOWN", "CITY" };
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.5f), (float)GAME_WIDTH, HUD_STEP * 2.6f, (Color){ 0, 0, 0, 0.55f });
    snprintf(line, sizeof line, "SEED %llu  %s  RADIUS %d M   %d ROADS  %d BLOCKS  %d LOTS  %d BUILDINGS", (unsigned long long)s->seed, SIZES[s->size],
             (int)g_plan.radius, g_plan.road_count, g_plan.block_count, g_plan.lot_count, g_plan.building_count);
    font_draw_text(r, line, vec2(HUD_X, HUD_Y - HUD_STEP * 0.5f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "FIRE: NEXT SEED   ALT: SIZE   MOVE: PAN   WHEEL: ZOOM", vec2(HUD_X, HUD_Y + HUD_STEP * 0.6f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
}

static void lab_city_plan_bot(const LabCityPlan *s, Input *in, Uint64 tick)
{
    (void)s;
    const float a = (float)tick / (float)GAME_TICK_RATE * 0.5f;   /* a slow circle */
    in->axis[AXIS_MOVE_X] = 0.12f * SDL_cosf(a);
    in->axis[AXIS_MOVE_Y] = 0.12f * SDL_sinf(a);
    in->down[ACTION_FIRE] = (tick % (Uint64)(GAME_TICK_RATE * 3)) == (Uint64)GAME_TICK_RATE;   /* a new seed every three seconds */
    in->down[ACTION_ALT] = (tick % (Uint64)(GAME_TICK_RATE * 7)) == (Uint64)(GAME_TICK_RATE * 6);
}

/* The CITY PLAN lab's own checks, after the checks every lab gets: the bot
 * changed the plan, and the plan it ends on keeps the generator's promises. */
static void lab_city_plan_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("city_plan"), 1, LAB_TEST_TICKS);
    const LabCityPlan *s = LAB_AS(LabCityPlan, &run.state);
    CHECK(s->presses >= 3 && s->seed > FIRST_SEED);
    plan_make(s->seed, s->size);
    CHECK(g_plan.lot_count > 0 && g_plan.road_count > 0 && g_plan.block_count > 0 && g_plan.full == 0);
    for (int i = 0; i < g_plan.lot_count; i++) {
        const CityLot *l = &g_plan.lots[i];
        REQUIRE(l->road >= 0 && l->road < g_plan.road_count);
        const CityRoad *r = &g_plan.roads[l->road];
        const float off = segment_point_distance(g_plan.junctions[r->a].pos, g_plan.junctions[r->b].pos, l->corners[0]);
        CHECK(SDL_fabsf(off - (r->width * 0.5f + r->pavement)) < 0.2f);   /* on the pavement's edge */
        for (int k = 0; k < l->corner_count; k++) {
            CHECK(vec2_length(l->corners[k]) <= g_plan.radius + 0.01f);
            CHECK(!lab_water(&g_water, l->corners[k].x, l->corners[k].y));
        }
    }
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(city_plan, LabCityPlan, "CITY PLAN", "A TOWN FROM A SEED: STREETS, BLOCKS AND LOTS BY USE. FIRE: SEED  ALT: SIZE", "world", lab_city_plan_check);
