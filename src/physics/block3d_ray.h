/* =============================================================================
 * physics/block3d_ray.h: a ray walked through a block grid, cell by cell
 *
 * What is the player looking at? Where does a shot strike? Which cell does
 * a placed block go into? Each is a RAY: from a point, along a direction,
 * up to a length, through the cells of physics/block3d.h, stopping at the
 * first cell a FILTER accepts (solid by default). The answer is that cell,
 * the face it was entered by, the exact point and distance, and the empty
 * cell in front of that face (where a placed block goes).
 *
 * ---- The walk (Amanatides and Woo, 1987) --------------------------------------
 *
 * A ray crosses the grid's cells one after another. In a picture seen from
 * above (x across, z up the page), a ray from S leaving to the upper right:
 *
 *        +-----+-----+-----+
 *        |     |     |  E  |    S starts in cell A. Along x the ray meets
 *        |     |   / |     |    the walls between columns of cells at the
 *        +-----+--/--+-----+    times tx1, tx2 ...; along z the walls
 *        |     | /C  |     |    between rows at tz1, tz2 ... Each step
 *        |     |/    |     |    takes the SOONER of the next x wall and the
 *        +-----/-----+-----+    next z wall and moves one cell that way:
 *        |   S/| B   |     |    A, then B (an x wall came first), then C
 *        |  A  |     |     |    (a z wall), and so on. Every cell the ray
 *        +-----+-----+-----+    passes through is visited once, in order.
 *
 * The times are not added up step by step (the textbook way, whose
 * rounding drifts over a long ray). Each is worked out afresh from the
 * whole number of walls crossed so far: the k-th wall along x is met at
 *     t = (k - fx) / ux          (ux > 0, fx the start's place in its cell)
 * one division, rounded once. Only the start's place INSIDE its cell (0 to
 * 1) and the direction are floating point; the cells are whole numbers. So
 * the walk is exactly as good at a cell two thousand million metres from
 * the origin as at the origin: the same ray moved by a whole number of
 * cells gives the same steps, the same times, the same bits.
 *
 * EDGES AND CORNERS. When the ray meets an x wall and a z wall at exactly
 * the same time (it passes through the corner where four cells meet), it
 * steps BOTH ways at once: the two cells beside the corner are only touched
 * at one point, not passed through, and are not visited. Along a wall (a
 * ray exactly on the plane between two layers of cells), it walks in the
 * layer it would enter if it leaned the way it is going: on a plane x = k,
 * cells with x >= k for a ray going +x or along the plane, x < k going -x.
 * Put exactly: a point on a wall belongs to the cell the ray is in just
 * after it, so the cells visited are those the ray passes through for a
 * time longer than an instant, from t = 0 up to (not including) its length.
 *
 * THE FACE. The face a cell is entered by is the wall the last step
 * crossed: stepping +x enters through the cell's -x face, whose outward
 * normal is -x. A step through an edge or a corner crossed two or three
 * walls at once; the face is then the first of those (in the order y, x, z)
 * whose cell in front is not accepted, so 'before' is a place the filter
 * does not stop at (y first: a ray striking a ledge's corner from above
 * names its top). Only when every cell in front of those faces is accepted
 * (a ray slipping exactly through the corner between three solid cells) is
 * 'before' accepted too: a caller placing a block checks it is empty.
 *
 * A ray that starts inside an accepted cell hits it at distance 0 with no
 * face (face -1, inside true). A ray of length 0 looks at its start cell
 * only. A direction of length 0 is a ray of length 0.
 *
 * ---- Where floats are measured from (a FRAME) ----------------------------------
 *
 * The engine's positions are floats (Vec3), which a few kilometres from
 * their zero can no longer tell a millimetre. A Block3Frame names the cell
 * whose low corner is the floats' zero (its 'origin'); a game far out in
 * its world moves the origin with the player (a whole number of cells),
 * and the floats stay small. Everything here and in block3d_sweep.h takes
 * positions measured from the frame's origin, and gives cells as whole
 * world positions.
 *
 * RANGE: a ray is exact for any start in the frame and any cells the grid
 * can name (Sint32: about two thousand million cells each way); it stops
 * (no hit) at the edge of that range. Its length is clamped to
 * BLOCK3_RAY_MAX metres.
 *
 * ---- Speed ----------------------------------------------------------------------
 *
 * A cell costs a few comparisons and, in a section of one value (sky, deep
 * rock), no page read; a column's slot is looked up once when the walk
 * enters it. The ray counts its cells (Block3Ray.visited).
 *
 * Deterministic: + - * / and one square root (of the direction's length),
 * each rounded once by IEEE rules; no maths library call whose last bit
 * differs between machines.
 *
 * Ownership: nothing is kept. The frame, the grid, the kinds table and a
 * filter's kind mask are borrowed for the length of a call.
 *
 * Example (from labs/game/lab_block_rays.c):
 *     const Block3Frame frame = lab_frame(s);
 *     s->look = block3_ray(&frame, eye, look_dir(s->body.yaw, s->body.pitch), REACH, NULL);
 *     if (block3_set(g, s->look.cell.x, s->look.cell.y, s->look.cell.z, 0)) s->dug++;
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/block3d.h"
#include "physics/block3d_kinds.h"
#include "render3d/math3d.h"

/* The longest ray, metres: longer ones are clamped. */
#define BLOCK3_RAY_MAX 65536.0f

/* The faces of a cell, in block3_neighbours' order (-x +x -y +y -z +z). */
typedef enum Block3Face {
    BLOCK3_FACE_NONE = -1,
    BLOCK3_FACE_WEST = 0,    /* -x */
    BLOCK3_FACE_EAST = 1,    /* +x */
    BLOCK3_FACE_DOWN = 2,    /* -y: the bottom */
    BLOCK3_FACE_UP = 3,      /* +y: the top */
    BLOCK3_FACE_SOUTH = 4,   /* -z */
    BLOCK3_FACE_NORTH = 5,   /* +z */
} Block3Face;

/* A block grid as rays and bodies see it: the grid, its kinds table, and the
 * cell the floats are measured from. Small: build it where it is needed. */
typedef struct Block3Frame {
    const Block3Grid *grid;
    const Block3Kind *kinds;     /* the game's table (physics/block3d_kinds.h) */
    Uint32            kind_count;
    Block3Pos         origin;    /* the cell whose low corner is the floats' (0, 0, 0) */
} Block3Frame;

/* Which cells a ray stops at (Block3Filter.mode). */
typedef enum Block3Stop {
    BLOCK3_STOP_SOLID = 0,     /* kinds with BLOCK3_SOLID (the default) */
    BLOCK3_STOP_NOT_AIR = 1,   /* any cell but air (value 0): water and flowers too */
    BLOCK3_STOP_FLAGS = 2,     /* kinds with any of 'flags' (BLOCK3_LIQUID: the water's surface) */
    BLOCK3_STOP_KINDS = 3,     /* kinds whose bit is set in 'kinds' */
} Block3Stop;

/* A ray's filter. Zero (or a NULL pointer) stops at solid cells. */
typedef struct Block3Filter {
    Uint32        mode;    /* a Block3Stop */
    Uint32        flags;   /* BLOCK3_STOP_FLAGS: the kind flags any of which stops it */
    const Uint32 *kinds;   /* BLOCK3_STOP_KINDS: a bit per kind, kind k at kinds[k / 32] bit k % 32
                            * (BLOCK3_MAX_KINDS / 32 words; borrowed for the call) */
} Block3Filter;

/* What a ray found. */
typedef struct Block3Ray {
    bool       hit;        /* a cell was accepted within the length */
    bool       inside;     /* ... the start's own cell (distance 0, face NONE) */
    Block3Cell value;      /* the accepted cell's value (0 when no hit) */
    Block3Pos  cell;       /* the accepted cell (no hit: the last cell walked) */
    Block3Pos  before;     /* the cell in front of 'face': where a placed block goes (inside: 'cell'; see EDGES AND CORNERS) */
    int        face;       /* a Block3Face: the face it was entered by; NONE when inside or no hit */
    Vec3       normal;     /* that face's outward normal (zero when NONE) */
    float      distance;   /* metres from the start to the point (no hit: the length) */
    Vec3       point;      /* where the ray meets the cell (no hit: its end), in the frame; on
                            * the face's own plane exactly */
    Uint32     visited;    /* cells looked at */
} Block3Ray;

/* Walks a ray from 'from' (in the frame) along 'dir' (any length but 0) for
 * 'length' metres, through the frame's grid. 'filter' NULL: solid cells.
 * A NaN or infinite input gives no hit and no cells. */
Block3Ray block3_ray(const Block3Frame *f, Vec3 from, Vec3 dir, float length, const Block3Filter *filter);

/* Whether 'filter' (NULL: solid) accepts 'cell', by the frame's kinds. */
bool block3_filter_accepts(const Block3Frame *f, const Block3Filter *filter, Block3Cell cell);

/* The outward normal of a face (zero for NONE or out of range). */
Vec3 block3_face_normal(int face);

/* The cell across 'face' from 'cell' (itself for NONE). */
Block3Pos block3_face_step(Block3Pos cell, int face);
