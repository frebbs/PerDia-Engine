/* =============================================================================
 * tests/test_projectiles3d.c: shots that fly (systems/projectiles3d.h), no window
 *
 * A projectile flies its speed each tick and can be seen half way; a wall on
 * its line bursts it (pulled back by the stand-off, with the surface's normal
 * and number); a thin wall is not jumped by a fast one; a body nearer than
 * the wall is hit, a body behind it is not; its life spent gives EXPIRED; the
 * pool fills and says -1 and frees slots as projectiles end; the same
 * flights give the same bytes. Names carry a pj_ prefix (built with every game).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/collide3d.h"
#include "systems/projectiles3d.h"

static bool pj_near(float a, float b, float eps) { return SDL_fabsf(a - b) <= eps; }
#define NEAR pj_near

static const float PJ_TICK = 1.0f / 60.0f;

enum { PJ_SLOW, PJ_FAST, PJ_KINDS };

static const Projectiles3Config PJ_CFG = {
    { { 6.0f, 2.0f, 0.1f, 0.0f }, { 120.0f, 5.0f, 0.0f, 0.25f } }, PJ_KINDS,
};

/* The test's world: a wall across x = wall_x (thin, 2 cm), a box body, and a log of events. */
typedef struct PjWorld {
    float wall_x;        /* huge: no wall */
    Aabb3 body;
    bool  has_body;
    Projectile3Event log[16];
    int   events;
    float seen_radius;   /* the radius the target callback was last given */
} PjWorld;

static void pj_trace(void *user, Vec3 a, Vec3 b, Trace3 *out)
{
    const PjWorld *w = user;
    const Aabb3 wall = { vec3(w->wall_x, -5, -5), vec3(w->wall_x + 0.02f, 5, 5) };
    Hit3 hit;
    const float len = vec3_length(vec3_sub(b, a));
    if (len > 0.0f && ray3_aabb((Ray3){ a, vec3_scale(vec3_sub(b, a), 1.0f / len) }, wall, &hit) && hit.t <= len) {
        out->fraction = hit.t / len;
        out->normal = hit.normal;
        out->hit = 7;
    }
}

static int pj_target(void *user, int kind, Vec3 a, Vec3 dir, float len, float radius, float *dist)
{
    PjWorld *w = user;
    (void)kind;
    w->seen_radius = radius;
    if (!w->has_body) return -1;
    Aabb3 box = w->body;
    box.min = vec3_sub(box.min, vec3(radius, radius, radius));
    box.max = vec3_add(box.max, vec3(radius, radius, radius));
    Hit3 hit;
    if (!ray3_aabb((Ray3){ a, dir }, box, &hit) || hit.t > len) return -1;
    *dist = hit.t;
    return 3;
}

static void pj_event(void *user, const Projectile3Event *ev)
{
    PjWorld *w = user;
    if (w->events < 16) w->log[w->events] = *ev;
    w->events++;
}

static PjWorld pj_world(void)
{
    PjWorld w = { .wall_x = 1e9f };
    return w;
}

/* Ticks 'ticks' times through the world. */
static void pj_run(Projectiles3 *p, PjWorld *w, int ticks)
{
    const Projectiles3World pw = { w, pj_trace, pj_target, pj_event };
    for (int i = 0; i < ticks; i++) projectiles3_tick(p, &PJ_CFG, &pw, PJ_TICK);
}

static void test_flight_and_wall(void)
{
    static Projectiles3 p;
    projectiles3_clear(&p);
    PjWorld w = pj_world();
    w.wall_x = 3.0f;
    CHECK(projectiles3_spawn(&p, &PJ_CFG, PJ_SLOW, vec3(0, 1, 0), vec3(1, 0, 0), 5) == 0);
    pj_run(&p, &w, 15);   /* a quarter second: 1.5 m */
    CHECK(projectiles3_count(&p) == 1 && w.events == 0);
    CHECK(NEAR(p.items[0].pos.x, 1.5f, 1e-4f) && NEAR(p.items[0].prev_pos.x, 1.5f - 0.1f, 1e-4f));
    pj_run(&p, &w, 60);
    CHECK(projectiles3_count(&p) == 0 && w.events == 1);
    CHECK(w.log[0].type == PROJECTILE3_EV_BURST && w.log[0].hit == 7 && w.log[0].damage == 5 && w.log[0].slot == 0);
    CHECK(NEAR(w.log[0].pos.x, 3.0f, 1e-3f) && w.log[0].normal.x < -0.9f && w.log[0].target == -1);
}

static void test_fast_does_not_tunnel(void)
{
    static Projectiles3 p;
    projectiles3_clear(&p);
    PjWorld w = pj_world();
    w.wall_x = 3.0f;   /* 2 cm thick; a step of the fast kind is 2 m */
    (void)projectiles3_spawn(&p, &PJ_CFG, PJ_FAST, vec3(0, 1, 0), vec3(1, 0, 0), 1);
    pj_run(&p, &w, 10);
    CHECK(w.events == 1 && w.log[0].type == PROJECTILE3_EV_BURST);
    CHECK(NEAR(w.log[0].pos.x, 3.0f - 0.25f, 1e-3f));   /* pulled back by the stand-off */
    CHECK(NEAR(w.log[0].from.x, 2.0f, 1e-4f));          /* the step began at 2 m */
}

static void test_body_and_order(void)
{
    static Projectiles3 p;
    projectiles3_clear(&p);
    PjWorld w = pj_world();
    w.wall_x = 6.0f;
    w.has_body = true;
    w.body = aabb3_from_center(vec3(3.0f, 1.0f, 0.0f), vec3(0.5f, 0.5f, 0.5f));
    (void)projectiles3_spawn(&p, &PJ_CFG, PJ_SLOW, vec3(0, 1, 0), vec3(1, 0, 0), 9);
    pj_run(&p, &w, 90);
    CHECK(w.events == 1 && w.log[0].type == PROJECTILE3_EV_HIT && w.log[0].target == 3 && w.log[0].damage == 9);
    CHECK(NEAR(w.log[0].pos.x, 2.5f - 0.1f, 1e-3f) && NEAR(w.seen_radius, 0.1f, 1e-6f));   /* the box grown by the radius */
    /* A body BEHIND the wall is not hit: the wall's reach limits the search. */
    projectiles3_clear(&p);
    w.events = 0;
    w.body = aabb3_from_center(vec3(8.0f, 1.0f, 0.0f), vec3(0.5f, 0.5f, 0.5f));
    (void)projectiles3_spawn(&p, &PJ_CFG, PJ_SLOW, vec3(0, 1, 0), vec3(1, 0, 0), 9);
    pj_run(&p, &w, 120);
    CHECK(w.events == 1 && w.log[0].type == PROJECTILE3_EV_BURST);
}

static void test_expiry_and_pool(void)
{
    static Projectiles3 p;
    projectiles3_clear(&p);
    PjWorld w = pj_world();
    (void)projectiles3_spawn(&p, &PJ_CFG, PJ_SLOW, vec3(0, 1, 0), vec3(0, 1, 0), 2);
    pj_run(&p, &w, 119);
    CHECK(projectiles3_count(&p) == 1 && w.events == 0);
    pj_run(&p, &w, 3);
    CHECK(projectiles3_count(&p) == 0 && w.events == 1 && w.log[0].type == PROJECTILE3_EV_EXPIRED);
    CHECK(w.log[0].pos.y > 12.0f && w.log[0].dir.y > 0.99f);
    for (int i = 0; i < PROJECTILES3_MAX; i++) CHECK(projectiles3_spawn(&p, &PJ_CFG, PJ_SLOW, vec3(0, 1, 0), vec3(0, 1, 0), 1) == i);
    CHECK(projectiles3_spawn(&p, &PJ_CFG, PJ_SLOW, vec3(0, 1, 0), vec3(0, 1, 0), 1) == -1 && projectiles3_count(&p) == PROJECTILES3_MAX);
    CHECK(projectiles3_spawn(&p, &PJ_CFG, PJ_KINDS, vec3(0, 1, 0), vec3(0, 1, 0), 1) == -1);   /* no such kind */
    p.items[5].active = false;
    CHECK(projectiles3_spawn(&p, &PJ_CFG, PJ_FAST, vec3(0, 1, 0), vec3(0, 1, 0), 1) == 5);
    /* The full pool (0.141: PROJECTILES3_MAX is 256) flies at the wall (10 m square): each one ends there once. */
    projectiles3_clear(&p);
    for (int i = 0; i < PROJECTILES3_MAX; i++) (void)projectiles3_spawn(&p, &PJ_CFG, PJ_SLOW, vec3(0, 1.0f + (float)(i / 64) * 0.5f, (float)(i % 64) * 0.1f - 3.0f), vec3(1, 0, 0), 1);
    w = pj_world();
    w.wall_x = 3.0f;
    pj_run(&p, &w, 60);
    CHECK(projectiles3_count(&p) == 0 && w.events == PROJECTILES3_MAX && w.log[0].type == PROJECTILE3_EV_BURST);
}

/* A NULL world: no walls, no bodies, nobody listening: the projectile just flies and ends. */
static void test_no_callbacks_and_repeat(void)
{
    static Projectiles3 a, b;
    projectiles3_clear(&a);
    projectiles3_clear(&b);
    const Projectiles3World none = { NULL, NULL, NULL, NULL };
    for (int i = 0; i < 3; i++) {
        (void)projectiles3_spawn(&a, &PJ_CFG, i % 2, vec3((float)i, 1, 0), vec3(0, 0, 1), i);
        (void)projectiles3_spawn(&b, &PJ_CFG, i % 2, vec3((float)i, 1, 0), vec3(0, 0, 1), i);
    }
    for (int t = 0; t < 130; t++) {
        projectiles3_tick(&a, &PJ_CFG, &none, PJ_TICK);
        projectiles3_tick(&b, &PJ_CFG, &none, PJ_TICK);
    }
    CHECK(SDL_memcmp(&a, &b, sizeof a) == 0 && projectiles3_count(&a) == 1);   /* the two slow ones (life 2 s) are gone at 2.2 s; the fast one (5 s) flies on */
}

int main(void)
{
    printf("test_projectiles3d\n");
    test_flight_and_wall();
    test_fast_does_not_tunnel();
    test_body_and_order();
    test_expiry_and_pool();
    test_no_callbacks_and_repeat();
    return test_finish();
}
