/* =============================================================================
 * render3d/sphere3d.h: lit spheres (planets, moons) and their rings, drawn
 * through the 2D batch, any number of them
 *
 * A sphere is not a mesh here (render3d/mesh3d.h holds at most 48 points):
 * it is drawn from where its centre lands on the screen and how big its
 * outline is there, which is exact for a sphere and costs the same at any
 * size. sphere3_project works that out and says how the sphere is SEEN:
 *   - UNSEEN: behind the camera or wholly off the screen: nothing to draw;
 *   - DISC: all of it in front of the camera and not enormous on the
 *     screen: drawn as a flat 2D disc (its outline is exactly a circle);
 *   - NEAR: it reaches the camera's near plane or would cover several
 *     screens: drawn in 3D through the camera instead (the ground up to its
 *     horizon, a grid of latitude and longitude, the horizon line), cut at
 *     the near plane, so a camera can come down to the surface;
 *   - INSIDE: the eye is in it: nothing sensible to show.
 *
 * THE LIGHT (sphere3_draw_lit). One light far away (a star), given as the
 * direction from the sphere towards it. The disc is filled dark (the night
 * side), then the part of it lit more than a level 'c' is laid over it, in
 * a few steps of growing brightness. That part is worked out row by row of
 * the disc: seen from the camera, the light has a part along the line of
 * sight, p (1: the light behind the camera, a full disc; -1: behind the
 * sphere, a new moon), and a part across it, sin(theta), pointing at the
 * light on the screen ('u'). A row of the disc at height w (in radii, half
 * width rho = sqrt(1 - w^2)) holds the points x = rho cos(psi), with height
 * z = rho sin(psi) towards the eye; their light is x sin(theta) + z p =
 * rho cos(psi - psi0), with psi0 = atan2(p, sin(theta)). So the part of the
 * row lit more than c is psi within acos(c / rho) of psi0: one interval of
 * x a row. Stacked, the intervals make the lit shape (c = 0: the day side,
 * a crescent or a gibbous disc). The TERMINATOR is the edge of the first
 * step; 'softness' lets the first step reach past it (light scattered in
 * an atmosphere). An atmosphere RIM glows round the outline, brighter on
 * the lit edge.
 *
 * LINES ON THE SURFACE. A point of the sphere is written as its NORMAL n
 * (length 1, from the centre). On a disc, n lands at screen + r k (n . x,
 * n . y), with x and y the screen's right and down made square to the line
 * of sight (a flat, "orthographic" picture: exact on the outline, close
 * enough inside); close by it is centre + n radius, through the camera.
 * sphere3_surface_line draws a short piece between two normals, lit, and
 * only where both ends face the camera: a game draws its own patterns
 * (craters, coasts, cracks) with it; the engine's own are the style's
 * BANDS (lines of latitude, straight or waving).
 *
 * RINGS lie flat in the sphere's equator. With no depth buffer the sphere
 * would cover all of its rings or none, so they are drawn in two halves,
 * split by the plane of the sphere's HORIZON (square to the line of sight,
 * R^2 / d from the centre towards the eye; from afar nearly through the
 * centre): all the eye sees of the sphere is beyond that plane, so a piece
 * of ring on the eye's side can never be hidden by it.
 * sphere3_draw_rings_back draws the pieces beyond the plane,
 * sphere3_draw_rings_front the nearer ones. Drawn as
 *     back half, the sphere, front half
 * the sphere hides the far half where it is in front of it, and the near
 * half crosses in front of the sphere. Every piece goes through the camera
 * (view3r_triangle and view3r_line cut it at the near plane), so the rings
 * foreshorten into ellipses and can be flown through.
 *
 * Several spheres: sort them far to near (by distance from the eye, or
 * render3d/painter3d.h) and draw each as back rings, sphere, front rings.
 *
 * Ownership: nothing is kept between calls and nothing is allocated. The
 * View3R, the styles and the Sphere3Proj are the caller's, only read
 * ('const') by the drawing. A View3 is drawn through with
 * view3r_from_view3 (render3d/orient3d.h).
 *
 * An orthographic camera (view3_set_ortho, render3d/view3d.h): the outline
 * is drawn at the camera's fixed scale (R x ortho, not focal x R / d). The
 * shading still takes the line of sight from the eye to the centre, as a
 * perspective eye sees it; with the eye kept well back (as an orthographic
 * view wants anyway) the difference does not show.
 *
 * Axes: x east, y up, z north. Screen: x right, y DOWN, in game units.
 * The look of a named planet is the game's.
 *
 * Example (from labs/game/lab_sphere3d.c):
 *     Sphere3Rings rings = sphere3_rings_default();
 *     rings.pole = st.pole;   // in the giant's own equator
 *     sphere3_draw_rings_back(r, &v, BODY_AT[i], BODY_RADIUS[i], to_light, &rings);
 *     sphere3_draw_lit(r, &v, BODY_AT[i], BODY_RADIUS[i], to_light, &st, &giant);
 *     sphere3_draw_rings_front(r, &v, BODY_AT[i], BODY_RADIUS[i], to_light, &rings);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render/renderer.h"
#include "render3d/math3d.h"
#include "render3d/orient3d.h"

/* The most steps of light, bands and ring bands a style may have. */
enum { SPHERE3_STEPS_MAX = 6, SPHERE3_BANDS_MAX = 24, SPHERE3_RING_BANDS_MAX = 8 };

/* Bigger than this on the screen (radius, screen units), a sphere is drawn
 * NEAR, in 3D: a 2D disc that size is mostly off the screen anyway. */
#define SPHERE3_DISC_MAX_SCREEN 3000.0f

/* How a sphere is seen this frame (see the top of the file). */
typedef enum Sphere3Seen {
    SPHERE3_UNSEEN = 0,   /* behind the camera, off the screen, or numbers that cannot be drawn */
    SPHERE3_DISC,         /* wholly in front: a 2D disc at 'screen', 'screen_r' across */
    SPHERE3_NEAR,         /* reaches the near plane, or too big for a disc: drawn in 3D */
    SPHERE3_INSIDE,       /* the eye is inside it (or on its surface) */
} Sphere3Seen;

/* Where a sphere is on the screen: filled by sphere3_project into the
 * caller's variable, read by the drawing functions. The screen fields are
 * set only for a DISC. */
typedef struct Sphere3Proj {
    Sphere3Seen seen;
    Vec3  centre;     /* the sphere's centre, in the world */
    float radius;     /* its radius, world units */
    float dist;       /* from the eye to the centre */
    Vec3  to_eye;     /* length 1: from the centre towards the eye */
    float horizon;    /* radius / dist: a normal n faces the eye when dot(n, to_eye) > horizon */
    Vec2  screen;     /* DISC: where the centre lands */
    float screen_r;   /* DISC: the outline's radius, screen units */
    Vec3  img_x;      /* DISC: the screen's right, square to to_eye */
    Vec3  img_y;      /* DISC: the screen's DOWN, square to both */
    float img_k;      /* DISC: 1 / sqrt(1 - horizon^2), stretches the seen cap to the outline */
} Sphere3Proj;

/* How a sphere looks: a value the caller fills (start from
 * sphere3_style_default) and passes by pointer. A game with many bodies
 * keeps one per body, or fills a local copy per body (its pole and turn). */
typedef struct Sphere3Style {
    Color night;        /* the dark side's fill (its alpha: the whole disc's opacity) */
    Color day;          /* the brightest lit step's fill */
    int   steps;        /* steps of light from the terminator to under the light, 1..SPHERE3_STEPS_MAX */
    float softness;     /* 0: a sharp terminator; up to 1: the first step reaches past it */
    Color line;         /* the outline (close by: the grid and the horizon line); alpha 0: none */
    float line_width;   /* screen units */
    int   bands;        /* lines of latitude, 0..SPHERE3_BANDS_MAX, evenly from pole to pole */
    Color band_colors[2];   /* band i has band_colors[i % 2] */
    float band_wave;    /* radians each band waves up and down (0: straight lines of latitude) */
    Color rim;          /* the atmosphere's glow round the outline */
    float atmosphere;   /* 0: no rim; 1: a thick one */
    float glow;         /* 0: bands lit by the light; 1: as bright on the night side (lava, a star) */
    Vec3  pole;         /* the north pole's direction (bands, grid, rings); zero: up (+y) */
    float turn;         /* radians the surface has turned about the pole (moves the waves and the grid) */
    float dot_below;    /* smaller than this on the screen (radius), a bright dot with a glow */
} Sphere3Style;

/* A planet's rings, in the equator round the style's pole. */
typedef struct Sphere3Rings {
    float inner, outer;   /* their edges, in sphere radii (inner > 1) */
    int   bands;          /* bands between them, of even width, 1..SPHERE3_RING_BANDS_MAX */
    float opacity[SPHERE3_RING_BANDS_MAX];   /* each band's fill (0: a gap) */
    Color fill;           /* the bands' colour, lit by the light */
    Color edge;           /* the inner and outer edges' lines */
    Color gap_line;       /* the lines between bands; alpha 0: none */
    float line_width;     /* screen units */
    Vec3  pole;           /* square to the rings (the planet's pole); zero: up (+y) */
} Sphere3Rings;

/* A grey-blue world with a soft terminator, three steps of light, a light
 * atmosphere, no bands, the pole up, a dot below 2 screen units; returned
 * by value. */
Sphere3Style sphere3_style_default(void);

/* Rings from 1.4 to 2.3 radii in five bands (two narrow gaps), the pole up. */
Sphere3Rings sphere3_rings_default(void);

/* How the sphere of 'radius' round 'centre' is seen through 'v', written
 * into '*out' (the caller's) and returned. The NEAR-PLANE RULE: a disc only
 * when all of the sphere is in front of the near plane with a margin
 * (ahead of its centre > 1.05 radius + near); one that reaches the plane,
 * or would be bigger than SPHERE3_DISC_MAX_SCREEN, is NEAR. Wholly behind
 * the camera (its centre more than a radius behind the eye), or with its
 * disc and a glow of 4 radii off the screen: UNSEEN. A disc's screen
 * radius is focal * R / sqrt(d^2 - R^2): where the lines from the eye just
 * touch the sphere, a little bigger than focal * R / d. */
Sphere3Seen sphere3_project(const View3R *v, Vec3 centre, float radius, Sphere3Proj *out);

/* Where the surface point of normal 'n' lands, for a DISC (the flat
 * picture above); '*screen' is the caller's. False if it faces away (behind
 * the horizon) or 'p' is not a disc. */
bool sphere3_surface_point(const Sphere3Proj *p, Vec3 n, Vec2 *screen);

/* A short line on the surface from normal 'n0' to 'n1' (close together),
 * 'width' screen units, lit from 'light_dir' (towards the light; 'glow' 1:
 * lit the same on the night side) and faded near the outline. Drawn only if
 * both ends face the eye, flat on a DISC, through 'v' when NEAR. For a
 * game's own patterns; 'p' from sphere3_project this frame. */
void sphere3_surface_line(Renderer *r, const View3R *v, const Sphere3Proj *p, Vec3 n0, Vec3 n1, float width,
                          Color color, Vec3 light_dir, float glow);

/* The sphere, lit from 'light_dir' (the direction from it towards the
 * light, any length; zero: lit from the eye), as 'style' says: a dot, a
 * disc (night fill, the steps of light, the bands, the rim and outline) or
 * the 3D close-up, by what sphere3_project says. Fills '*out' if it is not
 * NULL, so a game can draw its own patterns over the sphere with the same
 * projection. Nothing for UNSEEN or INSIDE. */
void sphere3_draw_lit(Renderer *r, const View3R *v, Vec3 centre, float radius, Vec3 light_dir,
                      const Sphere3Style *style, Sphere3Proj *out);

/* The half of the rings beyond the sphere's horizon plane (seen from the
 * eye; from afar, the half farther than its centre): draw it BEFORE the
 * sphere. The rings are lit on whichever face the light
 * shines on, dim when it is edge-on to them. */
void sphere3_draw_rings_back(Renderer *r, const View3R *v, Vec3 centre, float radius, Vec3 light_dir,
                             const Sphere3Rings *rings);

/* The nearer half of the rings: draw it AFTER the sphere. */
void sphere3_draw_rings_front(Renderer *r, const View3R *v, Vec3 centre, float radius, Vec3 light_dir,
                              const Sphere3Rings *rings);
