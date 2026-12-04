/* =============================================================================
 * render3d/farscale3d.h: far bodies drawn nearer, and big spheres sorted by
 * where they really cover
 *
 * Two problems of a scene at the scale of a solar system, drawn far to near
 * through the 2D batch (render3d/painter3d.h):
 *
 * 1. DISTANCE COMPRESSION. A planet a billion units away is drawn from
 *    points a billion units away: floats lose their small digits there, and
 *    anything with a far limit (fog, a view3_sphere_visible reach, a depth
 *    pass) loses it. farscale3_body moves a far body IN along the line from
 *    the eye and shrinks it by the same share. A sphere scaled about the eye
 *    looks exactly the same (the same direction, the same angular size), so
 *    the picture does not change; only the numbers it is drawn from do. The
 *    drawn distance is a smooth function of the true one:
 *        nearer than 'knee':  unchanged;
 *        farther:             knee + span * u / (1 + u), u = ln(1 + (d - knee) / span),
 *                             span = cap - knee
 *    It rises with slope 1 at the knee (no kink where compression starts),
 *    always rises after it (so far things stay in their order), and never
 *    reaches 'cap', even for a distance of 1e30.
 *
 *    Perspective only, on purpose: through an orthographic camera
 *    (view3_set_ortho) nothing shrinks with distance, so there is nothing to
 *    compress; such a game draws far bodies at their places.
 *
 * 2. SORTING BIG SPHERES. The painter sorts whole items by ONE number. The
 *    usual number, the depth of the item's centre along the view
 *    (view3_depth), is wrong for a sphere that is big on the screen: flying
 *    low over a planet, its centre is BELOW the camera (a depth near 0, or
 *    behind), so it is drawn after the ship ahead and covers it; and a moon
 *    behind the planet's outer edge can be nearer along the view than the
 *    planet's centre, so it is drawn over the planet.
 *    The rule here sorts by DISTANCE FROM THE EYE instead of depth along
 *    the view, and gives a sphere the distance to its OUTLINE (the circle
 *    where the lines from the eye just touch it): sqrt(d * d - r * r).
 *    Every point in front of the sphere's visible surface is nearer than
 *    that, every point hidden behind it is farther (both meet at the
 *    outline), whichever way the camera looks. So for a point, or anything
 *    small next to the sphere, the order is exact. Two big spheres that
 *    overlap on the screen are right unless they meet near an outline.
 *    Every item of that painter must then use a distance key: a sphere
 *    farscale3_sphere_key, anything small farscale3_point_key of its
 *    centre. Something that wraps a sphere (a ring round a planet) is split
 *    into the part farther than the sphere's key and the part nearer, as two
 *    items.
 *    Sort by the TRUE places (the keys in a FarScale3Body are), and draw at
 *    the compressed ones: compression keeps the order of distances from the
 *    eye, but not of outline keys between two spheres of different sizes.
 *
 * Pure functions of their arguments: no state, nothing kept. A FarScale3 is
 * two numbers the caller owns (a 'static const' is usual).
 *
 * Example (from labs/game/lab_far_bodies.c; the eye at the origin, every
 * place relative to it; FAR is a static const FarScale3):
 *     planet = farscale3_body(&FAR, eye, sc->planet, PLANET_RADIUS);
 *     painter3_add(&painter, planet.key, ITEM_PLANET, 0);
 *     painter3_add(&painter, farscale3_point_key(eye, sc->ship), ITEM_SHIP, 0);
 *     painter3_sort(&painter);
 *     ... then the planet: draw_sphere(r, v, planet.centre, planet.radius, PLANET_FILL, PLANET_LINE);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"

/* Where compression starts and the most it allows, in world units. Both
 * above 0, and 'knee' below 'cap' (with cap <= knee a distance is only
 * clamped to cap). */
typedef struct FarScale3 {
    float knee;   /* nearer than this, a thing is drawn where it is */
    float cap;    /* nothing is drawn farther than this */
} FarScale3;

/* A body ready to draw and to sort. */
typedef struct FarScale3Body {
    Vec3  centre;   /* where to draw it: on the line from the eye to its true centre */
    float radius;   /* how big to draw it: its true radius times 'scale' */
    float scale;    /* drawn size / true size (1 nearer than the knee): scale a mesh drawn round 'centre' by it */
    float key;      /* the painter's key from its TRUE place: farscale3_sphere_key */
} FarScale3Body;

/* The distance a thing 'distance' away from the eye is drawn at: unchanged
 * up to f->knee, then rising ever more slowly towards f->cap. Never
 * decreasing: a farther thing is never drawn nearer than a nearer one. */
float farscale3_distance(const FarScale3 *f, float distance);

/* The sphere of 'radius' round 'centre' seen from 'eye', moved to its drawn
 * distance and shrunk by the same share: it lands on the same place of the
 * screen with the same size. A centre at the eye is left where it is. */
FarScale3Body farscale3_body(const FarScale3 *f, Vec3 eye, Vec3 centre, float radius);

/* The painter's key for a sphere: the distance from 'eye' to its outline,
 * sqrt(d * d - radius * radius), with d the distance to its centre. 0 when
 * the eye is inside it (then it is drawn after everything else in the list).
 * Use with farscale3_point_key for everything else in the same painter. */
float farscale3_sphere_key(Vec3 eye, Vec3 centre, float radius);

/* The painter's key for a point or a small thing: its distance from 'eye'. */
float farscale3_point_key(Vec3 eye, Vec3 p);

/* True if the sphere of 'radius' round 'centre' hides point 'p' from 'eye':
 * the line from the eye to 'p' passes through the sphere before reaching it.
 * The exact test the keys stand in for (the tests compare the two); a point
 * inside the sphere counts as hidden. */
bool farscale3_sphere_hides(Vec3 eye, Vec3 centre, float radius, Vec3 p);
