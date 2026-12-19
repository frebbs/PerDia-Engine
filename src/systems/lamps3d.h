/* =============================================================================
 * systems/lamps3d.h: a level's lights with a state and a pattern over time
 *
 * The lit pass (render3d/depth3d_lights.h) draws whatever lamps it is handed
 * each frame; it keeps nothing. A level's lamps that LIVE (a room's lights a
 * switch turns on, a broken tube that flickers, a warning lamp that pulses,
 * an alarm's strobe, lights that fade up as the player walks in) are kept
 * here, on the WORLD's side, as plain data the rules change: each Lamp3 is a
 * Depth3Lamp at full strength, whether it is ON, how far its fade has come,
 * and a PATTERN. lamps3_feed then hands the lit pass each lamp that is lit,
 * its colour scaled by its brightness now. The lit pass itself is untouched.
 *
 * THE PATTERNS (Lamp3Pattern), with 'rate' and 'depth' (how far it dims):
 *   STEADY   always full;
 *   FLICKER  a new random level 'rate' times a second, eased between: a
 *            worn tube, a fire's glow;
 *   PULSE    a smooth swell and fall, 'rate' times a second;
 *   STROBE   a short flash (a fifth of each cycle), 'rate' times a second.
 * DETERMINISTIC: the pattern is a function of the pool's TICK COUNT (an
 * integer, kept here) times the tick's length and the lamp's SEED (through
 * core/hash.h), never of a wall clock or an accumulated float: the same
 * ticks give the same light, a replay and a loaded save included.
 * THE FADE: on and off are not instant when 'fade' is above 0: the lamp's
 * level moves towards 1 (on) or 0 (off) by dt / fade a tick.
 *
 * The pattern: a fixed pool owned by the caller (plain data, no pointers:
 * a snapshot keeps it as bytes); add (or lamps3_add_level from a level
 * text's light lines, systems/links3d.h), lamps3_tick in the world's tick,
 * lamps3_feed between depth3_begin and depth3_end. Links (systems/links3d.h)
 * turn lamps on and off through lamps3_set.
 *
 * Example (from labs/game/lab_links.c and halls/game/world_draw.c):
 *     lamps3_tick(&s->lamps, t->dt);                // in the tick
 *     (void)lamps3_feed(&s->lamps, d, alpha);       // every lit lamp into this frame
 *     // or one at a time, into a scene's own lights:
 *     Depth3Lamp lamp;
 *     if (lamps3_lamp(lamps, best, alpha, &lamp)) add_light(s, lamp.light.pos, lamp.light.radius, lamp.light.color);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render3d/depth3d_lights.h"   /* Depth3Lamp, depth3_add_light */

enum {
    LAMPS3_MAX = 256,     /* lamps a Lamps3 holds */
};

/* How a lamp's brightness moves over time (Lamp3.pattern). */
typedef enum Lamp3Pattern {
    LAMP3_STEADY,
    LAMP3_FLICKER,
    LAMP3_PULSE,
    LAMP3_STROBE,
    LAMP3_PATTERN_COUNT
} Lamp3Pattern;

/* One lamp of the pool. */
typedef struct Lamp3 {
    bool         active;
    Depth3Lamp   lamp;          /* at full strength: its place, reach, colour, a spot's cone */
    Lamp3Pattern pattern;
    float        rate;          /* the pattern's changes (flicker) or cycles (pulse, strobe) a second */
    float        depth;         /* 0..1: how far the pattern dims it at its lowest */
    Uint32       seed;          /* its own flicker, and where in its cycle it starts */
    float        fade;          /* seconds to fade fully on or off; 0: at once */
    bool         on;
    float        level, prev_level;   /* 0 dark .. 1 full: the fade, now and a tick ago */
} Lamp3;

/* The pool: its lamps and the ticks counted (the patterns' clock). */
typedef struct Lamps3 {
    Lamp3  items[LAMPS3_MAX];
    int    count;
    Uint32 ticks;         /* lamps3_tick calls since lamps3_init */
    float  tick_dt;       /* the last tick's length, seconds (the patterns' clock is ticks * tick_dt) */
    int    dropped;       /* lamps refused (full): should stay 0 */
} Lamps3;

/* Empties 'ls'. */
void lamps3_init(Lamps3 *ls);

/* Adds a lamp shining as 'lamp' (copied) at full strength, STEADY, on or
 * off and already faded there. Its seed is its index. Returns its index,
 * -1 if full. Change the pattern's fields in ls->items[k] afterwards. */
int lamps3_add(Lamps3 *ls, const Depth3Lamp *lamp, bool on);

/* One tick: counts it (the patterns' clock) and moves every fade. */
void lamps3_tick(Lamps3 *ls, float dt);

/* Turns lamp 'k' on or off (it fades there at its 'fade'). Out of range: nothing. */
void lamps3_set(Lamps3 *ls, int k, bool on);

/* Gives lamp 'k' the pattern 'pattern' (one out of range: STEADY). */
void lamps3_set_pattern(Lamps3 *ls, int k, Lamp3Pattern pattern);

/* The pattern's factor 0..1 for 'l' at 'seconds' on the patterns' clock (pure). */
float lamp3_pattern_at(const Lamp3 *l, float seconds);

/* How bright lamp 'k' is between the last tick and this ('alpha' 0..1):
 * its fade times its pattern, 0 dark .. 1 full. 0 for a 'k' out of range. */
float lamps3_brightness(const Lamps3 *ls, int k, float alpha);

/* Lamp 'k' as the lit pass takes it, its colour scaled by its brightness,
 * into '*out'. False (and '*out' left alone) when it is dark. */
bool lamps3_lamp(const Lamps3 *ls, int k, float alpha, Depth3Lamp *out);

/* Every lamp that is lit into this frame of 'd' (depth3_add_light, between
 * depth3_begin and depth3_end). Returns how many were handed over. */
int lamps3_feed(const Lamps3 *ls, Depth3 *d, float alpha);
