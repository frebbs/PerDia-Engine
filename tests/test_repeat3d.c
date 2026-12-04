/* =============================================================================
 * tests/test_repeat3d.c: a repeating track's solids built round each move,
 * with no window
 *
 * physics/repeat3d.h: the units a move may touch (in the middle, at both
 * ends of a wrapping track, with its rest), the rest as a plain box and
 * through the callback, a trace stopped by a unit's wall where the wall is
 * and passing through its opening, the hit numbers counted from first_id
 * and read back, the same solid with the same number across the wrap.
 *
 * The test is built with every game, and test_common.h brings in that
 * game's own headers: names here carry an r3_ prefix so they never clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/brush3d.h"
#include "physics/repeat3d.h"

static bool r3_near(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

/* Units of 10 m, 8 of them, on a ring of 85 m: a rest of 5 m. */
static const Repeat3Track R3_TRACK = {
    .unit_length = 10.0f, .count = 8, .period = 85.0f, .reach = 0.0f,
    .has_rest_box = true, .rest_box = { { 0.0f, 0.0f, -1.0f }, { 0.0f, 3.0f, 1.0f } },
};
static const Vec3 R3_HALF = { 0.4f, 0.9f, 0.4f };
static const int R3_FIRST = 100;   /* the level's own brushes would be 0 .. 99 */

/* Each unit: a wall across the track at its middle (x -0.25 .. 0.25), with a
 * 2 m opening (z -1 .. 1) on odd units: two boxes either side of it. Even
 * units: one wall right across (z -3 .. 3). The rest asks the callback too
 * in the second track: a low step, so it can be told apart. */
static int r3_boxes(void *user, int unit, Repeat3Box *out, int max)
{
    int *calls = user;
    (*calls)++;
    if (max < 2) return 0;
    if (unit == REPEAT3_REST) {
        out[0] = (Repeat3Box){ vec3(-1.0f, 0.0f, -3.0f), vec3(1.0f, 0.3f, 3.0f) };
        return 1;
    }
    if (unit % 2 == 1) {
        out[0] = (Repeat3Box){ vec3(-0.25f, 0.0f, -3.0f), vec3(0.25f, 3.0f, -1.0f) };
        out[1] = (Repeat3Box){ vec3(-0.25f, 0.0f, 1.0f), vec3(0.25f, 3.0f, 3.0f) };
        return 2;
    }
    out[0] = (Repeat3Box){ vec3(-0.25f, 0.0f, -3.0f), vec3(0.25f, 3.0f, 3.0f) };
    return 1;
}

static Trace3 r3_trace(const Repeat3Track *track, Vec3 s, Vec3 e, int *calls)
{
    Trace3 t;
    brush3_trace_begin(&t);
    repeat3_trace(track, r3_boxes, calls, s, e, R3_HALF, &t, R3_FIRST);
    brush3_trace_finish(&t, s, e);
    return t;
}

/* The units near a move: in the middle, across the wrap at both ends, and the rest. */
static void test_units_near(void)
{
    Repeat3Near near[REPEAT3_MAX_NEAR];
    /* In the middle of unit 3 (30 .. 40), moving 2 m: unit 3 alone. */
    int n = repeat3_units_near(&R3_TRACK, vec3(33, 1, 0), vec3(35, 1, 0), R3_HALF, near, REPEAT3_MAX_NEAR);
    CHECK(n == 1 && near[0].unit == 3 && r3_near(near[0].offset, 35.0f, 1e-4f));
    /* Across a unit's end: 3 and 4. */
    n = repeat3_units_near(&R3_TRACK, vec3(38, 1, 0), vec3(41, 1, 0), R3_HALF, near, REPEAT3_MAX_NEAR);
    CHECK(n == 2 && near[0].unit == 3 && near[1].unit == 4);
    /* Near x = 0: unit 0 here, and the rest one period back, ending at 0 (80 - 85 .. 85 - 85). */
    n = repeat3_units_near(&R3_TRACK, vec3(0.5f, 1, 0), vec3(0.2f, 1, 0), R3_HALF, near, REPEAT3_MAX_NEAR);
    CHECK(n == 2 && near[0].unit == REPEAT3_REST && r3_near(near[0].offset, -2.5f, 1e-4f));
    CHECK(near[1].unit == 0 && r3_near(near[1].offset, 5.0f, 1e-4f));
    /* Near the period's end (84.8): the rest here, unit 0 one period on (at 85 .. 95). */
    n = repeat3_units_near(&R3_TRACK, vec3(84.0f, 1, 0), vec3(84.8f, 1, 0), R3_HALF, near, REPEAT3_MAX_NEAR);
    CHECK(n == 2 && near[0].unit == REPEAT3_REST && r3_near(near[0].offset, 82.5f, 1e-4f));
    CHECK(near[1].unit == 0 && r3_near(near[1].offset, 90.0f, 1e-4f));
    /* The last unit and the rest. */
    n = repeat3_units_near(&R3_TRACK, vec3(79.0f, 1, 0), vec3(81.0f, 1, 0), R3_HALF, near, REPEAT3_MAX_NEAR);
    CHECK(n == 2 && near[0].unit == 7 && near[1].unit == REPEAT3_REST);
    CHECK(r3_near(repeat3_rest_half_length(&R3_TRACK), 2.5f, 1e-4f));
    /* No wrap: nothing past the ends, no rest. */
    Repeat3Track open = R3_TRACK;
    open.period = 0.0f;
    n = repeat3_units_near(&open, vec3(0.5f, 1, 0), vec3(0.2f, 1, 0), R3_HALF, near, REPEAT3_MAX_NEAR);
    CHECK(n == 1 && near[0].unit == 0 && repeat3_rest_half_length(&open) == 0.0f);
    CHECK(repeat3_units_near(&open, vec3(-50, 1, 0), vec3(-40, 1, 0), R3_HALF, near, REPEAT3_MAX_NEAR) == 0);
    CHECK(repeat3_units_near(&open, vec3(1e9f, 1, 0), vec3(1e9f, 1, 0), R3_HALF, near, REPEAT3_MAX_NEAR) == 0);
    /* The reach widens it; 'max' caps it. */
    open.reach = 1.0f;
    n = repeat3_units_near(&open, vec3(15, 1, 0), vec3(19.0f, 1, 0), R3_HALF, near, REPEAT3_MAX_NEAR);
    CHECK(n == 2 && near[0].unit == 1 && near[1].unit == 2);
    CHECK(repeat3_units_near(&open, vec3(5, 1, 0), vec3(75, 1, 0), R3_HALF, near, 3) == 3);
}

/* Traces: stopped by a wall where it stands, through an opening, the
 * numbers from first_id, the same wall's number across the wrap. */
static void test_trace(void)
{
    int calls = 0;
    /* Unit 2 (an even one: a wall right across at x = 25): stopped short of it. */
    Trace3 t = r3_trace(&R3_TRACK, vec3(22, 1, 0), vec3(28, 1, 0), &calls);
    CHECK(t.fraction < 1.0f && r3_near(t.end.x, 25.0f - 0.25f - R3_HALF.x, 0.01f) && t.normal.x < -0.99f);
    CHECK(t.hit == R3_FIRST + 2 * REPEAT3_MAX_UNIT_BOXES + 0);
    int unit = -9, box = -9;
    CHECK(repeat3_hit_unit(&R3_TRACK, R3_FIRST, t.hit, &unit, &box) && unit == 2 && box == 0);
    CHECK(!repeat3_hit_unit(&R3_TRACK, R3_FIRST, 5, &unit, NULL) && !repeat3_hit_unit(&R3_TRACK, R3_FIRST, -1, &unit, NULL));
    CHECK(calls == 1);   /* one unit asked */
    /* Unit 3 (odd: an opening at z -1 .. 1): through it along z = 0, stopped beside it at z = 2. */
    t = r3_trace(&R3_TRACK, vec3(32, 1, 0), vec3(38, 1, 0), &calls);
    CHECK(t.fraction == 1.0f && t.hit == -1 && r3_near(t.end.x, 38.0f, 1e-4f));
    t = r3_trace(&R3_TRACK, vec3(32, 1, 2), vec3(38, 1, 2), &calls);
    CHECK(t.fraction < 1.0f && t.hit == R3_FIRST + 3 * REPEAT3_MAX_UNIT_BOXES + 1);
    /* The rest as a plain box: it fills the track's 80 .. 85 up to 3 m, so a move into it stops at 80. */
    t = r3_trace(&R3_TRACK, vec3(78, 1, 0), vec3(83, 1, 0), &calls);
    CHECK(t.fraction < 1.0f && r3_near(t.end.x, 80.0f - R3_HALF.x, 0.01f));
    CHECK(repeat3_hit_unit(&R3_TRACK, R3_FIRST, t.hit, &unit, &box) && unit == REPEAT3_REST && box == 0);
    /* Across the wrap: unit 0's wall (x = 5) met from x = 84 moving on to 92 (that is, 7 on the next turn)... */
    t = r3_trace(&R3_TRACK, vec3(84.0f, 4, 0), vec3(92.0f, 4, 0), &calls);   /* above the rest box: y 4 */
    const int wall0 = R3_FIRST + 0 * REPEAT3_MAX_UNIT_BOXES;
    CHECK(t.fraction == 1.0f);   /* 3 m walls: y 4's box (3.1 .. 4.9) clears them */
    t = r3_trace(&R3_TRACK, vec3(86.5f, 1, 0), vec3(92.0f, 1, 0), &calls);
    CHECK(t.hit == wall0 && r3_near(t.end.x, 90.0f - 0.25f - R3_HALF.x, 0.01f));
    /* ... and met here from x = 2: the same number. */
    t = r3_trace(&R3_TRACK, vec3(1.5f, 1, 0), vec3(7.0f, 1, 0), &calls);
    CHECK(t.hit == wall0 && r3_near(t.end.x, 5.0f - 0.25f - R3_HALF.x, 0.01f));
    /* Unit 7's wall beside its opening (x = 75, z = 2) met from x = -8 (77 one period back) going down: the copy behind. */
    t = r3_trace(&R3_TRACK, vec3(-8.0f, 1, 2), vec3(-12.0f, 1, 2), &calls);
    CHECK(t.hit == R3_FIRST + 7 * REPEAT3_MAX_UNIT_BOXES + 1 && r3_near(t.end.x, -10.0f + 0.25f + R3_HALF.x, 0.01f));
    /* The rest through the callback: its low step, 2 m long, at 81.5 .. 83.5. */
    Repeat3Track asks = R3_TRACK;
    asks.has_rest_box = false;
    t = r3_trace(&asks, vec3(80.6f, 1.5f, 0), vec3(84.0f, 1.5f, 0), &calls);
    CHECK(t.fraction == 1.0f);   /* the step (0.3 high) is lower than the box's bottom (0.6) */
    t = r3_trace(&asks, vec3(80.6f, 0.5f, 0), vec3(84.0f, 0.5f, 0), &calls);
    CHECK(t.fraction < 1.0f && r3_near(t.end.x, 81.5f - R3_HALF.x, 0.01f));
    CHECK(repeat3_hit_unit(&asks, R3_FIRST, t.hit, &unit, NULL) && unit == REPEAT3_REST);
}

int main(void)
{
    printf("test_repeat3d\n");
    test_units_near();
    test_trace();
    return test_finish();
}
