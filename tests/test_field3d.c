/* =============================================================================
 * tests/test_field3d.c: height fields in the lit pass (render3d/depth3d_field.h),
 * with no window and no GPU
 *
 * A field is drawn by shaders from a buffer of values; the same sums run on
 * the CPU (depth3_field_lift, _height_at, _caustic_at) and are held here to
 * the textbook:
 *   - the lift is linear for small values and levels off at the limit;
 *   - the height between vertices is the bilinear blend, exact at them;
 *   - THE CAUSTIC of a wave h = A cos(k x) on a floor D below is, by the
 *     lens law (the light through x lands at X = x + D (1 - 1/n) h'(x)),
 *     I(X) = 1 / |1 + D (1 - 1/n) h''(x)|: brighter under a crest, dimmer
 *     under a trough, and exactly 1 on flat water;
 *   - light is neither made nor lost: the floor's mean brightness over a
 *     wavelength is 1; a picture that draws the waves taller keeps the
 *     light of the real ones (lens_height);
 *   - A GLASS FLOOR OVER A SCREEN: light from straight above (a far lamp)
 *     obeys the same lens law with the longer lever kd = (n - 1)(D / n +
 *     screen); a near lamp spreads the picture M = (H + D / n + screen) / H
 *     times and dims it by 1 / M^2, the lens then kd / M strong; the light
 *     is conserved on the screen too; the frame throws its shadow and the
 *     lamp lights the screen past it;
 *   - the block's packing (its guards) and the pass: a collecting pass
 *     keeps the frame's fields, refuses a grid that does not fit, one
 *     outside a frame, and one too many; there is no buffer without a GPU.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_field.h"
#include "render3d/depth3d_field_internal.h"

enum { COLS = 129, ROWS = 8 };   /* four wavelengths of 32 cells along x */
static const float CELL = 1.0f / 32.0f;   /* a wavelength is 1 */
static const float DEPTH = 0.5f;
static const float IOR = 1.33f;

static bool field_near(double a, double b, double eps)
{
    return SDL_fabs(a - b) <= eps;
}

/* A field over 'values': COLS x ROWS, vertex (0, 0) at the origin, linear lift. */
static void wave_field(Depth3Field *f)
{
    depth3_field_default(f, DEPTH3_FIELD_WATER);
    f->grid_cols = f->cols = COLS;
    f->grid_rows = f->rows = ROWS;
    f->cell = CELL;
    f->water.depth = DEPTH;
    f->water.ior = IOR;
}

static void test_lift(void)
{
    Depth3Field f;
    depth3_field_default(&f, DEPTH3_FIELD_MAP);
    f.height = 2.0f;
    CHECK(field_near(depth3_field_lift(&f, 0.3f), 0.6, 1e-6));
    f.limit = 0.5f;
    CHECK(field_near(depth3_field_lift(&f, 0.001f), 0.002, 1e-5));            /* small: as linear */
    CHECK(field_near(depth3_field_lift(&f, 0.5f), 2.0 * 0.5 / SDL_sqrt(2.0), 1e-5));
    CHECK(depth3_field_lift(&f, 500.0f) < 1.0f && depth3_field_lift(&f, 500.0f) > 0.999f);   /* levels off at height x limit */
    CHECK(field_near(depth3_field_lift(&f, -0.2f), -depth3_field_lift(&f, 0.2f), 1e-7));     /* odd */
}

static void test_height(void)
{
    static float values[COLS * ROWS];
    for (int i = 0; i < COLS * ROWS; i++) values[i] = (float)(i % 7) * 0.1f - (float)(i % 3) * 0.05f;
    Depth3Field f;
    wave_field(&f);
    f.level = 1.5f;
    f.x0 = -2.0f;
    f.z0 = 3.0f;
    /* At a vertex, its value; between four, their blend. */
    const int i = 17, k = 4;
    CHECK(field_near(depth3_field_height_at(&f, values, -2.0f + (float)i * CELL, 3.0f + (float)k * CELL), 1.5f + values[i + COLS * k], 1e-5));
    const float a = values[i + COLS * k], b = values[i + 1 + COLS * k], c = values[i + COLS * (k + 1)], e = values[i + 1 + COLS * (k + 1)];
    const float blend = 0.25f * (a + b + c + e);
    CHECK(field_near(depth3_field_height_at(&f, values, -2.0f + ((float)i + 0.5f) * CELL, 3.0f + ((float)k + 0.5f) * CELL), 1.5f + blend, 1e-5));
    /* No values: the still level. */
    CHECK(depth3_field_height_at(&f, NULL, 0.0f, 0.0f) == 1.5f);
}

/* The floor point X a surface point x sends its light to, and the exact
 * brightness there, for h = amp cos(k x). */
static double lens_x(double x, double amp, double k, double kd)
{
    return x - kd * amp * k * SDL_sin(k * x);
}

static double lens_exact(double q, double amp, double k, double kd)
{
    double x = q;
    for (int it = 0; it < 60; it++) {   /* Newton: X(x) = q */
        const double slope = 1.0 - kd * amp * k * k * SDL_cos(k * x);
        x -= (lens_x(x, amp, k, kd) - q) / slope;
    }
    return 1.0 / SDL_fabs(1.0 - kd * amp * k * k * SDL_cos(k * x));
}

static void test_caustic(void)
{
    static float values[COLS * ROWS];
    const double k = 2.0 * SDL_PI_D, kd = (double)DEPTH * (1.0 - 1.0 / (double)IOR);
    const double amp = 0.3 / (kd * k * k);   /* kd A k^2 = 0.3: brightness 0.77 .. 1.43, no fold */
    Depth3Field f;
    wave_field(&f);
    /* Flat water: 1 everywhere. */
    SDL_memset(values, 0, sizeof values);
    CHECK(field_near(depth3_field_caustic_at(&f, values, 1.3f, 0.1f), 1.0, 1e-6));
    for (int kk = 0; kk < ROWS; kk++) {
        for (int i = 0; i < COLS; i++) values[i + COLS * kk] = (float)(amp * SDL_cos(k * (double)i * (double)CELL));
    }
    /* Against the exact lens law, across a wavelength well inside the grid. */
    double worst = 0.0, sum = 0.0;
    const int samples = 64;
    for (int s = 0; s < samples; s++) {
        const double q = 1.5 + (double)s / (double)samples;
        const double got = depth3_field_caustic_at(&f, values, (float)q, 0.1f);
        worst = SDL_max(worst, SDL_fabs(got - lens_exact(q, amp, k, kd)));
        sum += got;
    }
    printf("  caustic: worst error %.4f against the lens law, mean %.4f over a wavelength\n", worst, sum / samples);
    CHECK(worst < 0.04);
    CHECK(field_near(sum / samples, 1.0, 0.01));   /* the light is conserved */
    /* A crest (x = 2: k x = 4 pi) focuses, a trough (x = 2.5) spreads. */
    CHECK(depth3_field_caustic_at(&f, values, 2.0f, 0.1f) > 1.35f);
    CHECK(depth3_field_caustic_at(&f, values, 2.5f, 0.1f) < 0.8f);
    /* Drawn three times as tall (and levelling off), with the real surface as the lens: the same light. */
    Depth3Field tall = f;
    tall.height = 3.0f;
    tall.limit = 0.05f;
    CHECK(SDL_fabsf(depth3_field_caustic_at(&tall, values, 2.0f, 0.1f) - depth3_field_caustic_at(&f, values, 2.0f, 0.1f)) > 0.1f);
    tall.water.lens_height = 1.0f;
    CHECK(field_near(depth3_field_caustic_at(&tall, values, 2.0f, 0.1f), depth3_field_caustic_at(&f, values, 2.0f, 0.1f), 1e-6));
    /* Far too high a wave folds the light into a focus: capped. */
    for (int i = 0; i < COLS * ROWS; i++) values[i] *= 20.0f;
    CHECK(depth3_field_caustic_at(&f, values, 2.0f, 0.1f) <= DEPTH3_FIELD_CAUSTIC_MAX + 1e-4f);
}

/* The screen under a glass floor: the lens law with the longer lever, the lamp's spread, light conserved, the
 * frame's shadow and the lamp's own light past it. The lamp hangs over x = 2, z = 0.11 (inside the window). */
static void test_screen(void)
{
    static float values[COLS * ROWS];
    const float gap = 2.0f, lamp_x = 2.0f, lamp_z = 0.11f;
    Depth3Field f;
    wave_field(&f);
    f.water.screen = gap;
    f.water.frame = 0.3f;
    f.water.lamp_light = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
    const double seen = (double)DEPTH / (double)IOR + (double)gap;   /* the way down, the water as D / n of air */
    const double kd = ((double)IOR - 1.0) * seen;
    /* Flat water under a lamp 8 over it: the picture M times the water's, so 1 / M^2 as bright, through the water. */
    SDL_memset(values, 0, sizeof values);
    f.water.lamp = vec3(lamp_x, 8.0f, lamp_z);
    const double m8 = (8.0 + seen) / 8.0;
    bool through = false;
    CHECK(field_near(depth3_field_screen_light(&f, values, 2.3f, lamp_z, &through), 1.0 / (m8 * m8), 1e-5) && through);
    /* The frame's shadow just past the water's picture; the lamp's own light, the water not in its way, farther out. */
    const double m_direct = (8.0 + (double)DEPTH + (double)gap) / 8.0;
    CHECK(depth3_field_screen_light(&f, values, 4.7f, lamp_z, &through) == 0.0f && !through);
    CHECK(field_near(depth3_field_screen_light(&f, values, 6.5f, lamp_z, &through), 1.0 / (m_direct * m_direct), 1e-5) && !through);
    /* A wave with kd A k^2 = 0.3 under a lamp so far up its light falls straight: the lens law of the floor, lever kd. */
    const double k = 2.0 * SDL_PI_D, amp = 0.3 / (kd * k * k);
    for (int kk = 0; kk < ROWS; kk++) {
        for (int i = 0; i < COLS; i++) values[i + COLS * kk] = (float)(amp * SDL_cos(k * (double)i * (double)CELL));
    }
    f.water.lamp = vec3(lamp_x, 1e5f, lamp_z);
    double worst = 0.0, sum = 0.0;
    const int samples = 64;
    for (int s = 0; s < samples; s++) {
        const double q = 1.5 + (double)s / (double)samples;
        const double got = depth3_field_screen_light(&f, values, (float)q, lamp_z, NULL);
        worst = SDL_max(worst, SDL_fabs(got - lens_exact(q, amp, k, kd)));
        sum += got;
    }
    printf("  screen, light from above: worst error %.4f against the lens law (lever %.3f), mean %.4f\n", worst, kd, sum / samples);
    CHECK(worst < 0.04);
    CHECK(field_near(sum / samples, 1.0, 0.01));
    /* The same wave under the lamp 8 up: the picture of the wavelength from x = 1.5 is M times as long and 1 / M^2 as
     * bright, the lens kd / M; still no light made or lost. */
    f.water.lamp = vec3(lamp_x, 8.0f, lamp_z);
    worst = 0.0;
    sum = 0.0;
    for (int s = 0; s < samples; s++) {
        const double p = 1.5 + (double)s / (double)samples, q = (double)lamp_x + m8 * (p - (double)lamp_x);
        const double got = depth3_field_screen_light(&f, values, (float)q, lamp_z, NULL) * m8 * m8;
        worst = SDL_max(worst, SDL_fabs(got - lens_exact(p, amp, k, kd / m8)));
        sum += got;
    }
    printf("  screen, lamp 8 up: M %.3f, worst error %.4f against the lens law, mean %.4f (x M^2)\n", m8, worst, sum / samples);
    CHECK(worst < 0.04);
    CHECK(field_near(sum / samples, 1.0, 0.01));
    /* A crest under the lamp focuses on the screen far more than on the floor right under it: the longer lever. */
    f.water.lamp = vec3(lamp_x, 1e5f, lamp_z);
    CHECK(depth3_field_screen_light(&f, values, 2.0f, lamp_z, NULL) > depth3_field_caustic_at(&f, values, 2.0f, lamp_z) + 0.1f);
}

static void test_pack(void)
{
    Depth3Field f;
    wave_field(&f);
    f.look = DEPTH3_FIELD_MAP;
    f.i0 = 3;
    f.cols = 100;
    f.water.ior = 0.5f;           /* below 1: taken as 1 */
    f.map.full = 0.0f;            /* none: 1 */
    f.water.lamp_light = (Color){ 2.0f, 2.0f, 1.8f, 1.0f };
    Depth3FieldUniforms u;
    depth3_field_pack(&f, &u);
    CHECK(u.grid[0] == (float)COLS && u.grid[2] == 3.0f && u.window[0] == 100.0f && u.window[3] == 1.0f);
    CHECK(u.lens[2] == 1.0f && u.map[0] == 1.0f && u.lamp[3] == 1.0f && field_near(u.window[2], CELL, 1e-9));
    f.water.lamp_light = (Color){ 0.0f, 0.0f, 0.0f, 1.0f };
    depth3_field_pack(&f, &u);
    CHECK(u.lamp[3] == 0.0f);   /* no lamp: the sun lights the floor */
    CHECK(u.screen[0] == 0.0f);   /* the default: an opaque floor, no screen */
    f.water.screen = 3.0f;
    f.water.screen_reach = -1.0f;   /* below 0: none */
    f.water.frame = 0.2f;
    depth3_field_pack(&f, &u);
    CHECK(u.screen[0] == 3.0f && u.screen[1] == 0.0f && field_near(u.screen[2], 0.2, 1e-7));
}

static void test_pass(void)
{
    enum { ROOM = 64 };
    static Depth3Vertex verts[ROOM];
    static Depth3 d;
    depth3_begin_collect(&d, verts, ROOM);
    Depth3Field f;
    wave_field(&f);
    CHECK(!depth3_field(&d, &f) && d.field_dropped == 1);   /* outside a frame */
    REQUIRE(depth3_begin(&d, NULL));
    CHECK(d.field_count == 0 && d.field_dropped == 0 && depth3_fields(&d) == NULL);
    Depth3Field bad = f;
    bad.i0 = 1;   /* the window runs off the grid */
    CHECK(!depth3_field(&d, &bad) && d.field_dropped == 1);
    bad = f;
    bad.cell = 0.0f;
    CHECK(!depth3_field(&d, &bad) && d.field_dropped == 2);
    for (int i = 0; i < DEPTH3_MAX_FIELDS; i++) {
        Depth3Field more = f;
        more.level = (float)i;
        CHECK(depth3_field(&d, &more));
    }
    CHECK(!depth3_field(&d, &f) && d.field_dropped == 3);   /* full */
    const Depth3Field *list = depth3_fields(&d);
    REQUIRE(list != NULL);
    CHECK(d.field_count == DEPTH3_MAX_FIELDS && list[2].level == 2.0f && list[0].buffer == NULL);
    depth3_end(&d, NULL, NULL);
    REQUIRE(depth3_begin(&d, NULL));
    CHECK(d.field_count == 0 && depth3_fields(&d) == NULL);   /* a new frame: empty */
    depth3_end(&d, NULL, NULL);
    /* No GPU: no buffer, no copy, and releasing nothing is safe. */
    const float one = 1.0f;
    CHECK(depth3_field_buffer_create(&d, 16) == NULL);
    CHECK(!depth3_field_upload(&d, NULL, 1, &one));
    depth3_field_buffer_release(&d, NULL);
    depth3_shutdown(&d);
    CHECK(d.field == NULL);
}

int main(void)
{
    printf("test_field3d\n");
    test_lift();
    test_height();
    test_caustic();
    test_screen();
    test_pack();
    test_pass();
    return test_finish();
}
