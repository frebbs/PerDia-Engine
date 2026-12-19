/* =============================================================================
 * tests/test_block3d_origin.c: a block world walked far from its start
 * (physics/block3d_origin.h, and what uses it)
 *
 * What is checked:
 *   - FOLLOWING: the origin stays put within the reach and moves by whole
 *     cells past it, on x and z only, both ways; the world place is the same
 *     to the last bit before and after (the shift is exact); a NaN, a place
 *     too far for one step, or an origin at the grid's range is not moved;
 *   - the CONVERSIONS: a cell's corner, the cell of a place (a tiny negative
 *     float is the cell below), doubles there and back, 10 000 km out;
 *   - the WALKING BODY across rebases: the same walk (a room of separate
 *     cells, jumping, turning at the walls, a rebase every few metres) at home
 *     and 10 000 km out east and west gives the same floats tick by tick, bit
 *     for bit, and world places exactly 10 000 km apart; the same walk out
 *     there in plain floats from the world's zero (the CONTROL) barely moves,
 *     so the test can tell a floating origin from none;
 *   - the RAYS from the eye there: the same cells (less the offset) and the
 *     same distances, bit for bit;
 *   - the MESHES' places (the lit pass's sections, depth3_blocks_place's sums:
 *     block3_origin_place): exact small floats from the origin, however far
 *     out; and the PATTERNS' place, the sums of engine_block3d_place.glsl done
 *     here in floats as the shader does them: the world corner modulo 4096 for
 *     every origin (so a rebase changes no pixel), and the corner itself near
 *     the world's zero with the origin there (so the old pictures stay);
 *   - the SUN'S SHADOW MAPS across a rebase: with Depth3Scene.origin given,
 *     the maps put every world point on the same place of their texels from
 *     either origin (the whole-texel steps counted from the world's zero);
 *     without it (the control) they slide by part of a texel;
 *   - the SHIFTS of what a game keeps: the body's two places, the spawner's
 *     things and notes.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/block3d.h"
#include "physics/block3d_kinds.h"
#include "physics/block3d_origin.h"
#include "physics/block3d_ray.h"
#include "physics/block3d_trace.h"
#include "physics/pmove3d.h"
#include "render3d/depth3d.h"
#include "systems/spawn3d.h"

enum { K_AIR, K_STONE, K_GLASS, K_COUNT };

static const Block3Kind KINDS[K_COUNT] = {
    [K_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [K_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15 },
    [K_GLASS] = { .name = "glass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CLEAR },
};

static Block3Draft g_draft;   /* 512 KB: static, never on the stack */

/* 10 000 km in cells (metres): a whole number of columns (625 000), so a room there is the room at home moved. */
static const Sint32 FAR = 10000000;
/* The walk's reach: small, so a walk round a room of 64 m rebases again and again. */
static const float WALK_REACH = 8.0f;

/* ---- Following ------------------------------------------------------------------------------------ */

/* Two world places, the same to the last bit (doubles made from whole numbers and floats are exact). */
static bool same_world(DVec3 a, DVec3 b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

static void test_follow(void)
{
    Block3Pos o = { 100, 7, -200 };
    Vec3 shift;
    /* Within the reach on x and z (y may be anything): nothing moves. */
    CHECK(!block3_origin_follow(&o, vec3(16.0f, 900.0f, -16.0f), 16.0f, &shift));
    CHECK(o.x == 100 && o.y == 7 && o.z == -200 && shift.x == 0.0f && shift.y == 0.0f && shift.z == 0.0f);
    /* Past it: to the walker's own cell, both ways; y stays. */
    const Vec3 at = vec3(30.25f, 900.5f, -30.25f);
    const DVec3 before = block3_origin_world(o, at);
    CHECK(block3_origin_follow(&o, at, 16.0f, &shift));
    CHECK(o.x == 130 && o.y == 7 && o.z == -231 && shift.x == 30.0f && shift.y == 0.0f && shift.z == -31.0f);
    const Vec3 after = vec3_sub(at, shift);
    CHECK(after.x == 0.25f && after.y == 900.5f && after.z == 0.75f);
    CHECK(same_world(before, block3_origin_world(o, after)));
    /* One axis alone. */
    o = (Block3Pos){ 0, 0, 0 };
    CHECK(block3_origin_follow(&o, vec3(3.0f, 0.0f, -512.001f), BLOCK3_ORIGIN_REACH, &shift));
    CHECK(o.x == 0 && o.z == -513 && shift.x == 0.0f && shift.z == -513.0f);
    CHECK(block3_origin_follow(&o, vec3(-9.5f, 0.0f, 0.0f), 0.0f, NULL) && o.x == -10);   /* reach 0: every step; no shift asked */
    /* Exact for any float place, a fine one far from its zero included: (at - shift) + origin is the same place. */
    Uint64 state = 12345;
    for (int i = 0; i < 2000; i++) {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        const float x = ((float)(Sint32)(state >> 33) / 1024.0f) * (i % 3 == 0 ? 1.0f : 0.01f);
        Block3Pos p = { (Sint32)(state & 0xFFFF) - 32768 + FAR, 0, -FAR };
        const Vec3 v = vec3(x, 0.0f, -x);
        const DVec3 w = block3_origin_world(p, v);
        if (block3_origin_follow(&p, v, 4.0f, &shift)) CHECK(same_world(w, block3_origin_world(p, vec3_sub(v, shift))));
    }
    /* Not moved: a NaN, a place no float origin step can take, the edge of the grid's range. */
    o = (Block3Pos){ 5, 0, 5 };
    CHECK(!block3_origin_follow(&o, vec3(SDL_sqrtf(-1.0f), 0.0f, 1.0e30f), 1.0f, &shift) && o.x == 5 && o.z == 5 && shift.x == 0.0f);
    o = (Block3Pos){ SDL_MAX_SINT32 - 5, 0, SDL_MIN_SINT32 + 5 };
    CHECK(!block3_origin_follow(&o, vec3(100.0f, 0.0f, -100.0f), 1.0f, &shift));
    CHECK(o.x == SDL_MAX_SINT32 - 5 && o.z == SDL_MIN_SINT32 + 5 && shift.x == 0.0f && shift.z == 0.0f);
    CHECK(!block3_origin_follow(NULL, vec3(100.0f, 0.0f, 0.0f), 1.0f, &shift) && shift.x == 0.0f);
}

static void test_conversions(void)
{
    const Block3Pos o = { FAR + 3, -2, -FAR - 7 };
    const Vec3 p = block3_origin_place(o, (Sint64)FAR + 19, 30, -(Sint64)FAR - 23);
    CHECK(p.x == 16.0f && p.y == 32.0f && p.z == -16.0f);
    /* The cell of a place: a hair below a cell's corner is the cell below, never rounded into the corner's. */
    Block3Pos c = block3_origin_cell(o, vec3(-1.0e-30f, 0.0f, 2.999999f));
    CHECK(c.x == FAR + 2 && c.y == -2 && c.z == -FAR - 5);
    c = block3_origin_cell(o, vec3(0.0f, -0.5f, -0.0f));
    CHECK(c.x == FAR + 3 && c.y == -3 && c.z == -FAR - 7);
    c = block3_origin_cell((Block3Pos){ 0, 0, 0 }, vec3(SDL_sqrtf(-1.0f), 0.0f, 0.0f));
    CHECK(c.x == 0);   /* a NaN: cell 0, not undefined behaviour */
    /* Doubles there and back, 10 000 km out: the float comes back whole. */
    const Vec3 v = vec3(0.123456f, 1.5f, -7.000488f);
    const DVec3 w = block3_origin_world(o, v);
    CHECK(SDL_fabs(w.x - ((double)FAR + 3.123456)) < 1.0e-6);
    const Vec3 back = block3_origin_local(o, w);
    CHECK(back.x == v.x && back.y == v.y && back.z == v.z);
    /* An origin for a walker put down: the cell under it on x and z, y 0; its floats then small. */
    const Block3Pos at = block3_origin_at(dvec3(-(double)FAR - 0.25, 812.5, 4.75));
    CHECK(at.x == -FAR - 1 && at.y == 0 && at.z == 4);
    const Vec3 l = block3_origin_local(at, dvec3(-(double)FAR - 0.25, 812.5, 4.75));
    CHECK(l.x == 0.75f && l.y == 812.5f && l.z == 0.75f);
}

/* ---- The walking body across rebases ---------------------------------------------------------------- */

/* A room on 4 x 4 columns from cell (ox, oz): a floor of separate cells with its top at y = 0, a step a block
 * high (x 20 .. 27), a glass wall (x 44, z 0 .. 40), a ceiling at y = 3 over z 48 .. 55; the same relative to
 * its corner wherever it is. */
static Block3Grid *room(Sint32 ox, Sint32 oz)
{
    Block3Config cfg = block3_config(-16, 2, 16, 1024);
    cfg.unloaded = K_STONE;
    Block3Grid *g = SDL_malloc(block3_bytes(&cfg));
    if (g == NULL || !block3_init(g, block3_bytes(&cfg), &cfg)) {
        SDL_free(g);
        return NULL;
    }
    for (int i = 0; i < 16; i++) {
        block3_draft_begin(&g_draft, &cfg, block3_floor16(ox) + i % 4, block3_floor16(oz) + i / 4);
        block3_column_load_draft(g, &g_draft, false);
    }
    block3_fill(g, (Block3Pos){ ox, -16, oz }, (Block3Pos){ ox + 63, -1, oz + 63 }, K_STONE);
    block3_fill(g, (Block3Pos){ ox + 20, 0, oz }, (Block3Pos){ ox + 27, 0, oz + 63 }, K_STONE);
    block3_fill(g, (Block3Pos){ ox + 44, 0, oz }, (Block3Pos){ ox + 44, 3, oz + 40 }, K_GLASS);
    block3_fill(g, (Block3Pos){ ox, 3, oz + 48 }, (Block3Pos){ ox + 15, 3, oz + 55 }, K_STONE);
    return g;
}

/* A walk's state: the body (floats from 'origin') and the origin. */
typedef struct Walker {
    PmoveBody body;
    Block3Pos origin;
    int       rebases;
    float     widest;   /* the largest |float| of the feet on x or z at any tick */
} Walker;

/* The feet in the room, metres from its corner (doubles: the same bits in every run that has the same floats
 * and the same origin less corner). */
static DVec3 in_room(const Walker *w, Sint32 ox, Sint32 oz)
{
    return dvec3((double)((Sint64)w->origin.x - ox) + (double)w->body.pos.x, (double)w->body.pos.y,
                 (double)((Sint64)w->origin.z - oz) + (double)w->body.pos.z);
}

/* One tick of the scripted walk in the room at (ox, oz): the rebase first (if 'follow'), then a turn at the
 * room's edges, a jump now and then, and pmove3 through the grid from the walker's origin. */
static void walk_tick(Walker *w, const Block3Grid *g, Sint32 ox, Sint32 oz, bool follow, int i)
{
    Vec3 shift;
    if (follow && block3_origin_follow(&w->origin, w->body.pos, WALK_REACH, &shift)) {
        pmove3_shift(&w->body, shift);
        w->rebases++;
    }
    const DVec3 r = in_room(w, ox, oz);
    if (r.x < 4.0 || r.x > 60.0 || r.z < 4.0 || r.z > 60.0) {   /* at an edge: back across the room, a little aside */
        w->body.yaw = SDL_atan2f((float)(32.0 - r.x), (float)(30.0 - r.z)) + 0.4f;   /* yaw 0 looks along +z */
    }
    const PmoveTuning t = pmove3_default_tuning();
    const Block3Frame f = { g, KINDS, K_COUNT, w->origin };
    const PmoveWorld pw = { block3_pmove_trace, (void *)&f };
    w->body.prev_pos = w->body.pos;
    pmove3_tick(&w->body, &t, &pw, &(PmoveCmd){ .forward = 1.0f, .jump = (i % 50) == 0 }, 1.0f / 60.0f);
    w->widest = SDL_max(w->widest, SDL_max(SDL_fabsf(w->body.pos.x), SDL_fabsf(w->body.pos.z)));
}

/* A walker standing at (8.5, 0, 8.5) from the room's corner (ox, oz), its origin 'origin'. */
static Walker walker_at(Sint32 ox, Sint32 oz, Block3Pos origin)
{
    Walker w = { .origin = origin };
    const PmoveTuning t = pmove3_default_tuning();
    const DVec3 feet = dvec3((double)ox + 8.5, 0.0, (double)oz + 8.5);
    pmove3_spawn(&w.body, &t, block3_origin_local(origin, feet), 0.37f);
    return w;
}

static void test_walk_far(void)
{
    enum { TICKS = 3000 };
    Block3Grid *home = room(0, 0), *east = room(FAR, -FAR), *west = room(-FAR - 64, FAR + 16);
    REQUIRE(home != NULL && east != NULL && west != NULL);
    Walker a = walker_at(0, 0, (Block3Pos){ 0, 0, 0 });
    Walker e = walker_at(FAR, -FAR, (Block3Pos){ FAR, 0, -FAR });
    Walker w = walker_at(-FAR - 64, FAR + 16, (Block3Pos){ -FAR - 64, 0, FAR + 16 });
    int differ = 0;
    for (int i = 0; i < TICKS; i++) {
        walk_tick(&a, home, 0, 0, true, i);
        walk_tick(&e, east, FAR, -FAR, true, i);
        walk_tick(&w, west, -FAR - 64, FAR + 16, true, i);
        const bool same = same_bytes(&a.body, &e.body, sizeof a.body) && same_bytes(&a.body, &w.body, sizeof a.body);
        const bool origins = a.origin.x == e.origin.x - FAR && a.origin.z == e.origin.z + FAR &&
                             a.origin.x == w.origin.x + FAR + 64 && a.origin.z == w.origin.z - FAR - 16;
        differ += !(same && origins);
    }
    CHECK(differ == 0);
    CHECK(a.rebases > 20 && a.rebases == e.rebases && a.rebases == w.rebases);
    CHECK(a.widest <= WALK_REACH + 1.0f && e.widest <= WALK_REACH + 1.0f);
    /* The world places: exactly the rooms' offset apart (doubles from whole numbers and the same floats). */
    const DVec3 pa = block3_origin_world(a.origin, a.body.pos), pe = block3_origin_world(e.origin, e.body.pos);
    CHECK(pe.x - pa.x == (double)FAR && pe.z - pa.z == -(double)FAR && pe.y == pa.y);
    /* It walked: far from where it began, on the ground, the floor never left (y never below the floor's top). */
    const DVec3 r = in_room(&a, 0, 0);
    CHECK(a.body.on_ground && r.y >= -0.001 && (SDL_fabs(r.x - 8.5) > 4.0 || SDL_fabs(r.z - 8.5) > 4.0));
    /* THE CONTROL: the same walk out east with no floating origin (floats from the world's zero, where the nearest
     * are a metre apart): a tick's step of 17 cm rounds away, so in 120 ticks straight ahead the body hardly moves,
     * while the walk with the origin went 15 m and more. */
    Walker plain = walker_at(FAR, -FAR, (Block3Pos){ 0, 0, 0 });
    Walker fine = walker_at(FAR, -FAR, (Block3Pos){ FAR, 0, -FAR });
    for (int i = 1; i <= 120; i++) {
        walk_tick(&plain, east, FAR, -FAR, false, i);
        walk_tick(&fine, east, FAR, -FAR, true, i);
    }
    const DVec3 p0 = in_room(&plain, FAR, -FAR), f0 = in_room(&fine, FAR, -FAR);
    const double plain_went = SDL_sqrt((p0.x - 8.5) * (p0.x - 8.5) + (p0.z - 8.5) * (p0.z - 8.5));
    const double fine_went = SDL_sqrt((f0.x - 8.5) * (f0.x - 8.5) + (f0.z - 8.5) * (f0.z - 8.5));
    CHECK(fine_went > 15.0 && plain_went < 2.0);
    SDL_free(home);
    SDL_free(east);
    SDL_free(west);
}

/* ---- Rays from the eye far out ------------------------------------------------------------------- */

static void test_rays_far(void)
{
    Block3Grid *home = room(0, 0), *east = room(FAR, -FAR);
    REQUIRE(home != NULL && east != NULL);
    /* Eyes at the same floats from origins at the same place in each room (as after the walk's rebases). */
    const Block3Frame fh = { home, KINDS, K_COUNT, { 37, 0, 21 } }, fe = { east, KINDS, K_COUNT, { FAR + 37, 0, -FAR + 21 } };
    Uint64 state = 99;
    int differ = 0, hits = 0;
    for (int i = 0; i < 4000; i++) {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        const float a = (float)(state >> 40) / 16777216.0f * 6.2831853f, b = (float)((state >> 16) & 0xFFFF) / 65536.0f * 2.0f - 1.2f;
        const Vec3 eye = vec3((float)(i % 13) * 0.61f - 4.0f, 1.62f, (float)(i % 7) * 0.83f - 3.0f);
        const Vec3 dir = vec3(SDL_cosf(a) * SDL_cosf(b), SDL_sinf(b), SDL_sinf(a) * SDL_cosf(b));
        const Block3Ray rh = block3_ray(&fh, eye, dir, 40.0f, NULL), re = block3_ray(&fe, eye, dir, 40.0f, NULL);
        const bool same = rh.hit == re.hit && rh.distance == re.distance && rh.face == re.face &&
                          rh.cell.x == re.cell.x - FAR && rh.cell.y == re.cell.y && rh.cell.z == re.cell.z + FAR;
        differ += !same;
        hits += rh.hit;
    }
    CHECK(differ == 0 && hits > 1000);
    SDL_free(home);
    SDL_free(east);
}

/* ---- The meshes' and the patterns' places ------------------------------------------------------- */

/* engine_block3d_place.glsl's block3_pattern_place, one axis, in floats step for step as the shader does it. */
static float pattern_place(float place, float origin_wrap)
{
    const float period = (float)BLOCK3_LOOK_PERIOD;
    const float c = place + origin_wrap;
    return c - period * SDL_floorf((c + 0.5f * period) * (1.0f / period));
}

/* The world corner 'v' wrapped into -period/2 .. period/2 - 1, in whole numbers. */
static Sint64 wrapped(Sint64 v)
{
    const Sint64 p = BLOCK3_LOOK_PERIOD, h = p / 2;
    Sint64 m = (v + h) % p;
    if (m < 0) m += p;
    return m - h;
}

static void test_mesh_places(void)
{
    /* A section's place (depth3_blocks_place: its corner less the origin, through block3_origin_place) is a small,
     * exact float however far out; columns far past what Sint32 * 16 holds are summed in Sint64. */
    const Sint32 big_cx = 134217000;   /* near the grid's last column */
    const Block3Pos near_big = { big_cx * 16 + 5, 0, -big_cx * 16 - 9 };
    const Vec3 p = block3_origin_place(near_big, (Sint64)(big_cx + 2) * 16, -64, -(Sint64)(big_cx + 3) * 16);
    CHECK(p.x == 27.0f && p.y == -64.0f && p.z == -39.0f);
    /* The patterns' place for every origin is the world corner modulo the period: the same before and after any
     * rebase, so no pixel changes. Origins far out both ways, near the period's edges and the grid's range. */
    const Sint32 origins[] = { 0, 1, -1, 2047, 2048, -2048, -2049, 4095, 4096, FAR, -FAR, FAR + 2047, -FAR - 2049,
                               SDL_MAX_SINT32 - 3000, SDL_MIN_SINT32 + 3000 };
    int differ = 0;
    for (size_t i = 0; i < SDL_arraysize(origins); i++) {
        const Block3Pos o = { origins[i], origins[i] % 977, -origins[i] };
        float look[3];
        block3_origin_look(o, look);
        CHECK(look[0] >= -2048.0f && look[0] < 2048.0f && (Sint64)look[0] == wrapped(o.x));
        for (Sint64 corner = (Sint64)o.x / 16 * 16 - 2400; corner <= (Sint64)o.x + 2400; corner += 16) {
            if (corner < SDL_MIN_SINT32 || corner > SDL_MAX_SINT32) continue;
            const Vec3 place = block3_origin_place(o, corner, 0, -corner);
            differ += pattern_place(place.x, look[0]) != (float)wrapped(corner);
            differ += pattern_place(place.z, look[2]) != (float)wrapped(-corner);
        }
    }
    CHECK(differ == 0);
    /* With the origin at the world's zero, within 2048 cells of it the pattern's place is the corner itself: the
     * pictures drawn before the origin could move are unchanged. */
    int moved = 0;
    for (Sint64 corner = -2048; corner < 2048; corner += 16) {
        const float v = (float)corner;
        moved += pattern_place(v, 0.0f) != v;
    }
    CHECK(moved == 0);
}

/* ---- The sun's shadow maps across a rebase ------------------------------------------------------- */

/* The largest distance, in texels, between where the two maps of 'a' and 'b' (the same world, drawn from
 * origins 'shift' apart: b's floats are a's less 'shift') put a ring of world points round the eye. */
static double map_slide(const Depth3Scene *a, const Depth3Scene *b, Vec3 shift, int cascade)
{
    float ma[16], mb[16];
    depth3_shadow_matrix(a, cascade, ma);
    depth3_shadow_matrix(b, cascade, mb);
    const double texels_per_unit = (double)a->shadow_map_size / 2.0;   /* clip space is -1 .. 1 across the map */
    double most = 0.0;
    for (int i = 0; i < 64; i++) {
        const Vec3 p = vec3_add(a->eye, vec3((float)(i % 8) * 3.25f - 12.0f, (float)(i % 5) - 2.0f, (float)(i / 8) * 2.75f - 9.0f));
        const Vec3 q = vec3_sub(p, shift);
        for (int row = 0; row < 2; row++) {
            const double ca = (double)ma[row] * p.x + (double)ma[4 + row] * p.y + (double)ma[8 + row] * p.z + (double)ma[12 + row];
            const double cb = (double)mb[row] * q.x + (double)mb[4 + row] * q.y + (double)mb[8 + row] * q.z + (double)mb[12 + row];
            most = SDL_max(most, SDL_fabs(ca - cb) * texels_per_unit);
        }
    }
    return most;
}

static void test_shadow_maps(void)
{
    Depth3Scene a, b;
    depth3_scene_default(&a);
    a.sun_dir = vec3_normalise(vec3(0.43f, 0.81f, -0.29f), vec3(0.0f, 1.0f, 0.0f));
    a.view = basis3_from_yaw_pitch_roll(0.7f, 0.2f, 0.0f);
    a.shadow_map_size = 2048;
    a.shadow_range = 40.0f;
    a.shadow_far_range = 160.0f;
    a.shadow_depth = 200.0f;
    const Block3Pos oa = { FAR + 5, 0, -FAR - 3 }, ob = { FAR + 5 + 37, 0, -FAR - 3 - 21 };   /* a rebase apart */
    const Vec3 shift = vec3(37.0f, 0.0f, -21.0f);
    a.eye = vec3(36.3f, 7.62f, -20.15f);
    a.origin = block3_origin_world(oa, vec3(0.0f, 0.0f, 0.0f));
    b = a;
    b.eye = vec3_sub(a.eye, shift);
    b.origin = block3_origin_world(ob, vec3(0.0f, 0.0f, 0.0f));
    for (int c = 0; c < DEPTH3_SHADOW_CASCADES; c++) CHECK(map_slide(&a, &b, shift, c) < 0.002);   /* rounding only */
    /* The control: the same two scenes with no origin given slide by part of a texel (the edges would crawl). */
    a.origin = b.origin = dvec3(0.0, 0.0, 0.0);
    CHECK(map_slide(&a, &b, shift, 0) > 0.05);
}

/* ---- What a game shifts --------------------------------------------------------------------------- */

static void test_shifts(void)
{
    PmoveBody b = { 0 };
    const PmoveTuning t = pmove3_default_tuning();
    pmove3_spawn(&b, &t, vec3(20.5f, 3.0f, -20.25f), 0.0f);
    b.prev_pos = vec3(19.5f, 3.0f, -19.25f);
    b.vel = vec3(1.0f, 2.0f, 3.0f);
    pmove3_shift(&b, vec3(20.0f, 0.0f, -21.0f));
    CHECK(b.pos.x == 0.5f && b.pos.y == 3.0f && b.pos.z == 0.75f && b.prev_pos.x == -0.5f && b.prev_pos.z == 1.75f);
    CHECK(b.vel.x == 1.0f && b.vel.y == 2.0f && b.vel.z == 3.0f);
    pmove3_shift(NULL, vec3(1.0f, 0.0f, 0.0f));   /* nothing */
    static Spawn3 s;
    spawn3_init(&s, NULL, 7);
    s.things[3].active = true;
    s.things[3].pos = vec3(40.0f, 1.0f, 50.0f);
    s.things[4].pos = vec3(40.0f, 1.0f, 50.0f);   /* not in use: left */
    s.recent[0].at = vec3(-30.0f, 0.0f, 10.0f);
    s.recent[1].at = vec3(-30.0f, 0.0f, 10.0f);   /* not yet written (recent_total 1): left */
    s.recent_total = 1;
    spawn3_shift(&s, vec3(32.0f, 0.0f, 48.0f));
    CHECK(s.things[3].pos.x == 8.0f && s.things[3].pos.y == 1.0f && s.things[3].pos.z == 2.0f && s.things[4].pos.x == 40.0f);
    CHECK(s.recent[0].at.x == -62.0f && s.recent[0].at.z == -38.0f && s.recent[1].at.x == -30.0f);
}

int main(void)
{
    test_follow();
    test_conversions();
    test_walk_far();
    test_rays_far();
    test_mesh_places();
    test_shadow_maps();
    test_shifts();
    return test_finish();
}
