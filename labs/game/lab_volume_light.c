/* =============================================================================
 * game/lab_volume_light.c: the VOLUME LIGHT lab: morning mist with light
 * shafts, a lit drop, and an orbital written by a compute shader each frame
 *
 * The lab of render3d/depth3d_volume.h's lit media, colour ramps and
 * marching at a lower resolution. Three volumes stand in one lit room:
 *   - MIST: a MEDIUM filling the yard (thick near the ground, thinning
 *     upwards, a little uneven), lit by a low sun behind a WALL with a
 *     window: the wall's shadow map cuts the sunlight in the mist into
 *     LIGHT SHAFTS. The mist's own shadow comes from its light texture.
 *     Seen towards the sun the shafts glow (forward scattering, phase g > 0).
 *   - A DROP: a ball of bluish medium with a warm LAMP inside it: the lamp's
 *     light falls off as 1 / r^2 and is dimmed by the drop's own stuff.
 *   - AN ORBITAL: hydrogen's 2p, turning, its density with its sign written
 *     by a compute shader every frame (labs/shaders/lab_volume_light_orbital.comp)
 *     as one number a texel; a COLOUR RAMP makes it blue where the
 *     wavefunction is positive, orange where negative, clear between.
 *
 * FIRE: the mist's phase g (0, 0.5, 0.8, -0.3). ALT: how many pixels are
 * marched (one in 2 x 2, one in 4 x 4, every one, none: the volumes off,
 * to see what they cost with PERDIA_PERF_GPU=1). MOVE left and right:
 * circle; up and down: nearer and farther.
 *
 * Two parts: the RULES (start, update: the camera, the two choices; pure)
 * and the DRAW (the wall, the floor, the three volumes; the textures made
 * by the first frame with a GPU, released through lab_gpu_on_release). The
 * texels come from mist_texel and drop_texel, plain arithmetic the
 * self-check reads too.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/snap.h"                 /* snap_view_is: named cameras for pictures */
#include "render/font.h"
#include "render/gpu_compute.h"
#include "render3d/depth3d_volume.h"
#include "render3d/orient3d.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

typedef struct LabVolumeLight {
    float angle, prev_angle;   /* the camera's place round the yard, radians (prev_: last tick's) */
    float dist, prev_dist;     /* its distance from the middle, metres */
    int   phase;               /* which of PHASES the mist's g is */
    int   scale;               /* which of SCALES the volumes are marched at */
    int   switches;            /* how many times FIRE or ALT changed something (the tests read it) */
    float least_dist;          /* the nearest the camera has been */
} LabVolumeLight;

static void lab_volume_light_start(LabVolumeLight *s, Uint64 seed);
static void lab_volume_light_update(LabVolumeLight *s, const LabTick *t);
static void lab_volume_light_draw(const LabVolumeLight *s, Renderer *r, float alpha, float time);
static void lab_volume_light_bot(const LabVolumeLight *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians, per metre. */
enum { MIST_W = 64, MIST_H = 32, MIST_D = 64, DROP_SIDE = 32, ORBITAL_SIDE = 64, THREADS = 4 };
static const Vec3  TARGET       = { 0.0f, 2.0f, -2.0f };   /* what the camera circles */
static const Vec3  MIST_AT      = { 0.0f, 3.0f, -2.0f };
static const Vec3  MIST_HALF    = { 9.0f, 3.0f, 7.0f };
static const float MIST_SIGMA   = 0.30f;   /* extinction at the ground, per metre (a morning mist: ~10 m seen) */
static const float MIST_HEIGHT  = 2.2f;    /* it thins by e every this many metres up */
static const float MIST_ALBEDO  = 0.95f;   /* water droplets: nearly all scattered */
static const Vec3  DROP_AT      = { -4.0f, 1.2f, -4.5f };
static const float DROP_HALF    = 1.0f;
static const float DROP_SIGMA   = 2.2f;    /* per metre inside it */
static const Color DROP_ALBEDO  = { 0.55f, 0.80f, 0.95f, 1.0f };
static const Color DROP_LAMP    = { 0.9f, 0.6f, 0.3f, 1.0f };   /* what a white face 1 m from it shows */
static const Vec3  ORBITAL_AT   = { 4.0f, 2.0f, -3.5f };
static const float ORBITAL_HALF = 1.5f;
static const float ORBITAL_REACH = 12.0f;  /* Bohr radii from its middle to a face */
static const float ORBITAL_TURN = 0.6f;    /* radians a second */
static const float ORBITAL_GLOW = 2.4f;
static const float ORBITAL_EXT  = 2.5f;    /* per metre at the densest */
static const Vec3  WALL_AT      = { 0.0f, 6.0f, 4.0f };
static const Vec3  WALL_HALF    = { 16.0f, 6.0f, 0.2f };   /* tall and wide: its shadow covers all the mist in front of it */
static const Vec3  WINDOW_HALF  = { 1.0f, 1.2f, 0.0f };   /* the opening, round (0, 2.8) of the wall */
static const float WINDOW_Y     = 2.8f;
static const Vec3  SUN_DIR      = { 0.25f, 0.42f, 1.0f };  /* towards the sun: low, behind the wall */
static const float EYE_HEIGHT   = 2.4f;
static const float DIST_START   = 11.0f, DIST_MIN = 3.0f, DIST_MAX = 16.0f, DIST_RATE = 3.0f;
static const float ORBIT_RATE   = 0.06f, TURN_RATE = 0.8f;
static const float FLOOR_HALF   = 30.0f;
#define PHASE_COUNT 4
static const float PHASES[PHASE_COUNT] = { 0.0f, 0.5f, 0.8f, -0.3f };
#define SCALE_COUNT 4
static const int   SCALES[SCALE_COUNT] = { 2, 4, 1, 0 };   /* starts at one in 2 x 2; 0: no volumes (to see what they cost) */
static const float HUD_X = 40.0f, HUD_Y = 930.0f, HUD_SIZE = 20.0f, HUD_STEP = 34.0f;

/* Colours: art direction, so they stay in code. */
static const Color FLOOR_COLOR = { 0.32f, 0.33f, 0.30f, 1.0f };
static const Color WALL_COLOR  = { 0.55f, 0.50f, 0.44f, 1.0f };
static const Color POSITIVE    = { 0.30f, 0.60f, 1.70f, 1.0f };   /* blue: psi > 0 */
static const Color NEGATIVE    = { 1.80f, 0.70f, 0.15f, 1.0f };   /* orange: psi < 0 */
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_volume_light_start(LabVolumeLight *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->dist = s->prev_dist = s->least_dist = DIST_START;
    s->phase = 2;   /* g = 0.8: water droplets scatter mostly forwards */
}

static void lab_volume_light_update(LabVolumeLight *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_angle = s->angle;
    s->prev_dist = s->dist;
    s->angle += (ORBIT_RATE + in->axis[AXIS_MOVE_X] * TURN_RATE) * t->dt;
    s->dist = SDL_clamp(s->dist + in->axis[AXIS_MOVE_Y] * DIST_RATE * t->dt, DIST_MIN, DIST_MAX);
    s->least_dist = SDL_min(s->least_dist, s->dist);
    if (input_pressed(in, ACTION_FIRE)) {
        s->phase = (s->phase + 1) % PHASE_COUNT;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->phase, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->scale = (s->scale + 1) % SCALE_COUNT;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->scale + PHASE_COUNT, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The texels (pure: the self-check reads them too) ------------------------ */

/* A smooth value 0..1 from three sines: the mist a little uneven. */
static float lumps(float x, float y, float z)
{
    const float v = SDL_sinf(x * 0.9f + SDL_sinf(z * 0.7f) * 1.3f) * SDL_sinf(z * 0.8f + y * 1.1f) +
                    0.5f * SDL_sinf(x * 2.1f - z * 1.7f + y * 0.6f);
    return SDL_clamp(0.5f + 0.35f * v, 0.0f, 1.0f);
}

/* Mist texel (i, j, k): rgb the albedo, a the extinction: thick at the ground, e-fold every MIST_HEIGHT up. */
static void mist_texel(int i, int j, int k, float out[4])
{
    const float x = (((float)i + 0.5f) / (float)MIST_W * 2.0f - 1.0f) * MIST_HALF.x;
    const float y = ((float)j + 0.5f) / (float)MIST_H * 2.0f * MIST_HALF.y;   /* metres above the box's floor (the ground) */
    const float z = (((float)k + 0.5f) / (float)MIST_D * 2.0f - 1.0f) * MIST_HALF.z;
    out[0] = out[1] = out[2] = MIST_ALBEDO;
    out[3] = MIST_SIGMA * SDL_expf(-y / MIST_HEIGHT) * (0.55f + 0.9f * lumps(x, y, z));
}

/* Drop texel (i, j, k): a ball of radius 0.85 of the box, its edge a texel or two soft. */
static void drop_texel(int i, int j, int k, float out[4])
{
    const float x = ((float)i + 0.5f) / (float)DROP_SIDE * 2.0f - 1.0f;
    const float y = ((float)j + 0.5f) / (float)DROP_SIDE * 2.0f - 1.0f;
    const float z = ((float)k + 0.5f) / (float)DROP_SIDE * 2.0f - 1.0f;
    const float r = SDL_sqrtf(x * x + y * y + z * z);
    const float inside = SDL_clamp((0.85f - r) * (float)DROP_SIDE * 0.25f + 0.5f, 0.0f, 1.0f);
    out[0] = DROP_ALBEDO.r;
    out[1] = DROP_ALBEDO.g;
    out[2] = DROP_ALBEDO.b;
    out[3] = DROP_SIGMA * inside;
}

/* ---- The draw side: textures ------------------------------------------------ */

static struct {
    bool            made, failed;
    Depth3         *pass;       /* BORROWED: the pass the textures were made on */
    SDL_GPUDevice  *gpu;        /* BORROWED */
    SDL_GPUTexture *mist, *drop, *orbital;   /* OWNED */
    GpuCompute      fill;       /* OWNED: writes the orbital */
} g;

static void release_textures(void)
{
    if (g.pass != NULL) {
        depth3_volume_texture_release(g.pass, g.mist);
        depth3_volume_texture_release(g.pass, g.drop);
        depth3_volume_texture_release(g.pass, g.orbital);
    }
    if (g.gpu != NULL) gpu_compute_release(&g.fill, g.gpu);
    SDL_zero(g);
}

/* Fills a w x h x depth texture from 'texel' through a block allocated for the copy. */
static bool upload(Depth3 *d, SDL_GPUTexture *t, int w, int h, int depth, void (*texel)(int, int, int, float *))
{
    float *rgba = SDL_malloc((size_t)w * (size_t)h * (size_t)depth * 4 * sizeof *rgba);   /* MBs: not the stack */
    if (t == NULL || rgba == NULL) {
        SDL_free(rgba);
        return false;
    }
    for (int k = 0; k < depth; k++) {
        for (int j = 0; j < h; j++) {
            for (int i = 0; i < w; i++) texel(i, j, k, &rgba[4 * ((size_t)i + (size_t)w * ((size_t)j + (size_t)h * (size_t)k))]);
        }
    }
    const bool ok = depth3_volume_upload(d, t, (Uint32)w, (Uint32)h, (Uint32)depth, rgba);
    SDL_free(rgba);
    return ok;
}

static bool make_textures(Depth3 *d, SDL_GPUDevice *gpu)
{
    if (g.made || g.failed) return g.made;
    g.pass = d;
    g.gpu = gpu;
    (void)lab_gpu_on_release(release_textures);
    const GpuComputeDesc fill = { .readwrite_textures = 1, .uniform_buffers = 1,
                                  .threads_x = THREADS, .threads_y = THREADS, .threads_z = THREADS };
    g.mist = depth3_volume_texture_create(d, MIST_W, MIST_H, MIST_D);
    g.drop = depth3_volume_texture_create(d, DROP_SIDE, DROP_SIDE, DROP_SIDE);
    g.orbital = depth3_volume_texture_create(d, ORBITAL_SIDE, ORBITAL_SIDE, ORBITAL_SIDE);
    g.made = upload(d, g.mist, MIST_W, MIST_H, MIST_D, mist_texel) && upload(d, g.drop, DROP_SIDE, DROP_SIDE, DROP_SIDE, drop_texel) &&
             g.orbital != NULL && gpu_compute_load(&g.fill, gpu, "lab_volume_light_orbital.comp.spv", &fill, "lab.volume_light");
    if (!g.made) {
        SDL_Log("lab volume light: the volumes could not be made; the room is drawn without them");
        release_textures();
        g.failed = true;
    }
    return g.made;
}

/* The orbital written for this frame, on the frame's commands (before the lit pass's render passes). */
static void write_orbital(Renderer *r, float time)
{
    const float params[4] = { time * ORBITAL_TURN, ORBITAL_REACH, 0.0f, 0.0f };   /* a vec4: std140's unit */
    SDL_GPUTexture *written[1] = { g.orbital };
    const GpuComputeBinds binds = { .readwrite_textures = written, .uniforms = { params }, .uniform_sizes = { sizeof params } };
    const Uint32 groups = gpu_compute_groups(ORBITAL_SIDE, THREADS);
    (void)gpu_compute_dispatch(renderer_frame_commands(r), &g.fill, &binds, groups, groups, groups);
}

/* ---- The draw side: the world ------------------------------------------------- */

/* The three volumes this frame (the textures NULL on a pass with no GPU: a collecting pass keeps them all the same). */
static void volumes(const LabVolumeLight *s, Depth3Volume out[3])
{
    const Basis3 still = basis3_from_yaw_pitch_roll(0.0f, 0.0f, 0.0f);
    const int scale = SCALES[s->scale];
    out[0] = (Depth3Volume){
        .centre = MIST_AT, .axes = still, .half = MIST_HALF, .texture = g.mist, .brightness = 1.0f, .density = 1.0f,
        .steps = 160, .kind = DEPTH3_VOLUME_MEDIUM, .phase_g = PHASES[s->phase], .sun = 1.0f, .ambient = 1.0f, .scale = scale,
    };
    out[1] = (Depth3Volume){
        .centre = DROP_AT, .axes = still, .half = vec3(DROP_HALF, DROP_HALF, DROP_HALF), .texture = g.drop,
        .brightness = 1.0f, .density = 1.0f, .steps = 96, .kind = DEPTH3_VOLUME_MEDIUM, .phase_g = 0.3f, .sun = 1.0f,
        .ambient = 1.0f, .no_shafts = false, .light_side = 32, .scale = scale,
        .lamps = { { .at = DROP_AT, .color = DROP_LAMP, .radius = 0.1f } },
    };
    Depth3Volume orbital = {
        .centre = ORBITAL_AT, .axes = basis3_from_yaw_pitch_roll(0.0f, 0.35f, 0.0f),
        .half = vec3(ORBITAL_HALF, ORBITAL_HALF, ORBITAL_HALF), .texture = g.orbital, .brightness = ORBITAL_GLOW,
        .density = 1.0f, .steps = 128, .kind = DEPTH3_VOLUME_GLOW, .scale = scale,
    };
    /* The ramp: the signed density -1..1 into orange, clear, blue; extinction growing with it. */
    orbital.ramp.count = 3;
    orbital.ramp.at[0] = -1.0f; orbital.ramp.color[0] = (Color){ NEGATIVE.r, NEGATIVE.g, NEGATIVE.b, ORBITAL_EXT };
    orbital.ramp.at[1] = 0.0f;  orbital.ramp.color[1] = (Color){ 0.0f, 0.0f, 0.0f, 0.0f };
    orbital.ramp.at[2] = 1.0f;  orbital.ramp.color[2] = (Color){ POSITIVE.r, POSITIVE.g, POSITIVE.b, ORBITAL_EXT };
    out[2] = orbital;
}

/* The wall round its window: four boxes. */
static void draw_wall(Depth3 *d)
{
    const Frame3 world = frame3_yaw(vec3(0, 0, 0), 0.0f);
    const Paint paint = { WALL_COLOR, 0.0f };
    const float bottom = WINDOW_Y - WINDOW_HALF.y, top = WINDOW_Y + WINDOW_HALF.y, wall_top = WALL_AT.y + WALL_HALF.y;
    const float side = (WALL_HALF.x - WINDOW_HALF.x) * 0.5f;
    shape_box_in(d, &world, vec3(-WINDOW_HALF.x - side, WALL_AT.y, WALL_AT.z), vec3(side, WALL_HALF.y, WALL_HALF.z), paint);
    shape_box_in(d, &world, vec3(WINDOW_HALF.x + side, WALL_AT.y, WALL_AT.z), vec3(side, WALL_HALF.y, WALL_HALF.z), paint);
    shape_box_in(d, &world, vec3(0.0f, bottom * 0.5f, WALL_AT.z), vec3(WINDOW_HALF.x, bottom * 0.5f, WALL_HALF.z), paint);
    shape_box_in(d, &world, vec3(0.0f, (top + wall_top) * 0.5f, WALL_AT.z), vec3(WINDOW_HALF.x, (wall_top - top) * 0.5f, WALL_HALF.z), paint);
}

static void draw_world(const LabVolumeLight *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const float angle = s->prev_angle + (s->angle - s->prev_angle) * alpha;
    const float dist = s->prev_dist + (s->dist - s->prev_dist) * alpha;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const Vec3 eye = vec3(TARGET.x + SDL_sinf(angle) * dist, EYE_HEIGHT, TARGET.z - SDL_cosf(angle) * dist);
    depth3_look_at(&scene, eye, TARGET, vec3(0, 1, 0));
    if (snap_view_is("shafts")) depth3_look_at(&scene, vec3(1.5f, 1.8f, -8.0f), vec3(0.0f, 2.6f, 4.0f), vec3(0, 1, 0));
    if (snap_view_is("drop")) depth3_look_at(&scene, vec3(-4.0f, 1.6f, -8.5f), DROP_AT, vec3(0, 1, 0));
    scene.time = time;
    scene.fog_density = 0.0f;
    scene.sun_dir = SUN_DIR;
    scene.sun = (Color){ 1.30f, 1.10f, 0.85f, 1.0f };
    scene.ambient = (Color){ 0.07f, 0.08f, 0.10f, 1.0f };
    const float h = FLOOR_HALF;
    const Vec3 floor[4] = { vec3(-h, 0, -h), vec3(h, 0, -h), vec3(h, 0, h), vec3(-h, 0, h) };
    depth3_polygon(d, floor, 4, vec3(0, 1, 0), FLOOR_COLOR, 0.0f, DEPTH3_PATTERN_GRATING);
    draw_wall(d);
    Depth3Volume list[3];
    volumes(s, list);
    for (int i = 0; i < 3 && SCALES[s->scale] > 0; i++) (void)depth3_volume(d, &list[i]);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabVolumeLight *s, Renderer *r, const Depth3 *d)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    char first[160];   /* SDL_snprintf never writes past its size */
    if (d == NULL) {
        SDL_snprintf(first, sizeof first, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    } else {
        const int sc = SCALES[s->scale];
        SDL_snprintf(first, sizeof first, "MIST PHASE G %.1f   MARCHED: %s", (double)PHASES[s->phase],
                     sc == 0 ? "NOTHING (VOLUMES OFF)" : sc == 1 ? "EVERY PIXEL" : sc == 2 ? "ONE PIXEL IN 2X2" : "ONE PIXEL IN 4X4");
    }
    lab_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "FIRE: PHASE   ALT: RESOLUTION   LEFT/RIGHT: CIRCLE   UP/DOWN: NEARER / FARTHER",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_volume_light_draw(const LabVolumeLight *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) {
        if (make_textures(d, renderer_gpu(r))) write_orbital(r, time);   /* before depth3_begin: the frame's commands */
        draw_world(s, d, r, alpha, time);
    }
    draw_hud(s, r, d);
}

static void lab_volume_light_bot(const LabVolumeLight *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 1800;   /* every 30 s: */
    in->axis[AXIS_MOVE_X] = (t >= 300 && t < 600) ? 0.6f : (t >= 900 && t < 1200) ? -0.6f : 0.0f;
    in->axis[AXIS_MOVE_Y] = (t >= 1300 && t < 1420) ? -1.0f : (t >= 1500 && t < 1620) ? 1.0f : 0.0f;
    in->down[ACTION_FIRE] = (t >= 120 && t < 123) || (t >= 700 && t < 703);
    in->down[ACTION_ALT] = (t >= 240 && t < 243) || (t >= 1000 && t < 1003) || (t >= 1640 && t < 1643);
}

/* A texel function for the reference march: the mist's law, even across. */
static void even_mist(Vec3 cube, void *user, float out[4])
{
    (void)user;
    const float y = (cube.y + 1.0f) * MIST_HALF.y;
    out[0] = out[1] = out[2] = MIST_ALBEDO;
    out[3] = MIST_SIGMA * SDL_expf(-y / MIST_HEIGHT);
}

/* VOLUME LIGHT: the choices after the bot's thirty seconds; the texels (the
 * mist thinner up high, the drop empty outside its ball); a frame on a
 * collecting pass holding the three volumes as built; and the reference
 * march: with g = 0.8 the mist seen towards the sun is brighter than seen
 * away from it, and with g = 0 the two are close. */
static void lab_volume_light_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("volume_light"), 1, 1800);
    const LabVolumeLight *s = LAB_AS(LabVolumeLight, &run.state);
    CHECK(s->switches == 5 && s->phase == 0 && s->scale == 3);
    LabVolumeLight shown = *s;
    shown.scale = 0;   /* the volumes on, for the frame below */
    CHECK(s->least_dist < DIST_START - 2.0f && SDL_fabsf(s->dist - DIST_START) < 0.1f);
    float low[4], high[4], in[4], out[4];
    mist_texel(10, 0, 10, low);
    mist_texel(10, MIST_H - 1, 10, high);
    CHECK(low[3] > 3.0f * high[3] && low[3] < MIST_SIGMA * 1.5f);
    drop_texel(DROP_SIDE / 2, DROP_SIDE / 2, DROP_SIDE / 2, in);
    drop_texel(0, 0, 0, out);
    CHECK(SDL_fabsf(in[3] - DROP_SIGMA) < 1e-4f && out[3] == 0.0f);
    static Depth3Vertex verts[1024];
    static Depth3 d;
    depth3_begin_collect(&d, verts, 1024);
    draw_world(&shown, &d, NULL, 1.0f, 0.0f);
    const Depth3Volume *list = depth3_volumes(&d);
    CHECK(d.volume_count == 3 && list != NULL);
    CHECK(list != NULL && list[0].kind == DEPTH3_VOLUME_MEDIUM && list[1].lamps[0].color.r > 0.0f && list[2].ramp.count == 3);
    depth3_shutdown(&d);
    Depth3Volume v[3];
    LabVolumeLight look = *s;
    look.phase = 2;   /* g = 0.8 */
    volumes(&look, v);
    const Depth3VolumeSky sky = { SUN_DIR, { 1, 1, 1, 1 }, { 0, 0, 0, 1 } };
    const Vec3 eye = vec3(0.0f, 1.0f, -2.0f);   /* the box's middle across: 7 m of mist either way */
    const Vec3 sunward = vec3(0.25f, 0.1f, 1.0f), back = vec3(-0.25f, 0.1f, -1.0f);
    const Depth3VolumeSeen toward = depth3_volume_reference(&v[0], even_mist, NULL, &sky, eye, sunward, 0.5f);
    const Depth3VolumeSeen away = depth3_volume_reference(&v[0], even_mist, NULL, &sky, eye, back, 0.5f);
    CHECK(toward.light.x > 5.0f * away.light.x && away.light.x > 0.0f);
    v[0].phase_g = 0.0f;
    const Depth3VolumeSeen t0 = depth3_volume_reference(&v[0], even_mist, NULL, &sky, eye, sunward, 0.5f);
    const Depth3VolumeSeen a0 = depth3_volume_reference(&v[0], even_mist, NULL, &sky, eye, back, 0.5f);
    CHECK(t0.light.x < 1.5f * a0.light.x && a0.light.x < 1.5f * t0.light.x);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(volume_light, LabVolumeLight, "VOLUME LIGHT", "MIST WITH LIGHT SHAFTS, A LIT DROP, AN ORBITAL. FIRE: PHASE  ALT: RESOLUTION", "lit", lab_volume_light_check);
