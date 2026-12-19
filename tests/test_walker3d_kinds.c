/* =============================================================================
 * tests/test_walker3d_kinds.c: walker kinds of other shapes (systems/walker3d.h), with no window
 *
 * What a small, fast, leaping kind needs of the walkers, each on a tiny level
 * of brushes built for it:
 *   - THE LEAP: a leaping kind crouches, springs across a pit, bites the
 *     target once and lands on the far side (each step an event); the same
 *     seeds leap the same; a wall in the way stops the leap at its face;
 *   - THE BODY: a small kind (its own body size, and its own walking map
 *     built for that body) goes through a low passage a standard body
 *     cannot, and two small bodies side by side are not pushed apart where
 *     two standard ones are; its hit box is its body's;
 *   - THE HOLD: a held walker is not moved, thought for, pushed or pushed
 *     with, nor found by a target line; let go or woken, it hunts.
 * Names carry a wkk_ prefix (this test is built with every game); the maps
 * are big, so they are static.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/brush3d.h"
#include "systems/targets3d.h"
#include "systems/units3d.h"
#include "systems/walker3d.h"

static const float WKK_TICK = 1.0f / 60.0f;

typedef struct WkkLevel {
    Brush3 brushes[8];
    int    count;
} WkkLevel;

static WkkLevel wkk_level;
static Nav3d    wkk_big_nav, wkk_small_nav;

static void wkk_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    const WkkLevel *l = user;
    brush3_trace_begin(out);
    for (int i = 0; i < l->count; i++) {
        if (brush3_trace_may_touch(&l->brushes[i], start, end, half)) brush3_trace_clip(out, &l->brushes[i], i, start, end, half);
    }
    brush3_trace_finish(out, start, end);
}

static void wkk_nav_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Nav3dTrace *out)
{
    Trace3 t;
    wkk_trace(user, start, end, half, &t);
    *out = (Nav3dTrace){ t.fraction, t.start_solid, t.end, t.normal };
}

static int wkk_floors(void *user, float x, float z, float min_normal_y, float *tops, int max)
{
    const WkkLevel *l = user;
    (void)min_normal_y;
    int n = 0;
    for (int i = 0; i < l->count && n < max; i++) {
        const Brush3 *b = &l->brushes[i];
        if (x >= b->mins.x && x <= b->maxs.x && z >= b->mins.z && z <= b->maxs.z) tops[n++] = b->maxs.y;
    }
    return n;
}

static void wkk_box(Vec3 lo, Vec3 hi)
{
    brush3_box(&wkk_level.brushes[wkk_level.count], lo, hi, wkk_level.count);
    wkk_level.count++;
}

static Walker3World wkk_world(const PmoveTuning *t)
{
    return (Walker3World){ .move = { wkk_trace, &wkk_level }, .tuning = t };
}

static int wkk_events(const Walkers3 *ws, Walker3EventKind kind)
{
    int n = 0;
    for (int i = 0; i < ws->event_count; i++) n += ws->events[i].kind == kind ? 1 : 0;
    return n;
}

/* A small leaping kind (as a game's crawler might be): half a metre wide, 0.6 m tall. */
static void wkk_leaper(Walker3Config *c)
{
    c->speed = 6.0f;
    c->reach = 0.8f;
    c->eye_height = 0.4f;
    c->body_half_width = 0.25f;
    c->body_height = 0.6f;
    c->leap_min = 2.0f;
    c->leap_max = 6.0f;
    c->leap_rise = 1.0f;
    c->leap_crouch = 0.25f;
    c->leap_height = 0.8f;
    c->leap_speed = 14.0f;
    c->leap_time = 1.5f;
    c->leap_reach = 1.0f;
    c->leap_below = 0.6f;
    c->leap_above = 1.6f;
    c->leap_damage = 6;
    c->leap_recover = 0.4f;
    c->leap_cooldown = 2.0f;
    c->leap_jitter = 0.4f;
}

/* ---- The leap ------------------------------------------------------------- */

/* Counts of the leap's events over 'ticks' ticks, and the farthest +x its feet reached. */
typedef struct WkkLeapRun {
    int   crouch, leap, bite, land, damage;
    float most_x;
    Vec3  feet;    /* where it stood when the run ended */
    float clock;   /* its leap clock then (the jittered wait) */
} WkkLeapRun;

static WkkLeapRun wkk_run(Walkers3 *ws, const Walker3World *w, Vec3 target, int ticks)
{
    WkkLeapRun r = { .most_x = -1.0e9f };
    for (int k = 0; k < ticks; k++) {
        walkers3_tick(ws, w, target, true, WKK_TICK);
        for (int e = 0; e < ws->event_count; e++) {
            const Walker3Event *ev = &ws->events[e];
            r.crouch += ev->kind == WALKER3_EV_CROUCH;
            r.leap += ev->kind == WALKER3_EV_LEAP;
            r.land += ev->kind == WALKER3_EV_LAND;
            if (ev->kind == WALKER3_EV_BITE) {
                r.bite++;
                r.damage += ev->damage;
            }
        }
        r.most_x = SDL_max(r.most_x, ws->items[0].body.pos.x);
        if (r.land > 0) break;
    }
    r.feet = ws->items[0].body.pos;
    r.clock = ws->items[0].leap_clock;
    return r;
}

/* Two floors with a pit 2 m wide between (x 0 .. 2), its bottom 10 m down. */
static void wkk_build_pit(void)
{
    wkk_level.count = 0;
    wkk_box(vec3(-10, -1, -5), vec3(0, 0, 5));
    wkk_box(vec3(2, -1, -5), vec3(10, 0, 5));
    wkk_box(vec3(-10, -11, -5), vec3(10, -10, 5));
}

static void test_leap_over_a_pit(void)
{
    static Walkers3 ws, again;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wkk_world(&t);
    wkk_build_pit();
    const Vec3 target = vec3(3.5f, 0, 0);
    walkers3_init(&ws, NULL);
    wkk_leaper(&ws.kinds[0]);
    (void)walkers3_spawn(&ws, 0, vec3(-1.5f, 0, 0), 0.5f * SDL_PI_F, 11, &t);
    const WkkLeapRun r = wkk_run(&ws, &w, target, 60 * 3);
    const Walker3 *m = &ws.items[0];
    CHECK(r.crouch == 1 && r.leap == 1 && r.bite == 1 && r.damage == 6 && r.land == 1);
    CHECK(m->state == WALKER3_LEAP && m->leap_phase == WALKER3_LEAP_LAND && m->leap_clock > 0.0f);
    CHECK(m->body.pos.x > 2.0f && SDL_fabsf(m->body.pos.y) < 0.05f && m->body.on_ground);   /* across, on the far floor */
    /* It recovers, then hunts on: no second leap before its clock runs out (the target is in reach: it bites standing). */
    int leaps = 0;
    for (int k = 0; k < 30; k++) {
        walkers3_tick(&ws, &w, target, true, WKK_TICK);
        leaps += wkk_events(&ws, WALKER3_EV_LEAP);
    }
    CHECK(leaps == 0 && m->state != WALKER3_LEAP);
    /* The same seeds, the same leap. */
    walkers3_init(&again, NULL);
    wkk_leaper(&again.kinds[0]);
    (void)walkers3_spawn(&again, 0, vec3(-1.5f, 0, 0), 0.5f * SDL_PI_F, 11, &t);
    const WkkLeapRun r2 = wkk_run(&again, &w, target, 60 * 3);
    CHECK(r2.land == 1 && r2.bite == 1 && same_bytes(&r2.feet, &r.feet, sizeof r.feet) && r2.clock == r.clock);
}

/* A wall stands between: the leap stops at its face and comes down before it. */
static void test_leap_stops_at_a_wall(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wkk_world(&t);
    wkk_level.count = 0;
    wkk_box(vec3(-10, -1, -5), vec3(10, 0, 5));
    wkk_box(vec3(1, 0, -5), vec3(1.4f, 3, 5));   /* its face at x = 1 */
    walkers3_init(&ws, NULL);
    wkk_leaper(&ws.kinds[0]);
    (void)walkers3_spawn(&ws, 0, vec3(-2.0f, 0, 0), 0.5f * SDL_PI_F, 5, &t);
    const WkkLeapRun r = wkk_run(&ws, &w, vec3(3.0f, 0, 0), 60 * 3);
    CHECK(r.leap == 1 && r.land == 1 && r.bite == 0);
    CHECK(r.most_x + ws.kinds[0].body_half_width <= 1.0f + 0.01f);   /* never into the wall */
    CHECK(r.most_x > -0.5f);                                          /* but it flew up to it */
    CHECK(SDL_fabsf(ws.items[0].body.pos.y) < 0.05f);
}

/* ---- The body ------------------------------------------------------------- */

/* A floor 20 x 20 m, and a wall across z = 0 (z -1 .. 1) with a LOW PASSAGE
 * through it (x -1.5 .. 1.5, a lintel from 1 m up): a vent a standard body
 * (1.8 m) cannot enter. One map for the standard body, one for a small one. */
static void wkk_build_vent(void)
{
    wkk_level.count = 0;
    wkk_box(vec3(-10, -1, -10), vec3(10, 0, 10));
    wkk_box(vec3(-10, 0, -1), vec3(-1.5f, 3, 1));
    wkk_box(vec3(1.5f, 0, -1), vec3(10, 3, 1));
    wkk_box(vec3(-1.5f, 1.0f, -1), vec3(1.5f, 3, 1));
    Nav3dConfig cfg = nav3d_config_default();
    cfg.lo_x = cfg.lo_z = -10;
    cfg.hi_x = cfg.hi_z = 10;
    const Nav3dWorld nw = { .user = &wkk_level, .trace = wkk_nav_trace, .floors = wkk_floors };
    cfg.half = vec3(0.4f, 0.9f, 0.4f);
    nav3d_build(&wkk_big_nav, &cfg, &nw);
    cfg.half = vec3(0.25f, 0.3f, 0.25f);
    nav3d_build(&wkk_small_nav, &cfg, &nw);
}

/* Walker 0 of 'kind' chases a target beyond the wall for 'seconds'; its feet at the end. */
static Vec3 wkk_chase(Walkers3 *ws, const Walker3World *w, int kind, float seconds)
{
    const PmoveTuning *t = w->tuning;
    walkers3_init(ws, NULL);
    ws->kinds[1].body_half_width = 0.25f;   /* kind 1: small, as wide as its map's body ... */
    ws->kinds[1].body_height = 0.6f;        /* ... and as tall */
    ws->kinds[1].eye_height = 0.4f;
    (void)walkers3_spawn(ws, kind, vec3(0, 0, -6), 0.0f, 3, t);
    const Vec3 target = vec3(0, 0, 6);
    for (int k = 0; k < (int)(seconds * 60.0f); k++) {
        nav3d_budget(&wkk_big_nav, 4000);
        nav3d_budget(&wkk_small_nav, 4000);
        walkers3_tick(ws, w, target, true, WKK_TICK);
        walkers3_separate(ws, w, NULL);
    }
    return ws->items[0].body.pos;
}

static void test_small_body_through_a_vent(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    wkk_build_vent();
    CHECK(wkk_big_nav.built && wkk_small_nav.built);
    Walker3World w = wkk_world(&t);
    w.nav = &wkk_big_nav;
    w.kind_nav[1] = &wkk_small_nav;   /* kind 1 walks its own map */
    const Vec3 big = wkk_chase(&ws, &w, 0, 10.0f);
    CHECK(big.z < -1.0f);                                  /* the standard body stays on its side */
    const Vec3 small = wkk_chase(&ws, &w, 1, 10.0f);
    CHECK(small.z > 4.0f && SDL_fabsf(small.y) < 0.05f);  /* the small one went through the vent */
    /* On the shared map alone (built for the standard body) it is safe but knows no way through. */
    w.kind_nav[1] = NULL;
    const Vec3 shared = wkk_chase(&ws, &w, 1, 10.0f);
    CHECK(shared.z < -1.0f);
    /* Its hit box is its body's where the config gives none. */
    Vec3 lo, hi;
    walkers3_box(&ws, &w, 0, &lo, &hi);
    CHECK(SDL_fabsf((hi.x - lo.x) - 0.5f) < 1e-5f && SDL_fabsf((hi.y - lo.y) - 0.6f) < 1e-5f);
}

/* Two small bodies 0.6 m apart do not touch; two standard ones (0.8 m wide) do and are pushed apart. */
static void test_small_bodies_not_pushed(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    wkk_build_vent();
    const Walker3World w = wkk_world(&t);
    walkers3_init(&ws, NULL);
    ws.kinds[1].body_half_width = 0.25f;
    ws.kinds[1].body_height = 0.6f;
    (void)walkers3_spawn(&ws, 1, vec3(-5.0f, 0, -5), 0.0f, 1, &t);
    (void)walkers3_spawn(&ws, 1, vec3(-4.4f, 0, -5), 0.0f, 2, &t);
    (void)walkers3_spawn(&ws, 0, vec3(5.0f, 0, -5), 0.0f, 3, &t);
    (void)walkers3_spawn(&ws, 0, vec3(5.6f, 0, -5), 0.0f, 4, &t);
    walkers3_separate(&ws, &w, NULL);
    CHECK(ws.items[0].body.pos.x == -5.0f && ws.items[1].body.pos.x == -4.4f);
    CHECK(ws.items[3].body.pos.x - ws.items[2].body.pos.x >= 0.8f);
}

/* ---- The hold ------------------------------------------------------------- */

static void test_held(void)
{
    static Walkers3 ws;
    static Units3 units;
    const PmoveTuning t = pmove3_default_tuning();
    wkk_build_vent();
    const Walker3World w = wkk_world(&t);
    walkers3_init(&ws, NULL);
    units3_init(&units, NULL);
    const Vec3 target = vec3(-5, 0, -8);
    const int a = walkers3_spawn(&ws, 0, vec3(-5, 0, -3), 0.0f, 1, &t);
    const int b = walkers3_spawn(&ws, 0, vec3(-4.7f, 0, -3), 0.0f, 2, &t);   /* overlapping 'a' */
    const int c = walkers3_spawn(&ws, 0, vec3(5, 0, -3), 0.0f, 3, &t);
    walkers3_hold(&ws, a, true);
    const Walker3 before = ws.items[a];   /* a struct copy */
    /* Not in the separation: the held one is neither pushed nor pushes the free one it overlaps. */
    walkers3_separate(&ws, &w, NULL);
    CHECK(ws.items[a].body.pos.x == -5.0f && ws.items[b].body.pos.x == -4.7f);
    walkers3_hold(&ws, b, true);
    /* Not a target: a line through the held ones finds the free one beyond. */
    const Targets3 tg = { .walkers = &ws, .walker_world = &w, .units = &units };
    float dist = 0.0f;
    CHECK(targets3_on_line(&tg, vec3(-9, 1, -3), vec3(1, 0, 0), 30.0f, &dist) == c);
    /* Not in the tick: no event, no move, no state; the free one hunts. */
    int theirs = 0;
    for (int k = 0; k < 60; k++) {
        walkers3_tick(&ws, &w, target, true, WKK_TICK);
        for (int e = 0; e < ws.event_count; e++) theirs += ws.events[e].walker == a || ws.events[e].walker == b;
    }
    CHECK(theirs == 0 && same_bytes(&ws.items[a].body.pos, &before.body.pos, sizeof(Vec3)));
    CHECK(ws.items[a].state == before.state && ws.items[a].state_time == before.state_time && ws.items[a].held);
    CHECK(ws.items[c].state == WALKER3_CHASE && walkers3_alive_count(&ws) == 3);
    /* From now on none of them sees the target. Let go, one idles on; woken, the other chases. */
    ws.kinds[0].sight_range = 0.5f;
    walkers3_hold(&ws, a, false);
    walkers3_wake(&ws, b);
    CHECK(!ws.items[b].held && ws.items[b].state == WALKER3_CHASE);
    for (int k = 0; k < 60; k++) walkers3_tick(&ws, &w, target, true, WKK_TICK);
    CHECK(ws.items[b].state == WALKER3_CHASE && ws.items[b].body.pos.z < -4.0f);   /* went towards it */
    CHECK(ws.items[a].state == WALKER3_IDLE || ws.items[a].state == WALKER3_WANDER);   /* let go unseen: it idles on */
    walkers3_wake(&ws, a);
    for (int k = 0; k < 60; k++) walkers3_tick(&ws, &w, target, true, WKK_TICK);
    CHECK(ws.items[a].state == WALKER3_CHASE && ws.items[a].body.pos.z < -4.0f);
}

/* ---- A ranged kind with a claw ---------------------------------------------- */

/* A gunner that keeps its distance, with a claw for what comes close. */
static void wkk_clawer(Walker3Config *c, float claw_reach)
{
    *c = walker3_config_default();
    c->fire_range = 12.0f;
    c->keep_distance = 6.0f;
    c->retreat_speed = 2.0f;
    c->damage = 4;
    c->claw_reach = claw_reach;
    c->claw_damage = 7;
}

typedef struct WkkClawRun {
    int   hit, fire, hit_damage;
    float nearest, farthest;   /* the flat distance to the target, least and greatest over the run */
} WkkClawRun;

/* 'ticks' ticks of a gunner at x = -'start' hunting a target at the origin on a flat floor. */
static WkkClawRun wkk_claw_run(Walkers3 *ws, float start, int ticks)
{
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wkk_world(&t);
    wkk_level.count = 0;
    wkk_box(vec3(-30, -1, -10), vec3(10, 0, 10));
    (void)walkers3_spawn(ws, 0, vec3(-start, 0, 0), 0.5f * SDL_PI_F, 5, &t);
    WkkClawRun r = { .nearest = 1e9f, .farthest = -1e9f };
    for (int k = 0; k < ticks; k++) {
        walkers3_tick(ws, &w, vec3(0, 0, 0), true, WKK_TICK);
        for (int e = 0; e < ws->event_count; e++) {
            r.hit += ws->events[e].kind == WALKER3_EV_HIT;
            r.fire += ws->events[e].kind == WALKER3_EV_FIRE;
            if (ws->events[e].kind == WALKER3_EV_HIT) r.hit_damage = ws->events[e].damage;
        }
        const float d = -ws->items[0].body.pos.x;
        r.nearest = SDL_min(r.nearest, d);
        r.farthest = SDL_max(r.farthest, d);
    }
    return r;
}

static void test_claw_and_fire(void)
{
    static Walkers3 ws;
    /* Close: it claws (a HIT of the claw's damage), never fires, and does not step back from 1.5 m though it keeps 6 m. */
    walkers3_init(&ws, NULL);
    wkk_clawer(&ws.kinds[0], 2.0f);
    WkkClawRun near = wkk_claw_run(&ws, 1.5f, 60 * 4);
    CHECK(near.hit >= 2 && near.hit_damage == 7 && near.fire == 0);
    CHECK(near.farthest < 1.6f);
    CHECK(ws.items[0].clawing);
    /* Far: it fires as a ranged kind does, and does not claw. */
    walkers3_init(&ws, NULL);
    wkk_clawer(&ws.kinds[0], 2.0f);
    const WkkClawRun far = wkk_claw_run(&ws, 9.0f, 60 * 4);
    CHECK(far.fire >= 1 && far.hit == 0 && !ws.items[0].clawing);
    /* The same kind with no claw (claw_reach 0, as every existing kind): from 1.5 m it steps back and never claws. */
    walkers3_init(&ws, NULL);
    wkk_clawer(&ws.kinds[0], 0.0f);
    const WkkClawRun plain = wkk_claw_run(&ws, 1.5f, 60 * 4);
    CHECK(plain.hit == 0 && plain.fire >= 1 && plain.farthest > 2.5f && !ws.items[0].clawing);
}

/* Claw mode starts inside claw_reach and ends only past 1.2 times it. */
static void test_claw_edge_does_not_flicker(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wkk_world(&t);
    wkk_level.count = 0;
    wkk_box(vec3(-30, -1, -10), vec3(10, 0, 10));
    walkers3_init(&ws, NULL);
    wkk_clawer(&ws.kinds[0], 2.0f);
    (void)walkers3_spawn(&ws, 0, vec3(-2.2f, 0, 0), 0.5f * SDL_PI_F, 5, &t);
    Walker3 *m = &ws.items[0];
    walkers3_tick(&ws, &w, vec3(0, 0, 0), true, WKK_TICK);
    CHECK(!m->clawing);                       /* 2.2 m: outside, not in claw mode */
    m->body.pos.x = -1.9f;
    walkers3_tick(&ws, &w, vec3(0, 0, 0), true, WKK_TICK);
    CHECK(m->clawing);                        /* inside 2 m: in */
    m->body.pos.x = -2.3f;
    walkers3_tick(&ws, &w, vec3(0, 0, 0), true, WKK_TICK);
    CHECK(m->clawing);                        /* 2.3 m: inside 1.2 x 2 m = 2.4 m, it stays */
    m->body.pos.x = -2.6f;
    walkers3_tick(&ws, &w, vec3(0, 0, 0), true, WKK_TICK);
    CHECK(!m->clawing);                       /* past 2.4 m: out */
    m->body.pos.x = -2.2f;
    walkers3_tick(&ws, &w, vec3(0, 0, 0), true, WKK_TICK);
    CHECK(!m->clawing);                       /* and 2.2 m does not bring it back */
}

int main(void)
{
    printf("test_walker3d_kinds\n");
    test_leap_over_a_pit();
    test_leap_stops_at_a_wall();
    test_small_body_through_a_vent();
    test_small_bodies_not_pushed();
    test_held();
    test_claw_and_fire();
    test_claw_edge_does_not_flicker();
    return test_finish();
}
