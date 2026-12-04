/* =============================================================================
 * tests/test_depth3d.c: the lit 3D pass (render3d/depth3d.h), its shapes
 * (render3d/shape3d.h) and the array texture loader (render/texture_array.h),
 * with no window and no GPU
 *
 * The passes themselves need a GPU, but much of what decides the picture is
 * pure arithmetic or vertices in memory, and that is what these check:
 *   - the camera's axes and projection (reversed depth: near / distance);
 *   - the sun's shadow matrix: a point and its shadow on the ground land on
 *     the same texel, nearer the sun is smaller depth, the map's middle
 *     moves in whole texels only (no shimmer), an overhead sun is sound;
 *   - in the COLLECTING mode (depth3_begin_collect: the caller's array):
 *     the casters mark, the see-through, the material code a vertex carries
 *     (pattern, detail, strength in one float) and depth3_set_detail;
 *   - the look: its defaults, depth3_set_look, the collecting mode's start;
 *   - the shapes: frames stay at right angles, a box's faces point out, a
 *     quad facing the eye looks at it, the soft VEILS (thick in the middle,
 *     gone at the rim, thinning away near the eye, all marked as veils);
 *   - the array texture's sizes, mipmaps and nearest scaling, and the
 *     detail pictures' preparation (evened out, slopes);
 *   - retained meshes drawn into a collecting pass (their instances'
 *     transform and normals) and the ground's CPU side (its levels, its
 *     rings and their edges meeting with no cracks);
 *   - the CULLING: planes from the view matrix agree with depth3_project; a
 *     sphere, a box and a swept sphere against them; a placed sphere; the
 *     size on screen; which passes a caster is drawn in (a shadow falling
 *     into the view or away from it); a ground block's box holds every
 *     vertex of the block; the field's height ranges;
 *   - the renderer's questions for a game's own pass, and every call being
 *     safe with no GPU;
 *   - the GPU ledger catching a forgotten mesh, and a steady frame of the
 *     pass allocating nothing and making no GPU object.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/heapcount.h"
#include "render/gpu_ledger.h"
#include "render/renderer.h"
#include "render/texture_array.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_cull.h"
#include "render3d/depth3d_detail.h"
#include "render3d/depth3d_lights.h"   /* depth3_light_grid: the clusters turn with a rolled view */
#include "render3d/depth3d_internal.h"   /* depth3_cull_prepare and the questions after it */
#include "render3d/depth3d_mesh.h"
#include "render3d/depth3d_terrain.h"
#include "render3d/shape3d.h"

static bool near_f(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

/* A world point through a 4 x 4 matrix stored column by column. */
static void transform(const float m[16], Vec3 p, float out[4])
{
    const float in[4] = { p.x, p.y, p.z, 1.0f };
    for (int row = 0; row < 4; row++) {
        out[row] = 0.0f;
        for (int col = 0; col < 4; col++) out[row] += m[col * 4 + row] * in[col];
    }
}

/* An outdoor scene with a low sun in the west. */
static Depth3Scene sunny_scene(Vec3 eye, float yaw)
{
    Depth3Scene s;
    SDL_memset(&s, 0, sizeof s);
    s.eye = eye;
    s.view = basis3_from_yaw_pitch_roll(yaw, 0.2f, 0.0f);   /* nodding down a little */
    s.fov_x = SDL_PI_F * 0.5f;
    s.near = 0.05f;
    s.sun_dir = vec3_normalise(vec3(-0.62f, 0.30f, 0.22f), vec3(0, 1, 0));
    s.shadow_map_size = 4096;
    s.shadow_range = 45.0f;
    s.shadow_far_range = 140.0f;
    s.shadow_depth = 150.0f;
    return s;
}

/* A turning, nodding camera (basis3_from_yaw_pitch_roll, roll 0) has the
 * same axes the lit pass had when it took a yaw and a pitch: worked out
 * here the old way, so a game that moved to Depth3Scene.view sees the same
 * picture. The projection puts a point ahead in the middle at depth
 * near / distance; behind: refused. */
static void test_camera(void)
{
    const float yaw = 0.7f, pitch = 0.3f;
    const Basis3 b = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    const Vec3 f = vec3(SDL_sinf(yaw) * SDL_cosf(pitch), -SDL_sinf(pitch), SDL_cosf(yaw) * SDL_cosf(pitch));
    const Vec3 r = vec3(SDL_cosf(yaw), 0.0f, -SDL_sinf(yaw));
    const Vec3 u = vec3_cross(f, r);
    CHECK(near_f(vec3_dot(b.forward, f), 1.0f, 1e-5f) && near_f(vec3_dot(b.right, r), 1.0f, 1e-5f) &&
          near_f(vec3_dot(b.up, u), 1.0f, 1e-5f));
    CHECK(b.forward.y < 0.0f && b.up.y > 0.0f);   /* pitch > 0 looks down; up still points up */
    Depth3Scene s = sunny_scene(vec3(1.0f, 2.0f, 3.0f), 0.0f);
    s.view = basis3_identity();   /* north, level */
    Vec2 at;
    float depth = 0.0f;
    CHECK(depth3_project(&s, vec3(1.0f, 2.0f, 13.0f), &at, &depth));
    CHECK(near_f(at.x, (float)GAME_WIDTH * 0.5f, 0.01f) && near_f(at.y, (float)GAME_HEIGHT * 0.5f, 0.01f));
    CHECK(near_f(depth, s.near / 10.0f, 1e-6f));
    CHECK(depth3_project(&s, vec3(11.0f, 2.0f, 13.0f), &at, NULL) && near_f(at.x, (float)GAME_WIDTH, 0.5f));   /* 45 degrees right: the edge */
    CHECK(!depth3_project(&s, vec3(1.0f, 2.0f, -5.0f), &at, &depth));
}

/* A ROLLED camera (any orientation, Depth3Scene.view): banked a quarter
 * turn right, a point east of the eye (the right of the level picture) is
 * straight UP from the middle, and one above it is on the LEFT; the depth
 * does not change with roll. Rolled half a turn the picture is upside
 * down. The light clusters turn with the picture: their axes are the
 * view's. Looking straight up (where a yaw and pitch would be stuck) works
 * too. */
static void test_camera_roll(void)
{
    Depth3Scene s = sunny_scene(vec3(0.0f, 0.0f, 0.0f), 0.0f);
    s.fov_x = SDL_PI_F * 0.5f;
    s.view = basis3_from_yaw_pitch_roll(0.0f, 0.0f, SDL_PI_F * 0.5f);
    const float mid_x = (float)GAME_WIDTH * 0.5f, mid_y = (float)GAME_HEIGHT * 0.5f;
    Vec2 at;
    float depth = 0.0f;
    CHECK(depth3_project(&s, vec3(1.0f, 0.0f, 10.0f), &at, &depth));
    CHECK(near_f(at.x, mid_x, 0.01f) && at.y < mid_y - 50.0f);   /* east: straight up the picture */
    CHECK(near_f(depth, s.near / 10.0f, 1e-6f));
    CHECK(depth3_project(&s, vec3(0.0f, 1.0f, 10.0f), &at, NULL) && at.x < mid_x - 50.0f && near_f(at.y, mid_y, 0.01f));
    s.view = basis3_from_yaw_pitch_roll(0.0f, 0.0f, SDL_PI_F);
    CHECK(depth3_project(&s, vec3(0.0f, 1.0f, 10.0f), &at, NULL) && near_f(at.x, mid_x, 0.01f) && at.y > mid_y + 50.0f);
    Depth3LightGrid g;
    depth3_light_grid(&g, &s, (float)GAME_WIDTH / (float)GAME_HEIGHT);
    CHECK(near_f(vec3_dot(g.up, s.view.up), 1.0f, 1e-6f) && near_f(vec3_dot(g.right, s.view.right), 1.0f, 1e-6f) &&
          near_f(vec3_dot(g.forward, s.view.forward), 1.0f, 1e-6f));
    /* Straight up, the top of the picture towards north. */
    s.view = basis3_orthonormalise(&(Basis3){ .forward = vec3(0.0f, 1.0f, 0.0f), .up = vec3(0.0f, 0.0f, 1.0f) });
    CHECK(depth3_project(&s, vec3(0.0f, 10.0f, 0.0f), &at, NULL) && near_f(at.x, mid_x, 0.01f) && near_f(at.y, mid_y, 0.01f));
    CHECK(depth3_project(&s, vec3(0.0f, 10.0f, 3.0f), &at, NULL) && at.y < mid_y - 50.0f);   /* north: up the picture */
}

/* A point and its shadow on the ground land on the same spot of the map,
 * the one nearer the sun with the smaller depth; the eye is on the map. */
static void test_shadow_lines_up(void)
{
    const Depth3Scene s = sunny_scene(vec3(3.0f, 1.6f, -7.0f), 0.7f);
    float m[16];
    depth3_shadow_matrix(&s, 0, m);
    const Vec3 top = vec3(5.0f, 6.0f, -2.0f);
    const Vec3 ground = vec3_sub(top, vec3_scale(s.sun_dir, top.y / s.sun_dir.y));   /* along the rays to y = 0 */
    CHECK(near_f(ground.y, 0.0f, 1e-4f));
    float a[4], b[4], e[4];
    transform(m, top, a);
    transform(m, ground, b);
    transform(m, s.eye, e);
    CHECK(near_f(a[0], b[0], 1e-4f) && near_f(a[1], b[1], 1e-4f));
    CHECK(a[2] < b[2] && a[2] > 0.0f && b[2] < 1.0f);
    CHECK(near_f(a[3], 1.0f, 1e-6f));   /* orthographic: w stays 1 */
    CHECK(SDL_fabsf(e[0]) < 0.6f && SDL_fabsf(e[1]) < 0.6f && e[2] > 0.0f && e[2] < 1.0f);
    float far[4];
    transform(m, vec3_add(s.eye, vec3(0.0f, 0.0f, 200.0f)), far);
    CHECK(SDL_fabsf(far[0]) > 1.0f || SDL_fabsf(far[1]) > 1.0f);   /* farther than the range: off the map */
    /* The FAR cascade holds a point 100 m off, and lines a point up with its shadow too. */
    float mf[16], fa[4], fb[4];
    depth3_shadow_matrix(&s, 1, mf);
    transform(mf, vec3_add(s.eye, vec3(0.0f, 0.0f, 100.0f)), fa);
    CHECK(SDL_fabsf(fa[0]) < 1.0f && SDL_fabsf(fa[1]) < 1.0f && fa[2] > 0.0f && fa[2] < 1.0f);
    transform(mf, top, fa);
    transform(mf, ground, fb);
    CHECK(near_f(fa[0], fb[0], 1e-4f) && near_f(fa[1], fb[1], 1e-4f) && fa[2] < fb[2]);
}

/* As the eye moves a little, a fixed point moves on the map by whole
 * texels (or not at all): the map's middle is snapped, so edges hold still. */
static void test_shadow_snaps(void)
{
    const float texel_clip = 2.0f / 4096.0f;   /* one texel, in the map's -1..1 */
    const Vec3 p = vec3(10.0f, 2.0f, 4.0f);
    Depth3Scene s = sunny_scene(vec3(0.0f, 1.6f, 0.0f), 0.0f);
    float m[16], first[4];
    depth3_shadow_matrix(&s, 0, m);
    transform(m, p, first);
    for (int i = 1; i < 40; i++) {
        s.eye = vec3(0.0137f * (float)i, 1.6f, 0.0071f * (float)i);
        depth3_shadow_matrix(&s, 0, m);
        float now[4];
        transform(m, p, now);
        for (int k = 0; k < 2; k++) {
            const float texels = (now[k] - first[k]) / texel_clip;
            CHECK(near_f(texels, SDL_roundf(texels), 0.02f));
        }
    }
}

/* The shadow map is made no smaller than 64 texels a side and no larger
 * than 8192; everything that works with a texel's size uses the size it is
 * MADE with (depth3_shadow_texels), so a tuned 10 snaps as 64 does, not in
 * steps six times too wide for the map. */
static void test_shadow_size_limits(void)
{
    Depth3Scene s = sunny_scene(vec3(3.3f, 1.6f, -7.1f), 0.4f);
    float want[16], got[16];
    static const int PAIRS[][2] = { { 1, 64 }, { 10, 64 }, { 63, 64 }, { 9000, 8192 }, { 1 << 20, 8192 }, { 0, 1024 }, { -5, 1024 } };
    for (size_t k = 0; k < SDL_arraysize(PAIRS); k++) {
        for (int cascade = 0; cascade < DEPTH3_SHADOW_CASCADES; cascade++) {
            s.shadow_map_size = PAIRS[k][1];
            depth3_shadow_matrix(&s, cascade, want);
            s.shadow_map_size = PAIRS[k][0];
            depth3_shadow_matrix(&s, cascade, got);
            CHECK(same_bytes(want, got, sizeof want));
        }
    }
    /* The helper itself: off at 0 and below, else between the limits; sizes inside them are kept. */
    static const int SIZES[][2] = { { 0, 0 }, { -5, 0 }, { 1, 64 }, { 63, 64 }, { 64, 64 }, { 2048, 2048 }, { 8192, 8192 }, { 8193, 8192 } };
    for (size_t k = 0; k < SDL_arraysize(SIZES); k++) {
        s.shadow_map_size = SIZES[k][0];
        CHECK(depth3_shadow_texels(&s) == (Uint32)SIZES[k][1]);
    }
    /* The snapping does depend on the size (or the pairs above would prove nothing). */
    s.shadow_map_size = 64;
    depth3_shadow_matrix(&s, 0, want);
    s.shadow_map_size = 2048;
    depth3_shadow_matrix(&s, 0, got);
    CHECK(!same_bytes(want, got, sizeof want));
}

/* A sun straight overhead (no "up" across it) still gives a sound matrix. */
static void test_shadow_overhead_sun(void)
{
    Depth3Scene s = sunny_scene(vec3(0, 1.6f, 0), 0.0f);
    s.sun_dir = vec3(0, 1, 0);
    float m[16], a[4];
    depth3_shadow_matrix(&s, 0, m);
    transform(m, vec3(1.0f, 3.0f, 2.0f), a);
    for (int k = 0; k < 4; k++) CHECK(SDL_isnan(a[k]) == 0 && SDL_isinf(a[k]) == 0);
}

static const Vec3 TRI[3] = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
static const Color WHITE = { 1, 1, 1, 1 };

/* The casters mark: everything casts until depth3_end_casters; the mark
 * stays where it was set while more is drawn. */
static void test_casters_mark(void)
{
    static Depth3Vertex buffer[64];
    Depth3 d;
    depth3_begin_collect(&d, buffer, 64);
    CHECK(depth3_begin(&d, NULL));
    CHECK(d.cast_end >= d.capacity);
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), WHITE, 0.0f, DEPTH3_PATTERN_PLAIN);
    depth3_end_casters(&d);
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), WHITE, 0.0f, DEPTH3_PATTERN_PLAIN);
    CHECK(d.cast_end == 3 && d.count == 6);
    depth3_end(&d, NULL, NULL);   /* collecting: only ends the frame */
    depth3_end_casters(&d);       /* outside a frame: nothing */
    CHECK(d.cast_end == 3);
    /* Outside a frame, or past the capacity: refused and counted. */
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), WHITE, 0.0f, DEPTH3_PATTERN_PLAIN);
    CHECK(d.count == 6 && d.dropped == 3);
    CHECK(depth3_begin(&d, NULL));
    for (int i = 0; i < 30; i++) depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), WHITE, 0.0f, DEPTH3_PATTERN_PLAIN);
    CHECK(d.count == 63 && d.dropped == 27);
    depth3_vertices(&d, buffer, 3);   /* one more triangle does not fit either */
    CHECK(d.count == 63 && d.dropped == 30);
    /* Not whole triangles: all refused and counted, though they would fit;
     * the triangles added after still start on a multiple of 3. */
    CHECK(depth3_begin(&d, NULL));
    depth3_vertices(&d, buffer, 6);
    depth3_vertices(&d, buffer, 4);
    depth3_vertices(&d, buffer, 1);
    depth3_vertices(&d, buffer, 5);
    CHECK(d.count == 6 && d.dropped == 10);
    depth3_vertices(&d, buffer, 0);   /* none: nothing added, nothing refused */
    depth3_vertices(&d, buffer, 3);
    CHECK(d.count == 9 && d.dropped == 10);
    depth3_end(&d, NULL, NULL);
}

/* Screen-door see-through: polygons take the value set (clamped 0..1), it
 * stays until changed, and a new frame starts solid. */
static void test_see_through(void)
{
    static Depth3Vertex buffer[64];
    Depth3 d;
    depth3_begin_collect(&d, buffer, 64);
    CHECK(depth3_begin(&d, NULL));
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), WHITE, 0.0f, DEPTH3_PATTERN_PLAIN);
    depth3_set_see_through(&d, 0.4f);
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), WHITE, 0.0f, DEPTH3_PATTERN_PLAIN);
    depth3_set_see_through(&d, 7.0f);
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), WHITE, 0.0f, DEPTH3_PATTERN_PLAIN);
    CHECK(buffer[0].see_through == 0.0f && buffer[2].see_through == 0.0f);
    CHECK(near_f(buffer[3].see_through, 0.4f, 1e-6f) && near_f(buffer[5].see_through, 0.4f, 1e-6f));
    CHECK(buffer[6].see_through == 1.0f);
    depth3_end(&d, NULL, NULL);
    CHECK(depth3_begin(&d, NULL));
    CHECK(d.see_through == 0.0f);
}

/* A material code taken apart as engine_depth3d.frag does. */
static void decode(float code, int *pattern, int *detail, float *strength)
{
    const int c = (int)(code + 0.5f);
    *pattern = c % DEPTH3_CODE_DETAIL;
    *detail = (c / DEPTH3_CODE_DETAIL) % DEPTH3_CODE_DETAIL;
    const int steps = c / DEPTH3_CODE_STRENGTH;   /* whole steps: the division drops the pattern and detail */
    *strength = (float)steps * DEPTH3_STRENGTH_MAX / (float)DEPTH3_STRENGTH_STEPS;
}

/* The code: just the pattern with no detail; the pattern, detail and
 * strength come back out of it; out-of-range values are clamped; the
 * largest code is a whole number a float holds exactly. */
static void test_material_code(void)
{
    CHECK(depth3_material_code(DEPTH3_PATTERN_SAND, 0, 1.0f) == (float)DEPTH3_PATTERN_SAND);
    int p = -1, k = -1;
    float s = -1.0f;
    decode(depth3_material_code(DEPTH3_PATTERN_HULL, 3, 0.8f), &p, &k, &s);
    CHECK(p == DEPTH3_PATTERN_HULL && k == 3 && near_f(s, 0.8f, DEPTH3_STRENGTH_MAX / (float)DEPTH3_STRENGTH_STEPS));
    decode(depth3_material_code(DEPTH3_PATTERN_GLASS, 99, 50.0f), &p, &k, &s);
    CHECK(p == DEPTH3_PATTERN_GLASS && k == DEPTH3_MAX_DETAILS && near_f(s, DEPTH3_STRENGTH_MAX, 1e-5f));
    decode(depth3_material_code(DEPTH3_PATTERN_PLAIN, 1, -3.0f), &p, &k, &s);
    CHECK(p == DEPTH3_PATTERN_PLAIN && k == 1 && s == 0.0f);
    const float most = depth3_material_code(DEPTH3_PATTERN_GLASS, DEPTH3_MAX_DETAILS, DEPTH3_STRENGTH_MAX);
    CHECK(most < 16777216.0f && most == SDL_floorf(most));   /* below 2^24: exact in a float */
    CHECK(DEPTH3_MAX_DETAILS < DEPTH3_CODE_DETAIL && (int)DEPTH3_PATTERN_GLASS < (int)DEPTH3_CODE_DETAIL);
}

/* depth3_set_detail: polygons take the detail set (clamped), it stays until
 * changed, and a new frame starts with none. */
static void test_detail_state(void)
{
    static Depth3Vertex buffer[64];
    Depth3 d;
    depth3_begin_collect(&d, buffer, 64);
    CHECK(depth3_begin(&d, NULL));
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), WHITE, 0.0f, DEPTH3_PATTERN_PANELS);
    depth3_set_detail(&d, 2, 1.0f);
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), WHITE, 0.0f, DEPTH3_PATTERN_PANELS);
    depth3_set_detail(&d, 40, 1.0f);
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), WHITE, 0.0f, DEPTH3_PATTERN_PANELS);
    CHECK(buffer[0].pattern == (float)DEPTH3_PATTERN_PANELS);
    CHECK(buffer[3].pattern == depth3_material_code(DEPTH3_PATTERN_PANELS, 2, 1.0f) && buffer[5].pattern == buffer[3].pattern);
    int p = -1, k = -1;
    float s = 0.0f;
    decode(buffer[6].pattern, &p, &k, &s);
    CHECK(p == DEPTH3_PATTERN_PANELS && k == DEPTH3_MAX_DETAILS);
    depth3_end(&d, NULL, NULL);
    CHECK(depth3_begin(&d, NULL));
    CHECK(d.detail == 0 && d.detail_strength == 0.0f);
}

/* The look: the defaults are sound sizes and colours; a collecting Depth3
 * starts with them; depth3_set_look copies the game's. */
static void test_look(void)
{
    Depth3Look k;
    depth3_look_default(&k);
    CHECK(k.panel_width > 0.0f && k.panel_height > 0.0f && k.rib_width > 0.0f && k.rib_height > 0.0f);
    CHECK(k.plate_size > 0.0f && k.grating_size > 0.0f && k.hull_width > 0.0f && k.hull_height > 0.0f && k.glass_frame > 0.0f);
    CHECK(k.hull_band_low < k.hull_band_high && k.stripe_repeat > 0.0f);
    CHECK(k.star_share > 0.0f && k.star_share < 1.0f && k.ring_inner < k.ring_gap && k.ring_gap < k.ring_outer);
    CHECK(k.cloud_height > 0.0f && k.cloud_scale > 0.0f && k.cloud_shadow >= 0.0f && k.cloud_shadow <= 1.0f);
    CHECK(vec3_length(k.ring_axis) > 0.5f && k.veil_near < k.veil_near_fade);
    /* The space sky: stars that vary, a galaxy band whose core is not along
     * its pole (the shader makes it square to the axis, so it must not be
     * parallel), some nebula, and a sun disc smaller than a degree. */
    CHECK(k.star_brightness > 0.0f && k.star_colour >= 0.0f && k.star_colour <= 1.0f);
    CHECK(vec3_length(k.galaxy_axis) > 0.5f && SDL_fabsf(vec3_dot(vec3_normalise(k.galaxy_axis, vec3(0, 1, 0)),
                                                                 vec3_normalise(k.galaxy_core, vec3(0, 0, 1)))) < 0.9f);
    CHECK(k.galaxy_width > 0.0f && k.galaxy_dust >= 0.0f && k.galaxy_dust <= 1.0f);
    CHECK(k.nebula_amount >= 0.0f && k.nebula_amount <= 1.0f);
    CHECK(k.sun_radius > 0.0f && k.sun_radius < SDL_PI_F / 180.0f && k.sun_disc > 1.0f && k.sun_glare >= 0.0f);
    static Depth3Vertex buffer[8];
    Depth3 d;
    depth3_begin_collect(&d, buffer, 8);
    CHECK(same_bytes(&d.look, &k, sizeof k));
    k.cloud_height = 1234.0f;
    k.hull_band = (Color){ 0.1f, 0.2f, 0.3f, 1.0f };
    depth3_set_look(&d, &k);
    k.cloud_height = 0.0f;   /* the Depth3 kept a copy */
    CHECK(d.look.cloud_height == 1234.0f && d.look.hull_band.g == 0.2f);
}

/* Frames: a turned frame keeps its axes length 1 and at right angles; a
 * point placed in a scaled, moved frame lands where expected. */
static void test_frames(void)
{
    const Frame3 f = frame3_turn(frame3_yaw(vec3(1, 2, 3), 0.6f), 0.3f, -0.4f, 0.2f);
    CHECK(near_f(vec3_length(f.x), 1.0f, 1e-5f) && near_f(vec3_length(f.y), 1.0f, 1e-5f) && near_f(vec3_length(f.z), 1.0f, 1e-5f));
    CHECK(near_f(vec3_dot(f.x, f.y), 0.0f, 1e-5f) && near_f(vec3_dot(f.y, f.z), 0.0f, 1e-5f) && near_f(vec3_dot(f.x, f.z), 0.0f, 1e-5f));
    const Vec3 cam_r = basis3_from_yaw_pitch_roll(0.6f, 0.0f, 0.0f).right;
    const Frame3 y = frame3_yaw(vec3(0, 0, 0), 0.6f);
    CHECK(near_f(vec3_dot(y.x, cam_r), 1.0f, 1e-5f));   /* the same right as the camera's */
    const Frame3 g = frame3_move(frame3_scaled(frame3_axes(vec3(10, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1)), 2.0f), vec3(0, 1, 0));
    const Vec3 p = frame3_point(&g, vec3(1, 0, 0));
    CHECK(near_f(p.x, 12.0f, 1e-5f) && near_f(p.y, 2.0f, 1e-5f) && near_f(p.z, 0.0f, 1e-5f));
    const Vec3 dir = frame3_dir(&g, vec3(0, 0, 1));   /* directions are not scaled */
    CHECK(near_f(vec3_length(dir), 1.0f, 1e-5f));
}

/* Every triangle of the shapes faces OUT of the solid: the normal points
 * away from its middle. A box is 6 faces of 2 triangles; a quad facing
 * the eye looks back at it. */
static void test_shapes(void)
{
    static Depth3Vertex buffer[512];
    Depth3 d;
    depth3_begin_collect(&d, buffer, 512);
    CHECK(depth3_begin(&d, NULL));
    const Frame3 f = frame3_turn(frame3_yaw(vec3(4, 1, -2), 1.1f), 0.2f, 0.0f, 0.3f);
    const Paint paint = { { 0.5f, 0.6f, 0.7f, 1 }, 0.25f };
    shape_box_in(&d, &f, vec3(0, 0, 0), vec3(0.5f, 0.3f, 0.2f), paint);
    CHECK(d.count == 36);
    shape_taper_in(&d, &f, vec3(0, 0, 0), 0.4f, 0.3f, 0.2f, 0.2f, 0.1f, paint);
    shape_prism_in(&d, &f, vec3(0, 0, 0), 0.3f, 0.5f, 6, paint);
    shape_spike_in(&d, &f, vec3(0, 0, -0.2f), 0.2f, 0.8f, paint);
    CHECK(d.count == 36 + 36 + 60 + 18);   /* box; taper (as a box); prism: 2 caps of 4 + 6 sides of 2; spike: 2 + 4 */
    bool outward = true;
    for (Uint32 i = 0; i < d.count; i += 3) {
        const Vec3 n = vec3(buffer[i].nx, buffer[i].ny, buffer[i].nz);
        const Vec3 mid = vec3_scale(vec3_add(vec3_add(vec3(buffer[i].x, buffer[i].y, buffer[i].z), vec3(buffer[i + 1].x, buffer[i + 1].y, buffer[i + 1].z)),
                                             vec3(buffer[i + 2].x, buffer[i + 2].y, buffer[i + 2].z)), 1.0f / 3.0f);
        outward = outward && vec3_dot(n, vec3_sub(mid, f.o)) > 0.0f && near_f(vec3_length(n), 1.0f, 1e-4f);
        outward = outward && buffer[i].emissive == 0.25f && buffer[i].r == 0.5f;
    }
    CHECK(outward);
    const Uint32 before = d.count;
    shape_quad_facing(&d, vec3(0, 0, 5), vec3(1, 0, 0), vec3(0, 1, 0), 0.5f, paint);   /* the eye at the origin, looking north */
    CHECK(d.count == before + 6 && near_f(buffer[before].nz, -1.0f, 1e-5f));
    shape_streak(&d, vec3(0, 0, 3), vec3(0, 0, 8), 0.1f, 0.02f, vec3(2, 0, 5), paint);
    CHECK(d.count == before + 12 && buffer[before + 6].nx > 0.9f);   /* turned to show its face to the eye */
}

/* A veil drawn into a fresh collecting buffer with 'look': its vertex count. */
static Uint32 draw_veil(Depth3 *d, const Depth3Look *look, Depth3Vertex *buffer, Uint32 capacity, Vec3 c, float radius,
                        float see_through)
{
    depth3_begin_collect(d, buffer, capacity);
    depth3_set_look(d, look);
    CHECK(depth3_begin(d, NULL));
    shape_veil(d, c, vec3(0, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0), radius, 8, 0.0f, see_through, (Paint){ { 0.5f, 0.5f, 0.5f, 1 }, 0.0f });
    return d->count;
}

/* A veil: a middle as thick as asked, a rim with nothing left, every corner
 * marked as a veil (DEPTH3_VEIL + 0..1: no shadow); near the eye it thins,
 * and inside the look's veil_near it is gone; no soft edge: a plain fan; a
 * veil fully see-through draws nothing. */
static void test_veil(void)
{
    static Depth3Vertex buffer[256];
    Depth3 d;
    Depth3Look look;
    depth3_look_default(&look);
    look.veil_soft_edge = 0.5f;
    look.veil_near_fade = 1.5f;
    look.veil_near = 0.05f;
    CHECK(draw_veil(&d, &look, buffer, 256, vec3(0, 0, 10), 1.0f, 0.4f) == 8 * 3 * 3);   /* 8 sides: a fan and a band of 2 */
    bool marked = true;
    for (Uint32 i = 0; i < d.count; i++) marked = marked && buffer[i].see_through >= DEPTH3_VEIL && buffer[i].see_through <= DEPTH3_VEIL + 1.0f;
    CHECK(marked);
    CHECK(near_f(buffer[0].see_through, DEPTH3_VEIL + 0.4f, 1e-5f));   /* the fan's middle */
    CHECK(near_f(buffer[1].see_through, DEPTH3_VEIL + 0.4f, 1e-5f));   /* the inner ring */
    CHECK(near_f(buffer[4].see_through, DEPTH3_VEIL + 1.0f, 1e-5f));   /* the band's first rim corner */
    CHECK(near_f(buffer[0].nz, -1.0f, 1e-5f));                         /* facing the eye */
    draw_veil(&d, &look, buffer, 256, vec3(0, 0, 0.75f), 0.2f, 0.4f);   /* half way into the fade: thinner, not gone */
    CHECK(buffer[0].see_through > DEPTH3_VEIL + 0.45f && buffer[0].see_through < DEPTH3_VEIL + 0.95f);
    draw_veil(&d, &look, buffer, 256, vec3(0, 0, look.veil_near * 0.5f), look.veil_near * 0.3f, 0.0f);   /* inside: nothing left */
    bool gone = d.count > 0;
    for (Uint32 i = 0; i < d.count; i++) gone = gone && near_f(buffer[i].see_through, DEPTH3_VEIL + 1.0f, 1e-5f);
    CHECK(gone);
    look.veil_soft_edge = 0.0f;
    CHECK(draw_veil(&d, &look, buffer, 256, vec3(0, 0, 10), 1.0f, 0.4f) == 8 * 3);   /* a hard edge: the fan only */
    CHECK(draw_veil(&d, &look, buffer, 256, vec3(0, 0, 10), 1.0f, 1.0f) == 0);       /* fully see-through: nothing */
}

/* The array texture's sizes; its mipmaps average four texels, rounded;
 * the nearest scale maps a 2 x 2 picture onto 4 x 4 in blocks. */
static void test_texture_array_helpers(void)
{
    CHECK(texture_array_levels(1) == 1 && texture_array_levels(4) == 3 && texture_array_levels(1024) == 11);
    CHECK(texture_array_layer_bytes(1) == 4 && texture_array_layer_bytes(4) == (16 + 4 + 1) * 4);
    Uint8 layer[(16 + 4 + 1) * 4];
    SDL_memset(layer, 0, sizeof layer);
    for (int i = 0; i < 16; i++) {
        layer[i * 4 + 0] = (Uint8)(i * 10);   /* red: 0, 10 ... 150 */
        layer[i * 4 + 1] = 255;
        layer[i * 4 + 2] = (Uint8)((i % 2) * 3);   /* blue: 0, 3, 0, 3...: averages to 1.5, rounded to 2 */
        layer[i * 4 + 3] = 7;
    }
    texture_array_mipmaps(layer, 4);
    const Uint8 *l1 = layer + 16 * 4, *l2 = l1 + 4 * 4;
    CHECK(l1[0] == (0 + 10 + 40 + 50 + 2) / 4 && l1[1] == 255 && l1[2] == 2 && l1[3] == 7);   /* the top-left 2 x 2 */
    CHECK(l1[3 * 4 + 0] == (100 + 110 + 140 + 150 + 2) / 4);                                  /* the bottom-right */
    CHECK(l2[0] == (l1[0] + l1[4] + l1[8] + l1[12] + 2) / 4 && l2[1] == 255);
    const Uint8 src[4 * 4] = { 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4 };
    Uint8 pixels[4 * 4];
    SDL_memcpy(pixels, src, sizeof pixels);
    const TexturePixels px = { .pixels = pixels, .width = 2, .height = 2 };
    Uint8 out[16 * 4];
    CHECK(texture_array_scale_nearest(&px, out, 4, NULL));
    CHECK(out[0] == 1 && out[1 * 4] == 1 && out[2 * 4] == 2 && out[3 * 4] == 2 && out[8 * 4] == 3 && out[15 * 4] == 4);
    const TexturePixels none = { 0 };
    CHECK(!texture_array_scale_nearest(&none, out, 4, NULL));
}

/* The detail pictures' preparation: a picture's grey evened to the middle
 * (its average 0.5), its spread fixed; a flat picture has no slope; a ramp
 * across has a slope across and none down. */
static void test_detail_prepare(void)
{
    enum { N = 8 };
    static Uint8 pixels[N * N * 4];
    static float grey[N * N];
    static Uint8 out[N * N * 4];
    for (int y = 0; y < N; y++) {
        for (int x = 0; x < N; x++) {
            Uint8 *p = &pixels[(y * N + x) * 4];
            p[0] = p[1] = p[2] = (Uint8)(40 + (x % 4) * 30);   /* a ramp across, repeating twice: a seamless tile */
            p[3] = 255;
        }
    }
    const TexturePixels px = { .pixels = pixels, .width = N, .height = N };
    CHECK(depth3_detail_prepare(&px, out, N, grey));
    double sum = 0.0;
    bool level_down = true;
    for (int i = 0; i < N * N; i++) {
        sum += out[i * 4];
        level_down = level_down && SDL_abs((int)out[i * 4 + 2] - 128) <= 1 && out[i * 4 + 3] == 255;
    }
    CHECK(SDL_fabs(sum / (N * N) - 127.5) < 3.0 && level_down);
    CHECK(out[1 * 4 + 1] > 128 && out[1 * 4] > out[0]);   /* up the ramp: brighter, sloping up across */
    const TexturePixels none = { 0 };
    CHECK(!depth3_detail_prepare(&none, out, N, grey));
}

/* RETAINED MESHES (render3d/depth3d_mesh.h), headless: a mesh made on a
 * collecting pass is its CPU copy; drawn there, its vertices are written
 * moved by the instance (the shader's arithmetic, depth3_instance_vertex):
 * placed, turned, stretched with normals still at right angles to the
 * faces (the inverse transpose), mirrored with normals still pointing out,
 * tinted, glowing; the casters mark holds for them; a frame too full takes
 * none of a mesh; bad meshes and calls outside a frame are refused. */
static void test_mesh_collect(void)
{
    static Depth3Vertex shape[64];
    static Depth3Vertex out[256];
    Depth3 d;
    depth3_begin_collect(&d, shape, 64);
    CHECK(depth3_begin(&d, NULL));
    const Paint grey = { { 0.5f, 0.5f, 0.5f, 1.0f }, 0.25f };
    shape_box(&d, vec3(0, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3(0.5f, 0.5f, 0.5f), grey);
    depth3_end(&d, NULL, NULL);
    CHECK(d.count == 36);   /* six faces of two triangles */
    Depth3Mesh m;
    depth3_begin_collect(&d, out, 256);
    CHECK(depth3_mesh_init(&m, &d, shape, 36) && m.count == 36 && m.buffer == NULL);

    CHECK(depth3_begin(&d, NULL));
    Depth3Instance at = depth3_instance(vec3(10.0f, 0.0f, 5.0f), SDL_PI_F * 0.5f, 2.0f);   /* a quarter turn: +z goes to +x */
    at.tint = (Color){ 1.0f, 0.5f, 0.25f, 1.0f };
    at.glow = 4.0f;
    depth3_mesh_draw(&d, &m, &at);
    CHECK(d.count == 36 && d.instances_dropped == 0);
    bool placed = true;
    for (Uint32 i = 0; i < 36; i++) {
        const Depth3Vertex *v = &out[i];
        const Vec3 local = vec3(shape[i].x, shape[i].y, shape[i].z);
        /* turned: local +z (ahead) goes to world +x, local +x to world -z; twice the size */
        placed = placed && near_f(v->x, 10.0f + 2.0f * local.z, 1e-4f) && near_f(v->z, 5.0f - 2.0f * local.x, 1e-4f) &&
                 near_f(v->y, 2.0f * local.y, 1e-4f);
        placed = placed && near_f(v->g, 0.25f, 1e-5f) && near_f(v->b, 0.125f, 1e-5f) && near_f(v->emissive, 1.0f, 1e-5f);
    }
    CHECK(placed);
    /* A frame places a mesh as depth3_instance does: frame3_yaw scaled is the same turn and size. */
    const Frame3 f = frame3_scaled(frame3_yaw(vec3(10.0f, 0.0f, 5.0f), SDL_PI_F * 0.5f), 2.0f);
    const Depth3Instance by_frame = frame3_instance(&f);
    const Depth3Vertex v1 = depth3_instance_vertex(&by_frame, &shape[7]);
    const Depth3Vertex v2 = depth3_instance_vertex(&at, &shape[7]);
    CHECK(near_f(v1.x, v2.x, 1e-5f) && near_f(v1.y, v2.y, 1e-5f) && near_f(v1.z, v2.z, 1e-5f) && near_f(v1.nx, v2.nx, 1e-5f));

    /* Stretched 4 times along x: every normal is still at right angles to
     * its face's edges, length 1, and points away from the middle. */
    const Depth3Instance stretch = { vec3(0, 0, 0), vec3(4, 0, 0), vec3(0, 1, 0), vec3(0.6f, 0, 1), { 1, 1, 1, 1 }, 1.0f };
    const Depth3Instance mirror = { vec3(0, 0, 0), vec3(-1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), { 1, 1, 1, 1 }, 1.0f };
    const Depth3Instance *shapes[2] = { &stretch, &mirror };
    for (int k = 0; k < 2; k++) {
        bool square = true;
        for (Uint32 t = 0; t < 36; t += 3) {
            const Depth3Vertex a = depth3_instance_vertex(shapes[k], &shape[t]);
            const Depth3Vertex b = depth3_instance_vertex(shapes[k], &shape[t + 1]);
            const Depth3Vertex c = depth3_instance_vertex(shapes[k], &shape[t + 2]);
            const Vec3 n = vec3(a.nx, a.ny, a.nz);
            const Vec3 ab = vec3(b.x - a.x, b.y - a.y, b.z - a.z), ac = vec3(c.x - a.x, c.y - a.y, c.z - a.z);
            const Vec3 mid = vec3((a.x + b.x + c.x) / 3.0f, (a.y + b.y + c.y) / 3.0f, (a.z + b.z + c.z) / 3.0f);
            square = square && near_f(vec3_dot(n, ab), 0.0f, 1e-4f) && near_f(vec3_dot(n, ac), 0.0f, 1e-4f);
            square = square && near_f(vec3_length(n), 1.0f, 1e-4f) && vec3_dot(n, mid) > 0.0f;
        }
        CHECK(square);
    }

    /* After the casters mark: drawn, but behind the mark (casts no shadow). */
    depth3_end_casters(&d);
    depth3_mesh_draw(&d, &m, &at);
    CHECK(d.count == 72 && d.cast_end == 36);
    /* Too full for the whole mesh: none of it, counted. */
    for (int i = 0; i < 5; i++) depth3_mesh_draw(&d, &m, &at);
    CHECK(d.count == 252 && d.dropped == 0);
    depth3_mesh_draw(&d, &m, &at);
    CHECK(d.count == 252 && d.dropped == 36);
    depth3_end(&d, NULL, NULL);
    depth3_mesh_draw(&d, &m, &at);   /* outside a frame */
    CHECK(d.instances_dropped == 1 && d.count == 252);

    Depth3Mesh bad;
    CHECK(!depth3_mesh_init(&bad, &d, shape, 4) && bad.count == 0 && bad.vertices == NULL);   /* not whole triangles */
    CHECK(!depth3_mesh_init(&bad, &d, NULL, 3) && !depth3_mesh_init(&bad, NULL, shape, 3));
    depth3_mesh_release(&m);
    CHECK(m.count == 0 && m.vertices == NULL && m.id == 0);
    depth3_mesh_release(&m);   /* twice: safe */

    /* Meshes are numbered as they are made, and drawn in that order: the
     * second of an array made FIRST comes first, though its address is the
     * higher one (the order must not follow where memory happens to lie). */
    Depth3Mesh pair[2];
    const Uint32 made = d.mesh_ids;
    CHECK(depth3_mesh_init(&pair[1], &d, shape, 36) && depth3_mesh_init(&pair[0], &d, shape, 36));
    CHECK(pair[1].id == made + 1 && pair[0].id == made + 2 && d.mesh_ids == made + 2);
    CHECK(depth3_mesh_order(&pair[1], &pair[0]) < 0 && depth3_mesh_order(&pair[0], &pair[1]) > 0);
    CHECK(depth3_mesh_order(&pair[0], &pair[0]) == 0);
    CHECK(!depth3_mesh_init(&bad, &d, shape, 4) && d.mesh_ids == made + 2);   /* a refused mesh takes no number */
    /* Two meshes with one number (a copied struct): still told apart, and in opposite ways from each side. */
    pair[0].id = pair[1].id;
    CHECK(depth3_mesh_order(&pair[0], &pair[1]) != 0 && depth3_mesh_order(&pair[0], &pair[1]) == -depth3_mesh_order(&pair[1], &pair[0]));
    depth3_mesh_release(&pair[0]);
    depth3_mesh_release(&pair[1]);

    /* A pass with no GPU (zeroed, as a failed depth3_init leaves it): the
     * mesh is CPU-only and drawing outside a frame is refused. */
    Depth3 none;
    SDL_memset(&none, 0, sizeof none);
    CHECK(depth3_mesh_init(&m, &none, shape, 36) && m.buffer == NULL);
    depth3_mesh_draw(&none, &m, &at);
    CHECK(none.instances_dropped == 1);
    depth3_mesh_release(&m);
    depth3_shutdown(&none);
}

/* A field of 64 x 64 texels for the ground's tests: gentle waves that wrap. */
static float wave_height(int x, int z)
{
    const float k = 2.0f * SDL_PI_F / 64.0f;
    return 2.0f * SDL_sinf(k * (float)x) * SDL_cosf(2.0f * k * (float)z) + 0.5f * SDL_sinf(5.0f * k * (float)(x + z));
}

/* THE GROUND (render3d/depth3d_terrain.h), its CPU side: the levels (each a
 * 1 2 1 blur of the one above, wrapping; a rectangle upload works the
 * changed texels out again), the rings (snapped to two of their cells, each
 * hole exactly the ring inside, one of the nine places), and the vertex
 * arithmetic: on the finest ring near the eye a vertex IS its texel, and
 * every vertex on a ring's outer edge lies exactly on the coarse ring's
 * surface (no cracks), with a curve too. A collecting pass only counts. */
static void test_terrain(void)
{
    enum { N = 64 };
    static float heights[N * N];
    static Depth3Vertex unused[3];
    for (int z = 0; z < N; z++) {
        for (int x = 0; x < N; x++) heights[z * N + x] = wave_height(x, z);
    }
    Depth3 d;
    depth3_begin_collect(&d, unused, 3);
    Depth3Terrain t;
    CHECK(!depth3_terrain_init(&t, &d, 48, 1.0f) && t.levels == NULL);   /* not a power of two */
    CHECK(!depth3_terrain_init(&t, &d, N, 0.0f));
    REQUIRE(depth3_terrain_init(&t, &d, N, 0.5f) && t.level_count == 7 && t.heights == NULL);
    CHECK(depth3_terrain_upload(&t, heights, 0, 0, N, N));
    CHECK(!depth3_terrain_upload(&t, heights, 60, 0, 8, 8));   /* outside the field */
    CHECK(depth3_terrain_texel(&t, 0, 5, 9) == wave_height(5, 9) && depth3_terrain_texel(&t, 0, 5 + N, 9 - N) == wave_height(5, 9));
    /* Level 1, texel (3, 4): the blur of level 0 round (6, 8). */
    float blur = 0.0f;
    const float w[3] = { 0.25f, 0.5f, 0.25f };
    for (int b = -1; b <= 1; b++) {
        for (int a = -1; a <= 1; a++) blur += w[a + 1] * w[b + 1] * wave_height(6 + a, 8 + b);
    }
    CHECK(near_f(depth3_terrain_texel(&t, 1, 3, 4), blur, 1e-5f));
    /* A rectangle changed: level 0 there, and the levels over it, follow. */
    const float patch[4] = { 9.0f, 9.0f, 9.0f, 9.0f };
    CHECK(depth3_terrain_upload(&t, patch, 20, 30, 2, 2));
    CHECK(depth3_terrain_texel(&t, 0, 21, 31) == 9.0f && depth3_terrain_texel(&t, 1, 10, 15) > blur + 1.0f);
    CHECK(depth3_terrain_upload(&t, &heights[30 * N + 20], 20, 30, 2, 1) && depth3_terrain_upload(&t, &heights[31 * N + 20], 20, 31, 2, 1));
    CHECK(near_f(depth3_terrain_texel(&t, 1, 3, 4), blur, 1e-5f));

    Depth3TerrainLook look;
    depth3_terrain_look_default(&look);
    look.rings = 4;
    for (int pass = 0; pass < 2; pass++) {
        look.curve_radius = pass == 0 ? 0.0f : 150.0f;
        const Vec3 eye = vec3(13.3f, 4.0f, -7.9f);
        Depth3TerrainRing rings[DEPTH3_TERRAIN_MAX_RINGS];
        REQUIRE(depth3_terrain_rings(&t, &look, eye, rings) == 4);
        CHECK(rings[0].hole == 0 && rings[0].hole_x == -1 && rings[3].spacing == 4.0f && !rings[3].morphs && rings[2].morphs);
        CHECK(rings[0].level == 0 && rings[2].level == 2 && rings[2].coarse_level == 3);
        /* Ring 0, the vertex nearest the eye: its own texel (no morph), less the curve's drop. */
        const int ci = (int)SDL_floorf(eye.x / 0.5f + 0.5f) - rings[0].corner_x, cj = (int)SDL_floorf(eye.z / 0.5f + 0.5f) - rings[0].corner_z;
        const Vec3 p = depth3_terrain_vertex(&t, &look, eye, &rings[0], ci, cj, NULL);
        CHECK(near_f(p.y, depth3_terrain_texel(&t, 0, ci + rings[0].corner_x, cj + rings[0].corner_z) - depth3_terrain_drop(&look, eye, p), 1e-4f));
        bool holes = true, edges = true;
        for (int k = 1; k < 4; k++) {
            const Depth3TerrainRing *in = &rings[k - 1], *out = &rings[k];
            /* The hole is the inner ring, cell for cell. */
            holes = holes && (float)(out->corner_x + out->hole_x) * out->spacing == (float)in->corner_x * in->spacing;
            holes = holes && (float)(out->corner_z + out->hole_z) * out->spacing == (float)in->corner_z * in->spacing;
            holes = holes && out->hole >= 1 && out->hole <= 9;
            /* Every vertex on the inner ring's edge, on the outer ring's surface. */
            for (int e = 0; e <= DEPTH3_TERRAIN_GRID; e++) {
                const int edge[4][2] = { { e, 0 }, { e, DEPTH3_TERRAIN_GRID }, { 0, e }, { DEPTH3_TERRAIN_GRID, e } };
                for (int s = 0; s < 4; s++) {
                    const int i = edge[s][0], j = edge[s][1];
                    const Vec3 v = depth3_terrain_vertex(&t, &look, eye, in, i, j, NULL);
                    /* In the outer ring's cells: (lattice of the inner) / 2, from its corner. */
                    const int gx = in->corner_x + i, gz = in->corner_z + j;
                    const int ox = (gx - (gx & 1)) / 2 - out->corner_x, oz = (gz - (gz & 1)) / 2 - out->corner_z;
                    const Vec3 a = depth3_terrain_vertex(&t, &look, eye, out, ox, oz, NULL);
                    const Vec3 b = depth3_terrain_vertex(&t, &look, eye, out, ox + (gx & 1), oz + (gz & 1), NULL);
                    edges = edges && near_f(v.y, 0.5f * (a.y + b.y), 1e-4f) && near_f(v.x, 0.5f * (a.x + b.x), 1e-5f);
                }
            }
        }
        CHECK(holes);
        CHECK(edges);
    }
    Vec3 n;
    Depth3TerrainRing rings[DEPTH3_TERRAIN_MAX_RINGS];
    (void)depth3_terrain_rings(&t, &look, vec3(0, 0, 0), rings);
    (void)depth3_terrain_vertex(&t, &look, vec3(0, 0, 0), &rings[1], 10, 10, &n);
    CHECK(near_f(vec3_length(n), 1.0f, 1e-5f) && n.y > 0.0f);

    /* A collecting pass counts the draw; outside a frame it is refused. */
    CHECK(depth3_begin(&d, NULL));
    depth3_terrain_draw(&d, &t, &look);
    CHECK(d.terrain_count == 1 && d.count == 0);
    depth3_end(&d, NULL, NULL);
    depth3_terrain_draw(&d, &t, &look);
    CHECK(d.instances_dropped == 1);
    const Uint8 rgba[4] = { 1, 2, 3, 4 };
    CHECK(depth3_terrain_upload_albedo(&t, rgba, 0, 0, 1, 1));   /* CPU only: nothing kept, fine */
    depth3_terrain_release(&t);
    CHECK(t.levels == NULL && t.texels == 0);
    depth3_terrain_release(&t);   /* twice: safe */
    CHECK(depth3_terrain_texel(&t, 0, 0, 0) == 0.0f);
}

/* With no GPU: the renderer's questions answer "nothing to record", and
 * every pass call is safe (refused, or nothing done). */

/* The camera's frustum is exactly what depth3_project calls on screen;
 * spheres, boxes and swept spheres against it; placing and sizing spheres. */
static void test_cull_shapes(void)
{
    Depth3Scene s = sunny_scene(vec3(1.0f, 2.0f, 3.0f), 0.4f);
    float m[16];
    depth3_view_projection(&s, (float)GAME_WIDTH / (float)GAME_HEIGHT, m);
    Depth3Frustum f;
    depth3_frustum_from_matrix(m, true, &f);
    CHECK(f.count == 5);
    bool agree = true;
    for (int i = 0; i < 4000; i++) {   /* points round the eye, on screen or not, clearly in or out */
        const Vec3 p = vec3(1.0f + 60.0f * SDL_sinf((float)i * 1.7f), 2.0f + 20.0f * SDL_cosf((float)i * 0.31f),
                            3.0f + 60.0f * SDL_cosf((float)i * 2.3f));
        Vec2 at;
        float depth = 0.0f;
        const bool ahead = depth3_project(&s, p, &at, &depth);
        const bool edge = ahead && (SDL_fabsf(at.x) < 2.0f || SDL_fabsf(at.x - (float)GAME_WIDTH) < 2.0f ||
                                    SDL_fabsf(at.y) < 2.0f || SDL_fabsf(at.y - (float)GAME_HEIGHT) < 2.0f);
        if (edge) continue;
        const bool on_screen = ahead && at.x > 0.0f && at.x < (float)GAME_WIDTH && at.y > 0.0f && at.y < (float)GAME_HEIGHT;
        agree = agree && depth3_sphere_visible(&f, p, 0.0f) == on_screen;
    }
    CHECK(agree);
    /* Looking north from the origin, level, 90 degrees across. */
    s = sunny_scene(vec3(0.0f, 0.0f, 0.0f), 0.0f);
    s.view = basis3_identity();   /* north, level */
    depth3_view_projection(&s, 16.0f / 9.0f, m);
    depth3_frustum_from_matrix(m, true, &f);
    CHECK(depth3_sphere_visible(&f, vec3(0, 0, 10), 1.0f) && !depth3_sphere_visible(&f, vec3(0, 0, -10), 1.0f));
    CHECK(depth3_sphere_visible(&f, vec3(0, 0, -10), 10.5f));             /* big enough to reach round the eye */
    CHECK(!depth3_sphere_visible(&f, vec3(-30, 0, 10), 1.0f) && depth3_sphere_visible(&f, vec3(-10.5f, 0, 10), 1.0f));
    CHECK(!depth3_sphere_visible(&f, vec3(0, 0, 0.02f), 0.01f));          /* nearer than the near plane */
    CHECK(depth3_box_visible(&f, vec3(-1, -1, 5), vec3(1, 1, 6)) && !depth3_box_visible(&f, vec3(-1, -1, -6), vec3(1, 1, -5)));
    CHECK(depth3_box_visible(&f, vec3(-100, -1, -50), vec3(100, 1, -1 + 1.1f)));   /* a long wall through the near plane */
    /* A sphere behind the eye, swept: forwards it comes into view, backwards or sideways along the near plane it never does. */
    CHECK(depth3_sweep_visible(&f, vec3(0, 0, -20), 1.0f, vec3(0, 0, 1)));
    CHECK(!depth3_sweep_visible(&f, vec3(0, 0, -20), 1.0f, vec3(0, 0, -1)) && !depth3_sweep_visible(&f, vec3(0, 0, -20), 1.0f, vec3(1, 0, 0)));
    /* A sun's map: four sides only, endless along the sun. */
    depth3_shadow_matrix(&s, 0, m);
    depth3_frustum_from_matrix(m, false, &f);
    CHECK(f.count == 4 && depth3_sphere_visible(&f, vec3_add(s.eye, vec3_scale(vec3_normalise(s.sun_dir, vec3(0, 1, 0)), 5000.0f)), 0.1f));

    /* Placing: turned and scaled 2: the centre moves with it, the radius doubles; stretched 3 along x: triples. */
    Vec3 c;
    const Depth3Instance at = depth3_instance(vec3(5, 0, 0), SDL_PI_F * 0.5f, 2.0f);
    CHECK(near_f(depth3_sphere_placed(vec3(0, 0, 1), 1.5f, at.pos, at.x, at.y, at.z, &c), 3.0f, 1e-5f));
    CHECK(near_f(c.x, 7.0f, 1e-5f) && near_f(c.z, 0.0f, 1e-5f));   /* local +z went to +x */
    CHECK(near_f(depth3_sphere_placed(vec3(0, 0, 0), 1.0f, vec3(0, 0, 0), vec3(3, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), &c), 3.0f, 1e-5f));
    /* Sheared: still round every point of the placed unit sphere. */
    const Vec3 sx = vec3(1, 0, 0), sy = vec3(0.8f, 1, 0), sz = vec3(0, 0.5f, 1);
    const float r = depth3_sphere_placed(vec3(0, 0, 0), 1.0f, vec3(0, 0, 0), sx, sy, sz, &c);
    bool inside = true;
    for (int i = 0; i < 500; i++) {
        const Vec3 u = vec3_normalise(vec3(SDL_sinf((float)i * 0.7f), SDL_cosf((float)i * 1.3f), SDL_sinf((float)i * 2.9f + 1.0f)), vec3(1, 0, 0));
        const Vec3 p = vec3_add(vec3_add(vec3_scale(sx, u.x), vec3_scale(sy, u.y)), vec3_scale(sz, u.z));
        inside = inside && vec3_length(p) <= r + 1e-5f;
    }
    CHECK(inside && r < 2.0f);
    /* Size on screen: 1 m at 10 m, 90 degrees over 1920 pixels: 96 pixels; inside it: huge. */
    CHECK(near_f(depth3_projected_radius(vec3(0, 0, 0), SDL_PI_F * 0.5f, vec3(0, 0, 10), 1.0f), 96.0f, 1e-2f));
    CHECK(depth3_projected_radius(vec3(0, 0, 0), SDL_PI_F * 0.5f, vec3(0, 0, 0.5f), 1.0f) > 1e30f);
}

/* Which passes a mesh copy is drawn in: the main pass by the view, a
 * shadow map by its square and by where the shadow falls; the reach. */
static void test_cull_passes(void)
{
    static Depth3Vertex unused[3];
    Depth3 d;
    depth3_begin_collect(&d, unused, 3);
    Depth3Scene s = sunny_scene(vec3(0.0f, 1.7f, 0.0f), 0.0f);   /* looking north (+z) */
    s.view = basis3_identity();   /* north, level */
    s.sun_dir = vec3(0.0f, 0.25f, -1.0f);   /* a low sun in the south, behind the eye: long shadows fall north, into the view */
    float sun[DEPTH3_SHADOW_CASCADES][16];
    for (int k = 0; k < DEPTH3_SHADOW_CASCADES; k++) depth3_shadow_matrix(&s, k, sun[k]);
    depth3_cull_prepare(&d, NULL, &s, &sun[0][0]);
    const Uint32 ALL = 7u;
    CHECK(depth3_cull_sphere(&d.cull, vec3(0, 1, 20), 1.0f, true) == ALL);   /* ahead: everywhere */
    CHECK(depth3_cull_sphere(&d.cull, vec3(0, 1, 20), 1.0f, false) == 1u);   /* casting nothing: the main pass only */
    const Uint32 behind = depth3_cull_sphere(&d.cull, vec3(0, 1, -15), 1.0f, true);
    CHECK(behind == 6u);                                                     /* not seen, but its shadow is */
    CHECK(depth3_cull_sphere(&d.cull, vec3(60, 1, 0), 1.0f, true) == 4u);    /* off to the side: in the far map only */
    CHECK(depth3_cull_sphere(&d.cull, vec3(500, 1, 0), 1.0f, true) == 0u);   /* outside both maps */
    /* A high sun behind: the shadow lands steeply, below the view, on the ground behind the eye. */
    s.sun_dir = vec3(0.0f, 0.8f, -1.0f);
    for (int k = 0; k < DEPTH3_SHADOW_CASCADES; k++) depth3_shadow_matrix(&s, k, sun[k]);
    depth3_cull_prepare(&d, NULL, &s, &sun[0][0]);
    CHECK(depth3_cull_sphere(&d.cull, vec3(0, 1, -15), 1.0f, true) == 0u);
    /* The sun ahead: the same caster's shadow falls away behind the eye. */
    s.sun_dir = vec3(0.0f, 0.6f, 1.0f);
    for (int k = 0; k < DEPTH3_SHADOW_CASCADES; k++) depth3_shadow_matrix(&s, k, sun[k]);
    depth3_cull_prepare(&d, NULL, &s, &sun[0][0]);
    CHECK(depth3_cull_sphere(&d.cull, vec3(0, 1, -15), 1.0f, true) == 0u);
    CHECK(depth3_cull_box(&d.cull, vec3(-1, 0, -16), vec3(1, 2, -14), true) == 0u);
    CHECK(depth3_cull_box(&d.cull, vec3(-1, 0, 14), vec3(1, 2, 16), true) == ALL);
    /* Off: everything, as before culling (no shadow maps for what does not cast). */
    depth3_set_culling(&d, false);
    CHECK(depth3_cull_sphere(&d.cull, vec3(0, 1, -15), 1.0f, true) == ALL && depth3_cull_box(&d.cull, vec3(0, 0, -9), vec3(1, 1, -8), false) == 1u);
    depth3_set_culling(&d, true);
    /* The reach: a distance, a size on screen (1 m at 15 m is 64 pixels at 90 degrees). */
    CHECK(depth3_cull_reach(&d.cull, vec3(0, 1.7f, 15), 1.0f, 0.0f, 0.0f));
    CHECK(!depth3_cull_reach(&d.cull, vec3(0, 1.7f, 15), 1.0f, 10.0f, 0.0f) && depth3_cull_reach(&d.cull, vec3(0, 1.7f, 15), 1.0f, 20.0f, 0.0f));
    CHECK(depth3_cull_reach(&d.cull, vec3(0, 1.7f, 15), 1.0f, 0.0f, 60.0f) && !depth3_cull_reach(&d.cull, vec3(0, 1.7f, 15), 1.0f, 0.0f, 70.0f));

    /* A collecting pass culls nothing: a mesh copy far behind is still written whole. */
    static Depth3Vertex shape[64], out[64];
    depth3_begin_collect(&d, shape, 64);
    CHECK(depth3_begin(&d, NULL));
    const Paint grey = { { 0.5f, 0.5f, 0.5f, 1.0f }, 0.25f };
    shape_box(&d, vec3(1, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3(0.5f, 0.25f, 0.5f), grey);
    depth3_end(&d, NULL, NULL);
    const Uint32 made = d.count;
    Depth3Mesh mesh;
    depth3_begin_collect(&d, out, 64);
    REQUIRE(depth3_mesh_init(&mesh, &d, shape, made));
    bool round = near_f(mesh.centre.x, 1.0f, 1e-5f) && near_f(mesh.centre.y, 0.0f, 1e-5f);
    for (Uint32 i = 0; i < mesh.count; i++) round = round && vec3_length(vec3_sub(vec3(shape[i].x, shape[i].y, shape[i].z), mesh.centre)) <= mesh.radius;
    CHECK(round && mesh.radius < 0.8f);
    CHECK(depth3_begin(&d, NULL));
    const Depth3Instance far = depth3_instance(vec3(0, 0, -5000), 0.0f, 1.0f);
    const Depth3Reach tiny = { 1.0f, 1000.0f };
    depth3_mesh_draw_reach(&d, &mesh, &far, &tiny);
    CHECK(d.count == mesh.count && d.instances_dropped == 0);
    Vec3 c;
    CHECK(near_f(depth3_instance_bounds(&mesh, &far, &c), mesh.radius, 1e-6f) && near_f(c.z, -5000.0f, 1e-3f));
    depth3_end(&d, NULL, NULL);
    depth3_mesh_release(&mesh);
}

/* The field's height ranges, and every vertex of a ground block inside its box. */
static void test_cull_terrain(void)
{
    enum { N = 64 };
    static float heights[N * N];
    static Depth3Vertex unused[3];
    for (int z = 0; z < N; z++) {
        for (int x = 0; x < N; x++) heights[z * N + x] = wave_height(x, z);
    }
    Depth3 d;
    depth3_begin_collect(&d, unused, 3);
    Depth3Terrain t;
    REQUIRE(depth3_terrain_init(&t, &d, N, 0.5f) && t.bounds != NULL && t.bound_levels == 3);
    REQUIRE(depth3_terrain_upload(&t, heights, 0, 0, N, N));
    const float spike[1] = { 50.0f };
    REQUIRE(depth3_terrain_upload(&t, spike, 40, 9, 1, 1));   /* a change after: the bounds follow */
    bool ranges = true;
    for (int i = 0; i < 300; i++) {
        const int x0 = (int)(SDL_sinf((float)i * 1.3f) * 90.0f), z0 = (int)(SDL_cosf((float)i * 0.7f) * 90.0f);
        const int w = 1 + (i * 7) % 70, h = 1 + (i * 13) % 40;
        float lo = 0.0f, hi = 0.0f, want_lo = 1e9f, want_hi = -1e9f;
        depth3_terrain_height_range(&t, x0, z0, x0 + w - 1, z0 + h - 1, &lo, &hi);
        for (int z = z0; z < z0 + h; z++) {
            for (int x = x0; x < x0 + w; x++) {
                want_lo = SDL_min(want_lo, depth3_terrain_texel(&t, 0, x, z));
                want_hi = SDL_max(want_hi, depth3_terrain_texel(&t, 0, x, z));
            }
        }
        ranges = ranges && lo <= want_lo && hi >= want_hi;   /* whole tiles: as wide or a little wider */
    }
    CHECK(ranges);
    float lo = 0.0f, hi = 0.0f;
    depth3_terrain_height_range(&t, 36, 4, 43, 11, &lo, &hi);
    CHECK(hi == 50.0f);

    Depth3TerrainLook look;
    depth3_terrain_look_default(&look);
    look.rings = 4;
    bool held = true;
    for (int pass = 0; pass < 2; pass++) {
        look.curve_radius = pass == 0 ? 0.0f : 150.0f;
        const Vec3 eye = vec3(13.3f, 4.0f, -7.9f);
        Depth3TerrainRing rings[DEPTH3_TERRAIN_MAX_RINGS];
        const int n = depth3_terrain_rings(&t, &look, eye, rings);
        for (int k = 0; k < n; k++) {
            for (int b = 0; b < DEPTH3_TERRAIN_BLOCKS * DEPTH3_TERRAIN_BLOCKS; b++) {
                const int bx = b % DEPTH3_TERRAIN_BLOCKS, bz = b / DEPTH3_TERRAIN_BLOCKS;
                Vec3 blo, bhi;
                depth3_terrain_block_box(&t, &look, eye, &rings[k], bx, bz, &blo, &bhi);
                for (int j = 0; j <= DEPTH3_TERRAIN_BLOCK_CELLS; j += 2) {   /* every second vertex: quicker, as telling */
                    for (int i = 0; i <= DEPTH3_TERRAIN_BLOCK_CELLS; i += (j % 4 == 0) ? 1 : 3) {
                        const Vec3 p = depth3_terrain_vertex(&t, &look, eye, &rings[k], bx * DEPTH3_TERRAIN_BLOCK_CELLS + i,
                                                             bz * DEPTH3_TERRAIN_BLOCK_CELLS + j, NULL);
                        held = held && p.x >= blo.x - 1e-3f && p.x <= bhi.x + 1e-3f && p.z >= blo.z - 1e-3f && p.z <= bhi.z + 1e-3f &&
                               p.y >= blo.y && p.y <= bhi.y;
                    }
                }
            }
        }
    }
    CHECK(held);
    depth3_terrain_release(&t);
    CHECK(t.bounds == NULL);
}

static void test_no_gpu(void)
{
    static Vertex vertices[16];
    static Renderer r;
    renderer_begin_collect(&r, vertices, 16);
    CHECK(renderer_is_collecting(&r) && renderer_gpu(&r) == NULL && renderer_frame_commands(&r) == NULL);
    CHECK(renderer_scene_width(&r) == 0 && !renderer_is_collecting(NULL) && renderer_frame_commands(NULL) == NULL);
    Depth3 d;
    CHECK(!depth3_init(&d, NULL));
    CHECK(!depth3_begin(&d, &r));   /* a zeroed pass on a collecting renderer: refused */
    depth3_end(&d, &r, NULL);       /* outside a frame: nothing */
    const char *paths[1] = { "no/such/picture.png" };
    CHECK(depth3_load_details(&d, paths, 1) == 0);
    /* 'failed' tells a frame that drew nothing from one that drew: a
     * collecting frame always ends well, whatever the last one said. */
    static Depth3Vertex collected[6];
    depth3_begin_collect(&d, collected, 6);
    CHECK(!d.failed && depth3_begin(&d, &r));
    d.failed = true;                /* as a GPU frame whose shadow map failed leaves it */
    depth3_end(&d, &r, NULL);
    CHECK(!d.failed);
    /* The pass tells the renderer how full it was (for the benchmark): the
     * fullest pass of the frame is kept, the refused vertices add up, and a
     * new frame forgets them. */
    RendererStats rs = renderer_stats(&r);
    CHECK(rs.pass_vertices == 0 && rs.pass_capacity == 6 && rs.pass_dropped == 0);
    renderer_report_pass(&r, 600, 1000, 3);
    renderer_report_pass(&r, 200, 50, 2);
    renderer_report_pass(NULL, 1, 1, 1);   /* no renderer: nothing */
    rs = renderer_stats(&r);
    CHECK(rs.pass_vertices == 600 && rs.pass_capacity == 1000 && rs.pass_dropped == 5);
    renderer_report_lights(&r, 300, 4);   /* the most lights shaded in a pass, the left out added up */
    renderer_report_lights(&r, 100, 1);
    renderer_report_lights(NULL, 1, 1);
    rs = renderer_stats(&r);
    CHECK(rs.pass_lights == 300 && rs.pass_lights_dropped == 5);
    CHECK(renderer_begin_frame(&r));
    rs = renderer_stats(&r);
    CHECK(rs.pass_vertices == 0 && rs.pass_capacity == 0 && rs.pass_dropped == 0 && rs.pass_lights == 0);
    renderer_timing_start(&r, true);       /* no GPU: the timing stays off */
    CHECK(!r.timing.on);
    renderer_timing_stop(&r);
    depth3_shutdown(&d);
    depth3_shutdown(&d);            /* twice: still safe */
    TextureArray a;
    const Uint8 flat[4] = { 128, 128, 128, 255 };
    CHECK(texture_array_load(&a, NULL, paths, 1, 4, flat, NULL, NULL) == 0 && a.gpu_texture == NULL);
    CHECK(!texture_array_flat(&a, NULL, flat));
    texture_array_release(&a, NULL);
}

/* A ROOM refilled (depth3_mesh_init_room, depth3_mesh_refill): made empty
 * and refused when drawn; filled, it is drawn with its new vertices and its
 * culling sphere follows them; more than its room, or not whole triangles,
 * is refused and changes nothing. */
static void test_mesh_refill(void)
{
    static Depth3Vertex out[64];
    Depth3Vertex tri[6] = { { .x = 0 }, { .x = 1 }, { .z = 1 }, { .x = 10 }, { .x = 11 }, { .x = 10, .z = 1 } };
    Depth3 d;
    depth3_begin_collect(&d, out, 64);
    Depth3Mesh m;
    REQUIRE(depth3_mesh_init_room(&m, &d, 6));
    CHECK(m.count == 0 && m.capacity == 6 && m.id == d.mesh_ids && m.buffer == NULL);
    const Depth3Instance at = depth3_instance(vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f);
    CHECK(depth3_begin(&d, NULL));
    depth3_mesh_draw(&d, &m, &at);   /* empty: refused */
    CHECK(d.count == 0 && d.instances_dropped == 1);
    depth3_end(&d, NULL, NULL);
    CHECK(depth3_mesh_refill(&m, &d, tri, 3) && m.count == 3 && m.radius < 1.0f);
    CHECK(depth3_mesh_refill(&m, &d, &tri[3], 3) && m.count == 3 && near_f(m.centre.x, 10.5f, 1e-5f));
    CHECK(depth3_begin(&d, NULL));
    depth3_mesh_draw(&d, &m, &at);
    CHECK(d.count == 3 && near_f(out[0].x, 10.0f, 1e-6f) && near_f(out[2].z, 1.0f, 1e-6f));
    depth3_end(&d, NULL, NULL);
    CHECK(depth3_mesh_refill(&m, &d, tri, 6) && m.count == 6);
    CHECK(!depth3_mesh_refill(&m, &d, tri, 4) && !depth3_mesh_refill(&m, &d, tri, 9) && m.count == 6);
    CHECK(!depth3_mesh_refill(&m, &d, NULL, 3) && !depth3_mesh_refill(&m, NULL, tri, 3));
    Depth3Mesh bad;
    CHECK(!depth3_mesh_init_room(&bad, &d, 4) && bad.capacity == 0 && !depth3_mesh_init_room(&bad, NULL, 6));
    depth3_mesh_release(&m);
    CHECK(m.capacity == 0 && !depth3_mesh_refill(&m, &d, tri, 3));   /* released: no room left */
}

/* SHARED NUMBERS (Depth3Indices): two rooms drawn through one list of a
 * quad's two triangles; drawn in a collecting pass, each writes the six
 * vertices out in full; a fill that the numbers reach past is refused. */
static void test_mesh_indexed(void)
{
    static Depth3Vertex out[64];
    const Uint16 quad[6] = { 0, 1, 2, 0, 2, 3 };
    const Depth3Vertex corners[4] = { { .x = 0 }, { .x = 1 }, { .x = 1, .z = 1 }, { .z = 1 } };
    Depth3 d;
    depth3_begin_collect(&d, out, 64);
    Depth3Indices ix;
    REQUIRE(depth3_indices_init(&ix, &d, quad, 6));
    CHECK(ix.count == 6 && ix.highest == 3 && ix.buffer == NULL);
    Depth3Mesh a, b;
    CHECK(!depth3_mesh_init_room_indexed(&a, &d, 3, &ix));   /* too small for vertex 3 */
    REQUIRE(depth3_mesh_init_room_indexed(&a, &d, 4, &ix) && depth3_mesh_init_room_indexed(&b, &d, 8, &ix));
    CHECK(a.indices == &ix && a.vertices != NULL);   /* headless: the CPU copy is the mesh */
    CHECK(!depth3_mesh_refill(&a, &d, corners, 3) && depth3_mesh_refill(&a, &d, corners, 4) && depth3_mesh_refill(&b, &d, corners, 4));
    CHECK(near_f(a.centre.x, 0.5f, 1e-6f) && near_f(a.centre.z, 0.5f, 1e-6f));
    CHECK(depth3_begin(&d, NULL));
    const Depth3Instance at = depth3_instance(vec3(0.0f, 2.0f, 0.0f), 0.0f, 1.0f);
    depth3_mesh_draw(&d, &a, &at);
    depth3_mesh_draw(&d, &b, &at);
    CHECK(d.count == 12 && near_f(out[4].x, 1.0f, 1e-6f) && near_f(out[4].z, 1.0f, 1e-6f) && near_f(out[5].y, 2.0f, 1e-6f));
    depth3_end(&d, NULL, NULL);
    const Uint16 odd[4] = { 0, 1, 2, 0 };
    Depth3Indices bad;
    CHECK(!depth3_indices_init(&bad, &d, odd, 4) && bad.indices == NULL);   /* not three a triangle */
    depth3_mesh_release(&a);
    depth3_mesh_release(&b);
    depth3_indices_release(&ix);
    depth3_indices_release(&ix);   /* twice: safe */
    CHECK(ix.indices == NULL && ix.count == 0);
}

/* A game that forgets depth3_mesh_release is caught (render/gpu_ledger.h).
 * Headless there is no GPU, so the GPU side of four meshes is written in
 * the ledger as depth3_mesh_init's wrapper writes it on a device; the game
 * releases three: the leak report finds one, under the meshes' tag. On a
 * device the same check ends a Debug run, a --check, a benchmark or a
 * snapshot run with GPU_LEDGER_EXIT_LEAK (src/main.c). */
static void test_mesh_leak(void)
{
    gpu_ledger_reset();
    static Uint8 buffers[4];   /* stand-ins for four meshes' GPU buffers */
    for (int i = 0; i < 4; i++) CHECK(gpu_ledger_note_create(GPU_KIND_BUFFER, "depth3.mesh", 4096, &buffers[i]));
    for (int i = 0; i < 3; i++) CHECK(gpu_ledger_note_release(GPU_KIND_BUFFER, &buffers[i]));   /* the fourth forgotten */
    CHECK(gpu_ledger_report_leaks() == 1);
    GpuLedgerTag tag = { 0 };
    CHECK(gpu_ledger_tag(0, &tag) && SDL_strcmp(tag.tag, "depth3.mesh") == 0 && tag.live == 1 && tag.bytes == 4096);
    /* Released after all: nothing left. A headless mesh makes no GPU object at all. */
    CHECK(gpu_ledger_note_release(GPU_KIND_BUFFER, &buffers[3]));
    CHECK(gpu_ledger_report_leaks() == 0);
    static Depth3Vertex scratch[64];
    Depth3 collect;
    depth3_begin_collect(&collect, scratch, 64);
    Depth3Mesh m;
    const Depth3Vertex tri[3] = { { .x = 0 }, { .x = 1 }, { .z = 1 } };
    CHECK(depth3_mesh_init(&m, &collect, tri, 3));
    CHECK(gpu_ledger_live_count() == 0);
    depth3_mesh_release(&m);
    gpu_ledger_reset();
}

/* A STEADY FRAME, headless: 100 frames of a collecting pass that draws a
 * mesh, refills another (as a planet's patches are), sends a rectangle of
 * the ground again (as a game digging it does) and draws the ground. Once the pass and its pieces are made, a frame
 * allocates nothing (core/heapcount.h, installed by main below) and makes
 * no GPU object (render/gpu_ledger.h): the rule "no malloc in the game loop"
 * for the depth pass's own code. On a device the benchmark and a soak run
 * check the same (core/bench.h). */
static void test_steady_frame(void)
{
    enum { N = 64, PATCH = 8 };
    static float heights[N * N];
    static float patch[PATCH * PATCH];
    static Depth3Vertex shape[64], out[4096];
    for (int i = 0; i < N * N; i++) heights[i] = wave_height(i % N, i / N);
    Depth3 d;
    depth3_begin_collect(&d, shape, 64);
    CHECK(depth3_begin(&d, NULL));
    const Paint grey = { { 0.5f, 0.5f, 0.5f, 1.0f }, 0.25f };
    shape_box(&d, vec3(0, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3(0.5f, 0.5f, 0.5f), grey);
    depth3_end(&d, NULL, NULL);
    depth3_begin_collect(&d, out, 4096);
    Depth3Mesh m, room;
    Depth3Terrain t;
    REQUIRE(depth3_mesh_init(&m, &d, shape, 36));
    REQUIRE(depth3_mesh_init_room(&room, &d, 36));
    REQUIRE(depth3_terrain_init(&t, &d, N, 0.5f));
    CHECK(depth3_terrain_upload(&t, heights, 0, 0, N, N));
    Depth3TerrainLook look;
    depth3_terrain_look_default(&look);
    gpu_ledger_reset();
    heapcount_frame_end();
    const Sint64 live = heapcount_live();
    Uint32 most = 0;
    for (int frame = 0; frame < 100; frame++) {
        for (int i = 0; i < PATCH * PATCH; i++) patch[i] = 0.01f * (float)(frame + i);
        CHECK(depth3_begin(&d, NULL));
        const Depth3Instance at = depth3_instance(vec3((float)frame * 0.1f, 0.0f, 3.0f), 0.0f, 1.0f);
        depth3_mesh_draw(&d, &m, &at);
        CHECK(depth3_mesh_refill(&room, &d, shape, (Uint32)(3 + 3 * (frame % 12))));
        depth3_mesh_draw(&d, &room, &at);
        (void)depth3_terrain_upload(&t, patch, 20, 20, PATCH, PATCH);
        depth3_terrain_draw(&d, &t, &look);
        depth3_end(&d, NULL, NULL);
        heapcount_frame_end();
        gpu_ledger_frame_end();
        most = SDL_max(most, heapcount_last_frame());
    }
    CHECK(!heapcount_installed() || (most == 0 && heapcount_live() == live));
    CHECK(gpu_ledger_live_count() == 0 && gpu_ledger_report_leaks() == 0);
    depth3_terrain_release(&t);
    depth3_mesh_release(&room);
    depth3_mesh_release(&m);
}

int main(void)
{
    heapcount_install();   /* as src/main.c: before anything allocates (test_steady_frame counts) */
    printf("test_depth3d\n");
    test_camera();
    test_camera_roll();
    test_shadow_lines_up();
    test_shadow_snaps();
    test_shadow_size_limits();
    test_shadow_overhead_sun();
    test_casters_mark();
    test_see_through();
    test_material_code();
    test_detail_state();
    test_look();
    test_frames();
    test_shapes();
    test_veil();
    test_texture_array_helpers();
    test_detail_prepare();
    test_mesh_collect();
    test_terrain();
    test_cull_shapes();
    test_cull_passes();
    test_cull_terrain();
    test_no_gpu();
    test_mesh_refill();
    test_mesh_indexed();
    test_mesh_leak();
    test_steady_frame();
    return test_finish();
}
