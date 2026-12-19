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
 * The queue is a binary MIN-HEAP kept in the Nav3d (one per field), so a
 * search allocates nothing: heap[0] is the node with the shortest walk found
 * so far; each heap[i]'s children are heap[2i+1] and heap[2i+2], never
 * shorter than it. heap_pos says where a node sits, so a node whose walk gets
 * shorter can be moved up in place ("decrease key").
 *
 * The state lives in Nav3d.search (systems/nav3d.h: Nav3dSearch), one row
 * an index: row[i].walk[s] is field s's walk at node i, row[i].heap[s] the
 * node at place i of its queue, row[i].heap_pos[s] where node i sits in it.
 * walk_of and heap_at below read them.
 *
 * Every function below takes the FIELD it works on ('s'): the kept fields (0 .. NAV3D_FLOW_SLOTS - 1, one of them the
 * current) and the two of the FOLLOWED target (NAV3D_FLOW_SLOTS and the one
 * after), which nav3d_follow searches while the walkers read the other.
 *
 * After a relink (nav3d_relink_box) a field whose search has not met the
 * relinked columns is still right: see nv_fields_relinked, at the end.
 * ============================================================================= */
#include "systems/nav3d.h"
#include "systems/nav3d_internal.h"

static const Uint16 NOT_QUEUED = 0xFFFFu;
enum { FOLLOW_A = NAV3D_FLOW_SLOTS, FOLLOW_B = NAV3D_FLOW_SLOTS + 1 };   /* the followed target's two fields */

/* Field s's walk at 'node', and the node at place i of its queue. */
static inline float walk_of(const Nav3d *n, int s, int node)
{
    return n->search.row[node].walk[s];
}

static inline int heap_at(const Nav3d *n, int s, int i)
{
    return n->search.row[i].heap[s];
}

static void heap_place(Nav3d *n, int s, int i, int node)
{
    n->search.row[i].heap[s] = (Uint16)node;
    n->search.row[node].heap_pos[s] = (Uint16)i;
}

/* Moves the node at i up while it is shorter than its parent. */
static void heap_up(Nav3d *n, int s, int i)
{
    const int node = heap_at(n, s, i);
    while (i > 0) {
        const int parent = (i - 1) / 2;
        if (walk_of(n, s, heap_at(n, s, parent)) <= walk_of(n, s, node)) break;
        heap_place(n, s, i, heap_at(n, s, parent));
        i = parent;
    }
    heap_place(n, s, i, node);
}

/* Takes the shortest node out; the last one sinks from the top to its place. */
static int heap_pop(Nav3d *n, int s)
{
    const int top = heap_at(n, s, 0);
    n->search.row[top].heap_pos[s] = NOT_QUEUED;
    const int count = --n->search.heap_count[s];
    const int last = heap_at(n, s, count);
    if (count == 0) return top;
    int i = 0;
    for (;;) {
        const int l = 2 * i + 1, r = l + 1;
        int child = l;
        if (l >= count) break;
        if (r < count && walk_of(n, s, heap_at(n, s, r)) < walk_of(n, s, heap_at(n, s, l))) child = r;
        if (walk_of(n, s, heap_at(n, s, child)) >= walk_of(n, s, last)) break;
        heap_place(n, s, i, heap_at(n, s, child));
        i = child;
    }
    heap_place(n, s, i, last);
    return top;
}

/* A shorter walk found for 'node': into the queue, or up in it. */
static void heap_offer(Nav3d *n, int s, int node, float walk)
{
    n->search.row[node].walk[s] = walk;
    if (n->search.row[node].heap_pos[s] == NOT_QUEUED) heap_place(n, s, n->search.heap_count[s]++, node);
    heap_up(n, s, n->search.row[node].heap_pos[s]);
}

float nav3d_walk(const Nav3d *n, int node)
{
    if (n->search.flow_target < 0 || node < 0 || node >= n->node_count) return NAV3D_FAR;
    return walk_of(n, n->search.flow_slot, node);
}

/* Makes field 's' the current one; a kept field is noted as used now. */
static void use_slot(Nav3d *n, int s)
{
    n->search.flow_slot = s;
    n->search.flow_target = n->search.flow_targets[s];
    if (s < NAV3D_FLOW_SLOTS) n->search.flow_used[s] = ++n->search.flow_clock;
}

/* A new search of field 's': no walk known, only the target queued. */
static void search_begin(Nav3d *n, int s, int target)
{
    n->search.flow_targets[s] = target;
    for (int i = 0; i < n->node_count; i++) {
        n->search.row[i].walk[s] = NAV3D_FAR;
        n->search.row[i].heap_pos[s] = NOT_QUEUED;
    }
    n->search.heap_count[s] = 0;
    heap_offer(n, s, target, 0.0f);
}

/* True once 'node''s walk in field 's' is final: found, and taken out of the queue. */
static bool settled(const Nav3d *n, int s, int node)
{
    return n->search.row[node].walk[s] < NAV3D_FAR && n->search.row[node].heap_pos[s] == NOT_QUEUED;
}

/* Dijkstra's search of field 's', going on from where it stopped: takes out
 * the nearest queued node and offers its neighbours shorter walks, until
 * 'node' is settled (-1: until the queue is empty). 'budget': it stops there
 * too once the share of nodes (Nav3d.search_budget) is spent. */
static void search_until(Nav3d *n, int s, int node, bool budget)
{
    while (n->search.heap_count[s] > 0) {
        if (node >= 0 && settled(n, s, node)) return;
        if (budget && n->search.search_budget == 0) return;   /* the rest on a later tick */
        if (budget && n->search.search_budget > 0) n->search.search_budget--;
        const int u = heap_pop(n, s);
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
                const float walk = walk_of(n, s, u) + nav3d_step_cost(n, v, back);
                if (walk < walk_of(n, s, v)) heap_offer(n, s, v, walk);
            }
        }
    }
}

void nav3d_select(Nav3d *n, int target)
{
    if (!n->built || target < 0 || target >= n->node_count) return;
    if (target == n->search.flow_target && n->search.flow_slot < NAV3D_FLOW_SLOTS) {
        n->search.flow_used[n->search.flow_slot] = ++n->search.flow_clock;
        return;
    }
    int oldest = 0;
    for (int s = 0; s < NAV3D_FLOW_SLOTS; s++) {   /* the kept fields only: the followed target's are not lent */
        if (n->search.flow_targets[s] == target) {   /* kept: its search goes on from where it stopped */
            use_slot(n, s);
            return;
        }
        if (n->search.flow_used[s] < n->search.flow_used[oldest]) oldest = s;
    }
    if (n->search.search_budget >= 0 && n->search.new_searches >= NAV3D_NEW_SEARCHES) {   /* enough fields cleared this tick */
        n->search.flow_target = -1;
        return;
    }
    n->search.new_searches++;
    search_begin(n, oldest, target);
    use_slot(n, oldest);
}

void nav3d_reach(Nav3d *n, int node)
{
    if (!n->built || n->search.flow_target < 0 || node < 0 || node >= n->node_count) return;
    search_until(n, n->search.flow_slot, node, true);
}

void nav3d_budget(Nav3d *n, int nodes)
{
    n->search.search_budget = nodes;
    n->search.new_searches = 0;
}

bool nav3d_known(const Nav3d *n, int node)
{
    if (!n->built || n->search.flow_target < 0 || node < 0 || node >= n->node_count) return false;
    return settled(n, n->search.flow_slot, node) || n->search.heap_count[n->search.flow_slot] == 0;
}

void nav3d_flow(Nav3d *n, int target)
{
    nav3d_select(n, target);
    if (n->built && n->search.flow_target == target) search_until(n, n->search.flow_slot, -1, false);
}

int nav3d_downhill(const Nav3d *n, int node)
{
    if (!n->built || node < 0 || n->search.flow_target < 0) return -1;
    const int s = n->search.flow_slot;
    const NavNode3d *v = &n->nodes[node];
    int best = -1;
    float least = walk_of(n, s, node);
    for (int d = 0; d < NAV3D_DIRS; d++) {
        if (!(v->links & (1u << d))) continue;
        const int u = nav3d_link_target(n, node, d);
        const float walk = walk_of(n, s, u) + nav3d_step_cost(n, node, d);
        if (walk_of(n, s, u) < walk_of(n, s, node) && walk <= least + 0.001f) {
            best = u;
            least = walk;
        }
    }
    return best;
}

/* ---- The followed target ------------------------------------------------------ */

void nav3d_follow(Nav3d *n, int target)
{
    if (!n->built || target < 0 || target >= n->node_count) return;
    if (n->search.follow_front < 0) {   /* the first: searched as the walkers read it (nav3d_reach) */
        n->search.follow_front = FOLLOW_A;
        search_begin(n, FOLLOW_A, target);
        return;
    }
    if (n->search.follow_back < 0 && n->search.flow_targets[n->search.follow_front] != target) {
        n->search.follow_back = n->search.follow_front == FOLLOW_A ? FOLLOW_B : FOLLOW_A;
        search_begin(n, n->search.follow_back, target);
    }
    if (n->search.follow_back < 0) return;
    search_until(n, n->search.follow_back, -1, true);
    if (n->search.heap_count[n->search.follow_back] == 0) {   /* whole: it is the field read from now on */
        n->search.follow_front = n->search.follow_back;
        n->search.follow_back = -1;
    }
}

void nav3d_select_followed(Nav3d *n, int node)
{
    if (!n->built || n->search.follow_front < 0) {
        n->search.flow_target = -1;   /* no field: the walk is NAV3D_FAR and not known */
        return;
    }
    const bool newer = n->search.follow_back >= 0 && node >= 0 && node < n->node_count && settled(n, n->search.follow_back, node);
    use_slot(n, newer ? n->search.follow_back : n->search.follow_front);
}

/* ---- After a relink ------------------------------------------------------------- */

/* WHY A FIELD THAT HAS NOT MET THE COLUMNS IS STILL RIGHT. Every link that
 * changed has both ends in the columns (and so has every node whose edge
 * flag, and so step cost, changed). A field's search has offered a walk to
 * the nodes it has met (settled or queued: walk < NAV3D_FAR) and to no
 * other. If none of the columns' nodes has a walk, the search never used a
 * changed link or cost: a link into a met node from an unmet one would have
 * offered the unmet one a walk. So what it holds is what a search on the new
 * map would hold at that point: the settled walks are final (a way through
 * the columns would pass the queue's front first, and is no shorter), the
 * queued ones were offered over unchanged links, and the search goes on over
 * the new links when it comes to them. A whole field (its queue empty) that
 * never met them is right too: nothing it met links to them, then or now.
 * A field that HAS met them is not patched (a shut door can lengthen walks
 * anywhere behind it): it is made new. A kept field is emptied, and is
 * searched again when it is next selected (under nav3d_select's limit of
 * new searches a tick); the followed target's two begin again at once, each
 * towards its own target, so a chase never goes a tick without a field. */
void nv_fields_relinked(Nav3d *n, int x0, int z0, int x1, int z1)
{
    bool met[NAV3D_FIELDS] = { false };
    for (int cz = z0; cz <= z1; cz++) {
        for (int cx = x0; cx <= x1; cx++) {
            const int col = cz * n->side_x + cx;
            for (int i = 0; i < n->col_count[col]; i++) {
                const int u = n->col_first[col] + i;
                for (int s = 0; s < NAV3D_FIELDS; s++) met[s] = met[s] || n->search.row[u].walk[s] < NAV3D_FAR;
            }
        }
    }
    for (int s = 0; s < NAV3D_FLOW_SLOTS; s++) {
        if (!met[s] || n->search.flow_targets[s] < 0) continue;
        n->search.flow_targets[s] = -1;
        n->search.heap_count[s] = 0;
        n->search.flow_used[s] = 0;   /* the first slot a new search takes */
        if (n->search.flow_slot == s) n->search.flow_target = -1;
    }
    /* The followed fields in use (a third, left from an earlier search, is never read). */
    const int follow[2] = { n->search.follow_front, n->search.follow_back };
    for (int k = 0; k < 2; k++) {
        const int s = follow[k];
        if (s >= 0 && met[s]) search_begin(n, s, n->search.flow_targets[s]);
    }
}
