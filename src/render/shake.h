/* =============================================================================
 * render/shake.h: screen shake from "trauma"
 *
 * Hits, deaths and explosions ADD trauma (0 .. a cap, usually 1); every tick
 * it fades by a rate; when drawing, the screen (or a 3D camera's eye) is
 * moved by an offset of trauma SQUARED times the farthest shake, times the
 * player's shake setting (accessibility: 0 = none). Squaring keeps small
 * knocks subtle while big hits really kick.
 *
 * The offset is a wobble of sine waves of a time the game passes in, so it
 * is smooth between frames and drawing never changes the game's state (no
 * random numbers). Two wobbles exist, because games grew two:
 *   SHAKE_WOBBLE_SINE     one wave per axis: sin(t x 91), cos(t x 73)
 *   SHAKE_WOBBLE_LAYERED  two waves per axis at unrelated rates, a jitter
 *                         that does not repeat, scaled back by 1.5
 *
 * A Shake is a few bytes owned by the game: embed it in the World. It is
 * zero-initialisation friendly: a World cleared with memset (or "= {0}")
 * holds a Shake with no trauma, the SINE wobble and no floor, which is the
 * usual style; a game wanting the other style sets the two style fields
 * after clearing. The trauma is game state (it changes in the fixed ticks
 * and replays the same); the style is set once.
 *
 * The numbers (cap, fade rate, farthest offset) are passed in on every
 * call rather than stored, so a game reads them from its tuning each time
 * and a live tuning change takes effect at once.
 *
 * The 2D offset goes to camera_begin (render/camera.h) or
 * renderer_set_offset; render3d/shake3d.h turns it into a 3D eye offset.
 *
 * Used by all the example games (sample, arena, rooms, orbit, halls). The
 * pattern: a small value struct embedded in the World, changed by plain
 * functions that take the tuned numbers as arguments; no pool, no events.
 *
 * Example (from arena/game/world.c, world_enemies.c and world_draw.c):
 *     shake_add(&w->shake, tune.trauma_enemy, 1.0f);    // an enemy blew up
 *     shake_decay(&w->shake, tune.trauma_decay, dt);   // every tick
 *     camera_begin(&w->camera, r, alpha,
 *                  shake_offset(&w->shake, tune.shake_max, w->shake_strength, w->time));
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"

/* Which wave shake_offset uses (see the list at the top of this file). */
typedef enum ShakeWobble {
    SHAKE_WOBBLE_SINE = 0,   /* the zero value: the usual one */
    SHAKE_WOBBLE_LAYERED,    /* two unrelated waves per axis, scaled back by 1.5 */
} ShakeWobble;

/* The shake state: one float of trauma and two style fields. All zero is
 * a valid, still Shake. */
typedef struct Shake {
    float       trauma;       /* state: 0 .. the cap given to shake_add */
    ShakeWobble wobble;       /* style: which wave shake_offset draws */
    bool        floor_zero;   /* style: shake_add also keeps trauma at 0 or more (a negative amount stops there) */
} Shake;

/* 's' is changed in place. Adds 'amount' of trauma, never above 'cap' (1 for most games). With
 * floor_zero it is clamped to 0 .. cap. */
void shake_add(Shake *s, float amount, float cap);

/* One tick of fading: 'rate' trauma per second, never below 0. */
void shake_decay(Shake *s, float rate, float dt);

/* 's' is only read (const). How far the shake moves things now: trauma x trauma x 'max_offset' x
 * 'strength' (the player's setting, 0..1), multiplied in that order. */
float shake_amount(const Shake *s, float max_offset, float strength);

/* The offset to draw with at time 't' (seconds; the World's clock, or for a
 * smooth wobble between ticks, (tick + alpha) x the tick's length). Zero
 * when there is no shake. */
Vec2 shake_offset(const Shake *s, float max_offset, float strength, float t);
