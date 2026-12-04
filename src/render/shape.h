/* =============================================================================
 * render/shape.h: a picture made of basic parts (lines, boxes, rings)
 *
 * How a game draws an OBJECT without art: a Shape is a short list of parts,
 * written as a table in the game's code, and shape_draw draws it anywhere,
 * at any size. A tree is a box for the trunk and three rings for the
 * leaves; a crate a box with a cross in it; a lamp a line and a ring.
 *
 *     static const ShapePart CRATE_PARTS[] = {
 *         { SHAPE_FILL, -1, -2, 1, 0, DARK   },    // from (-1, -2) to (1, 0): two wide, two tall,
 *         { SHAPE_BOX,  -1, -2, 1, 0, AMBER  },    //   standing ON its origin
 *         { SHAPE_LINE, -1, -2, 1, 0, AMBER  },
 *         { SHAPE_LINE,  1, -2, -1, 0, AMBER },
 *     };
 *     static const Shape CRATE = { CRATE_PARTS, 4 };
 *     shape_draw(r, &CRATE, pos, 28.0f, 1.0f, 3.0f);   // one unit = 28 world units
 *
 * A part's numbers are in the shape's own UNITS around its origin (0, 0),
 * +y down like the screen; shape_draw multiplies them by 'scale' and puts
 * the origin at 'pos'. By habit the origin is where the thing stands (the
 * middle of its base), so it is drawn at the ground's height.
 *
 * The tables are 'static const' data: nothing to load or free. A sprite can
 * replace a shape later (render/art.h); the shape stays as the fallback.
 *
 * Used by arena (its crates) and rooms (its items and keys). The pattern:
 * const data tables in the game, borrowed by one pure draw function; no
 * state, nothing owned.
 *
 * Example (from arena/game/world_draw.c):
 *     static const Shape CRATE_SHAPE = { CRATE_PARTS, (int)(sizeof CRATE_PARTS / sizeof CRATE_PARTS[0]) };
 *     shape_draw(r, &CRATE_SHAPE, vec2(k->pos.x, k->pos.y + k->half.y), k->half.x, 1.0f,
 *                tune.vector_line_width * 0.8f);
 * ============================================================================= */
#pragma once

#include "core/math.h"
#include "render/renderer.h"

/* What one part draws, and so what its four numbers mean. */
typedef enum ShapeKind {
    SHAPE_LINE,       /* a neon line from (x0, y0) to (x1, y1) */
    SHAPE_BOX,        /* the outline of the rectangle with corners (x0, y0) and (x1, y1) */
    SHAPE_FILL,       /* the same rectangle, filled (no glow: use a dark colour under an outline) */
    SHAPE_RING,       /* a circle's outline: centre (x0, y0), radius x1 (y1 is not used) */
    SHAPE_TRIANGLE,   /* an outline: its base from (x0, y0) to (x1, y0), its tip at the middle of the base's x and y1 */
} ShapeKind;

/* One part of a shape, in the shape's own units (+y down). */
typedef struct ShapePart {
    ShapeKind kind;
    float     x0, y0, x1, y1;   /* what they mean depends on 'kind' (above) */
    Color     color;
} ShapePart;

/* A shape: a pointer to its table of parts and how many there are. An
 * array name used as a value turns into a pointer to its first element, so
 * '{ CRATE_PARTS, 4 }' works; sizeof the table / sizeof one part counts it. */
typedef struct Shape {
    const ShapePart *parts;   /* BORROWED: a static table in the game's code */
    int              count;
} Shape;

/* 'r' and 'shape' are borrowed for the call ('shape' only read); the
 * parts are drawn in table order, so later parts are on top.
 * Draws the shape with its origin at 'pos', one of its units being 'scale'
 * game units. 'brightness' multiplies every colour (1 = as written; below 1
 * dims it, above 1 makes it glow more). 'line_width' is in game units. */
void shape_draw(Renderer *r, const Shape *shape, Vec2 pos, float scale, float brightness, float line_width);
