/* =============================================================================
 * render3d/block3d_mesh.h: a section of a block grid made into quads (the
 *                          MESHER), packed eight bytes a vertex
 *
 * WHAT IT DOES. A section of physics/block3d.h is 16 x 16 x 16 cells. Drawn
 * one cube a cell it would be 6 x 4096 squares, almost all of them hidden
 * (inside rock, or pressed against the next cube). The mesher reads the
 * section WITH ITS BORDER (the 18 x 18 x 18 cells of block3_near_padded: the
 * section and the one-cell skin of its 26 neighbours) and makes only what can
 * be seen, as QUADS (four corners, two triangles), in three runs:
 *     OPAQUE  rock, dirt, lamps: drawn with the lit pass's opaque surfaces;
 *     CUTOUT  leaves, gratings, plants: opaque but with holes cut in them
 *             (render3d/depth3d_blocks.h cuts them per pixel);
 *     CLEAR   water, glass: seen through, drawn blended after the opaque.
 *
 * WHICH FACES ARE MADE (each cell's six faces, -x +x -y +y -z +z):
 *   - an OPAQUE cell's face is made unless the cell across it is opaque;
 *   - a CUTOUT cell that is SOLID is a cube with holes (leaves, a grating):
 *     its face is made unless the cell across is opaque (two leaves side by
 *     side both show the face between them: through the holes of one the
 *     other is seen);
 *   - a CUTOUT cell that is NOT solid is a PLANT: two quads crossed along the
 *     cell's diagonals, each made twice (one for each side), whatever is
 *     round it, unless all six neighbours are opaque;
 *   - a CLEAR cell's face is made unless the cell across is opaque or the
 *     same clear kind (a lake is its surface and its sides, not a quad
 *     between every two cells of water); two different clear kinds side by
 *     side both show the face between them;
 *   - a LIQUID whose state is a LEVEL (block3d_kinds.h, BLOCK3_STATE_LEVEL)
 *     and whose cell above is not the same kind has its top LOWERED:
 *     (14 - 2 x level) / 16 of a metre (at least 2 / 16), so a lake's surface
 *     sits a little under the bank and a thin film is thin. Its top is made
 *     even under an opaque cell (the gap would show).
 *
 * A PLANT is not corner shaded: its corners' ao says instead where on the
 * quad each is, 3 at its foot and 2 at its top (the shader reads the height
 * up the quad from it, exactly 0 to 1 across the quad).
 *
 * CORNER SHADING (ambient occlusion). Each corner of a face is darkened by the
 * opaque cells round it in the layer just outside the face: the two beside
 * the corner (SIDE1, SIDE2) and the one across it (CORNER):
 *     ao = 0 when both sides are opaque (a corner in a crease), else
 *     ao = 3 - (side1 + side2 + corner)            (3: none, 0: darkest)
 *
 *         +-------+-------+          The face of cell c looks up (out of the
 *         | side2 |corner |          page); its corner '*' is shaded by the
 *         +-------*-------+          three cells round '*' in the layer
 *         |  c's  | side1 |          above c.
 *         | face  |       |
 *         +-------+-------+
 *
 * A quad is two triangles; colours are blended across each triangle, so a
 * square with one dark corner split along the diagonal THROUGH that corner
 * shows a dark streak along it, split along the OTHER diagonal a soft round
 * shade. So each quad is split along the diagonal joining its two corners of
 * larger sum (ao[0] + ao[2] against ao[1] + ao[3]): the well-known seam of
 * corner shading is avoided. (The corners are emitted turned by one place
 * for the other diagonal: the index pattern is always 0 1 2, 0 2 3.)
 *
 * LIGHT. Each corner also carries two lights 0 to 15 from the grid's light
 * (physics/blocklight3d.h): SKY (how open to the sky the place is) and BLOCK
 * (light from glowing cells), the average over the up to four cells outside
 * the corner that are not opaque (smooth lighting; with none open, the cell's
 * own). Given no light (Block3MeshInput.light NULL: a game that uses the grid
 * without blocklight3d) the sky is 15 everywhere and the block light is the
 * face's own kind's 'light'.
 *
 * FACES MERGED (greedy meshing). The faces of one direction in one layer of
 * the section are a 16 x 16 picture; equal neighbours in it become one
 * rectangle. Row by row, the first face not yet used grows to the right
 * while the next face is equal, then downwards while the whole row under it
 * is equal:
 *
 *     A A A B        the first A grows right to 3 wide, then down two rows
 *     A A A B        (the third row's A A A matches too): one quad of 3 x 3;
 *     A A A C        each B and C is made the same way.
 *     D D A C
 *
 * EQUAL means the same kind, state and lowered height, and the same shading
 * and light at all four corners; and a face whose four corners differ from
 * each other is never merged (a merged quad blends its corners across its
 * whole width, where four separate squares would each blend their own): so
 * merging changes no pixel, only the count of triangles. A kind's LOOK A
 * FACE (its top, sides and bottom: block3d_kinds.h, block3_face_group) needs
 * nothing more: it follows from the kind, the state and the face's direction,
 * which every face of a merged quad shares, and the lit pass picks it on the
 * GPU from the face each corner carries.
 *
 * THE VERTEX (Block3MeshVertex, 8 bytes, two words; positions in sixteenths
 * of a metre, 0 to 256 across the section, small numbers: the section's
 * place is given per draw):
 *     a: bits 0-8 x, 9-17 y, 18-26 z, 27-29 the face (0-5 the six cube faces
 *        -x +x -y +y -z +z, 6 and 7 the two planes of a plant), 30-31 ao
 *     b: bits 0-11 the kind, 12-15 the state, 16-19 sky light, 20-23 block
 *        light, 24-31 a picture's variant (B11's picture packs: 0 now)
 *
 * LIMITS. A cell makes at most six quads, so a section at most
 * BLOCK3_MESH_MAX_QUADS (24576: a section of leaves of two kinds in a
 * checkerboard, nothing merged) and the caller's buffer of
 * BLOCK3_MESH_MAX_VERTICES always holds the result: there is no refusal.
 *
 * SAME INPUT, SAME BYTES: integer sums only, a fixed order (opaque, cutout,
 * clear; directions -x +x -y +y -z +z; layers, rows, columns; plants after
 * the cubes in cell order), so a section meshes to the same bytes on every
 * thread, every run and every machine.
 *
 * Threads: a pure function of its input; safe on any job thread (each with
 * its own output and scratch). Ownership: everything is the caller's.
 *
 * Example (from render3d/depth3d_blocks.c, a meshing job):
 *     const Block3MeshInput in = { .cells = j->cells, .kinds = p->kinds, .kind_count = p->kind_count, .flags = p->mesh_flags };
 *     j->counts = block3_mesh_section(&in, out, &p->scratch[w]);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/block3d.h"
#include "physics/block3d_kinds.h"

/* The three runs of a section's quads, in this order in the output. */
typedef enum Block3MeshOutput {
    BLOCK3_MESH_OPAQUE = 0,
    BLOCK3_MESH_CUTOUT = 1,
    BLOCK3_MESH_CLEAR = 2,
    BLOCK3_MESH_OUTPUTS = 3,
} Block3MeshOutput;

/* The limits. */
enum {
    BLOCK3_MESH_MAX_QUADS = 6 * BLOCK3_SECTION_CELLS,      /* 24576: six a cell */
    BLOCK3_MESH_MAX_VERTICES = 4 * BLOCK3_MESH_MAX_QUADS,  /* 98304: 768 KB of vertices */
    BLOCK3_MESH_UNIT = 16,                                 /* positions in sixteenths of a metre */
    BLOCK3_MESH_FACE_PLANT_A = 6,                          /* a plant's plane from (0, 0) to (1, 1) in x, z */
    BLOCK3_MESH_FACE_PLANT_B = 7,                          /* ... and from (1, 0) to (0, 1) */
};

/* What the mesher may leave out, to compare (the lab's keys). */
enum {
    BLOCK3_MESH_NO_MERGE = 1u << 0,   /* every face its own quad */
    BLOCK3_MESH_NO_SHADE = 1u << 1,   /* no corner shading: every ao 3 */
};

/* One corner of a quad, packed (see the header: words a and b). */
typedef struct Block3MeshVertex {
    Uint32 a, b;
} Block3MeshVertex;

/* A vertex's fields, unpacked (block3_mesh_unpack; the tests and the CPU's readers). */
typedef struct Block3MeshCorner {
    Uint32 x, y, z;      /* sixteenths of a metre from the section's low corner, 0..256 */
    Uint32 face;         /* 0..5 the cube's faces (-x +x -y +y -z +z), 6 and 7 a plant's planes */
    Uint32 ao;           /* 0 (darkest) .. 3 (none) */
    Uint32 kind, state;  /* the cell's */
    Uint32 sky, light;   /* 0..15 */
    Uint32 picture;      /* B11: 0 */
} Block3MeshCorner;

/* What the mesher reads. 'cells' is the padded section: 18 x 18 x 18 cells,
 * cells[((y + 1) * 18 + (z + 1)) * 18 + (x + 1)] for x, y, z from -1 to 16
 * (block3_near_padded). */
typedef struct Block3MeshInput {
    const Block3Cell *cells;     /* BLOCK3_PADDED_CELLS, borrowed */
    const Uint8      *light;     /* the light per padded cell, as physics/blocklight3d.h keeps it (sky << 4 | block:
                                  * blocklight3_near_padded), or NULL: sky 15 everywhere, block a face's own kind's light */
    const Block3Kind *kinds;     /* the game's table (block3d_kinds.h), borrowed */
    Uint32            kind_count;
    Uint32            flags;     /* BLOCK3_MESH_NO_MERGE, BLOCK3_MESH_NO_SHADE */
} Block3MeshInput;

/* What one section made: quads of each run (in the output one after another:
 * opaque from vertex 0, cutout after them, clear last), and the unit faces
 * they cover (a merged quad of 3 x 2 covers 6; a plant's quad covers 1). */
typedef struct Block3MeshCounts {
    Uint32 quads[BLOCK3_MESH_OUTPUTS];
    Uint32 faces[BLOCK3_MESH_OUTPUTS];
} Block3MeshCounts;

/* The mesher's own working space: about 20 KB, one per thread (a job's
 * worker), the caller's (static or allocated: keep it off a small stack). */
typedef struct Block3MeshScratch {
    Uint8  sight[BLOCK3_PADDED_CELLS];       /* each padded cell's Block3Sight, and 4 if a plant */
    Uint8  faces[BLOCK3_SECTION_CELLS];      /* each section cell's seen faces, a bit a direction */
    Uint8  run[BLOCK3_SECTION_CELLS];        /* ... its run (Block3MeshOutput) */
    Uint8  height[BLOCK3_SECTION_CELLS];     /* ... its height in 16ths (a lowered liquid's top: under 16) */
    Uint16 layers[BLOCK3_MESH_OUTPUTS][6];   /* for each run and direction, the layers with a face (a bit each) */
    Uint64 key[BLOCK3_EDGE * BLOCK3_EDGE];   /* one layer's faces (0: none) */
} Block3MeshScratch;

/* Meshes one section: writes its quads (4 vertices each) into 'out'
 * (BLOCK3_MESH_MAX_VERTICES long: always room) and returns the counts.
 * Nothing but 'out' and 'scratch' is written. */
Block3MeshCounts block3_mesh_section(const Block3MeshInput *in, Block3MeshVertex *out, Block3MeshScratch *scratch);

/* The total quads of 'n' (all three runs). */
Uint32 block3_mesh_total(const Block3MeshCounts *n);

/* Packs and unpacks one vertex (the header's layout). Fields out of range are
 * cut to their bits. */
Block3MeshVertex block3_mesh_pack(const Block3MeshCorner *c);
Block3MeshCorner block3_mesh_unpack(Block3MeshVertex v);

/* The run a cell of 'kind' draws its faces in, or -1 for none (air). */
int block3_mesh_output_of(const Block3Kind *kind);

/* True when 'kind' is drawn as a PLANT (CUTOUT and not SOLID: two crossed quads). */
bool block3_mesh_is_plant(const Block3Kind *kind);

/* A lowered liquid's top in sixteenths of a metre for 'state' (a LEVEL kind's
 * 0..7 in the low three bits): 14, 12 ... 2. */
Uint32 block3_mesh_liquid_top(Uint32 state);
