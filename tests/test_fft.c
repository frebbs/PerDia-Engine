/* =============================================================================
 * tests/test_fft.c: the Fourier transform and the Poisson solver, against
 * known answers, with no GPU
 *
 * core/fft.h (the CPU transform, in doubles): against the DIRECT sums of the
 * discrete Fourier transform (n * n multiplies, the definition itself) in 1D,
 * along a strided line and over 2D and 3D grids; against transforms known by
 * heart (a spike, a single wave); Parseval's theorem (the energy is the same
 * on both sides); forward then inverse gives the field back.
 * core/poisson.h: a single cosine wave's exact potential and pull under both
 * schemes; for the finite scheme, that the potential solves the 7-point
 * difference equation exactly and the pull is its centred difference; a
 * point mass's potential and pull against Newton's -G M / r (with the
 * periodic box's correction).
 * render/gpu_fft.h and render/gpu_poisson.h without a GPU: each axis's plan
 * covers every line once within the shader's limits; a C copy of the
 * shader, fed the plan, the uniforms and the twiddles the GPU gets, against
 * fft_cpu on sizes that reach every branch (its constants read from the
 * shader's text); every call refuses wrong input before recording. The real
 * GPU against the CPU is the FFT lab's check, run where there is a GPU
 * (labs/game/lab_fft.c).
 * ============================================================================= */

#include "test_common.h"

#include <math.h>   /* erf: SDL has none */
#include <SDL3/SDL.h>
#include "core/fft.h"
#include "core/poisson.h"
#include "render/gpu_fft.h"
#include "render/gpu_poisson.h"

/* A repeatable "random" number in -1..1 (a 64-bit LCG; the tests need no better). */
static double rand_pm1(Uint64 *state)
{
    *state = *state * 6364136223846793005ull + 1442695040888963407ull;
    return (double)(*state >> 11) / (double)(1ull << 53) * 2.0 - 1.0;
}

/* The largest |a[i] - b[i]| over 'count' doubles. */
static double max_diff(const double *a, const double *b, size_t count)
{
    double most = 0.0;
    for (size_t i = 0; i < count; i++) most = SDL_max(most, SDL_fabs(a[i] - b[i]));
    return most;
}

/* The direct DFT of a grid: every output cell the sum over every input cell
 * (core/fft.h's definition, both directions, the inverse divided by N). */
static void direct_dft(const double *in, double *out, Uint32 nx, Uint32 ny, Uint32 nz, FftDirection dir)
{
    const double sign = dir == FFT_FORWARD ? -1.0 : 1.0;
    const Uint32 count = nx * ny * nz;
    for (Uint32 k = 0; k < count; k++) {
        const Uint32 kx = k % nx, ky = (k / nx) % ny, kz = k / (nx * ny);
        double re = 0.0, im = 0.0;
        for (Uint32 j = 0; j < count; j++) {
            const Uint32 jx = j % nx, jy = (j / nx) % ny, jz = j / (nx * ny);
            /* The phase in turns, reduced to 0..1 first so the angle stays small. */
            const double turns = SDL_fmod((double)(kx * jx) / nx + (double)(ky * jy) / ny + (double)(kz * jz) / nz, 1.0);
            const double c = SDL_cos(2.0 * SDL_PI_D * turns), s = sign * SDL_sin(2.0 * SDL_PI_D * turns);
            re += in[2 * j] * c - in[2 * j + 1] * s;
            im += in[2 * j] * s + in[2 * j + 1] * c;
        }
        const double scale = dir == FFT_INVERSE ? 1.0 / count : 1.0;
        out[2 * k] = re * scale;
        out[2 * k + 1] = im * scale;
    }
}

/* Powers of two, sizes and the signed modes. */
static void test_sizes(void)
{
    CHECK(fft_is_pow2(1) && fft_is_pow2(4096) && !fft_is_pow2(0) && !fft_is_pow2(6));
    CHECK(fft_log2(1) == 0 && fft_log2(2) == 1 && fft_log2(4096) == 12);
    CHECK(fft_size_ok(1, 1, 1) && fft_size_ok(4096, 4096, 1) && fft_size_ok(512, 512, 512));
    CHECK(!fft_size_ok(8192, 1, 1) && !fft_size_ok(3, 4, 4) && !fft_size_ok(0, 1, 1));
    CHECK(!fft_size_ok(1024, 512, 512) && !fft_size_ok(4096, 4096, 4096));   /* more than FFT_MAX_CELLS */
    CHECK(fft_mode(0, 8) == 0 && fft_mode(3, 8) == 3 && fft_mode(4, 8) == -4 && fft_mode(7, 8) == -1);
    CHECK(fft_mode(0, 1) == 0);
    double one[2] = { 1.0, 0.0 };
    CHECK(!fft_cpu(NULL, 4, 1, 1, FFT_FORWARD) && !fft_cpu(one, 3, 1, 1, FFT_FORWARD));
    CHECK(fft_cpu(one, 1, 1, 1, FFT_FORWARD) && one[0] == 1.0 && one[1] == 0.0);   /* a cell is its own transform */
}

/* Lines of every length to 512 against the direct sum, both ways. */
static void test_against_direct_1d(void)
{
    enum { MOST = 512 };
    static double in[2 * MOST], fast[2 * MOST], slow[2 * MOST];
    Uint64 seed = 7;
    for (Uint32 n = 1; n <= MOST; n *= 2) {
        for (Uint32 i = 0; i < 2 * n; i++) in[i] = rand_pm1(&seed);
        for (int d = 0; d < 2; d++) {
            const FftDirection dir = d == 0 ? FFT_FORWARD : FFT_INVERSE;
            SDL_memcpy(fast, in, sizeof(double) * 2 * n);
            CHECK(fft_cpu(fast, n, 1, 1, dir));
            direct_dft(in, slow, n, 1, 1, dir);
            /* The sums are up to about sqrt(n) in size; allow 1e-13 of that per stage. */
            CHECK(max_diff(fast, slow, 2 * n) < 1e-13 * SDL_sqrt((double)n) * (1 + fft_log2(n)));
        }
    }
}

/* A strided line (every third cell) is transformed as the same numbers side by side. */
static void test_strided_line(void)
{
    enum { N = 64, STRIDE = 3 };
    static double spread[2 * N * STRIDE], packed[2 * N];
    Uint64 seed = 11;
    for (int i = 0; i < 2 * N * STRIDE; i++) spread[i] = rand_pm1(&seed);
    for (int j = 0; j < N; j++) {
        packed[2 * j] = spread[2 * j * STRIDE];
        packed[2 * j + 1] = spread[2 * j * STRIDE + 1];
    }
    const double untouched = spread[2];   /* cell 1 is not on the line */
    CHECK(fft_cpu_line(spread, N, STRIDE, FFT_FORWARD) && fft_cpu(packed, N, 1, 1, FFT_FORWARD));
    double most = 0.0;
    for (int j = 0; j < N; j++) {
        most = SDL_max(most, SDL_fabs(spread[2 * j * STRIDE] - packed[2 * j]));
        most = SDL_max(most, SDL_fabs(spread[2 * j * STRIDE + 1] - packed[2 * j + 1]));
    }
    CHECK(most == 0.0 && spread[2] == untouched);
    CHECK(!fft_cpu_line(spread, N, 0, FFT_FORWARD) && !fft_cpu_line(spread, 48, 1, FFT_FORWARD));
}

/* 2D and 3D grids, some sides 1, against the direct sum over the whole grid. */
static void test_against_direct_grids(void)
{
    static const Uint32 sizes[][3] = { { 8, 4, 1 }, { 1, 16, 1 }, { 4, 1, 8 }, { 8, 4, 2 }, { 16, 8, 4 } };
    static double in[2 * 512], fast[2 * 512], slow[2 * 512];
    Uint64 seed = 23;
    for (size_t s = 0; s < SDL_arraysize(sizes); s++) {
        const Uint32 nx = sizes[s][0], ny = sizes[s][1], nz = sizes[s][2], count = nx * ny * nz;
        for (Uint32 i = 0; i < 2 * count; i++) in[i] = rand_pm1(&seed);
        for (int d = 0; d < 2; d++) {
            const FftDirection dir = d == 0 ? FFT_FORWARD : FFT_INVERSE;
            SDL_memcpy(fast, in, sizeof(double) * 2 * count);
            CHECK(fft_cpu(fast, nx, ny, nz, dir));
            direct_dft(in, slow, nx, ny, nz, dir);
            CHECK(max_diff(fast, slow, 2 * count) < 1e-12);
        }
    }
}

/* Transforms known by heart: a spike at 0 is every wave equally (all 1); a
 * spike at j0 is the waves turned by exp(-2 pi i k j0 / n); a cosine of m
 * cycles is two spikes of n / 2, at m and at n - m. */
static void test_known(void)
{
    enum { N = 64, J0 = 5, M = 3 };
    static double a[2 * N];
    SDL_zeroa(a);
    a[0] = 1.0;
    CHECK(fft_cpu(a, N, 1, 1, FFT_FORWARD));
    double most = 0.0;
    for (int k = 0; k < N; k++) most = SDL_max(most, SDL_fabs(a[2 * k] - 1.0) + SDL_fabs(a[2 * k + 1]));
    CHECK(most < 1e-15);

    SDL_zeroa(a);
    a[2 * J0] = 1.0;
    CHECK(fft_cpu(a, N, 1, 1, FFT_FORWARD));
    most = 0.0;
    for (int k = 0; k < N; k++) {
        const double angle = -2.0 * SDL_PI_D * k * (double)J0 / (double)N;
        most = SDL_max(most, SDL_fabs(a[2 * k] - SDL_cos(angle)) + SDL_fabs(a[2 * k + 1] - SDL_sin(angle)));
    }
    CHECK(most < 1e-14);

    for (int j = 0; j < N; j++) {
        a[2 * j] = SDL_cos(2.0 * SDL_PI_D * (double)M * j / (double)N);
        a[2 * j + 1] = 0.0;
    }
    CHECK(fft_cpu(a, N, 1, 1, FFT_FORWARD));
    most = 0.0;
    for (int k = 0; k < N; k++) {
        const double want = (k == M || k == N - M) ? (double)N / 2.0 : 0.0;
        most = SDL_max(most, SDL_fabs(a[2 * k] - want) + SDL_fabs(a[2 * k + 1]));
    }
    CHECK(most < 1e-13);
}

/* Parseval: sum |x|^2 = (1 / N) sum |X|^2; and forward then inverse is the field. */
static void test_parseval_round_trip(void)
{
    enum { NX = 32, NY = 16, NZ = 8, COUNT = NX * NY * NZ };
    static double in[2 * COUNT], a[2 * COUNT];
    Uint64 seed = 99;
    for (int i = 0; i < 2 * COUNT; i++) in[i] = rand_pm1(&seed);
    SDL_memcpy(a, in, sizeof a);
    CHECK(fft_cpu(a, NX, NY, NZ, FFT_FORWARD));
    double field = 0.0, spectrum = 0.0;
    for (int i = 0; i < 2 * COUNT; i++) {
        field += in[i] * in[i];
        spectrum += a[i] * a[i];
    }
    CHECK(SDL_fabs(field - spectrum / (double)COUNT) < 1e-12 * field);
    CHECK(fft_cpu(a, NX, NY, NZ, FFT_INVERSE));
    CHECK(max_diff(a, in, 2 * COUNT) < 1e-14);
}

/* The 3D cosine wave A cos(theta), theta = 2 pi (mx x / Lx + my y / Ly + mz z / Lz),
 * at cell c of an NX x NY x NZ grid, and theta itself. */
enum { WX = 32, WY = 16, WZ = 8, WCOUNT = WX * WY * WZ };
static double wave_theta(int c, const int m[3])
{
    const int x = c % WX, y = (c / WX) % WY, z = c / (WX * WY);
    return 2.0 * SDL_PI_D * ((double)m[0] * x / (double)WX + (double)m[1] * y / (double)WY + (double)m[2] * z / (double)WZ);
}

/* A single wave of density: its potential is C cos(theta) with C = -4 pi G A / k^2,
 * its pull C k sin(theta), exactly, with k^2 and k the scheme's. */
static void test_poisson_wave(void)
{
    static double rho[WCOUNT], phi[WCOUNT], g[3][WCOUNT];
    const int m[3] = { 3, -2, 1 };
    const double A = 0.7;
    for (int c = 0; c < WCOUNT; c++) rho[c] = A * SDL_cos(wave_theta(c, m));
    for (int s = 0; s < 2; s++) {
        const PoissonGrid grid = { .nx = WX, .ny = WY, .nz = WZ, .cell = 0.5, .G = 2.0,
                                   .scheme = s == 0 ? POISSON_SPECTRAL : POISSON_FINITE };
        CHECK(poisson_cpu(&grid, rho, phi, g[0], g[1], g[2]));
        const Uint32 side[3] = { WX, WY, WZ };
        double k2 = 0.0, d[3];
        for (int a = 0; a < 3; a++) {
            const Uint32 index = (Uint32)((m[a] + (int)side[a]) % (int)side[a]);
            k2 += poisson_k2_axis(grid.scheme, index, side[a], grid.cell);
            d[a] = poisson_derivative(grid.scheme, index, side[a], grid.cell);
        }
        if (s == 0) {   /* the spectral scheme's numbers are the continuous ones */
            const double kx = 2.0 * SDL_PI_D * 3 / ((double)WX * 0.5), ky = -2.0 * SDL_PI_D * 2 / ((double)WY * 0.5);
            const double kz = 2.0 * SDL_PI_D / ((double)WZ * 0.5);
            CHECK(SDL_fabs(k2 - (kx * kx + ky * ky + kz * kz)) < 1e-12 && SDL_fabs(d[1] - ky) < 1e-12);
        }
        const double C = -4.0 * SDL_PI_D * grid.G * A / k2;
        double most = 0.0;
        for (int c = 0; c < WCOUNT; c++) {
            const double th = wave_theta(c, m);
            most = SDL_max(most, SDL_fabs(phi[c] - C * SDL_cos(th)));
            for (int a = 0; a < 3; a++) most = SDL_max(most, SDL_fabs(g[a][c] - C * d[a] * SDL_sin(th)));
        }
        CHECK(most < 1e-12 * SDL_fabs(C) * 10.0);
    }
}

/* The finite scheme solves the grid's own equation exactly: the 7-point
 * Laplacian of phi is 4 pi G (rho - mean), and g is minus phi's centred
 * difference, for any density. */
static void test_poisson_finite_exact(void)
{
    static double rho[WCOUNT], phi[WCOUNT], g[3][WCOUNT];
    Uint64 seed = 5;
    double mean = 0.0;
    for (int c = 0; c < WCOUNT; c++) {
        rho[c] = rand_pm1(&seed) + 1.0;
        mean += rho[c] / (double)WCOUNT;
    }
    const double h = 0.25, G = 1.5;
    const PoissonGrid grid = { .nx = WX, .ny = WY, .nz = WZ, .cell = h, .G = G, .scheme = POISSON_FINITE };
    CHECK(poisson_cpu(&grid, rho, phi, g[0], g[1], g[2]));
    const int side[3] = { WX, WY, WZ }, step[3] = { 1, WX, WX * WY };
    double worst_lap = 0.0, worst_grad = 0.0;
    for (int c = 0; c < WCOUNT; c++) {
        const int at[3] = { c % WX, (c / WX) % WY, c / (WX * WY) };
        double lap = -6.0 * phi[c];
        for (int a = 0; a < 3; a++) {
            const int up = c + (((at[a] + 1) % side[a]) - at[a]) * step[a];               /* wrapping round */
            const int down = c + (((at[a] + side[a] - 1) % side[a]) - at[a]) * step[a];
            lap += phi[up] + phi[down];
            worst_grad = SDL_max(worst_grad, SDL_fabs(g[a][c] + (phi[up] - phi[down]) / (2.0 * h)));
        }
        worst_lap = SDL_max(worst_lap, SDL_fabs(lap / (h * h) - 4.0 * SDL_PI_D * G * (rho[c] - mean)));
    }
    CHECK(worst_lap < 1e-9 && worst_grad < 1e-9);
    /* The Nyquist index has no slope under either scheme: exactly 0. */
    CHECK(poisson_derivative(POISSON_FINITE, 4, 8, h) == 0.0 && poisson_derivative(POISSON_SPECTRAL, 4, 8, h) == 0.0);
    CHECK(poisson_derivative(POISSON_FINITE, 1, 2, h) == 0.0 && poisson_derivative(POISSON_FINITE, 0, 1, h) == 0.0);
}

/* Newton near a small mass in the periodic box. The mass is a Gaussian
 * ball of width 'sigma' cells (0: all in one cell, a point), whose potential
 * alone is -G M erf(x) / r, x = r / (sqrt(2) sigma): Newton's -G M / r a few
 * widths out. With the box's mean taken out (core/poisson.h) and its images,
 * phi(r) = that - (2 pi / 3) G (M / L^3) r^2 + const + (terms of order
 * r^4 / L^5, small within L / 4 of the mass), so the pull along r is
 *     -G M / r^2 (erf(x) - 2 x exp(-x^2) / sqrt(pi)) + (4 pi / 3) G M r / L^3.
 * Measured from 'near' to L / 4 out, along an axis and two diagonals: the
 * worst relative error of the pull, and of the potential's differences
 * from its value furthest out. */
enum { PN = 64, PCOUNT = PN * PN * PN };
static void small_mass_errors(PoissonScheme scheme, double sigma, double near, double *pull_error,
                              double *potential_error)
{
    static double rho[PCOUNT], phi[PCOUNT], g[3][PCOUNT];
    const int mid = PN / 2;
    const double M = 1.0, G = 1.0, L = PN, far = PN / 4;
    double total = 0.0;
    for (int c = 0; c < PCOUNT; c++) {
        const double dx = c % PN - mid, dy = (c / PN) % PN - mid, dz = c / (PN * PN) - mid;
        const double r2 = dx * dx + dy * dy + dz * dz;
        rho[c] = sigma > 0.0 ? SDL_exp(-r2 / (2.0 * sigma * sigma)) : (r2 == 0.0 ? 1.0 : 0.0);
        total += rho[c];
    }
    for (int c = 0; c < PCOUNT; c++) rho[c] *= M / total;   /* cells of side 1: density = mass in the cell */
    const PoissonGrid grid = { .nx = PN, .ny = PN, .nz = PN, .cell = 1.0, .G = G, .scheme = scheme };
    CHECK(poisson_cpu(&grid, rho, phi, g[0], g[1], g[2]));
    static const int dirs[3][3] = { { 1, 0, 0 }, { 1, 1, 0 }, { 1, 1, 1 } };
    *pull_error = 0.0;
    *potential_error = 0.0;
    for (int d = 0; d < 3; d++) {
        const double unit = SDL_sqrt((double)(dirs[d][0] + dirs[d][1] + dirs[d][2]));
        double phi_ref = 0.0, want_ref = 0.0;
        bool have_ref = false;
        for (int s = (int)(far / unit); s >= 1; s--) {   /* the furthest first: the potential's reference */
            const double r = s * unit;
            if (r < near) break;
            const int c = (mid + s * dirs[d][0]) + PN * ((mid + s * dirs[d][1]) + PN * (mid + s * dirs[d][2]));
            const double x = sigma > 0.0 ? r / (SDL_sqrt(2.0) * sigma) : 100.0;
            const double inside = erf(x), shell = 2.0 * x * SDL_exp(-x * x) / SDL_sqrt(SDL_PI_D);
            const double want_phi = -G * M * inside / r - (2.0 * SDL_PI_D / 3.0) * G * M * r * r / (L * L * L);
            const double want_pull = -G * M / (r * r) * (inside - shell) + (4.0 * SDL_PI_D / 3.0) * G * M * r / (L * L * L);
            const double pull = (g[0][c] * dirs[d][0] + g[1][c] * dirs[d][1] + g[2][c] * dirs[d][2]) / unit;
            *pull_error = SDL_max(*pull_error, SDL_fabs(pull - want_pull) / SDL_fabs(want_pull));
            if (!have_ref) {
                phi_ref = phi[c];
                want_ref = want_phi;
                have_ref = true;
            } else {
                const double got = phi[c] - phi_ref, want = want_phi - want_ref;
                *potential_error = SDL_max(*potential_error, SDL_fabs(got - want) / SDL_fabs(want));
            }
        }
    }
}

/* A Gaussian ball 1.5 cells wide, from 3 cells out, under both schemes; and
 * a true point (one cell) under the finite scheme from 8 cells out, where
 * the grid's own shape no longer shows. (The spectral scheme's pull of a
 * single-cell point rings from cell to cell along the axes: a spike holds
 * every wave the grid has, and the exact derivative of the shortest ones
 * flips sign each cell. Spread the mass first, as a particle mesh does.) */
static void test_poisson_small_mass(void)
{
    double pull[3], phi[3];
    small_mass_errors(POISSON_SPECTRAL, 1.5, 3.0, &pull[0], &phi[0]);
    small_mass_errors(POISSON_FINITE, 1.5, 3.0, &pull[1], &phi[1]);
    small_mass_errors(POISSON_FINITE, 0.0, 8.0, &pull[2], &phi[2]);
    printf("  a small mass against Newton, worst relative error: ball (spectral) pull %.4f potential %.4f, "
           "ball (finite) pull %.4f potential %.4f, point (finite, 8 cells on) pull %.4f potential %.4f\n",
           pull[0], phi[0], pull[1], phi[1], pull[2], phi[2]);
    /* Measured: 1.3% and 1.1% (what is left is mostly the images' terms the
     * formula leaves out, largest at L / 4), 4.1% and 0.8% (the 7-point
     * Laplacian's error on a ball 1.5 cells wide, along the axes), 2.9% and
     * 0.8%. The limits are about 1.5 times those. */
    CHECK(pull[0] < 0.02 && phi[0] < 0.02);
    CHECK(pull[1] < 0.06 && phi[1] < 0.02);
    CHECK(pull[2] < 0.045 && phi[2] < 0.02);
}


/* GLSL's bitfieldReverse: bit 0 to bit 31 and so on. */
static Uint32 reverse32(Uint32 v)
{
    Uint32 r = 0;
    for (int b = 0; b < 32; b++) {
        r = (r << 1) | (v & 1u);
        v >>= 1;
    }
    return r;
}

/* ---- The GPU transform's shader, run on the CPU ----------------------------
 * tests have no GPU, so the shader's index arithmetic is checked here: a C
 * copy of engine_fft_lines.glsl's main() (which cell each element is, the
 * bit-reversed load with the real-input flag, the radix-2 first stage when
 * log2 n is odd, the radix-4 stages and their twiddle indices, the store
 * with its factor), run group by group with the shader's barriers between
 * stages (each stage's butterflies touch disjoint elements, so running a
 * group's threads one after another gives the same result). It reads what
 * the GPU is given: the plan (gpu_fft_plan_axis), the uniform block
 * (gpu_fft_uniforms) and the twiddle table (gpu_fft_twiddles), the same
 * functions gpu_fft_run and gpu_fft_init use. HOW THE COPY IS KEPT EQUAL:
 * test_shader_constants reads the shader's text and fails if its constants
 * (the twiddle circle, the threads, the two tiles) or its uniform block
 * differ from the C side; the statements below are a line-for-line copy of
 * the shader's and must be changed with it (the FFT lab's check compares
 * the real shader with the CPU wherever there is a GPU). */

static float g_twiddles[FFT_MAX_SIDE];
static double g_line[GPU_FFT_TILE_LONG][2];

/* cell_of in the shader: element e of the tile from line l0, and its place (b, j). */
static Uint32 emu_cell_of(const GpuFftUniforms *u, Uint32 e, Uint32 l0, Uint32 *b, Uint32 *j)
{
    const Uint32 n = u->shape[0], bits = u->shape[1], stride = u->shape[2];
    if (stride == 1u) {
        *b = e >> bits;
        *j = e & (n - 1u);
    } else {
        *b = e & (u->shape[3] - 1u);
        *j = e >> u->more[3];
    }
    const Uint32 l = l0 + *b;
    const Uint32 first = (l & (stride - 1u)) + (l >> u->more[2]) * stride * n;
    return first + *j * stride;
}

/* twiddle(i) in the shader, as doubles. */
static void emu_twiddle(const GpuFftUniforms *u, Uint32 i, double w[2])
{
    w[0] = g_twiddles[2 * i];
    w[1] = u->more[0] != 0u ? -(double)g_twiddles[2 * i + 1] : (double)g_twiddles[2 * i + 1];
}

static void emu_mul(const double a[2], const double b[2], double out[2])
{
    const double re = a[0] * b[0] - a[1] * b[1], im = a[0] * b[1] + a[1] * b[0];
    out[0] = re;
    out[1] = im;
}

/* The radix-4 stages of one group, the shader's second loop. */
static void emu_radix4(const GpuFftUniforms *u, Uint32 tile, Uint32 done)
{
    const Uint32 n = u->shape[0], bits = u->shape[1];
    for (; done < bits; done += 2u) {
        const Uint32 h = 1u << done, quads = n >> 2u;
        for (Uint32 t = 0; t < tile >> 2u; t++) {
            const Uint32 b = t >> (bits - 2u), r = t & (quads - 1u), k = r & (h - 1u);
            const Uint32 i0 = b * n + ((r >> done) << (done + 2u)) + k;
            double w1[2], w2[2], w3[2], t1[2], t3[2], b0[2], b1[2], b2[2], b3[2], u2[2], u3[2];
            emu_twiddle(u, k * (FFT_MAX_SIDE >> (done + 1u)), w1);
            emu_twiddle(u, k * (FFT_MAX_SIDE >> (done + 2u)), w2);
            emu_twiddle(u, (k + h) * (FFT_MAX_SIDE >> (done + 2u)), w3);
            double *a0 = g_line[i0], *a1 = g_line[i0 + h], *a2 = g_line[i0 + 2u * h], *a3 = g_line[i0 + 3u * h];
            emu_mul(w1, a1, t1);
            emu_mul(w1, a3, t3);
            for (int c = 0; c < 2; c++) {
                b0[c] = a0[c] + t1[c];
                b1[c] = a0[c] - t1[c];
                b2[c] = a2[c] + t3[c];
                b3[c] = a2[c] - t3[c];
            }
            emu_mul(w2, b2, u2);
            emu_mul(w3, b3, u3);
            for (int c = 0; c < 2; c++) {
                a0[c] = b0[c] + u2[c];
                a2[c] = b0[c] - u2[c];
                a1[c] = b1[c] + u3[c];
                a3[c] = b1[c] - u3[c];
            }
        }
    }
}

/* One group of the shader on 'data' (complex doubles). */
static void emu_group(const GpuFftUniforms *u, double *data, Uint32 group)
{
    const Uint32 n = u->shape[0], bits = u->shape[1], tile = n * u->shape[3], l0 = group * u->shape[3];
    for (Uint32 e = 0; e < tile; e++) {
        Uint32 b, j;
        const Uint32 cell = emu_cell_of(u, e, l0, &b, &j);
        const Uint32 at = b * n + (reverse32(j) >> (32u - bits));
        g_line[at][0] = data[2 * cell];
        g_line[at][1] = u->factor[1] != 0.0f ? 0.0 : data[2 * cell + 1];
    }
    Uint32 done = 0;
    if ((bits & 1u) == 1u) {
        for (Uint32 t = 0; t < tile >> 1u; t++) {
            const Uint32 i0 = t << 1u;
            for (int c = 0; c < 2; c++) {
                const double a = g_line[i0][c], v = g_line[i0 + 1u][c];
                g_line[i0][c] = a + v;
                g_line[i0 + 1u][c] = a - v;
            }
        }
        done = 1u;
    }
    emu_radix4(u, tile, done);
    for (Uint32 e = 0; e < tile; e++) {
        Uint32 b, j;
        const Uint32 cell = emu_cell_of(u, e, l0, &b, &j);
        data[2 * cell] = g_line[b * n + j][0] * u->factor[0];
        data[2 * cell + 1] = g_line[b * n + j][1] * u->factor[0];
    }
}

/* gpu_fft_run's loop over the axes, with the shader run on the CPU. */
static void emu_run(double *data, Uint32 nx, Uint32 ny, Uint32 nz, FftDirection dir, bool real_input)
{
    bool first = true;
    for (int axis = 0; axis < 3; axis++) {
        GpuFftPass p;
        if (!gpu_fft_plan_axis(nx, ny, nz, axis, dir, &p)) continue;
        GpuFftUniforms u;
        gpu_fft_uniforms(&p, real_input && first, &u);
        first = false;
        CHECK(p.n * p.lines <= (p.long_tile ? (Uint32)GPU_FFT_TILE_LONG : (Uint32)GPU_FFT_TILE_SHORT));
        for (Uint32 gy = 0; gy < p.groups_y; gy++) {
            for (Uint32 gx = 0; gx < p.groups_x; gx++) emu_group(&u, data, gx + gy * u.more[1]);
        }
    }
}

/* The shader's copy against fft_cpu, both ways, on the sizes that reach
 * every branch: odd and even log2 n, the long tile along x and across,
 * strides, sides of 1, tiles of one line and of many; and the real input
 * (the imaginary parts full of noise, read as 0). */
static void test_shader_copy(void)
{
    static const Uint32 sizes[][3] = { { 2, 1, 1 }, { 4, 1, 1 }, { 8, 1, 1 }, { 2048, 1, 1 }, { 4096, 1, 1 },
                                       { 4096, 2, 1 }, { 2, 4096, 1 }, { 1, 2048, 2 }, { 8, 4, 2 }, { 4, 8, 16 },
                                       { 2, 2, 2 }, { 32, 1, 128 }, { 16, 512, 1 }, { 1, 1, 2048 } };
    enum { MOST = 16 * 512 };
    static double in[2 * MOST], emu[2 * MOST], cpu[2 * MOST];
    gpu_fft_twiddles(g_twiddles);
    Uint64 seed = 41;
    for (size_t s = 0; s < SDL_arraysize(sizes); s++) {
        const Uint32 nx = sizes[s][0], ny = sizes[s][1], nz = sizes[s][2], count = nx * ny * nz;
        CHECK(count <= MOST);
        for (Uint32 i = 0; i < 2 * count; i++) in[i] = rand_pm1(&seed);
        for (int d = 0; d < 3; d++) {   /* forward, inverse, forward of real input */
            const FftDirection dir = d == 1 ? FFT_INVERSE : FFT_FORWARD;
            SDL_memcpy(emu, in, sizeof(double) * 2 * count);
            SDL_memcpy(cpu, in, sizeof(double) * 2 * count);
            if (d == 2) {
                for (Uint32 i = 0; i < count; i++) cpu[2 * i + 1] = 0.0;
            }
            emu_run(emu, nx, ny, nz, dir, d == 2);
            CHECK(fft_cpu(cpu, nx, ny, nz, dir));
            /* The twiddles are floats (6e-8 each), the rest doubles. */
            double most = 0.0;
            for (Uint32 i = 0; i < 2 * count; i++) most = SDL_max(most, SDL_fabs(cpu[i]));
            const double err = max_diff(emu, cpu, 2 * count) / most;
            if (!(err < 1e-6)) printf("  shader copy %ux%ux%u, %d: error %.2e\n", nx, ny, nz, d, err);
            CHECK(err < 1e-6);
        }
    }
}

/* The shader's text holds the constants the C side (and its copy above)
 * uses: the twiddle circle, the threads, the two tiles, the uniform block's
 * fields in order, the real-input test. */
static void test_shader_constants(void)
{
    char *glsl = SDL_LoadFile(PERDIA_SOURCE_DIR "/assets/shaders/engine_fft_lines.glsl", NULL);
    char *short_comp = SDL_LoadFile(PERDIA_SOURCE_DIR "/assets/shaders/engine_fft_lines.comp", NULL);
    char *long_comp = SDL_LoadFile(PERDIA_SOURCE_DIR "/assets/shaders/engine_fft_lines_long.comp", NULL);
    CHECK(glsl != NULL && short_comp != NULL && long_comp != NULL);
    if (glsl != NULL && short_comp != NULL && long_comp != NULL) {
        char want[96];
        snprintf(want, sizeof want, "const uint MAX_SIDE = %uu;", (unsigned)FFT_MAX_SIDE);
        CHECK(SDL_strstr(glsl, want) != NULL);
        snprintf(want, sizeof want, "const uint THREADS = %uu;", (unsigned)GPU_FFT_THREADS);
        CHECK(SDL_strstr(glsl, want) != NULL);
        snprintf(want, sizeof want, "layout(local_size_x = %u) in;", (unsigned)GPU_FFT_THREADS);
        CHECK(SDL_strstr(glsl, want) != NULL);
        snprintf(want, sizeof want, "#define FFT_TILE %uu", (unsigned)GPU_FFT_TILE_SHORT);
        CHECK(SDL_strstr(short_comp, want) != NULL);
        snprintf(want, sizeof want, "#define FFT_TILE %uu", (unsigned)GPU_FFT_TILE_LONG);
        CHECK(SDL_strstr(long_comp, want) != NULL);
        const char *shape = SDL_strstr(glsl, "uvec4 shape;"), *more = SDL_strstr(glsl, "uvec4 more;");
        const char *factor = SDL_strstr(glsl, "vec4  factor;");
        CHECK(shape != NULL && more != NULL && factor != NULL && shape < more && more < factor);
        CHECK(sizeof(GpuFftUniforms) == 48);   /* std140: uvec4, uvec4, vec4 */
        CHECK(SDL_strstr(glsl, "if (factor.y != 0.0) v.y = 0.0;") != NULL);
    }
    SDL_free(glsl);
    SDL_free(short_comp);
    SDL_free(long_comp);
}

/* Each axis's plan: every line in exactly one tile, a tile within the shared
 * memory, a dispatch any GPU takes, the inverse's factor. */
static void test_gpu_plan(void)
{
    static const Uint32 sizes[][3] = { { 4096, 1, 1 }, { 2, 1, 1 }, { 4096, 4096, 1 }, { 64, 64, 64 }, { 512, 512, 512 },
                                       { 8, 4096, 2 }, { 1, 1, 64 }, { 256, 2, 256 } };
    for (size_t s = 0; s < SDL_arraysize(sizes); s++) {
        const Uint32 nx = sizes[s][0], ny = sizes[s][1], nz = sizes[s][2];
        const Uint32 side[3] = { nx, ny, nz };
        for (int axis = 0; axis < 3; axis++) {
            GpuFftPass p;
            const bool planned = gpu_fft_plan_axis(nx, ny, nz, axis, FFT_INVERSE, &p);
            CHECK(planned == (side[axis] > 1));
            if (!planned) continue;
            const Uint64 lines_run = (Uint64)p.groups_x * p.groups_y * p.lines;
            CHECK(lines_run * p.n == (Uint64)nx * ny * nz);
            const Uint32 tile = p.long_tile ? GPU_FFT_TILE_LONG : GPU_FFT_TILE_SHORT;
            CHECK(p.n * p.lines <= tile && p.long_tile == (p.n > GPU_FFT_TILE_SHORT));
            CHECK(p.groups_x <= 65535 && p.groups_y <= 65535);
            CHECK((1u << p.log2_n) == p.n && (1u << p.log2_lines) == p.lines && (1u << p.log2_stride) == p.stride);
            CHECK(p.inverse == 1 && SDL_fabsf(p.factor * (float)p.n - 1.0f) < 1e-6f);
        }
    }
    GpuFftPass p;
    CHECK(gpu_fft_plan_axis(64, 64, 64, 2, FFT_FORWARD, &p) && p.stride == 4096 && p.lines == 16 && p.factor == 1.0f);
    CHECK(!gpu_fft_plan_axis(48, 1, 1, 0, FFT_FORWARD, &p) && p.n == 0);
    CHECK(!gpu_fft_plan_axis(64, 1, 1, 3, FFT_FORWARD, &p));
    CHECK(gpu_fft_bytes(512, 512, 512) == 1u << 30 && gpu_fft_bytes(256, 256, 256) == 128u << 20);
    CHECK(gpu_fft_bytes(1024, 512, 512) == 0 && gpu_fft_bytes(3, 1, 1) == 0);
}

/* With no device, every maker refuses and zeroes what it fills in. Given a
 * command buffer (a made-up address, never used), every run refuses BEFORE
 * recording anything when what it is given is wrong: nothing made, no buffer,
 * a size refused, a long line with no long-line shader, the field given as
 * the force. (With no command buffer they return at once: the frame without
 * a GPU.) */
static void test_gpu_refusals(void)
{
    GpuFft f;
    SDL_memset(&f, 0xab, sizeof f);   /* garbage first: init must zero it */
    CHECK(!gpu_fft_init(&f, NULL) && f.lines.pipeline == NULL && f.twiddles == NULL);
    CHECK(gpu_fft_buffer(NULL, 64, 64, 1, "test") == NULL && gpu_fft_buffer(NULL, 3, 1, 1, "test") == NULL);
    GpuPoisson p;
    SDL_memset(&p, 0xab, sizeof p);
    CHECK(!gpu_poisson_init(&p, NULL) && p.green.pipeline == NULL && p.spare == NULL);

    int fake[4];
    SDL_GPUCommandBuffer *cmd = (SDL_GPUCommandBuffer *)&fake[0];
    SDL_GPUBuffer *buffer = (SDL_GPUBuffer *)&fake[1], *other = (SDL_GPUBuffer *)&fake[2];
    const PoissonGrid grid = { .nx = 8, .ny = 8, .nz = 8, .cell = 1.0, .G = 1.0, .scheme = POISSON_FINITE };
    CHECK(!gpu_fft_run(&f, cmd, buffer, 64, 1, 1, FFT_FORWARD));   /* nothing made */
    CHECK(!gpu_poisson_solve(&p, cmd, &grid, buffer, other));
    /* A transform "made" without its long-line shader (a GPU with 16 KB of
     * shared memory): lines of up to 1024 are taken, longer ones refused. */
    GpuFft short_only = { .lines = { .pipeline = (SDL_GPUComputePipeline *)&fake[3] }, .twiddles = other };
    CHECK(gpu_fft_supports(&short_only, 1024, 1024, 1) && gpu_fft_supports(&short_only, 2, 512, 64));
    CHECK(!gpu_fft_supports(&short_only, 2048, 1, 1) && !gpu_fft_supports(&short_only, 1, 1, 4096));
    CHECK(!gpu_fft_supports(&short_only, 3, 1, 1) && !gpu_fft_supports(NULL, 8, 1, 1));
    CHECK(!gpu_fft_run(&short_only, cmd, buffer, 2048, 1, 1, FFT_FORWARD));
    CHECK(!gpu_fft_run_real(&short_only, cmd, buffer, 1, 4096, 1));
    CHECK(!gpu_fft_run(&short_only, cmd, NULL, 64, 1, 1, FFT_FORWARD));    /* no buffer */
    CHECK(!gpu_fft_run(&short_only, cmd, buffer, 48, 1, 1, FFT_FORWARD));  /* a size refused */
    GpuPoisson half = { .fft = short_only, .green = { .pipeline = (SDL_GPUComputePipeline *)&fake[3] }, .spare = other };
    CHECK(!gpu_poisson_solve(&half, cmd, &grid, buffer, buffer));   /* the field as the force */
    CHECK(!gpu_poisson_solve(&half, cmd, &grid, NULL, other));
    const PoissonGrid long_line = { .nx = 2048, .ny = 2, .nz = 1, .cell = 1.0, .G = 1.0, .scheme = POISSON_FINITE };
    CHECK(!gpu_poisson_solve(&half, cmd, &long_line, buffer, other));

    gpu_fft_release(&f, NULL);
    gpu_poisson_release(&p, NULL);
    CHECK(f.twiddles == NULL && p.spare == NULL);
    PoissonGrid bad = grid;
    CHECK(poisson_grid_ok(&grid) && !poisson_grid_ok(NULL));
    bad.cell = 0.0;
    CHECK(!poisson_grid_ok(&bad));
    bad = grid;
    bad.nx = 12;
    CHECK(!poisson_grid_ok(&bad));
    bad = grid;
    bad.scheme = (PoissonScheme)7;
    CHECK(!poisson_grid_ok(&bad));
}

int main(void)
{
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_CRITICAL);   /* the refusals log; the test needs only its checks */
    printf("test_fft\n");
    test_sizes();
    test_against_direct_1d();
    test_strided_line();
    test_against_direct_grids();
    test_known();
    test_parseval_round_trip();
    test_poisson_wave();
    test_poisson_finite_exact();
    test_poisson_small_mass();
    test_gpu_plan();
    test_gpu_refusals();
    test_shader_constants();
    test_shader_copy();
    return test_finish();
}
