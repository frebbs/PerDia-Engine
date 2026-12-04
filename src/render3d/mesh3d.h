/* =============================================================================
 * render3d/mesh3d.h: 3D vector shapes
 *
 * The 3D cousin of the engine's render/shape.h: a small solid described as
 * DATA, in its own units with its origin where it stands on the ground
 * (y up). It has
 *   - POINTS: its corners;
 *   - LINES: thin parts (a trunk, an aerial), drawn first, under the rest;
 *   - FACES: triangles, each filled and with chosen edges outlined in neon.
 * Faces are drawn far to near (within the shape) and are opaque, so the
 * outlines on its far side are hidden by its near faces.
 *
 * Colours come from a PALETTE the caller passes, by slot number, so one
 * shape can be drawn in several colour schemes (a healthy tree and a
 * blighted one). A face's fill can be lit by its slope to a light.
 *
 * The shape's tables are 'static const' data in the caller's code: the
 * Mesh3 only points at them (it borrows them; nothing is copied or freed).
 *
 * Turned about the vertical only (a yaw): for things that stand upright,
 * such as trees and buildings; orbit/ draws the same data turned any way
 * (render3d/mesh3d_oriented.h). Drawing is a pure call: nothing is kept,
 * every pointer is only read during it.
 *
 * Example (from tests/test_render3d.c):
 *     const Vec3 light = vec3(0.0f, 0.6f, 0.8f);
 *     const Mesh3Style style = { .palette = palette, .line_width = 2.0f, .line_ref_depth = 20.0f,
 *                                .brightness = 0.9f, .light = &light, .ambient = 0.3f };
 *     mesh3_draw(r, &v, &mesh, vec3(0.5f, 0.0f, 0.0f), 1.5f, 0.4f, &style);   // at x 0.5, size 1.5, yaw 0.4
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>
#include "render/renderer.h"
#include "render3d/view3d.h"

/* The most points and faces drawn of one mesh: the drawing functions keep
 * a point's screen place and a face's depth in arrays of this size on the
 * stack. Points and faces past these are left out, and so are lines and
 * faces that name a point left out; mesh3_cut counts them (a test of the
 * game's shapes checks it is 0). */
enum { MESH3_MAX_POINTS = 48, MESH3_MAX_FACES = 48 };

/* Edge flags of a face: which of its three edges get an outline. */
enum { MESH3_EDGE_AB = 1, MESH3_EDGE_BC = 2, MESH3_EDGE_CA = 4, MESH3_EDGES_ALL = 7 };

/* A thin line between two points, drawn before (under) the faces. */
typedef struct Mesh3Line {
    Uint8 a, b;        /* point numbers */
    Uint8 color;       /* palette slot */
} Mesh3Line;

/* A filled triangle with some of its edges outlined. */
typedef struct Mesh3Face {
    Uint8 a, b, c;     /* point numbers */
    Uint8 fill;        /* palette slot of the fill */
    Uint8 line;        /* palette slot of the outlines */
    Uint8 edges;       /* MESH3_EDGE_* flags: which edges are outlined */
} Mesh3Face;

/* A shape: three tables and their lengths. The pointers are BORROWED: they
 * usually point at 'static const' arrays, which live as long as the
 * program, so a Mesh3 can be copied freely. */
typedef struct Mesh3 {
    const Vec3      *points;
    int              point_count;
    const Mesh3Line *lines;
    int              line_count;
    const Mesh3Face *faces;
    int              face_count;
} Mesh3;

/* How a mesh is drawn this time (mesh3_style_default to start from). */
typedef struct Mesh3Style {
    const Color *palette;     /* the colours, by slot (BORROWED, usually a static const array); NULL: nothing is drawn */
    float        line_width;  /* outline width on the screen, units, at 'line_ref_depth' */
    float        line_ref_depth;   /* the depth at which lines have that width; 0: always that width */
    float        brightness;  /* times every colour (fog, flashing...) */
    const Vec3  *light;       /* the direction light comes FROM (length 1), or NULL: fills unlit */
    float        ambient;     /* 0..1: the share of a fill's colour that faces away from the light keep */
} Mesh3Style;

/* The look the example games' meshes share (orbit's game/ship.c and
 * backdrop.c), returned by value: lines 2
 * units wide at any depth (line_ref_depth 0), brightness 1, lit from the
 * engine's light (up, a little to the east and south: a static const Vec3
 * inside the engine, so the pointer is good for the whole run) with 0.4 of
 * the colour kept on the dark side. The palette is NULL: a mesh's colours
 * are its own, so set it (with no palette nothing is drawn):
 *     Mesh3Style style = mesh3_style_default();
 *     style.palette = DRONE_PALETTE;
 *     style.brightness = scene_fog(view3_depth(v, pos)); */
Mesh3Style mesh3_style_default(void);

/* Draws 'mesh' standing at 'pos', 'scale' times its own size, turned 'yaw'
 * radians (the same sense as the camera's: a quarter turn faces east). If
 * any point is nearer than the near plane, or the style has no palette,
 * the mesh is not drawn. */
void mesh3_draw(Renderer *r, const View3 *v, const Mesh3 *mesh, Vec3 pos, float scale, float yaw, const Mesh3Style *style);

/* How many of 'mesh''s parts every drawing of it leaves out (mesh3_draw,
 * mesh3_draw_oriented, the clipped draws of render3d/clip3d.h): the points
 * past MESH3_MAX_POINTS, the faces past MESH3_MAX_FACES, and the lines and
 * (drawn) faces naming a point that is left out or not in the mesh. 0: it is
 * drawn whole. Pure: 'mesh' is only read. */
int mesh3_cut(const Mesh3 *mesh);
