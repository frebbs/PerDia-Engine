/* =============================================================================
 * game/lab_field.c: the HEIGHT FIELD lab, a ripple tank drawn from one GPU buffer
 *
 * The lab of render3d/depth3d_field.h: HEIGHT FIELDS. Two dippers shake a
 * tank of water; the surface is a grid of 128 x 128 heights worked out each
 * frame on the CPU (two rings of waves, each falling as 1 / sqrt(r) as 2D
 * waves do), copied into one buffer on the GPU and drawn with ONE call that
 * lists nothing: the vertex shader reads every height from the buffer. The
 * tank stands on legs, its floor clear glass, over a white SCREEN: the water
 * refracts the screen's squared lines, mirrors the studio, and the lamp
 * above throws the CAUSTICS through the glass onto the screen, bright lines
 * under the crests, as a school ripple tank does (the screen well below the
 * glass makes the crests strong lenses), the frame's shadow round them.
 *
 * FIRE: the look (WATER or MAP: the same heights as a coloured map). ALT:
 * the lamp on or off (off: the sun lights the floor, from the side). MOVE
 * left and right: circle faster either way. MOVE up and down: nearer and
 * farther.
 *
 * Two parts:
 *   the RULES (start, update): the camera's angle and distance, the look,
 *     the lamp. Pure.
 *   the DRAW: the tank's walls and the lamp as lit faces, then the field
 *     (depth3_field), its buffer made by the first frame with a GPU (a
 *     file-scope static, released by the labs' GPU shutdown through
 *     lab_gpu_on_release) and filled every frame from wave_height, plain
 *     arithmetic on the place and the time, which the self-check reads too.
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
#include "render/font.h"
#include "render3d/depth3d_field.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

typedef struct LabField {
    float angle, prev_angle;   /* the camera's place round the tank, radians (prev_: last tick's, for a smooth draw) */
    float dist, prev_dist;     /* its distance from the middle, metres */
    bool  map;                 /* the MAP look, not the water */
    bool  lamp_off;            /* the sun lights the floor, not the lamp */
    int   switches;            /* how many times FIRE or ALT changed something (the tests read it) */
} LabField;

/* Starts the lab: the camera at its usual distance, the water, the lamp on. */
static void lab_field_start(LabField *s, Uint64 seed);

/* One tick: the camera circles and moves in or out; FIRE and ALT switch. */
static void lab_field_update(LabField *s, const LabTick *t);

/* The tank and the water through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_field_draw(const LabField *s, Renderer *r, float alpha, float time);

/* Taps FIRE and ALT now and then, and comes nearer and goes back. */
static void lab_field_bot(const LabField *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
enum { GRID = 128 };
static const float CELL       = 0.05f;    /* the tank is 6.35 m across */
static const float DEPTH      = 0.6f;     /* the glass floor under the still water */
static const float GLASS      = 0.04f;    /* its thickness */
static const float SCREEN_GAP = 1.6f;     /* the screen below the glass */
static const float SCREEN_OUT = 2.5f;     /* the screen drawn this far round the tank */
static const float WALL       = 0.15f;    /* the walls' half thickness */
static const float WALL_TOP   = 0.25f;    /* above the still water */
static const float DIPPER_X   = 0.9f;     /* the dippers at (-x, 0) and (x, 0) */
static const float WAVE_AMP   = 0.022f;   /* metres up, a metre from a dipper */
static const float WAVE_LEN   = 0.6f;     /* metres crest to crest */
static const float WAVE_HZ    = 1.2f;
static const Vec3  LAMP_AT    = { 0.0f, 7.0f, 0.0f };
static const float DIST_START = 9.0f;
static const float DIST_MIN   = 3.0f;
static const float DIST_MAX   = 18.0f;
static const float DIST_RATE  = 4.0f;     /* metres a second at a full push */
static const float EYE_LIFT   = 0.75f;    /* the eye's height, as a share of its distance */
static const float ORBIT_RATE = 0.08f;    /* radians a second by itself ... */
static const float TURN_RATE  = 0.9f;     /* ... and added at a full push */
static const float SKY_HALF   = 400.0f;
static const float HUD_X      = 40.0f;
static const float HUD_Y      = 930.0f;
static const float HUD_SIZE   = 20.0f;
static const float HUD_STEP   = 34.0f;

/* Colours: art direction, so they stay in code. */
static const Color TANK_PAINT = { 0.16f, 0.28f, 0.30f, 1.0f };   /* a painted steel frame */
static const Color LAMP_GLOW  = { 1.0f, 0.95f, 0.85f, 1.0f };
static const Color LAMP_LIGHT = { 1.05f, 1.0f, 0.9f, 1.0f };     /* on the water (HDR) */
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_field_start(LabField *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->angle = s->prev_angle = 0.0f;
    s->dist = s->prev_dist = DIST_START;
}

static void lab_field_update(LabField *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_angle = s->angle;
    s->prev_dist = s->dist;
    s->angle += (ORBIT_RATE + in->axis[AXIS_MOVE_X] * TURN_RATE) * t->dt;
    s->dist = SDL_clamp(s->dist + in->axis[AXIS_MOVE_Y] * DIST_RATE * t->dt, DIST_MIN, DIST_MAX);   /* up (negative): nearer */
    if (input_pressed(in, ACTION_FIRE)) {
        s->map = !s->map;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->map ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->lamp_off = !s->lamp_off;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->lamp_off ? 3 : 2, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The water (pure: the self-check reads it too) ------------------------------ */

/* World x (or z) of grid vertex i: the grid centred on the origin. */
static float grid_at(int i)
{
    return ((float)i - 0.5f * (float)(GRID - 1)) * CELL;
}

/* The water's height at (x, z) at 'time': a ring of waves from each dipper,
 * cos(k r - w t) falling as 1 / sqrt(r) (2D waves spread their energy round
 * a circle), kept finite at the dipper. */
static float wave_height(float x, float z, float time)
{
    const float k = 2.0f * SDL_PI_F / WAVE_LEN, w = 2.0f * SDL_PI_F * WAVE_HZ;
    float h = 0.0f;
    for (int side = -1; side <= 1; side += 2) {
        const float dx = x - (float)side * DIPPER_X;
        const float r = SDL_sqrtf(dx * dx + z * z);
        h += WAVE_AMP * SDL_cosf(k * r - w * time) / SDL_sqrtf(SDL_max(r, 0.25f));
    }
    return h;
}

/* The field this frame (its buffer NULL on a pass with no GPU: a collecting pass keeps it all the same). */
static Depth3Field water_field(const LabField *s, SDL_GPUBuffer *buffer)
{
    Depth3Field f;
    depth3_field_default(&f, s->map ? DEPTH3_FIELD_MAP : DEPTH3_FIELD_WATER);
    f.buffer = buffer;
    f.grid_cols = f.grid_rows = f.cols = f.rows = GRID;
    f.x0 = f.z0 = grid_at(0);
    f.cell = CELL;
    f.water.depth = DEPTH;
    f.water.screen = SCREEN_GAP;
    f.water.screen_reach = SCREEN_OUT;
    f.water.frame = 2.0f * WALL;
    f.water.lamp = LAMP_AT;
    f.water.lamp_light = s->lamp_off ? (Color){ 0.0f, 0.0f, 0.0f, 1.0f } : LAMP_LIGHT;
    f.map.full = 2.0f * WAVE_AMP;
    f.height = s->map ? 4.0f : 1.0f;   /* the map shows the heights taller */
    return f;
}

/* ---- The draw side: the buffer --------------------------------------------------- */

static SDL_GPUBuffer *g_heights;      /* OWNED by this file: made by the first frame with a GPU */
static Depth3        *g_pass;         /* BORROWED: the pass it was made on (to release it on) */
static bool           g_made;         /* tried already (a failure is not tried again every frame) */
static float          g_values[GRID * GRID];   /* this frame's heights, row after row (64 KB) */

/* The GPU release (lab_gpu_on_release): the buffer, then everything forgotten. */
static void release_heights(void)
{
    depth3_field_buffer_release(g_pass, g_heights);
    g_heights = NULL;
    g_pass = NULL;
    g_made = false;
}

/* The heights at 'time' into g_values. */
static void fill_heights(float time)
{
    for (int k = 0; k < GRID; k++) {
        for (int i = 0; i < GRID; i++) g_values[i + GRID * k] = wave_height(grid_at(i), grid_at(k), time);
    }
}

/* ---- The draw side: the world -------------------------------------------------- */

/* The tank's four walls round the water, its legs down to the table the screen lies on, and the lamp above (the
 * glass floor and the screen are the field's). */
static void draw_tank(Depth3 *d, bool lamp_on)
{
    const float bottom = DEPTH + GLASS;
    const float half = 0.5f * (float)(GRID - 1) * CELL, mid = 0.5f * (WALL_TOP - bottom), tall = 0.5f * (WALL_TOP + bottom);
    const Vec3 X = vec3(1, 0, 0), Y = vec3(0, 1, 0), Z = vec3(0, 0, 1);
    const Paint paint = { TANK_PAINT, 0.0f };
    depth3_set_shine(d, 0.3f, 0.5f);
    for (int side = -1; side <= 1; side += 2) {
        shape_box(d, vec3(0.0f, mid, (float)side * (half + WALL)), X, Y, Z, vec3(half + 2.0f * WALL, tall, WALL), paint);
        shape_box(d, vec3((float)side * (half + WALL), mid, 0.0f), X, Y, Z, vec3(WALL, tall, half), paint);
    }
    const float screen_y = -DEPTH - SCREEN_GAP, leg = half + WALL;
    for (int corner = 0; corner < 4; corner++) {
        const float sx = (corner & 1) ? 1.0f : -1.0f, sz = (corner & 2) ? 1.0f : -1.0f;
        shape_box(d, vec3(sx * leg, 0.5f * (screen_y - bottom), sz * leg), X, Y, Z, vec3(0.05f, 0.5f * (-screen_y - bottom), 0.05f), paint);
    }
    depth3_set_shine(d, 0.0f, 0.0f);
    shape_box(d, vec3(0.0f, screen_y - 0.1f, 0.0f), X, Y, Z, vec3(half + SCREEN_OUT + 0.5f, 0.09f, half + SCREEN_OUT + 0.5f),
              (Paint){ { 0.25f, 0.22f, 0.2f, 1 }, 0.0f });   /* the table the screen lies on */
    shape_box(d, LAMP_AT, X, Y, Z, vec3(0.2f, 0.12f, 0.2f), (Paint){ LAMP_GLOW, lamp_on ? 3.0f : 0.1f });
}

/* The tank and the water, between depth3_begin and depth3_end (on the labs'
 * pass, or a collecting one in the self-check). */
static void draw_world(const LabField *s, Depth3 *d, Renderer *r, float alpha)
{
    if (!depth3_begin(d, r)) return;
    const float angle = s->prev_angle + (s->angle - s->prev_angle) * alpha;
    const float dist = s->prev_dist + (s->dist - s->prev_dist) * alpha;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const Vec3 eye = vec3(SDL_sinf(angle) * dist, dist * EYE_LIFT, -SDL_cosf(angle) * dist);
    depth3_look_at(&scene, eye, vec3(0, 0, 0), vec3(0, 1, 0));
    scene.sky_box = SKY_HALF;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.fog_density = 0.0f;
    scene.sun_dir = vec3(0.5f, 0.7f, -0.4f);
    scene.sun = (Color){ 0.8f, 0.78f, 0.74f, 1.0f };
    scene.ambient = (Color){ 0.12f, 0.13f, 0.16f, 1.0f };
    scene.reflect_studio = 0.6f;
    draw_tank(d, !s->lamp_off);
    const Depth3Field f = water_field(s, g_heights);
    (void)depth3_field(d, &f);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabField *s, Renderer *r, const Depth3 *d)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    char first[160];   /* a small buffer on the stack; SDL_snprintf never writes past its size */
    if (d == NULL) {
        SDL_snprintf(first, sizeof first, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    } else {
        SDL_snprintf(first, sizeof first, "%d X %d HEIGHTS FROM ONE GPU BUFFER, ONE DRAW CALL. GLASS FLOOR, SCREEN BELOW. LOOK: %s  LIGHT: %s", GRID, GRID,
                     s->map ? "MAP" : "WATER", s->lamp_off ? "THE SUN" : "THE LAMP ABOVE");
    }
    font_draw_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "FIRE: WATER / MAP   ALT: LAMP / SUN   LEFT/RIGHT: CIRCLE   UP/DOWN: NEARER / FARTHER",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_field_draw(const LabField *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) {
        if (!g_made) {
            g_made = true;
            g_pass = d;
            (void)lab_gpu_on_release(release_heights);
            g_heights = depth3_field_buffer_create(d, GRID * GRID);
        }
        fill_heights(time);
        if (g_heights != NULL) (void)depth3_field_upload(d, g_heights, GRID * GRID, g_values);
        draw_world(s, d, r, alpha);
    }
    draw_hud(s, r, d);           /* after depth3_end: the 3D picture is under it */
}

static void lab_field_bot(const LabField *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 1800;   /* every 30 s: */
    in->axis[AXIS_MOVE_Y] = (t >= 240 && t < 330) ? -1.0f : (t >= 900 && t < 990) ? 1.0f : 0.0f;
    in->axis[AXIS_MOVE_X] = (t >= 540 && t < 780) ? 0.5f : 0.0f;
    in->down[ACTION_FIRE] = (t >= 1080 && t < 1083) || (t >= 1380 && t < 1383);   /* the map, and back */
    in->down[ACTION_ALT] = (t >= 600 && t < 603);                                  /* the sun */
}

/* FIELD: the switches after the bot's thirty seconds; the water's heights
 * (two rings, in step half way between the dippers); the caustics the pure sum gives
 * for them (flat water 1, a crest's line brighter, light conserved on the
 * whole, on the screen under the glass too); and a frame drawn on a collecting pass holding the one field. */
static void lab_field_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("field"), 1, 1800);
    const LabField *s = LAB_AS(LabField, &run.state);
    CHECK(s->switches == 3 && !s->map && s->lamp_off);
    CHECK(SDL_fabsf(s->dist - DIST_START) < 0.1f);   /* nearer and back */
    /* The two rings mirror each other, and add in the middle (equally far from both: in step). */
    CHECK(SDL_fabsf(wave_height(0.3f, 0.2f, 0.7f) - wave_height(-0.3f, 0.2f, 0.7f)) < 1e-6f);
    CHECK(SDL_fabsf(wave_height(0.0f, 0.0f, 0.0f)) > 1.9f * WAVE_AMP);
    LabField fresh;
    SDL_memset(&fresh, 0, sizeof fresh);
    lab_field_start(&fresh, 1);
    const Depth3Field f = water_field(&fresh, NULL);
    SDL_memset(g_values, 0, sizeof g_values);
    CHECK(SDL_fabsf(depth3_field_caustic_at(&f, g_values, 0.3f, 0.2f) - 1.0f) < 1e-5f);   /* still water: even light */
    fill_heights(0.0f);
    double sum = 0.0;
    int count = 0;
    for (int k = GRID / 4; k < 3 * GRID / 4; k += 3) {
        for (int i = GRID / 4; i < 3 * GRID / 4; i += 3) {
            sum += depth3_field_caustic_at(&f, g_values, grid_at(i), grid_at(k));
            count++;
        }
    }
    CHECK(SDL_fabs(sum / count - 1.0) < 0.1);   /* the light is moved about, not made */
    /* On the screen under the glass: the same, the picture M times as large and so 1 / M^2 as bright. */
    const float m = (LAMP_AT.y + DEPTH / f.water.ior + SCREEN_GAP) / LAMP_AT.y;
    sum = 0.0;
    count = 0;
    for (int k = GRID / 4; k < 3 * GRID / 4; k += 3) {
        for (int i = GRID / 4; i < 3 * GRID / 4; i += 3) {
            sum += depth3_field_screen_light(&f, g_values, m * grid_at(i), m * grid_at(k), NULL) * m * m;
            count++;
        }
    }
    CHECK(SDL_fabs(sum / count - 1.0) < 0.1);
    static Depth3Vertex verts[4096];
    static Depth3 d;
    depth3_begin_collect(&d, verts, 4096);
    draw_world(&fresh, &d, NULL, 1.0f);
    const Depth3Field *list = depth3_fields(&d);
    CHECK(d.field_count == 1 && list != NULL && d.count > 0);   /* the field, and the tank's faces */
    CHECK(list != NULL && list[0].cols == GRID && list[0].look == DEPTH3_FIELD_WATER && list[0].water.lamp_light.r > 0.0f);
    CHECK(list != NULL && list[0].water.screen == SCREEN_GAP && list[0].water.screen_reach > 0.0f);
    depth3_shutdown(&d);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(field, LabField, "FIELD", "A RIPPLE TANK FROM ONE GPU BUFFER: REFRACTION, CAUSTICS. FIRE: WATER / MAP  ALT: LAMP", "lit", lab_field_check);
