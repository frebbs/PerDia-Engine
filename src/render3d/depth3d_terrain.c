/* =============================================================================
 * render3d/depth3d_terrain.c: the ground's CPU side (see depth3d_terrain.h):
 * its levels of heights, the rings a frame draws, and the vertex shader's
 * arithmetic on the CPU
 *
 * Everything here is plain arithmetic on the terrain's CPU copy, so the
 * tests check it with no GPU. The GPU side (textures, the grid, the draws)
 * is depth3d_terrain_gpu.c; the vertex shader (assets/shaders/
 * engine_terrain3d.glsl) does exactly what depth3_terrain_vertex does here,
 * and the two must be changed together.
 *
 * THE LEVELS. Level 0 is the field as uploaded; level L + 1 has half the
 * texels a side, each a blur of the 3 x 3 texels of level L round the one
 * it sits on (weights 1 2 1 across and down, over 16), wrapping at the
 * edges. Texel x of level L + 1 sits where texel 2x of level L does, so a
 * coarse ring's vertex reads the ground's shape round its own place.
 * ============================================================================= */
#include "render3d/depth3d_terrain.h"
#include "render3d/depth3d_terrain_internal.h"

void depth3_terrain_look_default(Depth3TerrainLook *k)
{
    SDL_memset(k, 0, sizeof *k);
    k->flat_material = (float)DEPTH3_PATTERN_PLAIN;
    k->steep_material = (float)DEPTH3_PATTERN_ROCK;
    k->steep_below = 0.8f;
    k->blend = 0.06f;
    k->tint = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
    k->curve_radius = 0.0f;
    k->rings = 7;
}

/* ---- Levels ------------------------------------------------------------------------ */

size_t depth3_terrain_level_offset(int texels, int level)
{
    size_t offset = 0;
    for (int l = 0; l < level; l++) {
        const size_t size = (size_t)(texels >> l);
        offset += size * size;
    }
    return offset;
}

float depth3_terrain_texel(const Depth3Terrain *t, int level, int x, int z)
{
    if (t->levels == NULL || level < 0 || level >= t->level_count) return 0.0f;
    const int size = t->texels >> level;
    /* A power of two: '& (size - 1)' wraps, negative numbers too (two's complement). */
    const int wx = x & (size - 1), wz = z & (size - 1);
    return t->levels[depth3_terrain_level_offset(t->texels, level) + (size_t)wz * (size_t)size + (size_t)wx];
}

/* Texel (x, z) of level 'level' (>= 1), from the level above it. */
static float blurred(const Depth3Terrain *t, int level, int x, int z)
{
    static const float W[3] = { 0.25f, 0.5f, 0.25f };   /* 1 2 1, over 4 each way */
    float sum = 0.0f;
    for (int b = -1; b <= 1; b++) {
        for (int a = -1; a <= 1; a++) sum += W[a + 1] * W[b + 1] * depth3_terrain_texel(t, level - 1, 2 * x + a, 2 * z + b);
    }
    return sum;
}

void depth3_terrain_rebuild_levels(Depth3Terrain *t, Depth3TerrainRect *rects)
{
    for (int level = 1; level < t->level_count; level++) {
        const Depth3TerrainRect *up = &rects[level - 1];
        Depth3TerrainRect *r = &rects[level];
        const int size = t->texels >> level;
        /* The texels that read the changed ones: half as many, one more each side. */
        int x0 = (up->x0 - 1) >> 1, z0 = (up->z0 - 1) >> 1;
        int x1 = (up->x0 + up->w) >> 1, z1 = (up->z0 + up->h) >> 1;   /* inclusive */
        if (x0 < 0 || x1 >= size) { x0 = 0; x1 = size - 1; }          /* across the wrap: the whole row */
        if (z0 < 0 || z1 >= size) { z0 = 0; z1 = size - 1; }
        *r = (Depth3TerrainRect){ x0, z0, x1 - x0 + 1, z1 - z0 + 1 };
        float *dst = &t->levels[depth3_terrain_level_offset(t->texels, level)];
        for (int z = z0; z <= z1; z++) {
            for (int x = x0; x <= x1; x++) dst[(size_t)z * (size_t)size + (size_t)x] = blurred(t, level, x, z);
        }
    }
}

/* ---- The bounds (for culling) --------------------------------------------------------- */

/* Tiles a side of bounds level 0, and where bounds level 'b' starts (in tiles; two floats each). */
static int first_tiles(const Depth3Terrain *t)
{
    return SDL_max(t->texels / DEPTH3_TERRAIN_TILE, 1);
}

static size_t bound_offset(const Depth3Terrain *t, int b)
{
    size_t offset = 0;
    for (int l = 0; l < b; l++) {
        const size_t n = (size_t)(first_tiles(t) >> l);
        offset += n * n;
    }
    return offset;
}

bool depth3_terrain_bounds_init(Depth3Terrain *t)
{
    t->bound_levels = 0;
    while ((first_tiles(t) >> t->bound_levels) > 0) t->bound_levels++;
    t->bounds = SDL_calloc(bound_offset(t, t->bound_levels) * 2, sizeof(float));   /* calloc: 0, as the heights */
    return t->bounds != NULL;
}

void depth3_terrain_rebuild_bounds(Depth3Terrain *t, const Depth3TerrainRect *r)
{
    if (t->bounds == NULL || t->levels == NULL) return;
    const int size = SDL_min(DEPTH3_TERRAIN_TILE, t->texels);
    int tx0 = r->x0 / size, tz0 = r->z0 / size, tx1 = (r->x0 + r->w - 1) / size, tz1 = (r->z0 + r->h - 1) / size;
    for (int tz = tz0; tz <= tz1; tz++) {   /* level 0: from the heights */
        for (int tx = tx0; tx <= tx1; tx++) {
            float lo = t->levels[(size_t)tz * (size_t)size * (size_t)t->texels + (size_t)tx * (size_t)size], hi = lo;
            for (int z = tz * size; z < (tz + 1) * size; z++) {
                const float *row = &t->levels[(size_t)z * (size_t)t->texels];
                for (int x = tx * size; x < (tx + 1) * size; x++) {
                    lo = SDL_min(lo, row[x]);
                    hi = SDL_max(hi, row[x]);
                }
            }
            float *out = &t->bounds[((size_t)tz * (size_t)first_tiles(t) + (size_t)tx) * 2];
            out[0] = lo;
            out[1] = hi;
        }
    }
    for (int b = 1; b < t->bound_levels; b++) {   /* each larger tile: from its four smaller ones */
        tx0 >>= 1; tz0 >>= 1; tx1 >>= 1; tz1 >>= 1;
        const int n = first_tiles(t) >> b, below = n * 2;
        const float *src = &t->bounds[bound_offset(t, b - 1) * 2];
        float *dst = &t->bounds[bound_offset(t, b) * 2];
        for (int tz = tz0; tz <= tz1; tz++) {
            for (int tx = tx0; tx <= tx1; tx++) {
                const float *a = &src[((size_t)(2 * tz) * (size_t)below + (size_t)(2 * tx)) * 2];
                const float *c = a + (size_t)below * 2;   /* the row below */
                dst[((size_t)tz * (size_t)n + (size_t)tx) * 2] = SDL_min(SDL_min(a[0], a[2]), SDL_min(c[0], c[2]));
                dst[((size_t)tz * (size_t)n + (size_t)tx) * 2 + 1] = SDL_max(SDL_max(a[1], a[3]), SDL_max(c[1], c[3]));
            }
        }
    }
}

/* a / b rounded DOWN (C's '/' rounds towards zero), b > 0. */
static int floor_div(int a, int b)
{
    const int q = a / b;
    return (a % b != 0 && a < 0) ? q - 1 : q;
}

void depth3_terrain_height_range(const Depth3Terrain *t, int x0, int z0, int x1, int z1, float *lo, float *hi)
{
    *lo = *hi = 0.0f;
    if (t->bounds == NULL || t->bound_levels == 0) return;
    /* The smallest tiles at least as wide as the span: it then covers two a side at most. */
    const int span = SDL_max(x1 - x0, z1 - z0) + 1;
    const int tile = SDL_min(DEPTH3_TERRAIN_TILE, t->texels);
    int b = 0;
    while (b + 1 < t->bound_levels && (tile << b) < span) b++;
    const int size = tile << b, n = first_tiles(t) >> b;
    if (size <= 0 || n <= 0) return;   /* no tiles at this level: nothing to bound */
    const float *level = &t->bounds[bound_offset(t, b) * 2];
    /* Wider than the field: every tile of the top level (one). */
    const int ax = span > n * size ? 0 : floor_div(x0, size), bx = span > n * size ? n - 1 : floor_div(x1, size);
    const int az = span > n * size ? 0 : floor_div(z0, size), bz = span > n * size ? n - 1 : floor_div(z1, size);
    bool first = true;
    for (int tz = az; tz <= bz; tz++) {
        for (int tx = ax; tx <= bx; tx++) {
            const int wx = ((tx % n) + n) % n, wz = ((tz % n) + n) % n;   /* wrapped */
            const float *v = &level[((size_t)wz * (size_t)n + (size_t)wx) * 2];
            *lo = first ? v[0] : SDL_min(*lo, v[0]);
            *hi = first ? v[1] : SDL_max(*hi, v[1]);
            first = false;
        }
    }
}

/* ---- The rings ---------------------------------------------------------------------- */

/* The ring's centre, as an even lattice index: the eye rounded to two cells. */
static int snap_centre(float eye, float spacing)
{
    return 2 * (int)SDL_floorf(eye / (2.0f * spacing) + 0.5f);
}

int depth3_terrain_rings(const Depth3Terrain *t, const Depth3TerrainLook *look, Vec3 eye, Depth3TerrainRing *out)
{
    const int n = SDL_clamp(look->rings, 1, DEPTH3_TERRAIN_MAX_RINGS);
    const int half = DEPTH3_TERRAIN_GRID / 2, top = SDL_max(t->level_count - 1, 0);
    for (int k = 0; k < n; k++) {
        Depth3TerrainRing *r = &out[k];
        SDL_memset(r, 0, sizeof *r);
        r->spacing = t->metres_per_texel * (float)(1 << k);   /* x 2^k: exact in floating point */
        r->corner_x = snap_centre(eye.x, r->spacing) - half;
        r->corner_z = snap_centre(eye.z, r->spacing) - half;
        r->level = SDL_min(k, top);
        r->step = 1 << (k - r->level);
        r->coarse_level = SDL_min(k + 1, top);
        r->coarse_step = 1 << (k + 1 - r->coarse_level);
        r->morphs = k + 1 < n;
        r->hole_x = r->hole_z = -1;
        if (k > 0) {
            /* The ring inside: its corner (an even index of ITS lattice) in this
             * ring's cells, from this ring's corner. Snapping puts it a quarter
             * of the grid in, give or take one cell. */
            const Depth3TerrainRing *in = &out[k - 1];
            r->hole_x = in->corner_x / 2 - r->corner_x;
            r->hole_z = in->corner_z / 2 - r->corner_z;
            const int dx = SDL_clamp(r->hole_x - half / 2, -1, 1), dz = SDL_clamp(r->hole_z - half / 2, -1, 1);
            r->hole = 1 + (dx + 1) + 3 * (dz + 1);
        }
    }
    return n;
}

float depth3_terrain_drop(const Depth3TerrainLook *look, Vec3 eye, Vec3 p)
{
    if (!(look->curve_radius > 0.0f)) return 0.0f;
    const float dx = p.x - eye.x, dz = p.z - eye.z;
    return (dx * dx + dz * dz) * 0.5f / look->curve_radius;
}

void depth3_terrain_block_box(const Depth3Terrain *t, const Depth3TerrainLook *look, Vec3 eye, const Depth3TerrainRing *ring,
                              int bx, int bz, Vec3 *lo, Vec3 *hi)
{
    enum { PAD = 5 };   /* cells: what the coarse ring and the levels' blur read round a vertex (4), and one more */
    const int gx0 = ring->corner_x + bx * DEPTH3_TERRAIN_BLOCK_CELLS, gz0 = ring->corner_z + bz * DEPTH3_TERRAIN_BLOCK_CELLS;
    const int gx1 = gx0 + DEPTH3_TERRAIN_BLOCK_CELLS, gz1 = gz0 + DEPTH3_TERRAIN_BLOCK_CELLS;
    const int scale = (int)(ring->spacing / t->metres_per_texel + 0.5f);   /* level-0 texels a cell: 2^ring */
    float h0 = 0.0f, h1 = 0.0f;
    depth3_terrain_height_range(t, (gx0 - PAD) * scale, (gz0 - PAD) * scale, (gx1 + PAD) * scale, (gz1 + PAD) * scale, &h0, &h1);
    const float s = ring->spacing;
    const float x0 = (float)gx0 * s, x1 = (float)gx1 * s, z0 = (float)gz0 * s, z1 = (float)gz1 * s;
    /* The curve's drop: least at the block's point nearest the eye, most at its farthest corner. */
    const float c = look->curve_radius > 0.0f ? 0.5f / look->curve_radius : 0.0f;
    const float nx = SDL_max(SDL_max(x0 - eye.x, eye.x - x1), 0.0f), nz = SDL_max(SDL_max(z0 - eye.z, eye.z - z1), 0.0f);
    const float fx = SDL_max(SDL_fabsf(x0 - eye.x), SDL_fabsf(x1 - eye.x)), fz = SDL_max(SDL_fabsf(z0 - eye.z), SDL_fabsf(z1 - eye.z));
    const float slack = 1e-3f + 1e-6f * SDL_max(SDL_fabsf(h0), SDL_fabsf(h1));   /* rounding */
    *lo = vec3(x0, h0 - c * (fx * fx + fz * fz) - slack, z0);
    *hi = vec3(x1, h1 - c * (nx * nx + nz * nz) + slack, z1);
}

/* ---- One vertex (the vertex shader's arithmetic) ------------------------------------------ */

typedef struct VertexMath {
    const Depth3Terrain     *t;
    const Depth3TerrainRing *r;
    float                    curve;   /* 1 / (2 x radius), or 0 */
    Vec3                     eye;
} VertexMath;

/* How far the curve has dropped the ground at lattice point (gx, gz). */
static float drop(const VertexMath *m, int gx, int gz)
{
    const float dx = (float)gx * m->r->spacing - m->eye.x, dz = (float)gz * m->r->spacing - m->eye.z;
    return m->curve * (dx * dx + dz * dz);
}

/* The ring's own height at a lattice point, dropped. */
static float own_height(const VertexMath *m, int gx, int gz)
{
    return depth3_terrain_texel(m->t, m->r->level, gx * m->r->step, gz * m->r->step) - drop(m, gx, gz);
}

/* The coarse ring's height at an EVEN lattice point of this ring, dropped. */
static float coarse_even(const VertexMath *m, int gx, int gz)
{
    return depth3_terrain_texel(m->t, m->r->coarse_level, (gx / 2) * m->r->coarse_step, (gz / 2) * m->r->coarse_step) -
           drop(m, gx, gz);
}

/* The coarse ring's SURFACE at any lattice point: on an odd point, the
 * middle of the coarse edge it lies on (across, along, or the cell's
 * diagonal, which runs from its (0, 0) corner to its (1, 1) corner). */
static float coarse_height(const VertexMath *m, int gx, int gz)
{
    const int ox = gx & 1, oz = gz & 1;
    if (ox == 0 && oz == 0) return coarse_even(m, gx, gz);
    if (oz == 0) return 0.5f * (coarse_even(m, gx - 1, gz) + coarse_even(m, gx + 1, gz));
    if (ox == 0) return 0.5f * (coarse_even(m, gx, gz - 1) + coarse_even(m, gx, gz + 1));
    return 0.5f * (coarse_even(m, gx - 1, gz - 1) + coarse_even(m, gx + 1, gz + 1));
}

Vec3 depth3_terrain_vertex(const Depth3Terrain *t, const Depth3TerrainLook *look, Vec3 eye, const Depth3TerrainRing *ring,
                           int i, int j, Vec3 *normal)
{
    const VertexMath m = { t, ring, look->curve_radius > 0.0f ? 0.5f / look->curve_radius : 0.0f, eye };
    const int gx = ring->corner_x + i, gz = ring->corner_z + j;
    const float s = ring->spacing;
    const float px = (float)gx * s, pz = (float)gz * s;
    float morph = 0.0f;
    if (ring->morphs) {
        const float cells = SDL_max(SDL_fabsf(px - eye.x), SDL_fabsf(pz - eye.z)) / s;
        morph = SDL_clamp((cells - (float)DEPTH3_TERRAIN_MORPH_START) / (float)DEPTH3_TERRAIN_MORPH_CELLS, 0.0f, 1.0f);
    }
    /* a * (1 - m) + b * m, not a + (b - a) * m: at m = 1 it is exactly b,
     * so the edge lies exactly on the coarse ring's. */
    const float y = own_height(&m, gx, gz) * (1.0f - morph) + coarse_height(&m, gx, gz) * morph;
    if (normal != NULL) {
        const float fx = (own_height(&m, gx + 1, gz) - own_height(&m, gx - 1, gz)) / (2.0f * s);
        const float fz = (own_height(&m, gx, gz + 1) - own_height(&m, gx, gz - 1)) / (2.0f * s);
        const float cx = (coarse_height(&m, gx + 2, gz) - coarse_height(&m, gx - 2, gz)) / (4.0f * s);
        const float cz = (coarse_height(&m, gx, gz + 2) - coarse_height(&m, gx, gz - 2)) / (4.0f * s);
        const float sx = fx * (1.0f - morph) + cx * morph, sz = fz * (1.0f - morph) + cz * morph;
        *normal = vec3_normalise(vec3(-sx, 1.0f, -sz), vec3(0.0f, 1.0f, 0.0f));
    }
    return vec3(px, y, pz);
}
