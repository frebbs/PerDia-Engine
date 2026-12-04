/* =============================================================================
 * render3d/rig3d.h: camera rigs: first person, third person, orbiting, map
 *
 * A RIG is the rule that puts a camera somewhere because of a SUBJECT (a
 * craft, a walker, a planet's centre) and what the person does with the
 * look controls. Four rules, one struct, switched with a smooth blend:
 *
 *   RIG3_FIRST  the eye rides the subject, at an offset in the subject's
 *               own frame; the look turns and nods from the subject's
 *               facing, within limits.
 *   RIG3_THIRD  a chase camera on a BOOM: behind and above the subject,
 *               swung round it by the look, the boom's length changed by
 *               the wheel. It LAGS: the eye follows its place on the boom
 *               as a critically damped spring does (the quickest follow
 *               that never overshoots), so a hard turn swings the view
 *               round smoothly. The lag is of the boom's SWING: the
 *               subject's own travel is followed at once, so at any
 *               steady speed, however great, the eye is on its boom.
 *   RIG3_ORBIT  round a target point at a distance: the look changes the
 *               eye's longitude and latitude, the wheel its height. Always
 *               looking at the target.
 *   RIG3_TOP    straight down from a height: a map. North at the top of
 *               the picture, or the subject's heading.
 *
 * WHAT GOES IN, every tick (rig3_update): a Rig3Subject (where the subject
 * is, in doubles; its right / up / forward; the level FRAME of the place)
 * and a Rig3Input (radians of yaw and pitch to turn by, wheel notches).
 * WHAT COMES OUT, when drawing: the eye in doubles (rig3_eye_at) and a
 * Basis3 (rig3_basis_at), blended between the last two ticks by the
 * frame's 'alpha'. They drop into both kinds of camera:
 *     the lit pass, drawn relative to the eye (render3d/depth3d.h):
 *         scene.eye = vec3(0, 0, 0);  scene.view = rig3_basis_at(&rig, alpha);
 *         and every thing drawn at dvec3_relative(its place, rig3_eye_at(&rig, alpha))
 *     a projected view (render3d/orient3d.h):
 *         view3r_init(&v, dvec3_to_vec3(rig3_eye_at(&rig, alpha)), &basis, fov, screen, centre, near);
 *     (a View3 cannot roll: rig3_yaw_pitch gives the yaw and pitch of a
 *     basis for view3_init, right for a subject that stays upright.)
 *
 * ANGLES are the engine's (orient3d.h): yaw turns right, pitch is positive
 * looking DOWN. For the boom and the orbit that means: a positive pitch
 * RAISES the eye (it looks down more). The orbit's pitch is the eye's
 * latitude; its yaw is the way the camera looks, so the eye's longitude is
 * half a turn from it (rig3_orbit_set takes latitude and longitude). Yaw
 * wraps at half a turn each way; pitch is clamped (the orbit's short of
 * the poles, so its picture never spins there).
 *
 * THE RULES ARE DETERMINISTIC: rig3_update reads its arguments and changes
 * the Rig3, nothing else: no clock, no globals. A Rig3 has no padding (504
 * bytes of doubles, floats and ints), so two rigs given the same subject
 * and input tick for tick are equal byte for byte and may be part of a
 * World that is replayed. The lag is worked out exactly for the tick's
 * length (not "a share a tick"), so 60 and 120 ticks a second feel the
 * same.
 *
 * Ownership: a Rig3 is a plain value, usually embedded in the World; the
 * subject and input are the caller's, read during the call. No allocation.
 *
 * Example (from labs/game/lab_rig3d.c):
 *     rig3_init(&s->rig, RIG3_THIRD);
 *     rig3_fit(&s->rig, CRAFT_RADIUS);   // the distances and their limits, sized for the craft
 *     rig3_place(&s->rig, &craft);
 *     // every tick:
 *     if (input_pressed(in, ACTION_FIRE)) rig3_set_kind(&s->rig, (Rig3Kind)((s->rig.kind + 1) % RIG3_KINDS), BLEND_TIME);
 *     rig3_update(&s->rig, &subject, &look, t->dt);
 *     // when drawing, between two ticks:
 *     const Basis3 basis = rig3_basis_at(&s->rig, alpha);
 *     view3r_init(&v, dvec3_to_vec3(rig3_eye_at(&s->rig, alpha)), &basis, VIEW_FOV, screen, middle, VIEW_NEAR);
 * ============================================================================= */
#pragma once

#include "render3d/dvec3.h"
#include "render3d/math3d.h"
#include "render3d/orient3d.h"

/* Which rule places the camera. RIG3_KINDS is how many there are. */
typedef enum Rig3Kind {
    RIG3_FIRST,
    RIG3_THIRD,
    RIG3_ORBIT,
    RIG3_TOP,
    RIG3_KINDS,
} Rig3Kind;

/* What the camera is about, this tick. Filled by the host each tick
 * (rig3_subject for the common case) and only read. */
typedef struct Rig3Subject {
    DVec3  pos;       /* where it is in the world, in doubles */
    Basis3 basis;     /* its own right, up and forward (FIRST and THIRD ride these; TOP reads its heading) */
    Basis3 frame;     /* the LEVEL frame of the place: right east, up up, forward north. ORBIT's latitude and
                       * longitude and TOP's "down" and "north" are measured in it. A flat world: the identity.
                       * Round a planet: up away from its centre (an orbit's locked frame, orbit3d.h) */
} Rig3Subject;

/* A subject at 'pos' turned as 'basis' in a flat world (the frame is the
 * identity). */
Rig3Subject rig3_subject(DVec3 pos, const Basis3 *basis);

/* What the person asks of the camera this tick. The host turns its
 * controls into these (a stick: rate x dt; a mouse: radians a pixel). */
typedef struct Rig3Input {
    float yaw;     /* radians to turn right by */
    float pitch;   /* radians to look down by (THIRD, ORBIT: to raise the eye by) */
    float zoom;    /* wheel notches: above 0 comes closer */
} Rig3Input;

/* One rig's look: what the controls change. Each kind keeps its own, so
 * coming back to a rig finds it as it was left. */
typedef struct Rig3Look {
    double dist;    /* THIRD: the boom's length. ORBIT: from the target to the eye. TOP: the height. FIRST: not used */
    float  yaw;     /* FIRST: from the subject's facing. THIRD: the boom swung round. ORBIT: the way the camera
                     * looks (the eye's longitude is half a turn on). TOP: the picture turned from north / the heading */
    float  pitch;   /* FIRST: looking down. THIRD: the boom raised. ORBIT: the eye's latitude. TOP: not used */
} Rig3Look;

/* The range of one rig's look. */
typedef struct Rig3Limits {
    double dist_min, dist_max;
    float  yaw_limit;              /* the most yaw each way, radians; half a turn (pi) or more: free, and it wraps */
    float  pitch_min, pitch_max;   /* radians */
    float  zoom_step;              /* a wheel notch multiplies the distance by this (0.85: a notch is the same share near or far) */
} Rig3Limits;

/* A rig's numbers. rig3_init gives the defaults in the comments; a host
 * changes what it needs in 'rig.p' afterwards (they are read every tick). */
typedef struct Rig3Params {
    Rig3Limits limit[RIG3_KINDS];
    Vec3   first_offset;     /* FIRST: the eye in the subject's frame (x right, y up, z forward); (0, 0, 0) */
    float  third_pivot_up;   /* THIRD: the boom turns about a point this far along the subject's up; 1.5 */
    float  third_rate;       /* THIRD: how stiffly it follows, per second (the spring's frequency): 8. The eye covers
                              * most of a gap in about 3 / rate seconds. 0 or less: no lag at all */
    int    top_heading_up;   /* TOP: 0: north at the top of the picture. Not 0: the subject's heading */
    double orbit_radius;     /* ORBIT: the target's radius: the wheel changes the HEIGHT above it by the step, so a
                              * notch is the same share close to a planet's ground or far out; 0 (a point) */
} Rig3Params;

/* The rig. Start it with rig3_init, put it with rig3_place, move it with
 * rig3_update; read 'kind', 'p' and 'look' freely, and the rest through
 * the functions. On purpose: ints, not bools, so the struct has no padding
 * and two equal rigs compare equal byte for byte. */
typedef struct Rig3 {
    Rig3Params p;
    Rig3Look   look[RIG3_KINDS];   /* each kind's own look */
    DVec3 eye, prev_eye;           /* the camera now and a tick ago */
    DVec3 subject_pos;             /* where the subject was at the last update (a blend starts from the eye's place beside it) */
    DVec3 third_off, third_vel;    /* THIRD's spring: the lagging eye, measured from the subject, and its velocity */
    DVec3 third_end;               /* THIRD: where the boom's end was a tick ago, from the subject */
    DVec3 from_off;                /* a blend's start: the eye from the subject, in the world's axes */
    double boom_clear;             /* THIRD: see rig3_set_boom_clear; 0: nothing in the way */
    Quat  q, prev_q;               /* the camera's turn now and a tick ago */
    Quat  third_q;                 /* THIRD's eased turn */
    Quat  from_q, to_q;            /* a blend's start, and the turn it is going to (kept so the way round never changes) */
    float blend_t, blend_len;      /* a blend: the share done (0..1) and its length, seconds */
    Rig3Kind kind;                 /* the rule in use (the one being blended TO) */
    int   third_state;             /* THIRD's spring: 0 not started, 1 running */
    int   placed;                  /* not 0 once the rig has a pose */
    int   blending;                /* not 0 while moving from one kind's pose to another's */
} Rig3;

/* A rig of 'kind' with the default numbers and looks: FIRST level and
 * straight ahead, free to turn, 1.5 radians up and down; THIRD a 12 unit
 * boom (2 to 60) raised 0.25, from 0.3 below level to 1.4 above; ORBIT at
 * 30 units (1 to a million), latitude 0.4, within 1.5 of the equator; TOP
 * from 60 units (5 to a million), north up. It has no pose until
 * rig3_place or the first rig3_update. Fills '*r', the caller's. */
void rig3_init(Rig3 *r, Rig3Kind kind);

/* SIZES THE RIG FOR ITS SUBJECT. rig3_init's numbers suit a walker (a 12 m
 * boom would end inside a 50 m hull, and be lost in the sky over a
 * planet). This sets every number that is a LENGTH from 'subject_radius',
 * the radius of the ball the subject fits in, measured from Rig3Subject.pos
 * (so for a subject whose 'pos' is its middle), in the world's units:
 *   THIRD  the boom 5.5 radii long, within 2 to 60; its pivot 0.3 up;
 *   ORBIT  9 radii from the middle, within 2 to 1000, and orbit_radius
 *          the radius itself, so a wheel notch is a share of the height
 *          above the HULL;
 *   TOP    from 17 radii up, within 2 to 1000.
 * So no view can be brought inside the subject, and each starts with the
 * whole of it in the picture. Not changed: the looks' angles and their
 * limits, the lag's rate and the wheel's step (shares and times, the same
 * at any size), and FIRST, whose eye rides where the subject's own shape
 * says (p.first_offset). A radius of 0 or less changes nothing. Call it
 * after rig3_init and before rig3_place; a host then changes what it
 * wants different (rig3_set_look, 'rig.p'). A rig already placed moves to
 * its new distance as if the wheel had been turned. */
void rig3_fit(Rig3 *r, double subject_radius);

/* Puts the camera at once where its rig says for 's': no lag, no blend,
 * nothing to draw in between from (a spawn, a jump, a cut). */
void rig3_place(Rig3 *r, const Rig3Subject *s);

/* Changes the rule. The camera moves from the pose it has to the new
 * rig's over 'blend_seconds' (eased at both ends; its place beside the
 * subject is blended, its turn goes the short way round and never flips),
 * and after that is exactly the new rig's. 0 or less: at once. The same
 * kind again: nothing happens. May be called during a blend (it starts
 * again from where the camera is). */
void rig3_set_kind(Rig3 *r, Rig3Kind kind, float blend_seconds);

/* One tick of 'dt' seconds: the look takes 'in' (may be NULL: no change)
 * within the kind's limits, then the camera goes where its rig says for
 * 's' (THIRD: follows; a blend: moves on). The first update of a rig that
 * was never placed places it. */
void rig3_update(Rig3 *r, const Rig3Subject *s, const Rig3Input *in, float dt);

/* Sets a kind's look outright (a start, a saved view), within its limits. */
void rig3_set_look(Rig3 *r, Rig3Kind kind, float yaw, float pitch, double dist);

/* Sets ORBIT's look by where the EYE is: its latitude and longitude over
 * the target (radians; longitude round from the frame's north towards its
 * east) and its distance from the target's centre. */
void rig3_orbit_set(Rig3 *r, float lat, float lon, double dist);

/* THIRD: the most the boom may be long, for a host that finds something in
 * the way (a trace from the pivot towards the eye): the boom is the
 * shorter of the look's length and this. 0: nothing in the way. It is kept
 * until set again, so a host that traces sets it every tick. On purpose:
 * the rig traces nothing itself (it knows no world). */
void rig3_set_boom_clear(Rig3 *r, double clear);

/* The eye and the turn 'alpha' (0..1) of the way from last tick to this. */
DVec3 rig3_eye_at(const Rig3 *r, float alpha);
Basis3 rig3_basis_at(const Rig3 *r, float alpha);

/* The yaw and pitch of a basis's forward, as view3_init takes them (the
 * roll is left out). Both are the caller's variables. Looking straight up
 * or down the yaw is 0. */
void rig3_yaw_pitch(const Basis3 *b, float *yaw, float *pitch);
