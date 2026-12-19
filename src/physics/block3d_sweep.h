/* =============================================================================
 * physics/block3d_sweep.h: a box moved through a block grid, and what a
 *                          body touches, stands on and is inside
 *
 * A walking body (physics/pmove3d.h) is an upright BOX that asks the world
 * one question again and again: "I move my box from here to there; how far
 * do I get before I touch something, and what do I touch?" block3_sweep
 * answers it for the solid cells of a block grid (physics/block3d.h; kinds
 * with BLOCK3_SOLID, each a whole cube), in the form the brush world gives
 * (physics/brush3d.h's traces): a FRACTION of the move made, the NORMAL of
 * the face touched, and whether the box began inside something. The fps
 * part wraps it as a Pmove3TraceFn (physics/block3d_trace.h), so the
 * engine's walking body walks in a block world unchanged.
 *
 * ---- The walk -------------------------------------------------------------------
 *
 * A box can only begin to touch a new cell at the moment one of its faces
 * crosses a wall between cells. So the sweep walks the box's LEADING faces
 * (the +x face when it moves +x ...) across the walls, in time order, the
 * way the ray walk (block3d_ray.h) walks a point. At each wall it looks at
 * the layer of cells just entered, under the box's cross-section at that
 * moment:
 *
 *          box at t1     box at t2              Moving +x, the leading
 *         +--------+    +--------+              face meets the wall
 *         |        |    |        |#####         x = k at t1, x = k + 1
 *         |   -->  |    |   -->  |#####  <- a   at t2. At each, the
 *         +--------+    +--------+#####  solid  cells of the new
 *      ...|..|..|..|....|..|..|..|#####  cell   column under the box
 *                k              k+1             (the y and z cells it
 *                                               covers then) are read.
 *
 * The first solid cell met stops the box: the move is cut back so the box
 * stays BLOCK3_SWEEP_GAP short of that face along its normal (as the brush
 * trace does, so the next move starts outside). Nothing is skipped however
 * fast it goes: every wall crossed is looked at, so no tunnelling at any
 * speed; the cost is the cells crossed (a 17 m move, 1000 m/s for a tick,
 * reads a few hundred).
 *
 * ---- Seams (why a body never catches on a floor of separate blocks) ----------
 *
 * A floor of separate cells has faces between its cells (SEAMS) that a
 * floor made of one brush does not. A box sliding along it a hair lower
 * than it should be (a rounding) would meet the side of the next cell: the
 * classic snag, a body that stops dead on flat ground. Two rules make that
 * impossible here, without leaning on any rounding being small:
 *   - EXPOSED FACES ONLY: a face of a solid cell counts only when the cell
 *     across it is not solid (read as block3_get does: 'below', 'above' and
 *     'unloaded' included). Between two floor cells there is no face to
 *     meet, so a box a hair into the floor slides on along it.
 *   - A TOUCH IS NOT INSIDE: a box in a solid cell by no more than
 *     BLOCK3_TOUCH (on some axis) is TOUCHING it, not inside it:
 *     start_solid is not set, and moving on into that face is a contact at
 *     fraction 0 with its normal, so the box is held at the face, never
 *     pushed further in.
 * The tests slide a body along floors and walls of separate cells for
 * thousands of ticks, across section and column borders: it never slows
 * and never sinks.
 *
 * EDGES AND CORNERS. When the box meets two or three walls at the same
 * moment (it moves diagonally onto a ledge's edge), a cell under the corner
 * is found by one of them (each wall's layer is read with the cross-section
 * the box has just after that moment). The normal is then the first face
 * of y, x, z touched: landing exactly on a ledge's edge stands on its top.
 *
 * ---- Inside ---------------------------------------------------------------------
 *
 * START_SOLID: the box at its start is inside a solid cell (deeper than
 * BLOCK3_TOUCH on every axis). The move is still made: a box that begins
 * inside leaves freely (faces it is already past are not met again), and
 * is stopped by the next exposed face it moves into. ALL_SOLID: it began
 * inside and ends inside too: the move is refused (fraction 0). A move
 * that does not move (start == end) asks "does the box fit here?"
 * (start_solid). A body stuck inside (a block placed on it, a teleport)
 * is helped out by block3_free_place.
 *
 * A KIND'S OWN SHAPE (a slab, stairs) is a follow-up, not built: a solid
 * cell is a whole cube. The place for it is the layer test in
 * block3d_sweep.c (layer_contact): a kind with a shape would be read as
 * its boxes there instead of the whole cube.
 *
 * ---- Numbers --------------------------------------------------------------------
 *
 * Positions are measured from the frame's origin (Block3Frame,
 * block3d_ray.h); inside, the sweep works in doubles from the start's own
 * cell, so it is exact at any distance from the world's origin: the same
 * move in a frame moved by a whole number of cells gives the same bits.
 * The floats it is given and gives back are the limit: keep bodies within
 * about 4 km of the frame's origin (a float's step there is 1/4096 m,
 * well under BLOCK3_TOUCH) and move the origin with them past that.
 * Deterministic: + - * / and floor, no maths library call whose last bit
 * differs.
 *
 * Ownership: nothing is kept; the frame is borrowed for a call.
 *
 * Example (from labs/game/lab_block_rays.c):
 *     if (block3_box_overlaps(&frame, pmove3_centre(&tuning, s->body.pos, s->body.crouched), pmove3_half(&tuning, s->body.crouched))) s->stuck++;
 *     s->stand = block3_stand(&frame, s->body.pos, tuning.half_width, s->body.eye);
 * and (from labs/game/lab_swim.c):
 *     const float liquid = block3_liquid_depth(&frame, b->pos, LIQUID_REACH);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/block3d_ray.h"

/* How far short of a face a sweep stops, metres (the brush trace's
 * BRUSH3_TRACE_EPSILON; tests/test_block3d_rays.c checks they agree). */
#define BLOCK3_SWEEP_GAP (1.0f / 256.0f)

/* A box no deeper than this in a cell (on some axis) is touching it, not inside it, metres. */
#define BLOCK3_TOUCH (1.0f / 1024.0f)

/* The longest move a sweep makes, metres along each axis: its cost is the
 * cells it crosses, so a longer one (a wild velocity, two far points) is
 * refused as if stuck (all_solid, fraction 0) rather than walked. 4096 m is
 * 245 ticks at 1000 m/s. */
#define BLOCK3_SWEEP_MAX 4096.0f

/* The farthest block3_free_place looks, metres. */
#define BLOCK3_FREE_REACH 8.0f

/* What a sweep found. */
typedef struct Block3Sweep {
    float      fraction;      /* 0 .. 1: the share of the move made (1: nothing touched) */
    Vec3       end;           /* where the box's centre stops, in the frame */
    Vec3       normal;        /* the outward normal of the face touched (zero when none) */
    bool       hit;           /* a face was touched (or all_solid) */
    bool       start_solid;   /* the box began inside a solid cell */
    bool       all_solid;     /* ... and ends inside one: the move is refused (fraction 0) */
    int        face;          /* the face touched (a Block3Face), NONE when none */
    Block3Pos  cell;          /* the cell touched (all_solid: a cell it is inside) */
    Block3Cell value;         /* that cell's value (0 when nothing was touched) */
    Uint32     visited;       /* cells looked at */
} Block3Sweep;

/* Moves a box ('half' its half size, each 0 or more) from centre 'start' to
 * centre 'end' (in the frame) through the solid cells of the frame's grid.
 * A move longer than BLOCK3_SWEEP_MAX on an axis, or not finite: refused
 * (start_solid and all_solid, fraction 0). */
Block3Sweep block3_sweep(const Block3Frame *f, Vec3 start, Vec3 end, Vec3 half);

/* Whether the box (centre, half size) is inside any solid cell (deeper than
 * BLOCK3_TOUCH on every axis): what a placed block must not do to a body. */
bool block3_box_overlaps(const Block3Frame *f, Vec3 centre, Vec3 half);

/* The solid cells the box is inside (as block3_box_overlaps), y then z
 * then x from the lowest: the first 'cap' written to 'out' (may be NULL
 * with cap 0). Returns how many there are in all. */
Uint32 block3_box_cells(const Block3Frame *f, Vec3 centre, Vec3 half, Block3Pos *out, Uint32 cap);

/* How far below the feet block3_stand looks for ground, metres. */
#define BLOCK3_STAND_PROBE 0.05f

/* What a body stands on and is in (for footsteps, swimming, a head under
 * water or in a wall). */
typedef struct Block3Stand {
    bool       on;            /* a solid cell is under the box, within BLOCK3_STAND_PROBE below the feet */
    Block3Pos  under_cell;    /* that cell: the one under the feet's middle when solid, else the nearest under the box */
    Block3Cell under;         /* its value (0 when not on) */
    Block3Pos  feet_cell;     /* the cell just above the soles (BLOCK3_STAND_PROBE up): what the feet are in */
    Block3Cell feet;
    Block3Pos  eyes_cell;     /* the cell at the eye */
    Block3Cell eyes;
    bool       feet_liquid;   /* the feet are in a BLOCK3_LIQUID kind (wading, swimming) */
    bool       eyes_liquid;   /* the eye is (under water) */
    bool       eyes_solid;    /* the eye is in a solid cell (a head in a wall) */
} Block3Stand;

/* What a body with its feet (the middle of the bottom of its box) at
 * 'feet', 'half_width' its box's half width and its eye 'eye' above the
 * feet, stands on and is in. */
Block3Stand block3_stand(const Block3Frame *f, Vec3 feet, float half_width, float eye);

/* The most block3_liquid_depth measures, metres. */
#define BLOCK3_LIQUID_REACH 64.0f

/* How deep a body with its feet at 'feet' is in a liquid: the height of
 * the liquid's surface above the feet, metres (what a walking body's
 * command takes, PmoveCmd.liquid of physics/pmove3d.h). The liquid is the
 * column of BLOCK3_LIQUID cells under the feet's middle that goes up
 * unbroken from the cell the feet are in (block3_stand's feet_cell); 0 when
 * that cell is no liquid. At most 'reach' (0 .. BLOCK3_LIQUID_REACH): give
 * a little more than the body's height, as no answer past it changes how
 * it moves. On purpose, a liquid cell counts whole (1 m), whatever its
 * level bits say: the sweep and the mesher treat cells as whole cubes. */
float block3_liquid_depth(const Block3Frame *f, Vec3 feet, float reach);

/* The nearest place within 'reach' metres on each axis (at most
 * BLOCK3_FREE_REACH) where the box (centre, half size) is in no solid cell:
 * its centre in '*out' (the box itself when it is free already; a box
 * moved out stands BLOCK3_SWEEP_GAP off the faces it was moved to). False,
 * '*out' unchanged, when there is none so near. A rescue, not a per-tick
 * question: deep in rock at the full reach it tries some 40 000 places
 * (tens of milliseconds); a body near air finds one in a few. */
bool block3_free_place(const Block3Frame *f, Vec3 centre, Vec3 half, float reach, Vec3 *out);
