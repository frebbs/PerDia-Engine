/* =============================================================================
 * systems/run.c: the rules of a run that arcade games share (see run.h)
 *
 * Every line here was copied from the games' own world.c, operation for
 * operation, so their replays do not move. tests/test_run.c runs a script
 * of hits, ticks and points through copies of the old code and through
 * these, and compares every value.
 * ============================================================================= */

#include "systems/run.h"

#include <SDL3/SDL_stdinc.h>   /* SDL_min, SDL_max */

int run_points(int points, float multiplier)
{
    /* '+ 0.5f' before the cast rounds to the nearest whole point (the cast
     * alone would cut the fraction off). */
    return (int)((float)points * multiplier + 0.5f);
}

int run_lives_due(int score, int *next_extra_life, int every)
{
    int due = 0;
    /* 'while', not 'if': one big score jump can pass two thresholds. */
    while (every > 0 && score >= *next_extra_life) {
        *next_extra_life += every;
        due++;
    }
    return due;
}

bool run_life_won(int *lives, int lives_max)
{
    if (*lives >= lives_max) return false;
    (*lives)++;   /* the brackets: increment the int it points at, not the pointer */
    return true;
}

void run_combo_reset(RunCombo *c)
{
    *c = (RunCombo){ .level = 1 };   /* a compound literal: the fields not named are zero */
}

bool run_combo_hit(RunCombo *c, float window, int max)
{
    const int before = SDL_max(c->level, 1);
    c->hits  = (c->time > 0.0f) ? c->hits + 1 : 1;
    c->level = (c->time > 0.0f) ? SDL_min(before + 1, max) : 1;
    c->time  = window;
    return c->level != before;
}

bool run_combo_hit_table(RunCombo *c, float window, const int *hits_for, int max)
{
    /* Within the window: the chain goes on. Otherwise this hit starts a new one. */
    c->hits = (c->time > 0.0f) ? c->hits + 1 : 1;
    c->time = window;
    const int before = SDL_max(c->level, 1);   /* a cleared struct's 0 is level 1, as in run_combo_hit */
    int level = 1;
    while (level < max && c->hits >= hits_for[level + 1]) level++;
    c->level = level;
    return level != before;
}

bool run_combo_tick(RunCombo *c, float dt)
{
    if (c->time <= 0.0f) return false;
    c->time -= dt;
    if (c->time > 0.0f) return false;
    return run_combo_break(c);   /* the window ran out */
}

bool run_combo_break(RunCombo *c)
{
    const bool dropped = c->level > 1;
    c->level = 1;
    c->time  = 0.0f;
    c->hits  = 0;
    return dropped;
}

int run_speed_percent(int speed_percent, int percent)
{
    return SDL_min(speed_percent, percent);
}

void run_cheat_switch(bool *cheat, bool *cheated, bool on)
{
    *cheat = on;
    if (on) *cheated = true;
}
