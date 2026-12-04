/* =============================================================================
 * tests/test_sdf3d.c: signed distances to simple solids (physics/sdf3d.h)
 *
 * For each shape (a box square to the world and a turned one, a capsule, a
 * ring's section round an axis and a solid cylinder) the distance is
 * checked as a number at points outside, inside and past an edge, with the
 * way out; over a grid of points round every shape the way out is of length
 * 1 and a step along it takes the point further out. Then a spinning
 * shape's surface velocity, the nearest of many, and the push-out: a ball
 * ends outside, keeps its speed along the surface, loses its speed into it,
 * and is carried by a surface that moves into it.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/sdf3d.h"

static const Vec3 ZERO = { 0.0f, 0.0f, 0.0f };
static const Vec3 X = { 1.0f, 0.0f, 0.0f };
static const Vec3 Y = { 0.0f, 1.0f, 0.0f };
static const Vec3 Z = { 0.0f, 0.0f, 1.0f };

static bool near_f(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-4f;
}

static bool near_v(Vec3 a, Vec3 b)
{
    return vec3_length(vec3_sub(a, b)) < 1e-4f;
}

/* The hit's distance and way out are 'dist' and 'out'. */
static bool hit_is(const Sdf3Shape *s, Vec3 p, float dist, Vec3 out)
{
    const Sdf3Hit h = sdf3_hit(s, p);
    return near_f(h.dist, dist) && near_v(h.out, out);
}

static void test_box(void)
{
    const Sdf3Shape b = sdf3_box(ZERO, X, Y, vec3(2.0f, 3.0f, 4.0f));
    CHECK(hit_is(&b, vec3(5.0f, 0.0f, 0.0f), 3.0f, X));                       /* off a face */
    CHECK(hit_is(&b, vec3(5.0f, 7.0f, 0.0f), 5.0f, vec3(0.6f, 0.8f, 0.0f)));  /* off an edge: 3, 4, 5 */
    CHECK(hit_is(&b, vec3(0.5f, -2.0f, 0.0f), -1.0f, vec3(0.0f, -1.0f, 0.0f)));   /* inside, nearest the bottom */
    CHECK(hit_is(&b, vec3(0.0f, 0.0f, 3.5f), -0.5f, Z));
    CHECK(near_f(sdf3_hit(&b, vec3(2.0f, 0.0f, 0.0f)).dist, 0.0f));          /* on the surface */
    /* Turned 45 degrees about z: out along its own x. */
    const float c = SDL_sqrtf(0.5f);
    const Vec3 ax = vec3(c, c, 0.0f);
    const Vec3 mid = vec3(10.0f, 0.0f, 0.0f);
    const Sdf3Shape t = sdf3_box(mid, ax, vec3(-c, c, 0.0f), vec3(2.0f, 1.0f, 1.0f));
    CHECK(hit_is(&t, vec3_add(mid, vec3_scale(ax, 5.0f)), 3.0f, ax));
    CHECK(hit_is(&t, vec3_add(mid, vec3_scale(ax, -1.5f)), -0.5f, vec3_scale(ax, -1.0f)));
    /* Axes not quite square: y is made square to x. */
    const Sdf3Shape skew = sdf3_box(ZERO, X, vec3(0.3f, 1.0f, 0.0f), vec3(1.0f, 1.0f, 1.0f));
    CHECK(near_v(skew.as.box.axis_y, Y));
}

static void test_capsule(void)
{
    const Sdf3Shape s = sdf3_capsule(ZERO, vec3(0.0f, 10.0f, 0.0f), 1.0f);
    CHECK(hit_is(&s, vec3(3.0f, 5.0f, 0.0f), 2.0f, X));
    CHECK(hit_is(&s, vec3(0.0f, 13.0f, 0.0f), 2.0f, Y));   /* past an end: round */
    CHECK(hit_is(&s, vec3(0.0f, 5.0f, -0.5f), -0.5f, vec3(0.0f, 0.0f, -1.0f)));
    const Sdf3Hit on = sdf3_hit(&s, vec3(0.0f, 5.0f, 0.0f));   /* on the segment: any way square to it */
    CHECK(near_f(on.dist, -1.0f) && near_f(vec3_length(on.out), 1.0f) && near_f(on.out.y, 0.0f));
}

static void test_section(void)
{
    /* A ring's hull round z: 10..12 m out, 2 m wide. */
    const Sdf3Shape ring = sdf3_section(ZERO, Z, 10.0f, 12.0f, -1.0f, 1.0f);
    CHECK(hit_is(&ring, vec3(15.0f, 0.0f, 0.0f), 3.0f, X));
    CHECK(hit_is(&ring, vec3(0.0f, 5.0f, 0.0f), 5.0f, vec3(0.0f, -1.0f, 0.0f)));   /* in the hole: out towards the axis */
    CHECK(hit_is(&ring, vec3(0.0f, 11.0f, 0.5f), -0.5f, Z));                       /* inside, nearest an end */
    CHECK(hit_is(&ring, vec3(0.0f, -11.8f, 0.0f), -0.2f, vec3(0.0f, -1.0f, 0.0f))); /* inside, nearest the outer face */
    CHECK(near_f(sdf3_hit(&ring, vec3(13.0f, 0.0f, 4.0f)).dist, SDL_sqrtf(10.0f)));   /* past the corner: 1 and 3 */
    /* A solid cylinder (r0 0), 5 m round, along z -2..2: the axis is inside. */
    const Sdf3Shape hub = sdf3_section(ZERO, Z, 0.0f, 5.0f, -2.0f, 2.0f);
    CHECK(hit_is(&hub, ZERO, -2.0f, Z));
    CHECK(hit_is(&hub, vec3(1.0f, 0.0f, -1.5f), -0.5f, vec3(0.0f, 0.0f, -1.0f)));
    CHECK(hit_is(&hub, vec3(0.0f, -7.0f, 0.0f), 2.0f, vec3(0.0f, -1.0f, 0.0f)));
    /* Another axis, not of length 1: made so. */
    const Sdf3Shape tube = sdf3_section(vec3(0.0f, 0.0f, 50.0f), vec3(3.0f, 0.0f, 0.0f), 10.0f, 12.0f, -1.0f, 1.0f);
    CHECK(hit_is(&tube, vec3(0.0f, 15.0f, 50.0f), 3.0f, Y));
    CHECK(hit_is(&tube, vec3(4.0f, 0.0f, 61.0f), 3.0f, X));
}

/* Over a grid round each shape: the way out is of length 1 and leads out. */
static void test_way_out(void)
{
    const Sdf3Shape shapes[] = {
        sdf3_box(ZERO, vec3(1.0f, 0.4f, 0.2f), vec3(0.0f, 1.0f, 0.3f), vec3(3.0f, 2.0f, 1.0f)),
        sdf3_capsule(vec3(-2.0f, -1.0f, 0.0f), vec3(2.0f, 3.0f, 1.0f), 1.5f),
        sdf3_section(ZERO, vec3(0.2f, 1.0f, 0.1f), 2.0f, 4.0f, -1.0f, 2.0f),
        sdf3_section(ZERO, Z, -1.0f, 3.0f, -2.0f, 2.0f),
    };
    const int count = (int)(sizeof shapes / sizeof shapes[0]);
    int bad = 0, checked = 0;
    for (int s = 0; s < count; s++) {
        for (int i = 0; i < 11; i++) {
            for (int j = 0; j < 11; j++) {
                for (int k = 0; k < 11; k++) {
                    const Vec3 p = vec3(-6.3f + 1.27f * (float)i, -6.1f + 1.21f * (float)j, -5.7f + 1.13f * (float)k);
                    const Sdf3Hit h = sdf3_hit(&shapes[s], p);
                    const Sdf3Hit step = sdf3_hit(&shapes[s], vec3_add(p, vec3_scale(h.out, 0.01f)));
                    if (!near_f(vec3_length(h.out), 1.0f) || step.dist <= h.dist) bad++;
                    checked++;
                }
            }
        }
    }
    CHECK(bad == 0 && checked == count * 11 * 11 * 11);
}

static void test_motion_and_nearest(void)
{
    const Sdf3Shape still = sdf3_section(ZERO, Z, 10.0f, 12.0f, -1.0f, 1.0f);
    CHECK(near_v(sdf3_hit(&still, vec3(11.0f, 0.0f, 0.0f)).vel, ZERO));
    /* Spinning at 2 rad/s about z: at (11, 0, 0) the surface moves at 22 m/s along +y. */
    const Sdf3Shape spun = sdf3_spinning(still, ZERO, vec3(0.0f, 0.0f, 2.0f));
    CHECK(near_v(sdf3_hit(&spun, vec3(11.0f, 0.0f, 0.0f)).vel, vec3(0.0f, 22.0f, 0.0f)));
    CHECK(near_v(sdf3_velocity(&spun, vec3(0.0f, -10.0f, 5.0f)), vec3(20.0f, 0.0f, 0.0f)));
    const Sdf3Shape both = sdf3_moving(spun, vec3(0.0f, 0.0f, 3.0f));
    CHECK(near_v(sdf3_velocity(&both, vec3(11.0f, 0.0f, 0.0f)), vec3(0.0f, 22.0f, 3.0f)));
    /* The same shape made twice: the same bytes. */
    const Sdf3Shape again = sdf3_section(ZERO, Z, 10.0f, 12.0f, -1.0f, 1.0f);
    CHECK(same_bytes(&still, &again, sizeof still));
    /* Nearest of many: the most inside wins; none: far. */
    const Sdf3Shape many[] = {
        sdf3_box(vec3(20.0f, 0.0f, 0.0f), X, Y, vec3(1.0f, 1.0f, 1.0f)),
        sdf3_capsule(vec3(0.0f, -5.0f, 0.0f), vec3(0.0f, 5.0f, 0.0f), 2.0f),
        spun,
    };
    int which = 99;
    Sdf3Hit h = sdf3_nearest(many, 3, vec3(17.0f, 0.0f, 0.0f), &which);
    CHECK(which == 0 && near_f(h.dist, 2.0f));
    h = sdf3_nearest(many, 3, vec3(0.5f, 0.0f, 0.0f), &which);
    CHECK(which == 1 && near_f(h.dist, -1.5f));
    h = sdf3_nearest(many, 3, vec3(11.5f, 0.0f, 0.0f), &which);
    CHECK(which == 2 && near_v(h.vel, vec3(0.0f, 23.0f, 0.0f)));
    h = sdf3_nearest(many, 0, ZERO, &which);
    CHECK(which == -1 && h.dist == SDF3_FAR);
    const Sdf3List list = { many, 3 };
    Vec3 out = ZERO;
    CHECK(near_f(sdf3_list_distance(&list, vec3(17.0f, 0.0f, 0.0f), &out), 2.0f) && near_v(out, vec3(-1.0f, 0.0f, 0.0f)));
}

static void test_push(void)
{
    /* A ball sunk into a slab's top, moving down and along: out, the speed along kept. */
    const Sdf3Shape slab = sdf3_box(ZERO, X, Y, vec3(10.0f, 10.0f, 1.0f));
    Vec3 pos = vec3(0.0f, 0.0f, 1.5f), vel = vec3(3.0f, -2.0f, -5.0f);
    CHECK(sdf3_push(&pos, &vel, 1.0f, &slab, 1, 3) == 1);
    CHECK(sdf3_hit(&slab, pos).dist >= 1.0f - 1e-4f && near_v(vel, vec3(3.0f, -2.0f, 0.0f)));
    CHECK(sdf3_push(&pos, &vel, 1.0f, &slab, 1, 3) == 0);   /* clear now: nothing changes */
    /* Leaving the surface already: the speed away is kept too. */
    pos = vec3(0.0f, 0.0f, 1.8f);
    vel = vec3(0.0f, 0.0f, 4.0f);
    (void)sdf3_push(&pos, &vel, 1.0f, &slab, 1, 3);
    CHECK(near_v(vel, vec3(0.0f, 0.0f, 4.0f)));
    /* A spinning ring's inner face (a floor seen from inside): the speed
     * into it goes, the ring's own motion is not taken from the ball. */
    const float w = 0.5f;
    const Sdf3Shape ring = sdf3_spinning(sdf3_section(ZERO, Z, 10.0f, 12.0f, -5.0f, 5.0f), ZERO, vec3(0.0f, 0.0f, w));
    pos = vec3(9.5f, 0.0f, 0.0f);
    vel = vec3(4.0f, 1.0f, 0.0f);
    (void)sdf3_push(&pos, &vel, 1.0f, &ring, 1, 3);
    CHECK(near_v(pos, vec3(9.0f, 0.0f, 0.0f)) && near_v(vel, vec3(0.0f, 1.0f, 0.0f)));
    /* A surface moving into a ball at rest carries it. */
    const Sdf3Shape lift = sdf3_moving(slab, vec3(0.0f, 0.0f, 3.0f));
    pos = vec3(0.0f, 0.0f, 1.9f);
    vel = ZERO;
    (void)sdf3_push(&pos, &vel, 1.0f, &lift, 1, 3);
    CHECK(near_v(vel, vec3(0.0f, 0.0f, 3.0f)));
    /* In a corner of two shapes: a few passes get it out of both. */
    const Sdf3Shape corner[] = { slab, sdf3_box(vec3(10.5f, 0.0f, 5.0f), X, Y, vec3(0.5f, 10.0f, 5.0f)) };
    pos = vec3(9.5f, 0.0f, 1.5f);
    vel = vec3(2.0f, 0.0f, -2.0f);
    CHECK(sdf3_push(&pos, &vel, 1.0f, corner, 2, 4) >= 2);
    CHECK(sdf3_nearest(corner, 2, pos, NULL).dist >= 1.0f - 1e-4f && vel.x <= 1e-4f && vel.z >= -1e-4f);
    CHECK(sdf3_push(&pos, NULL, 1.0f, corner, 2, 4) == 0);   /* no velocity to change: NULL */
}

int main(void)
{
    printf("test_sdf3d\n");
    test_box();
    test_capsule();
    test_section();
    test_way_out();
    test_motion_and_nearest();
    test_push();
    return test_finish();
}
