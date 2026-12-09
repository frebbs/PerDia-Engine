/* =============================================================================
 * game/lab_ao.c: the AMBIENT OCCLUSION lab, soft shade in corners and under things
 *
 * What it shows: Depth3Scene.ambient_occlusion and ambient_occlusion_radius
 * (render3d/depth3d.h; the work in render3d/depth3d_ao.c). A pale room
 * corner (a floor and two walls) holds a heap of boxes, a row of thin
 * posts close to a wall and a slab lying a hand's breadth above the floor.
 * The sun is low in strength and the ambient light high, so most of what
 * is seen is lit by the AMBIENT light: without occlusion that light is the
 * same everywhere, the corner is flat and the boxes seem to float.
 *   FIRE: the strength: OFF, 1, 2.
 *   ALT:  the radius: 0.15, 0.4, 1 metres (how far a thing shades what is near it).
 *   MOVE: turn the view round the corner.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

typedef struct LabAo {
    int   strength;             /* which of STRENGTHS (FIRE) */
    int   radius;               /* which of RADII (ALT) */
    float yaw, prev_yaw;        /* the view's turn, radians (prev_: last tick's, for a smooth draw) */
    int   presses;              /* how many times FIRE or ALT was pressed (the tests read it) */
} LabAo;

/* Starts the lab: strength 1, the middle radius, the view into the corner. */
static void lab_ao_start(LabAo *s, Uint64 seed);

/* One tick: FIRE the next strength, ALT the next radius, MOVE turns the view. */
static void lab_ao_update(LabAo *s, const LabTick *t);

/* The corner and what stands in it through the labs' lit pass, then the HUD. */
static void lab_ao_draw(const LabAo *s, Renderer *r, float alpha, float time);

/* Taps FIRE every 4 s and ALT every 6 s, and sways the view. */
static void lab_ao_bot(const LabAo *s, Input *in, Uint64 tick);

enum { STRENGTH_COUNT = 3, RADIUS_COUNT = 3, POSTS = 7 };
static const float STRENGTHS[STRENGTH_COUNT] = { 0.0f, 1.0f, 2.0f };
static const float RADII[RADIUS_COUNT] = { 0.15f, 0.4f, 1.0f };

static const float ROOM         = 5.0f;    /* metres: the floor's and the walls' side */
static const float WALL_HEIGHT  = 3.0f;
static const float ORBIT_DIST   = 6.0f;    /* metres from the eye to the point looked at */
static const float PITCH        = 0.38f;   /* the view looks this far down */
static const float START_YAW    = 0.75f;   /* into the corner */
static const float YAW_SWING    = 0.45f;   /* the view stays within this of START_YAW */
static const float TURN_RATE    = 0.5f;    /* radians a second with MOVE held */
static const float FOV_DEG      = 60.0f;
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 900.0f;
static const float HUD_SIZE     = 20.0f;
static const float HUD_STEP     = 34.0f;
static const Uint64 BOT_FIRE    = 240;     /* ticks between the bot's FIRE taps (4 s) */
static const Uint64 BOT_ALT     = 360;     /* and its ALT taps (6 s) */
static const Color ROOM_COLOR   = { 0.78f, 0.78f, 0.76f, 1.0f };
static const Color BOX_COLOR    = { 0.80f, 0.62f, 0.42f, 1.0f };
static const Color POST_COLOR   = { 0.45f, 0.58f, 0.75f, 1.0f };
static const Color SLAB_COLOR   = { 0.70f, 0.72f, 0.70f, 1.0f };
static const Color HUD_TEXT     = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM      = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_ao_start(LabAo *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->strength = 1;
    s->radius = 1;
    s->yaw = s->prev_yaw = START_YAW;
}

static void lab_ao_update(LabAo *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    if (input_pressed(in, ACTION_FIRE)) {
        s->strength = (s->strength + 1) % STRENGTH_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->strength, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->radius = (s->radius + 1) % RADIUS_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->radius, (float)GAME_WIDTH * 0.5f);
    }
    s->yaw = SDL_clamp(s->yaw + in->move_x * TURN_RATE * t->dt, START_YAW - YAW_SWING, START_YAW + YAW_SWING);
}

/* ---- The draw side ---------------------------------------------------------- */

/* A box of half-sizes 'h' round 'c', its sides along the world's axes: six flat faces. */
static void draw_box(Depth3 *d, Vec3 c, Vec3 h, Color albedo)
{
    static const Vec3 NORMALS[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    static const float SU[4] = { -1, 1, 1, -1 }, SV[4] = { -1, -1, 1, 1 };
    for (int f = 0; f < 6; f++) {
        const Vec3 n = NORMALS[f];
        const Vec3 u = n.y != 0.0f ? vec3(1, 0, 0) : vec3(0, 1, 0);   /* two directions in the face */
        const Vec3 v = vec3_cross(n, u);
        Vec3 q[4];
        for (int k = 0; k < 4; k++) {
            const Vec3 corner = vec3_add(n, vec3_add(vec3_scale(u, SU[k]), vec3_scale(v, SV[k])));
            q[k] = vec3_add(c, vec3(corner.x * h.x, corner.y * h.y, corner.z * h.z));
        }
        depth3_polygon(d, q, 4, n, albedo, 0.0f, DEPTH3_PATTERN_PLAIN);
    }
}

static void draw_world(const LabAo *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    /* The corner: the floor, and walls along x = ROOM and z = ROOM (thick boxes: they shade from any side). */
    draw_box(d, vec3(ROOM * 0.5f, -0.1f, ROOM * 0.5f), vec3(ROOM * 0.5f, 0.1f, ROOM * 0.5f), ROOM_COLOR);
    draw_box(d, vec3(ROOM + 0.1f, WALL_HEIGHT * 0.5f, ROOM * 0.5f), vec3(0.1f, WALL_HEIGHT * 0.5f, ROOM * 0.5f), ROOM_COLOR);
    draw_box(d, vec3(ROOM * 0.5f, WALL_HEIGHT * 0.5f, ROOM + 0.1f), vec3(ROOM * 0.5f, WALL_HEIGHT * 0.5f, 0.1f), ROOM_COLOR);
    /* A heap of boxes in the corner. */
    draw_box(d, vec3(ROOM - 0.6f, 0.5f, ROOM - 0.6f), vec3(0.5f, 0.5f, 0.5f), BOX_COLOR);
    draw_box(d, vec3(ROOM - 1.75f, 0.4f, ROOM - 0.55f), vec3(0.4f, 0.4f, 0.4f), BOX_COLOR);
    draw_box(d, vec3(ROOM - 0.55f, 0.35f, ROOM - 1.65f), vec3(0.35f, 0.35f, 0.35f), BOX_COLOR);
    draw_box(d, vec3(ROOM - 0.75f, 1.3f, ROOM - 0.7f), vec3(0.3f, 0.3f, 0.3f), BOX_COLOR);
    /* Thin posts a little off the far wall. */
    for (int i = 0; i < POSTS; i++) {
        draw_box(d, vec3(0.6f + (float)i * 0.28f, 0.7f, ROOM - 0.22f), vec3(0.06f, 0.7f, 0.06f), POST_COLOR);
    }
    /* A slab lying 4 cm above the floor: the gap under it is what occlusion darkens. */
    draw_box(d, vec3(1.6f, 0.09f, 2.4f), vec3(0.9f, 0.05f, 0.6f), SLAB_COLOR);

    Depth3Scene scene;
    depth3_scene_default(&scene);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    scene.view = basis3_from_yaw_pitch_roll(yaw, PITCH, 0.0f);
    const Vec3 middle = vec3(ROOM * 0.62f, 0.5f, ROOM * 0.62f);
    scene.eye = vec3_sub(middle, vec3_scale(scene.view.forward, ORBIT_DIST));
    scene.fov_x = FOV_DEG * SDL_PI_F / 180.0f;
    scene.time = time;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.planet_radius = 0.0f;
    scene.fog_density = 0.0f;
    /* Mostly ambient light: what occlusion acts on. */
    scene.sun = (Color){ 0.45f, 0.43f, 0.40f, 1.0f };
    scene.sun_dir = vec3(-0.5f, 0.8f, -0.35f);
    scene.ambient = (Color){ 0.42f, 0.44f, 0.48f, 1.0f };
    scene.sky_up = (Color){ 0.16f, 0.17f, 0.19f, 1.0f };
    scene.ambient_occlusion = STRENGTHS[s->strength];
    scene.ambient_occlusion_radius = RADII[s->radius];
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabAo *s, Renderer *r, bool drawn)
{
    char line[96];
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.8f), (float)GAME_WIDTH, HUD_STEP * 3.6f,
                  (Color){ 0, 0, 0, 0.55f });
    if (!drawn) {
        font_draw_text(r, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN", vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
        return;
    }
    if (STRENGTHS[s->strength] > 0.0f) {
        snprintf(line, sizeof line, "AMBIENT OCCLUSION: STRENGTH %.0f, RADIUS %.2f M", (double)STRENGTHS[s->strength], (double)RADII[s->radius]);
    } else {
        snprintf(line, sizeof line, "AMBIENT OCCLUSION: OFF (THE AMBIENT LIGHT IS THE SAME EVERYWHERE)");
    }
    font_draw_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "LOOK AT: THE ROOM'S CORNER, UNDER THE SLAB, BETWEEN THE POSTS, WHERE THE BOXES MEET THE FLOOR",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "FIRE: STRENGTH OFF / 1 / 2   ALT: RADIUS 0.15 / 0.4 / 1 M   MOVE: TURN THE VIEW",
                   vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_ao_draw(const LabAo *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_ao_bot(const LabAo *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_MOVE_X] = SDL_sinf((float)tick * 0.008f) * 0.4f;                         /* sways left and right */
    in->down[ACTION_FIRE] = tick >= BOT_FIRE && tick % BOT_FIRE < 3;                        /* a tap at 4 s, 8 s, ... */
    in->down[ACTION_ALT] = tick >= BOT_ALT && tick % BOT_ALT < 3 && tick % BOT_FIRE >= 3;   /* at 6 s, 18 s, ... (never with FIRE) */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(ao, LabAo, "AMBIENT OCCLUSION", "SOFT SHADE IN CORNERS AND UNDER THINGS. FIRE: STRENGTH  ALT: RADIUS", "lit", NULL);
