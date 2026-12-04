/* =============================================================================
 * systems/effects.h: named TIMED EFFECTS (a shield for 20 seconds, haste, a poison)
 *
 * An effect is only a clock: the seconds it still has to run. The game gives
 * each kind of effect a number (its own enum: 0 .. EFFECTS_MAX - 1), STARTS
 * one for a duration it chooses, TICKS them all down each step, and asks
 * whether one is ON (and how long is left) wherever the rules feel it. What
 * an effect DOES (more damage, no poison, a faster step) stays in the game's
 * rules: they read effects_on and change their own numbers; this file knows
 * no kind by name.
 *
 *   - effects_start sets an effect to a duration: a new one begins, one that
 *     is running is REFILLED to the full duration (never added to);
 *     effects_at_least only ever lengthens it (a shield given for a respawn
 *     must not cut short a longer one the player carries);
 *   - effects_tick counts every running effect down by dt and says which ran
 *     out in this step (so the game can emit "worn off" events), lowest
 *     number first;
 *   - effects_on and effects_left read; effects_stop ends one at once.
 *
 * Pure rules: no clock, no drawing; the same calls give the same state. The
 * state is a fixed array of floats inside an Effects, owned by the caller
 * (in a World, a player, a unit: it can be copied or saved as plain bytes;
 * sizeof is EFFECTS_MAX * 4 bytes), zero meaning off. A number out of range
 * is ignored by every call (a read says off), so a game need not check it.
 *
 * Used by labs/ (the EFFECTS lab). The pattern: a small plain struct with no
 * pointer in it, init by zeroing, and functions that take it first.
 *
 * Example (from tests/test_effects.c):
 *     enum { SHIELD, HASTE, POISON };               // the game's own kinds
 *     Effects fx;
 *     effects_clear(&fx);
 *     effects_start(&fx, SHIELD, 20.0f);            // on for 20 seconds
 *     // each tick:
 *     int ended[EFFECTS_MAX];
 *     const int n = effects_tick(&fx, dt, ended, EFFECTS_MAX);   // ended[0 .. n - 1] ran out this tick
 *     if (effects_on(&fx, SHIELD)) damage = 0;      // the rules feel it
 *     float bar = effects_left(&fx, SHIELD) / 20.0f; // the HUD's meter
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* How many kinds of effect an Effects holds (it sizes the array). */
enum { EFFECTS_MAX = 8 };

/* The clocks: left[k] is the seconds effect k still runs, 0 when it is off.
 * Plain data the caller owns; the game may read it (the HUD does), and
 * should change it only through the functions below. */
typedef struct Effects {
    float left[EFFECTS_MAX];
} Effects;

/* Switches every effect off. */
void effects_clear(Effects *e);

/* Starts effect 'id' for 'seconds' (a running one is set to that, not
 * added to). 'seconds' of 0 or less switches it off. Returns true when it
 * was off before (it BEGAN), false when it was refilled or 'id' is out of
 * range. */
bool effects_start(Effects *e, int id, float seconds);

/* Gives effect 'id' at least 'seconds': a longer one running is kept, a
 * shorter or none becomes 'seconds'. Returns true when it was off before. */
bool effects_at_least(Effects *e, int id, float seconds);

/* Ends effect 'id' now; true if it was running. No "ended" is reported for it. */
bool effects_stop(Effects *e, int id);

/* Counts every running effect down by 'dt' seconds. An effect that reaches
 * 0 is off, and its number is written to 'ended' (the caller's array, lowest
 * number first; NULL for none) while 'max' holds. Returns how many ran out
 * in this step, written or not. */
int effects_tick(Effects *e, float dt, int *ended, int max);

/* True while effect 'id' has time left; false for an 'id' out of range. */
bool effects_on(const Effects *e, int id);

/* The seconds effect 'id' still runs (0: off, or out of range). */
float effects_left(const Effects *e, int id);

/* How many effects are running. */
int effects_count_on(const Effects *e);
