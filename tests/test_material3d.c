/* =============================================================================
 * tests/test_material3d.c: the ready-made materials (render3d/material3d.h),
 * headless
 *
 * Every picture repeats with no seam (its last column and row differ from its
 * first no more than neighbouring texels do); the spruce's grain and the
 * brushed aluminium's marks run along u (the colour changes far more down v);
 * a number that names no material makes none.
 * ============================================================================= */
#include <stdio.h>
#include <SDL3/SDL.h>
#include "render3d/material3d.h"

static int g_failed;
#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                        \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
            g_failed++;                                                        \
        }                                                                      \
    } while (0)

static void materials(void)
{
    enum { SIZE = 128 };
    static Uint8 colour[SIZE * SIZE * 4], surface[SIZE * SIZE * 4];
    for (int which = 1; which <= MATERIAL3_COUNT; which++) {
        CHECK(material3_bake(which, SIZE, colour, surface), "material %d not made", which);
        /* The seam: the step across the wrap against the largest step inside. */
        int inside = 0, seam = 0;
        for (int y = 0; y < SIZE; y++) {
            for (int x = 0; x < SIZE; x++) {
                for (int c = 0; c < 3; c++) {
                    const int me = colour[4 * (y * SIZE + x) + c];
                    const int right = colour[4 * (y * SIZE + (x + 1) % SIZE) + c], down = colour[4 * (((y + 1) % SIZE) * SIZE + x) + c];
                    const int step = SDL_max(SDL_abs(me - right), SDL_abs(me - down));
                    if (x == SIZE - 1 || y == SIZE - 1) seam = SDL_max(seam, step);
                    else inside = SDL_max(inside, step);
                }
            }
        }
        CHECK(seam <= inside, "material %d: a seam of %d where its texels step at most %d", which, seam, inside);
    }
    /* The spruce's grain along u: along a row its colour changes much less than down a column. */
    (void)material3_bake(MATERIAL3_SPRUCE, SIZE, colour, surface);
    double along = 0.0, across = 0.0;
    for (int y = 0; y < SIZE - 1; y++) {
        for (int x = 0; x < SIZE - 1; x++) {
            along += SDL_abs(colour[4 * (y * SIZE + x)] - colour[4 * (y * SIZE + x + 1)]);
            across += SDL_abs(colour[4 * (y * SIZE + x)] - colour[4 * ((y + 1) * SIZE + x)]);
        }
    }
    CHECK(across > 2.0 * along, "the spruce's grain does not run along u (%.0f along, %.0f across)", along, across);
    /* The brushed aluminium's streaks along u too: the brush's direction. */
    (void)material3_bake(MATERIAL3_ALUMINIUM, SIZE, colour, surface);
    double brush_along = 0.0, brush_across = 0.0;
    for (int y = 0; y < SIZE - 1; y++) {
        for (int x = 0; x < SIZE - 1; x++) {
            brush_along += SDL_abs(colour[4 * (y * SIZE + x)] - colour[4 * (y * SIZE + x + 1)]);
            brush_across += SDL_abs(colour[4 * (y * SIZE + x)] - colour[4 * ((y + 1) * SIZE + x)]);
        }
    }
    CHECK(brush_across > 2.0 * brush_along, "the aluminium's brush marks do not run along u (%.0f along, %.0f across)", brush_along,
          brush_across);
    CHECK(!material3_bake(0, SIZE, colour, surface) && !material3_bake(MATERIAL3_COUNT + 1, SIZE, colour, surface),
          "a material number that names none was made");
    printf("material3d: %d materials repeat with no seam; spruce changes %.1f times more across its grain\n", MATERIAL3_COUNT,
           across / SDL_max(along, 1.0));
}

int main(void)
{
    materials();
    if (g_failed == 0) printf("material3d: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
