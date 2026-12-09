/* =============================================================================
 * render3d/depth3d_vast.h: a vast-scale view (render3d/vast3d.h) handed to
 * the lit pass
 *
 * Two small bridges between the camera of render3d/vast3d.h, which keeps its
 * places in two-level doubles, and the float lit pass (render3d/depth3d.h):
 *   vast3_scene         the scene's eye (0, 0, 0), its turn, its field of
 *                       view and its near plane (VAST3_NEAR_SHARE of the
 *                       distance to the target, in drawing units), so
 *                       everything drawn is (place - eye) / unit;
 *   vast3_points_frame  a point set (render3d/depth3d_points.h) whose
 *                       points are kept in floats in a FRAME of their own
 *                       (a middle and a length unit: a cluster's stars in
 *                       units of 1e15 m round its middle) gets the offset
 *                       and scale that put them in the view's units. The
 *                       vertex shader does offset + scale x point: the CPU
 *                       touches no point, and the buffer never changes as
 *                       the camera moves;
 *   vast3_points_chunks the same for a set split into CHUNKS, each kept round
 *                       its own middle (render3d/depth3d_points.h, CHUNKS):
 *                       one offset a chunk, worked in doubles on the CPU
 *                       each frame (16 bytes and a few multiplications a
 *                       chunk), so a galaxy is steady from any of its stars.
 *
 * NUMBERS FOR CHUNKS. A float keeps 24 bits: a place is good to about 6e-8 of
 * the length it is measured over. One frame for a galaxy 1e21 m across seen
 * from a star 2.5e20 m from its middle: a neighbour 1e16 m away is drawn
 * about 1.5e13 m out, 1.5e-3 radians: 7 pixels at 4K as measured. Chunks of
 * 1,024 neighbouring stars (a million stars, 1,000 chunks of about 1e19 m):
 * the same neighbour is out by 6e-8 of its chunk's size and of its chunk's
 * distance, 0.12 pixel with its chunk's middle 5e18 m away
 * (tests/test_vast3d.c measures both); the error goes with the chunk's size.
 *
 * THE LIT PASS'S DEPTH is already reversed with no far plane in a float
 * depth texture, so it holds at any ratio of near to far. In units of the
 * view what is looked at is near 1 and far things are distance / unit away
 * (3e15 units for a box 1e23 m off seen from 3e7 m): fine for a float, but a
 * shader of the host's own that SQUARES such a length overflows a float
 * (3e38) past about 1e19 units. The NEAR PLANE vast3_scene sets is a share
 * of the distance to the target (VAST3_NEAR_SHARE); a host that knows its
 * nearest thing (a ship beside the eye, a planet's ground below it) may
 * lower scene->near after vast3_scene to a little less than that distance,
 * in units: the reversed float depth loses nothing by it. What the host sets
 * itself: no sky box, or one beyond everything it draws, in units
 * (sky_box); no fog (fog_density 0), or fog per unit of the view; lights'
 * places and radii in units too.
 *
 * Pure: reads the view, fills what the pointer names. Nothing kept.
 *
 * Example (from labs/game/lab_vast_scale.c):
 *     const Vast3View view = vast3_camera_view(&s->cam, alpha);
 *     depth3_scene_default(&scene);
 *     vast3_scene(&view, &scene);
 *     Depth3Points stars = { .buffer = g_stars, .count = STARS, .brightness = w[LAYER_CLUSTER] };
 *     vast3_points_frame(&view, cluster_middle(), CLUSTER_UNIT, &stars);
 *     (void)depth3_points(d, &stars);
 *     // or chunked: each run of CHUNK_POINTS stars round its own middle
 *     vast3_points_chunks(&view, cluster_middle(), g_chunk_middles, CHUNKS, CHUNK_POINTS, CLUSTER_UNIT, offsets, &stars);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "render3d/depth3d_points.h"
#include "render3d/vast3d.h"

/* Sets the scene's eye (0, 0, 0), view, fov_x and near (VAST3_NEAR_SHARE: a
 * host may lower it after, above) from 'v'; nothing else of the scene changes. */
void vast3_scene(const Vast3View *v, Depth3Scene *scene);

/* Sets 'set's offset and scale so that a point at p in the frame round
 * 'middle', in units of 'unit' metres, is drawn at its place in the view:
 * offset = (middle - eye) / v->unit, scale = unit / v->unit. */
void vast3_points_frame(const Vast3View *v, Vast3Pos middle, double unit, Depth3Points *set);

/* A chunked set: 'count' chunks whose middles are 'chunk_middles' (metres,
 * from 'middle', in doubles), their points kept round them in units of
 * 'unit' metres, 'chunk_points' a chunk. Writes each chunk's offset,
 * (middle + chunk middle - eye) / v->unit worked in doubles, into 'offsets'
 * (the caller's, 'count' of them: depth3_points copies them), and sets the
 * set's chunks, chunk_count, chunk_points and scale (unit / v->unit). */
void vast3_points_chunks(const Vast3View *v, Vast3Pos middle, const DVec3 *chunk_middles, Uint32 count, Uint32 chunk_points,
                         double unit, Vec3 *offsets, Depth3Points *set);
