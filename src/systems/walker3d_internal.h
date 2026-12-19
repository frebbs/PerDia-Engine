/* =============================================================================
 * systems/walker3d_internal.h: what the walker's four files share (not for a game)
 *
 * The walkers (systems/walker3d.h) are written in four files, each under the
 * size limit: walker3d.c (the minds: idle, wander, chase, attack, the way
 * across the map, the tick), walker3d_body.c (the BODY: its kind's size, its
 * hit box, the separation, the hold and the wake), walker3d_leap.c (the
 * POUNCE) and walker3d_blocks.c (the way through a block world). This header declares the few helpers they share. Nothing here
 * keeps a pointer: every function works on the pool it is handed, during
 * the call only.
 * ============================================================================= */
#pragma once

#include "systems/walker3d.h"

/* Its kind's config (the kind clamped into the pool's kinds). A pointer into
 * ws->kinds: valid as long as the pool is. */
const Walker3Config *walker3_kind_config(const Walkers3 *ws, const Walker3 *m);

/* The bodies' tuning: w->tuning, or (no world, or no tuning in it) the
 * engine's default, written to '*fallback' (the caller's) and pointed at. */
const PmoveTuning *walker3_world_tuning(const Walker3World *w, PmoveTuning *fallback);

/* The tuning a walker of config 'c' moves by: 'base' (the bodies') with its
 * kind's body size (body_half_width, body_height; 0: the base's). A shorter
 * body keeps its crouch and its eye inside it. Returned by value: a copy. */
PmoveTuning walker3_body_tuning(const Walker3Config *c, const PmoveTuning *base);

/* The map a walker of 'kind' walks: its kind's own (w->kind_nav), else the
 * shared one (w->nav); NULL for none. */
Nav3d *walker3_nav(const Walker3World *w, int kind);

/* THE BLOCK WORLD (walker3d_blocks.c). True when 'w' walks its walkers by
 * block paths (its paths and its frame are set). */
bool walker3_blocks_on(const Walker3World *w);
/* Where walker 'm' walks now on its block path to 'goal' (its floor looked
 * for from 'goal_up' cells above it down), asking for a path when it must.
 * Its own position means "stand" ('*unfinished' true: only until an answer
 * comes). */
Vec3 walker3_block_way(Walkers3 *ws, Walker3 *m, const Walker3World *w, Vec3 goal, int goal_up, float dt, bool *unfinished);

/* Adds event 'kind' of walker 'i' (its feet, its kind, 'damage') to the
 * list; a full list counts it in ws->dropped instead. */
void walker3_emit(Walkers3 *ws, Walker3EventKind kind, int i, int damage);

/* Puts walker 'i' in state 's', its clock at 0, and notes the decision
 * with its reason and numbers (core/why.h: walker3_mind_rule; nothing is
 * kept when no log is attached, and nothing here reads a note). */
void walker3_set_state(Walkers3 *ws, int i, Walker3State s, Walker3Why why, float a, float b, float c);

/* Turns 'm' towards yaw 'want' by at most its kind's turn rate times 'dt'. */
void walker3_turn_towards(Walker3 *m, const Walker3Config *c, float want, float dt);

/* The flat (x, z) distance between two points, and the yaw from one to the other. */
float walker3_flat_distance(Vec3 a, Vec3 b);
float walker3_yaw_to(Vec3 from, Vec3 to);

/* The walk cycle turned by the ground the feet moved from 'from' (walker3d.c). */
void walker3_walk_by(Walker3 *m, const Walker3Config *c, Vec3 from);

/* THE LEAP (walker3d_leap.c). True if chasing walker 'i' crouches to leap
 * now (it was put in WALKER3_LEAP and the CROUCH event made): a leaping
 * kind, on the ground, its clock run out, seeing 'target' within its band. */
bool walker3_leap_begin(Walkers3 *ws, int i, Vec3 target);
/* One tick of a walker in WALKER3_LEAP: the crouch, the flight, the bite,
 * the landing. Its body is moved by the tick after, with no keys ('cmd' is
 * left empty except while it crouches: it stands). 'g' is its gravity. */
void walker3_leap_think(Walkers3 *ws, int i, Vec3 target, bool alive, float g, float dt);
