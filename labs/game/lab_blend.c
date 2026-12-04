/* =============================================================================
 * game/lab_blend.c: the BLEND lab, smoke, fire, a beam and glass in a small room
 *
 * The lab of render3d/depth3d_blend.h: the lit pass's BLENDED quads. A
 * walled yard open to the sky, in a light fog, seen from its south side:
 *   - a FIRE on the floor at the left: flames, a glow, sparks flying up,
 *     and a column of SMOKE rising from it behind a crate (the crate hides
 *     the smoke behind it; the smoke in front of the wall covers the wall),
 *     dark in the wall's shadow and lit where it rises into the sun;
 *   - a lamp on the right wall SWEEPING a beam through the fog across the
 *     floor, with the spot of light it throws;
 *   - a gun on a post firing along the yard: a muzzle FLASH, a tracer and a
 *     ring where it hits the far wall;
 *   - a pane of GLASS in a frame, with a crate behind it and the beam
 *     passing behind and in front.
 *
 * FIRE: the same things the old way, by the screen-door dither (shape_veil,
 * shape_streak, depth3_set_see_through), to compare. ALT: the soft edges in
 * front of solids off and on (look where the smoke meets the wall and the
 * flames the floor). MOVE or LOOK: turn the camera.
 *
 * Everything that moves is a function of the lab's clock, worked out in the
 * draw: the state is the camera's turn and the two switches.
 *
 * Two parts:
 *   the RULES (start, update): the camera's turn and two switches. Pure.
 *   the DRAW: the yard's solid faces, then each effect through ONE small
 *     function that draws it either way: as a blended quad
 *     (render3d/depth3d_blend.h) or, with the lab's FIRE switch, as the
 *     dithered shape it was before (render3d/shape3d.h's veils and streaks,
 *     depth3_set_see_through). Where each thing is at a moment is plain
 *     arithmetic on the lab's clock: a puff's age is the clock's fraction
 *     of its life, shifted for each puff, so the column loops for ever
 *     with no state and no pool.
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
#include "render3d/depth3d_blend.h"
#include "render3d/depth3d_lights.h"
#include "render3d/orient3d.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

typedef struct LabBlend {
    float yaw, prev_yaw;   /* the camera's turn, radians (prev_: last tick's, for a smooth draw) */
    bool  dither;          /* true: everything by the screen-door dither (FIRE) */
    bool  hard;            /* true: no soft edges in front of solids (ALT) */
    int   switches;        /* how many times FIRE or ALT switched something (the tests read it) */
} LabBlend;

/* Starts the lab: blended, soft, the camera looking north. */
static void lab_blend_start(LabBlend *s, Uint64 seed);

/* One tick: the camera turns, FIRE switches blend and dither, ALT the soft edges. */
static void lab_blend_update(LabBlend *s, const LabTick *t);

/* The yard through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_blend_draw(const LabBlend *s, Renderer *r, float alpha, float time);

/* Swings the camera from side to side, taps FIRE and ALT now and then. */
static void lab_blend_bot(const LabBlend *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const float HALF        = 5.0f;     /* the yard: from -HALF to HALF east and north */
static const float WALL        = 3.4f;     /* its walls' height (north, east and west; the south is open) */
static const float EYE_HEIGHT  = 1.6f;
static const float EYE_Z       = -4.6f;    /* the camera stands at the open side */
static const float EYE_PITCH   = 0.04f;
static const float TURN_RATE   = 0.6f;     /* the camera's turn at a full push, radians a second */
static const float TURN_MAX    = 1.1f;     /* ... and how far it turns either way */
static const float FOG         = 0.035f;   /* the fog's density: the beam needs air to show in */
static const float SOFT        = 0.5f;     /* metres over which a quad fades in front of a solid */
static const float SKY_HALF    = 800.0f;
/* The fire and its smoke. */
static const Vec3  FIRE_AT     = { -2.6f, 0.12f, 2.2f };
enum { FLAMES = 5, SPARKS = 30, PUFFS = 22 };
static const float FLAME_WIDTH = 0.30f;    /* a flame's half width ... */
static const float FLAME_HIGH  = 1.15f;    /* ... and its height */
static const float SPARK_LIFE  = 1.7f;     /* seconds a spark lives */
static const float SPARK_SIZE  = 0.035f;
static const float PUFF_LIFE   = 7.0f;     /* seconds a puff takes to rise and thin away */
static const float PUFF_RISE   = 5.2f;     /* metres it rises in that time */
static const float PUFF_DRIFT  = 1.5f;     /* metres the wind carries it east by then */
static const float FIRE_REACH  = 6.5f;     /* how far the fire's light reaches */
/* The lamp and its beam. */
static const Vec3  LAMP_AT     = { 4.6f, 3.1f, 2.6f };
static const float BEAM_NARROW = 0.07f;    /* the beam's half width at the lamp ... */
static const float BEAM_CONE   = 0.20f;    /* ... and its half angle (radians): its width at the floor follows */
static const float LAMP_REACH  = 11.0f;
/* The gun. */
static const Vec3  MUZZLE      = { 2.3f, 1.05f, -2.2f };
static const float SHOT_EVERY  = 0.75f;    /* seconds between shots */
static const float FLASH_LIFE  = 0.16f;    /* seconds the flash lasts */
static const float TRACER_TIME = 0.22f;    /* seconds the tracer takes to the west wall */
static const float TRACER_LONG = 1.1f;
/* The glass. */
static const Vec3  PANE_AT     = { 1.7f, 1.25f, 0.4f };
static const float PANE_HALF_X = 1.15f;
static const float PANE_HALF_Y = 1.0f;
static const float FRAME       = 0.05f;    /* the frame's half thickness */
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 930.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;

/* Colours: art direction, so they stay in code. Above 1 blooms. */
static const Color FLOOR_COLOR = { 0.34f, 0.33f, 0.32f, 1.0f };
static const Color WALL_COLOR  = { 0.46f, 0.40f, 0.34f, 1.0f };
static const Color CRATE_COLOR = { 0.50f, 0.36f, 0.20f, 1.0f };
static const Color RED_CRATE   = { 0.62f, 0.16f, 0.12f, 1.0f };
static const Color METAL       = { 0.22f, 0.23f, 0.26f, 1.0f };
static const Color LOG_COLOR   = { 0.10f, 0.07f, 0.05f, 1.0f };
static const Color FLAME_OUTER = { 1.3f, 0.34f, 0.05f, 0.6f };
static const Color FLAME_INNER = { 1.5f, 0.62f, 0.12f, 0.5f };
static const Color FIRE_GLOW   = { 1.0f, 0.42f, 0.10f, 0.10f };
static const Color FIRE_LIGHT  = { 2.6f, 1.25f, 0.40f, 1.0f };
static const Color SPARK_COLOR = { 6.0f, 2.6f, 0.6f, 1.0f };
static const Color SMOKE_DARK  = { 0.03f, 0.028f, 0.026f, 1.0f };
static const Color SMOKE_PALE  = { 0.26f, 0.26f, 0.28f, 1.0f };
static const Color BEAM_COLOR  = { 1.0f, 0.94f, 0.78f, 0.34f };
static const Color LAMP_LIGHT  = { 2.6f, 2.4f, 1.9f, 1.0f };
static const Color FLASH_COLOR = { 8.0f, 5.5f, 2.0f, 1.0f };
static const Color TRACER      = { 6.0f, 4.0f, 1.4f, 1.0f };
static const Color RING_COLOR  = { 3.0f, 2.0f, 0.9f, 1.0f };
static const Color GLASS       = { 0.50f, 0.78f, 0.84f, 0.22f };
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_blend_start(LabBlend *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->yaw = s->prev_yaw = 0.0f;
}

static void lab_blend_update(LabBlend *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->yaw = SDL_clamp(s->yaw + (in->axis[AXIS_LOOK_X] + in->move_x) * TURN_RATE * t->dt, -TURN_MAX, TURN_MAX);
    if (input_pressed(in, ACTION_FIRE)) {
        s->dither = !s->dither;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->dither ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->hard = !s->hard;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->hard ? 3 : 2, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The draw side: helpers --------------------------------------------------- */

/* What every effect's draw needs: the pass, which way to draw, and the
 * camera (the dithered shapes are turned to the eye by the caller; the
 * blended quads by the pass itself). */
typedef struct Fx {
    Depth3 *d;        /* BORROWED: the labs' pass, in a frame */
    bool    dither;   /* true: the old way */
    Vec3    eye, right, up;
    float   time;
} Fx;

/* A repeatable "random" number 0..1 for thing 'i' and purpose 'salt' (an
 * integer hash: multiply, shift and xor until every bit depends on both). */
static float rnd(int i, int salt)
{
    Uint32 h = (Uint32)i * 374761393u + (Uint32)salt * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFFFu) / 16777215.0f;
}

/* The fraction of a 'life' the clock is into, for thing 'i' of 'count' (each
 * shifted by its share of the life, so they follow one another): 0..1. */
static float age(float time, float life, int i, int count)
{
    const float a = time / life + (float)i / (float)count;
    return a - SDL_floorf(a);
}

static float smooth(float lo, float hi, float x)
{
    const float k = SDL_clamp((x - lo) / (hi - lo), 0.0f, 1.0f);
    return k * k * (3.0f - 2.0f * k);
}

static Color mix(Color a, Color b, float t)
{
    return (Color){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t };
}

static Color with_alpha(Color c, float a)
{
    c.a = a;   /* 'c' is a copy (passed by value): the caller's is unchanged */
    return c;
}

/* A round soft thing of light (a spark, a glow): blended, or a glowing veil. */
static void fx_glow(const Fx *fx, Vec3 at, float radius, Color light)
{
    if (!fx->dither) {
        depth3_blend_glow(fx->d, at, radius, light);
        return;
    }
    const float top = SDL_max(light.r, SDL_max(light.g, light.b));   /* the veil's colour 0..1, its glow the rest */
    const Paint p = { { light.r / top, light.g / top, light.b / top, 1.0f }, top };
    shape_veil(fx->d, at, fx->eye, fx->right, fx->up, radius, 8, 0.0f, 1.0f - SDL_clamp(light.a, 0.0f, 1.0f), p);
}

/* A puff of smoke: blended, or a veil. */
static void fx_puff(const Fx *fx, Vec3 at, float radius, Color color, float seed)
{
    if (!fx->dither) {
        depth3_blend_puff(fx->d, at, radius, color, seed);
        return;
    }
    shape_veil(fx->d, at, fx->eye, fx->right, fx->up, radius, 10, seed, 1.0f - color.a, (Paint){ color, 0.0f });
}

/* ---- The draw side: the yard --------------------------------------------------- */

static void quad(Depth3 *d, Vec3 a, Vec3 b, Vec3 c, Vec3 e, Vec3 normal, Color color, Depth3Pattern pattern)
{
    const Vec3 corners[4] = { a, b, c, e };
    depth3_polygon(d, corners, 4, normal, color, 0.0f, pattern);
}

/* The floor, three walls, two crates, the fire's logs, the lamp, the gun on its post, the pane's frame. */
static void draw_solids(Depth3 *d)
{
    const float h = HALF, w = WALL;
    quad(d, vec3(-h, 0, -h), vec3(h, 0, -h), vec3(h, 0, h), vec3(-h, 0, h), vec3(0, 1, 0), FLOOR_COLOR, DEPTH3_PATTERN_GRATING);
    quad(d, vec3(-h, 0, h), vec3(h, 0, h), vec3(h, w, h), vec3(-h, w, h), vec3(0, 0, -1), WALL_COLOR, DEPTH3_PATTERN_PANELS);
    quad(d, vec3(h, 0, -h), vec3(h, 0, h), vec3(h, w, h), vec3(h, w, -h), vec3(-1, 0, 0), WALL_COLOR, DEPTH3_PATTERN_PANELS);
    quad(d, vec3(-h, 0, -h), vec3(-h, 0, h), vec3(-h, w, h), vec3(-h, w, -h), vec3(1, 0, 0), WALL_COLOR, DEPTH3_PATTERN_PANELS);
    const Frame3 world = frame3_yaw(vec3(0, 0, 0), 0.0f);
    /* A crate in FRONT of the smoke (it hides the column's foot), one BEHIND the glass. */
    shape_box_in(d, &world, vec3(-1.5f, 0.45f, 0.9f), vec3(0.45f, 0.45f, 0.45f), (Paint){ CRATE_COLOR, 0.0f });
    shape_box_in(d, &world, vec3(1.3f, 0.4f, 2.3f), vec3(0.4f, 0.4f, 0.4f), (Paint){ RED_CRATE, 0.0f });
    /* The fire's logs, crossed. */
    const Frame3 logs = frame3_yaw(vec3(FIRE_AT.x, 0.0f, FIRE_AT.z), 0.6f);
    shape_box_in(d, &logs, vec3(0.0f, 0.07f, 0.0f), vec3(0.45f, 0.07f, 0.08f), (Paint){ LOG_COLOR, 0.0f });
    shape_box_in(d, &logs, vec3(0.0f, 0.10f, 0.0f), vec3(0.08f, 0.07f, 0.45f), (Paint){ LOG_COLOR, 0.0f });
    /* The lamp's housing on the east wall, and the gun: a post, a body, a barrel towards the west. */
    shape_box_in(d, &world, vec3(LAMP_AT.x + 0.2f, LAMP_AT.y, LAMP_AT.z), vec3(0.2f, 0.12f, 0.12f), (Paint){ METAL, 0.0f });
    shape_box_in(d, &world, vec3(MUZZLE.x + 0.75f, MUZZLE.y * 0.5f - 0.1f, MUZZLE.z), vec3(0.06f, MUZZLE.y * 0.5f - 0.1f, 0.06f), (Paint){ METAL, 0.0f });
    shape_box_in(d, &world, vec3(MUZZLE.x + 0.75f, MUZZLE.y, MUZZLE.z), vec3(0.32f, 0.11f, 0.09f), (Paint){ METAL, 0.0f });
    shape_box_in(d, &world, vec3(MUZZLE.x + 0.22f, MUZZLE.y, MUZZLE.z), vec3(0.22f, 0.035f, 0.035f), (Paint){ METAL, 0.0f });
    /* The pane's frame: two posts and two rails. */
    const float px = PANE_HALF_X + FRAME, py = PANE_HALF_Y + FRAME;
    shape_box_in(d, &world, vec3(PANE_AT.x - px, PANE_AT.y, PANE_AT.z), vec3(FRAME, py + FRAME, FRAME), (Paint){ METAL, 0.0f });
    shape_box_in(d, &world, vec3(PANE_AT.x + px, PANE_AT.y, PANE_AT.z), vec3(FRAME, py + FRAME, FRAME), (Paint){ METAL, 0.0f });
    shape_box_in(d, &world, vec3(PANE_AT.x, PANE_AT.y - py, PANE_AT.z), vec3(px, FRAME, FRAME), (Paint){ METAL, 0.0f });
    shape_box_in(d, &world, vec3(PANE_AT.x, PANE_AT.y + py, PANE_AT.z), vec3(px, FRAME, FRAME), (Paint){ METAL, 0.0f });
}

/* ---- The draw side: the effects ------------------------------------------------- */

/* The fire: flames side by side, a glow round them, sparks, and its flickering light. */
static void draw_fire(const Fx *fx)
{
    for (int i = 0; i < FLAMES; i++) {
        /* The first three are the big outer tongues; the last two smaller, hotter, in front. */
        const bool inner = i >= 3;
        const float size = inner ? 0.55f : 0.8f + 0.2f * rnd(i, 1);
        const Vec3 base = vec3(FIRE_AT.x + (rnd(i, 2) - 0.5f) * 0.5f, FIRE_AT.y, FIRE_AT.z + (rnd(i, 3) - 0.5f) * 0.3f);
        if (!fx->dither) {
            depth3_blend_flame(fx->d, base, FLAME_WIDTH * size, FLAME_HIGH * size, inner ? FLAME_INNER : FLAME_OUTER, (float)i * 1.7f);
        } else {
            /* The old way: glowing veils, one above another, the upper smaller. */
            const float sway = SDL_sinf(fx->time * 7.0f + (float)i * 2.1f) * 0.05f;
            fx_glow(fx, vec3(base.x, base.y + 0.3f * size, base.z), 0.34f * size, with_alpha(inner ? FLAME_INNER : FLAME_OUTER, 0.75f));
            fx_glow(fx, vec3(base.x + sway, base.y + 0.72f * size, base.z), 0.22f * size, with_alpha(FLAME_OUTER, 0.5f));
        }
    }
    fx_glow(fx, vec3(FIRE_AT.x, FIRE_AT.y + 0.45f, FIRE_AT.z), 1.2f, FIRE_GLOW);
    for (int i = 0; i < SPARKS; i++) {
        /* Thrown up and outwards, slowed by the air: a parabola flattened by (1 - a / 2). */
        const float a = age(fx->time, SPARK_LIFE, i, SPARKS), t = a * SPARK_LIFE;
        const Vec3 v = vec3((rnd(i, 4) - 0.5f) * 1.4f, 2.0f + 1.6f * rnd(i, 5), (rnd(i, 6) - 0.5f) * 1.0f);
        const Vec3 at = vec3(FIRE_AT.x + v.x * t * (1.0f - 0.5f * a), FIRE_AT.y + 0.3f + v.y * t - 0.9f * t * t,
                             FIRE_AT.z + v.z * t * (1.0f - 0.5f * a));
        fx_glow(fx, at, SPARK_SIZE * (1.0f - 0.5f * a), with_alpha(SPARK_COLOR, 1.0f - a));
    }
    const float flicker = 0.8f + 0.2f * SDL_sinf(fx->time * 11.0f) * SDL_sinf(fx->time * 7.3f + 1.0f);
    const Color light = { FIRE_LIGHT.r * flicker, FIRE_LIGHT.g * flicker, FIRE_LIGHT.b * flicker, 1.0f };
    depth3_add_light(fx->d, &(Depth3Lamp){ .light = { vec3(FIRE_AT.x, FIRE_AT.y + 0.6f, FIRE_AT.z), FIRE_REACH, light } });
}

/* The smoke: puffs one after another up the column, each growing, paling,
 * drifting east and thinning away. Lit by the fire's light too (lamps). */
static void draw_smoke(const Fx *fx)
{
    depth3_blend_set_lamps(fx->d, true);
    for (int i = 0; i < PUFFS; i++) {
        const float a = age(fx->time, PUFF_LIFE, i, PUFFS);
        const float wobble = SDL_sinf(a * 7.0f + (float)i * 1.9f) * 0.16f * a;
        const Vec3 at = vec3(FIRE_AT.x + PUFF_DRIFT * a * a + wobble, FIRE_AT.y + 0.7f + PUFF_RISE * a,
                             FIRE_AT.z + (rnd(i, 7) - 0.5f) * 0.3f);
        const float opacity = 0.9f * smooth(0.0f, 0.07f, a) * (1.0f - a);
        fx_puff(fx, at, 0.34f + 1.05f * a, with_alpha(mix(SMOKE_DARK, SMOKE_PALE, smooth(0.0f, 0.6f, a)), opacity), (float)i);
    }
    depth3_blend_set_lamps(fx->d, false);
}

/* The lamp's beam sweeping the floor, and the spot of light it throws there. */
static void draw_beam(const Fx *fx)
{
    const Vec3 target = vec3(0.6f + 1.9f * SDL_sinf(fx->time * 0.5f), 0.0f, 1.6f + 1.5f * SDL_cosf(fx->time * 0.37f));
    const float reach = vec3_length(vec3_sub(target, LAMP_AT));
    const float wide = BEAM_NARROW + reach * SDL_tanf(BEAM_CONE);
    if (!fx->dither) {
        depth3_blend_beam(fx->d, LAMP_AT, target, BEAM_NARROW, wide, BEAM_COLOR, 0.55f);
        depth3_blend_glow(fx->d, LAMP_AT, 0.35f, (Color){ 2.5f, 2.3f, 1.8f, 1.0f });   /* the lens */
    } else {
        depth3_set_see_through(fx->d, 0.75f);
        shape_streak(fx->d, LAMP_AT, target, BEAM_NARROW, wide, fx->eye, (Paint){ { 1.0f, 0.94f, 0.78f, 1.0f }, 0.9f });
        depth3_set_see_through(fx->d, 0.0f);
    }
    const Depth3Lamp spot = depth3_spot(LAMP_AT, vec3_sub(target, LAMP_AT), LAMP_REACH, LAMP_LIGHT, BEAM_CONE * 0.7f, BEAM_CONE * 1.15f);
    depth3_add_light(fx->d, &spot);
}

/* The gun: a flash at the muzzle as each shot leaves, the tracer flying
 * west, a ring opening where it meets the wall. */
static void draw_gun(const Fx *fx)
{
    const float shots = fx->time / SHOT_EVERY;
    const float shot = SDL_floorf(shots), since = (shots - shot) * SHOT_EVERY;   /* which shot, seconds since it */
    const float wall_x = -HALF + 0.02f, path = MUZZLE.x - wall_x;
    if (since < FLASH_LIFE) {
        const float k = 1.0f - since / FLASH_LIFE;
        if (!fx->dither) {
            depth3_blend_flash(fx->d, MUZZLE, 0.26f + 0.16f * (1.0f - k), with_alpha(FLASH_COLOR, k), shot);
        } else {
            fx_glow(fx, MUZZLE, 0.2f, with_alpha(FLASH_COLOR, k));
        }
        const Color light = { FLASH_COLOR.r * 0.5f * k, FLASH_COLOR.g * 0.5f * k, FLASH_COLOR.b * 0.5f * k, 1.0f };
        depth3_add_light(fx->d, &(Depth3Lamp){ .light = { vec3(MUZZLE.x - 0.2f, MUZZLE.y + 0.1f, MUZZLE.z), 4.5f, light } });
    }
    if (since < TRACER_TIME) {
        const float head = MUZZLE.x - path * since / TRACER_TIME;
        const float tail = SDL_min(head + TRACER_LONG, MUZZLE.x);
        const Vec3 a = vec3(head, MUZZLE.y, MUZZLE.z), b = vec3(tail, MUZZLE.y, MUZZLE.z);
        if (!fx->dither) {
            depth3_blend_beam(fx->d, a, b, 0.035f, 0.02f, TRACER, 1.0f);   /* bright at its head, fading along its tail */
        } else {
            shape_streak(fx->d, a, b, 0.02f, 0.01f, fx->eye, (Paint){ { 1.0f, 0.7f, 0.25f, 1.0f }, 6.0f });
        }
    } else if (!fx->dither) {
        const float k = (since - TRACER_TIME) / (SHOT_EVERY - TRACER_TIME);   /* 0 as it hits .. 1 at the next shot */
        depth3_blend_ring(fx->d, vec3(wall_x, MUZZLE.y, MUZZLE.z), vec3(1, 0, 0), 0.08f + 0.75f * k, 0.3f,
                          with_alpha(RING_COLOR, (1.0f - k) * (1.0f - k)));
    }
}

/* The pane of glass in its frame: blended, or a face three quarters see-through by the dither. */
static void draw_glass(const Fx *fx)
{
    if (!fx->dither) {
        depth3_blend_pane(fx->d, PANE_AT, vec3(PANE_HALF_X, 0, 0), vec3(0, PANE_HALF_Y, 0), GLASS);
        return;
    }
    const float x0 = PANE_AT.x - PANE_HALF_X, x1 = PANE_AT.x + PANE_HALF_X, y0 = PANE_AT.y - PANE_HALF_Y, y1 = PANE_AT.y + PANE_HALF_Y;
    depth3_set_see_through(fx->d, 1.0f - GLASS.a);
    quad(fx->d, vec3(x0, y0, PANE_AT.z), vec3(x1, y0, PANE_AT.z), vec3(x1, y1, PANE_AT.z), vec3(x0, y1, PANE_AT.z), vec3(0, 0, -1),
         GLASS, DEPTH3_PATTERN_PLAIN);
    depth3_set_see_through(fx->d, 0.0f);
}

/* The 3D half: the yard, the effects, the scene. */
static void draw_yard(const LabBlend *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3(0.0f, EYE_HEIGHT, EYE_Z);
    scene.view = basis3_from_yaw_pitch_roll(s->prev_yaw + (s->yaw - s->prev_yaw) * alpha, EYE_PITCH, 0.0f);
    /* Named cameras for pictures (PERDIA_VIEW, Debug builds: core/snap.h). */
    if (snap_view_is("fire")) depth3_look_at(&scene, vec3(-1.2f, 1.3f, -1.4f), vec3(-2.6f, 1.2f, 2.2f), vec3(0, 1, 0));
    if (snap_view_is("floor")) depth3_look_at(&scene, vec3(-3.6f, 0.5f, 0.6f), vec3(-2.6f, 0.35f, 2.2f), vec3(0, 1, 0));
    if (snap_view_is("gun")) depth3_look_at(&scene, vec3(0.2f, 1.25f, -3.5f), vec3(2.0f, 1.05f, -2.2f), vec3(0, 1, 0));
    if (snap_view_is("glass")) depth3_look_at(&scene, vec3(0.6f, 1.4f, -2.6f), vec3(1.9f, 1.1f, 1.0f), vec3(0, 1, 0));
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.fog_density = FOG;
    scene.fog_falloff = 0.0f;   /* even with height: the yard is small */

    draw_solids(d);
    const Fx fx = { .d = d, .dither = s->dither, .eye = scene.eye, .right = scene.view.right, .up = scene.view.up, .time = time };
    depth3_blend_set_soft(d, s->hard ? 0.0f : SOFT);
    draw_fire(&fx);
    draw_smoke(&fx);
    draw_beam(&fx);
    draw_gun(&fx);
    draw_glass(&fx);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabBlend *s, Renderer *r, const Depth3 *d)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    char first[160];   /* a small buffer on the stack; SDL_snprintf never writes past its size */
    if (d == NULL) {
        SDL_snprintf(first, sizeof first, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    } else if (s->dither) {
        SDL_snprintf(first, sizeof first, "THE OLD WAY: SCREEN-DOOR DITHER (VEILS, STREAKS, SEE-THROUGH FACES). NOTHING BLENDED");
    } else {
        SDL_snprintf(first, sizeof first, "BLENDED: %u QUADS, SORTED FAR TO NEAR, DEPTH-TESTED, FOGGED. SOFT EDGES %s",
                     (unsigned)d->blend_count, s->hard ? "OFF" : "ON");
    }
    font_draw_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "FIRE: BLEND / DITHER   ALT: SOFT EDGES OFF / ON   ARROWS: TURN THE CAMERA",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_blend_draw(const LabBlend *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_yard(s, d, r, alpha, time);
    draw_hud(s, r, d);           /* after depth3_end: the 3D picture is under it */
}

static void lab_blend_bot(const LabBlend *s, Input *in, Uint64 tick)
{
    (void)s;
    /* Three seconds a leg: left, back, right, back. */
    static const float LEG[4] = { -0.45f, 0.45f, 0.45f, -0.45f };
    in->axis[AXIS_LOOK_X] = LEG[(tick / 180) % 4];
    const Uint64 t = tick % 1200;                                             /* every 20 s: */
    in->down[ACTION_FIRE] = (t >= 480 && t < 483) || (t >= 570 && t < 573);   /* the dither from 8 s to 9.5 s */
    in->down[ACTION_ALT] = (t >= 660 && t < 663) || (t >= 750 && t < 753);    /* hard edges from 11 s to 12.5 s */
}

/* BLEND: blended and soft from the start, and again after the bot's twenty
 * seconds: FIRE twice (the dither on, then off) and ALT twice (hard edges). */
static void lab_blend_check(void)
{
    LabBlend fresh;
    SDL_memset(&fresh, 0, sizeof fresh);
    lab_blend_start(&fresh, 1);
    CHECK(!fresh.dither && !fresh.hard && fresh.switches == 0);
    static LabRun run;
    run_lab(&run, lab_find("blend"), 1, 1200);   /* 20 s: FIRE at 8 s and 9.5 s, ALT at 11 s and 12.5 s */
    const LabBlend *s = LAB_AS(LabBlend, &run.state);
    CHECK(s->switches == 4 && !s->dither && !s->hard && SDL_fabsf(s->yaw) <= 1.2f);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(blend, LabBlend, "BLEND", "SMOKE, FIRE, A BEAM AND GLASS BLENDED IN THE LIT PASS. FIRE: DITHER  ALT: SOFT EDGES", "lit", lab_blend_check);
