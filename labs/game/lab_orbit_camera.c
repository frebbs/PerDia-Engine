/* =============================================================================
 * game/lab_orbit_camera.c: the ORBIT CAMERA lab: a camera that turns round a
 * target, over right-handed axes
 *
 * What it shows: render3d/orbitcam3d.h. Three rods of light stand at the
 * origin: x RED, y GREEN, z BLUE, each tipped with a ball and named by a
 * letter on the screen. The axes are RIGHT-HANDED, as a textbook draws
 * them: at yaw 0 and pitch 0, x points right, y up and z towards the viewer,
 * so z = x cross y shows as it does on paper. The engine's own axes are a
 * left-handed set; this camera's basis is the engine's MIRRORED one, which
 * the lit pass draws as given.
 *   LOOK (the arrows, the right stick)  turns the camera round the origin
 *     (a host would give it the mouse's drag; here each tick's LOOK axes
 *     are turned into pixels of drag);
 *   MOVE forward and back (W, S)  zoom in and out (a host's wheel);
 *   FIRE  switches the slow turning by itself on and off.
 * The bot presses FIRE, turns the camera by hand and zooms.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns, nothing
 * from outside the LabTick in start or update. The camera is in the state
 * (an OrbitCam3: a plain value, with last tick's numbers for blending). Its
 * tick reads a HostInput, which a host fills from its window; here the
 * update builds one on the stack, zeroed, and fills only the fields the
 * camera reads: mouse_dx, mouse_dy and wheel. Nothing of it is kept.
 *
 * The draw side: the rods and the origin's ball are glow3d's meshes, made
 * on the labs' lit pass the first time a frame has one and released through
 * lab_gpu_on_release. The letters are 2D text placed where the interface's
 * view of the same camera (render3d/uiview_lit.h) projects the rods' tips;
 * without a GPU the letters are still drawn.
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
#include "core/host.h"
#include "core/math.h"
#include "render/font.h"
#include "render/uiview.h"
#include "render3d/depth3d.h"
#include "render3d/glow3d.h"
#include "render3d/orbitcam3d.h"
#include "render3d/uiview_lit.h"
#include "game/labs_gpu.h"

typedef struct LabOrbitCamera {
    OrbitCam3 cam;   /* the camera: its numbers now and last tick's */
    int       toggles;   /* how many times FIRE switched the turning by itself */
} LabOrbitCamera;

/* Starts the lab: three-quarters over the axes, a few lengths away, still. */
static void lab_orbit_camera_start(LabOrbitCamera *s, Uint64 seed);

/* One tick: LOOK turns the camera, MOVE zooms it, FIRE switches the turning by itself. */
static void lab_orbit_camera_update(LabOrbitCamera *s, const LabTick *t);

/* The three axes through the camera, their letters, then the readout. */
static void lab_orbit_camera_draw(const LabOrbitCamera *s, Renderer *r, float alpha, float time);

/* Presses FIRE, turns by hand and zooms in and out. */
static void lab_orbit_camera_bot(const LabOrbitCamera *s, Input *in, Uint64 tick);

/* The lab's numbers: world units, seconds, radians and pixels. */
static const float START_DISTANCE = 7.0f;
static const float START_YAW      = 0.6f;
static const float START_PITCH    = 0.35f;
static const float DRAG_PIXELS    = 7.0f;     /* LOOK at full push: logical pixels of drag a tick */
static const float ZOOM_NOTCHES   = 0.15f;    /* MOVE at full push: wheel notches a tick */
static const float AXIS_LENGTH    = 2.5f;
static const float ROD_RADIUS     = 0.03f;
static const float TIP_RADIUS     = 0.12f;
static const float VIEW_FOV       = 0.9f;
static const float LETTER_SIZE    = 34.0f;
static const float HUD_X          = 40.0f;
static const float HUD_Y          = 960.0f;
static const float HUD_SIZE       = 22.0f;
static const float HUD_STEP       = 34.0f;

/* Colours: art direction, so they stay in code. */
static const Color AXIS_COLOUR[3] = { { 1.0f, 0.2f, 0.2f, 1.0f }, { 0.25f, 1.0f, 0.3f, 1.0f }, { 0.3f, 0.45f, 1.0f, 1.0f } };
static const char *const AXIS_LETTER[3] = { "X", "Y", "Z" };
static const Color ORIGIN_COLOUR = { 0.8f, 0.8f, 0.8f, 1.0f };
static const Color HUD_TEXT      = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM       = { 0.55f, 0.7f, 0.85f, 1.0f };

/* The tip of axis 'i' (0 x, 1 y, 2 z). */
static Vec3 tip_of(int i)
{
    return vec3(i == 0 ? AXIS_LENGTH : 0.0f, i == 1 ? AXIS_LENGTH : 0.0f, i == 2 ? AXIS_LENGTH : 0.0f);
}

/* ---- The rules ---------------------------------------------------------------------- */

static void lab_orbit_camera_start(LabOrbitCamera *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    orbitcam3_set(&s->cam, vec3(0.0f, 0.0f, 0.0f), START_DISTANCE, START_YAW, START_PITCH);
}

static void lab_orbit_camera_update(LabOrbitCamera *s, const LabTick *t)
{
    const Input *in = t->in;
    if (input_pressed(in, ACTION_FIRE)) {
        s->cam.autorotate = !s->cam.autorotate;
        s->toggles++;
        lab_emit(t, EVT_LAB_PING, s->toggles, (float)GAME_WIDTH * 0.5f);
    }
    HostInput hin;
    SDL_memset(&hin, 0, sizeof hin);   /* a host's window fills this; here, the lab's controls do */
    hin.mouse_dx = in->axis[AXIS_LOOK_X] * DRAG_PIXELS;
    hin.mouse_dy = in->axis[AXIS_LOOK_Y] * DRAG_PIXELS;
    hin.wheel = -in->axis[AXIS_MOVE_Y] * ZOOM_NOTCHES;   /* MOVE_Y is -1 for W: forward, in */
    orbitcam3_tick(&s->cam, &hin, true, true, t->dt);
}

/* ---- The draw side ------------------------------------------------------------------ */

static bool g_made;   /* glow3d's meshes are made on the labs' pass, and released through lab_gpu_on_release */

/* lab_gpu_on_release: the shared meshes go before the pass. */
static void release_meshes(void)
{
    glow3_release();
    g_made = false;
}

/* The scene of the camera 'alpha' of the way through the tick. */
static void make_scene(const LabOrbitCamera *s, Depth3Scene *scene, float alpha, float time)
{
    depth3_scene_default(scene);
    orbitcam3_pose(&s->cam, alpha, &scene->eye, &scene->view);
    scene->fov_x = VIEW_FOV;
    scene->time = time;
    scene->sky = DEPTH3_SKY_SPACE;
    scene->sky_box = 400.0f;
    scene->fog_density = 0.0f;
    scene->ambient = (Color){ 0.2f, 0.22f, 0.28f, 1.0f };
}

static void draw_axes(Depth3 *d, Renderer *r, const Depth3Scene *scene)
{
    if (!glow3_ready(d)) return;
    if (!g_made) {
        g_made = true;
        (void)lab_gpu_on_release(release_meshes);
    }
    if (!depth3_begin(d, r)) return;
    glow3_ball(d, vec3(0.0f, 0.0f, 0.0f), TIP_RADIUS, ORIGIN_COLOUR, 0.0f);
    for (int i = 0; i < 3; i++) {
        glow3_rod(d, vec3(0.0f, 0.0f, 0.0f), tip_of(i), ROD_RADIUS, AXIS_COLOUR[i], 0.5f);
        glow3_ball(d, tip_of(i), TIP_RADIUS, AXIS_COLOUR[i], 0.5f);
    }
    depth3_end(d, r, scene);
}

/* The letters, on the screen where each tip falls (a tip behind the eye gets none). */
static void draw_letters(Renderer *r, const Depth3Scene *scene)
{
    const UiView view = ui_view_from_depth3(scene);
    for (int i = 0; i < 3; i++) {
        Vec2 at;
        const Vec3 tip = tip_of(i);
        if (!ui_view_project(&view, dvec3((double)tip.x * 1.12, (double)tip.y * 1.12, (double)tip.z * 1.12), &at, NULL)) continue;
        lab_text(r, AXIS_LETTER[i], vec2(at.x, at.y - LETTER_SIZE * 0.5f), LETTER_SIZE, FONT_ALIGN_CENTER, AXIS_COLOUR[i]);
    }
}

static void lab_orbit_camera_draw(const LabOrbitCamera *s, Renderer *r, float alpha, float time)
{
    Depth3Scene scene;
    make_scene(s, &scene, alpha, time);
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_axes(d, r, &scene);
    draw_letters(r, &scene);     /* after depth3_end: the 3D picture is under it */
    char line[160];   /* snprintf never writes past 'sizeof line' bytes */
    snprintf(line, sizeof line, "YAW %.0f   PITCH %.0f   DISTANCE %.1f   TURNING BY ITSELF: %s%s", s->cam.yaw * 180.0f / SDL_PI_F,
             s->cam.pitch * 180.0f / SDL_PI_F, s->cam.distance, s->cam.autorotate ? "ON" : "OFF", d != NULL ? "" : "   NO LIT PASS HERE (NO GPU)");
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "ARROWS: TURN   W, S: ZOOM   FIRE: AUTO TURN   X RED   Y GREEN   Z BLUE: RIGHT-HANDED",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_orbit_camera_bot(const LabOrbitCamera *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 900;   /* a lap of fifteen seconds */
    in->down[ACTION_FIRE] = t >= 60 && t < 63;
    in->axis[AXIS_LOOK_X] = (t >= 200 && t < 320) ? 1.0f : 0.0f;
    in->axis[AXIS_LOOK_Y] = (t >= 320 && t < 380) ? -0.6f : 0.0f;
    in->axis[AXIS_MOVE_Y] = (t >= 450 && t < 540) ? -1.0f : (t >= 600 && t < 690) ? 1.0f : 0.0f;   /* in, then out */
}

/* ORBIT CAMERA: the bot's press, turns and zoom changed the camera; and its zero
 * pose looks along -z (from +z towards the target), x to the right and y up. */
static void lab_orbit_camera_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("orbit_camera"), 1, LAB_TEST_TICKS);
    const LabOrbitCamera *s = LAB_AS(LabOrbitCamera, &run.state);
    CHECK(s->toggles == 1 && s->cam.autorotate);
    CHECK(s->cam.yaw > START_YAW + 0.5f && s->cam.pitch != START_PITCH && s->cam.distance != START_DISTANCE);
    const Basis3 b = orbitcam3_basis(0.0f, 0.0f);
    CHECK(SDL_fabsf(b.forward.x) < 1e-5f && SDL_fabsf(b.forward.y) < 1e-5f && SDL_fabsf(b.forward.z + 1.0f) < 1e-5f);   /* forward is -z */
    CHECK(SDL_fabsf(b.up.y - 1.0f) < 1e-5f && SDL_fabsf(b.right.x - 1.0f) < 1e-5f);   /* y up, x to the right: z is towards the viewer */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(orbit_camera, LabOrbitCamera, "ORBIT CAMERA", "A CAMERA TURNING ROUND THE ORIGIN OVER RIGHT-HANDED AXES. FIRE: TURN BY ITSELF", "lit", lab_orbit_camera_check);
