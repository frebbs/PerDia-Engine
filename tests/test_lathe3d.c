/* =============================================================================
 * tests/test_lathe3d.c: lathes, sweeps and window rows (render3d/lathe3d.h),
 * with no window and no GPU
 *
 * Every shape is drawn into a COLLECTING pass (depth3_begin_collect: the
 * triangles land in an array here, no GPU), then checked:
 *   - the triangle counts the functions return match what landed, for a
 *     closed and an open profile, for ends on the axis (the caps of a
 *     lathed solid) and for a swept beam with its two end caps;
 *   - the faces' normals have length 1 and point out of the solid;
 *   - the bounds of the result are those of the numbers given;
 *   - bad arguments draw nothing;
 *   - the same arguments give the same vertices, bit for bit, and the same
 *     seed the same lit windows.
 * g_buf is 'static': DEPTH3_MAX_VERTICES vertices of 48 bytes each are far
 * too big for the stack.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/lathe3d.h"

static Depth3Vertex g_buf[DEPTH3_MAX_VERTICES];
static Depth3Vertex g_again[DEPTH3_MAX_VERTICES];
static const Paint GREY = { { 0.5f, 0.5f, 0.5f, 1.0f }, 0.0f };

/* A collecting pass over 'buf' (room for DEPTH3_MAX_VERTICES), begun. */
static void collect(Depth3 *d, Depth3Vertex *buf)
{
    depth3_begin_collect(d, buf, DEPTH3_MAX_VERTICES);
    (void)depth3_begin(d, NULL);
}

/* Every vertex's normal has length 1. */
static bool normals_unit(const Depth3Vertex *buf, Uint32 count)
{
    for (Uint32 i = 0; i < count; i++) {
        const float len = SDL_sqrtf(buf[i].nx * buf[i].nx + buf[i].ny * buf[i].ny + buf[i].nz * buf[i].nz);
        if (SDL_fabsf(len - 1.0f) > 1e-3f) return false;
    }
    return true;
}

/* A ring of square section (r 10..12, y -1..1) walked with the solid on the
 * right: every face's normal points away from the middle of the section
 * (r 11, y 0), so out of the solid. Closed, four edges a step; the same
 * profile open, three (the inner wall is left out). */
static void test_lathe_ring(void)
{
    enum { STEPS = 16 };
    Depth3 d;
    collect(&d, g_buf);
    const Lathe3Point ring[4] = { { 10, 1 }, { 12, 1 }, { 12, -1 }, { 10, -1 } };
    const int tris = lathe3_draw(&d, ring, 4, true, STEPS, GREY, 0.0f);
    depth3_end(&d, NULL, NULL);
    CHECK(tris == 4 * STEPS * 2 && d.count == (Uint32)tris * 3 && d.dropped == 0 && normals_unit(g_buf, d.count));
    bool outward = true;
    float r_min = 1e9f, r_max = 0.0f, y_min = 1e9f, y_max = -1e9f;
    for (Uint32 i = 0; i < d.count; i++) {
        const Depth3Vertex *v = &g_buf[i];
        const float r = SDL_sqrtf(v->x * v->x + v->z * v->z);
        /* From the section's middle to the vertex, in (r, y): the normal
         * goes the same way. */
        const Vec3 radial = vec3(v->x / r, 0.0f, v->z / r);
        const Vec3 from_mid = vec3_add(vec3_scale(radial, r - 11.0f), vec3(0.0f, v->y, 0.0f));
        outward = outward && vec3_dot(from_mid, vec3(v->nx, v->ny, v->nz)) > 0.0f;
        r_min = SDL_min(r_min, r); r_max = SDL_max(r_max, r);
        y_min = SDL_min(y_min, v->y); y_max = SDL_max(y_max, v->y);
    }
    CHECK(outward);
    /* The bounds: the profile's own, round the whole circle. */
    CHECK(SDL_fabsf(r_min - 10.0f) < 1e-3f && SDL_fabsf(r_max - 12.0f) < 1e-3f);
    CHECK(y_min == -1.0f && y_max == 1.0f);

    collect(&d, g_buf);
    CHECK(lathe3_draw(&d, ring, 4, false, STEPS, GREY, 0.0f) == 3 * STEPS * 2);
    depth3_end(&d, NULL, NULL);
    CHECK(d.count == 3 * STEPS * 2 * 3);
}

/* Ends on the axis: a cone from its tip has one triangle a step; a
 * cylinder with a cap at each end (profile points on the axis) has one a
 * step in each cap and two in its wall. Closing that profile adds an edge
 * along the axis, which has no area and draws nothing. */
static void test_lathe_caps(void)
{
    enum { STEPS = 12 };
    Depth3 d;
    collect(&d, g_buf);
    const Lathe3Point cone[2] = { { 0, 5 }, { 3, 0 } };
    CHECK(lathe3_draw(&d, cone, 2, false, STEPS, GREY, 0.0f) == STEPS);
    depth3_end(&d, NULL, NULL);
    float top = -1e9f;
    for (Uint32 i = 0; i < d.count; i++) top = SDL_max(top, g_buf[i].y);
    CHECK(d.count == STEPS * 3 && top == 5.0f && normals_unit(g_buf, d.count));

    const Lathe3Point can[4] = { { 0, 2 }, { 4, 2 }, { 4, -2 }, { 0, -2 } };
    collect(&d, g_buf);
    const int open = lathe3_draw(&d, can, 4, false, STEPS, GREY, 0.0f);
    const int closed = lathe3_draw(&d, can, 4, true, STEPS, GREY, 0.0f);
    depth3_end(&d, NULL, NULL);
    CHECK(open == STEPS + 2 * STEPS + STEPS && closed == open);
    CHECK(d.count == (Uint32)(open + closed) * 3 && normals_unit(g_buf, d.count));
    /* The caps' normals: straight up on the top one, straight down below. */
    bool caps = true;
    for (Uint32 i = 0; i < (Uint32)open * 3; i++) {
        const Depth3Vertex *v = &g_buf[i];
        if (SDL_fabsf(v->ny) > 0.5f) caps = caps && SDL_fabsf(v->ny) > 0.999f && v->ny * v->y > 0.0f;
    }
    CHECK(caps);
}

/* Bad arguments draw nothing and return 0. */
static void test_refused(void)
{
    Depth3 d;
    collect(&d, g_buf);
    const Lathe3Point cone[2] = { { 0, 5 }, { 3, 0 } };
    const Vec3 path[2] = { vec3(0, 0, 0), vec3(0, 0, 1) };
    const float half[2] = { 1, 1 };
    CHECK(lathe3_draw(&d, cone, 1, false, 12, GREY, 0.0f) == 0);
    CHECK(lathe3_draw(&d, cone, 2, false, 2, GREY, 0.0f) == 0);
    CHECK(lathe3_draw(&d, NULL, 2, false, 12, GREY, 0.0f) == 0);
    CHECK(sweep3_draw(&d, path, half, half, 1, vec3(0, 1, 0), GREY, 0.0f) == 0);
    CHECK(sweep3_draw(&d, NULL, half, half, 2, vec3(0, 1, 0), GREY, 0.0f) == 0);
    CHECK(window3_row_draw(&d, NULL) == 0);
    depth3_end(&d, NULL, NULL);
    CHECK(d.count == 0);
}

/* A beam along +z, tapering: four sides two triangles a step, two caps;
 * its side normals point away from the path, the caps along it; its
 * bounds are the half sizes given, its length the path's. */
static void test_sweep(void)
{
    Depth3 d;
    collect(&d, g_buf);
    const Vec3 path[3] = { vec3(0, 0, 0), vec3(0, 0, 5), vec3(0, 0, 10) };
    const float hw[3] = { 2, 2, 1 }, hh[3] = { 1, 1, 0.5f };
    const int tris = sweep3_draw(&d, path, hw, hh, 3, vec3(0, 1, 0), GREY, 0.0f);
    depth3_end(&d, NULL, NULL);
    CHECK(tris == 2 * 4 * 2 + 2 * 2 && d.count == (Uint32)tris * 3 && normals_unit(g_buf, d.count));
    bool outward = true;
    Vec3 lo = vec3(1e9f, 1e9f, 1e9f), hi = vec3(-1e9f, -1e9f, -1e9f);
    for (Uint32 i = 0; i < d.count; i++) {
        const Depth3Vertex *v = &g_buf[i];
        const Vec3 n = vec3(v->nx, v->ny, v->nz);
        const bool cap = SDL_fabsf(n.z) > 0.99f;
        /* A side's normal points from the path out to its vertex; a cap's
         * along the path, away from the beam's middle. */
        outward = outward && (cap ? n.z * (v->z - 5.0f) > 0.0f : vec3_dot(n, vec3(v->x, v->y, 0.0f)) > 0.0f);
        lo = vec3(SDL_min(lo.x, v->x), SDL_min(lo.y, v->y), SDL_min(lo.z, v->z));
        hi = vec3(SDL_max(hi.x, v->x), SDL_max(hi.y, v->y), SDL_max(hi.z, v->z));
        /* At the far end the beam is the smaller section. */
        if (v->z > 9.999f) outward = outward && SDL_fabsf(v->x) <= 1.0001f && SDL_fabsf(v->y) <= 0.5001f;
    }
    CHECK(outward);
    CHECK(SDL_fabsf(lo.x + 2.0f) < 1e-4f && SDL_fabsf(hi.x - 2.0f) < 1e-4f);
    CHECK(SDL_fabsf(lo.y + 1.0f) < 1e-4f && SDL_fabsf(hi.y - 1.0f) < 1e-4f);
    CHECK(SDL_fabsf(lo.z) < 1e-4f && SDL_fabsf(hi.z - 10.0f) < 1e-4f);

    /* A longer, curved path: the count grows by eight a step. */
    Vec3 arc[9];
    float aw[9], ah[9];
    for (int i = 0; i < 9; i++) {
        const float a = 0.2f * (float)i;
        arc[i] = vec3(10.0f * SDL_sinf(a), 0.0f, 10.0f * SDL_cosf(a));
        aw[i] = 1.0f - 0.05f * (float)i;
        ah[i] = 0.5f;
    }
    collect(&d, g_buf);
    CHECK(sweep3_draw(&d, arc, aw, ah, 9, vec3(0, 1, 0), GREY, 0.0f) == 8 * 8 + 4);
    depth3_end(&d, NULL, NULL);
    CHECK(normals_unit(g_buf, d.count));
}

/* A row of windows: two triangles each, standing off the wall, and the
 * share of lit ones near what was asked; the same seed, the same windows. */
static void test_windows(void)
{
    Depth3 d;
    collect(&d, g_buf);
    const Window3Row row = { .r = 100.0f, .y = 5.0f, .stand_off = 0.5f, .count = 400, .half_w = 1.0f, .half_h = 0.5f,
                             .lit_share = 0.6f, .lit = { 1, 1, 1, 1 }, .dark = { 0, 0, 0, 1 }, .glow = 2.0f, .seed = 7 };
    CHECK(window3_row_draw(&d, &row) == 800);
    depth3_end(&d, NULL, NULL);
    int lit = 0;
    bool off_wall = true;
    for (Uint32 i = 0; i < d.count; i += 6) {
        lit += g_buf[i].emissive > 0.0f ? 1 : 0;
        off_wall = off_wall && SDL_sqrtf(g_buf[i].x * g_buf[i].x + g_buf[i].z * g_buf[i].z) > 100.0f;
    }
    CHECK(lit > 200 && lit < 280 && off_wall && normals_unit(g_buf, d.count));
}

/* The same arguments, the same vertices: every shape drawn twice into two
 * arrays compares equal byte for byte (a Depth3Vertex is twelve floats, no
 * padding, so its bytes are its values). */
static void test_deterministic(void)
{
    const Lathe3Point dome[5] = { { 0, 6 }, { 3, 5.2f }, { 5, 3 }, { 6, 0 }, { 0, 0 } };
    const Vec3 path[3] = { vec3(0, 0, 0), vec3(1, 4, 0), vec3(0, 8, 1) };
    const float hw[3] = { 1, 0.8f, 0.5f }, hh[3] = { 0.5f, 0.4f, 0.3f };
    const Window3Row row = { .r = 6.0f, .y = 1.0f, .stand_off = 0.05f, .count = 24, .half_w = 0.3f, .half_h = 0.2f,
                             .lit_share = 0.5f, .lit = { 1, 0.8f, 0.5f, 1 }, .dark = { 0, 0, 0, 1 }, .glow = 2.0f, .seed = 3 };
    Depth3Vertex *bufs[2] = { g_buf, g_again };
    Uint32 counts[2];
    for (int k = 0; k < 2; k++) {
        Depth3 d;
        collect(&d, bufs[k]);
        (void)lathe3_draw(&d, dome, 5, false, 40, GREY, 0.0f);
        (void)sweep3_draw(&d, path, hw, hh, 3, vec3(1, 0, 0), GREY, 0.0f);
        (void)window3_row_draw(&d, &row);
        depth3_end(&d, NULL, NULL);
        counts[k] = d.count;
    }
    CHECK(counts[0] > 0 && counts[0] == counts[1]);
    CHECK(same_bytes(g_buf, g_again, counts[0] * sizeof(Depth3Vertex)));
}

int main(void)
{
    printf("test_lathe3d\n");
    test_lathe_ring();
    test_lathe_caps();
    test_refused();
    test_sweep();
    test_windows();
    test_deterministic();
    return test_finish();
}
