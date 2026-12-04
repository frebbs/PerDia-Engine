/* =============================================================================
 * tests/test_noise3d.c: gradient noise in 3D, in doubles (core/noise3d.h),
 * with no window
 *
 * What a generator relies on, checked: the values stay in their documented
 * ranges; the same seed and point give the same numbers (fixed values
 * written down here, so a change to the method or a machine that computes
 * differently is caught); close points give close values, far from the
 * origin too (where floats would have lost them); seeds give unrelated
 * fields; and the sums behave as their octaves say.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/noise3d.h"

/* The fixed values were printed by this implementation (Intel macOS, Clang,
 * -ffp-contract=off). Only multiplies, adds and SDL_floor make them, so
 * every machine must agree; the tolerance is far below any real change. */
static const double EXACT = 1e-12;

/* Points that cover a few cubes, negative ones and one far out. */
static const double POINTS[3][3] = {
    { 0.5, 0.25, 0.75 }, { -3.3, 12.7, -0.01 }, { 1234.567, -89.01, 4.2 },
};

static void test_fixed_values(void)
{
    /* noise, fbm (6 octaves, x2, x0.5) and ridged (the same) for seed 1, then seed 42. */
    static const double WANT[2][3][3] = {
        { { 0.17752588391408738, 0.092092754618890937, 0.70404982215974965 },
          { 0.18084082058216069, 0.16845408798965633, 0.66593059965746237 },
          { 0.24542635007448343, 0.00091910971174053065, 0.53313818408209079 } },
        { { 0.22197324999526369, 0.16033158934045261, 0.69454066708185436 },
          { 0.11854757675128486, 0.025807233501409177, 0.81799617476438868 },
          { 0.076933167071762718, 0.13352572301622481, 0.70956343036382585 } },
    };
    static const Uint64 SEEDS[2] = { 1, 42 };
    for (int s = 0; s < 2; s++) {
        for (int p = 0; p < 3; p++) {
            const double x = POINTS[p][0], y = POINTS[p][1], z = POINTS[p][2];
            CHECK(SDL_fabs(noise3d(SEEDS[s], x, y, z) - WANT[s][p][0]) < EXACT);
            CHECK(SDL_fabs(noise3d_fbm(SEEDS[s], x, y, z, 6, 2.0, 0.5) - WANT[s][p][1]) < EXACT);
            CHECK(SDL_fabs(noise3d_ridged(SEEDS[s], x, y, z, 6, 2.0, 0.5) - WANT[s][p][2]) < EXACT);
            /* Asked again, in another order: the same bits. */
            CHECK(noise3d(SEEDS[s], x, y, z) == noise3d(SEEDS[s], x, y, z));
        }
    }
    /* Gradient noise is 0 at every whole-numbered point, however far out. */
    CHECK(noise3d(1, 6.0e6, -2.5e6, 3.1e6) == 0.0);
    CHECK(noise3d(9, -4.0, 0.0, 17.0) == 0.0);
}

/* A lattice of points over many cubes: every value in its range, and the
 * plain noise using a fair part of it (not stuck near 0). */
static void test_ranges(void)
{
    double lo = 1.0, hi = -1.0;
    bool in_range = true;
    for (int a = 0; a < 60; a++) {
        for (int b = 0; b < 60; b++) {
            for (int c = 0; c < 12; c++) {
                const double x = a * 0.173 - 4.0, y = b * 0.291 + 0.01, z = c * 0.417 - 2.2;
                const double n = noise3d(7, x, y, z);
                const double f = noise3d_fbm(7, x, y, z, 8, 2.0, 0.5);
                const double r = noise3d_ridged(7, x, y, z, 8, 2.0, 0.5);
                in_range = in_range && n >= -1.0 && n <= 1.0 && f >= -1.0 && f <= 1.0 && r >= 0.0 && r <= 1.0;
                lo = SDL_min(lo, n);
                hi = SDL_max(hi, n);
            }
        }
    }
    CHECK(in_range);
    CHECK(lo < -0.5 && hi > 0.5);
    /* Far-away and odd inputs stay in range too (held, not undefined). */
    const double huge = noise3d(3, 1.0e300, -1.0e300, 0.5);
    CHECK(huge >= -1.0 && huge <= 1.0);
    CHECK(noise3d(3, SDL_sqrt(-1.0), 0.25, 0.5) == noise3d(3, 0.0, 0.25, 0.5));   /* a NaN counts as 0 */
}

/* Close points, close values: the largest change over a tiny step stays
 * a small multiple of the step, near the origin and a planet's radius out. */
static void test_continuity(void)
{
    const double step = 1e-6;
    double worst = 0.0;
    for (int i = 0; i < 4000; i++) {
        const double x = i * 0.0731, y = i * 0.0377 - 5.0, z = i * 0.0113;
        const double n = noise3d(3, x, y, z);
        worst = SDL_max(worst, SDL_fabs(noise3d(3, x + step, y, z) - n));
        worst = SDL_max(worst, SDL_fabs(noise3d(3, x, y + step, z) - n));
        worst = SDL_max(worst, SDL_fabs(noise3d(3, x, y, z + step) - n));
        worst = SDL_max(worst, SDL_fabs(noise3d_fbm(3, x + step, y, z, 6, 2.0, 0.5) - noise3d_fbm(3, x, y, z, 6, 2.0, 0.5)));
    }
    CHECK(worst < 10.0 * step);
    /* 6.4e6 units out (Mars's radius in metres at one unit a metre): a
     * centimetre's step still changes the value a little and smoothly. A
     * float there is half a metre from one value to the next. */
    const double far = 6.4e6 + 0.37;
    const double a = noise3d(5, far, 0.21, -0.43), b = noise3d(5, far + 0.01, 0.21, -0.43);
    CHECK(a != b && SDL_fabs(a - b) < 0.1);
}

/* Different seeds: unrelated fields (they disagree at most points). */
static void test_seeds_differ(void)
{
    int differ = 0, total = 0;
    double dot = 0.0, norm_a = 0.0, norm_b = 0.0;
    for (int i = 0; i < 2000; i++) {
        const double x = i * 0.311 + 0.05, y = i * 0.127, z = -i * 0.053;
        const double a = noise3d(100, x, y, z), b = noise3d(101, x, y, z);
        differ += SDL_fabs(a - b) > 0.01;
        total++;
        dot += a * b; norm_a += a * a; norm_b += b * b;
    }
    CHECK(differ > total * 9 / 10);
    CHECK(SDL_fabs(dot) < 0.2 * SDL_sqrt(norm_a * norm_b));   /* little correlation */
    CHECK(noise3d_fbm(100, 0.3, 0.6, 0.9, 5, 2.0, 0.5) != noise3d_fbm(101, 0.3, 0.6, 0.9, 5, 2.0, 0.5));
    CHECK(noise3d_ridged(100, 0.3, 0.6, 0.9, 5, 2.0, 0.5) != noise3d_ridged(101, 0.3, 0.6, 0.9, 5, 2.0, 0.5));
}

/* The mean change over a short step along a line: how rough the field is. */
static double roughness(int octaves)
{
    double sum = 0.0;
    for (int i = 0; i < 3000; i++) {
        const double x = i * 0.01 + 0.003;
        sum += SDL_fabs(noise3d_fbm(11, x + 0.01, 0.4, 0.7, octaves, 2.0, 0.5) - noise3d_fbm(11, x, 0.4, 0.7, octaves, 2.0, 0.5));
    }
    return sum / 3000.0;
}

static void test_octaves(void)
{
    const double x = 1.37, y = -2.71, z = 0.58;
    /* One octave is the plain noise; so is any number with a gain of 0. */
    CHECK(noise3d_fbm(4, x, y, z, 1, 2.0, 0.5) == noise3d(4, x, y, z));
    CHECK(noise3d_fbm(4, x, y, z, 7, 2.0, 0.0) == noise3d(4, x, y, z));
    /* No octaves: 0. More than the most: the most. */
    CHECK(noise3d_fbm(4, x, y, z, 0, 2.0, 0.5) == 0.0);
    CHECK(noise3d_ridged(4, x, y, z, -3, 2.0, 0.5) == 0.0);
    CHECK(noise3d_fbm(4, x, y, z, NOISE3D_MAX_OCTAVES + 8, 2.0, 0.5) == noise3d_fbm(4, x, y, z, NOISE3D_MAX_OCTAVES, 2.0, 0.5));
    /* Each finer octave adds detail: the field gets rougher, octave by octave. */
    const double r1 = roughness(1), r3 = roughness(3), r6 = roughness(6);
    CHECK(r1 < r3 && r3 < r6);
    /* ...but by less each time (gain 0.5): the first octaves shape it. */
    const double a = noise3d_fbm(4, x, y, z, 6, 2.0, 0.5), b = noise3d_fbm(4, x, y, z, 7, 2.0, 0.5);
    CHECK(SDL_fabs(a - b) < 0.05);
    /* Ridged: a single octave is the folded noise squared. */
    const double n = noise3d(4, x, y, z);
    CHECK(SDL_fabs(noise3d_ridged(4, x, y, z, 1, 2.0, 0.5) - (1.0 - SDL_fabs(n)) * (1.0 - SDL_fabs(n))) < EXACT);
}

int main(void)
{
    printf("test_noise3d\n");
    test_fixed_values();
    test_ranges();
    test_continuity();
    test_seeds_differ();
    test_octaves();
    return test_finish();
}
