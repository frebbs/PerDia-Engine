/* =============================================================================
 * render3d/speedfx3d.h: effects that show speed: a wider view, a jump tunnel
 *
 * Three things a game flying fast in 3D draws to make speed felt:
 *
 *   THE FIELD OF VIEW BY SPEED. A wider view at speed makes the world rush
 *     out past the edges. speedfx3_fov (and speedfx3_fov_log, for a game whose
 *     speeds span several powers of ten) give the view a speed wants: a pure
 *     function. A SpeedFx3Fov eases the view towards it a share each tick
 *     (1 - e^(-rate x dt), the same feel at any tick rate), so a sudden
 *     change of speed never snaps the picture; it keeps last tick's value so
 *     a frame between ticks blends the two (speedfx3_fov_at), like chase3d.h.
 *
 *   THE JUMP TUNNEL. Rings and long streaks flowing past the eye along the
 *     view's forward axis, for a jump, a warp or a hyperspace trip. It is
 *     built in the camera's own frame (its right, up and forward), at
 *     distances measured in near planes (a perspective picture looks the same
 *     at any scale), so it always lies in front of the eye and looks the same
 *     in a game of metres or of kilometres. speedfx3_draw_spool draws the
 *     spool-up before the jump (dashes converging on a point ahead, a ring
 *     pulsing faster as the drive fills); speedfx3_draw_jump the trip itself
 *     from its progress 0..1 (fading in, flowing fastest in the middle,
 *     dropping out at the end); speedfx3_draw_tunnel is the tunnel alone at
 *     any intensity, for a game that drives it its own way.
 *
 *   SPEED STREAKS: use render3d/sky3d.h's dust (sky3_draw_dust), motes fixed
 *     in space and streaked along the camera's velocity. Fixed motes show
 *     which way and how fast the camera goes; lines painted on the view would
 *     not, so this header adds none. For a game whose speed spans powers of
 *     ten, grow the dust's box with the speed (box ~ speed x half a second).
 *
 * Perspective cameras only, on purpose: a wider field of view and a tunnel
 * that converges on a vanishing point are what speed looks like through an
 * eye; an orthographic camera (view3_set_ortho) has neither, so a game
 * using one leaves these out.
 *
 * Deterministic: nothing is stored and nothing is random. A streak's place is
 * a hash (core/hash.h) of the look's 'seed' and its number, and everything
 * that moves moves with the 'time' passed in, so the same arguments always
 * draw the same picture (tests and replays can rely on it).
 *
 * Ownership: a SpeedFx3Fov is two numbers, embedded in the caller's World and
 * changed only in its tick. A SpeedFx3Tunnel is a small look struct the
 * caller fills (speedfx3_tunnel_default) and lends to the draw functions,
 * which keep nothing and allocate nothing. They draw through the 2D batch
 * (renderer_line, renderer_glow) through a camera that can roll (View3R,
 * render3d/orient3d.h), so they suit a projected game, as sky3d.h does.
 *
 * Made for a ship that widens its view with speed and jumps between
 * planets through a tunnel.
 *
 * Example (from labs/game/lab_speedfx.c):
 *     // every tick, after the craft's speed changed:
 *     const float want = speedfx3_fov(BASE_FOV, s->speed, TOP_SPEED, EXTRA_FOV);
 *     speedfx3_fov_follow(&s->fov, want, FOV_RATE, t->dt);
 *     // when drawing, between two ticks:
 *     view3r_init(&v, eye, &basis, speedfx3_fov_at(&s->fov, alpha), screen, centre, NEAR);
 *     const SpeedFx3Tunnel look = speedfx3_tunnel_default(TUNNEL_SEED);
 *     if (s->phase == PHASE_SPOOL) speedfx3_draw_spool(r, &v, &look, s->phase_time / SPOOL_TIME, time);
 *     if (s->phase == PHASE_TRAVEL) speedfx3_draw_jump(r, &v, &look, s->phase_time / TRAVEL_TIME, time);
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>
#include "render/renderer.h"
#include "render3d/orient3d.h"

/* ---- the field of view by speed ---- */

/* The view (radians) a speed wants: 'base_fov' at a standstill, widening
 * towards base_fov + 'max_extra' as 'speed' reaches 'ref_speed', eased at both
 * ends (smoothstep), never wider past it. A negative speed counts as its size
 * (going backwards is going fast too). 'ref_speed' 0 or less: base_fov. */
float speedfx3_fov(float base_fov, float speed, float ref_speed, float max_extra);

/* The same on a log scale, for speeds that span powers of ten (a ship that
 * docks at 0.3 km/s and cruises at 10,000 km/s): base_fov up to 'from_speed',
 * widening towards base_fov + 'max_extra' as 'speed' reaches 'to_speed', by
 * how many powers of ten of the way it is, eased at both ends. base_fov when
 * from_speed is 0 or less or to_speed is not above it. */
float speedfx3_fov_log(float base_fov, float speed, float from_speed, float to_speed, float max_extra);

/* The view eased towards what the speed wants, tick by tick: this tick's
 * value and last tick's. Start it with speedfx3_fov_place (an all-zero one
 * has a view of 0 radians, and would open out from nothing). */
typedef struct SpeedFx3Fov {
    float fov;        /* the view now, radians    */
    float prev_fov;   /* and a tick ago            */
} SpeedFx3Fov;

/* Sets the view at once (a spawn, a new camera): no easing, nothing to blend from. */
void speedfx3_fov_place(SpeedFx3Fov *f, float fov);

/* One tick: remembers the view as last tick's, then moves it a share
 * 1 - e^(-rate x dt) of the way to 'target' (speedfx3_fov's answer, or any
 * view). 'rate' 0 or less: the view holds still. */
void speedfx3_fov_follow(SpeedFx3Fov *f, float target, float rate, float dt);

/* The view 'alpha' (0..1) of the way from last tick to this. */
float speedfx3_fov_at(const SpeedFx3Fov *f, float alpha);

/* ---- the jump tunnel and the spool ---- */

/* How the tunnel and the spool look: a value the caller fills
 * (speedfx3_tunnel_default) and passes by pointer; nothing in it is kept.
 * The counts are clamped when drawn (rings 1..64, sides 3..64, streaks
 * 0..256, dashes 0..64), so a frame's cost is bounded whatever is asked. */
typedef struct SpeedFx3Tunnel {
    int    rings;      /* rings in the tunnel at once                              */
    int    sides;      /* straight lines round each ring                           */
    int    streaks;    /* long lines flowing along the tunnel's wall               */
    int    dashes;     /* the spool's lines converging on the point ahead          */
    float  scale;      /* the tunnel's radius, in near planes (40: well in front)  */
    float  gap;        /* between two rings, in radii                              */
    float  flow;       /* ring gaps flowed past over a whole jump (speedfx3_draw_jump) */
    float  width;      /* the lines' width at rest, screen units                   */
    Uint32 seed;       /* where the streaks are round the wall (the same seed: the same tunnel) */
    Color  ring;       /* the rings                                                */
    Color  streak_a;   /* the even streaks                                         */
    Color  streak_b;   /* the odd streaks                                          */
    Color  glow;       /* the glow at the tunnel's far end                         */
    Color  spool;      /* the spool's dashes and ring                              */
} SpeedFx3Tunnel;

/* A tunnel to start from: 10 rings of 16 sides, 40 streaks in cyan and violet,
 * 12 spool dashes; 'seed' places the streaks. */
SpeedFx3Tunnel speedfx3_tunnel_default(Uint32 seed);

/* How bright the tunnel is 'progress' (0..1) through a jump: fading in over
 * the first 12 %, out over the last 15 %, 1 between (both ends smoothstep).
 * A game can use it for the jump's sound or a flash too. */
float speedfx3_jump_fade(float progress);

/* How far the tunnel has flowed 'progress' (0..1) through a jump, 0..1: the
 * integral of a speed that is 0 at both ends and fastest in the middle
 * (p - sin(2 pi p) / 2 pi). A game can move its craft by it as well, so the
 * trip starts and ends gently. */
float speedfx3_jump_travel(float progress);

/* The tunnel alone: 'intensity' 0..1 (its brightness, and how long the
 * streaks are), 'flow' how many ring gaps it has flowed past the eye (the
 * caller's own sum: a speed x time), 'time' seconds (a slow spin). Nothing
 * at an intensity of 0 or less. Every point is ahead of the eye, never
 * behind. 'v' and 'look' are read only (borrowed for the call). */
void speedfx3_draw_tunnel(Renderer *r, const View3R *v, const SpeedFx3Tunnel *look, float intensity, float flow, float time);

/* The tunnel through a whole jump, 'progress' 0..1 (outside it: nothing):
 * fading in at the start and out at the end (speedfx3_jump_fade), flowing
 * fastest and with the longest streaks in the middle, and drifting a little
 * with 'time' even while the progress holds still. */
void speedfx3_draw_jump(Renderer *r, const View3R *v, const SpeedFx3Tunnel *look, float progress, float time);

/* The spool-up before a jump, 'amount' 0..1 (0: nothing): dashes running in
 * from the edge of the view to a point ahead, faster and longer as it
 * grows, and a ring there pulsing faster, with a glow. */
void speedfx3_draw_spool(Renderer *r, const View3R *v, const SpeedFx3Tunnel *look, float amount, float time);
