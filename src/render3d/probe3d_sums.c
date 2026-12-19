/* =============================================================================
 * render3d/probe3d_sums.c: the probes' shader sums compiled as C (see
 * render3d/probe3d.h)
 *
 * assets/shaders/engine_probe3d.glsl is written in the part of GLSL that is
 * also C. It is included at the END of this file, after GLSL's types and
 * built-ins are given C meanings (two small structs for vec3 and vec4, SDL's
 * float functions for sqrt and floor), so the CPU bake and the CPU reader
 * run the very sums the GPU runs: the rays' hash, the ray against a brush,
 * a lamp's light, the sky, and the sampling rules the bake and the lit
 * pass read the probes with (pr3_read, pr3_lit: probe3_light_at and
 * probe3_lit_at). The tests hold them to known answers headless.
 *
 * The fetches the .glsl leaves to its includer (a probe's light rows, its
 * free rows, a grid's rows, the level's planes, boxes and lamps) read the
 * arrays of a PR3Ctx here; in a shader they read storage buffers. Both of
 * the .glsl's optional parts are compiled (PR3_SCENE and PR3_READS). The
 * prototypes of the .glsl's functions are in probe3d_internal.h (those the
 * other files call) and below (the rest).
 * ============================================================================= */
#include "render3d/probe3d_internal.h"

/* The .glsl's own helpers, declared so the compiler checks every call. */
float   pr3_signed(Uint32 h);
PR3Vec3 pr3_base_dir(Uint32 seed, Uint32 probe, Uint32 set);
PR3Vec3 pr3_turn(PR3Vec3 d, Uint32 s);
float   pr3_smooth(float e0, float e1, float x);
PR3Vec4 pr3_read_grid(const PR3Ctx *ctx, PR3Vec4 grid, PR3Vec4 count, PR3Vec3 x, PR3Vec3 n, float bias);
float   pr3_grid_holds(PR3Vec4 grid, PR3Vec4 count, PR3Vec3 x);
PR3Vec4 pr3_brush_span(const PR3Ctx *ctx, int k, PR3Vec3 o, PR3Vec3 d, float tmax);

/* Row 'row' of four floats of 'a', as the shader's vec4. */
static PR3Vec4 row4(const float *a, Uint32 row)
{
    const float *r = a + (size_t)row * 4u;
    return (PR3Vec4){ r[0], r[1], r[2], r[3] };
}

static PR3Vec4 pr3_light_row(const PR3Ctx *ctx, Uint32 row)
{
    return row4(ctx->light, row);
}

static PR3Vec4 pr3_free_row(const PR3Ctx *ctx, Uint32 row)
{
    return row4(ctx->free, row);
}

static PR3Vec4 pr3_grid_row(const PR3Ctx *ctx, Uint32 row)
{
    return row4(ctx->grids, row);
}

static PR3Vec4 pr3_plane_row(const PR3Ctx *ctx, Uint32 row)
{
    return row4(ctx->planes, row);
}

static PR3Vec4 pr3_box_row(const PR3Ctx *ctx, Uint32 row)
{
    return row4(ctx->boxes, row);
}

static PR3Vec4 pr3_lamp_row(const PR3Ctx *ctx, Uint32 row)
{
    return row4(ctx->lamps, row);
}

/* ---- The shader's sums, compiled as C ---------------------------------------- */
/* Last in the file, so the names below touch nothing above. */
#define PR3_VEC3 PR3Vec3
#define PR3_VEC4 PR3Vec4
#define PR3_UINT Uint32
#define PR3_MAKE3(x, y, z) ((PR3Vec3){ (x), (y), (z) })
#define PR3_MAKE4(x, y, z, w) ((PR3Vec4){ (x), (y), (z), (w) })
#define PR3_FLOAT(u) ((float)(u))
#define PR3_TOUINT(f) ((Uint32)(f))
#define PR3_TOINT(f) ((int)(f))
#define PR3_SCENE 1
#define PR3_READS 1
#define PR3_CTX_PARAM const PR3Ctx *ctx,
#define PR3_CTX ctx,
#define sqrt(v) SDL_sqrtf(v)
#define floor(v) SDL_floorf(v)
#include "../../assets/shaders/engine_probe3d.glsl"
