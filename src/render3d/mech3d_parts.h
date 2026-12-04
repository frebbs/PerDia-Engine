/* =============================================================================
 * render3d/mech3d_parts.h: what the machine rigs' files share (inside the
 * engine's render3d/mech3d*.c only; a game includes render3d/mech3d.h)
 *
 * A MECH3 DRAW is one machine being drawn: the pass, its look, and which
 * part is being drawn now. Every face of a rig asks it for its PAINT:
 * armour, an armour plate a shade darker (a panel break), the accent, the
 * dark metal of the frame, a matt black recess, or something that glows.
 * Each of those sets what the pass needs for it (the textured surface and
 * the part's own pattern space for a skinned machine, the shine for an
 * unskinned one, the hit flash) and returns the colour, so a rig's code is
 * shapes and nothing else. Then the pieces every rig is made of: a joint
 * drum, a piston, a barrel with its flash, a lens in its housing, a vent.
 *
 * The pattern: a Mech3Draw made on the stack by mech3i_begin for one rig's
 * drawing, passed by pointer (it changes: it remembers the part and
 * whether that part's space is set), ended by mech3i_end. The Depth3 and
 * the look in it are BORROWED. The 'mech3i_' prefix marks these as
 * internal: they may change with no notice in the CHANGELOG.
 *
 * Example (from mech3d_turret.c):
 *     Mech3Draw m = mech3i_begin(d, &t->look, fr);
 *     mech3i_part(&m, &fr->f[MECH3_TURRET_BASE]);
 *     shape_tube_in(d, m.part, vec3(0, 0, 0), vec3(0, 0.06f, 0), r, r, 8, mech3i_armour(&m, 1.0f));
 *     mech3i_end(&m);
 * ============================================================================= */
#pragma once

#include "render3d/mech3d.h"
#include "render3d/depth3d_space.h"

/* One machine being drawn: a value made by mech3i_begin, lived for one
 * rig's drawing (on the stack), never stored. */
typedef struct Mech3Draw {
    Depth3 *d;               /* BORROWED: the pass (never NULL: the frames functions need none) */
    const Mech3Look *look;   /* BORROWED */
    const Frame3 *part;      /* BORROWED: the part being drawn (mech3i_part) */
    const Mech3Frames *frames;   /* BORROWED: the rig's frames (a part's number is its place in them: its wear) */
    int   index;             /* the part's number in 'frames' (0 for a frame that is not one of them) */
    float fire, power;       /* the muzzle flash 0..1; 1 - dead: what the eye still glows with */
    bool  spaced;            /* this part's pattern space is set */
    bool  spaced_any;        /* some part's pattern space was set: mech3i_end puts the caller's back */
    bool  had;               /* the caller had a space set: put back by mech3i_end */
    Depth3Space prev;
} Mech3Draw;

/* The look's scale (1 for 0 or less). */
float mech3i_scale(const Mech3Look *look);
/* A repeatable number 0..1 for this machine's seed and a counter 'k'. */
float mech3i_rand(const Mech3Look *look, Uint32 k);
/* The frame of a BONE from 'a' to 'b' (points of the world): its origin at
 * a, its y from b back to a (so b is at (0, -length, 0) over the scale),
 * its x as near 'right' as it can be, its z at right angles; scale 's'. */
Frame3 mech3i_bone(Vec3 a, Vec3 b, Vec3 right, float s);
/* 'v' turned by 'angle' radians about 'axis' (length 1). */
Vec3 mech3i_rotate(Vec3 v, Vec3 axis, float angle);

/* Begins a rig's drawing into 'd' with 'look', the flash and power from 'fr' (all BORROWED). */
Mech3Draw mech3i_begin(Depth3 *d, const Mech3Look *look, const Mech3Frames *fr);
/* Ends it: no surface, no shine, the caller's pattern space back. */
void mech3i_end(Mech3Draw *m);
/* The faces that follow belong to the part in frame 'f' (BORROWED until the next call). */
void mech3i_part(Mech3Draw *m, const Frame3 *f);

/* The paints. Each sets the pass up for the faces drawn with it. 'k'
 * shades the colour (1: as it is; 0.8: a darker plate beside it). */
Paint mech3i_armour(Mech3Draw *m, float k);
Paint mech3i_accent(Mech3Draw *m);
Paint mech3i_metal(Mech3Draw *m, float k);
Paint mech3i_dark(Mech3Draw *m);                      /* a recess, a slot, the inside of a vent: matt black */
Paint mech3i_lit(Mech3Draw *m, Paint p, float k);     /* 'p' glowing k times its glow, times the rig's power */

/* The pieces, each in the current part's frame (points in its coordinates):
 * a JOINT: a drum across the part (along its x) at 'c', 'half' to each
 * side, with a cap in the accent at each end. */
void mech3i_joint(Mech3Draw *m, Vec3 c, float radius, float half);
/* A PISTON from 'a' to 'b': a sleeve for the first half, a bright rod for the rest. */
void mech3i_piston(Mech3Draw *m, Vec3 a, Vec3 b, float radius);
/* A BARREL from 'base' along the part's z, 'len' long: a jacket, the tube,
 * a muzzle brake, and the flash when the rig fires. Returns its muzzle (in
 * the part's coordinates). */
Vec3 mech3i_barrel(Mech3Draw *m, Vec3 base, float len, float radius);
/* A LENS looking along the part's z at 'c': a housing ring, a dark well,
 * the glowing glass and its bright pupil. */
void mech3i_lens(Mech3Draw *m, Vec3 c, float radius);
/* A VENT on a face square to the part's z at 'c' ('facing' 1: it looks
 * along +z, -1: back): a dark recess 'half' wide and tall with 'slats' bars. */
void mech3i_vent(Mech3Draw *m, Vec3 c, float half_x, float half_y, int slats, float facing);
