/* =============================================================================
 * physics/aim3d.h: hitting a moving target with a falling shot, and a lock
 *
 * A game whose shots fall (a lobbed shell, a cannon ball, a thrown stone)
 * and are fired from something that moves faces a hard sum: where to point
 * so that the shot, carrying the shooter's own speed and pulled down by
 * gravity, meets the target where the target WILL be. This file does it:
 *
 *   aim3_solution      the direction to fire, or false if no shot can reach
 *   Aim3Lock           a target lock: the candidate nearest the line the
 *                      guns point along (within a cone and a range) becomes
 *                      the target; held there for 'need' seconds it is
 *                      LOCKED; each tick it is solved again
 *   aim3_fire_direction  the guns' own way, or the solution when locked and
 *                      within 'assist' radians of it (a little help, or none)
 *
 * Pure functions of their arguments: the game owns the Aim3Lock (a few
 * numbers) and its candidates (an array it fills each tick; in a world
 * that wraps, each at its copy nearest the shooter). Used by orbit/ (the
 * fighter's lock and aim help, and foes leading their shots with
 * aim3_solution and a gravity of 0). An Aim3Shot is three
 * numbers the game fills from its own tuning (aim3_shot_default: orbit's
 * foes' bolt, to start from).
 *
 * Example (from orbit/game/world.c and orbit/game/arms.c):
 *     aim3_lock_clear(&w->lock);   // at the start: no target
 *     // each tick: every foe a candidate, the nose the guns' direction
 *     Aim3Candidate targets[FOE_MAX];
 *     foes_candidates(w, targets);
 *     const Aim3Shot shot = { arms_shot_speed(weapon), 0.0f, tune.pulse_life * 2.0f };
 *     aim3_lock_update(&w->lock, targets, FOE_MAX, f->pos, f->vel, b.forward, cone,
 *                      tune.lock_range, tune.lock_time, shot, dt);
 *     const Vec3 aim = aim3_fire_direction(&w->lock, b.forward, tune.aim_assist);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"

/* How the shots fly: their speed leaving the guns, the gravity pulling them
 * down (units per second per second, along -y), and how long they last. */
typedef struct Aim3Shot {
    float speed, gravity, life;
} Aim3Shot;

/* The orbit example's foes' bolt (its data/tuning.cfg), returned by value:
 * 900 units a second, no gravity, 2.2 seconds. A game with falling shots
 * sets the gravity (380, say):
 *     Aim3Shot shot = aim3_shot_default();
 *     shot.gravity = tune.shot_gravity; */
Aim3Shot aim3_shot_default(void);

/* The direction (length 1) to fire from 'from', shots carrying 'carry' (the
 * shooter's velocity), to meet a target at 'target' moving at 'target_vel'.
 * True and '*dir' (out, the caller's) written when a shot reaches it; false
 * if no shot in its life reaches it or the speed cannot be matched to within
 * a tenth. On purpose, a false leaves '*dir' as it was (the rule of
 * physics/collide3d.h's Hit3: only a yes writes), so a caller may keep its
 * last good aim there. A speed below 1 is taken as 1. */
bool aim3_solution(Vec3 from, Vec3 carry, Vec3 target, Vec3 target_vel, Aim3Shot shot, Vec3 *dir);

/* One thing that may be targeted. */
typedef struct Aim3Candidate {
    Vec3 pos, vel;
    bool active;
} Aim3Candidate;

/* A target lock, kept by the game from tick to tick (plain numbers, copied
 * with '='). Start it with aim3_lock_clear; aim3_lock_update writes it. */
typedef struct Aim3Lock {
    int   target;   /* the candidate in the cone (its index), or -1 */
    float held;     /* seconds it has been the target */
    bool  locked;   /* held for the time needed */
    bool  solved;   /* 'aim' holds a solution */
    Vec3  aim;      /* the solution: the way to point (length 1) */
    Vec3  at;       /* the target's place */
} Aim3Lock;

/* Clears '*lock' (the caller's) to a lock with no target (target -1). */
void aim3_lock_clear(Aim3Lock *lock);

/* One tick: picks the target among 'count' candidates round 'gun' (the
 * guns' direction, length 1) within 'cone' radians and 'range' units of
 * 'from', holds it, locks it after 'need' seconds, and solves for it. A
 * 'cone' of 0 means no target. A new target starts the lock again.
 * 'candidates' is read during the call only (inactive ones, and ones
 * nearer than 1 unit, are skipped); '*lock' is read and written. */
void aim3_lock_update(Aim3Lock *lock, const Aim3Candidate *candidates, int count, Vec3 from, Vec3 carry, Vec3 gun,
                      float cone, float range, float need, Aim3Shot shot, float dt);

/* The direction to fire: the solution if locked, solved and within
 * 'assist' radians of 'gun', else 'gun' itself (an 'assist' of 0 or less:
 * always 'gun'). '*lock' is only read. */
Vec3 aim3_fire_direction(const Aim3Lock *lock, Vec3 gun, float assist);
