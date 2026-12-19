/* =============================================================================
 * tests/test_props3d.c: the props and rigs (render3d/props3d.h), with no window
 *
 * Every builder draws into a COLLECTING Depth3 (depth3_begin_collect: the
 * vertices land in an array here), so the tests can count and measure what
 * a frame would draw: each thing draws something and drops nothing; the
 * same seed draws the same vertices, another seed others; a low view draws
 * fewer; the wind moves a tree but never a rock; the hazard barrel wears
 * the stripes; a lamp gives its light; a door's frame lies across its slab;
 * a standing humanoid fits a person's box and a dead one lies low; a rig's
 * limb frames sit where a known pose puts them, and asking for them changes
 * nothing that is drawn.
 *
 * Names carry a pt_ prefix: this test is built with every game, and
 * test_common.h brings in that game's own headers.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/props3d.h"

enum { PT_CAPACITY = 60000 };
static Depth3Vertex pt_buffer[PT_CAPACITY];   /* static: 2.9 MB, never on the stack */
static Depth3Vertex pt_copy[PT_CAPACITY];
static Depth3 pt_d;

static void pt_begin(void)
{
    depth3_begin_collect(&pt_d, pt_buffer, PT_CAPACITY);
    (void)depth3_begin(&pt_d, NULL);
}

/* The box round every vertex drawn. */
static void pt_bounds(Vec3 *lo, Vec3 *hi)
{
    *lo = vec3(1e9f, 1e9f, 1e9f);
    *hi = vec3(-1e9f, -1e9f, -1e9f);
    for (Uint32 i = 0; i < pt_d.count; i++) {
        const Depth3Vertex *v = &pt_buffer[i];
        *lo = vec3(SDL_min(lo->x, v->x), SDL_min(lo->y, v->y), SDL_min(lo->z, v->z));
        *hi = vec3(SDL_max(hi->x, v->x), SDL_max(hi->y, v->y), SDL_max(hi->z, v->z));
    }
}

static Uint32 pt_tree(const Props3View *v, Props3TreeKind kind, Uint32 seed)
{
    pt_begin();
    const Props3Tree t = props3_tree_default(kind);
    props3_tree(&pt_d, v, vec3(0, 0, 0), &t, seed);
    return pt_d.count;
}

static void test_trees(void)
{
    Props3View v = props3_view_default();
    for (int k = 0; k < PROPS3_TREE_KINDS; k++) {
        const Uint32 full = pt_tree(&v, (Props3TreeKind)k, 7);
        CHECK(full > 0 && full % 3 == 0 && pt_d.dropped == 0);
        const Props3Tree t = props3_tree_default((Props3TreeKind)k);
        Vec3 lo, hi;
        pt_bounds(&lo, &hi);
        CHECK(lo.y > -0.5f && hi.y < t.height * 1.3f && hi.y > t.height * 0.5f);   /* stands on its foot, about its height */
        SDL_memcpy(pt_copy, pt_buffer, full * sizeof pt_buffer[0]);
        CHECK(pt_tree(&v, (Props3TreeKind)k, 7) == full && SDL_memcmp(pt_copy, pt_buffer, full * sizeof pt_buffer[0]) == 0);
        const Uint32 other = pt_tree(&v, (Props3TreeKind)k, 8);
        CHECK(other != full || SDL_memcmp(pt_copy, pt_buffer, full * sizeof pt_buffer[0]) != 0);
        v.low = true;
        CHECK(pt_tree(&v, (Props3TreeKind)k, 7) < full);
        v.low = false;
        CHECK(props3_tree_trunk_radius(&t) > 0.0f);
    }
    /* The wind moves a tree as time goes on. */
    const Uint32 n = pt_tree(&v, PROPS3_TREE_BROADLEAF, 3);
    SDL_memcpy(pt_copy, pt_buffer, n * sizeof pt_buffer[0]);
    v.time = 1.7f;
    CHECK(pt_tree(&v, PROPS3_TREE_BROADLEAF, 3) == n && SDL_memcmp(pt_copy, pt_buffer, n * sizeof pt_buffer[0]) != 0);
}

static void test_small_plants_and_rocks(void)
{
    Props3View v = props3_view_default();
    const Props3Bush bush = props3_bush_default();
    const Props3Grass grass = props3_grass_default();
    const Props3Mushroom mush = props3_mushroom_default();
    const Props3Rock rock = props3_rock_default();
    pt_begin();
    props3_bush(&pt_d, &v, vec3(0, 0, 0), &bush, 1);
    CHECK(pt_d.count > 0);
    pt_begin();
    props3_grass(&pt_d, &v, vec3(0, 0, 0), &grass, 1);
    CHECK(pt_d.count > 0);
    pt_begin();
    props3_mushroom(&pt_d, &v, vec3(0, 0, 0), &mush, 1);
    CHECK(pt_d.count > 0);
    /* A rock never sways: the same at any time. */
    pt_begin();
    props3_rock(&pt_d, &v, vec3(2, 0, 3), &rock, 5);
    const Uint32 n = pt_d.count;
    CHECK(n > 0);
    Vec3 lo, hi;
    pt_bounds(&lo, &hi);
    CHECK(lo.y >= -0.01f && hi.y <= rock.size * rock.height_share * 1.3f);
    SDL_memcpy(pt_copy, pt_buffer, n * sizeof pt_buffer[0]);
    v.time = 4.0f;
    pt_begin();
    props3_rock(&pt_d, &v, vec3(2, 0, 3), &rock, 5);
    CHECK(pt_d.count == n && SDL_memcmp(pt_copy, pt_buffer, n * sizeof pt_buffer[0]) == 0);
}

/* True if some vertex drawn wears 'pattern' (the material code's low bits, no detail). */
static bool pt_has_pattern(Depth3Pattern pattern)
{
    for (Uint32 i = 0; i < pt_d.count; i++) {
        if ((int)pt_buffer[i].pattern % DEPTH3_CODE_DETAIL == (int)pattern) return true;
    }
    return false;
}

static void test_built_things(void)
{
    const Frame3 f = frame3_yaw(vec3(0, 0, 0), 0.0f);
    const Props3Crate crate = props3_crate_default();
    pt_begin();
    props3_crate(&pt_d, &f, &crate);
    Vec3 lo, hi;
    pt_bounds(&lo, &hi);
    CHECK(pt_d.count > 0 && lo.y >= -0.02f && hi.y <= crate.half.y * 2.0f + 0.05f);
    const Props3Barrel plain = props3_barrel_default(false), hazard = props3_barrel_default(true);
    pt_begin();
    props3_barrel(&pt_d, &f, &plain);
    CHECK(pt_d.count > 0 && !pt_has_pattern(DEPTH3_PATTERN_STRIPES));
    pt_begin();
    props3_barrel(&pt_d, &f, &hazard);
    CHECK(pt_has_pattern(DEPTH3_PATTERN_STRIPES));
    const Props3Panel panel = props3_panel_default();
    const Props3Pillar pillar = props3_pillar_default();
    const Props3Arch arch = props3_arch_default();
    pt_begin();
    props3_wall_panel(&pt_d, &f, &panel);
    props3_pillar(&pt_d, &f, &pillar);
    props3_arch(&pt_d, &f, &arch);
    CHECK(pt_d.count > 0 && pt_d.dropped == 0);
    pt_begin();
    props3_arch(&pt_d, &f, &arch);
    pt_bounds(&lo, &hi);
    CHECK(hi.y > arch.height + arch.width * 0.5f && SDL_fabsf(lo.x + hi.x) < 0.01f);   /* the curve over it, even both sides */
    /* Pickups and the keycard. */
    const Props3Health health = props3_health_default();
    const Props3Ammo ammo = props3_ammo_default();
    const Props3Keycard card = props3_keycard_default();
    pt_begin();
    const Frame3 pf = props3_pickup_frame(vec3(1, 0, 1), 0.2f, 0.5f);
    CHECK(SDL_fabsf(pf.o.y - 0.2f) < 1e-5f);
    props3_health(&pt_d, &pf, &health);
    props3_ammo(&pt_d, &pf, &ammo);
    pt_begin();
    const Props3Armour armour = props3_armour_default();
    props3_armour(&pt_d, &pf, &armour);
    CHECK(pt_d.count > 0 && pt_d.dropped == 0);
    pt_bounds(&lo, &hi);
    CHECK(hi.y - lo.y > 0.4f && hi.y - lo.y < 0.7f);   /* a plate about half a metre tall, standing on its frame */
    pt_begin();
    props3_keycard(&pt_d, vec3(0, 0, 0), (Color){ 1, 0, 0, 1 }, 0.3f, &card);
    CHECK(pt_d.count > 0 && pt_d.dropped == 0);
}

static void test_door_and_lamp(void)
{
    Vec3 h;
    /* A slab thin along x: its frame's z (through the slab) is x. */
    const Frame3 f = props3_door_frame(vec3(4.0f, 0.0f, -1.0f), vec3(4.2f, 3.0f, 1.0f), vec3(0, 0.5f, 0), &h);
    CHECK(SDL_fabsf(f.z.x) > 0.99f && SDL_fabsf(h.x - 1.0f) < 1e-5f && SDL_fabsf(h.z - 0.1f) < 1e-5f);
    CHECK(SDL_fabsf(f.o.y - 0.5f) < 1e-5f);
    CHECK(props3_door_strip_glow(false, false, 0.0f) == 1.4f && props3_door_strip_glow(true, true, 0.0f) == 1.8f);
    const Props3Door door = props3_door_default((Color){ 0, 0, 1, 1 }, true);
    pt_begin();
    props3_door(&pt_d, &f, h, &door);
    CHECK(pt_d.count > 0);
    const Props3Lamp lamp = props3_lamp_default();
    pt_begin();
    const Depth3Light light = props3_lamp_post(&pt_d, vec3(0, 0, 0), 0.0f, &lamp);
    CHECK(pt_d.count > 0 && light.radius == lamp.light_radius && light.pos.y > 1.0f && light.pos.y < lamp.height);
}

static void test_rigs(void)
{
    /* Poses: the mix's ends, and a walk's legs swinging against each other. */
    const Props3Pose a = props3_pose_walk(0.7f, 1.0f), b = props3_pose_dead(0.0f, 1.0f);
    const Props3Pose m0 = props3_pose_mix(&a, &b, 0.0f), m1 = props3_pose_mix(&a, &b, 1.0f);
    CHECK(same_bytes(&m0, &a, sizeof a) && SDL_fabsf(m1.v[PROPS3_FALL] - b.v[PROPS3_FALL]) < 1e-6f);
    /* Past either end: that end, never a pose beyond it. */
    const Props3Pose under = props3_pose_mix(&a, &b, -0.5f), over = props3_pose_mix(&a, &b, 1.7f);
    CHECK(same_bytes(&under, &m0, sizeof a) && same_bytes(&over, &m1, sizeof a));
    CHECK(SDL_fabsf(a.v[PROPS3_LEG_L] + a.v[PROPS3_LEG_R]) < 1e-6f && a.v[PROPS3_LEG_L] != 0.0f);
    CHECK(props3_pose_attack(0.0f, 0.3f, 0.4f).v[PROPS3_ARM_L] < -1.5f);   /* the arms up in the wind-up */
    /* Standing, it fits a person's box at its feet; dead, it lies low. */
    const Frame3 root = frame3_yaw(vec3(0, 0, 0), 0.0f);
    const Props3Humanoid human = props3_humanoid_default();
    const Props3Pose stand = props3_pose_walk(0.0f, 0.0f);
    pt_begin();
    props3_humanoid(&pt_d, &root, &human, &stand);
    Vec3 lo, hi;
    pt_bounds(&lo, &hi);
    CHECK(pt_d.count > 100 && lo.y > -0.15f && hi.y > 1.6f && hi.y < 2.0f && hi.x - lo.x < 0.9f);
    pt_begin();
    props3_humanoid(&pt_d, &root, &human, &b);
    pt_bounds(&lo, &hi);
    CHECK(hi.y < 0.8f);
    const Props3Quadruped beast = props3_quadruped_default();
    const Props3QuadPose trot = { .phase = 1.0f, .stride = 1.0f };
    pt_begin();
    props3_quadruped(&pt_d, &root, &beast, &trot);
    pt_bounds(&lo, &hi);
    CHECK(pt_d.count > 100 && lo.y > -0.15f && hi.y < beast.height * 1.8f);
    /* A hurt flash turns it towards red and lights it. */
    const Paint hurt = props3_hurt_paint(0.5f, (Color){ 0.2f, 0.2f, 0.8f, 1 }, 0.0f);
    CHECK(hurt.color.r > 0.4f && hurt.glow > 0.0f);
}

/* 'a' and 'b' within 'eps' of each other, axis by axis. */
static bool pt_near(Vec3 a, Vec3 b, float eps)
{
    return SDL_fabsf(a.x - b.x) < eps && SDL_fabsf(a.y - b.y) < eps && SDL_fabsf(a.z - b.z) < eps;
}

static void test_rig_limbs(void)
{
    /* A known pose: every joint 0, at the origin facing +z. The right
     * shoulder is 0.25 m out and 1.51 m up (hips 0.95, waist +0.1, chest
     * +0.26, shoulder +0.2); the arm hangs 0.31 + 0.30 m to the wrist. */
    const Frame3 root = frame3_yaw(vec3(0, 0, 0), 0.0f);
    Props3Humanoid human = props3_humanoid_default();
    const Props3Pose zero = { { 0 } };
    Props3Limbs limbs;
    SDL_memset(&limbs, 0, sizeof limbs);
    props3_humanoid_limbs(NULL, &root, &human, &zero, &limbs);   /* no Depth3: frames only */
    CHECK(pt_near(limbs.f[PROPS3_LIMB_PELVIS].o, vec3(0, 0.95f, 0), 1e-5f));
    CHECK(pt_near(limbs.f[PROPS3_LIMB_HAND_R].o, vec3(0.25f, 0.90f, 0), 1e-5f));
    CHECK(pt_near(limbs.f[PROPS3_LIMB_HAND_L].o, vec3(-0.25f, 0.90f, 0), 1e-5f));
    CHECK(pt_near(limbs.f[PROPS3_LIMB_HAND_R].y, vec3(0, 1, 0), 1e-5f));
    /* The ankle: from the hip (0.11 out, 0.92 up) 0.86 m down the leg, which
     * the hip turns out by 0.04 rad. */
    CHECK(pt_near(limbs.f[PROPS3_LIMB_FOOT_R].o, vec3(0.11f + 0.86f * SDL_sinf(0.04f), 0.92f - 0.86f * SDL_cosf(0.04f), 0), 1e-5f));
    /* The right arm raised straight ahead (forward is negative): the wrist
     * 0.61 m in front of the shoulder, the fingers pointing the way it faces. */
    Props3Pose reach = zero;
    reach.v[PROPS3_ARM_R] = -SDL_PI_F * 0.5f;
    props3_humanoid_limbs(NULL, &root, &human, &reach, &limbs);
    CHECK(pt_near(limbs.f[PROPS3_LIMB_HAND_R].o, vec3(0.25f, 1.51f, 0.61f), 1e-4f));
    CHECK(pt_near(frame3_dir(&limbs.f[PROPS3_LIMB_HAND_R], vec3(0, -1, 0)), vec3(0, 0, 1), 1e-4f));
    CHECK(pt_near(limbs.f[PROPS3_LIMB_HAND_L].o, vec3(-0.25f, 0.90f, 0), 1e-5f));   /* the other arm still hangs */
    /* Turned and moved, the frames go with the root; scaled, they grow with it. */
    const Frame3 east = frame3_yaw(vec3(3, 0, 5), SDL_PI_F * 0.5f);   /* facing +x: its right is -z */
    props3_humanoid_limbs(NULL, &east, &human, &zero, &limbs);
    CHECK(pt_near(limbs.f[PROPS3_LIMB_HAND_R].o, vec3(3, 0.90f, 4.75f), 1e-4f));
    human.scale = 2.0f;
    props3_humanoid_limbs(NULL, &root, &human, &zero, &limbs);
    CHECK(pt_near(limbs.f[PROPS3_LIMB_HAND_R].o, vec3(0.5f, 1.8f, 0), 1e-4f) && limbs.f[PROPS3_LIMB_HAND_R].s == 2.0f);
    human.scale = 1.0f;
    /* Proportions: zero and 1 are the standard figure, byte for byte; a longer
     * thigh and shin put the hip higher (the feet stay on the ground) and
     * the wrist lower in the legs' frame, and wider shoulders move the hand out. */
    pt_begin();
    props3_humanoid(&pt_d, &root, &human, &zero);
    const Uint32 std_count = pt_d.count;
    SDL_memcpy(pt_copy, pt_buffer, sizeof(Depth3Vertex) * std_count);
    human.build = (Props3Proportions){ 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    pt_begin();
    props3_humanoid(&pt_d, &root, &human, &zero);
    CHECK(pt_d.count == std_count && SDL_memcmp(pt_copy, pt_buffer, sizeof(Depth3Vertex) * std_count) == 0);
    human.build = (Props3Proportions){ .thigh = 1.5f, .shin = 1.5f, .forearm = 2.0f, .upper_arm = 2.0f, .shoulders = 2.0f, .torso = 1.5f };
    props3_humanoid_limbs(NULL, &root, &human, &zero, &limbs);
    CHECK(pt_near(limbs.f[PROPS3_LIMB_PELVIS].o, vec3(0, 0.95f + 0.43f, 0), 1e-5f));
    CHECK(pt_near(limbs.f[PROPS3_LIMB_FOOT_R].o, vec3(0.11f + 1.29f * SDL_sinf(0.04f), 0.95f + 0.43f - 0.03f - 1.29f * SDL_cosf(0.04f), 0), 1e-4f));
    /* The shoulder: out 0.5 and up 0.95 + 0.1 + 0.26 * 1.5 + 0.2 * 1.5 + the leg's gain; the wrist 1.22 m below it. */
    CHECK(pt_near(limbs.f[PROPS3_LIMB_HAND_R].o, vec3(0.5f, 0.95f + 0.43f + 0.1f + 0.39f + 0.3f - 1.22f, 0), 1e-4f));
    human.build = (Props3Proportions){ 0 };
    /* Drawing through the _limbs form draws exactly what props3_humanoid
     * draws, and gives the same frames as working them out alone. */
    const Props3Pose walk = props3_pose_walk(0.9f, 1.0f);
    pt_begin();
    props3_humanoid(&pt_d, &root, &human, &walk);
    const Uint32 plain = pt_d.count;
    SDL_memcpy(pt_copy, pt_buffer, sizeof(Depth3Vertex) * plain);
    Props3Limbs drawn, alone;
    pt_begin();
    props3_humanoid_limbs(&pt_d, &root, &human, &walk, &drawn);
    CHECK(pt_d.count == plain && SDL_memcmp(pt_copy, pt_buffer, sizeof(Depth3Vertex) * plain) == 0);
    props3_humanoid_limbs(NULL, &root, &human, &walk, &alone);
    CHECK(same_bytes(&drawn, &alone, sizeof drawn));
    /* The quadruped standing: its body 0.6 m up (0.75 tall, the back 0.15
     * thick), each paw on the ground, the left back leg at -x and -z. */
    const Props3Quadruped beast = props3_quadruped_default();
    const Props3QuadPose still = { 0 };
    Props3QuadLimbs q;
    pt_begin();
    props3_quadruped_limbs(&pt_d, &root, &beast, &still, &q);
    CHECK(pt_d.count > 100);
    CHECK(pt_near(q.f[PROPS3_QUAD_BODY].o, vec3(0, 0.6f, 0), 1e-5f) && q.f[PROPS3_QUAD_HEAD].o.z > 0.25f);
    const float leg_len = 0.45f + 0.15f * 0.5f;
    for (int i = 0; i < 4; i++) {
        const Vec3 paw = frame3_point(&q.f[PROPS3_QUAD_SHIN_LB + i], vec3(0, -leg_len * 0.46f, 0));
        CHECK(SDL_fabsf(paw.y) < 1e-4f);
    }
    CHECK(q.f[PROPS3_QUAD_LEG_LB].o.x < 0.0f && q.f[PROPS3_QUAD_LEG_LB].o.z < 0.0f && q.f[PROPS3_QUAD_TAIL_3].o.z < -0.5f);
    pt_begin();
    props3_quadruped_limbs(NULL, &root, &beast, &still, &q);
    CHECK(pt_d.count == 0);   /* no Depth3: nothing drawn */
}

static void test_hash(void)
{
    CHECK(props3_hash01(1, 2) == props3_hash01(1, 2));
    CHECK(props3_hash01(1, 2) != props3_hash01(1, 3));
    float lo = 1.0f, hi = 0.0f;
    for (Uint32 k = 0; k < 1000; k++) {
        lo = SDL_min(lo, props3_hash01(99, k));
        hi = SDL_max(hi, props3_hash01(99, k));
    }
    CHECK(lo >= 0.0f && lo < 0.05f && hi <= 1.0f && hi > 0.95f);
}

int main(void)
{
    printf("test_props3d\n");
    test_hash();
    test_trees();
    test_small_plants_and_rocks();
    test_built_things();
    test_door_and_lamp();
    test_rigs();
    test_rig_limbs();
    return test_finish();
}
