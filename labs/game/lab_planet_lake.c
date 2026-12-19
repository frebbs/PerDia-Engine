/* =============================================================================
 * game/lab_planet_lake.c: the PLANET LAKE lab, a lake above the sea drawn
 * by a host-supplied water level, in the lit 3D pass
 *
 * What it shows: RAISED WATER (render3d/depth3d_sea.h, Depth3Vertex.water)
 * from the host's side. The planet's surface here is the lab's own: rolling
 * land 400 m above the sea with a round basin in it, and the surface gives
 * the planet a WATER LEVEL per place (Planet3Sample.water): the lake's in
 * the basin, and on the land round it a level below the ground. The engine
 * then draws everything below that level as water, at 392 m, with the sea's
 * own shading: the bed seen through the shallows, deep water dark, the sky
 * mirrored, the sun's glint; calm (raised water keeps a share of the sea's
 * waves and has no surf), in fresh water's own colours (Depth3Sea.lake_*). The eye circles the lake 260 m above it. FIRE
 * moves the sun (day, low sun, night); ALT takes the water level away (the
 * planet made again with none) to show the bare basin.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The planet, its
 * meshes and the job queue are the draw side's (file-scope statics), made
 * again when ALT changes the surface.
 *
 * Three parts:
 *   the RULES (start, update): the circle's phase, the sun, the switch. Pure.
 *   the PURE PARTS: the ground and the water level at a place
 *     (lab_planet_lake_ground), the eye on its circle, so the tests check them.
 *   the DRAW SIDE: the queue and the planet (made the first time a frame has
 *     the labs' lit pass), the world turned so the lake's middle is straight
 *     down (planet3_turn_below), the scene with its air, the planet and the
 *     sea's shading (the sea itself lies far below the land), then the HUD.
 *
 * RELEASE ORDER, as lab_planet_sea.c: the planet borrows the queue and the
 * pass's device, so it goes first, in both hooks.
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
#include "render3d/depth3d_air.h"
#include "render3d/depth3d_sea.h"
#include "render3d/orient3d.h"
#include "render3d/planet3d.h"
#include "game/lab.h"       /* lab_on_leave */
#include "game/labs_gpu.h"

enum { LAB_PLANET_LAKE_SUNS = 3 };   /* the suns FIRE cycles through: day, low sun, night */

typedef struct LabPlanetLake {
    float phase, prev_phase;   /* 0..1 round the circle (prev_: last tick's) */
    int   sun;                 /* which sun (0 .. LAB_PLANET_LAKE_SUNS - 1) */
    bool  dry;                 /* ALT: no water level given: the bare basin */
    int   presses;             /* how many times FIRE or ALT changed something (the tests read it) */
} LabPlanetLake;

/* What the lab's surface is at one place (lab_planet_lake_ground). */
typedef struct LabLakeGround {
    double height;   /* metres above the sea */
    double water;    /* the water level the planet is given, metres above the sea */
    bool basin;      /* in the basin */
} LabLakeGround;

static void lab_planet_lake_start(LabPlanetLake *s, Uint64 seed);
static void lab_planet_lake_update(LabPlanetLake *s, const LabTick *t);
static void lab_planet_lake_draw(const LabPlanetLake *s, Renderer *r, float alpha, float time);
static void lab_planet_lake_bot(const LabPlanetLake *s, Input *in, Uint64 tick);

/* ---- Pure parts, so the tests can check them -------------------------------- */

/* The ground at 'dir' (planet frame, length 1) and the water level a host
 * gives there: LEVEL anywhere in the basin (where the ground is above it,
 * still dry: the water ends where the ground crosses the level), and on the
 * land outside a level DRY metres below the ground, at most LEVEL, so no
 * hollow outside the basin fills. 'raised' false: the sea's level (0)
 * everywhere, as a surface that gives none. Pure. */
static LabLakeGround lab_planet_lake_ground(DVec3 dir, bool raised);

/* The lab's numbers: metres, seconds and radians. */
static const double RADIUS     = 200000.0;    /* the planet's, to the sea level */
static const double RELIEF     = 1000.0;      /* the most the ground lies from the sea level */
static const double LAND       = 400.0;       /* the land's least height */
static const double ROLL       = 30.0;        /* the land's rolling, about twice this up from LAND ... */
static const double ROLL_SIZE  = 1500.0;      /* ... over hills about this wide */
static const double BASIN      = 1200.0;      /* the basin's radius */
static const double BASIN_DEEP = 45.0;        /* its middle below the land */
static const double LEVEL      = 392.0;       /* the lake's level */
static const double DRY        = 1.0;         /* outside the basin, the level this far below the ground */
static const Uint64 SEED       = 2468u;
enum { SLOTS = 1536, BUILDS = 10, WORKERS = 4 };   /* the pool (63 KB a patch on the GPU) */
static const double ORBIT      = 1600.0;      /* the eye's circle round the lake's middle */
static const double EYE_OVER   = 260.0;       /* and its height over the lake */
static const float  ROUND      = 60.0f;       /* seconds a circle takes */
static const float  PITCH      = 0.2f;        /* how far below the horizon the eye looks, radians */
static const float  SUN_HEIGHT[LAB_PLANET_LAKE_SUNS]  = { 0.6f, 0.06f, -0.45f };   /* radians above the horizon */
static const float  SUN_BEARING[LAB_PLANET_LAKE_SUNS] = { 2.4f, 1.9f, 1.9f };      /* radians east of north */
static const float  STORM      = 0.4f;        /* the sea's waves: the lake keeps raised_waves of their slope */
static const float  TARGET_PX  = 8.0f;
static const float  NEAR       = 0.25f;
static const float  DARKEST    = 0.03f;
static const float  HUD_X      = 40.0f;
static const float  HUD_Y      = 900.0f;
static const float  HUD_SIZE   = 20.0f;
static const float  HUD_STEP   = 34.0f;
static const int    BOT_PERIOD = 480;         /* ticks between the bot's FIRE taps */
static const int    BOT_ALT    = 1800;        /* ... and its ALT taps */
static const char  *SUN_NAME[LAB_PLANET_LAKE_SUNS] = { "DAY", "LOW SUN", "NIGHT" };

/* Colours: art direction, so they stay in code. */
static const Color AMBIENT   = { 0.02f, 0.022f, 0.03f, 1.0f };
static const Color SKY_LIGHT = { 0.05f, 0.07f, 0.10f, 1.0f };
static const Color FOG       = { 0.52f, 0.62f, 0.76f, 1.0f };
static const Color GRASS     = { 0.20f, 0.32f, 0.12f, 1.0f };
static const Color BED       = { 0.42f, 0.38f, 0.28f, 1.0f };
static const Color HUD_TEXT  = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM   = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_planet_lake_start(LabPlanetLake *s, Uint64 seed)
{
    (void)seed;   /* the planet's seed is the lab's own */
    s->phase = s->prev_phase = 0.0f;
    s->sun = 0;
    s->dry = false;
}

static void lab_planet_lake_update(LabPlanetLake *s, const LabTick *t)
{
    s->prev_phase = s->phase;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->sun = (s->sun + 1) % LAB_PLANET_LAKE_SUNS;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->sun, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(t->in, ACTION_ALT)) {
        s->dry = !s->dry;
        s->presses++;
        lab_emit(t, EVT_LAB_CHANGED, s->dry ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    s->phase += t->dt / ROUND;
    if (s->phase >= 1.0f) { s->phase -= 1.0f; s->prev_phase -= 1.0f; }
}

/* ---- The pure parts ----------------------------------------------------------- */

static LabLakeGround lab_planet_lake_ground(DVec3 dir, bool raised)
{
    /* The lake's middle is at +z (latitude 0, longitude 0); the distance along the ground from it. */
    const double from = SDL_acos(SDL_clamp(dir.z, -1.0, 1.0)) * RADIUS;
    const double k = RADIUS / ROLL_SIZE;
    /* Hills only rise from the land's height: the basin's rim never lies below the lake (a level above its rim
     * would end the water in a wall along the rim, as a host's level must not). */
    const double roll = ROLL * (1.0 + noise3d_fbm(SEED, dir.x * k, dir.y * k, dir.z * k, 4, 2.0, 0.5));
    const double u = SDL_min(from / BASIN, 1.0);
    const double bowl = BASIN_DEEP * (1.0 - u * u);   /* a round basin, its rim at the land's height */
    LabLakeGround g;
    g.height = LAND + roll * u * u - bowl;            /* the rolling eased out towards the basin's middle */
    g.water = 0.0;
    g.basin = from < BASIN;
    if (raised) g.water = from < BASIN ? LEVEL : SDL_min(LEVEL, g.height - DRY);
    return g;
}

/* The direction at latitude 'lat', longitude 'lon' (planet3_turn_below's). */
static DVec3 at_lat_lon(double lat, double lon)
{
    return dvec3(SDL_cos(lat) * SDL_sin(lon), SDL_sin(lat), SDL_cos(lat) * SDL_cos(lon));
}

/* ---- The draw side ------------------------------------------------------------ */

static Jobs      g_jobs;
static Planet3   g_planet;   /* about 450 KB: static */
static Depth3Sea g_sea;
static bool      g_jobs_made, g_made, g_made_dry, g_sea_ready;

/* The planet's surface: the ground, its colour (grass, the bed below the level) and the water level. */
static void lake_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    (void)detail;
    const bool raised = ctx == NULL;   /* ctx: anything but NULL means the dry basin */
    const LabLakeGround g = lab_planet_lake_ground(dir, raised);
    out->height = (float)g.height;
    out->water = (float)g.water;
    /* The bed's colour in the basin from 2 m above the level down. */
    const float wet = g.basin ? (float)SDL_clamp((LEVEL + 2.0 - g.height) / 4.0, 0.0, 1.0) : 0.0f;
    out->albedo = (Color){ GRASS.r + (BED.r - GRASS.r) * wet, GRASS.g + (BED.g - GRASS.g) * wet,
                           GRASS.b + (BED.b - GRASS.b) * wet, 1.0f };
    out->ground = depth3_ground_code(wet > 0.5f ? DEPTH3_GROUND_SAND : DEPTH3_GROUND_GRASS, 0.0f);
}

static void release_planet(void)
{
    planet3_release(&g_planet);
    g_made = false;
    g_sea_ready = false;
}

static void leave(void)
{
    release_planet();
    if (g_jobs_made) jobs_shutdown(&g_jobs);
    g_jobs_made = false;
}

static void make_planet(Depth3 *d, bool dry)
{
    static const int DRY_FLAG = 1;   /* a ctx that is not NULL: the dry basin */
    if (g_made && g_made_dry != dry) release_planet();
    if (g_made) return;
    if (!g_jobs_made) {
        if (!jobs_init(&g_jobs, WORKERS, "lab_planet_lake")) (void)jobs_init(&g_jobs, 0, "lab_planet_lake");
        g_jobs_made = true;
        lab_on_leave(leave);
    }
    const Planet3Desc desc = {
        .radius = RADIUS, .relief = (float)RELIEF, .surface = lake_surface, .ctx = dry ? &DRY_FLAG : NULL,
        .slots = SLOTS, .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), .jobs = &g_jobs,
    };
    if (!planet3_init(&g_planet, d, &desc)) return;
    g_made = true;
    g_made_dry = dry;
    (void)lab_gpu_on_release(release_planet);
    depth3_sea_default(&g_sea, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    depth3_water_sea(&g_sea.water, STORM, 0.0f);
    g_sea_ready = depth3_sea_init(d);
}

static Vec3 sun_dir(int sun)
{
    const int i = SDL_clamp(sun, 0, LAB_PLANET_LAKE_SUNS - 1);
    return vec3(SDL_cosf(SUN_HEIGHT[i]) * SDL_sinf(SUN_BEARING[i]), SDL_sinf(SUN_HEIGHT[i]),
                SDL_cosf(SUN_HEIGHT[i]) * SDL_cosf(SUN_BEARING[i]));
}

/* The scene: the eye on its circle round the lake's middle (the world's
 * origin, straight over it), looking at the middle and a little down. */
static void make_scene(Depth3Scene *scene, const LabPlanetLake *s, float phase, float time)
{
    depth3_scene_default(scene);
    const float a = phase * 2.0f * SDL_PI_F;
    scene->eye = vec3((float)ORBIT * SDL_sinf(a), (float)(LEVEL + EYE_OVER), (float)ORBIT * SDL_cosf(a));
    scene->view = basis3_from_yaw_pitch_roll(a + SDL_PI_F, PITCH, 0.0f);   /* back towards the middle */
    scene->near = NEAR;
    scene->time = time;
    scene->sky = DEPTH3_SKY_ATMOSPHERE;
    scene->planet_radius = 0.0f;
    scene->fog_density = 0.00003f;
    scene->fog_falloff = 0.0004f;
    scene->cloud_cover = 0.2f;
    scene->ambient = AMBIENT;
    scene->sun_dir = sun_dir(s->sun);
    scene->sky_box = 1000.0f;
    depth3_air_default(&scene->air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    const Color day = depth3_air_sunlight(&scene->air, scene->eye, scene->sun_dir);
    const float lit = SDL_max((day.r + day.g + day.b) / 3.0f, DARKEST);
    scene->sun = (Color){ scene->sun.r * day.r, scene->sun.g * day.g, scene->sun.b * day.b, 1.0f };
    scene->fog = (Color){ FOG.r * SDL_max(day.r, DARKEST), FOG.g * SDL_max(day.g, DARKEST), FOG.b * lit, 1.0f };
    scene->sky_zenith = (Color){ scene->sky_zenith.r * lit, scene->sky_zenith.g * lit, scene->sky_zenith.b * lit, 1.0f };
    scene->sky_up = (Color){ SKY_LIGHT.r * lit, SKY_LIGHT.g * lit, SKY_LIGHT.b * lit, 1.0f };
}

static void draw_planet(const LabPlanetLake *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    make_planet(d, s->dry);
    if (!g_made || !depth3_begin(d, r)) return;
    Depth3Scene scene;
    make_scene(&scene, s, s->prev_phase + (s->phase - s->prev_phase) * alpha, time);
    const Planet3Turn turn = planet3_turn_below(0.0, 0.0);   /* the lake's middle straight down */
    const DVec3 centre = dvec3(0.0, -RADIUS, 0.0);
    const float tan_x = SDL_tanf(scene.fov_x * 0.5f), tan_y = tan_x * (1080.0f / 1920.0f);
    const Planet3View view = {
        .eye = planet3_eye_in_planet(&turn, centre, dvec3_from_vec3(scene.eye)),
        .forward = planet3_dir_in_planet(&turn, dvec3_from_vec3(scene.view.forward)),
        .cone = SDL_atanf(SDL_sqrtf(tan_x * tan_x + tan_y * tan_y)) + 0.1f,
        .pixels = (float)GAME_WIDTH * 0.5f / tan_x,
        .target = TARGET_PX,
        .builds = BUILDS,
    };
    planet3_update(&g_planet, d, &view);
    depth3_end_casters(d);
    planet3_draw(&g_planet, d, centre, &turn);
    if (g_sea_ready) depth3_sea_draw(d, &g_sea, scene.eye, (double)time);   /* the shading the lake is drawn by */
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabPlanetLake *s, Renderer *r, bool drawn)
{
    char line[200];
    float y = HUD_Y;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 3.6f,
                  (Color){ 0, 0, 0, 0.55f });
    const char *sun = SUN_NAME[SDL_clamp(s->sun, 0, LAB_PLANET_LAKE_SUNS - 1)];
    const char *water = s->dry ? "NO WATER LEVEL: THE BARE BASIN" : "LAKE AT 392 M";
    if (drawn && g_made) {
        snprintf(line, sizeof line, "%s   SUN: %s   %d PATCHES   LEVEL %d", water, sun, g_planet.stats.drawn,
                 g_planet.stats.deepest);
    } else {
        snprintf(line, sizeof line, "%s   SUN: %s   %s", water, sun,
                 drawn ? "NO PLANET (SEE THE LOG)" : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    }
    lab_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    lab_text(r, "A LAKE 392 M ABOVE THE SEA FROM A WATER LEVEL THE HOST GIVES EACH PLACE - CALM, NO SURF",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    y += HUD_STEP;
    lab_text(r, "FIRE: THE SUN - DAY / LOW SUN / NIGHT    ALT: NO WATER LEVEL", vec2(HUD_X, y), HUD_SIZE,
                   FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_planet_lake_draw(const LabPlanetLake *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_planet(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);
}

static void lab_planet_lake_bot(const LabPlanetLake *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % (Uint64)BOT_PERIOD) >= (Uint64)BOT_PERIOD - 3;
    in->down[ACTION_ALT] = (tick % (Uint64)BOT_ALT) >= (Uint64)BOT_ALT - 3;
}

/* PLANET LAKE: FIRE moves the sun; the basin's middle lies under the level
 * and carries it, the land outside is above its own level (dry) and the
 * dry surface gives none; a patch over the lake built from the surface has
 * corners under its water and corners above it; the sea is calm there. */
static void lab_planet_lake_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("planet_lake"), 1, LAB_TEST_TICKS);
    const LabPlanetLake *s = LAB_AS(LabPlanetLake, &run.state);
    CHECK(s->presses == 1 && s->sun == 1 && !s->dry && s->phase > s->prev_phase);
    const LabLakeGround mid = lab_planet_lake_ground(at_lat_lon(0.0, 0.0), true);
    CHECK(mid.water == LEVEL && mid.height < LEVEL - 30.0);
    bool dry_outside = true;
    for (int i = 0; i < 64; i++) {   /* a ring 3 km out, and one 1.5 km out */
        const double a = i * (2.0 * SDL_PI_D / 64.0);
        for (double out = 1500.0; out <= 3000.0; out += 1500.0) {
            const LabLakeGround g = lab_planet_lake_ground(at_lat_lon(out / RADIUS * SDL_cos(a), out / RADIUS * SDL_sin(a)), true);
            dry_outside = dry_outside && g.water <= g.height - DRY + 1e-9 && g.water <= LEVEL;
        }
    }
    CHECK(dry_outside && lab_planet_lake_ground(at_lat_lon(0.0, 0.0), false).water == 0.0);
    static Planet3Scratch scratch;
    static Depth3Vertex v[PLANET3_GRID_VERTICES];
    const Planet3Desc desc = { .radius = RADIUS, .relief = (float)RELIEF, .surface = lake_surface };
    DVec3 corner;
    /* Face 4 (+z), level 7: the patch holding the lake's middle (u, v = 0) and its shore. */
    REQUIRE(planet3_build_patch(&desc, 4, 7, 64, 64, false, &scratch, v, &corner) == PLANET3_GRID_VERTICES);
    int under = 0, above = 0;
    for (int i = 0; i < PLANET3_GRID_VERTICES; i++) {
        const double h = dvec3_length(dvec3_add(corner, dvec3(v[i].x, v[i].y, v[i].z))) - RADIUS;
        under += h < v[i].water;
        above += h > v[i].water;
    }
    CHECK(under > 10 && above > 10);
    Depth3Sea sea;
    depth3_sea_default(&sea, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    const Depth3SeaRaised calm = depth3_sea_raised(&sea, (float)LEVEL);
    CHECK(calm.foam == 0.0f && calm.waves < 0.5f);
    /* Fresh water's own colours. */
    CHECK(SDL_fabsf(calm.shallow.g - sea.lake_shallow.g) < 1e-6f && SDL_fabsf(calm.clarity - sea.lake_clarity) < 1e-5f);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(planet_lake, LabPlanetLake, "PLANET LAKE", "A LAKE ABOVE THE SEA FROM A HOST'S WATER LEVEL. FIRE: THE SUN; ALT: NO WATER", "lit", lab_planet_lake_check);
