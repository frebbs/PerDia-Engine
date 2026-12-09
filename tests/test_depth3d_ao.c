/* =============================================================================
 * tests/test_depth3d_ao.c: AMBIENT OCCLUSION's numbers (render3d/depth3d_ao_internal.h), headless
 *
 * The occlusion itself is two shaders, seen in the lab (AMBIENT OCCLUSION);
 * what can be checked with no GPU is what the C side decides:
 *   - a scene has none unless a game asks, and the LOW preset turns it off;
 *   - the strength and the radius are kept where the shader can work with
 *     them (a NaN or a negative number is "none" and "the default");
 *   - the disc's reach on the screen follows radius / (2 tan x distance);
 *   - a pass with no GPU is asked for nothing: the frame runs as without it.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/host_settings.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_ao_internal.h"

static void test_scene(void)
{
    Depth3Scene s;
    depth3_scene_default(&s);
    CHECK(s.ambient_occlusion == 0.0f);
    CHECK(s.ambient_occlusion_radius == 0.5f);
    CHECK(depth3_ao_strength(&s) == 0.0f);
    s.ambient_occlusion = 1.0f;
    depth3_scene_quality(&s, HOST_QUALITY_HIGH);
    CHECK(s.ambient_occlusion == 1.0f);
    depth3_scene_quality(&s, HOST_QUALITY_LOW);
    CHECK(s.ambient_occlusion == 0.0f);
}

static void test_ranges(void)
{
    Depth3Scene s;
    depth3_scene_default(&s);
    s.ambient_occlusion = 0.7f;
    CHECK(depth3_ao_strength(&s) == 0.7f);
    s.ambient_occlusion = 50.0f;
    CHECK(depth3_ao_strength(&s) == DEPTH3_AO_STRENGTH_MAX);
    s.ambient_occlusion = -1.0f;
    CHECK(depth3_ao_strength(&s) == 0.0f);
    s.ambient_occlusion = SDL_sqrtf(-1.0f);   /* a NaN */
    CHECK(depth3_ao_strength(&s) == 0.0f);
    s.ambient_occlusion_radius = 2.0f;
    CHECK(depth3_ao_radius(&s) == 2.0f);
    s.ambient_occlusion_radius = 0.0f;
    CHECK(depth3_ao_radius(&s) == 0.5f);
    s.ambient_occlusion_radius = SDL_sqrtf(-1.0f);
    CHECK(depth3_ao_radius(&s) == 0.5f);
    s.ambient_occlusion_radius = 1e-9f;
    CHECK(depth3_ao_radius(&s) == DEPTH3_AO_RADIUS_MIN);
}

/* A disc of 1 m, 1 m ahead, in a view 90 degrees across (tan 45 = 1): the
 * picture is 2 m wide there, so the disc's radius is half its width. Twice
 * as far, or twice as wide a view, half that. */
static void test_reach(void)
{
    CHECK(SDL_fabsf(depth3_ao_reach(1.0f, 1.0f, 1.0f) - 0.5f) < 1e-6f);
    CHECK(SDL_fabsf(depth3_ao_reach(1.0f, 2.0f, 1.0f) - 0.25f) < 1e-6f);
    CHECK(SDL_fabsf(depth3_ao_reach(1.0f, 1.0f, 2.0f) - 0.25f) < 1e-6f);
    CHECK(SDL_fabsf(depth3_ao_reach(0.5f, 10.0f, 1.0f) - 0.025f) < 1e-6f);
    CHECK(depth3_ao_reach(1.0f, 0.0f, 0.0f) > 0.0f);   /* no division by zero: a large, finite number */
}

/* A collecting pass (no GPU) with a scene that asks: nothing is made, the frame ends as usual. */
static void test_no_gpu(void)
{
    static Depth3Vertex buffer[16];
    static const Vec3 TRI[3] = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
    Depth3 d;
    depth3_begin_collect(&d, buffer, 16);
    CHECK(depth3_begin(&d, NULL));
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), (Color){ 1, 1, 1, 1 }, 0.0f, DEPTH3_PATTERN_PLAIN);
    Depth3Scene s;
    depth3_scene_default(&s);
    s.ambient_occlusion = 1.0f;
    Depth3Ao ao;
    SDL_memset(&ao, 0, sizeof ao);
    CHECK(!depth3_ao_prepare(&d, &ao, &s));
    CHECK(!ao.on && ao.pipeline == NULL && ao.map == NULL);
    depth3_end(&d, NULL, &s);
}

int main(void)
{
    printf("test_depth3d_ao\n");
    test_scene();
    test_ranges();
    test_reach();
    test_no_gpu();
    return test_finish();
}
