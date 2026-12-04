/* =============================================================================
 * tests/test_places2d.c: places joined by doors (systems/places2d.h), no window
 *
 * Two rooms side by side in their own units, a door each way, and a body as
 * a box walking about: which door a box touches (edges do not count, a
 * door of another place never answers, an open door wins over a locked
 * one); the fade's phases tick by tick; arriving standing in the door back
 * does not take the body straight back (the re-arm rule) until it has left
 * that door; a locked door tells once a visit and lets the body through
 * once it holds the key; the fade drawn into a collecting renderer. Names
 * carry a pt_ prefix (this test is built with every game).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/places2d.h"

static const float PT_TICK = 1.0f / 60.0f;
static const float PT_HALF = 20.0f;   /* the body's half size */

/* The table: room A 0..800 x 0..600 and room B the same in its own units.
 * Door 0: A's east wall -> B, arriving IN B's west door (door 1).
 * Door 1: B's west wall -> A, arriving in A's east door.
 * Door 2: A's north wall -> B, locked by key 3. */
static void pt_table(Places2 *ps, int *a, int *b)
{
    places2_init(ps);
    *a = places2_add_place(ps, vec2(0, 0), vec2(800, 600), -1);
    *b = places2_add_place(ps, vec2(0, 0), vec2(800, 600), 4);
    CHECK(*a == 0 && *b == 1 && ps->places[1].map == 4);
    CHECK(places2_add_door(ps, *a, vec2(760, 250), vec2(800, 350), *b, vec2(25, 300), vec2(1, 0), 0) == 0);
    CHECK(places2_add_door(ps, *b, vec2(0, 250), vec2(40, 350), *a, vec2(775, 300), vec2(-1, 0), 0) == 1);
    CHECK(places2_add_door(ps, *a, vec2(350, 0), vec2(450, 40), *b, vec2(400, 500), vec2(0, -1), 3) == 2);
    CHECK(ps->dropped == 0);
}

/* The body's box with its middle at 'p'. */
static void pt_box(Vec2 p, Vec2 *lo, Vec2 *hi)
{
    *lo = vec2(p.x - PT_HALF, p.y - PT_HALF);
    *hi = vec2(p.x + PT_HALF, p.y + PT_HALF);
}

static Travel2Step pt_tick(Travel2 *tr, const Places2 *ps, Vec2 p, Keys2 keys)
{
    Vec2 lo, hi;
    pt_box(p, &lo, &hi);
    return travel2_tick(tr, ps, lo, hi, keys, PT_TICK);
}

static void test_table(void)
{
    static Places2 ps;
    int a, b;
    pt_table(&ps, &a, &b);
    /* A door into a place that is not there, and a full table, are refused and counted. */
    CHECK(places2_add_door(&ps, a, vec2(0, 0), vec2(1, 1), 9, vec2(0, 0), vec2(0, 0), 0) == -1 && ps.dropped == 1);
    for (int i = ps.place_count; i < PLACES2_MAX; i++) (void)places2_add_place(&ps, vec2(0, 0), vec2(1, 1), -1);
    CHECK(places2_add_place(&ps, vec2(0, 0), vec2(1, 1), -1) == -1 && ps.dropped == 2);
    /* A place from a tilemap takes its cells' bounds. */
    static Tilemap m;
    static const char *const rows[] = { "#####", "#...#", "#####" };
    CHECK(tilemap_from_text(&m, rows, 3, 40.0f, vec2(100, 50)));
    static Places2 q;
    places2_init(&q);
    const int p = places2_add_place_map(&q, &m, 2);
    CHECK(p == 0 && q.places[p].lo.x == 100.0f && q.places[p].hi.x == 300.0f && q.places[p].hi.y == 170.0f);
    /* Kept inside: a body pushed past a wall stops at it; a place too small holds it in its middle. */
    const Vec2 in = places2_keep_inside(&ps, a, vec2(900, -50), PT_HALF);
    CHECK(in.x == 780.0f && in.y == 20.0f);
    const Vec2 mid = places2_keep_inside(&q, p, vec2(0, 0), 500.0f);
    CHECK(mid.x == 200.0f && mid.y == 110.0f);
    CHECK(places2_door_center(&ps, 0).x == 780.0f && places2_door_center(&ps, 99).x == 0.0f);
}

/* Door detection: overlap counts, an edge does not, other places' doors never. */
static void test_check_edges(void)
{
    static Places2 ps;
    int a, b;
    pt_table(&ps, &a, &b);
    Vec2 lo, hi;
    pt_box(vec2(740, 300), &lo, &hi);   /* its right edge at 760: touching door 0's edge only */
    CHECK(places2_check(&ps, a, lo, hi, 0, 0).door == -1);
    pt_box(vec2(740.5f, 300), &lo, &hi);   /* half a unit in */
    CHECK(places2_check(&ps, a, lo, hi, 0, 0).door == 0);
    pt_box(vec2(780, 230), &lo, &hi);   /* above it: bottom edge at 250, the door's top */
    CHECK(places2_check(&ps, a, lo, hi, 0, 0).door == -1);
    pt_box(vec2(780, 231), &lo, &hi);
    CHECK(places2_check(&ps, a, lo, hi, 0, 0).door == 0);
    /* The same box in place B touches B's doors, not A's. */
    pt_box(vec2(780, 300), &lo, &hi);
    CHECK(places2_check(&ps, b, lo, hi, 0, 0).door == -1);
    /* Skipped by its bit. */
    pt_box(vec2(780, 300), &lo, &hi);
    CHECK(places2_check(&ps, a, lo, hi, 0, (Uint64)1 << 0).door == -1);
    CHECK(places2_doors_touching(&ps, a, lo, hi) == 1u);
    /* Locked without key 3, open with it. */
    pt_box(vec2(400, 30), &lo, &hi);
    Place2Touch t = places2_check(&ps, a, lo, hi, 0, 0);
    CHECK(t.door == 2 && t.locked);
    t = places2_check(&ps, a, lo, hi, keys2_with(0, 3), 0);
    CHECK(t.door == 2 && !t.locked);
    CHECK(keys2_has(0, 0) && !keys2_has(0, 3) && !keys2_has(0xffffffffu, PLACES2_KEYS) && keys2_with(5, 0) == 5);
}

/* An open door overlapping a locked one wins, whatever the table's order. */
static void test_open_wins(void)
{
    static Places2 ps;
    places2_init(&ps);
    const int a = places2_add_place(&ps, vec2(0, 0), vec2(100, 100), -1);
    (void)places2_add_door(&ps, a, vec2(0, 0), vec2(50, 50), a, vec2(80, 80), vec2(0, 0), 1);   /* locked, first */
    (void)places2_add_door(&ps, a, vec2(0, 0), vec2(50, 50), a, vec2(80, 80), vec2(0, 0), 0);   /* open, second */
    const Place2Touch t = places2_check(&ps, a, vec2(10, 10), vec2(20, 20), 0, 0);
    CHECK(t.door == 1 && !t.locked);
}

/* The phases, tick by tick, with the default times (0.25 out, 0.1 dark, 0.3 in). */
static void test_timing(void)
{
    static Places2 ps;
    int a, b;
    pt_table(&ps, &a, &b);
    Travel2 tr;
    travel2_start(&tr, a, NULL);
    CHECK(tr.place == a && !travel2_busy(&tr) && travel2_fade(&tr, 0.5f) == 0.0f);
    Travel2Step s = pt_tick(&tr, &ps, vec2(780, 300), 0);
    CHECK(s.kind == TRAVEL2_LEAVING && s.door == 0 && tr.phase == TRAVEL2_FADE_OUT && travel2_frozen(&tr));
    /* 0.25 s at 60 a second: ARRIVED on the 15th tick after LEAVING, darkening evenly. */
    int ticks = 0;
    float last = 0.0f;
    bool even = true;
    do {
        s = pt_tick(&tr, &ps, vec2(780, 300), 0);   /* still in the door, in the old place */
        ticks++;
        even = even && tr.fade > last;
        last = tr.fade;
    } while (s.kind == TRAVEL2_NOTHING && ticks < 100);
    CHECK(s.kind == TRAVEL2_ARRIVED && s.door == 0 && ticks == 15 && even);
    CHECK(tr.place == b && tr.fade == 1.0f && tr.phase == TRAVEL2_DARK);
    CHECK(SDL_fabsf(travel2_fade(&tr, 0.0f) - 14.0f / 15.0f) < 1e-4f);   /* between the last two ticks */
    /* Then 0.1 s black and 0.3 s lightening: SETTLED 24 ticks after ARRIVED. */
    ticks = 0;
    int black = 0;
    do {
        s = pt_tick(&tr, &ps, vec2(25, 300), 0);   /* put at the arrival point */
        ticks++;
        black += tr.fade == 1.0f ? 1 : 0;
        if (tr.phase == TRAVEL2_FADE_IN && s.kind == TRAVEL2_NOTHING) CHECK(!travel2_frozen(&tr) && travel2_busy(&tr));
    } while (s.kind == TRAVEL2_NOTHING && ticks < 100);
    CHECK(s.kind == TRAVEL2_SETTLED && s.door == 0 && ticks == 24 && black == 6);
    CHECK(tr.phase == TRAVEL2_IDLE && tr.fade == 0.0f && !travel2_busy(&tr) && tr.door == -1);

    /* No black time: straight from ARRIVED to the fade in; and times of 0 are raised. */
    const Travel2Config quick = { 0.0f, 0.0f, 0.0f };
    travel2_start(&tr, a, &quick);
    CHECK(tr.cfg.out_time > 0.0f && tr.cfg.in_time > 0.0f && tr.cfg.dark_time == 0.0f);
    CHECK(pt_tick(&tr, &ps, vec2(780, 300), 0).kind == TRAVEL2_LEAVING);
    CHECK(pt_tick(&tr, &ps, vec2(780, 300), 0).kind == TRAVEL2_ARRIVED && tr.phase == TRAVEL2_FADE_IN);
    CHECK(pt_tick(&tr, &ps, vec2(25, 300), 0).kind == TRAVEL2_SETTLED);
}

/* Runs a trip until the step 'kind' (at most 200 ticks) with the body at 'p'. */
static bool pt_until(Travel2 *tr, const Places2 *ps, Vec2 p, Keys2 keys, Travel2StepKind kind)
{
    for (int i = 0; i < 200; i++) {
        if (pt_tick(tr, ps, p, keys).kind == kind) return true;
    }
    return false;
}

/* Arriving in the door back does not go back, until the body has left it. */
static void test_rearm(void)
{
    static Places2 ps;
    int a, b;
    pt_table(&ps, &a, &b);
    Travel2 tr;
    travel2_start(&tr, a, NULL);
    CHECK(pt_until(&tr, &ps, vec2(780, 300), 0, TRAVEL2_ARRIVED));
    CHECK(tr.disarmed == ((Uint64)1 << 1));   /* B's west door, where it arrived */
    CHECK(pt_until(&tr, &ps, vec2(25, 300), 0, TRAVEL2_SETTLED));
    /* Standing in it, IDLE: nothing, for as long as it stays. */
    for (int i = 0; i < 120; i++) CHECK(pt_tick(&tr, &ps, vec2(25 + (float)(i % 10), 300), 0).kind == TRAVEL2_NOTHING);
    CHECK(tr.place == b && tr.disarmed != 0);
    /* One step out (its left edge past the door's 40): armed again. */
    CHECK(pt_tick(&tr, &ps, vec2(61, 300), 0).kind == TRAVEL2_NOTHING && tr.disarmed == 0);
    /* Back in: it goes. */
    const Travel2Step s = pt_tick(&tr, &ps, vec2(50, 300), 0);
    CHECK(s.kind == TRAVEL2_LEAVING && s.door == 1);
    CHECK(pt_until(&tr, &ps, vec2(50, 300), 0, TRAVEL2_ARRIVED) && tr.place == a);
}

/* A locked door: told once a visit, nothing else; with the key it opens. */
static void test_locked(void)
{
    static Places2 ps;
    int a, b;
    pt_table(&ps, &a, &b);
    Travel2 tr;
    travel2_start(&tr, a, NULL);
    int told = 0;
    for (int i = 0; i < 60; i++) {
        const Travel2Step s = pt_tick(&tr, &ps, vec2(400, 30), 0);
        told += s.kind == TRAVEL2_LOCKED ? 1 : 0;
        CHECK(s.kind == TRAVEL2_LOCKED ? s.door == 2 : s.kind == TRAVEL2_NOTHING);
    }
    CHECK(told == 1 && tr.phase == TRAVEL2_IDLE && tr.place == a);
    /* Away and back: told again. */
    CHECK(pt_tick(&tr, &ps, vec2(400, 300), 0).kind == TRAVEL2_NOTHING && tr.bumped == -1);
    CHECK(pt_tick(&tr, &ps, vec2(400, 30), 0).kind == TRAVEL2_LOCKED);
    /* The key: through it, arriving where it says. */
    const Keys2 keys = keys2_with(0, 3);
    CHECK(pt_tick(&tr, &ps, vec2(400, 30), keys).kind == TRAVEL2_LEAVING);
    CHECK(pt_until(&tr, &ps, vec2(400, 30), keys, TRAVEL2_ARRIVED) && tr.place == b && tr.disarmed == 0);
}

/* The fade drawn: nothing when clear, one screen-covering rectangle otherwise. */
static void test_draw_fade(void)
{
    static Renderer r;
    static Vertex buffer[64];
    renderer_begin_collect(&r, buffer, 64);
    places2_draw_fade(&r, 0.0f, (Color){ 0, 0, 0, 1 });
    CHECK(renderer_stats(&r).vertices == 0);
    places2_draw_fade(&r, 0.5f, (Color){ 1, 0, 0, 1 });
    Uint32 n = 0;
    const Vertex *v = renderer_collected(&r, &n);
    REQUIRE(v != NULL && n > 0);
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(&r, 0, n, &lo, &hi));
    CHECK(lo.x < 0.0f && lo.y < 0.0f && hi.x > (float)GAME_WIDTH && hi.y > (float)GAME_HEIGHT);
}

int main(void)
{
    printf("test_places2d\n");
    test_table();
    test_check_edges();
    test_open_wins();
    test_timing();
    test_rearm();
    test_locked();
    test_draw_fade();
    return test_finish();
}
