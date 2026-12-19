/* =============================================================================
 * systems/chunk_sample.c: made-up block columns (see systems/chunk_sample.h)
 *
 * The land: a height from smooth noise (a lattice of random heights 16
 * blocks apart, blended), stone below it with a few ores, caves cut where a
 * coarse 4 x 4 x 4 cell's hash is low, dirt and grass (sand by the water)
 * on top, water up to the zero line, air above, bedrock at the bottom.
 * Each section is filled into a local array of kinds, then written as a
 * palette and packed indices; the edits (chunk_sample.h) land in it there.
 * ============================================================================= */
#include "systems/chunk_sample.h"

#include <SDL3/SDL_stdinc.h>
#include "core/hash.h"

/* The kinds of block (any numbers: the store never reads them). */
enum { K_AIR, K_STONE, K_DIRT, K_GRASS, K_WATER, K_SAND, K_COAL, K_IRON, K_BEDROCK, K_GRAVEL, K_DEEP, K_PLACED };

enum {
    SIDE = 16, SECTION_BLOCKS = 16 * 16 * 16,
    BOTTOM = -256,        /* the lowest block's height */
    EDITS_MAX = 512,      /* edits kept per column */
    KIND_LIMIT = 256,     /* kinds below this: a palette entry is found by a table */
};

/* The land's height at block (x, z): two layers of blended lattice noise. */
static int height_at(Uint64 seed, int x, int z)
{
    /* Bilinear blend of four lattice points 'step' blocks apart. The
     * division rounds towards minus infinity, so negative positions line up
     * with positive ones. */
    float h = 38.0f;
    const int steps[2] = { 32, 8 };
    const float amps[2] = { 44.0f, 6.0f };
    for (int o = 0; o < 2; o++) {
        const int s = steps[o];
        const int gx = (x >= 0 ? x / s : -((-x - 1) / s) - 1), gz = (z >= 0 ? z / s : -((-z - 1) / s) - 1);
        const float fx = (float)(x - gx * s) / (float)s, fz = (float)(z - gz * s) / (float)s;
        const float a = hash_lattice01(seed, o, gx, gz), b = hash_lattice01(seed, o, gx + 1, gz);
        const float c = hash_lattice01(seed, o, gx, gz + 1), d = hash_lattice01(seed, o, gx + 1, gz + 1);
        const float n = (a + (b - a) * fx) * (1.0f - fz) + (c + (d - c) * fx) * fz;
        h += (n - 0.5f) * amps[o];
    }
    return (int)h;
}

/* A block's own hash: three coordinates and a salt mixed together. */
static Uint32 block_hash(Uint64 seed, int x, int y, int z, Uint32 salt)
{
    Uint32 v = (Uint32)seed ^ salt;
    v = hash_mix_u32(v ^ (Uint32)x);
    v = hash_mix_u32(v ^ (Uint32)y * 0x9E3779B1u);
    return hash_mix_u32(v ^ (Uint32)z * 0x85EBCA77u);
}

/* The kind of block at (x, y, z), the land's height there being 'h'. */
static Uint16 kind_at(Uint64 seed, int x, int y, int z, int h)
{
    if (y < BOTTOM + 3) return K_BEDROCK;
    if (y > h) return y <= 0 ? K_WATER : K_AIR;
    /* Caves: a coarse cell's hash. (x / 4 rounds towards zero, so the cells
     * next to the zero lines are wider; the land only needs to be repeatable.) */
    if (y < h - 6 && (block_hash(seed, x / 4, y / 4, z / 4, 7u) & 0xFFu) < 18u) return K_AIR;
    if (y == h) return h < 2 ? K_SAND : K_GRASS;
    if (y > h - 4) return h < 2 ? K_SAND : K_DIRT;
    const Uint32 r = block_hash(seed, x, y, z, 3u) & 0x3FFu;   /* 0..1023 */
    if (r < 10u) return K_COAL;
    if (r < 14u) return K_IRON;
    if (r < 20u) return K_GRAVEL;
    return y < -64 ? K_DEEP : K_STONE;
}

/* The block coordinate of place 'p' (0 to 15) of chunk 'c'. A chunk far
 * out (any int is allowed) has blocks past the int range: the sum is made in
 * unsigned numbers, which wrap round instead of overflowing, so such a chunk
 * gets land from the other side of the range, which is all a test needs. */
static int block_at(int c, int p)
{
    return (int)(Sint32)((Uint32)c * SIDE + (Uint32)p);
}

/* A little-endian writer that never runs past 'cap' ('ok' goes false). */
typedef struct Out { Uint8 *p; size_t len, cap; bool ok; } Out;

static void put8(Out *o, Uint32 v)
{
    if (o->len >= o->cap) { o->ok = false; return; }
    o->p[o->len++] = (Uint8)v;
}

static void put16(Out *o, Uint32 v)
{
    put8(o, v & 0xFFu);
    put8(o, (v >> 8) & 0xFFu);
}

/* One section's kinds as a palette and packed indices (the header's layout). */
static void put_section(Out *o, const Uint16 *kinds, bool light, const int *heights, int base_y)
{
    Uint8 index_of[KIND_LIMIT];
    Uint16 palette[255];
    int count = 0;
    SDL_memset(index_of, 0xFF, sizeof index_of);
    for (int i = 0; i < SECTION_BLOCKS; i++) {
        const Uint16 k = kinds[i] < KIND_LIMIT ? kinds[i] : (Uint16)(KIND_LIMIT - 1);
        if (index_of[k] == 0xFF && count < 255) {
            index_of[k] = (Uint8)count;
            palette[count++] = k;
        }
    }
    put8(o, (Uint32)count);
    for (int i = 0; i < count; i++) put16(o, palette[i]);
    if (count > 1) {
        const int bits = count <= 16 ? 4 : 8;
        for (int i = 0; i < SECTION_BLOCKS; i += 8 / bits) {
            const Uint8 a = index_of[kinds[i] < KIND_LIMIT ? kinds[i] : KIND_LIMIT - 1];
            if (bits == 8) {
                put8(o, a);
            } else {
                const Uint8 b = index_of[kinds[i + 1] < KIND_LIMIT ? kinds[i + 1] : KIND_LIMIT - 1];
                put8(o, (Uint32)a | ((Uint32)b << 4));
            }
        }
    }
    put8(o, light ? 1u : 0u);
    if (!light) return;
    /* Sky light: 15 above the ground, fading below it; block light: dark,
     * with a glow round each ore (a stand-in for torches). Two blocks a byte. */
    for (int i = 0; i < SECTION_BLOCKS; i += 2) {
        Uint32 pair = 0;
        for (int k = 0; k < 2; k++) {
            const int at = i + k, y = base_y + at / 256, col = at % 256;
            const int under = heights[col] - y;
            const int sky = under < 0 ? 15 : (under > 14 ? 0 : 14 - under);
            pair |= (Uint32)sky << (4 * k);
        }
        put8(o, pair);
    }
    for (int i = 0; i < SECTION_BLOCKS; i += 2) {
        const Uint32 glow = (kinds[i] == K_COAL || kinds[i + 1] == K_COAL) ? 0x77u : 0u;
        put8(o, glow);
    }
}

size_t chunk_sample_blob(Uint64 seed, int cx, int cz, int edits, Uint8 *out, size_t cap)
{
    int heights[256];
    int top = -1000;
    for (int i = 0; i < 256; i++) {
        heights[i] = height_at(seed, block_at(cx, i % 16), block_at(cz, i / 16));
        top = SDL_max(top, heights[i]);
    }
    /* The edits: blocks set near the surface, at places from the column's hash. */
    int edit_at[EDITS_MAX][3];
    const int n_edits = SDL_clamp(edits, 0, EDITS_MAX);
    for (int e = 0; e < n_edits; e++) {
        const Uint32 r = block_hash(seed, cx, e, cz, 11u);
        const int col = (int)(r & 0xFFu);
        edit_at[e][0] = col % 16;
        edit_at[e][2] = col / 16;
        edit_at[e][1] = heights[col] + 1 + (int)((r >> 8) % 6u);
        top = SDL_max(top, edit_at[e][1]);
    }
    Out o = { out, 0, cap, true };
    put8(&o, 'S');
    put8(&o, 'C');
    put8(&o, 1);
    put8(&o, CHUNK_SAMPLE_SECTIONS);
    static _Thread_local Uint16 kinds[SECTION_BLOCKS];   /* 8 KB: one a thread, off the stack */
    for (int s = 0; s < CHUNK_SAMPLE_SECTIONS && o.ok; s++) {
        const int base_y = BOTTOM + s * SIDE;
        bool any_edit = false;
        for (int e = 0; e < n_edits; e++) any_edit |= edit_at[e][1] >= base_y && edit_at[e][1] < base_y + SIDE;
        if (base_y > top && base_y > 0 && !any_edit) {   /* the sky: one kind, no light */
            put8(&o, 1);
            put16(&o, K_AIR);
            put8(&o, 0);
            continue;
        }
        for (int i = 0; i < SECTION_BLOCKS; i++) {
            const int col = i % 256;
            kinds[i] = kind_at(seed, block_at(cx, col % 16), base_y + i / 256, block_at(cz, col / 16), heights[col]);
        }
        for (int e = 0; e < n_edits; e++) {
            const int y = edit_at[e][1] - base_y;
            if (y >= 0 && y < SIDE) kinds[y * 256 + edit_at[e][2] * 16 + edit_at[e][0]] = (Uint16)(K_PLACED + e % 24);
        }
        const bool light = base_y + SIDE > top - 16 && base_y <= top + 16;
        put_section(&o, kinds, light, heights, base_y);
    }
    return o.ok ? o.len : 0;
}
