/* =============================================================================
 * game/lab_planet_surface.c: the PLANET SURFACE lab, a seeded planet's ground
 * with flat places for towns, from orbit down to one of them
 *
 * What it shows: render3d/planet_surface3d.h drawn by render3d/planet3d.h.
 * A planet of 200 km radius from one seed (continents, ridged mountains, a
 * flat sea, colours by height and slope) on which
 * planet_surface3_find_sites found up to eight town places (on land, above
 * the sea, gentle, near a coast, spread apart), each added as a site: a
 * circle of perfectly flat ground and a ring over which it eases back to
 * the natural terrain. The eye rises from low over one site to orbit and
 * comes back down (16 seconds a round), always looking at the site; the
 * flat circle is tinted pale and its ring half as much (the lab's own tint
 * over the surface's colours: the surface leaves the ground's colour as it
 * is), so the pad and where it meets the hills show. FIRE goes to the next
 * site. The HUD gives the height, the site, its score and its flat height.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The state holds the
 * surface itself (a value of about 3 KB: the seed's numbers and the sites,
 * found in start, which is pure), where the eye is on its round and which
 * site it looks at. The planet, its meshes, the queue and the copy of the
 * surface the planet borrows are the draw side's (file-scope statics).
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
#include "render3d/orient3d.h"
#include "render3d/planet3d.h"
#include "game/lab.h"       /* lab_on_leave */
#include "game/labs_gpu.h"

enum { LAB_PLANET_SURFACE_SITES = 8 };   /* the town places asked for */

typedef struct LabPlanetSurface {
    PlanetSurface3 surface;      /* the ground and its sites (a value: no pointer) */
    float phase, prev_phase;     /* 0..1 round the climb and the fall: 0 the lowest, 0.5 the highest (prev_: last tick's) */
    int   site;                  /* the site the eye looks at (0 .. surface.sites - 1) */
    int   presses;               /* how many times FIRE changed it (the tests read it) */
} LabPlanetSurface;

/* Starts the lab: the surface from the lab's seed, its sites found and
 * added, the eye low over the best one. */
static void lab_planet_surface_start(LabPlanetSurface *s, Uint64 seed);

/* One tick: the eye moves on round; FIRE picks the next site. */
static void lab_planet_surface_update(LabPlanetSurface *s, const LabTick *t);

/* Makes the queue and the planet on the labs' lit pass if need be, draws
 * the planet (nothing 3D without a GPU), then the HUD. */
static void lab_planet_surface_draw(const LabPlanetSurface *s, Renderer *r, float alpha, float time);

/* Taps FIRE every eight seconds. */
static void lab_planet_surface_bot(const LabPlanetSurface *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const double RADIUS      = 200000.0;   /* the planet's, to sea level */
static const double RELIEF      = 3000.0;     /* the most the ground rises above the sea */
static const Uint64 SEED        = 1977u;      /* the ground's and the sites' (a fixed world: the planet is drawing state) */
static const double SITE_RADIUS = 1500.0;     /* each town place's flat circle (its blend ring is as wide) */
enum { SLOTS = 1536, BUILDS = 10, WORKERS = 4 };   /* the pool (58 KB a patch on the GPU) */
static const double HIGH        = 600000.0;   /* the eye's greatest height above the site */
static const double LOW         = 700.0;      /* and its least */
static const double BACK        = 0.9;        /* the eye stands this many heights south of the site, looking at it */
static const float  ROUND       = 16.0f;      /* seconds the climb and the fall take together */
static const float  SUN_UP      = 0.45f;      /* the sun's height, radians: low enough to show the relief */
static const float  SUN_BEARING = 2.3f;       /* radians east of north */
static const float  TARGET_PX   = 8.0f;       /* a patch splits while one of its quads spans more pixels than this */
static const float  NEAR        = 1.0f;       /* the near plane, metres */
static const float  TINT        = 0.45f;      /* how far the flat circle's colour goes to PAD */
static const float  HUD_X       = 40.0f;
static const float  HUD_Y       = 900.0f;
static const float  HUD_SIZE    = 20.0f;
static const float  HUD_STEP    = 34.0f;
static const int    BOT_PERIOD  = 480;        /* ticks between the bot's FIRE taps */
static const int    CHECK_STEPS = 24;         /* points checked across each site by the self-check */

/* Colours: art direction, so they stay in code. */
static const Color PAD      = { 0.78f, 0.76f, 0.70f, 1.0f };   /* levelled ground, pale */
static const Color AMBIENT  = { 0.02f, 0.022f, 0.03f, 1.0f };
static const Color SKY_LIGHT = { 0.05f, 0.07f, 0.10f, 1.0f };
static const Color FOG      = { 0.52f, 0.62f, 0.76f, 1.0f };
static const Color HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM  = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_planet_surface_start(LabPlanetSurface *s, Uint64 seed)
{
    (void)seed;   /* one world: the planet the draw side builds must be the state's */
    planet_surface3_init(&s->surface, SEED, RADIUS, RELIEF);
    PlanetSurface3Site found[LAB_PLANET_SURFACE_SITES];
    const int n = planet_surface3_find_sites(&s->surface, SEED, LAB_PLANET_SURFACE_SITES, SITE_RADIUS, found);
    for (int i = 0; i < n; i++) {
        (void)planet_surface3_add_site(&s->surface, found[i].centre, found[i].radius, found[i].blend, found[i].height);
        s->surface.site[i].score = found[i].score;   /* kept for the HUD */
    }
}

static void lab_planet_surface_update(LabPlanetSurface *s, const LabTick *t)
{
    s->prev_phase = s->phase;
    if (input_pressed(t->in, ACTION_FIRE) && s->surface.sites > 0) {
        s->site = (s->site + 1) % s->surface.sites;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->site, (float)GAME_WIDTH * 0.5f);
    }
    s->phase += t->dt / ROUND;
    if (s->phase >= 1.0f) { s->phase -= 1.0f; s->prev_phase -= 1.0f; }
}

/* ---- The pure parts ----------------------------------------------------------- */

/* The eye's height above the site at 'phase': LOW at 0 and 1, HIGH at 0.5,
 * as an exponential between. */
static double eye_height(float phase)
{
    const double u = phase < 0.5f ? (double)phase * 2.0 : (1.0 - (double)phase) * 2.0;   /* 0 low .. 1 high */
    const double k = u * u * (3.0 - 2.0 * u);
    return SDL_exp(SDL_log(LOW) + (SDL_log(HIGH) - SDL_log(LOW)) * k);
}

/* The surface the planet draws (a Planet3Surface; 'ctx' a PlanetSurface3):
 * the library's, with the sites tinted so they show. */
static void tinted_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    planet_surface3_sample(ctx, dir, detail, out);
    const double w = planet_surface3_site_weight(ctx, dir, NULL);
    const float k = TINT * (w >= 1.0 ? 1.0f : (float)w * 0.5f);
    const Color a = out->albedo;
    out->albedo = (Color){ a.r + (PAD.r - a.r) * k, a.g + (PAD.g - a.g) * k, a.b + (PAD.b - a.b) * k, 1.0f };
}

/* The turn that puts site 'site' straight under world +y (its latitude and longitude). */
static Planet3Turn turn_to(const PlanetSurface3Site *site)
{
    const DVec3 c = site->centre;
    return planet3_turn_below(SDL_asin(SDL_clamp(c.y, -1.0, 1.0)), SDL_atan2(c.x, c.z));
}

/* ---- The draw side ------------------------------------------------------------ */

static Jobs           g_jobs;      /* the queue the planet borrows; zeroed = not made */
static Planet3        g_planet;    /* about 450 KB: static */
static PlanetSurface3 g_surface;   /* the planet's 'ctx': a copy of the state's, fixed while the planet is made */
static bool           g_made;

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

static void make_planet(const LabPlanetSurface *s, Depth3 *d)
{
    if (g_made) return;
    if (!jobs_init(&g_jobs, WORKERS, "lab_planet_surface")) (void)jobs_init(&g_jobs, 0, "lab_planet_surface");
    lab_on_leave(leave);
    g_surface = s->surface;   /* a struct copy: the planet reads it on the queue's threads */
    const Planet3Desc desc = {
        .radius = RADIUS, .relief = (float)RELIEF, .surface = tinted_surface, .ctx = &g_surface, .slots = SLOTS,
        .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), .jobs = &g_jobs,
    };
    if (!planet3_init(&g_planet, d, &desc)) return;
    g_made = true;
    (void)lab_gpu_on_release(release_planet);
}

/* The scene: the eye 'height' above the site and BACK heights south of it, looking at it. */
static void make_scene(Depth3Scene *scene, const PlanetSurface3Site *site, double height, float time)
{
    depth3_scene_default(scene);
    const double back = height * BACK;
    scene->eye = vec3(0.0f, (float)(site->height + height), (float)-back);
    scene->view = basis3_from_yaw_pitch_roll(0.0f, (float)SDL_atan2(height, back), 0.0f);
    scene->near = NEAR;
    scene->time = time;
    scene->sky = DEPTH3_SKY_ATMOSPHERE;
    scene->planet_radius = 0.0f;   /* no painted planet in the sky */
    scene->fog_density = 0.00004f;
    scene->fog_falloff = 0.0004f;
    scene->cloud_cover = 0.2f;
    scene->ambient = AMBIENT;
    scene->sky_up = SKY_LIGHT;
    scene->fog = FOG;
    scene->sun_dir = vec3(SDL_cosf(SUN_UP) * SDL_sinf(SUN_BEARING), SDL_sinf(SUN_UP), SDL_cosf(SUN_UP) * SDL_cosf(SUN_BEARING));
    scene->sky_box = 1000.0f;   /* the air pushes it out beyond the planet (depth3_air_fit) */
    depth3_air_default(&scene->air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
}

/* The 3D half: the planet made if need be, updated for the eye and drawn. */
static void draw_planet(const LabPlanetSurface *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    make_planet(s, d);
    if (!g_made || s->surface.sites == 0 || !depth3_begin(d, r)) return;
    const PlanetSurface3Site *site = &s->surface.site[s->site];
    const float phase = s->prev_phase + (s->phase - s->prev_phase) * alpha;
    Depth3Scene scene;
    make_scene(&scene, site, eye_height(phase), time);
    const Planet3Turn turn = turn_to(site);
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

static void draw_hud(const LabPlanetSurface *s, Renderer *r, bool drawn)
{
    char line[200];   /* snprintf never writes past 'sizeof line' bytes */
    float y = HUD_Y;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 3.6f, (Color){ 0, 0, 0, 0.55f });
    const PlanetSurface3 *ps = &s->surface;
    if (ps->sites == 0) {
        snprintf(line, sizeof line, "NO TOWN PLACE FOUND ON THIS PLANET");
    } else {
        const PlanetSurface3Site *site = &ps->site[s->site];
        snprintf(line, sizeof line, "%.0f M UP   SITE %d OF %d   SCORE %.2f   FLAT AT %.0f M   %.0f M ACROSS   %s", eye_height(s->phase),
                 s->site + 1, ps->sites, site->score, site->height, site->radius * 2.0,
                 !drawn ? "NO LIT PASS HERE (NO GPU)" : g_made ? "" : "NO PLANET (SEE THE LOG)");
    }
    font_draw_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    font_draw_text(r, "FLAT GROUND FOR TOWNS - PALE: PERFECTLY FLAT, HALF TINT: EASING BACK TO THE HILLS",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    y += HUD_STEP;
    font_draw_text(r, "FIRE: THE NEXT SITE", vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_planet_surface_draw(const LabPlanetSurface *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_planet(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_planet_surface_bot(const LabPlanetSurface *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % (Uint64)BOT_PERIOD) >= (Uint64)BOT_PERIOD - 3;   /* a tap every eight seconds */
}

/* PLANET SURFACE: sites were found, on land; FIRE moves to the next; inside
 * every site's circle the height is its flat height exactly; across both
 * edges of its ring the ground has no step. */
static void lab_planet_surface_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("planet_surface"), 1, LAB_TEST_TICKS);
    const LabPlanetSurface *s = LAB_AS(LabPlanetSurface, &run.state);
    const PlanetSurface3 *ps = &s->surface;
    CHECK(ps->sites >= 4 && s->presses == 1 && s->site == 1);
    CHECK(SDL_fabs(eye_height(0.0f) - LOW) < 1e-6 && SDL_fabs(eye_height(0.5f) - HIGH) < 1.0);
    for (int i = 0; i < ps->sites; i++) {
        const PlanetSurface3Site *site = &ps->site[i];
        CHECK(!planet_surface3_is_sea(ps, site->centre));
        const DVec3 way = dvec3_normalise(dvec3_cross(site->centre, dvec3(0.0, 1.0, 0.0)), dvec3(1.0, 0.0, 0.0));
        bool flat = true, joined = true;
        for (int k = 0; k <= CHECK_STEPS; k++) {
            const double m = site->radius * 0.999 * (double)k / (double)CHECK_STEPS;
            const DVec3 dir = dvec3_normalise(dvec3_add(site->centre, dvec3_scale(way, m / RADIUS)), site->centre);
            Planet3Sample out = { 0 };
            planet_surface3_sample(ps, dir, 1.0, &out);
            flat = flat && out.height == (float)site->height;
        }
        const double edges[2] = { site->radius, site->radius + site->blend };
        for (int e = 0; e < 2; e++) {
            const DVec3 in = dvec3_normalise(dvec3_add(site->centre, dvec3_scale(way, (edges[e] - 0.01) / RADIUS)), site->centre);
            const DVec3 out = dvec3_normalise(dvec3_add(site->centre, dvec3_scale(way, (edges[e] + 0.01) / RADIUS)), site->centre);
            joined = joined && SDL_fabs(planet_surface3_height(ps, in, 0.0) - planet_surface3_height(ps, out, 0.0)) < 0.1;
        }
        CHECK(flat && joined);
    }
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(planet_surface, LabPlanetSurface, "PLANET SURFACE", "A SEEDED PLANET'S GROUND WITH FLAT PLACES FOR TOWNS. FIRE: THE NEXT SITE", "lit",
           lab_planet_surface_check);
