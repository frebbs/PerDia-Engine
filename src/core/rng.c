/* =============================================================================
 * core/rng.c: PCG32 by Melissa O'Neill (pcg-random.org), minimal version
 * ============================================================================= */

#include "core/rng.h"

void rng_seed(Rng *rng, Uint64 seed, Uint64 stream)
{
    rng->state = 0;
    rng->inc   = (stream << 1u) | 1u;   /* shift left and set the lowest bit, so it's odd */
    rng_u32(rng);
    rng->state += seed;
    rng_u32(rng);
}

Uint32 rng_u32(Rng *rng)
{
    /* Step a 64-bit LCG, then scramble the OLD state into 32 output bits.
     * All unsigned arithmetic: overflow wraps around, which is exactly
     * what we want (and well defined in C, unlike signed overflow). */
    Uint64 old = rng->state;
    rng->state = old * 6364136223846793005ULL + rng->inc;
    Uint32 xorshifted = (Uint32)(((old >> 18u) ^ old) >> 27u);
    Uint32 rot = (Uint32)(old >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((-rot) & 31u));
}

int rng_range(Rng *rng, int lo, int hi)
{
    if (hi <= lo) {
        return lo;
    }
    /* Map 32 random bits onto 0..span-1 by multiplying and keeping the top
     * 32 bits. This is fairer and faster than '% span'. */
    /* The span is worked out in unsigned arithmetic, where wrapping is well
     * defined: hi - lo as an int would overflow (undefined behaviour) for a
     * range wider than INT_MAX, such as INT_MIN .. INT_MAX. Any hi > lo
     * gives a span that fits in 32 unsigned bits. */
    Uint32 span = (Uint32)hi - (Uint32)lo;
    Uint32 r = (Uint32)(((Uint64)rng_u32(rng) * span) >> 32);
    /* lo + r is in lo .. hi-1, so it fits an int; it is added in 64 bits
     * because r alone may not (r can be above INT_MAX). */
    return (int)((Sint64)lo + (Sint64)r);
}

float rng_float01(Rng *rng)
{
    /* Keep the top 24 bits (a float has 24 bits of precision) and scale by
     * 2^-24, giving an even spread over [0, 1). */
    return (float)(rng_u32(rng) >> 8) * (1.0f / 16777216.0f);
}

float rng_float_range(Rng *rng, float lo, float hi)
{
    return lo + (hi - lo) * rng_float01(rng);
}
