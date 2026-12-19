/* =============================================================================
 * systems/nav3d_search.c: the walking map's SEARCH STATE alone: its key of
 * the map, and saving, checking, emptying and copying it (see nav3d.h)
 *
 * A Nav3d is a map (built from the world: the same world, the same map) and
 * a search state (Nav3d.search: how far the walkers' searches have got). A
 * mid-level save keeps the search state and builds the map again. The
 * danger is a search state put back onto ANOTHER map: its queues hold node
 * numbers, and a number past the map's nodes would be read as one. So the
 * state is stamped with a key of the map when it is saved
 * (nav3d_search_add), and after a load nav3d_search_restored compares the
 * key with the map as it is now and checks every number it will read; a
 * state that fails is emptied, and the walkers simply search again.
 *
 * Reading a learner should take away from this file:
 *  - A hash of a struct is taken FIELD BY FIELD, not over its bytes: a
 *    NavNode3d has two bytes of padding the compiler may leave holding
 *    anything, and they would change the key of the same map.
 *  - Bytes read back from a file are checked before they are trusted, even
 *    after the snapshot's CRCs: a CRC says the bytes are the ones written,
 *    not that they belong with this map.
 * ============================================================================= */
#include "systems/nav3d.h"

#include <stddef.h>   /* offsetof */
#include <SDL3/SDL.h>
#include "systems/snapshot.h"   /* snap_key_add, snap_set_add_live */

static const Uint16 NOT_QUEUED = 0xFFFFu;
enum { FOLLOW_A = NAV3D_FLOW_SLOTS, FOLLOW_B = NAV3D_FLOW_SLOTS + 1 };   /* as in nav3d_flow.c */

/* ---- The map's key ---------------------------------------------------------------- */

static Uint64 key_int(Uint64 key, int v) { return snap_key_add(key, &v, sizeof v); }
static Uint64 key_float(Uint64 key, float v) { return snap_key_add(key, &v, sizeof v); }

Uint64 nav3d_map_key(const Nav3d *n)
{
    if (!n->built) return 0;
    /* Nav3dConfig is floats only (a Vec3 is three), so it has no padding:
     * its bytes may be hashed whole. */
    Uint64 key = snap_key(&n->cfg, sizeof n->cfg);
    key = key_float(key, n->min_normal_y);
    key = key_float(key, n->cell);
    key = key_float(key, n->x0);
    key = key_float(key, n->z0);
    key = key_int(key, n->side_x);
    key = key_int(key, n->side_z);
    key = key_int(key, n->node_count);
    const int columns = n->side_x * n->side_z;
    key = snap_key_add(key, n->col_first, (size_t)columns * sizeof n->col_first[0]);
    key = snap_key_add(key, n->col_count, (size_t)columns * sizeof n->col_count[0]);
    for (int i = 0; i < n->node_count; i++) {   /* field by field: not the padding */
        const NavNode3d *v = &n->nodes[i];
        key = key_float(key, v->y);
        key = snap_key_add(key, &v->col, sizeof v->col);
        key = snap_key_add(key, &v->link_layer, sizeof v->link_layer);
        key = snap_key_add(key, &v->links, sizeof v->links);
        key = snap_key_add(key, &v->flags, sizeof v->flags);
    }
    return key != 0 ? key : 1;   /* 0 is kept for "not built" */
}

/* ---- Emptying, measuring, saving ----------------------------------------------------- */

void nav3d_search_reset(Nav3d *n)
{
    Nav3dSearch *s = &n->search;
    s->map_key = 0;
    s->rows = 0;
    s->flow_target = -1;
    s->flow_slot = 0;
    s->flow_clock = 0;
    for (int f = 0; f < NAV3D_FIELDS; f++) {
        s->flow_targets[f] = -1;
        s->heap_count[f] = 0;
    }
    for (int f = 0; f < NAV3D_FLOW_SLOTS; f++) s->flow_used[f] = 0;
    s->follow_front = s->follow_back = -1;
    s->search_budget = -1;
    s->new_searches = 0;
    /* The rows are left as they are: a field is cleared when its search
     * begins (nav3d_flow.c, search_begin), and no other reads them. */
}

size_t nav3d_search_live(const Nav3d *n)
{
    const int rows = n->node_count < 0 ? 0 : SDL_min(n->node_count, NAV3D_MAX_NODES);
    return offsetof(Nav3dSearch, row) + (size_t)rows * sizeof(Nav3dSearchRow);
}

bool nav3d_search_add(Nav3d *n, SnapSet *set, const char *name)
{
    n->search.map_key = nav3d_map_key(n);
    n->search.rows = n->node_count;
    return snap_set_add_live(set, name, &n->search, sizeof n->search, nav3d_search_live(n));
}

/* ---- Checking after a load ------------------------------------------------------------ */

/* A node number, or -1, that this map has. */
static bool node_or_none(const Nav3d *n, int v) { return v >= -1 && v < n->node_count; }

/* Field f's queue: its length in range, each place holding a node of this
 * map that says it is at that place, and every node either not queued or
 * at a place in the queue. Then the searches cannot read past the nodes. */
static bool queue_sound(const Nav3d *n, int f)
{
    const Nav3dSearch *s = &n->search;
    const int count = s->heap_count[f];
    if (count < 0 || count > n->node_count) return false;
    for (int i = 0; i < count; i++) {
        const int v = s->row[i].heap[f];
        if (v >= n->node_count || s->row[v].heap_pos[f] != i) return false;
    }
    for (int v = 0; v < n->node_count; v++) {
        const Uint16 at = s->row[v].heap_pos[f];
        if (at != NOT_QUEUED && at >= count) return false;
    }
    return true;
}

/* Every number the searches will read is one this map can hold. */
static bool search_sound(const Nav3d *n)
{
    const Nav3dSearch *s = &n->search;
    if (s->flow_slot < 0 || s->flow_slot >= NAV3D_FIELDS || !node_or_none(n, s->flow_target)) return false;
    if (s->flow_target >= 0 && s->flow_target != s->flow_targets[s->flow_slot]) return false;
    if (s->search_budget < -1 || s->new_searches < 0) return false;
    const bool front_ok = s->follow_front == -1 || s->follow_front == FOLLOW_A || s->follow_front == FOLLOW_B;
    const bool back_ok = s->follow_back == -1 || ((s->follow_back == FOLLOW_A || s->follow_back == FOLLOW_B) &&
                                                  s->follow_front >= 0 && s->follow_back != s->follow_front);
    if (!front_ok || !back_ok) return false;
    for (int f = 0; f < NAV3D_FIELDS; f++) {
        if (!node_or_none(n, s->flow_targets[f])) return false;
        /* A field with no target is never read (its rows wait for its next
         * search_begin), so only the ones with a target are checked. */
        if (s->flow_targets[f] >= 0 && !queue_sound(n, f)) return false;
    }
    if (s->follow_front >= 0 && s->flow_targets[s->follow_front] < 0) return false;
    if (s->follow_back >= 0 && s->flow_targets[s->follow_back] < 0) return false;
    return true;
}

bool nav3d_search_restored(Nav3d *n)
{
    const bool ok = n->built && n->search.rows == n->node_count && n->search.map_key == nav3d_map_key(n) && search_sound(n);
    if (!ok) nav3d_search_reset(n);
    return ok;
}

/* ---- Copying ------------------------------------------------------------------------- */

bool nav3d_search_copy(Nav3d *dst, const Nav3d *src)
{
    if (!dst->built || nav3d_map_key(dst) != nav3d_map_key(src)) {
        nav3d_search_reset(dst);
        return false;
    }
    if (dst != src) dst->search = src->search;   /* a struct assigned whole: about 3.1 MB */
    return true;
}
