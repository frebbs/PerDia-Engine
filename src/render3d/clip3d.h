/* =============================================================================
 * render3d/clip3d.h: cutting lines and triangles at the camera's near plane
 *
 * view3_project (view3d.h) refuses a point nearer than the NEAR PLANE (the
 * upright sheet 'near' units ahead of the eye): such a point has no sensible
 * place on the screen, since dividing by a tiny or negative "ahead" throws
 * it far away or mirrors it. A caller that then drops the whole line or
 * triangle leaves a hole wherever a long wall or floor reaches past the
 * camera, which is what a first-person view shows all the time.
 *
 * CLIPPING keeps the part that is in front instead. A line that crosses the
 * near plane is shortened to end ON the plane. A triangle is cut along it:
 *   - no corner behind: the triangle as it was (3 corners);
 *   - one corner behind: that corner is cut off, leaving a four-sided
 *     piece (4 corners, drawn as two triangles);
 *   - two corners behind: only the tip in front is left (3 corners);
 *   - all three behind: nothing (0 corners).
 * Whatever belongs to a corner (here: its texture coordinates) is blended
 * the same way along the cut edge, so a picture stays where it was.
 *
 * Everything here is opt-in and beside the older functions: view3_project
 * and mesh3_draw behave exactly as before.
 *
 * Ownership: nothing is kept between calls and nothing is allocated. The
 * results are written into variables or small arrays the CALLER owns and
 * passes by pointer; the View3 is only read (hence 'const View3 *').
 *
 * Axes: x east, y up, z north. Screen: x right, y DOWN, in game units.
 *
 * Used by orbit/ (the station's walls and lights, drawn through its
 * rolling camera with view3r_line). Pure functions of their arguments: no
 * state.
 *
 * Example (from orbit/game/scene_draw.c, then a sketch):
 *     for (int e = 0; e < 4; e++) view3r_line(r, v, c[e], c[(e + 1) % 4], wdt, color_scale(HUB_LINE, fog * 0.8f));
 *     // a triangle cut by hand:
 *     Clip3Vertex out[CLIP3_MAX_VERTICES];
 *     const int n = view3_clip_triangle(&view, corners, uvs, out);   // 0, 3 or 4
 *     for (int k = 0; k < n; k++) screen[k] = view3_project_camera(&view, out[k].at);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render/renderer.h"
#include "render/texture.h"
#include "render3d/math3d.h"
#include "render3d/mesh3d.h"
#include "render3d/orient3d.h"
#include "render3d/view3d.h"

/* The most corners a clipped triangle can have (one corner cut off). */
enum { CLIP3_MAX_VERTICES = 4 };

/* A corner of a clipped triangle: where it is, described from the camera
 * (right, up, ahead: view3d.h), and its texture coordinates. */
typedef struct Clip3Vertex {
    View3Point at;
    Vec2       uv;
} Clip3Vertex;

/* Where a point already described from the camera lands on the screen: the
 * second half of view3_project. 'c.ahead' must be at least the near plane's
 * distance (true of everything the clipping functions below return). */
Vec2 view3_project_camera(const View3 *v, View3Point c);

/* Clips the world segment a-b to the near plane of 'v'. False if all of it
 * is behind the plane: then the outputs are not set. Otherwise true, and
 * '*out_a' and '*out_b' are its two ends described from the camera, in the
 * same order; an end that was behind now lies exactly on the plane (its
 * 'ahead' equals v->near), an end that was in front is unchanged. The
 * outputs are the caller's own variables, passed by address. */
bool view3_clip_segment(const View3 *v, Vec3 a, Vec3 b, View3Point *out_a, View3Point *out_b);

/* The same, for a caller that wants WORLD points back: '*a' and '*b' are
 * read, and an end behind the plane is moved along the segment onto it (to
 * within rounding). False, and both left alone, if all of it is behind. */
bool view3_clip_segment_world(const View3 *v, Vec3 *a, Vec3 *b);

/* Clips a world triangle to the near plane. 'corners' points at its 3
 * corners and 'uvs' at their 3 texture coordinates ('uvs' may be NULL: the
 * output's are then zero); both arrays are only read. Writes the clipped
 * shape's corners into 'out', an array of CLIP3_MAX_VERTICES the caller
 * owns, going round in the same sense as the input, and returns how many:
 * 0 (nothing in front), 3 or 4. Four corners are drawn as the two triangles
 * out[0] out[1] out[2] and out[0] out[2] out[3]. A corner made by the cut
 * has 'ahead' equal to v->near and texture coordinates blended between the
 * two corners of the edge it is on. */
int view3_clip_triangle(const View3 *v, const Vec3 corners[3], const Vec2 uvs[3], Clip3Vertex out[CLIP3_MAX_VERTICES]);

/* Clips, projects and draws a line in the world (renderer_line), 'thickness'
 * screen units wide. Returns whether anything was drawn. */
bool view3_line(Renderer *r, const View3 *v, Vec3 a, Vec3 b, float thickness, Color color);

/* Clips, projects and draws a flat-coloured triangle in the world
 * (renderer_triangle, once or twice). Returns whether anything was drawn. */
bool view3_triangle(Renderer *r, const View3 *v, Vec3 a, Vec3 b, Vec3 c, Color color);

/* Clips, projects and draws a textured triangle in the world
 * (renderer_textured_triangle, once or twice): the part of 'tex' between
 * the texture coordinates ta, tb, tc, times 'tint'. Returns whether
 * anything was drawn: false too if 'tex' is NULL or not loaded. The
 * texture is BORROWED for the call. Deprecated for 3D games (engine 0.32):
 * draw vector shapes and meshes; a better 3D picture path may come later. */
bool view3_textured_triangle(Renderer *r, const View3 *v, const Texture *tex, Vec3 a, Vec3 b, Vec3 c,
                             Vec2 ta, Vec2 tb, Vec2 tc, Color tint);

/* mesh3_draw (mesh3d.h) with clipping, same parameters. When every point of
 * the mesh is in front of the near plane it draws exactly what mesh3_draw
 * draws. Otherwise, where mesh3_draw draws nothing, this draws the part in
 * front: each line and outline shortened, each face cut, in the same order
 * and colours. Nothing if the whole mesh is behind. */
void mesh3_draw_clipped(Renderer *r, const View3 *v, const Mesh3 *mesh, Vec3 pos, float scale, float yaw, const Mesh3Style *style);

/* ---- Through a camera that can roll (engine 0.16) -------------------------
 * The same cuts made through a View3R (render3d/orient3d.h): points are
 * described from the rolled camera (view3r_from_camera), so the near plane
 * is still "ahead == near", and a point on the plane is put on the screen
 * with view3_project_camera(&v->base, ...). Everything else is as above. A
 * game that rolls its camera and flies into big things (a station, a
 * tunnel) draws their walls with these. */

/* view3_clip_segment through a rolling camera. */
bool view3r_clip_segment(const View3R *v, Vec3 a, Vec3 b, View3Point *out_a, View3Point *out_b);

/* view3_clip_triangle through a rolling camera. */
int view3r_clip_triangle(const View3R *v, const Vec3 corners[3], const Vec2 uvs[3], Clip3Vertex out[CLIP3_MAX_VERTICES]);

/* view3_line and view3_triangle through a rolling camera. */
bool view3r_line(Renderer *r, const View3R *v, Vec3 a, Vec3 b, float thickness, Color color);
bool view3r_triangle(Renderer *r, const View3R *v, Vec3 a, Vec3 b, Vec3 c, Color color);
