/* =============================================================================
 * game/lab_planet_air.c: the PLANET AIR lab, a planet's air and its city
 * lights from orbit down to the street, in the lit 3D pass
 *
 * What it shows: render3d/depth3d_air.h with render3d/planet3d.h. A planet
 * of 200 km radius (continents, mountains, a flat sea and towns, from
 * core/noise3d.h) under an Earth-like shell of air, seen by an eye that
 * falls from 800 km to 2 m above one place and climbs back, slowly while
 * low (its height changes as an exponential, 48 seconds a round). From
 * orbit: the thin bright limb against space, the day side hazed blue, a red
 * band along the terminator, the towns' lights on the night side; coming
 * down, the black sky turning blue round the eye, the ground's own sky and
 * fog taking over below 25 km, the sun's shadows coming on below 3 km. FIRE
 * moves the sun: high (day), on the horizon (dusk), below it (night), so
 * the place under the eye is in each light in turn. The HUD gives the
 * height, how much of the shell's look is seen, the sun and the patches.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The state holds
 * where the eye is on its round and which sun FIRE chose. The planet, its
 * meshes and the job queue are the draw side's (file-scope statics), and
 * which patches are built by a frame is never in the state.
 *
 * Three parts:
 *   the RULES (start, update): the round's phase and the sun (FIRE). Pure.
 *   the PURE PARTS: the surface (noise3d: ground, sea, towns that glow), the
 *     eye's height on its round, the sun's direction, so the tests check them.
 *   the DRAW SIDE: the queue and the planet (made the first time a frame has
 *     the labs' lit pass), the world placed so the point under the eye is
 *     straight down with sea level at y = 0 (planet3_turn_below), the scene
 *     with its air, the planet drawn, then the HUD.
 *
 * RELEASE ORDER, as lab_planet3d.c: the planet borrows the queue and the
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
#include "render3d/orient3d.h"
#include "render3d/planet3d.h"
#include "game/lab.h"       /* lab_on_leave */
#include "game/labs_gpu.h"

enum { LAB_PLANET_AIR_SUNS = 3 };   /* the suns FIRE cycles through: day, dusk, night */

typedef struct LabPlanetAir {
    float phase, prev_phase;   /* 0..1 round the fall and the climb: 0 the highest, 0.5 the lowest (prev_: last tick's) */
    int   sun;                 /* which sun (0 .. LAB_PLANET_AIR_SUNS - 1) */
    int   presses;             /* how many times FIRE changed it (the tests read it) */
} LabPlanetAir;

/* Starts the lab: the eye at the top of its round, the sun at dusk. */
static void lab_planet_air_start(LabPlanetAir *s, Uint64 seed);

/* One tick: the eye moves on round; FIRE picks the next sun. */
static void lab_planet_air_update(LabPlanetAir *s, const LabTick *t);

/* Makes the queue and the planet on the labs' lit pass if need be, draws
 * the planet in its air (nothing 3D without a GPU), then the HUD. */
static void lab_planet_air_draw(const LabPlanetAir *s, Renderer *r, float alpha, float time);

/* Taps FIRE every eight seconds. */
static void lab_planet_air_bot(const LabPlanetAir *s, Input *in, Uint64 tick);

/* ---- Pure parts, so the tests can check them -------------------------------- */

/* The planet's surface (a Planet3Surface; 'ctx' unused): noise3d continents
 * and ridges, a flat sea at height 0, towns on low land that glow. */
static void lab_planet_air_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out);

/* The eye's height above the ground at 'phase' on its round, metres: HIGH
 * at 0 and 1, LOW at 0.5, as an exponential between. */
static double lab_planet_air_height(float phase);

/* Towards the sun for sun choice 'sun', in the world the lab draws in (y up
 * over the place under the eye; the camera looks north, +z). */
static Vec3 lab_planet_air_sun(int sun);

/* The lab's numbers: metres, seconds and radians. */
static const double RADIUS      = 200000.0;   /* the planet's, to sea level */
static const float  RELIEF      = 3000.0f;    /* the most the ground rises above the sea */
static const double FREQ        = 3.0;        /* the continents: noise cubes across the unit sphere */
static const double TOWN_FREQ   = 120.0;      /* the towns: noise cubes across the unit sphere (about 1.7 km each) */
static const double STREET_FREQ = 4000.0;     /* their streets and dark blocks (about 50 m) */
static const float  TOWN_SHARE  = 0.72f;      /* the town noise over which there is a town (a few percent of the land) */
static const float  TOWN_GLOW   = 1.6f;       /* the brightest street's glow */
static const Uint64 SEED        = 2027u;
enum { SLOTS = 1536, BUILDS = 10, WORKERS = 4, MAX_OCTAVES = 14 };   /* the pool (58 KB a patch on the GPU) */
static const double LAT         = 0.21;       /* the place under the eye (planet3_turn_below) */
static const double LON         = 1.95;
static const double HIGH        = 800000.0;   /* the eye's greatest height above the ground */
static const double LOW         = 2.0;        /* and its least */
static const float  ROUND       = 48.0f;      /* seconds the fall and the climb take together */
static const float  PITCH_LOW   = 0.05f;      /* how far below the horizon the eye looks when low, radians */
static const float  PITCH_HIGH  = 0.30f;      /* and when high: below the planet's edge (the limb near the top) */
static const float  SUN_HEIGHT[LAB_PLANET_AIR_SUNS] = { 0.62f, 0.035f, -0.45f };   /* radians above the horizon */
static const float  SUN_BEARING = 0.9f;       /* radians east of north */
static const float  TARGET_PX   = 8.0f;       /* a patch splits while one of its quads spans more pixels than this */
static const float  NEAR        = 0.25f;      /* the near plane, metres */
static const float  DARKEST     = 0.03f;      /* the ground's sky and fog by night, a share of the day's */
static const float  HUD_X       = 40.0f;
static const float  HUD_Y       = 900.0f;
static const float  HUD_SIZE    = 20.0f;
static const float  HUD_STEP    = 34.0f;
static const int    BOT_PERIOD  = 480;        /* ticks between the bot's FIRE taps */
static const char  *SUN_NAME[LAB_PLANET_AIR_SUNS] = { "DAY", "DUSK", "NIGHT" };

/* Colours: art direction, so they stay in code. */
static const Color SEA       = { 0.03f, 0.09f, 0.22f, 1.0f };
static const Color SHALLOW   = { 0.08f, 0.26f, 0.38f, 1.0f };
static const Color SAND      = { 0.62f, 0.56f, 0.40f, 1.0f };
static const Color GRASS     = { 0.20f, 0.38f, 0.15f, 1.0f };
static const Color ROCK      = { 0.40f, 0.35f, 0.29f, 1.0f };
static const Color SNOW      = { 0.92f, 0.94f, 0.96f, 1.0f };
static const Color TOWN      = { 0.42f, 0.40f, 0.38f, 1.0f };
static const Color CITY_LIGHT = { 1.0f, 0.62f, 0.30f, 1.0f };   /* the towns' glow: sodium lamps */
static const Color AMBIENT   = { 0.02f, 0.022f, 0.03f, 1.0f };
static const Color SKY_LIGHT = { 0.05f, 0.07f, 0.10f, 1.0f };
static const Color FOG       = { 0.52f, 0.62f, 0.76f, 1.0f };
static const Color HUD_TEXT  = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM   = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_planet_air_start(LabPlanetAir *s, Uint64 seed)
{
    (void)seed;   /* the planet's seed is the lab's own: the same world every start */
    s->phase = s->prev_phase = 0.0f;
    s->sun = 1;
}

static void lab_planet_air_update(LabPlanetAir *s, const LabTick *t)
{
    s->prev_phase = s->phase;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->sun = (s->sun + 1) % LAB_PLANET_AIR_SUNS;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->sun, (float)GAME_WIDTH * 0.5f);
    }
    s->phase += t->dt / ROUND;
    if (s->phase >= 1.0f) { s->phase -= 1.0f; s->prev_phase -= 1.0f; }
}

/* ---- The pure parts ----------------------------------------------------------- */

static Color mix(Color a, Color b, float t)
{
    t = SDL_clamp(t, 0.0f, 1.0f);
    return (Color){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f };
}

static void lab_planet_air_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    (void)ctx;
    /* Octaves down to the size of the quads being built. */
    int octaves = 1;
    double size = RADIUS / FREQ;   /* a while, not a for: a double is not a loop counter */
    while (size > detail * 2.0 && octaves < MAX_OCTAVES) {
        size *= 0.5;
        octaves++;
    }
    const double x = dir.x * FREQ, y = dir.y * FREQ, z = dir.z * FREQ;
    const double land = noise3d_fbm(SEED, x, y, z, SDL_min(octaves, 6), 2.0, 0.5) * 2.2 + 0.12;   /* > 0: land */
    if (land <= 0.0) {
        out->height = 0.0f;   /* the sea: flat */
        out->albedo = mix(SEA, SHALLOW, (float)(1.0 + land * 10.0));
        return;
    }
    const double ridges = noise3d_ridged(SEED + 1u, x * 2.0, y * 2.0, z * 2.0, octaves, 2.0, 0.5);
    const double h = land * 600.0 + ridges * ridges * 2600.0 * SDL_min(land * 3.0, 1.0);   /* mountains inland */
    out->height = (float)SDL_clamp(h, 0.0, (double)RELIEF);
    const float k = out->height / RELIEF;
    out->albedo = k < 0.02f ? SAND : k < 0.4f ? mix(GRASS, ROCK, (k - 0.02f) / 0.38f) : mix(ROCK, SNOW, (k - 0.55f) / 0.15f);
    /* Towns: on low land, where a fine noise is high; brightest at their hearts. */
    const double town = noise3d_fbm(SEED + 2u, dir.x * TOWN_FREQ, dir.y * TOWN_FREQ, dir.z * TOWN_FREQ, 3, 2.0, 0.5) + 0.5;
    const float in_town = (float)((town - (double)TOWN_SHARE) / (1.0 - (double)TOWN_SHARE)) * SDL_max(1.0f - k * 4.0f, 0.0f);
    if (in_town > 0.0f) {
        const double street = noise3d_fbm(SEED + 3u, dir.x * STREET_FREQ, dir.y * STREET_FREQ, dir.z * STREET_FREQ, 2, 2.0, 0.5);
        out->albedo = mix(out->albedo, TOWN, in_town * 3.0f);
        out->glow = TOWN_GLOW * SDL_min(in_town * 2.0f, 1.0f) * (float)SDL_clamp(0.5 + street * 2.0, 0.1, 1.0);
    }
}

static double lab_planet_air_height(float phase)
{
    const double u = phase < 0.5f ? (double)phase * 2.0 : (1.0 - (double)phase) * 2.0;   /* 0 high .. 1 low */
    const double k = u * u * (3.0 - 2.0 * u);
    return SDL_exp(SDL_log(HIGH) + (SDL_log(LOW) - SDL_log(HIGH)) * k);
}

static Vec3 lab_planet_air_sun(int sun)
{
    const float up = SUN_HEIGHT[SDL_clamp(sun, 0, LAB_PLANET_AIR_SUNS - 1)];
    return vec3(SDL_cosf(up) * SDL_sinf(SUN_BEARING), SDL_sinf(up), SDL_cosf(up) * SDL_cosf(SUN_BEARING));
}

/* The ground's height at the place under the eye. */
static float ground_below(void)
{
    const Planet3Turn turn = planet3_turn_below(LAT, LON);
    Planet3Sample g = { 0 };
    lab_planet_air_surface(NULL, planet3_dir_in_planet(&turn, dvec3(0.0, 1.0, 0.0)), 0.5, &g);
    return g.height;
}

/* ---- The draw side ------------------------------------------------------------ */

static Jobs    g_jobs;      /* the queue the planet borrows; zeroed = not made */
static Planet3 g_planet;    /* about 450 KB: static */
static bool    g_made;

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

static void make_planet(Depth3 *d)
{
    if (g_made) return;
    if (!jobs_init(&g_jobs, WORKERS, "lab_planet_air")) (void)jobs_init(&g_jobs, 0, "lab_planet_air");
    lab_on_leave(leave);
    const Planet3Desc desc = {
        .radius = RADIUS, .relief = RELIEF, .surface = lab_planet_air_surface, .ctx = NULL, .slots = SLOTS,
        .pattern = depth3_material_night(depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f)),   /* towns glow by night */
        .glow = CITY_LIGHT, .jobs = &g_jobs,
    };
    if (!planet3_init(&g_planet, d, &desc)) return;
    g_made = true;
    (void)lab_gpu_on_release(release_planet);
}

/* The scene: the eye 'height' over the ground, looking north and down. */
static void make_scene(Depth3Scene *scene, const LabPlanetAir *s, double height, float time)
{
    depth3_scene_default(scene);
    const double eye_y = (double)ground_below() + height;
    scene->eye = vec3(0.0f, (float)eye_y, 0.0f);
    /* Below the horizon (the planet's edge, seen from this high) by a little
     * when low, more when high, so the limb and the space above it show. */
    const double k = SDL_clamp(SDL_log(height / LOW) / SDL_log(HIGH / LOW), 0.0, 1.0);   /* 0 low .. 1 high */
    const double dip = SDL_acos(RADIUS / (RADIUS + height));
    const float pitch = (float)dip + PITCH_LOW + (PITCH_HIGH - PITCH_LOW) * (float)(k * k);
    scene->view = basis3_from_yaw_pitch_roll(0.0f, pitch, 0.0f);
    scene->near = NEAR;
    scene->time = time;
    scene->sky = DEPTH3_SKY_ATMOSPHERE;
    scene->planet_radius = 0.0f;   /* no painted planet in the sky */
    scene->fog_density = 0.00006f;
    scene->fog_falloff = 0.0004f;
    scene->cloud_cover = 0.25f;
    scene->ambient = AMBIENT;
    scene->sun_dir = lab_planet_air_sun(s->sun);
    scene->sky_box = 1000.0f;   /* the air pushes it out beyond the planet (depth3_air_fit) */
    depth3_air_default(&scene->air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    /* The ground's own look by the sunlight where the eye is (the air's
     * arithmetic on the CPU): the fog, the zenith, the sky's light and the
     * sun darken and redden as it sets. Up in the shell's look the shader
     * does it itself, so this fades out as the shell takes over. */
    const Color day = depth3_air_sunlight(&scene->air, scene->eye, scene->sun_dir);    const float space = depth3_air_space(&scene->air, scene->eye);
    const float lit = SDL_max((day.r + day.g + day.b) / 3.0f, DARKEST);
    const Color sun = scene->sun;
    scene->sun = (Color){ sun.r * (day.r + (1.0f - day.r) * space), sun.g * (day.g + (1.0f - day.g) * space),
                          sun.b * (day.b + (1.0f - day.b) * space), 1.0f };
    scene->fog = (Color){ FOG.r * SDL_max(day.r, DARKEST), FOG.g * SDL_max(day.g, DARKEST), FOG.b * lit, 1.0f };
    scene->sky_zenith = (Color){ scene->sky_zenith.r * lit, scene->sky_zenith.g * lit, scene->sky_zenith.b * lit, 1.0f };
    scene->sky_up = (Color){ SKY_LIGHT.r * lit, SKY_LIGHT.g * lit, SKY_LIGHT.b * lit, 1.0f };
}

/* The 3D half: the planet made if need be, updated for the eye and drawn. */
static void draw_planet(const LabPlanetAir *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    make_planet(d);
    if (!g_made || !depth3_begin(d, r)) return;
    const float phase = s->prev_phase + (s->phase - s->prev_phase) * alpha;
    Depth3Scene scene;
    make_scene(&scene, s, lab_planet_air_height(phase), time);
    const Planet3Turn turn = planet3_turn_below(LAT, LON);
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
    depth3_end_casters(d);   /* the planet casts no shadow (the maps reach metres) */
    planet3_draw(&g_planet, d, centre, &turn);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabPlanetAir *s, Renderer *r, bool drawn)
{
    char line[200];   /* snprintf never writes past 'sizeof line' bytes */
    float y = HUD_Y;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 3.6f, (Color){ 0, 0, 0, 0.55f });
    const double height = lab_planet_air_height(s->phase);
    Depth3Air air;
    depth3_air_default(&air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    const float space = depth3_air_space(&air, vec3(0.0f, (float)(height + (double)ground_below()), 0.0f));
    const char *sun = SUN_NAME[SDL_clamp(s->sun, 0, LAB_PLANET_AIR_SUNS - 1)];
    if (drawn && g_made) {
        const Planet3Stats *st = &g_planet.stats;
        snprintf(line, sizeof line, "%.0f M UP   SHELL %.0f%%   SUN: %s   %d PATCHES   LEVEL %d   %d BUILDING",
                 height, (double)space * 100.0, sun, st->drawn, st->deepest, st->building);
    } else {
        snprintf(line, sizeof line, "%.0f M UP   SHELL %.0f%%   SUN: %s   %s", height, (double)space * 100.0, sun,
                 drawn ? "NO PLANET (SEE THE LOG)" : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    }
    font_draw_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    font_draw_text(r, "THE AIR FROM ORBIT TO THE STREET - THE LIMB, THE HAZE, THE TERMINATOR, TOWN LIGHTS BY NIGHT",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    y += HUD_STEP;
    font_draw_text(r, "FIRE: THE SUN - DAY / DUSK / NIGHT", vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_planet_air_draw(const LabPlanetAir *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_planet(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_planet_air_bot(const LabPlanetAir *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % (Uint64)BOT_PERIOD) >= (Uint64)BOT_PERIOD - 3;   /* a tap every eight seconds */
}

/* PLANET AIR: FIRE moves the sun; the round reaches orbit and the street;
 * the surface is pure, inside its relief, with towns that glow on land
 * only; the place under the eye is land; the sun is up, setting and down. */
static void lab_planet_air_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("planet_air"), 1, LAB_TEST_TICKS);
    const LabPlanetAir *s = LAB_AS(LabPlanetAir, &run.state);
    CHECK(s->presses == 1 && s->sun == 2 && s->phase > s->prev_phase);
    CHECK(SDL_fabs(lab_planet_air_height(0.0f) - HIGH) < 1.0 && SDL_fabs(lab_planet_air_height(0.5f) - LOW) < 1e-6 &&
          lab_planet_air_height(0.25f) > LOW && lab_planet_air_height(0.25f) < HIGH);
    bool inside = true, same = true, towns_on_land = true;
    int towns = 0, land = 0;
    for (int i = 0; i < 2000; i++) {
        const DVec3 dir = dvec3_normalise(dvec3(SDL_sin(i * 1.3), SDL_cos(i * 0.7), SDL_sin(i * 2.9 + 1.0)), dvec3(0, 1, 0));
        Planet3Sample a = { 0 }, b = { 0 };
        lab_planet_air_surface(NULL, dir, i % 2 == 0 ? 1.0 : 3000.0, &a);
        lab_planet_air_surface(NULL, dir, i % 2 == 0 ? 1.0 : 3000.0, &b);
        inside = inside && a.height >= 0.0f && a.height <= RELIEF;
        same = same && a.height == b.height && a.albedo.r == b.albedo.r && a.glow == b.glow;
        land += a.height > 0.0f ? 1 : 0;
        towns += a.glow > 0.0f ? 1 : 0;
        towns_on_land = towns_on_land && (a.glow == 0.0f || a.height > 0.0f);
    }
    CHECK(inside && same && towns_on_land && towns > 10 && land > 200 && land < 1800);
    CHECK(ground_below() > 0.0f);
    CHECK(lab_planet_air_sun(0).y > 0.5f && SDL_fabsf(lab_planet_air_sun(1).y) < 0.1f && lab_planet_air_sun(2).y < -0.3f);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(planet_air, LabPlanetAir, "PLANET AIR", "A PLANET'S AIR FROM ORBIT TO THE STREET, TOWN LIGHTS BY NIGHT. FIRE: THE SUN", "lit", lab_planet_air_check);
