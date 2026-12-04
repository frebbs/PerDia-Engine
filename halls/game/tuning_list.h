/* =============================================================================
 * game/tuning_list.h: the NAME, RANGE and MEANING of every gameplay number
 *
 * Part of the GAME MANIFEST (the lists a game supplies to the engine): the
 * game's OWN numbers. (The engine's numbers, the layout of its menus and
 * screens, are in core/tuning_engine_list.h with defaults; a game changes one
 * by giving it a value in data/tuning.cfg, without listing it here.)
 * The VALUES live in data/tuning.cfg: that file
 * is the one place to change them, for every build. At build time
 * tools/bake_tuning.py reads it and writes <build>/generated/tuning_values.h,
 * which is compiled into the game, so a Release build plays exactly what
 * the file says (and players can't change it afterwards). Debug builds can
 * also re-read the file while playing: F7.
 * The engine reads it as core/tuning.h.
 *
 * Each line here is one number:
 *     TF(name, min, max, "what it means")   a float (a decimal number)
 *     TI(name, min, max, "what it means")   an int  (a whole number)
 *     TFA(name, count, min, max, "what it means", "names of the columns")
 *     TIA(...)                               the same, ONE VALUE PER TYPE:
 *         a row of 'count' numbers, e.g. one per difficulty. In the file:
 *         difficulty_lives = 5 3 3 2   (the columns are named in the comment)
 *         The code reads tune.difficulty_lives[DIFFICULTY_HARD].
 * The code reads it as tune.name. Distances in the world are in metres, on the HUD in game units (the
 * screen is 1920 x 1080), times in seconds.
 * min and max are guard rails against typos in the file (the build stops
 * with a message), not design limits.
 *
 * Adding a number: a line here AND a "name = value" line in data/tuning.cfg
 * (the build tells you if one is missing).
 *
 * HOW IT WORKS (an "X-macro"): this file has no #pragma once on purpose. It
 * is #included several times, each time with TF and TI defined differently:
 * tuning.h turns every line into a struct field, tuning.c into a row of the
 * name/range table. One list, several uses.
 * ============================================================================= */

#ifndef TSECTION
#define TSECTION(title)
#endif
#ifndef TFA
#define TFA(name, count, lo, hi, doc, cols)
#endif
#ifndef TIA
#define TIA(name, count, lo, hi, doc, cols)
#endif

TSECTION("Game flow and scoring")
TF(game_over_input_delay, 0.0f, 10.0f,
   "seconds of GAME OVER before FIRE plays again")
TF(level_clear_time, 0.0f, 20.0f,
   "seconds after reaching the exit before the halls start again")
TF(respawn_time, 0.0f, 10.0f,
   "seconds from a death to the next life at the start")
TI(exit_bonus, 0, 100000,
   "points for reaching the exit, times the wave")
TI(score_walker, 0, 100000,
   "points for a walker")
TI(score_pickup, 0, 100000,
   "points for a pickup")
TI(score_barrel, 0, 100000,
   "points for a barrel that goes off")
TI(extra_life_every, 0, 10000000,
   "an extra life every this many points (0 = never)")
TI(lives_max, 1, 99,
   "most lives that can be held")

TSECTION("The player")
TF(player_speed, 0.5f, 40.0f,
   "running speed, metres a second (pmove3 move_speed)")
TI(player_health, 1, 1000,
   "health at the start of a life")
TI(player_start_ammo, 0, 999,
   "rounds at the start of a life")
TI(ammo_max, 1, 999,
   "most rounds held")
TF(mouse_turn, 0.0f, 0.1f,
   "radians the view turns per pixel of mouse motion")
TF(turn_rate, 0.0f, 10.0f,
   "radians a second the LOOK keys and stick turn the view")
TF(pitch_limit, 0.1f, 1.55f,
   "how far up or down the view may look, radians")
TF(fire_cooldown, 0.02f, 3.0f,
   "seconds between two shots")
TI(shot_damage, 0, 1000,
   "damage of one shot")
TF(shot_range, 1.0f, 500.0f,
   "metres a shot reaches")
TF(tracer_time, 0.0f, 1.0f,
   "seconds a shot tracer shows")
TF(blast_push, 0.0f, 60.0f,
   "metres a second a full blast throws the player")

TSECTION("Pickups and doors")
TI(health_pickup, 0, 1000,
   "health a health box gives")
TI(ammo_pickup, 0, 999,
   "rounds an ammo box gives")
TF(pickup_radius, 0.0f, 5.0f,
   "metres sideways from the player that reach a pickup")
TF(door_speed, 0.1f, 40.0f,
   "metres a second a door slides")
TF(door_hold_time, 0.0f, 30.0f,
   "seconds a door stays open after the last body leaves")
TF(door_trigger_range, 0.0f, 10.0f,
   "a body this near a shut door opens it, metres")
TF(door_lock_range, 0.0f, 10.0f,
   "the player this near a locked door is told it needs the key, metres")
TF(message_time, 0.0f, 20.0f,
   "seconds a HUD message shows")

TSECTION("Barrels and blasts")
TI(barrel_health, 1, 1000,
   "damage a barrel takes before its fuse is lit")
TF(blast_radius, 0.1f, 50.0f,
   "metres a blast reaches")
TF(blast_damage, 0.0f, 1000.0f,
   "damage at a blast heart, falling to none at its rim")
TF(chain_delay, 0.0f, 5.0f,
   "seconds a blast takes to set off a barrel in reach (x 0.5..1.5 by its distance)")
TF(blast_light_time, 0.0f, 5.0f,
   "seconds a blast flash lights the scene")

TSECTION("Walkers (a column per kind: 0 shambler, 1 hound)")
TIA(walker_health, 2, 1, 10000, "health", "shambler hound")
TFA(walker_speed, 2, 0.0f, 30.0f, "chasing speed, metres a second", "shambler hound")
TIA(walker_damage, 2, 0, 1000, "damage of one blow", "shambler hound")
TFA(walker_reach, 2, 0.2f, 10.0f, "metres a blow reaches", "shambler hound")
TFA(walker_windup, 2, 0.05f, 0.8f, "seconds from the start of an attack to its blow", "shambler hound")
TFA(walker_sight, 2, 0.0f, 200.0f, "metres a walker notices the player from", "shambler hound")

TSECTION("The three engines (a column per engine)")
TFA(ship_speed, 3, 0.1f, 4.0f, "x the walking speed", "ranger runner warden")
TFA(ship_health, 3, 0.1f, 4.0f, "x the health", "ranger runner warden")
TIA(ship_ammo, 3, 0, 999, "rounds on top of the start ammo", "ranger runner warden")

TSECTION("Walkers and the map")
TI(nav_budget, -1, 1000000,
   "walking-map nodes the walkers may search a tick (-1: no limit)")

TSECTION("The view and the light")
TF(fov_degrees, 40.0f, 140.0f,
   "the horizontal field of view")
TF(eye_near, 0.01f, 1.0f,
   "metres: nothing nearer the eye is drawn")
TF(fog_density, 0.0f, 1.0f,
   "fog per metre")
TI(shadow_map_size, 0, 8192,
   "sun shadow map texels a side (0: no shadows)")
TF(shadow_range, 1.0f, 500.0f,
   "metres the sharp shadows reach")
TF(shadow_far_range, 1.0f, 2000.0f,
   "metres the soft shadows reach")
TF(shadow_depth, 1.0f, 2000.0f,
   "metres the shadow map reaches towards the sun")
TF(shadow_normal_bias, 0.0f, 1.0f,
   "metres of normal bias")
TF(shadow_slope_bias, 0.0f, 10.0f,
   "slope bias")
TF(shadow_strength, 0.0f, 1.0f,
   "how much a shadow takes away")
TF(cloud_speed, 0.0f, 100.0f,
   "metres a second the clouds drift")
TF(cloud_cover, 0.0f, 1.0f,
   "share of the sky the clouds cover")
TF(fog_falloff, 0.0f, 1.0f,
   "the fog thins this fast with height, per metre")
TF(sun_scatter, 0.0f, 4.0f,
   "how much the fog takes the sun colour looking towards it")
TF(prop_low_distance, 0.0f, 500.0f,
   "metres beyond which props are drawn with fewer faces")
TF(wind_sway, 0.0f, 0.2f,
   "metres a top sways per metre of height at a full gust")

TSECTION("Feel: screen shake")
TF(trauma_decay, 0.0f, 10.0f,
   "how fast screen shake fades, per second")
TF(trauma_hurt, 0.0f, 1.0f,
   "shake when the player is hit")
TF(trauma_blast, 0.0f, 1.0f,
   "shake from a blast nearby")
TF(shake_max, 0.0f, 100.0f,
   "the furthest full shake moves the view, units")

TSECTION("HUD layout")
TF(hud_large_scale, 0.0f, 5.0f,
   "HUD text scale with the LARGE HUD setting")
TF(hud_strip_height, 0.0f, 200.0f,
   "height of the dark strip behind the top HUD line, units")
TF(hud_strip_alpha, 0.0f, 1.0f,
   "how dark the HUD strip is")
TF(hud_message_size, 4.0f, 200.0f,
   "size of the big words, units")
TF(crosshair_size, 0.0f, 100.0f,
   "the crosshair arms, units")

TSECTION("Backdrop and the vector look")
TF(grid_line_width, 0.0f, 6.0f,
   "width of the lattice lines, units")
TF(backdrop_mote_speed, 0.0f, 200.0f,
   "how fast the backdrop motes rise, units per second (x 0.4..1.4)")
TF(backdrop_mote_sway, 0.0f, 200.0f,
   "how far the motes sway sideways, units")
TF(backdrop_mote_size, 0.0f, 100.0f,
   "mote size, units (x 0.5..1.5)")
TF(backdrop_mote_alpha, 0.0f, 2.0f,
   "mote brightness")
TF(backdrop_mote_margin, 0.0f, 400.0f,
   "motes start and end this far outside the screen, units")
TF(backdrop_field_strength, 0.0f, 1.0f,
   "the backdrop behind the play field, x the menus' (1 = the same)")
TF(firefly_size, 0.0f, 100.0f,
   "a backdrop firefly's glow size, units")
TF(firefly_alpha, 0.0f, 3.0f,
   "a firefly's brightness at the peak of its blink")
TF(firefly_wander, 0.0f, 400.0f,
   "how far a firefly wanders from its home spot, units")
TF(firefly_wander_speed, 0.0f, 5.0f,
   "how fast fireflies wander (radians per second of their wander loops)")
TF(firefly_blink_rate, 0.0f, 5.0f,
   "firefly blinks per second, on average")
TF(spore_fall_speed, 0.0f, 300.0f,
   "how fast the streams of falling spores come down, units per second")
TF(spore_stream_width, 0.0f, 400.0f,
   "how wide a stream of falling spores is, units")
TF(spore_size, 0.0f, 100.0f,
   "a falling spore's size, units")
TF(spore_alpha, 0.0f, 2.0f,
   "a falling spore's brightness")
TF(vector_line_width, 0.5f, 20.0f,
   "line width of the vector shapes (GRAPHICS = VECTORS), units")

