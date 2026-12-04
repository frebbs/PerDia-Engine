/* =============================================================================
 * render3d/chase3d.h: a camera that follows a craft that can face any way
 *
 * A third-person camera for a game in 3D with full orientation (a fighter
 * that loops and rolls): it sits at an OFFSET from the craft in the craft's
 * own frame (so many units behind and above it, whatever way up it is) and
 * eases its turn after the craft's, a share of the way each tick, so a
 * sharp turn swings the view round smoothly instead of snapping it. RIGID
 * (a cockpit view, or a camera bolted on) takes the craft's turn at once.
 *
 * The camera is moved in the game's tick, not when drawing: it is part of
 * the World's deterministic state, so tests can check it, and it keeps its
 * place and turn of the last tick so a frame between ticks blends the two
 * (chase3_eye_at, chase3_basis_at), like everything else that moves.
 *
 * The ease is 1 - e^(-rate x dt): the same feel at any tick rate.
 * Orientations are quaternions (render3d/orient3d.h). Moved here from the
 * orbit example's flight.c.
 *
 * Ownership: a Chase3 is a few numbers, embedded in the World.
 *
 * Used by orbit/ (its chase and cockpit views). The pattern: the camera's
 * state lives in the World and is changed only in the tick; drawing reads
 * it through the *_at functions with the frame's 'alpha'.
 *
 * Example (from orbit/game/flight.c and orbit/game/scene_draw.c):
 *     chase3_place(&w->cam, f->q, f->pos, flight_camera_offset(w));   // at a spawn
 *     // every tick:
 *     chase3_begin_tick(&w->cam);
 *     chase3_follow(&w->cam, f->q, f->pos, flight_camera_offset(w), tune.camera_follow, w->cockpit, dt);
 *     // when drawing, between two ticks:
 *     const Basis3 basis = chase3_basis_at(&w->cam, alpha);
 *     const Vec3 eye = chase3_eye_at(&w->cam, alpha);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/orient3d.h"

/* The camera's state: this tick's eye and turn, and last tick's. Start it
 * with chase3_place: an all-zero Chase3 has q = (0, 0, 0, 0), which is not
 * an orientation, and an eye at the origin to blend the first frame from. */
typedef struct Chase3 {
    Vec3 pos, prev_pos;   /* the eye now and a tick ago  */
    Quat q, prev_q;       /* its turn now and a tick ago */
} Chase3;

/* Where the eye sits, in the craft's frame: 'up' along its up, 'forward'
 * along its nose (negative: behind), 'right' along its right wing. */
typedef struct Chase3Offset {
    float right, up, forward;
} Chase3Offset;

/* The orbit example's chase view (its data/tuning.cfg), returned by value:
 * 20 units above the craft and 72 behind it, centred (right 0). A cockpit
 * view is an offset of its own (orbit's: a little up and forward):
 *     Chase3Offset off = chase3_offset_default();
 *     off.forward = -tune.camera_back; */
Chase3Offset chase3_offset_default(void);

/* The eye for a craft at 'pos' turned 'q', at 'offset'. */
Vec3 chase3_eye(Quat q, Vec3 pos, Chase3Offset offset);

/* Puts the camera at once behind a craft (a spawn, a jump): no easing, and
 * nothing to blend from. */
void chase3_place(Chase3 *c, Quat q, Vec3 pos, Chase3Offset offset);

/* Remembers this tick's place and turn as the last tick's. Call it once a
 * tick before chase3_follow, also on ticks the camera does not move (then
 * it stays where it was). */
void chase3_begin_tick(Chase3 *c);

/* One tick: turns 'rate' (a share per second, eased) after the craft's
 * turn 'q', or takes it at once when 'rigid', then sits at 'offset' from
 * 'pos'. */
void chase3_follow(Chase3 *c, Quat q, Vec3 pos, Chase3Offset offset, float rate, bool rigid, float dt);

/* The eye and the turn 'alpha' (0..1) of the way from last tick to this. */
Vec3 chase3_eye_at(const Chase3 *c, float alpha);
Basis3 chase3_basis_at(const Chase3 *c, float alpha);
