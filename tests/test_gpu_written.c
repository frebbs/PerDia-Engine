/* =============================================================================
 * tests/test_gpu_written.c: meshes and instances WRITTEN ON THE GPU
 * (render3d/depth3d_mesh.h: depth3_mesh_init_gpu_written,
 * depth3_mesh_draw_gpu), with no window
 *
 * What can be checked without a GPU: a GPU-written mesh is made with its
 * count and sphere at once, marked, and never refilled; the instance a
 * compute shader writes is laid out as the pass's own (depth3_gpu_instance
 * packs a Depth3Instance and its look into the five rows the shader reads);
 * a frame keeps its runs in order with their spheres, their shadow flag
 * (before or after depth3_end_casters), refuses what it cannot take (no
 * copies, an empty mesh, outside a frame, past DEPTH3_MAX_GPU_RUNS) and
 * counts the refusals, and starts empty again. How the runs look is the
 * GPU WRITTEN lab's to show (labs/game/lab_gpu_written.c).
 * ============================================================================= */

#include "test_common.h"

#include <stddef.h>   /* offsetof */
#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"

enum { SIDE = 9, CELLS = SIDE - 1 };   /* a heightfield grid of 9 x 9 vertices */

/* The grid's triangles as vertex numbers into 'out' (room for CELLS^2 * 6); returns how many. */
static Uint32 grid_indices(Uint16 *out)
{
    Uint32 n = 0;
    for (int j = 0; j < CELLS; j++) {
        for (int i = 0; i < CELLS; i++) {
            const Uint16 a = (Uint16)(i + SIDE * j), b = (Uint16)(a + 1), c = (Uint16)(a + SIDE), e = (Uint16)(c + 1);
            out[n++] = a; out[n++] = c; out[n++] = b;
            out[n++] = b; out[n++] = c; out[n++] = e;
        }
    }
    return n;
}

/* A GPU-written mesh headless: its count and sphere at once, marked, never refilled, zeroed by a release. */
static void test_mesh(void)
{
    static Uint16 numbers[CELLS * CELLS * 6];
    static Depth3Vertex out[4096];
    const Uint32 n = grid_indices(numbers);
    Depth3 d;
    depth3_begin_collect(&d, out, 4096);
    Depth3Indices ix;
    CHECK(depth3_indices_init(&ix, &d, numbers, n));
    Depth3Mesh m;
    CHECK(depth3_mesh_init_gpu_written(&m, &d, SIDE * SIDE, &ix, vec3(0.0f, 0.5f, 0.0f), 3.0f));
    CHECK(m.gpu_written && m.count == SIDE * SIDE && m.capacity == SIDE * SIDE && m.indices == &ix);
    CHECK(m.radius == 3.0f && m.centre.y == 0.5f);
    CHECK(m.vertices != NULL);   /* headless: its CPU copy (zeroed: nothing written it) */
    static Depth3Vertex some[SIDE * SIDE];
    CHECK(!depth3_mesh_refill(&m, &d, some, SIDE * SIDE));   /* a shader writes it, not the CPU */
    depth3_mesh_release(&m);
    CHECK(!m.gpu_written && m.count == 0);
    /* No numbers, no room too small, no sphere: refused, zeroed. */
    CHECK(!depth3_mesh_init_gpu_written(&m, &d, SIDE * SIDE, NULL, vec3(0, 0, 0), 1.0f) && m.count == 0);
    CHECK(!depth3_mesh_init_gpu_written(&m, &d, 10, &ix, vec3(0, 0, 0), 1.0f) && m.count == 0);
    CHECK(!depth3_mesh_init_gpu_written(&m, &d, SIDE * SIDE, &ix, vec3(0, 0, 0), 0.0f) && m.count == 0);
    depth3_indices_release(&ix);
}

/* The five rows a shader writes for a copy: the place and glow, each axis with a tint, the glow colour and see-through. */
static void test_layout(void)
{
    CHECK(sizeof(Depth3GpuInstance) == 80);
    CHECK(offsetof(Depth3GpuInstance, x) == 16 && offsetof(Depth3GpuInstance, glow_rgb) == 64);
    Depth3Instance in = depth3_instance(vec3(1.0f, 2.0f, 3.0f), 0.0f, 2.0f);
    in.tint = (Color){ 0.25f, 0.5f, 0.75f, 1.0f };
    in.glow = 0.4f;
    const Depth3GpuInstance a = depth3_gpu_instance(&in, NULL);
    CHECK(a.pos[0] == 1.0f && a.pos[1] == 2.0f && a.pos[2] == 3.0f && a.glow == 0.4f);
    CHECK(a.x[0] == 2.0f && a.y[1] == 2.0f && a.z[2] == 2.0f);
    CHECK(a.tint_r == 0.25f && a.tint_g == 0.5f && a.tint_b == 0.75f);
    CHECK(a.glow_rgb[0] == 0.0f && a.see_through == 0.0f);
    const Depth3InstanceLook look = { .glow_color = { 1.0f, 0.5f, 0.0f, 1.0f }, .see_through = 0.3f };
    const Depth3GpuInstance b = depth3_gpu_instance(&in, &look);
    CHECK(b.glow_rgb[0] == 1.0f && b.glow_rgb[1] == 0.5f && b.see_through == 0.3f);
}

/* A frame's runs: kept in order with their numbers, casting until depth3_end_casters, refusals counted. */
static void test_runs(void)
{
    static Uint16 numbers[CELLS * CELLS * 6];
    static Depth3Vertex out[4096];
    const Uint32 n = grid_indices(numbers);
    Depth3 d;
    depth3_begin_collect(&d, out, 4096);
    Depth3Indices ix;
    CHECK(depth3_indices_init(&ix, &d, numbers, n));
    Depth3Mesh m, empty;
    CHECK(depth3_mesh_init_gpu_written(&m, &d, SIDE * SIDE, &ix, vec3(0, 0, 0), 2.0f));
    CHECK(depth3_mesh_init_room(&empty, &d, 36));   /* a room not filled: no vertices */
    /* Outside a frame: refused. */
    CHECK(!depth3_mesh_draw_gpu(&d, &m, NULL, 0, 100, vec3(0, 0, 0), 1.0f));
    CHECK(depth3_begin(&d, NULL));
    CHECK(d.gpu_run_count == 0 && d.instances_dropped == 0);
    CHECK(depth3_mesh_draw_gpu(&d, &m, NULL, 0, 100000, vec3(1.0f, 0.0f, 0.0f), 5.0f));
    CHECK(!depth3_mesh_draw_gpu(&d, &m, NULL, 0, 0, vec3(0, 0, 0), 1.0f));       /* no copies */
    CHECK(!depth3_mesh_draw_gpu(&d, &empty, NULL, 0, 10, vec3(0, 0, 0), 1.0f));  /* no vertices */
    depth3_end_casters(&d);
    CHECK(depth3_mesh_draw_gpu(&d, &m, NULL, 100000, 50, vec3(0, 0, 0), 1.0f));
    CHECK(d.gpu_run_count == 2 && d.instances_dropped == 2);
    CHECK(d.gpu_runs[0].mesh == &m && d.gpu_runs[0].count == 100000 && d.gpu_runs[0].first == 0);
    CHECK(d.gpu_runs[0].casts && d.gpu_runs[0].radius == 5.0f && d.gpu_runs[0].centre.x == 1.0f);
    CHECK(!d.gpu_runs[1].casts && d.gpu_runs[1].first == 100000);
    CHECK(d.count == 0);   /* a run writes no vertices, even on a collecting pass */
    for (int i = 2; i < DEPTH3_MAX_GPU_RUNS; i++) CHECK(depth3_mesh_draw_gpu(&d, &m, NULL, 0, 1, vec3(0, 0, 0), 1.0f));
    CHECK(!depth3_mesh_draw_gpu(&d, &m, NULL, 0, 1, vec3(0, 0, 0), 1.0f));   /* the list is full */
    CHECK(d.gpu_run_count == DEPTH3_MAX_GPU_RUNS && d.instances_dropped == 3);
    depth3_end(&d, NULL, NULL);
    /* The next frame starts with none. */
    CHECK(depth3_begin(&d, NULL));
    CHECK(d.gpu_run_count == 0 && d.instances_dropped == 0);
    depth3_end(&d, NULL, NULL);
    /* With no GPU there is no buffer to make or fill. */
    CHECK(depth3_instances_buffer_create(&d, 10) == NULL);
    depth3_instances_buffer_release(&d, NULL);
    depth3_mesh_release(&m);
    depth3_mesh_release(&empty);
    depth3_indices_release(&ix);
}

int main(void)
{
    printf("test_gpu_written\n");
    test_mesh();
    test_layout();
    test_runs();
    return test_finish();
}
