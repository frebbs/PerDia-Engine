/* =============================================================================
 * tests/test_depth3d_volume.c: volumes in the lit pass (render3d/depth3d_volume.h), headless
 *
 * What is pure is checked here, with no GPU (a collecting Depth3 keeps the
 * frame's volumes all the same):
 *   - the RAY through a box (depth3_volume_hit, the sums the shader does):
 *     straight through, from inside, missing it, behind the eye, along a
 *     face's plane, through a turned box, a direction of any length;
 *   - the uniform block's PACKING: the axes made length 1, the half sizes,
 *     the steps' defaults and limits, one step the diagonal over them, no
 *     negative brightness or density;
 *   - HALF FLOATS: exact values, rounding, the limits, NaN;
 *   - the UPLOAD'S arithmetic: bytes in 64 bits, slices a slab;
 *   - the LIST: added in a frame, refused outside one and when full, a
 *     box with no size left out, a new frame empty, the order far to near.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/gpu_staging.h"
#include "render3d/depth3d_volume.h"
#include "render3d/depth3d_volume_internal.h"

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-4f;
}

/* A box at 'centre', the world's axes, half sizes 'half'. */
static Depth3Volume box(Vec3 centre, Vec3 half)
{
    Depth3Volume v;
    SDL_memset(&v, 0, sizeof v);
    v.centre = centre;
    v.axes = (Basis3){ vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1) };
    v.half = half;
    return v;
}

static void test_hit(void)
{
    const Depth3Volume v = box(vec3(0, 0, 10), vec3(1, 2, 3));
    float t0, t1;
    /* Straight along z: in at z 7, out at z 13. */
    CHECK(depth3_volume_hit(&v, vec3(0, 0, 0), vec3(0, 0, 1), &t0, &t1));
    CHECK(near(t0, 7.0f) && near(t1, 13.0f));
    /* The same with a direction twice as long: t in lengths of it. */
    CHECK(depth3_volume_hit(&v, vec3(0, 0, 0), vec3(0, 0, 2), &t0, &t1));
    CHECK(near(t0, 3.5f) && near(t1, 6.5f));
    /* From inside: it starts at the eye. */
    CHECK(depth3_volume_hit(&v, vec3(0.5f, 1.0f, 10.0f), vec3(1, 0, 0), &t0, &t1));
    CHECK(near(t0, 0.0f) && near(t1, 0.5f));
    /* Behind the eye: missed. Beside it: missed. */
    CHECK(!depth3_volume_hit(&v, vec3(0, 0, 20), vec3(0, 0, 1), &t0, &t1));
    CHECK(t0 == 0.0f && t1 == 0.0f);
    CHECK(!depth3_volume_hit(&v, vec3(5, 0, 0), vec3(0, 0, 1), &t0, &t1));
    /* Parallel to x, inside the x slab and outside: in, and out. */
    CHECK(depth3_volume_hit(&v, vec3(0.5f, 0, 0), vec3(0, 0, 1), &t0, &t1));
    CHECK(!depth3_volume_hit(&v, vec3(1.5f, 0, 0), vec3(0, 0, 1), &t0, &t1));
    /* Diagonal through a corner region: x and z both bound it. */
    CHECK(depth3_volume_hit(&v, vec3(-3, 0, 7), vec3(1, 0, 1), &t0, &t1));
    CHECK(near(t0, 2.0f) && near(t1, 4.0f));   /* x reaches -1 at t 2 (z 9), leaves x = 1 at t 4 (z 11) */
    /* No direction: nothing. */
    CHECK(!depth3_volume_hit(&v, vec3(0, 0, 10), vec3(0, 0, 0), &t0, &t1));
    /* A box turned a quarter about y: its right is the world's -z, its
     * forward the world's +x. Half 1 along right (z), 3 along forward (x). */
    Depth3Volume turned = box(vec3(0, 0, 10), vec3(1, 2, 3));
    turned.axes = (Basis3){ vec3(0, 0, -1), vec3(0, 1, 0), vec3(1, 0, 0) };
    CHECK(depth3_volume_hit(&turned, vec3(0, 0, 0), vec3(0, 0, 1), &t0, &t1));
    CHECK(near(t0, 9.0f) && near(t1, 11.0f));
    CHECK(depth3_volume_hit(&turned, vec3(-10, 0, 10), vec3(1, 0, 0), &t0, &t1));
    CHECK(near(t0, 7.0f) && near(t1, 13.0f));
    /* Axes not of length 1 are made so: the same answer. */
    turned.axes = (Basis3){ vec3(0, 0, -5), vec3(0, 0.5f, 0), vec3(2, 0, 0) };
    CHECK(depth3_volume_hit(&turned, vec3(0, 0, 0), vec3(0, 0, 1), &t0, &t1));
    CHECK(near(t0, 9.0f) && near(t1, 11.0f));
}

static void test_pack(void)
{
    Depth3Volume v = box(vec3(1, 2, 3), vec3(2, 3, 6));
    v.axes = (Basis3){ vec3(2, 0, 0), vec3(0, 0, 0), vec3(0, 0, -4) };   /* a zero axis: the world's own */
    v.brightness = 2.5f;
    v.density = 0.75f;
    Depth3VolumeUniforms u;
    depth3_volume_pack(&v, &u);
    CHECK(u.centre[0] == 1.0f && u.centre[1] == 2.0f && u.centre[2] == 3.0f && u.centre[3] == 0.0f);
    CHECK(near(u.axis_x[0], 1.0f) && near(u.axis_x[3], 2.0f));
    CHECK(near(u.axis_y[1], 1.0f) && near(u.axis_y[3], 3.0f));
    CHECK(near(u.axis_z[2], -1.0f) && near(u.axis_z[3], 6.0f));
    CHECK(u.march[0] == 2.5f && u.march[1] == 0.75f);
    /* The diagonal is 2 x sqrt(4 + 9 + 36) = 14, in the default steps. */
    CHECK(near(u.march[2], 14.0f / (float)DEPTH3_VOLUME_STEPS_DEFAULT));
    CHECK(u.march[3] == (float)(DEPTH3_VOLUME_STEPS_DEFAULT + 1));
    /* Steps kept within their limits; brightness and density never negative. */
    v.steps = 3;
    v.brightness = -1.0f;
    v.density = -2.0f;
    depth3_volume_pack(&v, &u);
    CHECK(u.march[3] == (float)(DEPTH3_VOLUME_STEPS_MIN + 1) && u.march[0] == 0.0f && u.march[1] == 0.0f);
    v.steps = 100000;
    depth3_volume_pack(&v, &u);
    CHECK(u.march[3] == (float)(DEPTH3_VOLUME_STEPS_MAX + 1) && near(u.march[2], 14.0f / (float)DEPTH3_VOLUME_STEPS_MAX));
    v.steps = 64;
    depth3_volume_pack(&v, &u);
    CHECK(near(u.march[2], 14.0f / 64.0f));
}

static void test_half(void)
{
    CHECK(depth3_volume_half(0.0f) == 0x0000);
    CHECK(depth3_volume_half(-0.0f) == 0x8000);
    CHECK(depth3_volume_half(1.0f) == 0x3C00);
    CHECK(depth3_volume_half(-2.0f) == 0xC000);
    CHECK(depth3_volume_half(0.5f) == 0x3800);
    CHECK(depth3_volume_half(65504.0f) == 0x7BFF);
    CHECK(depth3_volume_half(1e9f) == 0x7BFF);          /* kept at the largest */
    CHECK(depth3_volume_half(-1e9f) == 0xFBFF);
    CHECK(depth3_volume_half(SDL_sqrtf(-1.0f)) == 0);   /* NaN */
    CHECK(depth3_volume_half(1.0f / 3.0f) == 0x3555);   /* rounded to the nearest */
    CHECK(depth3_volume_half(6.103515625e-05f) == 0x0400);   /* 2^-14: the smallest normal */
    CHECK(depth3_volume_half(5.9604645e-08f) == 0x0001);     /* 2^-24: the smallest subnormal */
    CHECK(depth3_volume_half(1e-10f) == 0x0000);
    /* A tie rounds to even: 1 + 2^-11 lies halfway between 1 and 1 + 2^-10. */
    CHECK(depth3_volume_half(1.0f + 1.0f / 2048.0f) == 0x3C00);
    CHECK(depth3_volume_half(1.0f + 3.0f / 2048.0f) == 0x3C02);
    /* 2047.5 rounds up past the mantissa into the next exponent: 2048. */
    CHECK(depth3_volume_half(2047.9f) == 0x6800);
}

static void test_upload_sizes(void)
{
    CHECK(depth3_volume_bytes(64, 64, 64) == 64u * 64u * 64u * 8u);
    CHECK(depth3_volume_bytes(2048, 2048, 2048) == (Uint64)2048 * 2048 * 2048 * 8);   /* 64 GB: no overflow */
    /* 96 x 96 slices are 73728 bytes: 14 fit in a megabyte. */
    CHECK(depth3_volume_slab(96, 96, 96) == GPU_STAGING_KEEP_MAX / (96 * 96 * 8));
    CHECK(depth3_volume_slab(96, 96, 96) == 14);
    CHECK(depth3_volume_slab(16, 16, 4) == 4);          /* all of a small one in one slab */
    CHECK(depth3_volume_slab(1024, 1024, 8) == 1);      /* a slice bigger than the kept buffer: one a slab */
    CHECK(depth3_volume_slab(0, 16, 16) == 0 && depth3_volume_slab(16, 16, 0) == 0);
    /* The slabs cover every slice once. */
    const Uint32 depth = 96, slab = depth3_volume_slab(96, 96, depth);
    Uint32 covered = 0, slabs = 0;
    for (Uint32 z = 0; z < depth; z += slab, slabs++) covered += SDL_min(slab, depth - z);
    CHECK(covered == depth && slabs == 7);
}

static void test_list(void)
{
    enum { ROOM = 64 };
    static Depth3Vertex verts[ROOM];
    Depth3 d;
    depth3_begin_collect(&d, verts, ROOM);
    Depth3Volume v = box(vec3(0, 0, 5), vec3(1, 1, 1));
    CHECK(!depth3_volume(&d, &v) && d.volume_dropped == 1);   /* outside a frame */
    REQUIRE(depth3_begin(&d, NULL));
    CHECK(d.volume_count == 0 && d.volume_dropped == 0 && depth3_volumes(&d) == NULL);
    CHECK(depth3_volume(&d, &v));
    v.half.y = 0.0f;
    CHECK(!depth3_volume(&d, &v) && d.volume_dropped == 0);   /* no size: left out, not counted */
    for (int i = 1; i < DEPTH3_MAX_VOLUMES; i++) {
        Depth3Volume w = box(vec3(0, 0, 5.0f + (float)i * 2.0f), vec3(1, 1, 1));
        CHECK(depth3_volume(&d, &w));
    }
    Depth3Volume extra = box(vec3(0, 0, 1), vec3(1, 1, 1));
    CHECK(!depth3_volume(&d, &extra) && d.volume_dropped == 1);   /* full */
    CHECK(d.volume_count == DEPTH3_MAX_VOLUMES);
    const Depth3Volume *list = depth3_volumes(&d);
    REQUIRE(list != NULL);
    CHECK(near(list[0].centre.z, 5.0f) && near(list[1].centre.z, 7.0f));
    /* Far to near from the origin: the last added first. */
    Depth3BlendKey keys[DEPTH3_MAX_VOLUMES];
    depth3_volume_order(&d, vec3(0, 0, 0), keys);
    for (Uint32 i = 0; i < DEPTH3_MAX_VOLUMES; i++) CHECK(keys[i].index == DEPTH3_MAX_VOLUMES - 1 - i);
    depth3_end(&d, NULL, NULL);
    REQUIRE(depth3_begin(&d, NULL));
    CHECK(d.volume_count == 0 && depth3_volumes(&d) == NULL);   /* a new frame: empty */
    depth3_end(&d, NULL, NULL);
    depth3_shutdown(&d);
    CHECK(d.volume == NULL);
}

/* A SURFACE's numbers in the block: none by default (a haze); the level as
 * given when above 0, a negative one or a NaN none; shine and gloss within 0..1. */
static void test_pack_surface(void)
{
    Depth3Volume v;
    SDL_memset(&v, 0, sizeof v);
    v.half = vec3(1.0f, 1.0f, 1.0f);
    Depth3VolumeUniforms u;
    depth3_volume_pack(&v, &u);
    CHECK(u.surface[0] == 0.0f && u.surface[1] == 0.0f && u.surface[2] == 0.0f);
    v.surface = 0.25f;
    v.surface_shine = 0.5f;
    v.surface_gloss = 3.0f;
    depth3_volume_pack(&v, &u);
    CHECK(u.surface[0] == 0.25f && u.surface[1] == 0.5f && u.surface[2] == 1.0f);
    v.surface = -1.0f;
    v.surface_shine = -2.0f;
    depth3_volume_pack(&v, &u);
    CHECK(u.surface[0] == 0.0f && u.surface[1] == 0.0f);
    v.surface = SDL_sqrtf(-1.0f);   /* a NaN */
    depth3_volume_pack(&v, &u);
    CHECK(u.surface[0] == 0.0f);
    CHECK(u.surface_light[0] == 0.0f && u.surface_light[1] == 0.0f);   /* filled at the draw, from the scene */
}

int main(void)
{
    printf("test_depth3d_volume\n");
    test_hit();
    test_pack();
    test_pack_surface();
    test_half();
    test_upload_sizes();
    test_list();
    return test_finish();
}
