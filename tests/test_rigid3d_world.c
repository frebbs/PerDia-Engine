/* =============================================================================
 * tests/test_rigid3d_world.c: the rigid body world (physics/rigid3d.h), part two
 *
 * Joints (a pendulum, a hinged door with its limit and motor, a chain, a
 * rope, a weld), slopes (static friction holds a box, a ball rolls), a pile
 * that goes to sleep, rays, and the walking body (physics/pmove3d.h) among
 * the bodies: it stands on a crate, shoves a light one and not a heavy one,
 * and a crate thrown into it neither traps it nor throws it.
 * With PERDIA_RIGID_BENCH=1 in the environment it also times a step of 100,
 * 500 and 1000 boxes falling into a heap (printed, never checked: the time
 * depends on the machine and the build).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/brush3d.h"
#include "physics/pmove3d.h"
#include "physics/rigid3d.h"

enum { SB = 96, SH = 8, SJ = 16, SM = 384 };
typedef RIGID3_STORE(SB, SH, SJ, SM) WorldStore;
static WorldStore g_store;

static const float DT = 1.0f / 60.0f;

static bool near(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

static Rigid3World *fresh(void)
{
    const bool ok = rigid3_init(&g_store.world, sizeof g_store, SB, SH, SJ, SM);
    CHECK(ok);
    return &g_store.world;
}

static Brush3 g_floor;   /* the level's one brush (the walking body traces it as a brush) */

static int add_floor(Rigid3World *w)
{
    brush3_box(&g_floor, vec3(-30.0f, -1.0f, -30.0f), vec3(30.0f, 0.0f, 30.0f), 0);
    return rigid3_add_brush(w, &g_floor, 0.6f, 0.0f, -1);
}

static int add_body(Rigid3World *w, Rigid3Shape shape, Vec3 size, Vec3 pos)
{
    Rigid3BodyDef d = rigid3_body_def(shape, size);
    d.pos = pos;
    return rigid3_add(w, &d);
}

/* Where joint j's anchor on body a is now, and where its anchor on b is. */
static float joint_gap(const Rigid3World *w, int j)
{
    const Rigid3Joint *jt = &rigid3_joints(w)[j];
    const Rigid3Body *a = rigid3_body(w, jt->a);
    const Vec3 pa = vec3_add(a->pos, quat_rotate(a->rot, jt->local_a));
    Vec3 pb = jt->local_b;
    if (jt->b >= 0) pb = vec3_add(rigid3_body(w, jt->b)->pos, quat_rotate(rigid3_body(w, jt->b)->rot, jt->local_b));
    return vec3_length(vec3_sub(pb, pa));
}

/* ---- Joints ----------------------------------------------------------------------- */

static void test_pendulum(void)
{
    Rigid3World *w = fresh();
    const int bob = add_body(w, RIGID3_SPHERE, vec3(0.1f, 0, 0), vec3(1.0f, 3.0f, 0.0f));
    const int j = rigid3_add_joint(w, &(Rigid3JointDef){ .kind = RIGID3_JOINT_BALL, .a = bob, .b = -1, .anchor = vec3(0, 3, 0) });
    REQUIRE(j >= 0);
    float worst = 0.0f, highest_late = -1.0f, lowest = 10.0f;
    for (int i = 0; i < 600; i++) {
        rigid3_step(w, DT);
        worst = SDL_max(worst, joint_gap(w, j));
        lowest = SDL_min(lowest, rigid3_body(w, bob)->pos.y);
        if (i >= 480) highest_late = SDL_max(highest_late, rigid3_body(w, bob)->pos.y);
    }
    CHECK(worst < 0.01f);                                    /* the anchor holds to 1 cm */
    CHECK(near(lowest, 2.0f, 0.02f));                        /* it swings through the bottom, 1 m down */
    CHECK(highest_late <= 3.0f + 0.01f && highest_late > 2.7f);   /* no energy made, little lost in 10 s */
    CHECK(!rigid3_body(w, bob)->asleep);
}

static void test_hinge_door(void)
{
    Rigid3World *w = fresh();
    /* A door 1 m wide, 2 m tall, hinged on its west edge to the world. */
    const int door = add_body(w, RIGID3_BOX, vec3(0.5f, 1.0f, 0.03f), vec3(0.5f, 1.0f, 0.0f));
    Rigid3JointDef hj = rigid3_joint_def(RIGID3_JOINT_HINGE, door, -1, vec3(0.0f, 1.0f, 0.0f));
    hj.axis = vec3(0, 1, 0);
    hj.limit = true;
    hj.lower = -1.2f;
    hj.upper = 1.2f;
    const int j = rigid3_add_joint(w, &hj);
    REQUIRE(j >= 0);
    rigid3_apply_impulse(w, door, vec3(0, 0, 40.0f), vec3(1.0f, 1.0f, 0.0f));   /* a shove on its free edge */
    float worst_gap = 0.0f, worst_tilt = 0.0f, most = 0.0f;
    for (int i = 0; i < 240; i++) {
        rigid3_step(w, DT);
        worst_gap = SDL_max(worst_gap, joint_gap(w, j));
        const Vec3 up = quat_rotate(rigid3_body(w, door)->rot, vec3(0, 1, 0));
        worst_tilt = SDL_max(worst_tilt, 1.0f - up.y);
        most = SDL_max(most, SDL_fabsf(rigid3_hinge_angle(w, j)));
    }
    CHECK(worst_gap < 0.01f);
    CHECK(worst_tilt < 1.0f - SDL_cosf(0.02f));   /* stays upright: under about 1 degree */
    CHECK(most > 1.0f && most < 1.2f + 0.05f);    /* swung to its stop and no further */
    /* Turned by its motor: 1 rad/s, from the stop the other way. */
    Rigid3World *w2 = fresh();
    const int d2 = add_body(w2, RIGID3_BOX, vec3(0.5f, 1.0f, 0.03f), vec3(0.5f, 1.0f, 0.0f));
    hj.a = d2;
    hj.limit = false;
    hj.motor_speed = 1.0f;
    hj.motor_torque = 500.0f;
    const int j2 = rigid3_add_joint(w2, &hj);
    for (int i = 0; i < 60; i++) rigid3_step(w2, DT);
    CHECK(near(rigid3_hinge_angle(w2, j2), 1.0f, 0.05f));
}

static void test_chain(void)
{
    Rigid3World *w = fresh();
    int links[6], joints[6];
    Vec3 top = vec3(0, 6, 0);
    for (int k = 0; k < 6; k++) {
        /* Pills 0.4 m long between centres, hanging out sideways at first. */
        Rigid3BodyDef d = rigid3_body_def(RIGID3_CAPSULE, vec3(0.06f, 0.2f, 0));
        d.rot = quat_from_axis_angle(vec3(0, 0, 1), 0.5f * SDL_PI_F);
        d.pos = vec3(top.x + 0.2f, top.y, 0);
        links[k] = rigid3_add(w, &d);
        joints[k] = rigid3_add_joint(w, &(Rigid3JointDef){ .kind = RIGID3_JOINT_BALL, .a = links[k], .b = k == 0 ? -1 : links[k - 1], .anchor = top });
        top.x += 0.4f;
    }
    float worst = 0.0f;
    for (int i = 0; i < 300; i++) {
        rigid3_step(w, DT);
        for (int k = 0; k < 6; k++) worst = SDL_max(worst, joint_gap(w, joints[k]));
    }
    CHECK(worst < 0.01f);
    /* It hangs down: the last link below the first. */
    CHECK(rigid3_body(w, links[5])->pos.y < rigid3_body(w, links[0])->pos.y - 1.5f);
}

static void test_rope_and_weld(void)
{
    Rigid3World *w = fresh();
    const int bob = add_body(w, RIGID3_SPHERE, vec3(0.1f, 0, 0), vec3(0.0f, 4.0f, 0.0f));
    /* A 2 m rope from (0, 6, 0), the bob then lifted to 1 m below it: it falls free till the rope is taut. */
    const int rope = rigid3_add_joint(w, &(Rigid3JointDef){ .kind = RIGID3_JOINT_DISTANCE, .a = bob, .b = -1, .anchor = vec3(0, 4, 0),
                                                           .anchor_b = vec3(0, 6, 0), .rope = true });
    REQUIRE(rope >= 0);
    rigid3_set_pose(w, bob, vec3(0.0f, 5.0f, 0.0f), quat_identity(), vec3(0, 0, 0), vec3(0, 0, 0));   /* 1 m from the top: slack */
    rigid3_step(w, DT);
    CHECK(rigid3_body(w, bob)->vel.y < -0.1f);   /* falling, the rope slack */
    float longest = 0.0f;
    for (int i = 0; i < 240; i++) {
        rigid3_step(w, DT);
        longest = SDL_max(longest, vec3_length(vec3_sub(rigid3_body(w, bob)->pos, vec3(0, 6, 0))));
    }
    CHECK(longest < 2.02f && longest > 1.98f);
    /* Two boxes welded: struck off centre, they turn as one. */
    w = fresh();
    w->gravity = vec3(0, 0, 0);
    const int a = add_body(w, RIGID3_BOX, vec3(0.3f, 0.3f, 0.3f), vec3(0, 0, 0));
    const int b = add_body(w, RIGID3_BOX, vec3(0.3f, 0.3f, 0.3f), vec3(0.6f, 0, 0));
    const int weld = rigid3_add_joint(w, &(Rigid3JointDef){ .kind = RIGID3_JOINT_FIXED, .a = a, .b = b, .anchor = vec3(0.3f, 0, 0) });
    REQUIRE(weld >= 0);
    rigid3_apply_impulse(w, b, vec3(0, 0, 20.0f), vec3(0.9f, 0.3f, 0));
    float worst_turn = 0.0f, worst_gap = 0.0f;
    for (int i = 0; i < 180; i++) {
        rigid3_step(w, DT);
        const Quat rel = quat_mul(quat_conjugate(rigid3_body(w, a)->rot), rigid3_body(w, b)->rot);
        worst_turn = SDL_max(worst_turn, 1.0f - SDL_fabsf(rel.w));
        worst_gap = SDL_max(worst_gap, joint_gap(w, weld));
    }
    CHECK(worst_turn < 1.0f - SDL_cosf(0.5f * 0.02f));   /* the two turn together, to about 1 degree */
    CHECK(worst_gap < 0.01f);
    CHECK(vec3_length(rigid3_body(w, a)->spin) > 0.5f);  /* and the blow did turn them */
}

/* ---- Slopes, piles --------------------------------------------------------------------- */

static void test_slopes(void)
{
    /* A ramp of 20 degrees: friction 0.6 holds a box (tan 20 = 0.36), 0.1 does not. */
    const float slope = 20.0f * SDL_PI_F / 180.0f;
    const Vec3 down = vec3(SDL_cosf(slope), -SDL_sinf(slope), 0.0f);   /* along the slope */
    const Vec3 up_n = vec3(SDL_sinf(slope), SDL_cosf(slope), 0.0f);    /* its normal */
    for (int pass = 0; pass < 2; pass++) {
        Rigid3World *w = fresh();
        Brush3 ramp;
        brush3_box(&ramp, vec3(-5, -1, -2), vec3(5, 0, 2), 0);
        brush3_turn(&ramp, vec3(0, 0, 0), 0.0f);
        /* The slab turned about z by the slope: built by its planes. */
        ramp.plane_count = 0;
        const Vec3 n_side = vec3(down.x, down.y, 0.0f);
        const Plane3 planes[6] = { { up_n, 0.0f }, { vec3_scale(up_n, -1.0f), 1.0f }, { n_side, 5.0f }, { vec3_scale(n_side, -1.0f), 5.0f },
                                   { { 0, 0, 1 }, 2.0f }, { { 0, 0, -1 }, 2.0f } };
        for (int i = 0; i < 6; i++) ramp.planes[ramp.plane_count++] = planes[i];
        ramp.bevel_count = 0;
        ramp.mins = vec3(-6, -6, -2);
        ramp.maxs = vec3(6, 6, 2);
        REQUIRE(rigid3_add_brush(w, &ramp, pass == 0 ? 0.6f : 0.1f, 0.0f, -1) >= 0);
        Rigid3BodyDef d = rigid3_body_def(RIGID3_BOX, vec3(0.3f, 0.3f, 0.3f));
        d.friction = pass == 0 ? 0.6f : 0.1f;
        d.pos = vec3_scale(up_n, 0.3f);
        d.rot = quat_from_axis_angle(vec3(0, 0, 1), -slope);
        const int box = rigid3_add(w, &d);
        for (int i = 0; i < 120; i++) rigid3_step(w, DT);
        const float moved = vec3_dot(vec3_sub(rigid3_body(w, box)->pos, d.pos), down);
        if (pass == 0) CHECK(SDL_fabsf(moved) < 0.01f);
        else CHECK(moved > 1.0f);
    }
}

static void test_pile_sleeps(void)
{
    Rigid3World *w = fresh();
    add_floor(w);
    Brush3 b;
    brush3_prism(&b, vec3(0, 0, 0), 0.2f, 0.3f, 7, 0);
    Vec3 c;
    const int hull = rigid3_add_hull(w, &b, &c);
    for (int k = 0; k < 48; k++) {
        const Rigid3Shape s = (Rigid3Shape)(k % 4);
        Rigid3BodyDef d = rigid3_body_def(s, s == RIGID3_SPHERE ? vec3(0.2f, 0, 0) : s == RIGID3_CAPSULE ? vec3(0.12f, 0.2f, 0) : vec3(0.2f, 0.15f, 0.25f));
        d.hull = hull;
        d.pos = vec3(0.13f * (float)(k % 5), 0.5f + 0.45f * (float)k, 0.11f * (float)(k % 3));
        d.rot = quat_normalise((Quat){ 0.2f * (float)(k % 7), 0.1f, 0.3f, 1.0f });
        d.angular_damping = 0.3f;   /* balls stop rolling */
        rigid3_add(w, &d);
    }
    int i = 0;
    while (i < 60 * 30 && (i < 60 || w->awake > 0)) {
        rigid3_step(w, DT);
        i++;
    }
    printf("  a pile of 48 fell asleep after %.1f s (%d manifolds, %d points)\n", (double)i / 60.0, w->manifold_count, w->points);
    CHECK(w->awake == 0);
    CHECK(w->pairs_dropped == 0);
    /* Nothing fell through the floor. */
    for (int k = 0; k < w->body_count; k++) {
        const Rigid3Body *bd = rigid3_body(w, k);
        if (bd != NULL && bd->motion == RIGID3_DYNAMIC && bd->pos.y <= 0.05f) printf("  body %d shape %u at %.3f %.3f %.3f\n", k, bd->shape, (double)bd->pos.x, (double)bd->pos.y, (double)bd->pos.z);
        if (bd != NULL && bd->motion == RIGID3_DYNAMIC) CHECK(bd->pos.y > 0.05f);
    }
}

/* ---- Rays -------------------------------------------------------------------------- */

static void test_rays(void)
{
    Rigid3World *w = fresh();
    add_floor(w);
    const int box = add_body(w, RIGID3_BOX, vec3(0.5f, 0.5f, 0.5f), vec3(0, 1, 0));
    const int ball = add_body(w, RIGID3_SPHERE, vec3(0.5f, 0, 0), vec3(0, 1, 3));
    Rigid3RayHit h = rigid3_raycast(w, vec3(-5, 1, 0), vec3(2, 0, 0), 100.0f, false);
    CHECK(h.body == box && near(h.distance, 4.5f, 1e-5f) && near(h.normal.x, -1.0f, 1e-5f) && near(h.point.x, -0.5f, 1e-5f));
    h = rigid3_raycast(w, vec3(-5, 1, 3), vec3(1, 0, 0), 100.0f, false);
    CHECK(h.body == ball && near(h.distance, 4.5f, 1e-5f));
    h = rigid3_raycast(w, vec3(-5, 1, 3), vec3(1, 0, 0), 4.0f, false);   /* too short */
    CHECK(h.body == -1);
    h = rigid3_raycast(w, vec3(0, 5, 6), vec3(0, -1, 0), 100.0f, false);   /* only the floor below: statics left out */
    CHECK(h.body == -1);
    h = rigid3_raycast(w, vec3(0, 5, 6), vec3(0, -1, 0), 100.0f, true);
    CHECK(h.body == 0 && near(h.distance, 5.0f, 1e-5f));
    /* Turned 45 degrees about y: the box's edge is half a diagonal out. */
    rigid3_set_pose(w, box, vec3(0, 1, 0), quat_from_axis_angle(vec3(0, 1, 0), 0.25f * SDL_PI_F), vec3(0, 0, 0), vec3(0, 0, 0));
    h = rigid3_raycast(w, vec3(-5, 1, 0), vec3(1, 0, 0), 100.0f, false);
    CHECK(h.body == box && near(h.distance, 5.0f - 0.5f * SDL_sqrtf(2.0f), 1e-4f));
    /* A shot: the impulse along the ray at the point starts it moving and turning. */
    rigid3_apply_impulse(w, box, vec3(5, 0, 0), vec3_add(h.point, vec3(0, 0.3f, 0)));
    CHECK(rigid3_body(w, box)->vel.x > 0.0f && vec3_length(rigid3_body(w, box)->spin) > 0.0f);
}

/* ---- The walking body --------------------------------------------------------------- */

enum { FIRST_BODY_HIT = 100 };
static const Uint32 PLAYER_CATEGORY = 2u;   /* the player's kinematic box: left out of its own traces */

/* The game's trace callback: the level's floor brush, then the bodies. */
static void walk_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    const Rigid3World *w = user;
    brush3_trace_begin(out);
    if (brush3_trace_may_touch(&g_floor, start, end, half)) brush3_trace_clip(out, &g_floor, 0, start, end, half);
    rigid3_trace_box(w, start, end, half, ~PLAYER_CATEGORY, out, FIRST_BODY_HIT);   /* not the player's own box */
    brush3_trace_finish(out, start, end);
}

/* One tick of a game: the player walks, its kinematic box follows, the world steps. */
static void walk_tick(Rigid3World *w, PmoveBody *p, const PmoveTuning *t, int kin, const PmoveCmd *cmd)
{
    p->prev_pos = p->pos;
    const PmoveWorld pw = { walk_trace, w };
    pmove3_tick(p, t, &pw, cmd, DT);
    rigid3_move_kinematic(w, kin, pmove3_centre(t, p->pos, p->crouched), quat_identity(), DT);
    rigid3_step(w, DT);
}

/* The player's box in the rigid world: kinematic, a skin bigger than its
 * walking box so it shoves what it walks against, with a push limit. */
static int add_player_box(Rigid3World *w, const PmoveTuning *t, Vec3 feet)
{
    Rigid3BodyDef d = rigid3_body_def(RIGID3_BOX, vec3_add(pmove3_half(t, false), vec3(0.04f, 0.0f, 0.04f)));
    d.motion = RIGID3_KINEMATIC;
    d.category = PLAYER_CATEGORY;
    d.pos = pmove3_centre(t, feet, false);
    d.push_limit = 600.0f;
    return rigid3_add(w, &d);
}

static void test_walker_stands_and_pushes(void)
{
    const PmoveTuning t = pmove3_default_tuning();
    Rigid3World *w = fresh();
    add_floor(w);
    /* Stands on a crate: lands on its top, ground_hit names it. */
    const int crate = add_body(w, RIGID3_BOX, vec3(0.6f, 0.5f, 0.6f), vec3(0, 0.5f, 0));
    PmoveBody p = { 0 };
    pmove3_spawn(&p, &t, vec3(0, 2.0f, 0), 0.0f);
    const int kin = add_player_box(w, &t, p.pos);
    const PmoveCmd still = { 0 };
    for (int i = 0; i < 90; i++) walk_tick(w, &p, &t, kin, &still);
    CHECK(p.on_ground && rigid3_trace_body(w, p.ground_hit, FIRST_BODY_HIT) == crate);
    CHECK(near(p.pos.y, 1.0f, 0.02f));
    /* Shoves a light crate (20 kg) along the floor walking into it ... */
    w = fresh();
    add_floor(w);
    Rigid3BodyDef d = rigid3_body_def(RIGID3_BOX, vec3(0.4f, 0.4f, 0.4f));
    d.pos = vec3(0, 0.4f, 1.5f);
    d.mass = 20.0f;
    const int light = rigid3_add(w, &d);
    d.pos = vec3(3.0f, 0.4f, 1.5f);
    d.mass = 2000.0f;
    const int heavy = rigid3_add(w, &d);
    d.pos = vec3(-3.0f, 0.4f, 1.5f);
    d.mass = 200.0f;   /* needs 1180 N to slide: more than the 600 N limit, less than four points of it */
    const int middling = rigid3_add(w, &d);
    pmove3_spawn(&p, &t, vec3(0, 0, 0), 0.0f);
    const int kin2 = add_player_box(w, &t, p.pos);
    const PmoveCmd ahead = { .forward = 1.0f };
    for (int i = 0; i < 120; i++) walk_tick(w, &p, &t, kin2, &ahead);
    CHECK(rigid3_body(w, light)->pos.z > 3.0f);   /* pushed on ahead of the player */
    /* ... and not one of 2000 kg. */
    pmove3_spawn(&p, &t, vec3(3.0f, 0, 0), 0.0f);
    rigid3_set_pose(w, kin2, pmove3_centre(&t, p.pos, false), quat_identity(), vec3(0, 0, 0), vec3(0, 0, 0));
    for (int i = 0; i < 120; i++) walk_tick(w, &p, &t, kin2, &ahead);
    CHECK(SDL_fabsf(rigid3_body(w, heavy)->pos.z - 1.5f) < 0.05f);
    CHECK(p.pos.z < 1.2f);   /* the player stopped at it */
    /* The limit holds for the body as a whole, not for each corner touching it. */
    pmove3_spawn(&p, &t, vec3(-3.0f, 0, 0), 0.0f);
    rigid3_set_pose(w, kin2, pmove3_centre(&t, p.pos, false), quat_identity(), vec3(0, 0, 0), vec3(0, 0, 0));
    for (int i = 0; i < 120; i++) walk_tick(w, &p, &t, kin2, &ahead);
    CHECK(SDL_fabsf(rigid3_body(w, middling)->pos.z - 1.5f) < 0.05f);
}

static void test_walker_not_thrown(void)
{
    const PmoveTuning t = pmove3_default_tuning();
    Rigid3World *w = fresh();
    add_floor(w);
    /* Standing on a crate that is struck upwards hard: it rises into the
     * player's feet; the player is not thrown up. */
    const int crate = add_body(w, RIGID3_BOX, vec3(0.6f, 0.5f, 0.6f), vec3(0, 0.5f, 0));
    PmoveBody p = { 0 };
    pmove3_spawn(&p, &t, vec3(0, 1.0f, 0), 0.0f);
    const int kin = add_player_box(w, &t, p.pos);
    const PmoveCmd still = { 0 };
    for (int i = 0; i < 30; i++) walk_tick(w, &p, &t, kin, &still);
    rigid3_set_pose(w, crate, rigid3_body(w, crate)->pos, quat_identity(), vec3(0, 9.0f, 0), vec3(0, 0, 0));
    float fastest_up = -1.0e9f;
    for (int i = 0; i < 60; i++) {
        walk_tick(w, &p, &t, kin, &still);
        fastest_up = SDL_max(fastest_up, p.vel.y);
    }
    CHECK(fastest_up < 0.5f);   /* never sent up (a jump is 5.3 m/s) */
    /* A crate thrown into the player overlapping its box: it walks on out. */
    pmove3_spawn(&p, &t, vec3(5.0f, 0.0f, 0.0f), 0.0f);
    rigid3_set_pose(w, kin, pmove3_centre(&t, p.pos, false), quat_identity(), vec3(0, 0, 0), vec3(0, 0, 0));
    rigid3_set_pose(w, crate, vec3(5.0f, 0.9f, 0.2f), quat_identity(), vec3(-4.0f, 0, 0), vec3(0, 0, 0));
    const PmoveCmd ahead = { .forward = 1.0f };
    for (int i = 0; i < 60; i++) walk_tick(w, &p, &t, kin, &ahead);
    CHECK(p.pos.z > 5.0f && SDL_fabsf(p.vel.y) < 0.5f);
    /* ... and is out of it at the end, not left standing inside. */
    const Rigid3Box cb = rigid3_body_bounds(w, crate);
    const Vec3 lo = vec3_sub(pmove3_centre(&t, p.pos, false), pmove3_half(&t, false));
    const Vec3 hi = vec3_add(pmove3_centre(&t, p.pos, false), pmove3_half(&t, false));
    CHECK(cb.lo.x > hi.x || cb.hi.x < lo.x || cb.lo.y > hi.y || cb.hi.y < lo.y || cb.lo.z > hi.z || cb.hi.z < lo.z);
}

/* ---- Cost --------------------------------------------------------------------------- */

enum { BB = 1024, BM = 8192 };
typedef RIGID3_STORE(BB, 2, 2, BM) BenchStore;
static BenchStore g_bench;

/* Times 'count' boxes dropped in five layers onto a floor, each layer a
 * little off the one below so the columns lean and tumble: the mean step over
 * the first 5 s (falling and piling up) and over the next 5 s (settling,
 * sleeping), in milliseconds. */
static void bench(int count)
{
    Rigid3World *w = &g_bench.world;
    if (!rigid3_init(w, sizeof g_bench, BB, 2, 2, BM)) return;
    Brush3 floor;
    brush3_box(&floor, vec3(-50, -1, -50), vec3(50, 0, 50), 0);
    rigid3_add_brush(w, &floor, 0.6f, 0.0f, -1);
    int side = 1;   /* the grid's side: about five layers for any count */
    while (side * side * 5 < count) side++;
    for (int k = 0; k < count; k++) {
        Rigid3BodyDef d = rigid3_body_def(RIGID3_BOX, vec3(0.25f, 0.25f, 0.25f));
        const int layer = k / (side * side);
        d.pos = vec3(0.6f * (float)(k % side) + 0.07f * (float)(layer % 3), 0.3f + 0.55f * (float)layer, 0.6f * (float)((k / side) % side));
        d.rot = quat_normalise((Quat){ 0.05f * (float)(k % 7), 0.0f, 0.03f * (float)(k % 5), 1.0f });
        rigid3_add(w, &d);
    }
    double ms[2] = { 0.0, 0.0 };
    for (int phase = 0; phase < 2; phase++) {
        const Uint64 t0 = SDL_GetPerformanceCounter();
        for (int i = 0; i < 300; i++) rigid3_step(w, DT);
        ms[phase] = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency() / 300.0;
    }
    printf("  %4d boxes: %.2f ms a step while falling, %.2f ms settling (%d awake, %d manifolds, %d points, %d dropped)\n", count, ms[0], ms[1],
           w->awake, w->manifold_count, w->points, w->pairs_dropped);
}

int main(void)
{
    printf("test_rigid3d_world\n");
    test_pendulum();
    test_hinge_door();
    test_chain();
    test_rope_and_weld();
    test_slopes();
    test_pile_sleeps();
    test_rays();
    test_walker_stands_and_pushes();
    test_walker_not_thrown();
    if (SDL_getenv("PERDIA_RIGID_BENCH") != NULL) {
        bench(100);
        bench(500);
        bench(1000);
    }
    return test_finish();
}
