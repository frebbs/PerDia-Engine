/* =============================================================================
 * tests/test_depth3d_points.c: point sets in the lit pass (render3d/depth3d_points.h), headless
 *
 * What is pure is checked here, with no GPU (a collecting Depth3 keeps the
 * frame's sets all the same):
 *   - a point's SIZE ON THE SCREEN (the sums the vertex shader does): pixels
 *     a unit covers, the least and the most a point is drawn at, and that a
 *     point drawn larger than it is sends the same light (its dimming is
 *     the ratio of the two areas);
 *   - the uniform block's PACKING: the camera's axes made length 1, the
 *     defaults (scale, size, the pixel limits), no negative brightness;
 *   - the LIST: added in a frame, refused outside one and when full, an
 *     empty set left out, a new frame empty;
 *   - the BUFFERS with no GPU: none made, nothing copied, a release of
 *     nothing safe.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d_points.h"
#include "render3d/depth3d_points_internal.h"

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-4f * SDL_max(1.0f, SDL_fabsf(b));
}

static void test_pixels(void)
{
    /* A 90 degree view: half the picture is one unit wide, one unit ahead. */
    CHECK(near(depth3_points_pixels_per_unit(1920, SDL_PI_F * 0.5f), 960.0f));
    /* Half the angle's tangent, twice the pixels (about). */
    CHECK(depth3_points_pixels_per_unit(1920, SDL_PI_F * 0.25f) > 2.0f * 960.0f);
    float dim = 0.0f;
    /* Between the limits: as it is, its light whole. */
    CHECK(near(depth3_points_shown(10.0f, 1.0f, 100.0f, &dim), 10.0f) && near(dim, 1.0f));
    /* Too small: drawn at the least, dimmed by the areas' ratio, so radius^2 x light is kept. */
    const float shown = depth3_points_shown(0.25f, 1.0f, 100.0f, &dim);
    CHECK(near(shown, 1.0f) && near(dim, 0.0625f));
    CHECK(near(shown * shown * dim, 0.25f * 0.25f));
    /* Too large: drawn at the most, no brighter. */
    CHECK(near(depth3_points_shown(500.0f, 1.0f, 100.0f, &dim), 100.0f) && near(dim, 1.0f));
    /* No size at all: no light; a NULL 'dim' is allowed. */
    CHECK(near(depth3_points_shown(0.0f, 1.0f, 100.0f, &dim), 1.0f) && dim == 0.0f);
    CHECK(near(depth3_points_shown(-3.0f, 1.0f, 100.0f, NULL), 1.0f));
    /* Limits the wrong way round: the least wins. */
    CHECK(near(depth3_points_shown(50.0f, 4.0f, 2.0f, NULL), 4.0f));
}

static void test_pack(void)
{
    Depth3Points set;
    SDL_memset(&set, 0, sizeof set);
    set.count = 10;
    set.brightness = 2.0f;
    const Basis3 view = { vec3(3, 0, 0), vec3(0, 0.5f, 0), vec3(0, 0, 1) };   /* not length 1: made so */
    Depth3PointsUniforms u;
    depth3_points_pack(&set, &view, SDL_PI_F * 0.5f, 1920, 1080, &u);
    CHECK(near(u.right_ppu[0], 1.0f) && near(u.right_ppu[3], 960.0f));
    CHECK(near(u.up_min[1], 1.0f) && near(u.up_min[3], DEPTH3_POINTS_MIN_PIXELS));
    CHECK(near(u.offset_scale[3], 1.0f) && near(u.gain[0], 2.0f) && near(u.gain[1], 1.0f));
    CHECK(near(u.gain[2], DEPTH3_POINTS_MAX_PIXELS));
    set.offset = vec3(1, 2, 3);
    set.scale = 4.0f;
    set.size = 0.5f;
    set.min_pixels = 2.0f;
    set.max_pixels = 1.0f;      /* under the least: the least */
    set.brightness = -1.0f;     /* no negative light */
    depth3_points_pack(&set, &view, SDL_PI_F * 0.5f, 1920, 1080, &u);
    CHECK(near(u.offset_scale[0], 1.0f) && near(u.offset_scale[2], 3.0f) && near(u.offset_scale[3], 4.0f));
    CHECK(near(u.gain[1], 0.5f) && near(u.up_min[3], 2.0f) && near(u.gain[2], 2.0f) && u.gain[0] == 0.0f);
}

static void test_list(void)
{
    enum { ROOM = 64 };
    static Depth3Vertex verts[ROOM];
    static Depth3 d;
    depth3_begin_collect(&d, verts, ROOM);
    Depth3Points set;
    SDL_memset(&set, 0, sizeof set);
    set.count = 100;
    set.brightness = 1.0f;
    CHECK(!depth3_points(&d, &set) && d.points_dropped == 1);   /* outside a frame */
    REQUIRE(depth3_begin(&d, NULL));
    CHECK(d.points_count == 0 && d.points_dropped == 0 && depth3_point_sets(&d) == NULL);
    CHECK(depth3_points(&d, &set));
    Depth3Points empty = set;
    empty.count = 0;
    CHECK(!depth3_points(&d, &empty) && d.points_dropped == 0);   /* no points: left out, not counted */
    for (int i = 1; i < DEPTH3_MAX_POINT_SETS; i++) {
        Depth3Points more = set;
        more.first = (Uint32)i;
        CHECK(depth3_points(&d, &more));
    }
    CHECK(!depth3_points(&d, &set) && d.points_dropped == 1);   /* full */
    CHECK(d.points_count == DEPTH3_MAX_POINT_SETS);
    const Depth3Points *list = depth3_point_sets(&d);
    REQUIRE(list != NULL);
    CHECK(list[0].first == 0 && list[3].first == 3 && list[3].count == 100);
    depth3_end(&d, NULL, NULL);
    REQUIRE(depth3_begin(&d, NULL));
    CHECK(d.points_count == 0 && depth3_point_sets(&d) == NULL);   /* a new frame: empty */
    depth3_end(&d, NULL, NULL);
    /* No GPU: no buffer, no copy, and releasing nothing is safe. */
    const Depth3Point one = { 0, 0, 0, 1, 1, 1, 1, 1 };
    CHECK(depth3_points_buffer_create(&d, 16) == NULL);
    CHECK(!depth3_points_upload(&d, NULL, 1, &one));
    depth3_points_buffer_release(&d, NULL);
    depth3_shutdown(&d);
    CHECK(d.points == NULL);
}

int main(void)
{
    printf("test_depth3d_points\n");
    test_pixels();
    test_pack();
    test_list();
    return test_finish();
}
