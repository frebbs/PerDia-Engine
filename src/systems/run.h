/* =============================================================================
 * systems/run.h: the rules of a run that arcade games share
 *
 * The bookkeeping nearly every game on the engine repeats: points scaled
 * by the difficulty and rounded, an extra life every so many points (up to
 * a most), and the COMBO: hits in quick succession raise a multiplier, a
 * pause or a lost life drops it back to 1. Plus two small rules about the
 * run as a whole: a game slowed for accessibility stays marked, and a cheat
 * switched on marks the run for good.
 *
 * The engine does not know a game's events or its World, so nothing here
 * emits anything: each call RETURNS what changed (the combo's level moved,
 * a threshold was passed), and the game emits its own events with its own
 * snapshot, in the order it always did. A game's own twists stay in the
 * game: it chooses the window (an upgrade may lengthen it), multiplies the
 * points as it likes before rounding, and decides where an event happens.
 *
 * The score and lives stay plain ints in the game's World (the engine's
 * screens read them there); these functions take pointers to them. A
 * RunCombo is a small struct the game embeds in its World.
 *
 * The arithmetic (order of operations, integer rounding) is exactly that of
 * the games these rules came from, so moving to them changes no replay.
 * Used by sample, arena, rooms, orbit and halls.
 *
 * Example (from arena/game/world.c):
 *     const int gained = run_points(points, difficulty_profile(w->difficulty)->score_multiplier);
 *     w->score += gained;
 *     for (int due = run_lives_due(w->score, &w->next_extra_life, tune.extra_life_every); due > 0; due--) {
 *         if (run_life_won(&w->lives, tune.lives_max)) world_emit(w, EVT_EXTRA_LIFE, 0, x);
 *     }
 *     if (run_combo_hit(&w->combo, tune.combo_window, tune.combo_max)) world_emit(w, EVT_COMBO_CHANGED, w->combo.level, x);
 *     if (run_combo_tick(&w->combo, dt)) world_emit(w, EVT_COMBO_CHANGED, 1, w->player.body.pos.x);
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* ---- Points and extra lives ------------------------------------------- */

/* 'points' times 'multiplier' (the difficulty's), rounded to the nearest
 * whole point: (int)((float)points * multiplier + 0.5f). A game with a
 * second multiplier rounds its own product the same way. */
int run_points(int points, float multiplier);

/* How many extra-life thresholds 'score' has reached: while 'score' is at
 * or past *next_extra_life, moves it on by 'every' and counts one. 0 when
 * 'every' is 0 or less (no extra lives). The caller then calls
 * run_life_won once per threshold, emitting its event for each life won,
 * so each event carries the lives of its moment. */
int run_lives_due(int score, int *next_extra_life, int every);

/* One life won, unless *lives is already 'lives_max': true if it was added. */
bool run_life_won(int *lives, int lives_max);

/* ---- The combo ----------------------------------------------------------- */

/* The combo's state: a plain struct the game embeds in its World. */
typedef struct RunCombo {
    int   level;   /* the multiplier: 1, or more after quick hits (0 in a cleared struct counts as 1) */
    float time;    /* seconds left for the next hit to keep the chain going */
    int   hits;    /* hits in this chain (run_combo_hit_table reads it) */
} RunCombo;

/* A new game: level 1, no time, no hits. */
void run_combo_reset(RunCombo *c);

/* A hit, the "one more per hit" combo: within the window (time left) the
 * level goes up by one, to 'max' at most; otherwise it starts again at 1.
 * The time is 'window' again. True if the level changed (emit it). */
bool run_combo_hit(RunCombo *c, float window, int max);

/* A hit, the "table" combo: the chain's hits count up (or start again at
 * 1 after the window), and the level is the highest L (1 .. max) whose
 * 'hits_for'[L] the chain has reached. 'hits_for' has max + 1 entries
 * ([0] and [1] unused). True if the level changed (a cleared struct's
 * level 0 counts as level 1, as in run_combo_hit). */
bool run_combo_hit_table(RunCombo *c, float window, const int *hits_for, int max);

/* One tick: the time runs down; when it runs out the chain is broken
 * (level 1, no hits). True if the level DROPPED (it was above 1): emit it. */
bool run_combo_tick(RunCombo *c, float dt);

/* Breaks the chain now (a life lost): level 1, no time, no hits. True if
 * the level dropped. */
bool run_combo_break(RunCombo *c);

/* ---- The run as a whole -------------------------------------------------- */

/* The game speed after asking for 'percent': it can only go down, so a run
 * once slowed (no high score) stays marked: SDL_min(speed_percent, percent). */
int run_speed_percent(int speed_percent, int percent);

/* Switches a cheat: *cheat = on, and switching one ON marks the run
 * cheated for good (switching it off again does not un-cheat it). */
void run_cheat_switch(bool *cheat, bool *cheated, bool on);
