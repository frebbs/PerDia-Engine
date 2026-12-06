/* =============================================================================
 * tests/test_shine3d.c: the SHINE of a material and the reflections' scene
 * settings (render3d/depth3d_reflect.c, render3d/depth3d.h), headless
 *
 * The shader (engine_depth3d.frag) takes a vertex's material code apart as
 * pattern + 16 x detail + 256 x strength + 16384 x (shine + 8 x gloss), so
 * what is checked here is that packing, taken apart the shader's way: no
 * shine leaves a code as it was; shine and gloss come back to the nearest
 * of their 7 steps; the detail and the pattern under it are untouched; the
 * largest code is a whole number a float holds exactly (below 2^24).
 * depth3_set_shine reaches depth3_polygon's vertices and a new frame starts
 * with none. The scene has no cube map unless a game asks, and its
 * reflections are as bright as the sky when it does.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"

/* A code taken apart as engine_depth3d.frag does: the shine part first,
 * then the rest (pattern, detail, strength step). */
typedef struct Parts { int pattern, detail, strength, shine, gloss; } Parts;

static Parts take_apart(float code_f)
{
    const double code = SDL_floor((double)code_f + 0.5);
    const double shine_code = SDL_floor(code / (double)DEPTH3_CODE_SHINE);
    const double rest = code - shine_code * (double)DEPTH3_CODE_SHINE;
    return (Parts){
        .pattern = (int)SDL_fmod(rest, DEPTH3_CODE_DETAIL),
        .detail = (int)SDL_fmod(SDL_floor(rest / (double)DEPTH3_CODE_DETAIL), (double)DEPTH3_CODE_DETAIL),
        .strength = (int)SDL_floor(rest / (double)DEPTH3_CODE_STRENGTH),
        .shine = (int)SDL_fmod(shine_code, DEPTH3_SHINE_STEPS + 1),
        .gloss = (int)SDL_floor(shine_code / (DEPTH3_SHINE_STEPS + 1)),
    };
}

static void test_packing(void)
{
    /* No shine: the code as it was, detail or none. */
    const float plain = depth3_material_code(DEPTH3_PATTERN_PANELS, 3, 1.0f);
    CHECK(depth3_material_shine(plain, 0.0f, 1.0f) == plain);
    CHECK(depth3_material_shine((float)DEPTH3_PATTERN_HULL, 0.0f, 0.0f) == (float)DEPTH3_PATTERN_HULL);
    /* Shine and gloss to the nearest of 7 steps; what was under them kept. */
    const Parts p = take_apart(depth3_material_shine(plain, 0.6f, 0.15f));
    CHECK(p.pattern == DEPTH3_PATTERN_PANELS && p.detail == 3);
    CHECK(p.strength == take_apart(plain).strength);
    CHECK(p.shine == 4 && p.gloss == 1);   /* 0.6 x 7 = 4.2, 0.15 x 7 = 1.05 */
    /* Kept within 0..1: past the ends, the ends. */
    const Parts ends = take_apart(depth3_material_shine((float)DEPTH3_PATTERN_PLAIN, 3.0f, -1.0f));
    CHECK(ends.shine == DEPTH3_SHINE_STEPS && ends.gloss == 0 && ends.pattern == DEPTH3_PATTERN_PLAIN);
    /* The largest code: every part at its top, a whole number a float holds. */
    const float top = depth3_material_shine(depth3_material_code(DEPTH3_PATTERN_GLASS, DEPTH3_MAX_DETAILS,
                                                                 DEPTH3_STRENGTH_MAX), 1.0f, 1.0f);
    CHECK(top < 16777216.0f && top == SDL_floorf(top));
    const Parts t = take_apart(top);
    CHECK(t.shine == DEPTH3_SHINE_STEPS && t.gloss == DEPTH3_SHINE_STEPS);
    CHECK(t.pattern == DEPTH3_PATTERN_GLASS && t.detail == DEPTH3_MAX_DETAILS && t.strength == DEPTH3_STRENGTH_STEPS);
}

/* depth3_set_shine reaches the polygons drawn after it; a new frame starts with none. */
static void test_set_shine(void)
{
    static const Vec3 TRI[3] = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
    static Depth3Vertex buffer[16];
    const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    Depth3 d;
    depth3_begin_collect(&d, buffer, 16);
    CHECK(depth3_begin(&d, NULL));
    depth3_set_shine(&d, 1.0f, 1.0f);
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), white, 0.0f, DEPTH3_PATTERN_PLAIN);
    const Parts p = take_apart(buffer[0].pattern);
    CHECK(p.shine == DEPTH3_SHINE_STEPS && p.gloss == DEPTH3_SHINE_STEPS && p.pattern == DEPTH3_PATTERN_PLAIN);
    depth3_end(&d, NULL, NULL);
    CHECK(depth3_begin(&d, NULL));
    depth3_polygon(&d, TRI, 3, vec3(0, 0, 1), white, 0.0f, DEPTH3_PATTERN_PLAIN);
    CHECK(buffer[0].pattern == (float)DEPTH3_PATTERN_PLAIN);
    depth3_end(&d, NULL, NULL);
}

/* No cube map unless asked for; as bright as the sky when it is. */
static void test_scene_defaults(void)
{
    Depth3Scene s;
    depth3_scene_default(&s);
    CHECK(s.sky_cube == 0);
    CHECK(s.reflect_strength == 1.0f);
}

int main(void)
{
    printf("test_shine3d\n");
    test_packing();
    test_set_shine();
    test_scene_defaults();
    return test_finish();
}
