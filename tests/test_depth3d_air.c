/* =============================================================================
 * tests/test_depth3d_air.c: a planet's air (render3d/depth3d_air.h), on the CPU
 *
 * The shader's arithmetic has a CPU copy (render3d/depth3d_air.c, step for
 * step); these checks hold it to what the air should look like, with no GPU:
 *   - no air: every field 0, nothing scattered, all light through;
 *   - the eye's height and the blend from the ground's look to the shell's;
 *   - sunlight through the air: nearly all of it at noon, red at sunset (blue
 *     lost), none behind the planet, all of it above the air;
 *   - the sky from the ground: blue overhead (more blue than red scattered),
 *     brighter towards the sun;
 *   - from orbit: a ray that misses the air sees nothing of it; the limb
 *     (a ray grazing the ground's edge) glows brighter than the ground seen
 *     straight down; the night side's air is dark; a ray along the
 *     terminator is redder than one at noon;
 *   - the night flag: packed above every other part of a material code, kept
 *     by depth3_material_surface, and how much of a night glow shows by day,
 *     at dusk and at night, with and without air;
 *   - the pass fitted to the height (depth3_air_fit): shadows off high up,
 *     the sky box pushed beyond the planet, the scene itself when nothing changes;
 *   - the uniform rows, the vertex block's a copy of the fragment block's.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_air.h"
#include "render3d/depth3d_internal.h"   /* depth3_air_fit, depth3_air_uniforms: the pass's side */
#include "render3d/depth3d_surface.h"    /* depth3_material_surface: the night flag survives it */

static const float RADIUS = 200000.0f;

/* An Earth-like air round a planet whose centre is 'RADIUS' below the origin
 * (sea level at y = 0 above the centre). */
static Depth3Air planet_air(void)
{
    Depth3Air air;
    depth3_air_default(&air, vec3(0.0f, -RADIUS, 0.0f), RADIUS);
    return air;
}

static float sum3(Color c)
{
    return c.r + c.g + c.b;
}

static void test_no_air(void)
{
    Depth3Air none;
    depth3_air_default(&none, vec3(1.0f, 2.0f, 3.0f), 0.0f);
    CHECK(none.radius == 0.0f && none.thickness == 0.0f && none.brightness == 0.0f && none.centre.x == 0.0f);
    Color through;
    const Color seen = depth3_air_light(&none, vec3(0, 1, 0), (Color){ 1, 1, 1, 1 }, vec3(0, 2, 0), vec3(0, 1, 0), 1e9f, &through);
    CHECK(seen.r == 0.0f && seen.b == 0.0f && through.r == 1.0f && through.b == 1.0f);
    const Color sun = depth3_air_sunlight(&none, vec3(0, 0, 0), vec3(0, -1, 0));
    CHECK(sun.r == 1.0f && sun.g == 1.0f && sun.b == 1.0f);
    CHECK(depth3_air_altitude(&none, vec3(0, 5000, 0)) == 0.0f && depth3_air_space(&none, vec3(0, 9e5f, 0)) == 0.0f);
}

static void test_height_and_blend(void)
{
    const Depth3Air air = planet_air();
    CHECK(SDL_fabsf(depth3_air_altitude(&air, vec3(0, 1234.0f, 0)) - 1234.0f) < 0.1f);
    CHECK(depth3_air_altitude(&air, vec3(0, -10.0f, 0)) < 0.0f);
    CHECK(depth3_air_space(&air, vec3(0, 2.0f, 0)) == 0.0f && depth3_air_space(&air, vec3(0, 1999.0f, 0)) == 0.0f);
    CHECK(depth3_air_space(&air, vec3(0, 25001.0f, 0)) == 1.0f && depth3_air_space(&air, vec3(0, 8e5f, 0)) == 1.0f);
    float last = 0.0f;
    bool rises = true;
    for (float h = 2000.0f; h <= 25000.0f; h += 500.0f) {
        const float s = depth3_air_space(&air, vec3(0, h, 0));
        rises = rises && s >= last;
        last = s;
    }
    CHECK(rises && depth3_air_space(&air, vec3(0, 13500.0f, 0)) > 0.4f && depth3_air_space(&air, vec3(0, 13500.0f, 0)) < 0.6f);
}

static void test_sunlight(void)
{
    const Depth3Air air = planet_air();
    const Vec3 ground = vec3(0, 0, 0);
    const Color noon = depth3_air_sunlight(&air, ground, vec3(0, 1, 0));
    CHECK(noon.r > 0.85f && noon.b > 0.6f && noon.b < noon.r);
    const Color sunset = depth3_air_sunlight(&air, ground, vec3_normalise(vec3(1.0f, 0.02f, 0.0f), vec3(0, 1, 0)));
    CHECK(sunset.r > 0.2f && sunset.b / sunset.r < 0.5f * (noon.b / noon.r));   /* red: the blue scattered away */
    const Color behind = depth3_air_sunlight(&air, ground, vec3_normalise(vec3(1.0f, -0.5f, 0.0f), vec3(0, 1, 0)));
    CHECK(sum3(behind) < 1e-4f);
    const Color above = depth3_air_sunlight(&air, vec3(0, 500000.0f, 0), vec3(0, 1, 0));
    CHECK(above.r > 0.999f && above.b > 0.999f);
}

static void test_sky_from_the_ground(void)
{
    const Depth3Air air = planet_air();
    const Color white = { 1, 1, 1, 1 };
    const Vec3 eye = vec3(0, 2.0f, 0), sun = vec3_normalise(vec3(0.5f, 0.6f, 0.2f), vec3(0, 1, 0));
    Color through;
    const Color zenith = depth3_air_light(&air, sun, white, eye, vec3(0, 1, 0), 1e30f, &through);
    CHECK(zenith.b > zenith.g && zenith.g > zenith.r && zenith.b > 0.02f && zenith.b < 2.0f);   /* blue overhead */
    CHECK(through.b < through.r && through.r < 1.0f);                                         /* stars dimmed, blue the most */
    const Color towards = depth3_air_light(&air, sun, white, eye, sun, 1e30f, NULL);
    const Color away = depth3_air_light(&air, sun, white, eye, vec3_scale(vec3(sun.x, -sun.y, sun.z), -1.0f), 1e30f, NULL);
    CHECK(sum3(towards) > sum3(away));   /* the haze's glow round the sun */
    /* A wall 100 m away: little air between, almost all of it seen. */
    const Color near = depth3_air_light(&air, sun, white, eye, vec3(1, 0, 0), 100.0f, &through);
    CHECK(through.b > 0.99f && sum3(near) < sum3(zenith));
}

static void test_from_orbit(void)
{
    const Depth3Air air = planet_air();
    const Color white = { 1, 1, 1, 1 };
    const Vec3 sun = vec3(0, 1, 0);   /* noon under the eye */
    const Vec3 eye = vec3(0, 800000.0f, 0);
    Color through;
    /* Away from the planet: no air on the way. */
    const Color out = depth3_air_light(&air, sun, white, eye, vec3(0, 1, 0), 1e30f, &through);
    CHECK(sum3(out) == 0.0f && through.r == 1.0f);
    /* Straight down at the day side: a blue haze over the ground, the ground seen through it. */
    const float down = 800000.0f;
    const Color below = depth3_air_light(&air, sun, white, eye, vec3(0, -1, 0), down, &through);
    CHECK(below.b > below.r && through.r > 0.5f && through.b < through.r);
    /* THE LIMB: a ray passing 10 km over the ground's edge crosses far more air: brighter. */
    const float d = 1000000.0f, tangent = SDL_sqrtf(d * d - (RADIUS + 10000.0f) * (RADIUS + 10000.0f));
    const Vec3 at = vec3(0, (RADIUS + 10000.0f) * (RADIUS + 10000.0f) / d - RADIUS, (RADIUS + 10000.0f) * tangent / d);
    const Vec3 limb_dir = vec3_normalise(vec3_sub(at, eye), vec3(0, -1, 0));
    const Color limb = depth3_air_light(&air, vec3(0, 0, 1), white, eye, limb_dir, 1e30f, NULL);   /* lit from beside */
    CHECK(sum3(limb) > sum3(below) && limb.b > limb.r);
    /* The night side: the sun behind the planet, its air dark. */
    const Color night = depth3_air_light(&air, vec3(0, -1, 0), white, eye, vec3(0, -1, 0), down, NULL);
    CHECK(sum3(night) < 1e-3f * sum3(below));
    /* THE TERMINATOR: looking down where the sun has just set (6 degrees under the ground's
     * horizon, still up for the air above), the air is lit by sunlight that crossed the
     * dense air low down: redder than at noon (with the ground's sunset light, test_sunlight). */
    const Color dusk = depth3_air_light(&air, vec3_normalise(vec3(1.0f, -0.1f, 0.0f), vec3(0, 1, 0)), white, eye, vec3(0, -1, 0), down, NULL);
    CHECK(dusk.r / SDL_max(dusk.b, 1e-9f) > 1.5f * (below.r / below.b));
}

static void test_night_flag(void)
{
    const float plain = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f);
    const float rich = depth3_material_shine(depth3_material_code(DEPTH3_PATTERN_PANELS, 3, 1.0f), 0.5f, 0.8f);
    CHECK(!depth3_material_is_night(plain) && !depth3_material_is_night(rich));
    const float night_rich = depth3_material_night(rich);
    CHECK(depth3_material_is_night(night_rich) && night_rich == rich + (float)DEPTH3_CODE_NIGHT);
    CHECK(depth3_material_night(night_rich) == night_rich);   /* once is enough */
    CHECK(depth3_material_night(-1.0f) == -1.0f && !depth3_material_is_night(-1.0f));   /* the ground's code */
    /* A textured surface keeps the flag, and its number reads the same. */
    const float surfaced = depth3_material_surface(depth3_material_night(plain), 7);
    CHECK(depth3_material_is_night(surfaced) && depth3_material_surface_of(surfaced) == 7);
    CHECK(depth3_material_surface_of(depth3_material_surface(plain, 7)) == 7);
    /* How much shows: none by day, all by night, some at dusk; "up" from the planet's centre with air. */
    const Depth3Air air = planet_air();
    CHECK(depth3_air_night(NULL, vec3(0, 0, 0), vec3(0, 1, 0)) == 0.0f);
    CHECK(depth3_air_night(NULL, vec3(0, 0, 0), vec3(0, -1, 0)) == 1.0f);
    const float dusk = depth3_air_night(NULL, vec3(0, 0, 0), vec3_normalise(vec3(1.0f, -0.02f, 0.0f), vec3(0, 1, 0)));
    CHECK(dusk > 0.0f && dusk < 1.0f);
    /* A place on the planet's side, a quarter turn round: there the sun along +y is on the horizon ... */
    const Vec3 side = vec3(RADIUS, -RADIUS, 0.0f);
    CHECK(depth3_air_night(&air, side, vec3(1, 0, 0)) == 0.0f && depth3_air_night(&air, side, vec3(-1, 0, 0)) == 1.0f);
}

static void test_fit(void)
{
    Depth3Scene scene, fitted;
    depth3_scene_default(&scene);
    CHECK(depth3_air_fit(&scene, &fitted) == &scene);   /* no air: the scene as it is */
    scene.air = planet_air();
    scene.sky_box = 0.0f;
    scene.eye = vec3(0, 2.0f, 0);
    CHECK(depth3_air_fit(&scene, &fitted) == &scene);   /* low, no sky box: nothing to change */
    scene.sky_box = 500.0f;
    const Depth3Scene *low = depth3_air_fit(&scene, &fitted);
    CHECK(low == &fitted && fitted.shadow_strength == scene.shadow_strength && fitted.sky_box > 100000.0f);
    scene.eye = vec3(0, 800000.0f, 0);
    const Depth3Scene *high = depth3_air_fit(&scene, &fitted);
    CHECK(high == &fitted && fitted.shadow_strength == 0.0f && scene.shadow_strength > 0.0f);
    CHECK(fitted.sky_box > 800000.0f + RADIUS);   /* beyond the planet's far edge */
    scene.air.shadow_height = 0.0f;   /* never off */
    CHECK(depth3_air_fit(&scene, &fitted)->shadow_strength == scene.shadow_strength);
}

static void test_uniforms(void)
{
    Depth3Scene scene;
    depth3_scene_default(&scene);
    Depth3FragmentUniforms fu;
    SDL_memset(&fu, 0, sizeof fu);
    depth3_air_uniforms(&scene, &fu);
    CHECK(fu.air_centre[3] == 0.0f && fu.air_mix[1] == 0.0f);   /* no air: the rows stay zero */
    scene.air = planet_air();
    scene.eye = vec3(0, 800000.0f, 0);
    depth3_air_uniforms(&scene, &fu);
    CHECK(fu.air_centre[1] == -RADIUS && fu.air_centre[3] == RADIUS && fu.air_shell[0] == RADIUS + 60000.0f);
    CHECK(fu.air_mix[0] == 1.0f && fu.air_mix[1] == 8.0f && fu.air_scatter[2] > fu.air_scatter[0]);
    fu.eye_time[1] = 800000.0f;
    fu.sun_dir[1] = 1.0f;
    Depth3VertexUniforms vu;
    SDL_memset(&vu, 0, sizeof vu);
    depth3_air_vertex_uniforms(&fu, &vu);
    CHECK(SDL_memcmp(vu.air_centre, fu.air_centre, sizeof vu.air_centre) == 0 && vu.eye_time[1] == 800000.0f &&
          vu.sun_dir[1] == 1.0f && vu.air_mix[1] == 8.0f);
}

int main(void)
{
    printf("test_depth3d_air\n");
    test_no_air();
    test_height_and_blend();
    test_sunlight();
    test_sky_from_the_ground();
    test_from_orbit();
    test_night_flag();
    test_fit();
    test_uniforms();
    return test_finish();
}
