/* =============================================================================
 * tests/test_block3d_rays.c: rays and bodies in a block grid
 *                            (physics/block3d_ray.h, block3d_sweep.h,
 *                            block3d_trace.h), headless
 *
 * The ray walk against a brute-force reference (every cell of the ray's box
 * given its own interval of time, by the same per-wall formula) over
 * thousands of seeded rays, many of them degenerate: starts on walls, edges
 * and corners, directions along the axes and the diagonals, lengths of 0,
 * every filter; exact corner and face cases by hand; the world's floor, an
 * unloaded edge and the end of the Sint32 range. The same rays and sweeps
 * in a world moved two thousand million cells out (both ways) give the same
 * bits. The box sweep against a brute-force reference (each solid cell's
 * own time of first overlap, and the path cut into small steps, none inside
 * anything); seams, touching and sunk boxes, corners, start and all solid,
 * 1000 m/s. The walking body (pmove3d) in block rooms: thousands of ticks
 * slid along floors and walls of separate cells across section and column
 * borders never slow it or sink it; it steps up a block (with a step over 1
 * m) or is stopped (the default 0.55 m) and jumps up; a ceiling stops a
 * jump; a fall lands; the same run twice, on a copied grid, and far out,
 * gives the same bytes. The questions: overlap, cells, standing on and in,
 * the nearest free place.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/block3d.h"
#include "physics/block3d_kinds.h"
#include "physics/block3d_ray.h"
#include "physics/block3d_sweep.h"
#include "physics/block3d_trace.h"
#include "physics/pmove3d.h"

enum { K_AIR, K_STONE, K_WATER, K_FLOWER, K_GLASS, K_COUNT };

static const Block3Kind KINDS[K_COUNT] = {
    [K_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [K_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15 },
    [K_WATER] = { .name = "water", .flags = BLOCK3_LIQUID | BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2 },
    [K_FLOWER] = { .name = "flower", .flags = BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CUTOUT },
    [K_GLASS] = { .name = "glass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CLEAR },
};

static Block3Draft g_draft;   /* 512 KB: static, never on the stack */

/* The far worlds: columns moved this far out (cells: 16 times as far), inside the grid's range. */
static const Sint32 FAR_COLUMNS = 134217000;

/* A small deterministic number stream. */
static Uint32 next(Uint64 *state)
{
    *state = *state * 6364136223846793005ull + 1442695040888963407ull;
    return (Uint32)(*state >> 33);
}

/* A float in [lo, hi). */
static float rnd(Uint64 *state, float lo, float hi)
{
    return lo + (hi - lo) * (float)(next(state) & 0xFFFFFFu) / 16777216.0f;
}

/* A grid of side x side columns from column (cx0, cz0), empty, all loaded
 * (the caller frees it), its floor, outside and top as given. */
static Block3Grid *make_world(Sint32 cx0, Sint32 cz0, int side, Sint32 y_min, Uint32 sections, Uint32 pages, Block3Cell below,
                              Block3Cell unloaded, Block3Cell above)
{
    Block3Config cfg = block3_config(y_min, sections, (Uint32)(side * side), pages);
    cfg.below = below;
    cfg.unloaded = unloaded;
    cfg.above = above;
    Block3Grid *g = SDL_malloc(block3_bytes(&cfg));
    if (g == NULL) return NULL;
    if (!block3_init(g, block3_bytes(&cfg), &cfg)) {
        SDL_free(g);
        return NULL;
    }
    for (int i = 0; i < side * side; i++) {
        block3_draft_begin(&g_draft, &cfg, cx0 + i % side, cz0 + i / side);
        block3_column_load_draft(g, &g_draft, false);
    }
    return g;
}

static Block3Frame frame_of(const Block3Grid *g, Block3Pos origin)
{
    return (Block3Frame){ g, KINDS, K_COUNT, origin };
}

/* ---- The ray against a brute-force reference ------------------------------------- */

/* The cells of the random world, by their place from its corner. */
static Block3Cell pattern(Sint32 lx, Sint32 ly, Sint32 lz)
{
    Uint64 h = ((Uint64)(Uint32)lx * 0x9E3779B97F4A7C15ull) ^ ((Uint64)(Uint32)ly * 0xC2B2AE3D27D4EB4Full) ^
               ((Uint64)(Uint32)lz * 0x165667B19E3779F9ull);
    h ^= h >> 29;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 32;
    const Uint32 r = (Uint32)(h % 100u);
    return r < 6 ? K_STONE : r < 8 ? K_WATER : r < 9 ? K_FLOWER : r < 10 ? K_GLASS : K_AIR;
}

/* A 4 x 4 column world (64 x 64 cells, from cell (x0, z0)), y -32 .. 31,
 * the pattern in y -16 .. 15, stone below. */
static Block3Grid *pattern_world(Sint32 x0, Sint32 z0)
{
    Block3Grid *g = make_world(block3_floor16(x0), block3_floor16(z0), 4, -32, 4, 2048, K_STONE, 0, 0);
    if (g == NULL) return NULL;
    for (Sint32 y = -16; y < 16; y++)
        for (Sint32 z = 0; z < 64; z++)
            for (Sint32 x = 0; x < 64; x++) {
                const Block3Cell c = pattern(x, y, z);
                if (c != 0) block3_set(g, x0 + x, y, z0 + z, c);
            }
    return g;
}

/* One axis of the reference, set up by the walk's own rule. */
typedef struct RefAxis {
    Sint64 i0;
    double frac, u;
} RefAxis;

static void ref_axis(RefAxis *a, Sint32 origin, double p, double u)
{
    const double fl = SDL_floor(p);
    a->i0 = (Sint64)origin + (Sint64)fl;
    a->frac = p - fl;
    a->u = u;
    if (u < 0.0 && a->frac == 0.0) {
        a->i0 -= 1;
        a->frac = 1.0;
    }
}

/* The times the ray is in layer c along this axis: [*enter, *exit). False when never. */
static bool ref_interval(const RefAxis *a, Sint64 c, double *enter, double *exit)
{
    const double NEVER = 1.0e300;
    if (a->u == 0.0) {
        *enter = -NEVER;
        *exit = NEVER;
        return c == a->i0;
    }
    const Sint64 n = a->u > 0.0 ? c - a->i0 : a->i0 - c;
    if (n < 0) return false;
    if (a->u > 0.0) {
        *enter = n == 0 ? -NEVER : ((double)n - a->frac) / a->u;
        *exit = ((double)(n + 1) - a->frac) / a->u;
    } else {
        *enter = n == 0 ? -NEVER : ((double)(n - 1) + a->frac) / -a->u;
        *exit = ((double)n + a->frac) / -a->u;
    }
    return true;
}

/* The reference's face for a hit cell entered by the axes in 'mask'. */
static int ref_face(const Block3Frame *f, const Block3Filter *filter, Block3Pos cell, const RefAxis ax[3], Uint32 mask)
{
    static const int ORDER[3] = { 1, 0, 2 };
    int first = -1, count = 0;
    for (int a = 0; a < 3; a++) count += (mask >> a) & 1u;
    for (int i = 0; i < 3; i++) {
        const int a = ORDER[i];
        if (!(mask & (1u << a))) continue;
        const int face = a * 2 + (ax[a].u > 0.0 ? 0 : 1);
        if (count == 1) return face;
        if (first < 0) first = face;
        const Block3Pos b = block3_face_step(cell, face);
        if (!block3_filter_accepts(f, filter, block3_get(f->grid, b.x, b.y, b.z))) return face;
    }
    return first;
}

/* Every cell of the ray's box, each tested by its own interval. */
static Block3Ray ref_ray(const Block3Frame *f, Vec3 from, Vec3 dir, float length, const Block3Filter *filter)
{
    Block3Ray out;
    SDL_memset(&out, 0, sizeof out);
    out.face = -1;
    const double dx = dir.x, dy = dir.y, dz = dir.z;
    const double dl = SDL_sqrt(dx * dx + dy * dy + dz * dz);
    double len = SDL_clamp((double)length, 0.0, (double)BLOCK3_RAY_MAX);
    const double u[3] = { dl > 0.0 ? dx / dl : 0.0, dl > 0.0 ? dy / dl : 0.0, dl > 0.0 ? dz / dl : 0.0 };
    if (dl == 0.0) len = 0.0;
    const double p[3] = { from.x, from.y, from.z };
    const Sint32 origin[3] = { f->origin.x, f->origin.y, f->origin.z };
    RefAxis ax[3];
    Sint64 lo[3], hi[3];
    for (int a = 0; a < 3; a++) {
        ref_axis(&ax[a], origin[a], p[a], u[a]);
        const double e = p[a] + u[a] * len;
        lo[a] = (Sint64)origin[a] + (Sint64)SDL_floor(SDL_min(p[a], e)) - 1;
        hi[a] = (Sint64)origin[a] + (Sint64)SDL_floor(SDL_max(p[a], e)) + 1;
    }
    double best = 1.0e300;
    Sint64 c[3];
    for (c[1] = lo[1]; c[1] <= hi[1]; c[1]++)
        for (c[2] = lo[2]; c[2] <= hi[2]; c[2]++)
            for (c[0] = lo[0]; c[0] <= hi[0]; c[0]++) {
                double en[3], ex[3], e = -1.0e300, x = 1.0e300;
                bool ok = true;
                for (int a = 0; a < 3; a++) {
                    ok = ok && ref_interval(&ax[a], c[a], &en[a], &ex[a]);
                    e = SDL_max(e, en[a]);
                    x = SDL_min(x, ex[a]);
                }
                const bool start = c[0] == ax[0].i0 && c[1] == ax[1].i0 && c[2] == ax[2].i0;
                if (!ok || !(start || (e < x && e < len))) continue;
                const Block3Cell v = block3_get(f->grid, (Sint32)c[0], (Sint32)c[1], (Sint32)c[2]);
                if (!block3_filter_accepts(f, filter, v)) continue;
                const double t = start ? 0.0 : e;
                if (t >= best) continue;
                best = t;
                out.hit = true;
                out.inside = start;
                out.value = v;
                out.cell = (Block3Pos){ (Sint32)c[0], (Sint32)c[1], (Sint32)c[2] };
                Uint32 mask = 0;
                for (int a = 0; a < 3; a++) mask |= (!start && en[a] == e) ? 1u << a : 0u;
                out.face = start ? -1 : ref_face(f, filter, out.cell, ax, mask);
                out.before = block3_face_step(out.cell, out.face);
                out.distance = (float)t;
            }
    if (!out.hit) out.distance = (float)len;
    return out;
}

static float pick_coord(Uint64 *r, float lo, float hi)
{
    const float whole = SDL_floorf(rnd(r, lo, hi));
    switch (next(r) % 5) {
    case 0: return whole;
    case 1: return whole + 0.5f;
    case 2: return whole + 1.0f / 1024.0f;
    default: return rnd(r, lo, hi);
    }
}

static float pick_dir(Uint64 *r)
{
    switch (next(r) % 6) {
    case 0: return 0.0f;
    case 1: return 1.0f;
    case 2: return -1.0f;
    case 3: return (next(r) & 1) ? 0.5f : -0.5f;
    default: return rnd(r, -1.0f, 1.0f);
    }
}

static const Uint32 GLASS_MASK[BLOCK3_MAX_KINDS / 32] = { 1u << K_GLASS };

static const Block3Filter *pick_filter(Uint32 i)
{
    static const Block3Filter NOT_AIR = { BLOCK3_STOP_NOT_AIR, 0, NULL };
    static const Block3Filter LIQUID = { BLOCK3_STOP_FLAGS, BLOCK3_LIQUID, NULL };
    static const Block3Filter GLASS = { BLOCK3_STOP_KINDS, 0, GLASS_MASK };
    const Block3Filter *list[4] = { NULL, &NOT_AIR, &LIQUID, &GLASS };
    return list[i % 4];
}

static bool same_ray_answer(const Block3Ray *a, const Block3Ray *b)
{
    return a->hit == b->hit && a->inside == b->inside && a->value == b->value && a->face == b->face &&
           a->distance == b->distance && (!a->hit || (SDL_memcmp(&a->cell, &b->cell, sizeof a->cell) == 0 &&
                                                      SDL_memcmp(&a->before, &b->before, sizeof a->before) == 0));
}

static void test_ray_reference(void)
{
    Block3Grid *g = pattern_world(-32, -32);
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    Uint64 r = 77;
    int bad = 0, hits = 0, inside = 0, corners = 0;
    for (Uint32 i = 0; i < 4000; i++) {
        const Vec3 from = vec3(pick_coord(&r, -26, 26), pick_coord(&r, -14, 14), pick_coord(&r, -26, 26));
        const Vec3 dir = vec3(pick_dir(&r), pick_dir(&r), pick_dir(&r));
        const Uint32 lk = next(&r) % 4;
        const float len = lk == 0 ? 0.0f : lk == 1 ? (float)(1 + next(&r) % 10) : rnd(&r, 0.0f, 10.0f);
        const Block3Filter *filter = pick_filter(i);
        const Block3Ray a = block3_ray(&f, from, dir, len, filter);
        const Block3Ray b = ref_ray(&f, from, dir, len, filter);
        if (!same_ray_answer(&a, &b)) {
            if (bad++ < 5)
                fprintf(stderr, "ray %u: (%g %g %g) dir (%g %g %g) len %g: walk %d face %d d %.9g (%d %d %d), ref %d face %d d %.9g (%d %d %d)\n",
                        i, (double)from.x, (double)from.y, (double)from.z, (double)dir.x, (double)dir.y, (double)dir.z, (double)len,
                        a.hit, a.face, (double)a.distance, a.cell.x, a.cell.y, a.cell.z, b.hit, b.face, (double)b.distance,
                        b.cell.x, b.cell.y, b.cell.z);
            continue;
        }
        hits += a.hit;
        inside += a.inside;
        corners += a.hit && !a.inside && (a.point.x == SDL_floorf(a.point.x)) + (a.point.y == SDL_floorf(a.point.y)) +
                                                 (a.point.z == SDL_floorf(a.point.z)) >= 2;
        /* The point is on the face's own plane, and on the ray. */
        if (a.hit && !a.inside) {
            const int fa = a.face / 2;
            const float on = fa == 0 ? a.point.x : fa == 1 ? a.point.y : a.point.z;
            const Sint32 cell = fa == 0 ? a.cell.x : fa == 1 ? a.cell.y : a.cell.z;
            CHECK(on == (float)(cell + ((a.face & 1) ? 1 : 0)));
        }
    }
    CHECK(bad == 0);
    CHECK(hits > 800 && inside > 50 && corners > 5);   /* the degenerate cases were really met */
    SDL_free(g);
}

/* ---- Exact cases by hand ------------------------------------------------------------ */

static void test_ray_exact_cases(void)
{
    Block3Grid *g = make_world(-1, -1, 2, -16, 2, 64, K_STONE, 0, 0);
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    block3_set(g, 1, 0, 0, K_STONE);   /* beside the corner the ray passes through */
    block3_set(g, 2, 2, 0, K_STONE);
    /* Through the corner (1, 1): (1, 0) is only touched at a point, not hit. */
    Block3Ray r = block3_ray(&f, vec3(0.5f, 0.5f, 0.5f), vec3(1, 1, 0), 10.0f, NULL);
    CHECK(r.hit && r.cell.x == 2 && r.cell.y == 2 && r.face == BLOCK3_FACE_DOWN && r.before.y == 1);
    CHECK(r.point.x == 2.0f && r.point.y == 2.0f && r.point.z == 0.5f && r.visited == 3);
    CHECK(r.distance == (float)(1.5 * SDL_sqrt(2.0)));
    /* Along the plane y = 1 over a floor at y = 0: the ray is in the layer above, and misses the floor. */
    block3_fill(g, (Block3Pos){ -16, -1, -16 }, (Block3Pos){ 15, 0, 15 }, K_STONE);
    block3_set(g, 1, 0, 0, 0);
    r = block3_ray(&f, vec3(-8.0f, 1.0f, 0.5f), vec3(1, 0, 0), 10.0f, NULL);
    CHECK(!r.hit && r.distance == 10.0f);
    /* A direction of -0 is along the plane too, not down into it. */
    r = block3_ray(&f, vec3(-8.0f, 1.0f, 0.5f), vec3(1, -0.0f, 0), 3.0f, NULL);
    CHECK(!r.hit);
    r = block3_ray(&f, vec3(0.5f, 3.0f, 0.5f), vec3(0, -1, 0), 10.0f, NULL);   /* straight down onto the floor */
    CHECK(r.hit && r.cell.y == 0 && r.face == BLOCK3_FACE_UP && r.point.y == 1.0f && r.distance == 2.0f && r.before.y == 1);
    /* On a wall going down the axis: the start is the cell below it. */
    r = block3_ray(&f, vec3(0.5f, 1.0f, 0.5f), vec3(0, -1, 0), 0.5f, NULL);
    CHECK(r.hit && r.inside && r.cell.y == 0 && r.distance == 0.0f && r.face == BLOCK3_FACE_NONE);
    r = block3_ray(&f, vec3(0.5f, 1.0f, 0.5f), vec3(0, 1, 0), 0.5f, NULL);
    CHECK(!r.hit && r.visited == 1);
    /* Length 0 and direction 0: the start cell only. */
    r = block3_ray(&f, vec3(0.5f, 0.5f, 0.5f), vec3(0, 0, 0), 9.0f, NULL);
    CHECK(r.hit && r.inside && r.visited == 1);
    r = block3_ray(&f, vec3(0.5f, 1.5f, 0.5f), vec3(0, -1, 0), 0.0f, NULL);
    CHECK(!r.hit && r.visited == 1 && r.distance == 0.0f);
    /* The world's floor ('below', stone) and its edge (unloaded: air). */
    r = block3_ray(&f, vec3(5.5f, 10.0f, 5.5f), vec3(0, -1, 0), 100.0f, &(Block3Filter){ BLOCK3_STOP_KINDS, 0, GLASS_MASK });
    CHECK(!r.hit && r.distance == 100.0f);
    block3_fill(g, (Block3Pos){ -16, -16, -16 }, (Block3Pos){ 15, 0, 15 }, 0);
    r = block3_ray(&f, vec3(5.5f, 10.0f, 5.5f), vec3(0, -1, 0), 100.0f, NULL);
    CHECK(r.hit && r.cell.y == -17 && r.value == K_STONE && r.point.y == -16.0f);
    r = block3_ray(&f, vec3(5.5f, 0.5f, 5.5f), vec3(1, 0, 0), 100.0f, &(Block3Filter){ BLOCK3_STOP_NOT_AIR, 0, NULL });
    CHECK(!r.hit);
    /* NaN gives nothing. */
    r = block3_ray(&f, vec3(SDL_sqrtf(-1.0f), 0, 0), vec3(1, 0, 0), 5.0f, NULL);
    CHECK(!r.hit && r.visited == 0);
    SDL_free(g);
}

/* An unloaded edge that is solid, and the end of the Sint32 range. */
static void test_ray_edges(void)
{
    Block3Grid *g = make_world(0, 0, 1, -16, 2, 32, 0, K_STONE, 0);
    REQUIRE(g != NULL);
    Block3Frame f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    Block3Ray r = block3_ray(&f, vec3(8.5f, 0.5f, 8.5f), vec3(1, 0, 0), 50.0f, NULL);
    CHECK(r.hit && r.cell.x == 16 && r.face == BLOCK3_FACE_WEST && r.point.x == 16.0f && r.before.x == 15);
    SDL_free(g);
    /* A solid top (the config's 'above'): a ray up meets it, and so does a box. */
    g = make_world(0, 0, 1, -16, 2, 32, 0, 0, K_STONE);
    REQUIRE(g != NULL);
    f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    r = block3_ray(&f, vec3(8.5f, 0.5f, 8.5f), vec3(0, 1, 0), 100.0f, NULL);
    CHECK(r.hit && r.cell.y == 16 && r.face == BLOCK3_FACE_DOWN && r.point.y == 16.0f && r.before.y == 15);
    const Block3Sweep up = block3_sweep(&f, vec3(8.5f, 5.0f, 8.5f), vec3(8.5f, 40.0f, 8.5f), vec3(0.4f, 0.9f, 0.4f));
    CHECK(up.hit && up.face == BLOCK3_FACE_DOWN && SDL_fabsf(up.end.y - (16.0f - 0.9f - BLOCK3_SWEEP_GAP)) < 1.0e-5f);
    SDL_free(g);
    g = make_world(0, 0, 1, -16, 2, 32, 0, 0, 0);
    REQUIRE(g != NULL);
    f = frame_of(g, (Block3Pos){ SDL_MAX_SINT32 - 10, 0, 0 });
    r = block3_ray(&f, vec3(0.5f, 0.5f, 0.5f), vec3(1, 0, 0), 100.0f, NULL);
    CHECK(!r.hit && r.cell.x == SDL_MAX_SINT32 && r.distance == 10.5f);
    f = frame_of(g, (Block3Pos){ SDL_MIN_SINT32 + 10, 0, 0 });
    r = block3_ray(&f, vec3(0.5f, 0.5f, 0.5f), vec3(-1, 0, 0), 100.0f, NULL);
    CHECK(!r.hit && r.cell.x == SDL_MIN_SINT32 && r.distance == 10.5f);
    SDL_free(g);
}

/* The same rays two thousand million cells out, either way: the same bits. */
static void test_ray_far(void)
{
    Block3Grid *near = pattern_world(-32, -32);
    const Sint32 k = FAR_COLUMNS * 16;
    Block3Grid *east = pattern_world(k - 32, -k - 32);
    Block3Grid *west = pattern_world(-k - 32, k - 32);
    REQUIRE(near != NULL && east != NULL && west != NULL);
    const Block3Frame fn = frame_of(near, (Block3Pos){ 0, 0, 0 });
    const Block3Frame fe = frame_of(east, (Block3Pos){ k, 0, -k });
    const Block3Frame fw = frame_of(west, (Block3Pos){ -k, 0, k });
    Uint64 r = 5;
    int bad = 0;
    for (Uint32 i = 0; i < 1500; i++) {
        const Vec3 from = vec3(pick_coord(&r, -26, 26), pick_coord(&r, -14, 14), pick_coord(&r, -26, 26));
        const Vec3 dir = vec3(pick_dir(&r), pick_dir(&r), pick_dir(&r));
        const float len = rnd(&r, 0.0f, 40.0f);
        const Block3Ray a = block3_ray(&fn, from, dir, len, pick_filter(i));
        Block3Ray b = block3_ray(&fe, from, dir, len, pick_filter(i));
        Block3Ray c = block3_ray(&fw, from, dir, len, pick_filter(i));
        b.cell.x -= k, b.cell.z += k, b.before.x -= k, b.before.z += k;
        c.cell.x += k, c.cell.z -= k, c.before.x += k, c.before.z -= k;
        bad += SDL_memcmp(&a, &b, sizeof a) != 0 || SDL_memcmp(&a, &c, sizeof a) != 0;
    }
    CHECK(bad == 0);
    SDL_free(near);
    SDL_free(east);
    SDL_free(west);
}

/* ---- The sweep against a brute-force reference ------------------------------------- */

/* The time a box (centre s, half h, moving d; frame = world) first overlaps
 * cell c, and the axis it comes in by (y, x, z first on a tie). False when never. */
static bool ref_cell_entry(const double s[3], const double h[3], const double d[3], const Sint64 c[3], double *when, int *axis)
{
    static const int ORDER[3] = { 1, 0, 2 };
    double e[3], x = 1.0e300, best = -1.0e300;
    for (int a = 0; a < 3; a++) {
        const double lo = s[a] - h[a], hi = s[a] + h[a], cc = (double)c[a];
        double en, ex;
        if (d[a] > 0.0) {
            en = (cc - hi) / d[a];
            ex = (cc + 1.0 - lo) / d[a];
        } else if (d[a] < 0.0) {
            en = (lo - (cc + 1.0)) / -d[a];
            ex = (hi - cc) / -d[a];
        } else {
            if (!(cc < hi && cc + 1.0 > lo)) return false;
            en = -1.0e300;
            ex = 1.0e300;
        }
        e[a] = en;
        x = SDL_min(x, ex);
        best = SDL_max(best, en);
    }
    if (!(best < x) || x <= 0.0) return false;   /* never, or only before the start */
    for (int i = 0; i < 3; i++)
        if (e[ORDER[i]] == best) {
            *axis = ORDER[i];
            break;
        }
    *when = best;
    return true;
}

static bool solid_at(const Block3Grid *g, Sint64 x, Sint64 y, Sint64 z)
{
    return block3_is_solid(KINDS, K_COUNT, block3_get(g, (Sint32)x, (Sint32)y, (Sint32)z));
}

/* Whether a box (centre c, half h) overlaps a solid cell by more than 'by' on every axis. */
static bool ref_overlaps(const Block3Grid *g, const double c[3], const double h[3], double by)
{
    Sint64 lo[3], hi[3];
    for (int a = 0; a < 3; a++) {
        lo[a] = (Sint64)SDL_floor(c[a] - h[a] + by);
        hi[a] = (Sint64)SDL_ceil(c[a] + h[a] - by) - 1;
    }
    for (Sint64 y = lo[1]; y <= hi[1]; y++)
        for (Sint64 z = lo[2]; z <= hi[2]; z++)
            for (Sint64 x = lo[0]; x <= hi[0]; x++)
                if (solid_at(g, x, y, z)) return true;
    return false;
}

/* The first overlap of the move with any solid cell of its box: its time (1e300: none by t = 1). */
static double ref_first_touch(const Block3Grid *g, const double s[3], const double h[3], const double d[3], int *axis)
{
    Sint64 lo[3], hi[3];
    for (int a = 0; a < 3; a++) {
        lo[a] = (Sint64)SDL_floor(SDL_min(s[a], s[a] + d[a]) - h[a]) - 1;
        hi[a] = (Sint64)SDL_floor(SDL_max(s[a], s[a] + d[a]) + h[a]) + 1;
    }
    double best = 1.0e300;
    Sint64 c[3];
    for (c[1] = lo[1]; c[1] <= hi[1]; c[1]++)
        for (c[2] = lo[2]; c[2] <= hi[2]; c[2]++)
            for (c[0] = lo[0]; c[0] <= hi[0]; c[0]++) {
                double t;
                int ax;
                if (!solid_at(g, c[0], c[1], c[2]) || !ref_cell_entry(s, h, d, c, &t, &ax) || t > 1.0 || t >= best) continue;
                best = t;
                *axis = ax;
            }
    return best;
}

/* A random free start, half size and move (degenerate ones by hand, below). */
static void pick_sweep(const Block3Grid *g, Uint64 *r, Vec3 *start, Vec3 *half, Vec3 *move)
{
    const Uint32 kind = next(r) % 3;
    *half = kind == 0 ? vec3(0.4f, 0.9f, 0.4f) : kind == 1 ? vec3(0, 0, 0) : vec3(rnd(r, 0, 1.2f), rnd(r, 0, 1.2f), rnd(r, 0, 1.2f));
    for (int tries = 0; tries < 200; tries++) {
        *start = vec3(rnd(r, -24, 24), rnd(r, -12, 12), rnd(r, -24, 24));
        const double c[3] = { start->x, start->y, start->z }, h[3] = { half->x + 0.05, half->y + 0.05, half->z + 0.05 };
        if (!ref_overlaps(g, c, h, 0.0)) break;
    }
    const float len = rnd(r, 0.2f, 6.0f);
    switch (next(r) % 3) {
    case 0: {   /* along one axis */
        const Uint32 a = next(r) % 3;
        const float sgn = (next(r) & 1) ? len : -len;
        *move = vec3(a == 0 ? sgn : 0, a == 1 ? sgn : 0, a == 2 ? sgn : 0);
        break;
    }
    case 1: *move = vec3(rnd(r, -1, 1) * len, 0.0f, rnd(r, -1, 1) * len); break;   /* level */
    default: *move = vec3(rnd(r, -1, 1) * len, rnd(r, -1, 1) * len, rnd(r, -1, 1) * len); break;
    }
}

/* One sweep checked against the reference; false on a fault. */
static bool sweep_matches(const Block3Grid *g, const Block3Sweep *sw, Vec3 start, Vec3 half, Vec3 move)
{
    const double s[3] = { start.x, start.y, start.z }, h[3] = { half.x, half.y, half.z };
    const double d[3] = { (double)(start.x + move.x) - start.x, (double)(start.y + move.y) - start.y, (double)(start.z + move.z) - start.z };
    int axis = -1;
    const double t_ref = ref_first_touch(g, s, h, d, &axis);
    if (sw->start_solid || sw->all_solid) return false;   /* every start is free by 0.05 m */
    double t_sweep = 2.0;
    if (sw->hit) {
        const int a = sw->face / 2;
        t_sweep = (double)sw->fraction + (double)BLOCK3_SWEEP_GAP / SDL_fabs(d[a]);
        if (d[a] == 0.0 || (d[a] > 0.0) != (sw->face % 2 == 0)) return false;   /* faces the box */
    }
    if (t_ref <= 1.0) {
        if (!sw->hit || SDL_fabs(t_sweep - t_ref) > 2.0e-6 * SDL_max(1.0, t_ref)) return false;
    } else if (sw->hit && t_sweep < 1.0 - 1.0e-6) {
        return false;
    }
    /* Small steps up to where it stopped: never inside anything (no tunnelling). */
    for (int i = 0; i <= 64; i++) {
        const double k = (double)sw->fraction * i / 64.0;
        const double c[3] = { s[0] + d[0] * k, s[1] + d[1] * k, s[2] + d[2] * k };
        if (ref_overlaps(g, c, h, 1.0e-6)) return false;
    }
    const double e[3] = { sw->end.x, sw->end.y, sw->end.z };
    return !ref_overlaps(g, e, h, 1.0e-6);
}

static void test_sweep_reference(void)
{
    Block3Grid *g = pattern_world(-32, -32);
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    Uint64 r = 1234;
    int bad = 0, hits = 0;
    for (Uint32 i = 0; i < 1500; i++) {
        Vec3 start, half, move;
        pick_sweep(g, &r, &start, &half, &move);
        const Block3Sweep sw = block3_sweep(&f, start, vec3_add(start, move), half);
        if (!sweep_matches(g, &sw, start, half, move)) {
            if (bad++ < 5)
                fprintf(stderr, "sweep %u: (%g %g %g) half (%g %g %g) move (%g %g %g): hit %d f %.9g face %d ss %d\n", i, (double)start.x,
                        (double)start.y, (double)start.z, (double)half.x, (double)half.y, (double)half.z, (double)move.x,
                        (double)move.y, (double)move.z, sw.hit, (double)sw.fraction, sw.face, sw.start_solid);
        }
        hits += sw.hit;
    }
    CHECK(bad == 0);
    CHECK(hits > 400);
    SDL_free(g);
}

/* The same sweeps far out: the same bits. */
static void test_sweep_far(void)
{
    Block3Grid *near = pattern_world(-32, -32);
    const Sint32 k = FAR_COLUMNS * 16;
    Block3Grid *east = pattern_world(k - 32, -k - 32);
    Block3Grid *west = pattern_world(-k - 32, k - 32);
    REQUIRE(near != NULL && east != NULL && west != NULL);
    const Block3Frame fn = frame_of(near, (Block3Pos){ 0, 0, 0 });
    const Block3Frame fe = frame_of(east, (Block3Pos){ k, 0, -k });
    const Block3Frame fw = frame_of(west, (Block3Pos){ -k, 0, k });
    Uint64 r = 99;
    int bad = 0;
    for (Uint32 i = 0; i < 800; i++) {
        Vec3 start, half, move;
        pick_sweep(near, &r, &start, &half, &move);
        const Vec3 end = vec3_add(start, move);
        const Block3Sweep a = block3_sweep(&fn, start, end, half);
        Block3Sweep b = block3_sweep(&fe, start, end, half), c = block3_sweep(&fw, start, end, half);
        if (b.hit) b.cell.x -= k, b.cell.z += k;   /* no hit: the cell is left at zero */
        if (c.hit) c.cell.x += k, c.cell.z -= k;
        bad += SDL_memcmp(&a, &b, sizeof a) != 0 || SDL_memcmp(&a, &c, sizeof a) != 0;
    }
    CHECK(bad == 0);
    SDL_free(near);
    SDL_free(east);
    SDL_free(west);
}

/* ---- Sweeps by hand: seams, touching, sunk, corners, fast -------------------------- */

static void test_sweep_cases(void)
{
    Block3Grid *g = make_world(-1, -1, 2, -16, 2, 256, K_STONE, 0, 0);
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    block3_fill(g, (Block3Pos){ -16, -16, -16 }, (Block3Pos){ 15, -1, 15 }, K_STONE);   /* a floor, top at y = 0 */
    const Vec3 half = vec3(0.4f, 0.9f, 0.4f);
    /* Touching the floor exactly, and sunk a hair (within BLOCK3_TOUCH): slides across seams and the column border. */
    Block3Sweep s = block3_sweep(&f, vec3(-10.0f, 0.9f, 0.5f), vec3(10.0f, 0.9f, 0.5f), half);
    CHECK(!s.hit && !s.start_solid && s.fraction == 1.0f);
    s = block3_sweep(&f, vec3(-10.0f, 0.9f - 0.0004f, -9.3f), vec3(10.0f, 0.9f - 0.0004f, 9.1f), half);
    CHECK(!s.hit && !s.start_solid);
    s = block3_sweep(&f, vec3(-10.0f, 0.9f - 0.0004f, 0.5f), vec3(-10.0f, 0.8f, 0.5f), half);   /* down into it: held */
    CHECK(s.hit && s.fraction == 0.0f && s.face == BLOCK3_FACE_UP && s.normal.y == 1.0f && !s.start_solid);
    s = block3_sweep(&f, vec3(0.5f, 0.9f - 0.0004f, 0.5f), vec3(0.5f, 2.0f, 0.5f), half);
    CHECK(!s.hit);
    /* Sunk deeper: inside. Out is free; along it is refused; still, it does not fit. */
    s = block3_sweep(&f, vec3(0.5f, 0.85f, 0.5f), vec3(0.5f, 1.2f, 0.5f), half);
    CHECK(s.start_solid && !s.all_solid && !s.hit && s.fraction == 1.0f);
    s = block3_sweep(&f, vec3(0.5f, 0.85f, 0.5f), vec3(3.5f, 0.85f, 0.5f), half);
    CHECK(s.start_solid && s.all_solid && s.fraction == 0.0f);
    s = block3_sweep(&f, vec3(0.5f, 0.85f, 0.5f), vec3(0.5f, 0.85f, 0.5f), half);
    CHECK(s.start_solid && s.all_solid);
    s = block3_sweep(&f, vec3(0.5f, 3.0f, 0.5f), vec3(0.5f, 3.0f, 0.5f), half);
    CHECK(!s.start_solid && !s.hit);
    /* Falling onto it: stops the gap above, its normal up. */
    s = block3_sweep(&f, vec3(0.5f, 5.0f, 0.5f), vec3(0.5f, -5.0f, 0.5f), half);
    CHECK(s.hit && s.face == BLOCK3_FACE_UP && SDL_fabsf(s.end.y - (0.9f + BLOCK3_SWEEP_GAP)) < 1.0e-5f);
    /* Diagonally onto a ledge's edge (both walls at once): it stands on the top. */
    block3_fill(g, (Block3Pos){ 4, 0, -16 }, (Block3Pos){ 15, 0, 15 }, K_STONE);
    const Vec3 cube = vec3(0.5f, 0.5f, 0.5f);
    s = block3_sweep(&f, vec3(2.5f, 2.5f, 0.5f), vec3(4.5f, 0.5f, 0.5f), cube);
    CHECK(s.hit && s.face == BLOCK3_FACE_UP && s.fraction == 0.5f - BLOCK3_SWEEP_GAP / 2.0f);
    /* 1000 m/s for a tick through a wall one cell thick: stopped at it. */
    block3_fill(g, (Block3Pos){ -8, 0, -16 }, (Block3Pos){ -8, 6, 15 }, K_GLASS);
    s = block3_sweep(&f, vec3(-15.0f, 2.5f, 0.5f), vec3(-15.0f + 1000.0f / 60.0f, 2.5f, 0.5f), half);
    CHECK(s.hit && s.face == BLOCK3_FACE_WEST && SDL_fabsf(s.end.x - (-8.0f - 0.4f - BLOCK3_SWEEP_GAP)) < 1.0e-5f);
    /* A hair into the wall's side (within BLOCK3_TOUCH): it slides along the wall's seams, but not further in. */
    s = block3_sweep(&f, vec3(-8.4f + 0.0004f, 2.5f, -14.0f), vec3(-8.4f + 0.0004f, 2.5f, 14.0f), half);
    CHECK(!s.hit && !s.start_solid);
    s = block3_sweep(&f, vec3(-8.4f + 0.0004f, 2.5f, -14.0f), vec3(-8.0f, 2.5f, -14.0f), half);
    CHECK(s.hit && s.fraction == 0.0f && s.face == BLOCK3_FACE_WEST);
    s = block3_sweep(&f, vec3(-15.0f, 2.5f, 0.5f), vec3(-15.0f + 1000.0f / 60.0f, 2.5f, 0.5f), vec3(0, 0, 0));   /* a point too */
    CHECK(s.hit && s.cell.x == -8 && s.value == K_GLASS);
    /* Too long a move (a wild velocity): refused at once, not walked. */
    s = block3_sweep(&f, vec3(-15.0f, 2.5f, 0.5f), vec3(1.0e6f, 2.5f, 0.5f), half);
    CHECK(s.all_solid && s.start_solid && s.fraction == 0.0f && s.end.x == -15.0f && s.visited == 0);
    /* A point inside the wall moving out: begins inside, gets out. */
    s = block3_sweep(&f, vec3(-7.5f, 2.5f, 0.5f), vec3(-6.0f, 2.5f, 0.5f), vec3(0, 0, 0));
    CHECK(s.start_solid && !s.all_solid && !s.hit);
    /* Trace3's form: hit numbers are the kinds (plus a base), the brush trace's gap. */
    CHECK(BLOCK3_SWEEP_GAP == BRUSH3_TRACE_EPSILON);
    Trace3 t;
    brush3_trace_begin(&t);
    block3_trace_clip(&t, &f, 100, vec3(-15.0f, 2.5f, 0.5f), vec3(-1.0f, 2.5f, 0.5f), half);
    brush3_trace_finish(&t, vec3(-15.0f, 2.5f, 0.5f), vec3(-1.0f, 2.5f, 0.5f));
    CHECK(t.hit == 100 + K_GLASS && t.normal.x == -1.0f && t.fraction < 1.0f && !t.start_solid);
    block3_point_trace((void *)&f, vec3(-15.0f, 2.5f, 0.5f), vec3(-1.0f, 2.5f, 0.5f), &t);
    CHECK(t.hit == K_GLASS && SDL_fabsf(t.end.x - (-8.0f - BLOCK3_SWEEP_GAP)) < 1.0e-5f);
    SDL_free(g);
}

/* ---- The walking body in a block room -------------------------------------------- */

/* A room on 3 x 3 columns from cell (ox, oz): a floor with its top at y = 0
 * (on a section border), a step one block high (x 20 ..), a wall (x 40 ..
 * 41, 4 high), a ceiling at y = 3 over z 20 .. 30, all of separate cells. */
static Block3Grid *room(Sint32 ox, Sint32 oz)
{
    Block3Grid *g = make_world(block3_floor16(ox), block3_floor16(oz), 3, -16, 2, 512, K_STONE, 0, 0);
    if (g == NULL) return NULL;
    block3_fill(g, (Block3Pos){ ox, -16, oz }, (Block3Pos){ ox + 47, -1, oz + 47 }, K_STONE);
    block3_fill(g, (Block3Pos){ ox + 20, 0, oz }, (Block3Pos){ ox + 30, 0, oz + 47 }, K_STONE);
    block3_fill(g, (Block3Pos){ ox + 40, 0, oz }, (Block3Pos){ ox + 41, 3, oz + 47 }, K_GLASS);
    block3_fill(g, (Block3Pos){ ox, 3, oz + 20 }, (Block3Pos){ ox + 15, 3, oz + 30 }, K_STONE);
    return g;
}

static void tick(PmoveBody *b, const PmoveTuning *t, const Block3Frame *f, PmoveCmd cmd)
{
    b->prev_pos = b->pos;
    const PmoveWorld w = { block3_pmove_trace, (void *)f };
    pmove3_tick(b, t, &w, &cmd, 1.0f / 60.0f);
}

/* Thousands of ticks running over a floor of separate cells, turning at
 * the room's edges: never slower than full speed once straight, never sunk. */
static void test_walk_floor_seams(void)
{
    Block3Grid *g = room(0, 0);
    REQUIRE(g != NULL);
    block3_fill(g, (Block3Pos){ 20, 0, 0 }, (Block3Pos){ 41, 3, 47 }, 0);   /* the whole floor clear */
    block3_fill(g, (Block3Pos){ 0, 3, 0 }, (Block3Pos){ 47, 3, 47 }, 0);
    const Block3Frame f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    const PmoveTuning t = pmove3_default_tuning();
    PmoveBody b = { 0 };
    pmove3_spawn(&b, &t, vec3(8.3f, 0.0f, 8.7f), 0.37f);
    int last_turn = 0, slow = 0, sunk = 0, off = 0;
    for (int i = 0; i < 6000; i++) {
        if (b.pos.x < 6.0f || b.pos.x > 42.0f || b.pos.z < 6.0f || b.pos.z > 42.0f) {
            if (i - last_turn > 30) {
                b.yaw += 1.9f;
                last_turn = i;
            }
        }
        tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f });
        if (i > 60 && i - last_turn > 70 && pmove3_ground_speed(&b) < t.move_speed * 0.99f) slow++;
        if (b.pos.y < -1.0e-6f || b.pos.y > 0.02f) sunk++;
        off += !b.on_ground;
    }
    CHECK(slow == 0 && sunk == 0 && off == 0);
    /* Put a hair into the floor (a game's teleport, within BLOCK3_TOUCH): it runs across the seams all the same. */
    pmove3_spawn(&b, &t, vec3(6.3f, -0.0004f, 6.6f), SDL_PI_F * 0.5f);
    slow = 0;
    for (int i = 0; i < 200; i++) {
        tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f });
        if (i > 60 && pmove3_ground_speed(&b) < t.move_speed * 0.99f) slow++;
    }
    CHECK(slow == 0 && b.pos.x > 35.0f && b.on_ground);
    SDL_free(g);
}

/* Running slantwise into a wall of separate cells: it slides along, never stops, never goes in. */
static void test_walk_wall_slide(void)
{
    Block3Grid *g = room(0, 0);
    REQUIRE(g != NULL);
    block3_fill(g, (Block3Pos){ 20, 0, 0 }, (Block3Pos){ 30, 0, 47 }, 0);   /* no step */
    block3_fill(g, (Block3Pos){ 0, 3, 0 }, (Block3Pos){ 15, 3, 47 }, 0);   /* no ceiling */
    const Block3Frame f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    const PmoveTuning t = pmove3_default_tuning();
    PmoveBody b = { 0 };
    pmove3_spawn(&b, &t, vec3(34.3f, 0.0f, 4.2f), SDL_PI_F * 0.25f);
    int last_turn = 0, stopped = 0, into = 0, touching = 0;
    for (int i = 0; i < 4000; i++) {
        if ((b.pos.z > 43.0f && b.yaw < 1.0f) || (b.pos.z < 5.0f && b.yaw > 1.0f)) {
            b.yaw = b.yaw < 1.0f ? SDL_PI_F * 0.75f : SDL_PI_F * 0.25f;
            last_turn = i;
        }
        tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f });
        const bool at_wall = b.pos.x > 40.0f - 0.4f - 0.01f;
        touching += at_wall;
        if (at_wall && i - last_turn > 30 && SDL_fabsf(b.vel.z) < 5.0f) stopped++;
        if (b.pos.x > 40.0f - 0.4f) into++;
        if (b.pos.y < -1.0e-6f || b.pos.y > 0.02f) into++;
    }
    CHECK(stopped == 0 && into == 0 && touching > 2000);
    SDL_free(g);
}

/* Up a block: a step over 1 m walks up it; the default 0.55 m is stopped and jumps it. */
static void test_walk_step_ceiling_fall(void)
{
    Block3Grid *g = room(0, 0);
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    PmoveTuning up = pmove3_default_tuning();
    up.step_height = 1.05f;
    const PmoveTuning t = pmove3_default_tuning();
    PmoveBody b = { 0 };
    pmove3_spawn(&b, &up, vec3(15.5f, 0.0f, 8.5f), SDL_PI_F * 0.5f);
    for (int i = 0; i < 60; i++) tick(&b, &up, &f, (PmoveCmd){ .forward = 1.0f });
    CHECK(b.pos.x > 22.0f && b.pos.y > 0.99f && b.pos.y < 1.02f && b.on_ground);
    pmove3_spawn(&b, &t, vec3(15.5f, 0.0f, 8.5f), SDL_PI_F * 0.5f);
    for (int i = 0; i < 90; i++) tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f });
    CHECK(b.pos.x <= 20.0f - 0.4f && b.pos.y < 0.02f);
    for (int i = 0; i < 45; i++) tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f, .jump = true });
    for (int i = 0; i < 30; i++) tick(&b, &t, &f, (PmoveCmd){ .forward = 1.0f });   /* air control is small: it lands, walks on */
    CHECK(b.pos.x > 20.5f && b.pos.y > 0.99f && b.pos.y < 1.02f && b.on_ground);
    /* A jump under the ceiling (y = 3): the head is stopped, then it falls back. */
    pmove3_spawn(&b, &t, vec3(8.5f, 0.0f, 25.5f), 0.0f);
    float top = 0.0f;
    for (int i = 0; i < 60; i++) {
        tick(&b, &t, &f, (PmoveCmd){ .jump = i < 2 });
        top = SDL_max(top, b.pos.y);
    }
    CHECK(top > 1.1f && top <= 3.0f - 1.8f - BLOCK3_SWEEP_GAP + 1.0e-4f && b.on_ground && b.pos.y < 0.02f);
    /* A fall from 10 m lands; at 1000 m/s, it lands on top and does not go through. */
    pmove3_spawn(&b, &t, vec3(8.5f, 10.0f, 8.5f), 0.0f);
    for (int i = 0; i < 120; i++) tick(&b, &t, &f, (PmoveCmd){ 0 });
    CHECK(b.on_ground && b.pos.y >= 0.0f && b.pos.y < 0.02f);
    pmove3_spawn(&b, &t, vec3(8.5f, 12.0f, 8.5f), 0.0f);
    b.vel = vec3(0.0f, -1000.0f, 0.0f);
    tick(&b, &t, &f, (PmoveCmd){ 0 });
    CHECK(b.pos.y >= 0.0f && b.pos.y < 0.02f);
    pmove3_spawn(&b, &t, vec3(32.5f, 0.0f, 8.5f), SDL_PI_F * 0.5f);
    b.vel = vec3(1000.0f, 0.0f, 0.0f);
    tick(&b, &t, &f, (PmoveCmd){ 0 });
    CHECK(b.pos.x <= 40.0f - 0.4f && b.pos.x > 39.0f);
    SDL_free(g);
}

/* A scripted run: walking, turning, jumping, crouching through the room. */
static PmoveBody scripted_run(const Block3Frame *f)
{
    PmoveTuning t = pmove3_default_tuning();
    t.step_height = 1.05f;
    PmoveBody b = { 0 };
    pmove3_spawn(&b, &t, vec3(10.5f, 0.0f, 10.5f), 0.3f);
    Uint64 r = 4242;
    PmoveCmd cmd = { 0 };
    for (int i = 0; i < 900; i++) {
        if (i % 12 == 0) {
            cmd = (PmoveCmd){ .forward = rnd(&r, -1, 1), .side = rnd(&r, -1, 1), .jump = next(&r) % 4 == 0,
                              .crouch = next(&r) % 6 == 0 };
            b.yaw += rnd(&r, -0.6f, 0.6f);
        }
        if (b.pos.x < 3.0f || b.pos.x > 44.0f || b.pos.z < 3.0f || b.pos.z > 44.0f) b.yaw += SDL_PI_F * 0.5f;
        tick(&b, &t, f, cmd);
    }
    return b;
}

/* The same run twice, on a copied grid, and two thousand million cells out either way: the same bytes. */
static void test_walk_repeats(void)
{
    Block3Grid *g = room(0, 0);
    REQUIRE(g != NULL);
    const size_t bytes = g->bytes;
    Block3Grid *copy = SDL_malloc(bytes);
    REQUIRE(copy != NULL);
    SDL_memcpy(copy, g, bytes);
    const Sint32 k = FAR_COLUMNS * 16;
    Block3Grid *east = room(k, -k), *west = room(-k, k);
    REQUIRE(east != NULL && west != NULL);
    const Block3Frame f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    const Block3Frame fc = frame_of(copy, (Block3Pos){ 0, 0, 0 });
    const Block3Frame fe = frame_of(east, (Block3Pos){ k, 0, -k });
    const Block3Frame fw = frame_of(west, (Block3Pos){ -k, 0, k });
    const PmoveBody a = scripted_run(&f), b = scripted_run(&f), c = scripted_run(&fc);
    const PmoveBody e = scripted_run(&fe), w = scripted_run(&fw);
    CHECK(same_bytes(&a, &b, sizeof a) && same_bytes(&a, &c, sizeof a));
    CHECK(same_bytes(&a, &e, sizeof a) && same_bytes(&a, &w, sizeof a));
    const PmoveTuning t = pmove3_default_tuning();
    CHECK(!block3_box_overlaps(&f, pmove3_centre(&t, a.pos, a.crouched), pmove3_half(&t, a.crouched)));
    SDL_free(g);
    SDL_free(copy);
    SDL_free(east);
    SDL_free(west);
}

/* ---- The questions -------------------------------------------------------------------- */

static void test_questions(void)
{
    Block3Grid *g = room(0, 0);
    REQUIRE(g != NULL);
    const Block3Frame f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    const Vec3 half = vec3(0.4f, 0.9f, 0.4f);
    CHECK(!block3_box_overlaps(&f, vec3(8.5f, 0.9f + BLOCK3_SWEEP_GAP, 8.5f), half));
    CHECK(!block3_box_overlaps(&f, vec3(8.5f, 0.9f - 0.0005f, 8.5f), half));   /* a touch */
    CHECK(block3_box_overlaps(&f, vec3(8.5f, 0.9f - 0.01f, 8.5f), half));
    Block3Pos cells[8];
    CHECK(block3_box_cells(&f, vec3(8.0f, 0.9f - 0.01f, 8.0f), half, cells, 8) == 4);
    CHECK(cells[0].x == 7 && cells[0].y == -1 && cells[0].z == 7 && cells[3].x == 8 && cells[3].z == 8);
    CHECK(block3_box_cells(&f, vec3(8.0f, 0.9f - 0.01f, 8.0f), half, NULL, 0) == 4);
    /* Standing: on stone; over a hole only its edge holds it; in water to the eyes. */
    Block3Stand st = block3_stand(&f, vec3(8.5f, BLOCK3_SWEEP_GAP, 8.5f), 0.4f, 1.6f);
    CHECK(st.on && st.under == K_STONE && st.under_cell.x == 8 && st.under_cell.y == -1 && st.feet == 0 && !st.feet_liquid);
    block3_set(g, 8, -1, 8, 0);
    st = block3_stand(&f, vec3(8.5f, BLOCK3_SWEEP_GAP, 8.5f), 0.4f, 1.6f);
    CHECK(!st.on && st.under == 0);
    st = block3_stand(&f, vec3(8.2f, BLOCK3_SWEEP_GAP, 8.5f), 0.4f, 1.6f);
    CHECK(st.on && st.under_cell.x == 7 && st.under_cell.z == 8);
    block3_set(g, 12, 0, 12, K_WATER);
    block3_set(g, 12, 1, 12, K_WATER);
    st = block3_stand(&f, vec3(12.5f, BLOCK3_SWEEP_GAP, 12.5f), 0.4f, 1.6f);
    CHECK(st.on && st.feet_liquid && st.eyes_liquid && !st.eyes_solid && st.eyes_cell.y == 1);
    st = block3_stand(&f, vec3(25.5f, 0.0f, 8.5f), 0.4f, 0.5f);   /* in the step's block */
    CHECK(st.eyes_solid);
    /* The nearest free place: out of the step's block, up onto it; a free box stays. */
    Vec3 out = vec3(0, 0, 0);
    CHECK(block3_free_place(&f, vec3(25.5f, 0.5f, 8.5f), half, 4.0f, &out));
    CHECK(out.x == 25.5f && out.z == 8.5f && SDL_fabsf(out.y - (1.9f + BLOCK3_SWEEP_GAP)) < 1.0e-5f);
    CHECK(!block3_box_overlaps(&f, out, half));
    CHECK(block3_free_place(&f, vec3(5.5f, 0.95f, 5.5f), half, 4.0f, &out) && out.y == 0.95f && out.x == 5.5f);
    /* In the step's edge and the floor: back off the step and up off the floor (0.95 m) beats up onto the step (1.30 m). */
    CHECK(block3_free_place(&f, vec3(20.5f, 0.6f, 8.5f), half, 4.0f, &out));
    CHECK(SDL_fabsf(out.x - (20.0f - 0.4f - BLOCK3_SWEEP_GAP)) < 1.0e-5f && SDL_fabsf(out.y - (0.9f + BLOCK3_SWEEP_GAP)) < 1.0e-5f);
    CHECK(!block3_free_place(&f, vec3(8.5f, -8.0f, 8.5f), half, 2.0f, &out));   /* deep in rock: none so near */
    SDL_free(g);
}

/* ---- Speed (printed: on this machine, in this build) --------------------------------- */

static double seconds(Uint64 from)
{
    return (double)(SDL_GetPerformanceCounter() - from) / (double)SDL_GetPerformanceFrequency();
}

static void bench(void)
{
    Block3Grid *g = pattern_world(-32, -32);
    Block3Grid *rm = room(0, 0);
    if (g == NULL || rm == NULL) return;
    const Block3Frame f = frame_of(g, (Block3Pos){ 0, 0, 0 });
    const Block3Frame fr = frame_of(rm, (Block3Pos){ 0, 0, 0 });
    Uint64 r = 3, cells = 0;
    Uint64 at = SDL_GetPerformanceCounter();
    const int n = 20000;
    for (int i = 0; i < n; i++)
        cells += block3_ray(&f, vec3(rnd(&r, -20, 20), rnd(&r, 18, 30), rnd(&r, -20, 20)), vec3(rnd(&r, -1, 1), rnd(&r, -1, 0), rnd(&r, -1, 1)), 8.0f, NULL).visited;
    const double short_s = seconds(at);
    at = SDL_GetPerformanceCounter();
    Uint64 long_cells = 0;
    for (int i = 0; i < n / 10; i++)
        long_cells += block3_ray(&fr, vec3(1.5f, 1.5f, 1.5f), vec3(rnd(&r, 0.1f, 1), rnd(&r, 0.0f, 0.02f), rnd(&r, 0.1f, 1)), 200.0f, NULL).visited;
    const double long_s = seconds(at);
    at = SDL_GetPerformanceCounter();
    for (int i = 0; i < n; i++) {
        const Vec3 c = vec3(rnd(&r, 5, 40), 0.9f + BLOCK3_SWEEP_GAP, rnd(&r, 5, 40));
        block3_sweep(&fr, c, vec3_add(c, vec3(rnd(&r, -0.17f, 0.17f), -0.01f, rnd(&r, -0.17f, 0.17f))), vec3(0.4f, 0.9f, 0.4f));
    }
    const double sweep_s = seconds(at);
    at = SDL_GetPerformanceCounter();
    PmoveBody b = { 0 };
    const PmoveTuning t = pmove3_default_tuning();
    pmove3_spawn(&b, &t, vec3(8.5f, 0.0f, 8.5f), 0.4f);
    for (int i = 0; i < n; i++) {
        if (b.pos.x < 4.0f || b.pos.x > 36.0f || b.pos.z < 4.0f || b.pos.z > 44.0f) b.yaw += 2.0f;
        tick(&b, &t, &fr, (PmoveCmd){ .forward = 1.0f, .jump = (i % 50) == 0 });
    }
    const double walk_s = seconds(at);
    printf("block3 rays: %.0f short (8 m, %.1f cells) a second, %.0f long (200 m, %.0f cells); sweeps (0.17 m): %.0f a second; "
           "walking body: %.2f us a tick\n",
           n / short_s, (double)cells / n, (n / 10) / long_s, (double)long_cells / (n / 10), n / sweep_s, walk_s / n * 1.0e6);
    SDL_free(g);
    SDL_free(rm);
}

int main(void)
{
    test_ray_reference();
    test_ray_exact_cases();
    test_ray_edges();
    test_ray_far();
    test_sweep_reference();
    test_sweep_far();
    test_sweep_cases();
    test_walk_floor_seams();
    test_walk_wall_slide();
    test_walk_step_ceiling_fall();
    test_walk_repeats();
    test_questions();
    bench();
    return test_finish();
}
