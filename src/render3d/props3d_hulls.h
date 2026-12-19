/* =============================================================================
 * render3d/props3d_hulls.h: the HULLS of the props: the tight shapes a shot,
 * a projectile or a line of sight should stop at
 *
 * A prop's SOLID (props3_<thing>_solid, render3d/props3d.h) is one box: right
 * for a body walking into it, coarse for a shot, which would stop in the air
 * beside a pillar's narrow shaft, between a tank's cradles or over a console's
 * sloping deck. props3_<thing>_hulls gives the same prop as a short list of
 * HULLS: convex solids (physics/brush3d.h's Brush3, the shape the engine's
 * traces and collisions take) that hug what is drawn, at the prop's place and
 * turned by its yaw. They are made from the SAME params struct the prop is
 * drawn from and the same proportions as its drawing code, so a game never
 * copies a prop's numbers; tests/test_props3d_hulls.c draws every prop into a
 * collecting pass and checks that every corner drawn lies in one of its hulls,
 * so a drawing that changes without its hulls fails there.
 *
 * Pattern: pure value functions, no allocation. Each takes the prop's params,
 * the foot ('base') it stands on, its 'yaw' (radians, as a walker's: north
 * turns towards east, the same as render3d/shape3d.h's frame3_yaw) and an
 * array 'out' with room for 'max' brushes. It writes the hulls that fit and
 * RETURNS HOW MANY THE PROP HAS (more than 'max' if the array was too small:
 * call again with a larger one; 0 and NULL ask only for the count). The
 * brushes' material is 0: set 'out[i].material' to the game's own. A prop
 * with a hull per part (a railing's posts, a truss's members) has more of
 * them the longer it is: PROPS3_HULLS_TYPICAL is room enough for every
 * engine default.
 *
 * Kinds: crate, barrel, wall panel, pillar, arch, lamp post, console, pipe
 * run, vent, locker, tank (with its valve, drain and gauge), ceiling light,
 * railing, girder and truss, rubble, hull fragment. A thing drawn by a frame
 * with a different tilt (a door slab, a pickup) or shaped by a seed (a tree,
 * a rock) has none. Left out on purpose: a locker's open door (its solid
 * leaves it out too), the 'seed' of rubble and of a hull fragment (the hulls
 * are the heap's core and the arch's plates, the same for every seed: their
 * torn teeth and loose stones stand outside), details under a few
 * centimetres (keys, handles, trim boards, the cable of a pipe run is boxed).
 * Hulls may stand outside the prop's clip box where the drawing does (a
 * tank's valve, the ends of a pipe run); they never fill what is open (the
 * opening of an arch, the space under a tank).
 *
 * The hulls of a turned prop are the unturned hulls turned about its foot
 * (brush3_turn), so a prop at any angle is fitted exactly, where its clip
 * box is only the box round it.
 *
 * Example (from tests/test_props3d_hulls.c):
 *     const Props3Pillar pillar = props3_pillar_default();
 *     Brush3 hulls[PROPS3_HULLS_TYPICAL];
 *     const int n = props3_pillar_hulls(&pillar, vec3(4, 0, 2), 0.7f, hulls, PROPS3_HULLS_TYPICAL);
 *     for (int i = 0; i < n; i++) hulls[i].material = MY_CLIP;
 *     // then trace a shot against each, as against any brush:
 *     //   if (brush3_trace_may_touch(&hulls[i], from, to, half)) brush3_trace_clip(&t, &hulls[i], i, from, to, half);
 * ============================================================================= */
#pragma once

#include "physics/brush3d.h"
#include "render3d/props3d.h"
#include "render3d/props3d_fittings.h"

/* Room for the hulls of any engine default prop (the most: a truss's 21). */
enum { PROPS3_HULLS_TYPICAL = 32 };

/* The crate's box. */
int props3_crate_hulls(const Props3Crate *c, Vec3 base, float yaw, Brush3 *out, int max);
/* The barrel's drum (as wide as its rims) and its bung. */
int props3_barrel_hulls(const Props3Barrel *b, Vec3 base, float yaw, Brush3 *out, int max);
/* The wall panel's slab. */
int props3_panel_hulls(const Props3Panel *p, Vec3 base, float yaw, Brush3 *out, int max);
/* The pillar: its plinth, its narrow shaft and its capital, each a prism of the pillar's sides. */
int props3_pillar_hulls(const Props3Pillar *p, Vec3 base, float yaw, Brush3 *out, int max);
/* The arch: its two posts, then one box for each block of the curve (the opening is empty). */
int props3_arch_hulls(const Props3Arch *a, Vec3 base, float yaw, Brush3 *out, int max);
/* The lamp post: its foot, its pole, its arm (if any) and the housing of its lamp. */
int props3_lamp_hulls(const Props3Lamp *l, Vec3 base, float yaw, Brush3 *out, int max);
/* The console: the pedestal under its sloping deck, and the screen's leaning housing and hood. */
int props3_console_hulls(const Props3Console *c, Vec3 base, float yaw, Brush3 *out, int max);
/* The pipe run: the block of pipes and brackets from the wall, and the cable's sag under it. */
int props3_pipes_hulls(const Props3Pipes *p, Vec3 base, float yaw, Brush3 *out, int max);
/* The vent's housing. */
int props3_vent_hulls(const Props3Vent *v, Vec3 base, float yaw, Brush3 *out, int max);
/* The locker's cabinet. */
int props3_locker_hulls(const Props3Locker *l, Vec3 base, float yaw, Brush3 *out, int max);
/* The tank: its shell with the domes, two cradles, two skids, the valve, the drain (two) and the gauge. */
int props3_tank_hulls(const Props3Tank *t, Vec3 base, float yaw, Brush3 *out, int max);
/* The ceiling light, hanging from 'base' on the ceiling: its housing and cage, its two stems and plates. */
int props3_ceiling_light_hulls(const Props3CeilingLight *l, Vec3 base, float yaw, Brush3 *out, int max);
/* The railing: a post and a foot plate at each post, the top rail, the mid rails and the kick plate. */
int props3_railing_hulls(const Props3Railing *r, Vec3 base, float yaw, Brush3 *out, int max);
/* The girder: an I-beam's two flanges, web and stiffeners; a truss's chords, posts, diagonals and gussets. */
int props3_girder_hulls(const Props3Girder *g, Vec3 base, float yaw, Brush3 *out, int max);
/* The rubble: the heap's core (its solid's box; every seed's heap covers it). */
int props3_rubble_hulls(const Props3Rubble *r, Vec3 base, float yaw, Brush3 *out, int max);
/* The hull fragment: one slab for each plate of its arch (the space under it is empty). */
int props3_hull_fragment_hulls(const Props3Hull *h, Vec3 base, float yaw, Brush3 *out, int max);
