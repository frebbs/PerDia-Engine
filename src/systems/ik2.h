/* =============================================================================
 * systems/ik2.h: two-bone inverse kinematics, the geometry alone
 *
 * WHAT IT IS. A limb of two bones (a thigh and a shin, an upper arm and a
 * forearm, a mech's femur and tibia) hangs from a ROOT (a hip, a
 * shoulder). Given where its END (an ankle, a wrist) should be, ik2_solve
 * says where the MIDDLE joint (the knee, the elbow) goes: the two bones
 * keep their lengths exactly, and the middle bends out towards a BEND (or
 * "pole") direction the caller gives (forward for a knee, back and down
 * for an elbow, up for a spider's leg).
 *
 * THE ARITHMETIC. The root, the middle and the end make a triangle whose
 * sides are the two bones and the distance d from root to target. The law
 * of cosines puts the middle on a circle round the line from root to
 * target: 'along' that line from the root, at a radius 'out' from it,
 *     along = (upper^2 - lower^2 + d^2) / (2 d),   out = sqrt(upper^2 - along^2);
 * and the bend direction, with its part along the line taken off, picks
 * the one point of the circle on its side.
 *
 * THE EDGES, each kept sound (tests/test_gltf_ik.c checks them):
 *   - a target too far (past upper + lower): the limb points straight at
 *     it and stops short ('reached' false);
 *   - a target too near (closer than |upper - lower|): the limb folds as
 *     far as it can, pointing at it, and stops short;
 *   - a target on the root: the limb hangs along -y (any direction is as
 *     good; this one is fixed so a replay repeats);
 *   - a bend along the line to the target (no side to pick): a fixed
 *     direction square to the line is used instead.
 * Never a NaN: every square root and division is guarded.
 *
 * PURE: numbers in, numbers out; no state, nothing allocated. Used by the
 * walkers' figures (render3d/mech3d.h: their legs placed point by point)
 * and by the glTF poses (systems/gltf_ik.h: the same triangle, turned into
 * joint rotations). Depends on render3d/math3d.h (Vec3) alone.
 *
 * Example (from render3d/mech3d_crawler.c: a leg planted on its foot's target, bent upwards):
 *     const Ik2 leg = ik2_solve(hip, foot, c->femur * r.s, c->tibia * r.s, bend);
 *     out->f[MECH3_CRAWLER_LEG + 2 * i] = mech3i_bone(hip, leg.middle, hint, r.s);
 *     out->f[MECH3_CRAWLER_LEG + 2 * i + 1] = mech3i_bone(leg.middle, leg.end, hint, r.s);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"

/* A solved limb: where its middle joint is, where its end really is (the
 * target, or as near as the bones reach), and whether it reached. A value. */
typedef struct Ik2 {
    Vec3 middle;    /* the knee, the elbow */
    Vec3 end;       /* the ankle, the wrist: the target when 'reached' */
    bool reached;   /* false: the target was too far or too near, 'end' is short of it */
} Ik2;

/* A limb of two bones, 'upper' long from 'root' to the middle and 'lower'
 * from the middle to the end (both above 0), placed so its end is at
 * 'target' with the middle out on the side 'bend' points to (any direction
 * not along the limb). A target out of reach is reached as nearly as the
 * bones allow ('reached' false). Both bones keep their lengths, always. */
Ik2 ik2_solve(Vec3 root, Vec3 target, float upper, float lower, Vec3 bend);
