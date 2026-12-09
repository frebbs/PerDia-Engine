/* =============================================================================
 * core/neighbours.h: a NEIGHBOUR GRID on the CPU: which particles are near
 * which, found by sorting them into cells (a uniform grid in a box, or a
 * hashed grid without bounds)
 *
 * WHAT IT IS FOR. Particle methods ask one question over and over: which
 * particles lie within a distance h of this one? Smoothed particle
 * hydrodynamics sums a kernel over them for the density, the pressure and the
 * viscosity; soft spheres push apart where they overlap; a flock looks at its
 * neighbours. Asking every pair costs n * n distance tests (16 thousand
 * particles: 268 million a step). A GRID of cells of side h costs about n:
 * everything within h of a point lies in the 27 cells round the point's own
 * (its cell and the 26 that touch it), so only those are searched (in exact
 * arithmetic; in floats, everything within a hair less: THE REACH below).
 *
 * THE TWO GRIDS (NeighbourGrid):
 *   UNIFORM   dims[0] x dims[1] x dims[2] cells of side 'cell' from the corner
 *             'origin': cell (x, y, z) is slot x + nx * (y + ny * z). A point
 *             outside the box is CLAMPED into the nearest edge cell; nothing
 *             is lost (clamping moves two points no farther apart in any
 *             axis, so two within h still sit in touching cells), the edge
 *             cells only get fuller.
 *   HASHED    hash_bits > 0: cells of side 'cell' without bounds, and a TABLE
 *             of 2^hash_bits slots; cell (x, y, z) goes to slot
 *             hash(x, y, z) & (slots - 1). Two cells may share a slot (a
 *             COLLISION): a search visits the slot and keeps only the
 *             particles whose own cell is the one it is looking at, so a
 *             collision costs time, never a wrong answer, and a particle is
 *             never found twice. A table of about twice the occupied cells
 *             keeps collisions rare.
 *
 * WHICH CELL. Cell coordinate = floor((p - origin) * inverse), with 'inverse'
 * = 1 / cell rounded to a float ONCE (neighbour_grid_inverse) and the
 * subtraction and the multiply each rounded once: the GPU does exactly the
 * same (assets/shaders/engine_neighbours.glsl, 'precise'), so both put every
 * particle in the same cell, bit for bit. (One exception: a GPU may flush
 * DENORMAL floats to 0, so a point within about 1e-38 of a cell's edge, in
 * cell units, may land in the next cell there; it is still found, being in a
 * touching cell.) A hashed coordinate is held to +-2^30 (far beyond any use)
 * so it fits an int.
 *
 * THE REACH: A LITTLE UNDER THE CELL. The 27 cells hold everything within
 * the cell's side only in exact arithmetic. In floats each cell coordinate u
 * (in cells) carries an error under 3.01 * 2^-24 * |u| (one rounding each for
 * p - origin, 1 / cell and the product): two points a hair closer than the
 * cell's side may land two cells apart (cell 0.013: x = 0.208000004 is in
 * cell 15, x = 0.221000001 in cell 17, and they are 0.0129999962 apart). So
 * a search's radius must be at most neighbour_grid_reach, which keeps back
 * 8 * 2^-24 * (U + 2) of the cell, U the largest coordinate in cells: the
 * largest side of a uniform grid (points outside it are clamped), or
 * NEIGHBOUR_HASH_REACH for a hashed one, whose particles must then lie
 * within that many cells of its origin (beyond, a pair at the very edge of
 * the radius may be missed). A uniform grid of 65 cells keeps back 0.003%,
 * a hashed one 3.1%: make the cell that much larger than the radius.
 *
 * THE COUNTING SORT (neighbour_sort_cpu), the method the GPU's build follows
 * (render/gpu_neighbours.h):
 *   1. each particle's slot, and a COUNT of particles per slot;
 *   2. START = the exclusive prefix sum of the counts (core/prefix_sum.h):
 *      slot s's particles are ORDER[start[s] .. start[s + 1] - 1], and
 *      start[slots] is the number of particles;
 *   3. each particle written into its slot's next free place in ORDER.
 * Here the order inside a slot is by particle number (a stable sort); on the
 * GPU it is whatever order its atomic counters gave (the same particles).
 *
 * A SEARCH (neighbour_find_cpu) of radius r <= neighbour_grid_reach round p visits the 27
 * cells round p's cell (fewer at a uniform grid's edge) and keeps each
 * particle q with |q - p|^2 < r^2, the sum taken in floats as
 * (dx * dx + dy * dy) + dz * dz: the GPU's order too.
 *
 * THE DATA. Positions are floats, 'stride' floats from one particle to the
 * next, x, y, z first: stride 4 for vec4s, 8 for render3d/depth3d_points.h's
 * Depth3Point. The arrays of a sort (NeighbourSort) are the caller's.
 *
 * WHY IT IS HERE. It is the REFERENCE the GPU's grid is checked against
 * (render/gpu_neighbours.h, gpu_neighbours_check), and right for a few
 * thousand particles on the CPU (a host's reference set, a test).
 *
 * Pattern: plain functions on caller-owned arrays; nothing is allocated.
 *
 * Example (from tests/test_neighbours.c: every particle's neighbours by the
 * grid against every pair):
 *     const NeighbourSort sort = { count, start, order, slot_of };
 *     CHECK(neighbour_sort_cpu(&grid, positions, 4, N, &sort));
 *     const Uint32 found = neighbour_find_cpu(&grid, &sort, positions, 4, &positions[4 * i], radius, list, MAX);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>

enum {
    NEIGHBOUR_MAX_SLOTS     = 1 << 24,   /* the most cells (uniform) or table slots (hashed): 64 MiB of counts */
    NEIGHBOUR_MAX_HASH_BITS = 24,        /* so a table has at most NEIGHBOUR_MAX_SLOTS */
    NEIGHBOUR_MAX_PARTICLES = 1 << 24,   /* the most particles a sort takes (16.7 million) */
    NEIGHBOUR_MAX_SIDE      = 1 << 16,   /* the most cells along one side of a uniform grid */
};
/* How far from its origin, in cells, a hashed grid's reach holds (THE REACH above). */
#define NEIGHBOUR_HASH_REACH 65536.0
/* The most a hashed cell coordinate may be either way (2^30: an int holds it, and its neighbours). */
#define NEIGHBOUR_COORD_LIMIT 1073741824.0f

/* A grid's shape: the CPU's and the GPU's are the same thing. Zero it, set
 * 'cell' and either 'dims' (uniform) or 'hash_bits' (hashed). */
typedef struct NeighbourGrid {
    float  origin[3];   /* the corner of cell (0, 0, 0), world units */
    float  cell;        /* a cell's side: a little more than the largest search radius (neighbour_grid_reach) */
    Uint32 dims[3];     /* UNIFORM: cells along x, y and z (each 1 to NEIGHBOUR_MAX_SIDE) */
    Uint32 hash_bits;   /* 0: uniform; 1 to NEIGHBOUR_MAX_HASH_BITS: HASHED, a table of 2^hash_bits slots (dims unused) */
} NeighbourGrid;

/* A sort's arrays, all the CALLER's (sizes in Uint32s): */
typedef struct NeighbourSort {
    Uint32 *count;   /* slots: particles in each slot */
    Uint32 *start;   /* slots + 1: where each slot's particles start in 'order'; start[slots] = particles */
    Uint32 *order;   /* particles: particle numbers, slot by slot */
    Uint32 *slot;    /* particles: each particle's slot */
} NeighbourSort;

/* True if 'g' is a grid: a finite cell above 0 whose inverse is finite and
 * above 0, a finite origin, and uniform sides of 1 to NEIGHBOUR_MAX_SIDE with
 * at most NEIGHBOUR_MAX_SLOTS cells, or hash bits of 1 to NEIGHBOUR_MAX_HASH_BITS. */
bool neighbour_grid_ok(const NeighbourGrid *g);

/* The grid's slots: nx * ny * nz cells (uniform) or 2^hash_bits (hashed);
 * 0 if not neighbour_grid_ok. */
Uint32 neighbour_grid_slots(const NeighbourGrid *g);

/* The largest search radius the 27 cells are guaranteed to hold (THE REACH
 * above): cell * (1 - 2^-21 * (U + 2)); 0 if not neighbour_grid_ok. */
float neighbour_grid_reach(const NeighbourGrid *g);

/* 1 / cell rounded to a float: what a coordinate is multiplied by (the GPU
 * is given the same float). */
float neighbour_grid_inverse(const NeighbourGrid *g);

/* The cell of the point p (x, y, z) into out[3]: clamped into the box
 * (uniform) or held to +-NEIGHBOUR_COORD_LIMIT (hashed). p must be finite. */
void neighbour_cell_of(const NeighbourGrid *g, const float *p, Sint32 out[3]);

/* The hash of a cell: z, then y, then x mixed in by a 32-bit mix that
 * spreads every input bit over every output bit; the same as the GLSL's
 * nb_hash. */
Uint32 neighbour_hash(Sint32 x, Sint32 y, Sint32 z);

/* True if cell c is searched: always (hashed), or inside the box (uniform). */
bool neighbour_cell_inside(const NeighbourGrid *g, const Sint32 c[3]);

/* The slot of cell c (neighbour_cell_inside must hold): x + nx * (y + ny * z)
 * (uniform) or neighbour_hash & (slots - 1) (hashed). */
Uint32 neighbour_slot(const NeighbourGrid *g, const Sint32 c[3]);

/* The counting sort of 'n' particles (positions as above) into 'out' (see
 * THE COUNTING SORT). False, nothing written, if the grid is not
 * neighbour_grid_ok, 'positions' or an array is NULL, 'stride' is below 3 or
 * n is above NEIGHBOUR_MAX_PARTICLES. */
bool neighbour_sort_cpu(const NeighbourGrid *g, const float *positions, Uint32 stride, Uint32 n, const NeighbourSort *out);

/* The particles within 'radius' of 'p' (|q - p|^2 < radius^2; p itself too
 * if it is one of them), through a sort made by neighbour_sort_cpu of the
 * same grid and positions: returns how many there are and writes the first
 * 'max' of their numbers into 'out' (may be NULL when max is 0), in the
 * order the search met them. 0 if 'radius' is above neighbour_grid_reach
 * (the 27 cells might not hold them all) or not above 0. */
Uint32 neighbour_find_cpu(const NeighbourGrid *g, const NeighbourSort *s, const float *positions, Uint32 stride,
                          const float *p, float radius, Uint32 *out, Uint32 max);
