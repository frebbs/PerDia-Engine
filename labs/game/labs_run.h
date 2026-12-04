/* =============================================================================
 * game/labs_run.h: what a lab's self-check (and the labs test) uses to play
 * a lab headless
 *
 * A lab's file ends with its LAB_DEFINE and, if it wants one, a check
 * function: a void function with no argument that plays the lab with its bot
 * (run_lab), draws it into a collecting renderer (draw_lab: no window, no GPU)
 * and CHECKs what it reached. The labs test (tests/test_labs.c) calls every
 * lab's check and adds the failures to its own count.
 *
 * Why this is in the program and not in tests/: a lab's check belongs to the
 * lab's file, which is compiled into perdia_labs. The checks cost the program
 * a little code and no time unless the test runs them.
 *
 * CHECK is the tests' macro of the same name (tests/test_common.h) counting
 * into lab_check_failures() instead of the test's own counter; a test file
 * that includes test_common.h first keeps ITS CHECK (the guard below).
 *
 * The big things (a LabRun holds a whole LabState, a World more) are the
 * caller's 'static' variables: too big for the stack.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/events.h"
#include "core/rng.h"
#include "game/lab.h"
#include "game/world.h"
#include "render/renderer.h"

enum { LAB_TEST_TICKS = GAME_TICK_RATE * 10 };   /* ten seconds of play */

/* One lab played on its own, as the World would play it. */
typedef struct LabRun {
    LabState   state;
    Rng        rng;
    EventQueue events;
    Input      in;
    int        events_seen;    /* all the ticks' events, added up */
    int        events_dropped; /* events the queue had no room for: should stay 0 */
} LabRun;

/* Starts lab 'id' in 'run' from 'seed' and plays 'ticks' ticks with its bot. */
void run_lab(LabRun *run, LabId id, Uint64 seed, int ticks);

/* Draws lab 'id' into a collecting renderer; returns its counts. */
RendererStats draw_lab(LabId id, const LabState *s);

/* Starts a World on the first lab (the demo off), from 'seed'. */
void lab_world_start(World *w, Uint64 seed);

/* One World tick with action 'a' held (and nothing else); one with nothing
 * held and the menu's up / down at 'menu_y'. */
void lab_world_press(World *w, Input *in, Action a);
void lab_world_idle(World *w, Input *in, float menu_y);

/* The failed CHECKs so far (all checks of all labs), and a report of one. */
int  lab_check_failures(void);
void lab_check_fail(const char *file, int line, const char *condition);

#ifndef CHECK
#define CHECK(cond)                                         \
    do {                                                    \
        if (!(cond)) lab_check_fail(__FILE__, __LINE__, #cond); \
    } while (0)
/* CHECK, and on a failure leave the check function at once (it returns void). */
#define REQUIRE(cond)                                       \
    do {                                                    \
        if (!(cond)) {                                      \
            lab_check_fail(__FILE__, __LINE__, #cond);      \
            return;                                         \
        }                                                   \
    } while (0)
#endif
