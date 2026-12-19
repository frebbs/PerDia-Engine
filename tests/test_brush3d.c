/* =============================================================================
 * tests/test_brush3d.c: brush solids, movers, the brush grid and Quake's
 * movement, with no window
 *
 * physics/brush3d.h (boxes, cuts, prisms, faces, points inside, box
 * traces), physics/mover3d.h (brushes moved by an offset), physics/
 * brushgrid3d.h (the grid that picks the brushes near a move: it must give
 * exactly what a test of every brush gives) and physics/pmove3d.h (a body
 * walking, running, jumping, climbing stairs, crouching and flying through
 * a tiny world of brushes, through its trace callback).
 *
 * The test is built with every game, and test_common.h brings in that
 * game's own headers: names here carry a b3_ prefix so they never clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/brush3d.h"
#include "physics/brushgrid3d.h"
#include "physics/mover3d.h"
#include "physics/pmove3d.h"

static bool b3_near(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

static const Vec3 B3_HALF = { 0.4f, 0.9f, 0.4f };

/* ---- Brushes ------------------------------------------------------------------ */

/* A box's six faces cover its surface; points inside and out; a cut leaves
 * a ramp whose faces are still closed; a prism's box holds its corners. */
static void test_brush_shapes(void)
{
    Brush3 b;
    brush3_box(&b, vec3(0, 0, 0), vec3(2, 3, 4), 7);
    CHECK(b.plane_count == 6 && b.material == 7);
    Vec3 face[BRUSH3_MAX_FACE_POINTS];
    float area = 0.0f;
    for (int i = 0; i < b.plane_count; i++) {
        const int n = brush3_face(&b, i, face);
        CHECK(n == 4);
        area += brush3_polygon_area(face, n);
        for (int k = 0; k < n; k++) CHECK(brush3_contains(&b, face[k], -0.001f));
    }
    CHECK(b3_near(area, 2.0f * (2 * 3 + 2 * 4 + 3 * 4), 1e-3f));
    CHECK(brush3_contains(&b, vec3(1, 1, 1), 0.0f) && !brush3_contains(&b, vec3(3, 1, 1), 0.0f));
    CHECK(!brush3_contains(&b, vec3(1.95f, 1, 1), 0.1f));   /* inside, but not that deep */
    /* A ramp: a seventh plane, its faces all there. */
    brush3_box(&b, vec3(0, 0, 0), vec3(4, 2, 1), 0);
    CHECK(brush3_cut(&b, vec3(4, 2, 0), vec3(-2, 4, 0)));
    CHECK(b.plane_count == 7 && !brush3_cut(&b, vec3(0, 0, 0), vec3(0, 0, 0)));
    int faces = 0;
    for (int i = 0; i < b.plane_count; i++) faces += brush3_face(&b, i, face) >= 3;
    CHECK(faces == 5);   /* the top went: cut away whole */
    CHECK(!brush3_contains(&b, vec3(0.5f, 1.5f, 0.5f), 0.0f) && brush3_contains(&b, vec3(3.5f, 1.5f, 0.5f), 0.0f));
    /* A prism of 7 sides: the box round it fitted to its corners. */
    Brush3 rock;
    brush3_prism(&rock, vec3(0, 0, 0), 3.0f, 3.2f, 7, 0);
    const float corner = 3.0f / SDL_cosf(SDL_PI_F / 7.0f);
    CHECK(rock.plane_count == 9);
    CHECK(rock.maxs.x < corner - 0.01f && b3_near(rock.maxs.z, 3.0f, 1e-3f) && b3_near(rock.mins.z, -corner, 1e-3f));
}

/* Straight into a wall: stopped a hair short, its normal facing back;
 * inside: start_solid, all_solid if it stays. */
static void test_trace_wall(void)
{
    Brush3 b;
    brush3_box(&b, vec3(5, 0, -5), vec3(6, 3, 5), 0);
    Trace3 t;
    brush3_trace_begin(&t);
    brush3_trace_clip(&t, &b, 7, vec3(0, 1, 0), vec3(10, 1, 0), B3_HALF);
    brush3_trace_finish(&t, vec3(0, 1, 0), vec3(10, 1, 0));
    CHECK(t.hit == 7 && !t.start_solid);
    CHECK(b3_near(t.end.x, 4.6f - BRUSH3_TRACE_EPSILON, 1e-3f) && t.end.x < 4.6f);
    CHECK(b3_near(t.normal.x, -1.0f, 1e-6f));
    brush3_trace_begin(&t);
    brush3_trace_clip(&t, &b, 7, t.end, vec3_add(t.end, vec3(0, 0, 4)), B3_HALF);
    CHECK(t.fraction == 1.0f && t.hit == -1);   /* along it, a hair away: nothing */
    brush3_trace_begin(&t);
    brush3_trace_clip(&t, &b, 7, vec3(5.5f, 1, 0), vec3(9, 1, 0), B3_HALF);
    CHECK(t.start_solid && !t.all_solid && t.fraction == 1.0f);
    brush3_trace_begin(&t);
    brush3_trace_clip(&t, &b, 7, vec3(5.5f, 1, 0), vec3(5.5f, 1, 0.1f), B3_HALF);
    CHECK(t.all_solid && t.fraction == 0.0f);
    CHECK(brush3_trace_may_touch(&b, vec3(0, 1, 0), vec3(10, 1, 0), B3_HALF));
    CHECK(!brush3_trace_may_touch(&b, vec3(0, 1, 0), vec3(-10, 1, 0), B3_HALF));
}

/* Down onto a ramp: its slanted normal; past its top corner: the bevel. */
static void test_trace_ramp(void)
{
    Brush3 b;
    brush3_box(&b, vec3(0, 0, 0), vec3(4, 2, 4), 0);
    CHECK(brush3_cut(&b, vec3(4, 2, 0), vec3(-2, 4, 0)));   /* up towards +x */
    Trace3 t;
    brush3_trace_begin(&t);
    brush3_trace_clip(&t, &b, 0, vec3(2, 5, 2), vec3(2, -1, 2), B3_HALF);
    brush3_trace_finish(&t, vec3(2, 5, 2), vec3(2, -1, 2));
    CHECK(t.hit == 0 && t.normal.y > 0.8f && t.normal.y < 0.95f && t.normal.x < 0.0f);
    CHECK(b3_near(t.end.y - B3_HALF.y, 1.2f, 0.02f));   /* resting on the slope at its high edge, x = 2.4 */
    brush3_trace_begin(&t);
    brush3_trace_clip(&t, &b, 0, vec3(9, 1.0f, 2), vec3(3, 1.0f, 2), B3_HALF);
    brush3_trace_finish(&t, vec3(9, 1.0f, 2), vec3(3, 1.0f, 2));
    CHECK(b3_near(t.end.x, 4.4f, 0.01f) && b3_near(t.normal.x, 1.0f, 1e-6f));
}

/* ---- Movers ------------------------------------------------------------------- */

/* A mover moved by an offset is hit where it is now, as a brush built
 * there would be, with its own hit number; a passable one is not. */
/* An edge bevel (TD-024): the top half of an octahedron, four faces each
 * slanted on two axes. The edge between the faces facing (1,1,1) and
 * (1,1,-1) runs from the top (0,1,0) down to the corner (1,0,0). The solid
 * grown by the box has a face across that edge, facing (1,1,0), that no
 * face of the brush and no plane of its box gives: without it the grown
 * slanted faces meet farther out (x + y = 1.75 here instead of 1.5) and a
 * box passing close by the edge is stopped by nothing there. */
static void test_trace_edge_bevel(void)
{
    Brush3 b;
    brush3_box(&b, vec3(-1, 0, -1), vec3(1, 1, 1), 3);
    const Vec3 top = vec3(0, 1, 0);
    CHECK(brush3_cut(&b, top, vec3(1, 1, 1)) && brush3_cut(&b, top, vec3(-1, 1, 1)));
    CHECK(brush3_cut(&b, top, vec3(1, 1, -1)) && brush3_cut(&b, top, vec3(-1, 1, -1)));
    /* Its four slanted edges and four bottom edges each have one; an upright
     * prism has none (its edges run along an axis or lie on a face's plane). */
    CHECK(b.bevel_count == 8);
    Brush3 column;
    brush3_prism(&column, vec3(0, 0, 0), 1.0f, 2.0f, 8, 0);
    CHECK(column.bevel_count == 0);
    const Vec3 half = vec3(0.25f, 0.25f, 0.25f);
    /* Sliding past the edge, x + y = 1.625 all the way: just outside the
     * grown solid (1.5), the box touches nothing. */
    Trace3 t;
    Vec3 s = vec3(0.8125f, 0.8125f, 0), e = vec3(1.0f, 0.625f, 0);
    brush3_trace_begin(&t);
    brush3_trace_clip(&t, &b, 0, s, e, half);
    brush3_trace_finish(&t, s, e);
    CHECK(!t.start_solid && !t.all_solid && t.fraction == 1.0f && t.hit == -1);
    /* The same box fits where it stands (a trace with start == end). */
    brush3_trace_begin(&t);
    brush3_trace_clip(&t, &b, 0, s, s, half);
    CHECK(!t.start_solid && t.hit == -1);
    /* Moving straight at the edge: it stops on the edge's bevel, x + y =
     * 1.5 (a box corner touches the edge), and the normal is the bevel's. */
    s = vec3(2, 2, 0);
    e = vec3(0.5f, 0.5f, 0);
    brush3_trace_begin(&t);
    brush3_trace_clip(&t, &b, 0, s, e, half);
    brush3_trace_finish(&t, s, e);
    CHECK(t.hit == 0 && b3_near(t.end.x + t.end.y, 1.5f, 0.02f) && t.end.x + t.end.y > 1.5f);
    CHECK(b3_near(t.normal.x, SDL_sqrtf(0.5f), 1e-3f) && b3_near(t.normal.y, SDL_sqrtf(0.5f), 1e-3f) && b3_near(t.normal.z, 0.0f, 1e-3f));
    /* Bevels only ever touch the solid: every one keeps all the brush's
     * corners inside, and a point just inside a face is still inside them. */
    CHECK(brush3_contains(&b, vec3(0.45f, 0.45f, 0), 0.0f) && !brush3_contains(&b, vec3(0.55f, 0.55f, 0), 0.0f));
}

static void test_movers(void)
{
    Brush3 slab;
    brush3_box(&slab, vec3(-1, 0, 4.9f), vec3(1, 3, 5.1f), 3);
    Mover3 doors[2];
    mover3_init(&doors[0], &slab);
    mover3_init(&doors[1], &slab);
    doors[1].offset = vec3(0, 0, 3);   /* the second stands 3 m further on */
    CHECK(doors[0].shape.material == 3 && !doors[0].passable);
    CHECK(b3_near(mover3_slide_offset(vec3(0, 3.6f, 0), 0.5f).y, 1.8f, 1e-6f));
    CHECK(mover3_slide_offset(vec3(0, 3.6f, 0), 2.0f).y == 3.6f && mover3_slide_offset(vec3(0, 3.6f, 0), -1.0f).y == 0.0f);
    const Vec3 a = vec3(0, 1, 0), b = vec3(0, 1, 10);
    Trace3 t;
    brush3_trace_begin(&t);
    mover3_trace(&t, doors, 2, 100, a, b, B3_HALF);
    brush3_trace_finish(&t, a, b);
    CHECK(t.hit == 100 && mover3_index(t.hit, 100, 2) == 0 && b3_near(t.end.z, 4.5f, 0.01f));
    /* The first slid up out of the way: the second, 3 m on, is hit instead. */
    doors[0].offset = mover3_slide_offset(vec3(0, 3.6f, 0), 1.0f);
    brush3_trace_begin(&t);
    mover3_trace(&t, doors, 2, 100, a, b, B3_HALF);
    brush3_trace_finish(&t, a, b);
    CHECK(t.hit == 101 && mover3_index(t.hit, 100, 2) == 1 && b3_near(t.end.z, 7.5f, 0.01f));
    /* The same as a brush built where the mover stands now. */
    Brush3 moved;
    brush3_box(&moved, vec3(-1, 0, 7.9f), vec3(1, 3, 8.1f), 3);
    Trace3 u;
    brush3_trace_begin(&u);
    brush3_trace_clip(&u, &moved, 101, a, b, B3_HALF);
    CHECK(b3_near(u.fraction, t.fraction, 1e-5f) && u.hit == t.hit);
    doors[1].passable = true;
    brush3_trace_begin(&t);
    mover3_trace(&t, doors, 2, 100, a, b, B3_HALF);
    CHECK(t.fraction == 1.0f && t.hit == -1 && mover3_index(t.hit, 100, 2) == -1);
    CHECK(mover3_contains(&slab, vec3(0, 0, 3), vec3(0, 1, 8), 0.0f) && !mover3_contains(&slab, vec3(0, 0, 3), vec3(0, 1, 5), 0.0f));
    CHECK(mover3_point_solid(doors, 2, vec3(0, 4.6f, 5), 0.0f));    /* the first, up where it slid */
    CHECK(!mover3_point_solid(doors, 2, vec3(0, 1, 8), 0.0f));      /* the second is passable */
}

/* ---- The brush grid ----------------------------------------------------------- */

/* Every brush tested, in order: what the grid must match. */
static void b3_trace_every(const Brush3 *brushes, int count, Vec3 s, Vec3 e, Vec3 half, Trace3 *t)
{
    brush3_trace_begin(t);
    for (int i = 0; i < count && !t->all_solid; i++) {
        if (brush3_trace_may_touch(&brushes[i], s, e, half)) brush3_trace_clip(t, &brushes[i], i, s, e, half);
    }
    brush3_trace_finish(t, s, e);
}

/* Every field the same, to the bit (== on floats: no rounding allowed). */
static bool b3_same_trace(const Trace3 *a, const Trace3 *b)
{
    return a->fraction == b->fraction && a->end.x == b->end.x && a->end.y == b->end.y && a->end.z == b->end.z &&
           a->normal.x == b->normal.x && a->normal.y == b->normal.y && a->normal.z == b->normal.z && a->hit == b->hit &&
           a->start_solid == b->start_solid && a->all_solid == b->all_solid;
}

static float b3_rand(Uint64 *state, float lo, float hi)
{
    *state = *state * 6364136223846793005ULL + 1442695040888963407ULL;
    return lo + (hi - lo) * (float)(*state >> 40) / (float)(1 << 24);
}

/* A field of random crates and columns over a floor: the grid's traces are
 * the full scan's, bit for bit; brushes added after the build are found. */
static void test_brush_grid(void)
{
    static Brush3 brushes[400];   /* static: 400 brushes are big for the stack */
    static BrushGrid3 grid;
    Uint64 seed = 12345;
    int count = 0;
    brush3_box(&brushes[count++], vec3(-120, -1, -120), vec3(120, 0, 120), 0);   /* the floor: WIDE */
    while (count < 380) {
        /* One draw to a declarator: C does not say in which order a call's
         * arguments are worked out, so two draws inside vec3(...) could come
         * out swapped under another compiler. */
        const float px = b3_rand(&seed, -100, 100), pz = b3_rand(&seed, -100, 100);
        const Vec3 p = vec3(px, 0.0f, pz);
        const float r = b3_rand(&seed, 0.3f, 3.0f);
        if (count % 3 == 0) {
            const int sides = 3 + count % 8;
            brush3_prism(&brushes[count++], p, r, b3_rand(&seed, 1, 6), sides, 1);
        } else {
            brush3_box(&brushes[count++], vec3(p.x - r, 0, p.z - r), vec3(p.x + r, b3_rand(&seed, 0.5f, 4), p.z + r), 2);
        }
    }
    brushgrid3_build(&grid, brushes, count);
    CHECK(grid.built && grid.brush_count == count && grid.side_x > 1 && grid.side_z > 1);
    brush3_box(&brushes[count++], vec3(10, 0, 10), vec3(11, 3, 11), 5);   /* added after the build */
    bool same = true;
    int hits = 0;
    for (int k = 0; k < 2000; k++) {
        const float sx = b3_rand(&seed, -110, 110), sy = b3_rand(&seed, 0.95f, 3), sz = b3_rand(&seed, -110, 110);   /* in this order, as above */
        const Vec3 s = vec3(sx, sy, sz);
        Vec3 e = s;
        if (k % 50 != 0) {
            const float dx = b3_rand(&seed, -12, 12), dy = b3_rand(&seed, -2, 1), dz = b3_rand(&seed, -12, 12);
            e = vec3_add(s, vec3(dx, dy, dz));
        }
        Trace3 want, got;
        b3_trace_every(brushes, count, s, e, B3_HALF, &want);
        brush3_trace_begin(&got);
        brushgrid3_trace(&grid, brushes, count, s, e, B3_HALF, &got);
        brush3_trace_finish(&got, s, e);
        same = same && b3_same_trace(&want, &got);
        hits += want.hit >= 0;
    }
    CHECK(same && hits > 200);
    Trace3 t;
    brush3_trace_begin(&t);
    brushgrid3_trace(&grid, brushes, count, vec3(8, 1, 10.5f), vec3(14, 1, 10.5f), B3_HALF, &t);
    CHECK(t.hit == count - 1);   /* the late brush */
    /* The floors under a column: the grid gives what asking every brush gives, in the same order,
     * for a flat-only and for a ramps-too question, and the brush added after the build counts. */
    bool floors_same = true;
    int stacked = 0;
    for (int k = 0; k < 500; k++) {
        const float fx = b3_rand(&seed, -110, 110), fz = b3_rand(&seed, -110, 110);
        const float min_y = (k % 2 == 0) ? 0.7f : 0.99f;
        float want_tops[16], got_tops[16];
        int want_n = 0;
        for (int i = 0; i < count && want_n < 16; i++) {
            float top;
            if (brush3_top_at(&brushes[i], fx, fz, min_y, &top)) want_tops[want_n++] = top;
        }
        const int got_n = brushgrid3_floors(&grid, brushes, count, fx, fz, min_y, got_tops, 16);
        floors_same = floors_same && got_n == want_n;
        for (int i = 0; i < got_n && i < want_n; i++) floors_same = floors_same && got_tops[i] == want_tops[i];
        stacked += want_n > 1;
    }
    CHECK(floors_same && stacked > 10);
    float late_top[4];
    CHECK(brushgrid3_floors(&grid, brushes, count, 10.5f, 10.5f, 0.7f, late_top, 4) >= 2 && late_top[1] == 3.0f);   /* the floor (y 0), then the late box (y 3) */
    CHECK(brushgrid3_floors(&grid, brushes, count, 10.5f, 10.5f, 0.7f, late_top, 1) == 1);                  /* 'max' is kept */
    /* A set from a small box holds few brushes; walking it goes in order. */
    BrushSet3 set;
    brushset3_near(&grid, count, vec3(0, 0, 0), vec3(1, 0, 1), &set);
    int n = 0, last = -1;
    bool ordered = true;
    for (int i = brushset3_next(&set, 0); i >= 0; i = brushset3_next(&set, i + 1)) {
        ordered = ordered && i > last;
        last = i;
        n++;
    }
    CHECK(ordered && n >= 2 && n < count / 4 && brushset3_next(&set, 0) == 0);   /* the floor first */
    /* No brushes: unbuilt, and the set holds every brush there is. */
    static BrushGrid3 empty;
    brushgrid3_build(&empty, brushes, 0);
    CHECK(!empty.built && !brushgrid3_gather(&empty, 3, vec3(0, 0, 0), vec3(1, 0, 1), set.bits));
    brushset3_near(&empty, 3, vec3(0, 0, 0), vec3(1, 0, 1), &set);
    CHECK(brushset3_next(&set, 0) == 0 && brushset3_next(&set, 3) == -1);
}

/* More brushes than the first grids held (1024): 3000 small boxes in a field
 * and a floor, traces and floors through the grid equal the full scan, and
 * brushes numbered past 1024 (and past 2048) are the ones hit. */
static void test_brush_grid_large(void)
{
    enum { LARGE = 3000 };
    static Brush3 brushes[LARGE + 1];
    static BrushGrid3 grid;
    Uint64 seed = 777;
    int count = 0;
    brush3_box(&brushes[count++], vec3(-120, -1, -120), vec3(120, 0, 120), 0);
    while (count < LARGE) {
        const float px = b3_rand(&seed, -110, 110), pz = b3_rand(&seed, -110, 110);
        brush3_box(&brushes[count++], vec3(px, 0, pz), vec3(px + 0.8f, 2.0f, pz + 0.8f), 2);
    }
    brushgrid3_build(&grid, brushes, count);
    CHECK(grid.built && grid.brush_count == count);
    brush3_box(&brushes[count++], vec3(10, 0, 10), vec3(11, 3, 11), 5);   /* added after the build, number 3000 */
    bool same = true;
    int hits = 0, high_hits = 0;
    for (int k = 0; k < 2000; k++) {
        const float sx = b3_rand(&seed, -110, 110), sz = b3_rand(&seed, -110, 110);
        const Vec3 s = vec3(sx, 1.0f, sz);
        const float dx = b3_rand(&seed, -15, 15), dz = b3_rand(&seed, -15, 15);
        const Vec3 e = vec3_add(s, vec3(dx, 0.0f, dz));
        Trace3 want, got;
        b3_trace_every(brushes, count, s, e, B3_HALF, &want);
        brush3_trace_begin(&got);
        brushgrid3_trace(&grid, brushes, count, s, e, B3_HALF, &got);
        brush3_trace_finish(&got, s, e);
        same = same && b3_same_trace(&want, &got);
        hits += want.hit >= 0;
        high_hits += want.hit > 2048;
    }
    CHECK(same && hits > 200 && high_hits > 20);
    bool floors_same = true;
    for (int k = 0; k < 300; k++) {
        const float fx = b3_rand(&seed, -110, 110), fz = b3_rand(&seed, -110, 110);
        float want_tops[16], got_tops[16];
        int want_n = 0;
        for (int i = 0; i < count && want_n < 16; i++) {
            float top;
            if (brush3_top_at(&brushes[i], fx, fz, 0.7f, &top)) want_tops[want_n++] = top;
        }
        const int got_n = brushgrid3_floors(&grid, brushes, count, fx, fz, 0.7f, got_tops, 16);
        floors_same = floors_same && got_n == want_n;
        for (int i = 0; i < got_n && i < want_n; i++) floors_same = floors_same && got_tops[i] == want_tops[i];
    }
    CHECK(floors_same);
    /* A set walks the high numbers in order, and a small level's set holds only its own words. */
    BrushSet3 set;
    brushset3_near(&grid, count, vec3(-1000, 0, -1000), vec3(1000, 0, 1000), &set);   /* far too wide: every brush */
    int n = 0;
    for (int i = brushset3_next(&set, 0); i >= 0; i = brushset3_next(&set, i + 1)) n++;
    CHECK(n == count && set.words == (count + 63) / 64);
    brushset3_near(&grid, 5, vec3(-1000, 0, -1000), vec3(1000, 0, 1000), &set);
    CHECK(set.words == 1 && brushset3_next(&set, 0) == 0 && brushset3_next(&set, 5) == -1);
    /* Too many brushes for a grid: unbuilt, the full scan still serves. */
    static Brush3 many[BRUSHGRID3_MAX_BRUSHES + 1];
    for (int i = 0; i <= BRUSHGRID3_MAX_BRUSHES; i++) brush3_box(&many[i], vec3(0, 0, 0), vec3(1, 1, 1), 1);
    static BrushGrid3 over;
    brushgrid3_build(&over, many, BRUSHGRID3_MAX_BRUSHES + 1);
    CHECK(!over.built);
}

/* brush3_top_at: the top of a box, of a ramp (only where it is not too steep), a column the brush misses. */
static void test_brush_top(void)
{
    Brush3 box, ramp;
    float top = -7.0f;
    brush3_box(&box, vec3(0, 0, 0), vec3(2, 3, 4), 1);
    CHECK(brush3_top_at(&box, 1.0f, 1.0f, 0.99f, &top) && b3_near(top, 3.0f, 1e-5f));
    top = -7.0f;
    CHECK(!brush3_top_at(&box, 5.0f, 1.0f, 0.7f, &top) && top == -7.0f);   /* beside it: '*top' untouched */
    brush3_box(&ramp, vec3(0, 0, 0), vec3(4, 2, 4), 1);
    CHECK(brush3_cut(&ramp, vec3(0, 2, 0), vec3(0.5f, 1.0f, 0.0f)));   /* a slope falling to +x: top 2 - 0.5 x */
    CHECK(brush3_top_at(&ramp, 2.0f, 1.0f, 0.7f, &top) && b3_near(top, 1.0f, 1e-4f));
    top = -7.0f;
    CHECK(!brush3_top_at(&ramp, 2.0f, 1.0f, 0.95f, &top) && top == -7.0f);   /* 27 degrees: too steep for a flat-only question */
}

/* ---- Movement ----------------------------------------------------------------- */

/* A tiny world for pmove3: brushes, their grid, and one mover (a door). */
typedef struct B3World {
    Brush3     brushes[32];
    int        count;
    BrushGrid3 grid;
    Mover3     door;
} B3World;

enum { B3_DOOR_HIT = 1000 };

/* The trace callback: 'user' is the B3World (void *: pmove3 never looks at it). */
static void b3_world_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    const B3World *w = user;
    brush3_trace_begin(out);
    brushgrid3_trace(&w->grid, w->brushes, w->count, start, end, half, out);
    mover3_trace(out, &w->door, 1, B3_DOOR_HIT, start, end, half);
    brush3_trace_finish(out, start, end);
}

/* A floor 100 m square (top at y = 0), a wall to the north at z = 10, a
 * flight of five 0.4 m stairs going east from x = 10, a low roof over
 * x -5..-1, and a door (a mover) standing open, up out of the way. */
static void b3_world_build(B3World *w)
{
    SDL_memset(w, 0, sizeof *w);
    brush3_box(&w->brushes[w->count++], vec3(-50, -1, -50), vec3(50, 0, 50), 1);
    brush3_box(&w->brushes[w->count++], vec3(-50, 0, 10), vec3(50, 4, 11), 2);
    for (int i = 0; i < 5; i++) {
        const float x = 10.0f + 0.5f * (float)i;
        brush3_box(&w->brushes[w->count++], vec3(x, 0, -2), vec3(x + 0.5f, 0.4f * (float)(i + 1), 2), 3);
    }
    brush3_box(&w->brushes[w->count++], vec3(10 + 2.5f, 0, -2), vec3(45, 2.0f, 2), 3);   /* the landing */
    brush3_box(&w->brushes[w->count++], vec3(-5, 1.5f, -20), vec3(-1, 2.5f, -10), 4);   /* the low roof */
    brushgrid3_build(&w->grid, w->brushes, w->count);
    Brush3 slab;
    brush3_box(&slab, vec3(-3, 0, -30.1f), vec3(3, 3, -29.9f), 9);
    mover3_init(&w->door, &slab);
}

static void b3_steps(PmoveBody *b, const PmoveTuning *t, const PmoveWorld *w, const PmoveCmd *cmd, int ticks)
{
    for (int i = 0; i < ticks; i++) {
        b->prev_pos = b->pos;
        pmove3_tick(b, t, w, cmd, 1.0f / 60.0f);
    }
}

/* Standing, running, a wall, a jump: the Quake feel in numbers. */
static void test_pmove_walk(void)
{
    static B3World world;
    b3_world_build(&world);
    const PmoveWorld w = { b3_world_trace, &world };
    const PmoveTuning t = pmove3_default_tuning();
    CHECK(t.height > t.crouch_height && t.eye_height < t.height && t.move_speed > t.crouch_speed);
    CHECK(b3_near(pmove3_half(&t, false).y, 0.9f, 1e-6f) && b3_near(pmove3_centre(&t, vec3(0, 0, 0), true).y, 0.6f, 1e-6f));
    PmoveBody b;
    SDL_memset(&b, 0, sizeof b);
    pmove3_spawn(&b, &t, vec3(0, 0.5f, 0), 0.0f);
    CHECK(b.speed_scale == 1.0f && b.ground_hit == -1 && b.eye == t.eye_height);
    const PmoveCmd none = { 0 }, ahead = { .forward = 1.0f }, jump = { .jump = true };
    b3_steps(&b, &t, &w, &none, 120);
    CHECK(b.on_ground && b.ground_hit == 0 && b.pos.y >= 0.0f && b.pos.y < 0.01f);
    /* Running north: up to speed, then stopped by the wall at z = 10. */
    pmove3_spawn(&b, &t, vec3(0, 0.01f, -20), 0.0f);
    b3_steps(&b, &t, &w, &ahead, 60);
    CHECK(b3_near(pmove3_ground_speed(&b), t.move_speed, 0.05f));
    b3_steps(&b, &t, &w, &ahead, 180);
    CHECK(b.pos.z < 10.0f - t.half_width && b.pos.z > 10.0f - t.half_width - 0.02f && b.on_ground);
    b3_steps(&b, &t, &w, &none, 60);
    CHECK(pmove3_ground_speed(&b) < 0.01f);
    /* A jump rises speed^2 / 2 gravity. */
    pmove3_spawn(&b, &t, vec3(0, 0.01f, 0), 0.0f);
    b3_steps(&b, &t, &w, &none, 10);
    b3_steps(&b, &t, &w, &jump, 1);
    float top = 0.0f;
    for (int i = 0; i < 60 && !b.on_ground; i++) {
        b3_steps(&b, &t, &w, &none, 1);
        top = SDL_max(top, b.pos.y);
    }
    const float want = t.jump_speed * t.jump_speed / (2.0f * t.gravity);
    CHECK(b3_near(top, want, want * 0.05f) && b.on_ground);
    /* The speed scale outlives a spawn, and runs faster. */
    b.speed_scale = 1.5f;
    pmove3_spawn(&b, &t, vec3(30, 0.01f, -40), 0.0f);   /* clear of the door */
    b3_steps(&b, &t, &w, &ahead, 90);
    CHECK(b.speed_scale == 1.5f && b3_near(pmove3_ground_speed(&b), t.move_speed * 1.5f, 0.1f));
}

/* Stairs climbed to the landing; a roof crouched under; a shut door stops
 * it, with the door's own hit number underfoot when stood on; flying. */
static void test_pmove_stairs_crouch_fly(void)
{
    static B3World world;
    b3_world_build(&world);
    const PmoveWorld w = { b3_world_trace, &world };
    const PmoveTuning t = pmove3_default_tuning();
    PmoveBody b;
    SDL_memset(&b, 0, sizeof b);
    const PmoveCmd ahead = { .forward = 1.0f }, low = { .forward = 1.0f, .crouch = true }, none = { 0 };
    pmove3_spawn(&b, &t, vec3(7, 0.01f, 0), SDL_PI_F * 0.5f);   /* facing east, up the stairs */
    b3_steps(&b, &t, &w, &ahead, 90);
    CHECK(b3_near(b.pos.y, 2.0f, 0.02f) && b.on_ground && b.pos.x > 13.0f);
    CHECK(b.eye <= t.eye_height + 1e-4f);
    /* The roof (1.5 m up) over z -20..-10: crouched under it, it stays crouched. */
    pmove3_spawn(&b, &t, vec3(-3, 0.01f, -25), 0.0f);
    b3_steps(&b, &t, &w, &ahead, 60);
    CHECK(b.pos.z < -20.0f);
    b3_steps(&b, &t, &w, &low, 60);
    CHECK(b.crouched && b.pos.z > -19.5f && pmove3_ground_speed(&b) <= t.crouch_speed + 0.01f);
    b3_steps(&b, &t, &w, &none, 5);
    CHECK(b.crouched);
    CHECK(!pmove3_box_fits(&w, pmove3_centre(&t, b.pos, false), pmove3_half(&t, false)));
    b3_steps(&b, &t, &w, &ahead, 180);
    CHECK(!b.crouched && b.pos.z > -10.0f);
    /* The door: open (moved 3.6 m up), walked through; shut, it stops a body. */
    world.door.offset = vec3(0, 3.6f, 0);
    pmove3_spawn(&b, &t, vec3(0, 0.01f, -35), 0.0f);
    b3_steps(&b, &t, &w, &ahead, 60);
    CHECK(b.pos.z > -29.0f);
    world.door.offset = vec3(0, 0, 0);
    pmove3_spawn(&b, &t, vec3(0, 0.01f, -35), 0.0f);
    b3_steps(&b, &t, &w, &ahead, 60);
    CHECK(b.pos.z < -30.1f - t.half_width + 0.01f);
    pmove3_spawn(&b, &t, vec3(0, 3.5f, -30), 0.0f);   /* dropped onto its top */
    b3_steps(&b, &t, &w, &none, 30);
    CHECK(b.on_ground && b.ground_hit == B3_DOOR_HIT && b3_near(b.pos.y, 3.0f, 0.02f));
    /* Flying: along the view, through the wall. */
    pmove3_spawn(&b, &t, vec3(0, 1, 0), 0.0f);
    for (int i = 0; i < 120; i++) pmove3_fly(&b, &t, &ahead, 1.0f / 60.0f);
    CHECK(b.pos.z > 12.0f && !b.on_ground && b.ground_hit == -1 && b3_near(b.pos.y, 1.0f, 1e-4f));
}

int main(void)
{
    printf("test_brush3d\n");
    test_brush_shapes();
    test_trace_wall();
    test_trace_ramp();
    test_trace_edge_bevel();
    test_movers();
    test_brush_top();
    test_brush_grid();
    test_brush_grid_large();
    test_pmove_walk();
    test_pmove_stairs_crouch_fly();
    return test_finish();
}
