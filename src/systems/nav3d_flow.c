/* =============================================================================
 * systems/nav3d_flow.c: the flow fields on a walking map (see nav3d.h)
 *
 * Dijkstra's search, run BACKWARDS from the target: the target's walk is 0;
 * the nearest node not yet final is taken out of the queue, and each node that
 * links INTO it is offered its walk plus the step. Nodes come out nearest
 * first, so when a node comes out its walk is final, and so is every node on
 * its way to the target. That is why a search can stop as soon as the node a
 * walker stands on is final (nav3d_reach), and go on later from there.
 *
 * The queue is a binary MIN-HEAP kept in the Nav3d (one per kept field), so a
 * search allocates nothing: heap[0] is the node with the shortest walk found
 * so far; each heap[i]'s children are heap[2i+1] and heap[2i+2], never
 * shorter than it. heap_pos says where a node sits, so a node whose walk gets
 * shorter can be moved up in place ("decrease key").
 * ============================================================================= */
#include "systems/nav3d.h"

/* The current flow field (the row of Nav3d.flows nav3d_select chose) and its queue. */
#define FLOW(n)       ((n)->flows[(n)->flow_slot])
#define HEAP(n)       ((n)->heap[(n)->flow_slot])
#define HEAP_POS(n)   ((n)->heap_pos[(n)->flow_slot])
#define HEAP_COUNT(n) ((n)->heap_count[(n)->flow_slot])
static const Uint16 NOT_QUEUED = 0xFFFFu;

static void heap_place(Nav3d *n, int i, int node)
{
    HEAP(n)[i] = (Uint16)node;
    HEAP_POS(n)[node] = (Uint16)i;
}

/* Moves the node at i up while it is shorter than its parent. */
static void heap_up(Nav3d *n, int i)
{
    const int node = HEAP(n)[i];
    while (i > 0) {
        const int parent = (i - 1) / 2;
        if (FLOW(n)[HEAP(n)[parent]] <= FLOW(n)[node]) break;
        heap_place(n, i, HEAP(n)[parent]);
        i = parent;
    }
    heap_place(n, i, node);
}

/* Takes the shortest node out; the last one sinks from the top to its place. */
static int heap_pop(Nav3d *n)
{
    const int top = HEAP(n)[0];
    HEAP_POS(n)[top] = NOT_QUEUED;
    const int last = HEAP(n)[--HEAP_COUNT(n)];
    if (HEAP_COUNT(n) == 0) return top;
    int i = 0;
    for (;;) {
        const int l = 2 * i + 1, r = l + 1;
        int child = l;
        if (l >= HEAP_COUNT(n)) break;
        if (r < HEAP_COUNT(n) && FLOW(n)[HEAP(n)[r]] < FLOW(n)[HEAP(n)[l]]) child = r;
        if (FLOW(n)[HEAP(n)[child]] >= FLOW(n)[last]) break;
        heap_place(n, i, HEAP(n)[child]);
        i = child;
    }
    heap_place(n, i, last);
    return top;
}

/* A shorter walk found for 'node': into the queue, or up in it. */
static void heap_offer(Nav3d *n, int node, float walk)
{
    FLOW(n)[node] = walk;
    if (HEAP_POS(n)[node] == NOT_QUEUED) {
        heap_place(n, HEAP_COUNT(n)++, node);
    }
    heap_up(n, HEAP_POS(n)[node]);
}

float nav3d_walk(const Nav3d *n, int node)
{
    if (n->flow_target < 0 || node < 0 || node >= n->node_count) return NAV3D_FAR;
    return FLOW(n)[node];
}

/* Makes slot 'slot' the current field, and notes it was used now. */
static void use_slot(Nav3d *n, int slot)
{
    n->flow_slot = slot;
    n->flow_target = n->flow_targets[slot];
    n->flow_used[slot] = ++n->flow_clock;
}

/* A new search of the current field: no walk known, only the target queued. */
static void search_begin(Nav3d *n, int target)
{
    for (int i = 0; i < n->node_count; i++) {
        FLOW(n)[i] = NAV3D_FAR;
        HEAP_POS(n)[i] = NOT_QUEUED;
    }
    HEAP_COUNT(n) = 0;
    heap_offer(n, target, 0.0f);
}

/* True once 'node''s walk is final: found, and taken out of the queue. */
static bool settled(const Nav3d *n, int node)
{
    return FLOW(n)[node] < NAV3D_FAR && HEAP_POS(n)[node] == NOT_QUEUED;
}

/* Dijkstra's search, going on from where it stopped: takes out the nearest
 * queued node and offers its neighbours shorter walks, until 'node' is
 * settled (-1: until the queue is empty). 'budget': it stops there too
 * once the share of nodes (Nav3d.search_budget) is spent. */
static void search_until(Nav3d *n, int node, bool budget)
{
    while (HEAP_COUNT(n) > 0) {
        if (node >= 0 && settled(n, node)) return;
        if (budget && n->search_budget == 0) return;   /* the rest on a later tick */
        if (budget && n->search_budget > 0) n->search_budget--;
        const int u = heap_pop(n);
        const NavNode3d *a = &n->nodes[u];
        const int cx = a->col % n->side_x, cz = a->col / n->side_x;
        /* Every node v that links TO u: in the column in direction d, linking back in the opposite one. */
        for (int d = 0; d < NAV3D_DIRS; d++) {
            const int ox = cx + nav3d_dir_x(d), oz = cz + nav3d_dir_z(d);
            if (ox < 0 || oz < 0 || ox >= n->side_x || oz >= n->side_z) continue;
            const int col = oz * n->side_x + ox, back = nav3d_opposite(d);
            for (int j = 0; j < n->col_count[col]; j++) {
                const int v = n->col_first[col] + j;
                if (!(n->nodes[v].links & (1u << back)) || nav3d_link_target(n, v, back) != u) continue;
                const float walk = FLOW(n)[u] + nav3d_step_cost(n, v, back);
                if (walk < FLOW(n)[v]) heap_offer(n, v, walk);
            }
        }
    }
}

void nav3d_select(Nav3d *n, int target)
{
    if (!n->built || target < 0 || target >= n->node_count) return;
    if (target == n->flow_target) {
        n->flow_used[n->flow_slot] = ++n->flow_clock;
        return;
    }
    int oldest = 0;
    for (int s = 0; s < NAV3D_FLOW_SLOTS; s++) {
        if (n->flow_targets[s] == target) {   /* kept: its search goes on from where it stopped */
            use_slot(n, s);
            return;
        }
        if (n->flow_used[s] < n->flow_used[oldest]) oldest = s;
    }
    n->flow_targets[oldest] = target;
    use_slot(n, oldest);
    search_begin(n, target);
}

void nav3d_reach(Nav3d *n, int node)
{
    if (!n->built || n->flow_target < 0 || node < 0 || node >= n->node_count) return;
    search_until(n, node, true);
}

void nav3d_budget(Nav3d *n, int nodes)
{
    n->search_budget = nodes;
}

bool nav3d_known(const Nav3d *n, int node)
{
    if (!n->built || n->flow_target < 0 || node < 0 || node >= n->node_count) return false;
    return settled(n, node) || HEAP_COUNT(n) == 0;
}

void nav3d_flow(Nav3d *n, int target)
{
    nav3d_select(n, target);
    if (n->built && n->flow_target == target) search_until(n, -1, false);
}

int nav3d_downhill(const Nav3d *n, int node)
{
    if (!n->built || node < 0 || n->flow_target < 0) return -1;
    const NavNode3d *v = &n->nodes[node];
    int best = -1;
    float least = FLOW(n)[node];
    for (int d = 0; d < NAV3D_DIRS; d++) {
        if (!(v->links & (1u << d))) continue;
        const int u = nav3d_link_target(n, node, d);
        const float walk = FLOW(n)[u] + nav3d_step_cost(n, node, d);
        if (FLOW(n)[u] < FLOW(n)[node] && walk <= least + 0.001f) {
            best = u;
            least = walk;
        }
    }
    return best;
}
