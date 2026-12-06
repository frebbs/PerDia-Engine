/* =============================================================================
 * tests/test_rig3d.c: the camera rigs (render3d/rig3d.h), with no window
 *
 * Each kind's pose for a known subject; the looks' limits and the yaw's
 * wrap; the third person's lag (on the boom at any steady speed, the same
 * motion at 60 and 120 ticks a second, settled after a turn); the blend
 * between kinds (no jump, and exactly the new rig at its end); the same
 * inputs giving the same bytes; a subject a billion metres out; a rig
 * sized for subjects of a metre, 26 metres and a kilometre (rig3_fit).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/dvec3.h"
#include "render3d/orient3d.h"
#include "render3d/rig3d.h"

static bool near3(Vec3 a, Vec3 b, float within)
{
    return vec3_length(vec3_sub(a, b)) <= within;
}

static bool dnear(DVec3 a, DVec3 b, double within)
{
    return dvec3_distance(a, b) <= within;
}

static bool basis_near(const Basis3 *a, const Basis3 *b, float within)
{
    return near3(a->right, b->right, within) && near3(a->up, b->up, within) && near3(a->forward, b->forward, within);
}

/* A basis is right-handed and of length 1 each way. */
static bool orthonormal(const Basis3 *b)
{
    return SDL_fabsf(vec3_length(b->forward) - 1.0f) < 1e-4f && SDL_fabsf(vec3_length(b->up) - 1.0f) < 1e-4f
        && SDL_fabsf(vec3_dot(b->up, b->forward)) < 1e-4f && near3(b->right, vec3_cross(b->up, b->forward), 1e-4f);
}

/* quat_from_basis is quat_to_basis read backwards, for turns of every size. */
static void test_quat_from_basis(void)
{
    for (int i = 0; i < 200; i++) {
        const Basis3 b = basis3_from_yaw_pitch_roll((float)i * 0.37f, (float)i * 0.23f - 3.0f, (float)i * 0.71f);
        const Quat q = quat_from_basis(&b);
        const Basis3 back = quat_to_basis(q);
        CHECK(basis_near(&b, &back, 2e-5f));
        CHECK(SDL_fabsf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w - 1.0f) < 1e-5f);
    }
    const Basis3 id = basis3_identity();
    const Quat q = quat_from_basis(&id);
    CHECK(q.w == 1.0f && q.x == 0.0f && q.y == 0.0f && q.z == 0.0f);
}

/* FIRST: the eye at an offset in the subject's frame; the look turns from
 * the subject's facing and stops at its limits. */
static void test_first(void)
{
    Rig3 r;
    rig3_init(&r, RIG3_FIRST);
    r.p.first_offset = vec3(0.0f, 1.0f, 2.0f);   /* 1 up, 2 forward */
    const Basis3 east = basis3_from_yaw_pitch_roll(SDL_PI_F * 0.5f, 0.0f, 0.0f);   /* facing east */
    const Rig3Subject s = rig3_subject(dvec3(10.0, 2.0, 5.0), &east);
    rig3_place(&r, &s);
    CHECK(dnear(rig3_eye_at(&r, 1.0f), dvec3(12.0, 3.0, 5.0), 1e-5));
    CHECK(dnear(rig3_eye_at(&r, 0.0f), dvec3(12.0, 3.0, 5.0), 1e-5));   /* placed: nothing to blend from */
    Basis3 b = rig3_basis_at(&r, 1.0f);
    CHECK(basis_near(&b, &east, 1e-5f));
    /* The look: 0.5 to the right of the subject's facing, 0.2 down. */
    rig3_update(&r, &s, &(Rig3Input){ .yaw = 0.5f, .pitch = 0.2f }, 1.0f / 60.0f);
    b = rig3_basis_at(&r, 1.0f);
    const Basis3 want = basis3_from_yaw_pitch_roll(SDL_PI_F * 0.5f + 0.5f, 0.2f, 0.0f);
    CHECK(basis_near(&b, &want, 1e-5f) && orthonormal(&b));
    CHECK(dnear(rig3_eye_at(&r, 1.0f), dvec3(12.0, 3.0, 5.0), 1e-5));   /* looking round does not move the eye */
    /* The limits: the pitch stops; a narrowed yaw stops too. */
    rig3_update(&r, &s, &(Rig3Input){ .pitch = 9.0f }, 1.0f / 60.0f);
    CHECK(r.look[RIG3_FIRST].pitch == 1.5f);
    r.p.limit[RIG3_FIRST].yaw_limit = 1.0f;
    rig3_update(&r, &s, &(Rig3Input){ .yaw = 4.0f }, 1.0f / 60.0f);
    CHECK(r.look[RIG3_FIRST].yaw == 1.0f);
    /* A rolled subject: the eye's offset and the look ride its own axes. */
    const Basis3 rolled = basis3_from_yaw_pitch_roll(0.0f, 0.0f, SDL_PI_F * 0.5f);   /* right wing down: its up points west */
    const Rig3Subject t = rig3_subject(dvec3(0.0, 0.0, 0.0), &rolled);
    rig3_set_look(&r, RIG3_FIRST, 0.0f, 0.0f, 0.0);
    rig3_place(&r, &t);
    CHECK(dnear(rig3_eye_at(&r, 1.0f), dvec3_add(dvec3_from_vec3(rolled.up), dvec3(0.0, 0.0, 2.0)), 1e-5));
    b = rig3_basis_at(&r, 1.0f);
    CHECK(basis_near(&b, &rolled, 1e-5f));
}

/* THIRD, ORBIT and TOP placed: pure geometry. */
static void test_poses(void)
{
    const Basis3 id = basis3_identity();
    const DVec3 at = dvec3(100.0, 20.0, -50.0);
    const Rig3Subject s = rig3_subject(at, &id);
    Rig3 r;
    /* THIRD: 12 behind along a boom raised 0.25, about a point 1.5 up. */
    rig3_init(&r, RIG3_THIRD);
    rig3_place(&r, &s);
    const double c = SDL_cos(0.25), si = SDL_sin(0.25);
    CHECK(dnear(rig3_eye_at(&r, 1.0f), dvec3_add(at, dvec3(0.0, 1.5 + 12.0 * si, -12.0 * c)), 1e-4));
    Basis3 b = rig3_basis_at(&r, 1.0f);
    CHECK(near3(b.forward, vec3(0.0f, -(float)si, (float)c), 1e-5f) && orthonormal(&b));
    /* The wheel: a notch closer is 0.85 of the boom; it stops at its least. */
    rig3_update(&r, &s, &(Rig3Input){ .zoom = 1.0f }, 0.0f);
    CHECK(SDL_fabs(r.look[RIG3_THIRD].dist - 12.0 * 0.85) < 1e-6);
    rig3_update(&r, &s, &(Rig3Input){ .zoom = 100.0f }, 0.0f);
    CHECK(r.look[RIG3_THIRD].dist == 2.0);
    /* Something in the way: the boom is no longer than what is clear. */
    rig3_set_look(&r, RIG3_THIRD, 0.0f, 0.0f, 12.0);
    rig3_set_boom_clear(&r, 4.0);
    rig3_place(&r, &s);
    CHECK(dnear(rig3_eye_at(&r, 1.0f), dvec3_add(at, dvec3(0.0, 1.5, -4.0)), 1e-5));
    rig3_set_boom_clear(&r, 0.0);
    rig3_place(&r, &s);
    CHECK(dnear(rig3_eye_at(&r, 1.0f), dvec3_add(at, dvec3(0.0, 1.5, -12.0)), 1e-5));

    /* ORBIT: the eye at a latitude and longitude, looking at the target. */
    rig3_init(&r, RIG3_ORBIT);
    rig3_orbit_set(&r, 0.5f, 1.0f, 50.0);
    rig3_place(&r, &s);
    const DVec3 out = dvec3(SDL_cos(0.5) * SDL_sin(1.0), SDL_sin(0.5), SDL_cos(0.5) * SDL_cos(1.0));
    CHECK(dnear(rig3_eye_at(&r, 1.0f), dvec3_add(at, dvec3_scale(out, 50.0)), 1e-4));
    b = rig3_basis_at(&r, 1.0f);
    CHECK(near3(b.forward, dvec3_to_vec3(dvec3_scale(out, -1.0)), 1e-5f) && orthonormal(&b));
    CHECK(SDL_fabsf(b.right.y) < 1e-5f);   /* the horizon level: no roll */
    /* The wheel changes the height above the target's radius. */
    r.p.orbit_radius = 40.0;
    rig3_update(&r, &s, &(Rig3Input){ .zoom = 2.0f }, 0.0f);
    CHECK(SDL_fabs(r.look[RIG3_ORBIT].dist - (40.0 + 10.0 * 0.85 * 0.85)) < 1e-6);
    /* The latitude stops short of the pole; the picture is still upright there. */
    rig3_update(&r, &s, &(Rig3Input){ .pitch = 7.0f }, 0.0f);
    CHECK(r.look[RIG3_ORBIT].pitch == 1.5f);
    b = rig3_basis_at(&r, 1.0f);
    CHECK(orthonormal(&b) && SDL_fabsf(b.right.y) < 1e-5f && b.up.y > 0.0f);

    /* TOP: straight down from 60 up, north at the top, east on the right. */
    rig3_init(&r, RIG3_TOP);
    const Basis3 east = basis3_from_yaw_pitch_roll(SDL_PI_F * 0.5f, 0.0f, 0.0f);
    const Rig3Subject e = rig3_subject(at, &east);
    rig3_place(&r, &e);
    CHECK(dnear(rig3_eye_at(&r, 1.0f), dvec3_add(at, dvec3(0.0, 60.0, 0.0)), 1e-5));
    b = rig3_basis_at(&r, 1.0f);
    CHECK(near3(b.forward, vec3(0.0f, -1.0f, 0.0f), 1e-5f) && near3(b.up, vec3(0.0f, 0.0f, 1.0f), 1e-5f)
          && near3(b.right, vec3(1.0f, 0.0f, 0.0f), 1e-5f));
    /* Heading up: the subject faces east, so east is at the top. */
    r.p.top_heading_up = 1;
    rig3_place(&r, &e);
    b = rig3_basis_at(&r, 1.0f);
    CHECK(near3(b.up, vec3(1.0f, 0.0f, 0.0f), 1e-5f) && near3(b.right, vec3(0.0f, 0.0f, -1.0f), 1e-5f) && orthonormal(&b));
    /* Round a planet: the frame's up is "away from the centre", wherever that points. */
    Rig3Subject p = rig3_subject(at, &id);
    p.frame = basis3_from_yaw_pitch_roll(0.0f, SDL_PI_F * 0.5f, 0.0f);   /* up = north, forward = down */
    r.p.top_heading_up = 0;
    rig3_place(&r, &p);
    CHECK(dnear(rig3_eye_at(&r, 1.0f), dvec3_add(at, dvec3(0.0, 0.0, 60.0)), 1e-4));

    /* The yaw and pitch a View3 takes. */
    float yaw = 0.0f, pitch = 0.0f;
    const Basis3 look = basis3_from_yaw_pitch_roll(1.2f, 0.4f, 0.0f);
    rig3_yaw_pitch(&look, &yaw, &pitch);
    CHECK(SDL_fabsf(yaw - 1.2f) < 1e-5f && SDL_fabsf(pitch - 0.4f) < 1e-5f);
}

/* The yaw wraps and the camera does not notice: turning on and on, the
 * stored angle stays within half a turn and the view never jumps. */
static void test_wrap(void)
{
    const Basis3 id = basis3_identity();
    const Rig3Subject s = rig3_subject(dvec3(0.0, 0.0, 0.0), &id);
    for (int kind = 0; kind < RIG3_KINDS; kind++) {
        Rig3 r;
        rig3_init(&r, (Rig3Kind)kind);
        rig3_place(&r, &s);
        r.p.third_rate = 0.0f;   /* no lag: this test is about the angle alone */
        Basis3 before = rig3_basis_at(&r, 1.0f);
        for (int i = 0; i < 400; i++) {
            rig3_update(&r, &s, &(Rig3Input){ .yaw = 0.05f, .pitch = (i % 40) < 20 ? 0.03f : -0.03f }, 1.0f / 60.0f);
            const Basis3 now = rig3_basis_at(&r, 1.0f), mid = rig3_basis_at(&r, 0.5f);
            CHECK(SDL_fabsf(r.look[kind].yaw) <= 3.1416f);
            CHECK(orthonormal(&now) && orthonormal(&mid));
            CHECK(vec3_dot(now.forward, before.forward) > 0.99f && vec3_dot(now.up, before.up) > 0.99f);
            CHECK(vec3_dot(mid.up, now.up) > 0.999f);   /* drawn between two ticks: between them, not the long way round */
            before = now;
        }
    }
}

/* The subject of the lag tests at time 't': it weaves and turns for two
 * seconds, then flies straight and steady. A function of the time alone,
 * so 60 and 120 ticks a second see the same flight. */
static Rig3Subject weaving(double t)
{
    const double u = SDL_min(t, 2.0);
    DVec3 pos = dvec3(5.0 * SDL_sin(u), 0.5 * SDL_sin(2.0 * u), 10.0 * u);
    if (t > 2.0) pos = dvec3_add(pos, dvec3_scale(dvec3(5.0 * SDL_cos(2.0), SDL_cos(4.0), 10.0), t - 2.0));
    const Basis3 b = basis3_from_yaw_pitch_roll((float)(0.9 * SDL_sin(1.5 * u)), 0.0f, (float)(0.4 * SDL_sin(u)));
    return rig3_subject(pos, &b);
}

/* A THIRD rig flown along 'weaving' for 'seconds' at 'hz' ticks a second,
 * the look swung on the way. */
static Rig3 fly_weaving(int hz, double seconds)
{
    Rig3 r;
    rig3_init(&r, RIG3_THIRD);
    Rig3Subject s = weaving(0.0);
    rig3_place(&r, &s);
    const int ticks = (int)(seconds * (double)hz + 0.5);
    for (int i = 1; i <= ticks; i++) {
        const double t = (double)i / (double)hz;
        s = weaving(t);
        const Rig3Input in = { .yaw = i <= hz ? 0.6f / (float)hz : 0.0f };   /* 0.6 radians over the first second, at either rate */
        rig3_update(&r, &s, &in, 1.0f / (float)hz);
    }
    return r;
}

static void test_third_lag(void)
{
    /* A steady flight at any speed: the camera is on its boom, no lag (the
     * subject's own travel is followed at once; only a swing is eased). */
    const Basis3 id = basis3_identity();
    Rig3 r;
    rig3_init(&r, RIG3_THIRD);
    Rig3Subject s = rig3_subject(dvec3(0.0, 0.0, 0.0), &id);
    rig3_place(&r, &s);
    const DVec3 boom = dvec3_sub(rig3_eye_at(&r, 1.0f), s.pos);
    for (int i = 1; i <= 120; i++) {
        s.pos = dvec3(3000.0 * (double)i / 60.0, 0.0, -700.0 * (double)i / 60.0);
        rig3_update(&r, &s, NULL, 1.0f / 60.0f);
        CHECK(dnear(dvec3_sub(rig3_eye_at(&r, 1.0f), s.pos), boom, 1e-6));
    }
    /* A sudden quarter turn of the subject: the eye does not jump, it
     * swings round, never overshoots, and settles on the new boom. */
    const Basis3 east = basis3_from_yaw_pitch_roll(SDL_PI_F * 0.5f, 0.0f, 0.0f);
    s.basis = east;
    s.pos = dvec3(0.0, 0.0, 0.0);
    const Rig3Subject north = rig3_subject(s.pos, &id);
    rig3_place(&r, &north);
    const Basis3 placed = rig3_basis_at(&r, 1.0f);
    DVec3 before = rig3_eye_at(&r, 1.0f);
    Rig3 settled;
    rig3_init(&settled, RIG3_THIRD);
    rig3_place(&settled, &s);
    const DVec3 want = rig3_eye_at(&settled, 1.0f);
    double gap = dvec3_distance(before, want);
    CHECK(gap > 10.0);
    for (int i = 0; i < 180; i++) {
        rig3_update(&r, &s, NULL, 1.0f / 60.0f);
        const DVec3 eye = rig3_eye_at(&r, 1.0f);
        const double now = dvec3_distance(eye, want);
        CHECK(dvec3_distance(eye, before) < 1.2);   /* 17 units to go, at most a little over one a tick */
        CHECK(now <= gap + 1e-9);                    /* always closing: critically damped, no overshoot */
        if (i == 0) {
            const Basis3 first = rig3_basis_at(&r, 1.0f);
            CHECK(vec3_dot(first.forward, placed.forward) > 0.97f);   /* the turn eases too */
        }
        before = eye;
        gap = now;
    }
    CHECK(gap < 1e-3);
    const Basis3 a = rig3_basis_at(&r, 1.0f), b = rig3_basis_at(&settled, 1.0f);
    CHECK(basis_near(&a, &b, 1e-3f));
    /* No lag asked: rigid on the boom. */
    r.p.third_rate = 0.0f;
    s.basis = id;
    rig3_update(&r, &s, NULL, 1.0f / 60.0f);
    CHECK(dnear(rig3_eye_at(&r, 1.0f), dvec3_add(s.pos, boom), 1e-5));
}

/* The same flight at 60 and at 120 ticks a second: the same camera, in the
 * middle of the weaving and after it has settled. */
static void test_third_tick_rate(void)
{
    const double times[3] = { 1.0, 2.0, 6.0 };
    for (int k = 0; k < 3; k++) {
        const Rig3 slow = fly_weaving(60, times[k]), fast = fly_weaving(120, times[k]);
        const Basis3 a = rig3_basis_at(&slow, 1.0f), b = rig3_basis_at(&fast, 1.0f);
        /* A 12 unit boom: within 5 mm of each other while the subject weaves
         * (the two rates sample the weave at different moments), 1 mm once
         * settled. The turn is eased a share a tick: a little looser. */
        const double within = k < 2 ? 5e-3 : 1e-3;
        CHECK(dnear(rig3_eye_at(&slow, 1.0f), rig3_eye_at(&fast, 1.0f), within));
        CHECK(basis_near(&a, &b, k < 2 ? 0.01f : 1e-4f));
    }
    /* Settled means on the boom's end, moving with the subject. */
    const Rig3 r = fly_weaving(60, 6.0);
    const Rig3Subject s = weaving(6.0);
    Rig3 still;
    rig3_init(&still, RIG3_THIRD);
    rig3_set_look(&still, RIG3_THIRD, r.look[RIG3_THIRD].yaw, r.look[RIG3_THIRD].pitch, r.look[RIG3_THIRD].dist);
    rig3_place(&still, &s);
    CHECK(dnear(rig3_eye_at(&r, 1.0f), rig3_eye_at(&still, 1.0f), 1e-3));
}

/* The angle between two turns, radians. */
static float turn_between(const Basis3 *a, const Basis3 *b)
{
    /* The trace of a^T b is 1 + 2 cos(angle). */
    const float tr = vec3_dot(a->right, b->right) + vec3_dot(a->up, b->up) + vec3_dot(a->forward, b->forward);
    return SDL_acosf(clampf((tr - 1.0f) * 0.5f, -1.0f, 1.0f));
}

/* Stepping through every kind with a blend, the subject flying on: the
 * camera never jumps (its place beside the subject and its turn change by
 * a small bound each tick), and when a blend ends the rig is exactly the
 * one that was switched without a blend. */
static void test_blend(void)
{
    enum { BLEND_TICKS = 45 };
    const float dt = 1.0f / 60.0f, blend = (float)BLEND_TICKS * dt;
    Rig3 r;
    rig3_init(&r, RIG3_FIRST);
    Rig3Subject s = weaving(0.0);
    rig3_place(&r, &s);
    DVec3 off = dvec3_sub(rig3_eye_at(&r, 1.0f), s.pos);
    Basis3 basis = rig3_basis_at(&r, 1.0f);
    int tick = 0, ends = 0;
    for (int change = 0; change < 9; change++) {
        static const Rig3Kind ORDER[9] = { RIG3_THIRD, RIG3_ORBIT, RIG3_TOP, RIG3_FIRST, RIG3_TOP,
                                           RIG3_ORBIT, RIG3_THIRD, RIG3_TOP, RIG3_FIRST };
        const Rig3Kind next = ORDER[change];
        Rig3 cut = r;                      /* the same rig, switched at once: what the blend must end on */
        rig3_set_kind(&r, next, blend);
        rig3_set_kind(&cut, next, 0.0f);
        CHECK(r.blending != 0 && cut.blending == 0);
        const int ticks = change == 4 ? BLEND_TICKS / 3 : BLEND_TICKS + 20;   /* once: switched again in the middle of a blend */
        for (int i = 0; i < ticks; i++) {
            tick++;
            s = weaving(2.5 + (double)tick * (double)dt);   /* the steady part of the flight */
            const Rig3Input in = { .yaw = 0.01f, .pitch = 0.002f };
            rig3_update(&r, &s, &in, dt);
            rig3_update(&cut, &s, &in, dt);
            const DVec3 now_off = dvec3_sub(rig3_eye_at(&r, 1.0f), s.pos);
            const Basis3 now = rig3_basis_at(&r, 1.0f);
            /* The poses are at most ~75 apart (TOP's 60 up against the boom's
             * end) and half a turn; a smoothstep moves at most 1.5 / ticks of
             * the way in a tick, and the look's own motion adds a little. */
            CHECK(dvec3_distance(now_off, off) < 75.0 * 1.5 / (double)BLEND_TICKS + 0.3);
            CHECK(turn_between(&now, &basis) < SDL_PI_F * 1.5f / (float)BLEND_TICKS + 0.03f);
            CHECK(orthonormal(&now));
            off = now_off;
            basis = now;
            if (i == BLEND_TICKS + 5) {
                /* The blend is over (45 ticks, and one for the rounding of
                 * the sum) and a tick has passed since, so "a tick ago" is
                 * past it too: exactly the rig that never blended, the
                 * same bytes. */
                CHECK(r.blending == 0 && same_bytes(&r, &cut, sizeof r));
                ends++;
            }
        }
    }
    CHECK(ends == 8);   /* every blend but the interrupted one ran to its end */
    /* A blend takes its time: half way through, the camera is between the two poses. */
    rig3_set_kind(&r, r.kind == RIG3_TOP ? RIG3_FIRST : RIG3_TOP, 1.0f);
    for (int i = 0; i < 30; i++) rig3_update(&r, &s, NULL, dt);
    CHECK(r.blending != 0 && SDL_fabsf(r.blend_t - 0.5f) < 0.01f);
    for (int i = 0; i < 31; i++) rig3_update(&r, &s, NULL, dt);
    CHECK(r.blending == 0);
}

/* The same subject and input, tick for tick: the same bytes, whatever
 * happened to the memory before rig3_init. */
static void test_determinism(void)
{
    Rig3 a, b;
    memset(&a, 0xAA, sizeof a);   /* different rubbish in each: rig3_init leaves none of it */
    memset(&b, 0x55, sizeof b);
    rig3_init(&a, RIG3_THIRD);
    rig3_init(&b, RIG3_THIRD);
    /* same_bytes, padding too, on purpose: rig3_init clears every byte, so two rigs
     * fed the same inputs stay byte for byte the same. */
    CHECK(same_bytes(&a, &b, sizeof a));
    for (int i = 0; i < 900; i++) {
        const Rig3Subject s = weaving((double)i / 60.0);
        const Rig3Input in = { .yaw = 0.02f * SDL_sinf((float)i * 0.05f), .pitch = 0.01f * SDL_cosf((float)i * 0.03f),
                               .zoom = i % 50 == 0 ? 1.0f : i % 70 == 0 ? -2.0f : 0.0f };
        if (i % 110 == 60) {
            rig3_set_kind(&a, (Rig3Kind)((a.kind + 1) % RIG3_KINDS), 0.6f);
            rig3_set_kind(&b, (Rig3Kind)((b.kind + 1) % RIG3_KINDS), 0.6f);
        }
        rig3_update(&a, &s, &in, 1.0f / 60.0f);
        rig3_update(&b, &s, &in, 1.0f / 60.0f);
        CHECK(same_bytes(&a, &b, sizeof a));
    }
    CHECK(a.placed != 0 && a.blending == 0);
}

/* A subject in orbit a billion metres out, at 3 km a second: the eye in
 * doubles stays on its boom to a tenth of a millimetre, and what a float
 * view is given (the eye relative to the subject) is small and exact. */
static void test_far_from_origin(void)
{
    const Basis3 b = basis3_from_yaw_pitch_roll(0.7f, -0.2f, 0.4f);
    const DVec3 start = dvec3(1.0e9, -2.0e9, 1.5e9), vel = dvec3(2100.0, 300.0, -2000.0);
    Rig3 r;
    rig3_init(&r, RIG3_THIRD);
    Rig3Subject s = rig3_subject(start, &b);
    rig3_place(&r, &s);
    const DVec3 boom = dvec3_sub(rig3_eye_at(&r, 1.0f), s.pos);
    CHECK(SDL_fabs(dvec3_length(boom) - 12.07) < 0.4);   /* 12 back along the raised boom, from 1.5 up the pivot */
    for (int i = 1; i <= 240; i++) {
        s.pos = dvec3_add(start, dvec3_scale(vel, (double)i / 60.0));
        rig3_update(&r, &s, NULL, 1.0f / 60.0f);
        CHECK(dnear(dvec3_sub(rig3_eye_at(&r, 1.0f), s.pos), boom, 1e-4));
        /* Between two ticks the eye is between the two places. */
        const DVec3 mid = rig3_eye_at(&r, 0.5f);
        CHECK(dnear(mid, dvec3_add(dvec3_sub(s.pos, dvec3_scale(vel, 0.5 / 60.0)), boom), 1e-4));
    }
    const Vec3 local = dvec3_relative(rig3_eye_at(&r, 1.0f), s.pos);   /* what a float view sees */
    CHECK(near3(local, dvec3_to_vec3(boom), 1e-4f));
}

/* rig3_fit: every distance and limit in step with the subject's radius,
 * for a walker (1 m), a craft (26 m) and a small moon (1 km): no view can
 * be brought inside the subject, each starts with all of it in a 60 degree
 * picture, and the three rigs are the same shape at every size. */
static void test_fit(void)
{
    static const double RADII[3] = { 1.0, 26.0, 1000.0 };
    const Basis3 b = basis3_identity();
    double third_share = 0.0;
    for (int i = 0; i < 3; i++) {
        const double R = RADII[i];
        Rig3 r;
        rig3_init(&r, RIG3_THIRD);
        const Rig3Look angles[RIG3_KINDS] = { r.look[0], r.look[1], r.look[2], r.look[3] };
        const Rig3Limits first = r.p.limit[RIG3_FIRST];
        rig3_fit(&r, R);
        const Rig3Subject s = rig3_subject(dvec3(5.0e6, -3.0e6, 1.0e6), &b);
        for (int k = RIG3_THIRD; k < RIG3_KINDS; k++) {
            const Rig3Limits *lim = &r.p.limit[k];
            CHECK(lim->dist_min >= 1.5 * R && lim->dist_min < r.look[k].dist && r.look[k].dist < lim->dist_max);
            CHECK(r.look[k].yaw == angles[k].yaw && r.look[k].pitch == angles[k].pitch);   /* only the distances change */
            CHECK(lim->zoom_step == 0.85f);
            /* Placed: the eye is outside the subject, and the subject's ball
             * fits a picture 60 degrees across (it spans under 2 asin(R / d)). */
            Rig3 at = r;
            rig3_set_kind(&at, (Rig3Kind)k, 0.0f);
            rig3_place(&at, &s);
            const double d = dvec3_distance(rig3_eye_at(&at, 1.0f), s.pos);
            CHECK(d > 2.0 * R && 2.0 * SDL_asin(R / d) < 1.0472);
            /* The wheel all the way in, then all the way out: never inside, and far enough to see it small. */
            const Rig3Input in = { 0.0f, 0.0f, 200.0f }, out = { 0.0f, 0.0f, -200.0f };
            rig3_update(&at, &s, &in, 1.0f / 60.0f);
            CHECK(at.look[k].dist == lim->dist_min);
            for (int t = 0; t < 240; t++) rig3_update(&at, &s, NULL, 1.0f / 60.0f);   /* the boom's lag settles */
            CHECK(dvec3_distance(rig3_eye_at(&at, 1.0f), s.pos) > 1.5 * R);
            rig3_update(&at, &s, &out, 1.0f / 60.0f);
            CHECK(at.look[k].dist == lim->dist_max && lim->dist_max >= 60.0 * R);
        }
        CHECK(r.p.orbit_radius == R && SDL_fabs((double)r.p.third_pivot_up - 0.3 * R) < 1e-4 * R);
        CHECK(SDL_memcmp(&r.p.limit[RIG3_FIRST], &first, sizeof first) == 0);   /* first person is the subject's own business */
        /* The same shape at every size: the boom is the same number of radii. */
        if (i == 0) third_share = r.look[RIG3_THIRD].dist / R;
        else CHECK(SDL_fabs(r.look[RIG3_THIRD].dist / R - third_share) < 1e-9);
        /* No radius: nothing changes. */
        Rig3 same = r;
        rig3_fit(&same, 0.0);
        rig3_fit(&same, -4.0);
        CHECK(SDL_memcmp(&same, &r, sizeof r) == 0);
    }
}

int main(void)
{
    printf("test_rig3d\n");
    test_quat_from_basis();
    test_first();
    test_poses();
    test_wrap();
    test_third_lag();
    test_third_tick_rate();
    test_blend();
    test_determinism();
    test_far_from_origin();
    test_fit();
    return test_finish();
}
