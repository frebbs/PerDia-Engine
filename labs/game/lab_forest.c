/* =============================================================================
 * game/lab_forest.c: the FOREST lab, a planet's countryside from 3 km up
 * down to walking height in a forest clearing, by day and at dusk
 *
 * What it shows: render3d/flora3d.h on a seeded planet
 * (render3d/planet_surface3d.h drawn by render3d/planet3d.h). Woods in
 * clumps on the gentle green ground, sparse trees in the open, rocks on
 * the steep slopes, no trees on the sand, the snow or the sea; round a
 * village (the planet's best town site, its ground paved pale) a patchwork
 * of fields with hedgerows. The eye comes down from 3 km to 1.7 m over 14
 * seconds into a clearing in a wood (kept clear by the flora's keep-out
 * callback), then stands there and looks round. Far away the woods are the
 * ground's own colour (flora3_tint), nearer merged far crowns (FULL, THIN),
 * then one copy a tree (MID, NEAR), with grass round the feet.
 * ALT: day or dusk. FIRE: fly down again. LOOK: turn.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The state holds the
 * surface (a value of about 3 KB with the village's site), the clearing and
 * the village found in start (pure: the surface rule asked at a ring of
 * places), the clock of the flight, the turn and day or dusk. The planet,
 * the flora, the queue and the copies of the surface and the rule they
 * borrow are the draw side's (file-scope statics).
 *
 * RELEASE ORDER: the flora and the planet borrow the queue and the pass's
 * device, so they go first, in both hooks.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/dvec3.h"
#include "render3d/flora3d.h"
#include "render3d/planet_surface3d.h"
#include "game/lab_tick.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/jobs.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_air.h"
#include "render3d/orient3d.h"
#include "render3d/planet3d.h"
#include "game/lab.h"       /* lab_on_leave */
#include "game/labs_gpu.h"

typedef struct LabForest {
    PlanetSurface3 surface;      /* the ground and the village's site (a value: no pointer) */
    DVec3  village;              /* the village's middle (length 1, planet frame) */
    DVec3  clearing;             /* the clearing's middle, in a wood near it */
    bool   wooded;               /* a wood was found for the clearing (else it is in the open) */
    float  clock, prev_clock;    /* seconds into the flight (prev_: last tick's) */
    float  turn, prev_turn;      /* the player's turn added to the flight's, radians */
    bool   dusk;
    int    toggles, flights;     /* ALT and FIRE presses (the tests read them) */
} LabForest;

static void lab_forest_start(LabForest *s, Uint64 seed);
static void lab_forest_update(LabForest *s, const LabTick *t);
static void lab_forest_draw(const LabForest *s, Renderer *r, float alpha, float time);
static void lab_forest_bot(const LabForest *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const double RADIUS        = 200000.0;   /* the planet's, to sea level */
static const double RELIEF        = 3000.0;
static const Uint64 SEED          = 1977u;      /* one world: the draw side's planet must be the state's */
static const double VILLAGE       = 450.0;      /* the village's flat circle */
static const double FIELDS_OUT    = 2600.0;     /* the fields reach this far from the village's middle */
static const float  FIELD_SIZE    = 150.0f;
static const double CLEARING      = 40.0;       /* the clearing's radius */
static const float  WOODED        = 0.4f;       /* the share of spots with a tree that makes a place a wood */
enum { RINGS = 8, WAYS = 16, SLOTS = 1536, BUILDS = 10, WORKERS = 6 };
static const double RING_FIRST    = 900.0, RING_STEP = 600.0;   /* where the clearing is looked for */
static const float  DESCENT       = 14.0f;      /* seconds from the top to the clearing */
static const float  TOP           = 3000.0f;    /* the eye's first height */
static const float  EYE           = 1.7f;       /* ... and its last: a walker's */
static const float  BACK          = 2600.0f;    /* the eye starts this far south of the clearing */
static const float  LOOK          = 260.0f;     /* it looks at the ground this far past where it is going */
static const float  STROLL        = 0.12f;      /* radians a second it turns, standing in the clearing */
static const float  TURN_RATE     = 0.9f;
static const float  FOV           = 1.2f;
static const float  TARGET_PX     = 8.0f;
static const float  HUD_X = 40.0f, HUD_Y = 948.0f, HUD_STEP = 32.0f, HUD_SIZE = 20.0f;

/* Colours: art direction, so they stay in code. */
static const Color PAVED     = { 0.56f, 0.54f, 0.50f, 1.0f };
static const Color HUD_TEXT  = { 0.85f, 0.95f, 0.85f, 1.0f };
static const Color HUD_DIM   = { 0.6f, 0.75f, 0.6f, 1.0f };

/* ---- The rules --------------------------------------------------------------- */

/* The direction 'metres' from 'c' towards way (a, b) of its east and north. */
static DVec3 away(DVec3 c, double a, double b, double metres)
{
    const DVec3 east = dvec3_normalise(dvec3_cross(dvec3(0.0, 1.0, 0.0), c), dvec3(1.0, 0.0, 0.0)), north = dvec3_cross(c, east);
    const DVec3 way = dvec3_add(dvec3_scale(east, a), dvec3_scale(north, b));
    return dvec3_normalise(dvec3_add(c, dvec3_scale(way, metres / RADIUS)), c);
}

static void lab_forest_start(LabForest *s, Uint64 seed)
{
    (void)seed;   /* one world: the planet the draw side builds must be the state's */
    planet_surface3_init(&s->surface, SEED, RADIUS, RELIEF);
    PlanetSurface3Site site;
    if (planet_surface3_find_sites(&s->surface, SEED, 1, VILLAGE, &site) == 1) {
        (void)planet_surface3_add_site(&s->surface, site.centre, site.radius, site.blend, site.height);
        s->village = site.centre;
    } else {
        s->village = dvec3(0.0, 0.0, 1.0);
    }
    /* The clearing: the first wooded place on rings round the village, past its fields. */
    const Flora3SurfaceRule rule = flora3_surface_rule_default(&s->surface, SEED);   /* reads the state's surface during start only */
    s->clearing = away(s->village, 0.0, 1.0, FIELDS_OUT + RING_FIRST);
    s->wooded = false;
    for (int ring = 0; ring < RINGS && !s->wooded; ring++) {
        for (int w = 0; w < WAYS && !s->wooded; w++) {
            const double a = 2.0 * SDL_PI_D * (double)w / (double)WAYS;
            const DVec3 dir = away(s->village, SDL_sin(a), SDL_cos(a), FIELDS_OUT + RING_FIRST + RING_STEP * (double)ring);
            Flora3Here here = { 0 };
            flora3_surface_rule(&rule, dir, &here);
            if (here.trees >= WOODED) {
                s->clearing = dir;
                s->wooded = true;
            }
        }
    }
}

static void lab_forest_update(LabForest *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_clock = s->clock;
    s->prev_turn = s->turn;
    s->clock += t->dt;
    s->turn += in->axis[AXIS_LOOK_X] * TURN_RATE * t->dt;
    if (input_pressed(in, ACTION_FIRE)) {
        s->clock = s->prev_clock = 0.0f;
        s->flights++;
        lab_emit(t, EVT_LAB_CHANGED, s->flights, 0.0f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->dusk = !s->dusk;
        s->toggles++;
        lab_emit(t, EVT_LAB_PING, s->dusk ? 1 : 0, 0.0f);
    }
}

/* The flight at 'clock' seconds: the eye's height above the clearing's
 * ground, how far south of it, and the way it looks (yaw, pitch). */
static void flight(float clock, float *height, float *back, float *yaw, float *pitch)
{
    const float f = SDL_clamp(clock / DESCENT, 0.0f, 1.0f), k = f * f * (3.0f - 2.0f * f);
    *height = TOP * SDL_powf(EYE / TOP, k);
    *back = BACK * SDL_powf(1.0f - k, 4.0f);   /* over the clearing before it is low: never through a crown */
    *pitch = SDL_atan2f(*height, *back + LOOK) * (1.0f - 0.85f * k * k);
    *yaw = SDL_max(clock - DESCENT, 0.0f) * STROLL;
}

/* ---- The draw side ------------------------------------------------------------ */

/* The flora's keep-out: the village's lots and the clearing. */
typedef struct KeepOut {
    DVec3 village, clearing;
} KeepOut;

static Jobs              g_jobs;      /* the queue the planet and the flora borrow; zeroed = not made */
static Planet3           g_planet;    /* about 450 KB: static */
static Flora3            g_flora;     /* about 1 MB: static */
static PlanetSurface3    g_surface;   /* a copy of the state's: fixed while the planet and the flora are made */
static Flora3SurfaceRule g_rule;      /* borrows g_surface */
static Flora3Fields      g_fields;
static KeepOut           g_keep;
static bool              g_made, g_settled;
static Flora3Drawn       g_drawn;
static float             g_frame_ms;
static Uint64            g_last_ns;

/* A Flora3KeepOut: nothing grows on the village's paved circle; in the
 * clearing, grass and stones only. */
static bool keep_out(const void *ctx, DVec3 dir, Flora3Kind kind)
{
    const KeepOut *k = ctx;
    if (dvec3_distance(dir, k->village) * RADIUS < VILLAGE) return true;
    return kind != FLORA3_GRASS && kind != FLORA3_ROCK && dvec3_distance(dir, k->clearing) * RADIUS < CLEARING;
}

/* The planet's surface: the library's, coloured to match the flora, the village paved. */
static void surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    (void)ctx;   /* the statics are fixed while the planet is made */
    planet_surface3_sample(&g_surface, dir, detail, out);
    flora3_tint(&g_rule, &g_fields, dir, out);
    if (dvec3_distance(dir, g_keep.village) * RADIUS < VILLAGE) out->albedo = PAVED;
}

/* lab_gpu_on_release: the flora's and the planet's meshes go before the pass. */
static void release_world(void)
{
    flora3_release(&g_flora);    /* takes its jobs out of the queue first */
    planet3_release(&g_planet);
    g_made = g_settled = false;
}

/* lab_on_leave: the world, then the queue it borrows. */
static void leave(void)
{
    release_world();
    jobs_shutdown(&g_jobs);
}

static void make_world(const LabForest *s, Depth3 *d)
{
    if (g_made) return;
    if (!jobs_init(&g_jobs, WORKERS, "lab_forest")) (void)jobs_init(&g_jobs, 0, "lab_forest");
    lab_on_leave(leave);
    g_surface = s->surface;   /* struct copies: the jobs read them on the queue's threads */
    g_rule = flora3_surface_rule_default(&g_surface, SEED);
    g_fields = flora3_fields(s->village, VILLAGE + 40.0, FIELDS_OUT, FIELD_SIZE, SEED);
    g_keep = (KeepOut){ s->village, s->clearing };
    const Planet3Desc pd = {
        .radius = RADIUS, .relief = (float)RELIEF, .surface = surface, .ctx = NULL, .slots = SLOTS,
        .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), .jobs = &g_jobs,
    };
    Flora3Desc fd = flora3_desc_default();
    fd.radius = RADIUS;
    fd.seed = SEED;
    fd.rule = flora3_surface_rule;
    fd.rule_ctx = &g_rule;
    fd.ground = flora3_surface_ground;
    fd.ground_ctx = &g_rule;
    fd.keep_out = keep_out;
    fd.keep_ctx = &g_keep;
    fd.fields = g_fields;
    fd.jobs = &g_jobs;
    fd.far_big = 640;     /* forests to the horizon: more far rooms than the engine's (about 240 MB on the GPU) */
    fd.far_small = 1400;
    if (!planet3_init(&g_planet, d, &pd)) return;
    if (!flora3_init(&g_flora, d, &fd)) {
        planet3_release(&g_planet);
        return;
    }
    g_made = true;
    (void)lab_gpu_on_release(release_world);
}

/* The scene at the flight's moment: the clearing under the world's origin
 * (its ground at y = its height), north +z; by day a high sun, at dusk a
 * low orange one. */
static void make_scene(const LabForest *s, float alpha, float time, Depth3Scene *scene)
{
    const float clock = s->prev_clock + (s->clock - s->prev_clock) * alpha;
    const float turn = s->prev_turn + (s->turn - s->prev_turn) * alpha;
    float height, back, yaw, pitch;
    flight(clock, &height, &back, &yaw, &pitch);
    const float ground = (float)planet_surface3_height(&s->surface, s->clearing, 1.0);
    depth3_scene_default(scene);
    scene->eye = vec3(0.0f, ground + height, -back);
    scene->view = basis3_from_yaw_pitch_roll(yaw + turn, pitch, 0.0f);
    scene->fov_x = FOV;
    scene->near = SDL_clamp(height * 0.1f, 0.1f, 5.0f);
    scene->time = time;
    scene->sky = DEPTH3_SKY_ATMOSPHERE;
    scene->planet_radius = 0.0f;
    scene->sky_box = 1000.0f;
    scene->sky_cube = 128;
    scene->fog_density = 0.00005f;
    scene->fog_falloff = 0.0004f;
    scene->cloud_cover = 0.25f;
    scene->shadow_range = SDL_clamp(height * 2.0f, 40.0f, 600.0f);
    scene->shadow_far_range = scene->shadow_range * 4.0f;
    scene->shadow_depth = SDL_max(400.0f, height * 2.0f + 300.0f);
    const float up = s->dusk ? 0.1f : 0.55f, bearing = s->dusk ? 4.4f : 2.3f;
    scene->sun_dir = vec3(SDL_cosf(up) * SDL_sinf(bearing), SDL_sinf(up), SDL_cosf(up) * SDL_cosf(bearing));
    scene->ambient = s->dusk ? (Color){ 0.10f, 0.08f, 0.09f, 1 } : (Color){ 0.06f, 0.065f, 0.08f, 1 };
    scene->sky_up = s->dusk ? (Color){ 0.12f, 0.10f, 0.15f, 1 } : (Color){ 0.10f, 0.13f, 0.18f, 1 };
    scene->fog = s->dusk ? (Color){ 0.62f, 0.42f, 0.32f, 1 } : (Color){ 0.55f, 0.65f, 0.78f, 1 };
    if (s->dusk) scene->sun = (Color){ 1.25f, 0.62f, 0.32f, 1 };
    depth3_air_default(&scene->air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
}

/* The 3D: the flora (casting shadows), then the planet's ground. */
static void draw_world(const LabForest *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    make_world(s, d);
    if (!g_made) return;
    Depth3Scene scene;
    make_scene(s, alpha, time, &scene);
    const double lat = SDL_asin(SDL_clamp(s->clearing.y, -1.0, 1.0)), lon = SDL_atan2(s->clearing.x, s->clearing.z);
    const Planet3Turn turn = planet3_turn_below(lat, lon);
    const DVec3 centre = dvec3(0.0, -RADIUS, 0.0);
    const float tan_x = SDL_tanf(scene.fov_x * 0.5f), tan_y = tan_x * ((float)GAME_HEIGHT / (float)GAME_WIDTH);
    const float cone = SDL_atanf(SDL_sqrtf(tan_x * tan_x + tan_y * tan_y)) + 0.1f, pixels = (float)GAME_WIDTH * 0.5f / tan_x;
    const DVec3 eye = planet3_eye_in_planet(&turn, centre, dvec3_from_vec3(scene.eye));
    const DVec3 forward = planet3_dir_in_planet(&turn, dvec3_from_vec3(scene.view.forward));
    const Planet3View pv = { .eye = eye, .forward = forward, .cone = cone, .pixels = pixels, .target = TARGET_PX, .builds = BUILDS };
    const Flora3View fv = { .eye = eye, .forward = forward, .cone = cone, .pixels = pixels };
    if (!g_settled) {   /* the first view whole before it is shown */
        planet3_settle(&g_planet, d, &pv, 400);
        flora3_settle(&g_flora, d, &fv, 200);
        g_settled = true;
    }
    planet3_update(&g_planet, d, &pv);
    flora3_update(&g_flora, d, &fv);
    if (!depth3_begin(d, r)) return;
    flora3_draw(&g_flora, d, centre, &turn, &g_drawn);
    depth3_end_casters(d);   /* the planet casts no shadow */
    planet3_draw(&g_planet, d, centre, &turn);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabForest *s, Renderer *r, bool drawn)
{
    const Uint64 now = SDL_GetTicksNS();   /* the draw side's clock: the frame's time, shown, never in the state */
    if (g_last_ns != 0) g_frame_ms += ((float)(now - g_last_ns) / 1.0e6f - g_frame_ms) * 0.1f;
    g_last_ns = now;
    float height, back, yaw, pitch;
    flight(s->clock, &height, &back, &yaw, &pitch);
    char line[256];   /* snprintf never writes past 'sizeof line' bytes */
    const Flora3Stats *st = &g_flora.stats;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.4f, (Color){ 0, 0, 0, 0.5f });
    snprintf(line, sizeof line, "%s   %.1f M UP   %s   FRAME %.1f MS", s->dusk ? "DUSK" : "DAY", (double)height,
             s->wooded ? "A CLEARING IN A WOOD" : "NO WOOD FOUND: IN THE OPEN", (double)g_frame_ms);
    font_draw_text(r, drawn ? line : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN", vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    snprintf(line, sizeof line, "NEAR %d MID %d FULL %d THIN %d GRASS %d  CELLS %d/%d  JOBS %d  ROOMS %d+%d  STARVED %d",
             g_drawn.copies[FLORA3_NEAR], g_drawn.copies[FLORA3_MID], g_drawn.copies[FLORA3_FULL], g_drawn.copies[FLORA3_THIN], g_drawn.cover,
             st->ready[0] + st->ready[1] + st->ready[2] + st->ready[3], st->cells[0] + st->cells[1] + st->cells[2] + st->cells[3],
             st->jobs_pending, st->rooms_used[0], st->rooms_used[1], st->starved);
    if (drawn) font_draw_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "ALT: DAY / DUSK   FIRE: FLY DOWN AGAIN   LOOK: TURN", vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE, FONT_ALIGN_LEFT,
                   HUD_DIM);
}

static void lab_forest_draw(const LabForest *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL && g_made);   /* after depth3_end: the 3D picture is under it */
}

static void lab_forest_bot(const LabForest *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 c = tick % 3600;   /* a minute of ticks */
    in->down[ACTION_ALT] = (c >= 1260 && c < 1263) || (c >= 3000 && c < 3003);   /* dusk at 21 s, day at 50 s */
    in->down[ACTION_FIRE] = c >= 2100 && c < 2103;                                /* down again at 35 s */
}

/* FOREST: a wood was found for the clearing, near the village; the flight
 * runs with the ticks; no tree or bush grows in the clearing. */
static void lab_forest_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("forest"), 1, LAB_TEST_TICKS);
    const LabForest *s = LAB_AS(LabForest, &run.state);
    CHECK(s->wooded && s->flights == 0 && s->toggles == 0 && run.events_seen == 0 && s->clock > 0.0f);
    CHECK(dvec3_distance(s->clearing, s->village) * RADIUS < FIELDS_OUT + RING_FIRST + RING_STEP * (double)RINGS);
    static PlanetSurface3 surf;   /* the rule borrows it: static, as the draw side's */
    surf = s->surface;
    static Flora3SurfaceRule rule;
    rule = flora3_surface_rule_default(&surf, SEED);
    static KeepOut keep;
    keep = (KeepOut){ s->village, s->clearing };
    Flora3Desc fd = flora3_desc_default();
    fd.radius = RADIUS;
    fd.rule = flora3_surface_rule;
    fd.rule_ctx = &rule;
    fd.ground = flora3_surface_ground;
    fd.ground_ctx = &rule;
    fd.keep_out = keep_out;
    fd.keep_ctx = &keep;
    static Flora3Item items[FLORA3_CELL_ITEMS];
    int inside = 0, trees = 0;
    for (int l = 0; l < FLORA3_LAYERS; l += 3) {   /* the wood cell and the cover cell of the clearing */
        DVec3 o;
        const int n = flora3_place(&fd, flora3_cell_at(RADIUS, fd.cell, (Flora3Layer)l, s->clearing), 1.0f, items, FLORA3_CELL_ITEMS, &o, NULL);
        for (int i = 0; i < n; i++) {
            const DVec3 dir = dvec3_normalise(dvec3_add(o, dvec3_from_vec3(items[i].pos)), s->clearing);
            inside += items[i].kind != FLORA3_GRASS && items[i].kind != FLORA3_ROCK && dvec3_distance(dir, s->clearing) * RADIUS < CLEARING - 0.01 ? 1 : 0;
            trees += items[i].kind < FLORA3_TREE_KINDS ? 1 : 0;
        }
    }
    CHECK(inside == 0 && trees > 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(forest, LabForest, "FOREST", "NATURE ON A PLANET: WOODS, FIELDS, HEDGES, GRASS; 3 KM DOWN TO A CLEARING. ALT: DUSK", "world",
           lab_forest_check);
