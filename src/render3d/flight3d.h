/* =============================================================================
 * render3d/flight3d.h: a FLIGHT ASSIST for a craft in 3D, and an autopilot
 *
 * A craft with full orientation (render3d/orient3d.h: a Quat) flown by a
 * pilot's sticks. Two ways of flying, as in many space games:
 *
 *   FLIGHT3_ASSIST_ON: the sticks ask for a VELOCITY, in the craft's own
 *     axes: full forward is 'max_speed' along the nose ('boost_speed' while
 *     boosting), the side and up sticks a share of 'strafe_speed' along the
 *     wings and the top. It is measured RELATIVE to the FRAME the pilot
 *     flies in (a Flight3Frame: open space, a moving port, a spinning
 *     station), and the craft's attitude turns with the frame's spin, so a
 *     spinning structure looks still from the cockpit.
 *     The thrusters, each axis limited to its acceleration ('thrust' along
 *     the nose, 'strafe' across it), drive the real velocity towards it: a
 *     slide after a turn is killed, the speed is held, the stick let go
 *     stops the craft. BRAKE asks for no relative velocity at all.
 *   FLIGHT3_ASSIST_OFF: Newtonian. The sticks add acceleration and nothing
 *     takes it away: the craft keeps drifting the way it was going, whatever
 *     way it points. BRAKE still kills the relative velocity, with thrust.
 *
 * TURNING: the turn rates are eased towards the stick's (stick x 'turn_rate'
 * for yaw and pitch, x 'roll_rate' for roll) at 'turn_ease' per second, so a
 * turn starts and stops smoothly instead of snapping. They are applied about
 * the craft's OWN axes (small rotations multiplied on the right, the length
 * put back to 1 each step), so a loop is a loop whatever way up it is.
 * AUTO-LEVEL (assist on, the roll stick let go, an 'up' given): the craft is
 * rolled about its nose, and only about its nose, so that its top comes
 * round to the given 'up' (a station's axis, a planet's up) at 'level_rate'
 * per second. Its nose never moves for it.
 *
 * THE AUTOPILOT (flight3_autopilot) is a pilot, not a second way of moving:
 * it fills a Flight3Input with the sticks that turn the craft to face a
 * target and fly to it, slowing in time to stop 'arrive' metres from it,
 * then holding still beside it. The caller passes that input to
 * flight3_update as it would a player's, with the same frame (the one the
 * target moves with) and the assist on, so the same rules move the craft
 * either way.
 *
 * THE WAY ROUND (flight3_way_clear, flight3_detour): the autopilot flies
 * straight at its target, so a caller with structures in the way first
 * asks whether the straight way is clear (nothing within a clearance of
 * it, by a DISTANCE CALLBACK: a signed distance to the solids, such as
 * physics/sdf3d.h's sdf3_list_distance), and when it is not, flies to a
 * detour point clear both ways first, then looks again from there.
 *
 * THE FRAME (Flight3Frame): a structure's centre, its velocity and its spin,
 * and a WEIGHT, how much of it the assist follows: 1 fully matched (hands
 * off, the craft circles with a spinning ring), 0 the plain inertial frame.
 * flight3_frame_weight fades it out as the craft leaves the structure (the
 * game's "auto stabilisation"). On purpose, the AUTOPILOT reads the frame it
 * is given as how its TARGET moves, whatever the weight (the weight only
 * says how much of that motion the assist already follows): a still point
 * flown to inside a spinning structure's frame, even at weight 0, is
 * chased as if it circled with the structure, and the craft never settles
 * on it. A target that does not move with the structure is given
 * flight3_frame_still(), the empty frame. A spinning frame asks the thrusters for the
 * centripetal acceleration, v^2 / r: a ring 300 m across turning once in
 * 45 s moves its rim at 42 m/s and needs about 6 m/s^2 to follow; with less
 * thrust the craft slides outward.
 *
 * Conventions (orient3d.h's): x east, y up, z north; yaw > 0 turns right,
 * pitch > 0 drops the nose, roll > 0 banks right (the right wing drops).
 *
 * Pure functions of their arguments: no GPU, no clock (the caller gives dt),
 * no allocation. A Flight3 is a few numbers the caller owns (in its World or
 * a lab's state) and changes only through flight3_update; it keeps the last
 * step's place and turn, so drawing blends the two (flight3_pos_at,
 * flight3_basis_at). The same steps give the same flight, bit for bit.
 *
 * Example (from labs/game/lab_flight.c):
 *     flight3_init(&s->craft, vec3(0, 0, 0), quat_identity());
 *     // the spinning ring's frame, its match faded with the distance from its rim:
 *     return (Flight3Frame){ .centre = RING_AT, .spin = { 0.0f, RING_SPIN, 0.0f },
 *                            .weight = flight3_frame_weight(rim, MATCH_NEAR, MATCH_FAR) };
 *     // every tick, the pilot's sticks in 'in' (or the autopilot's):
 *     if (s->autopilot) {
 *         const Vec3 goal = beacon_at(s->target, s->time, s->craft.pos, &frame);
 *         s->arrived = flight3_autopilot(&s->craft, &tune, goal, &frame, ARRIVE, &in);
 *     }
 *     flight3_update(&s->craft, &in, &tune, vec3(0.0f, 1.0f, 0.0f), &frame, t->dt);
 *     // drawing, between two ticks:
 *     const Basis3 b = flight3_basis_at(&s->craft, alpha);
 *     const Vec3 at = flight3_pos_at(&s->craft, alpha);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"
#include "render3d/orient3d.h"

/* A craft's handling: the numbers a game tunes (its tuning file). All are
 * per second; none may be negative. */
typedef struct Flight3Tune {
    float thrust;        /* m/s^2 the thrusters give along the nose (both ways) */
    float strafe;        /* m/s^2 they give along the wings and the top */
    float max_speed;     /* m/s the assist holds at full forward stick */
    float strafe_speed;  /* m/s the assist holds at full side or up stick */
    float boost_speed;   /* m/s it holds while boosting (forward) */
    float boost_thrust;  /* m/s^2 more along the nose while boosting */
    float turn_rate;     /* rad/s of yaw and of pitch at full stick */
    float roll_rate;     /* rad/s of roll at full stick */
    float turn_ease;     /* 1/s: how fast the turning follows the stick (0: at once) */
    float level_rate;    /* 1/s: how fast auto-level brings the top round (0: no auto-level) */
} Flight3Tune;

/* A light, agile craft's handling, returned by value (the FLIGHT ASSIST
 * lab's): 30 m/s^2 of thrust, 60 m/s held, 120 boosting, 1.4 rad/s turns. */
Flight3Tune flight3_tune_default(void);

/* The pilot's sticks for one step. Every axis is -1..1 (values beyond are
 * clamped); a zeroed Flight3Input is "hands off". */
typedef struct Flight3Input {
    float forward, right, up;   /* along the nose (back < 0), the right wing, the top */
    float yaw, pitch, roll;     /* yaw > 0 turns right, pitch > 0 drops the nose, roll > 0 banks right */
    bool  boost;                /* full ahead at boost_speed, with boost_thrust more */
    bool  brake;                /* stop relative to the frame (overrides the movement sticks) */
} Flight3Input;

/* The way the sticks move the craft (see the top of this file). */
typedef enum Flight3Assist {
    FLIGHT3_ASSIST_OFF,   /* Newtonian: sticks add acceleration, nothing damps */
    FLIGHT3_ASSIST_ON     /* sticks ask for a velocity, the thrusters hold it */
} Flight3Assist;

/* The frame the pilot flies relative to: a structure's centre, its
 * velocity and its SPIN (the axis times rad/s, right-hand rule: a positive
 * spin about +y turns north towards east), and how much of it the assist
 * follows ('weight' 0: the plain inertial frame; 1: fully matched). A zeroed
 * Flight3Frame (or NULL where one is taken) is the plain frame.
 * Careful: for flight3_autopilot the frame is the TARGET's motion at any
 * weight; a target that does not move with the structure takes
 * flight3_frame_still(), not the structure's frame at weight 0. */
typedef struct Flight3Frame {
    Vec3  centre, vel, spin;
    float weight;
} Flight3Frame;

/* The empty frame (zeroed): the plain inertial frame, and for
 * flight3_autopilot a target that does not move. Returned by value. */
Flight3Frame flight3_frame_still(void);

/* The frame's velocity at 'point': (vel + spin x (point - centre)) x weight.
 * NULL: zero. */
Vec3 flight3_frame_velocity(const Flight3Frame *frame, Vec3 point);

/* A weight that is 1 within 'near' metres of a structure's surface and
 * falls smoothly (a smoothstep) to 0 by 'far': the match fading out as the
 * craft leaves. 'far' not above 'near': 1 up to near, 0 beyond. */
float flight3_frame_weight(float distance, float near, float far);

/* A craft in flight. Start it with flight3_init (an all-zero Flight3 has
 * q = (0, 0, 0, 0), which is no orientation). Read anything; change 'pos',
 * 'vel' or 'q' directly only for a jump (a spawn, a collision's push), and
 * 'assist' whenever the pilot switches. */
typedef struct Flight3 {
    Vec3 pos, vel;             /* in the world, m and m/s */
    Quat q;                    /* attitude, length 1 */
    Vec3 turn;                 /* the turn rates now, rad/s: x yaw, y pitch, z roll (signs as the sticks') */
    Vec3 prev_pos;             /* 'pos' and 'q' before the last step, for drawing between steps */
    Quat prev_q;
    Flight3Assist assist;
} Flight3;

/* Puts a craft at 'pos' turned 'q', still, not turning, the assist on.
 * Fills '*f', the caller's. */
void flight3_init(Flight3 *f, Vec3 pos, Quat q);

/* One step of 'dt' seconds: turning (eased), auto-level, the frame's spin
 * (assist on), the thrusters, moving. 'up': the way auto-level keeps the
 * craft's top (any length; zero: no levelling; on a spinning structure,
 * its up now). 'frame' (NULL: the plain frame): what the assist holds, and
 * what BRAKE stops against, is the velocity relative to
 * flight3_frame_velocity(frame, the craft's place). */
void flight3_update(Flight3 *f, const Flight3Input *in, const Flight3Tune *t, Vec3 up, const Flight3Frame *frame,
                    float dt);

/* The craft's right, up and forward (nose) now. */
Basis3 flight3_basis(const Flight3 *f);

/* Its place and its turn 'alpha' (0..1) of the way from before the last
 * step to now: for drawing between two steps. */
Vec3 flight3_pos_at(const Flight3 *f, float alpha);
Basis3 flight3_basis_at(const Flight3 *f, float alpha);

/* THE AUTOPILOT: fills '*out' with the sticks a pilot would give to fly to
 * 'target': yaw and pitch to face it (a proportional turn), forward from a
 * speed that can still stop in time (sqrt(2 x thrust x distance), capped at
 * max_speed) once the nose is near it, and within 'arrive' metres the
 * brake. No roll: auto-level keeps the top. 'target' is where the target is
 * now, in the world; it moves with 'frame' (NULL: it is still), the frame
 * flight3_update is then given too (with the assist on): the speeds are
 * relative to it, so a target still in a matched frame is flown to as if
 * nothing moved; with the match faded (weight < 1) the sticks add the part
 * of the target's motion the assist no longer follows. True when the craft is within 'arrive' of the target.
 * TRAP: 'frame' is the TARGET's motion even when its weight is 0 (the
 * weight is only the assist's share of it): a fixed point given a spinning
 * structure's frame is chased as if it circled. Give such a point
 * flight3_frame_still() (or NULL), and flight3_update the same. */
bool flight3_autopilot(const Flight3 *f, const Flight3Tune *t, Vec3 target, const Flight3Frame *frame, float arrive,
                       Flight3Input *out);

/* For a HUD: the seconds to reach 'target' (moving with 'frame': at
 * flight3_frame_velocity(frame, target); NULL: still) at the speed the two
 * are closing now. NEGATIVE when they are not closing (moving apart, or
 * still relative to each other): no time to show. */
float flight3_closing_time(const Flight3 *f, Vec3 target, const Flight3Frame *frame);

/* For a HUD: the craft's speed relative to 'frame' where it is (NULL: its
 * plain speed). */
float flight3_speed(const Flight3 *f, const Flight3Frame *frame);

/* ---- The way round obstacles ------------------------------------------- */

/* A DISTANCE CALLBACK: the signed distance from 'p' to the nearest solid
 * (below 0: inside), and the way out from it (length 1) in '*out' when
 * 'out' is not NULL. 'user' is the caller's, handed back untouched (an
 * Sdf3List for physics/sdf3d.h's sdf3_list_distance). */
typedef float (*Flight3Distance)(const void *user, Vec3 p, Vec3 *out);

/* How a way is checked: the solids ('distance' and its 'user'; a NULL
 * 'distance' means nothing is in the way), the CLEARANCE (no point of the
 * way may come nearer the solids than this: the craft's radius and a
 * margin), the first metres of the way not checked ('start_free': the
 * craft may be close to a wall where it starts) and how many points along
 * it are ('samples', evenly spaced, the end included; at least 1). The
 * caller's, usually a local; 'user' must outlive the calls. */
typedef struct Flight3Way {
    Flight3Distance distance;
    const void *user;
    float clearance;
    float start_free;
    int   samples;
} Flight3Way;

/* How many points flight3_detour_candidates makes. */
enum { FLIGHT3_DETOUR_CANDIDATES = 18 };

/* The most candidates flight3_detour looks at (one bit each in a 64-bit mask). */
enum { FLIGHT3_DETOUR_LOOKED_AT = 64 };

/* True when nothing comes within the clearance of the straight way from
 * 'a' to 'b' (its first 'start_free' metres aside), at 'samples' points. A
 * solid thinner than the spacing of the points may be missed: keep
 * 'samples' at least the way's length over the clearance. */
bool flight3_way_clear(const Flight3Way *w, Vec3 a, Vec3 b);

/* Candidate points for a detour round a structure inside the box
 * 'box_min'..'box_max', 'margin' metres out from it: the way's middle, its
 * start and its end, each moved straight out to each of the box's six faces
 * (in front of it, behind it, out to each side). Fills 'out' (room for
 * FLIGHT3_DETOUR_CANDIDATES, the caller's) and returns how many. */
int flight3_detour_candidates(Vec3 from, Vec3 to, Vec3 box_min, Vec3 box_max, float margin,
                              Vec3 out[FLIGHT3_DETOUR_CANDIDATES]);

/* A point to go by on the way from 'from' to 'to', written to '*via'. Of
 * the 'count' 'candidates' (the caller's: its own, or
 * flight3_detour_candidates'; only the first FLIGHT3_DETOUR_LOOKED_AT are
 * looked at), in this order:
 *   1. the one with the shortest way that is clear both ways: true;
 *   2. none: the first of the TWO candidates with the shortest way clear
 *      from 'from' to the first, to the second, to 'to' (round a long
 *      structure): false;
 *   3. neither: 'step_out' metres straight out from the solid nearest
 *      'from' (its way out): false.
 * Flown to, a false answer gives the next look a new place to start from:
 * fly there, then call flight3_way_clear and this again. The ways are
 * checked by flight3_way_clear, at most count x (count + 1) of them. */
bool flight3_detour(const Flight3Way *w, Vec3 from, Vec3 to, const Vec3 *candidates, int count, float step_out,
                    Vec3 *via);
