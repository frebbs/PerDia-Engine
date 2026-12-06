/* =============================================================================
 * game/lab_ground_detail.c: the GROUND DETAIL lab, natural ground from 2 km
 * down to 2 m, drawn per pixel with no picture
 *
 * What it shows: render3d/depth3d_ground.h on a planet's ground
 * (render3d/planet_surface3d.h drawn by render3d/planet3d.h). A planet of
 * 200 km radius from one seed; start looks along a fixed spiral of
 * directions for six kinds of place, each the first one found: a BEACH (sand
 * by the sea), a MEADOW (flat grass), FIELDS (flat farmland), wooded HILLS,
 * a CLIFF (steep: bare rock whatever the ground), SNOW (above the snow line).
 * The eye sweeps over one of them from 2 m above the ground to 2 km and
 * back (24 seconds a round), always looking at it: the grass's speckle at
 * your feet, the furrows, the fields' colours and hedges, the ripples, the
 * strata, from up close to where the vertex colours alone are left. ALT
 * turns the detail off and on to compare (the micro relief, which is in
 * the ground's shape, stays); FIRE goes to the next place.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The state holds the
 * surface (a value), the places found in start (pure: the surface's own
 * queries), the round's phase, the place and the ALT switch. The planet,
 * its meshes, the queue and the copy of the surface the planet borrows are
 * the draw side's (file-scope statics), as in lab_planet_surface.c.
 *
 * RELEASE ORDER, as lab_planet3d.c: the planet borrows the queue and the
 * pass's device, so it goes first, in both hooks.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/dvec3.h"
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
#include "render3d/depth3d_ground.h"
#include "render3d/planet3d.h"
#include "game/lab.h"       /* lab_on_leave */
#include "game/labs_gpu.h"

/* The kinds of place looked for, in the order FIRE visits them. */
typedef enum GroundPlace { PLACE_BEACH, PLACE_MEADOW, PLACE_FIELDS, PLACE_HILLS, PLACE_CLIFF, PLACE_SNOW, PLACE_KINDS } GroundPlace;

typedef struct LabGroundDetail {
    PlanetSurface3 surface;              /* the ground (a value: no pointer) */
    DVec3 spot[PLACE_KINDS];             /* each kind's place found (planet frame, length 1) ... */
    bool  found[PLACE_KINDS];            /* ... if one was */
    int   kinds_found;
    int   place;                         /* the place the eye sweeps over (a GroundPlace with found[] true) */
    float phase, prev_phase;             /* 0..1 round the fall and the climb: 0 the lowest (prev_: last tick's) */
    bool  plain;                         /* ALT: the ground's detail off (the vertex colours alone) */
    int   presses;                       /* FIRE presses (the tests read it) */
    int   toggles;                       /* ALT presses */
} LabGroundDetail;

/* Starts the lab: the surface from the lab's seed, its places found, the
 * eye low over the first. */
static void lab_ground_detail_start(LabGroundDetail *s, Uint64 seed);

/* One tick: the eye moves on round; FIRE picks the next place, ALT turns the detail off or on. */
static void lab_ground_detail_update(LabGroundDetail *s, const LabTick *t);

/* Makes the queue and the planet on the labs' lit pass if need be, draws
 * the planet (nothing 3D without a GPU), then the HUD. */
static void lab_ground_detail_draw(const LabGroundDetail *s, Renderer *r, float alpha, float time);

/* Taps FIRE once a round, ALT off and on again in the middle of one. */
static void lab_ground_detail_bot(const LabGroundDetail *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const double RADIUS      = 200000.0;   /* the planet's, to sea level */
static const double RELIEF      = 3000.0;     /* the most the ground rises above the sea */
static const Uint64 SEED        = 1977u;      /* the ground's (a fixed world: the planet is drawing state) */
enum { SEARCH = 6000, SLOTS = 2048, BUILDS = 12, WORKERS = 4, SETTLE = 600 };   /* directions tried; the pool; patches */
static const double SEARCH_DETAIL = 20.0;     /* metres: the ground read at this detail while searching */
static const double FLAT        = 0.06;       /* rise over run: a meadow or a field is flatter than this */
static const double HILL_LOW    = 0.12;       /* wooded hills between these slopes */
static const double HILL_HIGH   = 0.35;
static const double CLIFF_SLOPE = 1.0;        /* a cliff is steeper than this */
static const double LOW         = 2.0;        /* the eye's least height above the ground ... */
static const double HIGH        = 2000.0;     /* ... and its greatest */
static const double BACK        = 1.2;        /* the eye stands this many heights back from the place, ... */
static const double BACK_MIN    = 4.0;        /* ... and at least this many metres */
static const double AHEAD       = 2.0;        /* it looks at the ground this many heights beyond the place: the horizon shows */
static const double CLEARANCE   = 1.5;        /* metres the eye keeps above the ground under it */
static const float  ROUND       = 24.0f;      /* seconds the fall and the climb take together */
static const float  SUN_UP      = 0.42f;      /* the sun's height, radians: low enough to show the relief */
static const float  SUN_BEARING = 2.3f;       /* radians east of north */
static const float  TARGET_PX   = 8.0f;       /* a patch splits while one of its quads spans more pixels than this */
static const float  NEAR        = 0.2f;       /* the near plane, metres */
static const float  HUD_X       = 40.0f;
static const float  HUD_Y       = 940.0f;
static const float  HUD_SIZE    = 20.0f;
static const float  HUD_STEP    = 34.0f;
static const int    BOT_ROUND   = 1440;       /* ticks a round (ROUND seconds) */
static const int    BOT_ALT_OFF = 600;        /* the bot turns the detail off at 10 s into a round ... */
static const int    BOT_ALT_ON  = 780;        /* ... and on again at 13 s */

static const char *const PLACE_NAME[PLACE_KINDS] = { "BEACH", "MEADOW", "FIELDS", "WOODED HILLS", "CLIFF", "SNOW" };

/* Colours: art direction, so they stay in code. */
static const Color FOG       = { 0.56f, 0.64f, 0.76f, 1.0f };
static const Color HUD_TEXT  = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM   = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

/* Directions spread over the sphere: a fixed spiral (the golden angle), no randomness. */
static DVec3 spiral_dir(int i, int n)
{
    const double y = 1.0 - 2.0 * ((double)i + 0.5) / (double)n;
    const double ring = SDL_sqrt(SDL_max(1.0 - y * y, 0.0));
    const double a = (double)i * 2.399963229728653;
    return dvec3(ring * SDL_cos(a), y, ring * SDL_sin(a));
}

/* Which kind of place 'dir' is, or PLACE_KINDS for none worth showing. */
static GroundPlace classify(const PlanetSurface3 *ps, DVec3 dir)
{
    if (planet_surface3_is_sea(ps, dir)) return PLACE_KINDS;
    Planet3Sample got = { 0 };
    planet_surface3_sample(ps, dir, SEARCH_DETAIL, &got);
    float blend = 0.0f;
    const Depth3GroundKind kind = depth3_ground_kind(got.ground, &blend);
    const double slope = planet_surface3_slope(ps, dir, SEARCH_DETAIL * 2.0);
    if (slope > CLIFF_SLOPE) return PLACE_CLIFF;
    if (kind == DEPTH3_GROUND_SAND && blend < 0.2f) return PLACE_BEACH;
    if (kind == DEPTH3_GROUND_SNOW) return PLACE_SNOW;
    if (kind == DEPTH3_GROUND_GRASS && blend < 0.3f && slope < FLAT) return PLACE_MEADOW;
    if (kind == DEPTH3_GROUND_SOIL && blend < 0.3f && slope < FLAT) return PLACE_FIELDS;
    if (kind == DEPTH3_GROUND_FOREST && slope > HILL_LOW && slope < HILL_HIGH) return PLACE_HILLS;
    return PLACE_KINDS;
}

static void lab_ground_detail_start(LabGroundDetail *s, Uint64 seed)
{
    (void)seed;   /* one world: the planet the draw side builds must be the state's */
    planet_surface3_init(&s->surface, SEED, RADIUS, RELIEF);
    for (int i = 0; i < SEARCH && s->kinds_found < PLACE_KINDS; i++) {
        const DVec3 dir = spiral_dir(i, SEARCH);
        const GroundPlace p = classify(&s->surface, dir);
        if (p == PLACE_KINDS || s->found[p]) continue;
        s->found[p] = true;
        s->spot[p] = dir;
        s->kinds_found++;
    }
    s->place = 0;
    while (s->place < PLACE_KINDS - 1 && !s->found[s->place]) s->place++;
}

static void lab_ground_detail_update(LabGroundDetail *s, const LabTick *t)
{
    s->prev_phase = s->phase;
    if (input_pressed(t->in, ACTION_FIRE) && s->kinds_found > 0) {
        do {
            s->place = (s->place + 1) % PLACE_KINDS;
        } while (!s->found[s->place]);
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->place, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(t->in, ACTION_ALT)) {
        s->plain = !s->plain;
        s->toggles++;
        lab_emit(t, EVT_LAB_CHANGED, s->plain ? 0 : 1, (float)GAME_WIDTH * 0.5f);
    }
    s->phase += t->dt / ROUND;
    if (s->phase >= 1.0f) { s->phase -= 1.0f; s->prev_phase -= 1.0f; }
}

/* ---- The pure parts ----------------------------------------------------------- */

/* The eye's height above the ground at 'phase': LOW at 0 and 1, HIGH at
 * 0.5, as an exponential between (each doubling takes as long). */
static double eye_height(float phase)
{
    const double u = phase < 0.5f ? (double)phase * 2.0 : (1.0 - (double)phase) * 2.0;   /* 0 low .. 1 high */
    const double k = u * u * (3.0 - 2.0 * u);
    return SDL_exp(SDL_log(LOW) + (SDL_log(HIGH) - SDL_log(LOW)) * k);
}

/* The turn that puts 'dir' straight under world +y (its latitude and longitude). */
static Planet3Turn turn_to(DVec3 dir)
{
    return planet3_turn_below(SDL_asin(SDL_clamp(dir.y, -1.0, 1.0)), SDL_atan2(dir.x, dir.z));
}

/* A planet-frame direction 'v' in the world, turned by 't'. */
static DVec3 to_world(const Planet3Turn *t, DVec3 v)
{
    return dvec3_add(dvec3_add(dvec3_scale(t->x, v.x), dvec3_scale(t->y, v.y)), dvec3_scale(t->z, v.z));
}

/* Where the eye is (world, the planet's centre at 'centre', turned by 't')
 * 'height' metres above the ground, BACK heights south of 'place'; the
 * point it looks at, AHEAD heights north of the place, into '*target'. */
static Vec3 eye_over(const PlanetSurface3 *ps, const Planet3Turn *t, DVec3 centre, DVec3 place, double height, Vec3 *target)
{
    const double ground = planet_surface3_ground_radius(ps, place, 0.0);
    *target = dvec3_to_vec3(dvec3_add(centre, to_world(t, dvec3_scale(place, ground))));
    const double back = SDL_max(height * BACK, BACK_MIN);
    const DVec3 world_back = dvec3((double)target->x, (double)target->y, (double)target->z - back);   /* south of the place */
    target->z += (float)(height * AHEAD);
    const DVec3 dir = dvec3_normalise(planet3_eye_in_planet(t, centre, world_back), place);
    const double under = planet_surface3_ground_radius(ps, dir, 0.0);
    const double above = SDL_max(height, CLEARANCE);
    return dvec3_to_vec3(dvec3_add(centre, to_world(t, dvec3_scale(dir, under + above))));
}

/* ---- The draw side ------------------------------------------------------------ */

static Jobs           g_jobs;      /* the queue the planet borrows; zeroed = not made */
static Planet3        g_planet;    /* about 450 KB: static */
static PlanetSurface3 g_surface;   /* the planet's 'ctx': a copy of the state's, fixed while the planet is made */
static bool           g_made;
static int            g_settled = -1;   /* the place the planet was last settled for (-1: none) */

/* lab_gpu_on_release: the planet's meshes go before the pass. */
static void release_planet(void)
{
    planet3_release(&g_planet);   /* takes its jobs out of the queue first */
    g_made = false;
    g_settled = -1;
}

/* lab_on_leave: the planet, then the queue it borrows. */
static void leave(void)
{
    release_planet();
    jobs_shutdown(&g_jobs);
}

static void make_planet(const LabGroundDetail *s, Depth3 *d)
{
    if (g_made) return;
    if (!jobs_init(&g_jobs, WORKERS, "lab_ground_detail")) (void)jobs_init(&g_jobs, 0, "lab_ground_detail");
    lab_on_leave(leave);
    g_surface = s->surface;   /* a struct copy: the planet reads it on the queue's threads */
    const Planet3Desc desc = {
        .radius = RADIUS, .relief = (float)RELIEF, .surface = planet_surface3_sample, .ctx = &g_surface, .slots = SLOTS,
        .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), .jobs = &g_jobs,
    };
    if (!planet3_init(&g_planet, d, &desc)) return;
    g_made = true;
    (void)lab_gpu_on_release(release_planet);
}

/* The scene: the eye at 'eye' looking at 'target', a low sun, the planet's air. */
static void make_scene(Depth3Scene *scene, const LabGroundDetail *s, Vec3 eye, Vec3 target, float time)
{
    depth3_scene_default(scene);
    depth3_look_at(scene, eye, target, vec3(0.0f, 1.0f, 0.0f));
    scene->near = NEAR;
    scene->time = time;
    scene->planet_radius = 0.0f;   /* no painted planet in the sky */
    scene->fog_density = 0.00003f;
    scene->fog_falloff = 0.0004f;
    scene->cloud_cover = 0.2f;
    scene->fog = FOG;
    scene->sun_dir = vec3(SDL_cosf(SUN_UP) * SDL_sinf(SUN_BEARING), SDL_sinf(SUN_UP), SDL_cosf(SUN_UP) * SDL_cosf(SUN_BEARING));
    scene->sky_box = 1000.0f;   /* the air pushes it out beyond the planet (depth3_air_fit) */
    depth3_air_default(&scene->air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    if (s->plain) scene->ground.strength = 0.0f;   /* ALT: the vertex colours alone, to compare */}

/* The planet's choice of patches for the eye in 'scene'. */
static Planet3View view_for(const Depth3Scene *scene, const Planet3Turn *turn, DVec3 centre)
{
    const float tan_x = SDL_tanf(scene->fov_x * 0.5f), tan_y = tan_x * (1080.0f / 1920.0f);
    return (Planet3View){
        .eye = planet3_eye_in_planet(turn, centre, dvec3_from_vec3(scene->eye)),
        .forward = planet3_dir_in_planet(turn, dvec3_from_vec3(scene->view.forward)),
        .cone = SDL_atanf(SDL_sqrtf(tan_x * tan_x + tan_y * tan_y)) + 0.1f,
        .pixels = (float)GAME_WIDTH * 0.5f / tan_x,
        .target = TARGET_PX,
        .builds = BUILDS,
    };
}

/* The 3D half: the planet made if need be, settled for a new place, updated for the eye and drawn. */
static void draw_planet(const LabGroundDetail *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    make_planet(s, d);
    if (!g_made || s->kinds_found == 0 || !depth3_begin(d, r)) return;
    const DVec3 place = s->spot[s->place];
    const Planet3Turn turn = turn_to(place);
    const DVec3 centre = dvec3(0.0, -RADIUS, 0.0);
    const float phase = s->prev_phase + (s->phase - s->prev_phase) * alpha;
    Vec3 target;
    const Vec3 eye = eye_over(&g_surface, &turn, centre, place, eye_height(phase), &target);
    Depth3Scene scene;
    make_scene(&scene, s, eye, target, time);
    const Planet3View view = view_for(&scene, &turn, centre);
    if (g_settled != s->place) {
        planet3_settle(&g_planet, d, &view, SETTLE);   /* a new place: its first view whole before it is shown */
        g_settled = s->place;
    }
    planet3_update(&g_planet, d, &view);
    depth3_end_casters(d);   /* the planet casts no shadow (the maps reach metres) */
    planet3_draw(&g_planet, d, centre, &turn);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabGroundDetail *s, Renderer *r, bool drawn)
{
    char line[200];   /* snprintf never writes past 'sizeof line' bytes */
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.5f), (float)GAME_WIDTH, HUD_STEP * 2.6f, (Color){ 0, 0, 0, 0.55f });
    if (s->kinds_found == 0) {
        snprintf(line, sizeof line, "NO PLACE FOUND ON THIS PLANET");
    } else {
        snprintf(line, sizeof line, "%s   %.0f M UP   GROUND DETAIL %s   %s", PLACE_NAME[s->place], eye_height(s->phase),
                 s->plain ? "OFF" : "ON", !drawn ? "NO LIT PASS HERE (NO GPU)" : g_made ? "" : "NO PLANET (SEE THE LOG)");
    }
    font_draw_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "ALT: GROUND DETAIL OFF / ON   FIRE: THE NEXT PLACE", vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE,
                   FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_ground_detail_draw(const LabGroundDetail *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_planet(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_ground_detail_bot(const LabGroundDetail *s, Input *in, Uint64 tick)
{
    (void)s;
    const int t = (int)(tick % (Uint64)BOT_ROUND);
    in->down[ACTION_FIRE] = t >= BOT_ROUND - 3;                                              /* the next place, once a round */
    in->down[ACTION_ALT] = (t >= BOT_ALT_OFF && t < BOT_ALT_OFF + 3) || (t >= BOT_ALT_ON && t < BOT_ALT_ON + 3);   /* off, then on */
}

/* GROUND DETAIL: places of every kind were found, each what it was found
 * as; ALT turns the detail off and on; FIRE moves on; the sweep's ends. */
static void lab_ground_detail_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("ground_detail"), 1, LAB_TEST_TICKS);
    const LabGroundDetail *s = LAB_AS(LabGroundDetail, &run.state);
    CHECK(s->kinds_found >= 5 && s->found[s->place]);
    CHECK(s->presses == 0 && s->toggles == 0 && !s->plain);   /* ten seconds: the bot's first ALT is at 10 s */
    for (int p = 0; p < PLACE_KINDS; p++) {
        if (s->found[p]) CHECK(classify(&s->surface, s->spot[p]) == (GroundPlace)p);
    }
    CHECK(SDL_fabs(eye_height(0.0f) - LOW) < 1e-9 && SDL_fabs(eye_height(0.5f) - HIGH) < 1e-6);
    CHECK(eye_height(0.25f) > LOW && eye_height(0.25f) < HIGH);
    static LabRun longer;   /* a whole round and a little: FIRE once, ALT off and on again */
    run_lab(&longer, lab_find("ground_detail"), 1, BOT_ROUND + 10);
    const LabGroundDetail *l = LAB_AS(LabGroundDetail, &longer.state);
    CHECK(l->presses == 1 && l->toggles == 2 && !l->plain);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(ground_detail, LabGroundDetail, "GROUND DETAIL", "NATURAL GROUND FROM 2 KM TO 2 M, PER PIXEL. ALT: DETAIL OFF / ON", "lit",
           lab_ground_detail_check);
