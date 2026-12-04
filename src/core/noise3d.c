/* =============================================================================
 * core/noise3d.c: gradient noise in 3D, in doubles, and its two sums (see noise3d.h)
 *
 * The method is Ken Perlin's "improved noise" (2002): twelve slopes along
 * the edges of a cube, chosen per corner, blended with the quintic
 * 6t^5 - 15t^4 + 10t^3. Where Perlin looks the corner up in a shuffled
 * table of 256 numbers (so his field repeats every 256 units), the corner
 * here is hashed from the seed and its three whole-number coordinates, so
 * every seed is its own field and the repeat is 2^32 units.
 * ============================================================================= */

#include "core/noise3d.h"

#include <SDL3/SDL_stdinc.h>   /* SDL_floor, SDL_fabs */

/* Points beyond this (in units of the cubes) are held at it: the cast of
 * the cube's corner to a 64-bit integer must stay defined. A double at
 * 1e15 still resolves about 0.1 of a unit. */
static const double COORD_LIMIT = 1.0e15;

/* The twelve edge directions of a cube, padded to sixteen with four of them
 * again (Perlin's choice: picking from 16 is one mask of the hash, and the
 * repeats keep the twelve close to evenly used). Each has length sqrt(2). */
static const signed char GRADIENTS[16][3] = {
    { 1, 1, 0 }, { -1, 1, 0 }, { 1, -1, 0 }, { -1, -1, 0 },
    { 1, 0, 1 }, { -1, 0, 1 }, { 1, 0, -1 }, { -1, 0, -1 },
    { 0, 1, 1 }, { 0, -1, 1 }, { 0, 1, -1 }, { 0, -1, -1 },
    { 1, 1, 0 }, { -1, 1, 0 }, { 0, -1, 1 }, { 0, -1, -1 },
};

/* Gradient noise with slopes of length 1 is bounded by sqrt(3/4) in 3D;
 * these slopes are sqrt(2) long, so the raw bound is sqrt(3/2). Multiplying
 * by its inverse, sqrt(2/3), brings the bound to 1. */
static const double SCALE = 0.81649658092772603;

/* Octave o of a sum is moved by o times this (in its own units), so that
 * no two octaves have their corners in the same places (at the origin
 * every octave would otherwise be 0 at once). */
static const double OCTAVE_SHIFT[3] = { 0.6180339887498949, 0.4142135623730950, 0.7320508075688772 };

/* A 64-bit hash of the corner (i, j, k) of the field 'seed'. Each
 * coordinate is taken as its 32-bit pattern ((Uint32) of a negative
 * number is defined: it wraps round), folded in and multiplied by an odd
 * constant, so every input bit moves many output bits; the "splitmix"
 * finish (as core/hash.h's hash_lattice01) spreads them over the rest. */
static Uint64 corner_hash(Uint64 seed, Sint64 i, Sint64 j, Sint64 k)
{
    Uint64 h = seed ^ 0x9E3779B97F4A7C15ull;
    h = (h ^ (Uint64)(Uint32)i) * 0xBF58476D1CE4E5B9ull;
    h = (h ^ (Uint64)(Uint32)j) * 0x94D049BB133111EBull;
    h = (h ^ (Uint64)(Uint32)k) * 0xD6E8FEB86659FD93ull;
    h ^= h >> 31; h *= 0x7FB5D329728EA185ull;
    h ^= h >> 27; h *= 0x81DADEF4BC2DD44Dull;
    h ^= h >> 33;
    return h;
}

/* The corner's slope dotted with the way from the corner to the point
 * (dx, dy, dz): how far up or down that slope the point is. The top four
 * bits of the hash pick the slope (the best mixed of the 64). */
static double corner_dot(Uint64 seed, Sint64 i, Sint64 j, Sint64 k, double dx, double dy, double dz)
{
    const signed char *g = GRADIENTS[corner_hash(seed, i, j, k) >> 60];
    return (double)g[0] * dx + (double)g[1] * dy + (double)g[2] * dz;
}

/* 6t^5 - 15t^4 + 10t^3, written as Perlin does: 0 at 0, 1 at 1, and both
 * its first and second slopes 0 at each end. */
static double fade(double t)
{
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

static double lerp(double a, double b, double t)
{
    return a + (b - a) * t;
}

/* A coordinate held inside COORD_LIMIT, and a NaN made 0 (a NaN compares
 * unequal to itself; casting one to an integer would be undefined). */
static double held(double v)
{
    if (v != v) return 0.0;
    return v > COORD_LIMIT ? COORD_LIMIT : (v < -COORD_LIMIT ? -COORD_LIMIT : v);
}

double noise3d(Uint64 seed, double x, double y, double z)
{
    x = held(x); y = held(y); z = held(z);
    const double fx = SDL_floor(x), fy = SDL_floor(y), fz = SDL_floor(z);
    const Sint64 i = (Sint64)fx, j = (Sint64)fy, k = (Sint64)fz;
    const double dx = x - fx, dy = y - fy, dz = z - fz;   /* 0..1 inside the cube */
    const double u = fade(dx), v = fade(dy), w = fade(dz);
    /* The eight corners, blended along x, then y, then z. */
    const double x00 = lerp(corner_dot(seed, i, j, k, dx, dy, dz), corner_dot(seed, i + 1, j, k, dx - 1.0, dy, dz), u);
    const double x10 = lerp(corner_dot(seed, i, j + 1, k, dx, dy - 1.0, dz), corner_dot(seed, i + 1, j + 1, k, dx - 1.0, dy - 1.0, dz), u);
    const double x01 = lerp(corner_dot(seed, i, j, k + 1, dx, dy, dz - 1.0), corner_dot(seed, i + 1, j, k + 1, dx - 1.0, dy, dz - 1.0), u);
    const double x11 = lerp(corner_dot(seed, i, j + 1, k + 1, dx, dy - 1.0, dz - 1.0),
                            corner_dot(seed, i + 1, j + 1, k + 1, dx - 1.0, dy - 1.0, dz - 1.0), u);
    const double n = lerp(lerp(x00, x10, v), lerp(x01, x11, v), w) * SCALE;
    /* The bound is exact in theory; the clamp only guards the last bit of rounding. */
    return n > 1.0 ? 1.0 : (n < -1.0 ? -1.0 : n);
}

/* Octave o of a sum: its own field (the seed mixed with o by an odd
 * constant) at the point scaled by 'frequency' and shifted. */
static double octave(Uint64 seed, int o, double frequency, double x, double y, double z)
{
    const double shift = (double)o;
    return noise3d(seed + (Uint64)o * 0xA24BAED4963EE407ull,
                   x * frequency + shift * OCTAVE_SHIFT[0],
                   y * frequency + shift * OCTAVE_SHIFT[1],
                   z * frequency + shift * OCTAVE_SHIFT[2]);
}

double noise3d_fbm(Uint64 seed, double x, double y, double z, int octaves, double lacunarity, double gain)
{
    if (octaves > NOISE3D_MAX_OCTAVES) octaves = NOISE3D_MAX_OCTAVES;
    double sum = 0.0, total = 0.0, amplitude = 1.0, frequency = 1.0;
    for (int o = 0; o < octaves; o++) {
        sum += octave(seed, o, frequency, x, y, z) * amplitude;
        total += amplitude;
        amplitude *= gain;
        frequency *= lacunarity;
    }
    return total > 0.0 ? sum / total : 0.0;
}

double noise3d_ridged(Uint64 seed, double x, double y, double z, int octaves, double lacunarity, double gain)
{
    if (octaves > NOISE3D_MAX_OCTAVES) octaves = NOISE3D_MAX_OCTAVES;
    double sum = 0.0, total = 0.0, amplitude = 1.0, frequency = 1.0;
    double weight = 1.0;   /* the crest of the octave before: 1 for the first */
    for (int o = 0; o < octaves; o++) {
        double crest = 1.0 - SDL_fabs(octave(seed, o, frequency, x, y, z));   /* 0..1, 1 on the ridge */
        crest *= crest;
        crest *= weight;
        weight = crest * 2.0 > 1.0 ? 1.0 : crest * 2.0;   /* crest is never below 0 */
        sum += crest * amplitude;
        total += amplitude;
        amplitude *= gain;
        frequency *= lacunarity;
    }
    return total > 0.0 ? sum / total : 0.0;
}
