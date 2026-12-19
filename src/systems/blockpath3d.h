/* =============================================================================
 * systems/blockpath3d.h: paths through a block grid, searched a little each
 *                        tick and mended when the blocks change
 *
 * A walker in a block world (physics/block3d.h) has no walking map built
 * beforehand: the world goes on without an edge, it is loaded and unloaded
 * round the player, and the player digs and builds in it. So a way is
 * SEARCHED where it is wanted, in the grid itself, round the walker:
 *   - a CELL a body can STAND in (blockpath3_standable) is one whose own
 *     cell and the 'height' - 1 above it are CLEAR (loaded, not solid, not
 *     a kind the rules avoid) and whose cell below is SOLID and not avoided:
 *     a body 'height' cells tall stands there with its feet on the block;
 *   - a MOVE (blockpath3_move) goes from a standing cell to one of the 8
 *     round it, as a walking body would: LEVEL (a step of 1 cell, or a
 *     diagonal one when both cells beside it are clear, so a corner is never
 *     cut), UP a step of 1 .. 'climb' cells (with headroom over the start
 *     for the head on the way up), or DOWN off a ledge: the body walks off
 *     and falls to the first floor under it, at most 'drop' cells down. A
 *     drop is one way; a diagonal is level only. Each direction gives ONE
 *     cell at most, the one a body walking that way would end in;
 *   - the WAY is an A* search over those moves: costs in whole numbers (10
 *     a step, 14 a diagonal, more for a climb or a drop), the octile
 *     distance as its guess, ties broken by the order the cells were met,
 *     so the same world and the same request always give the same path,
 *     cell for cell, however the work is spread over ticks.
 *
 * HOW FAR AND HOW MUCH. A search stays in a BOX round its start ('reach'
 * cells each way along x and z), meets at most 'nodes' cells (a fixed pool)
 * and takes at most 'budget' cells out of its queue a tick (all the
 * searches together); one search runs at a time, in the pool's shared work
 * space, and the next waits its turn (the slots are served round-robin, so
 * none starves). A search that cannot reach its goal still gives a PATH:
 * to the cell it met nearest the goal, marked PARTIAL with the reason
 * (BlockPath3Why: no way at all, the box, the node cap, the edge of the
 * loaded world, a path too long to keep). A walker walks it, and asks again
 * from where it comes to.
 *
 * MENDING. Each blockpath3_step first looks at the columns under each kept
 * path: their hashes (Block3Column.hash, kept up to date by every edit:
 * physics/block3d.h), combined, against the ones the path was made with.
 * Where any changed, or a column came or went, the path's moves are checked again
 * with the same rules: a path cut by an edit (a block put in the way, the
 * floor dug from under it, its column unloaded) is cut short at the first
 * broken move and marked STALE, for its owner to ask again; a PARTIAL path
 * is marked STALE on any change in its search's box, so a way dug open is
 * found (a "no way" is never kept past a change that could open one).
 *
 * POSITIONS are WHOLE CELLS (Block3Pos): a path never holds a float, so it
 * stays exact however far from the world's origin it is. blockpath3_feet
 * and blockpath3_find_stand turn cells into a body's floats and back
 * through a Block3Frame (physics/block3d_ray.h: the cell the floats are
 * measured from).
 *
 * WHO USES IT. systems/walker3d.h: a Walker3World with 'paths' and 'blocks'
 * walks every walker of the pool by it (walker i owns slot i), and
 * walkers3_tick calls blockpath3_step. A game with its own creatures calls
 * blockpath3_request, blockpath3_step and blockpath3_get itself.
 *
 * Ownership: a BlockPaths3 is plain data (fixed arrays, no pointers, no
 * allocation: about 150 KB, so static or in a World, not on the stack). The
 * frame (the grid and the kinds) is handed to each call and never kept. The
 * paths are not game state that must be saved: after a load they are empty
 * and are asked for again.
 *
 * Example (from labs/game/lab_block_paths.c):
 *     blockpath3_init(&s->paths, NULL);
 *     ...
 *     const Walker3World ww = { .move = { block3_pmove_trace, (void *)&frame }, .tuning = &tuning, .paths = &s->paths, .blocks = &frame };
 *     walkers3_tick(&s->walkers, &ww, SPOTS[s->spot], true, t->dt);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/block3d.h"
#include "physics/block3d_ray.h"   /* Block3Frame */
#include "render3d/math3d.h"

/* The fixed sizes (they size the arrays inside a BlockPaths3). */
enum {
    BLOCKPATH3_SLOTS = 256,       /* paths kept at once: one an owner (a walker's slot) */
    BLOCKPATH3_CELLS = 128,       /* the cells of a path kept at most (a longer way is kept to here: PARTIAL, LONG) */
    BLOCKPATH3_NODES = 4096,      /* cells one search may meet at most (BlockPaths3Config.nodes is at most this) */
    BLOCKPATH3_MAX_REACH = 48,    /* the box's half side at most, cells */
    BLOCKPATH3_MAX_CLIMB = 15,    /* the most cells one move may climb or drop */
    BLOCKPATH3_DIRS = 8,          /* E, NE, N, NW, W, SW, S, SE (counter-clockwise from +x, as systems/nav3d.h) */
};

/* What a kept path is (BlockPath3.state). */
typedef enum BlockPath3State {
    BLOCKPATH3_NONE = 0,    /* no path (never asked, forgotten) */
    BLOCKPATH3_FOUND,       /* it goes from the start to the goal */
    BLOCKPATH3_PARTIAL,     /* it goes from the start to the cell nearest the goal the search met ('why' says why) */
    BLOCKPATH3_NO_START,    /* the start is not a cell a body can stand in: no path */
    BLOCKPATH3_STALE,       /* an edit or a column that came or went changed it: its cells are good as far as they go */
} BlockPath3State;

/* Why a path is PARTIAL or STALE (BlockPath3.why). */
typedef enum BlockPath3Why {
    BLOCKPATH3_WHY_NONE = 0,
    BLOCKPATH3_WHY_SHUT,      /* every cell reachable in the box was met: there is no way (in the box) */
    BLOCKPATH3_WHY_BOX,       /* the way left the box ('reach' cells round the start), or the goal is outside it */
    BLOCKPATH3_WHY_EDGE,      /* the way met a column that is not loaded (the edge of the ring) */
    BLOCKPATH3_WHY_CAP,       /* the search met 'nodes' cells and stopped */
    BLOCKPATH3_WHY_LONG,      /* the way is longer than BLOCKPATH3_CELLS cells: its first ones are kept */
    BLOCKPATH3_WHY_CUT,       /* STALE: an edit broke a move of it (the cells kept end before the break) */
    BLOCKPATH3_WHY_CHANGED,   /* STALE: a PARTIAL path whose box changed (a way may be open now) */
} BlockPath3Why;

/* What a body may walk, in cells. The kinds table says what each cell is
 * (physics/block3d_kinds.h): a SOLID kind is a floor and a wall; a kind
 * with any of 'avoid_flags' or any of 'avoid_tags' is never entered nor
 * stood on (water: BLOCK3_LIQUID; lava, fire: a tag bit of the game's). */
typedef struct BlockPath3Rules {
    Uint8  height;       /* cells of room the body needs above its feet (2: a body 1.8 m tall), 1 .. 15 */
    Uint8  climb;        /* cells one move may step up (0: none; a body with a step_height of 1.05 m: 1) */
    Uint8  drop;         /* cells one move may drop, falling off a ledge */
    Uint8  climb_cost;   /* added to a move's cost for each cell climbed (a level step is 10) */
    Uint8  drop_cost;    /* ... for each cell dropped */
    Uint8  reserved[3];  /* 0 */
    Uint32 avoid_flags;  /* kinds with any of these Block3Kind.flags are kept out of (BLOCK3_LIQUID) */
    Uint32 avoid_tags;   /* ... and kinds with any of these Block3Kind.tags bits (the game's own) */
} BlockPath3Rules;

/* The pool's numbers. blockpath3_config_default gives the method's own. */
typedef struct BlockPaths3Config {
    BlockPath3Rules rules;   /* the rules a request without its own uses */
    int reach;               /* the box's half side, cells (1 .. BLOCKPATH3_MAX_REACH) */
    int nodes;               /* cells one search may meet (16 .. BLOCKPATH3_NODES) */
    int budget;              /* cells taken out of the queues a step, all searches together (-1: no limit) */
} BlockPaths3Config;

/* The engine's numbers: a body 2 cells tall that climbs 1 and drops 3,
 * keeps out of liquids; a box 32 cells each way, 4096 cells a search,
 * 2048 cells a step. Returned by value: the caller edits its own copy. */
BlockPaths3Config blockpath3_config_default(void);

/* One kept path (BlockPaths3.path[slot]). Its cells are kept as STEPS from
 * 'start' (a byte a step: the direction and the climb or drop), so a path
 * of 128 cells costs 127 bytes; blockpath3_cell and blockpath3_cells read
 * them as positions. Read it; change it through the calls. */
typedef struct BlockPath3 {
    Block3Pos       from, to;      /* the request this path answers: where from, where to */
    Block3Pos       start;         /* the path's first cell ('from') */
    Block3Pos       end;           /* ... and its last ('to' when FOUND) */
    BlockPath3Rules rules;         /* the rules it was searched by (and is mended by) */
    Block3Pos       ask_from, ask_to;   /* the request WAITING ('wanted'), kept apart from the path it will replace */
    BlockPath3Rules ask_rules;
    Uint32          serial;        /* counts the answers this slot was given: a new path, a new number */
    Uint64          watch;         /* the WATCH BOX's columns' hashes (and which were loaded) when it was checked */
    Sint32          box_cx, box_cz;   /* the watch box: its first column ... */
    Uint8           box_w, box_d;     /* ... and how many columns along x and z (1 .. 8) */
    Uint8           state;         /* a BlockPath3State */
    Uint8           why;           /* a BlockPath3Why */
    Uint8           wanted;        /* 1: a request waits for its search */
    Uint8           reserved[3];
    Uint16          count;         /* cells in the path, 0 .. BLOCKPATH3_CELLS (start included) */
    Uint8           step[BLOCKPATH3_CELLS - 1];   /* step i goes from cell i to cell i + 1 */
} BlockPath3;

/* One cell a search has met (its own work space). Coordinates are kept
 * relative to the search's start to keep the cell small (16 bytes). */
typedef struct BlockPath3Node {
    Sint32 g;            /* the cost of the best way found from the start */
    Sint16 y;            /* the cell, from the start's: y ... */
    Sint8  x, z;         /* ... x and z (within the box: at most 48 each way) */
    Uint16 parent;       /* the cell it was reached from (itself for the start) */
    Uint16 heap_at;      /* where it is in the queue; BLOCKPATH3_CLOSED once taken out */
    Uint8  step;         /* the step from its parent (blockpath3_step_code) */
    Uint8  reserved[3];
} BlockPath3Node;

#define BLOCKPATH3_CLOSED 0xFFFFu

/* The one search under way (BlockPaths3.search): the request it answers,
 * its cells, its queue (a binary heap of node numbers, cheapest guess
 * first) and a table from a cell to its node (open addressing). */
typedef struct BlockPath3Search {
    int             slot;          /* the slot it answers, -1: none under way */
    Block3Pos       from, to;
    BlockPath3Rules rules;
    Uint64          watch;         /* its box's columns' hashes when it began (a PARTIAL answer keeps it) */
    Sint32          box_cx, box_cz;
    Uint8           box_w, box_d;
    int             count;         /* nodes met */
    int             heap_count;
    int             taken;         /* nodes taken out so far */
    int             best;          /* the node nearest the goal so far (for a PARTIAL answer) */
    Uint8           met_box, met_edge;   /* it was stopped by the box, by an unloaded column */
    Uint8           reserved[2];
    BlockPath3Node  node[BLOCKPATH3_NODES];
    Uint16          heap[BLOCKPATH3_NODES];
    Uint16          table[2 * BLOCKPATH3_NODES];   /* node number + 1, 0: empty */
} BlockPath3Search;

/* The pool: its numbers, its paths and the search's work space. Owned by
 * the caller (static, or in its World). */
typedef struct BlockPaths3 {
    BlockPaths3Config cfg;            /* change freely between steps (budget, rules) */
    BlockPath3        path[BLOCKPATH3_SLOTS];
    int               cursor;         /* the slot served last (round-robin) */
    int               spent;          /* cells taken out in the last step */
    Uint32            searches;       /* searches finished, ever */
    Uint32            cut;            /* paths an edit cut or made stale, ever */
    Uint32            refused;        /* requests refused (a slot out of range): should stay 0 */
    BlockPath3Search  search;
} BlockPaths3;

/* ---- The pool --------------------------------------------------------------------- */

/* Empties the pool: no paths, no search. 'cfg' is copied (NULL: the
 * defaults); numbers out of range are clamped into it. */
void blockpath3_init(BlockPaths3 *p, const BlockPaths3Config *cfg);

/* Asks slot 'slot' for a path from cell 'from' to cell 'to' by 'rules'
 * (NULL: the pool's). The path it holds now stays readable until the answer
 * replaces it (a walker goes on walking it meanwhile). A request while one
 * waits replaces the waiting one; a request while its search runs is
 * searched after it. False (counted in 'refused') for a slot out of range. */
bool blockpath3_request(BlockPaths3 *p, int slot, Block3Pos from, Block3Pos to, const BlockPath3Rules *rules);

/* Forgets slot 'slot': its path, its waiting request, its search under way. */
void blockpath3_forget(BlockPaths3 *p, int slot);

/* Slot 'slot''s path, NULL out of range. */
const BlockPath3 *blockpath3_get(const BlockPaths3 *p, int slot);

/* One tick: checks the kept paths against the grid's changes (MENDING,
 * above), then searches the waiting requests until the budget is spent.
 * Main thread; the frame is only read. */
void blockpath3_step(BlockPaths3 *p, const Block3Frame *f);

/* True while slot 'slot' has a request waiting or being searched. */
bool blockpath3_waiting(const BlockPaths3 *p, int slot);

/* ---- Reading a path ------------------------------------------------------------------ */

/* Cell 'i' of a path (0: its start; clamped into 0 .. count - 1). It walks
 * the steps from the start: i steps. */
Block3Pos blockpath3_cell(const BlockPath3 *path, int i);

/* Cells first .. first + cap - 1 of a path into 'out'; how many were written. */
int blockpath3_cells(const BlockPath3 *path, int first, Block3Pos *out, int cap);

/* ---- The rules, asked of one place (the search's own) ------------------------------------- */

/* True when a body by 'r' can stand in cell 'c' (see the file's comment). */
bool blockpath3_standable(const Block3Frame *f, const BlockPath3Rules *r, Block3Pos c);

/* The move from standing cell 'from' in direction 'dir' (0 .. 7): true with
 * the cell it ends in ('*to') and its cost ('*cost', may be NULL), false when
 * there is none (a wall, a gap deeper than 'drop', a cut corner, an avoided
 * kind, a column not loaded). */
bool blockpath3_move(const Block3Frame *f, const BlockPath3Rules *r, Block3Pos from, int dir, Block3Pos *to, int *cost);

/* The column step of direction 'dir' along x and z. */
int blockpath3_dir_x(int dir);
int blockpath3_dir_z(int dir);

/* ---- Cells and a body's floats ---------------------------------------------------------- */

/* The cell holding the float point 'at' (measured from the frame's origin). */
Block3Pos blockpath3_cell_at(const Block3Frame *f, Vec3 at);

/* Where a body standing in cell 'c' has its feet: the middle of the cell's
 * floor, in the frame's floats. */
Vec3 blockpath3_feet(const Block3Frame *f, Block3Pos c);

/* The cell a body with its feet at 'feet' (a box 'half_width' each way)
 * stands in: its own column first, from a cell above the feet down to
 * 'below' cells under them, then the columns its box reaches over (a body
 * at a ledge's rim), in a fixed order. False when there is none (in the
 * air, swimming, in a wall). */
bool blockpath3_find_stand(const Block3Frame *f, const BlockPath3Rules *r, Vec3 feet, float half_width, int below, Block3Pos *out);
