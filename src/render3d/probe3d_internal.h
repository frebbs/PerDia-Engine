/* =============================================================================
 * render3d/probe3d_internal.h: what the probes' C files share (not for games)
 *
 * The C view of the shared sums (assets/shaders/engine_probe3d.glsl,
 * compiled as C by probe3d_sums.c): its two vector types, the arrays its
 * fetches read, and its functions' prototypes, so the bake, the reader and
 * the tests call them as they are. And the SCENE: the level flattened into
 * rows of floats (planes, brushes' boxes, lamps) that the CPU bake loops
 * over and the GPU bake uploads as they are, one layout for both.
 *
 * Ownership: a Probe3Scene's arrays are OWNED by it (SDL_malloc), made by
 * probe3_scene_make and freed by probe3_scene_free.
 * ============================================================================= */
#pragma once

#include "render3d/probe3d.h"

/* GLSL's vec3 and vec4, as the .glsl's C side sees them. */
typedef struct PR3Vec3 { float x, y, z; } PR3Vec3;
typedef struct PR3Vec4 { float x, y, z, w; } PR3Vec4;

/* The arrays the .glsl's fetches read in C (BORROWED): rows of four floats.
 * A context for reading probes fills the first three; one for tracing the
 * level the last three (or all six). */
typedef struct PR3Ctx {
    const float *light;   /* three rows a probe (one layer, or a mixed block) */
    const float *free;    /* two rows a probe */
    const float *grids;   /* two rows a grid (Probe3Grid's eight floats) */
    const float *planes;  /* three rows a face plane (Probe3Scene.planes) */
    const float *boxes;   /* two rows a brush */
    const float *lamps;   /* three rows a lamp */
} PR3Ctx;

_Static_assert(sizeof(Probe3Grid) == 8 * sizeof(float), "a grid is two vec4 rows");

/* The .glsl's functions, compiled as C (probe3d_sums.c). */
Uint32  pr3_pcg(Uint32 v);
PR3Vec3 pr3_ray_dir(Uint32 seed, Uint32 probe, Uint32 ray);
PR3Vec4 pr3_clip(PR3Vec4 span, PR3Vec4 plane, float index, PR3Vec3 o, PR3Vec3 d);
float   pr3_box_touch(PR3Vec3 lo, PR3Vec3 hi, PR3Vec3 o, PR3Vec3 d, float tmax);
float   pr3_lamp_amount(PR3Vec4 place, PR3Vec4 cone, float cos_inner, PR3Vec3 x, PR3Vec3 n);
float   pr3_sky(float ambient, float sky_up, float dy);
float   pr3_eval(PR3Vec4 c, PR3Vec3 n);
float   pr3_corner(float tri, PR3Vec4 pos, PR3Vec4 neg, PR3Vec3 off, PR3Vec3 n, float bias);
PR3Vec4 pr3_read(const PR3Ctx *ctx, int grids, PR3Vec3 x, PR3Vec3 n, float bias_share);
float   pr3_box_depth(PR3Vec4 grid, PR3Vec4 count, PR3Vec3 x);
PR3Vec4 pr3_lit(const PR3Ctx *ctx, int grids, PR3Vec3 x, PR3Vec3 n, float bias_share, PR3Vec3 fallback, float strength);
PR3Vec4 pr3_trace(const PR3Ctx *ctx, int brushes, PR3Vec3 o, PR3Vec3 d, float tmax);
float   pr3_blocked(const PR3Ctx *ctx, int brushes, PR3Vec3 o, PR3Vec3 d, float tmax);
PR3Vec4 pr3_direct(const PR3Ctx *ctx, int brushes, int first, int count, PR3Vec4 sun, PR3Vec3 sun_dir, int plane, PR3Vec3 x,
                   float lift);
PR3Vec4 pr3_ray_light(const PR3Ctx *ctx, int grids, float plane, float t, PR3Vec4 direct, PR3Vec3 o, PR3Vec3 d, PR3Vec4 kind,
                      PR3Vec4 sky_ambient, PR3Vec4 sky_up);

/* ---- The level as rows (one layout for the CPU and the GPU bake) ------------- */

enum {
    PROBE3_PLANE_FLOATS = 12,   /* a plane: (normal xyz, dist), (albedo rgb, brush), (glow rgb, 0) */
    PROBE3_BOX_FLOATS = 8,      /* a brush: (lo xyz, first plane), (hi xyz, plane count) */
    PROBE3_LAMP_FLOATS = 12,    /* a lamp: (pos xyz, radius), (colour rgb, cos_inner), (dir xyz, cos_outer) */
};

/* Metres a surface's point is lifted off it before a shadow ray leaves it. */
#define PROBE3_SURFACE_LIFT 0.002f

/* The level flattened for the bake. Only brushes that block light are in
 * it; the lamps are sorted by layer (each layer's in the level's order). */
typedef struct Probe3Scene {
    float *planes;      /* OWNED: plane_count x PROBE3_PLANE_FLOATS */
    float *boxes;       /* OWNED: brush_count x PROBE3_BOX_FLOATS */
    float *lamps;       /* OWNED: lamp_count x PROBE3_LAMP_FLOATS, by layer */
    int    lamp_first[PROBE3_MAX_LAYERS], lamp_count_of[PROBE3_MAX_LAYERS];   /* each layer's lamps in 'lamps' */
    int    plane_count, brush_count, lamp_count;
    int    layer_count; /* PROBE3_LAYER_LAMPS + the highest lamp group's, at least PROBE3_LAYER_STATIC + 1 */
    Vec3   sun_dir;     /* length 1 */
    Color  sun, sky_ambient, sky_up;
    Vec3   lo, hi;      /* the box round the blocking brushes */
} Probe3Scene;

/* Flattens 'level' into '*sc' (zeroed first). False if memory ran out (then zeroed). */
bool probe3_scene_make(Probe3Scene *sc, const Probe3Level *level);

/* Frees and zeroes '*sc'. Safe on a zeroed one. */
void probe3_scene_free(Probe3Scene *sc);

/* The context for tracing the scene (planes, boxes, lamps). */
PR3Ctx probe3_scene_ctx(const Probe3Scene *sc);

/* The kind of layer 'layer' as pr3_ray_light takes it, for pass 'pass'. */
PR3Vec4 probe3_layer_kind(int layer, int pass, float bias_share);

/* 'layer''s sun as pr3_direct takes it: rgb, w 1 when the layer is the sun's and the sun is not black. */
PR3Vec4 probe3_layer_sun(const Probe3Scene *sc, int layer);

/* Lays out the grids of 's' over 'sc' into 'grids' (PROBE3_MAX_GRIDS of
 * them); returns how many, and the probes in all in '*probes' (0 grids:
 * none would hold a probe, or there would be more than PROBE3_MAX_PROBES). */
int probe3_layout(const Probe3Settings *s, const Probe3Scene *sc, Probe3Grid *grids, int *probes);

/* Probe 'probe''s place from the grids. */
Vec3 probe3_grid_place(const Probe3Grid *grids, int grid_count, int probe);

/* Fills probe 'probe''s two free rows ('out', 8 floats): its six free
 * distances, capped at 1.5 spacings, and whether it is valid. */
void probe3_probe_free(const Probe3Scene *sc, Vec3 pos, float spacing, float *out);

/* The context for reading 'light' through 'b''s grids and free rows. */
PR3Ctx probe3_ctx(const Probe3Block *b, const float *light);

/* The spacing of the grid that holds probe 'probe'. */
float probe3_probe_spacing(const Probe3Block *b, int probe);
