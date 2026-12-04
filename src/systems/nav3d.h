/* =============================================================================
 * systems/nav3d.h: a walking map of a 3D world, and the way across it
 *
 * Monsters that walk to the player round walls, up stairs and off ledges need
 * a map of the floors. A Nav3d is that map, built from the world through a
 * few questions the game answers (Nav3dWorld: a box swept through the world,
 * the floors under a point, a forbidden spot such as lava), so it knows
 * nothing of how the game stores its walls:
 *   - a GRID of square COLUMNS over an area seen from above (Nav3dConfig.cell
 *     metres a side, wider only for an area too big for NAV3D_MAX_SIDE);
 *   - in each column, up to NAV3D_MAX_LAYERS NODES: the heights where a body
 *     (a box, Nav3dConfig.half) can stand: the floor, a gallery above it, the
 *     top of a crate. A place where the body would touch a forbidden spot is
 *     never a node, so nothing that walks by the map walks into it;
 *   - LINKS from a node to a node in each of the 8 columns round it, where the
 *     body can walk from one to the other: a step up of at most step_height
 *     (stairs, ramps), or a drop of at most max_drop (off a ledge: a drop is
 *     one way), with nothing in the way (the box swept from one to the other);
 *   - no link through a BARRIER box the game names (a locked door);
 *   - an EDGE flag on a node that cannot walk level to all 8 round it: the
 *     foot of a wall, the rim of a pit, the side of a bridge. A step from an
 *     edge costs more (edge_cost), so paths keep to the middle of a bridge.
 *
 * THE WAY: a FLOW FIELD. Dijkstra's search, run backwards from a target node,
 * gives every node the length of the shortest walk from it to the target. A
 * monster anywhere then only steps to the neighbour whose walk is shortest
 * (nav3d_downhill), and every monster shares one search. NAV3D_FLOW_SLOTS
 * fields are KEPT, each with its own target, and each search goes only as far
 * as it is needed (nav3d_reach) and goes on later from where it stopped, with
 * a budget of nodes per tick (nav3d_budget).
 *
 * Building can be spread over several ticks (nav3d_build_begin and
 * nav3d_build_step): until it is whole the map answers as an empty one.
 *
 * WHY NOT: a map is silent about what it leaves out: a doorway too low for
 * the body and a stair too steep are only seen when something cannot be
 * walked to. For a level tool (or a level's test) nav3d_why_unreached says
 * where the map stops short of a place and why, with the measure
 * ("the headroom is too low (1.50 m, a body needs 1.82 m)"); nav3d_why_stand
 * and nav3d_why_link ask about one column and one step. They ask the world
 * again with the build's own rules and change none.
 *
 * Ownership: a Nav3d is plain data (fixed arrays, no pointers, no malloc:
 * about 4.3 MB, so it lives in a static World or is 'static' itself, never on
 * the stack). Building it is pure: the same world and config always give the
 * same map. Node and column numbers are 16-bit (Uint16) to keep it small.
 * The Nav3dWorld (the game's answers, with its user pointer) is passed to each
 * build call and never kept: nothing in a Nav3d points anywhere.
 *
 * Used by halls/ (its walkers find the player round the halls' walls and a
 * keyed door) through systems/walker3d.h, which asks the map for the way; a
 * game with its own monsters calls the finding and flow functions itself.
 * The pattern: a config struct with an engine default (nav3d_config_default)
 * that the game edits, a build from the game's answers, then queries. The
 * map is rebuilt whole when the level changes; the flow fields are kept
 * until the next build.
 *
 * Example (from halls/game/world.c and halls/game/combat.c; the last lines are
 * what systems/walker3d.c does for each walker):
 *     Nav3dConfig nc = nav3d_config_default();
 *     nc.lo_x = -17.0f; nc.lo_z = -29.0f; nc.hi_x = 17.0f; nc.hi_z = 29.0f;
 *     nc.half = pmove3_half(&w->move, false);   // the walker's box
 *     const Nav3dWorld nw = { .user = w, .trace = nav_trace, .floors = nav_floors,
 *                             .barrier = nav_barrier, .barrier_count = w->doors.count };
 *     nav3d_build(&w->nav, &nc, &nw);            // once, when the level starts
 *     nav3d_budget(&w->nav, tune.nav_budget);   // each tick
 *     const int here = nav3d_find(&w->nav, feet, 0.6f);
 *     nav3d_select(&w->nav, goal_node);
 *     nav3d_reach(&w->nav, here);
 *     const int next = nav3d_downhill(&w->nav, here);   // walk to nav3d_pos(&w->nav, next)
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render3d/math3d.h"

/* The map's fixed sizes. They size the arrays inside a Nav3d, so changing one
 * changes sizeof(Nav3d) (a game never needs to). */
enum {
    NAV3D_MAX_SIDE = 255,                              /* columns along x or z at most */
    NAV3D_MAX_COLUMNS = NAV3D_MAX_SIDE * NAV3D_MAX_SIDE, /* 65025: a column's number fits a Uint16 */
    NAV3D_MAX_LAYERS = 4,                              /* nodes in one column at most (2 bits each in a link) */
    NAV3D_MAX_NODES = 65535,
    NAV3D_DIRS = 8,                                    /* the columns round a column: E, NE, N, NW, W, SW, S, SE */
    NAV3D_FLOW_SLOTS = 6,                              /* flow fields kept at once (see Nav3d.flows) */
    NAV3D_MAX_FLOORS = 16,                             /* floors a column may offer (Nav3dWorld.floors) */
};

#define NAV3D_FAR 1.0e30f   /* a node's walk when the target cannot be walked to from it */

/* What a node is (NavNode3d.flags). */
enum { NAV3D_EDGE = 1 };

/* ---- Why not (for a level tool) -------------------------------------------- */

/* Why a body cannot stand at a place or walk from a node to the next
 * column. The rules are the build's own, asked again for one place. */
typedef enum Nav3dWhy {
    NAV3D_WHY_NONE,        /* nothing is wrong: it can */
    NAV3D_WHY_OUTSIDE,     /* off the map's grid (or the map is not built) */
    NAV3D_WHY_NO_FLOOR,    /* no walkable floor under the place */
    NAV3D_WHY_STEEP,       /* the floor slopes more than max_slope_degrees */
    NAV3D_WHY_NO_ROOM,     /* a solid within the body's width (the foot of a wall, a post) */
    NAV3D_WHY_HEADROOM,    /* the roof is too low: 'have' metres, 'need' */
    NAV3D_WHY_FORBIDDEN,   /* a forbidden spot (Nav3dWorld.forbidden) */
    NAV3D_WHY_RISE,        /* the step up is 'have' metres, step_height ('need') at most */
    NAV3D_WHY_DROP,        /* the drop is 'have' metres, max_drop ('need') at most */
    NAV3D_WHY_BLOCKED,     /* something stands between the two columns */
    NAV3D_WHY_BARRIER,     /* the walk is free but a barrier (a locked door) cut the link */
} Nav3dWhy;

/* An answer with its place. 'have' and 'need' are metres and are 0 when
 * the reason has no measure. */
typedef struct Nav3dReason {
    Nav3dWhy why;
    Vec3     at;        /* where: a column's middle (a node, for a link) */
    Vec3     towards;   /* a link: the place that could not be walked to; else the same as 'at' */
    float    have, need;
} Nav3dReason;

/* ---- What the map asks of the world ------------------------------------------ */

/* The end of a box swept through the world (Nav3dWorld.trace). */
typedef struct Nav3dTrace {
    float fraction;      /* how far it went, 0..1 (1: nothing in the way) */
    bool  start_solid;   /* it started inside something */
    Vec3  end;           /* where its centre stopped */
    Vec3  normal;        /* the face it stopped on (when fraction < 1) */
} Nav3dTrace;

/* The game's answers. 'user' is handed back to every call (the game's level,
 * or a small struct of its own); trace and floors are needed, the others may
 * be NULL. */
typedef struct Nav3dWorld {
    void *user;
    /* Sweeps a box of half size 'half' with its centre from 'start' to 'end'. */
    void (*trace)(void *user, Vec3 start, Vec3 end, Vec3 half, Nav3dTrace *out);
    /* The heights of the floors straight under (x, z), in any order: the tops
     * of the solids there whose top face is walkable (its normal's y at least
     * 'min_normal_y'). Writes at most 'max' into 'tops'; returns how many. */
    int  (*floors)(void *user, float x, float z, float min_normal_y, float *tops, int max);
    /* Optional: true if a box (centre, half) touches a spot no walker may
     * stand near (lava, a pit of spikes). 'half' is already grown by
     * Nav3dConfig.forbidden_margin. */
    bool (*forbidden)(void *user, Vec3 centre, Vec3 half);
    /* Optional: called before each block of columns is built with the area
     * (seen from above) the block's traces and floors will stay in, so a
     * world of many solids can gather the few near it and answer faster. */
    void (*region)(void *user, float lo_x, float lo_z, float hi_x, float hi_z);
    /* Optional: barrier i (0 .. barrier_count - 1): a box no link may cross
     * (a locked door). False: barrier i is not one now (skip it). */
    bool (*barrier)(void *user, int i, Vec3 *lo, Vec3 *hi);
    int  barrier_count;
} Nav3dWorld;

/* The map's numbers. nav3d_config_default gives the method's own; a game
 * sets the area and its body's size and walking numbers. */
typedef struct Nav3dConfig {
    float lo_x, lo_z, hi_x, hi_z;   /* the area the grid covers, seen from above, metres */
    float keep_x, keep_z;           /* the point the grid stays round when the area is too big */
    float cell;                     /* a column's side, metres (0.5) ... */
    float cell_most;                /* ... grown up to this for a big area (1.0) */
    Vec3  half;                     /* the walking body's half size (a box) */
    float step_height;              /* the highest step up, metres */
    float max_drop;                 /* the deepest drop off a ledge, metres */
    float edge_cost;                /* a step from an edge costs (1 + this) times its length */
    float max_slope_degrees;        /* the steepest floor that can be stood on */
    float forbidden_margin;         /* no node this near a forbidden spot, metres (0.1) */
} Nav3dConfig;

/* The engine's numbers: a 64 x 64 m area round the origin, 0.5 m columns,
 * a person-sized body (0.8 m wide, 1.8 m tall), 0.45 m steps, 3 m drops,
 * 45 degree slopes. Returned by value: the caller edits its own copy. */
Nav3dConfig nav3d_config_default(void);

/* ---- The map ------------------------------------------------------------------- */

/* One place a body can stand: a layer of one column (Nav3d.nodes). */
typedef struct NavNode3d {
    float  y;            /* the FEET's height standing here */
    Uint16 col;          /* its column's number (z * side_x + x) */
    Uint16 link_layer;   /* for each direction d, bits 2d..2d+1: which node (layer) of that column it links to */
    Uint8  links;        /* bit d: it can walk to the column in direction d */
    Uint8  flags;        /* NAV3D_EDGE */
} NavNode3d;

/* The whole map and its flow fields: fixed arrays only, filled by the build
 * and read by the queries. Owned by the caller (static: it is large); every
 * function takes it by pointer, and the read-only ones take it const. */
typedef struct Nav3d {
    bool        built;
    Nav3dConfig cfg;                         /* the numbers it was built with (a copy) */
    float       min_normal_y;                /* the cosine of cfg.max_slope_degrees */
    float       cell;                        /* metres a column's side */
    float       x0, z0;                      /* the middle of column (0, 0) */
    int         side_x, side_z;              /* columns along x and z */
    Uint16      col_first[NAV3D_MAX_COLUMNS];  /* the column's first node (its nodes follow, lowest first) */
    Uint8       col_count[NAV3D_MAX_COLUMNS];  /* how many */
    NavNode3d   nodes[NAV3D_MAX_NODES];
    int         node_count;
    int         dropped;                     /* nodes refused (a full array or column): should stay 0 */
    int         build_step;                  /* a build spread over ticks: the blocks done so far ... */
    int         build_steps;                 /* ... of these (nav3d_build_step) */

    /* The flow fields. Several are KEPT, each leading to its own target node,
     * so walkers with different goals share the searches already made. A new
     * target takes the slot used longest ago. */
    int     flow_target;                     /* the CURRENT field's target, -1 none yet */
    int     flow_slot;                       /* which of flows[] it is */
    int     flow_targets[NAV3D_FLOW_SLOTS];  /* each slot's target, -1 empty */
    Uint32  flow_used[NAV3D_FLOW_SLOTS];     /* when each slot was last asked for (a counter) */
    Uint32  flow_clock;                      /* that counter */
    float   flows[NAV3D_FLOW_SLOTS][NAV3D_MAX_NODES];   /* metres of walk from each node to the slot's target */
    /* Each slot's search goes on later from where it stopped: its own queue. */
    Uint16  heap[NAV3D_FLOW_SLOTS][NAV3D_MAX_NODES];      /* a binary heap of node numbers, nearest first */
    Uint16  heap_pos[NAV3D_FLOW_SLOTS][NAV3D_MAX_NODES];  /* where each node is in it (0xFFFF: not there) */
    int     heap_count[NAV3D_FLOW_SLOTS];
    int     search_budget;                   /* nodes nav3d_reach may still take out; -1: no limit */
    Uint16  scratch[NAV3D_MAX_NODES];        /* nav3d_nearest_reachable's own queue */
    Uint8   seen[NAV3D_MAX_NODES];           /* and what it has met */
} Nav3d;

/* ---- Directions and links (inline: the searches call them millions of times) --- */

/* The column step of direction d (0..7, counter-clockwise from east). */
static inline int nav3d_dir_x(int d)
{
    static const int DX[NAV3D_DIRS] = { 1, 1, 0, -1, -1, -1, 0, 1 };
    return DX[d];
}

/* The row step (z) of direction d, as nav3d_dir_x is the column step. */
static inline int nav3d_dir_z(int d)
{
    static const int DZ[NAV3D_DIRS] = { 0, 1, 1, 1, 0, -1, -1, -1 };
    return DZ[d];
}

/* The direction back the other way. */
static inline int nav3d_opposite(int d)
{
    return (d + NAV3D_DIRS / 2) % NAV3D_DIRS;
}

/* The node that 'node' links to in direction d (it must have that link). */
static inline int nav3d_link_target(const Nav3d *n, int node, int d)
{
    const NavNode3d *v = &n->nodes[node];
    const int col = v->col + nav3d_dir_x(d) + nav3d_dir_z(d) * n->side_x;
    return n->col_first[col] + ((v->link_layer >> (2 * d)) & 3);
}

/* What a step from 'from' in direction d costs, metres: its length (a
 * diagonal is the cell times the square root of 2), more from an edge. */
static inline float nav3d_step_cost(const Nav3d *n, int from, int d)
{
    const float length = (d & 1) ? n->cell * 1.41421356f : n->cell;
    return (n->nodes[from].flags & NAV3D_EDGE) ? length * (1.0f + n->cfg.edge_cost) : length;
}

/* ---- Building ---------------------------------------------------------------- */

/* Builds the map in one go: nav3d_build_begin, then every step at once.
 * 'cfg' is copied into n->cfg (NULL: nav3d_config_default, as the pools'
 * *_init take NULL); 'w' is only read during the call. Its cost grows with
 * the area: a big one may want the steps. */
void nav3d_build(Nav3d *n, const Nav3dConfig *cfg, const Nav3dWorld *w);

/* The same build SPREAD over several calls, so no one tick pays for all of
 * it. nav3d_build_begin empties the map and lays out its grid; each
 * nav3d_build_step then builds 'blocks' more blocks of 16 x 16 columns and
 * returns true once the map is whole (built). The world must answer the same
 * at every step; the result is the same map as nav3d_build's, node for node.
 * 'cfg' as for nav3d_build (NULL: the defaults). */
void nav3d_build_begin(Nav3d *n, const Nav3dConfig *cfg);
bool nav3d_build_step(Nav3d *n, const Nav3dWorld *w, int blocks);

/* ---- Finding nodes --------------------------------------------------------------- */

/* The node a body with its feet at 'feet' stands on: in its own column (or,
 * failing that, the nearest of the 8 round it), the highest node no higher
 * than a step above the feet and no more than 'below' metres under them.
 * -1: none (off the map, over a forbidden spot). */
int nav3d_find(const Nav3d *n, Vec3 feet, float below);

/* Where a node is: the middle of its column, at its feet's height. */
Vec3 nav3d_pos(const Nav3d *n, int node);

/* The node nearest 'pos' within 'radius' metres sideways, no higher than a
 * step above it. -1: none. */
int nav3d_nearest(const Nav3d *n, Vec3 pos, float radius);

/* Of the nodes a body can walk to from 'from', the one nearest 'to'. For
 * when there is no way to a target: go as near as possible. Uses its own
 * queue (Nav3d.scratch); the flow fields are kept. 'from' itself if nothing
 * better; -1 if from < 0. */
int nav3d_nearest_reachable(Nav3d *n, int from, Vec3 to);

/* True if a body can walk STRAIGHT from 'from' (standing on 'from_node') to
 * 'to' over linked nodes all the way, ending on 'to_node' (-1: anywhere).
 * For cutting corners off the flow's zigzag; never true over a gap. */
bool nav3d_line(const Nav3d *n, int from_node, Vec3 from, Vec3 to, int to_node);

/* ---- The flow fields (systems/nav3d_flow.c) --------------------------------------- */

/* Makes the CURRENT field the one leading to 'target': a kept one if there is
 * one, else a new one in the slot used longest ago, its search only begun. */
void nav3d_select(Nav3d *n, int target);

/* Goes on with the current field's search until 'node''s walk is final (so
 * nav3d_downhill from it is right), or the queue is empty (then a node not
 * reached is NAV3D_FAR), or the budget is spent. */
void nav3d_reach(Nav3d *n, int node);

/* Limits how many nodes the nav3d_reach calls from now on may take out, in
 * all (-1: no limit, as after a build). A game sets it each tick, so a search
 * across a big map is spread over a few ticks; nav3d_flow ignores it. */
void nav3d_budget(Nav3d *n, int nodes);

/* True once the current field's walk at 'node' is final: reached, or the
 * search is over (then NAV3D_FAR truly means "no way"). */
bool nav3d_known(const Nav3d *n, int node);

/* nav3d_select, then the whole search (every node's walk final). */
void nav3d_flow(Nav3d *n, int target);

/* The current field at 'node': metres of walk to the target (NAV3D_FAR: no
 * way, or no field yet). */
float nav3d_walk(const Nav3d *n, int node);

/* The flow's next node from 'node': the linked neighbour with the shortest
 * walk to the target. -1 if there is none (no way, or already there). */
int nav3d_downhill(const Nav3d *n, int node);

/* ---- Why not ---------------------------------------------------------------------- */
/* For a level tool, never for a tick: each asks the world again (traces,
 * floors) with the numbers the map was built with, and changes no rule.
 * 'w' is the world the map was built from; 'out' may be NULL. */

/* Why a body cannot stand in the column under 'feet', on the floor there
 * nearest the feet's height (NAV3D_WHY_NONE: it can; a node is there). */
Nav3dWhy nav3d_why_stand(const Nav3d *n, const Nav3dWorld *w, Vec3 feet, Nav3dReason *out);

/* Why 'node' has no link in direction 'd' (0 .. NAV3D_DIRS - 1): to the
 * node of that column nearest in height, or why nothing stands there.
 * NAV3D_WHY_NONE: it has the link. */
Nav3dWhy nav3d_why_link(const Nav3d *n, const Nav3dWorld *w, int node, int d, Nav3dReason *out);

/* True if 'to' (a body's feet) can be walked to from 'from'. False:
 * '*out' says where the map stops short of it and why: of all the steps
 * the map refuses from the nodes that CAN be reached, the one that would
 * end nearest 'to' (a doorway too low for the body, a stair too steep).
 * Uses the map's own queue (Nav3d.scratch), as nav3d_nearest_reachable. */
bool nav3d_why_unreached(Nav3d *n, const Nav3dWorld *w, int from, Vec3 to, Nav3dReason *out);

/* A reason as a line for a person, into 'text' ('size' bytes):
 * "at (0.25, 0.00, 3.25) towards (0.75, 0.00, 3.25): the headroom is too low (1.50 m, a body needs 1.82 m)". */
void nav3d_reason_text(const Nav3dReason *r, char *text, size_t size);
