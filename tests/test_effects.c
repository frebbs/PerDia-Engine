/* =============================================================================
 * tests/test_effects.c: named timed effects (systems/effects.h), no window
 *
 * Start and refill, never added to; at_least never shortens; the tick counts
 * down and reports which ran out, lowest first, even when the caller's list is
 * short; out-of-range numbers are ignored; the same calls give the same
 * bytes. Names carry an fx_ prefix (this test is built with every game).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/effects.h"

enum { FX_SHIELD = 0, FX_HASTE = 1, FX_POISON = 5 };

static bool fx_near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-4f;
}

static void test_start_refill(void)
{
    Effects e;
    effects_clear(&e);
    CHECK(!effects_on(&e, FX_SHIELD) && effects_left(&e, FX_SHIELD) == 0.0f && effects_count_on(&e) == 0);
    CHECK(effects_start(&e, FX_SHIELD, 20.0f));                    /* began */
    CHECK(effects_on(&e, FX_SHIELD) && fx_near(effects_left(&e, FX_SHIELD), 20.0f) && effects_count_on(&e) == 1);
    (void)effects_tick(&e, 5.0f, NULL, 0);
    CHECK(fx_near(effects_left(&e, FX_SHIELD), 15.0f));
    CHECK(!effects_start(&e, FX_SHIELD, 20.0f));                   /* refilled, not began */
    CHECK(fx_near(effects_left(&e, FX_SHIELD), 20.0f));            /* to the duration, not 35 */
    CHECK(!effects_at_least(&e, FX_SHIELD, 3.0f) && fx_near(effects_left(&e, FX_SHIELD), 20.0f));   /* never shortens */
    CHECK(effects_at_least(&e, FX_HASTE, 3.0f) && fx_near(effects_left(&e, FX_HASTE), 3.0f));       /* began at the least */
    CHECK(!effects_at_least(&e, FX_HASTE, 8.0f) && fx_near(effects_left(&e, FX_HASTE), 8.0f));      /* lengthened */
    CHECK(!effects_start(&e, FX_HASTE, 0.0f) && !effects_on(&e, FX_HASTE));                          /* 0 seconds: off */
    CHECK(effects_stop(&e, FX_SHIELD) && !effects_on(&e, FX_SHIELD) && !effects_stop(&e, FX_SHIELD));
}

static void test_tick_ends(void)
{
    Effects e;
    effects_clear(&e);
    (void)effects_start(&e, FX_POISON, 1.0f);
    (void)effects_start(&e, FX_SHIELD, 1.0f);
    (void)effects_start(&e, FX_HASTE, 3.0f);
    int ended[EFFECTS_MAX];
    CHECK(effects_tick(&e, 0.5f, ended, EFFECTS_MAX) == 0 && effects_count_on(&e) == 3);
    CHECK(effects_tick(&e, 0.5f, ended, EFFECTS_MAX) == 2);        /* two ran out in this step */
    CHECK(ended[0] == FX_SHIELD && ended[1] == FX_POISON);         /* lowest number first */
    CHECK(!effects_on(&e, FX_SHIELD) && !effects_on(&e, FX_POISON) && effects_on(&e, FX_HASTE) && fx_near(effects_left(&e, FX_HASTE), 2.0f));
    CHECK(effects_tick(&e, 0.5f, ended, EFFECTS_MAX) == 0);        /* a spent effect never ends twice */
    /* A short list: the count is still whole, only the first are written. */
    effects_clear(&e);
    (void)effects_start(&e, FX_SHIELD, 0.1f);
    (void)effects_start(&e, FX_POISON, 0.1f);
    ended[0] = -1;
    ended[1] = -1;
    CHECK(effects_tick(&e, 1.0f, ended, 1) == 2 && ended[0] == FX_SHIELD && ended[1] == -1);
    (void)effects_start(&e, FX_SHIELD, 0.1f);
    CHECK(effects_tick(&e, 1.0f, NULL, 0) == 1);                   /* no list at all */
    /* A step longer than the time left ends it exactly once, at 0 not below. */
    (void)effects_start(&e, FX_HASTE, 0.25f);
    CHECK(effects_tick(&e, 10.0f, ended, EFFECTS_MAX) == 1 && effects_left(&e, FX_HASTE) == 0.0f);
}

static void test_out_of_range_and_bytes(void)
{
    Effects e;
    effects_clear(&e);
    Effects before = e;
    CHECK(!effects_start(&e, -1, 5.0f) && !effects_start(&e, EFFECTS_MAX, 5.0f) && !effects_at_least(&e, 99, 5.0f) && !effects_stop(&e, -3));
    CHECK(!effects_on(&e, -1) && !effects_on(&e, EFFECTS_MAX) && effects_left(&e, EFFECTS_MAX) == 0.0f);
    CHECK(SDL_memcmp(&before, &e, sizeof e) == 0);                  /* nothing was written */
    /* The same calls, the same bytes (a World that holds one is compared byte for byte). */
    Effects a, b;
    effects_clear(&a);
    effects_clear(&b);
    for (int t = 0; t < 100; t++) {
        if (t % 17 == 0) {
            (void)effects_start(&a, t % 4, 1.0f + (float)(t % 3));
            (void)effects_start(&b, t % 4, 1.0f + (float)(t % 3));
        }
        (void)effects_tick(&a, 1.0f / 60.0f, NULL, 0);
        (void)effects_tick(&b, 1.0f / 60.0f, NULL, 0);
    }
    CHECK(SDL_memcmp(&a, &b, sizeof a) == 0);
}

int main(void)
{
    printf("test_effects\n");
    test_start_refill();
    test_tick_ends();
    test_out_of_range_and_bytes();
    return test_finish();
}
