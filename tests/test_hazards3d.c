/* =============================================================================
 * tests/test_hazards3d.c: explosive barrels (systems/hazards3d.h), no window
 *
 * A shot barrel's fuse is lit and it goes off; its blast lights the barrels
 * in reach and they go off a moment later, one after another down a row; a
 * barrel out of reach, or behind a wall, stands; the damage falls off from
 * the heart; the same row in another order gives the same blasts; a blast
 * from outside (a rocket) lights barrels too; the barrels stop rays and
 * boxes. Names carry an hz_ prefix (this test is built with every game).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/hazards3d.h"

static const float HZ_TICK = 1.0f / 60.0f;

typedef struct HzWorld {
    float wall_x;        /* a wall across x = wall_x (none if huge) */
    int   blasts;        /* damage callbacks */
    int   hurt;          /* the damage a body at 'body' took */
    Vec3  body;
} HzWorld;

static bool hz_open(void *user, Vec3 a, Vec3 b)
{
    const HzWorld *w = user;
    return (a.x - w->wall_x) * (b.x - w->wall_x) > 0.0f;   /* both on one side */
}

static void hz_damage(void *user, const Blast3 *b)
{
    HzWorld *w = user;
    w->blasts++;
    const Vec3 lo = vec3_sub(w->body, vec3(0.4f, 0, 0.4f)), hi = vec3_add(w->body, vec3(0.4f, 1.8f, 0.4f));
    w->hurt += hazards3_damage_to_box(b, lo, hi);
}

/* Runs ticks until nothing is lit (or 'seconds'); returns the blasts seen, their barrels in 'order'. */
static int hz_run(Hazards3 *h, const Hazards3World *w, float seconds, int *order, int max)
{
    int seen = 0;
    for (int t = 0; t < (int)(seconds / HZ_TICK); t++) {
        hazards3_tick(h, w, HZ_TICK);
        for (int e = 0; e < h->event_count; e++) {
            if (h->events[e].kind != HAZARD3_EV_BLAST) continue;
            if (order != NULL && seen < max) order[seen] = h->events[e].barrel;
            seen++;
        }
    }
    return seen;
}

static void test_chain(void)
{
    static Hazards3 h;
    hazards3_init(&h, NULL);
    HzWorld hw = { 1e9f, 0, 0, vec3(100, 0, 0) };
    const Hazards3World w = { &hw, hz_open, hz_damage };
    /* A row of five, 3 m apart (in reach of the next), and one far off. */
    for (int i = 0; i < 5; i++) (void)hazards3_add(&h, vec3((float)i * 3.0f, 0, 0), 0);
    const int far = hazards3_add(&h, vec3(40.0f, 0, 0), 0);
    hazards3_hurt(&h, 0, 5);
    CHECK(!h.barrels[0].lit && h.barrels[0].hurt_flash == 1.0f);   /* still some health */
    hazards3_hurt(&h, 0, 50);
    CHECK(h.barrels[0].lit);
    int order[8];
    const int blasts = hz_run(&h, &w, 4.0f, order, 8);
    CHECK(blasts == 5 && hw.blasts == 5);
    for (int i = 0; i < 5; i++) CHECK(order[i] == i && !h.barrels[i].active);   /* one after another down the row */
    CHECK(h.barrels[far].active && !h.barrels[far].lit);
}

static void test_shelter_and_falloff(void)
{
    static Hazards3 h;
    hazards3_init(&h, NULL);
    HzWorld hw = { 1.5f, 0, 0, vec3(2.5f, 0, 0) };   /* a wall at x = 1.5 */
    const Hazards3World w = { &hw, hz_open, hz_damage };
    (void)hazards3_add(&h, vec3(0, 0, 0), 0);
    const int behind = hazards3_add(&h, vec3(3.0f, 0, 0), 0);
    hazards3_ignite(&h, 0, 0.0f);
    CHECK(hz_run(&h, &w, 2.0f, NULL, 0) == 1 && h.barrels[behind].active);
    /* The falloff: full at the heart, none at the rim, half way between. */
    CHECK(hazards3_falloff(0.0f, 4.0f) == 1.0f && hazards3_falloff(4.0f, 4.0f) == 0.0f && SDL_fabsf(hazards3_falloff(2.0f, 4.0f) - 0.5f) < 1e-6f);
    const Blast3 b = { vec3(0, 0.5f, 0), 5.0f, 100.0f, -1, -1 };
    CHECK(hazards3_damage_to_box(&b, vec3(-0.1f, 0, -0.1f), vec3(0.1f, 1, 0.1f)) == 100);
    CHECK(hazards3_damage_to_box(&b, vec3(2.5f, 0, -0.1f), vec3(3.0f, 1, 0.1f)) == 50);
    CHECK(hazards3_damage_to_box(&b, vec3(9, 0, 0), vec3(10, 1, 1)) == 0);
    CHECK(hazards3_reaches(&w, vec3(0, 0.5f, 0), vec3(1, 0, 0), vec3(1.4f, 1, 1)) &&
          !hazards3_reaches(&w, vec3(0, 0.5f, 0), vec3(2, 0, 0), vec3(3, 1, 1)));
}

/* Barrels in a cluster, placed in two orders: the same ones go off, at the same ticks. */
static void test_order_independent(void)
{
    static Hazards3 a, b;
    hazards3_init(&a, NULL);
    hazards3_init(&b, NULL);
    static const float SPOTS[6][2] = { { 0, 0 }, { 2, 1 }, { 1, 3 }, { 4, 2 }, { 3, 5 }, { 20, 0 } };
    for (int i = 0; i < 6; i++) (void)hazards3_add(&a, vec3(SPOTS[i][0], 0, SPOTS[i][1]), 0);
    for (int i = 5; i >= 0; i--) (void)hazards3_add(&b, vec3(SPOTS[i][0], 0, SPOTS[i][1]), 0);
    hazards3_ignite(&a, 0, 0.1f);
    hazards3_ignite(&b, 5, 0.1f);   /* the same barrel, at (0, 0) */
    for (int t = 0; t < 240; t++) {
        hazards3_tick(&a, NULL, HZ_TICK);
        hazards3_tick(&b, NULL, HZ_TICK);
        for (int i = 0; i < 6; i++) {
            CHECK(a.barrels[i].active == b.barrels[5 - i].active);
            CHECK(a.barrels[i].lit == b.barrels[5 - i].lit);
        }
    }
    CHECK(!a.barrels[4].active && a.barrels[5].active);
}

static void test_rocket_and_solids(void)
{
    static Hazards3 h;
    hazards3_init(&h, NULL);
    (void)hazards3_add(&h, vec3(0, 0, 0), 7);
    hazards3_blast(&h, NULL, vec3(2.0f, 0.5f, 0), 4.0f, 50.0f, 3);
    CHECK(h.event_count >= 2 && h.barrels[0].lit);
    CHECK(h.events[0].kind == HAZARD3_EV_BLAST && h.events[0].blast.source == 3 && h.events[0].barrel == -1);
    /* A ray along x meets the barrel's side. */
    float t = 0.0f;
    Vec3 n = vec3(0, 0, 0);
    CHECK(hazards3_ray(&h, vec3(-5, 0.5f, 0), vec3(5, 0.5f, 0), &t, &n) == 0 && SDL_fabsf(t - (5.0f - 0.34f) / 10.0f) < 1e-3f && n.x < -0.9f);
    CHECK(hazards3_ray(&h, vec3(-5, 3.0f, 0), vec3(5, 3.0f, 0), NULL, NULL) == -1);
    /* A box walking into it stops at its side. */
    Trace3 tr;
    const Vec3 a = vec3(-3, 0.9f, 0), b = vec3(3, 0.9f, 0);
    brush3_trace_begin(&tr);
    hazards3_trace_box(&h, &tr, 50, a, b, vec3(0.4f, 0.9f, 0.4f));
    brush3_trace_finish(&tr, a, b);
    CHECK(tr.fraction < 1.0f && tr.hit == 50 && tr.end.x < -0.7f);
}

/* Events between ticks: a shot's LIT and a rocket's BLAST are in the list
 * after the next tick, once; the tick's own come after them. Out of range,
 * the box is empty and the middle is the origin. */
static void test_events_between_ticks(void)
{
    static Hazards3 h;
    hazards3_init(&h, NULL);
    (void)hazards3_add(&h, vec3(0, 0, 0), 0);
    (void)hazards3_add(&h, vec3(30, 0, 0), 0);
    hazards3_tick(&h, NULL, HZ_TICK);
    hazards3_hurt(&h, 0, 1000);
    hazards3_blast(&h, NULL, vec3(30, 0.5f, 2), 4.0f, 50.0f, 9);
    CHECK(h.event_count == 3);   /* LIT 0, BLAST, LIT 1 */
    hazards3_tick(&h, NULL, HZ_TICK);
    CHECK(h.event_count == 3 && h.events[0].kind == HAZARD3_EV_LIT && h.events[0].barrel == 0);
    CHECK(h.events[1].kind == HAZARD3_EV_BLAST && h.events[1].blast.source == 9 && h.events[2].barrel == 1);
    hazards3_tick(&h, NULL, HZ_TICK);
    CHECK(h.event_count == 0);
    int blasts = 0;
    for (int t = 0; t < 60; t++) {
        hazards3_tick(&h, NULL, HZ_TICK);
        for (int e = 0; e < h.event_count; e++) blasts += h.events[e].kind == HAZARD3_EV_BLAST ? 1 : 0;
    }
    CHECK(blasts == 2);   /* each barrel once: no event is seen twice */
    Vec3 lo = vec3(9, 9, 9), hi = vec3(9, 9, 9);
    hazards3_box(&h, 2, &lo, &hi);
    CHECK(lo.x == 0.0f && lo.y == 0.0f && hi.x == 0.0f && hi.y == 0.0f && hi.z == 0.0f);
    CHECK(hazards3_centre(&h, -1).y == 0.0f && hazards3_centre(&h, 0).y > 0.4f);
}

/* A FULL pool (0.141: HAZARDS3_MAX is 256) in a row 3 m apart: the first
 * lit sets off the whole row, one after another, and every blast's event is
 * kept; a box swept into the last barrel stops on it (the quick box test
 * before a barrel is made a brush passes it). */
static void test_full_pool(void)
{
    static Hazards3 h;
    hazards3_init(&h, NULL);
    HzWorld hw = { 1e9f, 0, 0, vec3(-100, 0, 0) };
    const Hazards3World w = { &hw, hz_open, hz_damage };
    for (int i = 0; i < HAZARDS3_MAX; i++) CHECK(hazards3_add(&h, vec3((float)i * 3.0f, 0, 0), 0) == i);
    CHECK(hazards3_add(&h, vec3(0, 0, 0), 0) == -1 && h.dropped == 1);
    const int last = HAZARDS3_MAX - 1;
    Vec3 lo, hi;
    hazards3_box(&h, last, &lo, &hi);
    const Vec3 mid = vec3_scale(vec3_add(lo, hi), 0.5f), half = vec3(0.2f, 0.2f, 0.2f);
    const Vec3 a = vec3(mid.x, mid.y, -3.0f), b = vec3(mid.x, mid.y, 3.0f);
    Trace3 t;
    brush3_trace_begin(&t);
    hazards3_trace_box(&h, &t, 50, a, b, half);
    brush3_trace_finish(&t, a, b);
    CHECK(t.fraction < 1.0f && t.hit == 50 + last);
    hazards3_hurt(&h, 0, 1000);
    const int blasts = hz_run(&h, &w, 400.0f, NULL, 0);
    CHECK(blasts == HAZARDS3_MAX && hw.blasts == HAZARDS3_MAX && h.dropped == 1);
}

int main(void)
{
    printf("test_hazards3d\n");
    test_chain();
    test_shelter_and_falloff();
    test_order_independent();
    test_rocket_and_solids();
    test_events_between_ticks();
    test_full_pool();
    return test_finish();
}
