/* =============================================================================
 * tests/test_doors3d.c: doors and keys (systems/doors3d.h), with no window
 *
 * A door in a doorway and bodies as boxes walking up to it: a plain door
 * opens for a body that opens doors and shuts after it has gone; a keyed
 * door stays shut and tells a told body once each visit, then opens once
 * the body holds its key; a closing door never closes on a body; a door's
 * slab stops a trace while shut and lets it through once open; a keyed
 * door is a barrier to the walking map. Names carry a dt_ prefix (this test
 * is built with every game).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/doors3d.h"
#include "systems/walker3d.h"

static const float DT_TICK = 1.0f / 60.0f;

/* A body standing with its feet at (x, 0, z): a 0.8 x 1.8 box. */
static Door3Body dt_body(float x, float z, Keys3 keys, int flags, int id)
{
    return (Door3Body){ vec3(x - 0.4f, 0.0f, z - 0.4f), vec3(x + 0.4f, 1.8f, z + 0.4f), keys, flags, id };
}

static int dt_count(const Doors3 *ds, Door3EventKind kind)
{
    int n = 0;
    for (int i = 0; i < ds->event_count; i++) n += ds->events[i].kind == kind ? 1 : 0;
    return n;
}

/* Runs 'seconds' of ticks with one body; returns how many events of 'kind' came. */
static int dt_run(Doors3 *ds, const Door3Body *b, int n, float seconds, Door3EventKind kind)
{
    int seen = 0;
    for (int t = 0; t < (int)(seconds / DT_TICK); t++) {
        doors3_tick(ds, b, n, DT_TICK);
        seen += dt_count(ds, kind);
    }
    return seen;
}

static void test_plain_door(void)
{
    static Doors3 ds;
    doors3_init(&ds, NULL);
    /* A doorway at z = 0, 2 m wide, the slab rising 3 m into the wall. */
    const int k = doors3_add(&ds, vec3(-1.0f, 0.0f, -0.1f), vec3(1.0f, 3.0f, 0.1f), vec3(0, 3.0f, 0), 0, 7);
    CHECK(k == 0 && ds.doors[k].mover.shape.material == 7);
    const Door3Body far = dt_body(0.0f, -6.0f, 0, DOOR3_BODY_OPENS, 1);
    CHECK(dt_run(&ds, &far, 1, 1.0f, DOOR3_EV_OPENED) == 0 && ds.doors[k].state == DOOR3_SHUT);
    const Door3Body near = dt_body(0.0f, -1.0f, 0, DOOR3_BODY_OPENS, 1);
    CHECK(dt_run(&ds, &near, 1, 1.5f, DOOR3_EV_OPENED) == 1);
    CHECK(ds.doors[k].open >= 1.0f && ds.doors[k].state == DOOR3_OPEN && ds.doors[k].mover.passable);
    /* A body that only stands there (no flags) never opens one. */
    static Doors3 other;
    doors3_init(&other, NULL);
    (void)doors3_add(&other, vec3(-1.0f, 0.0f, -0.1f), vec3(1.0f, 3.0f, 0.1f), vec3(0, 3.0f, 0), 0, 0);
    const Door3Body crate = dt_body(0.0f, -1.0f, 0, 0, 2);
    CHECK(dt_run(&other, &crate, 1, 1.0f, DOOR3_EV_OPENED) == 0);
    /* Gone away: it waits its hold, then shuts. */
    CHECK(dt_run(&ds, &far, 1, 4.0f, DOOR3_EV_CLOSED) == 1 && ds.doors[k].open <= 0.0f);
    CHECK(SDL_fabsf(doors3_open_between(&ds, k, 0.5f)) < 1e-6f);
}

static void test_keyed_door(void)
{
    static Doors3 ds;
    doors3_init(&ds, NULL);
    const int blue = 2;
    const int k = doors3_add(&ds, vec3(-1.0f, 0.0f, -0.1f), vec3(1.0f, 3.0f, 0.1f), vec3(0, 3.0f, 0), blue, 0);
    const Door3Body player = dt_body(0.0f, -1.0f, 0, DOOR3_BODY_OPENS | DOOR3_BODY_TOLD, 9);
    /* Without the key: shut, and told once while it stays. */
    CHECK(dt_run(&ds, &player, 1, 2.0f, DOOR3_EV_LOCKED_BUMP) == 1);
    CHECK(ds.doors[k].open <= 0.0f && !doors3_may_pass(&ds, k, 0));
    /* Away and back: told again. */
    const Door3Body away = dt_body(0.0f, -8.0f, 0, DOOR3_BODY_OPENS | DOOR3_BODY_TOLD, 9);
    (void)dt_run(&ds, &away, 1, 0.5f, DOOR3_EV_LOCKED_BUMP);
    CHECK(dt_run(&ds, &player, 1, 0.5f, DOOR3_EV_LOCKED_BUMP) == 1);
    /* A walker (no key) never opens it either. */
    const Door3Body walker = dt_body(0.0f, 1.0f, 0, DOOR3_BODY_OPENS, 3);
    CHECK(dt_run(&ds, &walker, 1, 1.0f, DOOR3_EV_OPENED) == 0);
    /* With the blue key it opens. */
    const Keys3 keys = keys3_with(0, blue);
    CHECK(keys3_has(keys, blue) && !keys3_has(keys, 1) && keys3_has(keys, 0));
    const Door3Body holder = dt_body(0.0f, -1.0f, keys, DOOR3_BODY_OPENS | DOOR3_BODY_TOLD, 9);
    CHECK(dt_run(&ds, &holder, 1, 1.5f, DOOR3_EV_OPENED) == 1 && ds.doors[k].open >= 1.0f);
    CHECK(ds.events[0].kind == DOOR3_EV_OPENED || ds.event_count == 0);
    /* The barrier for the walking map: the keyed door's shut box. */
    Vec3 lo, hi;
    CHECK(doors3_barrier(&ds, k, &lo, &hi) && lo.x == -1.0f && hi.y == 3.0f);
}

static void test_never_closes_on_a_body(void)
{
    static Doors3 ds;
    doors3_init(&ds, NULL);
    /* A door that slides DOWN into the floor: a body in the doorway is in its way. */
    const int k = doors3_add(&ds, vec3(-1.0f, 0.0f, -0.1f), vec3(1.0f, 3.0f, 0.1f), vec3(0, -3.0f, 0), 0, 0);
    const Door3Body in_door = dt_body(0.0f, 0.0f, 0, DOOR3_BODY_OPENS, 1);
    (void)dt_run(&ds, &in_door, 1, 1.5f, DOOR3_EV_OPENED);
    CHECK(ds.doors[k].open >= 1.0f);
    /* Something that does not open doors (a corpse) lies in the doorway: the door waits on it. */
    const Door3Body corpse = dt_body(0.0f, 0.0f, 0, 0, 2);
    const int blocked = dt_run(&ds, &corpse, 1, 6.0f, DOOR3_EV_BLOCKED);
    CHECK(blocked >= 1 && ds.doors[k].open > 0.0f);
    /* It is gone: the door shuts. */
    CHECK(dt_run(&ds, NULL, 0, 6.0f, DOOR3_EV_CLOSED) == 1);
}

static void test_traces(void)
{
    static Doors3 ds;
    doors3_init(&ds, NULL);
    (void)doors3_add(&ds, vec3(-1.0f, 0.0f, -0.1f), vec3(1.0f, 3.0f, 0.1f), vec3(0, 3.0f, 0), 0, 0);
    const Vec3 half = vec3(0.3f, 0.5f, 0.3f), a = vec3(0, 1.0f, -2.0f), b = vec3(0, 1.0f, 2.0f);
    Trace3 t;
    brush3_trace_begin(&t);
    doors3_trace(&ds, &t, 100, a, b, half);
    brush3_trace_finish(&t, a, b);
    CHECK(t.fraction < 1.0f && t.hit == 100 && doors3_point_solid(&ds, vec3(0, 1, 0), 0.0f));
    const Door3Body near = dt_body(0.0f, -1.0f, 0, DOOR3_BODY_OPENS, 1);
    (void)dt_run(&ds, &near, 1, 1.5f, DOOR3_EV_OPENED);
    brush3_trace_begin(&t);
    doors3_trace(&ds, &t, 100, a, b, half);
    brush3_trace_finish(&t, a, b);
    CHECK(t.fraction >= 1.0f && !doors3_point_solid(&ds, vec3(0, 1, 0), 0.0f));
    CHECK(doors3_offset(&ds, 0).y >= 3.0f - 1e-4f);
    /* The pool refuses past its size. */
    for (int i = 1; i < DOORS3_MAX; i++) (void)doors3_add(&ds, vec3(0, 0, 0), vec3(1, 1, 1), vec3(0, 1, 0), 0, 0);
    CHECK(doors3_add(&ds, vec3(0, 0, 0), vec3(1, 1, 1), vec3(0, 1, 0), 0, 0) == -1 && ds.dropped == 1);
}

/* A FULL pool (0.141: DOORS3_MAX is 128, a large level's) in a row 4 m
 * apart, a body before each and as many bodies as a full pool of walkers
 * and the player (Door3Body bodies[1 + WALKERS3_MAX] in a game): every door
 * opens on the same tick, every OPENED event is kept, and a trace meets the
 * last door. */
static void test_full_pool(void)
{
    static Doors3 ds;
    static Door3Body bodies[1 + WALKERS3_MAX];
    doors3_init(&ds, NULL);
    for (int i = 0; i < DOORS3_MAX; i++) {
        const float x = (float)i * 4.0f;
        CHECK(doors3_add(&ds, vec3(x - 1.0f, 0.0f, -0.1f), vec3(x + 1.0f, 3.0f, 0.1f), vec3(0, 3.0f, 0), 0, 0) == i);
    }
    CHECK(doors3_add(&ds, vec3(0, 0, 0), vec3(1, 1, 1), vec3(0, 1, 0), 0, 0) == -1 && ds.dropped == 1);
    const int count = (int)SDL_arraysize(bodies);
    for (int i = 0; i < count; i++) {   /* one before each door, the rest far away */
        bodies[i] = i < DOORS3_MAX ? dt_body((float)i * 4.0f, -1.0f, 0, DOOR3_BODY_OPENS, i) : dt_body((float)i, -50.0f, 0, DOOR3_BODY_OPENS, i);
    }
    const Vec3 half = vec3(0.4f, 0.9f, 0.4f), a = vec3((float)(DOORS3_MAX - 1) * 4.0f, 1.0f, -2.0f), b = vec3(a.x, 1.0f, 2.0f);
    Trace3 t;
    brush3_trace_begin(&t);
    doors3_trace(&ds, &t, 100, a, b, half);
    brush3_trace_finish(&t, a, b);
    CHECK(t.fraction < 1.0f && t.hit == 100 + DOORS3_MAX - 1);
    doors3_tick(&ds, bodies, count, DT_TICK);
    CHECK(dt_count(&ds, DOOR3_EV_OPENED) == DOORS3_MAX && ds.dropped == 1);
}

/* The WORST tick of a full pool: every door locked, a body without the key
 * told at each (a LOCKED_BUMP) and a body with it before each (an OPENED),
 * on the same tick: two events a door, 2 * DOORS3_MAX in all, every one
 * kept (DOORS3_EVENTS is sized for it). */
static void test_full_pool_worst_tick(void)
{
    static Doors3 ds;
    static Door3Body bodies[2 * DOORS3_MAX];
    doors3_init(&ds, NULL);
    const int blue = 1;
    for (int i = 0; i < DOORS3_MAX; i++) {
        const float x = (float)i * 4.0f;
        CHECK(doors3_add(&ds, vec3(x - 1.0f, 0.0f, -0.1f), vec3(x + 1.0f, 3.0f, 0.1f), vec3(0, 3.0f, 0), blue, 0) == i);
        bodies[2 * i] = dt_body(x, -1.0f, 0, DOOR3_BODY_OPENS | DOOR3_BODY_TOLD, 2 * i);                  /* no key: told */
        bodies[2 * i + 1] = dt_body(x, 1.0f, (Keys3)1u << blue, DOOR3_BODY_OPENS, 2 * i + 1);             /* the key: opens */
    }
    doors3_tick(&ds, bodies, (int)SDL_arraysize(bodies), DT_TICK);
    CHECK(dt_count(&ds, DOOR3_EV_LOCKED_BUMP) == DOORS3_MAX && dt_count(&ds, DOOR3_EV_OPENED) == DOORS3_MAX);
    CHECK(ds.event_count == 2 * DOORS3_MAX && ds.event_count <= DOORS3_EVENTS && ds.dropped == 0);
}

int main(void)
{
    printf("test_doors3d\n");
    test_plain_door();
    test_keyed_door();
    test_never_closes_on_a_body();
    test_traces();
    test_full_pool();
    test_full_pool_worst_tick();
    return test_finish();
}
