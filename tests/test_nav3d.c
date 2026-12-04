/* =============================================================================
 * tests/test_nav3d.c: the walking map (systems/nav3d.h), with no window
 *
 * A tiny world of boxes, answered through the map's callbacks the way a game
 * answers them from its own walls (Nav3dWorld): a floor, a wall to walk
 * round, a platform to drop off, a pool of lava (a forbidden spot) and a
 * barrier that can close the gap at the wall's end. The map is built from
 * it, and the tests check what a walker would see: the way round the wall,
 * a drop that is one way only, no node over the lava, the barrier cutting
 * the way, the edge flags, and that a build spread over calls and a search
 * spread over ticks give what a whole one gives.
 *
 * Names here carry an nt_ (or Nt) prefix: this test is built with every
 * game, and test_common.h brings in that game's own headers.
 * A Nav3d is big (megabytes): the maps are 'static', never on the stack.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/nav3d.h"

/* ---- The tiny world ------------------------------------------------------------- */

typedef struct NtBox {
    Vec3 lo, hi;
} NtBox;

typedef struct NtWorld {
    NtBox solids[8];
    int   solid_count;
    NtBox lava[2];        /* forbidden: a walker must keep off it */
    int   lava_count;
    NtBox gate;           /* the barrier */
    int   regions;        /* how many times the map said a block's area (Nav3dWorld.region) */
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
        if (v < 0) return u == n->flow_target;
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

static void test_barrier(void)
{
    const Nav3dConfig c = nt_config();
    const Nav3dWorld w = nt_answers(true);
    nav3d_build(&g_spread, &c, &w);
    const int west = nt_find(&g_spread, -3, 0, 5), east = nt_find(&g_spread, 3, 0, 5);
    nav3d_flow(&g_spread, east);
    CHECK(nav3d_walk(&g_spread, west) >= NAV3D_FAR);   /* the gate closes the only way */
    CHECK(g_spread.node_count == g_nav.node_count);     /* it cuts links, it takes no nodes */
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
    CHECK(g_spread.flow_target == to && nav3d_known(&g_spread, from));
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

int main(void)
{
    test_config_default();
    test_round_the_wall();
    test_drop();
    test_forbidden();
    test_barrier();
    test_spread_build_and_search();
    test_empty();
    test_why_not();
    return test_finish();
}
