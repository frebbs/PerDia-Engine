/* =============================================================================
 * core/poisson.h: Poisson's equation on a periodic grid, solved by Fourier
 * transform: the gravitational potential (and pull) of a density, on the CPU
 *
 * THE LAW. Newtonian gravity's potential phi obeys POISSON'S EQUATION
 *
 *     laplacian(phi) = 4 pi G rho
 *
 * and the pull on a unit mass (the acceleration) is g = -grad(phi). On a
 * PERIODIC grid (the box repeats forever in every direction, as a piece of
 * a uniform universe does in a cosmological simulation) the Fourier
 * transform turns the Laplacian into a multiply: a wave exp(i k.x) has
 * laplacian -|k|^2 times itself, so wave by wave
 *
 *     phi_k = -4 pi G rho_k / k^2,     g_k = -i k phi_k.
 *
 * k = 0 (the box's mean density) has no answer on a periodic grid (a uniform
 * infinite mass has no finite potential): its mode is set to 0, which is the
 * same as solving for rho minus its mean (the "Jeans swindle" of cosmology:
 * only the departures from the mean pull). The potential's own mean is 0.
 *
 * TWO SCHEMES (PoissonScheme): what "k^2" and "i k" are on a grid.
 *   POISSON_SPECTRAL  the exact wave numbers: k = 2 pi m / L for a wave of m
 *                     cycles across the box L = n * cell. Exact for a field
 *                     the grid resolves; the pull is the exact derivative of
 *                     the potential's waves, with the Nyquist wave (m = -n/2,
 *                     which has no defined slope) given none.
 *   POISSON_FINITE    the grid's own: k^2 is the 7-point Laplacian's (5-point on a plane)
 *                     (2 sin(pi m / n) / cell)^2 summed over the axes, and
 *                     i k the central difference's i sin(2 pi m / n) / cell
 *                     (0 for the Nyquist index, where sin is 0 anyway: set
 *                     exactly, as the float GPU's sin(pi) is not).
 *                     phi is then the EXACT solution of the finite-difference
 *                     equation (the sum of the six neighbours minus six times
 *                     the cell, over cell^2, is 4 pi G (rho - mean); four and
 *                     four times on a plane), and g
 *                     is minus its centred difference: what a particle-mesh
 *                     code usually uses (less ringing round a point mass).
 * Both agree for waves much longer than a cell.
 *
 * A PLANE: nz = 1 solves the same equation in 2D (k_z is 0): the potential of
 * long parallel rods, infinite along z, which grows as the logarithm of the
 * distance. rho is still mass per VOLUME (the rods' density, the same all
 * along z), and phi and g are the rods' 3D potential and pull.
 *
 * UNITS: any, if consistent: 'cell' in a length unit, rho in mass per
 * volume (on a plane too), G in length^3 / (mass time^2): phi comes out
 * in length^2 / time^2 and g in length / time^2.
 *
 * The GPU does the same (render/gpu_poisson.h), in floats, from the same
 * functions' formulas; this is its reference, and enough for a small grid.
 *
 * Pattern: pure functions and one solver on caller-owned arrays. OWNERSHIP:
 * poisson_cpu borrows its arrays and allocates two complex grids of its own
 * for the call (SDL_malloc, freed before it returns).
 *
 * Example (from tests/test_fft.c: the potential and the pull of a density 'rho'):
 *     const PoissonGrid grid = { .nx = WX, .ny = WY, .nz = WZ, .cell = h, .G = G, .scheme = POISSON_FINITE };
 *     CHECK(poisson_cpu(&grid, rho, phi, g[0], g[1], g[2]));   // any output may be NULL: not wanted
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>

/* What k^2 and the derivative are on the grid (see TWO SCHEMES above). */
typedef enum PoissonScheme {
    POISSON_SPECTRAL = 0,
    POISSON_FINITE   = 1,
} PoissonScheme;

/* The grid a density lives on. A plain value the caller fills. */
typedef struct PoissonGrid {
    Uint32        nx, ny, nz;   /* cells along x, y, z: powers of two (fft_size_ok); nz 1 for a plane */
    double        cell;         /* a cell's side, in the caller's length unit (above 0; cells are cubes) */
    double        G;            /* the gravitational constant in the caller's units (1 for "G = 1" units) */
    PoissonScheme scheme;       /* POISSON_SPECTRAL or POISSON_FINITE */
} PoissonGrid;

/* True if 'g' can be solved: a size fft_size_ok takes, a cell above 0, a
 * known scheme. */
bool poisson_grid_ok(const PoissonGrid *g);

/* The contribution of one axis's index k (of n cells) to k^2 under 'scheme':
 * (2 pi m / (n cell))^2 or (2 sin(pi m / n) / cell)^2, m = fft_mode(k, n). */
double poisson_k2_axis(PoissonScheme scheme, Uint32 k, Uint32 n, double cell);

/* The real d with d/dx -> i d for one axis's index k under 'scheme':
 * 2 pi m / (n cell) or sin(2 pi m / n) / cell, and 0 for the Nyquist index
 * n / 2 under both. */
double poisson_derivative(PoissonScheme scheme, Uint32 k, Uint32 n, double cell);

/* The factor that turns rho_k into phi_k for the mode at indices (i, j, l):
 * -4 pi G / k^2, and 0 for k = 0 (the mean). */
double poisson_green(const PoissonGrid *g, Uint32 i, Uint32 j, Uint32 l);

/* Solves for 'rho' (nx * ny * nz reals, x fastest, as core/fft.h's grid):
 * writes the potential into 'phi' and the pull's components into 'gx', 'gy',
 * 'gz' (each nx * ny * nz reals; any of the four may be NULL: not wanted; gz
 * of a plane is all 0). False (nothing written) if poisson_grid_ok refuses
 * 'g', rho is NULL or memory ran out. */
bool poisson_cpu(const PoissonGrid *g, const double *rho, double *phi, double *gx, double *gy, double *gz);
