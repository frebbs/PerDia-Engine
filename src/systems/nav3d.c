/* =============================================================================
 * systems/nav3d.c: building the walking map, and finding nodes on it (see nav3d.h)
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
 * The flow fields are in systems/nav3d_flow.c.
 * ============================================================================= */
#include "systems/nav3d.h"

#include <SDL3/SDL.h>

/* The method's own numbers (not design): */
enum { BLOCK = 16 };
static const float LIFT = 0.02f;            /* the box is swept this far above the floor */
static const float THIN = 0.01f;            /* half the height of the slab a level tool's questions probe with */
static const float SAME_FLOOR = 0.1f;       /* two floors in a column nearer than this are one */
static const float LANDS_WITHIN = 0.08f;    /* a box set down this near a node's height has reached it */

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

/* |x|, inline (SDL_fabsf is a call into the SDL library: the build makes
 * millions of these). */
static inline float absf(float x)
{
    return x < 0.0f ? -x : x;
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

static int column_x(const Nav3d *n, float x)
{
    return (int)SDL_floorf((x - n->x0) / n->cell + 0.5f);
}

static int column_z(const Nav3d *n, float z)
{
    return (int)SDL_floorf((z - n->z0) / n->cell + 0.5f);
}

static bool column_inside(const Nav3d *n, int cx, int cz)
{
    return cx >= 0 && cz >= 0 && cx < n->side_x && cz < n->side_z;
}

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
static bool stand(const Nav3d *n, const Nav3dWorld *w, float x, float z, float top, float *feet, Nav3dWhy *why)
{
    const Vec3 half = n->cfg.half;
    const float lifts[2] = { n->cfg.step_height, LIFT };
    const float m = n->cfg.forbidden_margin;
    Nav3dWhy reason = NAV3D_WHY_NO_ROOM;   /* what is said when the box starts inside something both times */
    for (int i = 0; i < 2; i++) {
        const Vec3 c = vec3(x, top + lifts[i] + half.y, z);
        Nav3dTrace t;
        w->trace(w->user, c, vec3_sub(c, vec3(0.0f, lifts[i] + SAME_FLOOR, 0.0f)), half, &t);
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
        if (!stand(n, w, x, z, tops[i], &feet, NULL)) continue;
        bool known = false;
        for (int k = 0; k < n->col_count[col]; k++) known = known || SDL_fabsf(n->nodes[n->col_first[col] + k].y - feet) < SAME_FLOOR;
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
static bool sweep(const Nav3d *n, const Nav3dWorld *w, Vec3 a, Vec3 b, float *height)
{
    const Vec3 half = n->cfg.half;
    const float heights[2] = { SDL_max(a.y, b.y) + LIFT, SDL_min(a.y, b.y) + n->cfg.step_height };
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
static bool lands(const Nav3d *n, const Nav3dWorld *w, Vec3 at, float height)
{
    const Vec3 half = n->cfg.half;
    const Vec3 from = vec3(at.x, height + half.y, at.z);
    Nav3dTrace t;
    w->trace(w->user, from, vec3(at.x, at.y + half.y - SAME_FLOOR, at.z), half, &t);
    return !t.start_solid && absf(t.end.y - half.y - at.y) < LANDS_WITHIN;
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
    if (!sweep(n, w, pa, pb, &height)) return;
    /* Level with each other (most pairs): swept clear at their height, the box is already on both. */
    const bool level = absf(dy) <= LIFT && height <= SDL_max(a->y, b->y) + LIFT;
    if (a_to_b && (level || lands(n, w, pb, height))) set_link(n, u, d, v);
    if (b_to_a && (level || lands(n, w, pa, height))) set_link(n, v, nav3d_opposite(d), u);
}

static void link_column(Nav3d *n, const Nav3dWorld *w, int cx, int cz)
{
    const int col = cz * n->side_x + cx;
    for (int d = 0; d < NAV3D_DIRS / 2; d++) {
        const int ox = cx + nav3d_dir_x(d), oz = cz + nav3d_dir_z(d);
        if (!column_inside(n, ox, oz)) continue;
        const int other = oz * n->side_x + ox;
        for (int i = 0; i < n->col_count[col]; i++) {
            for (int j = 0; j < n->col_count[other]; j++) {
                link_pair(n, w, n->col_first[col] + i, n->col_first[other] + j, d);
            }
        }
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

/* Pass 4: a node that cannot walk level (within a step) to all 8 round it. */
static void mark_edges(Nav3d *n)
{
    for (int u = 0; u < n->node_count; u++) {
        NavNode3d *v = &n->nodes[u];
        int level = 0;
        for (int d = 0; d < NAV3D_DIRS; d++) {
            if (v->links & (1u << d)) level += absf(n->nodes[nav3d_link_target(n, u, d)].y - v->y) <= n->cfg.step_height;
        }
        if (level < NAV3D_DIRS) v->flags |= NAV3D_EDGE;
    }
}

/* True if the walk from a to b (feet, seen from above) passes through the
 * box lo..hi in x and z: the segment clipped by the box's two slabs. */
static bool walk_crosses(Vec3 a, Vec3 b, Vec3 lo, Vec3 hi)
{
    float t0 = 0.0f, t1 = 1.0f;
    const float from[2] = { a.x, a.z }, way[2] = { b.x - a.x, b.z - a.z };
    const float box_lo[2] = { lo.x, lo.z }, box_hi[2] = { hi.x, hi.z };
    for (int k = 0; k < 2; k++) {
        if (absf(way[k]) < 1e-6f) {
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

/* Pass 3: every link whose walk passes through a barrier box, grown by the
 * body's half width, is cut, for good (a locked door that opens only for
 * the player is a wall to every walker that follows the map). */
static void cut_barriers(Nav3d *n, const Nav3dWorld *w)
{
    if (w->barrier == NULL) return;
    const Vec3 half = n->cfg.half;
    for (int k = 0; k < w->barrier_count; k++) {
        Vec3 lo, hi;
        if (!w->barrier(w->user, k, &lo, &hi)) continue;
        lo = vec3_sub(lo, vec3(half.x, 0.0f, half.z));
        hi = vec3_add(hi, vec3(half.x, 0.0f, half.z));
        for (int u = 0; u < n->node_count; u++) {
            NavNode3d *v = &n->nodes[u];
            for (int d = 0; d < NAV3D_DIRS; d++) {
                if (!(v->links & (1u << d))) continue;
                const Vec3 a = nav3d_pos(n, u), b = nav3d_pos(n, nav3d_link_target(n, u, d));
                const float bottom = SDL_min(a.y, b.y), top = SDL_max(a.y, b.y) + half.y * 2.0f;
                if (top < lo.y || bottom > hi.y || !walk_crosses(a, b, lo, hi)) continue;
                v->links &= (Uint8)~(1u << d);
            }
        }
    }
}

void nav3d_build_begin(Nav3d *n, const Nav3dConfig *cfg)
{
    n->built = false;
    n->cfg = cfg != NULL ? *cfg : nav3d_config_default();   /* a copy: the caller's may go */
    n->min_normal_y = SDL_cosf(n->cfg.max_slope_degrees * SDL_PI_F / 180.0f);
    n->node_count = 0;
    n->dropped = 0;
    n->flow_target = -1;
    n->flow_slot = 0;
    n->flow_clock = 0;
    for (int s = 0; s < NAV3D_FLOW_SLOTS; s++) {
        n->flow_targets[s] = -1;
        n->flow_used[s] = 0;
        n->heap_count[s] = 0;
    }
    SDL_memset(n->seen, 0, sizeof n->seen);
    n->search_budget = -1;
    grid_setup(n);
    n->build_step = 0;
    n->build_steps = 2 * block_count(n);   /* every block's nodes, then every block's links */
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
    cut_barriers(n, w);   /* once the links are all made */
    mark_edges(n);
    n->built = true;
    return true;
}

void nav3d_build(Nav3d *n, const Nav3dConfig *cfg, const Nav3dWorld *w)
{
    nav3d_build_begin(n, cfg);
    nav3d_build_step(n, w, n->build_steps);
}

/* ---- Finding nodes ---------------------------------------------------------------- */

/* In column (cx, cz): the highest node from 'below' under the feet to a step above them. */
static int find_in_column(const Nav3d *n, int cx, int cz, Vec3 feet, float below)
{
    if (!column_inside(n, cx, cz)) return -1;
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
    const int cx = column_x(n, feet.x), cz = column_z(n, feet.z);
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
        const int cx = column_x(n, from.x + dx * f), cz = column_z(n, from.z + dz * f);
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
    const int cx = column_x(n, pos.x), cz = column_z(n, pos.z), r = (int)SDL_ceilf(radius / n->cell);
    int best = -1;
    float least = radius * radius;
    for (int z = cz - r; z <= cz + r; z++) {
        for (int x = cx - r; x <= cx + r; x++) {
            if (!column_inside(n, x, z)) continue;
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

/* ---- Why not: questions a level tool asks ------------------------------------- */

/* The room over the floor 'top' at (x, z): how far up a thin slab as wide
 * as the body goes before it meets something ('limit' if nothing does), or
 * -1 if it starts inside a solid (a wall stands within the body's width). */
static float headroom(const Nav3d *n, const Nav3dWorld *w, float x, float z, float top, float limit)
{
    const Vec3 slab = vec3(n->cfg.half.x, THIN, n->cfg.half.z);
    Nav3dTrace t;
    w->trace(w->user, vec3(x, top + LIFT + THIN, z), vec3(x, top + limit, z), slab, &t);
    if (t.start_solid) return -1.0f;
    return t.fraction >= 1.0f ? limit : t.end.y + THIN - top;
}

/* Tells the world the area the next traces stay in, as a build does. */
static void why_region(const Nav3d *n, const Nav3dWorld *w, Vec3 a, Vec3 b)
{
    const float pad = n->cell + n->cfg.half.x + n->cfg.half.z;
    if (w->region != NULL) w->region(w->user, SDL_min(a.x, b.x) - pad, SDL_min(a.z, b.z) - pad, SDL_max(a.x, b.x) + pad, SDL_max(a.z, b.z) + pad);
}

Nav3dWhy nav3d_why_stand(const Nav3d *n, const Nav3dWorld *w, Vec3 feet, Nav3dReason *out)
{
    Nav3dReason local;   /* so the code below always has somewhere to write */
    if (out == NULL) out = &local;
    *out = (Nav3dReason){ .why = NAV3D_WHY_OUTSIDE, .at = feet, .towards = feet };
    /* An unbuilt map has no grid (its cell is 0, and 0 / 0 makes no column), so it is asked first. */
    if (!n->built) return out->why;
    const int cx = column_x(n, feet.x), cz = column_z(n, feet.z);
    if (!column_inside(n, cx, cz)) return out->why;
    const float x = n->x0 + (float)cx * n->cell, z = n->z0 + (float)cz * n->cell;
    out->at = out->towards = vec3(x, feet.y, z);
    why_region(n, w, out->at, out->at);
    /* The floor asked about: of those on offer in the column, the nearest to the feet. */
    float tops[NAV3D_MAX_FLOORS];
    const int offered = w->floors(w->user, x, z, n->min_normal_y, tops, NAV3D_MAX_FLOORS);
    const int count = SDL_clamp(offered, 0, NAV3D_MAX_FLOORS);
    out->why = NAV3D_WHY_NO_FLOOR;
    if (count == 0) return out->why;
    float top = tops[0];
    for (int i = 1; i < count; i++) {
        if (absf(tops[i] - feet.y) < absf(top - feet.y)) top = tops[i];
    }
    out->at.y = out->towards.y = top;
    float stood = 0.0f;
    if (stand(n, w, x, z, top, &stood, &out->why)) {
        out->why = NAV3D_WHY_NONE;
        return out->why;
    }
    if (out->why == NAV3D_WHY_NO_ROOM) {
        /* The roof, or a wall? A body needs its height (and the sliver it is held above the floor). */
        const float need = n->cfg.half.y * 2.0f + LIFT, room = headroom(n, w, x, z, top, need + n->cfg.step_height + 1.0f);
        if (room >= 0.0f && room < need) *out = (Nav3dReason){ NAV3D_WHY_HEADROOM, out->at, out->towards, room, need };
    }
    return out->why;
}

/* Why the sweep from a to b found something in the way: the roof (a thin
 * slab at the feet's height goes through) or a wall. */
static void why_swept(const Nav3d *n, const Nav3dWorld *w, Vec3 a, Vec3 b, Nav3dReason *out)
{
    const Vec3 slab = vec3(n->cfg.half.x, THIN, n->cfg.half.z);
    const float base = SDL_max(a.y, b.y), need = n->cfg.half.y * 2.0f + LIFT, limit = need + n->cfg.step_height + 1.0f;
    Nav3dTrace t;
    w->trace(w->user, vec3(a.x, base + LIFT + THIN, a.z), vec3(b.x, base + LIFT + THIN, b.z), slab, &t);
    out->why = NAV3D_WHY_BLOCKED;
    if (t.start_solid || t.fraction < 1.0f) return;
    /* The lowest roof over the walk: at its two ends and its middle. */
    float room = limit;
    for (int i = 0; i <= 2; i++) {
        const Vec3 at = vec3_lerp(a, b, (float)i * 0.5f);
        room = SDL_min(room, SDL_max(headroom(n, w, at.x, at.z, base, limit), 0.0f));
    }
    if (room >= need) return;   /* the feet pass and so would a body: something thin, then */
    out->why = NAV3D_WHY_HEADROOM;
    out->have = room;
    out->need = need;
}

Nav3dWhy nav3d_why_link(const Nav3d *n, const Nav3dWorld *w, int node, int d, Nav3dReason *out)
{
    Nav3dReason local;
    if (out == NULL) out = &local;
    *out = (Nav3dReason){ .why = NAV3D_WHY_OUTSIDE };
    if (!n->built || node < 0 || node >= n->node_count || d < 0 || d >= NAV3D_DIRS) return out->why;
    const NavNode3d *a = &n->nodes[node];
    const Vec3 pa = nav3d_pos(n, node);
    const int ox = a->col % n->side_x + nav3d_dir_x(d), oz = a->col / n->side_x + nav3d_dir_z(d);
    out->at = pa;
    out->towards = vec3(pa.x + (float)nav3d_dir_x(d) * n->cell, pa.y, pa.z + (float)nav3d_dir_z(d) * n->cell);
    if (a->links & (1u << d)) {
        out->why = NAV3D_WHY_NONE;
        return out->why;
    }
    if (!column_inside(n, ox, oz)) return out->why;
    const int other = oz * n->side_x + ox;
    if (n->col_count[other] == 0) {
        /* Nowhere to stand there: say why (the reason keeps this node as its 'at'). */
        Nav3dReason there;
        (void)nav3d_why_stand(n, w, out->towards, &there);
        *out = (Nav3dReason){ there.why == NAV3D_WHY_NONE ? NAV3D_WHY_BLOCKED : there.why, pa, there.at, there.have, there.need };
        return out->why;
    }
    int v = n->col_first[other];   /* the node there nearest in height */
    for (int i = 1; i < n->col_count[other]; i++) {
        if (absf(n->nodes[n->col_first[other] + i].y - a->y) < absf(n->nodes[v].y - a->y)) v = n->col_first[other] + i;
    }
    const Vec3 pb = nav3d_pos(n, v);
    const float dy = pb.y - pa.y;
    out->towards = pb;
    why_region(n, w, pa, pb);
    float height = 0.0f;
    if (dy > n->cfg.step_height) {
        *out = (Nav3dReason){ NAV3D_WHY_RISE, pa, pb, dy, n->cfg.step_height };
    } else if (-dy > n->cfg.max_drop) {
        *out = (Nav3dReason){ NAV3D_WHY_DROP, pa, pb, -dy, n->cfg.max_drop };
    } else if (!sweep(n, w, pa, pb, &height)) {
        why_swept(n, w, pa, pb, out);
    } else if (!(absf(dy) <= LIFT && height <= SDL_max(pa.y, pb.y) + LIFT) && !lands(n, w, pb, height)) {
        out->why = NAV3D_WHY_BLOCKED;
    } else {
        out->why = NAV3D_WHY_BARRIER;   /* the walk itself is free: a barrier cut the link */
    }
    return out->why;
}

bool nav3d_why_unreached(Nav3d *n, const Nav3dWorld *w, int from, Vec3 to, Nav3dReason *out)
{
    Nav3dReason local;
    if (out == NULL) out = &local;
    *out = (Nav3dReason){ .why = NAV3D_WHY_OUTSIDE, .at = to, .towards = to };
    if (!n->built || from < 0 || from >= n->node_count) return false;
    const int target = nav3d_find(n, to, n->cfg.step_height);
    if (target < 0) {
        /* Nowhere to stand at the place itself. */
        if (nav3d_why_stand(n, w, to, out) == NAV3D_WHY_NONE) out->why = NAV3D_WHY_BLOCKED;
        return false;
    }
    /* The same breadth-first walk as nav3d_nearest_reachable; on the way,
     * of every step the map does NOT allow, the one that would end nearest
     * the target is kept: that is where the map stops short of it. */
    int head = 0, tail = 0, stop_node = -1, stop_dir = 0;
    float least = 0.0f;
    n->scratch[tail++] = (Uint16)from;
    n->seen[from] = 1;
    while (head < tail) {
        const int u = n->scratch[head++];
        const Vec3 p = nav3d_pos(n, u);
        for (int dir = 0; dir < NAV3D_DIRS; dir++) {
            if (n->nodes[u].links & (1u << dir)) {
                const int v = nav3d_link_target(n, u, dir);
                if (n->seen[v]) continue;
                n->seen[v] = 1;
                n->scratch[tail++] = (Uint16)v;
                continue;
            }
            const Vec3 q = vec3(p.x + (float)nav3d_dir_x(dir) * n->cell, p.y, p.z + (float)nav3d_dir_z(dir) * n->cell);
            const float dist = vec3_dot(vec3_sub(q, to), vec3_sub(q, to));
            if (stop_node < 0 || dist < least) {
                stop_node = u;
                stop_dir = dir;
                least = dist;
            }
        }
    }
    const bool reached = n->seen[target] != 0;
    for (int i = 0; i < tail; i++) n->seen[n->scratch[i]] = 0;
    if (reached) {
        *out = (Nav3dReason){ .why = NAV3D_WHY_NONE, .at = nav3d_pos(n, from), .towards = nav3d_pos(n, target) };
        return true;
    }
    if (stop_node >= 0) (void)nav3d_why_link(n, w, stop_node, stop_dir, out);
    return false;
}

void nav3d_reason_text(const Nav3dReason *r, char *text, size_t size)
{
    static const char *const WHY[] = { "can be walked",
                                       "outside the map",
                                       "no floor to stand on",
                                       "the floor is too steep",
                                       "no room to stand (a wall within the body's width)",
                                       "the headroom is too low",
                                       "a forbidden spot",
                                       "the step up is too high",
                                       "the drop is too deep",
                                       "something stands in the way",
                                       "a barrier (a locked door) cuts the way" };
    const char *why = (r->why >= 0 && (size_t)r->why < SDL_arraysize(WHY)) ? WHY[r->why] : "unknown";
    char numbers[64] = "";
    if (r->need > 0.0f) SDL_snprintf(numbers, sizeof numbers, " (%.2f m, %s %.2f m)", (double)r->have, r->why == NAV3D_WHY_HEADROOM ? "a body needs" : "at most", (double)r->need);
    SDL_snprintf(text, size, "at (%.2f, %.2f, %.2f) towards (%.2f, %.2f, %.2f): %s%s", (double)r->at.x, (double)r->at.y, (double)r->at.z, (double)r->towards.x,
                 (double)r->towards.y, (double)r->towards.z, why, numbers);
}

