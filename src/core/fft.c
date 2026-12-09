/* =============================================================================
 * core/fft.c: the CPU's fast Fourier transform (see fft.h)
 *
 * The method: iterative radix-2 Cooley-Tukey, "decimation in time". The
 * line is first put in BIT-REVERSED order (index 0b0011 swaps with 0b1100
 * for n = 16), then log2 n stages of butterflies join transforms of length
 * 1 into 2, 2 into 4 ... n, in place. Stage with blocks of length 'len':
 * for each block and k < len / 2, with w = exp(-+2 pi i k / len),
 *     u = a[k], v = w * a[k + len / 2],  a[k] = u + v,  a[k + len / 2] = u - v.
 *
 * The twiddles come from a table of exp(-+2 pi i k / n), k < n / 2, each
 * computed directly with cos and sin (not by multiplying w by itself again
 * and again, which piles up rounding): a block of length len uses entry
 * k * (n / len). A strided line (along y or z of a grid) is copied into a
 * contiguous scratch line, transformed, and copied back.
 * ============================================================================= */

#include "core/fft.h"

#include <SDL3/SDL.h>

bool fft_is_pow2(Uint32 n)
{
    return n != 0 && (n & (n - 1)) == 0;   /* a power of two has one bit set: n - 1 clears it */
}

int fft_log2(Uint32 n)
{
    int bits = 0;
    while (n > 1) {
        n >>= 1;
        bits++;
    }
    return bits;
}

bool fft_size_ok(Uint32 nx, Uint32 ny, Uint32 nz)
{
    const Uint32 side[3] = { nx, ny, nz };
    for (int a = 0; a < 3; a++) {
        if (!fft_is_pow2(side[a]) || side[a] > FFT_MAX_SIDE) return false;
    }
    /* Each side is at most 2^12, so the product (at most 2^36) fits a Uint64. */
    return (Uint64)nx * ny * nz <= FFT_MAX_CELLS;
}

int fft_mode(Uint32 k, Uint32 n)
{
    return k < n / 2 || n == 1 ? (int)k : (int)k - (int)n;
}

/* 'bits'-bit reversal of i: bit 0 becomes bit bits-1 and so on. */
static Uint32 reverse_bits(Uint32 i, int bits)
{
    Uint32 r = 0;
    for (int b = 0; b < bits; b++) {
        r = (r << 1) | (i & 1u);
        i >>= 1;
    }
    return r;
}

/* The transform of the contiguous line 'a' (n complex numbers) with the
 * twiddle table 'tw' (n / 2 complex numbers, exp(sign 2 pi i k / n)). */
static void transform_line(double *a, Uint32 n, const double *tw)
{
    const int bits = fft_log2(n);
    for (Uint32 i = 0; i < n; i++) {   /* bit-reversed order: each pair swapped once (j > i) */
        const Uint32 j = reverse_bits(i, bits);
        if (j > i) {
            const double re = a[2 * i], im = a[2 * i + 1];
            a[2 * i] = a[2 * j];
            a[2 * i + 1] = a[2 * j + 1];
            a[2 * j] = re;
            a[2 * j + 1] = im;
        }
    }
    for (Uint32 len = 2; len <= n; len <<= 1) {
        const Uint32 half = len / 2, step = n / len;
        for (Uint32 start = 0; start < n; start += len) {
            for (Uint32 k = 0; k < half; k++) {
                const double wr = tw[2 * k * step], wi = tw[2 * k * step + 1];
                double *u = &a[2 * (start + k)];
                double *v = &a[2 * (start + k + half)];
                const double vr = v[0] * wr - v[1] * wi;   /* w * v, complex */
                const double vi = v[0] * wi + v[1] * wr;
                v[0] = u[0] - vr;
                v[1] = u[1] - vi;
                u[0] += vr;
                u[1] += vi;
            }
        }
    }
}

/* Fills 'tw' with exp(sign 2 pi i k / n) for k < n / 2: the minus sign forward. */
static void fill_twiddles(double *tw, Uint32 n, FftDirection dir)
{
    const double sign = dir == FFT_FORWARD ? -1.0 : 1.0;
    for (Uint32 k = 0; k < n / 2; k++) {
        const double angle = 2.0 * SDL_PI_D * (double)k / (double)n;
        tw[2 * k] = SDL_cos(angle);
        tw[2 * k + 1] = sign * SDL_sin(angle);
    }
}

/* One line of n cells 'stride' apart from data's cell 'base': copied into
 * 'scratch' (2 n doubles), transformed with 'tw', scaled by 'scale' and
 * copied back. */
static void transform_strided(double *data, size_t base, Uint32 n, Uint32 stride, const double *tw, double *scratch,
                              double scale)
{
    for (Uint32 j = 0; j < n; j++) {
        scratch[2 * j] = data[2 * (base + (size_t)j * stride)];
        scratch[2 * j + 1] = data[2 * (base + (size_t)j * stride) + 1];
    }
    transform_line(scratch, n, tw);
    for (Uint32 j = 0; j < n; j++) {
        data[2 * (base + (size_t)j * stride)] = scratch[2 * j] * scale;
        data[2 * (base + (size_t)j * stride) + 1] = scratch[2 * j + 1] * scale;
    }
}

/* Scratch for a line of n: the line (2 n doubles), then its twiddles (n
 * doubles), filled. OWNED by the caller (SDL_free); NULL if memory ran out. */
static double *make_scratch(Uint32 n, FftDirection dir)
{
    double *scratch = SDL_malloc(sizeof(double) * 3u * n);
    if (scratch != NULL) fill_twiddles(scratch + 2u * n, n, dir);
    return scratch;
}

bool fft_cpu_line(double *data, Uint32 n, Uint32 stride, FftDirection dir)
{
    if (data == NULL || stride == 0 || !fft_size_ok(n, 1, 1)) return false;
    if (n == 1) return true;
    double *scratch = make_scratch(n, dir);   /* OWNED here: freed below */
    if (scratch == NULL) return false;
    transform_strided(data, 0, n, stride, scratch + 2u * n, scratch, dir == FFT_INVERSE ? 1.0 / (double)n : 1.0);
    SDL_free(scratch);
    return true;
}

bool fft_cpu(double *data, Uint32 nx, Uint32 ny, Uint32 nz, FftDirection dir)
{
    if (data == NULL || !fft_size_ok(nx, ny, nz)) return false;
    const Uint32 side[3] = { nx, ny, nz };
    const Uint32 stride[3] = { 1, nx, nx * ny };
    const Uint32 count = nx * ny * nz;
    for (int a = 0; a < 3; a++) {
        const Uint32 n = side[a];
        if (n == 1) continue;   /* an axis of one cell: its transform is itself */
        double *scratch = make_scratch(n, dir);   /* OWNED here: freed below */
        if (scratch == NULL) return false;
        const double scale = dir == FFT_INVERSE ? 1.0 / (double)n : 1.0;
        const Uint32 lines = count / n;
        for (Uint32 l = 0; l < lines; l++) {
            /* The line's first cell: l counts the lines with the cells below
             * the axis's stride fastest, then the blocks of stride * n cells. */
            const size_t base = (size_t)(l % stride[a]) + (size_t)(l / stride[a]) * stride[a] * n;
            transform_strided(data, base, n, stride[a], scratch + 2u * n, scratch, scale);
        }
        SDL_free(scratch);
    }
    return true;
}
