/* =============================================================================
 * game/lab_clouds.c: the CLOUDS lab, a planet's weather from orbit down
 * through its cloud deck to the street, at sunset
 *
 * What it shows: render3d/depth3d_clouds.h in a planet's air
 * (render3d/depth3d_air.h) over render3d/planet3d.h. A planet of 1,500 km
 * radius, as large as a game's world (continents, a flat sea, towns that
 * glow by night), under an Earth-like air and the default deck of cloud
 * (1.5 to 3.2 km up: weather systems, and in them single clouds), seen by an eye
 * that falls from 900 km to 30 m above one place and climbs back (its
 * height an exponential, 40 seconds a round). From orbit: white weather
 * systems swirling over the planet, red along the terminator, black over
 * the night side where the towns' lights show only through the gaps; coming
 * down: the deck from above, a fog while the eye is inside it, then the
 * deck from below, darker at its bases, lit gold from under its edge while
 * the street is already in the planet's shadow, the twilight's glow on the
 * horizon, the clouds' shadows on the ground. A scattered sky (cover 0.25)
 * seen from 10 km up is white single clouds with clear gaps, the ground
 * between them darkened by their shadows. The wind is fast (the weather
 * moves in seconds, not hours) so its slide shows. ALT cycles the weather:
 * CLEAR, SCATTERED, OVERCAST; FIRE the sun: SUNSET, DAY, NIGHT (the stars
 * come out where the sky is clear). The HUD gives the height, the weather,
 * the sun, and the CPU copy's answers for the place under the eye: its
 * coverage and how much sun reaches it.
 *
 * PICTURES: in a Debug build, PERDIA_VIEW=tour holds the eye at fixed views
 * (TOUR, TOUR_STEP seconds each): orbit; 10 km above the scattered deck
 * straight down, slanting, and at sunset; inside the deck; under it by day
 * and at sunset; above an overcast deck. One run's snapshots show them all:
 *     cd build/labs && PERDIA_SCENE=bot PERDIA_LAB=clouds PERDIA_VIEW=tour \
 *         PERDIA_SNAP=/tmp/clouds PERDIA_SNAP_AT=4,7,10,13,16,19,22,25 ./perdia_labs
 * (the lab's clock starts a little after the program's: a picture can fall
 * one view later than its second says). PERDIA_VIEW=tour:<n> holds view n
 * (from 0), and tour:<n>:off the same view with a clear sky, for measuring.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The state holds
 * where the eye is on its round, the weather and the sun. The planet, its
 * meshes and the job queue are the draw side's (file-scope statics).
 *
 * Three parts:
 *   the RULES (start, update): the round's phase, the weather (ALT), the
 *     sun (FIRE). Pure.
 *   the PURE PARTS: the surface, the eye's height on its round, the sun's
 *     direction, the deck for a weather, so the tests check them.
 *   the DRAW SIDE: the queue and the planet (made the first time a frame has
 *     the labs' lit pass), the world placed so the point under the eye is
 *     straight down with sea level at y = 0 (planet3_turn_below), the scene
 *     with its air and its deck (turned with the planet), then the HUD.
 *
 * What the deck costs (render3d/depth3d_clouds.h gives the numbers) is
 * measured here: a view held (PERDIA_VIEW=tour:<n>) with PERDIA_PERF_GPU=1
 * (the perf overlay's GPU time), less the same view with a clear sky
 * (tour:<n>:off).
 *
 * RELEASE ORDER, as lab_planet_air.c: the planet borrows the queue and the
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
#include "core/snap.h"   /* snap_view_is, snap_view_arg: the tour's fixed views for pictures */
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_air.h"
#include "render3d/depth3d_clouds.h"
#include "render3d/orient3d.h"
#include "render3d/planet3d.h"
#include "game/lab.h"       /* lab_on_leave */
#include "game/labs_gpu.h"

enum { LAB_CLOUDS_WEATHERS = 3, LAB_CLOUDS_SUNS = 3, LAB_CLOUDS_TOUR = 8 };   /* ALT's weathers, FIRE's suns, the tour's views */

/* What one picture shows: the eye's height (metres over the ground), the
 * sun and the weather (as the state's), and how far below the horizon the
 * eye looks (radians) when own_pitch, else the round's own pitch for the height. */
typedef struct LabCloudsShot {
    double height;
    int    sun, weather;
    bool   own_pitch;
    float  pitch;
} LabCloudsShot;

typedef struct LabClouds {
    float phase, prev_phase;   /* 0..1 round the fall and the climb: 0 the highest, 0.5 the lowest (prev_: last tick's) */
    int   weather;             /* 0 clear, 1 scattered, 2 overcast */
    int   sun;                 /* 0 sunset, 1 day, 2 night */
    int   weather_presses;     /* how many times ALT changed the weather (the tests read it) */
    int   sun_presses;         /* how many times FIRE changed the sun */
} LabClouds;

/* Starts the lab: the eye at the top of its round, scattered clouds, sunset. */
static void lab_clouds_start(LabClouds *s, Uint64 seed);

/* One tick: the eye moves on round; ALT picks the next weather, FIRE the next sun. */
static void lab_clouds_update(LabClouds *s, const LabTick *t);

/* Makes the queue and the planet on the labs' lit pass if need be, draws
 * the planet in its air and clouds (nothing 3D without a GPU), then the HUD. */
static void lab_clouds_draw(const LabClouds *s, Renderer *r, float alpha, float time);

/* Taps ALT every ten seconds. */
static void lab_clouds_bot(const LabClouds *s, Input *in, Uint64 tick);

/* ---- Pure parts, so the tests can check them -------------------------------- */

/* The planet's surface (a Planet3Surface; 'ctx' unused): noise3d continents
 * and ridges, a flat sea at height 0, towns on low land that glow. */
static void lab_clouds_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out);

/* The eye's height above the ground at 'phase' on its round, metres: HIGH
 * at 0 and 1, LOW at 0.5, as an exponential between. */
static double lab_clouds_height(float phase);

/* Towards the sun for sun choice 'sun', in the world the lab draws in (y up
 * over the place under the eye; the camera looks north, +z). */
static Vec3 lab_clouds_sun(int sun);

/* The deck for weather 'weather' (out: '*clouds', every byte), turned with
 * the planet ('turn': its axes in the world). */
static void lab_clouds_deck(Depth3Clouds *clouds, int weather, const Planet3Turn *turn);

/* The lab's numbers: metres, seconds and radians. */
static const double RADIUS      = 1500000.0;  /* the planet's, to sea level (as large as a game's world) */
static const float  RELIEF      = 2500.0f;    /* the most the ground rises above the sea */
static const double FREQ        = 3.0;        /* the continents: noise cubes across the unit sphere */
static const double TOWN_FREQ   = 120.0;      /* the towns: noise cubes across the unit sphere */
static const double STREET_FREQ = 4000.0;     /* their streets and dark blocks */
static const float  TOWN_SHARE  = 0.72f;      /* the town noise over which there is a town */
static const float  TOWN_GLOW   = 1.6f;       /* the brightest street's glow */
static const Uint64 SEED        = 2031u;
enum { SLOTS = 1536, BUILDS = 10, WORKERS = 4, MAX_OCTAVES = 14 };   /* the planet's pool and octaves */
static const double LAT         = 0.04;       /* the place under the eye (planet3_turn_below): scattered */
static const double LON         = 2.4;        /* clouds round it as the eye reaches the street */
static const double HIGH        = 900000.0;   /* the eye's greatest height above the ground */
static const double LOW         = 30.0;       /* and its least */
static const float  ROUND       = 40.0f;      /* seconds the fall and the climb take together */
static const float  PITCH_LOW   = -0.42f;     /* how far below the horizon the eye looks when low (negative: above it) */
static const float  PITCH_HIGH  = 0.30f;      /* and when high: below the planet's edge */
static const float  SUN_HEIGHT[LAB_CLOUDS_SUNS] = { -0.015f, 0.6f, -0.45f };   /* radians above the horizon */
static const float  SUN_BEARING = 0.55f;      /* radians east of north */
static const float  COVER[LAB_CLOUDS_WEATHERS] = { 0.0f, 0.25f, 0.9f };   /* ALT's weathers */
static const float  WIND        = 160.0f;     /* metres a second: fast, so the slide shows */
static const float  TARGET_PX   = 8.0f;       /* a patch splits while one of its quads spans more pixels than this */
static const float  NEAR        = 0.25f;      /* the near plane, metres */
static const float  DARKEST     = 0.03f;      /* the ground's sky and fog by night, a share of the day's */
static const float  HUD_X       = 40.0f;
static const float  HUD_Y       = 900.0f;
static const float  HUD_SIZE    = 20.0f;
static const float  HUD_STEP    = 34.0f;
static const int    BOT_PERIOD  = 600;        /* ticks between the bot's ALT taps */
/* PERDIA_VIEW=tour (Debug snapshots): fixed views, TOUR_STEP seconds each,
 * so one run's pictures show the deck from every side: orbit; 10 km above a
 * scattered deck straight down, slanting, and at sunset; inside it; under
 * it by day and at sunset; above an overcast deck. */
static const float  TOUR_STEP   = 3.0f;
static const LabCloudsShot TOUR[LAB_CLOUDS_TOUR] = {
    { 1000000.0, 1, 1, false, 0.0f }, { 10000.0, 1, 1, true, 1.5f },  { 10000.0, 1, 1, true, 0.45f },
    { 10000.0, 0, 1, true, 0.3f },    { 2800.0, 1, 1, true, 0.1f },   { 300.0, 1, 1, true, -0.5f },
    { 300.0, 0, 1, true, -0.25f },    { 12000.0, 1, 2, true, 0.6f },
};
static const char  *WEATHER_NAME[LAB_CLOUDS_WEATHERS] = { "CLEAR", "SCATTERED", "OVERCAST" };
static const char  *SUN_NAME[LAB_CLOUDS_SUNS] = { "SUNSET", "DAY", "NIGHT" };

/* Colours: art direction, so they stay in code. */
static const Color SEA        = { 0.03f, 0.09f, 0.22f, 1.0f };
static const Color SHALLOW    = { 0.08f, 0.26f, 0.38f, 1.0f };
static const Color SAND       = { 0.62f, 0.56f, 0.40f, 1.0f };
static const Color GRASS      = { 0.20f, 0.38f, 0.15f, 1.0f };
static const Color ROCK       = { 0.40f, 0.35f, 0.29f, 1.0f };
static const Color SNOW       = { 0.92f, 0.94f, 0.96f, 1.0f };
static const Color TOWN       = { 0.42f, 0.40f, 0.38f, 1.0f };
static const Color CITY_LIGHT = { 1.0f, 0.62f, 0.30f, 1.0f };
static const Color AMBIENT    = { 0.02f, 0.022f, 0.03f, 1.0f };
static const Color SKY_LIGHT  = { 0.05f, 0.07f, 0.10f, 1.0f };
static const Color FOG        = { 0.52f, 0.62f, 0.76f, 1.0f };
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_clouds_start(LabClouds *s, Uint64 seed)
{
    (void)seed;   /* the planet's seed is the lab's own: the same world every start */
    s->phase = s->prev_phase = 0.0f;
    s->weather = 1;
    s->sun = 0;
}

static void lab_clouds_update(LabClouds *s, const LabTick *t)
{
    s->prev_phase = s->phase;
    if (input_pressed(t->in, ACTION_ALT)) {
        s->weather = (s->weather + 1) % LAB_CLOUDS_WEATHERS;
        s->weather_presses++;
        lab_emit(t, EVT_LAB_PING, s->weather, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->sun = (s->sun + 1) % LAB_CLOUDS_SUNS;
        s->sun_presses++;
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

static void lab_clouds_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    (void)ctx;
    int octaves = 1;
    double size = RADIUS / FREQ;   /* octaves down to the size of the quads being built */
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
    const double h = land * 500.0 + ridges * ridges * 2000.0 * SDL_min(land * 3.0, 1.0);   /* mountains inland */
    out->height = (float)SDL_clamp(h, 0.0, (double)RELIEF);
    const float k = out->height / RELIEF;
    out->albedo = k < 0.02f ? SAND : k < 0.4f ? mix(GRASS, ROCK, (k - 0.02f) / 0.38f) : mix(ROCK, SNOW, (k - 0.55f) / 0.15f);
    const double town = noise3d_fbm(SEED + 2u, dir.x * TOWN_FREQ, dir.y * TOWN_FREQ, dir.z * TOWN_FREQ, 3, 2.0, 0.5) + 0.5;
    const float in_town = (float)((town - (double)TOWN_SHARE) / (1.0 - (double)TOWN_SHARE)) * SDL_max(1.0f - k * 4.0f, 0.0f);
    if (in_town > 0.0f) {
        const double street = noise3d_fbm(SEED + 3u, dir.x * STREET_FREQ, dir.y * STREET_FREQ, dir.z * STREET_FREQ, 2, 2.0, 0.5);
        out->albedo = mix(out->albedo, TOWN, in_town * 3.0f);
        out->glow = TOWN_GLOW * SDL_min(in_town * 2.0f, 1.0f) * (float)SDL_clamp(0.5 + street * 2.0, 0.1, 1.0);
    }
}

static double lab_clouds_height(float phase)
{
    const double u = phase < 0.5f ? (double)phase * 2.0 : (1.0 - (double)phase) * 2.0;   /* 0 high .. 1 low */
    const double k = u * u * (3.0 - 2.0 * u);
    return SDL_exp(SDL_log(HIGH) + (SDL_log(LOW) - SDL_log(HIGH)) * k);
}

static Vec3 lab_clouds_sun(int sun)
{
    const float up = SUN_HEIGHT[SDL_clamp(sun, 0, LAB_CLOUDS_SUNS - 1)];
    return vec3(SDL_cosf(up) * SDL_sinf(SUN_BEARING), SDL_sinf(up), SDL_cosf(up) * SDL_cosf(SUN_BEARING));
}

static Vec3 to_vec3(DVec3 v)
{
    return vec3((float)v.x, (float)v.y, (float)v.z);
}

static void lab_clouds_deck(Depth3Clouds *clouds, int weather, const Planet3Turn *turn)
{
    depth3_clouds_default(clouds);
    clouds->cover = COVER[SDL_clamp(weather, 0, LAB_CLOUDS_WEATHERS - 1)];
    clouds->wind = vec3(WIND, 0.0f, WIND * 0.4f);
    clouds->seed = (Uint32)SEED;
    depth3_clouds_turn(clouds, to_vec3(turn->x), to_vec3(turn->y), to_vec3(turn->z));
}

/* The ground's height at the place under the eye. */
static float ground_below(void)
{
    const Planet3Turn turn = planet3_turn_below(LAT, LON);
    Planet3Sample g = { 0 };
    lab_clouds_surface(NULL, planet3_dir_in_planet(&turn, dvec3(0.0, 1.0, 0.0)), 0.5, &g);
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
    if (!jobs_init(&g_jobs, WORKERS, "lab_clouds")) (void)jobs_init(&g_jobs, 0, "lab_clouds");
    lab_on_leave(leave);
    const Planet3Desc desc = {
        .radius = RADIUS, .relief = RELIEF, .surface = lab_clouds_surface, .ctx = NULL, .slots = SLOTS,
        .pattern = depth3_material_night(depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f)),   /* towns glow by night */
        .glow = CITY_LIGHT, .jobs = &g_jobs,
    };
    if (!planet3_init(&g_planet, d, &desc)) return;
    g_made = true;
    (void)lab_gpu_on_release(release_planet);
}

/* The scene: the eye 'height' over the ground, looking north, down from
 * high up and a little up from low down; the air and the deck. */
static void make_scene(Depth3Scene *scene, const LabCloudsShot *shot, float time)
{
    depth3_scene_default(scene);
    const double height = shot->height;
    scene->eye = vec3(0.0f, (float)((double)ground_below() + height), 0.0f);
    const double k = SDL_clamp(SDL_log(height / LOW) / SDL_log(HIGH / LOW), 0.0, 1.0);   /* 0 low .. 1 high */
    const double dip = SDL_acos(RADIUS / (RADIUS + height));
    const float pitch = shot->own_pitch ? shot->pitch : (float)dip + PITCH_LOW + (PITCH_HIGH - PITCH_LOW) * (float)(k * k);
    scene->view = basis3_from_yaw_pitch_roll(0.0f, pitch, 0.0f);
    scene->near = NEAR;
    scene->time = time;
    scene->sky = DEPTH3_SKY_ATMOSPHERE;
    scene->planet_radius = 0.0f;   /* no painted planet in the sky */
    scene->fog_density = 0.00004f;
    scene->fog_falloff = 0.0004f;
    scene->ambient = AMBIENT;
    scene->sun_dir = lab_clouds_sun(shot->sun);
    scene->sky_box = 1000.0f;   /* the air pushes it out beyond the planet (depth3_air_fit) */
    depth3_air_default(&scene->air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    const Planet3Turn turn = planet3_turn_below(LAT, LON);
    lab_clouds_deck(&scene->air.clouds, shot->weather, &turn);
    /* The ground's own look by the sunlight where the eye is (as PLANET AIR). */
    const Color day = depth3_air_sunlight(&scene->air, scene->eye, scene->sun_dir);
    const float space = depth3_air_space(&scene->air, scene->eye);
    const float lit = SDL_max((day.r + day.g + day.b) / 3.0f, DARKEST);
    const Color sun = scene->sun;
    scene->sun = (Color){ sun.r * (day.r + (1.0f - day.r) * space), sun.g * (day.g + (1.0f - day.g) * space),
                          sun.b * (day.b + (1.0f - day.b) * space), 1.0f };
    scene->fog = (Color){ FOG.r * SDL_max(day.r, DARKEST), FOG.g * SDL_max(day.g, DARKEST), FOG.b * lit, 1.0f };
    scene->sky_zenith = (Color){ scene->sky_zenith.r * lit, scene->sky_zenith.g * lit, scene->sky_zenith.b * lit, 1.0f };
    scene->sky_up = (Color){ SKY_LIGHT.r * lit, SKY_LIGHT.g * lit, SKY_LIGHT.b * lit, 1.0f };
}

/* What this frame shows: the round's place, the state's sun and weather;
 * or, for a picture with PERDIA_VIEW=tour, the tour's view at 'time'; with
 * PERDIA_VIEW=tour:<n>, its view n held (":off" after it: a clear sky). */
static LabCloudsShot shot_now(const LabClouds *s, float alpha, float time)
{
    if (snap_view_is("tour")) return TOUR[(int)(time / TOUR_STEP) % LAB_CLOUDS_TOUR];
    const char *held = snap_view_arg("tour:");   /* "tour:3": the tour's fourth view, held (to measure it) */
    if (held != NULL) {
        LabCloudsShot shot = TOUR[SDL_clamp(SDL_atoi(held), 0, LAB_CLOUDS_TOUR - 1)];
        shot.weather = SDL_strstr(held, ":off") != NULL ? 0 : shot.weather;   /* "tour:3:off": no cloud (the cost's other half) */
        return shot;
    }
    const float phase = s->prev_phase + (s->phase - s->prev_phase) * alpha;
    return (LabCloudsShot){ lab_clouds_height(phase), s->sun, s->weather, false, 0.0f };
}

/* The 3D half: the planet made if need be, updated for the eye and drawn. */
static void draw_planet(const LabCloudsShot *shot, Depth3 *d, Renderer *r, float time)
{
    make_planet(d);
    if (!g_made || !depth3_begin(d, r)) return;
    Depth3Scene scene;
    make_scene(&scene, shot, time);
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

static void draw_hud(const LabCloudsShot *shot, Renderer *r, bool drawn, float time)
{
    char line[200];   /* snprintf never writes past 'sizeof line' bytes */
    float y = HUD_Y;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 3.6f, (Color){ 0, 0, 0, 0.55f });
    /* The CPU copy's answers for the place under the eye (the shader's arithmetic). */
    Depth3Air air;
    depth3_air_default(&air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    const Planet3Turn turn = planet3_turn_below(LAT, LON);
    lab_clouds_deck(&air.clouds, shot->weather, &turn);
    const Vec3 below = vec3(0.0f, ground_below(), 0.0f);
    const float cover = depth3_clouds_cover_at(&air, below, time);
    const float sun = depth3_clouds_sun(&air, below, lab_clouds_sun(shot->sun), time);
    snprintf(line, sizeof line, "%.0f M UP   %s   %s   CLOUD BELOW %.0f%%   SUN THROUGH %.0f%%%s",
             shot->height, WEATHER_NAME[SDL_clamp(shot->weather, 0, LAB_CLOUDS_WEATHERS - 1)], SUN_NAME[SDL_clamp(shot->sun, 0, LAB_CLOUDS_SUNS - 1)],
             (double)cover * 100.0, (double)sun * 100.0,
             !drawn ? "   NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN" : g_made ? "" : "   NO PLANET (SEE THE LOG)");
    font_draw_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    font_draw_text(r, "A PLANET'S WEATHER FROM ORBIT TO THE STREET - THE DECK FROM ABOVE, INSIDE AND BELOW, ITS SHADOWS",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    y += HUD_STEP;
    font_draw_text(r, "ALT: THE WEATHER - CLEAR / SCATTERED / OVERCAST     FIRE: THE SUN - SUNSET / DAY / NIGHT",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_clouds_draw(const LabClouds *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    const LabCloudsShot shot = shot_now(s, alpha, time);
    if (d != NULL) draw_planet(&shot, d, r, time);
    draw_hud(&shot, r, d != NULL, time);   /* after depth3_end: the 3D picture is under it */
}

static void lab_clouds_bot(const LabClouds *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_ALT] = (tick % (Uint64)BOT_PERIOD) >= (Uint64)BOT_PERIOD - 3;   /* a tap every ten seconds */
}

/* CLOUDS: ALT cycles the weather and FIRE the sun; the round reaches orbit
 * and the street, through the deck; the weathers' covers rise; a clear sky
 * has no cloud anywhere, an overcast one cloud over most of the planet and
 * less sun on the ground than a scattered one, on average. */
static void lab_clouds_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("clouds"), 1, LAB_TEST_TICKS);
    const LabClouds *s = LAB_AS(LabClouds, &run.state);
    CHECK(s->weather_presses == 1 && s->weather == 2 && s->sun == 0 && s->phase > s->prev_phase);
    CHECK(SDL_fabs(lab_clouds_height(0.0f) - HIGH) < 1.0 && SDL_fabs(lab_clouds_height(0.5f) - LOW) < 1e-6);
    Depth3Clouds deck;
    const Planet3Turn turn = planet3_turn_below(LAT, LON);
    lab_clouds_deck(&deck, 0, &turn);
    CHECK(deck.top > deck.base && lab_clouds_height(0.5f) < deck.base && HIGH > deck.top);   /* through the deck */
    CHECK(COVER[0] == 0.0f && COVER[0] < COVER[1] && COVER[1] < COVER[2]);
    Depth3Air air;
    depth3_air_default(&air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    float clear = 0.0f, sun_scattered = 0.0f, sun_overcast = 0.0f, cover_overcast = 0.0f;
    const int n = 300;
    for (int i = 0; i < n; i++) {
        const Vec3 p = vec3((float)(i % 20) * 3000.0f, 0.0f, (float)(i / 20) * 3000.0f);
        lab_clouds_deck(&air.clouds, 0, &turn);
        clear += depth3_clouds_cover_at(&air, p, 0.0f);
        lab_clouds_deck(&air.clouds, 1, &turn);
        sun_scattered += depth3_clouds_sun(&air, p, vec3(0, 1, 0), 0.0f);
        lab_clouds_deck(&air.clouds, 2, &turn);
        sun_overcast += depth3_clouds_sun(&air, p, vec3(0, 1, 0), 0.0f);
        cover_overcast += depth3_clouds_cover_at(&air, p, 0.0f) > 0.5f ? 1.0f : 0.0f;
    }
    CHECK(clear == 0.0f && sun_overcast < sun_scattered && cover_overcast > (float)n * 0.6f);
    CHECK(lab_clouds_sun(0).y < 0.0f && lab_clouds_sun(0).y > -0.05f && lab_clouds_sun(1).y > 0.5f && lab_clouds_sun(2).y < -0.3f);
    CHECK(ground_below() >= 0.0f);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(clouds, LabClouds, "CLOUDS", "A PLANET'S WEATHER FROM ORBIT DOWN THROUGH THE DECK AT SUNSET. ALT: WEATHER, FIRE: SUN", "lit", lab_clouds_check);
