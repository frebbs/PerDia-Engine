/* =============================================================================
 * tests/test_depth3d_decals.c: decals (render3d/depth3d_decals.h), headless
 *
 * The shader's own sums (assets/shaders/engine_decals3d_sums.glsl, compiled
 * as C by the engine: depth3d_decals_sums.c) held to known answers:
 *   - the BOX: a decal's rows take its middle to (0, 0, 0), the ends of its
 *     axes to 1, its picture's v up a wall and along +z on a floor, turned by
 *     its turn; a growing decal's picture grows, its depth does not;
 *   - the FADES: by the surface's angle (all of it facing the decal, none at
 *     its 'gone' angle or turned away: a thin wall's far side), by depth
 *     (none at the box's ends), by life (whole, then fading over its last
 *     seconds, then gone; for ever with no life) and the growth (30 % to 100 %);
 *   - the PROFILES: each covers its middle (a ring does not) and nothing past
 *     its reach, two seeds make two splats, a bullet hole is dark in its core,
 *     each glyph is where it should be, edges are smoothed over 'aa'.
 * The CPU side (a collecting pass, no GPU):
 *   - a decal is made ONCE, in the frame whose ticks hold its tick, never for
 *     a tick passed; the pool after a run of ticks is the same in frames of
 *     one tick and in frames of several (what makes a replay's marks repeat);
 *   - the RING: past its limit the oldest goes (counted when still alive), a
 *     lowered limit lets the oldest go, a clock going back clears it, lives end;
 *   - the BINNING: a decal in front of the eye is listed in the box of the
 *     view its middle falls in, one behind the eye in none; where many reach
 *     one box it keeps the youngest DEPTH3_DECALS_CELL_MAX, oldest first;
 *     the rows as the shader reads them; refusals; the presets.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_TICK_DT */
#include "render3d/depth3d_decals.h"
#include "render3d/depth3d_decals_internal.h"

static bool near(float a, float b, float tolerance)
{
    return SDL_fabsf(a - b) <= tolerance;
}

/* Where the world point 'p' falls in a decal's rows ('rows', 28 floats): u, v, w. */
static Vec3 in_box(const float *rows, Vec3 p)
{
    return vec3(dc3_project(p.x, p.y, p.z, rows[0], rows[1], rows[2], rows[3]),
                dc3_project(p.x, p.y, p.z, rows[4], rows[5], rows[6], rows[7]),
                dc3_project(p.x, p.y, p.z, rows[8], rows[9], rows[10], rows[11]));
}

/* ---- The shader's sums ------------------------------------------------------ */

static void test_box(void)
{
    /* A wall facing -z, 2 m wide, 1 m high, 0.3 m deep each way, at (1, 2, 5). */
    const Depth3Decal wall = { .at = { 1, 2, 5 }, .normal = { 0, 0, -3 }, .width = 2, .height = 1, .depth = 0.3f,
                               .color = { 1, 1, 1, 1 } };
    const Depth3DecalBox b = depth3_decal_box(&wall, 1.0f);
    CHECK(near(b.n.z, -1.0f, 1e-6f) && near(b.v.y, 1.0f, 1e-6f));   /* v is up a wall */
    CHECK(near(vec3_dot(b.u, b.v), 0.0f, 1e-6f) && near(vec3_dot(b.u, b.n), 0.0f, 1e-6f));
    CHECK(near(vec3_dot(vec3_cross(b.v, b.n), b.u), 1.0f, 1e-6f));   /* u = v x n */
    CHECK(near(b.half_u, 1.0f, 1e-6f) && near(b.half_v, 0.5f, 1e-6f) && near(b.half_n, 0.3f, 1e-6f));
    CHECK(near(depth3_decal_reach(&b), SDL_sqrtf(1.0f + 0.25f + 0.09f), 1e-5f));
    float rows[28];
    depth3_decals_record(&wall, 1.0f, 0.5f, rows);
    Vec3 q = in_box(rows, wall.at);
    CHECK(near(q.x, 0.0f, 1e-5f) && near(q.y, 0.0f, 1e-5f) && near(q.z, 0.0f, 1e-5f));
    q = in_box(rows, vec3_add(wall.at, vec3_scale(b.u, 1.0f)));
    CHECK(near(q.x, 1.0f, 1e-5f) && near(q.y, 0.0f, 1e-5f));
    q = in_box(rows, vec3(1.0f, 2.5f, 5.0f));   /* half a metre up: the picture's top */
    CHECK(near(q.y, 1.0f, 1e-5f) && near(q.x, 0.0f, 1e-5f));
    q = in_box(rows, vec3(1.0f, 2.0f, 4.7f));   /* 0.3 m out of the wall, towards the eye */
    CHECK(near(q.z, 1.0f, 1e-5f));
    CHECK(near(rows[15], 0.5f, 1e-6f) && near(rows[26], -1.0f, 1e-6f) && near(rows[27], DEPTH3_DECAL_ANGLE, 1e-6f));
    CHECK(rows[23] < 0.0f && rows[20] == 0.0f);   /* no picture; the surface's shine left */
    /* A floor: v along +z; a quarter turn turns v to -x... (v = v0 cos - u0 sin). */
    Depth3Decal floor = { .at = { 0, 0, 0 }, .normal = { 0, 1, 0 }, .width = 1, .height = 1, .color = { 1, 1, 1, 1 } };
    Depth3DecalBox f = depth3_decal_box(&floor, 1.0f);
    CHECK(near(f.v.z, 1.0f, 1e-6f) && near(f.n.y, 1.0f, 1e-6f));
    const Vec3 u0 = f.u;
    floor.turn = SDL_PI_F * 0.5f;
    f = depth3_decal_box(&floor, 1.0f);
    CHECK(near(vec3_dot(f.v, u0), -1.0f, 1e-5f) && near(vec3_dot(f.u, vec3(0, 0, 1)), 1.0f, 1e-5f));
    /* Growing: the picture at 0.3 of its size, the depth whole. */
    f = depth3_decal_box(&floor, 0.3f);
    CHECK(near(f.half_u, 0.15f, 1e-6f) && near(f.half_v, 0.15f, 1e-6f));
}

static void test_fades(void)
{
    const float gone = 0.35f;
    CHECK(near(dc3_angle_fade(1.0f, gone), 1.0f, 1e-6f));
    CHECK(dc3_angle_fade(gone, gone) == 0.0f && dc3_angle_fade(0.0f, gone) == 0.0f);   /* a step's side under a floor's mark */
    CHECK(dc3_angle_fade(-1.0f, gone) == 0.0f);                                       /* the far side of a thin wall */
    const float mid = dc3_angle_fade(gone + 0.125f, gone);
    CHECK(mid > 0.4f && mid < 0.6f);
    CHECK(near(dc3_angle_fade(0.7071f, gone), 1.0f, 1e-6f));   /* a pillar's corner at 45 degrees: whole on both faces */
    CHECK(dc3_depth_fade(0.0f) == 1.0f && dc3_depth_fade(0.6f) == 1.0f && dc3_depth_fade(-1.0f) == 0.0f);
    CHECK(dc3_depth_fade(0.8f) > 0.0f && dc3_depth_fade(0.8f) < 1.0f);
    /* Life: 10 s, fading over its last 2. */
    CHECK(dc3_life(0.0f, 10.0f, 2.0f) == 1.0f && dc3_life(8.0f, 10.0f, 2.0f) == 1.0f);
    CHECK(near(dc3_life(9.0f, 10.0f, 2.0f), 0.5f, 1e-6f));
    CHECK(dc3_life(10.0f, 10.0f, 2.0f) == 0.0f && dc3_life(10.0f, 10.0f, 0.0f) == 0.0f && dc3_life(9.9f, 10.0f, 0.0f) == 1.0f);
    CHECK(dc3_life(1e6f, 0.0f, 2.0f) == 1.0f && dc3_life(-0.1f, 0.0f, 0.0f) == 0.0f);   /* no life: for ever; unborn: none */
    CHECK(dc3_grow(5.0f, 0.0f) == 1.0f && near(dc3_grow(0.0f, 3.0f), 0.3f, 1e-6f) && near(dc3_grow(3.0f, 3.0f), 1.0f, 1e-6f));
    CHECK(dc3_grow(1.0f, 3.0f) > 0.3f + 0.7f / 3.0f);   /* quick at first */
}

/* The share of a 64 x 64 grid over the box a profile covers. */
static float coverage(float profile, float param, Uint32 seed)
{
    float sum = 0.0f;
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            sum += dc3_cover(profile, ((float)x + 0.5f) / 32.0f - 1.0f, ((float)y + 0.5f) / 32.0f - 1.0f, param, seed, 0.02f);
        }
    }
    return sum / 4096.0f;
}

static void test_profiles(void)
{
    const float aa = 0.01f;
    for (int p = 0; p < DEPTH3_DECAL_PROFILES; p++) {
        const float c = coverage((float)p, 0.0f, 9u);
        CHECK(c > 0.005f && c < 1.0f);
        for (int k = 0; k < 4 && p != DEPTH3_DECAL_SQUARE; k++) {   /* never anything at the box's corners (but a square's) */
            CHECK(dc3_cover((float)p, k & 1 ? 0.995f : -0.995f, k & 2 ? 0.995f : -0.995f, 0.0f, 9u, aa) <= 0.0f);
        }
        const float middle = dc3_cover((float)p, 0.0f, 0.0f, 0.0f, 9u, aa);
        if (p == DEPTH3_DECAL_RING) CHECK(middle <= 0.0f);   /* a ring is empty inside */
        else CHECK(middle > 0.9f);
    }
    CHECK(near(coverage(DEPTH3_DECAL_SQUARE, 0.0f, 1u), 1.0f, 0.05f));
    CHECK(SDL_fabsf(coverage(DEPTH3_DECAL_SPLAT, 0.0f, 1u) - coverage(DEPTH3_DECAL_SPLAT, 0.0f, 2u)) > 1e-3f);   /* two seeds, two splats */
    CHECK(coverage(DEPTH3_DECAL_SPLAT, 0.0f, 5u) == coverage(DEPTH3_DECAL_SPLAT, 0.0f, 5u));                   /* one seed, one splat */
    CHECK(coverage(DEPTH3_DECAL_SPLAT, 1.0f, 3u) != coverage(DEPTH3_DECAL_SPLAT, 0.1f, 3u));                   /* its raggedness counts */
    /* A ring: in its band, not inside it. */
    CHECK(dc3_cover(DEPTH3_DECAL_RING, 0.9f, 0.0f, 0.0f, 1u, aa) > 0.99f && dc3_cover(DEPTH3_DECAL_RING, 0.5f, 0.0f, 0.0f, 1u, aa) == 0.0f);
    /* A hole: a dark core, its tone 1 out in its ring. */
    CHECK(near(dc3_tone(DEPTH3_DECAL_HOLE, 0.0f, 0.0f, 1u), 0.15f, 1e-6f));
    CHECK(near(dc3_tone(DEPTH3_DECAL_HOLE, 0.3f, 0.0f, 1u), 1.0f, 1e-6f));
    CHECK(dc3_tone(DEPTH3_DECAL_SCORCH, 0.3f, 0.2f, 1u) == 1.0f);
    /* A scorch: dark at its heart, thinning out, nothing beyond its rim. */
    CHECK(dc3_cover(DEPTH3_DECAL_SCORCH, 0.0f, 0.0f, 0.0f, 1u, aa) == 1.0f);
    CHECK(dc3_cover(DEPTH3_DECAL_SCORCH, 0.97f, 0.0f, 0.0f, 1u, aa) < dc3_cover(DEPTH3_DECAL_SCORCH, 0.3f, 0.0f, 0.0f, 1u, aa));
    /* The glyphs: the arrow's shaft and head on the middle line, nothing to its side; the cross's
     * middle; the warning's outline and mark; no way's bar. */
    CHECK(dc3_glyph_sd(0.0f, -0.5f, 0.0f) > 0.0f && dc3_glyph_sd(0.0f, 0.6f, 0.0f) > 0.0f && dc3_glyph_sd(0.6f, -0.5f, 0.0f) < 0.0f);
    CHECK(dc3_glyph_sd(0.0f, 0.0f, 1.0f) > 0.0f && dc3_glyph_sd(0.5f, 0.0f, 1.0f) < 0.0f && dc3_glyph_sd(0.4f, 0.4f, 1.0f) > 0.0f);
    CHECK(dc3_glyph_sd(0.0f, -0.65f, 2.0f) > 0.0f && dc3_glyph_sd(0.0f, 0.1f, 2.0f) > 0.0f && dc3_glyph_sd(0.25f, -0.2f, 2.0f) < 0.0f);
    CHECK(dc3_glyph_sd(0.0f, 0.0f, 3.0f) > 0.0f && dc3_glyph_sd(0.0f, 0.4f, 3.0f) < 0.0f && dc3_glyph_sd(0.0f, 0.75f, 3.0f) > 0.0f);
    /* An edge: a straight ramp one 'aa' each side. */
    CHECK(dc3_edge(0.0f, 0.1f) == 0.5f && dc3_edge(0.1f, 0.1f) == 1.0f && dc3_edge(-0.1f, 0.1f) == 0.0f);
    CHECK(dc3_hash(3u, 4u) == dc3_hash(3u, 4u) && dc3_hash(3u, 4u) != dc3_hash(4u, 4u) && dc3_unit(0xFFFFFFFFu) < 1.0f);
}

/* ---- The pool ------------------------------------------------------------------ */

static Depth3Vertex g_verts[64];

/* A decal on the floor 'x' metres along, 'life' seconds long, numbered by 'seed'. */
static Depth3Decal floor_mark(float x, float life, Uint32 seed)
{
    return (Depth3Decal){ .at = { x, 0, 5 }, .normal = { 0, 1, 0 }, .width = 0.5f, .height = 0.5f,
                          .color = { 0.3f, 0, 0, 1 }, .life = life, .seed = seed };
}

/* A frame on a collecting pass at 'tick': every decal of ticks first..last given (one a tick, at x = tick). */
static void frame(Depth3 *d, Uint64 tick, Uint64 first, Uint64 last, float life)
{
    REQUIRE(depth3_begin(d, NULL));
    depth3_decals_clock(d, tick, 0.0f);
    for (Uint64 t = first; t <= last; t++) {
        const Depth3Decal k = floor_mark((float)t, life, (Uint32)t);
        (void)depth3_decal(d, &k, t);
    }
    depth3_end(d, NULL, NULL);
}

/* The ticks of the decals in 'd''s pool, oldest first, into 'out' (at most 'max'): how many. */
static int pool_ticks(const Depth3 *d, Uint64 *out, int max)
{
    const struct Depth3DecalPass *p = d->decals;
    int n = 0;
    for (Uint64 seq = p->low; seq < p->made && n < max; seq++) out[n++] = p->ring[seq % DEPTH3_DECALS_MAX].tick;
    return n;
}

static void test_made_once(void)
{
    static Depth3 a, b;
    depth3_begin_collect(&a, g_verts, 64);
    depth3_begin_collect(&b, g_verts, 64);
    /* Each decal is given for 12 ticks after its own (a game gives it while it is recent). A: a frame a tick.
     * B: frames of 1, 3, 5, 0 (in the same tick), 7, 7 and 7 ticks. */
    for (Uint64 t = 100; t <= 130; t++) frame(&a, t, t >= 112 ? t - 11 : 100, t, 0.0f);
    const Uint64 b_ticks[] = { 100, 101, 104, 109, 109, 116, 123, 130 };
    for (int i = 0; i < 8; i++) frame(&b, b_ticks[i], b_ticks[i] >= 112 ? b_ticks[i] - 11 : 100, b_ticks[i], 0.0f);
    Uint64 ta[64], tb[64];
    const int na = pool_ticks(&a, ta, 64), nb = pool_ticks(&b, tb, 64);
    CHECK(na == 31 && nb == 31);   /* ticks 100..130, each once */
    bool same = na == nb;
    for (int i = 0; i < na && same; i++) same = ta[i] == tb[i] && ta[i] == 100u + (Uint64)i;
    CHECK(same);
    CHECK(depth3_decals_stats(&a).total == 31 && depth3_decals_stats(&b).total == 31 && depth3_decals_stats(&a).alive == 31);
    /* A decal for a tick already passed is never made; one for a tick to come waits for it. */
    frame(&a, 131, 120, 120, 0.0f);
    CHECK(depth3_decals_stats(&a).made == 0);
    frame(&a, 132, 133, 133, 0.0f);
    CHECK(depth3_decals_stats(&a).made == 0);
    frame(&a, 133, 133, 133, 0.0f);
    CHECK(depth3_decals_stats(&a).made == 1);
    depth3_shutdown(&a);
    depth3_shutdown(&b);
}

static void test_ring(void)
{
    static Depth3 d;
    depth3_begin_collect(&d, g_verts, 64);
    depth3_decals_limit(&d, 8);
    for (Uint64 t = 1; t <= 12; t++) frame(&d, t, t, t, 0.0f);
    Uint64 ticks[16];
    CHECK(pool_ticks(&d, ticks, 16) == 8 && ticks[0] == 5 && ticks[7] == 12);   /* the oldest four replaced */
    Depth3DecalStats st = depth3_decals_stats(&d);
    CHECK(st.replaced == 4 && st.total == 12 && st.alive == 8 && st.limit == 8);
    /* Given out of order within one frame: put in by their ticks. */
    REQUIRE(depth3_begin(&d, NULL));
    depth3_decals_clock(&d, 15, 0.0f);
    const Depth3Decal k15 = floor_mark(15, 0, 15), k13 = floor_mark(13, 0, 13), k14 = floor_mark(14, 0, 14);
    (void)depth3_decal(&d, &k15, 15);
    (void)depth3_decal(&d, &k13, 13);
    (void)depth3_decal(&d, &k14, 14);
    depth3_end(&d, NULL, NULL);
    CHECK(pool_ticks(&d, ticks, 16) == 8 && ticks[5] == 13 && ticks[6] == 14 && ticks[7] == 15);
    /* A lowered limit lets the oldest go at the next frame. */
    depth3_decals_limit(&d, 3);
    frame(&d, 16, 1, 0, 0.0f);
    CHECK(pool_ticks(&d, ticks, 16) == 3 && ticks[0] == 13);
    /* Lives: a decal of half a second is gone 31 ticks later (not counted alive, not counted replaced). */
    depth3_decals_limit(&d, 0);   /* back to the whole ring */
    frame(&d, 17, 17, 17, 0.5f);
    CHECK(depth3_decals_stats(&d).alive == 4);
    for (Uint64 t = 18; t <= 49; t++) frame(&d, t, 1, 0, 0.0f);
    CHECK(depth3_decals_stats(&d).alive == 3);
    /* A clock that goes back clears the pool. */
    frame(&d, 5, 5, 5, 0.0f);
    st = depth3_decals_stats(&d);
    CHECK(pool_ticks(&d, ticks, 16) == 1 && ticks[0] == 5 && st.total == 1 && st.replaced == 0);
    /* No clock: nothing made. */
    REQUIRE(depth3_begin(&d, NULL));
    const Depth3Decal k6 = floor_mark(6, 0, 6);
    CHECK(depth3_decal(&d, &k6, 6));
    depth3_end(&d, NULL, NULL);
    CHECK(depth3_decals_stats(&d).made == 0);
    depth3_decals_clear(&d);
    CHECK(pool_ticks(&d, ticks, 16) == 0);
    depth3_shutdown(&d);
}

static void test_refusals(void)
{
    static Depth3 d;
    depth3_begin_collect(&d, g_verts, 64);
    const Depth3Decal k = floor_mark(0, 0, 1);
    CHECK(!depth3_decal(&d, &k, 1));   /* outside a frame, no pool: nothing made, nothing counted */
    CHECK(d.decals == NULL);
    REQUIRE(depth3_begin(&d, NULL));
    depth3_decals_clock(&d, 1, 0.0f);
    Depth3Decal thin = k;
    thin.width = 0.0f;
    CHECK(!depth3_decal(&d, &thin, 1));
    Depth3Decal clear = k;
    clear.color.a = 0.0f;
    CHECK(!depth3_decal(&d, &clear, 1));
    int given = 0;
    for (int i = 0; i < DEPTH3_DECALS_GIVEN + 5; i++) given += depth3_decal(&d, &k, 1) ? 1 : 0;
    CHECK(given == DEPTH3_DECALS_GIVEN);
    depth3_end(&d, NULL, NULL);
    const Depth3DecalStats st = depth3_decals_stats(&d);
    CHECK(st.dropped == 7 && st.made == DEPTH3_DECALS_GIVEN);
    /* Its depth and angle filled when given: a third of the smaller size. */
    CHECK(near(d.decals->ring[0].decal.depth, 0.5f / 3.0f, 1e-6f) && d.decals->ring[0].decal.angle == DEPTH3_DECAL_ANGLE);
    depth3_shutdown(&d);
    /* A pass that never gives a decal has no pool. */
    depth3_begin_collect(&d, g_verts, 64);
    REQUIRE(depth3_begin(&d, NULL));
    depth3_end(&d, NULL, NULL);
    CHECK(d.decals == NULL && depth3_decals_stats(&d).total == 0);
    depth3_shutdown(&d);
}

/* ---- The binning -------------------------------------------------------------- */

static Uint32 g_words[DEPTH3_CLUSTER_CELLS * 2 + DEPTH3_DECALS_MAX_REFS];
static float g_rows[DEPTH3_DECALS_SHOWN * DEPTH3_DECAL_ROWS * 4];

/* The box of the view the world point 'p' falls in, seen through 'g' (as the shader picks it). */
static int box_of(const Depth3LightGrid *g, Vec3 p)
{
    const Vec3 d = vec3_sub(p, g->eye);
    const float x = vec3_dot(d, g->right), y = vec3_dot(d, g->up), z = vec3_dot(d, g->forward);
    const int col = (int)SDL_clamp((x / z + g->tan_x) / (2.0f * g->tan_x) * DEPTH3_CLUSTER_X, 0.0f, DEPTH3_CLUSTER_X - 1.0f);
    const int row = (int)SDL_clamp((g->tan_y - y / z) / (2.0f * g->tan_y) * DEPTH3_CLUSTER_Y, 0.0f, DEPTH3_CLUSTER_Y - 1.0f);
    return (depth3_light_slice(g, z) * DEPTH3_CLUSTER_Y + row) * DEPTH3_CLUSTER_X + col;
}

static void test_binning(void)
{
    static Depth3 d;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3(0.0f, 1.7f, 0.0f);   /* looking along +z */
    Depth3LightGrid g;
    depth3_light_grid(&g, &scene, 16.0f / 9.0f);
    depth3_begin_collect(&d, g_verts, 64);
    REQUIRE(depth3_begin(&d, NULL));
    depth3_decals_clock(&d, 10, 0.0f);
    /* 40 small marks at one place 6 m ahead (more than a box keeps), then one behind the eye. */
    for (Uint32 i = 0; i < 40; i++) {
        Depth3Decal k = floor_mark(0.0f, 0.0f, i);
        k.at = vec3(0.3f, 0.0f, 6.0f);
        k.width = k.height = 0.05f;
        (void)depth3_decal(&d, &k, 10);
    }
    Depth3Decal behind = floor_mark(0.0f, 0.0f, 99);
    behind.at = vec3(0.0f, 0.0f, -4.0f);
    (void)depth3_decal(&d, &behind, 10);
    depth3_end(&d, NULL, NULL);
    const Uint32 shown = depth3_decals_bin(&d, &g);
    CHECK(shown == 40);   /* the one behind the eye is not shown */
    const Uint32 first = 1000;   /* as if the lamps' table and lists took the first 1000 words */
    const Uint32 words = depth3_decals_write(&d, g_rows, 300, g_words, first);
    CHECK(words >= DEPTH3_CLUSTER_CELLS * 2 && d.decals->row_base == 300 && d.decals->table_base == first);
    const int box = box_of(&g, vec3(0.3f, 0.0f, 6.0f));
    const Uint32 start = g_words[box * 2], count = g_words[box * 2 + 1];
    CHECK(count == DEPTH3_DECALS_CELL_MAX);   /* the youngest 32 of the 40 */
    CHECK(start >= first + DEPTH3_CLUSTER_CELLS * 2 && start - first + count <= words);
    bool order = true;   /* oldest first: decal numbers 8..39 (decal j is the j-th oldest shown) */
    for (Uint32 k = 0; k < count; k++) order = order && g_words[start - first + k] == 8u + k;
    CHECK(order);
    CHECK(depth3_decals_stats(&d).cell_full >= 8);
    /* Decal j's rows: the 8th oldest's middle falls at (0, 0, 0) of its box. */
    const Vec3 q = in_box(g_rows + 8 * DEPTH3_DECAL_ROWS * 4, vec3(0.3f, 0.0f, 6.0f));
    CHECK(near(q.x, 0.0f, 1e-4f) && near(q.y, 0.0f, 1e-4f) && near(q.z, 0.0f, 1e-4f));
    CHECK(near(g_rows[8 * DEPTH3_DECAL_ROWS * 4 + 19], 8.0f, 0.0f));   /* its seed: the 8th given */
    /* The uniforms: how many, where. */
    Depth3FragmentUniforms u;
    SDL_zero(u);
    depth3_decals_uniforms(&d, &u);
    CHECK(u.ambient[3] == 40.0f && u.sky_up[3] == 300.0f && u.sun_dir[3] == (float)first);
    depth3_shutdown(&d);
}

static void test_presets(void)
{
    for (int i = 0; i < DEPTH3_DECALS_PRESETS; i++) {
        const Depth3Decal k = depth3_decal_preset((Depth3DecalPreset)i, vec3(1, 2, 3), vec3(0, 1, 0), 0.4f, 7u);
        CHECK(k.width == 0.4f && k.height == 0.4f && k.color.a > 0.0f && k.profile >= 0 && k.profile < DEPTH3_DECAL_PROFILES);
        CHECK(k.at.y == 2.0f && k.seed == 7u);
    }
    CHECK(depth3_decal_preset(DEPTH3_DECALS_SCORCH, vec3(0, 0, 0), vec3(0, 1, 0), 1, 1).blend == DEPTH3_DECAL_MULTIPLY);
    CHECK(depth3_decal_preset(DEPTH3_DECALS_POOL, vec3(0, 0, 0), vec3(0, 1, 0), 1, 1).grow > 0.0f);
    CHECK(depth3_decal_preset(DEPTH3_DECALS_BLOOD, vec3(0, 0, 0), vec3(0, 1, 0), 1, 1).turn !=
          depth3_decal_preset(DEPTH3_DECALS_BLOOD, vec3(0, 0, 0), vec3(0, 1, 0), 1, 2).turn);   /* each seed its own turn */
    CHECK(depth3_decal_preset(DEPTH3_DECALS_PRESETS, vec3(0, 0, 0), vec3(0, 1, 0), 1, 1).width == 0.0f);
}

int main(void)
{
    printf("test_depth3d_decals\n");
    test_box();
    test_fades();
    test_profiles();
    test_made_once();
    test_ring();
    test_refusals();
    test_binning();
    test_presets();
    return test_finish();
}
