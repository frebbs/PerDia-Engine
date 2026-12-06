/* =============================================================================
 * game/lab_planet3d.c: the PLANET 3D lab, a whole planet finer where the eye
 * is, built on a job queue, in the lit 3D pass
 *
 * What it shows: render3d/planet3d.h, with core/jobs.h. A small planet (2 km
 * across the radius) whose ground is 3D noise (core/noise3d.h: an fBm sum
 * for the continents, a ridged sum for the mountains, a flat sea) seen by
 * an eye that circles it and dips low twice a turn, a few tens of metres
 * over the ground, then climbs out until the whole globe shows. As it dips
 * the patches under it split, level by level, as their jobs finish; as it
 * climbs they are given back to the pool. FIRE cycles the queue's worker
 * threads, 0 / 2 / 4: the planet is made again on the new queue, and the
 * refining shows how fast each builds (0: inside the update, a few patches
 * a frame). The HUD gives the patches drawn, their triangles, the deepest
 * level and the jobs building.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The state holds only
 * where the eye is on its round and how many workers FIRE chose: both pure
 * functions of the ticks and the controls. The planet, its meshes and the
 * queue are the draw side's (lab_planet3d.c), and what the threads have
 * built by a given frame (which differs from run to run) is never in the
 * state, so a replay compares equal with or without a GPU.
 *
 * Three parts:
 *   the RULES (start, update): the eye's angle round the planet and the
 *     worker count (FIRE). Pure: no GPU, no clock of their own, no thread.
 *   the PURE PARTS: the planet's surface (noise3d) and the eye's place on
 *     its circle, so the tests check them.
 *   the DRAW SIDE: the job queue, the planet and its meshes (file-scope
 *     statics: drawing state, never the lab's state). Made the first time a
 *     frame has the labs' lit pass (game/labs_gpu.h), and made again when
 *     FIRE changed the workers: the planet first released (its jobs leave
 *     the queue), the queue made again with the new count, the planet made
 *     on it. Each frame updates the planet for the eye and draws it.
 *
 * RELEASE ORDER. The planet BORROWS the queue, and its meshes borrow the
 * pass's device, so the planet always goes first. Two hooks:
 *   lab_on_leave (game/lab.h; another lab opened, this one started again,
 *     the program's end): the planet, then the queue's threads;
 *   lab_gpu_on_release (game/labs_gpu.h; the GPU going): the planet (the
 *     labs' shutdown has called the leave hook first, so it is usually gone).
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/dvec3.h"
#include "game/lab_tick.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/jobs.h"
#include "core/noise3d.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/orient3d.h"
#include "render3d/planet3d.h"
#include "game/lab.h"       /* lab_on_leave */
#include "game/labs_gpu.h"

enum { LAB_PLANET3D_CHOICES = 3 };   /* the worker counts FIRE cycles through: 0, 2, 4 */

typedef struct LabPlanet3d {
    float angle, prev_angle;   /* the eye's way round the planet, radians (prev_: last tick's) */
    int   choice;              /* which worker count (0 .. LAB_PLANET3D_CHOICES - 1) */
    int   presses;             /* how many times FIRE changed it (the tests read it) */
} LabPlanet3d;

/* Starts the lab: the eye high and coming down, no workers. */
static void lab_planet3d_start(LabPlanet3d *s, Uint64 seed);

/* One tick: the eye moves on round; FIRE picks the next worker count. */
static void lab_planet3d_update(LabPlanet3d *s, const LabTick *t);

/* Makes the queue and the planet on the labs' lit pass if need be (again
 * when the workers changed), updates and draws the planet (nothing 3D
 * without a GPU), then the HUD. */
static void lab_planet3d_draw(const LabPlanet3d *s, Renderer *r, float alpha, float time);

/* Taps FIRE every five seconds. */
static void lab_planet3d_bot(const LabPlanet3d *s, Input *in, Uint64 tick);

/* ---- Pure parts, so the tests can check them -------------------------------- */

/* The worker threads the state's choice asks for: 0, 2 or 4. */
static int lab_planet3d_workers(const LabPlanet3d *s);

/* The lab's planet's surface (a Planet3Surface; 'ctx' unused): noise3d
 * continents and ridges, a flat sea at height 0. */
static void lab_planet3d_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out);

/* The eye at 'angle' round its circle, from the planet's centre (metres):
 * its height above the ground there rises and falls twice a turn. */
static DVec3 lab_planet3d_eye(float angle);

/* The lab's numbers: metres, seconds and radians. */
static const int    WORKER_CHOICES[LAB_PLANET3D_CHOICES] = { 0, 2, 4 };
static const double RADIUS      = 2000.0;   /* the planet's, to sea level */
static const float  RELIEF      = 150.0f;   /* the most the ground rises above the sea (the surface stays inside) */
static const double FREQ        = 2.5;      /* the continents: noise cubes across the unit sphere */
static const Uint64 SEED        = 2026u;
enum { SLOTS = 1024, BUILDS = 6, MAX_OCTAVES = 9 };   /* the pool (58 KB a patch on the GPU); patches a frame */
static const float  START_ANGLE = 0.5f;     /* high and coming down */
static const float  ORBIT_RATE  = 0.12f;    /* the eye's turn round the planet, radians a second */
static const double LOW         = 25.0;     /* the eye's least height above the ground, metres */
static const double HIGH        = 4500.0;   /* and its greatest */
static const double TILT        = 0.35;     /* the circle's tilt from the equator, radians */
static const float  LOOK_LOW    = 0.25f;    /* how far below the horizon the eye looks when low, radians */
static const float  LOOK_HIGH   = 1.2f;     /* and when high */
static const float  TARGET_PX   = 10.0f;    /* a patch splits while one of its quads spans more pixels than this */
static const float  HUD_X       = 40.0f;
static const float  HUD_Y       = 900.0f;   /* the first HUD line's top */
static const float  HUD_SIZE    = 20.0f;
static const float  HUD_STEP    = 34.0f;    /* between HUD lines */
static const int    BOT_PERIOD  = 300;      /* ticks between the bot's FIRE taps */

/* Colours: art direction, so they stay in code. */
static const Color SEA    = { 0.06f, 0.16f, 0.34f, 1.0f };
static const Color SAND   = { 0.62f, 0.56f, 0.40f, 1.0f };
static const Color GRASS  = { 0.22f, 0.42f, 0.18f, 1.0f };
static const Color ROCK   = { 0.42f, 0.36f, 0.30f, 1.0f };
static const Color SNOW   = { 0.92f, 0.94f, 0.96f, 1.0f };
static const Color AMBIENT  = { 0.04f, 0.04f, 0.05f, 1.0f };
static const Color HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM  = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void wrap_turn(float *now, float *prev)
{
    const float turn = 2.0f * SDL_PI_F;
    if (*now > turn) { *now -= turn; *prev -= turn; }
}

static void lab_planet3d_start(LabPlanet3d *s, Uint64 seed)
{
    (void)seed;   /* the planet's seed is the lab's own: the same world every start */
    s->angle = s->prev_angle = START_ANGLE;
}

static void lab_planet3d_update(LabPlanet3d *s, const LabTick *t)
{
    s->prev_angle = s->angle;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->choice = (s->choice + 1) % LAB_PLANET3D_CHOICES;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->choice, (float)GAME_WIDTH * 0.5f);
    }
    s->angle += ORBIT_RATE * t->dt;
    wrap_turn(&s->angle, &s->prev_angle);
}

static int lab_planet3d_workers(const LabPlanet3d *s)
{
    return WORKER_CHOICES[SDL_clamp(s->choice, 0, LAB_PLANET3D_CHOICES - 1)];
}

/* ---- The pure parts ----------------------------------------------------------- */

static Color mix(Color a, Color b, float t)
{
    t = SDL_clamp(t, 0.0f, 1.0f);
    return (Color){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f };
}

static void lab_planet3d_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    (void)ctx;
    /* Octaves down to the size of the quads being built: the first is about
     * RADIUS / FREQ across, each next one half that. */
    int octaves = 1;
    double size = RADIUS / FREQ;   /* a while, not a for: a double is not a loop counter */
    while (size > detail * 2.0 && octaves < MAX_OCTAVES) {
        size *= 0.5;
        octaves++;
    }
    const double x = dir.x * FREQ, y = dir.y * FREQ, z = dir.z * FREQ;
    const double land = noise3d_fbm(SEED, x, y, z, SDL_min(octaves, 5), 2.0, 0.5) * 2.2 + 0.1;   /* > 0: land */
    if (land <= 0.0) {
        out->height = 0.0f;   /* the sea: flat */
        out->albedo = mix(SEA, SAND, (float)(1.0 + land * 12.0));   /* shallows lighter */
        return;
    }
    const double ridges = noise3d_ridged(SEED + 1u, x * 2.0, y * 2.0, z * 2.0, octaves, 2.0, 0.5);
    const double h = land * 50.0 + ridges * 95.0 * SDL_min(land * 4.0, 1.0);   /* mountains inland */
    out->height = (float)SDL_clamp(h, 0.0, (double)RELIEF);
    const float k = out->height / RELIEF;
    out->albedo = k < 0.03f ? SAND : k < 0.35f ? mix(GRASS, ROCK, (k - 0.03f) / 0.32f) : mix(ROCK, SNOW, (k - 0.6f) / 0.15f);
}

/* The eye's direction from the centre at 'angle': a circle tilted TILT
 * from the equator. */
static DVec3 eye_dir(double angle)
{
    const double c = SDL_cos(angle), s = SDL_sin(angle);
    return dvec3(c, s * SDL_sin(TILT), s * SDL_cos(TILT));
}

/* 0 at the lowest, 1 at the highest: down and up twice a turn. */
static double highness(double angle)
{
    return 0.5 + 0.5 * SDL_cos(2.0 * angle);
}

static DVec3 lab_planet3d_eye(float angle)
{
    const DVec3 dir = eye_dir((double)angle);
    Planet3Sample ground = { 0 };
    lab_planet3d_surface(NULL, dir, 1.0, &ground);   /* follows the ground: never into a hill */
    const double h = highness((double)angle);
    return dvec3_scale(dir, RADIUS + (double)ground.height + LOW + (HIGH - LOW) * h * h);
}

/* ---- The draw side ------------------------------------------------------------ */

/* The machinery: one of each for the program, zeroed before main. */
static Jobs    g_jobs;      /* the queue the planet borrows; zeroed = not made */
static Planet3 g_planet;    /* about 450 KB: static */
static bool    g_made;      /* the planet is made (on g_jobs, with g_workers threads) */
static int     g_workers;

/* lab_gpu_on_release: the planet's meshes go before the pass. */
static void release_planet(void)
{
    planet3_release(&g_planet);   /* takes its jobs out of the queue first */
    g_made = false;
}

/* lab_on_leave: the planet, then the queue it borrows. */
static void leave(void)
{
    release_planet();
    jobs_shutdown(&g_jobs);
}

/* Makes the queue with 'workers' threads and the planet on it (both again
 * if the workers changed). A queue whose threads cannot be made runs with
 * none; a planet that cannot be made is logged and not drawn. */
static void make_planet(Depth3 *d, int workers)
{
    if (g_made && g_workers == workers) return;
    release_planet();   /* first: its jobs leave the queue before the queue is made again */
    if (!jobs_init(&g_jobs, workers, "lab_planet3d")) (void)jobs_init(&g_jobs, 0, "lab_planet3d");
    g_workers = workers;
    lab_on_leave(leave);
    const Planet3Desc desc = {
        .radius = RADIUS, .relief = RELIEF, .surface = lab_planet3d_surface, .ctx = NULL,
        .slots = SLOTS, .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), .jobs = &g_jobs,
    };
    if (!planet3_init(&g_planet, d, &desc)) return;
    g_made = true;
    (void)lab_gpu_on_release(release_planet);
}

/* The camera at 'angle': its place and a basis looking ahead along the
 * circle, tipped down towards the ground (more the higher it is). */
static Basis3 camera_at(float angle, DVec3 eye)
{
    const DVec3 up = dvec3_normalise(eye, dvec3(0.0, 1.0, 0.0));
    const DVec3 ahead = dvec3_normalise(dvec3_sub(eye_dir((double)angle + 0.01), eye_dir((double)angle)), dvec3(0.0, 0.0, 1.0));
    const float look = LOOK_LOW + (LOOK_HIGH - LOOK_LOW) * (float)highness((double)angle);
    const DVec3 fwd = dvec3_add(dvec3_scale(ahead, SDL_cos(look)), dvec3_scale(up, -SDL_sin(look)));
    const Basis3 rough = { .up = dvec3_to_vec3(up), .forward = dvec3_to_vec3(fwd) };
    return basis3_orthonormalise(&rough);
}

/* The 3D half: the planet made if need be, updated for the eye and drawn. */
static void draw_planet(const LabPlanet3d *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    make_planet(d, lab_planet3d_workers(s));
    if (!g_made || !depth3_begin(d, r)) return;
    const float angle = s->prev_angle + (s->angle - s->prev_angle) * alpha;
    const DVec3 eye = lab_planet3d_eye(angle);   /* from the planet's centre, which is the world's origin */
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3(0.0f, 0.0f, 0.0f);   /* camera-relative: the eye at the origin, the planet at -eye */
    scene.view = camera_at(angle, eye);
    scene.near = 1.0f;
    scene.time = time;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.planet_radius = 0.0f;   /* no painted planet: this one is solid */
    scene.fog_density = 0.0f;
    scene.fog_falloff = 0.0f;
    scene.sky_up = (Color){ 0.0f, 0.0f, 0.0f, 1.0f };
    scene.ambient = AMBIENT;
    scene.sun_dir = vec3(0.6f, 0.5f, 0.62f);
    const Planet3Turn none = { dvec3(1, 0, 0), dvec3(0, 1, 0), dvec3(0, 0, 1) };   /* the planet unturned */
    const float tan_x = SDL_tanf(scene.fov_x * 0.5f), tan_y = tan_x * (1080.0f / 1920.0f);
    const Planet3View view = {
        .eye = eye,
        .forward = dvec3_from_vec3(scene.view.forward),
        .cone = SDL_atanf(SDL_sqrtf(tan_x * tan_x + tan_y * tan_y)) + 0.1f,   /* the view's corners, and a margin */
        .pixels = (float)GAME_WIDTH * 0.5f / tan_x,
        .target = TARGET_PX,
        .builds = BUILDS,
    };
    planet3_update(&g_planet, d, &view);
    depth3_end_casters(d);   /* the planet casts no shadow (the maps reach metres, the planet is kilometres) */
    planet3_draw(&g_planet, d, dvec3_scale(eye, -1.0), &none);
    depth3_end(d, r, &scene);
}

/* The HUD: what the planet drew and what it is building. */
static void draw_hud(const LabPlanet3d *s, Renderer *r, bool drawn)
{
    char line[160];   /* snprintf never writes past 'sizeof line' bytes */
    float y = HUD_Y;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 3.6f, (Color){ 0, 0, 0, 0.55f });
    const int workers = lab_planet3d_workers(s);
    if (drawn && g_made) {
        const Planet3Stats *st = &g_planet.stats;
        snprintf(line, sizeof line, "%d WORKERS   %d PATCHES   %d TRIANGLES   LEVEL %d   %d JOBS BUILDING   POOL %d/%d",
                 workers, st->drawn, st->triangles, st->deepest, st->building, st->used, (int)SLOTS);
    } else if (drawn) {
        snprintf(line, sizeof line, "%d WORKERS   NO PLANET (SEE THE LOG)", workers);
    } else {
        snprintf(line, sizeof line, "%d WORKERS   NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN", workers);
    }
    font_draw_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    font_draw_text(r, "PATCHES SPLIT ROUND THE EYE AS THEIR JOBS FINISH - NOISE3D GROUND - A FLAT SEA",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    y += HUD_STEP;
    font_draw_text(r, "FIRE: WORKERS 0 / 2 / 4 (THE PLANET IS MADE AGAIN)", vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_planet3d_draw(const LabPlanet3d *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_planet(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_planet3d_bot(const LabPlanet3d *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % (Uint64)BOT_PERIOD) >= (Uint64)BOT_PERIOD - 3;   /* a tap every five seconds */
}

/* PLANET 3D: FIRE cycles the workers; the surface is pure and inside the
 * planet's relief; the eye never goes under the ground and climbs high. */
static void lab_planet3d_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("planet3d"), 1, LAB_TEST_TICKS);
    const LabPlanet3d *s = LAB_AS(LabPlanet3d, &run.state);
    /* FIRE at the end of every five seconds: twice in ten, 0 to 2 to 4 workers. */
    CHECK(s->presses == 2 && lab_planet3d_workers(s) == 4 && s->angle > s->prev_angle);
    bool inside = true, same = true, land = false, sea = false;
    for (int i = 0; i < 300; i++) {
        const DVec3 dir = dvec3_normalise(dvec3(SDL_sin(i * 1.3), SDL_cos(i * 0.7), SDL_sin(i * 2.9 + 1.0)), dvec3(0, 1, 0));
        Planet3Sample a = { 0 }, b = { 0 };
        lab_planet3d_surface(NULL, dir, i % 2 == 0 ? 1.0 : 300.0, &a);
        lab_planet3d_surface(NULL, dir, i % 2 == 0 ? 1.0 : 300.0, &b);
        inside = inside && a.height >= 0.0f && a.height <= 150.0f;
        same = same && a.height == b.height && a.albedo.r == b.albedo.r;
        land = land || a.height > 20.0f;
        sea = sea || a.height == 0.0f;
    }
    CHECK(inside && same && land && sea);
    double lowest = 1e9, highest = 0.0;
    for (int i = 0; i < 64; i++) {
        const float angle = (float)i * 0.1f;
        const DVec3 eye = lab_planet3d_eye(angle);
        Planet3Sample ground = { 0 };
        lab_planet3d_surface(NULL, dvec3_normalise(eye, dvec3(0, 1, 0)), 1.0, &ground);
        const double above = dvec3_length(eye) - 2000.0 - (double)ground.height;
        lowest = SDL_min(lowest, above);
        highest = SDL_max(highest, above);
    }
    CHECK(lowest > 20.0 && lowest < 100.0 && highest > 4000.0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(planet3d, LabPlanet3d, "PLANET 3D", "A WHOLE PLANET FINER ROUND THE EYE, ITS PATCHES BUILT AS JOBS. FIRE: WORKERS 0 / 2 / 4", "lit", lab_planet3d_check);
