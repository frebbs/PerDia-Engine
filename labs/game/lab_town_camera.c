/* =============================================================================
 * game/lab_town_camera.c: the TOWN CAMERA lab, the map camera low over a
 * town, kept clear of its buildings (render3d/planet_cam3d.h's obstacles
 * and render3d/town3d.h's solids)
 *
 * What it shows: the town of the TOWN lab on a world so big its ground is
 * flat across the town, flown by the map camera of PLANET CAMERA. The
 * town's SOLIDS (its buildings' masses with their roofs, chimneys, plant,
 * stacks and tanks) are the camera's OBSTACLES: the eye stays two metres
 * above them and rises over a building on a ramp before reaching it, never
 * into it; a zoom toward a roof goes toward the roof (the pick finds the
 * roof, not the street under it), and a grab on a building drags the
 * building. The HUD gives the distance, the eye's height, the roof under
 * the eye and how far above it the eye is, and the least that has been.
 *
 * The controls are PLANET CAMERA's: the LEFT DRAG grabs, the WHEEL zooms
 * toward the pointer, the RIGHT DRAG turns and tilts, W A S D pan, the
 * arrows turn and zoom; ALT turns day to night and back. The bot comes down
 * toward the high street, tilts toward the horizon, flies low across the
 * roofs with a grab on the way, turns, and climbs out again.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The camera is in the
 * state (a PlanetCam3: a plain value). The plan, its join and the solids
 * the rules ask are file-scope statics made the first time they are needed
 * (a pure function of TOWN_SEED, so every run makes the same ones); the
 * drawn town and the job queue are the draw side's, as in the TOWN lab.
 *
 * THE FRAMES. The camera's planet frame has the town at direction (0, 0,
 * 1); planet3_turn_below(0, 0) takes it into the lit pass's world (x east,
 * y up, z north), where the town lies at the origin, unturned and not
 * dropped: a planet point P is drawn at turn(P) - (0, RADIUS, 0), in
 * doubles until the subtraction, so the floats only see metres.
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
#include "render/font.h"
#include "render/neon.h"
#include "render3d/depth3d.h"
#include "render3d/planet3d.h"
#include "render3d/town3d.h"
#include "systems/cityplan.h"
#include "game/lab.h"       /* lab_on_leave */
#include "game/labs_gpu.h"

typedef struct LabTownCamera {
    PlanetCam3 cam, prev;      /* the camera now and last tick (drawn blended between) */
    double     least_clear;    /* the least the eye has been above what stands under it, metres */
    double     highest_roof;   /* the highest roof the eye has passed over, metres */
    int        grabs, roof_grabs;   /* grabs started on the ground; those on a building */
    int        zooms, roof_zooms;   /* ticks the wheel zoomed; those toward a building */
    bool       night;
    int        toggles;        /* ALT presses (the tests read them) */
} LabTownCamera;

/* Starts the lab: the camera 700 m from the town's middle, tilted a little. */
static void lab_town_camera_start(LabTownCamera *s, Uint64 seed);

/* One tick: the mouse grabs, zooms, turns and tilts; the keys pan, turn and zoom; ALT day or night. */
static void lab_town_camera_update(LabTownCamera *s, const LabTick *t);

/* Makes the queue and the town on the labs' lit pass if need be, draws the
 * town through the camera (nothing 3D without a GPU), the grab's ring, then the HUD. */
static void lab_town_camera_draw(const LabTownCamera *s, Renderer *r, float alpha, float time);

/* The scripted flight: down to the roofs, a tilt, low across them with a grab, a turn, back up. */
static void lab_town_camera_bot(const LabTownCamera *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const Uint64 TOWN_SEED   = 7;           /* the TOWN lab's town */
static const double RADIUS      = 1.0e9;       /* the world's: so big its ground is flat across a town */
static const double START       = 700.0;       /* the camera's first distance */
static const float  START_NEAR  = 250.0f;      /* it looks at the tallest building this near the town's middle */
static const double MAX_DISTANCE = 20000.0;
static const double FOV_X       = 1.2;
static const double WHEEL_STEP  = 0.85;        /* the distance times this a notch nearer */
static const double ORBIT_RATE  = 0.005;       /* the right drag: radians a pixel */
static const double KEY_PAN     = 0.6;         /* W A S D: distances a second */
static const double KEY_TURN    = 1.2;         /* the side arrows: radians a second */
static const double KEY_ZOOM    = 1.5;         /* the up and down arrows: e-folds a second */
static const double ROOF        = 2.0;         /* a pick this far above the ground is on a building */
enum { WORKERS = 6 };                          /* the job queue's threads */
static const float  NEAR        = 0.25f;       /* the near plane, metres */
static const float  GROUND_HALF = 30000.0f;    /* the fields round the town */
static const float  RING_SIZE   = 22.0f;       /* the grab's ring, screen units */
static const float  HUD_X = 40.0f, HUD_Y = 925.0f, HUD_STEP = 34.0f, HUD_SIZE = 21.0f;
/* The bot's script: a round of 40 seconds. */
static const int    BOT_ROUND   = 2400;        /* ticks */
static const float  BOT_WHEEL   = 0.1f;        /* notches a tick */
static const float  BOT_AIM_X   = 960.0f;      /* where the pointer zooms and grabs, screen units */
static const float  BOT_AIM_Y   = 540.0f;
static const float  BOT_DRAG_Y  = -160.0f;     /* how far a grab drags in its second */

/* Colours: art direction, so they stay in code. */
static const Color FIELDS   = { 0.25f, 0.36f, 0.17f, 1 };
static const Color RING     = { 1.0f, 0.8f, 0.3f, 1.0f };
static const Color HUD_TEXT = { 0.85f, 0.92f, 1.0f, 1.0f };
static const Color HUD_DIM  = { 0.55f, 0.65f, 0.75f, 1.0f };

/* ---- The pure parts: the plan, the solids, the ground and the obstacles -------- */

static CityPlan    g_plan;      /* about 4 MB: static */
static Town3Join   g_join;      /* about 2 MB */
static Town3Solids g_solids;    /* OWNED arrays, made once and kept for the program */
static bool        g_solids_tried;
static Planet3Turn g_turn;      /* the planet frame into the world: planet3_turn_below(0, 0) */

/* The plan, its join and its solids, the first time (a failure: no solids). */
static void make_solids(void)
{
    if (g_solids_tried) return;
    g_solids_tried = true;
    g_turn = planet3_turn_below(0.0, 0.0);
    const CityPlanDesc pd = cityplan_desc_default(TOWN_SEED);
    if (!cityplan_generate(&pd, &g_plan)) return;
    (void)town3_join(&g_plan, &g_join);
    if (!town3_solids_make(&g_solids, &g_join)) return;
}

/* A planet-frame vector in the world ('g_turn' applied). */
static DVec3 to_world(DVec3 v)
{
    return dvec3_add(dvec3_add(dvec3_scale(g_turn.x, v.x), dvec3_scale(g_turn.y, v.y)), dvec3_scale(g_turn.z, v.z));
}

/* The town point under planet direction 'u' (out: x, z); false on the far side. */
static bool town_at(DVec3 u, double *x, double *z)
{
    const DVec3 w = to_world(u);
    *x = w.x * RADIUS;
    *z = w.z * RADIUS;
    return w.y > 0.0;
}

/* The ground: a sphere (a PlanetCam3GroundFn). */
static double lab_town_camera_ground(const void *ctx, DVec3 dir)
{
    (void)ctx;
    (void)dir;
    return RADIUS;
}

/* What stands on it: the town's solids (a PlanetCam3ObstacleFn). */
static double lab_town_camera_obstacles(const void *ctx, DVec3 dir, double spread)
{
    (void)ctx;
    double x, z;
    if (!town_at(dir, &x, &z)) return 0.0;
    return (double)town3_solids_height(&g_solids, (float)x, (float)z, (float)spread);
}

/* The ground and obstacles the camera flies over. Its bound on the
 * obstacles is the solids' highest top, known once they are made. */
static PlanetCam3Ground ground(void)
{
    make_solids();
    return (PlanetCam3Ground){ .ground = lab_town_camera_ground, .ctx = NULL, .top = RADIUS, .obstacles = lab_town_camera_obstacles,
                               .obstacle_top = (double)g_solids.top, .obstacle_step = 1.0 };
}

static PlanetCam3Limits limits(void)
{
    PlanetCam3Limits l = planet_cam3_limits_default(RADIUS);
    l.max_distance = MAX_DISTANCE;
    return l;
}

static const PlanetCam3Lens LENS = { 1.2, (double)GAME_WIDTH / (double)GAME_HEIGHT };

/* A place on the 1920 x 1080 screen as normalised device coordinates. */
static void to_ndc(float sx, float sy, double *x, double *y)
{
    *x = (double)sx / ((double)GAME_WIDTH * 0.5) - 1.0;
    *y = 1.0 - (double)sy / ((double)GAME_HEIGHT * 0.5);
}

/* What stands under the eye of 'c' (metres) and the eye's height above the ground (out). */
static double under_eye(const PlanetCam3 *c, const PlanetCam3Ground *g, double *eye_up)
{
    const PlanetCam3Pose p = planet_cam3_pose(c, g);
    *eye_up = planet_cam3_eye_height(&p, g);
    double x, z;
    if (!town_at(dvec3_normalise(p.eye, p.target), &x, &z)) return 0.0;
    return (double)town3_solids_height(&g_solids, (float)x, (float)z, 0.0f);
}

/* ---- The rules ------------------------------------------------------------- */

/* Where the camera looks first: the tallest building near the town's
 * middle (its highest solid's middle), so the bot's zoom goes to a roof. */
static DVec3 start_target(void)
{
    double x = 0.0, z = 0.0;
    float best = 0.0f;
    for (int i = 0; i < g_solids.count; i++) {
        const Town3Solid *so = &g_solids.solids[i];
        if (so->cx * so->cx + so->cz * so->cz < START_NEAR * START_NEAR && so->top > best) {
            best = so->top;
            x = (double)so->cx;
            z = (double)so->cz;
        }
    }
    return planet3_dir_in_planet(&g_turn, dvec3(x, RADIUS, z));
}

static void lab_town_camera_start(LabTownCamera *s, Uint64 seed)
{
    (void)seed;   /* the town is TOWN_SEED's: one town to fly over, the same every run */
    const PlanetCam3Ground g = ground();
    const PlanetCam3Limits l = limits();
    planet_cam3_init(&s->cam, start_target(), START, 0.3, 0.9);
    planet_cam3_settle(&s->cam, &g, &l);
    s->prev = s->cam;
    s->least_clear = 1.0e9;
}

/* Whether the ground or building under picture point (x, y) is a building's. */
static bool on_building(const PlanetCam3 *c, const PlanetCam3Ground *g, double x, double y)
{
    const PlanetCam3Pose p = planet_cam3_pose(c, g);
    PlanetCam3Hit hit;
    return planet_cam3_pick(g, planet_cam3_ray(&p, LENS, x, y), &hit) && dvec3_length(hit.point) - RADIUS > ROOF;
}

/* The mouse: the left button grabs, the right one turns and tilts, the wheel zooms. */
static void use_mouse(LabTownCamera *s, const Input *in, const PlanetCam3Ground *g, const PlanetCam3Limits *l)
{
    double x = 0.0, y = 0.0;   /* the middle of the picture until the pointer has been seen */
    if (in->mouse_seen) to_ndc(in->mouse_x, in->mouse_y, &x, &y);
    const bool left = in->mouse_down[INPUT_MOUSE_LEFT];
    if (left && !in->mouse_was_down[INPUT_MOUSE_LEFT]) {
        if (planet_cam3_grab_begin(&s->cam, g, LENS, x, y)) {
            s->grabs++;
            s->roof_grabs += dvec3_length(s->cam.grab.point) - RADIUS > ROOF;
        }
    } else if (left) {
        planet_cam3_grab_move(&s->cam, g, l, LENS, x, y);
    } else if (s->cam.grab.active) {
        planet_cam3_grab_end(&s->cam);
    }
    if (in->mouse_down[INPUT_MOUSE_RIGHT]) {
        planet_cam3_orbit(&s->cam, g, l, (double)in->mouse_dx * ORBIT_RATE, -(double)in->mouse_dy * ORBIT_RATE);
    }
    const double zoom = (double)in->wheel * SDL_log(WHEEL_STEP) - (double)in->pinch;   /* the distance's log, added */
    if (zoom != 0.0) {
        s->roof_zooms += zoom < 0.0 && on_building(&s->cam, g, x, y);
        (void)planet_cam3_zoom_at(&s->cam, g, l, LENS, x, y, SDL_exp(zoom));
        s->zooms++;
    }
}

static void lab_town_camera_update(LabTownCamera *s, const LabTick *t)
{
    const Input *in = t->in;
    const PlanetCam3Ground g = ground();
    const PlanetCam3Limits l = limits();
    s->prev = s->cam;
    use_mouse(s, in, &g, &l);
    const double dt = (double)t->dt;
    if (in->axis[AXIS_LOOK_X] != 0.0f) planet_cam3_orbit(&s->cam, &g, &l, (double)in->axis[AXIS_LOOK_X] * KEY_TURN * dt, 0.0);
    planet_cam3_fly(&s->cam, &g, &l, (double)in->axis[AXIS_MOVE_X] * KEY_PAN, -(double)in->axis[AXIS_MOVE_Y] * KEY_PAN,
                    -(double)in->axis[AXIS_LOOK_Y] * KEY_ZOOM, dt);
    if (input_pressed(in, ACTION_ALT)) {
        s->night = !s->night;
        s->toggles++;
        lab_emit(t, EVT_LAB_PING, s->night ? 1 : 0, 0.0f);
    }
    double eye_up;
    const double roof = under_eye(&s->cam, &g, &eye_up);
    s->least_clear = SDL_min(s->least_clear, eye_up - roof);
    s->highest_roof = SDL_max(s->highest_roof, roof);
}

/* ---- The draw side: the town and the queue --------------------------------------- */

static Town3 g_town;            /* about 4 MB: static */
static Jobs  g_jobs;            /* the queue the town borrows; zeroed = not made */
static bool  g_made, g_tried;

/* lab_gpu_on_release: the town's meshes go before the pass. */
static void release_town(void)
{
    town3_release(&g_town);   /* takes its jobs out of the queue first */
    g_made = false;
    g_tried = false;
}

/* lab_on_leave: the town, then the queue it borrows. */
static void leave(void)
{
    release_town();
    jobs_shutdown(&g_jobs);
}

/* Makes the queue and the town (once; a failure is logged and not tried again). */
static void make_town(Depth3 *d)
{
    if (g_made || g_tried) return;
    g_tried = true;
    make_solids();
    if (g_plan.lot_count == 0) return;
    if (!jobs_init(&g_jobs, WORKERS, "lab_town_camera")) (void)jobs_init(&g_jobs, 0, "lab_town_camera");
    lab_on_leave(leave);
    Town3Desc desc = town3_desc_default();
    desc.jobs = &g_jobs;
    if (!town3_init(&g_town, d, &g_plan, &desc)) return;
    g_made = true;
    (void)lab_gpu_on_release(release_town);
}

/* A planet point in the world: turned, and the world's centre RADIUS below the origin. */
static Vec3 point_in_world(DVec3 p)
{
    const DVec3 w = to_world(p);
    return vec3((float)w.x, (float)(w.y - RADIUS), (float)w.z);
}

/* The scene: the camera's eye and view in the world, the sun by day, a dark sky by night. */
static void make_scene(const LabTownCamera *s, const PlanetCam3Pose *p, float time, Depth3Scene *scene)
{
    depth3_scene_default(scene);
    scene->eye = point_in_world(p->eye);
    scene->view = (Basis3){ dvec3_to_vec3(to_world(p->right)), dvec3_to_vec3(to_world(p->up)), dvec3_to_vec3(to_world(p->forward)) };
    const float height = scene->eye.y;
    scene->time = time;
    scene->fov_x = (float)FOV_X;
    scene->near = NEAR;
    scene->fog_density = 0.00006f;
    scene->fog_falloff = 0.0006f;
    scene->sun_dir = vec3(0.55f, 0.62f, -0.35f);
    scene->sky_cube = 128;
    scene->ambient = (Color){ 0.17f, 0.18f, 0.21f, 1 };
    scene->sky_up = (Color){ 0.12f, 0.15f, 0.2f, 1 };
    scene->shadow_range = SDL_clamp(height * 1.5f, 60.0f, 1500.0f);
    scene->shadow_far_range = scene->shadow_range * 3.0f;
    scene->shadow_depth = SDL_max(400.0f, height * 2.0f + 300.0f);
    scene->light_fade_distance = 500.0f;
    if (!s->night) return;
    scene->sun_dir = vec3(0.4f, -0.5f, 0.3f);   /* under the horizon: the windows' night glow shows */
    scene->sun = (Color){ 0.0f, 0.0f, 0.0f, 1 };
    scene->ambient = (Color){ 0.04f, 0.05f, 0.08f, 1 };
    scene->sky_up = (Color){ 0.03f, 0.04f, 0.07f, 1 };
    scene->fog = (Color){ 0.02f, 0.025f, 0.045f, 1 };
    scene->sky_zenith = (Color){ 0.004f, 0.006f, 0.016f, 1 };
    scene->shadow_map_size = 0;
}

/* The 3D: the fields round the town and the town, updated for this eye. */
static void draw_world(const LabTownCamera *s, Depth3 *d, Renderer *r, const Depth3Scene *scene)
{
    if (!g_made) return;
    const float pixels = (float)GAME_WIDTH * 0.5f / SDL_tanf(scene->fov_x * 0.5f);
    town3_update(&g_town, d, town3_to_town(&g_town, scene->eye), scene->view.forward, pixels);
    if (!depth3_begin(d, r)) return;
    const Vec3 fields[4] = { { -GROUND_HALF, 0.0f, -GROUND_HALF }, { GROUND_HALF, 0.0f, -GROUND_HALF },
                             { GROUND_HALF, 0.0f, GROUND_HALF }, { -GROUND_HALF, 0.0f, GROUND_HALF } };
    depth3_polygon(d, fields, 4, vec3(0.0f, 1.0f, 0.0f), FIELDS, 0.0f, DEPTH3_PATTERN_PLAIN);
    town3_draw(&g_town, d, s->night ? 1.0f : 0.0f);
    depth3_end(d, r, scene);
}

/* Three lines: the camera and what is under it; the controls. */
static void draw_hud(const LabTownCamera *s, const PlanetCam3 *c, Renderer *r, bool drawn)
{
    const PlanetCam3Ground g = ground();
    double eye_up;
    const double roof = under_eye(c, &g, &eye_up);
    char line[256];   /* snprintf never writes past 'sizeof line' bytes */
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.4f, (Color){ 0, 0, 0, 0.5f });
    snprintf(line, sizeof line, "DISTANCE %.0f M   EYE %.1f M UP   UNDER IT %.1f M   CLEAR BY %.1f M (LEAST %.1f)   TILT %.0f%s",
             c->distance, eye_up, roof, eye_up - roof, s->least_clear, c->tilt * 180.0 / SDL_PI_D,
             drawn ? (g_made ? "" : "   NO TOWN (SEE THE LOG)") : "   NO LIT PASS HERE (NO GPU)");
    font_draw_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "LEFT DRAG: GRAB (A BUILDING TOO)   WHEEL: ZOOM TO THE POINTER (A ROOF TOO)   RIGHT DRAG: TURN AND TILT",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "W A S D: PAN   LEFT, RIGHT: TURN   UP, DOWN: ZOOM   ALT: DAY / NIGHT", vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE,
                   FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_town_camera_draw(const LabTownCamera *s, Renderer *r, float alpha, float time)
{
    const PlanetCam3Ground g = ground();
    const PlanetCam3 c = planet_cam3_blend(&s->prev, &s->cam, (double)alpha);
    const PlanetCam3Pose p = planet_cam3_pose(&c, &g);
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) {
        make_town(d);
        Depth3Scene scene;
        make_scene(s, &p, time, &scene);
        draw_world(s, d, r, &scene);
    }
    double x, y;
    if (c.grab.active && c.grab.hit && planet_cam3_project(&p, LENS, c.grab.point, &x, &y)) {
        const Vec2 at = vec2((float)((x + 1.0) * (double)GAME_WIDTH * 0.5), (float)((1.0 - y) * (double)GAME_HEIGHT * 0.5));
        neon_ring(r, at, RING_SIZE, 24, 2.5f, RING);
    }
    draw_hud(s, &c, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_town_camera_bot(const LabTownCamera *s, Input *in, Uint64 tick)
{
    (void)s;
    const int t = (int)(tick % (Uint64)BOT_ROUND);
    const float sec = (float)t / (float)GAME_TICK_RATE;
    in->mouse_seen = true;
    in->mouse_moved = true;
    in->mouse_x = BOT_AIM_X;
    in->mouse_y = BOT_AIM_Y;
    if (sec < 3.0f) {
        in->wheel = BOT_WHEEL;                    /* down toward the roof in the middle */
    } else if (sec < 4.0f) {
        in->mouse_down[INPUT_MOUSE_RIGHT] = true;   /* tilt toward the horizon, turning */
        in->mouse_dx = 1.0f;
        in->mouse_dy = -1.5f;
    } else if (sec < 20.0f) {
        in->axis[AXIS_MOVE_Y] = -0.5f;             /* low across the roofs */
        in->axis[AXIS_LOOK_X] = sec > 12.0f ? 0.25f : 0.0f;
        const float in_grab = sec - 7.0f;          /* a grab, 7 to 8 s */
        if (in_grab >= 0.0f && in_grab < 1.0f) {
            in->mouse_down[INPUT_MOUSE_LEFT] = true;
            in->mouse_y = BOT_AIM_Y + BOT_DRAG_Y * in_grab;
        }
    } else if (sec < 28.0f) {
        in->wheel = -BOT_WHEEL;                    /* back up */
    }
}

/* TOWN CAMERA: the bot comes down to the roofs and flies low across them:
 * the eye passed over buildings and was never less than its clearance
 * above them; the zoom went toward a roof and the grab took a building. */
static void lab_town_camera_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("town_camera"), 1, LAB_TEST_TICKS);
    const LabTownCamera *s = LAB_AS(LabTownCamera, &run.state);
    const PlanetCam3Limits l = limits();
    REQUIRE(g_solids.count > 1000);
    CHECK(s->zooms > 100 && s->grabs >= 1);
    CHECK(s->highest_roof > 5.0);                       /* it flew over buildings */
    CHECK(s->least_clear >= l.clearance - 1.0e-3);      /* and never into one */
    CHECK(s->roof_zooms > 0 && s->roof_grabs > 0);
    CHECK(s->toggles == 0 && run.events_seen == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(town_camera, LabTownCamera, "TOWN CAMERA", "THE MAP CAMERA LOW OVER A TOWN: CLEAR OF THE ROOFS, ZOOM TO A ROOF, GRAB A BUILDING", "world", lab_town_camera_check);
