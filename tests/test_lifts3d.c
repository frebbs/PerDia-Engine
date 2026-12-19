/* =============================================================================
 * tests/test_lifts3d.c: lifts that carry bodies (systems/lifts3d.h), with no window
 *
 * A platform in a floor, one stop 3 m up, and a body as a box: a RIDE lift
 * goes up when the body steps on, carries it (the carry added to the body's
 * feet each tick, as a game does) and comes home once the body has stepped
 * off; a lift coming down onto a body turns back (REVERSE) or presses on it
 * with CRUSH events; a rider that would be carried into a ceiling stops it;
 * a LOOP lift goes back and forth by itself; and the walking map's answers
 * (the floors at every stop, a barrier at each stop it is not resting at).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/lifts3d.h"

static const float LF_DT = 1.0f / 60.0f;

/* A body standing with its feet at 'feet': a 0.8 x 1.8 box. */
static Lift3Body lf_body(Vec3 feet, int id)
{
    return (Lift3Body){ vec3(feet.x - 0.4f, feet.y, feet.z - 0.4f), vec3(feet.x + 0.4f, feet.y + 1.8f, feet.z + 0.4f), true, id,
                        vec3(0, 0, 0), -1 };
}

/* Moves a body by its carry, as a game adds it to the feet. */
static void lf_carry(Lift3Body *b)
{
    b->lo = vec3_add(b->lo, b->carry);
    b->hi = vec3_add(b->hi, b->carry);
}

/* A lift 2 x 2 m, its top at 0.05, one stop 3 m up. */
static int lf_lift(Lifts3 *ls, Lift3Mode mode)
{
    lifts3_init(ls);
    const int k = lifts3_add(ls, vec3(-1, -0.25f, -1), vec3(1, 0.05f, 1), 0);
    CHECK(lifts3_add_stop(ls, k, vec3(0, 3.0f, 0)) == 1);
    ls->items[k].mode = mode;
    ls->items[k].wait = 0.5f;
    return k;
}

/* Runs 'seconds' with the bodies (carried); returns how many events of 'kind' came. */
static int lf_run(Lifts3 *ls, Lift3Body *b, int n, const PmoveWorld *world, float seconds, Lift3EventKind kind)
{
    int seen = 0;
    for (int t = 0; t < (int)(seconds / LF_DT + 0.5f); t++) {
        lifts3_tick(ls, b, n, world, LF_DT);
        for (int i = 0; i < n; i++) lf_carry(&b[i]);
        for (int e = 0; e < ls->event_count; e++) seen += ls->events[e].kind == kind ? 1 : 0;
    }
    return seen;
}

static void test_ride(void)
{
    static Lifts3 ls;
    const int k = lf_lift(&ls, LIFT3_RIDE);
    Lift3Body b = lf_body(vec3(5, 0, 0), 7);   /* off it */
    CHECK(lf_run(&ls, &b, 1, NULL, 1.0f, LIFT3_EV_LEFT) == 0 && ls.items[k].at == 0);
    b = lf_body(vec3(0, 0.05f, 0), 7);          /* steps on */
    CHECK(lf_run(&ls, &b, 1, NULL, 0.4f, LIFT3_EV_LEFT) == 0);   /* the wait */
    CHECK(lf_run(&ls, &b, 1, NULL, 2.0f, LIFT3_EV_ARRIVED) == 1 && ls.items[k].at == 1);
    CHECK(SDL_fabsf(b.lo.y - 3.05f) < 1e-3f && ls.items[k].relink);
    CHECK(lf_run(&ls, &b, 1, NULL, 2.0f, LIFT3_EV_LEFT) == 0);   /* ridden: it stays up */
    b = lf_body(vec3(3, 3.05f, 0), 7);          /* steps off onto a ledge */
    CHECK(lf_run(&ls, &b, 1, NULL, 0.6f, LIFT3_EV_LEFT) == 1);
    CHECK(lf_run(&ls, &b, 1, NULL, 2.0f, LIFT3_EV_ARRIVED) == 1 && ls.items[k].at == 0 && b.lo.y == 3.05f);
    CHECK(ls.dropped == 0 && lifts3_relink(&ls, NULL, NULL) == 1 && !ls.items[k].relink);
}

static void test_blocked(void)
{
    static Lifts3 ls;
    int k = lf_lift(&ls, LIFT3_CALLED);
    Lift3Body away = lf_body(vec3(9, 0, 9), 1);
    lifts3_go(&ls, k, 1);
    CHECK(lf_run(&ls, &away, 1, NULL, 2.0f, LIFT3_EV_ARRIVED) == 1);
    Lift3Body under = lf_body(vec3(0.5f, 0.0f, 0.5f), 3);   /* someone walks under it */
    lifts3_go(&ls, k, 0);
    CHECK(lf_run(&ls, &under, 1, NULL, 2.0f, LIFT3_EV_BLOCKED) == 1);
    CHECK(ls.items[k].at == 1 && ls.items[k].mover.offset.y == 3.0f);   /* back up, never into the body */
    /* A crushing lift stays pressing, an event every half a second. */
    k = lf_lift(&ls, LIFT3_CALLED);
    ls.items[k].blocked = LIFT3_CRUSH;
    ls.items[k].crush = 25;
    lifts3_go(&ls, k, 1);
    CHECK(lf_run(&ls, &away, 1, NULL, 2.0f, LIFT3_EV_ARRIVED) == 1);
    lifts3_go(&ls, k, 0);
    const int crushes = lf_run(&ls, &under, 1, NULL, 3.0f, LIFT3_EV_CRUSH);
    CHECK(crushes >= 4 && crushes <= 6 && ls.items[k].at < 0);
}

/* A ceiling 4 m up over the lift. */
static Brush3 g_ceiling;

static void lf_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    (void)user;
    brush3_trace_begin(out);
    if (brush3_trace_may_touch(&g_ceiling, start, end, half)) brush3_trace_clip(out, &g_ceiling, 0, start, end, half);
    brush3_trace_finish(out, start, end);
}

static void test_ceiling_and_loop(void)
{
    static Lifts3 ls;
    brush3_box(&g_ceiling, vec3(-5, 4.0f, -5), vec3(5, 5.0f, 5), 0);
    const PmoveWorld world = { lf_trace, NULL };
    int k = lf_lift(&ls, LIFT3_CALLED);
    Lift3Body b = lf_body(vec3(0, 0.05f, 0), 2);
    lifts3_go(&ls, k, 1);
    CHECK(lf_run(&ls, &b, 1, &world, 3.0f, LIFT3_EV_BLOCKED) >= 1);
    CHECK(b.hi.y <= 4.0f + 1e-3f);   /* never carried into the ceiling */
    /* A loop goes up and down by itself. */
    k = lf_lift(&ls, LIFT3_LOOP);
    Lift3Body away = lf_body(vec3(9, 0, 9), 1);
    CHECK(lf_run(&ls, &away, 1, NULL, 8.0f, LIFT3_EV_ARRIVED) >= 3 && k == 0);
}

static void test_nav_answers(void)
{
    static Lifts3 ls;
    const int k = lf_lift(&ls, LIFT3_CALLED);
    float tops[4];
    CHECK(lifts3_floors(&ls, 0.0f, 0.0f, tops, 4) == 2 && tops[0] == 0.05f && tops[1] == 3.05f);
    CHECK(lifts3_floors(&ls, 3.0f, 0.0f, tops, 4) == 0);
    Vec3 lo, hi;
    CHECK(!lifts3_barrier(&ls, k * LIFTS3_STOPS + 0, &lo, &hi));   /* it rests at stop 0 */
    CHECK(lifts3_barrier(&ls, k * LIFTS3_STOPS + 1, &lo, &hi) && lo.y > 3.05f && hi.y < 4.0f);
    CHECK(!lifts3_barrier(&ls, k * LIFTS3_STOPS + 2, &lo, &hi) && lifts3_barrier_count() == LIFTS3_MAX * LIFTS3_STOPS);
}

int main(void)
{
    printf("test_lifts3d\n");
    test_ride();
    test_blocked();
    test_ceiling_and_loop();
    test_nav_answers();
    return test_finish();
}
