/* =============================================================================
 * tests/test_poly2d.c: turned convex polygons (physics/poly2d.h) and the
 * vector pieces they are built from (core/math.h)
 *
 * Pure maths, so every answer can be worked out by hand:
 *   - vec2_dot, vec2_cross, vec2_perp, vec2_rotate and vec2_normalise
 *     (with its fallback for a zero vector);
 *   - the builders: a turned square's corners, a triangle's apex first, a
 *     regular polygon's corners on its circle, the corner count clamped;
 *   - point in polygon, either winding, edges included, turned shapes,
 *     empty and flat shapes containing nothing;
 *   - the separating axis test: apart, touching, overlapping, one inside
 *     the other, turned; the push-out is the least one, and after it the
 *     shapes no longer overlap;
 *   - a circle against a polygon: apart, overlapping an edge, a corner, its
 *     centre inside; pushed out, it only touches;
 *   - a segment against a polygon: the entry point and normal, a miss, a
 *     segment too short, one starting inside;
 *   - corners of one shape inside another (the contact points).
 *
 * Also here (tests/test_physics.c has the rest of them, and is at its size
 * limit): pools of generated land far from the origin and by stretch number
 * (physics/landgen.h, physics/ground.h), and a ground, a tile map and a
 * cell wall given no spacing or cell size (nothing is divided by it).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/math.h"
#include "physics/cellwall.h"
#include "physics/landgen.h"
#include "physics/poly2d.h"
#include "physics/tilemap.h"

static bool near_f(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

static bool near_v(Vec2 a, Vec2 b, float eps)
{
    return near_f(a.x, b.x, eps) && near_f(a.y, b.y, eps);
}

static void test_vector_pieces(void)
{
    CHECK(near_f(vec2_dot(vec2(1.0f, 2.0f), vec2(3.0f, 4.0f)), 11.0f, 1e-6f));
    CHECK(near_f(vec2_dot(vec2(1.0f, 0.0f), vec2(0.0f, 5.0f)), 0.0f, 1e-6f));   /* a right angle */
    CHECK(near_f(vec2_cross(vec2(1.0f, 0.0f), vec2(0.0f, 1.0f)), 1.0f, 1e-6f)); /* +x to +y: positive */
    CHECK(near_f(vec2_cross(vec2(0.0f, 1.0f), vec2(1.0f, 0.0f)), -1.0f, 1e-6f));
    CHECK(near_f(vec2_cross(vec2(2.0f, 2.0f), vec2(3.0f, 3.0f)), 0.0f, 1e-6f)); /* parallel */
    CHECK(near_v(vec2_perp(vec2(1.0f, 0.0f)), vec2(0.0f, 1.0f), 1e-6f));
    CHECK(near_v(vec2_perp(vec2(3.0f, 4.0f)), vec2(-4.0f, 3.0f), 1e-6f));
    /* A quarter turn takes +x to +y, half a turn to -x; the length stays. */
    CHECK(near_v(vec2_rotate(vec2(1.0f, 0.0f), SDL_PI_F * 0.5f), vec2(0.0f, 1.0f), 1e-5f));
    CHECK(near_v(vec2_rotate(vec2(2.0f, 0.0f), SDL_PI_F), vec2(-2.0f, 0.0f), 1e-5f));
    CHECK(near_f(vec2_length(vec2_rotate(vec2(3.0f, 4.0f), 0.7f)), 5.0f, 1e-5f));
    CHECK(near_v(vec2_normalise(vec2(3.0f, 4.0f), vec2(1.0f, 0.0f)), vec2(0.6f, 0.8f), 1e-6f));
    CHECK(near_v(vec2_normalise(vec2(0.0f, 0.0f), vec2(0.0f, -1.0f)), vec2(0.0f, -1.0f), 0.0f));   /* the fallback */
}

static void test_builders(void)
{
    Poly2 p;
    /* A square of half side 10 at (100, 50), not turned: corners in order. */
    poly2_rect(&p, vec2(100.0f, 50.0f), 0.0f, vec2(10.0f, 10.0f));
    CHECK(p.count == 4);
    CHECK(near_v(p.points[0], vec2(90.0f, 40.0f), 1e-4f));
    CHECK(near_v(p.points[2], vec2(110.0f, 60.0f), 1e-4f));
    /* Turned an eighth of a turn, its corners lie on the axes through its
     * middle, sqrt(2) * 10 away (a diamond). */
    poly2_rect(&p, vec2(0.0f, 0.0f), SDL_PI_F * 0.25f, vec2(10.0f, 10.0f));
    CHECK(near_v(p.points[0], vec2(0.0f, -14.142136f), 1e-3f));
    CHECK(near_v(p.points[1], vec2(14.142136f, 0.0f), 1e-3f));
    CHECK(near_v(poly2_centre(&p), vec2(0.0f, 0.0f), 1e-4f));

    /* A triangle pointing down (+y): the apex first, 'front' ahead. */
    poly2_triangle(&p, vec2(10.0f, 10.0f), SDL_PI_F * 0.5f, 20.0f, 12.0f, 8.0f);
    CHECK(p.count == 3);
    CHECK(near_v(p.points[0], vec2(10.0f, 30.0f), 1e-4f));
    CHECK(near_v(p.points[1], vec2(18.0f, -2.0f), 1e-4f));   /* (-12, -8) turned a quarter: (8, -12) */
    CHECK(near_v(p.points[2], vec2(2.0f, -2.0f), 1e-4f));

    /* A hexagon: every corner on its circle, the first along 'angle'. */
    poly2_regular(&p, vec2(5.0f, 5.0f), 30.0f, 6, 0.0f);
    CHECK(p.count == 6);
    CHECK(near_v(p.points[0], vec2(35.0f, 5.0f), 1e-4f));
    for (int i = 0; i < p.count; i++) CHECK(near_f(vec2_length(vec2_sub(p.points[i], vec2(5.0f, 5.0f))), 30.0f, 1e-3f));
    poly2_regular(&p, vec2(0.0f, 0.0f), 1.0f, 40, 0.0f);
    CHECK(p.count == POLY2_POINTS_MAX);   /* clamped */
    poly2_regular(&p, vec2(0.0f, 0.0f), 1.0f, 1, 0.0f);
    CHECK(p.count == 3);

    /* Corners of one's own: extra ones dropped; then moved whole. */
    const Vec2 many[POLY2_POINTS_MAX + 3] = { { 0.0f, 0.0f } };
    poly2_turned(&p, vec2(0.0f, 0.0f), 0.0f, many, POLY2_POINTS_MAX + 3);
    CHECK(p.count == POLY2_POINTS_MAX);
    poly2_rect(&p, vec2(0.0f, 0.0f), 0.0f, vec2(1.0f, 2.0f));
    poly2_translate(&p, vec2(5.0f, -1.0f));
    CHECK(near_v(p.points[0], vec2(4.0f, -3.0f), 1e-6f));
    CHECK(near_v(poly2_centre(&p), vec2(5.0f, -1.0f), 1e-5f));
}

static void test_contains(void)
{
    Poly2 sq;
    poly2_rect(&sq, vec2(0.0f, 0.0f), 0.0f, vec2(10.0f, 10.0f));
    CHECK(poly2_contains(&sq, vec2(0.0f, 0.0f)));
    CHECK(poly2_contains(&sq, vec2(9.9f, -9.9f)));
    CHECK(poly2_contains(&sq, vec2(10.0f, 0.0f)));   /* on the edge counts */
    CHECK(!poly2_contains(&sq, vec2(10.1f, 0.0f)));
    CHECK(!poly2_contains(&sq, vec2(0.0f, -11.0f)));

    /* The other winding gives the same answers. */
    Poly2 rev = sq;
    for (int i = 0; i < 4; i++) rev.points[i] = sq.points[3 - i];
    CHECK(poly2_contains(&rev, vec2(3.0f, 4.0f)));
    CHECK(!poly2_contains(&rev, vec2(13.0f, 4.0f)));

    /* Turned an eighth of a turn: (9, 9) was inside the corner, now it is
     * outside the diamond (|x| + |y| > 14.14), and (13, 0) is inside. */
    Poly2 dia;
    poly2_rect(&dia, vec2(0.0f, 0.0f), SDL_PI_F * 0.25f, vec2(10.0f, 10.0f));
    CHECK(!poly2_contains(&dia, vec2(9.0f, 9.0f)));
    CHECK(poly2_contains(&dia, vec2(13.0f, 0.0f)));

    /* A triangle's apex is inside a square it pokes into, not one it misses. */
    Poly2 tri;
    poly2_triangle(&tri, vec2(-20.0f, 0.0f), 0.0f, 12.0f, 6.0f, 5.0f);   /* apex at (-8, 0) */
    CHECK(poly2_contains(&sq, tri.points[0]));
    poly2_triangle(&tri, vec2(-20.0f, 0.0f), SDL_PI_F, 12.0f, 6.0f, 5.0f); /* turned away: apex at (-32, 0) */
    CHECK(!poly2_contains(&sq, tri.points[0]));

    /* Empty and flat shapes contain nothing. */
    Poly2 empty = { .count = 0 };
    CHECK(!poly2_contains(&empty, vec2(0.0f, 0.0f)));
    Poly2 flat = { .points = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 2.0f, 0.0f } }, .count = 3 };
    CHECK(!poly2_contains(&flat, vec2(1.0f, 0.0f)));
}

static void test_overlap(void)
{
    Poly2 a, b;
    Vec2 push = vec2(99.0f, 99.0f);
    poly2_rect(&b, vec2(0.0f, 0.0f), 0.0f, vec2(10.0f, 10.0f));

    /* Apart: false, and the push is left alone. */
    poly2_rect(&a, vec2(30.0f, 0.0f), 0.0f, vec2(10.0f, 10.0f));
    CHECK(!poly2_overlap(&a, &b, &push));
    CHECK(push.x == 99.0f && push.y == 99.0f);
    /* Exactly touching: not an overlap. */
    poly2_rect(&a, vec2(20.0f, 0.0f), 0.0f, vec2(10.0f, 10.0f));
    CHECK(!poly2_overlap(&a, &b, &push));

    /* 3 deep from the right: pushed 3 to the right (+x), not 17 to the left. */
    poly2_rect(&a, vec2(17.0f, 2.0f), 0.0f, vec2(10.0f, 10.0f));
    CHECK(poly2_overlap(&a, &b, &push));
    CHECK(near_v(push, vec2(3.0f, 0.0f), 1e-4f));
    /* Both ways round: b is pushed out of a by the opposite. */
    Vec2 back;
    CHECK(poly2_overlap(&b, &a, &back));
    CHECK(near_v(back, vec2(-3.0f, 0.0f), 1e-4f));
    /* From above (y smaller): pushed up. */
    poly2_rect(&a, vec2(-1.0f, -16.0f), 0.0f, vec2(10.0f, 10.0f));
    CHECK(poly2_overlap(&a, &b, &push));
    CHECK(near_v(push, vec2(0.0f, -4.0f), 1e-4f));

    /* A small shape wholly inside a big one: still an overlap, pushed out
     * the short way (it sits near the right edge). */
    poly2_regular(&a, vec2(7.0f, 0.0f), 2.0f, 6, 0.0f);
    CHECK(poly2_overlap(&a, &b, &push));
    CHECK(near_v(push, vec2(5.0f, 0.0f), 1e-4f));   /* its left corner, at x = 5, out to the edge at 10 */

    /* A diamond's corner poking into a square: the push takes it out, and
     * then they no longer overlap (touching at most). */
    poly2_rect(&a, vec2(22.0f, 3.0f), SDL_PI_F * 0.25f, vec2(10.0f, 10.0f));
    CHECK(poly2_overlap(&a, &b, &push));
    CHECK(vec2_length(push) > 0.0f && push.x > 0.0f);
    poly2_translate(&a, vec2_scale(push, 1.001f));
    CHECK(!poly2_overlap(&a, &b, NULL));

    /* Two turned triangles near each other: some angles overlap, the
     * pushed-out result never does. The overlaps are counted: a loop whose
     * check sits inside an 'if' proves nothing if the 'if' is never true. */
    int overlapped = 0;
    for (int k = 0; k < 24; k++) {
        Poly2 t1, t2;
        poly2_triangle(&t1, vec2(0.0f, 0.0f), 0.26f * (float)k, 20.0f, 10.0f, 9.0f);
        poly2_triangle(&t2, vec2(14.0f, 5.0f), -0.4f * (float)k, 20.0f, 10.0f, 9.0f);
        Vec2 p2;
        if (poly2_overlap(&t1, &t2, &p2)) {
            overlapped++;
            poly2_translate(&t1, vec2_scale(p2, 1.001f));
            CHECK(!poly2_overlap(&t1, &t2, NULL));
        }
    }
    CHECK(overlapped >= 12);   /* of 24 (23 do, today) */

    /* An empty shape overlaps nothing. */
    Poly2 empty = { .count = 2 };
    CHECK(!poly2_overlap(&empty, &b, NULL));
    CHECK(!poly2_overlap(&b, &empty, NULL));
}

static void test_circle(void)
{
    Poly2 sq;
    poly2_rect(&sq, vec2(0.0f, 0.0f), 0.0f, vec2(10.0f, 10.0f));
    Vec2 push = vec2(0.0f, 0.0f);

    CHECK(!poly2_circle(&sq, vec2(20.0f, 0.0f), 5.0f, &push));   /* apart */
    CHECK(!poly2_circle(&sq, vec2(15.0f, 0.0f), 5.0f, &push));   /* touching */
    /* Overlapping the right edge by 2: pushed 2 to the right. */
    CHECK(poly2_circle(&sq, vec2(13.0f, 1.0f), 5.0f, &push));
    CHECK(near_v(push, vec2(2.0f, 0.0f), 1e-4f));
    /* Near a corner: pushed straight away from the corner. */
    CHECK(poly2_circle(&sq, vec2(13.0f, 14.0f), 6.0f, &push));
    CHECK(near_v(push, vec2(0.6f, 0.8f), 1e-4f));   /* the corner is 5 away along (0.6, 0.8): 1 more */
    /* A corner region it misses although its box would not: no hit. */
    CHECK(!poly2_circle(&sq, vec2(14.0f, 14.0f), 5.0f, &push));
    /* The centre inside, near the top edge: out through it, by the depth plus the radius. */
    CHECK(poly2_circle(&sq, vec2(2.0f, -8.0f), 3.0f, &push));
    CHECK(near_v(push, vec2(0.0f, -5.0f), 1e-4f));
    /* Round a turned pentagon: after the push the circle only touches it. */
    Poly2 dia;
    poly2_regular(&dia, vec2(50.0f, 50.0f), 20.0f, 5, 0.3f);
    int overlapped = 0;   /* counted, as in test_overlap */
    for (int k = 0; k < 16; k++) {
        const Vec2 c = vec2(50.0f + 18.0f * SDL_cosf((float)k), 50.0f + 18.0f * SDL_sinf((float)k));
        Vec2 p2;
        if (poly2_circle(&dia, c, 6.0f, &p2)) {
            overlapped++;
            CHECK(!poly2_circle(&dia, vec2_add(c, vec2_scale(p2, 1.001f)), 6.0f, NULL));
        }
    }
    CHECK(overlapped >= 8);   /* of 16 (all of them do, today) */
}

static void test_ray(void)
{
    Poly2 sq;
    poly2_rect(&sq, vec2(0.0f, 0.0f), 0.0f, vec2(10.0f, 10.0f));
    float t = -1.0f;
    Vec2 n = vec2(0.0f, 0.0f);

    /* From the left, along +x: enters the left edge at x = -10, a quarter of the way. */
    CHECK(poly2_ray(&sq, vec2(-30.0f, 2.0f), vec2(50.0f, 2.0f), &t, &n));
    CHECK(near_f(t, 0.25f, 1e-5f));
    CHECK(near_v(n, vec2(-1.0f, 0.0f), 1e-5f));
    /* From below (+y), slanted: enters the bottom edge. */
    CHECK(poly2_ray(&sq, vec2(0.0f, 30.0f), vec2(4.0f, -10.0f), &t, &n));
    CHECK(near_f(t, 0.5f, 1e-5f));
    CHECK(near_v(n, vec2(0.0f, 1.0f), 1e-5f));
    /* A miss beside it, a segment that stops short, one pointing away. */
    CHECK(!poly2_ray(&sq, vec2(-30.0f, 12.0f), vec2(30.0f, 12.0f), &t, &n));
    CHECK(!poly2_ray(&sq, vec2(-30.0f, 0.0f), vec2(-12.0f, 0.0f), &t, &n));
    CHECK(!poly2_ray(&sq, vec2(-30.0f, 0.0f), vec2(-60.0f, 0.0f), &t, &n));
    /* From inside: a hit at once, with no normal. */
    CHECK(poly2_ray(&sq, vec2(1.0f, 1.0f), vec2(40.0f, 1.0f), &t, &n));
    CHECK(t == 0.0f && n.x == 0.0f && n.y == 0.0f);
    /* A turned diamond, either winding: the corner at (14.14, 0) is met first along -x. */
    Poly2 dia;
    poly2_rect(&dia, vec2(0.0f, 0.0f), SDL_PI_F * 0.25f, vec2(10.0f, 10.0f));
    CHECK(poly2_ray(&dia, vec2(40.0f, 1.0f), vec2(0.0f, 1.0f), &t, &n));
    CHECK(near_f(40.0f * (1.0f - t), 13.142136f, 1e-3f));   /* |x| + |y| = 14.14 at y = 1 */
    CHECK(n.x > 0.0f && n.y > 0.0f && near_f(vec2_length(n), 1.0f, 1e-5f));
}

static void test_points_inside(void)
{
    Poly2 sq, tri;
    poly2_rect(&sq, vec2(0.0f, 0.0f), 0.0f, vec2(10.0f, 10.0f));
    poly2_triangle(&tri, vec2(-16.0f, 0.0f), 0.0f, 12.0f, 6.0f, 5.0f);   /* only the apex (-4, 0) is in */
    Vec2 out[4];
    CHECK(poly2_points_inside(&tri, &sq, out, 4) == 1);
    CHECK(near_v(out[0], vec2(-4.0f, 0.0f), 1e-4f));
    CHECK(poly2_points_inside(&sq, &tri, out, 4) == 0);
    /* A small square inside a big one: all four of its corners; counting
     * with no room still counts. */
    Poly2 small;
    poly2_rect(&small, vec2(1.0f, 1.0f), 0.4f, vec2(3.0f, 3.0f));
    CHECK(poly2_points_inside(&small, &sq, out, 2) == 4);
    CHECK(poly2_points_inside(&small, &sq, NULL, 0) == 4);
}

/* A window of generated land starting at chunk 'first', its points 'spacing'
 * apart; the widest pool is ten stretches whatever the spacing, so the same
 * chunk draws the same pool in stretches. */
static void far_land(Ground *g, float spacing, long first)
{
    LandRules rules = land_rules_default();
    rules.seed = 77u;
    rules.flat_weight = rules.hill_weight = rules.plateau_weight = 0.0f;   /* every chunk a pool */
    rules.gap_width = spacing * 10.5f;
    ground_init(g, spacing, 0.0f, rules.base_y, 30.0f);
    land_fill(g, &rules, first);
}

/* Pools far from the origin (physics/landgen.h). A chunk's pool is counted
 * in STRETCHES, so with a spacing a float cannot hold exactly (0.1, 7.3),
 * at world x beyond 131072 (where neighbouring floats are more than 0.01
 * apart), it must be the pool the same chunk has with arena's spacing of 20
 * (every x a whole number there): the same stretches water or bridge, the
 * same points dug to the bed, the banks left at the land's height. */
static void test_land_far(void)
{
    static const float SPACINGS[] = { 0.1f, 7.3f, 0.3f, 13.7f };
    static Ground want, got;   /* static: two windows are big for the stack */
    int pools = 0;
    for (long first = 41000; first < 41000 + 8 * 40; first += 8) {
        far_land(&want, 20.0f, first);
        for (size_t k = 0; k < SDL_arraysize(SPACINGS); k++) {
            far_land(&got, SPACINGS[k], first);
            CHECK(ground_min_x(&got) > 131072.0f);
            bool same = true;
            for (int i = 0; i < GROUND_POINTS; i++) {
                if (i + 1 < GROUND_POINTS && got.kind[i] != want.kind[i]) same = false;
                if ((got.y[i] > 1000.0f) != (want.y[i] > 1000.0f)) same = false;   /* dug to the bed (970 + 30 + 300) or not */
            }
            CHECK(same);
        }
        for (int i = 0; i + 1 < GROUND_POINTS; i++) pools += want.kind[i] != GROUND_LAND && (i == 0 || want.kind[i - 1] == GROUND_LAND);
    }
    CHECK(pools == 8 * 40);   /* a pool in every chunk looked at */
}

/* Water and a bridge by stretch number are, bit for bit, what the calls by
 * world x make where every x is exact (spacing 20, near the origin); out
 * of the window nothing is written. */
static void test_ground_stretches(void)
{
    static Ground by_x, by_n;
    ground_init(&by_x, 20.0f, 640.0f, 970.0f, 30.0f);
    by_n = by_x;   /* a struct is copied whole by '=' */
    ground_water(&by_x, 640.0f + 20.0f * 40.0f, 640.0f + 20.0f * 47.0f, 300.0f);
    ground_water_stretches(&by_n, 40, 7, 300.0f);
    CHECK(same_bytes(&by_x, &by_n, sizeof by_x));
    CHECK(by_n.kind[39] == GROUND_LAND && by_n.kind[40] == GROUND_WATER && by_n.kind[46] == GROUND_WATER && by_n.kind[47] == GROUND_LAND);
    CHECK(by_n.y[40] == 970.0f && by_n.y[41] == 1300.0f && by_n.y[46] == 1300.0f && by_n.y[47] == 970.0f);   /* banks kept, the bed between */
    by_x.y[47] = by_n.y[47] = 930.0f;   /* a far bank that is higher: the deck slopes */
    ground_bridge(&by_x, 640.0f + 20.0f * 40.0f, 640.0f + 20.0f * 47.0f);
    ground_bridge_stretches(&by_n, 40, 7);
    CHECK(same_bytes(&by_x, &by_n, sizeof by_x));
    CHECK(by_n.kind[40] == GROUND_BRIDGE && by_n.kind[46] == GROUND_BRIDGE && by_n.y[41] < 970.0f && by_n.y[41] > by_n.y[46]);
    /* Past either end of the window: only the stretches inside become water, and a bridge with a bank outside is not laid. */
    const Ground before = by_n;
    ground_bridge_stretches(&by_n, -2, 5);
    ground_bridge_stretches(&by_n, GROUND_POINTS - 4, 5);
    ground_bridge_stretches(&by_n, 10, 0);
    ground_water_stretches(&by_n, GROUND_POINTS + 5, 3, 300.0f);
    ground_water_stretches(&by_n, -9, 4, 300.0f);
    CHECK(same_bytes(&before, &by_n, sizeof before));
    ground_water_stretches(&by_n, -2, 4, 300.0f);
    ground_water_stretches(&by_n, GROUND_POINTS - 3, 9, 300.0f);
    CHECK(by_n.kind[0] == GROUND_WATER && by_n.kind[1] == GROUND_WATER && by_n.kind[2] == GROUND_LAND);
    CHECK(by_n.kind[GROUND_POINTS - 4] == GROUND_LAND && by_n.kind[GROUND_POINTS - 3] == GROUND_WATER && by_n.kind[GROUND_POINTS - 2] == GROUND_WATER);
}

/* A spacing or a cell size of 0 (a tuning file's slip, a struct never set
 * up) divides nothing: the questions get the plain answers, the land's
 * window does not chase the focus for ever. Run under UBSan in a Debug
 * build, which stops on a float too big for the int it is cast to. */
static void test_no_spacing(void)
{
    static Ground g;
    const LandRules rules = land_rules_default();
    ground_init(&g, 0.0f, 0.0f, 970.0f, 30.0f);
    CHECK(ground_y_at(&g, 500.0f) == 970.0f && ground_kind_at(&g, 500.0f) == GROUND_LAND);
    CHECK(land_chunk_at(&g, 500.0f) == 0);
    land_fill(&g, &rules, 3);
    CHECK(!land_follow(&g, &rules, 1.0e6f));
    GroundBody body = { .pos = { 100.0f, 900.0f } };
    const GroundBodyMove move = ground_body_move_default();
    ground_body_step(&body, &g, &move, 1.0f / 60.0f);
    CHECK(!body.in_water);

    /* A tile map: a cell size of 0 or less is taken as 1. */
    static Tilemap map;
    static const char *const ROWS[] = { "###", "#.#", "###" };
    CHECK(tilemap_from_text(&map, ROWS, 3, 0.0f, vec2(0.0f, 0.0f)) && map.cell == 1.0f);
    CHECK(!tilemap_solid_at(&map, vec2(1.5f, 1.5f)) && tilemap_solid_at(&map, vec2(0.5f, 1.5f)));
    CHECK(tilemap_path_blocked(&map, vec2(1.5f, 1.5f), vec2(9.0f, 1.5f)));
    tilemap_blank(&map, 4, 4, -3.0f, vec2(0.0f, 0.0f), '.');
    CHECK(map.cell == 1.0f && !tilemap_box_blocked(&map, vec2(2.0f, 2.0f), 0.4f));
    tilemap_blank(&map, 4, 4, 60.0f, vec2(0.0f, 0.0f), '.');
    CHECK(map.cell == 60.0f);

    /* A cell wall whose cells and gaps have no size: nothing in it can be touched. */
    static CellWall wall;
    static const char *const SHAPE[] = { "###", "# #" };
    cellwall_begin(&wall, 500.0f, 2, vec2(0.0f, 0.0f), 0.0f, 3);
    CHECK(cellwall_add(&wall, 400.0f, SHAPE) == 0);
    CHECK(cellwall_hit_box(&wall, vec2(400.0f, 500.0f), vec2(10.0f, 10.0f), 1, true) == NULL);
}

int main(void)
{
    printf("test_poly2d\n");
    test_vector_pieces();
    test_builders();
    test_contains();
    test_overlap();
    test_circle();
    test_ray();
    test_points_inside();
    test_land_far();
    test_ground_stretches();
    test_no_spacing();
    return test_finish();
}
