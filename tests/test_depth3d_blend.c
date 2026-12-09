/* =============================================================================
 * tests/test_depth3d_blend.c: the lit pass's blended quads (render3d/depth3d_blend.h),
 * headless
 *
 * What is pure is checked here, with no GPU (a collecting Depth3 keeps the
 * frame's quads all the same):
 *   - the ORDER: far to near by the centre's distance, the same distance
 *     in the order added, the same answer every time;
 *   - a quad TURNED for the eye and PACKED as the vertex shader reads it:
 *     a billboard square to the line of sight and level, a beam showing
 *     its face, a pane left as given; the flags, the taper's default;
 *   - the FADE in front of a solid: 0 touching it, 1 a 'soft' away, smooth
 *     and never falling in between, 1 with nothing behind or no softness;
 *   - the list: what the helpers add, what is left out, a new frame's
 *     defaults, the full list refusing and counting;
 *   - shape_veil and shape_streak: dithered polygons by default, one
 *     blended quad each after depth3_set_blend;
 *   - the scene's specular anti-aliasing is on by default;
 *   - a MIRRORED camera (orient3d.h: a right-handed host's) draws its
 *     world as seen: x right, y up, z towards the eye, a turn counter-
 *     clockwise about +z counter-clockwise on the picture; its frustum
 *     agrees with the projection; a billboard's picture is not mirrored.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_WIDTH, GAME_HEIGHT: the picture depth3_project draws on */
#include "render3d/depth3d_blend.h"
#include "render3d/shape3d.h"

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-4f;
}

static Vec3 v3(const float f[3])   /* an array parameter is a pointer: three floats are read through it */
{
    return vec3(f[0], f[1], f[2]);
}

static void test_order(void)
{
    /* Five quads along +z; the eye at the origin. Indices 1 and 3 share a distance. */
    Depth3BlendQuad q[5];
    SDL_memset(q, 0, sizeof q);   /* sizeof q: the whole array (it is an array here, not a pointer) */
    const float z[5] = { 4.0f, 9.0f, 1.0f, 9.0f, 6.0f };
    for (int i = 0; i < 5; i++) q[i].centre = vec3(0.0f, 0.0f, z[i]);
    Depth3BlendKey keys[5];
    const Vec3 eye = vec3(0.0f, 0.0f, 0.0f);
    depth3_blend_order(q, 5, eye, keys);
    const Uint32 want[5] = { 1, 3, 4, 0, 2 };   /* 9 (added first), 9, 6, 4, 1 */
    for (int i = 0; i < 5; i++) CHECK(keys[i].index == want[i]);
    for (int i = 0; i + 1 < 5; i++) CHECK(keys[i].distance2 >= keys[i + 1].distance2);
    CHECK(near(keys[0].distance2, 81.0f));
    /* From the other side the order turns round; the tie keeps the list's order. */
    depth3_blend_order(q, 5, vec3(0.0f, 0.0f, 10.0f), keys);
    const Uint32 back[5] = { 2, 0, 4, 1, 3 };   /* 9, 6, 4, then the two at 1 */
    for (int i = 0; i < 5; i++) CHECK(keys[i].index == back[i]);
    /* Many: every index once, never a nearer one before a farther one. */
    enum { MANY = 300 };
    static Depth3BlendQuad many[MANY];
    static Depth3BlendKey order[MANY];
    static bool seen[MANY];
    for (int i = 0; i < MANY; i++) many[i].centre = vec3((float)((i * 37) % 17), (float)((i * 11) % 5), (float)((i * 53) % 29));
    depth3_blend_order(many, MANY, vec3(3.0f, 1.0f, -2.0f), order);
    for (int i = 0; i < MANY; i++) {
        REQUIRE(order[i].index < MANY);
        CHECK(!seen[order[i].index]);
        seen[order[i].index] = true;
        if (i > 0) {
            CHECK(order[i - 1].distance2 >= order[i].distance2);
            if (order[i - 1].distance2 == order[i].distance2) CHECK(order[i - 1].index < order[i].index);
        }
    }
}

static void test_instance(void)
{
    const Basis3 view = basis3_identity();   /* looking north (+z), x to the right, y up */
    const Vec3 eye = vec3(0.0f, 1.0f, 0.0f);
    Depth3BlendInstance in;

    /* A billboard straight ahead: u level to the right, v up, at the lengths given. */
    Depth3BlendQuad q = { .centre = vec3(0.0f, 1.0f, 5.0f), .u = vec3(0.0f, 0.0f, 2.0f), .v = vec3(3.0f, 0.0f, 0.0f),
                          .color = { 0.1f, 0.2f, 0.3f, 0.4f }, .mode = DEPTH3_BLEND_ALPHA, .profile = DEPTH3_BLEND_PUFF,
                          .facing = DEPTH3_BLEND_FACE_EYE, .seed = 7.0f, .param = 0.5f, .soft = 0.25f, .glow = 0.6f };
    depth3_blend_instance(&q, eye, &view, &in);
    CHECK(near(in.u[0], 2.0f) && near(in.u[1], 0.0f) && near(in.u[2], 0.0f));
    CHECK(near(in.v[0], 0.0f) && near(in.v[1], 3.0f) && near(in.v[2], 0.0f));
    CHECK(in.centre[2] == 5.0f && in.soft == 0.25f && in.seed == 7.0f && in.param == 0.5f && in.glow == 0.6f);
    CHECK(in.color[0] == 0.1f && in.color[3] == 0.4f);
    CHECK(in.profile == (float)DEPTH3_BLEND_PUFF);
    CHECK(in.flags == 4.0f);          /* alpha, no lamps, fades near the eye */
    CHECK(in.taper == 1.0f);          /* 0 counts as 1 */
    /* Off to the side and above: still square to the line of sight, u level. */
    q.centre = vec3(4.0f, 3.0f, 4.0f);
    depth3_blend_instance(&q, eye, &view, &in);
    const Vec3 sight = vec3_sub(q.centre, eye);
    CHECK(near(vec3_dot(v3(in.u), sight), 0.0f) && near(vec3_dot(v3(in.v), sight), 0.0f));
    CHECK(near(vec3_dot(v3(in.u), v3(in.v)), 0.0f) && near(in.u[1], 0.0f) && in.v[1] > 0.0f);
    CHECK(near(vec3_length(v3(in.u)), 2.0f) && near(vec3_length(v3(in.v)), 3.0f));
    /* Turned a quarter: u goes where v was. */
    q.centre = vec3(0.0f, 1.0f, 5.0f);
    q.turn = SDL_PI_F * 0.5f;
    depth3_blend_instance(&q, eye, &view, &in);
    CHECK(near(in.u[1], 2.0f) && near(in.v[0], -3.0f));
    /* The eye on the centre: the camera's own axes, nothing not a number. */
    q.turn = 0.0f;
    q.centre = eye;
    depth3_blend_instance(&q, eye, &view, &in);
    CHECK(near(in.u[0], 2.0f) && near(in.v[1], 3.0f));

    /* A beam along x, seen from the south: u kept, v up or down at its own length. */
    Depth3BlendQuad beam = { .centre = vec3(0.0f, 1.0f, 5.0f), .u = vec3(2.0f, 0.0f, 0.0f), .v = vec3(0.3f, 0.0f, 0.0f),
                             .color = { 1, 1, 1, 1 }, .mode = DEPTH3_BLEND_ADD, .profile = DEPTH3_BLEND_BEAM,
                             .facing = DEPTH3_BLEND_ROUND_U, .taper = 4.0f, .lamps = true };
    depth3_blend_instance(&beam, eye, &view, &in);
    CHECK(near(in.u[0], 2.0f) && near(in.u[1], 0.0f) && near(in.u[2], 0.0f));
    CHECK(near(SDL_fabsf(in.v[1]), 0.3f) && near(in.v[0], 0.0f) && near(in.v[2], 0.0f));
    CHECK(in.taper == 4.0f);
    CHECK(in.flags == 7.0f);          /* added + lamps + near fade */
    /* Seen exactly end on: still a v of the right length, square to u. */
    beam.u = vec3(0.0f, 0.0f, 2.0f);
    depth3_blend_instance(&beam, eye, &view, &in);
    CHECK(near(vec3_length(v3(in.v)), 0.3f) && near(vec3_dot(v3(in.v), v3(in.u)), 0.0f));

    /* A pane: as given, and it does not fade near the eye. */
    const Depth3BlendQuad pane = { .centre = vec3(1.0f, 1.0f, 2.0f), .u = vec3(0.0f, 0.0f, 1.5f), .v = vec3(0.0f, 1.0f, 0.0f),
                                   .color = { 1, 1, 1, 0.3f }, .mode = DEPTH3_BLEND_ALPHA, .profile = DEPTH3_BLEND_FLAT,
                                   .facing = DEPTH3_BLEND_FIXED, .soft = -1.0f };
    depth3_blend_instance(&pane, eye, &view, &in);
    CHECK(in.u[2] == 1.5f && in.v[1] == 1.0f && in.flags == 0.0f && in.soft == 0.0f);
}

/* THE MIRRORED CAMERA. A right-handed world (x right, y up, z towards the
 * viewer) seen from +z through basis3_mirrored of the engine's camera facing
 * -z: a point at +x is right of the middle, one at +y above it, one at +z
 * nearer (a smaller depth means farther: depth is near / distance). A point
 * going counter-clockwise round +z (x towards y) goes counter-clockwise on
 * the picture too (the picture's y runs DOWN, so the signed area of its
 * path, worked with y turned up, is positive). The frustum from the matrix
 * keeps what is on the picture, and a billboard's u is the picture's right. */
/* Within a hundredth of a pixel (a picture's places are hundreds of units:
 * near()'s 1e-4 is below a float's rounding there). */
static bool near_px(float a, float b)
{
    return SDL_fabsf(a - b) < 0.01f;
}

static void test_mirrored_view(void)
{
    const Basis3 facing_south = basis3_from_yaw_pitch_roll(SDL_PI_F, 0.0f, 0.0f);
    Depth3Scene s;
    depth3_scene_default(&s);
    s.eye = vec3(0.0f, 0.0f, 10.0f);
    s.view = basis3_mirrored(&facing_south);
    const float mid_x = (float)GAME_WIDTH * 0.5f, mid_y = (float)GAME_HEIGHT * 0.5f;
    Vec2 at;
    float d_mid = 0.0f, d_near = 0.0f;
    CHECK(depth3_project(&s, vec3(0.0f, 0.0f, 0.0f), &at, &d_mid) && near_px(at.x, mid_x) && near_px(at.y, mid_y));
    CHECK(depth3_project(&s, vec3(1.0f, 0.0f, 0.0f), &at, NULL) && at.x > mid_x + 10.0f && near_px(at.y, mid_y));
    CHECK(depth3_project(&s, vec3(0.0f, 1.0f, 0.0f), &at, NULL) && near_px(at.x, mid_x) && at.y < mid_y - 10.0f);
    CHECK(depth3_project(&s, vec3(0.0f, 0.0f, 1.0f), &at, &d_near) && d_near > d_mid);   /* +z: nearer the eye */
    float area = 0.0f;
    Vec2 last = { 0 };
    for (int i = 0; i <= 16; i++) {
        const float a = (float)i * SDL_PI_F / 8.0f;
        CHECK(depth3_project(&s, vec3(SDL_cosf(a), SDL_sinf(a), 0.0f), &at, NULL));
        if (i > 0) area += (last.x - mid_x) * (mid_y - at.y) - (at.x - mid_x) * (mid_y - last.y);
        last = at;
    }
    CHECK(area > 0.0f);   /* counter-clockwise on the picture */
    float m[16];
    depth3_view_projection(&s, (float)GAME_WIDTH / (float)GAME_HEIGHT, m);
    Depth3Frustum f;
    depth3_frustum_from_matrix(m, true, &f);
    CHECK(depth3_sphere_visible(&f, vec3(0.0f, 0.0f, 0.0f), 0.1f) && !depth3_sphere_visible(&f, vec3(0.0f, 0.0f, 20.0f), 0.1f));
    CHECK(depth3_sphere_visible(&f, vec3(5.0f, 0.0f, 0.0f), 0.1f) && !depth3_sphere_visible(&f, vec3(40.0f, 0.0f, 0.0f), 0.1f));
    CHECK(depth3_sphere_visible(&f, vec3(-5.0f, 0.0f, 0.0f), 0.1f) && !depth3_sphere_visible(&f, vec3(-40.0f, 0.0f, 0.0f), 0.1f));
    /* A billboard ahead: u to the picture's right (+x here), v up; turned a quarter, u goes up. */
    Depth3BlendQuad q = { .centre = vec3(0.0f, 0.0f, 0.0f), .u = vec3(0.0f, 0.0f, 2.0f), .v = vec3(3.0f, 0.0f, 0.0f),
                          .color = { 1, 1, 1, 1 }, .mode = DEPTH3_BLEND_ALPHA, .facing = DEPTH3_BLEND_FACE_EYE };
    Depth3BlendInstance in;
    depth3_blend_instance(&q, s.eye, &s.view, &in);
    CHECK(near(in.u[0], 2.0f) && near(in.u[1], 0.0f) && near(in.v[1], 3.0f));
    q.turn = SDL_PI_F * 0.5f;
    depth3_blend_instance(&q, s.eye, &s.view, &in);
    CHECK(near(in.u[1], 2.0f) && near(in.v[0], -3.0f));   /* as through the engine's own camera (test_instance) */
    /* The eye on the centre: the camera's own right and up. */
    q.turn = 0.0f;
    depth3_blend_instance(&q, q.centre, &s.view, &in);
    CHECK(near(in.u[0], 2.0f) && near(in.v[1], 3.0f));
}

static void test_fade(void)
{
    const float near_plane = 0.05f;
    /* A solid 10 m ahead (depth = near / ahead); the pixel in front of it. */
    const float wall = near_plane / 10.0f;
    CHECK(depth3_blend_fade(wall, wall, near_plane, 0.5f) == 0.0f);                          /* touching it */
    CHECK(depth3_blend_fade(wall, near_plane / 10.5f, near_plane, 0.5f) == 0.0f);            /* behind it */
    CHECK(near(depth3_blend_fade(wall, near_plane / 9.75f, near_plane, 0.5f), 0.5f));        /* half way: smoothstep(0.5) */
    CHECK(near(depth3_blend_fade(wall, near_plane / 9.5f, near_plane, 0.5f), 1.0f));         /* a 'soft' in front */
    CHECK(depth3_blend_fade(wall, near_plane / 2.0f, near_plane, 0.5f) == 1.0f);             /* far in front */
    CHECK(depth3_blend_fade(0.0f, near_plane / 500.0f, near_plane, 0.5f) == 1.0f);           /* nothing behind */
    CHECK(depth3_blend_fade(wall, wall, near_plane, 0.0f) == 1.0f);                          /* no softness: a hard cut */
    float last = 0.0f;
    for (int i = 0; i <= 50; i++) {   /* from the wall to a metre in front: never falling */
        const float k = depth3_blend_fade(wall, near_plane / (10.0f - (float)i * 0.02f), near_plane, 0.5f);
        CHECK(k >= last - 1e-5f && k >= 0.0f && k <= 1.0f);
        last = k;
    }
}

static void test_list(void)
{
    static Depth3Vertex buffer[256];
    Depth3 d;
    depth3_begin_collect(&d, buffer, 256);
    /* Outside a frame: refused and counted. */
    const Depth3BlendQuad one = { .centre = vec3(0, 0, 3), .u = vec3(1, 0, 0), .v = vec3(0, 1, 0), .color = { 1, 1, 1, 1 },
                                  .mode = DEPTH3_BLEND_ADD };
    CHECK(!depth3_blend_quad(&d, &one) && d.blend_dropped == 1);
    CHECK(depth3_begin(&d, NULL));
    CHECK(d.blend_count == 0 && d.blend_dropped == 0 && d.blend_mode == DEPTH3_BLEND_NONE && !d.blend_lamps);
    CHECK(d.blend_soft > 0.0f && depth3_blend_quads(&d) == NULL);
    /* Nothing to see: left out, not an error. */
    Depth3BlendQuad none = one;
    none.mode = DEPTH3_BLEND_NONE;
    CHECK(depth3_blend_quad(&d, &none));
    none = one;
    none.color.a = 0.0f;
    CHECK(depth3_blend_quad(&d, &none));
    none = one;
    none.v = vec3(0, 0, 0);
    CHECK(depth3_blend_quad(&d, &none));
    CHECK(d.blend_count == 0);
    /* The helpers: one quad each, with the state's softness and lamps. */
    depth3_blend_set_soft(&d, 0.8f);
    depth3_blend_set_lamps(&d, true);
    depth3_blend_puff(&d, vec3(0, 1, 4), 0.5f, (Color){ 0.4f, 0.4f, 0.4f, 0.6f }, 3.0f);
    depth3_blend_glow(&d, vec3(0, 1, 4), 0.2f, (Color){ 2, 1, 0, 1 });
    depth3_blend_flame(&d, vec3(1, 0, 4), 0.25f, 1.0f, (Color){ 3, 1, 0, 1 }, 1.0f);
    depth3_blend_beam(&d, vec3(0, 3, 4), vec3(0, 0, 4), 0.05f, 0.5f, (Color){ 1, 1, 1, 0.2f }, 0.5f);
    depth3_blend_flash(&d, vec3(0, 1, 1), 0.3f, (Color){ 5, 4, 1, 1 }, 2.0f);
    depth3_blend_ring(&d, vec3(0, 0.1f, 4), vec3(0, 1, 0), 2.0f, 0.2f, (Color){ 1, 1, 1, 1 });
    depth3_blend_pane(&d, vec3(2, 1, 4), vec3(0, 0, 1), vec3(0, 1, 0), (Color){ 0.6f, 0.8f, 0.9f, 0.25f });
    CHECK(d.blend_count == 7 && d.count == 0);   /* no vertex of the opaque pass */
    const Depth3BlendQuad *q = depth3_blend_quads(&d);
    REQUIRE(q != NULL);
    CHECK(q[0].mode == DEPTH3_BLEND_ALPHA && q[0].profile == DEPTH3_BLEND_PUFF && q[0].soft == 0.8f && q[0].lamps);
    CHECK(q[0].facing == DEPTH3_BLEND_FACE_EYE && near(vec3_length(q[0].u), 0.5f));
    CHECK(q[1].mode == DEPTH3_BLEND_ADD && q[1].profile == DEPTH3_BLEND_GLOW);
    CHECK(q[2].profile == DEPTH3_BLEND_FLAME && near(q[2].centre.y, 0.5f) && near(q[2].u.y, 0.5f) && q[2].facing == DEPTH3_BLEND_ROUND_U);
    CHECK(q[3].profile == DEPTH3_BLEND_BEAM && near(q[3].taper, 10.0f) && near(q[3].centre.y, 1.5f) && near(q[3].u.y, -1.5f));
    CHECK(q[4].profile == DEPTH3_BLEND_FLASH && q[5].profile == DEPTH3_BLEND_RING && q[5].facing == DEPTH3_BLEND_FIXED);
    CHECK(near(vec3_dot(q[5].u, vec3(0, 1, 0)), 0.0f) && near(vec3_dot(q[5].u, q[5].v), 0.0f) && near(vec3_length(q[5].v), 2.0f));
    CHECK(q[6].profile == DEPTH3_BLEND_FLAT && q[6].soft == 0.0f && q[6].mode == DEPTH3_BLEND_ALPHA);
    depth3_end(&d, NULL, NULL);
    CHECK(d.blend_count == 7);   /* still readable after the frame */
    /* A new frame: empty, the state back. */
    CHECK(depth3_begin(&d, NULL));
    CHECK(d.blend_count == 0 && !d.blend_lamps && d.blend_soft != 0.8f);
    /* The full list refuses and counts. */
    for (int i = 0; i < DEPTH3_BLEND_MAX_QUADS + 5; i++) (void)depth3_blend_quad(&d, &one);
    CHECK(d.blend_count == DEPTH3_BLEND_MAX_QUADS && d.blend_dropped == 5);
    depth3_end(&d, NULL, NULL);
    depth3_shutdown(&d);   /* frees the list */
    CHECK(d.blend == NULL);
}

static void test_shapes(void)
{
    static Depth3Vertex buffer[512];
    Depth3 d;
    depth3_begin_collect(&d, buffer, 512);
    CHECK(depth3_begin(&d, NULL));
    const Vec3 eye = vec3(0, 1, 0), right = vec3(1, 0, 0), up = vec3(0, 1, 0);
    const Paint smoke = { { 0.4f, 0.4f, 0.4f, 1.0f }, 0.0f }, fire = { { 1.0f, 0.5f, 0.1f, 1.0f }, 3.0f };
    /* By default: dithered triangles, no quad. */
    shape_veil(&d, vec3(0, 1, 5), eye, right, up, 0.5f, 8, 0.0f, 0.4f, smoke);
    shape_streak(&d, vec3(0, 1, 5), vec3(1, 1, 5), 0.1f, 0.1f, eye, fire);
    const Uint32 dithered = d.count;
    CHECK(dithered > 0 && d.blend_count == 0);
    /* Blended: one quad each, no triangle. */
    depth3_set_blend(&d, DEPTH3_BLEND_ALPHA);
    shape_veil(&d, vec3(0, 1, 5), eye, right, up, 0.5f, 8, 0.0f, 0.4f, smoke);
    depth3_set_blend(&d, DEPTH3_BLEND_ADD);
    shape_veil(&d, vec3(0, 1, 5), eye, right, up, 0.5f, 8, 0.0f, 0.4f, fire);
    shape_streak(&d, vec3(0, 1, 5), vec3(1, 1, 5), 0.1f, 0.3f, eye, fire);
    CHECK(d.count == dithered && d.blend_count == 3);
    const Depth3BlendQuad *q = depth3_blend_quads(&d);
    REQUIRE(q != NULL);
    CHECK(q[0].mode == DEPTH3_BLEND_ALPHA && q[0].profile == DEPTH3_BLEND_PUFF && near(q[0].color.a, 0.6f));
    CHECK(q[1].mode == DEPTH3_BLEND_ADD && q[1].profile == DEPTH3_BLEND_GLOW && near(q[1].color.a, 0.6f * 3.0f));
    CHECK(q[2].profile == DEPTH3_BLEND_BEAM && near(q[2].taper, 3.0f) && near(q[2].color.a, 3.0f));
    /* Back to the dither. */
    depth3_set_blend(&d, DEPTH3_BLEND_NONE);
    shape_veil(&d, vec3(0, 1, 5), eye, right, up, 0.5f, 8, 0.0f, 0.4f, smoke);
    CHECK(d.count > dithered && d.blend_count == 3);
    depth3_end(&d, NULL, NULL);
    depth3_shutdown(&d);
}

static void test_scene_default(void)
{
    Depth3Scene s;
    depth3_scene_default(&s);
    CHECK(s.specular_aa == 1.0f);
}

int main(void)
{
    printf("test_depth3d_blend\n");
    test_order();
    test_instance();
    test_mirrored_view();
    test_fade();
    test_list();
    test_shapes();
    test_scene_default();
    return test_finish();
}
