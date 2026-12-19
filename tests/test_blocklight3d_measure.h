/* =============================================================================
 * tests/test_blocklight3d_measure.h: the block light measured (printed, not
 * checked), for tests/test_blocklight3d.c
 *
 * Land 512 cells tall (-256 .. 255) of three sorts, made by the engine's
 * plain generator (physics/block3d_gen.h) and then decorated: OPEN land
 * (hills, a pond), a FOREST (a tree in every 40 ground cells: a trunk and a
 * ball of leaves), and a CAVE system (caverns about 8 m across under the
 * ground, one in 2000 cells of them a torch). For each: the time to work out
 * one column's own light (what a job does), the pages a column keeps, and
 * so the memory of a ring of radius 16 (33 x 33 = 1089 columns) over land
 * 512 and 768 tall (the taller only adds sky, which keeps no page). Then the
 * mends: a torch placed and taken away in a cave, a block put on the
 * surface, and the worst case, a cavern 481 cells tall and as wide as 3 x 3
 * columns opened to the sky through a shaft and closed again.
 *
 * Kept in a header of its own so it can also be built alone at -O2 for the
 * numbers in physics/blocklight3d.h (a Debug build with the sanitizers is
 * several times slower).
 * ============================================================================= */
#pragma once

#include <stdio.h>
#include "physics/block3d_gen.h"
#include "physics/blocklight3d_internal.h"
#include "test_blocklight3d_world.h"

typedef enum Land { LAND_OPEN, LAND_FOREST, LAND_CAVES } Land;

static const Block3Layers MEASURE_LAYERS = {
    .top = K_DIRT, .under = K_DIRT, .deep = K_STONE, .speck = 0, .water = K_WATER,
    .ground_y = 2, .water_y = 0, .under_depth = 3, .hills = 6.0f, .hill_size = 40.0f, .speck_chance = 0.0f,
};

static double measure_now(void) { return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency(); }

/* Trees or caverns into a draft of the plain land. */
static void decorate(Land land, Uint64 seed, Block3Draft *d)
{
    for (Uint32 z = 0; z < 16; z++) {
        for (Uint32 x = 0; x < 16; x++) {
            const Sint32 wx = d->cx * 16 + (Sint32)x, wz = d->cz * 16 + (Sint32)z;
            const Sint32 top = block3_layers_top(&MEASURE_LAYERS, seed, wx, wz);
            if (land == LAND_FOREST && tl_hash(seed, wx, 0, wz) % 40u == 0 && x >= 2 && x <= 13 && z >= 2 && z <= 13) {
                for (Sint32 y = top + 1; y <= top + 5; y++) block3_draft_set(d, x, y, z, K_LOG);
                for (int dy = 4; dy <= 7; dy++) {
                    for (int dz = -2; dz <= 2; dz++) {
                        for (int dx = -2; dx <= 2; dx++) {
                            if (SDL_abs(dx) + SDL_abs(dz) + SDL_abs(dy - 5) > 3 || (dx == 0 && dz == 0 && dy <= 5)) continue;
                            block3_draft_set(d, (Uint32)((int)x + dx), top + dy, (Uint32)((int)z + dz), K_LEAVES);
                        }
                    }
                }
            }
            if (land != LAND_CAVES) continue;
            for (Sint32 y = -250; y < top - 3; y++) {
                if (tl_hash(seed + 5u, wx >> 3, y >> 3, wz >> 3) % 4u != 0) continue;
                block3_draft_set(d, x, y, z, tl_hash(seed, wx, y, wz) % 2000u == 0 ? K_TORCH : K_AIR);
            }
        }
    }
}

static void load_land(TestLight *t, Land land, Sint32 cx, Sint32 cz)
{
    block3_draft_begin(&g_tl_draft, &t->g->cfg, cx, cz);
    block3_generate_layers(&MEASURE_LAYERS, t->seed, &g_tl_draft);
    decorate(land, t->seed, &g_tl_draft);
    if (block3_column_load_draft(t->g, &g_tl_draft, false) == BLOCK3_LOADED) blocklight3_column_loaded(t->L, &t->work, t->g, cx, cz);
}

/* One column's own light, timed (the best of a few: the machine is shared). */
static double time_column(TestLight *t, Uint32 slot)
{
    double best = 1e9;
    for (int k = 0; k < 5; k++) {
        SDL_memcpy(t->work.scratch, bl3_cinfo(t->L), sizeof(Uint16) * K_COUNT);
        const double t0 = measure_now();
        bl3_column_compute(t->g, slot, t->g->cfg.sections, K_COUNT, t->work.scratch);
        best = SDL_min(best, measure_now() - t0);
    }
    return best;
}

/* An edit and its mend run to the end: the seconds and the cell steps. */
static void time_edit(TestLight *t, Sint32 x, Sint32 y, Sint32 z, Block3Cell cell, const char *what)
{
    const Uint64 steps = t->L->steps;
    const double t0 = measure_now();
    (void)blocklight3_set(t->L, &t->work, t->g, x, y, z, cell);
    t->L->cfg.budget = 1u << 30;
    blocklight3_tick(t->L, &t->work, t->g);
    const double dt = measure_now() - t0;
    printf("  mend: %-40s %8.0f us %8llu steps\n", what, dt * 1e6, (unsigned long long)(t->L->steps - steps));
}

/* The first cell of a cave (air under stone) in column (cx, cz) with stone under it, or y = 0. */
static Sint32 cave_floor(const TestLight *t, Sint32 x, Sint32 z)
{
    for (Sint32 y = -200; y < -20; y++) {
        if (block3_kind_of(block3_get(t->g, x, y, z)) == K_AIR && block3_kind_of(block3_get(t->g, x, y - 1, z)) == K_STONE) return y;
    }
    return 0;
}

static void measure_lands(void)
{
    static const char *const NAMES[3] = { "open land", "forest", "cave system" };
    for (int land = 0; land < 3; land++) {
        TestLight t;
        t.seed = 11;
        if (!tl_make(&t, -256, 32, 32, 25 * 24, 1 << 18, -1)) {
            tl_free(&t);
            return;
        }
        t.seed = 11;
        for (Sint32 cz = 0; cz < 5; cz++) {
            for (Sint32 cx = 0; cx < 5; cx++) load_land(&t, (Land)land, cx, cz);
        }
        const double t0 = measure_now();
        blocklight3_settle(t.L, &t.work, t.g, 1000);
        const double all = measure_now() - t0;
        const double one = time_column(&t, (Uint32)block3_find(t.g, 2, 2));
        const BlockLight3Usage u = blocklight3_usage(t.L);
        const double per = (double)u.pages / 25.0;
        const double ring = 1089.0 * (sizeof(BlockLight3Column) + 32.0 * sizeof(BlockLight3Section) + per * 4096.0) / 1048576.0;
        const double ring768 = ring + 1089.0 * 16.0 * sizeof(BlockLight3Section) / 1048576.0;
        printf("  %-12s a column's own light %6.0f us; 25 columns lit and joined %6.1f ms; %.1f pages a column; ring r16: %.1f MB (512 tall), %.1f MB (768)\n",
               NAMES[land], one * 1e6, all * 1e3, per, ring, ring768);
        if (land == LAND_CAVES) {
            const Sint32 y = cave_floor(&t, 40, 40);
            time_edit(&t, 40, y, 40, BLOCK3_CELL(K_TORCH, 0), "a torch placed in a cave");
            time_edit(&t, 40, y, 40, BLOCK3_CELL(K_AIR, 0), "... and taken away");
        }
        if (land == LAND_OPEN) {
            const Sint32 top = block3_layers_top(&MEASURE_LAYERS, t.seed, 40, 40);
            time_edit(&t, 40, SDL_max(top, 0) + 1, 40, BLOCK3_CELL(K_STONE, 0), "a block put on the surface");
            time_edit(&t, 40, SDL_max(top, 0) + 1, 40, BLOCK3_CELL(K_AIR, 0), "... and dug away");
        }
        tl_free(&t);
    }
}

/* The worst case: a cavern as wide as 3 x 3 columns and 481 cells tall
 * (y -250 .. 230), dark under a roof of stone 24 cells thick, with a shaft
 * through the roof at (24, 24) capped by the world's top cell. Opening the
 * cap makes 505 cells open at once, and the sky spreads 14 cells sideways
 * from every one of them: about 481 x 421 cells. */
static Block3Cell shaft_world(Uint64 seed, Sint32 y_min, Uint32 height, Sint32 x, Sint32 y, Sint32 z)
{
    (void)seed;
    (void)y_min;
    (void)height;
    if (y >= -250 && y <= 230 && x >= 1 && x <= 46 && z >= 1 && z <= 46) return K_AIR;
    if (x == 24 && z == 24 && y > 230 && y < 255) return K_AIR;
    return K_STONE;
}

static void measure_shaft(void)
{
    TestLight t;
    if (!tl_make(&t, -256, 32, 16, 9 * 32 + 64, 1 << 19, -1)) {
        tl_free(&t);
        return;
    }
    for (Sint32 cz = 0; cz < 3; cz++) {
        for (Sint32 cx = 0; cx < 3; cx++) (void)tl_load(&t, shaft_world, cx, cz);
    }
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    time_edit(&t, 24, 255, 24, BLOCK3_CELL(K_AIR, 0), "the worst: a shaft over a 481-cell cavern opened");
    time_edit(&t, 24, 255, 24, BLOCK3_CELL(K_STONE, 0), "... and closed");
    printf("  the queues' peaks: add %u, remove %u entries\n", (unsigned)t.L->raise_peak, (unsigned)t.L->drop_peak);
    tl_free(&t);
}

static void measure(void)
{
    printf("Measured (a Debug build with the sanitizers is several times slower than -O2):\n");
    measure_lands();
    measure_shaft();
}
