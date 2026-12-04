/* =============================================================================
 * render/eyeview.h: a plane seen from inside it, edge-on: 2D projected to 1D
 *
 * An eye that lies IN a plane sees the world as a single line of light: one
 * value per direction it can look. This file computes that line and draws
 * it. It is to a 2D world what a 3D camera (render3d/view3d.h) is to space:
 * a projection one dimension down. For each column of the view a ray goes
 * out from the eye; the nearest polygon edge it meets is what the column
 * shows, and a fog dims it with distance. That dimming is how such an eye
 * tells shapes apart: the nearer parts of a shape are brighter, so a
 * triangle seen point-first darkens fast towards its edges, a pentagon more
 * slowly, a square seen face-on not at all. Uses: a raycaster's one-line
 * view, a 2D stealth game's sight lines, a sonar strip, a Flatland.
 *
 * The parts:
 *   - EyeShape: a polygon (a Poly2, physics/poly2d.h: corners as Vec2 and a
 *     count) with a brightness. The caller owns an array of them (a fixed
 *     pool; a shape with fewer than 3 corners is skipped, which is how a
 *     pool slot is left empty). Built with poly2d's builders (poly2_regular,
 *     poly2_turned, poly2_rect, poly2_triangle) on its 'poly', so a shape
 *     the eye sees is the same shape that collides.
 *   - eyeview_cast: the projection. Fills the caller's EyeColumn array.
 *   - eyeview_fog: the fog's light at a distance (also for drawing other
 *     things with the same fog, such as the rays of a top-down map).
 *   - eyeview_profile: what one shape looks like in the line, as a few
 *     numbers a bot (or a test) reads to tell one shape from another.
 *   - eyeview_draw_strip (render/eyeview_draw.c): the line drawn as a band
 *     of soft glows with a neon core, in each shape's colour.
 *
 * ANGLES AND "LEFT". Points are in the caller's plane units; an angle a is
 * the direction (cos a, sin a). With y pointing down the screen (the
 * engine's 2D games), angles turn clockwise on screen and the eye's LEFT is
 * at facing - fov/2. Column 0 looks there; the last column looks along
 * facing + fov/2. So with y down, column order is the order a player facing
 * that way sees things from left to right. (With y up the same columns run
 * right to left: draw them reversed.)
 *
 * Ownership: nothing is kept. Every function reads its arguments for the
 * length of the call and writes only what the caller hands it (the shape
 * being built, the columns, the profile), so the same inputs always give
 * the same columns, and a World that must be a pure function of its seed
 * and input may cast inside its rules. No allocation.
 *
 * Example (from labs/game/lab_eyeview.c: the shape straight ahead read by
 * its profile, as the lab's readout does):
 *     EyeColumn cols[LAB_EYEVIEW_READ_COLUMNS];
 *     const EyeViewEye eye = { s->pos, s->facing, VIEW_FOV, LAB_EYEVIEW_READ_COLUMNS };
 *     const int n = eyeview_cast(&eye, s->shapes, LAB_EYEVIEW_SHAPES, lab_eyeview_fog(s->fog), cols,
 *                                LAB_EYEVIEW_READ_COLUMNS);
 *     const int ahead = cols[n / 2].shape;
 *     EyeProfile p;
 *     s->ahead = -1;
 *     if (ahead >= 0 && cols[n / 2].brightness > 0.0f && eyeview_profile(&eye, cols, n, ahead, &p)) {
 *         s->ahead = ahead;
 *         s->sharpness = p.sharpness;
 *         s->drop = p.brightness_drop;
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "physics/poly2d.h"
#include "render/renderer.h"

/* One polygon in the plane: its corners in order (either way round), and
 * how bright it is before the fog (0 to 1, or any scale the caller likes;
 * the fog multiplies it). The profile understands convex shapes; the cast
 * itself works for any simple polygon held in the Poly2. */
typedef struct EyeShape {
    Poly2 poly;           /* the corners; poly.count under 3 = an empty slot, skipped */
    float brightness;
} EyeShape;

/* Where the eye is and how it looks. */
typedef struct EyeViewEye {
    Vec2  pos;            /* the eye's place in the plane */
    float facing;         /* the direction it looks, radians */
    float fov;            /* the field of view, radians, from its left edge to its right */
    int   columns;        /* how many columns (rays) across it */
} EyeViewEye;

/* The fog: fully bright nearer than 'clear', nothing seen beyond 'sight',
 * and the light falls in a straight line between. A NULL fog pointer means
 * clear air: every hit keeps its shape's brightness however far it is. */
typedef struct EyeViewFog {
    float clear;
    float sight;
} EyeViewFog;

/* What one column shows. */
typedef struct EyeColumn {
    float distance;       /* from the eye to the nearest hit; -1 when nothing is hit */
    int   shape;          /* the index of the shape hit in the caller's array, or -1 */
    float brightness;     /* the shape's brightness times the fog's light; 0 when nothing is hit */
} EyeColumn;

/* How one shape looks in the line (eyeview_profile). Columns first..last
 * are the shape's run (the columns that show it; others may hide parts of
 * it in between). */
typedef struct EyeProfile {
    int   first;              /* the run's leftmost column */
    int   last;               /* the run's rightmost column */
    int   nearest;            /* the column showing the shape's nearest point */
    float nearest_distance;
    float peak_brightness;    /* the brightness at 'nearest' */
    float edge_brightness;    /* the mean brightness at the run's two ends */
    float brightness_drop;    /* peak_brightness - edge_brightness: how much it darkens to its edges */
    /* How fast the shape falls away from its nearest point: depth gained
     * (along the view) per unit of width (across it), averaged over the two
     * sides. It does not depend on the shape's size or distance, only on
     * its angles: about 1.73 for a triangle seen point-first (sides 30
     * degrees off the line of sight), 1 for a square seen corner-first,
     * 0.73 for a pentagon seen corner-first, 0 for any shape seen face-on.
     * A player reads the same thing from the brightness: the fog turns
     * light into distance. */
    float sharpness;
} EyeProfile;

/* The light the fog lets through at 'distance': 1 nearer than fog->clear,
 * 0 at or beyond fog->sight, a straight line between. 1 everywhere if 'fog'
 * is NULL. A pure function: safe to call from drawing code too. */
float eyeview_fog(const EyeViewFog *fog, float distance);

/* Casts the eye's rays and fills out[0 .. n-1], n = the smaller of
 * eye->columns and out_max (returned; 0 if either is 0 or less). 'shapes'
 * is the caller's array of 'shape_count' shapes (NULL with 0 is an empty
 * world). 'fog' may be NULL. A shape beyond the fog's sight is still "hit"
 * (its distance and index kept) but gives no light. Cost: columns x the
 * shapes' corners ray-segment tests. */
int eyeview_cast(const EyeViewEye *eye, const EyeShape *shapes, int shape_count,
                 const EyeViewFog *fog, EyeColumn *out, int out_max);

/* The direction, in radians, column 'column' of 'eye' looks along (the
 * column's centre). Exposed so drawing and tests agree with the cast. */
float eyeview_column_angle(const EyeViewEye *eye, int column);

/* Reads shape 'shape' out of a cast's 'count' columns (from eyeview_cast
 * with the same 'eye'). False, with 'out' untouched, if no column shows it. */
bool eyeview_profile(const EyeViewEye *eye, const EyeColumn *cols, int count, int shape, EyeProfile *out);

/* ---- Drawing the line (render/eyeview_draw.c) ---------------------------- */

/* Where the line goes on the screen and how it looks. Filled by the game
 * (eyeview_strip_default gives the look, the place is the caller's) and
 * read during each call. Colours with alpha 0 are not drawn. */
typedef struct EyeViewStrip {
    float x0, x1;         /* the line's left and right ends, screen units */
    float cy;             /* its middle: the horizon, where the plane is */
    float half;           /* how far its soft glow reaches above and below the horizon */
    float contrast;       /* brightness raised to this power before it is drawn (1: as cast; over 1 deepens the shading) */
    float edge_fade;      /* the share of the width at each end that fades out (the edge of sight); 0 for none */
    float line_width;     /* the neon core along the horizon */
    Color color;          /* a column's colour when its shape has none of its own (see eyeview_draw_strip) */
    Color horizon;        /* a faint line the whole width, under the light */
    Color ahead;          /* small chevrons above and below the middle: straight ahead */
    float halo;           /* how strong the soft halo at each shape's nearest (brightest) point is; 0 for none */
} EyeViewStrip;

/* The look the line was lifted with, placed from 'x0' to 'x1' on the
 * horizon 'cy', its glow 'half' high each way: contrast 1, a 6% fade at
 * each end, a 3-wide core, pale blue (0.35, 0.5, 1.0) for shapes with no
 * colour, a dim blue horizon (0.25, 0.35, 0.65, 0.35), light blue
 * chevrons (0.5, 0.85, 1.0, 0.7), halos at 0.3. */
EyeViewStrip eyeview_strip_default(float x0, float x1, float cy, float half);

/* Draws 'count' columns of a cast (from eyeview_cast with 'eye') as a band
 * from strip->x0 to strip->x1: for each column a soft vertical glow,
 * brightest on the horizon and fading up and down, blended into its
 * neighbour; a neon core along the horizon; the horizon, a halo where each
 * shape is nearest, and the straight-ahead marks. Column i's colour is
 * shape_colors[shape] when the shape's index is below 'color_count', else
 * strip->color ('shape_colors' may be NULL with 0). The background (a
 * panel, a dark screen) is the caller's, drawn first. Drawing only. */
void eyeview_draw_strip(Renderer *r, const EyeViewStrip *strip, const EyeViewEye *eye, const EyeColumn *cols,
                        int count, const Color *shape_colors, int color_count);
