/* =============================================================================
 * render3d/props3d_parts.h: the pieces the prop builders share (inside the
 * engine's render3d/props3d*.c only; a game includes render3d/props3d.h)
 *
 * A PROPS3 CONTEXT is how one prop is drawn this frame: where it stands,
 * how far the wind has pushed it, how many faces it gets. Its pieces (a
 * tapering SEGMENT of trunk, a GEM of two pyramids base to base, a FROND
 * strip folded along its midrib) are built at rest and every corner is then
 * moved by the wind (props3i_bend) before it is drawn: the higher above the
 * foot, the further it sways, so a trunk bends from the ground up.
 * Drawing only: each call adds faces to the Depth3 and keeps nothing.
 *
 * The pattern: a context made on the stack for one prop (props3i_ctx) and
 * passed by const pointer to pure builders; the Depth3 in it is BORROWED.
 * The 'props3i_' prefix marks these as internal: they may change with no
 * notice in the CHANGELOG.
 *
 * Example (from props3_bush in props3d.c):
 *     const Props3Ctx p = props3i_ctx(d, v, base, b->size, seed, 2.5f, 1.6f);
 *     for (int i = 0; i < clumps; i++) {
 *         // ... a clump's centre 'c' and radius 'r' from props3_hash01(seed, ...) ...
 *         props3i_gem(&p, c, UP, r, r * 0.85f, r * 0.7f, v->low ? 5 : 6, b->leaf, DEPTH3_PATTERN_PLAIN);
 *     }
 * ============================================================================= */
#pragma once

#include "render3d/props3d.h"
#include "render3d/depth3d_space.h"   /* Depth3Space: where a skinned thing's pictures are placed */

/* One prop's drawing context: a value made by props3i_ctx, lived for one
 * prop's drawing (on the stack), never stored. */
typedef struct Props3Ctx {
    Depth3 *d;               /* BORROWED: the pass the faces go into */
    Vec3  base;              /* its foot */
    float height;            /* metres the wind's bend is measured over */
    Vec3  wind;              /* how far the wind pushes its top sideways now, metres */
    float flutter;           /* metres leaves bob per metre out from the trunk */
    float phase;             /* its own offset in the wind's time */
    float time;              /* the view's clock, seconds (the flutter's) */
    int   sides;             /* faces round a segment */
    bool  low;
    int   detail;            /* the detail picture its rock-patterned faces wear */
    float detail_strength;
} Props3Ctx;

/* A context for a prop at 'base' 'height' tall: the wind's push from the
 * view ('share' of it: plants sway more than trunks), its phase from the
 * seed and the place, 6 sides (4 when low). 'rate' speeds the wind's clock
 * (small plants shake faster). 'd' is kept in the context (borrowed); 'v'
 * is read now and not kept. */
Props3Ctx props3i_ctx(Depth3 *d, const Props3View *v, Vec3 base, float height, Uint32 seed, float share,
                      float rate);

/* A corner at rest, moved by the wind: sideways by the square of its height
 * share, and bobbing (the flutter) by how far out from the foot it is. */
Vec3 props3i_bend(const Props3Ctx *p, Vec3 v);

/* A flat face of 'n' corners (3 or 4, in order round it), given at rest and
 * bent. 'inside': a point inside the solid it belongs to, so its normal
 * points away from it; NULL: a leaf, its normal turned to face up. 'rest'
 * and 'inside' are read only. A face of no area is skipped. Faces wearing
 * DEPTH3_PATTERN_ROCK get the context's detail picture, others none
 * (it calls depth3_set_detail, which stays set after it). */
void props3i_face(const Props3Ctx *p, const Vec3 *rest, int n, const Vec3 *inside, Paint paint, Depth3Pattern pattern);

/* Two directions at right angles to 'axis' and to each other, length 1,
 * into '*u' and '*w' (out; neither may be NULL). */
void props3i_across(Vec3 axis, Vec3 *u, Vec3 *w);
/* The point at 'angle' on the circle of radius r round c in the plane of u and w. */
Vec3 props3i_ring_point(Vec3 c, Vec3 u, Vec3 w, float r, float angle);

/* A SEGMENT: p->sides faces from a circle of radius 'ra' round 'a' to one of
 * 'rb' round 'b', its corners turned by 'turn' round the axis. */
void props3i_segment(const Props3Ctx *p, Vec3 a, Vec3 b, float ra, float rb, float turn, Paint paint,
                     Depth3Pattern pat);
/* A GEM: two pyramids base to base round 'c', 'sides' corners on a circle of
 * radius 'r' across 'up', one tip 'top' along it, the other 'bottom' against it. */
void props3i_gem(const Props3Ctx *p, Vec3 c, Vec3 up, float r, float top, float bottom, int sides, Paint paint,
                 Depth3Pattern pat);
/* A FROND: a leaf strip from 'from' heading out at 'angle' (round the up
 * axis, 0 north), rising at 'rise' radians and bending down 'droop' a step,
 * 'len' metres over 'steps' steps, 'width' at its widest, its colour from
 * 'root' to 'tip'. */
void props3i_frond(const Props3Ctx *p, Vec3 from, float angle, float rise, float droop, float len, float width,
                   int steps, Paint root, Paint tip);
/* The paint 'k' of the way from a to b (colour and glow). */
Paint props3i_paint_mix(Paint a, Paint b, float k);

/* ---- Skins (render3d/props3d_skin.c) --------------------------------------------- */

/* One skinned thing being drawn: made by props3i_skin_begin on the stack,
 * handed to props3i_skin_paint for every part, ended by props3i_skin_end.
 * With no skin ('on' false) the three do nothing at all, so a thing with
 * no skin is drawn exactly as before skins (whatever surface and space
 * its caller had set stay set). */
typedef struct Props3Skinned {
    Depth3 *d;               /* BORROWED: the pass */
    bool    on;              /* the thing has a skin */
    bool    had;             /* the caller had a space set: put back at the end */
    Depth3Space prev;        /* ... that space */
    Paint   white;           /* what a skinned part is drawn in: the skin's tint, no glow */
} Props3Skinned;

/* Begins a thing drawn in frame 'f' with skin 's' (both read only): if the
 * skin names a surface, the pass's pattern space becomes the frame's (at
 * the skin's size times the frame's scale, shifted by its shift). */
Props3Skinned props3i_skin_begin(Depth3 *d, const Frame3 *f, const Props3Skin *s);
/* The paint for a part that wears 'surface' (0: none) and has 'own' as its
 * paint, and sets the pass's surface for it: a skinned part gets the tint
 * with its own glow; an unskinned one 'own' (and surface 0). With no skin
 * at all: 'own', nothing set. */
Paint props3i_skin_paint(const Props3Skinned *k, int surface, Paint own);
/* As props3i_skin_paint for a part flashed by 'hurt' (props3_hurt_paint). */
Paint props3i_skin_hurt(const Props3Skinned *k, int surface, Paint own, float hurt);
/* Ends the thing: surface 0 and the caller's space back (nothing with no skin). */
void props3i_skin_end(const Props3Skinned *k);
