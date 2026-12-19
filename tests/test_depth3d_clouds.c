/* =============================================================================
 * tests/test_depth3d_clouds.c: a planet's cloud deck (render3d/depth3d_clouds.h), on the CPU
 *
 * The shader's arithmetic has a CPU copy (render3d/depth3d_clouds.c, step
 * for step, in floats); these checks hold it to what the clouds should do,
 * with no GPU:
 *   - the defaults: a deck that is on; depth3_air_default leaves it off;
 *   - the coverage: pure (the same answer twice, the same numbers on every
 *     machine: a few are pinned), 0..1, none at cover 0 or with the deck
 *     off, more of the planet under cloud as the cover rises, nearly all
 *     of it overcast, moving with the wind and still without one, another
 *     weather for another seed, an octave faded in smoothly;
 *   - the planet's frame: the same weather over the same place of a planet
 *     turned in the world;
 *   - near and far: the single clouds hide as much of the planet on average
 *     as the weather's share does from far away, and near by they are
 *     clouds and gaps, not a haze;
 *   - the stretch of a ray in the deck (depth3_clouds_segment): from above it
 *     starts at the top, not at the eye; a ray looking up or level from
 *     above never crosses it; from under it, from the base; inside, from the
 *     eye; on a planet as large as a game's;
 *   - a cloud's shape in the deck: none at its base, thin ones low, thick
 *     ones up to the top;
 *   - the shadow: under thick cloud the sun is dimmed by the shadow's
 *     strength at most, above the deck's middle and with no deck not at all;
 *   - the CPU copy and the shader: each constant of depth3d_clouds.c has the
 *     same value in engine_clouds3d.glsl, and the step and look counts match;
 *   - the uniform rows: their places in the block (its size unchanged), zero
 *     with no deck, filled with one (the single clouds' cells in the spare w
 *     slots), the ground sky's flat layer off under it.
 * ============================================================================= */

#include "test_common.h"

#include <stdio.h>    /* fopen, fread */
#include <string.h>   /* strstr, strncmp */
#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_air.h"
#include "render3d/depth3d_clouds.h"
#include "render3d/depth3d_internal.h"   /* depth3_clouds_uniforms, Depth3FragmentUniforms: the pass's side */

static const float RADIUS = 200000.0f;

/* A direction spread over the sphere for sample i (a golden-angle spiral). */
static Vec3 spread(int i, int count)
{
    const float y = 1.0f - 2.0f * ((float)i + 0.5f) / (float)count;
    const float r = SDL_sqrtf(SDL_max(1.0f - y * y, 0.0f));
    const float a = (float)i * 2.3999632f;
    return vec3(r * SDL_cosf(a), y, r * SDL_sinf(a));
}

/* The share of 'count' directions whose coverage is above one half. */
static float cloudy_share(const Depth3Clouds *c, int count)
{
    int n = 0;
    for (int i = 0; i < count; i++) n += depth3_clouds_cover(c, RADIUS, spread(i, count), 0.0f, 5.0f) > 0.5f ? 1 : 0;
    return (float)n / (float)count;
}

static void test_defaults(void)
{
    Depth3Clouds c;
    depth3_clouds_default(&c);
    CHECK(c.on && c.cover > 0.0f && c.cover < 1.0f && c.top > c.base && c.base > 0.0f);
    CHECK(c.scale > c.finest && c.finest > 0.0f && c.density > 0.0f && c.shadow > 0.0f && c.shadow <= 1.0f);
    CHECK(c.axis_y.y == 1.0f && c.axis_x.x == 1.0f && c.axis_z.z == 1.0f && c.light.r > 0.0f);
    Depth3Air air;
    depth3_air_default(&air, vec3(0.0f, -RADIUS, 0.0f), RADIUS);
    CHECK(!air.clouds.on && air.clouds.cover == 0.0f);
    CHECK(depth3_clouds_cover_at(&air, vec3(0, 0, 0), 0.0f) == 0.0f);
    CHECK(depth3_clouds_sun(&air, vec3(0, 0, 0), vec3(0, 1, 0), 0.0f) == 1.0f);
}

static void test_coverage(void)
{
    Depth3Clouds c;
    depth3_clouds_default(&c);
    bool same = true, inside = true;
    for (int i = 0; i < 500; i++) {
        const Vec3 d = spread(i, 500);
        const float a = depth3_clouds_cover(&c, RADIUS, d, 12.5f, 5.0f), b = depth3_clouds_cover(&c, RADIUS, d, 12.5f, 5.0f);
        same = same && a == b;
        inside = inside && a >= 0.0f && a <= 1.0f;
    }
    CHECK(same && inside);
    /* Pinned: the same numbers on every machine (integer hash, floats in a fixed order). */
    CHECK(SDL_fabsf(depth3_clouds_cover(&c, RADIUS, spread(13, 64), 100.0f, 5.5f) - 0.60705322f) < 1e-6f);
    CHECK(SDL_fabsf(depth3_clouds_cover(&c, RADIUS, spread(23, 64), 0.0f, 7.0f) - 0.414067119f) < 1e-6f);
    CHECK(SDL_fabsf(depth3_clouds_cover(&c, RADIUS, spread(39, 64), 3600.0f, 2.0f) - 0.739340127f) < 1e-6f);
    /* Cover: none at 0, more as it rises, nearly all overcast. */
    Depth3Clouds k = c;
    k.cover = 0.0f;
    CHECK(cloudy_share(&k, 400) == 0.0f);
    k.cover = 0.2f;
    const float few = cloudy_share(&k, 2000);
    k.cover = 0.5f;
    const float half = cloudy_share(&k, 2000);
    k.cover = 1.0f;
    const float all = cloudy_share(&k, 2000);
    CHECK(few < half && half < all && few < 0.3f && half > 0.35f && half < 0.65f && all > 0.99f);   /* overcast: all */
    k = c;
    k.on = false;
    CHECK(cloudy_share(&k, 200) == 0.0f);
    /* The wind moves the weather; without one it stays put. */
    int moved = 0, still = 0;
    Depth3Clouds calm = c;
    calm.wind = vec3(0.0f, 0.0f, 0.0f);
    for (int i = 0; i < 300; i++) {
        const Vec3 d = spread(i, 300);
        moved += depth3_clouds_cover(&c, RADIUS, d, 0.0f, 5.0f) != depth3_clouds_cover(&c, RADIUS, d, 2000.0f, 5.0f) ? 1 : 0;
        still += depth3_clouds_cover(&calm, RADIUS, d, 0.0f, 5.0f) == depth3_clouds_cover(&calm, RADIUS, d, 2000.0f, 5.0f) ? 1 : 0;
    }
    CHECK(moved > 30 && still == 300);
    /* Another seed, another weather. */
    Depth3Clouds other = c;
    other.seed = 2u;
    int differ = 0;
    for (int i = 0; i < 300; i++) {
        const Vec3 d = spread(i, 300);
        differ += SDL_fabsf(depth3_clouds_cover(&c, RADIUS, d, 0.0f, 5.0f) - depth3_clouds_cover(&other, RADIUS, d, 0.0f, 5.0f)) > 0.05f;
    }
    CHECK(differ > 30);
    /* A fraction of an octave fades it in: no jump at a whole number. */
    bool smooth = true;
    for (int i = 0; i < 200; i++) {
        const Vec3 d = spread(i, 200);
        const float lo = depth3_clouds_cover(&c, RADIUS, d, 0.0f, 3.0f), hi = depth3_clouds_cover(&c, RADIUS, d, 0.0f, 3.001f);
        smooth = smooth && SDL_fabsf(lo - hi) < 0.02f;
    }
    CHECK(smooth);
}

/* A planet turned a quarter round the world's y: the weather over a place
 * is the weather over the same place of the planet. */
static void test_planet_frame(void)
{
    Depth3Air air;
    depth3_air_default(&air, vec3(10.0f, -RADIUS, 20.0f), RADIUS);
    depth3_clouds_default(&air.clouds);
    /* The planet's x along the world's -z, its z along the world's x. */
    depth3_clouds_turn(&air.clouds, vec3(0.0f, 0.0f, -1.0f), vec3(0.0f, 1.0f, 0.0f), vec3(1.0f, 0.0f, 0.0f));
    bool same = true;
    for (int i = 0; i < 200; i++) {
        const Vec3 d = spread(i, 200);   /* in the planet's frame */
        const Vec3 world = vec3(d.z, d.y, -d.x);   /* the same direction in the world */
        const Vec3 point = vec3_add(air.centre, vec3_scale(world, RADIUS + 2500.0f));
        const float a = depth3_clouds_cover_at(&air, point, 30.0f);
        const float b = depth3_clouds_cover(&air.clouds, RADIUS, d, 30.0f, (float)DEPTH3_CLOUDS_OCTAVES);
        same = same && SDL_fabsf(a - b) < 1e-3f;
    }
    CHECK(same);
}

static void test_shape_and_shadow(void)
{
    CHECK(depth3_clouds_density(1.0f, 0.0f) == 0.0f && depth3_clouds_density(0.0f, 0.5f) == 0.0f);
    CHECK(depth3_clouds_density(0.2f, 0.9f) == 0.0f && depth3_clouds_density(0.2f, 0.2f) > 0.0f);   /* thin: low */
    CHECK(depth3_clouds_density(1.0f, 0.7f) > 0.5f && depth3_clouds_density(1.0f, 0.5f) > depth3_clouds_density(0.4f, 0.5f));
    Depth3Air air;
    depth3_air_default(&air, vec3(0.0f, -RADIUS, 0.0f), RADIUS);
    depth3_clouds_default(&air.clouds);
    air.clouds.cover = 1.0f;   /* overcast */
    float least = 1.0f, most = 0.0f;
    for (int i = 0; i < 200; i++) {
        const Vec3 sun = vec3_normalise(vec3(SDL_sinf((float)i), 2.0f, SDL_cosf((float)i * 0.7f)), vec3(0, 1, 0));
        const float s = depth3_clouds_sun(&air, vec3((float)i * 900.0f, 5.0f, 0.0f), sun, 0.0f);
        least = SDL_min(least, s);
        most = SDL_max(most, s);
    }
    CHECK(least >= 1.0f - air.clouds.shadow - 1e-5f && least < 0.6f && most <= 1.0f);
    CHECK(depth3_clouds_sun(&air, vec3(0.0f, 9000.0f, 0.0f), vec3(0, 1, 0), 0.0f) == 1.0f);   /* above the deck */
    air.clouds.cover = 0.0f;
    CHECK(depth3_clouds_sun(&air, vec3(0.0f, 5.0f, 0.0f), vec3(0, 1, 0), 0.0f) == 1.0f);
}

/* The single clouds keep the weather's share on average: far away (no
 * octave of them) the coverage is the share itself, so the clouds must
 * hide as much of the planet near by as they do from far away. Over many
 * places of a large planet, at every cover. */
static void test_far_matches_near(void)
{
    Depth3Clouds c;
    depth3_clouds_default(&c);
    const float big = 1500000.0f;   /* a game's planet: thousands of single clouds round it */
    static const float COVERS[] = { 0.1f, 0.25f, 0.5f, 0.75f, 0.9f };
    for (size_t j = 0; j < sizeof COVERS / sizeof COVERS[0]; j++) {
        c.cover = COVERS[j];
        double near = 0.0, far = 0.0;
        const int n = 6000;
        for (int i = 0; i < n; i++) {
            const Vec3 d = spread(i, n);
            near += depth3_clouds_cover(&c, big, d, 0.0f, (float)DEPTH3_CLOUDS_OCTAVES);
            far += depth3_clouds_cover(&c, big, d, 0.0f, (float)DEPTH3_CLOUDS_WEATHER_OCTAVES);
            CHECK(depth3_clouds_cover(&c, big, d, 0.0f, (float)DEPTH3_CLOUDS_WEATHER_OCTAVES) ==
                  depth3_clouds_share(&c, big, d, 0.0f, (float)DEPTH3_CLOUDS_WEATHER_OCTAVES));
        }
        if (SDL_fabs(near - far) / n >= 0.04) printf("  cover %.2f: near %.3f, far %.3f\n", (double)c.cover, near / n, far / n);
        CHECK(SDL_fabs(near - far) / n < 0.04);
    }
    /* Single clouds: near by, a scattered sky is clouds and gaps (most
     * places nearly clear or nearly thick), not an even haze. */
    c.cover = 0.25f;
    int clear = 0, thick = 0;
    for (int i = 0; i < 2000; i++) {
        const float v = depth3_clouds_cover(&c, big, spread(i, 2000), 0.0f, (float)DEPTH3_CLOUDS_OCTAVES);
        clear += v < 0.05f;
        thick += v > 0.6f;
    }
    CHECK(clear > 1000 && thick > 150);
}

/* Which rays cross the deck, and where: from 10 km above a planet as large
 * as a game's (floats hold its metres to well under one), from under it,
 * from inside it. */
static void test_segment(void)
{
    const float big = 1500000.0f;
    Depth3Air air;
    depth3_air_default(&air, vec3(0.0f, -big, 0.0f), big);
    float t0, t1;
    CHECK(!depth3_clouds_segment(&air, vec3(0.0f, 10000.0f, 0.0f), vec3(0, -1, 0), 1e30f, &t0, &t1));   /* no deck */
    CHECK(t0 == 0.0f && t1 == 0.0f);
    depth3_clouds_default(&air.clouds);
    const float base = air.clouds.base, top = air.clouds.top;
    /* From above, straight down: from the top to the base, not from the eye. */
    CHECK(depth3_clouds_segment(&air, vec3(0.0f, 10000.0f, 0.0f), vec3(0, -1, 0), 1e30f, &t0, &t1));
    CHECK(SDL_fabsf(t0 - (10000.0f - top)) < 1.0f && SDL_fabsf(t1 - (10000.0f - base)) < 1.0f);
    /* ... ended by a face drawn before the base; none for a face above the top. */
    CHECK(depth3_clouds_segment(&air, vec3(0.0f, 10000.0f, 0.0f), vec3(0, -1, 0), 7500.0f, &t0, &t1) && t1 == 7500.0f);
    CHECK(!depth3_clouds_segment(&air, vec3(0.0f, 10000.0f, 0.0f), vec3(0, -1, 0), 5000.0f, &t0, &t1));
    /* From above, looking up or level: the ray never comes down to the deck. */
    CHECK(!depth3_clouds_segment(&air, vec3(0.0f, 10000.0f, 0.0f), vec3(0, 1, 0), 1e30f, &t0, &t1));
    CHECK(!depth3_clouds_segment(&air, vec3(0.0f, 10000.0f, 0.0f), vec3(1, 0, 0), 1e30f, &t0, &t1));
    /* Slanting down: longer than straight down, still in it. */
    const Vec3 slant = vec3_normalise(vec3(1.0f, -1.0f, 0.0f), vec3(0, -1, 0));
    CHECK(depth3_clouds_segment(&air, vec3(0.0f, 10000.0f, 0.0f), slant, 1e30f, &t0, &t1));
    CHECK(t0 > 10000.0f - top && t1 - t0 > top - base);
    /* Grazing the top from far above: in through the top and out again, never at the base. */
    const float r_eye = big + 100000.0f, r_graze = big + 0.5f * (base + top);
    const Vec3 graze = vec3(SDL_sqrtf(1.0f - (r_graze / r_eye) * (r_graze / r_eye)), -r_graze / r_eye, 0.0f);
    CHECK(depth3_clouds_segment(&air, vec3(0.0f, 100000.0f, 0.0f), graze, 1e30f, &t0, &t1) && t1 > t0);
    /* From under it, straight up: from the base to the top; straight down: none. */
    CHECK(depth3_clouds_segment(&air, vec3(0.0f, 12.0f, 0.0f), vec3(0, 1, 0), 1e30f, &t0, &t1));
    CHECK(SDL_fabsf(t0 - (base - 12.0f)) < 1.0f && SDL_fabsf(t1 - (top - 12.0f)) < 1.0f);
    CHECK(!depth3_clouds_segment(&air, vec3(0.0f, 12.0f, 0.0f), vec3(0, -1, 0), 1e30f, &t0, &t1));
    /* From inside: from the eye. */
    CHECK(depth3_clouds_segment(&air, vec3(0.0f, 2000.0f, 0.0f), vec3(0, -1, 0), 1e30f, &t0, &t1));
    CHECK(t0 == 0.0f && SDL_fabsf(t1 - (2000.0f - base)) < 1.0f);
}

/* ---- The CPU copy and the shader -------------------------------------------- */

static char g_c_text[32768], g_glsl_text[32768];   /* the two files' texts (static: too big for the stack) */

static bool read_text(const char *path, char *out, size_t size)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) return false;
    const size_t n = fread(out, 1, size - 1, f);
    fclose(f);
    out[n] = '\0';
    return n > 0 && n < size - 1;   /* all of it, with room for the '\0' */
}

/* The value 'name' is given in 'text' ("NAME = value;" on a line starting
 * with const or static const), into 'out' without spaces or a float's 'f'. */
static bool value_of(const char *text, const char *name, char *out, size_t size)
{
    const size_t len = strlen(name);
    for (const char *p = strstr(text, name); p != NULL; p = strstr(p + 1, name)) {
        if (p == text || p[-1] != ' ' || (p[len] != ' ' && p[len] != '=')) continue;   /* a longer name */
        const char *q = p + len;
        while (*q == ' ') q++;
        if (*q != '=') continue;
        q++;
        while (*q == ' ') q++;
        size_t n = 0;
        while (q[n] != ';' && q[n] != '\0' && q[n] != '\n' && n + 1 < size) { out[n] = q[n]; n++; }
        if (n > 0 && out[n - 1] == 'f') n--;
        out[n] = '\0';
        return n > 0;
    }
    return false;
}

static void test_matches_the_shader(void)
{
    const bool read = read_text(PERDIA_SOURCE_DIR "/src/render3d/depth3d_clouds.c", g_c_text, sizeof g_c_text) &&
                      read_text(PERDIA_SOURCE_DIR "/assets/shaders/engine_clouds3d.glsl", g_glsl_text, sizeof g_glsl_text);
    CHECK(read);
    if (!read) return;
    static const char *const NAMES[] = { "HASH_MUL", "CORNER_X", "CORNER_Y", "CORNER_Z", "PUFF_SEED",
                                         "CONTRAST", "GAIN", "WARP", "SPREAD", "PUFF_MID", "PUFF_TILT", "PUFF_BEND",
                                         "EDGE_OUT", "EDGE", "LOW_TOP", "SHADOW_FULL", "SHADOW_OCTAVES" };
    /* sizeof an array over sizeof one element: how many names (a pointer would not know). */
    for (size_t i = 0; i < sizeof NAMES / sizeof NAMES[0]; i++) {
        char a[64], b[64];
        const bool both = value_of(g_c_text, NAMES[i], a, sizeof a) && value_of(g_glsl_text, NAMES[i], b, sizeof b);
        if (!both || strcmp(a, b) != 0) printf("  %s: C '%s', shader '%s'\n", NAMES[i], both ? a : "?", both ? b : "?");
        CHECK(both && strcmp(a, b) == 0);
    }
    char v[64];
    CHECK(value_of(g_glsl_text, "CLOUDS_OCTAVES", v, sizeof v) && SDL_atoi(v) == DEPTH3_CLOUDS_OCTAVES);
    CHECK(value_of(g_glsl_text, "CLOUDS_SKY_STEPS", v, sizeof v) && SDL_atoi(v) == DEPTH3_CLOUDS_SKY_STEPS);
    CHECK(value_of(g_glsl_text, "CLOUDS_FACE_STEPS", v, sizeof v) && SDL_atoi(v) == DEPTH3_CLOUDS_FACE_STEPS);
    CHECK(value_of(g_glsl_text, "CLOUDS_INSIDE_STEPS", v, sizeof v) && SDL_atoi(v) == DEPTH3_CLOUDS_INSIDE_STEPS);
    CHECK(value_of(g_glsl_text, "WEATHER_OCTAVES", v, sizeof v) && SDL_atoi(v) == DEPTH3_CLOUDS_WEATHER_OCTAVES);
    CHECK(value_of(g_glsl_text, "CLOUDS_SKY_LOOKS", v, sizeof v) && SDL_atoi(v) == DEPTH3_CLOUDS_SKY_LOOKS);
    CHECK(value_of(g_glsl_text, "CLOUDS_FACE_LOOKS", v, sizeof v) && SDL_atoi(v) == DEPTH3_CLOUDS_FACE_LOOKS);
    /* The look-ups' arrays are as large as the most either kind takes. */
    CHECK(value_of(g_glsl_text, "CLOUDS_LOOKS_MOST", v, sizeof v) &&
          SDL_atoi(v) == SDL_max(DEPTH3_CLOUDS_SKY_LOOKS, DEPTH3_CLOUDS_FACE_LOOKS));
}

static void test_uniforms(void)
{
    CHECK(sizeof(Depth3FragmentUniforms) == 1936u);   /* the cloud deck's eight rows, then the probes' one (depth3d_probes.h) */
    CHECK(offsetof(Depth3FragmentUniforms, clouds_shape) == 112u * 16u);
    CHECK(offsetof(Depth3FragmentUniforms, clouds_axis_z) == 119u * 16u);
    static Depth3Scene scene;   /* large (its lights): static */
    depth3_scene_default(&scene);
    static Depth3FragmentUniforms u;
    SDL_memset(&u, 0, sizeof u);
    u.air[1] = 0.4f;
    depth3_clouds_uniforms(&scene, &u);   /* no air: nothing */
    CHECK(u.clouds_sky[2] == 0.0f && u.clouds_shape[1] == 0.0f && u.air[1] == 0.4f);
    depth3_air_default(&scene.air, vec3(0.0f, -RADIUS, 0.0f), RADIUS);
    depth3_clouds_uniforms(&scene, &u);   /* air, no deck: nothing */
    CHECK(u.clouds_sky[2] == 0.0f && u.air[1] == 0.4f);
    depth3_clouds_default(&scene.air.clouds);
    scene.air.clouds.cover = 0.7f;
    scene.time = 50.0f;
    depth3_clouds_uniforms(&scene, &u);
    CHECK(u.clouds_sky[2] == 1.0f && u.air[1] == 0.0f && u.clouds_shape[0] == 0.7f);
    CHECK(u.clouds_shape[1] == RADIUS + scene.air.clouds.base && u.clouds_shape[2] == RADIUS + scene.air.clouds.top);
    CHECK(SDL_fabsf(u.clouds_drift[0] - scene.air.clouds.wind.x * 50.0f / scene.air.clouds.scale) < 1e-6f);
    CHECK(u.clouds_drift[3] > 0.0f && u.clouds_axis_y[1] == 1.0f && u.clouds_noise[3] == 1.0f);
    /* The single clouds' cells in the axes' spare w slots. */
    const Depth3Clouds *c = &scene.air.clouds;
    CHECK(u.clouds_axis_x[3] == c->cell && u.clouds_axis_y[3] == RADIUS / c->cell && u.clouds_axis_z[3] == c->scale / c->cell);
}

int main(void)
{
    printf("test_depth3d_clouds\n");
    test_defaults();
    test_coverage();
    test_planet_frame();
    test_far_matches_near();
    test_segment();
    test_shape_and_shadow();
    test_matches_the_shader();
    test_uniforms();
    return test_finish();
}
