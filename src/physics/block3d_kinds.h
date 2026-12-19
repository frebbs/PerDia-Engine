/* =============================================================================
 * physics/block3d_kinds.h: what each kind of cell in a block grid IS (a
 *                          table a game fills)
 *
 * A cell of physics/block3d.h holds only a number, its KIND (0 to 4095), and
 * four bits of STATE. What the number means is the game's: it hands the
 * engine a TABLE, one Block3Kind per kind, kinds[k] for kind k, and the
 * engine's block-world code (bodies, rays, meshes, light, paths) reads what
 * it needs from it. Kind 0 is always AIR: empty, not solid, clear.
 *
 * WHAT A KIND SAYS, and who reads it:
 *   flags      BLOCK3_SOLID: bodies and rays stop at it (B2's sweep and ray);
 *              BLOCK3_LIQUID: a body swims in it; BLOCK3_REPLACEABLE: placing
 *              a block there replaces it (grass tufts, water, air)
 *   sight      what it does to sight and to the light of the sky: EMPTY (air),
 *              OPAQUE (rock: hides the faces behind it), CLEAR (water, glass:
 *              seen through, drawn sorted), CUTOUT (leaves, flowers: holes
 *              cut in it, drawn with the solid ones). The mesher (B4) hides
 *              a face between two opaque cells and draws the rest by this.
 *   light      the light it gives off, 0 (none) to 15 (a lamp) (B5)
 *   dims       how much light loses passing through it, 0 to 15 (15: none
 *              gets through; B5). An OPAQUE kind dims fully whatever this says.
 *   state_use  what its 4 state bits mean (Block3StateUse): a facing, a stage,
 *              a level; the engine does nothing with them yet (B4 may turn a
 *              facing kind's mesh, B5 and a game's water rules read a level)
 *   look       how it is drawn (Block3Look): the vector look first (colours,
 *              one of the lit pass's patterns, a glow), optional looks of its
 *              own for its TOP, its SIDES and its BOTTOM (below), and a
 *              picture number a face for an optional picture pack (B11). Read
 *              by the lit pass's block drawing (render3d/depth3d_blocks.h).
 *   hardness, drop, drop_count, tags
 *              the game's (B9's mining and items): how long it takes to dig,
 *              in the game's own unit; the item it gives and how many; and
 *              bits of the game's own. The engine never reads them.
 *
 * WHY A TABLE AND NOT A LIST FILE: a list (.def) would be read when the
 * engine is compiled, so every game, block world or not, would have to give
 * one. A table is handed over at run time by the game that has blocks, and
 * changed between runs (a picture pack's numbers) without a build. A game
 * that likes lists writes its table from its own .def with an X macro.
 *
 * A LOOK A FACE (Block3Look.top, .side, .bottom): grass green on top and
 * earth on its sides, a crate's lid, a log's rings on its ends and bark
 * round it. Each is a Block3FaceLook; one left all zero is NOT GIVEN and its
 * faces take the main look, so a kind that gives none looks as it always
 * did. One given (any field not zero) replaces the main look WHOLE on its
 * faces: its colours, its pattern (0 is then plain) and its glow. Which
 * faces are which (block3_face_group):
 *     top     the +y face; a FACING kind's (BLOCK3_STATE_FACING): the face
 *             it faces (a log lying along x, facing +x: its +x end);
 *     bottom  the face opposite the top;
 *     side    the other four.
 * Kept from the main look whatever is given: what a CUTOUT kind's holes are
 * (its main pattern), a PLANT's look (its crossed quads have no top or
 * sides), and the rule that a FACING kind with a second colour shows it on
 * its two ends (a top or bottom given replaces that on its own end). A kind
 * casts no shadow when any of its looks glows above 0.5 (the pass's rule).
 * The look is worked out on the GPU from the face each corner carries (the
 * mesher merges only faces of one kind, state and direction, so a merged quad
 * is one look); block3_face_look says on the CPU what it will be.
 *
 * A SHADED EDGE (edge_width, edge_light; in the main look and in each look a
 * face, so a top and its sides can differ): a band along each cell's edges
 * inside the face, lighter along its UPPER edges and darker along the lower
 * and side ones, like a cut-stone or chamfered block. The cell's outline
 * stays square; only the shading inside the face changes. edge_width is the
 * band's width as a share of the cell (0, the default: off, the face drawn as
 * before; about 0.08 a chamfer; up to 0.5), edge_light how much lighter or
 * darker it is (0 to 1; about 0.15). UP is the world's +y, whatever the face
 * group: on a side face its top edge is the light one; a face looking up (a
 * top) is all upper edges, a light rim on all four; a face looking down is
 * all lower ones, a dark rim. So each bevel of a cube reads the same from
 * both faces it borders. A face's corner goes to its nearest edge (a mitred
 * chamfer). Not on a liquid's faces (they draw no line either) nor a plant's.
 * The edge is resolved apart from the colours and does not count towards
 * "given": a face takes its own look's edge when that edge_width is not 0,
 * else the main look's. So a face given ONLY an edge keeps the main look's
 * colours, and one given only colours keeps the main look's edge (to turn it
 * off there, give the face an edge_light of 0). block3_edge_shade says on the CPU what the GPU draws
 * (but for a liquid kind, which the pass leaves without one).
 *
 * STATE BITS: 4 a cell, beside the 12 of kind in one Uint16: a facing (6
 * ways), a growth stage (up to 16), a water level (8 levels and a falling
 * bit). They cost no memory where unused (a cell is 16 bits either way) and
 * only palette room where used. Anything bigger (a chest's contents, a
 * sign's words) is the game's own record keyed by the cell's position.
 *
 * Ownership: the table is the game's (static const data, or a field of its
 * World filled at the start, DESC_SETUP: systems/describe3d.h); the calls
 * only read it, during the call. Nothing allocates.
 *
 * Example (from labs/game/lab_blocks.c):
 *     static const Block3Kind KINDS[LAB_KIND_COUNT] = {
 *         [KIND_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
 *         [KIND_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
 *                          .look = { .colour = { 0.42f, 0.42f, 0.45f, 1.0f } } },
 *     ...
 *     if (!block3_kinds_check(KINDS, LAB_KIND_COUNT)) return;
 *     return block3_sight(KINDS, LAB_KIND_COUNT, next) != BLOCK3_SIGHT_OPAQUE;
 *     const Block3FaceLook look = block3_face_look(kind, block3_face_group(kind, (Uint32)f, block3_state_of(c)));
 *     depth3_polygon(d, p, 4, nrm, look.colour, look.glow, DEPTH3_PATTERN_PLAIN);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/block3d.h"
#include "render/renderer.h"   /* Color */

/* A kind's flags. */
enum {
    BLOCK3_SOLID = 1u << 0,         /* bodies and rays stop at it */
    BLOCK3_LIQUID = 1u << 1,        /* bodies swim in it */
    BLOCK3_REPLACEABLE = 1u << 2,   /* placing a block in it replaces it */
};

/* What a kind does to sight and light (Block3Kind.sight). */
typedef enum Block3Sight {
    BLOCK3_SIGHT_EMPTY = 0,    /* nothing there: air */
    BLOCK3_SIGHT_OPAQUE = 1,   /* hides what is behind it */
    BLOCK3_SIGHT_CLEAR = 2,    /* seen through, drawn see-through (water, glass) */
    BLOCK3_SIGHT_CUTOUT = 3,   /* holes cut in it (leaves, flowers) */
} Block3Sight;

/* What a kind's 4 state bits mean (Block3Kind.state_use). */
typedef enum Block3StateUse {
    BLOCK3_STATE_NONE = 0,     /* unused: always 0 */
    BLOCK3_STATE_FACING = 1,   /* 0..5: the way it faces, -x +x -y +y -z +z (block3_neighbours' order) */
    BLOCK3_STATE_STAGE = 2,    /* 0..15: a stage of growth or wear */
    BLOCK3_STATE_LEVEL = 3,    /* 0..7: a level (water: 0 full, 7 a film), bit 3: falling */
    BLOCK3_STATE_GAME = 4,     /* the game's own meaning */
} Block3StateUse;

/* The look of some of a kind's faces (Block3Look.top, .side, .bottom; the
 * resolved look of one face: block3_face_look). All zero: not given, those
 * faces take the main look; given, it replaces the main look whole. */
typedef struct Block3FaceLook {
    Color  colour;    /* its colour (a CLEAR kind's alpha: its opacity) */
    Color  second;    /* a second colour for its pattern (black: none) */
    Uint32 pattern;      /* a DEPTH3_PATTERN_*, 0 plain */
    float  glow;         /* how much it shines by itself, 0 .. */
    float  edge_width;   /* its shaded edge's width, a share of the cell (the header): 0 none, ~0.08, at most 0.5 */
    float  edge_light;   /* how much lighter its upper edges and darker its lower and side ones: 0 .. 1, ~0.15 */
} Block3FaceLook;

/* How a kind looks (read by the lit pass's block drawing, B4, and picture packs, B11). */
typedef struct Block3Look {
    Color          colour;       /* its main colour */
    Color          second;       /* a second colour for its pattern */
    Uint32         pattern;      /* one of the lit pass's patterns (render3d/depth3d.h DEPTH3_PATTERN_*), 0 plain */
    float          glow;         /* how much it shines by itself, 0 .. */
    float          edge_width;   /* its shaded edge (the header, "A SHADED EDGE"): 0 none */
    float          edge_light;   /* ... how much lighter and darker, 0 .. 1 */
    Block3FaceLook top;          /* its top face's own look (the header: which face is the top); all zero: the main look */
    Block3FaceLook side;         /* ... its four sides' */
    Block3FaceLook bottom;       /* ... its bottom's */
    Sint32         picture[6];   /* a picture pack's picture for each face (-x +x -y +y -z +z); 0: none, the vector look */
} Block3Look;

/* Which of a kind's looks a face takes (block3_face_group). */
typedef enum Block3FaceGroup {
    BLOCK3_FACES_SIDE = 0,     /* the four sides, and a plant's quads */
    BLOCK3_FACES_TOP = 1,      /* +y, or the face a FACING kind faces */
    BLOCK3_FACES_BOTTOM = 2,   /* the face opposite the top */
    BLOCK3_FACE_GROUPS = 3,
} Block3FaceGroup;

/* One kind of cell. Zero is a sensible start: not solid, empty, no light. */
typedef struct Block3Kind {
    char       name[24];     /* "stone": for dumps and the readouts (the vector font's characters) */
    Uint32     flags;        /* BLOCK3_SOLID, BLOCK3_LIQUID, BLOCK3_REPLACEABLE */
    Uint32     sight;        /* a Block3Sight */
    Uint32     light;        /* light given off, 0 .. 15 */
    Uint32     dims;         /* light lost through it, 0 .. 15 */
    Uint32     state_use;    /* a Block3StateUse */
    Block3Look look;
    float      hardness;     /* the game's: how hard it is to dig */
    Uint32     drop;         /* the game's: the item kind it gives when dug (an ItemKind of systems/items.h; 0: none);
                                ItemKind.block is the other way: the block an item places */
    Uint32     drop_count;   /* the game's: how many */
    Uint32     tags;         /* the game's own bits */
} Block3Kind;

/* Checks a table: 1 to BLOCK3_MAX_KINDS kinds, kind 0 air (not solid, empty,
 * no light), every sight, light, dims and state_use in range, every name
 * given and ended. False with the first fault logged. */
bool block3_kinds_check(const Block3Kind *kinds, Uint32 count);

/* The kind of 'cell' in the table; a kind past the table's end gives the
 * UNKNOWN kind (solid, opaque, magenta), so a cell from a newer table never
 * reads outside this one. */
const Block3Kind *block3_kind(const Block3Kind *kinds, Uint32 count, Block3Cell cell);

/* Whether bodies stop at 'cell' (its kind is BLOCK3_SOLID). */
bool block3_is_solid(const Block3Kind *kinds, Uint32 count, Block3Cell cell);

/* What 'cell' does to sight (a Block3Sight). */
Block3Sight block3_sight(const Block3Kind *kinds, Uint32 count, Block3Cell cell);

/* True when 'f' is given: any of its fields but the edge (edge_width, edge_light) is not zero. */
bool block3_face_look_given(const Block3FaceLook *f);

/* The group of face 'face' (0..5: -x +x -y +y -z +z, as the mesher's; 6 and 7
 * a plant's planes: SIDE) of a cell of 'kind' in state 'state': TOP and
 * BOTTOM along +y, or along a FACING kind's facing (min(state, 5)). The lit
 * pass's vertex shader picks the same way (engine_depth3d_block.vert). */
Block3FaceGroup block3_face_group(const Block3Kind *kind, Uint32 face, Uint32 state);

/* The look 'kind' draws its faces of 'group' with: the group's own look when
 * given, else the main look, with a FACING kind's two colours swapped on its
 * ends (TOP and BOTTOM) when it has a second colour. A PLANT (CUTOUT and not
 * SOLID) takes its main look in every group. What the GPU's table holds for
 * the group (render3d/depth3d_blocks_draw.c). */
Block3FaceLook block3_face_look(const Block3Kind *kind, Block3FaceGroup group);

/* What the lit pass multiplies a face's colour by (1: unchanged) at (u, v)
 * inside one cell of face 'face' (0..5: -x +x -y +y -z +z) drawn with 'look':
 * u and v from 0 to 1 across the cell, in the shader's face coordinates
 * (x faces: u along z, v up; y faces: u along x, v along z; z faces: u along
 * x, v up). Exactly 1 with no edge (edge_width 0) and away from the band;
 * 1 + edge_light on an upper edge, 1 - edge_light on a lower or side one
 * (the header, "A SHADED EDGE"); the shader's band is anti-aliased, this one
 * is sharp. The CPU twin of engine_depth3d_block_shade.glsl's block3_edge. */
float block3_edge_shade(const Block3FaceLook *look, Uint32 face, float u, float v);
