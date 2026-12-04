/* =============================================================================
 * core/difficulty.c: the difficulty table
 * ============================================================================= */

#include "core/difficulty.h"
#include "core/tuning.h"   /* M16: the numbers per level */

#include <SDL3/SDL_stdinc.h>   /* SDL_expf */

/* The names; the numbers come from data/tuning.cfg (difficulty_profile). */
static DifficultyProfile PROFILES[DIFFICULTY_COUNT] = {
    [DIFFICULTY_EASY] = { .name = "EASY" },
    [DIFFICULTY_NORMAL] = { .name = "NORMAL" },
    [DIFFICULTY_HARD] = { .name = "HARD" },
    [DIFFICULTY_INSANE] = { .name = "INSANE" },
};

float wave_pressure(int wave, Difficulty d)
{
    const DifficultyProfile *p = difficulty_profile(d);
    int steps = SDL_max(wave, 1) - 1 + p->pressure_head_start;   /* waves along the curve */
    /* 1 - e^(-x): 0 at x = 0, and it approaches 1 but never reaches it.
     * Dividing by 10 sets how fast: after 10 more waves it's 63% there. */
    return p->pressure_scale * (1.0f - SDL_expf(-(float)steps / 10.0f));
}

const DifficultyProfile *difficulty_profile(Difficulty d)
{
    if (d < 0 || d >= DIFFICULTY_COUNT) {
        d = DIFFICULTY_NORMAL;
    }
    /* M16: the numbers come from the tuning file (one column per level:
     * difficulty_lives = 5 3 3 2), copied in on every call so an F7 reload
     * in a Debug build applies at once. The table keeps only the names. */
    DifficultyProfile *p = &PROFILES[d];
    const int i = (int)d;
    p->lives = tune.difficulty_lives[i];
    p->respawn_invuln = tune.difficulty_respawn_invuln[i];
    p->score_multiplier = tune.difficulty_score_multiplier[i];
    p->pressure_head_start = tune.difficulty_pressure_head_start[i];
    p->pressure_scale = tune.difficulty_pressure_scale[i];
    return p;   /* address of an element of the static table */
}
