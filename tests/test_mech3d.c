/* =============================================================================
 * tests/test_mech3d.c: the machine rigs (render3d/mech3d.h), with no window
 *
 * The pure parts: two-bone IK keeps both bones' lengths, reaches a target
 * it can and stops short of one it cannot, and bends to the side asked;
 * the gait plants a foot for its duty and moves it back at an even rate,
 * so a walking rig's planted feet STAY PUT in the world while its root
 * moves on by its cycle; poses mix field by field and the short way round;
 * aiming turns each rig's guns onto a point (its muzzles' aim passes
 * through it); the boxes hold the bodies they are for (and the turret's base
 * solid is the base alone); a burst leaves the parts where they were at time
 * 0, throws them apart, lands them on the floor a callback gives under each
 * part (a flat one, or a ledge) and gives the same pieces for the same seed.
 *
 * The drawing, into a COLLECTING Depth3: every rig draws whole triangles
 * and drops none, in every pose; the frames alone draw nothing; a skinned
 * rig writes its surface into its armour and asks for a pattern space a
 * part; a dead rig's eye is dark; a surface that is not loaded is left out
 * (the armour keeps its paint); WEAR gives some parts a second surface and
 * tint, the same ones every time.
 *
 * Names carry an mt_ prefix: this test is built with every game, and
 * test_common.h brings in that game's own headers.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d_space.h"
#include "render3d/depth3d_surface.h"
#include "render3d/mech3d.h"

enum { MT_CAPACITY = 60000 };
static Depth3Vertex mt_buffer[MT_CAPACITY];   /* static: 2.9 MB, never on the stack */
static Depth3 mt_d;

static void mt_begin(void)
{
    depth3_begin_collect(&mt_d, mt_buffer, MT_CAPACITY);
    (void)depth3_begin(&mt_d, NULL);
}

static bool mt_near(Vec3 a, Vec3 b, float eps)
{
    return vec3_length(vec3_sub(a, b)) <= eps;
}

static void test_ik(void)
{
    const Vec3 hip = vec3(1, 2, 3);
    /* In reach: the foot is on the target, both bones keep their lengths, the knee is on the side asked. */
    Mech3Leg leg = mech3_ik2(hip, vec3(1.2f, 1.1f, 3.1f), 0.6f, 0.7f, vec3(0, 0, 1));
    CHECK(leg.reached && mt_near(leg.foot, vec3(1.2f, 1.1f, 3.1f), 1e-5f));
    CHECK(SDL_fabsf(vec3_length(vec3_sub(leg.knee, hip)) - 0.6f) < 1e-4f && SDL_fabsf(vec3_length(vec3_sub(leg.foot, leg.knee)) - 0.7f) < 1e-4f);
    const Vec3 mid = vec3_lerp(hip, leg.foot, 0.5f);
    CHECK(leg.knee.z > mid.z + 0.2f);
    leg = mech3_ik2(hip, vec3(1.2f, 1.1f, 3.1f), 0.6f, 0.7f, vec3(0, 0, -1));
    CHECK(leg.reached && leg.knee.z < mid.z - 0.2f);   /* the other side: the same triangle, mirrored */
    /* Too far: the leg points at the target, straight, and stops short; too near: it stops at its shortest. */
    leg = mech3_ik2(hip, vec3(1, 2, 13), 0.6f, 0.7f, vec3(0, 1, 0));
    CHECK(!leg.reached && SDL_fabsf(vec3_length(vec3_sub(leg.foot, hip)) - 1.3f) < 1e-3f && leg.foot.z > 4.2f);
    CHECK(SDL_fabsf(vec3_length(vec3_sub(leg.knee, hip)) - 0.6f) < 1e-4f && SDL_fabsf(vec3_length(vec3_sub(leg.foot, leg.knee)) - 0.7f) < 1e-3f);
    leg = mech3_ik2(hip, vec3(1, 2, 3.01f), 0.6f, 0.9f, vec3(0, 1, 0));
    CHECK(!leg.reached && SDL_fabsf(vec3_length(vec3_sub(leg.foot, hip)) - 0.3f) < 1e-3f);
    /* A target on the hip, a bend along the leg: still a leg of the right lengths, no NaN. */
    leg = mech3_ik2(hip, hip, 0.5f, 0.5f, vec3(0, -1, 0));
    CHECK(leg.knee.x == leg.knee.x && SDL_fabsf(vec3_length(vec3_sub(leg.knee, hip)) - 0.5f) < 1e-4f);
}

static void test_gait(void)
{
    const float duty = 0.6f, turn = 2.0f * SDL_PI_F;
    /* Planted for the duty, moving back at an even rate from 0.5 to -0.5; then a swing that lifts and comes forward. */
    Mech3Step s = mech3_gait_step(0.0f, 0.0f, duty);
    CHECK(s.planted && SDL_fabsf(s.along - 0.5f) < 1e-5f && s.lift == 0.0f);
    s = mech3_gait_step(turn * 0.3f, 0.0f, duty);
    CHECK(s.planted && SDL_fabsf(s.along) < 1e-5f);
    s = mech3_gait_step(turn * 0.8f, 0.0f, duty);
    CHECK(!s.planted && SDL_fabsf(s.lift - 1.0f) < 1e-4f && SDL_fabsf(s.along) < 1e-4f);   /* the top of the swing */
    float last = 0.5f, biggest = 0.0f;
    int planted = 0;
    for (int i = 1; i <= 1000; i++) {   /* all the way round: no jump anywhere */
        s = mech3_gait_step(turn * (float)i / 1000.0f, 0.0f, duty);
        biggest = SDL_max(biggest, SDL_fabsf(s.along - last));
        last = s.along;
        planted += s.planted ? 1 : 0;
        CHECK(s.lift >= 0.0f && s.lift <= 1.0f && (!s.planted || s.lift == 0.0f));
    }
    CHECK(biggest < 0.01f && planted >= 598 && planted <= 601);
    /* An offset of half a turn: the other foot. With a duty over a half, one of two feet is always down. */
    for (int i = 0; i < 200; i++) {
        const float phase = turn * (float)i / 200.0f;
        CHECK(mech3_gait_step(phase, 0.0f, duty).planted || mech3_gait_step(phase, SDL_PI_F, duty).planted);
    }
    CHECK(mech3_gait_step(-turn * 0.2f, 0.0f, duty).along == mech3_gait_step(turn * 0.8f, 0.0f, duty).along);   /* a phase below 0 */
}

/* A walker's planted feet stay where they are in the world while the root walks on. */
static void test_feet_plant(void)
{
    const Mech3Walker w = mech3_walker_default();
    const float turn = 2.0f * SDL_PI_F;
    Vec3 planted_at = vec3(0, 0, 0);
    bool have = false;
    float worst = 0.0f;
    for (int i = 0; i <= 120; i++) {
        const float walked = 0.012f * (float)i;   /* metres, straight ahead */
        const float phase = walked * turn / w.cycle;
        const Frame3 root = frame3_yaw(vec3(0, 0, walked), 0.0f);
        const Mech3Pose pose = mech3_pose_walk(phase, 1.0f);
        Mech3Frames fr;
        mech3_walker_frames(&root, &w, &pose, &fr);
        const Mech3Step left = mech3_gait_step(phase, 0.0f, w.duty);
        if (!left.planted) {
            have = false;
            CHECK(fr.f[MECH3_WALKER_FOOT_L].o.y > -1e-4f);
            continue;
        }
        const Vec3 foot = fr.f[MECH3_WALKER_FOOT_L].o;
        CHECK(SDL_fabsf(foot.y) < 1e-4f);
        if (have) worst = SDL_max(worst, vec3_length(vec3_sub(foot, planted_at)));
        planted_at = foot;
        have = true;
    }
    CHECK(worst < 2e-3f);   /* from frame to frame the planted foot has not moved */
    /* The legs' bones keep their lengths whatever the pose. */
    for (int i = 0; i < 40; i++) {
        const Mech3Pose pose = mech3_pose_hurt(mech3_pose_walk(0.37f * (float)i, 1.0f), 0.05f * (float)(i % 20));
        const Frame3 root = frame3_yaw(vec3(1, 0, 2), 0.3f * (float)i);
        Mech3Frames fr;
        mech3_walker_frames(&root, &w, &pose, &fr);
        const float thigh = vec3_length(vec3_sub(fr.f[MECH3_WALKER_SHIN_R].o, fr.f[MECH3_WALKER_THIGH_R].o));
        const float shin = vec3_length(vec3_sub(fr.f[MECH3_WALKER_TARSUS_R].o, fr.f[MECH3_WALKER_SHIN_R].o));
        CHECK(SDL_fabsf(thigh - w.thigh) < 1e-3f && SDL_fabsf(shin - w.shin) < 1e-3f);
    }
}

static void test_poses(void)
{
    const Mech3Pose walk = mech3_pose_walk(1.0f, 2.0f);
    CHECK(walk.stride == 1.0f && walk.phase == 1.0f && walk.fire == 0.0f && walk.dead == 0.0f);
    CHECK(mech3_pose_fire(walk, 0.0f).fire == 1.0f && mech3_pose_fire(walk, 0.5f).fire == 0.25f);
    CHECK(mech3_pose_fire(walk, 1.5f).fire == 0.0f && mech3_pose_fire(walk, -0.1f).fire == 0.0f);
    CHECK(SDL_fabsf(mech3_pose_hurt(walk, 0.5f).flinch - 1.0f) < 1e-5f && mech3_pose_hurt(walk, 0.0f).flinch < 1e-5f);
    /* A strike: 0 at the start and end of the blow, 1 in the middle, clamped; the rigs that lunge throw their body forward. */
    CHECK(mech3_pose_strike(walk, 0.0f).strike < 1e-5f && SDL_fabsf(mech3_pose_strike(walk, 0.5f).strike - 1.0f) < 1e-5f);
    CHECK(mech3_pose_strike(walk, 1.0f).strike < 1e-5f && mech3_pose_strike(walk, 3.0f).strike < 1e-5f && mech3_pose_strike(walk, -1.0f).strike < 1e-5f);
    {
        const Frame3 root = frame3_yaw(vec3(0, 0, 0), 0.0f);
        const Mech3Pose stand = mech3_pose_walk(0.0f, 0.0f), blow = mech3_pose_strike(stand, 0.5f);
        const Mech3Crawler crawler = mech3_crawler_default();
        const Mech3Walker walker = mech3_walker_default();
        const Mech3Strider strider = mech3_strider_default();
        Mech3Frames a, b;
        mech3_crawler_frames(&root, &crawler, &stand, &a);
        mech3_crawler_frames(&root, &crawler, &blow, &b);
        CHECK(b.centre.z > a.centre.z + 0.2f && b.eye.z > a.eye.z);   /* hull and head ahead of where they stood */
        mech3_walker_frames(&root, &walker, &stand, &a);
        mech3_walker_frames(&root, &walker, &blow, &b);
        CHECK(b.centre.z > a.centre.z + 0.05f);
        mech3_strider_frames(&root, &strider, &stand, &a);
        mech3_strider_frames(&root, &strider, &blow, &b);
        CHECK(b.centre.z > a.centre.z + 0.1f);
        CHECK(mech3_pose_dead(blow, 1.0f).strike == 0.0f);
        CHECK(SDL_fabsf(mech3_pose_mix(&stand, &blow, 0.5f).strike - 0.5f) < 1e-5f);
    }
    const Mech3Pose dead = mech3_pose_dead(mech3_pose_fire(walk, 0.0f), 1.0f);
    CHECK(dead.dead == 1.0f && dead.stride == 0.0f && dead.fire == 0.0f);
    /* A mix: field by field, clamped; the aim's yaw goes the short way through pi. */
    Mech3Pose a = walk, b = walk;
    a.aim_yaw = 3.0f; b.aim_yaw = -3.0f;
    a.aim_pitch = 0.2f; b.aim_pitch = 0.6f;
    b.flinch = 1.0f;
    const Mech3Pose half = mech3_pose_mix(&a, &b, 0.5f);
    CHECK(SDL_fabsf(half.aim_pitch - 0.4f) < 1e-5f && SDL_fabsf(half.flinch - 0.5f) < 1e-5f);
    CHECK(SDL_fabsf(SDL_fabsf(half.aim_yaw) - SDL_PI_F) < 1e-3f);   /* through pi, not through 0 */
    CHECK(mech3_pose_mix(&a, &b, -1.0f).flinch == 0.0f && mech3_pose_mix(&a, &b, 7.0f).flinch == 1.0f);
    const Mech3Pose hover = mech3_pose_hover(2.0f, 3.0f, -0.5f);
    CHECK(hover.lean_x == 1.0f && hover.lean_z == -0.5f && hover.spin > 0.0f);
    /* The angles to a point: ahead and level is (0, 0); to the right a quarter turn; above, pitched up. */
    const Frame3 root = frame3_yaw(vec3(0, 0, 0), 0.0f);
    float yaw, pitch;
    mech3_aim_angles(&root, vec3(0, 1, 0), vec3(0, 1, 5), &yaw, &pitch);
    CHECK(SDL_fabsf(yaw) < 1e-5f && SDL_fabsf(pitch) < 1e-5f);
    mech3_aim_angles(&root, vec3(0, 1, 0), vec3(4, 1, 0), &yaw, &pitch);
    CHECK(SDL_fabsf(yaw - SDL_PI_F * 0.5f) < 1e-5f && SDL_fabsf(pitch) < 1e-5f);
    mech3_aim_angles(&root, vec3(0, 1, 0), vec3(0, 4, 3), &yaw, &pitch);
    CHECK(SDL_fabsf(yaw) < 1e-5f && SDL_fabsf(pitch - SDL_PI_F * 0.25f) < 1e-5f);
    mech3_aim_angles(&root, vec3(0, 1, 0), vec3(0, 1, 0), &yaw, &pitch);
    CHECK(yaw == 0.0f && pitch == 0.0f);
}

/* How far the line from 'from' along 'dir' passes from 'point'. */
static float mt_miss(Vec3 from, Vec3 dir, Vec3 point)
{
    const Vec3 to = vec3_sub(point, from);
    return vec3_length(vec3_sub(to, vec3_scale(dir, vec3_dot(to, dir))));
}

static void test_aim(void)
{
    const Frame3 root = frame3_yaw(vec3(2, 0, -1), 0.7f);
    const Vec3 target = vec3_add(root.o, vec3_add(vec3_scale(root.z, 9.0f), vec3_add(vec3_scale(root.x, 3.0f), vec3(0, 2.5f, 0))));
    Mech3Frames fr;
    /* The turret's two angles are exact: its sight line passes through the target. */
    const Mech3Turret turret = mech3_turret_default();
    Mech3Pose p = { 0 };
    mech3_turret_aim(&root, &turret, &p, target);
    mech3_turret_frames(&root, &turret, &p, &fr);
    CHECK(fr.muzzles == 2 && mt_miss(fr.f[MECH3_TURRET_CRADLE].o, fr.aim, target) < 0.02f);
    CHECK(SDL_fabsf(vec3_length(fr.aim) - 1.0f) < 1e-4f && vec3_dot(fr.aim, vec3_sub(target, fr.eye)) > 0.0f);
    /* It never pitches past its limits; a target behind it turns the ring right round. */
    mech3_turret_aim(&root, &turret, &p, vec3_add(root.o, vec3(0, 50, 0.1f)));
    CHECK(p.aim_pitch == turret.pitch_max);
    mech3_turret_aim(&root, &turret, &p, vec3_sub(root.o, vec3_scale(root.z, 5.0f)));
    CHECK(SDL_fabsf(SDL_fabsf(p.aim_yaw) - SDL_PI_F) < 1e-3f);
    /* The walker's torso and guns: the guns' line passes near the target (their pivots are a shoulder apart). */
    const Mech3Walker walker = mech3_walker_default();
    p = mech3_pose_walk(0.0f, 0.0f);
    mech3_walker_aim(&root, &walker, &p, target);
    mech3_walker_frames(&root, &walker, &p, &fr);
    CHECK(fr.muzzles == 2 && mt_miss(vec3_lerp(fr.muzzle[0], fr.muzzle[1], 0.5f), fr.aim, target) < 0.6f);
    mech3_walker_aim(&root, &walker, &p, vec3_sub(root.o, vec3_scale(root.z, 5.0f)));
    CHECK(SDL_fabsf(p.aim_yaw) == walker.aim_yaw_max);   /* behind it: as far round as it turns */
    /* The crawler's head and the drone's gun and the strider's head look towards the target. */
    const Mech3Crawler crawler = mech3_crawler_default();
    p = mech3_pose_walk(0.0f, 0.0f);
    mech3_crawler_aim(&root, &crawler, &p, target);
    mech3_crawler_frames(&root, &crawler, &p, &fr);
    CHECK(fr.muzzles == 1 && vec3_dot(fr.aim, vec3_normalise(vec3_sub(target, fr.eye), fr.aim)) > 0.99f);
    const Mech3Drone drone = mech3_drone_default();
    const Frame3 air = frame3_yaw(vec3(2, 3, -1), 0.0f);
    p = mech3_pose_hover(0.0f, 0.0f, 0.0f);
    mech3_drone_aim(&air, &drone, &p, vec3(2, 0.5f, 6));
    mech3_drone_frames(&air, &drone, &p, &fr);
    CHECK(fr.muzzles == 1 && p.aim_pitch < -0.2f && fr.aim.y < -0.2f && fr.aim.z > 0.8f);
    const Mech3Strider strider = mech3_strider_default();
    p = mech3_pose_walk(0.0f, 0.0f);
    mech3_strider_aim(&root, &strider, &p, target);
    mech3_strider_frames(&root, &strider, &p, &fr);
    CHECK(fr.muzzles == 2 && vec3_dot(fr.aim, vec3_normalise(vec3_sub(target, fr.eye), fr.aim)) > 0.97f);
}

/* Draws 'fr' with 'draw' and checks whole triangles, nothing dropped; returns the count. */
static Uint32 mt_count(void)
{
    depth3_end(&mt_d, NULL, NULL);
    CHECK(mt_d.count > 0 && mt_d.count % 3 == 0 && mt_d.dropped == 0);
    return mt_d.count;
}

/* The share of the vertices drawn that lie inside the box of 'solid' in 'root' grown by 'slack'. */
static float mt_inside(const Frame3 *root, Props3Solid solid, float slack)
{
    Vec3 lo, hi;
    props3_solid_box(root, &solid, &lo, &hi);
    Uint32 in = 0;
    for (Uint32 i = 0; i < mt_d.count; i++) {
        const Depth3Vertex *v = &mt_buffer[i];
        if (v->x >= lo.x - slack && v->x <= hi.x + slack && v->y >= lo.y - slack && v->y <= hi.y + slack && v->z >= lo.z - slack && v->z <= hi.z + slack) in++;
    }
    return mt_d.count > 0 ? (float)in / (float)mt_d.count : 0.0f;
}

static void test_draw_and_boxes(void)
{
    const Frame3 root = frame3_yaw(vec3(0, 0, 0), 0.0f);
    const Mech3Pose stand = mech3_pose_walk(0.0f, 0.0f);
    /* Each rig standing: it draws, and its box holds its body (not its legs' knees, its barrels or its aerial). */
    const Mech3Walker walker = mech3_walker_default();
    mt_begin();
    mech3_walker(&mt_d, &root, &walker, &stand);
    const Uint32 walker_count = mt_count();
    const float held = mt_inside(&root, mech3_walker_box(&walker), 0.02f);
    CHECK(held > 0.7f && mech3_walker_box(&walker).half.y * 2.0f > 1.6f);   /* the rest: barrels, toes, the tail, the aerial */
    if (held <= 0.7f) fprintf(stderr, "  the walker's box holds %.2f of it\n", (double)held);
    Mech3Crawler crawler = mech3_crawler_default();
    mt_begin();
    mech3_crawler(&mt_d, &root, &crawler, &stand);
    const Uint32 six = mt_count();
    const Props3Solid low = mech3_crawler_box(&crawler);
    CHECK(low.half.y * 2.0f < 0.75f && low.half.y * 2.0f < mech3_walker_box(&walker).half.y);   /* LOW: shots pass over it */
    crawler.legs = 4;
    mt_begin();
    mech3_crawler(&mt_d, &root, &crawler, &stand);
    CHECK(mt_count() < six);
    const Mech3Turret turret = mech3_turret_default();
    mt_begin();
    mech3_turret(&mt_d, &root, &turret, &stand);
    (void)mt_count();
    CHECK(mt_inside(&root, mech3_turret_box(&turret), 0.02f) > 0.75f);
    const Mech3Drone drone = mech3_drone_default();
    mt_begin();
    mech3_drone(&mt_d, &root, &drone, &stand);
    (void)mt_count();
    CHECK(mt_inside(&root, mech3_drone_box(&drone), 0.03f) > 0.9f);
    const Mech3Strider strider = mech3_strider_default();
    mt_begin();
    mech3_strider(&mt_d, &root, &strider, &stand);
    (void)mt_count();
    const Props3Solid sb = mech3_strider_box(&strider);
    CHECK(sb.centre.y - sb.half.y > 1.5f);   /* its legs are shot between: the box starts well off the ground */
    /* Every pose draws the same parts (a walker is always the same number of faces, but for the muzzle flash). */
    for (int i = 0; i < 12; i++) {
        Mech3Pose p = mech3_pose_walk(0.5f * (float)i, 1.0f);
        if (i % 3 == 1) p = mech3_pose_hurt(p, 0.5f);
        if (i % 3 == 2) p = mech3_pose_dead(p, 0.1f * (float)i);
        mt_begin();
        mech3_walker(&mt_d, &root, &walker, &p);
        CHECK(mt_count() == walker_count);
    }
    const Mech3Pose firing = mech3_pose_fire(stand, 0.1f);
    mt_begin();
    mech3_walker(&mt_d, &root, &walker, &firing);
    CHECK(mt_count() > walker_count);   /* the flashes */
    /* A scale: twice the size, the same faces. */
    Mech3Walker big = walker;
    big.look.scale = 2.0f;
    mt_begin();
    mech3_walker(&mt_d, &root, &big, &stand);
    CHECK(mt_count() == walker_count && SDL_fabsf(mech3_walker_box(&big).half.y - 2.0f * mech3_walker_box(&walker).half.y) < 1e-4f);
    float top = 0.0f;
    for (Uint32 i = 0; i < mt_d.count; i++) top = SDL_max(top, mt_buffer[i].y);
    CHECK(top > 3.4f);
}

static void test_skin_and_power(void)
{
    const Frame3 root = frame3_yaw(vec3(3, 0, 1), 0.4f);
    const Mech3Pose stand = mech3_pose_walk(0.0f, 0.0f);
    Mech3Walker walker = mech3_walker_default();
    Mech3Frames fr;
    mech3_walker_frames(&root, &walker, &stand, &fr);
    CHECK(fr.count == MECH3_WALKER_PARTS && fr.power == 1.0f);
    /* Unskinned: no pattern space, no surface. */
    mt_begin();
    mech3_walker_draw(&mt_d, &walker, &fr);
    depth3_end(&mt_d, NULL, NULL);
    Uint32 surfaced = 0, glowing = 0;
    for (Uint32 i = 0; i < mt_d.count; i++) {
        surfaced += depth3_material_surface_of(mt_buffer[i].pattern) != 0 ? 1u : 0u;
        glowing += mt_buffer[i].emissive > 1.0f ? 1u : 0u;
    }
    CHECK(mt_d.space_count == 0 && surfaced == 0 && glowing > 0 && mt_d.surface == 0 && mt_d.shine_code == 0.0f);
    /* Skinned: the armour wears surface 5, a space a part (12 parts; the pelvis' and so on each one run). */
    walker.look.surface = 5;
    mt_begin();
    mech3_walker_draw(&mt_d, &walker, &fr);
    CHECK(mt_d.surface == 0 && !depth3_space_now(&mt_d, NULL));
    depth3_end(&mt_d, NULL, NULL);
    surfaced = 0;
    Uint32 lit_and_skinned = 0;
    for (Uint32 i = 0; i < mt_d.count; i++) {
        const int s = depth3_material_surface_of(mt_buffer[i].pattern);
        CHECK(s == 0 || s == 5);
        surfaced += s == 5 ? 1u : 0u;
        lit_and_skinned += (s == 5 && mt_buffer[i].emissive > 1.0f) ? 1u : 0u;
    }
    CHECK(surfaced > 0 && lit_and_skinned == 0 && mt_d.space_count == MECH3_WALKER_PARTS);
    /* Dead: the eye and every lamp dark. */
    const Mech3Pose dead = mech3_pose_dead(stand, 1.0f);
    walker.look.surface = 0;
    mech3_walker_frames(&root, &walker, &dead, &fr);
    CHECK(fr.power == 0.0f);
    mt_begin();
    mech3_walker_draw(&mt_d, &walker, &fr);
    depth3_end(&mt_d, NULL, NULL);
    glowing = 0;
    for (Uint32 i = 0; i < mt_d.count; i++) glowing += mt_buffer[i].emissive > 1.0f ? 1u : 0u;
    CHECK(glowing == 0);
    /* Dead, the walker is lower than it stood. */
    Mech3Frames up;
    mech3_walker_frames(&root, &walker, &stand, &up);
    CHECK(fr.f[MECH3_WALKER_TORSO].o.y < up.f[MECH3_WALKER_TORSO].o.y - 0.4f);
}

static void test_burst(void)
{
    const Frame3 root = frame3_yaw(vec3(0, 0, 0), 0.0f);
    const Mech3Pose stand = mech3_pose_walk(0.0f, 0.0f);
    const Mech3Crawler crawler = mech3_crawler_default();
    Mech3Frames at, a, b;
    mech3_crawler_frames(&root, &crawler, &stand, &at);
    mech3_burst(&at, &a, at.centre, 9u, 0.0f, 5.0f, NULL, NULL);
    CHECK(SDL_memcmp(&a, &at, sizeof a) == 0);   /* at the instant of the blast: as it was */
    mech3_burst(&at, &a, at.centre, 9u, 0.4f, 5.0f, NULL, NULL);
    mech3_burst(&at, &b, at.centre, 9u, 0.4f, 5.0f, NULL, NULL);
    CHECK(SDL_memcmp(&a, &b, sizeof a) == 0 && a.count == at.count && a.power == 0.0f);   /* the same seed: the same pieces */
    mech3_burst(&at, &b, at.centre, 10u, 0.4f, 5.0f, NULL, NULL);
    CHECK(SDL_memcmp(&a, &b, sizeof a) != 0);
    float moved = 0.0f;
    bool square = true;
    for (int i = 0; i < a.count; i++) {
        moved += vec3_length(vec3_sub(a.f[i].o, at.f[i].o));
        /* A piece stays rigid: its axes still length 1 and at right angles. */
        square = square && SDL_fabsf(vec3_length(a.f[i].x) - 1.0f) < 1e-3f && SDL_fabsf(vec3_dot(a.f[i].x, a.f[i].y)) < 1e-3f &&
                 SDL_fabsf(vec3_dot(a.f[i].y, a.f[i].z)) < 1e-3f && a.f[i].s == at.f[i].s;
    }
    CHECK(square && moved / (float)a.count > 0.5f);
    /* Long after: every piece lies on the floor, and stays where it landed. */
    mech3_burst(&at, &a, at.centre, 9u, 20.0f, 5.0f, NULL, NULL);
    mech3_burst(&at, &b, at.centre, 9u, 30.0f, 5.0f, NULL, NULL);
    bool landed = true;
    for (int i = 0; i < a.count; i++) landed = landed && a.f[i].o.y > 0.0f && a.f[i].o.y < 0.2f;
    CHECK(landed && SDL_memcmp(&a, &b, sizeof a) == 0);
    /* The pieces still draw, as many faces as the rig whole (dark: no flash). */
    mt_begin();
    mech3_crawler_draw(&mt_d, &crawler, &at);
    const Uint32 whole = mt_count();
    mt_begin();
    mech3_crawler_draw(&mt_d, &crawler, &a);
    CHECK(mt_count() == whole);
}

/* A floor with a ledge: 1 m high where x is 0 or more (for a point at least 0.9 m up), else 0. */
static float mt_ledge(Vec3 at, const void *user)
{
    (void)user;
    return (at.x >= 0.0f && at.y >= 0.9f) ? 1.0f : 0.0f;
}

static void test_burst_floors(void)
{
    const Frame3 root = frame3_yaw(vec3(0, 2, 0), 0.0f);   /* a drone's root is its middle, in the air */
    const Mech3Drone drone = mech3_drone_default();
    Mech3Frames at, a, b;
    mech3_drone_frames(&root, &drone, &(Mech3Pose){ 0 }, &at);
    /* One flat floor: the helper at 0 is NULL; at 2 every piece lies 2 m up. */
    const float zero = 0.0f, two = 2.0f;
    mech3_burst(&at, &a, at.centre, 5u, 30.0f, 5.0f, NULL, NULL);
    mech3_burst(&at, &b, at.centre, 5u, 30.0f, 5.0f, mech3_floor_flat, &zero);
    CHECK(SDL_memcmp(&a, &b, sizeof a) == 0);
    mech3_burst(&at, &b, at.centre, 5u, 30.0f, 5.0f, mech3_floor_flat, &two);
    bool flat = true;
    for (int i = 0; i < b.count; i++) flat = flat && b.f[i].o.y > 2.0f && b.f[i].o.y < 2.2f;
    CHECK(flat);
    /* A ledge: a piece lies on the ledge where it came down on it and on the floor beside it, never in the air or under. */
    mech3_burst(&at, &a, at.centre, 5u, 30.0f, 6.0f, mt_ledge, NULL);
    int on_ledge = 0, on_floor = 0;
    bool right = true;
    for (int i = 0; i < a.count; i++) {
        const bool up = a.f[i].o.x >= 0.0f;
        on_ledge += up ? 1 : 0;
        on_floor += up ? 0 : 1;
        right = right && (up ? (a.f[i].o.y > 1.0f && a.f[i].o.y < 1.2f) : (a.f[i].o.y > 0.0f && a.f[i].o.y < 0.2f));
    }
    CHECK(on_ledge > 0 && on_floor > 0 && right);
    mech3_burst(&at, &b, at.centre, 5u, 60.0f, 6.0f, mt_ledge, NULL);
    CHECK(SDL_memcmp(&a, &b, sizeof a) == 0);   /* it stays where it landed */
    /* Early on a piece is still in the air: the floor does not lift it. */
    mech3_burst(&at, &a, at.centre, 5u, 0.05f, 6.0f, mt_ledge, NULL);
    mech3_burst(&at, &b, at.centre, 5u, 0.05f, 6.0f, NULL, NULL);
    CHECK(SDL_memcmp(&a, &b, sizeof a) == 0);
}

static void test_turret_solid(void)
{
    Mech3Turret t = mech3_turret_default();
    const Props3Solid s = mech3_turret_solid(&t, 0.07f, 0.8f);
    CHECK(mt_near(s.half, vec3(t.radius - 0.07f, t.height * 0.4f, t.radius - 0.07f), 1e-5f) && mt_near(s.centre, vec3(0, t.height * 0.4f, 0), 1e-5f));
    {   /* the reach is the farthest a muzzle is from the axis, guns level: aimed along the root's z it IS that far */
        Mech3Frames fr;
        const Frame3 root = frame3_yaw(vec3(1, 0, 2), 0.0f);
        Mech3Pose level = { 0 };
        mech3_turret_frames(&root, &t, &level, &fr);
        float far = 0.0f;
        for (int i = 0; i < fr.muzzles; i++) far = SDL_max(far, SDL_sqrtf((fr.muzzle[i].x - 1.0f) * (fr.muzzle[i].x - 1.0f) + (fr.muzzle[i].z - 2.0f) * (fr.muzzle[i].z - 2.0f)));
        CHECK(SDL_fabsf(far - mech3_turret_reach(&t)) < 1e-4f && mech3_turret_reach(&t) > mech3_turret_box(&t).half.x);   /* past the box: the guns */
    }
    const Props3Solid box = mech3_turret_box(&t);
    CHECK(s.half.x < box.half.x && s.half.y < box.half.y);   /* the base alone is inside the whole's box */
    t.look.scale = 2.0f;
    const Props3Solid big = mech3_turret_solid(&t, 0.0f, 1.0f);
    CHECK(mt_near(big.half, vec3(t.radius * 2.0f, t.height, t.radius * 2.0f), 1e-5f));
    const Props3Solid thin = mech3_turret_solid(&t, 100.0f, 0.5f);
    CHECK(thin.half.x == 0.05f && thin.half.z == 0.05f);   /* never under 5 cm */
}

/* The surfaces the vertices written since the last mt_begin name, counted into 'counts' (index 0..9). */
static void mt_surfaces(Uint32 counts[10])
{
    SDL_memset(counts, 0, 10 * sizeof counts[0]);
    for (Uint32 i = 0; i < mt_d.count; i++) {
        const int s = depth3_material_surface_of(mt_buffer[i].pattern);
        if (s >= 0 && s < 10) counts[s]++;
    }
}

static void test_wear_and_unloaded(void)
{
    const Frame3 root = frame3_yaw(vec3(1, 0, 2), 0.0f);
    Mech3Walker walker = mech3_walker_default();
    Mech3Frames fr;
    mech3_walker_frames(&root, &walker, &(Mech3Pose){ 0 }, &fr);
    walker.look.surface = 5;
    walker.look.surface_worn = 6;
    walker.look.tint = (Color){ 1.0f, 1.0f, 1.0f, 1 };
    walker.look.tint_worn = (Color){ 0.2f, 0.4f, 0.8f, 1 };
    Uint32 c[10], again[10];
    /* No wear: every skinned part wears surface 5. Full wear: every one wears 6. */
    mt_begin();
    mech3_walker_draw(&mt_d, &walker, &fr);
    mt_surfaces(c);
    CHECK(c[5] > 0 && c[6] == 0);
    Uint32 plain_skinned = c[5];
    walker.look.wear = 1.0f;
    mt_begin();
    mech3_walker_draw(&mt_d, &walker, &fr);
    mt_surfaces(c);
    CHECK(c[6] == plain_skinned && c[5] == 0);
    /* The worn tint colours the worn plates' vertices; the others keep the tint. */
    bool tinted = true;
    for (Uint32 i = 0; i < mt_d.count; i++) {
        if (depth3_material_surface_of(mt_buffer[i].pattern) == 6) tinted = tinted && mt_buffer[i].b >= 2.0f * mt_buffer[i].r - 1e-4f;
    }
    CHECK(tinted);
    /* Half the parts: some of each, the same each time, and the same in the pieces of a burst. */
    walker.look.wear = 0.5f;
    mt_begin();
    mech3_walker_draw(&mt_d, &walker, &fr);
    mt_surfaces(c);
    CHECK(c[5] > 0 && c[6] > 0 && c[5] + c[6] == plain_skinned);
    mt_begin();
    mech3_walker_draw(&mt_d, &walker, &fr);
    mt_surfaces(again);
    CHECK(SDL_memcmp(c, again, sizeof c) == 0);
    Mech3Frames flying;
    mech3_burst(&fr, &flying, fr.centre, 3u, 0.7f, 5.0f, NULL, NULL);
    mt_begin();
    mech3_walker_draw(&mt_d, &walker, &flying);
    mt_surfaces(again);
    CHECK(SDL_memcmp(c, again, sizeof c) == 0);
    /* Another seed wears other parts (not the same count, or at least not the same vertices). */
    walker.look.seed = 99u;
    mt_begin();
    mech3_walker_draw(&mt_d, &walker, &fr);
    mt_surfaces(again);
    CHECK(again[5] > 0 && again[6] > 0);
    /* NOT LOADED: a pass that is no GPU's and not collecting has nothing loaded; the armour then keeps its paint. */
    walker.look.wear = 0.0f;
    mt_begin();
    mt_d.collecting = false;
    mech3_walker_draw(&mt_d, &walker, &fr);
    mt_d.collecting = true;
    mt_surfaces(c);
    CHECK(c[0] == mt_d.count && mt_d.space_count == 0 && !depth3_surface_usable(&mt_d, 0) && depth3_surface_usable(&mt_d, 5));
    mech3_walker_frames(&root, &walker, &(Mech3Pose){ 0 }, &fr);
    mt_begin();
    walker.look.surface = 0;
    walker.look.surface_worn = 0;
    mech3_walker_draw(&mt_d, &walker, &fr);
    CHECK(mt_d.count > 0);
}

int main(void)
{
    printf("test_mech3d\n");
    test_ik();
    test_gait();
    test_feet_plant();
    test_poses();
    test_aim();
    test_draw_and_boxes();
    test_skin_and_power();
    test_burst();
    test_burst_floors();
    test_turret_solid();
    test_wear_and_unloaded();
    return test_finish();
}
