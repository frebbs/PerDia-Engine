/* =============================================================================
 * tests/test_block3d_mesh.c: the mesher (render3d/block3d_mesh.h), headless
 *
 * A single cube is six quads; two side by side hide the pair between them; a
 * flat floor merges to one quad a side; merging never changes the unit faces
 * covered nor the shading at any of their corners (merged against unmerged
 * over thousands of seeded sections, with and without light arrays); the
 * worst case stays inside the stated bound; the padded border hides faces
 * across section and column borders (through a real grid) and shades corners
 * there; the same section meshes to the same bytes twice, with another
 * scratch, and on job threads; the CLEAR, CUTOUT and plant rules; a lowered
 * liquid; the split along the brighter diagonal; a kind's look a face (its
 * top, sides and bottom, turned with a FACING kind) chosen for each face the
 * mesher makes. Last, a measurement of the time a section takes (printed,
 * not checked).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/jobs.h"
#include "physics/block3d.h"
#include "physics/block3d_gen.h"
#include "physics/block3d_kinds.h"
#include "render3d/block3d_mesh.h"

enum { AIR, STONE, DIRT, LEAVES, LEAVES2, FLOWER, WATER, GLASS, LAMP, KIND_COUNT };

static const Block3Kind KINDS[KIND_COUNT] = {
    [AIR] = { .name = "air" },
    [STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15 },
    [DIRT] = { .name = "dirt", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15 },
    [LEAVES] = { .name = "leaves", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CUTOUT, .dims = 1 },
    [LEAVES2] = { .name = "leaves2", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CUTOUT, .dims = 1 },
    [FLOWER] = { .name = "flower", .sight = BLOCK3_SIGHT_CUTOUT },
    [WATER] = { .name = "water", .flags = BLOCK3_LIQUID, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2, .state_use = BLOCK3_STATE_LEVEL },
    [GLASS] = { .name = "glass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CLEAR },
    [LAMP] = { .name = "lamp", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .light = 15, .dims = 15 },
};

static Block3Cell g_pad[BLOCK3_PADDED_CELLS];
static Uint8 g_light[BLOCK3_PADDED_CELLS];   /* the grid light's bytes: sky << 4 | block */
static Block3MeshVertex g_out[BLOCK3_MESH_MAX_VERTICES], g_out2[BLOCK3_MESH_MAX_VERTICES];
static Block3MeshScratch g_scratch, g_scratch2;

static int at(int x, int y, int z) { return ((y + 1) * 18 + (z + 1)) * 18 + (x + 1); }
static void clear_pad(void) { SDL_memset(g_pad, 0, sizeof g_pad); }
static void put(int x, int y, int z, Block3Cell c) { g_pad[at(x, y, z)] = c; }

static Block3MeshCounts mesh(Uint32 flags, Block3MeshVertex *out, Block3MeshScratch *scratch, bool light)
{
    const Block3MeshInput in = { .cells = g_pad, .light = light ? g_light : NULL,
                                 .kinds = KINDS, .kind_count = KIND_COUNT, .flags = flags };
    return block3_mesh_section(&in, out, scratch);
}

/* ---- Unit faces: a quad cut back into the metre squares it covers ------------------------------------ */

/* One unit face: its face code, its square's low and high corner (16ths), its cell's kind and state, and the
 * ao, sky and light at its four corners in a fixed order (by position). */
typedef struct UnitFace {
    Uint32 face, lo[3], hi[3], kind, state;
    Uint32 ao[4], sky[4], light[4];
} UnitFace;

/* A unit face's hash (FNV-1a over its words, then mixed): the faces are compared as a SET by the sum of their
 * hashes, which does not care in which order the quads came. */
static Uint64 unit_hash(const UnitFace *u)
{
    const Uint32 *w = (const Uint32 *)(const void *)u;   /* all Uint32: no padding */
    Uint64 h = 1469598103934665603ull;
    for (size_t i = 0; i < sizeof *u / sizeof *w; i++) h = (h ^ w[i]) * 1099511628211ull;
    h ^= h >> 31;
    h *= 0x9E3779B97F4A7C15ull;
    return h ^ (h >> 29);
}

/* The corner of a quad (its four corners 'c', unpacked) nearest point 'p': for a merged quad all four hold the
 * same values, for an unmerged one 'p' is a corner. */
static const Block3MeshCorner *corner_at(const Block3MeshCorner c[4], const Uint32 p[3])
{
    int best = 0, best_d = 1 << 30;
    for (int i = 0; i < 4; i++) {
        const int d = SDL_abs((int)c[i].x - (int)p[0]) + SDL_abs((int)c[i].y - (int)p[1]) + SDL_abs((int)c[i].z - (int)p[2]);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return &c[best];
}

/* One unit face (its square's corners lo, hi) of a quad with corners 'c': its record, hashed. */
static Uint64 unit_of(const Block3MeshCorner c[4], const Uint32 lo[3], const Uint32 hi[3])
{
    UnitFace u;
    SDL_zero(u);
    u.face = c[0].face;
    u.kind = c[0].kind;
    u.state = c[0].state;
    for (int a = 0; a < 3; a++) {
        u.lo[a] = lo[a];
        u.hi[a] = hi[a];
    }
    for (int k = 0; k < 4; k++) {   /* the square's corners in a fixed order: by its free axes */
        Uint32 p[3];
        int bit = 0;
        for (int a = 0; a < 3; a++) p[a] = hi[a] == lo[a] ? lo[a] : ((k >> bit++) & 1) ? hi[a] : lo[a];
        const Block3MeshCorner *cc = corner_at(c, p);
        u.ao[k] = cc->ao;
        u.sky[k] = cc->sky;
        u.light[k] = cc->light;
    }
    return unit_hash(&u);
}

/* Cuts every quad of 'v' (count quads) into unit faces; returns how many, their hashes summed in '*sum'. */
static int unit_faces(const Block3MeshVertex *v, Uint32 count, Uint64 *sum)
{
    *sum = 0;
    int n = 0;
    for (Uint32 q = 0; q < count; q++) {
        Block3MeshCorner c[4];
        Uint32 lo[3] = { 999, 999, 999 }, hi[3] = { 0, 0, 0 };
        for (int i = 0; i < 4; i++) {
            c[i] = block3_mesh_unpack(v[q * 4 + (Uint32)i]);
            const Uint32 p[3] = { c[i].x, c[i].y, c[i].z };
            for (int k = 0; k < 3; k++) {
                lo[k] = SDL_min(lo[k], p[k]);
                hi[k] = SDL_max(hi[k], p[k]);
            }
        }
        Uint32 steps[3];
        for (int k = 0; k < 3; k++) steps[k] = hi[k] > lo[k] ? (hi[k] - lo[k] + 15u) / 16u : 1u;
        for (Uint32 i = 0; i < steps[0]; i++) {
            for (Uint32 j = 0; j < steps[1]; j++) {
                for (Uint32 k = 0; k < steps[2]; k++) {
                    const Uint32 idx[3] = { i, j, k };
                    Uint32 ulo[3], uhi[3];
                    for (int a = 0; a < 3; a++) {
                        ulo[a] = lo[a] + idx[a] * 16u;
                        uhi[a] = hi[a] == lo[a] ? ulo[a] : SDL_min(ulo[a] + 16u, hi[a]);
                    }
                    *sum += unit_of(c, ulo, uhi);
                    n++;
                }
            }
        }
    }
    return n;
}

/* ---- Small cases ---------------------------------------------------------------------------------- */

static void test_single_cube(void)
{
    clear_pad();
    put(5, 6, 7, STONE);
    const Block3MeshCounts n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.quads[BLOCK3_MESH_OPAQUE] == 6 && n.quads[1] == 0 && n.quads[2] == 0 && n.faces[0] == 6);
    bool seen[6] = { false };
    for (int q = 0; q < 6; q++) {
        for (int i = 0; i < 4; i++) {
            const Block3MeshCorner c = block3_mesh_unpack(g_out[q * 4 + i]);
            CHECK(c.ao == 3 && c.kind == STONE && c.sky == 15 && c.light == 0);
            CHECK(c.x >= 80 && c.x <= 96 && c.y >= 96 && c.y <= 112 && c.z >= 112 && c.z <= 128);
            seen[c.face] = true;
        }
    }
    for (int f = 0; f < 6; f++) CHECK(seen[f]);
    /* A lamp's faces carry its own light until a game hands light arrays (B5). */
    put(5, 6, 7, LAMP);
    mesh(0, g_out, &g_scratch, false);
    CHECK(block3_mesh_unpack(g_out[0]).light == 15);
}

/* The grid's light (physics/blocklight3d.h bytes: sky << 4 | block) read by the faces: each corner the average
 * of the open cells outside it; a dark cave's faces dark; no light given: sky 15 and the kind's own light. */
static void test_light_bytes(void)
{
    clear_pad();
    SDL_memset(g_light, (9 << 4) | 4, sizeof g_light);   /* sky 9, block 4 everywhere */
    put(5, 5, 5, STONE);
    Block3MeshCounts n = mesh(0, g_out, &g_scratch, true);
    for (Uint32 v = 0; v < block3_mesh_total(&n) * 4; v++) {
        const Block3MeshCorner c = block3_mesh_unpack(g_out[v]);
        CHECK(c.sky == 9 && c.light == 4);
    }
    for (int i = 0; i < BLOCK3_PADDED_CELLS; i++) g_light[i] = (Uint8)((i % 2) ? (15 << 4) : 0);   /* sky 15 and 0 by turns */
    n = mesh(BLOCK3_MESH_NO_MERGE, g_out, &g_scratch, true);
    bool between = false;
    for (Uint32 v = 0; v < block3_mesh_total(&n) * 4; v++) {
        const Block3MeshCorner c = block3_mesh_unpack(g_out[v]);
        between = between || (c.sky > 0 && c.sky < 15);   /* averaged, rounded */
        CHECK(c.light == 0);
    }
    CHECK(between);
    SDL_memset(g_light, 0, sizeof g_light);   /* a sealed cave: no light at all */
    n = mesh(0, g_out, &g_scratch, true);
    CHECK(block3_mesh_unpack(g_out[0]).sky == 0);
    n = mesh(0, g_out, &g_scratch, false);   /* none given: today's behaviour */
    CHECK(block3_mesh_unpack(g_out[0]).sky == 15);
}

static void test_two_cubes_and_floor(void)
{
    clear_pad();
    put(3, 3, 3, STONE);
    put(4, 3, 3, DIRT);   /* different kinds: the long faces do not merge */
    Block3MeshCounts n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.quads[0] == 10 && n.faces[0] == 10);   /* 12 faces less the pair between them */
    put(4, 3, 3, STONE);
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.faces[0] == 10 && n.quads[0] == 6);   /* the four long sides merge 2 x 1 */
    n = mesh(BLOCK3_MESH_NO_MERGE, g_out, &g_scratch, false);
    CHECK(n.quads[0] == 10);
    /* A floor: one quad on top, one under, one 16 x 1 on each side. */
    clear_pad();
    for (int z = 0; z < 16; z++) {
        for (int x = 0; x < 16; x++) put(x, 0, z, STONE);
    }
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.quads[0] == 6 && n.faces[0] == 256 * 2 + 64);
    n = mesh(BLOCK3_MESH_NO_MERGE, g_out, &g_scratch, false);
    CHECK(n.quads[0] == 256 * 2 + 64);
}

static void test_rules(void)
{
    clear_pad();
    put(2, 2, 2, WATER);
    put(3, 2, 2, WATER);   /* the same clear kind: the face between them hidden */
    Block3MeshCounts n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.quads[2] == 6 && n.faces[2] == 10);
    put(3, 2, 2, GLASS);   /* two clear kinds: both faces of the pair */
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.faces[2] == 12);
    put(3, 2, 2, STONE);   /* water beside rock: the water's face hidden, the rock's shown */
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.faces[2] == 5 && n.faces[0] == 6);
    clear_pad();
    put(2, 2, 2, LEAVES);
    put(3, 2, 2, LEAVES);   /* leaves beside leaves: both faces shown (seen through the holes) */
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.faces[1] == 12);
    put(3, 2, 2, STONE);
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.faces[1] == 5 && n.faces[0] == 6);
    clear_pad();
    put(8, 8, 8, FLOWER);   /* a plant: two crossed planes, each both ways */
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.quads[1] == 4 && n.quads[0] == 0);
    CHECK(block3_mesh_unpack(g_out[0]).face == BLOCK3_MESH_FACE_PLANT_A && block3_mesh_unpack(g_out[8]).face == BLOCK3_MESH_FACE_PLANT_B);
    for (int f = 0; f < 6; f++) {
        static const int S[6][3] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
        put(8 + S[f][0], 8 + S[f][1], 8 + S[f][2], STONE);
    }
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.quads[1] == 0);   /* shut in: nothing */
}

static void test_lowered_liquid(void)
{
    clear_pad();
    put(4, 4, 4, BLOCK3_CELL(WATER, 0));
    Block3MeshCounts n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.quads[2] == 6);
    Uint32 top = 0, side_max = 0;
    for (Uint32 q = 0; q < n.quads[2]; q++) {
        const Block3MeshCorner c = block3_mesh_unpack(g_out[q * 4]);
        for (int i = 0; i < 4; i++) {
            const Block3MeshCorner ci = block3_mesh_unpack(g_out[q * 4 + i]);
            if (c.face == 3) top = ci.y;
            if (c.face != 2 && c.face != 3) side_max = SDL_max(side_max, ci.y);
        }
    }
    CHECK(top == 64 + 14 && side_max == 64 + 14);
    put(4, 4, 4, BLOCK3_CELL(WATER, 3));
    mesh(0, g_out, &g_scratch, false);
    CHECK(block3_mesh_liquid_top(3) == 8 && block3_mesh_liquid_top(7) == 2);
    /* Water under water: full; the top cell lowered. A lowered top under rock is still made. */
    put(4, 5, 4, BLOCK3_CELL(WATER, 0));
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.faces[2] == 10);
    put(4, 5, 4, STONE);
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.quads[2] == 6);   /* the top shows under the rock */
}

static void test_ao_and_diagonal(void)
{
    clear_pad();
    for (int z = 0; z < 16; z++) {
        for (int x = 0; x < 16; x++) put(x, 0, z, STONE);
    }
    put(5, 1, 5, STONE);   /* a cube on the floor: the floor's top corners round it darken */
    const Block3MeshCounts n = mesh(BLOCK3_MESH_NO_MERGE, g_out, &g_scratch, false);
    int dark = 0, checked = 0;
    for (Uint32 q = 0; q < n.quads[0]; q++) {
        Block3MeshCorner c[4];
        for (int i = 0; i < 4; i++) c[i] = block3_mesh_unpack(g_out[q * 4 + i]);
        if (c[0].face != 3 || c[0].y != 16) continue;   /* the floor's top faces */
        for (int i = 0; i < 4; i++) dark += c[i].ao < 3;
        if (c[0].ao + c[2].ao != c[1].ao + c[3].ao) {
            CHECK(c[0].ao + c[2].ao > c[1].ao + c[3].ao);   /* split along the brighter diagonal */
            checked++;
        }
    }
    CHECK(dark > 0 && checked > 0);
    /* With shading off every corner is 3. */
    const Block3MeshCounts n2 = mesh(BLOCK3_MESH_NO_SHADE, g_out, &g_scratch, false);
    for (Uint32 v = 0; v < block3_mesh_total(&n2) * 4; v++) CHECK(block3_mesh_unpack(g_out[v]).ao == 3);
}

/* ---- Merging changes nothing -------------------------------------------------------------------- */

/* ---- A look a face (physics/block3d_kinds.h: Block3Look.top, .side, .bottom) ---------------------------- */

enum { F_AIR, F_TURF, F_LOG, F_PLAIN_LOG, F_TUFT, F_STONE, F_KIND_COUNT };

static const Color GREEN = { 0.3f, 0.6f, 0.2f, 1 }, EARTH = { 0.45f, 0.3f, 0.2f, 1 }, ROOTS = { 0.35f, 0.22f, 0.12f, 1 };
static const Color BARK = { 0.36f, 0.25f, 0.15f, 1 }, RINGS = { 0.62f, 0.48f, 0.30f, 1 }, PALE = { 0.8f, 0.7f, 0.5f, 1 };

static const Block3Kind FACE_KINDS[F_KIND_COUNT] = {
    [F_AIR] = { .name = "air" },
    /* Grass: green on top, earth round it, its roots under it. */
    [F_TURF] = { .name = "turf", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                 .look = { .colour = GREEN, .top = { .colour = GREEN, .pattern = 3 }, .side = { .colour = EARTH, .pattern = 2 },
                           .bottom = { .colour = ROOTS } } },
    /* A log: its bark and rings swapped on both ends, its top (the end it faces) given a pale cut of its own. */
    [F_LOG] = { .name = "log", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15, .state_use = BLOCK3_STATE_FACING,
                .look = { .colour = BARK, .second = RINGS, .top = { .colour = PALE, .second = RINGS, .glow = 0.25f } } },
    /* The same log with no look a face: as before there were any. */
    [F_PLAIN_LOG] = { .name = "plain log", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                      .state_use = BLOCK3_STATE_FACING, .look = { .colour = BARK, .second = RINGS } },
    /* A plant given a top: ignored (its crossed quads have no top). */
    [F_TUFT] = { .name = "tuft", .sight = BLOCK3_SIGHT_CUTOUT, .look = { .colour = GREEN, .top = { .colour = EARTH } } },
    [F_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                  .look = { .colour = { 0.5f, 0.5f, 0.5f, 1 }, .pattern = 1, .glow = 0.1f } },
};

static bool same_colour(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

/* The look of the face quad 'q' of the last mesh shows (its first corner's face, kind and state). */
static Block3FaceLook quad_look(int q, Uint32 *face)
{
    const Block3MeshCorner c = block3_mesh_unpack(g_out[q * 4]);
    const Block3Kind *kind = &FACE_KINDS[c.kind];
    *face = c.face;
    return block3_face_look(kind, block3_face_group(kind, c.face, c.state));
}

static Block3MeshCounts mesh_faces(void)
{
    const Block3MeshInput in = { .cells = g_pad, .kinds = FACE_KINDS, .kind_count = F_KIND_COUNT };
    return block3_mesh_section(&in, g_out, &g_scratch);
}

static void test_face_looks(void)
{
    CHECK(block3_kinds_check(FACE_KINDS, F_KIND_COUNT));
    const Block3FaceLook none = { 0 }, glow_only = { .glow = 0.5f }, black = { .colour = { 0, 0, 0, 1 } };
    CHECK(!block3_face_look_given(&none) && block3_face_look_given(&glow_only) && block3_face_look_given(&black));

    /* Turf: one cube, each of its six quads with its face's look. */
    clear_pad();
    put(5, 6, 7, F_TURF);
    Block3MeshCounts n = mesh_faces();
    CHECK(n.quads[BLOCK3_MESH_OPAQUE] == 6);
    for (int q = 0; q < 6; q++) {
        Uint32 face;
        const Block3FaceLook l = quad_look(q, &face);
        if (face == 3) CHECK(same_colour(l.colour, GREEN) && l.pattern == 3);
        else if (face == 2) CHECK(same_colour(l.colour, ROOTS) && l.pattern == 0);   /* given whole: pattern 0 is plain */
        else CHECK(same_colour(l.colour, EARTH) && l.pattern == 2);
    }
    /* A floor of turf, 3 x 2: its top still one quad (one look across it), its sides merged too. */
    clear_pad();
    for (int z = 0; z < 2; z++) for (int x = 0; x < 3; x++) put(x + 4, 6, z + 4, F_TURF);
    n = mesh_faces();
    CHECK(n.quads[BLOCK3_MESH_OPAQUE] == 6 && n.faces[BLOCK3_MESH_OPAQUE] == 6 + 6 + 2 * (3 + 2));

    /* A log lying along x, facing +x (state 1): its top is its +x end, its bottom the -x end. */
    clear_pad();
    put(5, 6, 7, BLOCK3_CELL(F_LOG, 1));
    put(9, 6, 7, BLOCK3_CELL(F_PLAIN_LOG, 1));
    mesh_faces();
    for (int q = 0; q < 12; q++) {
        Uint32 face;
        const Block3FaceLook l = quad_look(q, &face);
        const bool plain = block3_mesh_unpack(g_out[q * 4]).kind == F_PLAIN_LOG;
        if (face == 1 && !plain) CHECK(same_colour(l.colour, PALE) && l.glow == 0.25f);      /* its own top, no swap */
        else if (face <= 1) CHECK(same_colour(l.colour, RINGS) && same_colour(l.second, BARK)); /* an end: swapped */
        else CHECK(same_colour(l.colour, BARK) && same_colour(l.second, RINGS));                /* bark round it */
    }
    /* Standing up (state 3) the top is +y; facing -y (2), -y; a state past 5 reads as 5 (+z). */
    const Block3Kind *log = &FACE_KINDS[F_LOG], *turf = &FACE_KINDS[F_TURF];
    CHECK(block3_face_group(log, 3, 3) == BLOCK3_FACES_TOP && block3_face_group(log, 2, 3) == BLOCK3_FACES_BOTTOM);
    CHECK(block3_face_group(log, 2, 2) == BLOCK3_FACES_TOP && block3_face_group(log, 3, 2) == BLOCK3_FACES_BOTTOM);
    CHECK(block3_face_group(log, 5, 9) == BLOCK3_FACES_TOP && block3_face_group(log, 1, 9) == BLOCK3_FACES_SIDE);
    /* A kind that is not FACING ignores its state: +y is its top whatever the state holds. */
    CHECK(block3_face_group(turf, 3, 1) == BLOCK3_FACES_TOP && block3_face_group(turf, 1, 1) == BLOCK3_FACES_SIDE);
    CHECK(block3_face_group(turf, BLOCK3_MESH_FACE_PLANT_A, 0) == BLOCK3_FACES_SIDE);

    /* A plant takes its main look for every group; a kind with no look a face takes its main look everywhere. */
    const Block3Kind *tuft = &FACE_KINDS[F_TUFT], *stone = &FACE_KINDS[F_STONE];
    for (int g = 0; g < BLOCK3_FACE_GROUPS; g++) {
        const Block3FaceLook t = block3_face_look(tuft, (Block3FaceGroup)g), s = block3_face_look(stone, (Block3FaceGroup)g);
        CHECK(same_colour(t.colour, GREEN));
        CHECK(same_colour(s.colour, stone->look.colour) && same_colour(s.second, stone->look.second) &&
              s.pattern == stone->look.pattern && s.glow == stone->look.glow);
    }
}

/* The shaded edge (Block3FaceLook.edge_width, .edge_light; block3_edge_shade: the shader's CPU twin). */
static void test_edge_shade(void)
{
    /* The edge is resolved apart from the colours: it does not count towards "given"; a face's own edge wins
     * when its width is not 0, else the main look's reaches it, whatever its colours. */
    const Block3FaceLook edge_only = { .edge_width = 0.1f, .edge_light = 0.3f };
    CHECK(!block3_face_look_given(&edge_only));
    const Block3Kind edged_sides = { .name = "edged", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                                     .look = { .colour = EARTH, .side = edge_only } };
    const Block3FaceLook es = block3_face_look(&edged_sides, BLOCK3_FACES_SIDE);
    CHECK(same_colour(es.colour, EARTH) && es.edge_width == 0.1f && es.edge_light == 0.3f);   /* not black */
    CHECK(block3_face_look(&edged_sides, BLOCK3_FACES_TOP).edge_width == 0.0f);
    const Block3Kind cut = { .name = "cut", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                             .look = { .colour = EARTH, .edge_width = 0.08f, .edge_light = 0.15f,
                                       .top = { .colour = GREEN, .edge_width = 0.12f, .edge_light = 0.2f },
                                       .bottom = { .colour = ROOTS } } };
    const Block3FaceLook side = block3_face_look(&cut, BLOCK3_FACES_SIDE), top = block3_face_look(&cut, BLOCK3_FACES_TOP);
    const Block3FaceLook bottom = block3_face_look(&cut, BLOCK3_FACES_BOTTOM);
    CHECK(side.edge_width == 0.08f && side.edge_light == 0.15f && top.edge_width == 0.12f && top.edge_light == 0.2f);
    CHECK(same_colour(bottom.colour, ROOTS) && bottom.edge_width == 0.08f);   /* its own colours, the main edge */

    /* Off: exactly 1 everywhere, for every face; a plant's planes never take it. */
    const Block3FaceLook off = { .colour = ROOTS };
    for (Uint32 f = 0; f < 8; f++) {
        for (int i = 0; i <= 10; i++) {
            CHECK(block3_edge_shade(&off, f, (float)i / 10.0f, 0.01f) == 1.0f);
            CHECK(block3_edge_shade(&off, f, 0.01f, (float)i / 10.0f) == 1.0f);
        }
    }
    CHECK(block3_edge_shade(&side, 6, 0.5f, 0.99f) == 1.0f && block3_edge_shade(&side, 7, 0.01f, 0.5f) == 1.0f);

    /* A side (+x: u along z, v up): its top edge 1 + light, its lower and side edges 1 - light, its middle 1. */
    CHECK(block3_edge_shade(&side, 1, 0.5f, 0.95f) == 1.0f + 0.15f && block3_edge_shade(&side, 1, 0.5f, 0.05f) == 1.0f - 0.15f);
    CHECK(block3_edge_shade(&side, 4, 0.05f, 0.5f) == 1.0f - 0.15f && block3_edge_shade(&side, 4, 0.95f, 0.5f) == 1.0f - 0.15f);
    CHECK(block3_edge_shade(&side, 1, 0.5f, 0.9f) == 1.0f && block3_edge_shade(&side, 1, 0.1f, 0.5f) == 1.0f);
    /* The corners: the nearest edge decides (a mitre); on the diagonal itself, the upper edge. */
    CHECK(block3_edge_shade(&side, 0, 0.02f, 0.95f) < 1.0f && block3_edge_shade(&side, 0, 0.05f, 0.98f) > 1.0f);
    CHECK(block3_edge_shade(&side, 0, 0.03f, 0.97f) > 1.0f && block3_edge_shade(&side, 0, 0.02f, 0.02f) < 1.0f);
    /* Facing up: a light rim on all four edges; facing down: a dark one (the side look on a lying log's ends). */
    CHECK(block3_edge_shade(&top, 3, 0.5f, 0.05f) > 1.0f && block3_edge_shade(&top, 3, 0.05f, 0.5f) > 1.0f);
    CHECK(block3_edge_shade(&side, 2, 0.5f, 0.97f) < 1.0f && block3_edge_shade(&side, 2, 0.97f, 0.5f) < 1.0f);

    /* Out of range: the width clamped to half the cell, the light to 0 .. 1; a negative or NaN width is off. */
    const Block3FaceLook wide = { .edge_width = 0.9f, .edge_light = 3.0f }, negative = { .edge_width = -0.1f, .edge_light = 0.2f };
    const Block3FaceLook nan = { .edge_width = SDL_sqrtf(-1.0f), .edge_light = 0.2f };
    CHECK(block3_edge_shade(&wide, 1, 0.5f, 0.6f) == 2.0f && block3_edge_shade(&wide, 1, 0.5f, 0.4f) == 0.0f);
    CHECK(block3_edge_shade(&negative, 1, 0.5f, 0.99f) == 1.0f && block3_edge_shade(&nan, 1, 0.5f, 0.99f) == 1.0f);
}

static Uint64 g_rng;
static Uint32 next_rand(void)
{
    g_rng = g_rng * 6364136223846793005ull + 1442695040888963407ull;
    return (Uint32)(g_rng >> 33);
}

/* A seeded section: a density of cells of a few kinds, light arrays that vary smoothly or at random. */
static void random_section(Uint64 seed)
{
    g_rng = seed * 2654435761ull + 1;
    const Uint32 density = next_rand() % 100, style = next_rand() % 4;
    for (int i = 0; i < BLOCK3_PADDED_CELLS; i++) {
        const Uint32 r = next_rand() % 100;
        Block3Cell c = 0;
        if (r < density) {
            const Uint32 k = next_rand() % (style == 0 ? 2 : style == 1 ? 4 : KIND_COUNT - 1);
            c = (Block3Cell)(k == 0 ? STONE : k + 1);
            if (c == WATER) c = BLOCK3_CELL(WATER, next_rand() % 3);
        }
        g_pad[i] = c;
        const Uint32 sky = style == 3 ? next_rand() % 16 : 15, block = style >= 2 ? (Uint32)(i / 7) % 16 : 0;
        g_light[i] = (Uint8)(sky << 4 | block);
    }
    if (style == 1) {   /* a layered one: ground under air, so faces merge */
        for (int y = -1; y < 17; y++) {
            for (int z = -1; z < 17; z++) {
                for (int x = -1; x < 17; x++) g_pad[at(x, y, z)] = y < 5 ? STONE : y == 5 ? DIRT : y == 6 && (x + z) % 5 == 0 ? FLOWER : 0;
            }
        }
    }
}

static void test_merge_changes_nothing(void)
{
    int sections = 0, merged_fewer = 0;
    for (Uint64 seed = 1; seed <= 2000; seed++) {
        random_section(seed);
        const bool light = (seed % 3) == 0;
        const Block3MeshCounts a = mesh(0, g_out, &g_scratch, light);
        const Block3MeshCounts b = mesh(BLOCK3_MESH_NO_MERGE, g_out2, &g_scratch, light);
        Uint32 off_a = 0, off_b = 0;
        for (int run = 0; run < BLOCK3_MESH_OUTPUTS; run++) {
            CHECK(a.faces[run] == b.faces[run] && b.faces[run] == b.quads[run]);
            Uint64 sum_a, sum_b;
            const int na = unit_faces(&g_out[off_a * 4], a.quads[run], &sum_a);
            const int nb = unit_faces(&g_out2[off_b * 4], b.quads[run], &sum_b);
            CHECK(na == nb && na == (int)a.faces[run] && sum_a == sum_b);
            off_a += a.quads[run];
            off_b += b.quads[run];
        }
        merged_fewer += block3_mesh_total(&a) < block3_mesh_total(&b);
        sections++;
    }
    CHECK(sections == 2000 && merged_fewer > 300);
}

/* ---- Bounds, borders, bytes ----------------------------------------------------------------------- */

static void test_worst_case(void)
{
    clear_pad();
    for (int y = 0; y < 16; y++) {
        for (int z = 0; z < 16; z++) {
            for (int x = 0; x < 16; x++) put(x, y, z, (x + y + z) % 2 ? LEAVES : LEAVES2);
        }
    }
    Block3MeshCounts n = mesh(0, g_out, &g_scratch, false);
    CHECK(block3_mesh_total(&n) == BLOCK3_MESH_MAX_QUADS);
    clear_pad();
    for (int y = 0; y < 16; y++) {
        for (int z = 0; z < 16; z++) {
            for (int x = 0; x < 16; x++) put(x, y, z, (x + y + z) % 2 ? STONE : 0);
        }
    }
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.quads[0] == 2048 * 6);
    for (Uint64 seed = 1; seed < 300; seed++) {
        random_section(seed * 7919);
        n = mesh(BLOCK3_MESH_NO_MERGE, g_out, &g_scratch, true);
        CHECK(block3_mesh_total(&n) <= BLOCK3_MESH_MAX_QUADS);
    }
}

static void test_padded_borders(void)
{
    /* Solid inside and out: nothing. Air past +x only: one merged 16 x 16 quad. */
    for (int i = 0; i < BLOCK3_PADDED_CELLS; i++) g_pad[i] = STONE;
    Block3MeshCounts n = mesh(0, g_out, &g_scratch, false);
    CHECK(block3_mesh_total(&n) == 0);
    for (int y = -1; y < 17; y++) {
        for (int z = -1; z < 17; z++) put(16, y, z, 0);
    }
    n = mesh(0, g_out, &g_scratch, false);
    CHECK(n.quads[0] == 1 && n.faces[0] == 256);
    /* A border cell darkens a corner: rock at (16, 16, 0) beside the top face of (15, 15, 0). */
    clear_pad();
    put(15, 15, 0, STONE);
    put(16, 16, 0, STONE);
    n = mesh(BLOCK3_MESH_NO_MERGE, g_out, &g_scratch, false);
    int shaded = 0;
    for (Uint32 v = 0; v < n.quads[0] * 4; v++) {
        const Block3MeshCorner c = block3_mesh_unpack(g_out[v]);
        if (c.face == 3 && c.x == 256 && c.ao == 2) shaded++;
    }
    CHECK(shaded == 2);
    /* Through a real grid: a wall across a column border shows no face on the border. */
    static Block3Draft draft;
    const Block3Config cfg = block3_config(0, 2, 4, 64);
    Uint64 *store = SDL_calloc(1, block3_bytes(&cfg));
    Block3Grid *g = (Block3Grid *)(void *)store;
    REQUIRE(g != NULL && block3_init(g, block3_bytes(&cfg), &cfg));
    for (Sint32 cx = 0; cx < 2; cx++) {
        block3_draft_begin(&draft, &cfg, cx, 0);
        block3_column_load_draft(g, &draft, false);
    }
    CHECK(block3_fill(g, (Block3Pos){ 10, 3, 4 }, (Block3Pos){ 21, 3, 4 }, STONE) == 12);
    Uint32 total = 0;
    for (Sint32 cx = 0; cx < 2; cx++) {
        const Block3Near near = block3_near(g, cx, 0);
        block3_near_padded(g, &near, 0, g_pad);
        n = mesh(0, g_out, &g_scratch, false);
        total += n.faces[0];
        for (Uint32 v = 0; v < n.quads[0] * 4; v++) {
            const Block3MeshCorner c = block3_mesh_unpack(g_out[v]);
            CHECK(!(c.face == 1 && cx == 0) && !(c.face == 0 && cx == 1));   /* no face on the shared border */
        }
    }
    CHECK(total == 12 * 4 + 2);
    SDL_free(store);
}

/* A job that meshes the padded section it is given (data) into its own output. */
typedef struct MeshJob {
    const Block3Cell *cells;
    Block3MeshVertex *out;
    Block3MeshScratch *scratch;
    Block3MeshCounts n;
} MeshJob;

static void run_job(void *data, int worker)
{
    (void)worker;
    MeshJob *j = data;
    const Block3MeshInput in = { .cells = j->cells, .kinds = KINDS, .kind_count = KIND_COUNT };
    j->n = block3_mesh_section(&in, j->out, j->scratch);
}

static void test_same_bytes(void)
{
    random_section(42);
    const Block3MeshCounts a = mesh(0, g_out, &g_scratch, false);
    SDL_memset(g_out2, 0xAB, sizeof g_out2);
    SDL_memset(&g_scratch2, 0x5A, sizeof g_scratch2);   /* another worker's scratch, full of rubbish */
    const Block3MeshCounts b = mesh(0, g_out2, &g_scratch2, false);
    CHECK(SDL_memcmp(&a, &b, sizeof a) == 0);
    CHECK(SDL_memcmp(g_out, g_out2, block3_mesh_total(&a) * sizeof(Block3MeshVertex)) == 0);
    /* On a job thread. */
    static Jobs jobs;
    REQUIRE(jobs_init(&jobs, 2, "mesh test"));
    static Block3MeshVertex job_out[BLOCK3_MESH_MAX_VERTICES];
    static Block3MeshScratch job_scratch;
    SDL_memset(job_out, 0, sizeof job_out);
    MeshJob j = { .cells = g_pad, .out = job_out, .scratch = &job_scratch };
    const int slot = jobs_add(&jobs, run_job, &j);
    CHECK(slot >= 0);
    jobs_wait(&jobs);
    jobs_release(&jobs, slot);
    jobs_shutdown(&jobs);
    CHECK(SDL_memcmp(&j.n, &a, sizeof a) == 0 && SDL_memcmp(job_out, g_out, block3_mesh_total(&a) * sizeof(Block3MeshVertex)) == 0);
    /* Pack and unpack. */
    const Block3MeshCorner c = { .x = 256, .y = 7, .z = 129, .face = 7, .ao = 2, .kind = 4095, .state = 9, .sky = 15, .light = 3, .picture = 200 };
    const Block3MeshCorner d = block3_mesh_unpack(block3_mesh_pack(&c));
    CHECK(SDL_memcmp(&c, &d, sizeof c) == 0);
}

/* ---- A measurement (printed) ---------------------------------------------------------------------- */

static double time_section(Uint32 flags, int reps)
{
    const Uint64 t0 = SDL_GetPerformanceCounter();
    for (int r = 0; r < reps; r++) mesh(flags, g_out, &g_scratch, false);
    return (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency() * 1e6 / reps;
}

static void measure(void)
{
    clear_pad();
    const double air = time_section(0, 200);
    /* A surface from the plain generator: hills of grass over dirt and stone, a pond; the section holding the
     * ground of column (0, 0), with its border from the eight round it. */
    static Block3Draft draft;
    static const Block3Layers land = {
        .top = 3, .under = 2, .deep = STONE, .speck = LAMP, .water = WATER, .ground_y = 8, .water_y = 6,
        .under_depth = 3, .hills = 4.0f, .hill_size = 24.0f, .speck_chance = 0.01f,
    };
    const Block3Config cfg = block3_config(0, 2, 9, 200);
    Uint64 *store = SDL_calloc(1, block3_bytes(&cfg));
    Block3Grid *g = (Block3Grid *)(void *)store;
    if (g == NULL || !block3_init(g, block3_bytes(&cfg), &cfg)) return;
    for (Sint32 cz = -1; cz <= 1; cz++) {
        for (Sint32 cx = -1; cx <= 1; cx++) {
            block3_draft_begin(&draft, &cfg, cx, cz);
            block3_generate_layers(&land, 5, &draft);
            block3_column_load_draft(g, &draft, false);
        }
    }
    const Block3Near near = block3_near(g, 0, 0);
    block3_near_padded(g, &near, 0, g_pad);
    SDL_free(store);
    for (int i = 0; i < BLOCK3_PADDED_CELLS; i++) {   /* grass is kind 3 here (leaves): make it rock-like dirt */
        if (block3_kind_of(g_pad[i]) == 3) g_pad[i] = DIRT;
    }
    const double surface = time_section(0, 200);
    Block3MeshCounts n = mesh(0, g_out, &g_scratch, false);
    const Uint32 surface_quads = block3_mesh_total(&n), surface_faces = n.faces[0] + n.faces[1] + n.faces[2];
    g_rng = 99;
    for (int i = 0; i < BLOCK3_PADDED_CELLS; i++) g_pad[i] = next_rand() % 100 < 55 ? STONE : 0;   /* a busy cave */
    const double cave = time_section(0, 100);
    for (int y = -1; y < 17; y++) {
        for (int z = -1; z < 17; z++) {
            for (int x = -1; x < 17; x++) g_pad[at(x, y, z)] = (x + y + z + 3) % 2 ? STONE : 0;
        }
    }
    const double checker = time_section(0, 50);
    SDL_Log("block3d_mesh: a section takes %.1f us (air), %.1f us (a surface: %u quads for %u faces), %.1f us (a busy cave), "
            "%.1f us (a checkerboard); one thread, this build",
            air, surface, (unsigned)surface_quads, (unsigned)surface_faces, cave, checker);
}

int main(void)
{
    test_single_cube();
    test_light_bytes();
    test_two_cubes_and_floor();
    test_rules();
    test_lowered_liquid();
    test_ao_and_diagonal();
    test_face_looks();
    test_edge_shade();
    test_merge_changes_nothing();
    test_worst_case();
    test_padded_borders();
    test_same_bytes();
    measure();
    return test_finish();
}
