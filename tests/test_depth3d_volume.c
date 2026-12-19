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
 *     box with no size left out, a new frame empty, the order far to near;
 *   - the OPTICS (render3d/depth3d_volume_optics.c, the law the shaders
 *     mirror) against closed forms: Henyey-Greenstein's phase function
 *     integrates to 1 over the sphere with mean cosine g; Beer-Lambert's
 *     transmittance through even stuff (exact in any number of steps) and
 *     through stuff growing as x^2 (converging as the step squared); a
 *     glow's light; a lit medium's single scattering of the sun along a
 *     slanted ray, against its integral in closed form; a lamp's inverse
 *     square; the colour ramp; the new rows of the block.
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

/* ---- The optics ------------------------------------------------------------------- */

/* Henyey-Greenstein: 2 PI times the integral over mu = cos theta from -1 to
 * 1 is 1 (energy kept), and of mu p is g (its mean cosine), by Simpson's rule. */
static void test_phase(void)
{
    const float gs[5] = { -0.7f, 0.0f, 0.3f, 0.6f, 0.85f };
    for (int k = 0; k < 5; k++) {
        const int n = 4000;   /* even */
        double sum = 0.0, mean = 0.0;
        for (int i = 0; i <= n; i++) {
            const double mu = -1.0 + 2.0 * (double)i / n;
            const double w = (i == 0 || i == n) ? 1.0 : (i % 2 == 1 ? 4.0 : 2.0);
            const double p = depth3_volume_phase((float)mu, gs[k]);
            sum += w * p;
            mean += w * mu * p;
        }
        sum *= 2.0 * SDL_PI_D * (2.0 / n) / 3.0;
        mean *= 2.0 * SDL_PI_D * (2.0 / n) / 3.0;
        CHECK(SDL_fabs(sum - 1.0) < 2e-3);
        CHECK(SDL_fabs(mean - gs[k]) < 2e-3);
    }
    CHECK(near(depth3_volume_phase(0.3f, 0.0f), 1.0f / (4.0f * SDL_PI_F)));   /* the same every way */
    CHECK(depth3_volume_phase(1.0f, 0.6f) > depth3_volume_phase(-1.0f, 0.6f));   /* g > 0: forward */
    CHECK(depth3_volume_phase(1.0f, 5.0f) == depth3_volume_phase(1.0f, 0.95f));  /* g kept within 0.95 */
}

/* Texels for the reference march: even stuff, or stuff growing as x^2 along the box's x. */
typedef struct Stuff {
    float sigma;     /* the extinction (a) at the middle, or the x^2 law's factor */
    float rgb[3];    /* glow or albedo */
    bool  square;    /* sigma x (cube x)^2 instead of even */
} Stuff;

static void stuff_texel(Vec3 cube, void *user, float out[4])
{
    const Stuff *s = user;   /* a void pointer back to the caller's type */
    out[0] = s->rgb[0];
    out[1] = s->rgb[1];
    out[2] = s->rgb[2];
    out[3] = s->square ? s->sigma * cube.x * cube.x : s->sigma;
}

/* Beer-Lambert: through even stuff T = exp(-sigma L) to float precision in
 * any number of steps; through sigma = k x^2 (x the cube's, -1..1 over a
 * box 10 long) T = exp(-k 10 / 3), the midpoint rule's error falling about
 * fourfold when the steps double. */
static void test_transmittance(void)
{
    Depth3Volume v = box(vec3(0, 0, 0), vec3(5, 1, 1));
    v.density = 1.0f;
    v.brightness = 1.0f;
    const Depth3VolumeSky sky = { vec3(0, 1, 0), { 0, 0, 0, 1 }, { 0, 0, 0, 1 } };
    Stuff even = { 0.3f, { 0, 0, 0 }, false };
    for (int steps = 8; steps <= 64; steps *= 2) {
        v.steps = steps;
        const Depth3VolumeSeen seen = depth3_volume_reference(&v, stuff_texel, &even, &sky, vec3(-8, 0, 0), vec3(1, 0, 0), 0.5f);
        CHECK(SDL_fabsf(seen.through - SDL_expf(-0.3f * 10.0f)) < 1e-5f);
    }
    Stuff square = { 0.6f, { 0, 0, 0 }, true };
    const double exact = SDL_exp(-0.6 * 10.0 / 3.0);
    double err[2] = { 0.0, 0.0 };
    for (int k = 0; k < 2; k++) {
        v.steps = 64 << k;
        const Depth3VolumeSeen seen = depth3_volume_reference(&v, stuff_texel, &square, &sky, vec3(-8, 0, 0), vec3(1, 0, 0), 0.5f);
        err[k] = SDL_fabs(seen.through - exact);
    }
    CHECK(err[0] / exact < 5e-3 && err[1] < err[0] * 0.4 + 1e-6);   /* small, and about a quarter with half the step */
    /* The light texture's sums: from the middle to the +x side (5 world units) through even stuff. */
    v.steps = 0;
    CHECK(SDL_fabsf(depth3_volume_light_through(&v, stuff_texel, &even, vec3(0, 0, 0), vec3(0.2f, 0, 0), 1e30f, 7)
                    - SDL_expf(-0.3f * 5.0f)) < 1e-5f);
    CHECK(SDL_fabsf(depth3_volume_light_through(&v, stuff_texel, &even, vec3(0, 0, 0), vec3(0.2f, 0, 0), 2.0f, 7)
                    - SDL_expf(-0.3f * 2.0f)) < 1e-5f);   /* a lamp 2 away: stops there */
}

/* A glow of even stuff, length L: light = J (1 - exp(-sigma L)) / sigma. */
static void test_glow(void)
{
    Depth3Volume v = box(vec3(0, 0, 0), vec3(5, 1, 1));
    v.density = 1.0f;
    v.brightness = 2.0f;
    v.steps = 16;
    const Depth3VolumeSky sky = { vec3(0, 1, 0), { 0, 0, 0, 1 }, { 0, 0, 0, 1 } };
    Stuff s = { 0.25f, { 0.5f, 1.0f, 0.0f }, false };
    const Depth3VolumeSeen seen = depth3_volume_reference(&v, stuff_texel, &s, &sky, vec3(-8, 0, 0), vec3(1, 0, 0), 0.5f);
    const float expect = 2.0f * (1.0f - SDL_expf(-2.5f)) / 0.25f;
    CHECK(SDL_fabsf(seen.light.y - expect) < 1e-4f * expect);
    CHECK(SDL_fabsf(seen.light.x - 0.5f * expect) < 1e-4f * expect && seen.light.z == 0.0f);
}

/* SINGLE SCATTERING of the sun in even stuff, in closed form. The box is
 * 10 x 2 x 2; the sun straight up (irradiance PI x sun); the ray climbs
 * slowly along x. At a distance t along it the sunlight has crossed
 * a - b t of stuff (a the way up to the top from the entry, b = dir.y), so
 *     L = sigma_s p(cos) PI E exp(-sigma a) (1 - exp(-sigma (1 - b) D)) / (sigma (1 - b))
 * for the length D in the box. */
static void test_single_scattering(void)
{
    Depth3Volume v = box(vec3(0, 0, 0), vec3(5, 1, 1));
    v.kind = DEPTH3_VOLUME_MEDIUM;
    v.density = 1.0f;
    v.brightness = 1.0f;
    v.sun = 1.0f;
    v.phase_g = 0.5f;
    const Depth3VolumeSky sky = { vec3(0, 3, 0), { 1.0f, 0.8f, 0.5f, 1 }, { 0, 0, 0, 1 } };
    Stuff s = { 0.4f, { 0.9f, 0.9f, 0.9f }, false };
    const Vec3 eye = vec3(-7, -0.7f, 0);
    const Vec3 dir = vec3_normalise(vec3(1.0f, 0.1f, 0.0f), vec3(1, 0, 0));
    float t0 = 0.0f, t1 = 0.0f;
    CHECK(depth3_volume_hit(&v, eye, dir, &t0, &t1));
    const double sigma = 0.4, albedo = 0.9, b = dir.y, len = t1 - t0;
    const double a = 1.0 - (eye.y + dir.y * t0);   /* the way up to the top at the entry */
    const double p = depth3_volume_phase(dir.y, 0.5f);   /* the sun's way . the ray's */
    const double expect = albedo * sigma * p * SDL_PI_D * SDL_exp(-sigma * a) * (1.0 - SDL_exp(-sigma * (1.0 - b) * len)) /
                          (sigma * (1.0 - b));
    double err[2];
    for (int k = 0; k < 2; k++) {
        v.steps = 128 << k;
        const Depth3VolumeSeen seen = depth3_volume_reference(&v, stuff_texel, &s, &sky, eye, dir, 0.5f);
        err[k] = SDL_fabs(seen.light.x - expect) / expect;
        CHECK(SDL_fabsf(seen.light.y - 0.8f * seen.light.x) < 1e-5f);   /* the sun's colour, kept */
        CHECK(SDL_fabsf(seen.through - (float)SDL_exp(-sigma * len)) < 1e-5f);
    }
    CHECK(err[0] < 1e-3 && err[1] <= err[0] + 1e-6);
    /* The ambient light alone (no sun): sigma_s x ambient whatever the phase:
     * L = albedo x ambient x (1 - exp(-sigma D)). */
    v.sun = 0.0f;
    v.ambient = 1.0f;
    const Depth3VolumeSky amb = { vec3(0, 1, 0), { 0, 0, 0, 1 }, { 0.3f, 0.3f, 0.3f, 1 } };
    const Depth3VolumeSeen seen = depth3_volume_reference(&v, stuff_texel, &s, &amb, eye, dir, 0.5f);
    CHECK(SDL_fabs(seen.light.x - albedo * 0.3 * (1.0 - SDL_exp(-sigma * len))) < 1e-4);
}

/* A lamp in thin stuff: what one step scatters falls as 1 / r^2. */
static void test_lamp(void)
{
    Depth3Volume v = box(vec3(0, 0, 0), vec3(20, 20, 20));
    v.kind = DEPTH3_VOLUME_MEDIUM;
    v.density = 1.0f;
    v.brightness = 1.0f;
    v.steps = 4096;
    v.lamps[0] = (Depth3VolumeLamp){ vec3(0, 0, 0), { 2.0f, 2.0f, 2.0f, 1 }, 0.01f };
    const Depth3VolumeSky sky = { vec3(0, 1, 0), { 0, 0, 0, 1 }, { 0, 0, 0, 1 } };
    Stuff s = { 1e-4f, { 1, 1, 1 }, false };
    /* Two rays passing the lamp at 1 and at 2: the integral of 1 / (h^2 + t^2) is PI / h, so the near one is twice. */
    const Depth3VolumeSeen n1 = depth3_volume_reference(&v, stuff_texel, &s, &sky, vec3(-30, 1, 0), vec3(1, 0, 0), 0.5f);
    const Depth3VolumeSeen n2 = depth3_volume_reference(&v, stuff_texel, &s, &sky, vec3(-30, 2, 0), vec3(1, 0, 0), 0.5f);
    CHECK(n1.light.x > 0.0f && n2.light.x > 0.0f);
    const float ratio = n1.light.x / n2.light.x;
    CHECK(ratio > 1.9f && ratio < 2.1f);   /* the box's ends cut a little off the far one's tails */
    /* And its size: sigma PI x 2 x (1 / 4 PI) x PI / h for h = 1 (the ends ~3 % off). */
    const float expect = 1e-4f * SDL_PI_F * 2.0f / (4.0f * SDL_PI_F) * SDL_PI_F;
    CHECK(n1.light.x < expect && n1.light.x > 0.9f * expect);
}

/* The ramp: blended between stops, held beyond the ends; under 2 stops the number itself. */
static void test_ramp(void)
{
    Depth3VolumeRamp ramp;
    SDL_memset(&ramp, 0, sizeof ramp);
    float out[4];
    depth3_volume_ramp_at(&ramp, 0.25f, out);
    CHECK(out[0] == 0.25f && out[3] == 0.25f);
    ramp.count = 3;
    ramp.at[0] = -1.0f; ramp.color[0] = (Color){ 1, 0, 0, 2 };
    ramp.at[1] = 0.0f;  ramp.color[1] = (Color){ 0, 0, 0, 0 };
    ramp.at[2] = 1.0f;  ramp.color[2] = (Color){ 0, 0, 1, 4 };
    depth3_volume_ramp_at(&ramp, -5.0f, out);
    CHECK(out[0] == 1.0f && out[3] == 2.0f);
    depth3_volume_ramp_at(&ramp, 5.0f, out);
    CHECK(out[2] == 1.0f && out[3] == 4.0f);
    depth3_volume_ramp_at(&ramp, -0.5f, out);
    CHECK(near(out[0], 0.5f) && near(out[3], 1.0f));
    depth3_volume_ramp_at(&ramp, 0.75f, out);
    CHECK(near(out[2], 0.75f) && near(out[3], 3.0f) && near(out[0], 0.0f));
    depth3_volume_ramp_at(&ramp, 0.0f, out);
    CHECK(near(out[3], 0.0f));
}

/* The new rows of the block: the kind, the ramp, the phase kept in range, the lamps (unlit ones left out), the scale. */
static void test_pack_light(void)
{
    Depth3Volume v = box(vec3(0, 0, 0), vec3(1, 1, 1));
    Depth3VolumeUniforms u;
    depth3_volume_pack(&v, &u);
    CHECK(u.kind[0] == 0.0f && u.kind[1] == 0.0f && u.kind[3] == 1.0f && u.lighting[0] == 0.0f);
    v.kind = DEPTH3_VOLUME_MEDIUM;
    v.phase_g = 3.0f;
    v.sun = 1.5f;
    v.no_shafts = true;
    v.ramp.count = 2;
    v.ramp.at[1] = 2.0f;
    v.ramp.color[1] = (Color){ 1, 2, 3, 4 };
    v.lamps[1] = (Depth3VolumeLamp){ vec3(1, 2, 3), { 0.5f, 0.0f, 0.0f, 1 }, 0.0f };
    v.scale = 3;
    depth3_volume_pack(&v, &u);
    CHECK(u.kind[0] == 1.0f && u.kind[1] == 2.0f && near(u.kind[2], 0.95f) && u.kind[3] == 2.0f);
    CHECK(u.lighting[0] == 1.5f && u.lighting[2] == 0.0f && u.lighting[3] == 1.0f);
    CHECK(u.lamp_at[0][1] == 2.0f && near(u.lamp_at[0][3], 0.05f) && u.lamp_color[0][0] == 0.5f);
    CHECK(u.ramp_at[0][1] == 2.0f && u.ramp_color[1][3] == 4.0f);
    v.scale = 9;
    CHECK(depth3_volume_scale(&v) == 4);
    v.surface = 0.5f;
    CHECK(depth3_volume_scale(&v) == 1);   /* a surface: always full size */
    CHECK(depth3_volume_light_side(&v) == DEPTH3_VOLUME_LIGHT_SIDE_DEFAULT);
    v.light_side = 1000;
    CHECK(depth3_volume_light_side(&v) == DEPTH3_VOLUME_LIGHT_SIDE_MAX);
    Uint32 gw = 0, gh = 0;
    depth3_volume_grid(3840, 2161, 2, &gw, &gh);
    CHECK(gw == 1920 && gh == 1081);
    depth3_volume_grid(3840, 2160, 4, &gw, &gh);
    CHECK(gw == 960 && gh == 540);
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
    test_phase();
    test_transmittance();
    test_glow();
    test_single_scattering();
    test_lamp();
    test_ramp();
    test_pack_light();
    return test_finish();
}
