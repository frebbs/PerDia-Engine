/* =============================================================================
 * tests/test_common.h: what every test program shares
 *
 * The CHECK macro and its failure counter, and the small helpers the
 * game-rule tests use to drive a World by hand: fake input, starting a game,
 * running ticks, looking for an event. Each test program is its own
 * executable (tests/test_*.c) and links test_common.c, so these are defined
 * ONCE there and only declared here.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL_stdinc.h>
#include "core/config.h"
#include "game/world.h"

/* How many CHECKs failed (test_common.c). 'extern' says "this variable
 * exists, defined in another .c file": every test file shares one counter. */
extern int g_failures;

/* Starting lives on Normal, the difficulty most tests use. */
#define NORMAL_LIVES (difficulty_profile(DIFFICULTY_NORMAL)->lives)

/* A macro rather than a function, so it can print the condition's source
 * text (#cond turns the expression into a string) and the line it's on. */
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            g_failures++;                                                  \
        }                                                                  \
    } while (0)

/* CHECK, and on a failure leave the test function at once (it must return
 * void). For a condition the next lines rely on, usually a pointer they read
 * through: CHECK alone would count the failure and go on to read through
 * NULL, a crash instead of a report (and what clang-tidy's analyser finds). */
#define REQUIRE(cond)                                                      \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            g_failures++;                                                  \
            return;                                                        \
        }                                                                  \
    } while (0)

/* True when the 'size' bytes at 'a' and 'b' are the same: BIT FOR BIT.
 * That is what a determinism test means ("one seed, one world", "the same
 * path gives the same vertices"), and it is stronger than == on floats:
 * 0.0f and -0.0f differ, and so would a NaN. So these tests compare bytes
 * on purpose, where clang-tidy's bugprone-suspicious-memory-comparison
 * would ask for a member-wise comparison (the reason it takes 'const void *').
 * Only for values whose padding bytes are known: a type with no padding,
 * or one zeroed whole (static storage, SDL_memset) and then filled field by
 * field or copied with SDL_memcpy. Padding left by a struct assignment or a
 * compound literal is unspecified and could differ between equal values. */
static inline bool same_bytes(const void *a, const void *b, size_t size)
{
    return SDL_memcmp(a, b, size) == 0;
}

/* Prints "All tests passed." or the failure count; returns main's exit code. */
int test_finish(void);

/* Starts a Classic game (the mode most tests use). */
void start_game(World *w, Uint64 seed, Difficulty d);

/* Fakes one tick of input: sets the flags directly, as input_update would. */
void fake_input(Input *in, bool fire, float move_x);

/* Runs 'ticks' ticks with no input. */
void run_ticks(World *w, Input *in, int ticks);

/* True if this tick's events include one of 'type' with 'value' (-1: any value). */
bool saw_event(const World *w, EventType type, int value);
