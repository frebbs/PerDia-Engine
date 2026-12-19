/* =============================================================================
 * tests/test_units3d.c: the standing and hovering units (systems/units3d.h) and the one numbering
 * over them and the walkers (systems/targets3d.h), with no window
 *
 * A tiny level (a floor, and a wall that can hide the target) answers the
 * trace and the line of sight through the callbacks a game gives. A turret
 * sweeps while it sees no one, tracks a target it sees (SPOTTED once), turns
 * to it and fires bursts (FIRE events with muzzle, aim and damage), and goes
 * back to sweeping when the target is hidden for lose_time seconds; it never
 * moves. A drone hangs while it sees no one, then flies to its stand-off
 * distance and hover height from the target and fires single shots, falls to
 * the floor when killed. A hit wakes an idle unit and kills once; events made
 * between ticks are still there after the next tick. The muzzle callback
 * places a shot, and a wall between eye and muzzle moves it to the eye. Two
 * pools from the same seeds play the same. The targets view addresses
 * walkers and units by one number, in full pools too. Names carry a u3_ prefix (this test is
 * built with every game).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/brush3d.h"
#include "physics/collide3d.h"   /* Ray3, Aabb3, ray3_aabb: the brute-force check */
#include "systems/events3d.h"
#include "systems/projectiles3d.h"
#include "systems/targets3d.h"
#include "systems/units3d.h"

static const float U3_TICK = 1.0f / 60.0f;

typedef struct U3Level {
    Brush3 brushes[3];   /* 0: the floor, 1: a wall across z = 5, 2: a post beside the turret */
    int    count;
    bool   hidden;       /* the wall is up: it blocks the line of sight (and the trace) */
    bool   post;         /* the post is up */
    int    muzzle_calls; /* how often the muzzle callback was asked */
    Vec3   muzzle_at;    /* what it answers */
} U3Level;

static void u3_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    const U3Level *l = user;
    brush3_trace_begin(out);
    for (int i = 0; i < l->count; i++) {
        if ((i == 1 && !l->hidden) || (i == 2 && !l->post)) continue;   /* a brush that is not up */
        if (brush3_trace_may_touch(&l->brushes[i], start, end, half)) brush3_trace_clip(out, &l->brushes[i], i, start, end, half);
    }
    brush3_trace_finish(out, start, end);
}

static bool u3_sees(void *user, Vec3 eye, Vec3 target)
{
    Trace3 t;
    u3_trace(user, eye, target, vec3(0, 0, 0), &t);
    return !t.start_solid && t.fraction >= 0.999f;
}

static Vec3 u3_muzzle(void *user, int unit, int shot)
{
    U3Level *l = user;
    (void)unit;
    (void)shot;
    l->muzzle_calls++;
    return l->muzzle_at;
}

/* A floor 60 x 60 m (its top at y = 0), a wall across z = 5 that is only there while 'hidden', and a post at x = 1.5. */
static void u3_build(U3Level *l)
{
    SDL_memset(l, 0, sizeof *l);
    brush3_box(&l->brushes[l->count++], vec3(-30, -1, -30), vec3(30, 0, 30), 0);
    brush3_box(&l->brushes[l->count++], vec3(-30, 0, 4.8f), vec3(30, 6, 5.2f), 0);
    brush3_box(&l->brushes[l->count++], vec3(1.4f, 0, 9.0f), vec3(1.6f, 6, 11.0f), 0);
}

static Unit3World u3_world(U3Level *l, bool muzzle)
{
    return (Unit3World){ .move = { u3_trace, l }, .user = l, .sees = u3_sees, .muzzle = muzzle ? u3_muzzle : NULL };
}

static Unit3Target u3_target(Vec3 feet)
{
    return (Unit3Target){ .feet = feet, .middle = vec3_add(feet, vec3(0.0f, 1.2f, 0.0f)), .alive = true };
}

static int u3_count(const Units3 *us, Unit3EventKind kind)
{
    int n = 0;
    for (int i = 0; i < us->event_count; i++) n += us->events[i].kind == kind ? 1 : 0;
    return n;
}

/* Ticks 'seconds' and returns how many events of 'kind' were seen in all (the list read after each tick). */
static int u3_run(Units3 *us, const Unit3World *w, const Unit3Target *tg, float seconds, Unit3EventKind kind)
{
    int n = 0;
    const int ticks = (int)(seconds / U3_TICK + 0.5f);
    for (int t = 0; t < ticks; t++) {
        units3_tick(us, w, tg, U3_TICK);
        n += u3_count(us, kind);
    }
    return n;
}

static Vec3 u3_flat(Vec3 a, Vec3 b)
{
    return vec3(a.x - b.x, 0.0f, a.z - b.z);
}

static void test_defaults_and_spawn(void)
{
    static Units3 us;
    units3_init(&us, NULL);
    const Unit3Config stand = unit3_config_default(UNIT3_STAND), hover = unit3_config_default(UNIT3_HOVER);
    CHECK(stand.mode == UNIT3_STAND && hover.mode == UNIT3_HOVER && stand.burst >= 1 && hover.hover_height > 0.0f);
    us.kinds[1] = hover;
    const int t = units3_spawn(&us, 0, vec3(1, 0, 2), 0.5f, 9, 42);
    const int d = units3_spawn(&us, 1, vec3(1, 0, 2), 0.0f, 9, 43);
    CHECK(t == 0 && d == 1 && us.items[t].tag == 42 && us.items[d].tag == 43);
    CHECK(vec3_length(vec3_sub(us.items[t].pos, vec3(1, 0, 2))) < 1e-6f);               /* a turret stands on its foot */
    CHECK(SDL_fabsf(us.items[d].pos.y - hover.hover_height) < 1e-6f);                   /* a drone rises to its hover height */
    CHECK(us.items[t].health == stand.health && us.items[d].health == hover.health && units3_alive_count(&us) == 2);
    CHECK(us.items[t].home_yaw == 0.5f && us.items[t].state == UNIT3_IDLE && us.items[t].shot_age > 1e6f);
    Vec3 lo, hi;
    units3_box(&us, t, &lo, &hi);
    CHECK(SDL_fabsf(hi.x - lo.x - 2.0f * stand.box_half.x) < 1e-5f && SDL_fabsf(lo.y - (us.items[t].pos.y + stand.box_centre.y - stand.box_half.y)) < 1e-5f);
    units3_box(&us, -1, &lo, &hi);
    CHECK(vec3_length(lo) == 0.0f && vec3_length(hi) == 0.0f);
    units3_box(&us, UNITS3_MAX, &lo, &hi);
    CHECK(vec3_length(lo) == 0.0f && vec3_length(hi) == 0.0f);
    for (int i = 2; i < UNITS3_MAX; i++) CHECK(units3_spawn(&us, 0, vec3(0, 0, 0), 0.0f, 1, i) == i);
    CHECK(units3_spawn(&us, 0, vec3(0, 0, 0), 0.0f, 1, 0) == -1 && us.dropped == 1);
}

static void test_turret(void)
{
    static U3Level lv;
    static Units3 us;
    u3_build(&lv);
    units3_init(&us, NULL);
    const Unit3Config cfg = us.kinds[0];
    const Unit3World w = u3_world(&lv, false);
    const int i = units3_spawn(&us, 0, vec3(0, 0, 10), SDL_PI_F, 1, 0);   /* facing -z ... */
    const Vec3 stood = us.items[i].pos;
    /* No one about: the target is dead, so it sweeps without a sound. */
    Unit3Target tg = u3_target(vec3(0, 0, 0));
    tg.alive = false;
    float least = 9.0f, most = -9.0f;
    for (int t = 0; t < 600; t++) {
        units3_tick(&us, &w, &tg, U3_TICK);
        const float off = angle_delta(us.items[i].home_yaw, us.items[i].yaw);
        least = SDL_min(least, off);
        most = SDL_max(most, off);
    }
    CHECK(us.items[i].state == UNIT3_IDLE && least < -0.2f && most > 0.2f && least >= -cfg.scan_arc - 0.05f && most <= cfg.scan_arc + 0.05f);
    CHECK(us.event_count == 0);
    /* It sees the target 10 m off: SPOTTED once, a breath, then a burst of exactly 'burst' shots. */
    tg = u3_target(vec3(0, 0, 0));
    units3_tick(&us, &w, &tg, U3_TICK);
    CHECK(us.items[i].state == UNIT3_TRACK && u3_count(&us, UNIT3_EV_SPOTTED) == 1 && u3_count(&us, UNIT3_EV_FIRE) == 0);
    CHECK(us.events[0].unit == i && us.events[0].type == 0 && vec3_length(vec3_sub(us.events[0].pos, stood)) < 1e-6f);
    int fires = 0;
    float first_at = -1.0f;
    for (int t = 0; t < 60 * 6; t++) {
        units3_tick(&us, &w, &tg, U3_TICK);
        for (int e = 0; e < us.event_count; e++) {
            const Unit3Event *ev = &us.events[e];
            if (ev->kind != UNIT3_EV_FIRE) continue;
            if (first_at < 0.0f) first_at = (float)t * U3_TICK;
            fires++;
            const Vec3 want = vec3_normalise(vec3_sub(tg.middle, ev->muzzle), vec3(0, 0, 1));
            CHECK(ev->damage == cfg.damage && ev->shot == fires - 1 && ev->unit == i);
            CHECK(vec3_dot(want, ev->aim) > 0.99f && SDL_fabsf(vec3_length(ev->aim) - 1.0f) < 1e-4f);
            CHECK(vec3_length(vec3_sub(ev->muzzle, units3_eye(&us, &us.items[i]))) < 1e-5f);   /* no muzzle callback: the eye */
        }
        CHECK(vec3_length(vec3_sub(us.items[i].pos, stood)) == 0.0f);   /* it never moves */
    }
    CHECK(first_at >= cfg.react_time - 0.05f);
    CHECK(fires >= 2 * cfg.burst && us.items[i].shots == fires);   /* at least two bursts in six seconds */
    CHECK(SDL_fabsf(angle_delta(us.items[i].yaw, SDL_PI_F)) < 0.2f);   /* it faces the target: straight along -z, a bearing of pi */
    /* The wall goes up: it cannot see, loses the hunt after lose_time, and sweeps again. */
    lv.hidden = true;
    (void)u3_run(&us, &w, &tg, cfg.lose_time - 0.5f, UNIT3_EV_FIRE);
    CHECK(us.items[i].state == UNIT3_TRACK);
    (void)u3_run(&us, &w, &tg, 1.5f, UNIT3_EV_FIRE);
    CHECK(us.items[i].state == UNIT3_IDLE && us.items[i].burst_left == 0);
    /* Out of sight range is the same as hidden. */
    lv.hidden = false;
    tg = u3_target(vec3(0, 0, 10.0f - cfg.sight_range - 3.0f));
    CHECK(u3_run(&us, &w, &tg, 2.0f, UNIT3_EV_SPOTTED) == 0 && us.items[i].state == UNIT3_IDLE);
}

static void test_drone(void)
{
    static U3Level lv;
    static Units3 us;
    u3_build(&lv);
    units3_init(&us, NULL);
    us.kinds[1] = unit3_config_default(UNIT3_HOVER);
    const Unit3Config cfg = us.kinds[1];
    const Unit3World w = u3_world(&lv, false);
    const int i = units3_spawn(&us, 1, vec3(0, 0, 12), 0.0f, 3, 0);
    Unit3Target tg = u3_target(vec3(0, 0, 0));
    /* Unseen (the wall is up between them): it hangs where it is, the whole while. */
    lv.hidden = true;
    const Vec3 hung = us.items[i].pos;
    CHECK(u3_run(&us, &w, &tg, 3.0f, UNIT3_EV_SPOTTED) == 0 && vec3_length(vec3_sub(us.items[i].pos, hung)) < 1e-5f);
    /* Seen: it comes to its stand-off distance and hover height, and fires single shots. */
    lv.hidden = false;
    tg = u3_target(vec3(0, 0, 4.0f));   /* 8 m from it, nearer than the stand-off in z: it backs off ... */
    tg.middle = vec3_add(tg.feet, vec3(0, 1.2f, 0));
    const int fires = u3_run(&us, &w, &tg, 10.0f, UNIT3_EV_FIRE);
    const Vec3 d = u3_flat(us.items[i].pos, tg.feet);
    CHECK(us.items[i].state == UNIT3_TRACK && SDL_fabsf(vec3_length(d) - cfg.standoff) < 1.5f);
    CHECK(SDL_fabsf(us.items[i].pos.y - (tg.feet.y + cfg.hover_height)) < 0.3f);
    CHECK(fires >= 4 && fires <= (int)(10.0f / cfg.cooldown) + 1 && us.items[i].shots == fires);
    CHECK(vec3_length(us.items[i].vel) <= cfg.speed * 1.5f + 0.01f);
    /* It turned to the target (its yaw is the bearing). */
    const Vec3 to = vec3_sub(tg.feet, us.items[i].pos);
    CHECK(SDL_fabsf(angle_delta(us.items[i].yaw, SDL_atan2f(to.x, to.z))) < 0.3f);
    tg = u3_target(vec3(0, 0, 4.0f));
    /* No trace in the world: it does not move. */
    Unit3World none = w;
    none.move.trace = NULL;
    const Vec3 here = us.items[i].pos;
    (void)u3_run(&us, &none, &tg, 1.0f, UNIT3_EV_FIRE);
    CHECK(vec3_length(vec3_sub(us.items[i].pos, here)) == 0.0f);
}

static void test_hurt_and_fall(void)
{
    static U3Level lv;
    static Units3 us;
    u3_build(&lv);
    units3_init(&us, NULL);
    us.kinds[1] = unit3_config_default(UNIT3_HOVER);
    const Unit3World w = u3_world(&lv, false);
    const int t = units3_spawn(&us, 0, vec3(0, 0, 10), SDL_PI_F, 1, 0);
    const int d = units3_spawn(&us, 1, vec3(5, 0, 10), 0.0f, 2, 0);
    lv.hidden = true;
    const Unit3Target tg = u3_target(vec3(0, 0, 0));
    CHECK(!units3_hurt(&us, t, 0, vec3(0, 0, 1)) && !units3_hurt(&us, -1, 5, vec3(0, 0, 1)) && !units3_hurt(&us, UNITS3_MAX, 5, vec3(0, 0, 1)));
    /* A hit from out of sight wakes an idle one; a hovering one is pushed. */
    CHECK(!units3_hurt(&us, t, 1, vec3(0, 0, 1)) && us.items[t].state == UNIT3_TRACK && us.items[t].hurt_flash == 1.0f);
    CHECK(!units3_hurt(&us, d, 1, vec3(1, 0, 0)) && us.items[d].vel.x > 1.0f && us.items[d].state == UNIT3_TRACK);
    CHECK(us.items[t].cooldown >= us.kinds[0].react_time - 1e-6f);
    CHECK(us.event_count == 2 && us.events[0].kind == UNIT3_EV_HURT && us.events[0].damage == 1 && us.events[1].unit == d);
    /* The between-ticks events are still there after the next tick, once; the tick before's are gone the tick after. */
    units3_tick(&us, &w, &tg, U3_TICK);
    CHECK(u3_count(&us, UNIT3_EV_HURT) == 2);
    units3_tick(&us, &w, &tg, U3_TICK);
    CHECK(u3_count(&us, UNIT3_EV_HURT) == 0);
    /* The killing hit: once. A dead one is not hurt again; its slot is not free; it keeps its box. */
    CHECK(units3_hurt(&us, t, 100000, vec3(0, 0, 1)) && us.items[t].state == UNIT3_DEAD && !unit3_alive(&us.items[t]));
    CHECK(!units3_hurt(&us, t, 5, vec3(0, 0, 1)) && units3_alive_count(&us) == 1);
    CHECK(us.events[us.event_count - 1].kind == UNIT3_EV_DIED && us.events[us.event_count - 1].damage == 100000);
    CHECK(units3_spawn(&us, 0, vec3(0, 0, 0), 0.0f, 1, 0) == 2);
    /* A dead drone falls to the floor and lies still; a dead turret does nothing. */
    CHECK(units3_hurt(&us, d, 100000, vec3(0, 0, 1)));
    (void)u3_run(&us, &w, &tg, 3.0f, UNIT3_EV_FIRE);
    CHECK(us.items[d].settled && us.items[d].pos.y < us.kinds[1].box_half.y + 0.05f && us.items[d].pos.y > 0.0f);
    const Vec3 lay = us.items[d].pos;
    (void)u3_run(&us, &w, &tg, 1.0f, UNIT3_EV_FIRE);
    CHECK(vec3_length(vec3_sub(us.items[d].pos, lay)) == 0.0f);
}

static void test_muzzle(void)
{
    static U3Level lv;
    static Units3 us;
    u3_build(&lv);
    units3_init(&us, NULL);
    const Unit3World w = u3_world(&lv, true);
    (void)units3_spawn(&us, 0, vec3(0, 0, 10), SDL_PI_F, 1, 0);
    const Unit3Target tg = u3_target(vec3(0, 0, 0));
    /* The callback's muzzle, in the clear, is where the first shot starts (and it is asked for that shot). */
    lv.muzzle_at = vec3(0.3f, 1.4f, 9.5f);
    Vec3 first = vec3(0, 0, 0);
    for (int t = 0; t < 400 && first.y == 0.0f; t++) {
        units3_tick(&us, &w, &tg, U3_TICK);
        for (int e = 0; e < us.event_count; e++) if (us.events[e].kind == UNIT3_EV_FIRE) first = us.events[e].muzzle;
    }
    CHECK(lv.muzzle_calls >= 1 && vec3_length(vec3_sub(first, lv.muzzle_at)) < 1e-6f);
    /* A muzzle beyond the post (x 1.4 .. 1.6, beside the line to the target) has no clear line to the eye:
     * the shot leaves from the eye instead. */
    static Units3 two;
    units3_init(&two, NULL);
    (void)units3_spawn(&two, 0, vec3(0, 0, 10), SDL_PI_F, 1, 0);
    lv.post = true;
    lv.muzzle_at = vec3(3.0f, 1.0f, 10.0f);
    Vec3 from = vec3(9, 9, 9);
    for (int t = 0; t < 400 && from.x == 9.0f; t++) {
        units3_tick(&two, &w, &tg, U3_TICK);
        for (int e = 0; e < two.event_count; e++) if (two.events[e].kind == UNIT3_EV_FIRE) from = two.events[e].muzzle;
    }
    CHECK(vec3_length(vec3_sub(from, units3_eye(&two, &two.items[0]))) < 1e-5f);
}

static void test_same_seeds_same_play(void)
{
    static U3Level lv;
    static Units3 a, b;
    u3_build(&lv);
    Unit3World w = u3_world(&lv, false);
    units3_init(&a, NULL);
    units3_init(&b, NULL);
    a.kinds[1] = b.kinds[1] = unit3_config_default(UNIT3_HOVER);
    for (int k = 0; k < 4; k++) {
        (void)units3_spawn(&a, k % 2, vec3((float)k * 3.0f, 0, 12), 0.1f * (float)k, 77, k);
        (void)units3_spawn(&b, k % 2, vec3((float)k * 3.0f, 0, 12), 0.1f * (float)k, 77, k);
    }
    for (int t = 0; t < 900; t++) {
        const Unit3Target tg = u3_target(vec3(2.0f * SDL_sinf((float)t * 0.02f), 0, 3.0f));
        units3_tick(&a, &w, &tg, U3_TICK);
        units3_tick(&b, &w, &tg, U3_TICK);
    }
    CHECK(SDL_memcmp(&a, &b, sizeof a) == 0 && a.items[0].shots > 0);
    /* Another seed throws its shots differently. */
    static Units3 c;
    units3_init(&c, NULL);
    c.kinds[1] = a.kinds[1];
    for (int k = 0; k < 4; k++) (void)units3_spawn(&c, k % 2, vec3((float)k * 3.0f, 0, 12), 0.1f * (float)k, 78, k);
    for (int t = 0; t < 900; t++) {
        const Unit3Target tg = u3_target(vec3(2.0f * SDL_sinf((float)t * 0.02f), 0, 3.0f));
        units3_tick(&c, &w, &tg, U3_TICK);
    }
    CHECK(SDL_memcmp(&a.items[1], &c.items[1], sizeof a.items[1]) != 0);
}

static void test_targets(void)
{
    static Walkers3 ws;
    static Units3 us;
    walkers3_init(&ws, NULL);
    units3_init(&us, NULL);
    us.kinds[1] = unit3_config_default(UNIT3_HOVER);
    const int wk = walkers3_spawn(&ws, 0, vec3(0, 0, 0), 0.0f, 5, NULL);
    const int tu = units3_spawn(&us, 0, vec3(0, 0, 8), 0.0f, 5, 0);
    const int dr = units3_spawn(&us, 1, vec3(4, 0, 8), 0.0f, 5, 0);
    const Walker3World ww = { .tuning = NULL };
    const float aim[2] = { 1.1f, 0.3f };
    const Targets3 tg = { &ws, &ww, &us, aim, 2 };
    const int tt = WALKERS3_MAX + tu, td = WALKERS3_MAX + dr;
    CHECK(TARGETS3_MAX == WALKERS3_MAX + UNITS3_MAX);
    CHECK(targets3_alive(&tg, wk) && targets3_alive(&tg, tt) && targets3_alive(&tg, td) && !targets3_alive(&tg, 1) && !targets3_alive(&tg, WALKERS3_MAX + 5));
    CHECK(!targets3_alive(&tg, -1) && !targets3_alive(&tg, TARGETS3_MAX));
    CHECK(targets3_kind(&tg, wk) == 0 && targets3_kind(&tg, td) == 1 && targets3_kind(&tg, -4) == 0);
    CHECK(vec3_length(vec3_sub(targets3_pos(&tg, tt), vec3(0, 0, 8))) < 1e-6f && targets3_pos(&tg, wk).z == 0.0f);
    /* The walker is aimed at by its kind's height, a unit at its box's middle. */
    CHECK(SDL_fabsf(targets3_centre(&tg, wk).y - 1.1f) < 1e-6f);
    Vec3 lo, hi;
    units3_box(&us, tu, &lo, &hi);
    CHECK(vec3_length(vec3_sub(targets3_centre(&tg, tt), vec3_scale(vec3_add(lo, hi), 0.5f))) < 1e-6f);
    Vec3 tlo, thi;
    targets3_box(&tg, tt, &tlo, &thi);
    CHECK(vec3_length(vec3_sub(tlo, lo)) == 0.0f && vec3_length(vec3_sub(thi, hi)) == 0.0f);
    targets3_box(&tg, TARGETS3_MAX + 3, &tlo, &thi);
    CHECK(vec3_length(tlo) == 0.0f && vec3_length(thi) == 0.0f);
    /* A line along z from the origin side meets the walker first, then the turret; from the far side the turret. */
    float dist = 0.0f;
    CHECK(targets3_on_line(&tg, vec3(0, 0.5f, -5), vec3(0, 0, 1), 50.0f, &dist) == wk && dist > 4.0f && dist < 5.0f);
    CHECK(targets3_on_line(&tg, vec3(0, 0.5f, 20), vec3(0, 0, -1), 50.0f, &dist) == tt && dist > 11.0f && dist < 12.0f);
    CHECK(targets3_on_line(&tg, vec3(0, 0.5f, -5), vec3(0, 0, 1), 3.0f, &dist) == -1 && dist == 3.0f);
    CHECK(targets3_on_line(&tg, vec3(0, 30.0f, -5), vec3(0, 0, 1), 50.0f, &dist) == -1);
    /* Hurt goes to the right pool, and says once that it destroyed one. */
    CHECK(!targets3_hurt(&ws, &us, wk, 5, vec3(0, 0, 1)) && ws.items[wk].health == ws.kinds[0].health - 5);
    CHECK(!targets3_hurt(&ws, &us, td, 5, vec3(0, 0, 1)) && us.items[dr].health == us.kinds[1].health - 5);
    CHECK(targets3_hurt(&ws, &us, tt, 100000, vec3(0, 0, 1)) && !targets3_alive(&tg, tt) && !targets3_hurt(&ws, &us, tt, 5, vec3(0, 0, 1)));
    CHECK(targets3_hurt(&ws, &us, wk, 100000, vec3(0, 0, 1)) && !targets3_alive(&tg, wk));
    CHECK(!targets3_hurt(&ws, &us, -1, 5, vec3(0, 0, 1)) && !targets3_hurt(&ws, &us, TARGETS3_MAX, 5, vec3(0, 0, 1)));
    /* Wrecks are not struck: both on the line are dead now. */
    CHECK(targets3_on_line(&tg, vec3(0, 0.5f, 20), vec3(0, 0, -1), 50.0f, &dist) == -1 && dist == 50.0f);
}

/* The events table: a unit's events reach the game's event type with the right values. */
enum { U3_EVT_SPOTTED = 1, U3_EVT_SHOT = 2 };
typedef struct U3Game { int spotted, shots, damage_sum; Vec3 muzzle; } U3Game;

static void u3_emit(void *user, int event, int value, Vec3 at)
{
    U3Game *g = user;
    (void)at;
    if (event == U3_EVT_SPOTTED) g->spotted += value + 1;
    if (event == U3_EVT_SHOT) g->shots++;
}

static int u3_act_shot(void *user, const Events3Event *ev, int value)
{
    U3Game *g = user;
    CHECK(ev->unit != NULL && ev->walker == NULL && ev->unit->kind == UNIT3_EV_FIRE);
    g->damage_sum += value;
    g->muzzle = ev->unit->muzzle;
    return value;
}

static void test_events_table(void)
{
    static U3Level lv;
    static Units3 us;
    u3_build(&lv);
    units3_init(&us, NULL);
    us.kinds[1] = unit3_config_default(UNIT3_HOVER);
    const Unit3World w = u3_world(&lv, true);
    lv.muzzle_at = vec3(0.1f, 1.5f, 9.0f);
    (void)units3_spawn(&us, 1, vec3(0, 0, 10), 0.0f, 4, 0);
    static const Events3Row ROWS[] = {
        { EVENTS3_UNITS, UNIT3_EV_SPOTTED, EVENTS3_ANY, U3_EVT_SPOTTED, EVENTS3_VALUE_TYPE, NULL },
        { EVENTS3_UNITS, UNIT3_EV_FIRE, 1, U3_EVT_SHOT, EVENTS3_VALUE_AMOUNT, u3_act_shot },
    };
    U3Game g = { 0 };
    const Events3Map map = { ROWS, 2, u3_emit, &g };
    const Unit3Target tg = u3_target(vec3(0, 0, 0));
    int matched = 0;
    for (int t = 0; t < 300; t++) {
        units3_tick(&us, &w, &tg, U3_TICK);
        matched += events3_units(&map, &us);
    }
    CHECK(g.spotted == 2 && g.shots >= 2 && g.damage_sum == g.shots * us.kinds[1].damage && matched == 1 + g.shots);
    CHECK(vec3_length(vec3_sub(g.muzzle, lv.muzzle_at)) < 1e-6f);
}

/* The nearest target a line strikes, every box tried (targets3_on_line
 * without its broad phase): what the broad phase must not change. */
static int u3_on_line_brute(const Targets3 *tg, Vec3 a, Vec3 dir, float len, float *dist)
{
    int best = -1;
    for (int t = 0; t < TARGETS3_MAX; t++) {
        if (!targets3_alive(tg, t)) continue;
        Aabb3 box;
        targets3_box(tg, t, &box.min, &box.max);
        Hit3 hit;
        if (ray3_aabb((Ray3){ a, dir }, box, &hit) && hit.t >= 0.0f && hit.t < len) {
            len = hit.t;
            best = t;
        }
    }
    *dist = len;
    return best;
}

/* Lines over the pools, timed: 'diagonal' false, PROJECTILES3_MAX lines
 * along z down the walkers' columns; true, as many across the pools at a
 * slant (the case a box round the line helps least). Each answer is
 * checked against every box tried. Milliseconds for them all. */
static double u3_time_lines(const Targets3 *tg, bool diagonal, int *struck, int *differ)
{
    *struck = *differ = 0;
    double ms = 0.0;
    for (int k = 0; k < PROJECTILES3_MAX; k++) {
        const Vec3 a = diagonal ? vec3(-5.0f, 0.5f + (float)(k % 7) * 0.2f, (float)(k % 32) * 1.5f - 10.0f)
                                : vec3((float)(k % 16) * 2.0f, 0.5f, -5);
        const Vec3 dir = diagonal ? vec3_normalise(vec3(1.0f, 0.0f, 0.4f + (float)(k % 5) * 0.1f), vec3(1, 0, 0)) : vec3(0, 0, 1);
        float dist = 0.0f, brute = 0.0f;
        const Uint64 start = SDL_GetPerformanceCounter();
        const int hit = targets3_on_line(tg, a, dir, 100.0f, &dist);
        ms += (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency();
        *struck += hit >= 0 ? 1 : 0;
        *differ += hit != u3_on_line_brute(tg, a, dir, 100.0f, &brute) || dist != brute ? 1 : 0;
    }
    return ms;
}

/* walkers3_bound: the sphere holds every corner of the hit box walkers3_box
 * gives (the box round the turned one), at any yaw, for a standing body's
 * box and for a long box set off its feet. */
static void test_walker_bound(void)
{
    static Walkers3 ws;
    walkers3_init(&ws, NULL);
    ws.kinds[1].box_half_x = 0.5f;
    ws.kinds[1].box_half_z = 1.4f;
    ws.kinds[1].box_offset_x = 0.2f;
    ws.kinds[1].box_offset_z = 0.6f;
    ws.kinds[1].box_height = 0.7f;
    const PmoveTuning tuning = pmove3_default_tuning();
    const Walker3World ww = { .tuning = &tuning };
    int outside = 0;
    for (int kind = 0; kind < 2; kind++) {
        const int i = walkers3_spawn(&ws, kind, vec3(3, 1, -2), 0.0f, 5, &tuning);
        REQUIRE(i >= 0);
        float rise = 0.0f, radius = 0.0f;
        walkers3_bound(&ws, &ww, kind, &rise, &radius);
        for (int y = 0; y < 16; y++) {
            ws.items[i].body.yaw = (float)y * 0.41f;
            Vec3 lo, hi;
            walkers3_box(&ws, &ww, i, &lo, &hi);
            const Vec3 mid = vec3(3, 1 + rise, -2);
            for (int corner = 0; corner < 8; corner++) {   /* every corner of the box a line is tried on */
                const Vec3 p = vec3((corner & 1) ? hi.x : lo.x, (corner & 2) ? hi.y : lo.y, (corner & 4) ? hi.z : lo.z);
                outside += vec3_length(vec3_sub(p, mid)) > radius + 1e-4f ? 1 : 0;
            }
        }
    }
    CHECK(outside == 0);
}

/* Both pools FULL (0.141: 256 walkers and 64 units, TARGETS3_MAX 320 numbers;
 * a third of the walkers a long kind, turned every way):
 * the last number of each pool is addressed and struck, and a line per
 * projectile of a full pool (PROJECTILES3_MAX lines, each looking at every
 * target) is timed and printed: a projectile's step asks this once. Each
 * answer is the one every box tried gives (the broad phase changes none). */
static void test_targets_full(void)
{
    static Walkers3 ws;
    static Units3 us;
    walkers3_init(&ws, NULL);
    units3_init(&us, NULL);
    us.kinds[0].sight_range = 60.0f;   /* every unit sees the target from where it stands */
    ws.kinds[1].box_half_x = 0.4f;   /* a long kind, its box set ahead of its feet and turned (each third walker) */
    ws.kinds[1].box_half_z = 0.9f;
    ws.kinds[1].box_offset_z = 0.4f;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        const int kind = i % 3 == 1 ? 1 : 0;
        CHECK(walkers3_spawn(&ws, kind, vec3((float)(i % 16) * 2.0f, 0, (float)(i / 16) * 2.0f), 0.3f + (float)i * 0.37f, (Uint64)i, NULL) == i);
    }
    for (int i = 0; i < UNITS3_MAX; i++) CHECK(units3_spawn(&us, 0, vec3((float)(i % 16) * 2.0f, 0, 40.0f + (float)(i / 16) * 2.0f), 0.0f, (Uint64)i, 0) == i);
    const PmoveTuning tuning = pmove3_default_tuning();
    const Walker3World ww = { .tuning = &tuning };   /* a game's: the bodies' numbers made once, not for every box */
    const Targets3 tg = { &ws, &ww, &us, NULL, 0 };
    /* The full pool of units ticks, every one seeing the target at once: every SPOTTED event is kept. */
    static U3Level lv;
    const Unit3World uw = u3_world(&lv, false);
    const Unit3Target ut = u3_target(vec3(15, 0, 43));
    units3_tick(&us, &uw, &ut, U3_TICK);
    CHECK(us.dropped == 0 && us.event_count >= UNITS3_MAX);
    float dist = 0.0f;
    /* Down x = 30 (the last column of each): the last walker first from below, the last unit first from above. */
    CHECK(targets3_on_line(&tg, vec3(30, 0.5f, 31), vec3(0, 0, -1), 5.0f, &dist) == WALKERS3_MAX - 1);
    CHECK(targets3_on_line(&tg, vec3(30, 0.5f, 60), vec3(0, 0, -1), 20.0f, &dist) == TARGETS3_MAX - 1);
    int struck = 0, differ = 0, slant_struck = 0, slant_differ = 0;
    const double ms = u3_time_lines(&tg, false, &struck, &differ);
    const double slant = u3_time_lines(&tg, true, &slant_struck, &slant_differ);
    printf("  %d lines over %d targets: %.3f ms along the columns, %.3f ms at a slant\n", PROJECTILES3_MAX, TARGETS3_MAX, ms, slant);
    CHECK(struck == PROJECTILES3_MAX && differ == 0 && ms < 250.0);
    CHECK(slant_struck > 0 && slant_differ == 0 && slant < 250.0);
}

int main(void)
{
    printf("test_units3d\n");
    test_defaults_and_spawn();
    test_turret();
    test_drone();
    test_hurt_and_fall();
    test_muzzle();
    test_same_seeds_same_play();
    test_targets();
    test_walker_bound();
    test_targets_full();
    test_events_table();
    return test_finish();
}
