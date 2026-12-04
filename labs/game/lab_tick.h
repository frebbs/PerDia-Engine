/* =============================================================================
 * game/lab_tick.h: what a lab's update is handed each tick
 *
 * A lab is a small world of its own that shows ONE engine feature. Its
 * update is a pure function of its state and a LabTick: the input, the
 * fixed step, its clock, a queue to emit events into (the engine turns them
 * into sounds) and a generator of random numbers. Nothing else: no SDL
 * clock, no window, no environment variables, so the tests run every lab
 * headless and twice over to check it repeats (tests/test_labs.c).
 *
 * This header is apart from game/lab.h because game/lab.h (the table) names
 * the LabTick in the function types of a LabDef, and a lab's header may need
 * it without the table.
 *
 * Ownership: every pointer in a LabTick is BORROWED for the length of one
 * call of lab_update. A lab reads 'in', pushes into 'events' and draws
 * numbers from 'rng', and never keeps any of the pointers. A lab that wants
 * the pointer captured for mouse-look (the engine's GAME_MOUSE_LOOK_ON
 * hook, labs_mouse_look in game/world.c) writes through 'mouse_look'.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/events.h"
#include "core/rng.h"
#include "input/input.h"

typedef struct LabTick {
    const Input *in;      /* this tick's controls: the generic actions (FIRE, ALT), the MOVE and LOOK axes, the mouse and wheel */
    float        dt;      /* seconds this tick lasts (GAME_TICK_DT) */
    float        time;    /* seconds since the lab started, before this tick */
    EventQueue  *events;  /* this tick's events: push with lab_emit */
    Rng         *rng;     /* the lab's randomness, seeded when it starts (the same seed: the same numbers) */
    bool        *mouse_look; /* a lab that captures the pointer sets *mouse_look every tick (false when it opens: free); may be NULL (the tests) */
} LabTick;

/* Pushes an event of 'type' with 'value' into the tick's queue. 'x' is
 * where on the 1920-wide screen it happens (the sound pans with it). The
 * snapshot fields every event carries (wave, lives, score) are filled with
 * the labs' fixed values; a lab is no game, so nothing it emits counts
 * towards a high score. */
void lab_emit(const LabTick *t, EventType type, int value, float x);
