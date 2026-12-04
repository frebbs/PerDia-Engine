/* =============================================================================
 * tests/test_walker3d.c: the walkers (systems/walker3d.h), with no window
 *
 * A tiny level of brushes (a floor, and a wall with a gap at one end) and
 * its walking map (systems/nav3d.h), answered through the callbacks a game
 * gives: the walker idles and wanders while there is no one about; it gives
 * chase to a target it sees, goes ROUND the wall by the map, reaches the
 * target, swings and lands a blow (an event with its damage); a hit hurts
 * it and enough kills it; two pools from the same seeds play the same; two
 * walkers on one spot are pushed apart; a wanderer whose way is not searched
 * yet (the map's budget spent) waits for it. Names carry a wk_ prefix (this test
 * is built with every game); the map is big, so it is static.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/brush3d.h"
#include "systems/walker3d.h"

static const float WK_TICK = 1.0f / 60.0f;

typedef struct WkLevel {
    Brush3 brushes[4];
    int    count;
} WkLevel;

static WkLevel wk_level;
static Nav3d   wk_nav;

static void wk_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    const WkLevel *l = user;
    brush3_trace_begin(out);
    for (int i = 0; i < l->count; i++) {
        if (brush3_trace_may_touch(&l->brushes[i], start, end, half)) brush3_trace_clip(out, &l->brushes[i], i, start, end, half);
    }
    brush3_trace_finish(out, start, end);
}

static void wk_nav_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Nav3dTrace *out)
{
    Trace3 t;
    wk_trace(user, start, end, half, &t);
    *out = (Nav3dTrace){ t.fraction, t.start_solid, t.end, t.normal };
}

static int wk_floors(void *user, float x, float z, float min_normal_y, float *tops, int max)
{
    const WkLevel *l = user;
    (void)min_normal_y;
    int n = 0;
    for (int i = 0; i < l->count && n < max; i++) {
        const Brush3 *b = &l->brushes[i];
        if (x >= b->mins.x && x <= b->maxs.x && z >= b->mins.z && z <= b->maxs.z) tops[n++] = b->maxs.y;
    }
    return n;
}

/* A floor 30 x 30 m; a wall across z = 0 from x = -15 to x = 9 (the gap is at x 9..15). */
static void wk_build(void)
{
    wk_level.count = 0;
    brush3_box(&wk_level.brushes[wk_level.count++], vec3(-15, -1, -15), vec3(15, 0, 15), 0);
    brush3_box(&wk_level.brushes[wk_level.count++], vec3(-15, 0, -0.3f), vec3(9, 3, 0.3f), 0);
    Nav3dConfig cfg = nav3d_config_default();
    cfg.lo_x = -15;
    cfg.lo_z = -15;
    cfg.hi_x = 15;
    cfg.hi_z = 15;
    cfg.half = vec3(0.4f, 0.9f, 0.4f);
    const Nav3dWorld nw = { .user = &wk_level, .trace = wk_nav_trace, .floors = wk_floors };
    nav3d_build(&wk_nav, &cfg, &nw);
}

static Walker3World wk_world(const PmoveTuning *t, bool nav)
{
    return (Walker3World){ .move = { wk_trace, &wk_level }, .tuning = t, .nav = nav ? &wk_nav : NULL };
}

static float flat_gap(Vec3 a, Vec3 b)
{
    return SDL_sqrtf((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
}

static int wk_events(const Walkers3 *ws, Walker3EventKind kind)
{
    int n = 0;
    for (int i = 0; i < ws->event_count; i++) n += ws->events[i].kind == kind ? 1 : 0;
    return n;
}

static void test_idle_and_wander(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wk_world(&t, true);
    walkers3_init(&ws, NULL);
    const int i = walkers3_spawn(&ws, 0, vec3(-5, 0, -5), 0.0f, 42, &t);
    CHECK(i == 0 && ws.items[i].state == WALKER3_IDLE && ws.items[i].health == ws.kinds[0].health);
    bool wandered = false;
    for (int k = 0; k < 60 * 12; k++) {
        walkers3_tick(&ws, &w, vec3(0, 0, 0), false, WK_TICK);
        wandered = wandered || ws.items[i].state == WALKER3_WANDER;
    }
    const Walker3 *m = &ws.items[i];
    const float dx = m->body.pos.x + 5.0f, dz = m->body.pos.z + 5.0f;
    CHECK(wandered && SDL_sqrtf(dx * dx + dz * dz) <= ws.kinds[0].wander_radius + 1.0f);
    CHECK(m->state != WALKER3_CHASE && m->body.pos.y > -0.1f && m->body.pos.y < 0.1f);
}

/* Spawned behind the wall, the target in front: it goes round by the gap and strikes. */
static int wk_chase(Walkers3 *ws, const Walker3World *w, Vec3 target, int *swings, int *hits)
{
    *swings = *hits = 0;
    int reached = -1;
    for (int k = 0; k < 60 * 30; k++) {
        walkers3_tick(ws, w, target, true, WK_TICK);
        *swings += wk_events(ws, WALKER3_EV_SWING);
        *hits += wk_events(ws, WALKER3_EV_HIT);
        const Vec3 p = ws->items[0].body.pos;
        if (reached < 0 && SDL_sqrtf((p.x - target.x) * (p.x - target.x) + (p.z - target.z) * (p.z - target.z)) < 1.6f) reached = k;
    }
    return reached;
}

static void test_chase_round_the_wall(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wk_world(&t, true);
    CHECK(wk_nav.built);
    walkers3_init(&ws, NULL);
    (void)walkers3_spawn(&ws, 0, vec3(-4, 0, -4), 0.0f, 7, &t);
    const Vec3 target = vec3(-4, 0, 4);   /* straight ahead, behind the wall */
    walkers3_tick(&ws, &w, target, true, WK_TICK);
    CHECK(wk_events(&ws, WALKER3_EV_SPOTTED) == 1 && ws.items[0].state == WALKER3_CHASE);
    int swings = 0, hits = 0;
    const int reached = wk_chase(&ws, &w, target, &swings, &hits);
    CHECK(reached > 0 && swings >= 1 && hits >= 1);
    CHECK(ws.items[0].walk > 0.0f);   /* its legs moved, forward */
    /* Same seeds, same world: the same game. */
    static Walkers3 again;
    walkers3_init(&again, NULL);
    (void)walkers3_spawn(&again, 0, vec3(-4, 0, -4), 0.0f, 7, &t);
    walkers3_tick(&again, &w, target, true, WK_TICK);
    int s2 = 0, h2 = 0;
    CHECK(wk_chase(&again, &w, target, &s2, &h2) == reached && s2 == swings && h2 == hits);
    CHECK(same_bytes(&again.items[0].body.pos, &ws.items[0].body.pos, sizeof(Vec3)));
}

static void test_hurt_and_die(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wk_world(&t, false);
    Walker3Config c = walker3_config_default();
    c.pain_chance = 1.0f;
    walkers3_init(&ws, &c);
    (void)walkers3_spawn(&ws, 2, vec3(5, 0, -5), 0.0f, 1, &t);
    CHECK(!walkers3_hurt(&ws, 0, 10, vec3(1, 0, 0)) && ws.items[0].state == WALKER3_HURT && wk_events(&ws, WALKER3_EV_HURT) == 1);
    CHECK(ws.items[0].body.vel.x > 0.0f);
    walkers3_tick(&ws, &w, vec3(5, 0, 5), true, WK_TICK);
    CHECK(walkers3_hurt(&ws, 0, 100, vec3(1, 0, 0)) && ws.items[0].state == WALKER3_DEAD);
    CHECK(wk_events(&ws, WALKER3_EV_DIED) == 1 && !walkers3_hurt(&ws, 0, 5, vec3(1, 0, 0)) && walkers3_alive_count(&ws) == 0);
    Vec3 lo, hi;
    walkers3_box(&ws, &w, 0, &lo, &hi);
    CHECK(hi.y - lo.y > 1.7f);
    /* A kind with a hit box of its own (a low crawler): that size, on the same feet and round the same middle. */
    const Vec3 standing_lo = lo, standing_hi = hi;
    ws.kinds[ws.items[0].kind].box_height = 0.6f;
    ws.kinds[ws.items[0].kind].box_half_x = 0.7f;
    ws.kinds[ws.items[0].kind].box_half_z = 0.7f;
    walkers3_box(&ws, &w, 0, &lo, &hi);
    CHECK(lo.y == standing_lo.y && SDL_fabsf((hi.y - lo.y) - 0.6f) < 1e-5f && SDL_fabsf((hi.x - lo.x) - 1.4f) < 1e-5f);
    CHECK(SDL_fabsf((lo.x + hi.x) - (standing_lo.x + standing_hi.x)) < 1e-5f && SDL_fabsf((hi.z - lo.z) - 1.4f) < 1e-5f);
}

/* A box longer than it is wide, its middle ahead of the feet: it turns with the walker. */
static void test_box_turns(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wk_world(&t, false);
    walkers3_init(&ws, NULL);
    ws.kinds[0].box_half_x = 0.4f;
    ws.kinds[0].box_half_z = 0.7f;
    ws.kinds[0].box_offset_z = 0.2f;
    ws.kinds[0].box_height = 0.6f;
    (void)walkers3_spawn(&ws, 0, vec3(3, 0, 4), 0.0f, 1, &t);   /* facing +z */
    Vec3 lo, hi;
    walkers3_box(&ws, &w, 0, &lo, &hi);
    CHECK(SDL_fabsf((hi.x - lo.x) - 0.8f) < 1e-5f && SDL_fabsf((hi.z - lo.z) - 1.4f) < 1e-5f);
    CHECK(SDL_fabsf((lo.x + hi.x) * 0.5f - 3.0f) < 1e-5f && SDL_fabsf((lo.z + hi.z) * 0.5f - 4.2f) < 1e-5f);
    ws.items[0].body.yaw = 0.5f * SDL_PI_F;   /* facing +x: the long side lies along x, the middle ahead of it */
    walkers3_box(&ws, &w, 0, &lo, &hi);
    CHECK(SDL_fabsf((hi.x - lo.x) - 1.4f) < 1e-4f && SDL_fabsf((hi.z - lo.z) - 0.8f) < 1e-4f);
    CHECK(SDL_fabsf((lo.x + hi.x) * 0.5f - 3.2f) < 1e-4f && SDL_fabsf((lo.z + hi.z) * 0.5f - 4.0f) < 1e-4f);
    ws.items[0].body.yaw = 0.25f * SDL_PI_F;   /* at an angle the box round it is square-ish: |cos| hx + |sin| hz on both sides */
    walkers3_box(&ws, &w, 0, &lo, &hi);
    CHECK(SDL_fabsf((hi.x - lo.x) - 2.0f * 0.7071068f * 1.1f) < 1e-4f && SDL_fabsf((hi.z - lo.z) - (hi.x - lo.x)) < 1e-4f);
}

/* A ranged kind: fires from its range (an event with a muzzle and an aim, no blow), keeps its distance by walking
 * BACKWARDS, facing the target, and its walk cycle turns back while it goes. */
static void test_ranged_and_retreat(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wk_world(&t, true);
    walkers3_init(&ws, NULL);
    Walker3Config *c = &ws.kinds[0];
    c->fire_range = 12.0f;
    c->keep_distance = 6.0f;
    c->retreat_speed = 1.8f;
    c->muzzle_ahead = 0.0f;
    c->windup = 0.3f;
    c->cooldown = 1.0f;
    c->sight_range = 30.0f;
    (void)walkers3_spawn(&ws, 0, vec3(-8, 0, -12), 0.0f, 3, &t);   /* the same side of the wall as the target */
    const Vec3 target = vec3(-8, 0, -4);
    int fires = 0, hits = 0, backs = 0;
    float nearest = 1e30f;
    for (int k = 0; k < 60 * 6; k++) {
        walkers3_tick(&ws, &w, target, true, WK_TICK);
        for (int e = 0; e < ws.event_count; e++) {
            const Walker3Event *ev = &ws.events[e];
            hits += ev->kind == WALKER3_EV_HIT ? 1 : 0;
            if (ev->kind != WALKER3_EV_FIRE) continue;
            fires++;
            const Vec3 chest = vec3_add(target, vec3(0, 1.2f, 0));
            CHECK(ev->damage == c->damage && SDL_fabsf(ev->muzzle.y - ws.items[0].body.pos.y - c->eye_height) < 1e-4f);
            CHECK(vec3_length(vec3_sub(vec3_add(ev->muzzle, vec3_scale(ev->aim, vec3_length(vec3_sub(chest, ev->muzzle)))), chest)) < 1e-3f);
            CHECK(flat_gap(ws.items[0].body.pos, target) <= c->fire_range + 0.01f);
        }
        const Walker3 *m = &ws.items[0];
        nearest = SDL_min(nearest, flat_gap(m->body.pos, target));
    }
    CHECK(fires >= 2 && hits == 0);
    CHECK(nearest > 12.0f - 8.0f - 0.5f);   /* it did not close in to the blow's reach */
    /* The target walks up to it: it steps back, still facing it. */
    Walker3 *m = &ws.items[0];
    const Vec3 near_target = vec3_add(m->body.pos, vec3(0, 0, 2.5f));
    const float gap = flat_gap(m->body.pos, near_target);
    c->cooldown = 3.0f;   /* a walker stands through an attack: a longer pause between them leaves it time to step back */
    for (int k = 0; k < 60 * 4; k++) {
        walkers3_tick(&ws, &w, near_target, true, WK_TICK);
        const Vec3 moved = vec3(m->body.pos.x - m->body.prev_pos.x, 0, m->body.pos.z - m->body.prev_pos.z);
        if (vec3_dot(moved, vec3(SDL_sinf(m->body.yaw), 0, SDL_cosf(m->body.yaw))) < -0.001f) {
            backs++;   /* each step back turns the cycle back by exactly the metres times the stride */
            CHECK(SDL_fabsf(m->walk - m->prev_walk + vec3_length(moved) * c->stride) < 1e-4f);
        }
    }
    CHECK(flat_gap(m->body.pos, near_target) > gap + 0.7f);
    CHECK(SDL_fabsf(angle_delta(m->body.yaw, SDL_atan2f(near_target.x - m->body.pos.x, near_target.z - m->body.pos.z))) < 0.3f);
    CHECK(backs > 0);
}

/* Cornered against a wall it stands (the map links no step through it) and does not walk into it. */
static void test_retreat_cornered(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wk_world(&t, true);
    walkers3_init(&ws, NULL);
    Walker3Config *c = &ws.kinds[0];
    c->fire_range = 12.0f;
    c->keep_distance = 8.0f;
    c->retreat_speed = 1.8f;
    (void)walkers3_spawn(&ws, 0, vec3(-14.2f, 0, -14.2f), 0.0f, 5, &t);   /* in a corner of the floor */
    for (int k = 0; k < 60 * 4; k++) walkers3_tick(&ws, &w, vec3(-10, 0, -10), true, WK_TICK);
    const Walker3 *m = &ws.items[0];
    CHECK(m->body.pos.x > -14.7f && m->body.pos.z > -14.7f && m->body.on_ground && m->body.pos.y > -0.1f);
}

/* A hit between ticks: its event is still in the list after the next tick
 * (read there once), and gone after the one after; the tick's own events
 * come after it. A box asked for a walker out of range is empty, at 0. */
static void test_events_between_ticks(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wk_world(&t, false);
    walkers3_init(&ws, NULL);
    (void)walkers3_spawn(&ws, 0, vec3(5, 0, -5), 0.0f, 1, &t);
    (void)walkers3_spawn(&ws, 0, vec3(-5, 0, -5), 0.0f, 2, &t);
    walkers3_tick(&ws, &w, vec3(0, 0, 0), false, WK_TICK);
    CHECK(!walkers3_hurt(&ws, 0, 10, vec3(1, 0, 0)));
    CHECK(walkers3_hurt(&ws, 1, 1000, vec3(1, 0, 0)));
    walkers3_tick(&ws, &w, vec3(5, 0, -3), true, WK_TICK);   /* walker 0 sees the target: SPOTTED */
    CHECK(wk_events(&ws, WALKER3_EV_HURT) == 1 && wk_events(&ws, WALKER3_EV_DIED) == 1);
    CHECK(ws.events[0].kind == WALKER3_EV_HURT && ws.events[0].walker == 0 && ws.events[0].damage == 10);
    CHECK(ws.events[1].kind == WALKER3_EV_DIED && ws.events[1].walker == 1);
    walkers3_tick(&ws, &w, vec3(5, 0, -3), true, WK_TICK);
    CHECK(wk_events(&ws, WALKER3_EV_HURT) == 0 && wk_events(&ws, WALKER3_EV_DIED) == 0);
    Vec3 lo = vec3(9, 9, 9), hi = vec3(9, 9, 9);
    walkers3_box(&ws, &w, WALKERS3_MAX, &lo, &hi);
    CHECK(lo.x == 0.0f && lo.y == 0.0f && lo.z == 0.0f && hi.x == 0.0f && hi.y == 0.0f && hi.z == 0.0f);
    walkers3_box(&ws, &w, -1, &lo, &hi);
    CHECK(hi.y == 0.0f);
}

/* A wanderer whose way round the wall has not been searched yet (the map's
 * budget for the tick is spent: nav3d_budget) must not take "no next step
 * known" for "arrived" and idle: it stands, still wandering, and walks once
 * the search may go on. The state is set by hand here (a test may; a game
 * leaves it to the tick), so the spot to wander to is known. */
static void test_wander_waits_for_the_search(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wk_world(&t, true);
    walkers3_init(&ws, NULL);
    ws.kinds[0].wander_time = 60.0f;   /* the wander does not time out in this test */
    const int i = walkers3_spawn(&ws, 0, vec3(-6, 0, -6), 0.0f, 9, &t);
    REQUIRE(i == 0);
    for (int k = 0; k < 30; k++) walkers3_tick(&ws, &w, vec3(0, 0, 0), false, WK_TICK);   /* it lands and stands */
    Walker3 *m = &ws.items[i];
    m->state = WALKER3_WANDER;
    m->state_time = 0.0f;
    m->goal = -1;
    m->wander_to = vec3(-9, 0, 9);   /* the far side of the wall: only the map knows the way */
    const Vec3 start = m->body.pos;

    nav3d_budget(&wk_nav, 0);   /* not one node may be searched */
    for (int k = 0; k < 30; k++) walkers3_tick(&ws, &w, vec3(0, 0, 0), false, WK_TICK);
    CHECK(m->state == WALKER3_WANDER);
    CHECK(!nav3d_known(&wk_nav, m->node));   /* the search really is unfinished */
    CHECK(SDL_fabsf(m->body.pos.x - start.x) < 0.01f && SDL_fabsf(m->body.pos.z - start.z) < 0.01f);

    nav3d_budget(&wk_nav, -1);  /* no limit again (the other tests share this map) */
    for (int k = 0; k < 240; k++) walkers3_tick(&ws, &w, vec3(0, 0, 0), false, WK_TICK);
    const float dx = m->body.pos.x - start.x, dz = m->body.pos.z - start.z;
    CHECK(m->state == WALKER3_WANDER && SDL_sqrtf(dx * dx + dz * dz) > 0.25f);   /* on its way (a wander is a slow walk) */
}

static void test_separate(void)
{
    static Walkers3 ws;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = wk_world(&t, false);
    walkers3_init(&ws, NULL);
    (void)walkers3_spawn(&ws, 0, vec3(5, 0, -5), 0.0f, 1, &t);
    (void)walkers3_spawn(&ws, 0, vec3(5.2f, 0, -5), 0.0f, 2, &t);
    walkers3_separate(&ws, &w, NULL);
    CHECK(ws.items[1].body.pos.x - ws.items[0].body.pos.x >= 2.0f * t.half_width - 0.01f);
    for (int i = 2; i < WALKERS3_MAX; i++) (void)walkers3_spawn(&ws, 0, vec3(0, 0, -10), 0.0f, 3, &t);
    CHECK(walkers3_spawn(&ws, 0, vec3(0, 0, -10), 0.0f, 3, &t) == -1 && ws.dropped == 1);
}

int main(void)
{
    printf("test_walker3d\n");
    wk_build();
    test_idle_and_wander();
    test_chase_round_the_wall();
    test_hurt_and_die();
    test_box_turns();
    test_ranged_and_retreat();
    test_retreat_cornered();
    test_events_between_ticks();
    test_wander_waits_for_the_search();
    test_separate();
    return test_finish();
}
