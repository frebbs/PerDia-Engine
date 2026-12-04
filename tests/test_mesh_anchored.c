/* =============================================================================
 * tests/test_mesh_anchored.c: meshes whose patterns are anchored to them
 * (depth3_mesh_set_anchored, render3d/depth3d_mesh.h), with no window
 *
 * What can be checked without a GPU: the flag is off as a mesh is made, the
 * setter sets and clears it, a refill keeps it and a release clears it; a
 * collecting pass counts the anchored copies it writes (instances_anchored,
 * zeroed by each depth3_begin); and an anchored and a plain mesh drawn in one
 * frame are both written, moved exactly as depth3_instance_vertex moves them
 * (anchoring changes where the SHADER places patterns, never a vertex). How
 * the patterns look is the ANCHORED lab's to show (labs/game/lab_anchored.c).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/shape3d.h"

enum { BOX = 36 };   /* six faces of two triangles */

/* A box of 36 vertices round the origin into 'shape', through a collecting pass. */
static void make_box(Depth3Vertex *shape)
{
    Depth3 d;
    depth3_begin_collect(&d, shape, BOX);
    CHECK(depth3_begin(&d, NULL));
    const Paint grey = { { 0.5f, 0.5f, 0.5f, 1.0f }, 0.0f };
    shape_box(&d, vec3(0, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3(1.0f, 0.5f, 2.0f), grey);
    depth3_end(&d, NULL, NULL);
    CHECK(d.count == BOX);
}

/* Off as made; the setter sets and clears it; a refill keeps it; a release zeroes it. */
static void test_flag(void)
{
    static Depth3Vertex shape[BOX], out[BOX];
    make_box(shape);
    Depth3 d;
    depth3_begin_collect(&d, out, BOX);
    Depth3Mesh m;
    CHECK(depth3_mesh_init(&m, &d, shape, BOX));
    CHECK(!m.anchored);
    depth3_mesh_set_anchored(&m, true);
    CHECK(m.anchored);
    CHECK(depth3_mesh_refill(&m, &d, shape, BOX) && m.anchored);
    depth3_mesh_set_anchored(&m, false);
    CHECK(!m.anchored);
    depth3_mesh_set_anchored(&m, true);
    depth3_mesh_release(&m);
    CHECK(!m.anchored && m.count == 0);
    /* A room starts plain too. */
    CHECK(depth3_mesh_init_room(&m, &d, BOX) && !m.anchored);
    depth3_mesh_release(&m);
}

/* An anchored and a plain mesh in one frame: both written, moved alike, and
 * the anchored copies counted; the next frame starts the count again. */
static void test_collect_both(void)
{
    static Depth3Vertex shape[BOX];
    static Depth3Vertex out[BOX * 4];
    make_box(shape);
    Depth3 d;
    depth3_begin_collect(&d, out, BOX * 4);
    Depth3Mesh plain, anchored;
    CHECK(depth3_mesh_init(&plain, &d, shape, BOX));
    CHECK(depth3_mesh_init(&anchored, &d, shape, BOX));
    depth3_mesh_set_anchored(&anchored, true);

    CHECK(depth3_begin(&d, NULL));
    CHECK(d.instances_anchored == 0);
    const Depth3Instance at = depth3_instance(vec3(5.0f, 1.0f, -3.0f), 0.7f, 1.5f);
    depth3_mesh_draw(&d, &plain, &at);
    depth3_mesh_draw(&d, &anchored, &at);
    depth3_mesh_draw(&d, &anchored, &at);
    CHECK(d.count == BOX * 3 && d.instances_dropped == 0 && d.dropped == 0);
    CHECK(d.instances_anchored == 2);   /* the two anchored copies, not the plain one */
    /* Every copy moved exactly as the CPU's transform says: the flag moves no vertex. */
    bool same = true;
    for (Uint32 i = 0; i < BOX; i++) {
        const Depth3Vertex want = depth3_instance_vertex(&at, &shape[i]);
        for (Uint32 k = 0; k < 3; k++) same = same && SDL_memcmp(&out[k * BOX + i], &want, sizeof want) == 0;
    }
    CHECK(same);
    /* A copy that does not fit is dropped, and not counted as drawn. */
    depth3_mesh_draw(&d, &anchored, &at);
    depth3_mesh_draw(&d, &anchored, &at);   /* the fifth: no room */
    CHECK(d.instances_anchored == 3 && d.dropped == BOX);
    depth3_end(&d, NULL, NULL);
    CHECK(!plain.anchored && anchored.anchored);   /* drawing changes neither */

    /* The next frame counts again from 0. */
    CHECK(depth3_begin(&d, NULL));
    CHECK(d.instances_anchored == 0);
    depth3_mesh_draw(&d, &plain, &at);
    CHECK(d.instances_anchored == 0 && d.count == BOX);
    depth3_end(&d, NULL, NULL);
    depth3_mesh_release(&plain);
    depth3_mesh_release(&anchored);
}

int main(void)
{
    printf("test_mesh_anchored\n");
    test_flag();
    test_collect_both();
    return test_finish();
}
