/* =============================================================================
 * systems/blockpath3d_search.c: the A* search of a block path (see
 *                               systems/blockpath3d.h)
 *
 * A* finds the cheapest way from the start to the goal by always taking out
 * of its QUEUE next the cell whose cost so far (g) plus a GUESS of the cost
 * left (h) is least. The guess here is the octile distance along x and z (10
 * a straight step, 14 a diagonal one, heights ignored): never more than the
 * true cost, since every move costs at least that much for the ground it
 * covers, and it grows by no more than a move costs (it is CONSISTENT). So
 * the first time the goal is taken out its way is the cheapest, and a cell
 * once taken out never needs taking again.
 *
 * Its memory is the pool's one work space (BlockPath3Search): fixed arrays,
 * nothing allocated. The cells met are NODES, numbered in the order they
 * were met; the queue is a binary heap of node numbers; a table finds a
 * cell's node by its place (open addressing: a cell's hash picks a start,
 * and the next free entry after it holds it). Ties in the queue go to the
 * smaller guess, then to the lower node number: the order the cells were
 * met, which depends only on the world and the request, so the search is
 * the same however its work is cut into ticks.
 *
 * The search keeps going over ticks (blockpath3_search_run takes at most
 * 'allowance' cells out, then returns; its state stays in the work space)
 * and ends in one of four ways: the goal taken out (FOUND), the queue empty
 * (PARTIAL: no way in the box, or the box or the loaded world's edge was in
 * the way), the node pool full (PARTIAL: the cap). A PARTIAL answer is the
 * way to the node met nearest the goal (by the guess plus its height
 * difference, ties to the cheaper, then the lower number).
 * ============================================================================= */
#include "systems/blockpath3d_internal.h"

#include <SDL3/SDL.h>

/* The octile distance between two cells along x and z, in step costs. */
static int guess(Sint32 dx, Sint32 dz)
{
    const Sint32 ax = dx < 0 ? -dx : dx, az = dz < 0 ? -dz : dz;
    return (int)(10 * SDL_max(ax, az) + 4 * SDL_min(ax, az));
}

/* A node's cell in the world. */
static Block3Pos node_cell(const BlockPath3Search *s, int i)
{
    const BlockPath3Node *n = &s->node[i];
    return (Block3Pos){ s->from.x + n->x, s->from.y + n->y, s->from.z + n->z };
}

static int node_guess(const BlockPath3Search *s, int i)
{
    const BlockPath3Node *n = &s->node[i];
    return guess(s->from.x + n->x - s->to.x, s->from.z + n->z - s->to.z);
}

/* How near the goal node i is, for a PARTIAL answer: its guess plus 10 a
 * cell of height between them (a node on the goal's floor beats one under it). */
static int nearness(const BlockPath3Search *s, int i)
{
    const Sint32 dy = s->from.y + s->node[i].y - s->to.y;
    return node_guess(s, i) + 10 * (int)(dy < 0 ? -dy : dy);
}

/* ---- The queue (a binary heap: each parent ahead of its two children) -------------------- */

/* True when node a goes before node b: the smaller g + h, then h, then number. */
static bool before(const BlockPath3Search *s, int a, int b)
{
    const int ha = node_guess(s, a), hb = node_guess(s, b);
    const Sint32 fa = s->node[a].g + ha, fb = s->node[b].g + hb;
    if (fa != fb) return fa < fb;
    if (ha != hb) return ha < hb;
    return a < b;
}

static void heap_set(BlockPath3Search *s, int at, int node)
{
    s->heap[at] = (Uint16)node;
    s->node[node].heap_at = (Uint16)at;
}

static void heap_up(BlockPath3Search *s, int at)
{
    const int node = s->heap[at];
    while (at > 0) {
        const int parent = (at - 1) / 2;
        if (!before(s, node, s->heap[parent])) break;
        heap_set(s, at, s->heap[parent]);
        at = parent;
    }
    heap_set(s, at, node);
}

static void heap_down(BlockPath3Search *s, int at)
{
    const int node = s->heap[at];
    for (;;) {
        const int left = 2 * at + 1, right = left + 1;
        int best = at, best_node = node;
        if (left < s->heap_count && before(s, s->heap[left], best_node)) best = left, best_node = s->heap[left];
        if (right < s->heap_count && before(s, s->heap[right], best_node)) best = right, best_node = s->heap[right];
        if (best == at) break;
        heap_set(s, at, best_node);
        at = best;
    }
    heap_set(s, at, node);
}

static int heap_pop(BlockPath3Search *s)
{
    const int top = s->heap[0];
    s->heap_count--;
    if (s->heap_count > 0) {
        heap_set(s, 0, s->heap[s->heap_count]);
        heap_down(s, 0);
    }
    s->node[top].heap_at = BLOCKPATH3_CLOSED;
    return top;
}

/* ---- The table: a cell (relative to the start) to its node -------------------------------- */

enum { TABLE_SIZE = 2 * BLOCKPATH3_NODES, TABLE_MASK = TABLE_SIZE - 1 };

static Uint32 cell_hash(int x, int y, int z)
{
    Uint32 h = (Uint32)(x + 128) | ((Uint32)(z + 128) << 8) | ((Uint32)(y + 32768) << 16);
    h ^= h >> 16;
    h *= 0x7FEB352Du;   /* lowbias32 (core/hash.h's constants) */
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    return h ^ (h >> 16);
}

/* The node of cell (x, y, z) relative to the start, -1 when it was not met;
 * '*entry' is its table entry or the free one it would take. */
static int table_find(const BlockPath3Search *s, int x, int y, int z, Uint32 *entry)
{
    Uint32 e = cell_hash(x, y, z) & TABLE_MASK;
    while (s->table[e] != 0) {   /* the table is at most half full: a free entry always comes */
        const BlockPath3Node *n = &s->node[s->table[e] - 1];
        if (n->x == x && n->y == y && n->z == z) {
            *entry = e;
            return s->table[e] - 1;
        }
        e = (e + 1) & TABLE_MASK;
    }
    *entry = e;
    return -1;
}

/* A new node for a cell relative to the start, in table entry 'entry'. */
static int add_node(BlockPath3Search *s, Uint32 entry, int x, int y, int z)
{
    const int i = s->count++;
    s->node[i] = (BlockPath3Node){ .g = 0, .y = (Sint16)y, .x = (Sint8)x, .z = (Sint8)z, .parent = (Uint16)i, .heap_at = 0 };
    s->table[entry] = (Uint16)(i + 1);
    return i;
}

/* ---- The answer ----------------------------------------------------------------------------- */

/* Writes the way from the start to node 'last' into the slot, its watch box
 * and hash, with its state. The heap's array is free now (the search is
 * over), so the nodes are listed there, from the last back to the start. */
static void answer(BlockPaths3 *p, const Block3Frame *f, int last, BlockPath3State state, BlockPath3Why why)
{
    BlockPath3Search *s = &p->search;
    BlockPath3 *path = &p->path[s->slot];
    int n = 0;
    for (int i = last;; i = s->node[i].parent) {
        s->heap[n++] = (Uint16)i;
        if (s->node[i].parent == i) break;
    }
    if (n > BLOCKPATH3_CELLS) {   /* too long to keep: its first cells, and the owner asks again from their end */
        state = BLOCKPATH3_PARTIAL;
        why = BLOCKPATH3_WHY_LONG;
    }
    const int count = SDL_min(n, BLOCKPATH3_CELLS);
    Block3Pos lo = s->from, hi = s->from;
    for (int k = 1; k < count; k++) {
        const int node = s->heap[n - 1 - k];
        const int prev = s->heap[n - k];
        path->step[k - 1] = blockpath3_step_code(s->node[node].step & 7, s->node[node].y - s->node[prev].y);
        const Block3Pos c = node_cell(s, node);
        lo = (Block3Pos){ SDL_min(lo.x, c.x), SDL_min(lo.y, c.y), SDL_min(lo.z, c.z) };
        hi = (Block3Pos){ SDL_max(hi.x, c.x), SDL_max(hi.y, c.y), SDL_max(hi.z, c.z) };
    }
    path->start = s->from;
    path->end = node_cell(s, s->heap[n - count]);
    path->count = (Uint16)count;
    path->state = (Uint8)state;
    path->why = (Uint8)why;
    path->rules = s->rules;
    path->from = s->from;
    path->to = s->to;
    path->serial++;
    if (state == BLOCKPATH3_FOUND) {   /* watched where its cells are, and checked now (an edit may have come mid-search) */
        blockpath3_box_of(lo, hi, &path->box_cx, &path->box_cz, &path->box_w, &path->box_d);
        path->watch = blockpath3_box_hash(f->grid, path->box_cx, path->box_cz, path->box_w, path->box_d);
        const int good = blockpath3_check_moves(f, path);
        if (good < count) {
            path->count = (Uint16)good;
            path->end = blockpath3_cell(path, good - 1);
            path->state = BLOCKPATH3_STALE;
            path->why = BLOCKPATH3_WHY_CUT;
            p->cut++;
        }
    } else {   /* watched over the whole search's box, as it was when the search began: a change since asks again */
        path->box_cx = s->box_cx;
        path->box_cz = s->box_cz;
        path->box_w = s->box_w;
        path->box_d = s->box_d;
        path->watch = s->watch;
    }
    p->searches++;
    s->slot = -1;
}

/* Why a search that did not reach its goal stopped short: the goal's own
 * column not loaded, or the goal outside the box, first (no search could
 * have reached it); else what the search met on its way: the edge of the
 * loaded world, the box; else there is no way. */
static BlockPath3Why short_why(const BlockPaths3 *p, const Block3Frame *f)
{
    const BlockPath3Search *s = &p->search;
    if (block3_find(f->grid, block3_floor16(s->to.x), block3_floor16(s->to.z)) < 0) return BLOCKPATH3_WHY_EDGE;
    const Sint64 dx = (Sint64)s->to.x - s->from.x, dz = (Sint64)s->to.z - s->from.z;
    if (dx < -p->cfg.reach || dx > p->cfg.reach || dz < -p->cfg.reach || dz > p->cfg.reach) return BLOCKPATH3_WHY_BOX;
    if (s->met_edge) return BLOCKPATH3_WHY_EDGE;
    if (s->met_box) return BLOCKPATH3_WHY_BOX;
    return BLOCKPATH3_WHY_SHUT;
}

/* ---- The search ------------------------------------------------------------------------------- */

void blockpath3_search_begin(BlockPaths3 *p, const Block3Frame *f, int slot)
{
    BlockPath3Search *s = &p->search;
    const BlockPath3 *path = &p->path[slot];
    s->slot = slot;
    s->from = path->ask_from;
    s->to = path->ask_to;
    s->rules = path->ask_rules;
    s->count = s->heap_count = s->taken = 0;
    s->best = 0;
    s->met_box = s->met_edge = 0;
    SDL_memset(s->table, 0, sizeof s->table);   /* 16 KB; the nodes and the heap need no clearing */
    const Sint32 reach = p->cfg.reach;
    blockpath3_box_of((Block3Pos){ s->from.x - reach, s->from.y, s->from.z - reach },
                      (Block3Pos){ s->from.x + reach, s->from.y, s->from.z + reach }, &s->box_cx, &s->box_cz, &s->box_w, &s->box_d);
    s->watch = blockpath3_box_hash(f->grid, s->box_cx, s->box_cz, s->box_w, s->box_d);
    Uint32 entry;
    (void)table_find(s, 0, 0, 0, &entry);
    add_node(s, entry, 0, 0, 0);
    s->heap_count = 1;
    heap_set(s, 0, 0);
}

/* Whether the column of cell (x, z) is loaded (a move that failed there met the ring's edge). */
static bool column_loaded(const Block3Grid *g, Sint32 x, Sint32 z)
{
    return block3_find(g, block3_floor16(x), block3_floor16(z)) >= 0;
}

/* Looks at the 8 moves from node u. False when the node pool is full. */
static bool expand(BlockPaths3 *p, const Block3Frame *f, int u)
{
    BlockPath3Search *s = &p->search;
    const Block3Pos here = node_cell(s, u);
    const int reach = p->cfg.reach;
    for (int dir = 0; dir < BLOCKPATH3_DIRS; dir++) {
        const int nx = s->node[u].x + blockpath3_dir_x(dir), nz = s->node[u].z + blockpath3_dir_z(dir);
        if (nx < -reach || nx > reach || nz < -reach || nz > reach) {
            s->met_box = 1;
            continue;
        }
        Block3Pos to;
        int cost;
        if (!blockpath3_move(f, &s->rules, here, dir, &to, &cost)) {
            if (!s->met_edge && !column_loaded(f->grid, here.x + blockpath3_dir_x(dir), here.z + blockpath3_dir_z(dir))) s->met_edge = 1;
            continue;
        }
        const int ny = to.y - s->from.y;
        if (ny < -32000 || ny > 32000) continue;   /* past a Sint16: never in a grid of 1024 cells' height */
        Uint32 entry;
        int v = table_find(s, nx, ny, nz, &entry);
        const Sint32 g = s->node[u].g + cost;
        if (v < 0) {
            if (s->count >= p->cfg.nodes) return false;
            v = add_node(s, entry, nx, ny, nz);
            s->node[v].g = g;
            s->node[v].parent = (Uint16)u;
            s->node[v].step = (Uint8)dir;
            heap_set(s, s->heap_count++, v);
            heap_up(s, s->heap_count - 1);
        } else if (s->node[v].heap_at != BLOCKPATH3_CLOSED && g < s->node[v].g) {   /* a cheaper way to a cell still queued */
            s->node[v].g = g;
            s->node[v].parent = (Uint16)u;
            s->node[v].step = (Uint8)dir;
            heap_up(s, s->node[v].heap_at);
        } else {
            continue;
        }
        const int near_v = nearness(s, v), near_best = nearness(s, s->best);
        if (near_v < near_best || (near_v == near_best && (g < s->node[s->best].g || (g == s->node[s->best].g && v < s->best)))) s->best = v;
    }
    return true;
}

int blockpath3_search_run(BlockPaths3 *p, const Block3Frame *f, int allowance)
{
    BlockPath3Search *s = &p->search;
    int taken = 0;
    while (s->slot >= 0 && taken < allowance) {
        if (s->heap_count == 0) {
            answer(p, f, s->best, BLOCKPATH3_PARTIAL, short_why(p, f));
            break;
        }
        const int u = heap_pop(s);
        taken++;
        s->taken++;
        const Block3Pos c = node_cell(s, u);
        if (c.x == s->to.x && c.y == s->to.y && c.z == s->to.z) {
            answer(p, f, u, BLOCKPATH3_FOUND, BLOCKPATH3_WHY_NONE);
            break;
        }
        if (!expand(p, f, u)) {
            answer(p, f, s->best, BLOCKPATH3_PARTIAL, BLOCKPATH3_WHY_CAP);
            break;
        }
    }
    return taken;
}
