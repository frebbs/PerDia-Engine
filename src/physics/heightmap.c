/* =============================================================================
 * physics/heightmap.c: making the land, and reading it (see heightmap.h)
 *
 * The arithmetic was first written for a fixed grid of 256 with fixed
 * tuning values; here they are the HeightMapShape's, with the same
 * operations in the same order, so that land comes out the same to the bit.
 * ============================================================================= */

#include "physics/heightmap.h"

#include <SDL3/SDL.h>
#include "core/hash.h"
#include "core/math.h"    /* smoothstepf */
#include "core/noise.h"

/* Flattens the corners within 'radius' of (ci, cj) to 'height', and eases
 * the ring of 'ramp' corners just outside it towards that height, so the
 * pad sits on a plateau instead of a cliff. */
static void flatten(HeightMap *m, int ci, int cj, int radius, int ramp_width, float height)
{
    const int ramp = radius + ramp_width;
    for (int dj = -ramp; dj <= ramp; dj++) {
        for (int di = -ramp; di <= ramp; di++) {
            const int d = SDL_max(SDL_abs(di), SDL_abs(dj));   /* square distance: the pad is square */
            float *h = &m->height[heightmap_wrap(m, cj + dj)][heightmap_wrap(m, ci + di)];
            if (d <= radius) {
                *h = height;
            } else {
                const float t = (float)(d - radius) / (float)(ramp - radius + 1);
                *h = height + (*h - height) * smoothstepf(t);
            }
        }
    }
}

/* True if a pad at (i, j) would be at least 'spacing' tiles (each way,
 * round the wrapping world) from every pad already placed. */
static bool far_from_pads(const HeightMap *m, int i, int j, int spacing)
{
    for (int p = 0; p < m->pad_count; p++) {
        const int d = SDL_max(SDL_abs(heightmap_delta(m, m->pads_i[p], i)), SDL_abs(heightmap_delta(m, m->pads_j[p], j)));
        if (d < spacing) return false;
    }
    return true;
}

/* The outposts: tried at places picked by the seed's hash, kept where the
 * ground is dry and far enough from every other pad, then flattened at the
 * height of the ground there (at least the pad height above the sea). */
static void place_outposts(HeightMap *m, Uint64 seed, const HeightMapShape *s)
{
    enum { TRIES = 64 };
    const int wanted = SDL_min(s->outposts, (int)HEIGHTMAP_PADS_MAX - 1);
    for (int t = 0; t < TRIES * wanted && m->pad_count < wanted + 1; t++) {
        const int i = (int)(hash_lattice01(seed, HEIGHTMAP_SALT_OUTPOST, t, 0) * (float)m->size);
        const int j = (int)(hash_lattice01(seed, HEIGHTMAP_SALT_OUTPOST, t, 1) * (float)m->size);
        const float h = m->height[j][i];
        if (h <= m->sea_level + 1.0f || !far_from_pads(m, i, j, s->outpost_spacing)) continue;
        flatten(m, i, j, s->pad_radius, s->pad_ramp, SDL_max(h, m->sea_level + s->pad_height));
        m->pads_i[m->pad_count] = i;
        m->pads_j[m->pad_count] = j;
        m->pad_count++;
    }
}

/* True for 2, 4, 8 ... HEIGHTMAP_MAX. */
static bool size_ok(int size)
{
    return size >= 2 && size <= HEIGHTMAP_MAX && (size & (size - 1)) == 0;
}

void heightmap_generate(HeightMap *m, Uint64 seed, const HeightMapShape *s)
{
    SDL_memset(m, 0, sizeof *m);   /* sizeof *m: the whole struct, arrays included */
    const int n = size_ok(s->size) ? s->size : HEIGHTMAP_MAX;
    m->size = n;
    m->tile = s->tile;
    m->height_max = s->height_max;
    m->pad_radius = s->pad_radius;
    /* Stretch the noise so the lowest corner is 0 and the highest 1: the
     * average of several octaves crowds round the middle otherwise. */
    float lo = 1.0f, hi = 0.0f;
    for (int j = 0; j < n; j++) {
        for (int i = 0; i < n; i++) {
            const float v = noise_wrap_fractal(seed, s->octaves, s->base_period, s->roughness, n, i, j);
            m->height[j][i] = v;
            lo = SDL_min(lo, v);
            hi = SDL_max(hi, v);
        }
    }
    const float span = hi > lo ? hi - lo : 1.0f;
    m->sea_level = s->sea_share * m->height_max;
    for (int j = 0; j < n; j++) {
        for (int i = 0; i < n; i++) {
            /* A power above 1 widens the valleys and sharpens the peaks. */
            const float v = SDL_powf((m->height[j][i] - lo) / span, s->shape);
            m->height[j][i] = SDL_max(v * m->height_max, m->sea_level);
        }
    }
    /* The home pad: in the middle of the world, at the ground's height
     * there if that is higher than the pad height above the sea (no pad in
     * a pit). */
    const int c = n / 2;
    m->pad_count = 1;
    m->pads_i[0] = c;
    m->pads_j[0] = c;
    flatten(m, c, c, s->pad_radius, s->pad_ramp, SDL_max(m->height[c][c], m->sea_level + s->pad_height));
    place_outposts(m, seed, s);
}

float heightmap_corner(const HeightMap *m, int i, int j)
{
    return m->height[heightmap_wrap(m, j)][heightmap_wrap(m, i)];
}

float heightmap_height_at(const HeightMap *m, float x, float z)
{
    const float gx = x / m->tile, gz = z / m->tile;
    const float fi = SDL_floorf(gx), fj = SDL_floorf(gz);
    const int i = (int)fi, j = (int)fj;
    const float tx = gx - fi, tz = gz - fj;
    const float a = heightmap_corner(m, i, j), b = heightmap_corner(m, i + 1, j);
    const float c = heightmap_corner(m, i, j + 1), d = heightmap_corner(m, i + 1, j + 1);
    const float south = a + (b - a) * tx, north = c + (d - c) * tx;
    return south + (north - south) * tz;
}

bool heightmap_tile_is_sea(const HeightMap *m, int i, int j)
{
    const float s = m->sea_level;
    return heightmap_corner(m, i, j) <= s && heightmap_corner(m, i + 1, j) <= s
        && heightmap_corner(m, i, j + 1) <= s && heightmap_corner(m, i + 1, j + 1) <= s;
}

/* The pad whose square, grown by 'margin' tiles, holds tile (i, j), or -1. */
static int pad_within(const HeightMap *m, int i, int j, int margin)
{
    const int r = m->pad_radius + margin;
    for (int p = 0; p < m->pad_count; p++) {
        const int di = heightmap_delta(m, m->pads_i[p], i), dj = heightmap_delta(m, m->pads_j[p], j);
        if (di >= -r && di < r && dj >= -r && dj < r) return p;
    }
    return -1;
}

int heightmap_pad_at(const HeightMap *m, int i, int j)
{
    return pad_within(m, i, j, 0);
}

bool heightmap_near_pad(const HeightMap *m, int i, int j, int margin)
{
    return pad_within(m, i, j, margin) >= 0;
}

float heightmap_world_size(const HeightMap *m)
{
    return (float)m->size * m->tile;
}

HeightMapShape heightmap_shape_default(void)
{
    return (HeightMapShape){
        .size = HEIGHTMAP_MAX, .tile = 120.0f, .octaves = 4, .base_period = 32, .roughness = 0.5f, .shape = 1.6f,
        .height_max = 1100.0f, .sea_share = 0.14f, .pad_radius = 3, .pad_ramp = 3, .pad_height = 60.0f,
        .outposts = 8, .outpost_spacing = 32,
    };
}
