/* =============================================================================
 * render3d/wormhole3d.h: the optics of a wormhole in the sky, on the CPU
 *
 * The lit pass's sky shader (assets/shaders/engine_wormhole3d.glsl, included
 * by engine_depth3d.frag) draws a WORMHOLE when a game turns one on in its
 * scene (Depth3Scene.wormhole, render3d/depth3d.h): a sphere that shows
 * ANOTHER SKY through it (the stars and the galaxy of the far side, bent
 * towards its edge), a thin ring at its edge where the light of both skies
 * winds round the throat, and this side's sky bent a little round it. This
 * header holds the same optics in C, step for step, so the tests can check
 * them and depth3_end can work out the numbers the shader is handed.
 *
 * THE TABLE: how a ray is bent depends only on the angle t between it and
 * the wormhole's direction (and on the sphere's size and the lens, fixed
 * for a frame). So the rays are traced HERE, on the CPU, WORMHOLE3_TABLE of
 * them (wormhole3_table), and the shader only reads the table
 * (wormhole3_table_bend is its lookup, written the same way): no ray is
 * stepped per pixel, and what the tests check is what the GPU draws. The
 * table's angles crowd towards the sphere's edge, where the bending grows
 * without end (as the logarithm of the distance to the edge, which the
 * table's spacing follows, so the lookup between two entries stays close).
 * A table holds for one size of the sphere. So that a wormhole that grows
 * or shrinks on the screen (flown towards) costs nothing, WORMHOLE3_ROWS
 * tables are made at once for sizes from WORMHOLE3_ROW_MIN to
 * WORMHOLE3_MAX_ANGLE (wormhole3_rows: a third of a second or so, once for
 * a lens), and each frame's table is blended from the two sizes round its
 * own (wormhole3_table_at: 256 additions, within 0.4 degrees of a traced ray).
 *
 * THE SHAPE. A wormhole with no length to its throat and no tidal pull
 * (time runs the same everywhere): the space round it is
 *     ds^2 = dl^2 + r(l)^2 (dtheta^2 + sin^2 theta dphi^2)
 * where l runs from -infinity (the far side) through 0 (the THROAT) to
 * +infinity (this side), and r(l) is the radius of the sphere of points at
 * l: its area is 4 pi r^2. Units are the throat's own: its radius is 1.
 * The shape of r(l) is the one written for a film's wormhole (James, von
 * Tunzelmann, Franklin and Thorne, "Visualizing Interstellar's Wormhole",
 * 2015), with no length of cylinder in the throat:
 *     x = 2 |l| / (pi M),   r(l) = 1 + M (x atan x - ln(1 + x^2) / 2)
 * M, the LENS, is how gently the throat flares out into flat space: like a
 * mass, it bends light that passes by (a ray far out turns by 2M / b: half
 * of the 4M / b a star of mass M would give, since time is not bent here). A
 * small lens (0.05) gives a crisp sphere with a thin ring; a large one (1)
 * a sphere with a wide halo of bent stars round it.
 *
 * THE RAYS. A ray stays in one plane through the throat. With b its IMPACT
 * PARAMETER (how far off centre it would pass with no bending), walked
 * along by a length lambda,
 *     dl/dlambda = p,  dp/dlambda = b^2 r'(l) / r^3,  dphi/dlambda = b / r^2
 * and p^2 + b^2 / r^2 = 1 all the way (the ray's speed is 1). A ray with
 * b < 1 never turns back: it goes THROUGH the throat and out into the far
 * side's sky; with b > 1 it turns back where r = b and goes out into this
 * side's sky. The sphere seen from l0 is therefore the patch of rays with
 * b < 1: its angular radius a has sin a = 1 / r(l0) (b = r(l0) sin t for a
 * ray leaving the eye t from the throat's direction). Rays near b = 1 wind
 * round the throat several times before leaving: the bright, thin ring at
 * the sphere's edge, both skies wrapped round it.
 * The ray is stepped back from the eye by fourth-order Runge-Kutta in
 * lambda, each step WORMHOLE3_STEP times r (short near the throat, long far
 * out), until it is WORMHOLE3_FAR throat radii out on either side and moving
 * away; it leaves along its last direction there. A ray still winding
 * after WORMHOLE3_STEPS steps is TRAPPED (within a hair of b = 1).
 * The far side's sky is labelled so that a ray straight through (b = 0)
 * goes on unbent: a ray leaving there at angle phi round the plane is read
 * from the far sky at phi + pi.
 *
 * WHAT IS APPROXIMATED, AND WHY.
 *   - A ray is given up WORMHOLE3_FAR out, where what bending is left is
 *     below a few M / WORMHOLE3_FAR (a few thousandths of a radian for a
 *     lens of 0.05). A ray within 1e-5 of the edge (WORMHOLE3_EDGE) is not
 *     traced: the table ends there; the glow covers the last pixel.
 *   - Between the table's entries the bending is taken on a straight line
 *     (in the table's crowded spacing).
 *   - Nothing is added for the light's colour or brightness: no shift of
 *     colour (time is not bent), and the bending's brightening shows only
 *     as the stars crowding near the edge. The glow round the sphere is art
 *     (Depth3Wormhole.glow), not physics.
 *
 * Ownership: nothing kept, nothing allocated; pure functions of their
 * arguments, on every machine. Floats, as the shader's.
 *
 * Example (from src/render3d/depth3d.c):
 *     wormhole3_table_at(d->worm_rows, edge, &u->worm_bend[0][0]);   // this frame's table, from the lens's rows
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* The ray's steps: 4% of r each, given up 40 throat radii out. From 40 in to
 * the throat and out again is about 190 steps; each turn round the throat
 * about 160 more; at most WORMHOLE3_STEPS (a ray that many steps in is
 * trapped). */
enum { WORMHOLE3_STEPS = 4000 };
#define WORMHOLE3_STEP 0.04f
#define WORMHOLE3_FAR 40.0f

/* The table (wormhole3_table), the same in engine_wormhole3d.glsl: HALF
 * entries for the angles inside the sphere (from its middle to its edge),
 * HALF for those outside (from its edge to straight away from it). An
 * entry's angle crowds towards the edge as EDGE^q for q = 0 .. 1 along the
 * half (see wormhole3_table_angle): the last is within EDGE times the
 * sphere's radius of the edge. */
enum { WORMHOLE3_TABLE_HALF = 128, WORMHOLE3_TABLE = 2 * WORMHOLE3_TABLE_HALF };
#define WORMHOLE3_EDGE 1e-5f

/* The sizes tables are made for (wormhole3_rows): WORMHOLE3_ROWS of them,
 * evenly spaced in the logarithm from WORMHOLE3_ROW_MIN to WORMHOLE3_MAX_ANGLE. */
enum { WORMHOLE3_ROWS = 24 };
#define WORMHOLE3_ROW_MIN 1e-3f

#define WORMHOLE3_MAX_ANGLE 0.6f   /* the widest sphere allowed, radians (the eye 0.8 throat radii out) */
#define WORMHOLE3_MIN_LENS 0.005f  /* a smaller lens is taken as this (r would have a corner at the throat) */
#define WORMHOLE3_MAX_LENS 2.0f    /* a larger one is taken as this */

/* Where a ray traced from the eye ended (wormhole3_trace). */
typedef struct Wormhole3Ray {
    bool  through;   /* it went through the throat: it shows the far side's sky */
    bool  trapped;   /* still winding round the throat after every step (b within a hair of 1) */
    float heading;   /* the way it leaves, radians round the ray's plane from the eye's side of the
                      * throat (0: straight back towards the eye; pi: straight on); for a ray
                      * through, the far sky's way (phi + pi, above) */
    float bend;      /* how far it was turned: heading - (pi - t), towards the throat (0: unbent) */
    float l;         /* where it ended (WORMHOLE3_FAR out, < 0 on the far side) */
    int   steps;     /* the steps it took (at most WORMHOLE3_STEPS) */
} Wormhole3Ray;

/* r(l) for a lens 'lens' (kept within WORMHOLE3_MIN_LENS .. WORMHOLE3_MAX_LENS):
 * 1 at the throat, growing as |l| far out (less a little: M ln |l|). */
float wormhole3_radius(float l, float lens);

/* dr/dl: 0 at the throat, towards +1 far out on this side (-1 on the far side). */
float wormhole3_slope(float l, float lens);

/* The eye's l (throat radii, > 0) at which the sphere looks 'angle' radians in
 * radius: r(l) = 1 / sin(angle), solved by bisection (to a millionth).
 * 'angle' is kept within 1e-4 .. WORMHOLE3_MAX_ANGLE. */
float wormhole3_distance(float angle, float lens);

/* Traces a ray from the eye at 'l0' (> 0) leaving 'angle' radians from the
 * throat's direction (b = r(l0) sin angle), until it is WORMHOLE3_FAR out on
 * either side, moving away. */
Wormhole3Ray wormhole3_trace(float l0, float angle, float lens);

/* The total bending of a ray of impact parameter 'b' that comes in from far
 * out on this side and goes back out to it, radians (traced from
 * WORMHOLE3_FAR): about 2M / b far out. -1 if it goes through or is trapped. */
float wormhole3_deflection(float b, float lens);

/* The angle t (from the wormhole's direction) of table entry 'i'
 * (0 .. WORMHOLE3_TABLE - 1), for a sphere 'edge' radians in radius:
 * inside,  t = edge (1 - EDGE^q),           q = i / (HALF - 1);
 * outside, t = edge + d ((1 + span / d)^q - 1), q = (i - HALF) / (HALF - 1),
 * d = EDGE x edge, span = pi - edge. */
float wormhole3_table_angle(int i, float edge);

/* Fills 'out' (WORMHOLE3_TABLE floats; the caller's) with the bending
 * (Wormhole3Ray.bend) of the ray at each entry's angle, for a sphere 'edge'
 * radians in radius (kept within WORMHOLE3_ROW_MIN .. WORMHOLE3_MAX_ANGLE) and
 * lens 'lens'. About 256 rays of a few hundred steps: some 10 ms. */
void wormhole3_table(float edge, float lens, float *out);

/* The size of row 'i' (0 .. WORMHOLE3_ROWS - 1), radians. */
float wormhole3_row_edge(int i);

/* Fills 'out' (WORMHOLE3_ROWS x WORMHOLE3_TABLE floats, row after row; the
 * caller's) with a table for each row's size, for lens 'lens': a third of a
 * second or so. Made once for a lens (depth3d.c keeps them). */
void wormhole3_rows(float lens, float *out);

/* Fills 'out' (WORMHOLE3_TABLE floats) with the table for a sphere 'edge'
 * radians in radius, blended from the two rows of 'rows' (wormhole3_rows')
 * round it, on a straight line in the logarithm of the size. */
void wormhole3_table_at(const float *rows, float edge, float *out);

/* The bending of a ray 't' radians from the wormhole's direction, read from
 * 'table' (wormhole3_table's, for a sphere 'edge' radians in radius) as the
 * shader reads it: its place in the table found from t by the spacing
 * above, then a straight line between the two entries round it. */
float wormhole3_table_bend(const float *table, float edge, float t);
