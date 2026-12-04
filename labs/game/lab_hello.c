/* =============================================================================
 * game/lab_hello.c: the HELLO lab, and THE TEMPLATE every lab is copied from
 *
 * What it shows: the labs themselves. On the left a neon square turns in
 * 2D screen units (render/neon.h); FIRE gives it the next colour, with a
 * flash and a sound (an event). On the right a cube is drawn in 3D through
 * a View3 (render3d/view3d.h) and the painter's mesh drawing
 * (render3d/mesh3d_oriented.h); the MOVE keys (WASD, the left stick) turn
 * it, and it drifts round by itself when left alone.
 *
 * A NEW LAB (the whole recipe): copy this file to lab_<name>.c and rename
 * 'hello' and 'Hello' throughout. Keep the four functions' shapes (static
 * ones, named after the lab):
 *     static void lab_<name>_start(Lab<Name> *s, Uint64 seed);
 *     static void lab_<name>_update(Lab<Name> *s, const LabTick *t);
 *     static void lab_<name>_draw(const Lab<Name> *s, Renderer *r, float alpha, float time);
 *     static void lab_<name>_bot(const Lab<Name> *s, Input *in, Uint64 tick);
 * and finish with ONE LAB_DEFINE line (game/lab.h): the name, the state's
 * type, the title, one line about it, the GROUP (ui, lit, flight, world,
 * save, input, sound, core, 2d: the list's headings and the unit of
 * testing) and the self-check, or NULL. No list to edit: game.cmake finds
 * game/lab_*.c on its own. If another file needs the lab's state or a
 * function of it, give it a header, lab_<name>.h; otherwise there is none.
 *
 * The state's rules: fixed size (arrays with 'active' flags, never malloc),
 * no pointer it owns (a pointer to static const data is fine), and nothing
 * from outside the LabTick in start or update. game/lab.c zeroes the state
 * before start, so a field left alone starts at 0.
 *
 * Three parts, as every lab has:
 *   start / update: the RULES. Pure: they read the LabTick and change the
 *     state, nothing else (no drawing, no sound, no clock). A sound is an
 *     event pushed with lab_emit; the engine plays it.
 *   draw: reads the state and draws, in the 1920 x 1080 screen's units or
 *     through a 3D view. A frame may be drawn any number of times between
 *     two ticks, so things that move are drawn at prev + (now - prev) * alpha.
 *   bot: the scripted player, so the demo and the tests can drive the lab.
 *
 * A lab's own numbers are the named constants at the top of its file (a
 * lab demonstrates a feature; it is not a game to tune, and keeping its
 * numbers here means adding a lab touches no shared file). The labs' shared numbers (the header strip, the list, the demo)
 * are in data/tuning.cfg.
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
#include "render/neon.h"
#include "render3d/mesh3d_oriented.h"
#include "render3d/orient3d.h"
#include "render3d/view3d.h"

typedef struct LabHello {
    float spin, prev_spin;            /* the square's turn, radians (prev_: last tick's, for smooth drawing) */
    float cube_yaw, prev_cube_yaw;    /* the cube's turn about the up axis, radians */
    float cube_pitch, prev_cube_pitch;/* and about its right axis */
    int   color;                      /* which colour of the lab's palette the square has */
    float flash;                      /* 1 just after FIRE, fading to 0 */
    int   presses;                    /* how many times FIRE recoloured it (the tests read it) */
} LabHello;

/* Starts the lab: the square still, the first colour, the cube turned a little. */
static void lab_hello_start(LabHello *s, Uint64 seed);

/* One tick: the square turns, FIRE recolours it, MOVE turns the cube. */
static void lab_hello_update(LabHello *s, const LabTick *t);

/* The square on the left, the cube on the right, and a line of help under each. */
static void lab_hello_draw(const LabHello *s, Renderer *r, float alpha, float time);

/* Taps FIRE now and then and sweeps the cube one way and the other. */
static void lab_hello_bot(const LabHello *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units, seconds and radians. */
static const float SPIN_RATE    = 0.9f;     /* the square's turn, radians a second */
static const float TURN_RATE    = 2.2f;     /* the cube's turn at a full push, radians a second */
static const float DRIFT_RATE   = 0.35f;    /* its turn when no key is held */
static const float FLASH_TIME   = 0.45f;    /* seconds a recolour's flash lasts */
static const float SQUARE_X     = 560.0f;   /* the square's middle */
static const float SQUARE_Y     = 590.0f;
static const float SQUARE_SIZE  = 190.0f;   /* from its middle to a corner */
static const float CUBE_X       = 1380.0f;  /* where the 3D view's middle is on the screen */
static const float CUBE_Y       = 590.0f;
static const float CUBE_SCALE   = 0.8f;     /* half the cube's edge, metres */
static const float CUBE_DIST    = 6.0f;     /* the camera's distance from it, metres */
static const float VIEW_FOV     = 1.2f;     /* the view's field across the whole screen, radians */
static const float LINE_WIDTH   = 3.0f;
static const float HELP_Y       = 900.0f;   /* the help lines' top */
static const float HELP_SIZE    = 24.0f;

/* Colours: art direction, so they stay in code. FIRE steps through these. */
static const Color COLORS[] = {
    { 0.3f, 0.9f, 1.0f, 1.0f }, { 1.0f, 0.3f, 0.85f, 1.0f }, { 1.0f, 0.85f, 0.3f, 1.0f }, { 0.45f, 1.0f, 0.45f, 1.0f },
};
enum { COLOR_COUNT = sizeof COLORS / sizeof COLORS[0] };   /* bytes of the table / bytes of one colour */
static const Color CUBE_FILL = { 0.03f, 0.05f, 0.12f, 1.0f };
static const Color HELP      = { 0.55f, 0.7f, 0.85f, 1.0f };

/* The cube: 8 corners in units of its half edge, and 6 sides of two
 * triangles each (render3d/mesh3d.h). Only the sides' own edges are
 * outlined, not the diagonal that splits each side. 'static const': the
 * tables live for the whole run; the Mesh3 only points at them. */
static const Vec3 CUBE_POINTS[8] = {
    { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 },
    { -1, -1, 1 },  { 1, -1, 1 },  { 1, 1, 1 },  { -1, 1, 1 },
};
#define SIDE(a, b, c, d) { a, b, c, 0, 1, MESH3_EDGE_AB | MESH3_EDGE_BC }, { a, c, d, 0, 1, MESH3_EDGE_BC | MESH3_EDGE_CA }
static const Mesh3Face CUBE_FACES[12] = {
    SIDE(0, 1, 2, 3), SIDE(5, 4, 7, 6), SIDE(4, 0, 3, 7), SIDE(1, 5, 6, 2), SIDE(4, 5, 1, 0), SIDE(3, 2, 6, 7),
};
#undef SIDE
static const Mesh3 CUBE = { CUBE_POINTS, 8, NULL, 0, CUBE_FACES, 12 };

/* Keeps an angle and its last tick's value within one turn, moving both
 * together so the drawing's blend between them never jumps. */
static void wrap_turn(float *now, float *prev)
{
    const float turn = 2.0f * SDL_PI_F;
    if (*now > turn)  { *now -= turn; *prev -= turn; }
    if (*now < -turn) { *now += turn; *prev += turn; }
}

static void lab_hello_start(LabHello *s, Uint64 seed)
{
    (void)seed;   /* this lab has no randomness; a lab that has seeds its own from it */
    s->cube_yaw = s->prev_cube_yaw = 0.6f;
    s->cube_pitch = s->prev_cube_pitch = 0.35f;
}

static void lab_hello_update(LabHello *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_spin = s->spin;
    s->prev_cube_yaw = s->cube_yaw;
    s->prev_cube_pitch = s->cube_pitch;

    s->spin += SPIN_RATE * t->dt;
    s->flash = SDL_max(0.0f, s->flash - t->dt / FLASH_TIME);
    if (input_pressed(in, ACTION_FIRE)) {
        s->color = (s->color + 1) % COLOR_COUNT;
        s->flash = 1.0f;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->color, SQUARE_X);   /* a sound, panned to the square */
    }

    /* MOVE turns the cube (MOVE_Y is -1 for W: up turns it up); left alone it drifts. */
    const bool held = in->move_x != 0.0f || in->move_y != 0.0f;
    s->cube_yaw += (held ? in->move_x * TURN_RATE : DRIFT_RATE) * t->dt;
    s->cube_pitch += in->move_y * TURN_RATE * t->dt;
    wrap_turn(&s->spin, &s->prev_spin);
    wrap_turn(&s->cube_yaw, &s->prev_cube_yaw);
    wrap_turn(&s->cube_pitch, &s->prev_cube_pitch);
}

/* The 2D half: a square of neon lines in screen units, a smaller one turning
 * the other way inside it, and a ring that grows out as a flash fades. */
static void draw_square(const LabHello *s, Renderer *r, float alpha)
{
    const float spin = s->prev_spin + (s->spin - s->prev_spin) * alpha;
    const Color c = COLORS[s->color];
    const Vec2 at = vec2(SQUARE_X, SQUARE_Y);
    neon_ngon(r, at, SQUARE_SIZE, 4, spin, LINE_WIDTH * 1.5f, color_scale(c, 1.0f + s->flash));
    neon_ngon(r, at, SQUARE_SIZE * 0.55f, 4, -spin * 1.5f, LINE_WIDTH, color_scale(c, 0.6f));
    if (s->flash > 0.0f) {
        neon_ring(r, at, SQUARE_SIZE * (1.6f - 0.5f * s->flash), 48, LINE_WIDTH, color_scale(c, s->flash));
    }
}

/* The 3D half: a camera of its own, looking north at the cube, its picture
 * centred on the right half of the screen. */
static void draw_cube(const LabHello *s, Renderer *r, float alpha)
{
    View3 v;
    view3_init(&v, vec3(0.0f, 0.0f, -CUBE_DIST), 0.0f, 0.0f, VIEW_FOV, vec2((float)GAME_WIDTH, (float)GAME_HEIGHT), vec2(CUBE_X, CUBE_Y), 0.1f);
    const float yaw = s->prev_cube_yaw + (s->cube_yaw - s->prev_cube_yaw) * alpha;
    const float pitch = s->prev_cube_pitch + (s->cube_pitch - s->prev_cube_pitch) * alpha;
    const Basis3 turn = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    /* The palette is a local array: mesh3_draw_oriented only reads it during the call. */
    const Color palette[2] = { CUBE_FILL, COLORS[s->color] };
    Mesh3OrientedStyle style = mesh3_oriented_style_default();
    style.base.palette = palette;
    style.base.line_width = LINE_WIDTH;
    style.base.brightness = 1.0f + 0.5f * s->flash;
    mesh3_draw_oriented(r, &v, &CUBE, vec3(0.0f, 0.0f, 0.0f), CUBE_SCALE, &turn, &style);
}

static void lab_hello_draw(const LabHello *s, Renderer *r, float alpha, float time)
{
    (void)time;   /* the lab's clock: unused here, the state has the angles */
    draw_square(s, r, alpha);
    draw_cube(s, r, alpha);
    char text[64];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "FIRE: A NEW COLOUR  %d", s->presses);
    font_draw_text(r, text, vec2(SQUARE_X, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, HELP);
    font_draw_text(r, "MOVE: TURN THE CUBE", vec2(CUBE_X, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, HELP);
}

static void lab_hello_bot(const LabHello *s, Input *in, Uint64 tick)
{
    (void)s;   /* this bot needs nothing from the state; most read it to aim */
    in->down[ACTION_FIRE] = (tick % 50) < 3;   /* a short tap every 50 ticks */
    in->axis[AXIS_MOVE_X] = ((tick / 150) % 2 == 0) ? 0.7f : -0.7f;
    in->axis[AXIS_MOVE_Y] = ((tick / 220) % 3 == 0) ? -0.5f : 0.0f;
}

/* The HELLO lab's own checks, run by the labs.core test after the checks
 * every lab gets (played twice from one seed, drawn): FIRE recolours, MOVE
 * turns the cube. A new lab's own check looks like this one. */
static void lab_hello_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("hello"), 1, LAB_TEST_TICKS);
    const LabHello *s = LAB_AS(LabHello, &run.state);
    CHECK(s->presses > 0 && run.events_seen == s->presses);   /* one ping a press */
    /* The bot taps FIRE every 50 ticks, from tick 0; each tap is one press. */
    CHECK(s->presses == (LAB_TEST_TICKS + 49) / 50);
    /* The cube turned (the bot holds MOVE) and its angles stay within a turn. */
    CHECK(s->cube_yaw != 0.6f && SDL_fabsf(s->cube_yaw) <= 2.0f * SDL_PI_F && SDL_fabsf(s->cube_pitch) <= 2.0f * SDL_PI_F);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(hello, LabHello, "HELLO", "THE LABS THEMSELVES: A 2D SHAPE AND A 3D CUBE", "basics", lab_hello_check);
