/* =============================================================================
 * core/poisson.c: the periodic Poisson solver on the CPU (see poisson.h)
 *
 * The density goes into a complex grid (imaginary parts 0) and is
 * transformed forward once (core/fft.h). Each wanted output is then its
 * spectrum times a factor, transformed back:
 *     phi:   G(k) rho_k                       G(k) = poisson_green
 *     g_a:   -i d_a G(k) rho_k                d_a  = poisson_derivative
 * Each output is real (its spectrum is Hermitian: G(k) is even, d_a odd), so
 * its real part is kept. Four inverse transforms at most: on the CPU the
 * simple way; the GPU packs two real outputs into each (gpu_poisson.h).
 * ============================================================================= */

#include "core/poisson.h"

#include <SDL3/SDL.h>
#include "core/fft.h"

bool poisson_grid_ok(const PoissonGrid *g)
{
    if (g == NULL || !fft_size_ok(g->nx, g->ny, g->nz)) return false;
    if (!(g->cell > 0.0)) return false;   /* written so a NaN is refused too */
    return g->scheme == POISSON_SPECTRAL || g->scheme == POISSON_FINITE;
}

double poisson_k2_axis(PoissonScheme scheme, Uint32 k, Uint32 n, double cell)
{
    const double m = (double)fft_mode(k, n);
    if (scheme == POISSON_FINITE) {
        const double s = 2.0 * SDL_sin(SDL_PI_D * m / (double)n) / cell;
        return s * s;
    }
    const double w = 2.0 * SDL_PI_D * m / ((double)n * cell);
    return w * w;
}

double poisson_derivative(PoissonScheme scheme, Uint32 k, Uint32 n, double cell)
{
    if (n > 1 && k == n / 2) return 0.0;   /* the Nyquist wave: no slope a real field can have */
    if (scheme == POISSON_FINITE) {
        /* (f(x + h) - f(x - h)) / (2h) of exp(i w x) is i sin(w h) / h times it. */
        return SDL_sin(2.0 * SDL_PI_D * (double)fft_mode(k, n) / (double)n) / cell;
    }
    return 2.0 * SDL_PI_D * (double)fft_mode(k, n) / ((double)n * cell);
}

double poisson_green(const PoissonGrid *g, Uint32 i, Uint32 j, Uint32 l)
{
    const double k2 = poisson_k2_axis(g->scheme, i, g->nx, g->cell) + poisson_k2_axis(g->scheme, j, g->ny, g->cell) +
                      poisson_k2_axis(g->scheme, l, g->nz, g->cell);
    if (i == 0 && j == 0 && l == 0) return 0.0;   /* the mean: no potential (see poisson.h) */
    return -4.0 * SDL_PI_D * g->G / k2;
}

/* 'out' = the real part of the inverse transform of 'spectrum' times the
 * factor of each mode: G(k), times -i d_axis when axis >= 0. 'work' is a
 * complex grid of the same size, overwritten. */
static bool one_output(const PoissonGrid *g, const double *spectrum, double *work, int axis, double *out)
{
    const Uint32 side[3] = { g->nx, g->ny, g->nz };
    for (Uint32 l = 0; l < g->nz; l++) {
        for (Uint32 j = 0; j < g->ny; j++) {
            for (Uint32 i = 0; i < g->nx; i++) {
                const size_t c = (size_t)i + (size_t)g->nx * ((size_t)j + (size_t)g->ny * l);
                const Uint32 index[3] = { i, j, l };
                const double green = poisson_green(g, i, j, l);
                const double re = spectrum[2 * c] * green, im = spectrum[2 * c + 1] * green;
                if (axis < 0) {
                    work[2 * c] = re;
                    work[2 * c + 1] = im;
                } else {
                    /* -i d (re + i im) = d im - i d re */
                    const double d = poisson_derivative(g->scheme, index[axis], side[axis], g->cell);
                    work[2 * c] = d * im;
                    work[2 * c + 1] = -d * re;
                }
            }
        }
    }
    if (!fft_cpu(work, g->nx, g->ny, g->nz, FFT_INVERSE)) return false;
    const size_t count = (size_t)g->nx * g->ny * g->nz;
    for (size_t c = 0; c < count; c++) out[c] = work[2 * c];
    return true;
}

bool poisson_cpu(const PoissonGrid *g, const double *rho, double *phi, double *gx, double *gy, double *gz)
{
    if (!poisson_grid_ok(g) || rho == NULL) return false;
    const size_t count = (size_t)g->nx * g->ny * g->nz;
    double *spectrum = SDL_malloc(sizeof(double) * 4u * count);   /* OWNED here: two complex grids, freed below */
    if (spectrum == NULL) return false;
    double *work = spectrum + 2u * count;
    for (size_t c = 0; c < count; c++) {
        spectrum[2 * c] = rho[c];
        spectrum[2 * c + 1] = 0.0;
    }
    bool ok = fft_cpu(spectrum, g->nx, g->ny, g->nz, FFT_FORWARD);
    double *outputs[4] = { phi, gx, gy, gz };
    for (int o = 0; o < 4 && ok; o++) {
        if (outputs[o] == NULL) continue;
        ok = one_output(g, spectrum, work, o - 1, outputs[o]);
    }
    SDL_free(spectrum);
    return ok;
}
