/* =============================================================================
 * game/lab_look.c: the LOOK lab, the picture's glow and tone map
 *
 * What it shows: PostLook (render/postfx.h) set with renderer_set_look
 * (render/renderer.h): how much glows and how far, and the curve that
 * squeezes the HDR picture into what a screen shows.
 *
 * Three rows of six blocks stand on a dark floor: red, green and blue, each
 * row's blocks glowing (emissive) at 0.5, 1, 2, 4, 8 and 16 times their
 * colour from left to right. A white wall behind them is lit by the sun
 * alone (its brightness about 1: the brightest a thing that only reflects
 * light can be).
 *   FIRE: the tone map. FILM (a fit of ACES): contrast added, and the
 *         brightest blocks fade towards white (the red ones through
 *         orange). NEUTRAL: colours under about 0.76 shown as they are,
 *         brighter ones compressed with their hue kept (red stays red).
 *   ALT:  the glow. DEFAULT (threshold 0.6: the white wall glows a little
 *         too); SOURCES ONLY (threshold 1, a low ceiling: only the blocks
 *         glow, and the 16 x block's glow is no wider than the 4 x one's);
 *         WIDE (spread 0.85); NONE (strength 0).
 *   MOVE: turn the view round the rows.
 *
 * The look is the RENDERER's and lasts until changed, so the lab keeps the
 * one it found and puts it back when it is left (lab_on_leave).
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

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

typedef struct LabLook {
    int   tone;                 /* 0 the film curve, 1 the neutral one (FIRE) */
    int   glow;                 /* which of GLOWS (ALT) */
    float yaw, prev_yaw;        /* the view's turn round the rows, radians (prev_: last tick's, for a smooth draw) */
    int   presses;              /* how many times FIRE or ALT was pressed (the tests read it) */
} LabLook;

/* Starts the lab: the film curve, the default glow, the view from the front. */
static void lab_look_start(LabLook *s, Uint64 seed);

/* One tick: FIRE the other tone map, ALT the next glow, MOVE turns the view. */
static void lab_look_update(LabLook *s, const LabTick *t);

/* Sets the renderer's look, draws the blocks, the wall and the floor, then the HUD. */
static void lab_look_draw(const LabLook *s, Renderer *r, float alpha, float time);

/* Taps FIRE every 6 s and ALT every 4 s, and sways the view. */
static void lab_look_bot(const LabLook *s, Input *in, Uint64 tick);

enum { ROWS = 3, STEPS = 6, GLOW_COUNT = 4 };

/* The glows ALT steps through: what is changed from postfx_look_default, and the HUD's words. */
typedef struct GlowChoice { float strength, threshold, spread, ceiling; const char *words; } GlowChoice;
static const GlowChoice GLOWS[GLOW_COUNT] = {
    { 1.0f, 0.6f, 0.6f, 12.0f, "GLOW: DEFAULT (STRENGTH 1, THRESHOLD 0.6, SPREAD 0.6, CEILING 12)" },
    { 1.0f, 1.0f, 0.5f, 4.0f,  "GLOW: SOURCES ONLY (THRESHOLD 1, CEILING 4): THE WALL DOES NOT GLOW" },
    { 1.0f, 0.6f, 0.85f, 12.0f, "GLOW: WIDE (SPREAD 0.85): THE SAME LIGHT, LAID FARTHER OUT" },
    { 0.0f, 0.6f, 0.6f, 12.0f, "GLOW: NONE (STRENGTH 0)" },
};
static const char *const TONE_WORDS[2] = {
    "TONE MAP: FILM (CONTRAST ADDED, BRIGHT COLOURS FADE TO WHITE)",
    "TONE MAP: NEUTRAL (COLOURS AS DRAWN UP TO 0.76, HUE KEPT ABOVE)",
};

static const float GLOW_LEVELS[STEPS] = { 0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f };   /* each block's emissive */
static const Color ROW_COLORS[ROWS] = {
    { 1.0f, 0.12f, 0.08f, 1.0f }, { 0.15f, 1.0f, 0.2f, 1.0f }, { 0.15f, 0.35f, 1.0f, 1.0f },
};

static const float BLOCK_HALF   = 0.22f;   /* metres: half a block's side */
static const float BLOCK_STEP   = 0.9f;    /* metres between blocks along a row */
static const float ROW_STEP     = 0.8f;    /* metres between rows (each a step higher and farther) */
static const float WALL_Z       = 2.4f;    /* the wall this far behind the rows' middle */
static const float WALL_HALF    = 3.4f;    /* half its width */
static const float WALL_HEIGHT  = 3.2f;
static const float FLOOR_HALF   = 8.0f;
static const float ORBIT_DIST   = 6.2f;    /* metres from the eye to the rows' middle */
static const float PITCH        = 0.2f;    /* the view looks this far down */
static const float TURN_RATE    = 0.6f;    /* radians a second with MOVE held */
static const float YAW_MAX      = 0.9f;    /* the view stays in front of the wall */
static const float FOV_DEG      = 70.0f;
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 880.0f;
static const float HUD_SIZE     = 20.0f;
static const float HUD_STEP     = 34.0f;
static const Uint64 BOT_FIRE    = 360;     /* ticks between the bot's FIRE taps (6 s) */
static const Uint64 BOT_ALT     = 240;     /* and its ALT taps (4 s) */
static const Color FLOOR_COLOR  = { 0.05f, 0.05f, 0.06f, 1.0f };
static const Color WALL_COLOR   = { 0.92f, 0.92f, 0.92f, 1.0f };
static const Color HUD_TEXT     = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM      = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_look_start(LabLook *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->tone = 0;
    s->glow = 0;
}

static void lab_look_update(LabLook *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    if (input_pressed(in, ACTION_FIRE)) {
        s->tone = 1 - s->tone;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->tone, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->glow = (s->glow + 1) % GLOW_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->glow, (float)GAME_WIDTH * 0.5f);
    }
    s->yaw = SDL_clamp(s->yaw + in->move_x * TURN_RATE * t->dt, -YAW_MAX, YAW_MAX);
}

/* ---- The renderer's look, kept and put back ---------------------------------- */

/* The renderer whose look the draw changed (the program's own, BORROWED)
 * and the look it had: put back when the lab is left. */
static Renderer *g_renderer;
static PostLook  g_saved;

static void put_back_look(void)
{
    if (g_renderer == NULL) return;
    renderer_set_look(g_renderer, &g_saved);
    g_renderer = NULL;
}

static void apply_look(const LabLook *s, Renderer *r)
{
    if (g_renderer != r) {   /* the first frame (or another renderer): keep what it had */
        put_back_look();
        g_renderer = r;
        g_saved = renderer_look(r);
        lab_on_leave(put_back_look);
    }
    const GlowChoice *g = &GLOWS[s->glow];
    PostLook look = postfx_look_default();
    look.bloom_strength = g->strength;
    look.bloom_threshold = g->threshold;
    look.bloom_spread = g->spread;
    look.bloom_ceiling = g->ceiling;
    look.tone = s->tone == 1 ? POST_TONE_NEUTRAL : POST_TONE_FILM;
    renderer_set_look(r, &look);
}

/* ---- The draw side ---------------------------------------------------------- */

/* An upright box of half-size 'h' round 'c': six flat faces, one colour and glow. */
static void draw_box(Depth3 *d, Vec3 c, float h, Color albedo, float emissive)
{
    static const Vec3 NORMALS[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    for (int f = 0; f < 6; f++) {
        const Vec3 n = NORMALS[f];
        const Vec3 u = n.y != 0.0f ? vec3(1, 0, 0) : vec3(0, 1, 0);   /* two directions in the face */
        const Vec3 v = vec3_cross(n, u);
        Vec3 q[4];
        static const float SU[4] = { -1, 1, 1, -1 }, SV[4] = { -1, -1, 1, 1 };
        for (int k = 0; k < 4; k++) {
            q[k] = vec3_add(c, vec3_scale(vec3_add(n, vec3_add(vec3_scale(u, SU[k]), vec3_scale(v, SV[k]))), h));
        }
        depth3_polygon(d, q, 4, n, albedo, emissive, DEPTH3_PATTERN_PLAIN);
    }
}

static void draw_world(const LabLook *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    for (int row = 0; row < ROWS; row++) {
        for (int k = 0; k < STEPS; k++) {
            const Vec3 at = vec3(((float)k - (float)(STEPS - 1) * 0.5f) * BLOCK_STEP,
                                 BLOCK_HALF + (float)row * ROW_STEP, (float)row * ROW_STEP * 0.6f);
            draw_box(d, at, BLOCK_HALF, ROW_COLORS[row], GLOW_LEVELS[k]);
        }
    }
    const Vec3 wall[4] = {
        { -WALL_HALF, 0.0f, WALL_Z }, { WALL_HALF, 0.0f, WALL_Z },
        { WALL_HALF, WALL_HEIGHT, WALL_Z }, { -WALL_HALF, WALL_HEIGHT, WALL_Z },
    };
    depth3_polygon(d, wall, 4, vec3(0.0f, 0.0f, -1.0f), WALL_COLOR, 0.0f, DEPTH3_PATTERN_PLAIN);
    const Vec3 floor[4] = {
        { -FLOOR_HALF, 0.0f, -FLOOR_HALF }, { FLOOR_HALF, 0.0f, -FLOOR_HALF },
        { FLOOR_HALF, 0.0f, FLOOR_HALF }, { -FLOOR_HALF, 0.0f, FLOOR_HALF },
    };
    depth3_polygon(d, floor, 4, vec3(0.0f, 1.0f, 0.0f), FLOOR_COLOR, 0.0f, DEPTH3_PATTERN_GRATING);

    Depth3Scene scene;
    depth3_scene_default(&scene);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    scene.view = basis3_from_yaw_pitch_roll(yaw, PITCH, 0.0f);
    const Vec3 middle = vec3(0.0f, ROW_STEP, 0.0f);
    scene.eye = vec3_sub(middle, vec3_scale(scene.view.forward, ORBIT_DIST));
    scene.fov_x = FOV_DEG * SDL_PI_F / 180.0f;
    scene.time = time;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.planet_radius = 0.0f;
    scene.fog_density = 0.0f;
    scene.sun_dir = vec3(-0.3f, 0.6f, -0.75f);   /* from behind the eye, onto the wall */
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabLook *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 4.6f,
                  (Color){ 0, 0, 0, 0.55f });
    font_draw_text(r, drawn ? "LEFT TO RIGHT: GLOWING AT 0.5, 1, 2, 4, 8 AND 16 TIMES ITS COLOUR"
                            : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN",
                   vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, TONE_WORDS[s->tone], vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, GLOWS[s->glow].words, vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "FIRE: THE OTHER TONE MAP   ALT: THE NEXT GLOW   MOVE: TURN THE VIEW",
                   vec2(HUD_X, HUD_Y + HUD_STEP * 3.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_look_draw(const LabLook *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) {
        apply_look(s, r);
        draw_world(s, d, r, alpha, time);
    }
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_look_bot(const LabLook *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_MOVE_X] = SDL_sinf((float)tick * 0.01f) * 0.3f;          /* sways left and right */
    in->down[ACTION_FIRE] = tick >= BOT_FIRE && tick % BOT_FIRE < 3;        /* a tap at 6 s, 12 s, ... */
    in->down[ACTION_ALT] = tick >= BOT_ALT && tick % BOT_ALT < 3 && tick % BOT_FIRE >= 3;   /* at 4 s, 8 s, ... (never with FIRE) */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(look, LabLook, "LOOK", "THE GLOW AND THE TONE MAP. FIRE: FILM/NEUTRAL  ALT: THE NEXT GLOW", "lit", NULL);
