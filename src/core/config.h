/* =============================================================================
 * core/config.h: game-wide constants in one place
 *
 * Several modules need these numbers (the renderer, the game world, the main
 * loop). Defining them once here avoids several files quietly disagreeing.
 * Every game uses them; they are compile-time constants (enums and macros),
 * so there is nothing to own or free. A number a designer tunes does not
 * belong here: it goes in the game's tuning list.
 *
 * Example (from sample/game/world.c and sample/tests/test_sample.c):
 *     add_score(w, tune.wave_clear_bonus * w->wave, (float)GAME_WIDTH * 0.5f);
 *     for (int t = 0; t < GAME_TICK_RATE * 90; t++) {
 *         world_update(&w, &in, 1, GAME_TICK_DT);
 *     }
 * ============================================================================= */
#pragma once

/* The game's LOGICAL resolution. All gameplay positions are in these units,
 * whatever the real window size. The renderer scales this area to fit the
 * window, adding black bars ("letterboxing") when the shapes don't match. */
enum {
    GAME_WIDTH  = 1920,
    GAME_HEIGHT = 1080,
};

/* Gameplay updates per second. The simulation ALWAYS advances in steps of
 * exactly 1/GAME_TICK_RATE seconds, however fast the screen refreshes. */
enum { GAME_TICK_RATE = 60 };

/* The size of everything IN the play area (ship, enemies, walls, shots,
 * bombs, capsules, bosses, effects) relative to the sizes it was designed
 * at. M11 shrank it to 0.7 to make room for bigger formations and rows
 * that move on their own. Positions on the screen, speeds and the HUD are
 * NOT scaled. Sizes are written as "design size * WORLD_SCALE", and vector
 * shapes are drawn through renderer_push_scale, so one number retunes it. */
#define WORLD_SCALE 0.7f
#define GAME_TICK_DT (1.0f / (float)GAME_TICK_RATE)   /* seconds per tick */
