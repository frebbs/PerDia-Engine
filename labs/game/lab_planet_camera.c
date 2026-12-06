/* =============================================================================
 * game/lab_planet_camera.c: the PLANET CAMERA lab, a map-style camera from
 * orbit down to the ground, flown by the mouse and the keys
 *
 * What it shows: render3d/planet_cam3d.h over a planet of render3d/planet3d.h
 * in its air (render3d/depth3d_air.h). A planet of 200 km radius (continents,
 * ridged mountains and a flat sea, from core/noise3d.h), seen first whole
 * from orbit. The LEFT DRAG grabs the ground and drags it: the point grabbed
 * stays under the pointer (a ring marks it); the WHEEL (or a pinch) zooms
 * toward the pointer; the RIGHT DRAG turns round the point looked at and
 * tilts toward the horizon, which it may only do when low; W A S D pan, at a
 * speed that grows with the height; the arrows turn (left, right) and zoom
 * (up, down). The bot flies a script: down from orbit to a few hundred
 * metres with grabs on the way, a tilt and a turn, a flight ahead, and back
 * up. The HUD gives the distance, the height, the tilt, the heading and
 * where the target is.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The camera is in the
 * state (a PlanetCam3: a plain value); the planet's meshes and the job queue
 * are the draw side's (file-scope statics).
 *
 * Three parts:
 *   the RULES (start, update): the mouse and the keys move the camera, and
 *     each grab's miss (how far the grabbed point is from the pointer) is
 *     measured, so the check can hold it to under a pixel. Pure.
 *   the PURE PARTS: the surface (a Planet3Surface) and the ground the
 *     camera flies over (a PlanetCam3GroundFn reading the same surface).
 *   the DRAW SIDE: as PLANET AIR draws: the world turned so the point under
 *     the eye is straight down (planet3_turn_below, fed by
 *     planet_cam3_lat_lon), the planet's centre under the origin, the scene
 *     with its air, the planet, then the HUD.
 *
 * RELEASE ORDER, as lab_planet3d.c: the planet borrows the queue and the
 * pass's device, so it goes first, in both hooks.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/dvec3.h"
#include "render3d/planet_cam3d.h"
#include "game/lab_tick.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/jobs.h"
#include "core/noise3d.h"
#include "render/font.h"
#include "render/neon.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_air.h"
#include "render3d/planet3d.h"
#include "game/lab.h"       /* lab_on_leave */
#include "game/labs_gpu.h"

typedef struct LabPlanetCamera {
    PlanetCam3 cam, prev;   /* the camera now and last tick (drawn blended between) */
    double     worst;       /* the largest grab miss seen, normalised device coordinates */
    double     lowest;      /* the least distance seen, metres */
    int        grabs;       /* grabs started on the ground */
    int        zooms;       /* ticks the wheel zoomed */
} LabPlanetCamera;

/* Starts the lab: the camera in orbit, straight down on one place. */
static void lab_planet_camera_start(LabPlanetCamera *s, Uint64 seed);

/* One tick: the mouse grabs, zooms, turns and tilts; the keys pan, turn and zoom. */
static void lab_planet_camera_update(LabPlanetCamera *s, const LabTick *t);

/* Makes the queue and the planet on the labs' lit pass if need be, draws
 * the planet in its air through the camera (nothing 3D without a GPU), the
 * grab's ring, then the HUD. */
static void lab_planet_camera_draw(const LabPlanetCamera *s, Renderer *r, float alpha, float time);

/* The scripted flight: down from orbit with grabs, a tilt, a run, back up. */
static void lab_planet_camera_bot(const LabPlanetCamera *s, Input *in, Uint64 tick);

/* ---- Pure parts, so the check can use them ------------------------------------ */

/* The planet's surface (a Planet3Surface; 'ctx' unused). */
static void lab_planet_camera_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out);

/* The ground's distance from the centre (a PlanetCam3GroundFn). */
static double lab_planet_camera_ground(const void *ctx, DVec3 dir);

/* The lab's numbers: metres, seconds and radians. */
static const double RADIUS      = 200000.0;   /* the planet's, to sea level */
static const float  RELIEF      = 3000.0f;    /* the most the ground rises above the sea */
static const double FREQ        = 3.0;        /* the continents: noise cubes across the unit sphere */
static const Uint64 SEED        = 2031u;
enum { SLOTS = 1536, BUILDS = 10, WORKERS = 4, MAX_OCTAVES = 14 };   /* the pool (58 KB a patch on the GPU) */
static const double GROUND_DETAIL = 0.5;      /* the camera's ground: as fine as the finest patch */
static const double LAT         = 0.21;       /* where the camera starts looking */
static const double LON         = 1.95;
static const double START       = 600000.0;   /* its distance there: the globe whole */
static const double FOV_X       = 1.2;        /* the horizontal field of view */
static const double WHEEL_STEP  = 0.85;       /* the distance times this a notch nearer */
static const double ORBIT_RATE  = 0.005;      /* the right drag: radians a pixel */
static const double KEY_PAN     = 0.6;        /* W A S D: distances a second */
static const double KEY_TURN    = 1.2;        /* the side arrows: radians a second */
static const double KEY_ZOOM    = 1.5;        /* the up and down arrows: e-folds a second */
static const float  TARGET_PX   = 8.0f;       /* a patch splits while one of its quads spans more pixels than this */
static const float  NEAR        = 0.25f;      /* the near plane, metres */
static const float  RING_SIZE   = 22.0f;      /* the grab's ring, screen units */
static const float  HUD_X       = 40.0f;
static const float  HUD_Y       = 900.0f;
static const float  HUD_SIZE    = 20.0f;
static const float  HUD_STEP    = 34.0f;
/* The bot's script: a round of 40 seconds. */
static const int    BOT_ROUND   = 2400;       /* ticks */
static const float  BOT_WHEEL   = 0.1f;       /* notches a tick */
static const float  BOT_GRAB_X  = 900.0f;     /* where each grab starts, screen units */
static const float  BOT_GRAB_Y  = 600.0f;
static const float  BOT_DRAG_X  = 240.0f;     /* and how far it drags in its second */
static const float  BOT_DRAG_Y  = -120.0f;
static const float  BOT_ZOOM_X  = 1150.0f;    /* where the pointer zooms */
static const float  BOT_ZOOM_Y  = 480.0f;

/* Colours: art direction, so they stay in code. */
static const Color SEA       = { 0.03f, 0.09f, 0.22f, 1.0f };
static const Color SHALLOW   = { 0.08f, 0.26f, 0.38f, 1.0f };
static const Color SAND      = { 0.62f, 0.56f, 0.40f, 1.0f };
static const Color GRASS     = { 0.20f, 0.38f, 0.15f, 1.0f };
static const Color ROCK      = { 0.40f, 0.35f, 0.29f, 1.0f };
static const Color SNOW      = { 0.92f, 0.94f, 0.96f, 1.0f };
static const Color AMBIENT   = { 0.03f, 0.033f, 0.04f, 1.0f };
static const Color SKY_LIGHT = { 0.05f, 0.07f, 0.10f, 1.0f };
static const Color FOG       = { 0.52f, 0.62f, 0.76f, 1.0f };
static const Color RING      = { 1.0f, 0.8f, 0.3f, 1.0f };
static const Color HUD_TEXT  = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM   = { 0.55f, 0.7f, 0.85f, 1.0f };

/* The ground the camera flies over, and its lens: the picture's. */
static const PlanetCam3Ground GROUND = { .ground = lab_planet_camera_ground, .ctx = NULL, .top = 200000.0 + 3000.0 };
static const PlanetCam3Lens   LENS = { 1.2, (double)GAME_WIDTH / (double)GAME_HEIGHT };

static DVec3 dir_at(double lat, double lon)
{
    return dvec3(SDL_cos(lat) * SDL_sin(lon), SDL_sin(lat), SDL_cos(lat) * SDL_cos(lon));
}

/* A place on the 1920 x 1080 screen as normalised device coordinates. */
static void to_ndc(float sx, float sy, double *x, double *y)
{
    *x = (double)sx / ((double)GAME_WIDTH * 0.5) - 1.0;
    *y = 1.0 - (double)sy / ((double)GAME_HEIGHT * 0.5);
}

/* How far the grabbed point is from the pointer (x, y) on the picture. */
static double grab_miss(const PlanetCam3 *c, double x, double y)
{
    const PlanetCam3Pose p = planet_cam3_pose(c, &GROUND);
    double px, py;
    if (!planet_cam3_project(&p, LENS, c->grab.point, &px, &py)) return 1.0e9;
    return SDL_sqrt((px - x) * (px - x) + (py - y) * (py - y));
}

/* ---- The rules ------------------------------------------------------------- */

static void lab_planet_camera_start(LabPlanetCamera *s, Uint64 seed)
{
    (void)seed;   /* the planet's seed is the lab's own: the same world every start */
    const PlanetCam3Limits l = planet_cam3_limits_default(RADIUS);
    planet_cam3_init(&s->cam, dir_at(LAT, LON), START, 0.0, 0.0);
    planet_cam3_settle(&s->cam, &GROUND, &l);
    s->prev = s->cam;
    s->lowest = s->cam.distance;
}

/* The mouse: the left button grabs, the right one turns and tilts, the wheel zooms. */
static void use_mouse(LabPlanetCamera *s, const Input *in, const PlanetCam3Limits *l)
{
    double x = 0.0, y = 0.0;   /* the middle of the picture until the pointer has been seen */
    if (in->mouse_seen) to_ndc(in->mouse_x, in->mouse_y, &x, &y);
    const bool left = in->mouse_down[INPUT_MOUSE_LEFT];
    if (left && !in->mouse_was_down[INPUT_MOUSE_LEFT]) {
        if (planet_cam3_grab_begin(&s->cam, &GROUND, LENS, x, y)) s->grabs++;
    } else if (left) {
        planet_cam3_grab_move(&s->cam, &GROUND, l, LENS, x, y);
        if (s->cam.grab.hit) s->worst = SDL_max(s->worst, grab_miss(&s->cam, x, y));
    } else if (s->cam.grab.active) {
        planet_cam3_grab_end(&s->cam);
    }
    if (in->mouse_down[INPUT_MOUSE_RIGHT]) {
        planet_cam3_orbit(&s->cam, &GROUND, l, (double)in->mouse_dx * ORBIT_RATE, -(double)in->mouse_dy * ORBIT_RATE);
    }
    const double zoom = (double)in->wheel * SDL_log(WHEEL_STEP) - (double)in->pinch;   /* the distance's log, added */
    if (zoom != 0.0) {
        (void)planet_cam3_zoom_at(&s->cam, &GROUND, l, LENS, x, y, SDL_exp(zoom));
        s->zooms++;
    }
}

static void lab_planet_camera_update(LabPlanetCamera *s, const LabTick *t)
{
    const Input *in = t->in;
    const PlanetCam3Limits l = planet_cam3_limits_default(RADIUS);
    s->prev = s->cam;
    use_mouse(s, in, &l);
    const double dt = (double)t->dt;
    if (in->axis[AXIS_LOOK_X] != 0.0f) planet_cam3_orbit(&s->cam, &GROUND, &l, (double)in->axis[AXIS_LOOK_X] * KEY_TURN * dt, 0.0);
    planet_cam3_fly(&s->cam, &GROUND, &l, (double)in->axis[AXIS_MOVE_X] * KEY_PAN, -(double)in->axis[AXIS_MOVE_Y] * KEY_PAN,
                    -(double)in->axis[AXIS_LOOK_Y] * KEY_ZOOM, dt);
    s->lowest = SDL_min(s->lowest, s->cam.distance);
}

/* ---- The pure parts ----------------------------------------------------------- */

static Color mix(Color a, Color b, float t)
{
    t = SDL_clamp(t, 0.0f, 1.0f);
    return (Color){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f };
}

static void lab_planet_camera_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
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
    const double h = land * 600.0 + ridges * ridges * 2600.0 * SDL_min(land * 3.0, 1.0);   /* mountains inland */
    out->height = (float)SDL_clamp(h, 0.0, (double)RELIEF);
    const float k = out->height / RELIEF;
    out->albedo = k < 0.02f ? SAND : k < 0.4f ? mix(GRASS, ROCK, (k - 0.02f) / 0.38f) : mix(ROCK, SNOW, (k - 0.55f) / 0.15f);
}

static double lab_planet_camera_ground(const void *ctx, DVec3 dir)
{
    Planet3Sample g = { 0 };
    lab_planet_camera_surface(ctx, dir, GROUND_DETAIL, &g);
    return RADIUS + (double)g.height;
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
    if (!jobs_init(&g_jobs, WORKERS, "lab_planet_camera")) (void)jobs_init(&g_jobs, 0, "lab_planet_camera");
    lab_on_leave(leave);
    const Planet3Desc desc = {
        .radius = RADIUS, .relief = RELIEF, .surface = lab_planet_camera_surface, .ctx = NULL, .slots = SLOTS,
        .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), .jobs = &g_jobs,
    };
    if (!planet3_init(&g_planet, d, &desc)) return;
    g_made = true;
    (void)lab_gpu_on_release(release_planet);
}

/* A planet-frame direction in the world the lab draws in ('t' undone the other way). */
static Vec3 to_world(const Planet3Turn *t, DVec3 v)
{
    return dvec3_to_vec3(dvec3_add(dvec3_add(dvec3_scale(t->x, v.x), dvec3_scale(t->y, v.y)), dvec3_scale(t->z, v.z)));
}

/* The scene: the eye straight above the world's origin, its view turned
 * into the world; the sun fixed on the planet, turned the same way. */
static void make_scene(Depth3Scene *scene, const PlanetCam3Pose *p, const Planet3Turn *turn, float time)
{
    depth3_scene_default(scene);
    scene->eye = vec3(0.0f, (float)(dvec3_length(p->eye) - RADIUS), 0.0f);
    scene->view = (Basis3){ to_world(turn, p->right), to_world(turn, p->up), to_world(turn, p->forward) };
    scene->fov_x = (float)FOV_X;
    scene->near = NEAR;
    scene->time = time;
    scene->sky = DEPTH3_SKY_ATMOSPHERE;
    scene->planet_radius = 0.0f;
    scene->fog_density = 0.00006f;
    scene->fog_falloff = 0.0004f;
    scene->cloud_cover = 0.25f;
    scene->ambient = AMBIENT;
    scene->sun_dir = vec3_normalise(to_world(turn, dir_at(LAT + 0.35, LON + 0.6)), vec3(0.0f, 1.0f, 0.0f));
    scene->sky_box = 1000.0f;
    depth3_air_default(&scene->air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    /* The ground's own look by the sunlight where the eye is, faded out as
     * the shell's look takes over (as PLANET AIR does). */
    const Color day = depth3_air_sunlight(&scene->air, scene->eye, scene->sun_dir);
    const float space = depth3_air_space(&scene->air, scene->eye);
    const float lit = SDL_max((day.r + day.g + day.b) / 3.0f, 0.03f);
    const Color sun = scene->sun;
    scene->sun = (Color){ sun.r * (day.r + (1.0f - day.r) * space), sun.g * (day.g + (1.0f - day.g) * space),
                          sun.b * (day.b + (1.0f - day.b) * space), 1.0f };
    scene->fog = (Color){ FOG.r * SDL_max(day.r, 0.03f), FOG.g * SDL_max(day.g, 0.03f), FOG.b * lit, 1.0f };
    scene->sky_zenith = (Color){ scene->sky_zenith.r * lit, scene->sky_zenith.g * lit, scene->sky_zenith.b * lit, 1.0f };
    scene->sky_up = (Color){ SKY_LIGHT.r * lit, SKY_LIGHT.g * lit, SKY_LIGHT.b * lit, 1.0f };
}

/* The 3D half: the planet made if need be, updated for the eye and drawn. */
static void draw_planet(const PlanetCam3Pose *p, Depth3 *d, Renderer *r, float time)
{
    make_planet(d);
    if (!g_made || !depth3_begin(d, r)) return;
    double lat, lon;
    planet_cam3_lat_lon(p->eye, &lat, &lon);
    const Planet3Turn turn = planet3_turn_below(lat, lon);
    Depth3Scene scene;
    make_scene(&scene, p, &turn, time);
    const float tan_x = SDL_tanf(scene.fov_x * 0.5f), tan_y = tan_x * ((float)GAME_HEIGHT / (float)GAME_WIDTH);
    const Planet3View view = {
        .eye = p->eye, .forward = p->forward,   /* the camera is in the planet's frame already */
        .cone = SDL_atanf(SDL_sqrtf(tan_x * tan_x + tan_y * tan_y)) + 0.1f,
        .pixels = (float)GAME_WIDTH * 0.5f / tan_x,
        .target = TARGET_PX,
        .builds = BUILDS,
    };
    planet3_update(&g_planet, d, &view);
    depth3_end_casters(d);   /* the planet casts no shadow */
    planet3_draw(&g_planet, d, dvec3(0.0, -RADIUS, 0.0), &turn);
    depth3_end(d, r, &scene);
}

static void draw_hud(const PlanetCam3 *c, const PlanetCam3Pose *p, Renderer *r, bool drawn)
{
    char line[200];   /* snprintf never writes past 'sizeof line' bytes */
    float y = HUD_Y;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 3.6f, (Color){ 0, 0, 0, 0.55f });
    double lat, lon;
    planet_cam3_lat_lon(c->target, &lat, &lon);
    snprintf(line, sizeof line, "DISTANCE %.0f M   HEIGHT %.0f M   TILT %.0f   HEADING %.0f   TARGET %.3f %.3f%s",
             c->distance, planet_cam3_eye_height(p, &GROUND), c->tilt * 180.0 / SDL_PI_D, c->heading * 180.0 / SDL_PI_D,
             lat * 180.0 / SDL_PI_D, lon * 180.0 / SDL_PI_D,
             drawn ? (g_made ? "" : "   NO PLANET (SEE THE LOG)") : "   NO LIT PASS HERE (NO GPU)");
    font_draw_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    font_draw_text(r, "LEFT DRAG: GRAB THE GROUND   WHEEL: ZOOM TO THE POINTER   RIGHT DRAG: TURN AND TILT",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    y += HUD_STEP;
    font_draw_text(r, "W A S D: PAN   LEFT, RIGHT: TURN   UP, DOWN: ZOOM", vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_planet_camera_draw(const LabPlanetCamera *s, Renderer *r, float alpha, float time)
{
    const PlanetCam3 c = planet_cam3_blend(&s->prev, &s->cam, (double)alpha);
    const PlanetCam3Pose p = planet_cam3_pose(&c, &GROUND);
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_planet(&p, d, r, time);
    double x, y;
    if (c.grab.active && c.grab.hit && planet_cam3_project(&p, LENS, c.grab.point, &x, &y)) {
        const Vec2 at = vec2((float)((x + 1.0) * (double)GAME_WIDTH * 0.5), (float)((1.0 - y) * (double)GAME_HEIGHT * 0.5));
        neon_ring(r, at, RING_SIZE, 24, 2.5f, RING);
    }
    draw_hud(&c, &p, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_planet_camera_bot(const LabPlanetCamera *s, Input *in, Uint64 tick)
{
    (void)s;
    const int t = (int)(tick % (Uint64)BOT_ROUND);
    const float sec = (float)t / (float)GAME_TICK_RATE;
    in->mouse_seen = true;
    in->mouse_moved = true;
    in->mouse_x = BOT_ZOOM_X;
    in->mouse_y = BOT_ZOOM_Y;
    if (sec >= 1.0f && sec < 13.0f) {
        /* Down from orbit; a one-second grab every three seconds on the way. */
        const float in_round = SDL_fmodf(sec - 2.0f, 3.0f);
        if (sec >= 2.0f && in_round < 1.0f) {
            in->mouse_down[INPUT_MOUSE_LEFT] = true;
            in->mouse_x = BOT_GRAB_X + BOT_DRAG_X * in_round;
            in->mouse_y = BOT_GRAB_Y + BOT_DRAG_Y * in_round;
        } else {
            in->wheel = BOT_WHEEL;
        }
    } else if (sec >= 13.0f && sec < 19.0f) {
        in->mouse_down[INPUT_MOUSE_RIGHT] = true;   /* turn and tilt toward the horizon */
        in->mouse_dx = 1.5f;
        in->mouse_dy = -1.2f;
    } else if (sec >= 19.0f && sec < 27.0f) {
        in->axis[AXIS_MOVE_Y] = -0.5f;   /* ahead, turning a little */
        in->axis[AXIS_LOOK_X] = 0.2f;
    } else if (sec >= 27.0f && sec < 39.0f) {
        in->mouse_x = (float)GAME_WIDTH * 0.5f;
        in->mouse_y = (float)GAME_HEIGHT * 0.5f;
        in->wheel = -BOT_WHEEL;   /* back up to orbit */
    }
}

/* PLANET CAMERA: the bot comes down from orbit; every grab kept its point
 * under the pointer to well under a pixel; and a grab from where it ended
 * does too, as does a zoom toward the pointer. */
static void lab_planet_camera_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("planet_camera"), 1, LAB_TEST_TICKS);
    const LabPlanetCamera *s = LAB_AS(LabPlanetCamera, &run.state);
    CHECK(s->grabs >= 3 && s->zooms > 100);
    CHECK(s->lowest < START / 20.0 && s->cam.distance == s->lowest);
    CHECK(s->worst < 1.0e-4);   /* a pixel is about 1e-3 */
    PlanetCam3 c = s->cam;
    const PlanetCam3Limits l = planet_cam3_limits_default(RADIUS);
    REQUIRE(planet_cam3_grab_begin(&c, &GROUND, LENS, 0.2, -0.1));
    planet_cam3_grab_move(&c, &GROUND, &l, LENS, -0.3, 0.15);
    CHECK(grab_miss(&c, -0.3, 0.15) < 1.0e-4);
    const PlanetCam3Pose p = planet_cam3_pose(&c, &GROUND);
    PlanetCam3Hit hit;
    REQUIRE(planet_cam3_pick(&GROUND, planet_cam3_ray(&p, LENS, 0.25, -0.2), &hit));
    CHECK(planet_cam3_zoom_at(&c, &GROUND, &l, LENS, 0.25, -0.2, 0.5));
    c.grab.point = hit.point;
    CHECK(grab_miss(&c, 0.25, -0.2) < 1.0e-4);
    CHECK(SDL_fabs(lab_planet_camera_ground(NULL, c.target) - RADIUS) <= (double)RELIEF);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(planet_camera, LabPlanetCamera, "PLANET CAMERA", "A MAP CAMERA OVER A PLANET: GRAB, ZOOM TO THE POINTER, TURN AND TILT", "lit", lab_planet_camera_check);
