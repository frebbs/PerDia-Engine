/* =============================================================================
 * game/tuning_list.h: the NAME, RANGE and MEANING of every one of this
 * game's tuned numbers
 *
 * Part of the GAME MANIFEST. The VALUES live in data/tuning.cfg: the one
 * place to change them. At build time tools/bake_tuning.py checks the file
 * against this list and bakes it into the program; a Debug build re-reads
 * it while playing (F7). The code reads a number as tune.name (core/tuning.h).
 * The engine's own numbers (menus, the HUD's text size and margin, the
 * difficulty levels) are in core/tuning_engine_list.h with defaults in
 * core/tuning_engine.cfg; data/tuning.cfg changes one by giving it a value,
 * without a line here.
 *
 *     TF(name, min, max, "what it means")   a float
 *     TI(name, min, max, "what it means")   an int
 *     (TFA / TIA: a row of numbers, one per difficulty or craft: halls/ in the engine's folder)
 *
 * min and max are guard rails against typos (the build stops with a
 * message), not design limits. Distances in the world are in metres, on the
 * HUD in game units (the screen is 1920 x 1080), times in seconds.
 *
 * A new number is a line here AND a "name = value" line in
 * data/tuning.cfg (the build says if one is missing).
 *
 * An "X-macro" list: no #pragma once on purpose. It is #included several
 * times, each time with TF and TI defined differently: tuning.h turns every
 * line into a struct field, tuning.c into a row of the name/range table.
 * ============================================================================= */

#ifndef TSECTION
#define TSECTION(title)
#endif

TSECTION("The player")
TF(player_speed, 0.5f, 40.0f,
   "running speed, metres a second (pmove3 move_speed)")
TF(mouse_turn, 0.0f, 0.1f,
   "radians the view turns per pixel of mouse motion")
TF(turn_rate, 0.0f, 10.0f,
   "radians a second the LOOK keys and stick turn the view")
TF(pitch_limit, 0.1f, 1.55f,
   "how far up or down the view may look, radians")

TSECTION("Looks")
TF(fov_degrees, 40.0f, 140.0f,
   "the horizontal field of view")
TF(eye_near, 0.01f, 1.0f,
   "metres: nothing nearer the eye is drawn")
TF(crosshair_size, 0.0f, 100.0f,
   "the crosshair arms, units")
