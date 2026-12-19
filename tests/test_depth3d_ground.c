/* =============================================================================
 * tests/test_depth3d_ground.c: close-up detail on natural ground
 * (render3d/depth3d_ground.h), with no GPU
 *
 * What the shader relies on, checked on the CPU:
 *   - a kind of ground packs into a vertex's see-through and back, NONE is
 *     0 (a plain solid face), every kind is below 0 (solid to the pass), the
 *     order of the kinds is the order of the numbers (so they blend);
 *   - the vertex did not grow for it: a Depth3Vertex is 52 bytes (48 and the water's level), and the
 *     block 'Ground' is the 112 bytes the shader declares;
 *   - the fade by footprint: none below 2 pixels a wavelength, all from 6,
 *     smooth and rising between;
 *   - the pattern origin: a multiple of DEPTH3_GROUND_CELL at or below the eye;
 *   - the block's rows: placed by the world with no planet; on a planet,
 *     a ground point's place in the patterns (the eye's offset plus the
 *     point's turned distance) and the strata's phase stay the same, modulo
 *     the cell, as the eye moves across a cell's edge and the origin jumps;
 *   - the planet's surface names its ground the same way for the same seed:
 *     none on the sea, sand, fields, meadow, forest, rock and snow on land;
 *     the beach a few metres high whatever the relief (low plains are green);
 *     and a patch built from a surface carries its kinds in its vertices;
 *   - depth3_scene_default gives the ground's default look;
 *   - with two planets offered in one frame (an Earth and, drawn after it,
 *     its Moon), the one whose ground is nearest the eye holds the frame,
 *     whatever the order; "up" from it at the ground below the eye is the
 *     ground's own up; with no offer the next frame keeps it; offers past
 *     DEPTH3_GROUND_OFFERS are ignored.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_ground.h"
#include "render3d/planet3d.h"
#include "render3d/planet_surface3d.h"

static const double RADIUS = 200000.0;   /* metres: the labs' planets' size */
static const double RELIEF = 3000.0;
static const Uint64 SEED   = 1977u;
enum { SPREAD_POINTS = 4000 };

/* Directions spread over the sphere (a fixed spiral, no randomness). */
static DVec3 spread_dir(int i, int n)
{
    const double y = 1.0 - 2.0 * ((double)i + 0.5) / (double)n;
    const double ring = SDL_sqrt(SDL_max(1.0 - y * y, 0.0));
    const double a = (double)i * 2.399963229728653;   /* the golden angle */
    return dvec3(ring * SDL_cos(a), y, ring * SDL_sin(a));
}

static void test_codes(void)
{
    CHECK(sizeof(Depth3Vertex) == 52);   /* the kind rides in see_through: no growth for it (the 4 bytes past 48 are the water's level) */
    CHECK(sizeof(((Depth3GroundState *)NULL)->rows) == 112);
    CHECK(depth3_ground_code(DEPTH3_GROUND_NONE, 0.5f) == 0.0f);
    CHECK(depth3_ground_code(DEPTH3_GROUND_KINDS, 0.0f) == 0.0f && depth3_ground_code((Depth3GroundKind)-3, 0.0f) == 0.0f);
    float last = 0.0f;
    for (int k = DEPTH3_GROUND_SAND; k < DEPTH3_GROUND_KINDS; k++) {
        for (int b = 0; b < 4; b++) {
            float blend = -1.0f;
            const float code = depth3_ground_code((Depth3GroundKind)k, (float)b * 0.25f);
            CHECK(code < 0.0f && (k == DEPTH3_GROUND_SNOW ? code <= last : code < last));   /* solid, and in the kinds' order */
            last = code;
            CHECK(depth3_ground_kind(code, &blend) == (Depth3GroundKind)k);
            CHECK(SDL_fabsf(blend - (k == DEPTH3_GROUND_SNOW ? 0.0f : (float)b * 0.25f)) < 1e-6f);
        }
    }
    CHECK(depth3_ground_code(DEPTH3_GROUND_GRASS, 7.0f) == -4.0f);    /* the blend clamped to 1 */
    CHECK(depth3_ground_code(DEPTH3_GROUND_SNOW, 0.7f) == -6.0f);     /* nothing past the last */
    CHECK(depth3_ground_kind(0.0f, NULL) == DEPTH3_GROUND_NONE && depth3_ground_kind(0.4f, NULL) == DEPTH3_GROUND_NONE);
    CHECK(depth3_ground_kind(DEPTH3_VEIL + 0.5f, NULL) == DEPTH3_GROUND_NONE);   /* a veil is no ground */
    CHECK(depth3_ground_kind(-0.5f, NULL) == DEPTH3_GROUND_NONE);   /* fading in from none */
}

static void test_fade(void)
{
    CHECK(depth3_ground_fade(1.0f, 1.0f) == 0.0f && depth3_ground_fade(2.0f, 1.0f) == 0.0f);
    CHECK(depth3_ground_fade(6.0f, 1.0f) == 1.0f && depth3_ground_fade(100.0f, 0.01f) == 1.0f);
    CHECK(SDL_fabsf(depth3_ground_fade(4.0f, 1.0f) - 0.5f) < 1e-6f);
    CHECK(depth3_ground_fade(1.0f, 0.0f) == 1.0f);   /* no footprint: everything shows */
    float last = 0.0f;
    bool rising = true;
    for (int i = 0; i <= 80; i++) {
        const float f = depth3_ground_fade(0.1f * (float)i, 1.0f);
        rising = rising && f >= last && f >= 0.0f && f <= 1.0f;
        last = f;
    }
    CHECK(rising);
    /* The same pattern seen twice as far covers half the pixels: it fades sooner. */
    CHECK(depth3_ground_fade(4.5f, 1.0f) > depth3_ground_fade(4.5f, 2.0f));
}

static void test_snap(void)
{
    const double c = DEPTH3_GROUND_CELL;
    const DVec3 points[3] = { dvec3(0.0, 0.0, 0.0), dvec3(4095.9, -0.1, 199999.5), dvec3(-8192.0, 6.4e6, -1.0) };
    for (int i = 0; i < 3; i++) {
        const DVec3 o = depth3_ground_snap(points[i]);
        const double ax[3] = { points[i].x - o.x, points[i].y - o.y, points[i].z - o.z };
        const double ov[3] = { o.x, o.y, o.z };
        for (int a = 0; a < 3; a++) {
            CHECK(ax[a] >= 0.0 && ax[a] < c);
            CHECK(SDL_fmod(ov[a], c) == 0.0);
        }
    }
}

/* The place in the patterns of world point 'w' as the shader finds it from rows 'u' and eye 'eye'. */
static Vec3 pattern_place(float u[DEPTH3_GROUND_ROWS][4], Vec3 eye, Vec3 w)
{
    const Vec3 v = vec3_sub(w, eye);
    return vec3(u[0][0] * v.x + u[0][1] * v.y + u[0][2] * v.z + u[3][0],
                u[1][0] * v.x + u[1][1] * v.y + u[1][2] * v.z + u[3][1],
                u[2][0] * v.x + u[2][1] * v.y + u[2][2] * v.z + u[3][2]);
}

/* The distance of 'a' from 'b' modulo the cell, on each axis (0 when they are one place in the patterns). */
static double off_cell(Vec3 a, Vec3 b)
{
    const double c = DEPTH3_GROUND_CELL;
    const double d[3] = { (double)a.x - (double)b.x, (double)a.y - (double)b.y, (double)a.z - (double)b.z };
    double most = 0.0;
    for (int i = 0; i < 3; i++) {
        const double r = d[i] - SDL_floor(d[i] / c + 0.5) * c;
        most = SDL_max(most, SDL_fabs(r));
    }
    return most;
}

static void test_rows(void)
{
    Depth3Ground look;
    depth3_ground_default(&look);
    CHECK(look.strength == 1.0f && look.bump == 1.0f && look.reach > 1000.0f && look.rock_full > look.rock_start);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    CHECK(SDL_memcmp(&scene.ground, &look, sizeof look) == 0);

    /* No planet: placed by the world, the eye its own place, up +y. */
    Depth3GroundState st;
    SDL_zero(st);
    float u[DEPTH3_GROUND_ROWS][4];
    const Vec3 eye = vec3(3.0f, 4.0f, 5.0f);
    depth3_ground_rows(&st, &look, eye, u);
    CHECK(u[0][0] == 1.0f && u[1][1] == 1.0f && u[2][2] == 1.0f && u[3][3] == 0.0f);
    CHECK(u[3][0] == 3.0f && u[3][1] == 4.0f && u[3][2] == 5.0f);
    CHECK(u[0][3] == 1.0f && u[1][3] == 1.0f && u[2][3] == look.reach);
    CHECK(u[5][3] > u[6][0]);   /* the cosine where rock starts above the one where it is all rock */

    /* A planet turned and centred below: a ground point's place in the
     * patterns stays put (modulo the cell) as the eye crosses a cell's edge. */
    const Planet3Turn t = planet3_turn_below(0.7, -2.1);
    const DVec3 centre = dvec3(0.0, -RADIUS, 0.0);
    Depth3 d;   /* a collecting pass: depth3_ground_place needs no GPU */
    static Depth3Vertex none[3];
    depth3_begin_collect(&d, none, 3);
    CHECK(!d.ground.placed);
    depth3_ground_place(&d, centre, RADIUS, t.x, t.y, t.z);
    CHECK(d.ground.placed && d.ground.centre.y == -RADIUS);
    st = d.ground;
    const Vec3 ground_point = vec3(12.5f, 0.0f, -30.25f);
    Vec3 first = vec3(0, 0, 0);
    float first_phase = 0.0f;
    bool still = true, jumped = false, phase_still = true;
    for (int i = 0; i <= 40; i++) {
        const Vec3 e = vec3(-1000.0f + 50.0f * (float)i, 20.0f, 700.0f - 40.0f * (float)i);
        depth3_ground_rows(&st, &look, e, u);
        CHECK(u[3][3] == 1.0f);
        const Vec3 q = pattern_place(u, e, ground_point);
        /* The strata's phase at the point: the origin's plus the point's own cycles (as the shader adds them). */
        const double cycles = 0.09 * q.x + 0.42 * q.y + 0.15 * q.z + (double)u[6][1];
        const float phase = (float)(cycles - SDL_floor(cycles));
        if (i == 0) {
            first = q;
            first_phase = phase;
            continue;
        }
        const double moved = SDL_fabs((double)q.x - first.x) + SDL_fabs((double)q.y - first.y) + SDL_fabs((double)q.z - first.z);
        jumped = jumped || (off_cell(q, first) < 0.01 && moved > 1.0);
        still = still && off_cell(q, first) < 0.01;
        const float dp = SDL_fabsf(phase - first_phase);
        phase_still = phase_still && SDL_min(dp, 1.0f - dp) < 0.01f;
    }
    CHECK(still && phase_still);
    CHECK(jumped);   /* the walk crossed at least one cell's edge: the origin did jump */
}

/* An Earth below the eye and a Moon 384,000 km away, offered in both
 * orders: the Earth (the ground under the eye) must hold the frame. Before
 * 2026-12-13 the last offer won, and the Earth's ground was drawn in the
 * Moon's frame: "up" lay along the ground, every face read as a cliff. */
static void test_nearest_planet(void)
{
    const double earth_r = 6371000.0, moon_r = 1737400.0;
    const Planet3Turn et = planet3_turn_below(0.80, 0.12), mt = planet3_turn_below(-0.2, 2.5);
    const DVec3 earth = dvec3(0.0, -earth_r, 0.0);
    const DVec3 moon = dvec3(2.1e8, 1.5e8, -2.6e8);   /* about 384,000 km */
    const DVec3 eye = dvec3(30.0, 1200.0, -45.0);     /* 1.2 km over the Earth's ground */
    static Depth3Vertex none[3];
    Depth3Ground look;
    depth3_ground_default(&look);
    for (int order = 0; order < 2; order++) {
        Depth3 d;
        depth3_begin_collect(&d, none, 3);
        if (order == 0) {
            depth3_ground_place(&d, earth, earth_r, et.x, et.y, et.z);
            depth3_ground_place(&d, moon, moon_r, mt.x, mt.y, mt.z);
        } else {
            depth3_ground_place(&d, moon, moon_r, mt.x, mt.y, mt.z);
            depth3_ground_place(&d, earth, earth_r, et.x, et.y, et.z);
        }
        CHECK(d.ground.offers == 2);
        depth3_ground_choose(&d.ground, eye);
        CHECK(d.ground.placed && d.ground.offers == 0);
        CHECK(d.ground.centre.y == -earth_r && d.ground.x.x == et.x.x && d.ground.z.z == et.z.z);
        /* The shader's "up" at the ground below the eye (origin + q, normalised, back in the world): +y. */
        float u[DEPTH3_GROUND_ROWS][4];
        depth3_ground_rows(&d.ground, &look, dvec3_to_vec3(eye), u);
        const Vec3 q = pattern_place(u, dvec3_to_vec3(eye), vec3(30.0f, 0.0f, -45.0f));
        const DVec3 r = dvec3((double)u[4][0] + q.x, (double)u[4][1] + q.y, (double)u[4][2] + q.z);
        const DVec3 up_frame = dvec3_scale(r, 1.0 / dvec3_length(r));
        const DVec3 up = dvec3_add(dvec3_add(dvec3_scale(et.x, up_frame.x), dvec3_scale(et.y, up_frame.y)),
                                   dvec3_scale(et.z, up_frame.z));
        CHECK(up.y > 0.9999);
        /* The next frame offers nothing: the choice is kept. */
        depth3_ground_choose(&d.ground, eye);
        CHECK(d.ground.placed && d.ground.centre.y == -earth_r);
    }
    /* Seen from just over the Moon, the Moon holds it. */
    Depth3 d;
    depth3_begin_collect(&d, none, 3);
    depth3_ground_place(&d, earth, earth_r, et.x, et.y, et.z);
    depth3_ground_place(&d, moon, moon_r, mt.x, mt.y, mt.z);
    depth3_ground_choose(&d.ground, dvec3_add(moon, dvec3_scale(mt.y, moon_r + 500.0)));
    CHECK(d.ground.centre.x == moon.x && d.ground.centre.z == moon.z);
    /* Offers past the limit are ignored, not written past the list. */
    depth3_begin_collect(&d, none, 3);
    for (int i = 0; i < DEPTH3_GROUND_OFFERS + 3; i++) depth3_ground_place(&d, moon, moon_r, mt.x, mt.y, mt.z);
    CHECK(d.ground.offers == DEPTH3_GROUND_OFFERS);
}

/* A surface that names one kind everywhere: the patch's vertices must carry it. */
static void field_everywhere(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    (void)ctx;
    (void)detail;
    out->height = (float)(dir.y * 10.0);
    out->ground = depth3_ground_code(DEPTH3_GROUND_SOIL, 0.5f);
}

static void test_surface_kinds(void)
{
    PlanetSurface3 a, b;
    planet_surface3_init(&a, SEED, RADIUS, RELIEF);
    planet_surface3_init(&b, SEED, RADIUS, RELIEF);
    int seen[DEPTH3_GROUND_KINDS] = { 0 };
    bool same = true, sea_none = true, in_range = true;
    for (int i = 0; i < SPREAD_POINTS; i++) {
        const DVec3 dir = spread_dir(i, SPREAD_POINTS);
        Planet3Sample sa = { 0 }, sb = { 0 };
        planet_surface3_sample(&a, dir, 20.0, &sa);
        planet_surface3_sample(&b, dir, 20.0, &sb);
        same = same && SDL_memcmp(&sa, &sb, sizeof sa) == 0;
        in_range = in_range && sa.ground <= 0.0f && sa.ground >= -6.0f;
        if (planet_surface3_is_sea(&a, dir)) {
            sea_none = sea_none && sa.ground == 0.0f;
        } else {
            seen[depth3_ground_kind(sa.ground, NULL)]++;
        }
    }
    CHECK(same && sea_none && in_range);
    for (int k = DEPTH3_GROUND_SAND; k < DEPTH3_GROUND_KINDS; k++) CHECK(seen[k] > 0);
    CHECK(seen[DEPTH3_GROUND_NONE] == 0);   /* all land has a kind */

    /* The beach is metres high, not a share of the relief: on a planet of 5 km relief, low
     * plains (10 to 125 m up, where a share of 2.5 % would have been sand) are not sand. */
    PlanetSurface3 tall;
    planet_surface3_init(&tall, SEED, RADIUS, 5000.0);
    int plains = 0;
    bool green = true;
    for (int i = 0; i < SPREAD_POINTS; i++) {
        const DVec3 dir = spread_dir(i, SPREAD_POINTS);
        Planet3Sample got = { 0 };
        planet_surface3_sample(&tall, dir, 20.0, &got);
        if (got.height < 10.0f || got.height > 125.0f) continue;
        plains++;
        green = green && depth3_ground_kind(got.ground, NULL) != DEPTH3_GROUND_SAND && got.albedo.g > got.albedo.r;
    }
    CHECK(plains > 10 && green);

    /* A patch built from a surface carries its kind in every vertex, skirt included. */
    static Planet3Scratch scratch;   /* about 70 KB: not on the stack */
    static Depth3Vertex out[PLANET3_PATCH_VERTICES];
    const Planet3Desc desc = { .radius = 1000.0, .relief = 20.0f, .surface = field_everywhere, .slots = 6 };
    DVec3 centre;
    CHECK(planet3_build_patch(&desc, 2, 1, 0, 1, true, &scratch, out, &centre) == PLANET3_PATCH_VERTICES);
    bool carried = true;
    for (int i = 0; i < PLANET3_PATCH_VERTICES; i++) carried = carried && out[i].see_through == -2.5f;
    CHECK(carried);
}

int main(void)
{
    test_codes();
    test_fade();
    test_snap();
    test_rows();
    test_surface_kinds();
    test_nearest_planet();
    return test_finish();
}
