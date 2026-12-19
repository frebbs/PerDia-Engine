/* =============================================================================
 * tests/test_depth3d_lamp_shadow.c: lamps' shadows (render3d/depth3d_lamp_shadow.h), headless
 *
 * The pure half:
 *   - the ATLAS: its side a power of two in 512 .. 8192; its 64 tiles in
 *     three sizes, each inside it, none overlapping another, together the
 *     whole atlas;
 *   - the FACES a lamp draws (a spot up to 60 degrees one, wider or a point
 *     lamp six) and the class a size on the screen asks for;
 *   - the BUDGET: served in order of importance, each at the size it asks
 *     for or the next with room, the first without room and all after it
 *     refused, the lamp cap kept; the fade: full well above the first
 *     refused lamp, nothing at it, smooth between, so two lamps trading
 *     places at the edge both cast almost nothing;
 *   - the SUMS (engine_lamp_shadow3d.glsl, the engine's own copy): every
 *     direction from a point lamp lands inside its face's inner square (the
 *     guard band round it), the six faces meet (a direction on an edge lands
 *     on its edge in both), the depth is 0 at the near plane and 1 at the
 *     reach as ls3's sum says, a spot's axis lands in its tile's middle;
 *   - the SEAMS (TD-064): a CPU model of a point lamp's six faces as the GPU
 *     draws and reads them (exact spheres, the shadow pipelines' depth bias,
 *     the push, the nine taps), on the engine's own sums: a ball at every
 *     kind of place round the lamp (a face's middle, an edge, a corner), from
 *     0.3 m to near the reach, at every tile size, never shadows a point of
 *     itself that faces the lamp, through its own face or a neighbour's; with
 *     no bias the same model finds acne; across an edge and a corner, the
 *     faces that hold a point agree on a penumbra to a stated tolerance, and
 *     a point in full shadow is dark (0.01 at most) in every one of them.
 * The cache's rule, with the pass's own state and no GPU (a stand-in device
 * pointer: nothing below the pass's draw touches it):
 *   - a lamp new to its faces is drawn on its first two frames (the
 *     streamed casters' sum is known from its second), then not;
 *   - a streamed triangle in its reach that moves, then leaves, draws it
 *     each time; the same triangles in another order do not;
 *   - a triangle after depth3_end_casters, or far away, changes nothing;
 *   - a moved lamp, a copy folded in with another place, something that
 *     moves unseen, depth3_lamp_shadows_reset: drawn;
 *   - a MORPHING model copy: the same weights at other row numbers (another
 *     frame order) hash the same and keep the tiles; other weights, another
 *     place or another morph hash differently and draw them;
 *   - a game that never asks makes nothing.
 * ============================================================================= */

#include "test_common.h"

#include <math.h>   /* frexpf, ldexpf: a float depth's smallest step */

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_lamp_shadow.h"
#include "render3d/depth3d_lamp_shadow_internal.h"
#include "render3d/depth3d_model_internal.h"   /* Depth3ModelItem: a morphing copy's part of a signature */

static bool near(float a, float b, float tolerance)
{
    return SDL_fabsf(a - b) <= tolerance;
}

/* ---- The atlas, the faces, the budget ------------------------------------------------------- */

static void test_atlas(void)
{
    Depth3LampShadows set = { 0 };
    CHECK(depth3_lamp_shadow_atlas(&set) == DEPTH3_LAMP_SHADOW_ATLAS);
    set.atlas = 3000;
    CHECK(depth3_lamp_shadow_atlas(&set) == 4096);   /* up to a power of two */
    set.atlas = 100;
    CHECK(depth3_lamp_shadow_atlas(&set) == 512);
    set.atlas = 100000;
    CHECK(depth3_lamp_shadow_atlas(&set) == 8192);
    for (int atlas = 512; atlas <= 8192; atlas *= 2) {
        long long area = 0;
        for (int a = 0; a < DEPTH3_LAMP_SHADOW_FACES; a++) {
            int ax, ay;
            const int c = depth3_lamp_shadow_slot(atlas, a, &ax, &ay);
            const int size = depth3_lamp_shadow_tile_texels(atlas, c);
            CHECK(size == atlas / (4 << c));
            CHECK(ax >= 0 && ay >= 0 && ax + size <= atlas && ay + size <= atlas);
            area += (long long)size * size;
            for (int b = 0; b < a; b++) {
                int bx, by;
                const int bs = depth3_lamp_shadow_tile_texels(atlas, depth3_lamp_shadow_slot(atlas, b, &bx, &by));
                CHECK(ax >= bx + bs || bx >= ax + size || ay >= by + bs || by >= ay + size);   /* apart */
            }
        }
        CHECK(area == (long long)atlas * atlas);   /* no texel wasted */
    }
    int first, total = 0;
    for (int c = 0; c < DEPTH3_LAMP_SHADOW_CLASSES; c++) {
        const int n = depth3_lamp_shadow_class_slots(c, &first);
        CHECK(first == total);
        int x, y;
        CHECK(depth3_lamp_shadow_slot(4096, first, &x, &y) == c && depth3_lamp_shadow_slot(4096, first + n - 1, &x, &y) == c);
        total += n;
    }
    CHECK(total == DEPTH3_LAMP_SHADOW_FACES);
}

static void test_faces_and_class(void)
{
    CHECK(depth3_lamp_shadow_faces(0.0f) == 6);                 /* a point lamp */
    CHECK(depth3_lamp_shadow_faces(SDL_PI_F) == 6);
    CHECK(depth3_lamp_shadow_faces(0.5f) == 1);                 /* a spot */
    CHECK(depth3_lamp_shadow_faces(DEPTH3_LAMP_SHADOW_SPOT_MAX) == 1);
    CHECK(depth3_lamp_shadow_faces(1.2f) == 6);                 /* wider than 60 degrees */
    CHECK(depth3_lamp_shadow_class_wanted(4096, 1e9f) == 0);    /* the eye inside: the largest */
    CHECK(depth3_lamp_shadow_class_wanted(4096, 400.0f) == 0);  /* 800 pixels wide: more than a middle tile */
    CHECK(depth3_lamp_shadow_class_wanted(4096, 200.0f) == 1);  /* 400 wide: a middle tile holds it */
    CHECK(depth3_lamp_shadow_class_wanted(4096, 20.0f) == 2);
    for (int i = 0; i < 32; i++) {                              /* larger on the screen: never a smaller class */
        const float px = SDL_powf(1.3f, (float)i);
        CHECK(depth3_lamp_shadow_class_wanted(4096, px * 1.3f) <= depth3_lamp_shadow_class_wanted(4096, px));
    }
}

static void test_budget(void)
{
    Depth3LampShadowAsk asks[16];
    Depth3LampShadowGrant g[16];
    /* Three spots, the cap at two: the third refused; it is the cut. */
    for (int i = 0; i < 3; i++) asks[i] = (Depth3LampShadowAsk){ 4.0f - (float)i, 1e9f, 1 };
    CHECK(depth3_lamp_shadow_assign(asks, 3, 2, 4096, g) == 2);
    CHECK(g[0].tile_class == 0 && g[1].tile_class == 0 && g[2].tile_class == -1);
    CHECK(near(g[0].strength, 1.0f, 1e-6f));                   /* 4 / 2: twice the cut */
    CHECK(near(g[1].strength, 1.0f, 1e-6f));                   /* 3 / 2: half again */
    CHECK(g[2].strength == 0.0f);
    /* None refused: all full. */
    CHECK(depth3_lamp_shadow_assign(asks, 3, 16, 4096, g) == 3 && g[2].strength == 1.0f);
    /* Eleven point lamps, all wanting the largest: one large (8 faces, 6 used), four middle (24), five small (32),
     * the eleventh refused, and the spot after it too, though a small face is left. */
    for (int i = 0; i < 11; i++) asks[i] = (Depth3LampShadowAsk){ 100.0f - (float)i, 1e9f, 6 };
    asks[11] = (Depth3LampShadowAsk){ 1.0f, 1e9f, 1 };
    CHECK(depth3_lamp_shadow_assign(asks, 12, 32, 4096, g) == 10);
    CHECK(g[0].tile_class == 0 && g[1].tile_class == 1 && g[4].tile_class == 1 && g[5].tile_class == 2 && g[9].tile_class == 2);
    CHECK(g[10].tile_class == -1 && g[11].tile_class == -1);
    /* A small lamp on the screen asks for a small tile and gets it even with large ones free. */
    asks[0] = (Depth3LampShadowAsk){ 1.0f, 10.0f, 1 };
    CHECK(depth3_lamp_shadow_assign(asks, 1, 16, 4096, g) == 1 && g[0].tile_class == 2);
    /* The fade: smooth, 0 at the cut, full from 1.5 times it. */
    CHECK(depth3_lamp_shadow_strength(1.0f, 1.0f) == 0.0f);
    CHECK(depth3_lamp_shadow_strength(1.5f, 1.0f) == 1.0f && depth3_lamp_shadow_strength(9.0f, 1.0f) == 1.0f);
    CHECK(near(depth3_lamp_shadow_strength(1.25f, 1.0f), 0.5f, 1e-6f));
    CHECK(depth3_lamp_shadow_strength(5.0f, 0.0f) == 1.0f);   /* none refused */
    float last = 0.0f;
    for (int i = 0; i <= 60; i++) {
        const float s = depth3_lamp_shadow_strength(1.0f + 0.01f * (float)i, 1.0f);
        CHECK(s >= last && s - last < 0.05f);   /* no step */
        last = s;
    }
    /* Two lamps trading places across the cap of one: whichever casts, it casts almost nothing. */
    asks[0] = (Depth3LampShadowAsk){ 1.001f, 1e9f, 1 };
    asks[1] = (Depth3LampShadowAsk){ 1.0f, 1e9f, 1 };
    CHECK(depth3_lamp_shadow_assign(asks, 2, 1, 4096, g) == 1 && g[0].strength < 0.001f);
}

/* ---- The sums -------------------------------------------------------------------------------- */

/* 'p' through the rows: clip x, y, z, w. */
static void project(float rows[4][4], Vec3 p, float out[4])
{
    for (int r = 0; r < 4; r++) out[r] = rows[r][0] * p.x + rows[r][1] * p.y + rows[r][2] * p.z + rows[r][3];
}

static void test_cube_faces(void)
{
    const Vec3 lamp = vec3(1.0f, 2.0f, -3.0f);
    const int texels = 512;
    const float inner = (float)(texels - 2 * (int)LS3_GUARD_TEXELS) / (float)texels;   /* the inner square's half-width in clip units */
    Uint32 seed = 12345u;
    for (int i = 0; i < 2000; i++) {
        float v[3];
        for (int k = 0; k < 3; k++) {
            seed = seed * 1664525u + 1013904223u;
            v[k] = (float)(seed >> 8) / (float)(1u << 24) * 2.0f - 1.0f;
        }
        const Vec3 dir = vec3(v[0], v[1], v[2]);
        if (vec3_length(dir) < 0.05f) continue;
        const Vec3 p = vec3_add(lamp, vec3_scale(vec3_normalise(dir, vec3(1, 0, 0)), 3.0f));
        const int face = depth3_lamp_shadow_cube_face(dir);
        float rows[4][4], c[4], t;
        depth3_lamp_shadow_face_rows(lamp, vec3(0, 0, 0), 0.0f, 8.0f, face, texels, rows, &t);
        project(rows, p, c);
        CHECK(c[3] > 0.0f);
        CHECK(SDL_fabsf(c[0] / c[3]) <= inner + 1e-4f && SDL_fabsf(c[1] / c[3]) <= inner + 1e-4f);
        const float depth = c[2] / c[3];
        CHECK(depth > 0.0f && depth < 1.0f);
        CHECK(near(depth, ls3_depth(0.02f, 8.0f, c[3]), 1e-5f));   /* near: 8 / 500 is under 2 cm */
    }
    /* On the edge between +x and +y, both faces put the point on their edge of the inner square. */
    const Vec3 edge = vec3_add(lamp, vec3(2.0f, 2.0f, 0.5f));
    for (int face = 0; face <= 2; face += 2) {
        float rows[4][4], c[4];
        depth3_lamp_shadow_face_rows(lamp, vec3(0, 0, 0), 0.0f, 8.0f, face, texels, rows, NULL);
        project(rows, edge, c);
        const float m = SDL_max(SDL_fabsf(c[0] / c[3]), SDL_fabsf(c[1] / c[3]));
        CHECK(near(m, inner, 1e-4f));
    }
    /* The near plane at depth 0, the reach at depth 1. */
    float rows[4][4], c[4];
    depth3_lamp_shadow_face_rows(lamp, vec3(0, 0, 0), 0.0f, 8.0f, 0, texels, rows, NULL);
    project(rows, vec3_add(lamp, vec3(8.0f, 0, 0)), c);
    CHECK(near(c[2] / c[3], 1.0f, 1e-5f));
    project(rows, vec3_add(lamp, vec3(0.02f, 0, 0)), c);
    CHECK(near(c[2] / c[3], 0.0f, 1e-4f));
    /* The column-major copy is the same matrix. */
    float m[16];
    depth3_lamp_shadow_rows_to_matrix(&rows[0][0], m);
    CHECK(m[3 * 4 + 0] == rows[0][3] && m[0 * 4 + 3] == rows[3][0]);
}

static void test_spot_face(void)
{
    const Vec3 at = vec3(0.0f, 3.0f, 0.0f), down = vec3(0.3f, -1.0f, 0.1f);
    const float cone = 0.6f;
    float rows[4][4], c[4], t;
    depth3_lamp_shadow_face_rows(at, down, cone, 10.0f, 0, 256, rows, &t);
    CHECK(near(t, SDL_tanf(cone) * 256.0f / (256.0f - 2.0f * LS3_GUARD_TEXELS), 1e-5f));
    project(rows, vec3_add(at, vec3_scale(vec3_normalise(down, vec3(0, -1, 0)), 4.0f)), c);
    CHECK(near(c[0] / c[3], 0.0f, 1e-5f) && near(c[1] / c[3], 0.0f, 1e-5f));   /* the axis: the tile's middle */
    /* A point on the cone's edge lands inside the inner square. */
    const Vec3 a = vec3_normalise(down, vec3(0, -1, 0));
    const Vec3 side = vec3_normalise(vec3_cross(a, vec3(0, 0, 1)), vec3(1, 0, 0));
    const Vec3 rim = vec3_add(vec3_scale(a, SDL_cosf(cone)), vec3_scale(side, SDL_sinf(cone)));
    project(rows, vec3_add(at, vec3_scale(rim, 5.0f)), c);
    const float inner = (256.0f - 2.0f * LS3_GUARD_TEXELS) / 256.0f;
    CHECK(SDL_fabsf(c[0] / c[3]) <= inner + 1e-4f && SDL_fabsf(c[1] / c[3]) <= inner + 1e-4f);
    /* The push along the normal: a texel's width at that distance, times the bias. */
    CHECK(near(ls3_normal_offset(1.0f, t, 256.0f, 2.0f), 2.0f * t / 256.0f * 2.0f, 1e-7f));
}

static void test_hash(void)
{
    const float a[3] = { 1.0f, 2.0f, 3.0f }, b[3] = { 1.0f, 2.0f, 3.0000002f };
    CHECK(depth3_lamp_shadow_hash(a, sizeof a, 0) == depth3_lamp_shadow_hash(a, sizeof a, 0));
    CHECK(depth3_lamp_shadow_hash(a, sizeof a, 0) != depth3_lamp_shadow_hash(b, sizeof b, 0));
    CHECK(depth3_lamp_shadow_hash(a, sizeof a, 0) != depth3_lamp_shadow_hash(a, sizeof a, 1));
    CHECK(depth3_lamp_shadow_hash(NULL, 0, 0) != 0u);
}

/* ---- The cache's rule ------------------------------------------------------------------------ */

static Depth3 g_d;
static Depth3Lamp g_lamps[2];
static Depth3LampRank g_rank[2];
static Depth3LightGrid g_grid;
static int g_stand_in;   /* its address is the stand-in device: never used as one */

/* A frame: the triangles 'tris' (count of them, 3 corners each) written as casters, the lamps planned, the
 * tiles chosen and taken as drawn. Returns the faces drawn. */
static Uint32 frame(const Vec3 *tris, int count, int lamps)
{
    Depth3 *d = &g_d;
    depth3_lamp_shadow_begin(d);
    d->cast_end = UINT32_MAX;
    for (int i = 0; i < count; i++) {
        Depth3Vertex v[3];
        SDL_memset(v, 0, sizeof v);
        for (int k = 0; k < 3; k++) {
            v[k].x = tris[i * 3 + k].x; v[k].y = tris[i * 3 + k].y; v[k].z = tris[i * 3 + k].z;
        }
        depth3_lamp_shadow_note(d, v, 3);
    }
    for (int j = 0; j < lamps; j++) g_rank[j] = (Depth3LampRank){ 1.0f - 0.1f * (float)j, (Uint32)j };
    Depth3Scene scene;
    SDL_memset(&scene, 0, sizeof scene);
    depth3_lamp_shadow_plan(d, &scene, g_lamps, g_rank, lamps, &g_grid);
    if (d->lamp_shadow == NULL) return 0;
    depth3_lamp_shadow_choose(d, d->lamp_shadow);
    depth3_lamp_shadow_mark_drawn(d->lamp_shadow, false);
    depth3_lamp_shadow_keep_watch(d->lamp_shadow);
    return d->lamp_shadow->stats.faces_drawn;
}

static void test_cache(void)
{
    Depth3 *d = &g_d;
    SDL_memset(d, 0, sizeof *d);
    d->height = 1080;
    SDL_memset(&g_grid, 0, sizeof g_grid);
    g_grid.tan_y = 0.6f;
    g_grid.eye = vec3(0.0f, 1.6f, -6.0f);
    /* No lamp asks: nothing is made. */
    g_lamps[0] = (Depth3Lamp){ .light = { vec3(0.0f, 2.5f, 0.0f), 6.0f, { 1, 1, 1, 1 } } };
    CHECK(frame(NULL, 0, 1) == 0 && d->lamp_shadow == NULL && d->cull.lamp_count == 0);
    d->gpu = (SDL_GPUDevice *)(void *)&g_stand_in;
    CHECK(frame(NULL, 0, 1) == 0 && d->lamp_shadow == NULL);
    /* A point lamp asks: six faces, drawn on its first two frames, then kept. */
    g_lamps[0].shadow = true;
    const Vec3 pillar[6] = { { 1, 0, 1 }, { 1, 2, 1 }, { 1.2f, 0, 1 }, { -2, 0, 0 }, { -2, 1, 0 }, { -2, 0, 0.3f } };
    CHECK(frame(pillar, 2, 1) == 6);
    CHECK(d->cull.lamp_count == 1 && d->lamp_shadow->stats.lamps == 1);
    CHECK(frame(pillar, 2, 1) == 6);
    CHECK(frame(pillar, 2, 1) == 0 && d->lamp_shadow->stats.faces_cached == 6);
    /* The same two triangles the other way round: the same sum. */
    const Vec3 swapped[6] = { pillar[3], pillar[4], pillar[5], pillar[0], pillar[1], pillar[2] };
    CHECK(frame(swapped, 2, 1) == 0);
    /* One moves a little: drawn, then kept at the new place. */
    Vec3 moved[6];
    SDL_memcpy(moved, pillar, sizeof moved);
    moved[0].x += 0.01f;
    CHECK(frame(moved, 2, 1) == 6);
    CHECK(frame(moved, 2, 1) == 0);
    /* It leaves the lamp's reach: drawn (it left the sum), then kept. */
    moved[0] = vec3(40, 0, 40); moved[1] = vec3(40, 2, 40); moved[2] = vec3(41, 0, 40);
    CHECK(frame(moved, 2, 1) == 6);
    CHECK(frame(moved, 2, 1) == 0);
    /* Far away it may move as it likes. */
    moved[0].x += 3.0f;
    CHECK(frame(moved, 2, 1) == 0);
    /* After depth3_end_casters: not a caster, not summed. */
    depth3_lamp_shadow_begin(d);
    d->cast_end = 0;
    Depth3Vertex late[3];
    SDL_memset(late, 0, sizeof late);
    depth3_lamp_shadow_note(d, late, 3);
    CHECK(d->lamp_shadow->watch_sum[0] == 0u);
    /* A copy folded in: drawn when it first comes, kept while it stays, drawn when it turns. */
    Uint64 copy_hash = 77u;
    depth3_lamp_shadow_begin(d);
    CHECK(frame(moved, 2, 1) == 0);
    for (int i = 0; i < 3; i++) {
        depth3_lamp_shadow_begin(d);
        d->cast_end = UINT32_MAX;
        for (int k = 0; k < 2; k++) {
            Depth3Vertex v[3];
            SDL_memset(v, 0, sizeof v);
            for (int c = 0; c < 3; c++) { v[c].x = moved[k * 3 + c].x; v[c].y = moved[k * 3 + c].y; v[c].z = moved[k * 3 + c].z; }
            depth3_lamp_shadow_note(d, v, 3);
        }
        Depth3Scene scene;
        SDL_memset(&scene, 0, sizeof scene);
        depth3_lamp_shadow_plan(d, &scene, g_lamps, g_rank, 1, &g_grid);
        depth3_lamp_shadow_fold(d, vec3(0.5f, 1.0f, 0.5f), 0.5f, copy_hash);
        depth3_lamp_shadow_choose(d, d->lamp_shadow);
        CHECK(d->lamp_shadow->tiles[0].draw == (i != 1));   /* came, stayed, turned */
        depth3_lamp_shadow_mark_drawn(d->lamp_shadow, false);
        depth3_lamp_shadow_keep_watch(d->lamp_shadow);
        if (i == 1) copy_hash = 78u;
    }
    /* Something that moves unseen inside its reach: drawn every frame. */
    depth3_lamp_shadow_begin(d);
    depth3_lamp_shadow_plan(d, &(Depth3Scene){ 0 }, g_lamps, g_rank, 1, &g_grid);
    depth3_lamp_shadow_fold(d, vec3(0.5f, 1.0f, 0.5f), 0.5f, copy_hash);
    depth3_lamp_shadow_moving(d, vec3(1.0f, 0.5f, 0.0f), 0.4f);
    depth3_lamp_shadow_choose(d, d->lamp_shadow);
    CHECK(d->lamp_shadow->tiles[0].draw);
    depth3_lamp_shadow_mark_drawn(d->lamp_shadow, false);
    depth3_lamp_shadow_keep_watch(d->lamp_shadow);
    /* The lamp moves: new faces' depth, drawn (twice, as any lamp new to its faces); then kept. */
    g_lamps[0].light.pos.x += 0.5f;
    CHECK(frame(moved, 2, 1) == 6);
    CHECK(frame(moved, 2, 1) == 6);
    CHECK(frame(moved, 2, 1) == 0);
    /* depth3_lamp_shadows_reset: drawn once. */
    depth3_lamp_shadows_reset(d);
    CHECK(frame(moved, 2, 1) == 6);
    CHECK(frame(moved, 2, 1) == 0);
    /* A spot beside it, less important, cap one: refused, the point lamp kept and cached. */
    g_lamps[1] = depth3_spot(vec3(3, 2, 0), vec3(0, -1, 0), 5.0f, (Color){ 1, 1, 1, 1 }, 0.3f, 0.5f);
    g_lamps[1].shadow = true;
    Depth3Scene scene;
    SDL_memset(&scene, 0, sizeof scene);
    scene.lamp_shadows.max_lamps = 1;
    depth3_lamp_shadow_begin(d);
    g_rank[0] = (Depth3LampRank){ 1.0f, 0u };
    g_rank[1] = (Depth3LampRank){ 0.5f, 1u };
    depth3_lamp_shadow_plan(d, &scene, g_lamps, g_rank, 2, &g_grid);
    depth3_lamp_shadow_choose(d, d->lamp_shadow);
    CHECK(d->lamp_shadow->stats.lamps == 1 && d->lamp_shadow->stats.refused == 1);
    CHECK(d->lamp_shadow->rec[1 * LS3_INFO_FLOATS] == -1.0f);   /* the spot's record: no faces */
    CHECK(d->lamp_shadow->rec[0] == 0.0f && d->lamp_shadow->rec[1] == 6.0f);
    CHECK(near(d->lamp_shadow->rec[2], 1.0f, 1e-6f));            /* 1 against the cut 0.5: full */
    depth3_lamp_shadow_release(d);   /* the pass's state only: no GPU object was made */
    CHECK(d->lamp_shadow == NULL);
}

static void test_morph_rule(void)
{
    static int model_stand_in, morph_stand_in, other_morph;
    Depth3ModelItem a;
    SDL_memset(&a, 0, sizeof a);
    a.model = (const Depth3Model *)(const void *)&model_stand_in;
    a.morph = (const Depth3ModelMorph *)(const void *)&morph_stand_in;
    a.place.pos[0] = 1.0f; a.place.x[0] = 1.0f; a.place.y[1] = 1.0f; a.place.z[2] = 1.0f; a.place.tint[0] = 1.0f;
    a.place.pose[0] = -1.0f; a.place.pose[1] = 7.0f; a.place.pose[2] = 4.0f;
    Depth3ModelItem b = a;
    b.place.pose[1] = 31.0f;   /* its weights put at another row this frame */
    const float w[4] = { 0.0f, 0.25f, 1.0f, 0.0f }, w2[4] = { 0.0f, 0.26f, 1.0f, 0.0f };
    const Uint64 h = depth3_lamp_shadow_model_hash(&a, w, 4);
    CHECK(depth3_lamp_shadow_model_hash(&b, w, 4) == h);    /* the same shape: kept */
    CHECK(depth3_lamp_shadow_model_hash(&a, w2, 4) != h);   /* a weight moved: drawn */
    b.place.pos[0] = 1.01f;
    CHECK(depth3_lamp_shadow_model_hash(&b, w, 4) != h);    /* moved */
    b = a;
    b.morph = (const Depth3ModelMorph *)(const void *)&other_morph;
    CHECK(depth3_lamp_shadow_model_hash(&b, w, 4) != h);    /* another morph */
    CHECK(depth3_lamp_shadow_model_hash(&a, NULL, 0) != h); /* a still copy of it */
    /* Through the cache: the copy folded in with its weights keeps the lamp's tiles, new weights draw them. */
    Depth3 *d = &g_d;
    SDL_memset(d, 0, sizeof *d);
    d->height = 1080;
    d->gpu = (SDL_GPUDevice *)(void *)&g_stand_in;
    g_lamps[0] = (Depth3Lamp){ .light = { vec3(0.0f, 2.5f, 0.0f), 6.0f, { 1, 1, 1, 1 } }, .shadow = true };
    const float *weights[4] = { w, w, w, w2 };
    const bool drawn[4] = { true, false, false, true };   /* new; kept (no streamed casters: one frame suffices); kept; a weight moved */
    for (int f = 0; f < 4; f++) {
        depth3_lamp_shadow_begin(d);
        g_rank[0] = (Depth3LampRank){ 1.0f, 0u };
        depth3_lamp_shadow_plan(d, &(Depth3Scene){ 0 }, g_lamps, g_rank, 1, &g_grid);
        depth3_lamp_shadow_fold(d, vec3(0.5f, 1.0f, 0.5f), 0.6f, depth3_lamp_shadow_model_hash(f == 2 ? &b : &a, weights[f], 4));
        depth3_lamp_shadow_choose(d, d->lamp_shadow);
        CHECK(d->lamp_shadow->tiles[0].draw == drawn[f]);
        depth3_lamp_shadow_mark_drawn(d->lamp_shadow, false);
        depth3_lamp_shadow_keep_watch(d->lamp_shadow);
        b = a;
        b.place.pose[1] = 50.0f;   /* frame 2: the same weights at another row */
    }
    depth3_lamp_shadow_release(d);
}

/* ---- The faces' seams: a point lamp's six faces read as the GPU reads them ------------------------ */

/* A CPU model of one point lamp's shadow over round things, built on the engine's own sums (the faces'
 * rows, ls3_cube_face, ls3_normal_offset, LS3_GUARD_TEXELS) so that it follows them when they change:
 *   - a face's DEPTH at a texel: a ray from the lamp through the texel's middle (worked out from the face's
 *     own rows) against exact spheres, the hit taken through the rows to depth, plus the shadow pipelines'
 *     depth bias as the GPU adds it (depth3d_shadow.c: slope factor 'slope' times the steepest change of
 *     depth from one texel to the next across the hit's tangent plane, and 'constant' times the smallest
 *     step of a 32-bit float depth there). Only the texels a read touches are worked out, never a whole face;
 *   - the READ: engine_lit3d.glsl's lamp_lit, step by step: the point pushed out along its normal, the face
 *     it falls on, nine taps 'softness' texels apart kept one texel inside the tile, each tap the
 *     compare sampler's four-texel blend of "lit when the point's depth <= the stored depth". */
typedef struct SeamScene {
    Vec3  lamp;
    float reach;
    int   texels;                  /* the faces' tile, texels a side */
    Vec3  centre[2];
    float radius[2];
    int   balls;                   /* the casters: one or two exact spheres */
    float slope, constant;         /* the shadow pipelines' depth bias (Depth3Scene.shadow_slope_bias, half of it) */
    float normal_bias, softness;   /* Depth3LampShadows' defaults (0 in the scene: 1.5 texels, taps 1 texel apart) */
    float rows[6][4][4];
    float drawn_tan;
} SeamScene;

static void seam_setup(SeamScene *s, Vec3 lamp, int texels)
{
    Depth3Scene defaults;
    depth3_scene_default(&defaults);
    s->lamp = lamp;
    s->reach = 6.0f;
    s->texels = texels;
    s->balls = 0;
    s->slope = defaults.shadow_slope_bias;
    s->constant = defaults.shadow_slope_bias * 0.5f;
    s->normal_bias = 1.5f;
    s->softness = 1.0f;
    for (int f = 0; f < 6; f++) depth3_lamp_shadow_face_rows(lamp, vec3(0, 0, 0), 0.0f, s->reach, f, texels, s->rows[f], &s->drawn_tan);
}

/* The ray from the lamp through the point (nx, ny) of face 'f' (clip units, -1..1): its axis component is 1,
 * so a hit 't' along it is 't' metres ahead. From the rows: row 0 is the face's right / tan, row 3 its axis. */
static Vec3 seam_ray(const SeamScene *s, int f, float nx, float ny)
{
    const float t2 = s->drawn_tan * s->drawn_tan;
    const float (*r)[4] = s->rows[f];
    return vec3(r[3][0] + (nx * r[0][0] + ny * r[1][0]) * t2, r[3][1] + (nx * r[0][1] + ny * r[1][1]) * t2,
                r[3][2] + (nx * r[0][2] + ny * r[1][2]) * t2);
}

/* 'p' through face 'f''s rows: clip x, y, z, w. */
static void seam_project(const SeamScene *s, int f, Vec3 p, float out[4])
{
    for (int r = 0; r < 4; r++) out[r] = s->rows[f][r][0] * p.x + s->rows[f][r][1] * p.y + s->rows[f][r][2] * p.z + s->rows[f][r][3];
}

/* Clip depth (z / w) of world point 'p' in face 'f'. */
static float seam_depth(const SeamScene *s, int f, Vec3 p)
{
    float c[4];
    seam_project(s, f, p, c);
    return c[2] / c[3];
}

/* The stored depth of texel (tx, ty) of face 'f' (1: nothing there, the cleared far plane). */
static float seam_texel(const SeamScene *s, int f, int tx, int ty)
{
    const int n = s->texels;
    tx = SDL_clamp(tx, 0, n - 1);
    ty = SDL_clamp(ty, 0, n - 1);
    const float px = 2.0f / (float)n;   /* a texel in clip units */
    const float nx = ((float)tx + 0.5f) * px - 1.0f, ny = 1.0f - ((float)ty + 0.5f) * px;   /* the map's v runs down */
    const Vec3 d = seam_ray(s, f, nx, ny);
    double best = 1e30;
    int hit = -1;
    for (int b = 0; b < s->balls; b++) {   /* the nearest of the spheres, ahead of the lamp */
        const Vec3 oc = vec3_sub(s->lamp, s->centre[b]);
        const double a = vec3_dot(d, d), h = vec3_dot(oc, d), c = vec3_dot(oc, oc) - s->radius[b] * s->radius[b];
        const double disc = h * h - a * c;
        if (disc < 0.0) continue;
        const double t = (-h - SDL_sqrt(disc)) / a;
        if (t > 0.0 && t < best) { best = t; hit = b; }
    }
    if (hit < 0) return 1.0f;
    const Vec3 p = vec3_add(s->lamp, vec3_scale(d, (float)best));
    const float z = seam_depth(s, f, p);
    /* The slope: the hit's tangent plane met by the rays of the next texels across and down. */
    const Vec3 nrm = vec3_normalise(vec3_sub(p, s->centre[hit]), vec3(0, 1, 0));
    const float h = vec3_dot(nrm, vec3_sub(p, s->lamp));
    float m = 0.0f;
    for (int k = 0; k < 2; k++) {
        const Vec3 dn = seam_ray(s, f, nx + (k == 0 ? px : 0.0f), ny - (k == 1 ? px : 0.0f));
        const float along = vec3_dot(nrm, dn);
        if (along * h <= 0.0f) { m = 1.0f; break; }   /* the plane edge-on: as steep as can be */
        m = SDL_max(m, SDL_fabsf(seam_depth(s, f, vec3_add(s->lamp, vec3_scale(dn, h / along))) - z));
    }
    int e;
    (void)frexpf(z, &e);   /* z = mantissa * 2^e, mantissa in [0.5, 1): a float step there is 2^(e - 24) */
    return SDL_min(z + m * s->slope + ldexpf(1.0f, e - 24) * s->constant, 1.0f);
}

/* The compare sampler's answer at (u, v) of face 'f' (tile units, 0..1) for depth 'ref': four texels blended. */
static float seam_tap(const SeamScene *s, int f, float u, float v, float ref)
{
    const float x = u * (float)s->texels - 0.5f, y = v * (float)s->texels - 0.5f;
    const int x0 = (int)SDL_floorf(x), y0 = (int)SDL_floorf(y);
    const float ax = x - (float)x0, ay = y - (float)y0;
    const float a = ref <= seam_texel(s, f, x0, y0) ? 1.0f : 0.0f, b = ref <= seam_texel(s, f, x0 + 1, y0) ? 1.0f : 0.0f;
    const float c = ref <= seam_texel(s, f, x0, y0 + 1) ? 1.0f : 0.0f, d = ref <= seam_texel(s, f, x0 + 1, y0 + 1) ? 1.0f : 0.0f;
    return (a * (1.0f - ax) + b * ax) * (1.0f - ay) + (c * (1.0f - ax) + d * ax) * ay;
}

/* lamp_lit for a point 'p' with normal 'n', read through face 'face' (-1: the face it falls on, as the
 * shader does). Returns -1 when the pushed point is not inside that face's tile with every tap's texels
 * (as the shader's own face always is: the guard band is LS3_GUARD texels, wider than the taps' reach). */
static float seam_lit(const SeamScene *s, Vec3 p, Vec3 n, int face)
{
    const float dist = vec3_length(vec3_sub(p, s->lamp));
    const Vec3 q = vec3_add(p, vec3_scale(n, ls3_normal_offset(s->normal_bias, s->drawn_tan, (float)s->texels, dist)));
    const Vec3 v = vec3_sub(q, s->lamp);
    const int f = face >= 0 ? face : ls3_cube_face(v.x, v.y, v.z);
    float c[4];
    seam_project(s, f, q, c);
    if (c[3] <= 1e-4f) return -1.0f;
    const float sx = c[0] / c[3], sy = c[1] / c[3], sz = c[2] / c[3];
    const float keep = 1.0f - 4.0f / (float)s->texels;   /* two texels in: every tap's four texels in the tile, unclamped */
    if (SDL_fabsf(sx) > keep || SDL_fabsf(sy) > keep) return -1.0f;
    const float u = sx * 0.5f + 0.5f, w = 0.5f - sy * 0.5f, texel = 1.0f / (float)s->texels;
    float lit = 0.0f;
    for (int j = -1; j <= 1; j++) {
        for (int i = -1; i <= 1; i++) {
            const float tu = SDL_clamp(u + (float)i * s->softness * texel, texel, 1.0f - texel);
            const float tv = SDL_clamp(w + (float)j * s->softness * texel, texel, 1.0f - texel);
            lit += seam_tap(s, f, tu, tv, sz);
        }
    }
    return lit / 9.0f;
}

enum { SEAM_SPIRAL = 160, SEAM_RING = 32, SEAM_POINTS = SEAM_SPIRAL + 6 * SEAM_RING };

/* Point 'i' (0 .. SEAM_POINTS - 1) of a ball round 'c' of radius 'r' seen from 'lamp': first SEAM_SPIRAL
 * spread evenly over it (a Fibonacci spiral), then SEAM_RING on each of the six planes where two of the cube's
 * faces meet (|x| = |y|, |x| = |z|, |y| = |z| round the lamp), where the ball crosses one: the seams themselves.
 * '*p' the point, '*n' its normal; false where plane 'i' misses the ball. */
static bool seam_point(Vec3 lamp, Vec3 c, float r, int i, Vec3 *p, Vec3 *n)
{
    static const Vec3 PLANES[6] = { { 1, -1, 0 }, { 1, 1, 0 }, { 1, 0, -1 }, { 1, 0, 1 }, { 0, 1, -1 }, { 0, 1, 1 } };
    if (i < SEAM_SPIRAL) {
        const float y = 1.0f - 2.0f * ((float)i + 0.5f) / (float)SEAM_SPIRAL, k = SDL_sqrtf(SDL_max(1.0f - y * y, 0.0f));
        const float a = 2.3999632f * (float)i;   /* the golden angle */
        *n = vec3(k * SDL_cosf(a), y, k * SDL_sinf(a));
    } else {
        const Vec3 m = vec3_normalise(PLANES[(i - SEAM_SPIRAL) / SEAM_RING], vec3(1, 0, 0));
        const float off = vec3_dot(m, vec3_sub(c, lamp));   /* the ball's middle from the plane */
        if (SDL_fabsf(off) >= r * 0.98f) return false;
        const Vec3 mid = vec3_sub(c, vec3_scale(m, off));   /* the circle where the plane cuts the ball */
        const float ring = SDL_sqrtf(r * r - off * off);
        const Vec3 e1 = vec3_normalise(vec3_cross(m, SDL_fabsf(m.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0)), vec3(1, 0, 0));
        const Vec3 e2 = vec3_cross(m, e1);
        const float a = 2.0f * SDL_PI_F * (float)((i - SEAM_SPIRAL) % SEAM_RING) / (float)SEAM_RING;
        const Vec3 q = vec3_add(mid, vec3_add(vec3_scale(e1, ring * SDL_cosf(a)), vec3_scale(e2, ring * SDL_sinf(a))));
        *n = vec3_normalise(vec3_sub(q, c), vec3(0, 1, 0));
    }
    *p = vec3_add(c, vec3_scale(*n, r));
    return true;
}

/* How much of the lamp reaches point 'p' (normal 'n') through each face that holds it: the least and the most
 * ('*lo', '*hi'), the reads through a face other than the point's own added to '*across'. False: not facing
 * the lamp (n.l under 0.2: the terminator, where a ball's own edge may rightly shade it). */
static bool seam_read(const SeamScene *s, Vec3 p, Vec3 n, float *lo, float *hi, int *across)
{
    const Vec3 v = vec3_sub(p, s->lamp);
    if (-vec3_dot(n, v) < 0.2f * vec3_length(v)) return false;
    const int own = ls3_cube_face(v.x, v.y, v.z);
    *lo = 2.0f;
    *hi = -1.0f;
    for (int f = -1; f < 6; f++) {
        const float lit = seam_lit(s, p, n, f);
        if (lit < 0.0f) continue;
        *lo = SDL_min(*lo, lit);
        *hi = SDL_max(*hi, lit);
        *across += f >= 0 && f != own;
    }
    return *hi >= 0.0f;
}

/* One ball round 'centre' alone by the lamp: every point on it that faces the lamp, read through its own face
 * AND through every other face that holds it with all its taps (the guard band: the neighbours across a
 * seam). Returns the least light found. */
static float seam_ball(SeamScene *s, Vec3 centre, float radius, int *across)
{
    s->balls = 1;
    s->centre[0] = centre;
    s->radius[0] = radius;
    float least = 1.0f;
    for (int i = 0; i < SEAM_POINTS; i++) {
        Vec3 p, n;
        float lo, hi;
        if (seam_point(s->lamp, centre, radius, i, &p, &n) && seam_read(s, p, n, &lo, &hi, across)) least = SDL_min(least, lo);
    }
    return least;
}

/* TD-064: a ball near a casting point lamp, at every kind of place round it (a face's middle, each of the 12
 * edges where two faces meet, each of the 8 corners where three do: the 26 directions of a cube), from 0.3 m
 * to near the reach, at every tile size: no point that faces the lamp shadows itself, in its own face or in a
 * neighbour's. The ball in TD-064's own scene too. Then that the model can fail: without any bias the same
 * kind of ball is full of acne. */
static void test_point_lamp_seams(void)
{
    SeamScene s;
    const Vec3 lamp = vec3(0.0f, 1.6f, 0.0f);
    static const float DIST[5] = { 0.5f, 1.0f, 2.0f, 4.0f, 5.5f };   /* the ball's middle, metres from the lamp */
    int across = 0;
    for (int c = 0; c < DEPTH3_LAMP_SHADOW_CLASSES; c++) {
        seam_setup(&s, lamp, depth3_lamp_shadow_tile_texels(DEPTH3_LAMP_SHADOW_ATLAS, c));
        for (int k = 0; k < 27; k++) {
            const Vec3 dir = vec3((float)(k % 3 - 1), (float)(k / 3 % 3 - 1), (float)(k / 9 - 1));
            if (k == 13) continue;   /* (0, 0, 0) */
            for (int j = 0; j < 5; j++) {
                const float radius = SDL_min(0.32f, 0.4f * DIST[j]);   /* its nearest point 0.3 m from the lamp at 0.5 m */
                const Vec3 centre = vec3_add(lamp, vec3_scale(vec3_normalise(dir, vec3(1, 0, 0)), DIST[j]));
                CHECK(seam_ball(&s, centre, radius, &across) >= 0.99f);
            }
        }
    }
    printf("  seams: %d reads through a neighbour face's guard band\n", across);
    CHECK(across > 1000);   /* the sweep read many points through a second or third face */
    seam_setup(&s, vec3(0.8f, 1.6f, 1.0f), depth3_lamp_shadow_tile_texels(DEPTH3_LAMP_SHADOW_ATLAS, 0));
    CHECK(seam_ball(&s, vec3(0.0f, 1.25f, 0.0f), 0.32f, &across) >= 0.99f);   /* TD-064's own scene */
    /* Without the depth bias and the push, the same model finds acne: the test can fail. */
    seam_setup(&s, lamp, depth3_lamp_shadow_tile_texels(DEPTH3_LAMP_SHADOW_ATLAS, 1));
    s.slope = s.constant = s.normal_bias = 0.0f;
    CHECK(seam_ball(&s, vec3_add(lamp, vec3(1.0f, 0.7f, 0.7f)), 0.32f, &across) < 0.9f);
}

/* Across a seam the faces agree: a ball half in another's shadow, at an edge and at a corner of the cube, read
 * through every face that holds each point, gives the same light to within 'SEAM_AGREE' (the two faces' texels
 * fall at other places, so a penumbra a texel or two wide is sampled a little differently); among the points
 * read through more than one face are some in the penumbra and some dark (at most 0.01) in every face, so no
 * light leaks round a seam. (Lit points read 0.99 or more through every face: the sweep above.) */
static void test_point_lamp_seams_agree(void)
{
    const float SEAM_AGREE = 0.15f;   /* measured 0.066 (2026-12-19): over twice that, for the GPU's own rounding */
    static const Vec3 DIRS[2] = { { 1.0f, 0.0f, 1.0f }, { 1.0f, -1.0f, 1.0f } };   /* an edge, a corner */
    SeamScene s;
    const Vec3 lamp = vec3(0.0f, 1.6f, 0.0f);
    float worst = 0.0f;
    int dark = 0, half = 0, across = 0;
    for (int c = 0; c < DEPTH3_LAMP_SHADOW_CLASSES; c++) {
        seam_setup(&s, lamp, depth3_lamp_shadow_tile_texels(DEPTH3_LAMP_SHADOW_ATLAS, c));
        for (int k = 0; k < 2; k++) {
            const Vec3 a = vec3_normalise(DIRS[k], vec3(1, 0, 0));
            s.balls = 2;
            s.centre[0] = vec3_add(lamp, vec3_scale(a, 1.5f));   /* the receiver, its middle on the seam */
            s.radius[0] = 0.32f;
            /* The caster: a smaller ball half way, a little off the line, so its shadow's edge crosses the seam. */
            s.centre[1] = vec3_add(lamp, vec3_add(vec3_scale(a, 0.75f), vec3(0.0f, 0.06f, 0.0f)));
            s.radius[1] = 0.1f;
            for (int i = 0; i < SEAM_POINTS; i++) {
                Vec3 p, n;
                float lo, hi;
                const int before = across;
                if (!seam_point(lamp, s.centre[0], s.radius[0], i, &p, &n) || !seam_read(&s, p, n, &lo, &hi, &across)) continue;
                worst = SDL_max(worst, hi - lo);
                if (across == before) continue;   /* read through one face only: nothing to agree on */
                dark += hi <= 0.01f;
                half += hi > 0.01f && lo < 0.99f;
            }
        }
    }
    CHECK(worst <= SEAM_AGREE);
    /* Points read through two or three faces both in the penumbra and wholly dark (measured 2026-12-19: 95 reads
     * across in all): the agreement above is about a shadow's edge, not only about light. */
    CHECK(half > 0 && dark > 0 && across > 50);
    printf("  seams: faces agree to %.3f across an edge and a corner (%d reads across: %d points in the penumbra, %d dark)\n",
           (double)worst, across, half, dark);
}

int main(void)
{
    printf("test_depth3d_lamp_shadow\n");
    test_atlas();
    test_faces_and_class();
    test_budget();
    test_cube_faces();
    test_spot_face();
    test_hash();
    test_cache();
    test_morph_rule();
    test_point_lamp_seams();
    test_point_lamp_seams_agree();
    return test_finish();
}
