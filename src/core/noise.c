/* =============================================================================
 * core/noise.c: smooth "random" fields on a grid that wraps (see noise.h)
 *
 * The arithmetic was first written for a fixed grid of 256; here it serves
 * any power-of-two grid, with the same operations in the same order, so a
 * grid of 256 comes out the same to the last bit.
 * ============================================================================= */

#include "core/noise.h"

#include "core/hash.h"
#include "core/math.h"   /* smoothstepf */

int noise_power_of_two_below(int n, int size)
{
    int p = 1;
    while (p * 2 <= n && p * 2 <= size) p *= 2;
    return p;
}

float noise_wrap_octave(Uint64 seed, int salt, int period, int size, int i, int j)
{
    const int cells = size / period;   /* lattice points across the grid */
    const int li = i / period, lj = j / period;
    const float fx = smoothstepf((float)(i % period) / (float)period);
    const float fz = smoothstepf((float)(j % period) / (float)period);
    /* The four lattice points round the corner; the far ones wrap round
     * to the first ('% cells'), which is what makes the field seamless. */
    const float a = hash_lattice01(seed, salt, li, lj);
    const float b = hash_lattice01(seed, salt, (li + 1) % cells, lj);
    const float c = hash_lattice01(seed, salt, li, (lj + 1) % cells);
    const float d = hash_lattice01(seed, salt, (li + 1) % cells, (lj + 1) % cells);
    const float top = a + (b - a) * fx, bottom = c + (d - c) * fx;
    return top + (bottom - top) * fz;
}

float noise_wrap(Uint64 seed, int salt, int period, int size, int i, int j)
{
    /* 'size - 1' is all ones below the power of two, so '&' keeps the
     * remainder; for a negative i (two's complement) it wraps the right
     * way too: -1 & 255 == 255. */
    return noise_wrap_octave(seed, salt, noise_power_of_two_below(period, size), size, i & (size - 1), j & (size - 1));
}

float noise_wrap_fractal(Uint64 seed, int octaves, int base_period, float roughness, int size, int i, int j)
{
    int period = noise_power_of_two_below(base_period, size);
    float sum = 0.0f, amplitude = 1.0f, total = 0.0f;
    for (int o = 0; o < octaves && period >= 1; o++) {
        sum += noise_wrap_octave(seed, o, period, size, i, j) * amplitude;
        total += amplitude;
        amplitude *= roughness;
        period /= 2;
    }
    return total > 0.0f ? sum / total : 0.0f;
}
