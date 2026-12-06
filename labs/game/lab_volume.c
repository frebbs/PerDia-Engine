/* =============================================================================
 * game/lab_volume.c: the VOLUME lab, a glowing cloud in a box, ray-marched in the lit pass
 *
 * The lab of render3d/depth3d_volume.h: VOLUMES. A 64 x 64 x 64 texture
 * made once on the CPU and copied to the GPU fills a box standing above a
 * floor: a shape with two lobes along its axis and a ring round its middle
 * (the square of the function (3 y^2 - r^2) e^(-r/3), a classic example of
 * a field with a sign), coloured BLUE where the function is positive (the
 * lobes) and ORANGE where it is negative (the ring), its density the
 * square. The box is tilted a little, so its axes are not the world's.
 * A stone PILLAR stands beside the cloud and through the edge of its box:
 * the pillar hides the cloud behind it and cuts off the part of the
 * cloud on its far side, where it stands inside it. The camera circles the
 * cloud by itself.
 *
 * FIRE: the next brightness (x 0.5, 1, 2, 4). ALT: the next density (the
 * same steps; denser hides more of what is behind and of its own far
 * side). MOVE left and right: circle faster either way. MOVE up and down:
 * nearer and farther, down to INSIDE the box.
 *
 * Two parts:
 *   the RULES (start, update): the camera's angle and distance, the two
 *     levels. Pure.
 *   the DRAW: the floor and the pillar as lit faces, then the volume
 *     (depth3_volume), its texture made by the first frame with a GPU
 *     (a file-scope static, released by the labs' GPU shutdown through
 *     lab_gpu_on_release). The texels come from cloud_texel, plain
 *     arithmetic, which the self-check reads too.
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
#include "render3d/depth3d_volume.h"
#include "render3d/orient3d.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

typedef struct LabVolume {
    float angle, prev_angle;   /* the camera's place round the cloud, radians (prev_: last tick's, for a smooth draw) */
    float dist, prev_dist;     /* its distance from the cloud's middle, metres */
    int   bright;              /* which of LEVELS the brightness is */
    int   dense;               /* which of LEVELS the density is */
    float least_dist;          /* the nearest the camera has been (the tests read it) */
    int   switches;            /* how many times FIRE or ALT changed a level (the tests read it) */
} LabVolume;

/* Starts the lab: the camera at its usual distance, both levels at 1. */
static void lab_volume_start(LabVolume *s, Uint64 seed);

/* One tick: the camera circles and moves in or out; FIRE and ALT step the levels. */
static void lab_volume_update(LabVolume *s, const LabTick *t);

/* The floor, the pillar and the cloud through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_volume_draw(const LabVolume *s, Renderer *r, float alpha, float time);

/* Taps FIRE and ALT now and then, and flies into the cloud and out again. */
static void lab_volume_bot(const LabVolume *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
enum { SIDE = 64 };                         /* texels a side of the cloud's texture */
static const Vec3  CLOUD_AT    = { 0.0f, 2.2f, 0.0f };
static const float CLOUD_HALF  = 1.8f;      /* the box: 3.6 m a side */
static const float CLOUD_YAW   = 0.35f;     /* its tilt: turned and leaning, so its axes are not the world's */
static const float CLOUD_PITCH = 0.22f;
static const float REACH       = 16.0f;     /* the function's units from the box's middle to a face */
static const float FALL        = 3.0f;      /* ... and its fall-off: e^(-r / FALL) */
static const float GLOW        = 1.4f;      /* the light at the densest texel */
static const float EXTINCTION  = 2.2f;      /* the extinction there, per metre */
static const Vec3  PILLAR_AT   = { 1.55f, 2.0f, 0.6f };
static const Vec3  PILLAR_HALF = { 0.28f, 2.0f, 0.28f };
static const float FLOOR_HALF  = 12.0f;
static const float EYE_HEIGHT  = 2.9f;
static const float DIST_START  = 7.0f;
static const float DIST_MIN    = 0.4f;      /* well inside the box */
static const float DIST_MAX    = 12.0f;
static const float DIST_RATE   = 3.0f;      /* metres a second at a full push */
static const float ORBIT_RATE  = 0.18f;     /* radians a second by itself ... */
static const float TURN_RATE   = 0.9f;      /* ... and added at a full push */
static const int   STEPS       = 160;
#define LEVELS 4
static const float LEVEL[LEVELS] = { 0.5f, 1.0f, 2.0f, 4.0f };
static const int   LEVEL_START = 1;         /* x 1 */
static const float SKY_HALF    = 800.0f;
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 930.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;

/* Colours: art direction, so they stay in code. */
static const Color POSITIVE     = { 0.25f, 0.55f, 1.6f, 1.0f };   /* blue: the function above 0 */
static const Color NEGATIVE     = { 1.7f, 0.65f, 0.15f, 1.0f };   /* orange: below 0 */
static const Color FLOOR_COLOR  = { 0.30f, 0.31f, 0.34f, 1.0f };
static const Color PILLAR_COLOR = { 0.55f, 0.50f, 0.44f, 1.0f };
static const Color HUD_TEXT     = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM      = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_volume_start(LabVolume *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->angle = s->prev_angle = 0.0f;
    s->dist = s->prev_dist = s->least_dist = DIST_START;
    s->bright = s->dense = LEVEL_START;
}

static void lab_volume_update(LabVolume *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_angle = s->angle;
    s->prev_dist = s->dist;
    s->angle += (ORBIT_RATE + in->axis[AXIS_MOVE_X] * TURN_RATE) * t->dt;
    /* MOVE up (negative) brings the camera nearer. */
    s->dist = SDL_clamp(s->dist + in->axis[AXIS_MOVE_Y] * DIST_RATE * t->dt, DIST_MIN, DIST_MAX);
    s->least_dist = SDL_min(s->least_dist, s->dist);
    if (input_pressed(in, ACTION_FIRE)) {
        s->bright = (s->bright + 1) % LEVELS;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->bright, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->dense = (s->dense + 1) % LEVELS;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->dense + LEVELS, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The cloud's texels (pure: the self-check reads them too) ----------------- */

/* Texel (i, j, k) of the cloud, into out[4]: rgb the light, a the
 * extinction. The texel's middle in the function's units, -REACH..REACH
 * on each axis (j is the box's up: the lobes' axis); the function
 * f = (3 y^2 - r^2) e^(-r / FALL), its square the density, its sign the
 * colour. 'peak' is the largest f^2 in the box (the caller works it out
 * once), so the densest texel is GLOW and EXTINCTION. */
static void cloud_texel(int i, int j, int k, float peak, float out[4])
{
    const float x = ((float)i + 0.5f) / (float)SIDE * 2.0f * REACH - REACH;
    const float y = ((float)j + 0.5f) / (float)SIDE * 2.0f * REACH - REACH;
    const float z = ((float)k + 0.5f) / (float)SIDE * 2.0f * REACH - REACH;
    const float r2 = x * x + y * y + z * z;
    const float f = (3.0f * y * y - r2) * SDL_expf(-SDL_sqrtf(r2) / FALL);
    const float p = f * f / peak;
    const Color c = f >= 0.0f ? POSITIVE : NEGATIVE;
    out[0] = c.r * p * GLOW;
    out[1] = c.g * p * GLOW;
    out[2] = c.b * p * GLOW;
    out[3] = p * EXTINCTION;
}

/* The largest f^2 the texels hold: the function peaks on the axis
 * (|f| = 2 r^2 e^(-r / FALL), largest at r = 2 FALL), so the texels along
 * the box's up through its middle are enough to find it. */
static float cloud_peak(void)
{
    float peak = 1e-30f;
    for (int j = 0; j < SIDE; j++) {
        const float y = ((float)j + 0.5f) / (float)SIDE * 2.0f * REACH - REACH;
        const float x = 0.5f / (float)SIDE * 2.0f * REACH;   /* the texel beside the axis */
        const float r2 = 2.0f * x * x + y * y;
        const float f = (3.0f * y * y - r2) * SDL_expf(-SDL_sqrtf(r2) / FALL);
        peak = SDL_max(peak, f * f);
    }
    return peak;
}

/* ---- The draw side: the cloud's texture ------------------------------------------ */

static SDL_GPUTexture *g_cloud;   /* OWNED by this file: made by the first frame with a GPU */
static Depth3        *g_pass;     /* BORROWED: the pass it was made on (to release it on) */
static bool           g_made;     /* tried already (a failure is not tried again every frame) */

/* The GPU release (lab_gpu_on_release): the texture, then everything forgotten. */
static void release_cloud(void)
{
    depth3_volume_texture_release(g_pass, g_cloud);
    g_cloud = NULL;
    g_pass = NULL;
    g_made = false;
}

/* Makes and fills the texture once: SIDE^3 texels of four floats, worked
 * out into a block allocated for the copy and freed after it. */
static void make_cloud(Depth3 *d)
{
    g_made = true;
    g_pass = d;
    (void)lab_gpu_on_release(release_cloud);
    g_cloud = depth3_volume_texture_create(d, SIDE, SIDE, SIDE);
    const size_t floats = (size_t)SIDE * SIDE * SIDE * 4;
    float *rgba = SDL_malloc(floats * sizeof *rgba);   /* 4 MB: too big for the stack */
    if (g_cloud == NULL || rgba == NULL) {
        SDL_free(rgba);
        return;
    }
    const float peak = cloud_peak();
    for (int k = 0; k < SIDE; k++) {
        for (int j = 0; j < SIDE; j++) {
            for (int i = 0; i < SIDE; i++) cloud_texel(i, j, k, peak, &rgba[4 * ((size_t)i + SIDE * ((size_t)j + SIDE * (size_t)k))]);
        }
    }
    if (!depth3_volume_upload(d, g_cloud, SIDE, SIDE, SIDE, rgba)) SDL_Log("lab volume: the cloud could not be copied");
    SDL_free(rgba);
}

/* ---- The draw side: the world -------------------------------------------------- */

/* The volume this frame: the tilted box, the texture (NULL on a pass with
 * no GPU: a collecting pass keeps it all the same) and the two levels. */
static Depth3Volume cloud_volume(const LabVolume *s)
{
    return (Depth3Volume){
        .centre = CLOUD_AT, .axes = basis3_from_yaw_pitch_roll(CLOUD_YAW, CLOUD_PITCH, 0.0f),
        .half = vec3(CLOUD_HALF, CLOUD_HALF, CLOUD_HALF), .texture = g_cloud,
        .brightness = LEVEL[s->bright], .density = LEVEL[s->dense], .steps = STEPS,
    };
}

/* The floor, the pillar and the cloud, between depth3_begin and depth3_end
 * (on the labs' pass, or a collecting one in the self-check). */
static void draw_world(const LabVolume *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const float angle = s->prev_angle + (s->angle - s->prev_angle) * alpha;
    const float dist = s->prev_dist + (s->dist - s->prev_dist) * alpha;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const Vec3 eye = vec3(CLOUD_AT.x + SDL_sinf(angle) * dist, EYE_HEIGHT, CLOUD_AT.z - SDL_cosf(angle) * dist);
    depth3_look_at(&scene, eye, CLOUD_AT, vec3(0, 1, 0));
    /* Named cameras for pictures (PERDIA_VIEW, Debug builds: core/snap.h). */
    if (snap_view_is("inside")) depth3_look_at(&scene, vec3(0.3f, 2.4f, -0.5f), vec3(0.0f, 2.2f, 1.0f), vec3(0, 1, 0));
    if (snap_view_is("pillar")) depth3_look_at(&scene, vec3(5.5f, 2.6f, 3.0f), CLOUD_AT, vec3(0, 1, 0));
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.sky = DEPTH3_SKY_SPACE;                       /* black, starry: the glow is the light that matters */
    scene.fog_density = 0.0f;
    scene.sun = (Color){ 0.45f, 0.42f, 0.40f, 1.0f };
    scene.ambient = (Color){ 0.16f, 0.17f, 0.20f, 1.0f };
    const float h = FLOOR_HALF;
    const Vec3 floor[4] = { vec3(-h, 0, -h), vec3(h, 0, -h), vec3(h, 0, h), vec3(-h, 0, h) };
    depth3_polygon(d, floor, 4, vec3(0, 1, 0), FLOOR_COLOR, 0.0f, DEPTH3_PATTERN_GRATING);
    const Frame3 world = frame3_yaw(vec3(0, 0, 0), 0.0f);
    shape_box_in(d, &world, PILLAR_AT, PILLAR_HALF, (Paint){ PILLAR_COLOR, 0.0f });
    const Depth3Volume v = cloud_volume(s);
    (void)depth3_volume(d, &v);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabVolume *s, Renderer *r, const Depth3 *d)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    char first[160];   /* a small buffer on the stack; SDL_snprintf never writes past its size */
    if (d == NULL) {
        SDL_snprintf(first, sizeof first, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    } else {
        SDL_snprintf(first, sizeof first, "A %dX%dX%d VOLUME, %d STEPS. BRIGHTNESS X%.1f  DENSITY X%.1f  %s", SIDE, SIDE, SIDE,
                     STEPS, (double)LEVEL[s->bright], (double)LEVEL[s->dense],
                     s->dist < CLOUD_HALF ? "THE EYE IS INSIDE THE BOX" : "");
    }
    font_draw_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "FIRE: BRIGHTNESS   ALT: DENSITY   LEFT/RIGHT: CIRCLE   UP/DOWN: NEARER / FARTHER",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_volume_draw(const LabVolume *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) {
        if (!g_made) make_cloud(d);
        draw_world(s, d, r, alpha, time);
    }
    draw_hud(s, r, d);           /* after depth3_end: the 3D picture is under it */
}

static void lab_volume_bot(const LabVolume *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 1800;   /* every 30 s: */
    /* In from 7 m to inside the box (2.2 s at 3 m/s from 4 s on), a look round, out again as far (from 14 s). */
    in->axis[AXIS_MOVE_Y] = (t >= 240 && t < 372) ? -1.0f : (t >= 840 && t < 972) ? 1.0f : 0.0f;
    in->axis[AXIS_MOVE_X] = (t >= 540 && t < 780) ? 0.5f : 0.0f;
    in->down[ACTION_FIRE] = (t >= 120 && t < 123) || (t >= 1200 && t < 1203);   /* x2, then x4 */
    in->down[ACTION_ALT] = (t >= 1320 && t < 1323);                              /* density x2 */
}

/* VOLUME: the levels and the camera from the start and after the bot's
 * thirty seconds; the cloud's texels (blue lobes, an orange ring, nothing
 * in the corners); and a frame drawn on a collecting pass holding the one
 * volume, as built. */
static void lab_volume_check(void)
{
    LabVolume fresh;
    SDL_memset(&fresh, 0, sizeof fresh);
    lab_volume_start(&fresh, 1);
    CHECK(fresh.bright == LEVEL_START && fresh.dense == LEVEL_START && fresh.dist == DIST_START);
    static LabRun run;
    run_lab(&run, lab_find("volume"), 1, 1800);
    const LabVolume *s = LAB_AS(LabVolume, &run.state);
    CHECK(s->switches == 3 && s->bright == 3 && s->dense == 2);
    CHECK(s->least_dist < CLOUD_HALF && SDL_fabsf(s->dist - DIST_START) < 0.1f);   /* it went inside and came back */
    const float peak = cloud_peak();
    float lobe[4], ring[4], corner[4];
    cloud_texel(SIDE / 2, SIDE / 2 + SIDE / 6, SIDE / 2, peak, lobe);   /* up the axis */
    cloud_texel(SIDE / 2 + SIDE / 7, SIDE / 2, SIDE / 2, peak, ring);   /* out in the middle plane */
    cloud_texel(0, 0, 0, peak, corner);
    CHECK(lobe[2] > lobe[0] && lobe[3] > 0.1f * EXTINCTION);
    CHECK(ring[0] > ring[2] && ring[3] > 0.01f * EXTINCTION);
    CHECK(corner[3] < 1e-3f && lobe[3] <= EXTINCTION * 1.001f);
    static Depth3Vertex verts[512];
    static Depth3 d;
    depth3_begin_collect(&d, verts, 512);
    draw_world(s, &d, NULL, 1.0f, 0.0f);
    const Depth3Volume *list = depth3_volumes(&d);
    CHECK(d.volume_count == 1 && list != NULL && d.count > 0);
    CHECK(list != NULL && list[0].brightness == LEVEL[3] && list[0].density == LEVEL[2]);
    depth3_shutdown(&d);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(volume, LabVolume, "VOLUME", "A GLOWING CLOUD IN A BOX, RAY-MARCHED IN THE LIT PASS. FIRE: BRIGHTER  ALT: DENSER", "lit", lab_volume_check);
