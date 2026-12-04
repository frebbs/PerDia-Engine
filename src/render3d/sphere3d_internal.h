/* =============================================================================
 * render3d/sphere3d_internal.h: what the two sphere3d files share (private)
 *
 * The lit sphere is drawn by two files, each under the size limit:
 * sphere3d.c (the projection, the 2D disc, the bands, the rings) and
 * sphere3d_near.c (the close-up in 3D). Only those two include this header;
 * a game uses render3d/sphere3d.h.
 *
 * Everything here is a small value made for one drawing and thrown away:
 * nothing is kept between frames, nothing is allocated.
 * ============================================================================= */
#pragma once

#include "render3d/sphere3d.h"

/* The axes of a sphere this frame, all length 1 and at right angles:
 * 'axis' its pole; 'e0', 'e1' two directions in its equator that do not
 * turn (its rings); 's0', 's1' the same two turned by the style's 'turn'
 * (its bands' waves and its grid). */
typedef struct Sphere3Frame {
    Vec3 axis;
    Vec3 e0, e1;
    Vec3 s0, s1;
} Sphere3Frame;

/* The frame round 'pole' (zero: up), turned 'turn' radians. */
Sphere3Frame sphere3_frame(Vec3 pole, float turn);

/* The surface normal at latitude 'lat' and longitude 'lon' (radians), in
 * the TURNING frame. */
Vec3 sphere3_frame_point(const Sphere3Frame *f, float lat, float lon);

/* The style's bands (sphere3d.c), on a disc or close by. */
void sphere3_draw_bands(Renderer *r, const View3R *v, const Sphere3Proj *p, const Sphere3Frame *f, Vec3 light,
                        const Sphere3Style *style);

/* The close-up (sphere3d_near.c): the ground up to the horizon, the bands,
 * a grid of latitude and longitude, the horizon line. 'light' has length 1. */
void sphere3_draw_near(Renderer *r, const View3R *v, const Sphere3Proj *p, const Sphere3Frame *f, Vec3 light,
                       const Sphere3Style *style);
