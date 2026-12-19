/* =============================================================================
 * systems/targets3d.h: walkers and units under ONE numbering, so a weapon need not care which it hit
 *
 * A game with the engine's two enemy pools (systems/walker3d.h: Walkers3 on
 * the ground; systems/units3d.h: Units3, standing and hovering) would
 * otherwise write every weapon twice: once for a walker, once for a unit. A
 * TARGET is a number: 0 .. WALKERS3_MAX - 1 is walker t, and WALKERS3_MAX + i
 * is unit i; TARGETS3_MAX numbers in all. The functions here answer for
 * either: is it alive, what kind is it, where is its box, where do you aim,
 * what does a line strike first, hurt it.
 *
 * WHAT STAYS THE GAME'S: what a kill brings (the score, the count, the
 * event). targets3_hurt only says whether this hit destroyed it, once, and
 * the game counts that. Nothing here touches the pools except through
 * walkers3_hurt and units3_hurt.
 *
 * OWNERSHIP: a Targets3 is a small value made where it is used; it points
 * at the pools and the Walker3World the game already has, and only reads
 * them (for the call). Pure: no state of its own.
 *
 * Example (as a game's weapon would use it):
 *     const Walker3World ww = world_walker_world(w);
 *     const Targets3 tg = { &w->walkers, &ww, &w->units, tune.walker_aim_height, WALKER_KIND_COUNT };
 *     float dist;
 *     const int hit = targets3_on_line(&tg, eye, dir, 50.0f, &dist);   // the nearest living one the line meets
 *     if (hit >= 0 && targets3_hurt(&w->walkers, &w->units, hit, 25, flat_dir)) score_a_kill(w, targets3_kind(&tg, hit));
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"
#include "systems/units3d.h"
#include "systems/walker3d.h"

/* How many target numbers there are: the walkers', then the units'. */
enum { TARGETS3_MAX = WALKERS3_MAX + UNITS3_MAX };

/* The pools a target number addresses, for reading. All pointers are
 * borrowed for the call; 'walker_world' only supplies the bodies' numbers
 * for a walker's box (walkers3_box). */
typedef struct Targets3 {
    const Walkers3        *walkers;
    const Walker3World    *walker_world;
    const Units3          *units;
    const float           *aim_height;        /* a walker's aim point above its feet, by kind; NULL: the middle of its box */
    int                    aim_height_count;  /* how many kinds 'aim_height' has (a kind beyond it uses the last) */
} Targets3;

/* True if target 't' is in range and alive (false for a wreck, a free slot, or a number out of range). */
bool targets3_alive(const Targets3 *tg, int t);
/* Its kind: a walker's (Walker3.kind) or a unit's (Unit3.kind); both count from 0 in their own pool,
 * so a game that wants them apart numbers its unit kinds after its walker kinds. 0 out of range. */
int targets3_kind(const Targets3 *tg, int t);
/* Where it is: a walker's feet, a unit's pos. The origin out of range. */
Vec3 targets3_pos(const Targets3 *tg, int t);
/* The box a shot strikes, into '*lo' and '*hi' (out, not NULL): a walker's walkers3_box, a unit's
 * units3_box. A wreck's too (where it lies); empty at the origin out of range. */
void targets3_box(const Targets3 *tg, int t, Vec3 *lo, Vec3 *hi);
/* The point to aim at: a walker's feet raised by its kind's aim height, a unit's box middle. */
Vec3 targets3_centre(const Targets3 *tg, int t);
/* The nearest living target the line a -> a + dir * len meets (its box), its number, with its
 * distance in '*dist' (out, not NULL; 'len' when none); -1 none. A tie goes to the lower number.
 * A held walker (walkers3_hold) is passed by: it is out of the game.
 * A BROAD PHASE first: a target whose sphere (walkers3_bound; a unit's round its config's box)
 * the line misses is not given its box, so a line costs about a tenth of trying every box
 * (256 lines over 320 targets: 17.5 ms before, 1.8 ms after, in a Debug build). */
int targets3_on_line(const Targets3 *tg, Vec3 a, Vec3 dir, float len, float *dist);

/* 'amount' damage to target 't' (walkers3_hurt or units3_hurt): pushed along 'dir' (flat, length 1).
 * True if this hit destroyed it, once; false for a dead one, 'amount' <= 0 or a number out of range. */
bool targets3_hurt(Walkers3 *walkers, Units3 *units, int t, int amount, Vec3 dir);
