/* =============================================================================
 * game/lab_ball_camera.c: the BALL CAMERA lab: a camera that flies over a ball
 *
 * What it shows: render3d/ballcam3d.h, the surface camera. A big lit ball (a
 * star, a planet seen close) wears a few lines of latitude and longitude and
 * five glowing MARKERS on its surface. The camera is placed by where it is
 * over the ball (the point under the eye, the way it faces, its height in
 * radii, its tilt), so the eye can never go under the surface. The controls:
 *   MOVE (W A S D, the left stick)  SLIDE over the surface, as in a map;
 *   LOOK (the arrows, the right stick)  turn round the upright and tilt
 *     between straight down and the horizon;
 *   ALT (held) or the wheel  zooms in (the height eases to its goal);
 *   FIRE  FLIES to the next marker: a smooth flight that rises over a long
 *     way and ends with the marker in the middle of the picture. Any move
 *     during a flight ends it where it had got to.
 * The bot flies to a marker, turns, flies on, zooms in.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns, nothing
 * from outside the LabTick in start or update. The camera is in the state (a
 * BallCam3: a plain value, with the pose of the last tick for blending).
 *
 * THE DRAW SIDE. The camera works in the ball's own frame, in radii; the draw
 * scales it to the world (the ball's radius, BALL_RADIUS) and hands the
 * lit pass the eye and the basis of ballcam3_view. That basis is the engine's
 * MIRRORED one, as the orbit camera's (render3d/orbitcam3d.h), which the lit
 * pass draws as given. The ball and the markers are glow3d's meshes, made on
 * the labs' lit pass the first time a frame has one and released through
 * lab_gpu_on_release. Without a GPU only the 2D text is drawn.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/math.h"
#include "render/font.h"
#include "render3d/ballcam3d.h"
#include "render3d/depth3d.h"
#include "render3d/dvec3.h"
#include "render3d/glow3d.h"
#include "game/labs_gpu.h"

enum { MARKERS = 5 };

typedef struct LabBallCamera {
    BallCam3 cam;      /* the camera: this tick's pose, the last tick's, the flight under way */
    int      target;   /* the marker the last flight went to */
    int      flights;  /* flights begun with FIRE */
} LabBallCamera;

/* Starts the lab: the whole ball in view from far, looking down at the first marker. */
static void lab_ball_camera_start(LabBallCamera *s, Uint64 seed);

/* One tick: FIRE flies to the next marker; else MOVE slides, LOOK turns and tilts, ALT zooms in. */
static void lab_ball_camera_update(LabBallCamera *s, const LabTick *t);

/* The ball, its lines and its markers through the camera, then the readout. */
static void lab_ball_camera_draw(const LabBallCamera *s, Renderer *r, float alpha, float time);

/* Flies to a marker, turns and tilts, flies on, zooms in: a lap of ten seconds. */
static void lab_ball_camera_bot(const LabBallCamera *s, Input *in, Uint64 tick);

/* The lab's numbers: radii of the ball for the camera, world units for the draw, seconds. */
static const float  BALL_RADIUS   = 2.0f;     /* the world's size of one radius */
static const double LOWEST        = 0.05;     /* the camera's least height, radii */
static const double HIGHEST       = 12.0;
static const double START_HEIGHT  = 3.0;
static const double START_TILT    = 0.0;
static const double FLIGHT_HEIGHT = 0.5;      /* the height a flight ends at */
static const double FLIGHT_TILT   = 0.5;      /* ... and its tilt: a little toward the horizon, so the marker is ahead */
static const double TURN_PIXELS   = 260.0;    /* the LOOK keys: logical pixels of drag a second */
static const double ZOOM_NOTCHES  = 8.0;      /* ALT held: wheel notches a second */
static const float  VIEW_FOV      = 1.0f;
static const float  NEAR          = 0.01f;
static const float  MARKER_SIZE   = 0.05f;
static const float  LINE_WIDTH    = 0.004f;
static const float  LINE_LIFT     = 1.02f;    /* the lines and markers float this far over the ball: its faces are flat */
static const float  HUD_X         = 40.0f;
static const float  HUD_Y         = 960.0f;
static const float  HUD_SIZE      = 22.0f;
static const float  HUD_STEP      = 34.0f;
enum { PARALLELS = 5, MERIDIANS = 8, LINE_SEGS = 32 };

/* The markers' places on the ball, as longitude and latitude (radians). Never at a pole: the heading is "north" there. */
static const float MARKER_LON[MARKERS] = { 0.0f, 1.3f, 2.6f, 4.0f, 5.2f };
static const float MARKER_LAT[MARKERS] = { 0.2f, -0.5f, 0.6f, -0.1f, 0.9f };

/* Colours: art direction, so they stay in code. */
static const Color BALL_COLOUR   = { 0.35f, 0.4f, 0.5f, 1.0f };
static const Color LINE_COLOUR   = { 0.5f, 0.65f, 0.9f, 1.0f };
static const Color MARKER_COLOUR = { 3.0f, 1.8f, 0.4f, 1.0f };
static const Color HUD_TEXT      = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM       = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The pure parts ----------------------------------------------------------------- */

/* A point of the ball's surface (unit) at 'lon' round the y axis and 'lat' north of the equator. */
static DVec3 surface_at(double lon, double lat)
{
    return dvec3(SDL_cos(lat) * SDL_sin(lon), SDL_sin(lat), SDL_cos(lat) * SDL_cos(lon));
}

static DVec3 marker_at(int i)
{
    return surface_at((double)MARKER_LON[i], (double)MARKER_LAT[i]);
}

/* The pose a flight to marker 'i' ends in: over it, its middle in the picture, north up. */
static BallCam3Pose pose_over(int i)
{
    return ballcam3_looking_at(marker_at(i), dvec3(0.0, 1.0, 0.0), FLIGHT_HEIGHT, FLIGHT_TILT);
}

/* ---- The rules ---------------------------------------------------------------------- */

static void lab_ball_camera_start(LabBallCamera *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    const BallCam3Pose first = ballcam3_looking_at(marker_at(0), dvec3(0.0, 1.0, 0.0), START_HEIGHT, START_TILT);
    ballcam3_init(&s->cam, &first, LOWEST, HIGHEST);
    s->target = 0;
}

static void lab_ball_camera_update(LabBallCamera *s, const LabTick *t)
{
    const Input *in = t->in;
    const double dt = (double)t->dt;
    if (input_pressed(in, ACTION_FIRE)) {
        s->target = (s->target + 1) % MARKERS;
        const BallCam3Pose to = pose_over(s->target);
        ballcam3_go(&s->cam, &to);
        s->flights++;
        lab_emit(t, EVT_LAB_PING, s->flights, (float)GAME_WIDTH * 0.5f);
    }
    BallCam3Input moves = { .pixel_angle = (double)VIEW_FOV / (double)GAME_WIDTH };
    moves.move_x = (double)in->axis[AXIS_MOVE_X];
    moves.move_y = -(double)in->axis[AXIS_MOVE_Y];   /* MOVE_Y is -1 for W: forward */
    moves.turn_x = (double)in->axis[AXIS_LOOK_X] * TURN_PIXELS * dt;
    moves.turn_y = (double)in->axis[AXIS_LOOK_Y] * TURN_PIXELS * dt;
    moves.wheel = (double)in->wheel + (input_down(in, ACTION_ALT) ? ZOOM_NOTCHES * dt : 0.0);
    ballcam3_tick(&s->cam, &moves, dt);
}

/* ---- The draw side ------------------------------------------------------------------ */

static bool g_made;   /* glow3d's meshes are made on the labs' pass, and released through lab_gpu_on_release */

/* lab_gpu_on_release: the shared meshes go before the pass. */
static void release_meshes(void)
{
    glow3_release();
    g_made = false;
}

static Vec3 on_ball(DVec3 unit, float lift)
{
    return vec3((float)unit.x * BALL_RADIUS * lift, (float)unit.y * BALL_RADIUS * lift, (float)unit.z * BALL_RADIUS * lift);
}

/* The lines of latitude and longitude, lifted off the ball. */
static void draw_lines(Depth3 *d)
{
    for (int p = 1; p <= PARALLELS; p++) {
        const double lat = -SDL_PI_D * 0.5 + SDL_PI_D * (double)p / (double)(PARALLELS + 1);
        for (int k = 0; k < LINE_SEGS; k++) {
            const double a = 2.0 * SDL_PI_D * (double)k / (double)LINE_SEGS, b = 2.0 * SDL_PI_D * (double)(k + 1) / (double)LINE_SEGS;
            glow3_line(d, on_ball(surface_at(a, lat), LINE_LIFT), on_ball(surface_at(b, lat), LINE_LIFT), LINE_WIDTH, LINE_COLOUR);
        }
    }
    for (int m = 0; m < MERIDIANS; m++) {
        const double lon = 2.0 * SDL_PI_D * (double)m / (double)MERIDIANS;
        for (int k = 0; k < LINE_SEGS; k++) {
            const double a = -SDL_PI_D * 0.5 + SDL_PI_D * (double)k / (double)LINE_SEGS, b = -SDL_PI_D * 0.5 + SDL_PI_D * (double)(k + 1) / (double)LINE_SEGS;
            glow3_line(d, on_ball(surface_at(lon, a), LINE_LIFT), on_ball(surface_at(lon, b), LINE_LIFT), LINE_WIDTH, LINE_COLOUR);
        }
    }
}

/* The scene of the camera 'pose': the eye and the mirrored basis of ballcam3_view, scaled to the world. */
static void make_scene(Depth3Scene *scene, const BallCam3Pose *pose, float time)
{
    BallCam3View v;
    ballcam3_view(pose, &v);
    depth3_scene_default(scene);
    scene->eye = vec3((float)v.eye.x * BALL_RADIUS, (float)v.eye.y * BALL_RADIUS, (float)v.eye.z * BALL_RADIUS);
    scene->view = (Basis3){ dvec3_to_vec3(v.right), dvec3_to_vec3(v.up), dvec3_to_vec3(v.forward) };
    scene->fov_x = VIEW_FOV;
    scene->near = NEAR;
    scene->time = time;
    scene->sky = DEPTH3_SKY_SPACE;
    scene->sky_box = 400.0f;
    scene->fog_density = 0.0f;
    scene->sun_dir = vec3(0.5f, 0.6f, 0.6f);
    scene->sun = (Color){ 1.0f, 0.95f, 0.85f, 1.0f };
    scene->ambient = (Color){ 0.12f, 0.13f, 0.17f, 1.0f };
}

static void draw_world(const BallCam3Pose *pose, Depth3 *d, Renderer *r, float time)
{
    if (!glow3_ready(d)) return;
    if (!g_made) {
        g_made = true;
        (void)lab_gpu_on_release(release_meshes);
    }
    if (!depth3_begin(d, r)) return;
    glow3_ball(d, vec3(0.0f, 0.0f, 0.0f), BALL_RADIUS, BALL_COLOUR, 0.0f);
    draw_lines(d);
    for (int i = 0; i < MARKERS; i++) glow3_point(d, on_ball(marker_at(i), LINE_LIFT), MARKER_SIZE, MARKER_COLOUR);
    Depth3Scene scene;
    make_scene(&scene, pose, time);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabBallCamera *s, const BallCam3Pose *pose, Renderer *r, bool drawn)
{
    char line[160];   /* snprintf never writes past 'sizeof line' bytes */
    DVec3 at = pose->ground;
    double distance = pose->height;
    const bool on = ballcam3_look_point(pose, &at, &distance);
    snprintf(line, sizeof line, "HEIGHT %.2f RADII   TILT %.0f   %s   MARKER %d%s", pose->height, pose->tilt * 180.0 / SDL_PI_D,
             s->cam.flying ? "FLYING" : (on ? "LOOKING AT THE SURFACE" : "LOOKING PAST THE BALL"), s->target + 1,
             drawn ? "" : "   NO LIT PASS HERE (NO GPU)");
    float y = HUD_Y;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    lab_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    lab_text(r, "FIRE: FLY TO THE NEXT MARKER   W A S D: SLIDE   ARROWS: TURN AND TILT   ALT: ZOOM IN   WHEEL: ZOOM",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_ball_camera_draw(const LabBallCamera *s, Renderer *r, float alpha, float time)
{
    BallCam3Pose pose;
    ballcam3_pose(&s->cam, (double)alpha, &pose);
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(&pose, d, r, time);
    draw_hud(s, &pose, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_ball_camera_bot(const LabBallCamera *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 600;   /* a lap of ten seconds */
    in->down[ACTION_FIRE] = t < 3 || (t >= 300 && t < 303);   /* fly, then fly on */
    in->axis[AXIS_LOOK_X] = (t >= 200 && t < 260) ? 1.0f : 0.0f;    /* turn ... */
    in->axis[AXIS_LOOK_Y] = (t >= 230 && t < 260) ? -1.0f : 0.0f;   /* ... and tilt toward the horizon */
    in->axis[AXIS_MOVE_X] = (t >= 520 && t < 560) ? 1.0f : 0.0f;    /* slide */
    in->down[ACTION_ALT] = t >= 560 && t < 600;                     /* zoom in */
}

/* Flies the camera in 'cam' to marker 'i' and runs the flight out. */
static void fly_to(BallCam3 *cam, int i)
{
    const BallCam3Pose to = pose_over(i);
    ballcam3_go(cam, &to);
    for (int k = 0; k < 600 && cam->flying; k++) ballcam3_tick(cam, NULL, (double)GAME_TICK_DT);
}

/* BALL CAMERA: the bot's flights and moves leave the eye above the surface; after
 * a flight to each marker the eye is above the surface and the middle of the picture falls on the marker. */
static void lab_ball_camera_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("ball_camera"), 1, LAB_TEST_TICKS);
    const LabBallCamera *s = LAB_AS(LabBallCamera, &run.state);
    CHECK(s->flights == 2 && s->cam.now.height >= LOWEST && s->cam.now.height > 0.0);
    BallCam3View v;
    ballcam3_view(&s->cam.now, &v);
    CHECK(dvec3_length(v.eye) > 1.0);   /* outside the ball */

    LabBallCamera fresh;
    SDL_memset(&fresh, 0, sizeof fresh);
    lab_ball_camera_start(&fresh, 1);
    for (int i = 1; i <= MARKERS; i++) {
        fly_to(&fresh.cam, i % MARKERS);
        DVec3 at;
        double distance = 0.0;
        CHECK(!fresh.cam.flying && fresh.cam.now.height > 0.0);
        ballcam3_view(&fresh.cam.now, &v);
        CHECK(dvec3_length(v.eye) > 1.0);   /* the eye is above the surface */
        CHECK(ballcam3_look_point(&fresh.cam.now, &at, &distance) && dvec3_distance(at, marker_at(i % MARKERS)) < 1e-6);
    }
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(ball_camera, LabBallCamera, "BALL CAMERA", "A CAMERA THAT FLIES OVER A BALL, NEVER UNDER IT. FIRE: FLY TO A MARKER  ALT: ZOOM", "lit", lab_ball_camera_check);
