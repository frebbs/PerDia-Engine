/* =============================================================================
 * input/pointer_stick.h: the pointer as a joystick (steering on a trackpad)
 *
 * The engine reads the pointer two ways. Its PLACE (Input.mouse_x /
 * mouse_y, in the 1920 x 1080 screen's units) and, while it is captured
 * for mouse-look, its MOTION (Input.mouse_dx / mouse_dy). Mouse-look turns
 * the view by how far the mouse moved: right on a mouse, but on a trackpad
 * a long turn means swiping again and again. A POINTER STICK reads the
 * place instead, as a joystick's tilt: how far the pointer sits from a
 * centre (the screen's middle) sets how fast to turn, so a turn is HELD
 * with the finger still.
 *
 *   - inside the dead zone ('dead' units round the centre): no turn;
 *   - from there out to 'reach': 0..1, bent by 'curve' (1 straight, 2
 *     gentle near the middle and fast at the edge);
 *   - past 'reach': a full turn (1).
 * The zone is ROUND: the length of the offset is bent, then shared out
 * along its direction, so a diagonal is no stronger than straight on.
 * Each axis gives -1..1: x + is right, y + is DOWN the screen (screen
 * units; a flight game that wants "pointer up: nose up" uses -y or its
 * pitch's own sign).
 *
 * The pattern: pure maths on values (no state, nothing kept, no SDL
 * window). The game passes the place (or the Input) and a style it owns,
 * usually filled from its tuning; the answer adds to the keys' and the
 * stick's axes in the game's rules. Whether the pointer is FREE (a pointer
 * stick) or CAPTURED (mouse-look) is the game's choice, while it runs:
 * the GAME_MOUSE_LOOK_ON hook (ARCHITECTURE.md; core/app.h,
 * app_mouse_look_wanted) is asked every tick of play.
 *
 * Example (from labs/game/lab_pointer_stick.c):
 *     s->pointer = vec2(in->mouse_x, in->mouse_y);
 *     const PointerStickStyle style = { .dead = DEAD, .reach = REACH, .curve = CURVES[s->curve] };
 *     return pointer_stick_from_input(in, &style);   // -1..1 each; (0, 0) until the pointer has moved
 * ============================================================================= */
#pragma once

#include "core/math.h"     /* Vec2 */
#include "input/input.h"   /* Input */

/* How the pointer's offset becomes a turn. Plain numbers, copied or held
 * by the game (often from its tuning); the functions only read them. */
typedef struct PointerStickStyle {
    float dead;    /* screen units round the centre that do nothing (>= 0) */
    float reach;   /* screen units from the centre to a full turn (more than 'dead') */
    float curve;   /* 1 = straight; more than 1: softer near the centre (kept at 0.1 or more) */
} PointerStickStyle;

/* A style that suits a 1920 x 1080 screen on a trackpad, returned by value:
 * a dead zone of 40 units, a full turn 440 units out, a curve of 1.5. */
PointerStickStyle pointer_stick_style_default(void);

/* The share of a full turn (0..1) for a pointer 'distance' screen units
 * from the centre: 0 inside the dead zone, 1 from 'reach' on, bent by the
 * curve between. The response curve itself, for drawing it or for one
 * axis on its own. */
float pointer_stick_amount(float distance, const PointerStickStyle *style);

/* The turn the pointer at 'pointer' asks for, the stick's centre at
 * 'centre' (both in screen units): each axis -1..1, x + right, y + down.
 * Never longer than 1. */
Vec2 pointer_stick_axes(Vec2 pointer, Vec2 centre, const PointerStickStyle *style);

/* pointer_stick_axes for the pointer of 'in' (mouse_x / mouse_y) about the
 * screen's middle (GAME_WIDTH / 2, GAME_HEIGHT / 2). (0, 0) until the
 * pointer has moved once (Input.mouse_seen): before that its place means
 * nothing. Read it only while the pointer is free (not captured for
 * mouse-look, where its place stands still). */
Vec2 pointer_stick_from_input(const Input *in, const PointerStickStyle *style);
