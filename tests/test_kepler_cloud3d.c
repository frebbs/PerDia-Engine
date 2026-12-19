/* =============================================================================
 * tests/test_kepler_cloud3d.c: small bodies placed by Kepler's law on the GPU
 * (render3d/kepler_cloud3d.h) and orbits drawn as lines (render3d/kepler_lines3d.h,
 * the LINES of render3d/depth3d_points.h), headless
 *
 * THE SHADER'S OWN SUMS. assets/shaders/engine_kepler3d.glsl is written in
 * the part of GLSL that is also C, and is compiled here AS C (at the end of
 * this file, with float sin and cos), so the very solver, place and light
 * law the GPU runs are held to known answers and to the engine's double
 * reference (kepler_cloud3_place_cpu, kepler_cloud3_point_cpu):
 *   - an orbit's axes from astronomy's elements (kepler_axes_from_elements);
 *   - a CIRCLE at quarter periods; an orbit of e = 0.5 at quarter periods
 *     (E solved to the last digit of a double by Newton's method, 60 steps:
 *     M = pi/2 gives E = 2.0209799380897704);
 *   - a REAL BODY: 1 Ceres against JPL Horizons (below);
 *   - float against double for e from 0 to just under KEPLER_CLOUD3_MAX_E,
 *     all round the orbit: the precision the header states;
 *   - REFUSED bodies (e >= 0.99, e < 0, NaN): not placed, not drawn, counted;
 *   - the date in two floats; the light law and the palette.
 * The cloud with no GPU: nothing made, uploads counted, nothing placed.
 * The LINES: an orbit's points on its ellipse, marked and worked out again
 * only when changed; the pieces a set of lines draws and the two points
 * each joins (the vertex shader's sums), runs refused when not whole, the
 * block's packing.
 *
 * SOURCE (1 Ceres): JPL Horizons (https://ssd.jpl.nasa.gov/horizons/, the API,
 * queried 2026-12-15), target '1;' (1 Ceres), centre the Sun (500@10),
 * ecliptic and mean equinox of J2000 (ICRF), units AU and days, TDB.
 * Osculating elements at JD 2461041.5 (2026-Jan-01.0): EC 7.960223186187999E-02,
 * A 2.765557325437513 AU, IN 10.58794645426135 deg, OM 80.24910869423201 deg,
 * W 73.30682825990756 deg, N 0.2143039008065971 deg/day, MA 240.3212260946607 deg.
 * Vectors (AU): 2026-Jan-01.0 ( 2.547982816654031, 1.287973113680162, -0.4286307219181571),
 *              2026-Jan-31.0 ( 2.388070859127186, 1.536558246694993, -0.3913005773712321),
 *              2026-Apr-11.0 ( 1.912742068954352, 2.043720964144750, -0.2876749662278471).
 * Two-body motion from the elements leaves the true path (Jupiter's pull) by
 * 2.2e-6 AU after 30 days and 2.9e-5 AU after 100 (worked in double): the
 * tolerances below are that plus float's share.
 * ============================================================================= */

#include "test_common.h"

#include <math.h>   /* NAN */
#include <SDL3/SDL.h>
#include "render3d/depth3d_points.h"
#include "render3d/depth3d_points_internal.h"
#include "render3d/kepler_cloud3d.h"
#include "render3d/kepler_lines3d.h"

/* The shader's functions, compiled as C at the end of this file. */
typedef struct K3Vec3 { float x, y, z; } K3Vec3;
typedef struct K3Vec4 { float x, y, z, w; } K3Vec4;
bool kepler3_ok(float e);
float kepler3_solve(float M, float e);
K3Vec3 kepler3_place(K3Vec4 p, K3Vec4 q, K3Vec4 m, float hi, float lo);
float kepler3_light(float h, float gain, float slope, float h_zero, float least, float most);

static const double DEG = SDL_PI_D / 180.0;
static const double J2000 = 2451545.0;   /* the layout's zero: days after JD 2451545.0 */

/* A body through the shader's own sums at 'days' (split as the cloud splits it). */
static DVec3 shader_place(const KeplerBody3 *b, double days)
{
    float date[2];
    kepler_cloud3_date(days, date);
    const K3Vec4 p = { b->p[0], b->p[1], b->p[2], b->p[3] }, q = { b->q[0], b->q[1], b->q[2], b->q[3] };
    const K3Vec4 m = { b->m[0], b->m[1], b->m[2], b->m[3] };
    const K3Vec3 at = kepler3_place(p, q, m, date[0], date[1]);
    return dvec3((double)at.x, (double)at.y, (double)at.z);
}

/* A body from elements (a, e, the three angles in degrees, M0 in degrees at 'epoch', n in degrees a day). */
static KeplerBody3 body_from(double a, double e, double incl, double node, double peri, double mean, double epoch,
                             double motion, float h, int kind)
{
    KeplerAxes ax;
    (void)kepler_axes_from_elements(a, e, incl * DEG, node * DEG, peri * DEG, NULL, &ax);
    KeplerBody3 b;
    kepler_cloud3_pack(&ax, mean * DEG, epoch, motion * DEG, h, kind, &b);
    return b;
}

static double dist(DVec3 a, DVec3 b)
{
    return dvec3_distance(a, b);
}

static void test_known_orbits(void)
{
    /* A circle of radius 1 in the plane, a period of 100 days, M0 0 at day 0:
     * a quarter period on is a quarter turn, from +x towards +y. */
    const double n = 360.0 / 100.0;
    const KeplerBody3 circle = body_from(1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, n, 10.0f, 0);
    const DVec3 want[4] = { dvec3(1, 0, 0), dvec3(0, 1, 0), dvec3(-1, 0, 0), dvec3(0, -1, 0) };
    for (int k = 0; k < 4; k++) {
        CHECK(dist(shader_place(&circle, 25.0 * k), want[k]) < 1e-6);
        CHECK(dist(kepler_cloud3_place_cpu(&circle, 25.0 * k), want[k]) < 1e-6);   /* n kept as a float */
    }
    /* e = 0.5, a = 1: the nearest point (0.5, 0) at M = 0, the farthest (-1.5, 0)
     * at half a period, and at a quarter period E = 2.0209799380897704:
     * (cos E - e, sqrt(1 - e^2) sin E) = (-0.9351308590367096, 0.7797408874975592). */
    const KeplerBody3 oval = body_from(1.0, 0.5, 0.0, 0.0, 0.0, 0.0, 0.0, n, 10.0f, 0);
    const DVec3 at[4] = { dvec3(0.5, 0, 0), dvec3(-0.9351308590367096, 0.7797408874975592, 0), dvec3(-1.5, 0, 0),
                          dvec3(-0.9351308590367096, -0.7797408874975592, 0) };
    for (int k = 0; k < 4; k++) {
        CHECK(dist(shader_place(&oval, 25.0 * k), at[k]) < 2e-6);
        CHECK(dist(kepler_cloud3_place_cpu(&oval, 25.0 * k), at[k]) < 1e-6);
    }
    /* The solver alone: E - e sin E = M. */
    CHECK(SDL_fabs((double)kepler3_solve((float)(SDL_PI_D / 2.0), 0.5f) - 2.0209799380897704) < 1e-6);
    /* A tilt of 90 degrees about the node's line (+x): the quarter turn goes up the pole (+z). */
    const KeplerBody3 polar = body_from(1.0, 0.0, 90.0, 0.0, 0.0, 0.0, 0.0, n, 10.0f, 0);
    CHECK(dist(shader_place(&polar, 25.0), dvec3(0, 0, 1)) < 1e-6);
    /* A turn into the caller's axes (astronomy's z up to the engine's y up: x, z, -y). */
    const double turn[3][3] = { { 1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } };
    KeplerAxes ax;
    CHECK(kepler_axes_from_elements(1.0, 0.0, 0.0, 0.0, 0.0, turn, &ax));
    CHECK(dist(kepler_axes_at(&ax, SDL_PI_D / 2.0), dvec3(0, 0, -1)) < 1e-12);
    /* Not an ellipse: refused, zeroed. */
    CHECK(!kepler_axes_from_elements(1.0, 1.0, 0, 0, 0, NULL, &ax) && ax.e == 0.0 && ax.p.x == 0.0);
    CHECK(!kepler_axes_from_elements(-1.0, 0.1, 0, 0, 0, NULL, &ax));
    CHECK(!kepler_axes_from_elements(1.0, (double)NAN, 0, 0, 0, NULL, &ax));
}

static void test_ceres(void)
{
    const double epoch = 2461041.5 - J2000;
    const KeplerBody3 ceres = body_from(2.765557325437513, 7.960223186187999E-02, 10.58794645426135, 80.24910869423201,
                                        73.30682825990756, 240.3212260946607, epoch, 0.2143039008065971, 3.34f, 0);
    const double after[3] = { 0.0, 30.0, 100.0 };
    const DVec3 horizons[3] = { dvec3(2.547982816654031, 1.287973113680162, -0.4286307219181571),
                                dvec3(2.388070859127186, 1.536558246694993, -0.3913005773712321),
                                dvec3(1.912742068954352, 2.043720964144750, -0.2876749662278471) };
    const double tolerance[3] = { 2e-6, 1e-5, 5e-5 };   /* AU: float, then float and the planets' pull */
    for (int k = 0; k < 3; k++) {
        const double gpu = dist(shader_place(&ceres, epoch + after[k]), horizons[k]);
        const double cpu = dist(kepler_cloud3_place_cpu(&ceres, epoch + after[k]), horizons[k]);
        CHECK(gpu < tolerance[k] && cpu < tolerance[k]);
        if (!(gpu < tolerance[k])) printf("  Ceres +%g days: the shader's sums are %.3g AU off\n", after[k], gpu);
    }
    /* In double, straight from the elements, the epoch's place is Horizons' own to the float layout's rounding. */
    KeplerAxes ax;
    REQUIRE(kepler_axes_from_elements(2.765557325437513, 7.960223186187999E-02, 10.58794645426135 * DEG,
                                      80.24910869423201 * DEG, 73.30682825990756 * DEG, NULL, &ax));
    const DVec3 exact = kepler_axes_at(&ax, kepler_eccentric_anomaly(240.3212260946607 * DEG, ax.e));
    CHECK(dist(exact, horizons[0]) < 1e-9);
}

/* Float (the shader's sums) against double (the reference), all round orbits of e from 0 to just under the limit. */
static void test_float_against_double(void)
{
    const double es[] = { 0.0, 0.1, 0.5, 0.9, 0.95, 0.98, 0.9899 };
    const double most[] = { 1e-6, 1e-6, 2e-6, 4e-6, 5e-6, 6e-6, 6e-6 };   /* of a: what the header promises */
    for (size_t i = 0; i < SDL_arraysize(es); i++) {
        const KeplerBody3 b = body_from(3.0, es[i], 12.0, 40.0, 70.0, 0.0, 9000.0, 0.2, 15.0f, 2);
        double worst = 0.0;
        for (int k = 0; k < 4000; k++) {
            /* Over a whole period (1800 days), then closely round the nearest point (M = 0 at day 9000),
             * where an orbit of e near 1 is hardest. */
            const double days = k < 2000 ? 9000.0 + 1800.0 * (double)k / 2000.0 : 9000.0 + 0.005 * (double)(k - 3000);
            worst = SDL_max(worst, dist(shader_place(&b, days), kepler_cloud3_place_cpu(&b, days)) / 3.0);
        }
        CHECK(worst < most[i]);
        printf("  e = %.4f: float places within %.2g of the orbit's size\n", es[i], worst);
    }
}

static void test_refusals_and_look(void)
{
    const double bad[] = { 0.99, 1.0, 1.5, -0.1, (double)NAN };
    KeplerBody3 bodies[8];
    for (int i = 0; i < 5; i++) {
        bodies[i] = body_from(2.0, 0.3, 5, 5, 5, 0, 0, 0.1, 12.0f, 1);
        bodies[i].p[3] = (float)bad[i];
        CHECK(!kepler_cloud3_body_ok(&bodies[i]) && !kepler3_ok(bodies[i].p[3]));
    }
    bodies[5] = body_from(2.0, 0.989, 5, 5, 5, 0, 0, 0.1, 12.0f, 1);   /* just under: placed */
    bodies[6] = body_from(2.0, 0.0, 5, 5, 5, 0, 0, 0.1, 17.0f, 40);    /* a kind past the palette */
    bodies[7] = body_from(2.0, 0.2, 5, 5, 5, 0, 0, 0.1, 7.0f, 1);
    CHECK(kepler_cloud3_body_ok(&bodies[5]) && kepler3_ok(bodies[5].p[3]));
    KeplerCloud3Look look;
    SDL_memset(&look, 0, sizeof look);
    look.kinds = 2;
    look.palette[1][0] = 1.0f;
    look.palette[1][1] = 0.5f;
    look.other[2] = 2.0f;
    look.radius = 0.01f;
    look.gain = 3.0f;
    look.slope = 0.4f;
    look.h_zero = 12.0f;
    look.least = 0.1f;
    look.most = 10.0f;
    /* A refused body: all zeros, drawn as nothing. */
    const Depth3Point none = kepler_cloud3_point_cpu(&look, &bodies[0], 5.0);
    CHECK(none.radius == 0.0f && none.a == 0.0f && none.r == 0.0f);
    /* H 12 is h_zero: the gain itself; kind 1 the palette's. H 7 is 100 x brighter, kept to 'most'. */
    KeplerBody3 twelve = bodies[7];
    twelve.m[2] = 12.0f;
    const Depth3Point lit = kepler_cloud3_point_cpu(&look, &twelve, 5.0);
    CHECK(SDL_fabsf(lit.r - 3.0f) < 1e-5f && SDL_fabsf(lit.g - 1.5f) < 1e-5f && lit.b == 0.0f && lit.radius == 0.01f);
    CHECK(SDL_fabsf(kepler_cloud3_point_cpu(&look, &bodies[7], 5.0).r - 30.0f) < 1e-4f);
    /* H 17: 10^-2, kept to 'least' 0.1; a kind past the palette is 'other'. */
    const Depth3Point dim = kepler_cloud3_point_cpu(&look, &bodies[6], 5.0);
    CHECK(SDL_fabsf(dim.b - 0.6f) < 1e-5f && dim.r == 0.0f);
    /* The shader's law is the same sum. */
    CHECK(SDL_fabsf(kepler3_light(14.0f, 3.0f, 0.4f, 12.0f, 0.0f, 0.0f) - 3.0f * 0.15848932f) < 1e-5f);
    CHECK(SDL_fabsf(kepler3_light(2.0f, 1.0f, 0.4f, 12.0f, 0.1f, 10.0f) - 10.0f) < 1e-5f);

    /* The cloud with no GPU: nothing made; an upload counted, its refusals too; nothing placed. */
    static Depth3Vertex verts[64];
    static Depth3 d;
    depth3_begin_collect(&d, verts, 64);
    static KeplerCloud3 cloud;
    CHECK(!kepler_cloud3_init(&cloud, &d, 1000) && cloud.points == NULL && cloud.place.pipeline == NULL);
    kepler_cloud3_set_look(&cloud, &look);
    CHECK(!kepler_cloud3_upload(&cloud, &d, bodies, 8) && cloud.count == 8 && cloud.rejected == 5);
    CHECK(!kepler_cloud3_place(&cloud, NULL, 5.0) && !cloud.placed);
    KeplerCloud3Check found;
    CHECK(!kepler_cloud3_check(&cloud, NULL, bodies, 5.0, &found) && found.compared == 0);
    const Depth3Points set = kepler_cloud3_points(&cloud);
    CHECK(set.buffer == NULL && set.count == 8 && set.brightness == 1.0f && set.strip == 0);
    REQUIRE(depth3_begin(&d, NULL));
    CHECK(depth3_points(&d, &set) && d.points_count == 1);   /* a collecting pass keeps it all the same */
    depth3_end(&d, NULL, NULL);
    kepler_cloud3_release(&cloud, &d);
    depth3_shutdown(&d);

    /* The date in two floats: hi + lo is the date, and the time since an epoch near it is exact to float's last bits. */
    float date[2];
    const double day = 9496.5 + 0.123456789;
    kepler_cloud3_date(day, date);
    CHECK(SDL_fabs((double)date[0] + (double)date[1] - day) < 1e-9);
    const float epoch = 9400.5f;
    CHECK(SDL_fabs((double)((date[0] - epoch) + date[1]) - (day - 9400.5)) < 1e-5);
    CHECK(SDL_fabs((double)(date[0] - epoch) - (day - 9400.5)) > 1e-5);   /* hi alone is not as good */
}

/* ---- Lines ---------------------------------------------------------------------- */

static void test_line_points(void)
{
    /* An orbit's points lie on its ellipse: the distance from the focus is a (1 - e cos E), the first is the nearest. */
    KeplerLine3 line;
    REQUIRE(kepler_axes_from_elements(5.0, 0.6, 0.3, 1.0, 2.0, NULL, &line.axes));
    line.color = (Color){ 0.2f, 0.4f, 0.6f, 0.5f };
    static Depth3Point pts[256];
    kepler_lines3_fill(&line, 256, pts);
    double worst = 0.0;
    for (int k = 0; k < 256; k++) {
        const double r = SDL_sqrt((double)pts[k].x * pts[k].x + (double)pts[k].y * pts[k].y + (double)pts[k].z * pts[k].z);
        const double big_e = 2.0 * SDL_PI_D * k / 256.0;
        worst = SDL_max(worst, SDL_fabs(r - 5.0 * (1.0 - 0.6 * SDL_cos(big_e))));
    }
    CHECK(worst < 5e-6);
    CHECK(SDL_fabsf(SDL_sqrtf(pts[0].x * pts[0].x + pts[0].y * pts[0].y + pts[0].z * pts[0].z) - 2.0f) < 1e-5f);
    CHECK(pts[3].radius == 0.0f && pts[3].g == 0.4f && pts[3].a == 0.5f);
    /* About 0.0007 rad in a 1920-pixel picture 60 degrees wide: 0.58 pixel each side. */
    const float half = kepler_lines3_half_pixels(0.0007f, 1920, SDL_PI_F / 3.0f);
    CHECK(half > 0.55f && half < 0.61f);

    /* The orbits held: marked only when changed, worked out at the upload (no GPU: still worked out). */
    static KeplerLines3 l;
    static Depth3Vertex verts[64];
    static Depth3 d;
    depth3_begin_collect(&d, verts, 64);
    CHECK(!kepler_lines3_init(&l, &d, 4, 4));                       /* too few points */
    REQUIRE(kepler_lines3_init(&l, &d, 4, 64));
    CHECK(l.buffer == NULL && l.points != NULL);
    CHECK(!kepler_lines3_set(&l, 1, &line.axes, line.color));       /* past the end */
    CHECK(kepler_lines3_set(&l, 0, &line.axes, line.color) && l.count == 1 && l.stale[0] && l.dirty);
    KeplerAxes circle;
    REQUIRE(kepler_axes_from_elements(1.0, 0.0, 0, 0, 0, NULL, &circle));
    CHECK(kepler_lines3_set(&l, 1, &circle, line.color) && l.count == 2);
    CHECK(!kepler_lines3_upload(&l, &d) && !l.stale[0] && !l.stale[1]);   /* no GPU: false, but worked out */
    CHECK(SDL_fabsf(l.points[64].x - 1.0f) < 1e-6f && SDL_fabsf(l.points[64 + 16].y - 1.0f) < 1e-6f);
    l.dirty = false;
    CHECK(kepler_lines3_set(&l, 1, &circle, line.color) && !l.stale[1] && !l.dirty);   /* the same: nothing to do */
    KeplerAxes bad = circle;
    bad.e = 1.0;
    CHECK(!kepler_lines3_set(&l, 1, &bad, line.color));
    const Depth3Points set = kepler_lines3_points(&l);
    CHECK(set.strip == 64 && set.closed && set.count == 128 && set.buffer == NULL && depth3_points_segments(&set) == 128);
    REQUIRE(depth3_begin(&d, NULL));
    CHECK(depth3_points(&d, &set) && d.points_count == 1 && depth3_point_sets(&d)[0].strip == 64);
    depth3_end(&d, NULL, NULL);
    kepler_lines3_keep(&l, 1);
    CHECK(l.count == 1 && kepler_lines3_points(&l).count == 64);
    kepler_lines3_release(&l, &d);
    CHECK(l.points == NULL && l.count == 0);
    depth3_shutdown(&d);
}

static void test_line_sets(void)
{
    Depth3Points set;
    SDL_memset(&set, 0, sizeof set);
    set.first = 10;
    set.count = 12;
    set.strip = 4;   /* three runs of four */
    Uint32 a = 0, b = 0;
    /* Open runs: three pieces a run; the third run's last piece joins 20 and 21. */
    CHECK(depth3_points_segments(&set) == 9);
    CHECK(depth3_points_segment(&set, 0, &a, &b) && a == 10 && b == 11);
    CHECK(depth3_points_segment(&set, 3, &a, &b) && a == 14 && b == 15);
    CHECK(depth3_points_segment(&set, 8, &a, &b) && a == 20 && b == 21);
    CHECK(!depth3_points_segment(&set, 9, &a, &b) && a == 0 && b == 0);
    /* Closed: four a run, the last back to its run's first. */
    set.closed = true;
    CHECK(depth3_points_segments(&set) == 12);
    CHECK(depth3_points_segment(&set, 3, &a, &b) && a == 13 && b == 10);
    CHECK(depth3_points_segment(&set, 11, &a, &b) && a == 21 && b == 18);
    /* Spots, or not a whole number of runs: no pieces. */
    set.strip = 0;
    CHECK(depth3_points_segments(&set) == 0);
    set.strip = 5;
    CHECK(depth3_points_segments(&set) == 0);
    /* The block: the runs and half the picture's size. */
    set.strip = 4;
    const Basis3 view = { vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1) };
    Depth3PointsUniforms u;
    depth3_points_pack(&set, &view, SDL_PI_F * 0.5f, 1920, 1080, &u);
    CHECK(u.strip[0] == 4 && u.strip[1] == 4 && u.strip[2] == 1 && u.strip[3] == 10);
    CHECK(u.screen[0] == 960.0f && u.screen[1] == 540.0f);
    set.strip = 0;
    depth3_points_pack(&set, &view, SDL_PI_F * 0.5f, 1920, 1080, &u);
    CHECK(u.strip[0] == 0 && u.strip[1] == 0);
    /* The list refuses runs that are not whole, and counts it. */
    static Depth3Vertex verts[64];
    static Depth3 d;
    depth3_begin_collect(&d, verts, 64);
    REQUIRE(depth3_begin(&d, NULL));
    set.strip = 5;
    set.brightness = 1.0f;
    CHECK(!depth3_points(&d, &set) && d.points_dropped == 1);
    set.strip = 4;
    CHECK(depth3_points(&d, &set) && d.points_dropped == 1);
    depth3_end(&d, NULL, NULL);
    depth3_shutdown(&d);
}

int main(void)
{
    printf("test_kepler_cloud3d\n");
    test_known_orbits();
    test_ceres();
    test_float_against_double();
    test_refusals_and_look();
    test_line_points();
    test_line_sets();
    return test_finish();
}

/* ---- The shader's sums, compiled as C ---------------------------------------- */
/* Last in the file, so the names below touch nothing above: GLSL's types as
 * the two structs, its built-ins as SDL's float functions. */
#define K3_VEC3 K3Vec3
#define K3_VEC4 K3Vec4
#define K3_MAKE3(x, y, z) ((K3Vec3){ (x), (y), (z) })
#define sin(v) SDL_sinf(v)
#define cos(v) SDL_cosf(v)
#define floor(v) SDL_floorf(v)
#define pow(a, b) SDL_powf(a, b)
#define clamp(v, lo, hi) SDL_clamp(v, lo, hi)
#include "../assets/shaders/engine_kepler3d.glsl"
