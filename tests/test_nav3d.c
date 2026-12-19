/* =============================================================================
 * tests/test_nav3d.c: the walking map (systems/nav3d.h), with no window
 *
 * A tiny world of boxes, answered through the map's callbacks the way a game
 * answers them from its own walls (Nav3dWorld): a floor, a wall to walk
 * round, a platform to drop off, a pool of lava (a forbidden spot) and a
 * barrier that can close the gap at the wall's end. The map is built from
 * it, and the tests check what a walker would see: the way round the wall,
 * a drop that is one way only, no node over the lava, the barrier cutting
 * the way, the edge flags, that a build spread over calls and a search
 * spread over ticks give what a whole one gives, and that a relink round a
 * gate that opens or shuts gives what a whole build gives, with its flow
 * fields kept or made new; and that the search state alone, saved in a
 * snapshot and put back onto a map built again, goes on exactly as the
 * original does, and is refused (emptied) on another map.
 *
 * Names here carry an nt_ (or Nt) prefix: this test is built with every
 * game, and test_common.h brings in that game's own headers.
 * A Nav3d is big (megabytes): the maps are 'static', never on the stack.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include <stddef.h>   /* offsetof */
#include "systems/nav3d.h"
#include "systems/snapshot.h"

/* ---- The tiny world ------------------------------------------------------------- */

typedef struct NtBox {
    Vec3 lo, hi;
} NtBox;

typedef struct NtWorld {
    NtBox solids[40];
    int   solid_count;
    NtBox lava[2];        /* forbidden: a walker must keep off it */
    int   lava_count;
    NtBox gate;           /* the barrier */
    int   regions;        /* how many times the map said a block's area (Nav3dWorld.region) */
    NtBox gates[6];       /* test_relink's barriers (nt_gates) ... */
    bool  shut[6];        /* ... and which of them are barriers now */
    int   gate_count;
} NtWorld;

static float nt_axis(Vec3 v, int k)
{
    return k == 0 ? v.x : k == 1 ? v.y : v.z;
}

/* The swept box against one solid: the solid grown by the box's half size,
 * met by the centre's straight line (the "slab" method: the line's span
 * inside each pair of faces, and the spans' overlap). Touching is not a hit. */
static void nt_clip(const NtBox *b, Vec3 s, Vec3 e, Vec3 h, Nav3dTrace *t)
{
    const Vec3 lo = vec3_sub(b->lo, h), hi = vec3_add(b->hi, h);
    float t0 = 0.0f, t1 = 1.0f, sign = 0.0f;
    int axis = -1;
    bool inside = true;
    for (int k = 0; k < 3; k++) {
        const float o = nt_axis(s, k), d = nt_axis(e, k) - o, l = nt_axis(lo, k), u = nt_axis(hi, k);
        inside = inside && o > l && o < u;
        if (SDL_fabsf(d) < 1e-9f) {
            if (o <= l || o >= u) return;   /* beside it all the way */
            continue;
        }
        float ta = (l - o) / d, tb = (u - o) / d, n = -1.0f;
        if (ta > tb) {
            const float swap = ta;
            ta = tb;
            tb = swap;
            n = 1.0f;
        }
        if (ta > t0) {
            t0 = ta;
            axis = k;
            sign = n;
        }
        t1 = SDL_min(t1, tb);
        if (t0 >= t1) return;
    }
    if (inside) {
        t->start_solid = true;
        t->fraction = 0.0f;
        return;
    }
    if (axis < 0 || t0 >= t->fraction) return;
    const float length = vec3_length(vec3_sub(e, s));
    t->fraction = SDL_max(0.0f, t0 - 0.001f / length);   /* a millimetre short: never inside */
    t->normal = vec3(axis == 0 ? sign : 0.0f, axis == 1 ? sign : 0.0f, axis == 2 ? sign : 0.0f);
}

static void nt_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Nav3dTrace *out)
{
    const NtWorld *w = user;
    *out = (Nav3dTrace){ .fraction = 1.0f };
    for (int i = 0; i < w->solid_count; i++) nt_clip(&w->solids[i], start, end, half, out);
    out->end = vec3_lerp(start, end, out->fraction);
}

static int nt_floors(void *user, float x, float z, float min_normal_y, float *tops, int max)
{
    const NtWorld *w = user;
    (void)min_normal_y;   /* every top here is flat */
    int count = 0;
    for (int i = 0; i < w->solid_count && count < max; i++) {
        const NtBox *b = &w->solids[i];
        if (x >= b->lo.x && x <= b->hi.x && z >= b->lo.z && z <= b->hi.z) tops[count++] = b->hi.y;
    }
    return count;
}

static bool nt_forbidden(void *user, Vec3 c, Vec3 h)
{
    const NtWorld *w = user;
    for (int i = 0; i < w->lava_count; i++) {
        const NtBox *b = &w->lava[i];
        if (c.x + h.x > b->lo.x && c.x - h.x < b->hi.x && c.y + h.y > b->lo.y && c.y - h.y < b->hi.y &&
            c.z + h.z > b->lo.z && c.z - h.z < b->hi.z) {
            return true;
        }
    }
    return false;
}

static void nt_region(void *user, float lo_x, float lo_z, float hi_x, float hi_z)
{
    NtWorld *w = user;
    (void)lo_x, (void)lo_z, (void)hi_x, (void)hi_z;
    w->regions++;
}

static bool nt_barrier(void *user, int i, Vec3 *lo, Vec3 *hi)
{
    const NtWorld *w = user;
    (void)i;
    *lo = w->gate.lo;
    *hi = w->gate.hi;
    return true;
}

/* A 20 x 20 m floor (top at y 0); a wall along x = 0 from z = -4 to the far
 * side, 3 m tall; a platform 2 m up in one corner (no stairs: off it is a
 * drop); a pool of lava flush with the floor in another; and a gate box
 * that closes the gap between the wall's end and the near side. */
static NtWorld g_world;

static void nt_world_setup(void)
{
    g_world = (NtWorld){
        .solids = {
            { { -10, -1, -10 }, { 10, 0, 10 } },              /* the floor */
            { { -0.25f, 0, -4 }, { 0.25f, 3, 10 } },          /* the wall */
            { { 5, 0, -9 }, { 9, 2, -5 } },                   /* the platform */
        },
        .solid_count = 3,
        .lava = { { { -8, -1, -8 }, { -4, 0.05f, -5 } } },
        .lava_count = 1,
        .gate = { { -0.25f, 0, -10 }, { 0.25f, 3, -4 } },
    };
}

static Nav3dWorld nt_answers(bool gate)
{
    return (Nav3dWorld){
        .user = &g_world, .trace = nt_trace, .floors = nt_floors, .forbidden = nt_forbidden,
        .region = nt_region, .barrier = nt_barrier, .barrier_count = gate ? 1 : 0,
    };
}

static Nav3dConfig nt_config(void)
{
    Nav3dConfig c = nav3d_config_default();
    c.lo_x = -10.0f;
    c.lo_z = -10.0f;
    c.hi_x = 10.0f;
    c.hi_z = 10.0f;
    c.half = vec3(0.2f, 0.9f, 0.2f);   /* thinner than a column, so the column at a ledge's foot is free */
    c.step_height = 0.5f;
    c.max_drop = 3.0f;
    return c;
}

static Nav3d g_nav, g_spread;

static int nt_find(const Nav3d *n, float x, float y, float z)
{
    return nav3d_find(n, vec3(x, y, z), 0.5f);
}

/* Follows the flow from 'from' to its target; false if it crosses the wall's
 * line (x = 0) where the wall stands, or gets lost. */
static bool nt_follow_keeps_off_wall(const Nav3d *n, int from)
{
    int u = from;
    for (int steps = 0; steps < 2000; steps++) {
        const int v = nav3d_downhill(n, u);
        if (v < 0) return u == n->search.flow_target;
        const Vec3 a = nav3d_pos(n, u), b = nav3d_pos(n, v);
        if ((a.x < 0.0f) != (b.x < 0.0f) && SDL_max(a.z, b.z) > -4.0f) return false;
        u = v;
    }
    return false;
}

/* ---- The tests ----------------------------------------------------------------------- */

static void test_config_default(void)
{
    const Nav3dConfig c = nav3d_config_default();
    CHECK(c.cell > 0.0f && c.cell_most >= c.cell);
    CHECK(c.half.x > 0.0f && c.half.y > 0.0f && c.step_height > 0.0f && c.max_drop >= c.step_height);
}

static void test_round_the_wall(void)
{
    nt_world_setup();
    const Nav3dConfig c = nt_config();
    const Nav3dWorld w = nt_answers(false);
    nav3d_build(&g_nav, &c, &w);
    CHECK(g_nav.built && g_nav.dropped == 0 && g_nav.node_count > 1000);
    CHECK(g_world.regions > 0);
    const int west = nt_find(&g_nav, -3, 0, 5), east = nt_find(&g_nav, 3, 0, 5);
    CHECK(west >= 0 && east >= 0);
    CHECK(nav3d_nearest(&g_nav, vec3(0, 0, 5), 0.2f) < 0 && nav3d_nearest(&g_nav, vec3(0, 3, 5), 0.2f) < 0);   /* nothing in or on the wall */
    CHECK(!nav3d_line(&g_nav, west, nav3d_pos(&g_nav, west), nav3d_pos(&g_nav, east), east));
    nav3d_flow(&g_nav, east);
    const float walk = nav3d_walk(&g_nav, west);
    CHECK(walk < NAV3D_FAR && walk > 2.0f * 9.0f);   /* down to the wall's end at z = -4 and back: about 9 m each way */
    CHECK(nt_follow_keeps_off_wall(&g_nav, west));
    /* The foot of the wall is an edge; the open floor is not. */
    const int foot = nt_find(&g_nav, -0.75f, 0, 5), open = nt_find(&g_nav, -3, 0, 5);
    CHECK(foot >= 0 && (g_nav.nodes[foot].flags & NAV3D_EDGE));
    CHECK(!(g_nav.nodes[open].flags & NAV3D_EDGE));
    /* In the open, a straight line holds. */
    const int a = nt_find(&g_nav, -8, 0, 8), b = nt_find(&g_nav, -2, 0, 2);
    CHECK(nav3d_line(&g_nav, a, nav3d_pos(&g_nav, a), nav3d_pos(&g_nav, b), b));
}

static void test_drop(void)
{
    const int top = nt_find(&g_nav, 7, 2, -7), below = nt_find(&g_nav, 3, 0, -7);
    CHECK(top >= 0 && SDL_fabsf(nav3d_pos(&g_nav, top).y - 2.0f) < 0.05f);
    CHECK(below >= 0 && SDL_fabsf(nav3d_pos(&g_nav, below).y) < 0.05f);
    nav3d_flow(&g_nav, below);
    CHECK(nav3d_walk(&g_nav, top) < NAV3D_FAR);     /* off the edge: a drop of 2 m */
    nav3d_flow(&g_nav, top);
    CHECK(nav3d_walk(&g_nav, below) >= NAV3D_FAR);  /* and no way back up */
    /* The nearest a walker on the floor can get: the platform's foot (2.25 m out, 2 m down). */
    const int near = nav3d_nearest_reachable(&g_nav, below, nav3d_pos(&g_nav, top));
    CHECK(near >= 0 && near != top && SDL_fabsf(nav3d_pos(&g_nav, near).y) < 0.05f);
    CHECK(vec3_length(vec3_sub(nav3d_pos(&g_nav, near), nav3d_pos(&g_nav, top))) < 3.1f);
    /* With a step as high as the platform, it is walked up too. */
    static Nav3d tall;
    Nav3dConfig c = nt_config();
    c.step_height = 2.1f;
    const Nav3dWorld w = nt_answers(false);
    nav3d_build(&tall, &c, &w);
    const int t2 = nt_find(&tall, 7, 2, -7), b2 = nt_find(&tall, 3, 0, -7);
    nav3d_flow(&tall, t2);
    CHECK(nav3d_walk(&tall, b2) < NAV3D_FAR);
}

static void test_forbidden(void)
{
    CHECK(nt_find(&g_nav, -6, 0, -6.5f) < 0);                /* no node over the lava */
    CHECK(nav3d_nearest(&g_nav, vec3(-6, 0, -6.5f), 0.9f) < 0);
    const int west = nt_find(&g_nav, -9.5f, 0, -6.5f), east = nt_find(&g_nav, -2.5f, 0, -6.5f);
    CHECK(west >= 0 && east >= 0);
    CHECK(!nav3d_line(&g_nav, west, nav3d_pos(&g_nav, west), nav3d_pos(&g_nav, east), east));
    nav3d_flow(&g_nav, east);
    CHECK(nav3d_walk(&g_nav, west) < NAV3D_FAR && nav3d_walk(&g_nav, west) > 7.0f);   /* round it, not over it */
    int u = west;
    for (int steps = 0; steps < 2000 && u >= 0 && u != east; steps++) {
        const Vec3 p = nav3d_pos(&g_nav, u);
        CHECK(!(p.x > -8.3f && p.x < -3.7f && p.z > -8.3f && p.z < -4.7f));   /* the body never over the pool */
        u = nav3d_downhill(&g_nav, u);
    }
    CHECK(u == east);
}

/* The walk a..b (seen from above) through the box lo..hi: the map's own rule, written again. */
static bool nt_walk_crosses(Vec3 a, Vec3 b, Vec3 lo, Vec3 hi)
{
    float t0 = 0.0f, t1 = 1.0f;
    for (int k = 0; k < 3; k += 2) {
        const float o = nt_axis(a, k), d = nt_axis(b, k) - o, l = nt_axis(lo, k), u = nt_axis(hi, k);
        if (SDL_fabsf(d) < 1e-6f) {
            if (o < l || o > u) return false;
            continue;
        }
        const float ta = (l - o) / d, tb = (u - o) / d;
        t0 = SDL_max(t0, SDL_min(ta, tb));
        t1 = SDL_min(t1, SDL_max(ta, tb));
        if (t0 > t1) return false;
    }
    return true;
}

/* The barrier cuts EXACTLY the links whose walk passes through its box grown
 * by the body's half width, the same as a look at every link of the map
 * would: the build looks only at the columns round the box (0.141), and a
 * link of the whole map is checked here against the map built without it. */
static void nt_check_cuts(const Nav3d *gated, const Nav3d *open, Vec3 half)
{
    const Vec3 lo = vec3_sub(g_world.gate.lo, vec3(half.x, 0.0f, half.z));
    const Vec3 hi = vec3_add(g_world.gate.hi, vec3(half.x, 0.0f, half.z));
    int cut = 0, wrong = 0;
    for (int u = 0; u < open->node_count; u++) {
        for (int d = 0; d < NAV3D_DIRS; d++) {
            const bool was = (open->nodes[u].links & (1u << d)) != 0, is = (gated->nodes[u].links & (1u << d)) != 0;
            if (!was) {
                wrong += is ? 1 : 0;   /* a barrier never makes a link */
                continue;
            }
            const Vec3 a = nav3d_pos(open, u), b = nav3d_pos(open, nav3d_link_target(open, u, d));
            const float bottom = SDL_min(a.y, b.y), top = SDL_max(a.y, b.y) + half.y * 2.0f;
            const bool crosses = !(top < lo.y || bottom > hi.y) && nt_walk_crosses(a, b, lo, hi);
            wrong += (crosses == is) ? 1 : 0;   /* crossing: cut; not crossing: kept */
            cut += crosses ? 1 : 0;
        }
    }
    CHECK(cut > 0 && wrong == 0);
}

static void test_barrier(void)
{
    const Nav3dConfig c = nt_config();
    const Nav3dWorld w = nt_answers(true);
    nav3d_build(&g_spread, &c, &w);
    const int west = nt_find(&g_spread, -3, 0, 5), east = nt_find(&g_spread, 3, 0, 5);
    nav3d_flow(&g_spread, east);
    CHECK(nav3d_walk(&g_spread, west) >= NAV3D_FAR);   /* the gate closes the only way */
    CHECK(g_spread.node_count == g_nav.node_count);     /* it cuts links, it takes no nodes */
    nt_check_cuts(&g_spread, &g_nav, c.half);
}

static void test_spread_build_and_search(void)
{
    const Nav3dConfig c = nt_config();
    const Nav3dWorld w = nt_answers(false);
    nav3d_build_begin(&g_spread, &c);
    int calls = 0;
    while (!nav3d_build_step(&g_spread, &w, 1)) {
        CHECK(nt_find(&g_spread, -3, 0, 5) < 0);   /* half built: it finds nothing yet */
        calls++;
    }
    CHECK(calls > 0 && calls + 1 == g_spread.build_steps);
    CHECK(g_spread.node_count == g_nav.node_count);
    CHECK(SDL_memcmp(g_spread.nodes, g_nav.nodes, sizeof(NavNode3d) * (size_t)g_nav.node_count) == 0);
    CHECK(SDL_memcmp(g_spread.col_first, g_nav.col_first, sizeof g_nav.col_first) == 0);
    /* A budgeted search over several "ticks" ends where a whole one does. */
    const int from = nt_find(&g_nav, -3, 0, 5), to = nt_find(&g_nav, 3, 0, 5);
    nav3d_flow(&g_nav, to);
    nav3d_select(&g_spread, to);
    int ticks = 0;
    do {
        nav3d_budget(&g_spread, 100);
        nav3d_reach(&g_spread, from);
        ticks++;
    } while (!nav3d_known(&g_spread, from) && ticks < 1000);
    CHECK(ticks > 1 && nav3d_known(&g_spread, from));
    CHECK(SDL_fabsf(nav3d_walk(&g_spread, from) - nav3d_walk(&g_nav, from)) < 0.001f);
    nav3d_budget(&g_spread, -1);
    /* Kept fields: a second target, then the first again, is the same field, still searched. */
    nav3d_select(&g_spread, from);
    nav3d_select(&g_spread, to);
    CHECK(g_spread.search.flow_target == to && nav3d_known(&g_spread, from));
}

/* THE FOLLOWED TARGET (nav3d_follow): a target that moves every "tick" under
 * a small budget. Before any follow there is no field; the first is read as
 * it is searched; a newer one is read where it has already reached; once
 * whole it is read everywhere and equals a whole search to the same node;
 * a target off the map changes nothing; nav3d_select never takes the
 * followed target's fields, however many targets it is asked for. */
static void test_follow(void)
{
    static Nav3d f;
    const Nav3dConfig c = nt_config();
    const Nav3dWorld w = nt_answers(false);
    nav3d_build(&f, &c, &w);
    const int far_node = nt_find(&f, -3, 0, 5), a = nt_find(&f, 3, 0, 5), b = nt_find(&f, 3.5f, 0, 5);
    REQUIRE(far_node >= 0 && a >= 0 && b >= 0 && a != b);
    nav3d_select_followed(&f, far_node);
    CHECK(!nav3d_known(&f, far_node) && nav3d_walk(&f, far_node) >= NAV3D_FAR);
    nav3d_follow(&f, a);
    nav3d_select_followed(&f, far_node);
    CHECK(f.search.flow_target == a);
    /* The target steps between a and b every tick; the budget is small. */
    int ticks = 0;
    do {
        nav3d_budget(&f, 100);
        nav3d_follow(&f, (ticks & 1) ? a : b);
        nav3d_select_followed(&f, far_node);
        nav3d_reach(&f, far_node);
        ticks++;
    } while (!nav3d_known(&f, far_node) && ticks < 1000);
    CHECK(ticks > 1 && nav3d_known(&f, far_node) && nav3d_walk(&f, far_node) < NAV3D_FAR);
    CHECK(nav3d_downhill(&f, far_node) >= 0);
    /* Held still, the newer search finishes and is read; it is a whole search to that node. */
    nav3d_budget(&f, -1);
    nav3d_follow(&f, b);
    nav3d_follow(&f, b);
    CHECK(f.search.follow_back < 0 && f.search.flow_targets[f.search.follow_front] == b);
    nav3d_select_followed(&f, far_node);
    nav3d_flow(&g_nav, b);
    CHECK(f.search.flow_target == b && SDL_fabsf(nav3d_walk(&f, far_node) - nav3d_walk(&g_nav, far_node)) < 0.001f);
    nav3d_follow(&f, -1);
    CHECK(f.search.follow_back < 0 && f.search.flow_targets[f.search.follow_front] == b);
    /* Many other targets through nav3d_select: the followed fields stay. */
    for (int t = 0; t < 4 * NAV3D_FLOW_SLOTS; t++) nav3d_select(&f, (t * 37) % f.node_count);
    CHECK(f.search.flow_targets[f.search.follow_front] == b && f.search.heap_count[f.search.follow_front] == 0);
    for (int s = 0; s < NAV3D_FLOW_SLOTS; s++) CHECK(s != f.search.follow_front);
    /* Under a budget, nav3d_select begins at most NAV3D_NEW_SEARCHES new searches a tick: the next new
     * target has no field until the next nav3d_budget; a kept one is still selected. */
    const int kept = (4 * NAV3D_FLOW_SLOTS - 1) * 37 % f.node_count;
    nav3d_budget(&f, 1000);
    int begun = 0;
    for (int t = 0; t < NAV3D_NEW_SEARCHES + 1; t++) {
        nav3d_select(&f, a + t);
        begun += f.search.flow_target == a + t ? 1 : 0;
    }
    CHECK(begun == NAV3D_NEW_SEARCHES && f.search.flow_target < 0 && !nav3d_known(&f, far_node));
    nav3d_select(&f, kept);
    CHECK(f.search.flow_target == kept);
    nav3d_budget(&f, 1000);
    nav3d_select(&f, a + NAV3D_NEW_SEARCHES);
    CHECK(f.search.flow_target == a + NAV3D_NEW_SEARCHES);
    nav3d_budget(&f, -1);
}

static void test_empty(void)
{
    static NtWorld nothing;
    nothing = (NtWorld){ 0 };
    Nav3dWorld w = nt_answers(false);
    w.user = &nothing;
    w.forbidden = NULL;
    w.region = NULL;
    const Nav3dConfig c = nt_config();
    nav3d_build(&g_spread, &c, &w);
    CHECK(g_spread.built && g_spread.node_count == 0);
    CHECK(nav3d_find(&g_spread, vec3(0, 0, 0), 1.0f) < 0 && nav3d_downhill(&g_spread, -1) < 0);
    CHECK(nav3d_walk(&g_spread, 0) >= NAV3D_FAR);
    /* No config: the defaults, as the pools' *_init take NULL. */
    nav3d_build(&g_spread, NULL, &w);
    const Nav3dConfig d = nav3d_config_default();
    CHECK(g_spread.built && g_spread.cfg.cell == d.cell && g_spread.cfg.step_height == d.step_height);
}

/* ---- Why not ------------------------------------------------------------------------- */

/* A world of traps: a thin wall along x = 0 with a doorway (z -1 .. 1) whose
 * lintel hangs 1.5 m up, too low for the 1.8 m body; a platform 0.8 m up
 * (the step is 0.5); one 4 m up (the drop is 3 at most); a slab hanging
 * half a metre over the floor; lava. */
static void nt_trap_world_setup(void)
{
    g_world = (NtWorld){
        .solids = {
            { { -10, -1, -10 }, { 10, 0, 10 } },                  /* the floor */
            { { -0.03f, 0, -10 }, { 0.03f, 3, -1 } },             /* the wall, south of the doorway */
            { { -0.03f, 0, 1 }, { 0.03f, 3, 10 } },               /* and north of it */
            { { -0.03f, 1.5f, -1 }, { 0.03f, 3, 1 } },            /* the lintel */
            { { 5, 0, 5 }, { 9, 0.8f, 9 } },                      /* a platform a step too high */
            { { -9, 0, 5 }, { -5, 4, 9 } },                       /* a platform a drop too high */
            { { 3, 0.5f, -8 }, { 4, 1, -7 } },                    /* a slab hanging low */
        },
        .solid_count = 7,
        .lava = { { { -8, -1, -8 }, { -4, 0.05f, -5 } } },
        .lava_count = 1,
        .gate = { { -0.25f, 0, -10 }, { 0.25f, 3, -4 } },
    };
}

static void test_why_not(void)
{
    static Nav3d traps;
    nt_trap_world_setup();
    const Nav3dConfig c = nt_config();
    const Nav3dWorld w = nt_answers(false);
    nav3d_build(&traps, &c, &w);
    const float body = c.half.y * 2.0f + 0.02f;
    Nav3dReason r;
    char text[160];
    /* Through the doorway: the lintel. The place named is in the doorway. */
    const int west = nt_find(&traps, -5, 0, 0);
    REQUIRE(west >= 0);
    CHECK(!nav3d_why_unreached(&traps, &w, west, vec3(5, 0, 0), &r) && r.why == NAV3D_WHY_HEADROOM);
    CHECK(SDL_fabsf(r.have - 1.5f) < 0.03f && SDL_fabsf(r.need - body) < 0.001f);
    CHECK(SDL_fabsf(r.at.x) < 0.5f && SDL_fabsf(r.at.z) < 1.0f && SDL_fabsf(r.towards.x) < 0.5f && r.towards.x > r.at.x);
    nav3d_reason_text(&r, text, sizeof text);
    CHECK(strstr(text, "the headroom is too low (1.50 m, a body needs 1.82 m)") != NULL && strstr(text, "at (-0.25, 0.00,") != NULL);
    /* What can be walked to says so, and names no fault. */
    CHECK(nav3d_why_unreached(&traps, &w, west, vec3(-5, 0, 3), &r) && r.why == NAV3D_WHY_NONE);
    /* The same step asked for alone; and the wall beside the doorway. */
    const int at_door = nt_find(&traps, -0.25f, 0, 0.25f), at_wall = nt_find(&traps, -0.25f, 0, 5.25f);
    REQUIRE(at_door >= 0 && at_wall >= 0);
    CHECK(nav3d_why_link(&traps, &w, at_door, 0, &r) == NAV3D_WHY_HEADROOM && nav3d_why_link(&traps, &w, at_door, 4, &r) == NAV3D_WHY_NONE);
    CHECK(nav3d_why_link(&traps, &w, at_wall, 0, &r) == NAV3D_WHY_BLOCKED && r.have == 0.0f && r.need == 0.0f);
    CHECK(nav3d_why_link(&traps, &w, -1, 0, &r) == NAV3D_WHY_OUTSIDE && nav3d_why_link(&traps, &w, at_wall, 8, NULL) == NAV3D_WHY_OUTSIDE);
    /* A platform a step too high, from the floor east of the wall. */
    const int east = nt_find(&traps, 3, 0, 0);
    REQUIRE(east >= 0);
    CHECK(!nav3d_why_unreached(&traps, &w, east, vec3(7, 0.8f, 7), &r) && r.why == NAV3D_WHY_RISE);
    CHECK(SDL_fabsf(r.have - 0.8f) < 0.03f && SDL_fabsf(r.need - 0.5f) < 0.001f && SDL_fabsf(r.towards.y - 0.8f) < 0.03f);
    nav3d_reason_text(&r, text, sizeof text);
    CHECK(strstr(text, "the step up is too high (0.80 m, at most 0.50 m)") != NULL);
    /* Down from 4 m: the drop. */
    const int high = nt_find(&traps, -7, 4, 7);
    REQUIRE(high >= 0);
    CHECK(!nav3d_why_unreached(&traps, &w, high, vec3(-3, 0, 7), &r) && r.why == NAV3D_WHY_DROP && SDL_fabsf(r.have - 4.0f) < 0.03f && r.need == 3.0f);
    /* One place: under the hanging slab, in the lava, inside the tall platform, on the floor, off the map. */
    CHECK(nav3d_why_stand(&traps, &w, vec3(3.25f, 0, -7.25f), &r) == NAV3D_WHY_HEADROOM && SDL_fabsf(r.have - 0.5f) < 0.03f);
    CHECK(SDL_fabsf(r.at.x - 3.25f) < 0.001f && r.at.y == 0.0f);
    CHECK(nav3d_why_stand(&traps, &w, vec3(-6, 0, -6.5f), NULL) == NAV3D_WHY_FORBIDDEN);
    CHECK(nav3d_why_stand(&traps, &w, vec3(-7.25f, 0, 7.25f), &r) == NAV3D_WHY_NO_ROOM && r.need == 0.0f);
    CHECK(nav3d_why_stand(&traps, &w, vec3(3, 0.1f, 3), &r) == NAV3D_WHY_NONE && nav3d_why_stand(&traps, &w, vec3(20, 0, 0), &r) == NAV3D_WHY_OUTSIDE);
    /* A place nothing can stand at is itself the answer. */
    CHECK(!nav3d_why_unreached(&traps, &w, east, vec3(3.25f, 0, -7.25f), &r) || r.why == NAV3D_WHY_NONE);
    CHECK(!nav3d_why_unreached(&traps, &w, east, vec3(20, 0, 0), &r) && r.why == NAV3D_WHY_OUTSIDE && !nav3d_why_unreached(&traps, &w, -1, vec3(0, 0, 0), &r));
    /* The questions change nothing: the map answers as before, byte for byte. */
    static Nav3d again;
    nav3d_build(&again, &c, &w);
    CHECK(traps.node_count == again.node_count && SDL_memcmp(traps.nodes, again.nodes, sizeof(NavNode3d) * (size_t)again.node_count) == 0);
    CHECK(SDL_memcmp(traps.seen, again.seen, sizeof again.seen) == 0);
    /* A barrier: the walk is free, the link is cut. */
    nt_world_setup();
    const Nav3dWorld gated = nt_answers(true);
    nav3d_build(&traps, &c, &gated);
    const int south = nt_find(&traps, -3, 0, -9.25f);
    REQUIRE(south >= 0);
    CHECK(!nav3d_why_unreached(&traps, &gated, south, vec3(3, 0, -9.25f), &r) && r.why == NAV3D_WHY_BARRIER);
    nav3d_reason_text(&r, text, sizeof text);
    CHECK(strstr(text, "a barrier") != NULL);
    static Nav3d unbuilt;
    CHECK(nav3d_why_stand(&unbuilt, &w, vec3(0, 0, 0), &r) == NAV3D_WHY_OUTSIDE);
}

/* ---- Relinking (nav3d_relink_box) ------------------------------------------------- */

static bool nt_gates(void *user, int i, Vec3 *lo, Vec3 *hi)
{
    const NtWorld *w = user;
    *lo = w->gates[i].lo;
    *hi = w->gates[i].hi;
    return w->shut[i];
}

static Uint32 nt_rng;

static float nt_rand(float lo, float hi)
{
    nt_rng = nt_rng * 1664525u + 1013904223u;
    return lo + (hi - lo) * (float)(nt_rng >> 8) / 16777216.0f;
}

/* A seeded 24 x 24 m world: a floor, walls, platforms a storey up with a step
 * up to each (two or three nodes stacked in a column), and gates: one across
 * a wall's gap, one at the grid's border, two that overlap, the rest
 * anywhere. Each gate shut or open at random. */
static void nt_relink_world_setup(Uint32 seed)
{
    nt_rng = seed;
    g_world = (NtWorld){ .solids = { { { -12, -1, -12 }, { 12, 0, 12 } } }, .solid_count = 1 };
    NtWorld *w = &g_world;
    for (int i = 0; i < 8; i++) {   /* walls, half along x, half along z */
        const float x = nt_rand(-10, 10), z = nt_rand(-10, 10), len = nt_rand(2, 8);
        w->solids[w->solid_count++] = (i & 1) ? (NtBox){ { x - 0.2f, 0, z }, { x + 0.2f, 2.5f, z + len } }
                                              : (NtBox){ { x, 0, z - 0.2f }, { x + len, 2.5f, z + 0.2f } };
    }
    for (int i = 0; i < 4; i++) {   /* platforms (their top 2.3 m up, room under them) and a stair of steps */
        const float x = nt_rand(-10, 6), z = nt_rand(-10, 6), top = nt_rand(2.25f, 2.4f);
        w->solids[w->solid_count++] = (NtBox){ { x, top - 0.2f, z }, { x + 4, top, z + 4 } };
        for (int k = 1; k <= 5; k++) {
            const float step = top * (float)k / 6.0f;
            w->solids[w->solid_count++] = (NtBox){ { x - 0.5f * (float)k, 0, z }, { x - 0.5f * (float)(k - 1), step, z + 1 } };
        }
    }
    const float gx = w->solids[1].lo.x, gz = w->solids[1].lo.z;
    w->gates[0] = (NtBox){ { gx - 1.0f, 0, gz - 0.3f }, { gx, 3, gz + 0.3f } };       /* beside the first wall's end */
    w->gates[1] = (NtBox){ { 11.0f, 0, nt_rand(-8, 8) }, { 12.5f, 3, 0 } };          /* at the grid's border (and past it) */
    w->gates[1].hi.z = w->gates[1].lo.z + 1.5f;
    const float ox = nt_rand(-8, 8), oz = nt_rand(-8, 8);
    w->gates[2] = (NtBox){ { ox, 0, oz }, { ox + 2.0f, 3, oz + 0.4f } };              /* two that overlap */
    w->gates[3] = (NtBox){ { ox + 1.0f, 0, oz - 1.0f }, { ox + 1.4f, 3, oz + 1.0f } };
    for (int i = 4; i < 6; i++) {
        const float x = nt_rand(-11, 10), z = nt_rand(-11, 10);
        w->gates[i] = (NtBox){ { x, nt_rand(-0.5f, 1.0f), z }, { x + nt_rand(0.3f, 2.5f), 3, z + nt_rand(0.3f, 2.5f) } };
    }
    w->gate_count = 6;
    for (int i = 0; i < 6; i++) w->shut[i] = nt_rand(0, 1) < 0.5f;
}

static Nav3dWorld nt_relink_answers(void)
{
    Nav3dWorld a = nt_answers(false);
    a.barrier = nt_gates;
    a.barrier_count = g_world.gate_count;
    return a;
}

static Nav3dConfig nt_relink_config(void)
{
    Nav3dConfig c = nt_config();
    c.lo_x = c.lo_z = -12.0f;
    c.hi_x = c.hi_z = 12.0f;
    return c;
}

/* The two maps are the same, byte for byte: nodes, links, layers, edges, columns. */
static bool nt_same_map(const Nav3d *a, const Nav3d *b)
{
    return a->node_count == b->node_count &&
           SDL_memcmp(a->nodes, b->nodes, sizeof(NavNode3d) * (size_t)a->node_count) == 0 &&
           SDL_memcmp(a->col_first, b->col_first, sizeof a->col_first) == 0 &&
           SDL_memcmp(a->col_count, b->col_count, sizeof a->col_count) == 0;
}

/* Every node's walk to the current target is the same on both. */
static bool nt_same_walks(const Nav3d *a, const Nav3d *b)
{
    for (int u = 0; u < a->node_count; u++) {
        if (SDL_fabsf(nav3d_walk(a, u) - nav3d_walk(b, u)) > 0.001f) return false;
    }
    return true;
}

/* For several seeds, each gate in turn opens or shuts and the map is
 * relinked round it: always the map a whole build gives, with the new
 * state; links do change (the test is not empty). A box off the grid
 * changes nothing. A thin solid that comes and goes is relinked the same. */
static void test_relink_same_as_build(void)
{
    const Nav3dConfig c = nt_relink_config();
    int changed = 0, multi = 0, slab = 0;
    for (Uint32 seed = 1; seed <= 6; seed++) {
        nt_relink_world_setup(seed * 2654435761u);
        const Nav3dWorld w = nt_relink_answers();
        nav3d_build(&g_nav, &c, &w);
        for (int i = 0; i < g_nav.side_x * g_nav.side_z; i++) multi += g_nav.col_count[i] > 1 ? 1 : 0;
        for (int round = 0; round < 2; round++) {
            for (int k = 0; k < g_world.gate_count; k++) {
                static NavNode3d before[NAV3D_MAX_NODES];
                SDL_memcpy(before, g_nav.nodes, sizeof(NavNode3d) * (size_t)g_nav.node_count);
                g_world.shut[k] = !g_world.shut[k];
                nav3d_relink_box(&g_nav, &w, g_world.gates[k].lo, g_world.gates[k].hi);
                nav3d_build(&g_spread, &c, &w);
                CHECK(nt_same_map(&g_nav, &g_spread));
                changed += SDL_memcmp(before, g_nav.nodes, sizeof(NavNode3d) * (size_t)g_nav.node_count) != 0 ? 1 : 0;
            }
        }
        nav3d_relink_box(&g_nav, &w, vec3(40, 0, 40), vec3(41, 3, 41));
        CHECK(nt_same_map(&g_nav, &g_spread));
        /* A solid that comes and goes between the columns' middles (a thin
         * slab no body stands in: the nodes stay), relinked round its box. */
        const float mx = SDL_floorf(nt_rand(-10, 10)), mz = nt_rand(-10, 6);
        g_world.solids[g_world.solid_count++] = (NtBox){ { mx - 0.03f, 0, mz }, { mx + 0.03f, 2.5f, mz + 3 } };
        for (int k = 0; k < 2; k++) {
            if (k == 1) g_world.solid_count--;
            SDL_memcpy(&g_spread, &g_nav, sizeof g_nav);
            nav3d_relink_box(&g_nav, &w, vec3(mx - 0.03f, 0, mz), vec3(mx + 0.03f, 2.5f, mz + 3));
            slab += SDL_memcmp(g_spread.nodes, g_nav.nodes, sizeof(NavNode3d) * (size_t)g_nav.node_count) != 0 ? 1 : 0;
            nav3d_build(&g_spread, &c, &w);
            CHECK(nt_same_map(&g_nav, &g_spread));
        }
    }
    CHECK(changed >= 40 && multi > 0 && slab >= 8);
}

/* The flow fields after a relink: a whole field that met the gate's columns
 * is made new and, searched again, equals a search on a fresh build; a field
 * that has not met them (a search only begun, far away) is kept and, once
 * finished, equals the fresh one too; the followed target's field begins
 * again at once, towards the same node. */
static void test_relink_fields(void)
{
    const Nav3dConfig c = nt_relink_config();
    nt_relink_world_setup(7u);
    for (int k = 0; k < g_world.gate_count; k++) g_world.shut[k] = false;
    g_world.gates[0] = (NtBox){ { -1, 0, -1 }, { 1, 3, 1 } };   /* a gate in the middle, open */
    const Nav3dWorld w = nt_relink_answers();
    nav3d_build(&g_nav, &c, &w);
    int near = -1, far_node = -1;
    for (int u = 0; u < g_nav.node_count && (near < 0 || far_node < 0); u++) {
        const Vec3 p = nav3d_pos(&g_nav, u);
        if (near < 0 && p.y < 0.1f && SDL_fabsf(p.x) < 2.5f && SDL_fabsf(p.z) < 2.5f && SDL_fabsf(p.x) > 1.5f) near = u;
        if (far_node < 0 && p.y < 0.1f && p.x > 9 && p.z > 9) far_node = u;
    }
    REQUIRE(near >= 0 && far_node >= 0);
    nav3d_flow(&g_nav, near);                  /* whole: it meets the middle */
    nav3d_budget(&g_nav, 0);
    nav3d_select(&g_nav, far_node);            /* begun only: the target is all it has met */
    nav3d_budget(&g_nav, -1);
    nav3d_follow(&g_nav, near);
    nav3d_select_followed(&g_nav, far_node);
    nav3d_reach(&g_nav, far_node);
    const int front = g_nav.search.follow_front;
    g_world.shut[0] = true;
    nav3d_relink_box(&g_nav, &w, g_world.gates[0].lo, g_world.gates[0].hi);
    nav3d_build(&g_spread, &c, &w);
    REQUIRE(nt_same_map(&g_nav, &g_spread));
    int kept_near = 0, kept_far = 0;
    for (int s = 0; s < NAV3D_FLOW_SLOTS; s++) {
        kept_near += g_nav.search.flow_targets[s] == near ? 1 : 0;
        kept_far += g_nav.search.flow_targets[s] == far_node ? 1 : 0;
    }
    CHECK(kept_near == 0 && kept_far == 1);
    CHECK(g_nav.search.follow_front == front && g_nav.search.flow_targets[front] == near && g_nav.search.heap_count[front] == 1);
    for (int pass = 0; pass < 2; pass++) {
        const int target = pass == 0 ? near : far_node;
        nav3d_flow(&g_nav, target);
        nav3d_flow(&g_spread, target);
        CHECK(g_nav.search.flow_target == target && nt_same_walks(&g_nav, &g_spread));
    }
    nav3d_select_followed(&g_nav, far_node);
    for (int u = 0; u < g_nav.node_count; u++) nav3d_reach(&g_nav, u);   /* the whole search */
    nav3d_flow(&g_spread, near);
    CHECK(g_nav.search.flow_target == near && nt_same_walks(&g_nav, &g_spread));
    /* The other way, a door that OPENS (walks get shorter): a field searched
     * part of the way, short of the gate's columns, is kept, and finished it
     * is the fresh build's. */
    g_world.shut[0] = true;
    nav3d_build(&g_nav, &c, &w);
    nav3d_budget(&g_nav, 0);
    nav3d_select(&g_nav, far_node);
    nav3d_budget(&g_nav, 200);
    nav3d_reach(&g_nav, near);
    nav3d_budget(&g_nav, -1);
    const int slot = g_nav.search.flow_slot;
    int settled = 0, met = 0;
    for (int u = 0; u < g_nav.node_count; u++) {
        const Vec3 p = nav3d_pos(&g_nav, u);
        settled += g_nav.search.row[u].walk[slot] < NAV3D_FAR ? 1 : 0;
        /* The columns a relink round the gate looks at: its box, the body's half width, three columns. */
        met += (g_nav.search.row[u].walk[slot] < NAV3D_FAR && SDL_fabsf(p.x) < 3.0f && SDL_fabsf(p.z) < 3.0f) ? 1 : 0;
    }
    REQUIRE(settled > 100 && met == 0);
    g_world.shut[0] = false;
    nav3d_relink_box(&g_nav, &w, g_world.gates[0].lo, g_world.gates[0].hi);
    nav3d_build(&g_spread, &c, &w);
    CHECK(nt_same_map(&g_nav, &g_spread) && g_nav.search.flow_targets[slot] == far_node && g_nav.search.flow_target == far_node);
    nav3d_flow(&g_nav, far_node);
    nav3d_flow(&g_spread, far_node);
    CHECK(nt_same_walks(&g_nav, &g_spread));
    /* An unbuilt map: nothing to relink. */
    static Nav3d unbuilt;
    nav3d_build_begin(&unbuilt, &c);
    nav3d_relink_box(&unbuilt, &w, vec3(-1, 0, -1), vec3(1, 3, 1));
    CHECK(!unbuilt.built && unbuilt.node_count == 0);
}

/* ---- The search state alone ------------------------------------------------------- */

/* A few ticks of play on 'n': the followed target steps between a and b
 * under a small budget, a walker far off reads it, and a kept field to
 * 'other' is searched part of the way. */
static void nt_play(Nav3d *n, int ticks, int a, int b, int far_node, int other)
{
    for (int t = 0; t < ticks; t++) {
        nav3d_budget(n, 40);
        nav3d_follow(n, (t & 1) ? a : b);
        nav3d_select_followed(n, far_node);
        nav3d_reach(n, far_node);
        nav3d_select(n, other);
        nav3d_reach(n, far_node);
    }
}

/* The search state of two maps of the same nodes holds the same bytes. */
static bool nt_same_search(const Nav3d *x, const Nav3d *y)
{
    return x->node_count == y->node_count && SDL_memcmp(&x->search, &y->search, nav3d_search_live(x)) == 0;
}

static void test_search_save(void)
{
    static Nav3d live, rebuilt, other_map, loaded;
    static Uint8 bytes[400000];
    nt_world_setup();   /* the relink tests before this one left their own world */
    const Nav3dConfig c = nt_config();
    const Nav3dWorld w = nt_answers(false);
    nav3d_build(&live, &c, &w);
    const int far_node = nt_find(&live, -3, 0, 5), a = nt_find(&live, 3, 0, 5), b = nt_find(&live, 3.5f, 0, 5);
    const int other = nt_find(&live, 8, 0, 8);
    REQUIRE(far_node >= 0 && a >= 0 && b >= 0 && other >= 0);
    nt_play(&live, 7, a, b, far_node, other);
    REQUIRE(live.search.follow_front >= 0 && live.search.heap_count[live.search.flow_slot] > 0);   /* searches part way */

    /* Saved alone: only the rows of the map's nodes. */
    SnapSet set;
    snap_set_begin(&set, 1, 77);
    REQUIRE(nav3d_search_add(&live, &set, "nav"));
    const size_t bound = snap_set_bound(&set), used = snap_encode(&set, bytes, sizeof bytes);
    REQUIRE(bound <= sizeof bytes && used > 0);
    CHECK(nav3d_search_live(&live) == offsetof(Nav3dSearch, row) + (size_t)live.node_count * sizeof(Nav3dSearchRow));
    CHECK(bound < sizeof(Nav3dSearch) / 10);
    printf("  search state: %zu bytes (live here: %zu for %d nodes; saved: %zu); the map: %zu bytes\n",
           sizeof(Nav3dSearch), nav3d_search_live(&live), live.node_count, used, offsetof(Nav3d, search));

    /* Put back onto a map built again from the same world: the same state,
     * and the same play from there on, byte for byte. */
    nav3d_build(&rebuilt, &c, &w);
    CHECK(nav3d_map_key(&rebuilt) == nav3d_map_key(&live) && nav3d_map_key(&live) != 0);
    snap_set_begin(&set, 1, 77);
    REQUIRE(nav3d_search_add(&rebuilt, &set, "nav"));
    CHECK(snap_decode(&set, bytes, used) == SNAP_OK);
    CHECK(nav3d_search_restored(&rebuilt) && nt_same_search(&live, &rebuilt));

    /* The order a load from a file has: a Nav3d never built, the bytes
     * decoded into it, THEN the map built (its doors come back in the same
     * decode), spread over calls. nav3d_build_map keeps the state decoded;
     * nav3d_build would have emptied it. */
    snap_set_begin(&set, 1, 77);
    REQUIRE(nav3d_search_add(&loaded, &set, "nav"));
    CHECK(snap_decode(&set, bytes, used) == SNAP_OK);
    nav3d_build_map_begin(&loaded, &c);
    while (!nav3d_build_step(&loaded, &w, 1)) {}
    CHECK(nav3d_search_restored(&loaded) && nt_same_search(&live, &loaded));
    nt_play(&live, 9, a, b, far_node, other);
    nt_play(&rebuilt, 9, a, b, far_node, other);
    nt_play(&loaded, 9, a, b, far_node, other);
    CHECK(nt_same_search(&live, &rebuilt) && nt_same_search(&live, &loaded));
    snap_set_begin(&set, 1, 77);   /* the same after a whole nav3d_build_map */
    REQUIRE(nav3d_search_add(&loaded, &set, "nav"));
    CHECK(snap_decode(&set, bytes, used) == SNAP_OK);
    nav3d_build_map(&loaded, &c, &w);
    CHECK(nav3d_search_restored(&loaded));
    snap_set_begin(&set, 1, 77);   /* and nav3d_build, as ever, begins the searches again */
    REQUIRE(nav3d_search_add(&loaded, &set, "nav"));
    CHECK(snap_decode(&set, bytes, used) == SNAP_OK);
    nav3d_build(&loaded, &c, &w);
    CHECK(!nav3d_search_restored(&loaded) && loaded.search.follow_front < 0);
    nav3d_select_followed(&live, far_node);
    nav3d_select_followed(&rebuilt, far_node);
    CHECK(nav3d_downhill(&live, far_node) == nav3d_downhill(&rebuilt, far_node) && nt_same_walks(&live, &rebuilt));

    /* Onto ANOTHER map (the gate shut: other links) the state is refused and emptied. */
    const Nav3dWorld gated = nt_answers(true);
    nav3d_build(&other_map, &c, &gated);
    CHECK(nav3d_map_key(&other_map) != nav3d_map_key(&live));
    snap_set_begin(&set, 1, 77);
    REQUIRE(nav3d_search_add(&other_map, &set, "nav"));
    CHECK(snap_decode(&set, bytes, used) == SNAP_OK);   /* the bytes are sound ... */
    CHECK(!nav3d_search_restored(&other_map));          /* ... but not for this map */
    CHECK(other_map.search.flow_target < 0 && other_map.search.follow_front < 0 && other_map.search.flow_targets[0] < 0);
    nav3d_flow(&other_map, a);
    CHECK(nav3d_known(&other_map, far_node));   /* and it searches again from nothing */

    /* A sound key with a number out of range (a queue holding a node past the map): refused. */
    CHECK(nav3d_search_copy(&rebuilt, &live) && nt_same_search(&live, &rebuilt));
    const int f = rebuilt.search.follow_front;
    rebuilt.search.row[0].heap[f] = 0xFFFF;
    rebuilt.search.heap_count[f] = SDL_max(rebuilt.search.heap_count[f], 1);
    CHECK(!nav3d_search_restored(&rebuilt) && rebuilt.search.follow_front < 0);
    CHECK(nav3d_search_copy(&rebuilt, &live));
    rebuilt.search.follow_back = rebuilt.search.follow_front;   /* the two followed fields one and the same */
    CHECK(!nav3d_search_restored(&rebuilt));

    /* Copying needs the same map; reset keeps the map. */
    CHECK(!nav3d_search_copy(&other_map, &live) && other_map.search.flow_target < 0);
    nav3d_search_reset(&live);
    nav3d_build(&rebuilt, &c, &w);
    CHECK(nt_same_map(&live, &rebuilt) && live.search.flow_target < 0 && live.search.follow_front < 0);
    nav3d_flow(&live, a);
    nav3d_flow(&rebuilt, a);
    CHECK(nt_same_walks(&live, &rebuilt));

    /* A map relinked to the same links as a whole build has the same key. */
    nav3d_build(&other_map, &c, &gated);
    const Nav3dWorld opened = nt_answers(false);
    nav3d_relink_box(&other_map, &opened, g_world.gate.lo, g_world.gate.hi);
    CHECK(nav3d_map_key(&other_map) == nav3d_map_key(&live));

    /* An unbuilt map: no key, and nothing is restored onto it. */
    static Nav3d unbuilt;
    nav3d_build_begin(&unbuilt, &c);
    CHECK(nav3d_map_key(&unbuilt) == 0 && !nav3d_search_restored(&unbuilt));
}

int main(void)
{
    test_config_default();
    test_round_the_wall();
    test_drop();
    test_forbidden();
    test_barrier();
    test_spread_build_and_search();
    test_follow();
    test_empty();
    test_why_not();
    test_relink_same_as_build();
    test_relink_fields();
    test_search_save();
    return test_finish();
}
