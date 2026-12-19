/* =============================================================================
 * systems/nav3d.c: building and relinking the walking map, and finding nodes
 * on it (see nav3d.h)
 *
 * Building, in passes over the grid:
 *   1. NODES: in each column, every floor the world offers under the column's
 *      middle (Nav3dWorld.floors); the body's box is set down there (from a
 *      step above, so on stairs it lands on the higher step under its feet)
 *      and kept if it fits, stands on walkable ground and touches no
 *      forbidden spot.
 *   2. LINKS: each node and each node of the 4 columns E, NE, N and NW of it
 *      (the other 4 are those columns' own turn, so every pair is tried
 *      once): the box swept from one to the other at the higher one's height
 *      (or a step above the lower one, to step over a sill), then set down
 *      at the far end, both ways.
 *   3. BARRIERS: links that cross a barrier box are cut.
 *   4. EDGES: nodes that cannot walk level to all 8 neighbours.
 * Passes 1 and 2 go in BLOCKS of 16 x 16 columns, and the world is told each
 * block's area first (Nav3dWorld.region), so a world of many solids can trace
 * through the few near it. The blocks can be built a few at a time, one share
 * per tick (nav3d_build_begin, nav3d_build_step).
 * A RELINK (nav3d_relink_box) runs passes 2 to 4 again over the columns round
 * one box, for a barrier that came or went: the nodes stay.
 * The flow fields are in systems/nav3d_flow.c, the level tool's questions in
 * systems/nav3d_why.c, what the three share in systems/nav3d_internal.h.
 * ============================================================================= */
#include "systems/nav3d.h"
#include "systems/nav3d_internal.h"

#include <SDL3/SDL.h>

/* The method's own number (not design): a block's side, in columns. */
enum { BLOCK = 16 };

Nav3dConfig nav3d_config_default(void)
{
    return (Nav3dConfig){
        .lo_x = -32.0f, .lo_z = -32.0f, .hi_x = 32.0f, .hi_z = 32.0f,
        .cell = 0.5f, .cell_most = 1.0f,
        .half = { 0.4f, 0.9f, 0.4f },   /* a person-sized box: 0.8 m wide, 1.8 m tall */
        .step_height = 0.45f, .max_drop = 3.0f, .edge_cost = 1.0f,
        .max_slope_degrees = 45.0f, .forbidden_margin = 0.1f,
    };
}

/* The direction of a step of (dx, dz) columns (each -1..1), -1 for none. */
static int dir_of(int dx, int dz)
{
    for (int d = 0; d < NAV3D_DIRS; d++) {
        if (nav3d_dir_x(d) == dx && nav3d_dir_z(d) == dz) return d;
    }
    return -1;
}

static bool walkable(const Nav3d *n, Vec3 normal)
{
    return normal.y >= n->min_normal_y;
}

/* ---- The grid -------------------------------------------------------------- */

/* One axis of the grid: its first column's middle and how many columns,
 * covering lo..hi, or (when that is too many) the NAV3D_MAX_SIDE round 'keep'. */
static void grid_axis(float lo, float hi, float keep, float cell, float *first, int *side)
{
    int count = (int)SDL_ceilf((hi - lo) / cell);
    if (count > NAV3D_MAX_SIDE) {
        const float span = (float)NAV3D_MAX_SIDE * cell;
        lo = SDL_clamp(keep - span * 0.5f, lo, hi - span);
        count = NAV3D_MAX_SIDE;
    }
    *first = lo + cell * 0.5f;
    *side = SDL_max(count, 1);
}

/* The grid over the config's area. The columns stay cfg.cell wide; only an
 * area wider than NAV3D_MAX_SIDE columns makes them wider (up to cell_most). */
static void grid_setup(Nav3d *n)
{
    const Nav3dConfig *c = &n->cfg;
    const float widest = SDL_max(c->hi_x - c->lo_x, c->hi_z - c->lo_z);
    n->cell = SDL_clamp(widest / (float)NAV3D_MAX_SIDE, c->cell, c->cell_most);
    grid_axis(c->lo_x, c->hi_x, c->keep_x, n->cell, &n->x0, &n->side_x);
    grid_axis(c->lo_z, c->hi_z, c->keep_z, n->cell, &n->z0, &n->side_z);
}

Vec3 nav3d_pos(const Nav3d *n, int node)
{
    const NavNode3d *v = &n->nodes[node];
    const int cx = v->col % n->side_x, cz = v->col / n->side_x;
    return vec3(n->x0 + (float)cx * n->cell, v->y, n->z0 + (float)cz * n->cell);
}

/* ---- Pass 1: the nodes ------------------------------------------------------ */

/* Sets the box down at (x, z) onto the floor at 'top': from a step above
 * it, or (under a low roof) from just above. True, with the feet's height,
 * if it stands there on walkable ground clear of forbidden spots. */
bool nv_stand(const Nav3d *n, const Nav3dWorld *w, float x, float z, float top, float *feet, Nav3dWhy *why)
{
    const Vec3 half = n->cfg.half;
    const float lifts[2] = { n->cfg.step_height, NV_LIFT };
    const float m = n->cfg.forbidden_margin;
    Nav3dWhy reason = NAV3D_WHY_NO_ROOM;   /* what is said when the box starts inside something both times */
    for (int i = 0; i < 2; i++) {
        const Vec3 c = vec3(x, top + lifts[i] + half.y, z);
        Nav3dTrace t;
        w->trace(w->user, c, vec3_sub(c, vec3(0.0f, lifts[i] + NV_SAME_FLOOR, 0.0f)), half, &t);
        if (t.start_solid) continue;
        if (t.fraction >= 1.0f) {
            reason = NAV3D_WHY_NO_FLOOR;
        } else if (!walkable(n, t.normal)) {
            reason = NAV3D_WHY_STEEP;
        } else if (w->forbidden != NULL && w->forbidden(w->user, t.end, vec3_add(half, vec3(m, m, m)))) {
            reason = NAV3D_WHY_FORBIDDEN;
        } else {
            *feet = t.end.y - half.y;
            return true;
        }
        break;
    }
    if (why != NULL) *why = reason;
    return false;
}

static void build_column(Nav3d *n, const Nav3dWorld *w, int cx, int cz)
{
    const int col = cz * n->side_x + cx;
    const float x = n->x0 + (float)cx * n->cell, z = n->z0 + (float)cz * n->cell;
    n->col_first[col] = (Uint16)SDL_min(n->node_count, NAV3D_MAX_NODES - 1);
    n->col_count[col] = 0;
    /* The floors on offer, sorted lowest first (an insertion sort: there are few). */
    float tops[NAV3D_MAX_FLOORS];
    const int offered = w->floors(w->user, x, z, n->min_normal_y, tops, NAV3D_MAX_FLOORS);
    const int count = SDL_clamp(offered, 0, NAV3D_MAX_FLOORS);   /* (SDL_clamp is a macro: never a call inside it) */
    for (int i = 1; i < count; i++) {
        const float top = tops[i];
        int j = i;
        for (; j > 0 && tops[j - 1] > top; j--) tops[j] = tops[j - 1];
        tops[j] = top;
    }
    for (int i = 0; i < count; i++) {
        float feet;
        if (!nv_stand(n, w, x, z, tops[i], &feet, NULL)) continue;
        bool known = false;
        for (int k = 0; k < n->col_count[col]; k++) known = known || SDL_fabsf(n->nodes[n->col_first[col] + k].y - feet) < NV_SAME_FLOOR;
        if (known) continue;
        if (n->col_count[col] >= NAV3D_MAX_LAYERS || n->node_count >= NAV3D_MAX_NODES) {
            n->dropped++;
            continue;
        }
        /* Zeroed whole, then filled: assigning a compound literal sets the
         * fields but leaves the PADDING bytes (sizeof NavNode3d is 12 for 10
         * bytes of fields) unspecified, and Clang leaves there whatever was
         * in memory. Zeroed, two builds of one map are equal byte for byte. */
        NavNode3d *node = &n->nodes[n->node_count++];
        SDL_zerop(node);
        node->y   = feet;
        node->col = (Uint16)col;
        n->col_count[col]++;
    }
}

/* ---- Pass 2: the links ------------------------------------------------------ */

/* Sweeps the box from above a to above b: at the higher one's height, or
 * else a step above the lower one (over a sill). True, with the feet's
 * height it went at, if nothing was in the way. */
bool nv_sweep(const Nav3d *n, const Nav3dWorld *w, Vec3 a, Vec3 b, float *height)
{
    const Vec3 half = n->cfg.half;
    const float heights[2] = { SDL_max(a.y, b.y) + NV_LIFT, SDL_min(a.y, b.y) + n->cfg.step_height };
    for (int i = 0; i < 2; i++) {
        if (i == 1 && heights[1] <= heights[0]) break;
        const Vec3 from = vec3(a.x, heights[i] + half.y, a.z), to = vec3(b.x, heights[i] + half.y, b.z);
        Nav3dTrace t;
        w->trace(w->user, from, to, half, &t);
        if (!t.start_solid && t.fraction >= 1.0f) {
            *height = heights[i];
            return true;
        }
    }
    return false;
}

/* The box set down at 'at' from 'height' lands on the node there. */
bool nv_lands(const Nav3d *n, const Nav3dWorld *w, Vec3 at, float height)
{
    const Vec3 half = n->cfg.half;
    const Vec3 from = vec3(at.x, height + half.y, at.z);
    Nav3dTrace t;
    w->trace(w->user, from, vec3(at.x, at.y + half.y - NV_SAME_FLOOR, at.z), half, &t);
    return !t.start_solid && nv_absf(t.end.y - half.y - at.y) < NV_LANDS_WITHIN;
}

static void set_link(Nav3d *n, int from, int d, int to)
{
    NavNode3d *v = &n->nodes[from];
    const int layer = to - n->col_first[n->nodes[to].col];
    v->links |= (Uint8)(1u << d);
    v->link_layer |= (Uint16)(layer << (2 * d));
}

/* Tries the walk between node u and node v (v in direction d from u), both ways. */
static void link_pair(Nav3d *n, const Nav3dWorld *w, int u, int v, int d)
{
    const NavNode3d *a = &n->nodes[u], *b = &n->nodes[v];
    const float dy = b->y - a->y, step = n->cfg.step_height, drop = n->cfg.max_drop;
    const bool a_to_b = dy <= step && -dy <= drop && !(a->links & (1u << d));
    const bool b_to_a = -dy <= step && dy <= drop && !(b->links & (1u << nav3d_opposite(d)));
    if (!a_to_b && !b_to_a) return;
    const Vec3 pa = nav3d_pos(n, u), pb = nav3d_pos(n, v);
    float height;
    if (!nv_sweep(n, w, pa, pb, &height)) return;
    /* Level with each other (most pairs): swept clear at their height, the box is already on both. */
    const bool level = nv_absf(dy) <= NV_LIFT && height <= SDL_max(a->y, b->y) + NV_LIFT;
    if (a_to_b && (level || nv_lands(n, w, pb, height))) set_link(n, u, d, v);
    if (b_to_a && (level || nv_lands(n, w, pa, height))) set_link(n, v, nav3d_opposite(d), u);
}

/* Every node of column 'col' with every node of 'other', the column in
 * direction d (0 .. 3) from it: lower layers first, as the build tries them
 * (a node's link in a direction goes to the first layer that can be walked
 * to, so the order is part of the map). */
static void link_columns(Nav3d *n, const Nav3dWorld *w, int col, int other, int d)
{
    for (int i = 0; i < n->col_count[col]; i++) {
        for (int j = 0; j < n->col_count[other]; j++) link_pair(n, w, n->col_first[col] + i, n->col_first[other] + j, d);
    }
}

static void link_column(Nav3d *n, const Nav3dWorld *w, int cx, int cz)
{
    const int col = cz * n->side_x + cx;
    for (int d = 0; d < NAV3D_DIRS / 2; d++) {
        const int ox = cx + nav3d_dir_x(d), oz = cz + nav3d_dir_z(d);
        if (nv_column_inside(n, ox, oz)) link_columns(n, w, col, oz * n->side_x + ox, d);
    }
}

/* ---- Building ---------------------------------------------------------------- */

typedef void (*ColumnPass)(Nav3d *n, const Nav3dWorld *w, int cx, int cz);

/* How many blocks of BLOCK x BLOCK columns cover the grid. */
static int block_count(const Nav3d *n)
{
    return ((n->side_x + BLOCK - 1) / BLOCK) * ((n->side_z + BLOCK - 1) / BLOCK);
}

/* Runs one pass over block number 'block' of the grid (counted along x,
 * then z), first telling the world the area its questions will stay in. */
static void run_block(Nav3d *n, const Nav3dWorld *w, ColumnPass pass, int block)
{
    /* A block's area: within reach of a box in it or its neighbours. */
    const float reach = n->cfg.half.x + n->cell * 1.5f;
    const int across = (n->side_x + BLOCK - 1) / BLOCK;
    const int bx = (block % across) * BLOCK, bz = (block / across) * BLOCK;
    const int ex = SDL_min(bx + BLOCK, n->side_x), ez = SDL_min(bz + BLOCK, n->side_z);
    if (w->region != NULL) {
        w->region(w->user, n->x0 + (float)bx * n->cell - reach, n->z0 + (float)bz * n->cell - reach,
                  n->x0 + (float)(ex - 1) * n->cell + reach, n->z0 + (float)(ez - 1) * n->cell + reach);
    }
    for (int cz = bz; cz < ez; cz++) {
        for (int cx = bx; cx < ex; cx++) pass(n, w, cx, cz);
    }
}

/* Pass 4: node u is an EDGE if it cannot walk level (within a step) to all 8
 * round it. It depends on u's own links and its neighbours' heights alone. */
static void mark_edge(Nav3d *n, int u)
{
    NavNode3d *v = &n->nodes[u];
    int level = 0;
    for (int d = 0; d < NAV3D_DIRS; d++) {
        if (v->links & (1u << d)) level += nv_absf(n->nodes[nav3d_link_target(n, u, d)].y - v->y) <= n->cfg.step_height;
    }
    v->flags = (Uint8)((v->flags & ~NAV3D_EDGE) | (level < NAV3D_DIRS ? NAV3D_EDGE : 0));
}

/* True if the walk from a to b (feet, seen from above) passes through the
 * box lo..hi in x and z: the segment clipped by the box's two slabs. */
static bool walk_crosses(Vec3 a, Vec3 b, Vec3 lo, Vec3 hi)
{
    float t0 = 0.0f, t1 = 1.0f;
    const float from[2] = { a.x, a.z }, way[2] = { b.x - a.x, b.z - a.z };
    const float box_lo[2] = { lo.x, lo.z }, box_hi[2] = { hi.x, hi.z };
    for (int k = 0; k < 2; k++) {
        if (nv_absf(way[k]) < 1e-6f) {
            if (from[k] < box_lo[k] || from[k] > box_hi[k]) return false;   /* beside it all the way */
            continue;
        }
        float e0 = (box_lo[k] - from[k]) / way[k], e1 = (box_hi[k] - from[k]) / way[k];
        if (e0 > e1) {
            const float swap = e0;
            e0 = e1;
            e1 = swap;
        }
        t0 = SDL_max(t0, e0);
        t1 = SDL_min(t1, e1);
        if (t0 > t1) return false;
    }
    return true;
}

/* Cuts node u's links whose walk passes through the box lo..hi (see cut_barriers). */
static void cut_links_through(Nav3d *n, int u, Vec3 lo, Vec3 hi)
{
    NavNode3d *v = &n->nodes[u];
    const Vec3 half = n->cfg.half;
    for (int d = 0; d < NAV3D_DIRS; d++) {
        if (!(v->links & (1u << d))) continue;
        const Vec3 a = nav3d_pos(n, u), b = nav3d_pos(n, nav3d_link_target(n, u, d));
        const float bottom = SDL_min(a.y, b.y), top = SDL_max(a.y, b.y) + half.y * 2.0f;
        if (top < lo.y || bottom > hi.y || !walk_crosses(a, b, lo, hi)) continue;
        v->links &= (Uint8)~(1u << d);
    }
}

/* A rectangle of columns, x0..x1 by z0..z1, clipped to the grid (empty when
 * x0 > x1 or z0 > z1). */
typedef struct NvColumns {
    int x0, z0, x1, z1;
} NvColumns;

/* The columns round a box (lo..hi, already grown by the body's half width)
 * whose links may cross it: a link joins a column to a neighbour, so a walk
 * that enters the box starts at most a column (and a rounding) outside it;
 * two columns of margin keep every such link. The build's cuts and a relink
 * use this one rule, so they look at the same columns to the last rounding. */
static NvColumns columns_round(const Nav3d *n, Vec3 lo, Vec3 hi)
{
    return (NvColumns){ SDL_max(nv_column_x(n, lo.x) - 2, 0), SDL_max(nv_column_z(n, lo.z) - 2, 0),
                        SDL_min(nv_column_x(n, hi.x) + 2, n->side_x - 1), SDL_min(nv_column_z(n, hi.z) + 2, n->side_z - 1) };
}

/* Barrier k's box grown by the body's half width, if it is one now. */
static bool barrier_grown(const Nav3d *n, const Nav3dWorld *w, int k, Vec3 *lo, Vec3 *hi)
{
    if (!w->barrier(w->user, k, lo, hi)) return false;
    const Vec3 half = n->cfg.half;
    *lo = vec3_sub(*lo, vec3(half.x, 0.0f, half.z));
    *hi = vec3_add(*hi, vec3(half.x, 0.0f, half.z));
    return true;
}

/* Pass 3: every link whose walk passes through a barrier box, grown by the
 * body's half width, is cut (a locked door that opens only for the player is
 * a wall to every walker that follows the map, until the game relinks it:
 * nav3d_relink_box). Only the columns round each box (columns_round), and of
 * them only those inside 'within', are looked at. Each cut depends on the
 * link's own two ends alone, so the order the nodes are visited in does not
 * change the map. A level of many locked doors then costs a few columns a
 * door, not the whole map a door. */
static void cut_barriers(Nav3d *n, const Nav3dWorld *w, NvColumns within)
{
    if (w->barrier == NULL) return;
    for (int k = 0; k < w->barrier_count; k++) {
        Vec3 lo, hi;
        if (!barrier_grown(n, w, k, &lo, &hi)) continue;
        const NvColumns r = columns_round(n, lo, hi);
        for (int cz = SDL_max(r.z0, within.z0); cz <= SDL_min(r.z1, within.z1); cz++) {
            for (int cx = SDL_max(r.x0, within.x0); cx <= SDL_min(r.x1, within.x1); cx++) {
                const int col = cz * n->side_x + cx;
                for (int i = 0; i < n->col_count[col]; i++) cut_links_through(n, n->col_first[col] + i, lo, hi);
            }
        }
    }
}

/* Pass 4 over the columns of 'r'. */
static void mark_edges(Nav3d *n, NvColumns r)
{
    for (int cz = r.z0; cz <= r.z1; cz++) {
        for (int cx = r.x0; cx <= r.x1; cx++) {
            const int col = cz * n->side_x + cx;
            for (int i = 0; i < n->col_count[col]; i++) mark_edge(n, n->col_first[col] + i);
        }
    }
}

/* Every column of the grid. */
static NvColumns whole_grid(const Nav3d *n)
{
    return (NvColumns){ 0, 0, n->side_x - 1, n->side_z - 1 };
}

void nav3d_build_map_begin(Nav3d *n, const Nav3dConfig *cfg)
{
    n->built = false;
    n->cfg = cfg != NULL ? *cfg : nav3d_config_default();   /* a copy: the caller's may go */
    n->min_normal_y = SDL_cosf(n->cfg.max_slope_degrees * SDL_PI_F / 180.0f);
    n->node_count = 0;
    n->dropped = 0;
    SDL_memset(n->seen, 0, sizeof n->seen);
    grid_setup(n);
    n->build_step = 0;
    n->build_steps = 2 * block_count(n);   /* every block's nodes, then every block's links */
}

void nav3d_build_begin(Nav3d *n, const Nav3dConfig *cfg)
{
    nav3d_build_map_begin(n, cfg);
    nav3d_search_reset(n);   /* no field, no queue: the searches begin again on the new map */
}

bool nav3d_build_step(Nav3d *n, const Nav3dWorld *w, int blocks)
{
    if (n->built) return true;
    const int per_pass = block_count(n);
    /* The same blocks in the same order as a build in one go: the same map. */
    for (; blocks > 0 && n->build_step < n->build_steps; blocks--, n->build_step++) {
        const bool nodes = n->build_step < per_pass;
        run_block(n, w, nodes ? build_column : link_column, nodes ? n->build_step : n->build_step - per_pass);
    }
    if (n->build_step < n->build_steps) return false;
    cut_barriers(n, w, whole_grid(n));   /* once the links are all made */
    mark_edges(n, whole_grid(n));
    n->built = true;
    return true;
}

void nav3d_build(Nav3d *n, const Nav3dConfig *cfg, const Nav3dWorld *w)
{
    nav3d_build_begin(n, cfg);
    nav3d_build_step(n, w, n->build_steps);
}

void nav3d_build_map(Nav3d *n, const Nav3dConfig *cfg, const Nav3dWorld *w)
{
    nav3d_build_map_begin(n, cfg);
    nav3d_build_step(n, w, n->build_steps);
}

/* ---- Relinking round a box --------------------------------------------------------- */

/* Forgets every link between column 'col' and 'other' (in direction d from
 * it), both ways: the bits and the layers, so the pair is as a build finds
 * it before it links them. */
static void unlink_columns(Nav3d *n, int col, int other, int d)
{
    const int back = nav3d_opposite(d);
    for (int i = 0; i < n->col_count[col]; i++) {
        NavNode3d *v = &n->nodes[n->col_first[col] + i];
        v->links &= (Uint8)~(1u << d);
        v->link_layer &= (Uint16)~(3u << (2 * d));
    }
    for (int j = 0; j < n->col_count[other]; j++) {
        NavNode3d *v = &n->nodes[n->col_first[other] + j];
        v->links &= (Uint8)~(1u << back);
        v->link_layer &= (Uint16)~(3u << (2 * back));
    }
}

static bool columns_hold(NvColumns r, int cx, int cz)
{
    return cx >= r.x0 && cx <= r.x1 && cz >= r.z0 && cz <= r.z1;
}

/* WHY IT GIVES THE BUILD'S MAP. Let R be the columns round the box
 * (columns_round), and RING R and the columns next to it.
 *   - Every link whose walk, or whose swept box, meets the box joins two
 *     columns of R (columns_round's own argument), so a link with an end
 *     outside R is the same as before; the pairs of columns with an end in R
 *     (all inside RING) are made again, each pair as the build makes it
 *     (link_columns: the same pairs, layers in the same order).
 *   - The cuts: each link is cut by the barriers it crosses, now. Every
 *     barrier is looked at, but only in RING: links further away were not
 *     made again and still carry the right cuts (a barrier that changed is
 *     inside the box, and none of them crosses it).
 *   - The edge flags depend on a node's own links: only RING's can change.
 * So R and RING hold every change; the flow fields that met a node of RING
 * are made new (nv_fields_relinked). */
void nav3d_relink_box(Nav3d *n, const Nav3dWorld *w, Vec3 lo, Vec3 hi)
{
    if (!n->built) return;   /* a build under way reads the barriers when it ends */
    const Vec3 half = n->cfg.half;
    const NvColumns r = columns_round(n, vec3_sub(lo, vec3(half.x, 0.0f, half.z)), vec3_add(hi, vec3(half.x, 0.0f, half.z)));
    if (r.x0 > r.x1 || r.z0 > r.z1) return;   /* the box is off the grid */
    const NvColumns ring = { SDL_max(r.x0 - 1, 0), SDL_max(r.z0 - 1, 0), SDL_min(r.x1 + 1, n->side_x - 1), SDL_min(r.z1 + 1, n->side_z - 1) };
    if (w->region != NULL) {   /* the area the traces stay in, as run_block says it */
        const float reach = half.x + n->cell * 1.5f;
        w->region(w->user, n->x0 + (float)ring.x0 * n->cell - reach, n->z0 + (float)ring.z0 * n->cell - reach,
                  n->x0 + (float)ring.x1 * n->cell + reach, n->z0 + (float)ring.z1 * n->cell + reach);
    }
    for (int cz = ring.z0; cz <= ring.z1; cz++) {
        for (int cx = ring.x0; cx <= ring.x1; cx++) {
            for (int d = 0; d < NAV3D_DIRS / 2; d++) {
                const int ox = cx + nav3d_dir_x(d), oz = cz + nav3d_dir_z(d);
                if (!nv_column_inside(n, ox, oz) || !(columns_hold(r, cx, cz) || columns_hold(r, ox, oz))) continue;
                const int col = cz * n->side_x + cx, other = oz * n->side_x + ox;
                unlink_columns(n, col, other, d);
                link_columns(n, w, col, other, d);
            }
        }
    }
    cut_barriers(n, w, ring);
    mark_edges(n, ring);
    nv_fields_relinked(n, ring.x0, ring.z0, ring.x1, ring.z1);
}

/* ---- Finding nodes ---------------------------------------------------------------- */

/* In column (cx, cz): the highest node from 'below' under the feet to a step above them. */
static int find_in_column(const Nav3d *n, int cx, int cz, Vec3 feet, float below)
{
    if (!nv_column_inside(n, cx, cz)) return -1;
    const int col = cz * n->side_x + cx;
    int best = -1;
    for (int i = 0; i < n->col_count[col]; i++) {
        const int u = n->col_first[col] + i;
        const float y = n->nodes[u].y;
        if (y > feet.y + n->cfg.step_height || y < feet.y - below) continue;
        if (best < 0 || y > n->nodes[best].y) best = u;
    }
    return best;
}

int nav3d_find(const Nav3d *n, Vec3 feet, float below)
{
    if (!n->built) return -1;
    const int cx = nv_column_x(n, feet.x), cz = nv_column_z(n, feet.z);
    const int own = find_in_column(n, cx, cz, feet, below);
    if (own >= 0) return own;
    int best = -1;
    float nearest = 0.0f;
    for (int d = 0; d < NAV3D_DIRS; d++) {
        const int u = find_in_column(n, cx + nav3d_dir_x(d), cz + nav3d_dir_z(d), feet, below);
        if (u < 0) continue;
        const Vec3 p = nav3d_pos(n, u);
        const float dist = (p.x - feet.x) * (p.x - feet.x) + (p.z - feet.z) * (p.z - feet.z);
        if (best < 0 || dist < nearest) {
            best = u;
            nearest = dist;
        }
    }
    return best;
}

bool nav3d_line(const Nav3d *n, int from_node, Vec3 from, Vec3 to, int to_node)
{
    if (!n->built || from_node < 0) return false;
    const float dx = to.x - from.x, dz = to.z - from.z;
    const int steps = SDL_min((int)SDL_ceilf(SDL_sqrtf(dx * dx + dz * dz) / (n->cell * 0.25f)), 4096);
    int cur = from_node;
    int ccx = n->nodes[cur].col % n->side_x, ccz = n->nodes[cur].col / n->side_x;
    for (int i = 1; i <= steps; i++) {
        const float f = (float)i / (float)steps;
        const int cx = nv_column_x(n, from.x + dx * f), cz = nv_column_z(n, from.z + dz * f);
        if (cx == ccx && cz == ccz) continue;
        const int d = dir_of(cx - ccx, cz - ccz);
        if (d < 0 || !(n->nodes[cur].links & (1u << d))) return false;
        cur = nav3d_link_target(n, cur, d);
        ccx = cx;
        ccz = cz;
    }
    return to_node < 0 || cur == to_node;
}

static float node_distance2(const Nav3d *n, int node, Vec3 p)
{
    const Vec3 q = nav3d_pos(n, node);
    return (q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y) + (q.z - p.z) * (q.z - p.z);
}

int nav3d_nearest(const Nav3d *n, Vec3 pos, float radius)
{
    if (!n->built) return -1;
    const int cx = nv_column_x(n, pos.x), cz = nv_column_z(n, pos.z), r = (int)SDL_ceilf(radius / n->cell);
    int best = -1;
    float least = radius * radius;
    for (int z = cz - r; z <= cz + r; z++) {
        for (int x = cx - r; x <= cx + r; x++) {
            if (!nv_column_inside(n, x, z)) continue;
            const int col = z * n->side_x + x;
            for (int i = 0; i < n->col_count[col]; i++) {
                const int u = n->col_first[col] + i;
                if (n->nodes[u].y > pos.y + n->cfg.step_height) continue;
                const float d = node_distance2(n, u, pos);
                if (d < least) {
                    best = u;
                    least = d;
                }
            }
        }
    }
    return best;
}

/* A breadth-first walk over the links from 'from': scratch[] is the queue
 * of nodes to visit, seen[] marks those already queued (cleared again at
 * the end, for the next call). */
int nav3d_nearest_reachable(Nav3d *n, int from, Vec3 to)
{
    if (!n->built || from < 0) return -1;
    int head = 0, tail = 0, best = from;
    float least = node_distance2(n, from, to);
    n->scratch[tail++] = (Uint16)from;
    n->seen[from] = 1;
    while (head < tail) {
        const int u = n->scratch[head++];
        const float d = node_distance2(n, u, to);
        if (d < least) {
            best = u;
            least = d;
        }
        for (int dir = 0; dir < NAV3D_DIRS; dir++) {
            if (!(n->nodes[u].links & (1u << dir))) continue;
            const int v = nav3d_link_target(n, u, dir);
            if (n->seen[v]) continue;
            n->seen[v] = 1;
            n->scratch[tail++] = (Uint16)v;
        }
    }
    for (int i = 0; i < tail; i++) n->seen[n->scratch[i]] = 0;
    return best;
}
