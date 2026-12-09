/* =============================================================================
 * core/fft.h: the fast Fourier transform on the CPU, in doubles (1D, 2D, 3D)
 *
 * WHAT IT IS. The DISCRETE FOURIER TRANSFORM of n complex numbers x[j] is the
 * n complex numbers
 *
 *     X[k] = sum over j of x[j] * exp(-2 pi i j k / n)          (forward)
 *     x[j] = (1 / n) * sum over k of X[k] * exp(+2 pi i j k / n) (inverse)
 *
 * X[k] says how much of the wave with k cycles across the line is in x.
 * Summed directly that costs n * n multiplies; the FAST Fourier transform
 * (Cooley and Tukey, 1965) gets the same numbers in n * log2(n): a
 * transform of length n is two of length n / 2 (the even and the odd
 * samples) joined by n / 2 "butterflies", u + w v and u - w v, with the
 * TWIDDLE w = exp(-2 pi i k / n). Done again on the halves, log2(n)
 * times, so n must be a power of two. A grid of 2 or 3 dimensions is
 * transformed one axis at a time: every line along x, then along y, then
 * along z (the transform is SEPARABLE).
 *
 * THE CONVENTIONS (the same as the GPU's, render/gpu_fft.h): forward has the
 * minus sign and no factor; the inverse has the plus sign and divides by the
 * number of cells, so forward then inverse gives the field back. Mode k of
 * an axis of n cells is the wave of k cycles for k < n / 2 and of k - n
 * cycles (going the other way) for k >= n / 2: fft_mode turns an index into
 * that signed number.
 *
 * THE DATA. A grid of complex numbers in an array of doubles, each cell two
 * doubles (real, imaginary) side by side, x fastest: cell (x, y, z) is at
 * data[2 * (x + nx * (y + ny * z))]. A 2D grid has nz 1, a 1D line ny and nz
 * 1. Every side is a power of two (1 is one: an axis of 1 is left alone).
 *
 * REAL DATA. A real field is a complex one with the imaginary parts 0; its
 * transform then has X[-k] = conj(X[k]) (it is HERMITIAN). Two real fields
 * a and b can be done for the price of one: transform a + i b, then
 *     A[k] = (Z[k] + conj(Z[-k])) / 2,  B[k] = (Z[k] - conj(Z[-k])) / (2i)
 * and the other way, the inverse of A + i B is a + i b when A and B are
 * both Hermitian (core/poisson.h and render/gpu_poisson.h use that to get
 * two real fields out of one inverse transform).
 *
 * WHY IT IS HERE. It is the REFERENCE the GPU transform (render/gpu_fft.h)
 * is checked against, and useful by itself for a small grid: a host's
 * self-check, a test, a spectrum of a few thousand numbers. Doubles, so its
 * own error (about 1e-16 times log2 n) is far below a float's.
 *
 * Pattern: plain functions on a caller's array, in place. OWNERSHIP: the
 * array is the caller's; a transform allocates one line of scratch and the
 * twiddle table for the call (SDL_malloc, freed before it returns), so it
 * fails only when that fails.
 *
 * Example (from tests/test_fft.c: a cosine of M cycles across N cells turns
 * into two spikes of N / 2, at M and N - M):
 *     for (int j = 0; j < N; j++) {
 *         a[2 * j] = SDL_cos(2.0 * SDL_PI_D * M * j / N);
 *         a[2 * j + 1] = 0.0;
 *     }
 *     CHECK(fft_cpu(a, N, 1, 1, FFT_FORWARD));
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>

/* The longest side a transform takes, and the most cells of a grid: 2^27,
 * 512 x 512 x 512 (the GPU's limits too, render/gpu_fft.h: a grid that big
 * is 1 GiB of float pairs there, 2 GiB of doubles here). */
enum {
    FFT_MAX_SIDE  = 4096,
    FFT_MAX_CELLS = 1 << 27,
};

/* Which way: FORWARD (exp(-...), no factor) or INVERSE (exp(+...), divided by
 * the number of cells). */
typedef enum FftDirection {
    FFT_FORWARD = 0,
    FFT_INVERSE = 1,
} FftDirection;

/* True if n is a power of two (1, 2, 4 ...). */
bool fft_is_pow2(Uint32 n);

/* log2 of a power of two (0 for 1). */
int fft_log2(Uint32 n);

/* True if a grid nx x ny x nz can be transformed: each side a power of two
 * from 1 to FFT_MAX_SIDE, and nx * ny * nz at most FFT_MAX_CELLS. */
bool fft_size_ok(Uint32 nx, Uint32 ny, Uint32 nz);

/* The signed wave number of index k on an axis of n cells: k for k < n / 2,
 * k - n from n / 2 on (so the middle index n / 2, the NYQUIST mode, is
 * -n / 2: the wave that flips sign from each cell to the next). */
int fft_mode(Uint32 k, Uint32 n);

/* Transforms 'n' complex numbers in place, each 'stride' cells after the
 * one before (stride 1: side by side): 2 * n * stride doubles from 'data'
 * are touched. False if n is not a power of two up to FFT_MAX_SIDE or
 * memory ran out (the data is then left as it was). */
bool fft_cpu_line(double *data, Uint32 n, Uint32 stride, FftDirection dir);

/* Transforms the nx x ny x nz grid at 'data' (see THE DATA above) in place,
 * along every axis longer than 1. False if fft_size_ok refuses the size or
 * memory ran out (the data is then left as it was, or for a failure after
 * the first axis, partly transformed: only an allocation can fail there). */
bool fft_cpu(double *data, Uint32 nx, Uint32 ny, Uint32 nz, FftDirection dir);
