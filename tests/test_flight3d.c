/* =============================================================================
 * tests/test_flight3d.c: the flight assist and the autopilot (render3d/flight3d.h)
 *
 * A craft is flown step by step at 60 steps a second with the engine's
 * default handling (flight3_tune_default) and its speeds, drift, turn rates
 * and attitude are checked as numbers: the assist reaches and holds the
 * speed the stick asks for and kills a slide; without it a drift stays;
 * the brake stops relative to a moving frame; boosting goes faster; the
 * turning eases in and reaches its full rate; auto-level brings the top
 * round without moving the nose; a craft matched to a spinning ring rides
 * with it, nose and all, and holds still in space once the match has faded
 * as it leaves; the autopilot gets from 500 m away,
 * facing away, to a still and to a moving target and stops beside it; the
 * attitude stays of length 1; the same steps give the same bytes. The way
 * round: a box between the craft and its target blocks the straight way, a
 * detour is found clear both ways, and the autopilot flown by detours gets
 * round the box to the target without touching it.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/sdf3d.h"
#include "render3d/flight3d.h"

static const float DT = 1.0f / 60.0f;
static const Vec3 NO_UP = { 0.0f, 0.0f, 0.0f };
static const Vec3 ZERO = { 0.0f, 0.0f, 0.0f };   /* the origin, or no velocity */

/* 'n' steps with the same sticks. */
static void fly(Flight3 *f, const Flight3Input *in, const Flight3Tune *t, Vec3 up, const Flight3Frame *frame, int n)
{
    for (int i = 0; i < n; i++) flight3_update(f, in, t, up, frame, DT);
}

static bool unit_q(Quat q)
{
    return SDL_fabsf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w - 1.0f) < 1e-4f;
}

static float angle_between(Vec3 a, Vec3 b)
{
    return SDL_acosf(clampf(vec3_dot(vec3_normalise(a, a), vec3_normalise(b, b)), -1.0f, 1.0f));
}

static void test_assist_on(void)
{
    const Flight3Tune t = flight3_tune_default();
    Flight3 f;
    flight3_init(&f, ZERO, quat_identity());
    CHECK(f.assist == FLIGHT3_ASSIST_ON && unit_q(f.q));
    const Flight3Input ahead = { .forward = 1.0f };
    fly(&f, &ahead, &t, NO_UP, NULL, 60);   /* 1 s at 30 m/s^2: 30 m/s, not yet 60 */
    CHECK(SDL_fabsf(flight3_speed(&f, NULL) - t.thrust) < 0.5f);
    fly(&f, &ahead, &t, NO_UP, NULL, 600);
    CHECK(SDL_fabsf(f.vel.z - t.max_speed) < 0.01f && SDL_fabsf(f.vel.x) < 0.01f);   /* held, not passed */
    /* A slide (as after a turn): killed, the forward speed still held. */
    f.vel = vec3(25.0f, -10.0f, t.max_speed);
    fly(&f, &ahead, &t, NO_UP, NULL, 180);   /* 3 s at 15 m/s^2 is plenty for 25 m/s */
    CHECK(SDL_fabsf(f.vel.x) < 0.01f && SDL_fabsf(f.vel.y) < 0.01f && SDL_fabsf(f.vel.z - t.max_speed) < 0.01f);
    /* Boost: faster, up to boost_speed; letting go of everything stops the craft. */
    const Flight3Input boost = { .boost = true };
    fly(&f, &boost, &t, NO_UP, NULL, 300);
    CHECK(SDL_fabsf(f.vel.z - t.boost_speed) < 0.01f && t.boost_speed > t.max_speed);
    const Flight3Input none = { 0 };
    fly(&f, &none, &t, NO_UP, NULL, 300);
    CHECK(flight3_speed(&f, NULL) < 0.01f);
    /* The side stick: a share of strafe_speed along the right wing. */
    const Flight3Input side = { .right = 0.5f };
    fly(&f, &side, &t, NO_UP, NULL, 120);
    CHECK(SDL_fabsf(f.vel.x - 0.5f * t.strafe_speed) < 0.01f);
}

static void test_assist_off_and_brake(void)
{
    const Flight3Tune t = flight3_tune_default();
    Flight3 f;
    flight3_init(&f, ZERO, quat_identity());
    f.assist = FLIGHT3_ASSIST_OFF;
    f.vel = vec3(12.0f, 0.0f, 5.0f);
    const Flight3Input none = { 0 };
    fly(&f, &none, &t, NO_UP, NULL, 300);
    CHECK(f.vel.x == 12.0f && f.vel.z == 5.0f);   /* nothing damps */
    const Flight3Input ahead = { .forward = 1.0f };
    fly(&f, &ahead, &t, NO_UP, NULL, 600);   /* 10 s at 30 m/s^2: past max_speed, unheld */
    CHECK(f.vel.z > 5.0f + 9.9f * t.thrust && f.vel.x == 12.0f);
    /* The brake, relative to a frame moving at 'port': the craft matches it. */
    const Flight3Frame port = { .vel = { 3.0f, -1.0f, 4.0f }, .weight = 1.0f };
    const Flight3Input brake = { .brake = true, .forward = 1.0f };
    fly(&f, &brake, &t, NO_UP, &port, 900);
    CHECK(flight3_speed(&f, &port) < 0.01f);
    /* Assist on with a frame: hands off holds still in it, forward is relative to it. */
    f.assist = FLIGHT3_ASSIST_ON;
    fly(&f, &none, &t, NO_UP, &port, 60);
    CHECK(flight3_speed(&f, &port) < 0.01f);
    fly(&f, &ahead, &t, NO_UP, &port, 600);
    CHECK(SDL_fabsf(vec3_dot(vec3_sub(f.vel, port.vel), flight3_basis(&f).forward) - t.max_speed) < 0.01f);
}

static void test_turning(void)
{
    const Flight3Tune t = flight3_tune_default();
    Flight3 f;
    flight3_init(&f, ZERO, quat_identity());
    const Flight3Input right = { .yaw = 1.0f };
    flight3_update(&f, &right, &t, NO_UP, NULL, DT);
    CHECK(f.turn.x > 0.0f && f.turn.x < 0.2f * t.turn_rate);   /* eased: not at once */
    fly(&f, &right, &t, NO_UP, NULL, 120);
    CHECK(SDL_fabsf(f.turn.x - t.turn_rate) < 0.01f * t.turn_rate);
    CHECK(flight3_basis(&f).forward.x > 0.0f);   /* yaw > 0 turns right: towards east */
    /* A long tumble on all three axes: the attitude stays of length 1. */
    const Flight3Input tumble = { .yaw = 0.7f, .pitch = -1.0f, .roll = 0.9f };
    bool unit = true;
    for (int i = 0; i < 3600; i++) {
        flight3_update(&f, &tumble, &t, NO_UP, NULL, DT);
        unit = unit && unit_q(f.q);
    }
    CHECK(unit);
    /* Pitch > 0 drops the nose; roll > 0 drops the right wing. */
    Flight3 g;
    flight3_init(&g, ZERO, quat_identity());
    const Flight3Input down = { .pitch = 1.0f, .roll = 1.0f };
    fly(&g, &down, &t, NO_UP, NULL, 20);
    CHECK(flight3_basis(&g).forward.y < 0.0f && flight3_basis(&g).right.y < 0.0f);
}

static void test_auto_level(void)
{
    const Flight3Tune t = flight3_tune_default();
    const Vec3 up = vec3(0.0f, 1.0f, 0.0f);
    /* Nose a little up and to the east, banked 100 degrees. */
    Flight3 f;
    flight3_init(&f, ZERO, quat_from_yaw_pitch_roll(0.8f, -0.3f, 1.75f));
    const Vec3 nose = flight3_basis(&f).forward;
    const Flight3Input none = { 0 };
    fly(&f, &none, &t, up, NULL, 240);   /* 4 s at 1.5 a second */
    const Basis3 b = flight3_basis(&f);
    const Vec3 want = vec3_sub(up, vec3_scale(b.forward, vec3_dot(up, b.forward)));
    CHECK(angle_between(b.up, want) < 3.0f * SDL_PI_F / 180.0f);
    CHECK(angle_between(b.forward, nose) < 0.5f * SDL_PI_F / 180.0f);
    /* Upside down: rolls the whole way over. */
    flight3_init(&f, ZERO, quat_from_yaw_pitch_roll(0.0f, 0.0f, 3.0f));
    fly(&f, &none, &t, up, NULL, 360);
    CHECK(flight3_basis(&f).up.y > 0.99f);
    /* Not while rolling, nor with the assist off, nor with no 'up'. */
    flight3_init(&f, ZERO, quat_from_yaw_pitch_roll(0.0f, 0.0f, 1.0f));
    f.assist = FLIGHT3_ASSIST_OFF;
    fly(&f, &none, &t, up, NULL, 120);
    CHECK(SDL_fabsf(flight3_basis(&f).up.y - SDL_cosf(1.0f)) < 1e-4f);
    f.assist = FLIGHT3_ASSIST_ON;
    fly(&f, &none, &t, NO_UP, NULL, 120);
    CHECK(SDL_fabsf(flight3_basis(&f).up.y - SDL_cosf(1.0f)) < 1e-4f);
}

/* Flies the autopilot to a target starting at 'start' moving at 'tv' for
 * at most 'steps'; true when it ends within 'arrive' and nearly still
 * relative to it, held there for a second. */
static bool autopilot_arrives(Vec3 start, Vec3 tv, float arrive, int steps)
{
    const Flight3Tune t = flight3_tune_default();
    Flight3 f;
    flight3_init(&f, ZERO, quat_from_yaw_pitch_roll(SDL_PI_F, 0.0f, 0.0f));   /* facing away (south) */
    const Flight3Frame frame = { .vel = tv, .weight = 1.0f };   /* the target moves with it */
    Vec3 target = start;
    int held = 0;
    for (int i = 0; i < steps && held < 60; i++) {
        Flight3Input in;
        const bool there = flight3_autopilot(&f, &t, target, &frame, arrive, &in);
        flight3_update(&f, &in, &t, vec3(0.0f, 1.0f, 0.0f), &frame, DT);
        target = vec3_add(target, vec3_scale(tv, DT));
        const bool still = flight3_speed(&f, &frame) < 0.5f;
        held = (there && still && vec3_length(vec3_sub(target, f.pos)) <= arrive) ? held + 1 : 0;
    }
    return held >= 60;
}

static void test_autopilot(void)
{
    const int minute = 60 * 60;
    CHECK(autopilot_arrives(vec3(30.0f, 40.0f, 497.0f), ZERO, 10.0f, minute));   /* 500 m ahead of where it starts facing */
    CHECK(autopilot_arrives(vec3(-300.0f, -100.0f, -380.0f), ZERO, 10.0f, minute));
    CHECK(autopilot_arrives(vec3(0.0f, 0.0f, 500.0f), vec3(3.0f, 1.0f, -2.0f), 10.0f, minute));   /* moving */
    CHECK(autopilot_arrives(vec3(400.0f, 0.0f, 300.0f), vec3(-4.0f, 0.0f, 0.0f), 10.0f, minute));
}

/* A ring 280 m out spinning once in 45 s about z through the origin: its
 * rim at about 39 m/s, about 5.5 m/s^2 towards the axis, well inside the
 * default strafe (15 m/s^2). Matched, hands off, the craft rides with it. */
static void test_spinning_frame(void)
{
    const Flight3Tune t = flight3_tune_default();
    const float w = 2.0f * SDL_PI_F / 45.0f;
    const Flight3Frame ring = { .spin = { 0.0f, 0.0f, w }, .weight = 1.0f };
    const Vec3 start = vec3(280.0f, 0.0f, 0.0f);
    Flight3 f;
    flight3_init(&f, start, quat_identity());
    f.vel = flight3_frame_velocity(&ring, start);
    const Vec3 nose = flight3_basis(&f).forward;
    const Flight3Input none = { 0 };
    float worst = 0.0f;
    for (int i = 1; i <= 20 * 60; i++) {
        flight3_update(&f, &none, &t, NO_UP, &ring, DT);
        const Quat turned = quat_from_axis_angle(ring.spin, w * DT * (float)i);   /* the ring's turn so far */
        worst = SDL_max(worst, vec3_length(vec3_sub(f.pos, quat_rotate(turned, start))));
    }
    CHECK(worst < 3.0f);   /* within a few metres of the point riding with the ring */
    const Quat turned = quat_from_axis_angle(ring.spin, w * 20.0f);
    CHECK(angle_between(flight3_basis(&f).forward, quat_rotate(turned, nose)) < 1.0f * SDL_PI_F / 180.0f);
    CHECK(flight3_speed(&f, &ring) < 0.1f && unit_q(f.q));
    /* Leaving: the match fades with the distance from the rim (1 within
     * 20 m, 0 by 200 m) while the craft flies away along +z; at the end it
     * holds still in the inertial frame. */
    const Flight3Input climb = { .forward = 1.0f };   /* the nose is along the spin's axis: the ring never turns it */
    Flight3Frame fading = ring;
    for (int i = 0; i < 30 * 60; i++) {
        const float rim = SDL_fabsf(SDL_sqrtf(f.pos.x * f.pos.x + f.pos.y * f.pos.y) - 280.0f) + SDL_fabsf(f.pos.z);
        fading.weight = flight3_frame_weight(rim, 20.0f, 200.0f);
        const Flight3Input *in = rim < 250.0f ? &climb : &none;   /* out along z, then let go */
        flight3_update(&f, in, &t, NO_UP, &fading, DT);
    }
    CHECK(fading.weight == 0.0f && flight3_speed(&f, NULL) < 0.01f);
}

static void test_hud_helpers(void)
{
    Flight3 f;
    flight3_init(&f, ZERO, quat_identity());
    f.vel = vec3(0.0f, 0.0f, 10.0f);
    const Flight3Frame five = { .vel = { 0.0f, 0.0f, 5.0f }, .weight = 1.0f };
    const Flight3Frame ten = { .vel = { 0.0f, 0.0f, 10.0f }, .weight = 1.0f };
    const Flight3Frame half = { .vel = { 0.0f, 0.0f, 8.0f }, .weight = 0.5f };
    CHECK(SDL_fabsf(flight3_closing_time(&f, vec3(0.0f, 0.0f, 100.0f), NULL) - 10.0f) < 1e-4f);
    CHECK(SDL_fabsf(flight3_closing_time(&f, vec3(0.0f, 0.0f, 100.0f), &five) - 20.0f) < 1e-3f);
    CHECK(flight3_closing_time(&f, vec3(0.0f, 0.0f, -100.0f), NULL) < 0.0f);   /* moving away */
    CHECK(flight3_closing_time(&f, vec3(0.0f, 0.0f, 100.0f), &ten) < 0.0f);    /* not closing */
    CHECK(SDL_fabsf(flight3_speed(&f, &half) - 6.0f) < 1e-5f);
    /* The frame's velocity: vel + spin x offset, times the weight; the weight's fade. */
    const Flight3Frame spin = { .spin = { 0.0f, 0.5f, 0.0f }, .weight = 1.0f };
    const Vec3 v = flight3_frame_velocity(&spin, vec3(0.0f, 0.0f, 10.0f));
    CHECK(SDL_fabsf(v.x - 5.0f) < 1e-5f && v.y == 0.0f && SDL_fabsf(v.z) < 1e-5f);   /* north turns towards east */
    CHECK(flight3_frame_velocity(NULL, vec3(1.0f, 2.0f, 3.0f)).x == 0.0f);
    CHECK(flight3_frame_weight(5.0f, 10.0f, 50.0f) == 1.0f && flight3_frame_weight(50.0f, 10.0f, 50.0f) == 0.0f);
    CHECK(SDL_fabsf(flight3_frame_weight(30.0f, 10.0f, 50.0f) - 0.5f) < 1e-6f);
    CHECK(flight3_frame_weight(20.0f, 10.0f, 50.0f) > flight3_frame_weight(21.0f, 10.0f, 50.0f));
    CHECK(flight3_frame_weight(20.0f, 30.0f, 10.0f) == 1.0f && flight3_frame_weight(40.0f, 30.0f, 30.0f) == 0.0f);
}

/* A box 100 m across at the origin between (0, 0, -200) and (0, 0, 200). */
static void test_way_round(void)
{
    const Sdf3Shape box = sdf3_box(ZERO, vec3(1.0f, 0.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f), vec3(50.0f, 50.0f, 50.0f));
    const Sdf3List list = { &box, 1 };
    const Flight3Way way = { .distance = sdf3_list_distance, .user = &list, .clearance = 10.0f, .start_free = 0.0f,
                             .samples = 64 };
    const Vec3 from = vec3(0.0f, 0.0f, -200.0f), to = vec3(0.0f, 0.0f, 200.0f);
    CHECK(!flight3_way_clear(&way, from, to));
    CHECK(flight3_way_clear(&way, from, vec3(0.0f, 100.0f, -200.0f)));
    const Flight3Way nothing = { 0 };
    CHECK(flight3_way_clear(&nothing, from, to));   /* no solids: every way is clear */
    /* A detour: clear both ways, and the shortest of the candidates that are. */
    Vec3 c[FLIGHT3_DETOUR_CANDIDATES];
    const int n = flight3_detour_candidates(from, to, vec3(-50.0f, -50.0f, -50.0f), vec3(50.0f, 50.0f, 50.0f), 60.0f, c);
    CHECK(n == FLIGHT3_DETOUR_CANDIDATES);
    Vec3 via;
    CHECK(flight3_detour(&way, from, to, c, n, 40.0f, &via));
    CHECK(flight3_way_clear(&way, from, via) && flight3_way_clear(&way, via, to));
    CHECK(SDL_fabsf(via.z) < 1e-3f && SDL_fabsf(SDL_fabsf(via.x) + SDL_fabsf(via.y) - 110.0f) < 1e-3f);   /* beside the box, at the middle */
    /* No candidate clear: straight out from the nearest face, by 'step_out'. */
    const Vec3 near = vec3(0.0f, 0.0f, -60.0f);
    CHECK(!flight3_detour(&way, near, to, c, 0, 40.0f, &via));
    CHECK(vec3_length(vec3_sub(via, vec3(0.0f, 0.0f, -100.0f))) < 1e-3f);
    /* Flown: straight when clear, else by a detour, looking again at each one. */
    const Flight3Tune t = flight3_tune_default();
    Flight3 f;
    flight3_init(&f, from, quat_identity());   /* facing the box */
    bool detour = false, arrived = false;
    Vec3 goal = to;
    float nearest = SDF3_FAR;
    for (int i = 0; i < 90 * 60 && !arrived; i++) {
        if (!detour && !flight3_way_clear(&way, f.pos, to)) {
            const int k = flight3_detour_candidates(f.pos, to, vec3(-50.0f, -50.0f, -50.0f), vec3(50.0f, 50.0f, 50.0f),
                                                    60.0f, c);
            (void)flight3_detour(&way, f.pos, to, c, k, 40.0f, &goal);
            detour = true;
        }
        Flight3Input in;
        const Flight3Frame still = flight3_frame_still();
        if (flight3_autopilot(&f, &t, detour ? goal : to, &still, 10.0f, &in)) {
            if (detour) detour = false;
            else arrived = true;
        }
        flight3_update(&f, &in, &t, vec3(0.0f, 1.0f, 0.0f), &still, DT);
        nearest = SDL_min(nearest, sdf3_hit(&box, f.pos).dist);
    }
    CHECK(arrived && nearest > 0.0f);
    const Flight3Frame still = flight3_frame_still();
    CHECK(still.weight == 0.0f && flight3_frame_velocity(&still, vec3(5.0f, 0.0f, 0.0f)).x == 0.0f);
}

static void test_deterministic(void)
{
    const Flight3Tune t = flight3_tune_default();
    Flight3 a, b;
    flight3_init(&a, vec3(1.0f, 2.0f, 3.0f), quat_identity());
    flight3_init(&b, vec3(1.0f, 2.0f, 3.0f), quat_identity());
    for (int i = 0; i < 600; i++) {
        Flight3Input in;
        (void)flight3_autopilot(&a, &t, vec3(200.0f, 50.0f, -100.0f), NULL, 10.0f, &in);
        flight3_update(&a, &in, &t, vec3(0.0f, 1.0f, 0.0f), NULL, DT);
        (void)flight3_autopilot(&b, &t, vec3(200.0f, 50.0f, -100.0f), NULL, 10.0f, &in);
        flight3_update(&b, &in, &t, vec3(0.0f, 1.0f, 0.0f), NULL, DT);
    }
    CHECK(same_bytes(&a, &b, sizeof a));
    /* Between steps: the ends are the last step's and this one's. */
    CHECK(vec3_length(vec3_sub(flight3_pos_at(&a, 0.0f), a.prev_pos)) < 1e-4f);
    CHECK(vec3_length(vec3_sub(flight3_pos_at(&a, 1.0f), a.pos)) < 1e-4f);
}

int main(void)
{
    printf("test_flight3d\n");
    test_assist_on();
    test_assist_off_and_brake();
    test_turning();
    test_auto_level();
    test_autopilot();
    test_spinning_frame();
    test_hud_helpers();
    test_way_round();
    test_deterministic();
    return test_finish();
}
