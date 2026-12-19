/* =============================================================================
 * tests/test_crowd3d.c: a crowd of walkers in a level of rooms (systems/walker3d.h, systems/nav3d.h)
 *
 * A level of 4 x 4 rooms, 16 m a side, joined by doorways, and a full pool
 * of WALKERS3_MAX walkers on its walking map, the map's search held to a
 * game's budget of nodes a tick (nav3d_budget):
 *   - 216 WANDERERS stand by the rooms' walls, where half the spots round
 *     them are in the next room (behind the wall); they never notice the
 *     target;
 *   - 40 CHASERS start in the far rooms and hunt a target that walks a
 *     circle in one room, so the node it stands on changes several times a
 *     second.
 * Every chaser must come within 3 m of the target, and no walker that has
 * somewhere to go (a wanderer on its way, a chaser not yet at the crowd
 * round the target) may stand still for 2 s, and a quarter of the
 * wanderers at least must wander through a doorway into another room (none
 * did on 0.142 and 0.143, when a wander went only where a straight walk
 * reached). Before 0.142 each wanderer
 * searched the map for its own spot and each chaser for the node the target
 * stood on when it last asked: more searches than the map keeps, each
 * thrown away before it reached the walkers, so they stood. The same spawns
 * twice play the same, and the cost of a tick is printed. Names carry a cr_
 * prefix; the map and the pools are big, so they are static.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/brush3d.h"
#include "systems/walker3d.h"

static const float CR_TICK = 1.0f / 60.0f;
enum {
    CR_BRUSHES = 40,
    CR_CHASERS = 40,
    CR_BUDGET = 4000,   /* nodes a tick, a game's (the halls example's tuning) */
};

typedef struct CrLevel {
    Brush3 brushes[CR_BRUSHES];
    int    count;
} CrLevel;

static CrLevel cr_level;
static Nav3d   cr_nav;

static void cr_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    const CrLevel *l = user;
    brush3_trace_begin(out);
    for (int i = 0; i < l->count; i++) {
        if (brush3_trace_may_touch(&l->brushes[i], start, end, half)) brush3_trace_clip(out, &l->brushes[i], i, start, end, half);
    }
    brush3_trace_finish(out, start, end);
}

static void cr_nav_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Nav3dTrace *out)
{
    Trace3 t;
    cr_trace(user, start, end, half, &t);
    *out = (Nav3dTrace){ t.fraction, t.start_solid, t.end, t.normal };
}

static int cr_floors(void *user, float x, float z, float min_normal_y, float *tops, int max)
{
    const CrLevel *l = user;
    (void)min_normal_y;
    int n = 0;
    for (int i = 0; i < l->count && n < max; i++) {
        const Brush3 *b = &l->brushes[i];
        if (x >= b->mins.x && x <= b->maxs.x && z >= b->mins.z && z <= b->maxs.z) tops[n++] = b->maxs.y;
    }
    return n;
}

static void cr_box(Vec3 lo, Vec3 hi)
{
    if (cr_level.count < CR_BRUSHES) brush3_box(&cr_level.brushes[cr_level.count++], lo, hi, 0);
}

/* A floor 64 x 64 m round the origin, walls round it, and walls at -16, 0
 * and 16 across x and across z, each with a 2 m doorway in the middle of
 * every room's side (at -24, -8, 8 and 24). */
static void cr_build(void)
{
    cr_level.count = 0;
    const float T = 0.15f, H = 3.0f, E = 32.0f;
    cr_box(vec3(-E, -1, -E), vec3(E, 0, E));
    cr_box(vec3(-E, 0, -E - T), vec3(E, H, -E + T));
    cr_box(vec3(-E, 0, E - T), vec3(E, H, E + T));
    cr_box(vec3(-E - T, 0, -E), vec3(-E + T, H, E));
    cr_box(vec3(E - T, 0, -E), vec3(E + T, H, E));
    static const float LINES[3] = { -16.0f, 0.0f, 16.0f };
    static const float CUTS[6] = { -32.0f, -24.0f, -8.0f, 8.0f, 24.0f, 32.0f };   /* the pieces lie between the doorways */
    for (int l = 0; l < 3; l++) {
        for (int p = 0; p < 5; p++) {
            const float a = CUTS[p] + (p > 0 ? 1.0f : 0.0f), b = CUTS[p + 1] - (p < 4 ? 1.0f : 0.0f);
            cr_box(vec3(a, 0, LINES[l] - T), vec3(b, H, LINES[l] + T));   /* across x */
            cr_box(vec3(LINES[l] - T, 0, a), vec3(LINES[l] + T, H, b));   /* across z */
        }
    }
    Nav3dConfig cfg = nav3d_config_default();
    cfg.lo_x = -E;
    cfg.lo_z = -E;
    cfg.hi_x = E;
    cfg.hi_z = E;
    cfg.half = vec3(0.4f, 0.9f, 0.4f);
    const Nav3dWorld nw = { .user = &cr_level, .trace = cr_nav_trace, .floors = cr_floors };
    nav3d_build(&cr_nav, &cfg, &nw);
}

/* The target walks a circle of 3 m round the middle of the room at (8, 8), 2 m/s. */
static Vec3 cr_target(int tick)
{
    const float a = (float)tick * CR_TICK * (2.0f / 3.0f);
    return vec3(8.0f + 3.0f * SDL_cosf(a), 0.0f, 8.0f + 3.0f * SDL_sinf(a));
}

static float cr_flat(Vec3 a, Vec3 b)
{
    return SDL_sqrtf((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
}

/* The full pool: the wanderers (kind 0, blind) by the walls of every room,
 * 0.85 m from a wall, then the chasers (kind 1) in the rooms farthest from
 * the target's, spread over each room. */
static void cr_spawn(Walkers3 *ws, const PmoveTuning *t)
{
    walkers3_init(ws, NULL);
    ws->kinds[0].sight_range = 0.0f;
    ws->kinds[1].sight_range = 500.0f;
    ws->kinds[1].lose_time = 1.0e6f;
    static const float MIDS[4] = { -24.0f, -8.0f, 8.0f, 24.0f };
    const int wanderers = WALKERS3_MAX - CR_CHASERS;
    for (int i = 0; i < wanderers; i++) {
        const int room = i % 16, j = i / 16, side = j % 4;
        const float cx = MIDS[room % 4], cz = MIDS[room / 4];
        const float along = -6.0f + 12.0f * ((float)(j / 4) + 0.5f) / 4.0f, out = 7.0f;
        const Vec3 at = side == 0 ? vec3(cx + out, 0, cz + along) : side == 1 ? vec3(cx - out, 0, cz + along)
                      : side == 2 ? vec3(cx + along, 0, cz + out) : vec3(cx + along, 0, cz - out);
        CHECK(walkers3_spawn(ws, 0, at, 0.0f, (Uint64)i * 7 + 1, t) == i);
    }
    static const int FAR_ROOMS[4] = { 0, 3, 12, 1 };   /* (-24, -24), (24, -24), (-24, 24), (-8, -24) */
    for (int c = 0; c < CR_CHASERS; c++) {
        const int room = FAR_ROOMS[c % 4], k = c / 4;
        const Vec3 at = vec3(MIDS[room % 4] - 4.0f + 2.0f * (float)(k % 5), 0, MIDS[room / 4] - 2.0f + 4.0f * (float)(k / 5));
        CHECK(walkers3_spawn(ws, 1, at, 0.0f, (Uint64)c * 13 + 5, t) == wanderers + c);
    }
}

/* One tick as a game plays it: the budget, the tick, the pushing apart. */
static void cr_step(Walkers3 *ws, const Walker3World *w, int tick)
{
    nav3d_budget(&cr_nav, CR_BUDGET);
    walkers3_tick(ws, w, cr_target(tick), true, CR_TICK);
    walkers3_separate(ws, w, NULL);
}

/* Which of the 16 rooms a point is in (0 .. 15, as cr_spawn numbers them). */
static int cr_room(Vec3 p)
{
    const int x = SDL_clamp((int)SDL_floorf((p.x + 32.0f) / 16.0f), 0, 3), z = SDL_clamp((int)SDL_floorf((p.z + 32.0f) / 16.0f), 0, 3);
    return z * 4 + x;
}

/* Per walker: where it was when it last moved 0.25 m (or last had nowhere to go), and since which tick. */
typedef struct CrStill {
    Vec3 anchor;
    int  since;
} CrStill;

static void test_crowd_keeps_moving(void)
{
    static Walkers3 ws;
    static CrStill still[WALKERS3_MAX];
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = { .move = { cr_trace, &cr_level }, .tuning = &t, .nav = &cr_nav };
    cr_spawn(&ws, &t);
    bool reached[CR_CHASERS] = { false };
    int worst = 0, worst_walker = -1, wandered = 0, searches = 0, over_cap = 0;
    static bool left_room[WALKERS3_MAX];
    int first_room[WALKERS3_MAX];
    for (int i = 0; i < WALKERS3_MAX; i++) {
        left_room[i] = false;
        first_room[i] = cr_room(ws.items[i].body.pos);
    }
    const int ticks = 60 * 40;
    const Uint64 start = SDL_GetPerformanceCounter();
    for (int k = 0; k < ticks; k++) {
        cr_step(&ws, &w, k);
        over_cap += cr_nav.search.new_searches > NAV3D_NEW_SEARCHES ? 1 : 0;   /* fields cleared this tick: never more */
        searches += cr_nav.search.new_searches;
        const Vec3 target = cr_target(k);
        for (int i = 0; i < WALKERS3_MAX; i++) {
            const Walker3 *m = &ws.items[i];
            const float gap = cr_flat(m->body.pos, target);
            if (i >= WALKERS3_MAX - CR_CHASERS && gap < 3.0f) reached[i - (WALKERS3_MAX - CR_CHASERS)] = true;
            wandered += m->state == WALKER3_WANDER ? 1 : 0;
            left_room[i] = left_room[i] || cr_room(m->body.pos) != first_room[i];
            const bool going = m->state == WALKER3_WANDER || (m->state == WALKER3_CHASE && gap > 5.0f);
            if (k == 0 || !going || cr_flat(m->body.pos, still[i].anchor) > 0.25f) {
                still[i] = (CrStill){ m->body.pos, k };
            } else if (k - still[i].since > worst) {
                worst = k - still[i].since;
                worst_walker = i;
            }
        }
    }
    const double ms = (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency() / ticks;
    int arrived = 0, explored = 0;
    for (int c = 0; c < CR_CHASERS; c++) arrived += reached[c] ? 1 : 0;
    for (int i = 0; i < WALKERS3_MAX - CR_CHASERS; i++) explored += left_room[i] ? 1 : 0;
    printf("  %d walkers (%d chasing) in %d rooms: %.3f ms a tick; %d of %d chasers reached the target; the longest stand %.2f s (walker %d); %d searches begun by nav3d_select; %d of %d wanderers went into another room\n",
           WALKERS3_MAX, CR_CHASERS, 16, ms, arrived, CR_CHASERS, (double)worst * CR_TICK, worst_walker, searches, explored,
           WALKERS3_MAX - CR_CHASERS);
    CHECK(over_cap == 0);
    CHECK(arrived == CR_CHASERS);
    CHECK(worst < 120);   /* none stood 2 s with somewhere to go */
    CHECK(wandered > 0 && walkers3_alive_count(&ws) == WALKERS3_MAX && ws.dropped == 0);
    CHECK(explored * 4 > WALKERS3_MAX - CR_CHASERS);   /* a quarter at least wandered through a doorway */
}

/* The same spawns and ticks give the same crowd (the shared search is deterministic). */
static void test_crowd_same_play(void)
{
    static Walkers3 a, b;
    const PmoveTuning t = pmove3_default_tuning();
    const Walker3World w = { .move = { cr_trace, &cr_level }, .tuning = &t, .nav = &cr_nav };
    cr_build();   /* a fresh map: no search kept from the test before */
    cr_spawn(&a, &t);
    for (int k = 0; k < 300; k++) cr_step(&a, &w, k);
    cr_build();
    cr_spawn(&b, &t);
    for (int k = 0; k < 300; k++) cr_step(&b, &w, k);
    int differ = 0;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        differ += SDL_memcmp(&a.items[i].body.pos, &b.items[i].body.pos, sizeof a.items[i].body.pos) != 0 ? 1 : 0;
        differ += a.items[i].state != b.items[i].state ? 1 : 0;
    }
    CHECK(differ == 0);
}

int main(void)
{
    printf("test_crowd3d\n");
    cr_build();
    CHECK(cr_nav.built && cr_nav.dropped == 0);
    test_crowd_keeps_moving();
    test_crowd_same_play();
    return test_finish();
}
