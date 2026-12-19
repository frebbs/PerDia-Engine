/* =============================================================================
 * tests/test_rigid3d.c: the rigid body world (physics/rigid3d.h), part one
 *
 * Shapes and contacts against answers worked out by hand, then the solver:
 * a box that rests, a stack of ten that stands, momentum kept in a collision,
 * sleeping and waking, and DETERMINISM: the same scene stepped twice, and
 * stepped on from a copy of its block, gives the same bytes, and a scene's
 * fingerprint after a fixed number of steps is a number written down here (on
 * another machine or compiler the same number proves the same arithmetic).
 * Joints, rays, the walking body and the step's cost: test_rigid3d_world.c.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/brush3d.h"
#include "physics/rigid3d.h"
#include "physics/rigid3d_internal.h"   /* r3_collide: the narrow phase alone */

enum { SB = 64, SH = 8, SJ = 8, SM = 256 };
typedef RIGID3_STORE(SB, SH, SJ, SM) SmallStore;
static SmallStore g_small, g_small2;   /* big: 'static', off the stack */

static const float DT = 1.0f / 60.0f;

static bool near(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

static bool near3(Vec3 a, Vec3 b, float eps)
{
    return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps);
}

static Rigid3World *small_world(SmallStore *s)
{
    const bool ok = rigid3_init(&s->world, sizeof *s, SB, SH, SJ, SM);
    CHECK(ok);
    return &s->world;
}

/* A floor: a static box whose top is y = 0. */
static int add_floor(Rigid3World *w)
{
    Brush3 floor;
    brush3_box(&floor, vec3(-20.0f, -1.0f, -20.0f), vec3(20.0f, 0.0f, 20.0f), 0);
    return rigid3_add_brush(w, &floor, 0.6f, 0.0f, -1);
}

static int add_box(Rigid3World *w, Vec3 pos, Vec3 half)
{
    Rigid3BodyDef d = rigid3_body_def(RIGID3_BOX, half);
    d.pos = pos;
    return rigid3_add(w, &d);
}

/* ---- Small sums ------------------------------------------------------------------- */

static void test_sums(void)
{
    float worst = 0.0f;
    for (int i = 0; i < 720; i++) {
        const float a = -SDL_PI_F + (float)i * (2.0f * SDL_PI_F / 720.0f);
        const float r = 0.3f + (float)(i % 7);
        worst = SDL_max(worst, SDL_fabsf(rigid3_atan2(r * SDL_sinf(a), r * SDL_cosf(a)) - SDL_atan2f(r * SDL_sinf(a), r * SDL_cosf(a))));
    }
    CHECK(worst < 2.0e-5f);
    CHECK(rigid3_atan2(0.0f, 0.0f) == 0.0f);
    const Vec3 ns[4] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0.6f, 0.0f, 0.8f }, { -0.48f, 0.6f, -0.64f } };
    for (int i = 0; i < 4; i++) {
        Vec3 t1, t2;
        rigid3_tangents(ns[i], &t1, &t2);
        CHECK(near(vec3_dot(t1, ns[i]), 0.0f, 1e-6f) && near(vec3_dot(t2, ns[i]), 0.0f, 1e-6f) && near(vec3_dot(t1, t2), 0.0f, 1e-6f));
        CHECK(near(vec3_length(t1), 1.0f, 1e-6f) && near(vec3_length(t2), 1.0f, 1e-6f));
    }
}

/* ---- Hulls and mass ---------------------------------------------------------------- */

static void test_hulls(void)
{
    Rigid3World *w = small_world(&g_small);
    /* A box brush as a hull: 8 corners, 6 faces, 12 edges; its volume and
     * inertia those of a box. */
    Brush3 b;
    brush3_box(&b, vec3(1.0f, 2.0f, 3.0f), vec3(3.0f, 3.0f, 3.5f), 0);   /* 2 x 1 x 0.5 m */
    Vec3 centre;
    const int h = rigid3_add_hull(w, &b, &centre);
    REQUIRE(h >= 0);
    const Rigid3Hull *hull = rigid3_hull(w, h);
    CHECK(hull->corner_count == 8 && hull->face_count == 6 && hull->edge_count == 12);
    CHECK(near3(centre, vec3(2.0f, 2.5f, 3.25f), 1e-5f));
    CHECK(near(hull->volume, 1.0f, 1e-5f));
    /* Box inertia at density 1: m / 12 (b^2 + c^2) with m = 1. */
    CHECK(near(hull->inertia.xx, (1.0f + 0.25f) / 12.0f, 1e-5f) && near(hull->inertia.yy, (4.0f + 0.25f) / 12.0f, 1e-5f));
    CHECK(near(hull->inertia.zz, (4.0f + 1.0f) / 12.0f, 1e-5f) && near(hull->inertia.xy, 0.0f, 1e-5f));
    /* A wedge: the unit cube cut along a diagonal is half of it, its centre
     * of mass a third of the way in from the square faces. */
    brush3_box(&b, vec3(0, 0, 0), vec3(1, 1, 1), 0);
    brush3_cut(&b, vec3(1, 0, 0), vec3(1, 1, 0));
    const int wedge = rigid3_add_hull(w, &b, &centre);
    REQUIRE(wedge >= 0);
    CHECK(rigid3_hull(w, wedge)->corner_count == 6 && rigid3_hull(w, wedge)->face_count == 5 && rigid3_hull(w, wedge)->edge_count == 9);
    CHECK(near(rigid3_hull(w, wedge)->volume, 0.5f, 1e-5f) && near3(centre, vec3(1.0f / 3.0f, 1.0f / 3.0f, 0.5f), 1e-5f));
    /* A prism of 8 sides: the corners sit round the centre line. */
    brush3_prism(&b, vec3(0, 0, 0), 0.5f, 1.0f, 8, 0);
    const int prism = rigid3_add_hull(w, &b, &centre);
    REQUIRE(prism >= 0);
    CHECK(rigid3_hull(w, prism)->corner_count == 16 && rigid3_hull(w, prism)->edge_count == 24);
    CHECK(near(centre.x, 0.0f, 1e-5f) && near(centre.y, 0.5f, 1e-5f) && near(centre.z, 0.0f, 1e-5f));
    /* A body of a hull: mass = density x volume. */
    Rigid3BodyDef d = rigid3_body_def(RIGID3_HULL, vec3(0, 0, 0));
    d.hull = wedge;
    d.density = 1000.0f;
    const int id = rigid3_add(w, &d);
    REQUIRE(id >= 0);
    CHECK(near(1.0f / rigid3_body(w, id)->inv_mass, 500.0f, 0.01f));
    d.hull = 7;   /* not made */
    CHECK(rigid3_add(w, &d) == -1);
}

/* ---- Contacts against known answers ----------------------------------------------- */

/* A body definition at 'pos', facing 'rot', put straight into a scratch body. */
static Rigid3Body body_at(Rigid3World *w, Rigid3Shape shape, Vec3 size, Vec3 pos, Quat rot)
{
    Rigid3BodyDef d = rigid3_body_def(shape, size);
    d.pos = pos;
    d.rot = rot;
    const int id = rigid3_add(w, &d);
    Rigid3Body b = *rigid3_body(w, id);
    rigid3_remove(w, id);
    return b;
}

static void test_contacts_round(void)
{
    Rigid3World *w = small_world(&g_small);
    const Quat q0 = quat_identity();
    Rigid3Contact c;
    /* Two balls of radius 1, centres 1.5 apart along x: 0.5 deep. */
    Rigid3Body a = body_at(w, RIGID3_SPHERE, vec3(1, 0, 0), vec3(0, 0, 0), q0);
    Rigid3Body b = body_at(w, RIGID3_SPHERE, vec3(1, 0, 0), vec3(1.5f, 0, 0), q0);
    CHECK(r3_collide(w, &a, &b, 0.0f, &c) && c.count == 1 && near(c.separation[0], -0.5f, 1e-6f) && near3(c.normal, vec3(1, 0, 0), 1e-6f));
    CHECK(near3(c.point[0], vec3(0.75f, 0, 0), 1e-6f));
    b.pos = vec3(2.1f, 0, 0);
    CHECK(!r3_collide(w, &a, &b, 0.05f, &c));   /* 0.1 apart, margin 0.05 */
    CHECK(r3_collide(w, &a, &b, 0.2f, &c) && near(c.separation[0], 0.1f, 1e-6f));   /* speculative */
    /* A pill (radius 0.5, half length 1) lying along x, on a pill along x
     * below it: two points, 0.2 deep. */
    const Quat lie = quat_from_axis_angle(vec3(0, 0, 1), 0.5f * SDL_PI_F);
    a = body_at(w, RIGID3_CAPSULE, vec3(0.5f, 1.0f, 0), vec3(0, 0, 0), lie);
    b = body_at(w, RIGID3_CAPSULE, vec3(0.5f, 1.0f, 0), vec3(0.5f, 0.8f, 0), lie);
    CHECK(r3_collide(w, &a, &b, 0.0f, &c) && c.count == 2 && near3(c.normal, vec3(0, 1, 0), 1e-5f));
    CHECK(near(c.separation[0], -0.2f, 1e-5f) && near(c.separation[1], -0.2f, 1e-5f));
    /* Crossed pills: one point. */
    b = body_at(w, RIGID3_CAPSULE, vec3(0.5f, 1.0f, 0), vec3(0, 0.9f, 0), quat_from_axis_angle(vec3(1, 0, 0), 0.5f * SDL_PI_F));
    CHECK(r3_collide(w, &a, &b, 0.0f, &c) && c.count == 1 && near(c.separation[0], -0.1f, 1e-5f));
    /* A ball and a standing pill (b first in the order: the normal still a to b). */
    a = body_at(w, RIGID3_CAPSULE, vec3(0.5f, 1.0f, 0), vec3(0, 0, 0), q0);
    b = body_at(w, RIGID3_SPHERE, vec3(0.25f, 0, 0), vec3(0.7f, 0.5f, 0), q0);
    CHECK(r3_collide(w, &a, &b, 0.0f, &c) && near3(c.normal, vec3(1, 0, 0), 1e-5f) && near(c.separation[0], -0.05f, 1e-5f));
}

static void test_contacts_boxes(void)
{
    Rigid3World *w = small_world(&g_small);
    const Quat q0 = quat_identity();
    Rigid3Contact c;
    const Rigid3Body box = body_at(w, RIGID3_BOX, vec3(1, 1, 1), vec3(0, 0, 0), q0);
    /* A ball on the top face: 0.1 deep, normal up (box to ball). */
    Rigid3Body ball = body_at(w, RIGID3_SPHERE, vec3(0.5f, 0, 0), vec3(0.3f, 1.4f, -0.2f), q0);
    CHECK(r3_collide(w, &box, &ball, 0.0f, &c) && c.count == 1 && near(c.separation[0], -0.1f, 1e-5f) && near3(c.normal, vec3(0, 1, 0), 1e-5f));
    CHECK(near3(c.point[0], vec3(0.3f, 0.95f, -0.2f), 1e-5f));
    /* Ball first (the order turned round): the normal from the ball down. */
    CHECK(r3_collide(w, &ball, &box, 0.0f, &c) && near3(c.normal, vec3(0, -1, 0), 1e-5f));
    /* Off a corner: the distance to the corner (1, 1, 1). */
    ball.pos = vec3(1.3f, 1.3f, 1.3f);
    ball.size.x = 0.6f;
    const float k = 1.0f / SDL_sqrtf(3.0f);
    CHECK(r3_collide(w, &box, &ball, 0.0f, &c) && near(c.separation[0], SDL_sqrtf(3.0f) * 0.3f - 0.6f, 1e-5f) && near3(c.normal, vec3(k, k, k), 1e-5f));
    /* Centre inside, nearer the +x face: out through it. */
    ball.pos = vec3(0.8f, 0.1f, 0.0f);
    ball.size.x = 0.3f;
    CHECK(r3_collide(w, &box, &ball, 0.0f, &c) && near3(c.normal, vec3(1, 0, 0), 1e-5f) && near(c.separation[0], -0.5f, 1e-5f));
    /* A pill lying on the top face: two points, 0.05 deep. */
    const Rigid3Body pill = body_at(w, RIGID3_CAPSULE, vec3(0.25f, 0.5f, 0), vec3(0, 1.2f, 0), quat_from_axis_angle(vec3(0, 0, 1), 0.5f * SDL_PI_F));
    CHECK(r3_collide(w, &box, &pill, 0.0f, &c) && c.count == 2 && near3(c.normal, vec3(0, 1, 0), 1e-5f));
    CHECK(near(c.separation[0], -0.05f, 1e-5f) && near(c.separation[1], -0.05f, 1e-5f));
    /* A standing pill pushed down into the box (its segment inside): out the top. */
    const Rigid3Body deep = body_at(w, RIGID3_CAPSULE, vec3(0.2f, 0.5f, 0), vec3(0.1f, 1.3f, 0.1f), q0);
    CHECK(r3_collide(w, &box, &deep, 0.0f, &c) && near3(c.normal, vec3(0, 1, 0), 1e-5f) && near(c.separation[0], -0.4f, 1e-5f));
    /* A box on the box: four corners, 0.1 deep. */
    Rigid3Body top = body_at(w, RIGID3_BOX, vec3(0.5f, 0.5f, 0.5f), vec3(0.2f, 1.4f, 0.0f), q0);
    CHECK(r3_collide(w, &box, &top, 0.0f, &c) && c.count == 4 && near3(c.normal, vec3(0, 1, 0), 1e-5f));
    for (int i = 0; i < c.count; i++) CHECK(near(c.separation[i], -0.1f, 1e-5f) && near(c.point[i].y, 0.95f, 1e-5f));
    /* A box turned 45 degrees about z on one turned about x: edge on edge. */
    const Rigid3Body low = body_at(w, RIGID3_BOX, vec3(0.5f, 0.5f, 0.5f), vec3(0, 0, 0), quat_from_axis_angle(vec3(1, 0, 0), 0.25f * SDL_PI_F));
    const float d = SDL_sqrtf(2.0f);   /* each edge sticks out 0.5 sqrt 2 from the middle */
    top = body_at(w, RIGID3_BOX, vec3(0.5f, 0.5f, 0.5f), vec3(0, d - 0.05f, 0), quat_from_axis_angle(vec3(0, 0, 1), 0.25f * SDL_PI_F));
    CHECK(r3_collide(w, &low, &top, 0.0f, &c) && c.count == 1 && near3(c.normal, vec3(0, 1, 0), 1e-4f));
    CHECK(near(c.separation[0], -0.05f, 1e-4f) && near3(c.point[0], vec3(0, 0.5f * d - 0.025f, 0), 1e-4f));
    top.pos.y = d + 0.05f;
    CHECK(!r3_collide(w, &low, &top, 0.02f, &c));
}

static void test_contacts_hulls(void)
{
    Rigid3World *w = small_world(&g_small);
    Brush3 b;
    brush3_prism(&b, vec3(0, -0.5f, 0), 0.5f, 1.0f, 8, 0);   /* centred on (0, 0, 0) */
    Vec3 centre;
    const int prism = rigid3_add_hull(w, &b, &centre);
    REQUIRE(prism >= 0);
    Rigid3BodyDef d = rigid3_body_def(RIGID3_HULL, vec3(0, 0, 0));
    d.hull = prism;
    d.pos = vec3(0, 0.45f, 0);
    const int id = rigid3_add(w, &d);
    REQUIRE(id >= 0);
    /* Standing on a floor box (top at y = 0): 0.05 deep, eight points cut to four. */
    const Rigid3Body floor = body_at(w, RIGID3_BOX, vec3(5, 1, 5), vec3(0, -1, 0), quat_identity());
    Rigid3Contact c;
    CHECK(r3_collide(w, &floor, rigid3_body(w, id), 0.0f, &c) && c.count == 4 && near3(c.normal, vec3(0, 1, 0), 1e-5f));
    for (int i = 0; i < c.count; i++) CHECK(near(c.separation[i], -0.05f, 1e-5f));
    /* The four kept span the octagon: no two of them neighbours' midpoints apart. */
    float spread = 0.0f;
    for (int i = 0; i < c.count; i++) spread = SDL_max(spread, vec3_length(vec3_sub(c.point[i], c.point[0])));
    CHECK(spread > 0.9f);
    /* A ball against the prism's side. */
    const Rigid3Body ball = body_at(w, RIGID3_SPHERE, vec3(0.2f, 0, 0), vec3(0, 0.45f, 0.65f), quat_identity());
    CHECK(r3_collide(w, rigid3_body(w, id), &ball, 0.0f, &c) && near3(c.normal, vec3(0, 0, 1), 1e-4f));
    CHECK(near(c.separation[0], -0.05f, 1e-4f));
    /* A pill lying across the prism's top (y = 0.95): two points, 0.05 deep. */
    const Rigid3Body pill = body_at(w, RIGID3_CAPSULE, vec3(0.1f, 0.2f, 0), vec3(0, 1.0f, 0), quat_from_axis_angle(vec3(1, 0, 0), 0.5f * SDL_PI_F));
    CHECK(r3_collide(w, rigid3_body(w, id), &pill, 0.0f, &c) && c.count == 2 && near3(c.normal, vec3(0, 1, 0), 1e-4f));
    CHECK(near(c.separation[0], -0.05f, 1e-4f) && near(c.separation[1], -0.05f, 1e-4f));
    /* The same prism on top of it, 0.02 sunk in: hull on hull, a face contact of four. */
    d.pos = vec3(0.1f, 1.43f, 0.0f);
    const int upper = rigid3_add(w, &d);
    REQUIRE(upper >= 0);
    CHECK(r3_collide(w, rigid3_body(w, id), rigid3_body(w, upper), 0.0f, &c) && c.count == 4 && near3(c.normal, vec3(0, 1, 0), 1e-4f));
    for (int i = 0; i < c.count; i++) CHECK(near(c.separation[i], -0.02f, 1e-4f));
    /* Turned a quarter about x and lying on its side, beside the first: apart by 0.05. */
    rigid3_set_pose(w, upper, vec3(1.05f, 0.45f, 0.0f), quat_from_axis_angle(vec3(0, 0, 1), 0.5f * SDL_PI_F), vec3(0, 0, 0), vec3(0, 0, 0));
    CHECK(!r3_collide(w, rigid3_body(w, id), rigid3_body(w, upper), 0.0f, &c));
    CHECK(r3_collide(w, rigid3_body(w, id), rigid3_body(w, upper), 0.1f, &c) && near(c.separation[0], 0.05f, 1e-4f));
}

/* ---- The solver -------------------------------------------------------------------- */

static void test_box_rests(void)
{
    Rigid3World *w = small_world(&g_small);
    add_floor(w);
    const int id = add_box(w, vec3(0.0f, 0.5f, 0.0f), vec3(0.5f, 0.5f, 0.5f));
    float worst = 0.0f;
    for (int i = 0; i < 120; i++) {
        rigid3_step(w, DT);
        worst = SDL_max(worst, vec3_length(vec3_sub(rigid3_body(w, id)->pos, vec3(0.0f, 0.5f, 0.0f))));
    }
    /* Set down exactly on the floor: it stays within 5 mm (the soft contact
     * lets it settle a hair into the floor), and goes to sleep. */
    printf("  a box set on the floor moved at most %.2f mm in 2 s\n", (double)worst * 1000.0);
    CHECK(worst < 0.005f);
    CHECK(rigid3_body(w, id)->asleep);
    CHECK(SDL_fabsf(rigid3_body(w, id)->rot.w) > 0.99999f);
    /* Dropped from 1 m: lands, does not bounce away, comes to rest. */
    rigid3_set_pose(w, id, vec3(0, 1.5f, 0), quat_identity(), vec3(0, 0, 0), vec3(0, 0, 0));
    for (int i = 0; i < 180; i++) rigid3_step(w, DT);
    CHECK(near(rigid3_body(w, id)->pos.y, 0.5f, 0.01f) && rigid3_body(w, id)->asleep);
}

static void test_stack(void)
{
    Rigid3World *w = small_world(&g_small);
    add_floor(w);
    int ids[10];
    for (int k = 0; k < 10; k++) ids[k] = add_box(w, vec3(0.0f, 0.25f + 0.5f * (float)k, 0.0f), vec3(0.25f, 0.25f, 0.25f));
    for (int i = 0; i < 60 * 5; i++) rigid3_step(w, DT);
    /* Ten boxes of 0.5 m: the top one's middle stays at 4.75 m, to 2 cm, and
     * none has slid off the line. */
    const Rigid3Body *top = rigid3_body(w, ids[9]);
    printf("  the top of a stack of ten sank %.1f mm in 5 s\n", (double)(4.75f - top->pos.y) * 1000.0);
    CHECK(near(top->pos.y, 4.75f, 0.02f));
    for (int k = 0; k < 10; k++) CHECK(SDL_fabsf(rigid3_body(w, ids[k])->pos.x) < 0.01f && SDL_fabsf(rigid3_body(w, ids[k])->pos.z) < 0.01f);
    /* And the stack is one island that has gone to sleep. */
    for (int k = 0; k < 10; k++) CHECK(rigid3_body(w, ids[k])->asleep);
    CHECK(w->awake == 0);
}

static void test_momentum(void)
{
    /* No gravity: two balls meet head on (restitution 1) and two boxes
     * glance off each other turning; momentum before and after is the same. */
    Rigid3World *w = small_world(&g_small);
    w->gravity = vec3(0, 0, 0);
    Rigid3BodyDef d = rigid3_body_def(RIGID3_SPHERE, vec3(0.5f, 0, 0));
    d.restitution = 1.0f;
    d.angular_damping = 0.0f;
    d.pos = vec3(-2, 0, 0);
    d.vel = vec3(3, 0, 0);
    const int a = rigid3_add(w, &d);
    d.pos = vec3(2, 0, 0);
    d.vel = vec3(-1, 0, 0);
    d.density = 1500.0f;   /* three times as heavy */
    const int b = rigid3_add(w, &d);
    const float ma = 1.0f / rigid3_body(w, a)->inv_mass, mb = 1.0f / rigid3_body(w, b)->inv_mass;
    const float p0 = ma * 3.0f - mb * 1.0f;
    const float e0 = 0.5f * ma * 9.0f + 0.5f * mb * 1.0f;
    for (int i = 0; i < 120; i++) rigid3_step(w, DT);
    const float va = rigid3_body(w, a)->vel.x, vb = rigid3_body(w, b)->vel.x;
    CHECK(near(ma * va + mb * vb, p0, 1e-3f * SDL_fabsf(ma * 3.0f)));
    CHECK(near(0.5f * ma * va * va + 0.5f * mb * vb * vb, e0, 0.03f * e0));   /* elastic, to 3 % */
    CHECK(va < 0.0f && vb > 0.0f);                                              /* they bounced apart */
    /* Boxes: a glancing, turning blow. */
    w = small_world(&g_small);
    w->gravity = vec3(0, 0, 0);
    d = rigid3_body_def(RIGID3_BOX, vec3(0.5f, 0.3f, 0.4f));
    d.pos = vec3(-2, 0.3f, 0);
    d.vel = vec3(4, 0, 0.5f);
    d.spin = vec3(0, 2, 1);
    const int c = rigid3_add(w, &d);
    d.pos = vec3(1, 0, 0.2f);
    d.vel = vec3(-1, 0, 0);
    d.spin = vec3(0, 0, 0);
    const int e = rigid3_add(w, &d);
    const Vec3 mom0 = vec3_add(vec3_scale(rigid3_body(w, c)->vel, 1.0f / rigid3_body(w, c)->inv_mass), vec3_scale(rigid3_body(w, e)->vel, 1.0f / rigid3_body(w, e)->inv_mass));
    for (int i = 0; i < 120; i++) rigid3_step(w, DT);
    const Vec3 mom1 = vec3_add(vec3_scale(rigid3_body(w, c)->vel, 1.0f / rigid3_body(w, c)->inv_mass), vec3_scale(rigid3_body(w, e)->vel, 1.0f / rigid3_body(w, e)->inv_mass));
    CHECK(near3(mom0, mom1, 1e-3f * vec3_length(mom0)));
    CHECK(rigid3_body(w, e)->vel.x > 0.0f);   /* they met */
    /* A box alone spinning about one of its own axes, no damping: the spin
     * stays as it was (about another axis it would not: see the report on
     * the gyroscopic term). */
    w = small_world(&g_small);
    w->gravity = vec3(0, 0, 0);
    d = rigid3_body_def(RIGID3_BOX, vec3(0.5f, 0.2f, 0.3f));
    d.angular_damping = 0.0f;
    d.spin = vec3(0, 3.0f, 0);
    const int spinner = rigid3_add(w, &d);
    for (int i = 0; i < 300; i++) rigid3_step(w, DT);
    CHECK(near3(rigid3_body(w, spinner)->spin, vec3(0, 3.0f, 0), 1e-5f));
    CHECK(near3(rigid3_body(w, spinner)->pos, vec3(0, 0, 0), 1e-6f));
}

static void test_sleep_wake(void)
{
    Rigid3World *w = small_world(&g_small);
    add_floor(w);
    const int a = add_box(w, vec3(0, 0.5f, 0), vec3(0.5f, 0.5f, 0.5f));
    const int b = add_box(w, vec3(0, 1.5f, 0), vec3(0.5f, 0.5f, 0.5f));
    for (int i = 0; i < 120; i++) rigid3_step(w, DT);
    CHECK(rigid3_body(w, a)->asleep && rigid3_body(w, b)->asleep && w->awake == 0);
    /* Asleep, nothing moves, and the step keeps their contact. */
    const Vec3 at = rigid3_body(w, b)->pos;
    for (int i = 0; i < 30; i++) rigid3_step(w, DT);
    CHECK(near3(rigid3_body(w, b)->pos, at, 0.0f) && w->manifold_count == 2);
    /* A push on the top box wakes the whole island (the bottom one too). */
    rigid3_apply_impulse(w, b, vec3(30.0f, 0, 0), vec3(0, 1.9f, 0));
    rigid3_step(w, DT);
    CHECK(!rigid3_body(w, a)->asleep && !rigid3_body(w, b)->asleep);
    for (int i = 0; i < 300; i++) rigid3_step(w, DT);
    CHECK(rigid3_body(w, a)->asleep && rigid3_body(w, b)->asleep);
    /* A ball dropped on the sleeping pair wakes them when it lands. */
    Rigid3BodyDef d = rigid3_body_def(RIGID3_SPHERE, vec3(0.2f, 0, 0));
    d.pos = vec3_add(rigid3_body(w, b)->pos, vec3(0, 1.5f, 0));
    rigid3_add(w, &d);
    bool woke = false;
    for (int i = 0; i < 60; i++) {
        rigid3_step(w, DT);
        woke = woke || !rigid3_body(w, a)->asleep;
    }
    CHECK(woke);
    /* Removing the bottom box wakes the top one, which falls. */
    for (int i = 0; i < 400; i++) rigid3_step(w, DT);
    rigid3_remove(w, a);
    CHECK(!rigid3_body(w, b)->asleep && rigid3_body(w, a) == NULL);
    const float y0 = rigid3_body(w, b)->pos.y;
    for (int i = 0; i < 60; i++) rigid3_step(w, DT);
    CHECK(rigid3_body(w, b)->pos.y < y0 - 0.5f);
}

/* ---- Determinism ------------------------------------------------------------------ */

/* A busy scene: a floor, a ramp hull, boxes, balls, pills and cut boxes
 * falling into a heap, a pendulum and a hinged flap. */
static void busy_scene(Rigid3World *w)
{
    add_floor(w);
    Brush3 ramp;
    brush3_box(&ramp, vec3(-3, 0, -1), vec3(0, 1.5f, 1), 0);
    brush3_cut(&ramp, vec3(-3, 0, 0), vec3(-1.5f, 3.0f, 0));
    rigid3_add_brush(w, &ramp, 0.5f, 0.0f, -1);
    /* A box with two corners cut off (not a prism: its corners would come
     * from the maths library's sine and cosine, which may differ between
     * machines in the last bit; cuts are + - * / and sqrt only). */
    Brush3 gem;
    brush3_box(&gem, vec3(-0.3f, -0.25f, -0.2f), vec3(0.3f, 0.25f, 0.2f), 0);
    brush3_cut(&gem, vec3(0.15f, 0.25f, 0.0f), vec3(1, 1, 0.3f));
    brush3_cut(&gem, vec3(-0.3f, -0.1f, 0.2f), vec3(-1, -0.5f, 1));
    Vec3 c;
    const int hull = rigid3_add_hull(w, &gem, &c);
    for (int k = 0; k < 24; k++) {
        const Rigid3Shape s = (Rigid3Shape)(k % 4);
        Rigid3BodyDef d = rigid3_body_def(s, s == RIGID3_SPHERE ? vec3(0.25f, 0, 0) : s == RIGID3_CAPSULE ? vec3(0.15f, 0.3f, 0) : vec3(0.3f, 0.2f, 0.25f));
        d.hull = hull;
        d.pos = vec3(-1.5f + 0.37f * (float)(k % 6), 2.0f + 0.8f * (float)(k / 6), -0.6f + 0.29f * (float)(k % 5));
        d.rot = quat_normalise((Quat){ 0.1f * (float)k, 0.3f, -0.2f, 1.0f });
        d.spin = vec3(0.5f, -0.3f * (float)(k % 3), 0.2f);
        d.restitution = (k % 3 == 0) ? 0.4f : 0.0f;
        rigid3_add(w, &d);
    }
    Rigid3BodyDef d = rigid3_body_def(RIGID3_SPHERE, vec3(0.2f, 0, 0));
    d.pos = vec3(3, 3, 0);
    const int bob = rigid3_add(w, &d);
    rigid3_add_joint(w, &(Rigid3JointDef){ .kind = RIGID3_JOINT_DISTANCE, .a = bob, .b = -1, .anchor = vec3(3, 3, 0), .anchor_b = vec3(2, 4, 0) });
    d = rigid3_body_def(RIGID3_BOX, vec3(0.05f, 0.5f, 0.4f));
    d.pos = vec3(4, 1.5f, 0.4f);
    const int flap = rigid3_add(w, &d);
    Rigid3JointDef hj = rigid3_joint_def(RIGID3_JOINT_HINGE, flap, -1, vec3(4, 1.5f, 0));
    hj.axis = vec3(0, 1, 0);
    rigid3_add_joint(w, &hj);
    rigid3_apply_impulse(w, flap, vec3(-3, 0, 0), vec3(4, 1.5f, 0.8f));
}

static void test_determinism(void)
{
    Rigid3World *a = small_world(&g_small);
    busy_scene(a);
    Rigid3World *b = small_world(&g_small2);
    busy_scene(b);
    CHECK(same_bytes(&g_small, &g_small2, sizeof g_small));
    for (int i = 0; i < 240; i++) {
        rigid3_step(a, DT);
        rigid3_step(b, DT);
    }
    CHECK(same_bytes(&g_small, &g_small2, sizeof g_small));
    /* A copy of the block (a save, a replay's snapshot) goes on the same. */
    SDL_memcpy(&g_small2, &g_small, sizeof g_small);
    for (int i = 0; i < 240; i++) {
        rigid3_step(&g_small.world, DT);
        rigid3_step(&g_small2.world, DT);
    }
    CHECK(same_bytes(&g_small, &g_small2, sizeof g_small));
    CHECK(rigid3_fingerprint(&g_small.world) == rigid3_fingerprint(&g_small2.world));
    /* The number this arithmetic gives after 480 steps. Recorded on 2026-12-19
     * and found the same from GCC at -O0 with the sanitizers and at -O2, and
     * from Clang at -O0 and at -O2 -march=native (with FMA instructions there
     * to use); Clang with -ffp-contract=fast gives another number, which is
     * why the flag is set. A different number on another machine means its
     * arithmetic differs from this one's (physics/rigid3d.h). */
    const Uint64 got = rigid3_fingerprint(&g_small.world);
    printf("  busy scene fingerprint after 480 steps: 0x%016llx\n", (unsigned long long)got);
    CHECK(got == 0x35da7707649648a9ull);
    CHECK(g_small.world.pairs_dropped == 0);
}

int main(void)
{
    printf("test_rigid3d\n");
    test_sums();
    test_hulls();
    test_contacts_round();
    test_contacts_boxes();
    test_contacts_hulls();
    test_box_rests();
    test_stack();
    test_momentum();
    test_sleep_wake();
    test_determinism();
    return test_finish();
}
