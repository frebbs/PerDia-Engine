/* =============================================================================
 * game/lab_planet_sea.c: the PLANET SEA lab, a planet's sea from 50 km up
 * down to a beach at 2 m, in the lit 3D pass
 *
 * What it shows: render3d/depth3d_sea.h over a planet whose ground goes on
 * below the sea (planet_surface3_set_seabed, render3d/planet_surface3d.h).
 * The eye hangs straight over a beach (found from the planet's seed: the
 * first coast met walking east along a latitude) and falls from 50 km to
 * 2 m and climbs back (an exponential, slowly while low, 48 seconds a
 * round), looking out to sea: from high up the sea's colour by its depth
 * (turquoise shelves along the coasts, deep blue beyond), the sun's broad
 * glint, the reflected sky; coming down, the waves (Gerstner waves on a mesh
 * round the eye, drawn surface only) take over from the shading, the
 * seabed shows through the shallows, foam runs along the beach and the
 * sand just above the sea is wet. FIRE moves the sun: day, sunset (the sun
 * low over the sea: a golden path of glints), night (no glint, a dark sea).
 * ALT puts the old flat sea back (the planet made again with no seabed and
 * no sea drawn, the sea's colour painted on its patches) to compare.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The state holds
 * where the eye is on its round, the sun and the flat sea's switch. The
 * planet, its surfaces, its meshes and the job queue are the draw side's
 * (file-scope statics), made again when the switch changes.
 *
 * Three parts:
 *   the RULES (start, update): the round's phase, the sun (FIRE), the flat
 *     sea (ALT). Pure.
 *   the PURE PARTS: the eye's height on its round, the sun's direction, the
 *     beach (lab_planet_sea_coast: a pure search over the surface), so the
 *     tests check them.
 *   the DRAW SIDE: the queue, the surfaces and the planet (made the first
 *     time a frame has the labs' lit pass), the world turned so the beach is
 *     straight down with sea level at y = 0 there (planet3_turn_below), the
 *     scene with its air, the planet and the sea drawn, then the HUD.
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
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_air.h"
#include "render3d/depth3d_sea.h"
#include "render3d/orient3d.h"
#include "render3d/planet3d.h"
#include "render3d/planet_surface3d.h"
#include "game/lab.h"       /* lab_on_leave */
#include "game/labs_gpu.h"

enum { LAB_PLANET_SEA_SUNS = 3 };   /* the suns FIRE cycles through: day, sunset, night */

typedef struct LabPlanetSea {
    float phase, prev_phase;   /* 0..1 round the climb and the fall: 0 the highest, 0.5 the lowest (prev_: last tick's) */
    int   sun;                 /* which sun (0 .. LAB_PLANET_SEA_SUNS - 1) */
    bool  flat;                /* ALT: the old flat sea */
    int   presses;             /* how many times FIRE or ALT changed something (the tests read it) */
} LabPlanetSea;

/* Starts the lab: the eye coming down near the beach, by day, the new sea. */
static void lab_planet_sea_start(LabPlanetSea *s, Uint64 seed);

/* One tick: the eye moves on round; FIRE picks the next sun; ALT the sea. */
static void lab_planet_sea_update(LabPlanetSea *s, const LabTick *t);

/* Makes the queue, the surface and the planet on the labs' lit pass if need
 * be, draws the planet and its sea (nothing 3D without a GPU), then the HUD. */
static void lab_planet_sea_draw(const LabPlanetSea *s, Renderer *r, float alpha, float time);

/* Taps FIRE every eight seconds and ALT every half minute. */
static void lab_planet_sea_bot(const LabPlanetSea *s, Input *in, Uint64 tick);

/* ---- Pure parts, so the tests can check them -------------------------------- */

/* The eye's height above the ground at 'phase' on its round, metres: HIGH
 * at 0 and 1, LOW at 0.5, as an exponential between. */
static double lab_planet_sea_height(float phase);

/* Towards the sun for sun choice 'sun', in the world the lab draws in (y up
 * over the beach; the camera looks east, +x, out to sea). */
static Vec3 lab_planet_sea_sun(int sun);

/* The beach on surface 's': walking east along latitude LAT from longitude
 * 0, the first place where land meets the sea, found to a centimetre; the
 * point INLAND metres back from it is the beach the eye hangs over.
 * Writes its latitude and longitude (radians) and returns true; false when
 * the walk round the planet finds no coast. Pure. */
static bool lab_planet_sea_coast(const PlanetSurface3 *s, double *lat, double *lon);

/* The lab's numbers: metres, seconds and radians. */
static const double RADIUS     = 1500000.0;   /* the planet's, to sea level */
static const double RELIEF     = 3000.0;      /* the most the ground rises above the sea */
static const double SEA_DEPTH  = 3000.0;      /* and the deepest seabed below it (at most the relief: planet3's bounds) */
static const Uint64 SEED       = 4242u;
enum { SLOTS = 1536, BUILDS = 10, WORKERS = 4 };   /* the pool (58 KB a patch on the GPU) */
static const double LAT        = 0.31;        /* the latitude the beach is looked for along */
static const double WALK_STEP  = 2000.0;      /* metres a step of that walk */
static const double WALK_DETAIL = 500.0;      /* the ground's detail read on the walk (the coast's octaves are coarser) */
static const double INLAND     = 12.0;        /* metres from the waterline back to the beach under the eye */
static const double HIGH       = 50000.0;     /* the eye's greatest height above the ground */
static const double LOW        = 2.0;         /* and its least */
static const float  ROUND      = 48.0f;       /* seconds the climb and the fall take together */
static const float  START      = 0.42f;       /* where on the round the lab starts: coming down, near the beach */
static const float  PITCH_LOW  = 0.07f;       /* how far below the horizon the eye looks when low, radians */
static const float  PITCH_HIGH = 0.95f;       /* and when high: down at the coast */
static const float  YAW        = 1.5707964f;  /* east, out to sea */
static const float  SUN_HEIGHT[LAB_PLANET_SEA_SUNS]  = { 0.55f, 0.035f, -0.45f };   /* radians above the horizon */
static const float  SUN_BEARING[LAB_PLANET_SEA_SUNS] = { 1.25f, 1.45f, 1.45f };    /* radians east of north: over the sea */
static const float  STORM      = 0.35f;       /* the sea's waves (depth3_water_sea) */
static const float  WIND       = -1.5707964f; /* they travel west, onto the beach */
static const float  TARGET_PX  = 8.0f;        /* a patch splits while one of its quads spans more pixels than this */
static const float  NEAR       = 0.25f;       /* the near plane, metres */
static const float  DARKEST    = 0.03f;       /* the ground's sky and fog by night, a share of the day's */
static const float  HUD_X      = 40.0f;
static const float  HUD_Y      = 900.0f;
static const float  HUD_SIZE   = 20.0f;
static const float  HUD_STEP   = 34.0f;
static const int    BOT_PERIOD = 480;         /* ticks between the bot's FIRE taps */
static const int    BOT_ALT    = 1800;        /* ... and its ALT taps */
static const char  *SUN_NAME[LAB_PLANET_SEA_SUNS] = { "DAY", "SUNSET", "NIGHT" };

/* Colours: art direction, so they stay in code. */
static const Color AMBIENT   = { 0.02f, 0.022f, 0.03f, 1.0f };
static const Color SKY_LIGHT = { 0.05f, 0.07f, 0.10f, 1.0f };
static const Color FOG       = { 0.52f, 0.62f, 0.76f, 1.0f };
static const Color HUD_TEXT  = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM   = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_planet_sea_start(LabPlanetSea *s, Uint64 seed)
{
    (void)seed;   /* the planet's seed is the lab's own: the same world every start */
    s->phase = s->prev_phase = START;
    s->sun = 0;
    s->flat = false;
}

static void lab_planet_sea_update(LabPlanetSea *s, const LabTick *t)
{
    s->prev_phase = s->phase;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->sun = (s->sun + 1) % LAB_PLANET_SEA_SUNS;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->sun, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(t->in, ACTION_ALT)) {
        s->flat = !s->flat;
        s->presses++;
        lab_emit(t, EVT_LAB_CHANGED, s->flat ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    s->phase += t->dt / ROUND;
    if (s->phase >= 1.0f) { s->phase -= 1.0f; s->prev_phase -= 1.0f; }
}

/* ---- The pure parts ----------------------------------------------------------- */

static double lab_planet_sea_height(float phase)
{
    const double u = phase < 0.5f ? (double)phase * 2.0 : (1.0 - (double)phase) * 2.0;   /* 0 high .. 1 low */
    const double k = u * u * (3.0 - 2.0 * u);
    return SDL_exp(SDL_log(HIGH) + (SDL_log(LOW) - SDL_log(HIGH)) * k);
}

static Vec3 lab_planet_sea_sun(int sun)
{
    const int i = SDL_clamp(sun, 0, LAB_PLANET_SEA_SUNS - 1);
    const float up = SUN_HEIGHT[i], bearing = SUN_BEARING[i];
    return vec3(SDL_cosf(up) * SDL_sinf(bearing), SDL_sinf(up), SDL_cosf(up) * SDL_cosf(bearing));
}

/* The direction at latitude 'lat', longitude 'lon' (planet3_turn_below's). */
static DVec3 at_lat_lon(double lat, double lon)
{
    return dvec3(SDL_cos(lat) * SDL_sin(lon), SDL_sin(lat), SDL_cos(lat) * SDL_cos(lon));
}

static bool lab_planet_sea_coast(const PlanetSurface3 *s, double *lat, double *lon)
{
    const double step = WALK_STEP / (RADIUS * SDL_cos(LAT));   /* radians of longitude a step */
    const int steps = (int)(2.0 * SDL_PI_D / step);
    bool was_land = planet_surface3_height(s, at_lat_lon(LAT, 0.0), WALK_DETAIL) > 0.0;
    for (int i = 1; i < steps; i++) {
        const double here = (double)i * step;
        const bool land = planet_surface3_height(s, at_lat_lon(LAT, here), WALK_DETAIL) > 0.0;
        if (was_land && !land) {
            double lo = here - step, hi = here;   /* land at lo, sea at hi: halve the gap to a centimetre */
            for (int k = 0; k < 40 && (hi - lo) * RADIUS > 0.01; k++) {
                const double mid = 0.5 * (lo + hi);
                if (planet_surface3_height(s, at_lat_lon(LAT, mid), 0.0) > 0.0) lo = mid; else hi = mid;
            }
            *lat = LAT;
            *lon = lo - INLAND / (RADIUS * SDL_cos(LAT));
            return true;
        }
        was_land = land;
    }
    return false;
}

/* ---- The draw side ------------------------------------------------------------ */

static Jobs           g_jobs;       /* the queue the planet borrows; zeroed = not made */
static Planet3        g_planet;     /* about 450 KB: static */
static PlanetSurface3 g_surface;    /* the ground the planet reads (on the queue's threads): with or without a seabed */
static Depth3Sea      g_sea;        /* the sea drawn over it */
static double         g_lat, g_lon; /* the beach */
static bool           g_jobs_made, g_made, g_found, g_made_flat, g_sea_ready;

/* lab_gpu_on_release: the planet's meshes go before the pass. */
static void release_planet(void)
{
    planet3_release(&g_planet);   /* takes its jobs out of the queue first */
    g_made = false;
    g_sea_ready = false;
}

/* lab_on_leave: the planet, then the queue it borrows. */
static void leave(void)
{
    release_planet();
    if (g_jobs_made) jobs_shutdown(&g_jobs);
    g_jobs_made = false;
}

/* The surface with or without its seabed (the beach is found on the one with:
 * land is the same in both). */
static void make_surface(bool flat)
{
    planet_surface3_init(&g_surface, SEED, RADIUS, RELIEF);
    planet_surface3_set_seabed(&g_surface, SEA_DEPTH);
    if (!g_found) {   /* once: the same beach for both seas */
        g_found = true;
        (void)lab_planet_sea_coast(&g_surface, &g_lat, &g_lon);
    }
    planet_surface3_set_seabed(&g_surface, flat ? 0.0 : SEA_DEPTH);
}

static void make_planet(Depth3 *d, bool flat)
{
    if (g_made && g_made_flat != flat) release_planet();   /* ALT: made again from the other surface */
    if (g_made) return;
    if (!g_jobs_made) {
        if (!jobs_init(&g_jobs, WORKERS, "lab_planet_sea")) (void)jobs_init(&g_jobs, 0, "lab_planet_sea");
        g_jobs_made = true;
        lab_on_leave(leave);
    }
    make_surface(flat);
    const Planet3Desc desc = {
        .radius = RADIUS, .relief = (float)RELIEF, .surface = planet_surface3_sample, .ctx = &g_surface, .slots = SLOTS,
        .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), .jobs = &g_jobs,
    };
    if (!planet3_init(&g_planet, d, &desc)) return;
    g_made = true;
    g_made_flat = flat;
    (void)lab_gpu_on_release(release_planet);
    depth3_sea_default(&g_sea, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    depth3_water_sea(&g_sea.water, STORM, WIND);
    g_sea_ready = depth3_sea_init(d);
}

/* The ground's height at the beach. */
static float ground_below(void)
{
    const Planet3Turn turn = planet3_turn_below(g_lat, g_lon);
    return (float)planet_surface3_height(&g_surface, planet3_dir_in_planet(&turn, dvec3(0.0, 1.0, 0.0)), 0.0);
}

/* The scene: the eye 'height' over the beach, looking east and down. */
static void make_scene(Depth3Scene *scene, const LabPlanetSea *s, double height, float time)
{
    depth3_scene_default(scene);
    const double eye_y = SDL_max((double)ground_below(), 0.0) + height;
    scene->eye = vec3(0.0f, (float)eye_y, 0.0f);
    const double k = SDL_clamp(SDL_log(height / LOW) / SDL_log(HIGH / LOW), 0.0, 1.0);   /* 0 low .. 1 high */
    const double dip = SDL_acos(RADIUS / (RADIUS + height));
    const float pitch = (float)dip + PITCH_LOW + (PITCH_HIGH - PITCH_LOW) * (float)(k * k);
    scene->view = basis3_from_yaw_pitch_roll(YAW, pitch, 0.0f);
    scene->near = NEAR;
    scene->time = time;
    scene->sky = DEPTH3_SKY_ATMOSPHERE;
    scene->planet_radius = 0.0f;
    scene->fog_density = 0.00003f;
    scene->fog_falloff = 0.0004f;
    scene->cloud_cover = 0.2f;
    scene->ambient = AMBIENT;
    scene->sun_dir = lab_planet_sea_sun(s->sun);
    scene->sky_box = 1000.0f;
    depth3_air_default(&scene->air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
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

/* The 3D half: the planet made if need be, updated for the eye and drawn, the sea over it. */
static void draw_planet(const LabPlanetSea *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    make_planet(d, s->flat);
    if (!g_made || !depth3_begin(d, r)) return;
    const float phase = s->prev_phase + (s->phase - s->prev_phase) * alpha;
    Depth3Scene scene;
    make_scene(&scene, s, lab_planet_sea_height(phase), time);
    const Planet3Turn turn = planet3_turn_below(g_lat, g_lon);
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
    if (!s->flat && g_sea_ready) depth3_sea_draw(d, &g_sea, scene.eye, (double)time);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabPlanetSea *s, Renderer *r, bool drawn)
{
    char line[200];   /* snprintf never writes past 'sizeof line' bytes */
    float y = HUD_Y;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 3.6f, (Color){ 0, 0, 0, 0.55f });
    const double height = lab_planet_sea_height(s->phase);
    const char *sun = SUN_NAME[SDL_clamp(s->sun, 0, LAB_PLANET_SEA_SUNS - 1)];
    const char *sea = s->flat ? "OLD FLAT SEA" : "SEA";
    if (drawn && g_made) {
        const Planet3Stats *st = &g_planet.stats;
        snprintf(line, sizeof line, "%.0f M UP   %s   SUN: %s   %d PATCHES   LEVEL %d   %d BUILDING", height, sea, sun,
                 st->drawn, st->deepest, st->building);
    } else {
        snprintf(line, sizeof line, "%.0f M UP   %s   SUN: %s   %s", height, sea, sun,
                 drawn ? "NO PLANET (SEE THE LOG)" : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    }
    font_draw_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    font_draw_text(r, "A PLANET'S SEA FROM 50 KM TO A BEACH - COLOUR BY DEPTH, GLINT, WAVES, FOAM, THE SEABED IN THE SHALLOWS",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    y += HUD_STEP;
    font_draw_text(r, "FIRE: THE SUN - DAY / SUNSET / NIGHT    ALT: THE OLD FLAT SEA", vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_planet_sea_draw(const LabPlanetSea *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_planet(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_planet_sea_bot(const LabPlanetSea *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % (Uint64)BOT_PERIOD) >= (Uint64)BOT_PERIOD - 3;   /* a tap every eight seconds */
    in->down[ACTION_ALT] = (tick % (Uint64)BOT_ALT) >= (Uint64)BOT_ALT - 3;          /* ... and every half minute */
}

/* PLANET SEA: FIRE moves the sun; the round reaches 50 km and the beach;
 * the beach is found, on land just above the sea with the sea a little
 * further east; the seabed is below the sea there and the land the same
 * with or without it; the near mesh is drawn low and not high. */
static void lab_planet_sea_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("planet_sea"), 1, LAB_TEST_TICKS);
    const LabPlanetSea *s = LAB_AS(LabPlanetSea, &run.state);
    CHECK(s->presses == 1 && s->sun == 1 && !s->flat && s->phase > s->prev_phase);
    CHECK(SDL_fabs(lab_planet_sea_height(0.0f) - HIGH) < 1.0 && SDL_fabs(lab_planet_sea_height(0.5f) - LOW) < 1e-6);
    CHECK(lab_planet_sea_sun(0).y > 0.4f && SDL_fabsf(lab_planet_sea_sun(1).y) < 0.1f && lab_planet_sea_sun(2).y < -0.3f);
    PlanetSurface3 wet, dry;
    planet_surface3_init(&wet, SEED, RADIUS, RELIEF);
    planet_surface3_init(&dry, SEED, RADIUS, RELIEF);
    planet_surface3_set_seabed(&wet, SEA_DEPTH);
    double lat = 0.0, lon = 0.0;
    REQUIRE(lab_planet_sea_coast(&wet, &lat, &lon));
    const double beach = planet_surface3_height(&wet, at_lat_lon(lat, lon), 0.0);
    const DVec3 out_to_sea = at_lat_lon(lat, lon + 200.0 / (RADIUS * SDL_cos(lat)));
    CHECK(beach > 0.0 && beach < 2.0);
    CHECK(planet_surface3_is_sea(&wet, out_to_sea) && planet_surface3_height(&wet, out_to_sea, 0.0) < 0.0 &&
          planet_surface3_height(&dry, out_to_sea, 0.0) == 0.0);
    CHECK(planet_surface3_height(&dry, at_lat_lon(lat, lon), 0.0) == beach);
    Depth3Sea sea;
    depth3_sea_default(&sea, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    Depth3Water near;
    CHECK(depth3_sea_near(&sea, vec3(0.0f, (float)LOW, 0.0f), &near) && near.surface_only && near.rings >= 1);
    CHECK(!depth3_sea_near(&sea, vec3(0.0f, (float)HIGH, 0.0f), &near));
    /* Low over the coast, 150 m up and 2 km off the world's top, as a game's
     * town view: a near mesh within every bound (depth3_sea_near_sane). */
    CHECK(depth3_sea_near(&sea, vec3(2000.0f, 150.0f, -1500.0f), &near) && depth3_sea_near_sane(&near) && near.rings <= 12);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(planet_sea, LabPlanetSea, "PLANET SEA", "A PLANET'S SEA FROM 50 KM TO A BEACH. FIRE: THE SUN; ALT: THE OLD FLAT SEA", "lit", lab_planet_sea_check);
