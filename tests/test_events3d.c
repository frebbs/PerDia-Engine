/* =============================================================================
 * tests/test_events3d.c: the world toolset's events through a game's table
 * (systems/events3d.h), with no window
 *
 * A door really opened by a body, and pickup, barrel and walker lists filled
 * by hand (they are plain data), go through a small table: a row matches by
 * system, kind and type (EVENTS3_ANY for every type); every matching row is
 * used in order, its act first (it may change the value), then the emit; a
 * row of EVENTS3_NONE runs its act and emits nothing; the values and the
 * positions are the ones events3d.h promises. Names carry an e3_ prefix
 * (this test is built with every game).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/events3d.h"

/* What the fake game saw: the emitted events and the acts run, in order. */
enum { E3_LOG = 16 };
typedef struct E3Game {
    int  events[E3_LOG], values[E3_LOG];
    Vec3 at[E3_LOG];
    int  count;
    int  acts;             /* acts run */
    int  last_act_index;   /* the Events3Event.index the last act saw */
    bool act_before_emit;  /* the act ran while 'count' was still the emits before it */
} E3Game;

static void e3_emit(void *user, int event, int value, Vec3 at)
{
    E3Game *g = user;
    if (g->count >= E3_LOG) return;
    g->events[g->count] = event;
    g->values[g->count] = value;
    g->at[g->count] = at;
    g->count++;
}

/* Doubles the value (a rule that changes what is emitted). */
static int e3_double(void *user, const Events3Event *ev, int value)
{
    E3Game *g = user;
    g->acts++;
    g->last_act_index = ev->index;
    g->act_before_emit = true;
    return value * 2;
}

/* Only counts (a rule with nothing to emit). */
static int e3_count(void *user, const Events3Event *ev, int value)
{
    E3Game *g = user;
    g->acts++;
    g->last_act_index = ev->index;
    CHECK(ev->walker != NULL && ev->door == NULL && ev->pickup == NULL && ev->hazard == NULL);
    return value;
}

enum { E3_OPENED = 100, E3_KEY, E3_HEALTH, E3_ANY_TAKEN, E3_BLAST, E3_SPOTTED };

static const Events3Row E3_ROWS[] = {
    { EVENTS3_DOORS,   DOOR3_EV_OPENED,    EVENTS3_ANY, E3_OPENED,    EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_PICKUPS, PICKUP3_EV_TAKEN,   2,           E3_KEY,       EVENTS3_VALUE_AMOUNT, NULL },
    { EVENTS3_PICKUPS, PICKUP3_EV_TAKEN,   0,           E3_HEALTH,    EVENTS3_VALUE_ZERO,   NULL },
    { EVENTS3_PICKUPS, PICKUP3_EV_TAKEN,   EVENTS3_ANY, E3_ANY_TAKEN, EVENTS3_VALUE_INDEX,  NULL },
    { EVENTS3_HAZARDS, HAZARD3_EV_BLAST,   EVENTS3_ANY, E3_BLAST,     EVENTS3_VALUE_TYPE,   e3_double },
    { EVENTS3_WALKERS, WALKER3_EV_SPOTTED, EVENTS3_ANY, E3_SPOTTED,   EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_WALKERS, WALKER3_EV_HIT,     EVENTS3_ANY, EVENTS3_NONE, EVENTS3_VALUE_AMOUNT, e3_count },
};

static Events3Map e3_map(E3Game *g)
{
    SDL_memset(g, 0, sizeof *g);
    return (Events3Map){ E3_ROWS, (int)SDL_arraysize(E3_ROWS), e3_emit, g };
}

static void test_doors(void)
{
    static Doors3 ds;   /* static: a Doors3 holds fixed arrays (too big for a small stack) */
    doors3_init(&ds, NULL);
    const int k = doors3_add(&ds, vec3(-1.0f, 0.0f, -0.1f), vec3(1.0f, 3.0f, 0.1f), vec3(0, 3.0f, 0), 0, 0);
    const Door3Body near = { vec3(-0.4f, 0.0f, -1.4f), vec3(0.4f, 1.8f, -0.6f), 0, DOOR3_BODY_OPENS, 5 };
    E3Game g;
    const Events3Map map = e3_map(&g);
    int matched = 0;
    for (int t = 0; t < 30; t++) {
        doors3_tick(&ds, &near, 1, 1.0f / 60.0f);
        matched += events3_doors(&map, &ds);
    }
    CHECK(matched == 1 && g.count == 1 && g.events[0] == E3_OPENED && g.values[0] == 0);
    CHECK(g.at[0].x == ds.doors[k].mover.shape.mins.x && g.at[0].z == ds.doors[k].mover.shape.mins.z);
}

static void test_pickups(void)
{
    static Pickups3 ps;
    pickups3_init(&ps, NULL);
    ps.events[0] = (Pickup3Event){ PICKUP3_EV_TAKEN, 3, 2, 7, 0, vec3(1, 0, 2) };   /* a key: kind 2, amount 7 */
    ps.events[1] = (Pickup3Event){ PICKUP3_EV_TAKEN, 4, 0, 25, 0, vec3(3, 0, 4) };  /* health */
    ps.events[2] = (Pickup3Event){ PICKUP3_EV_BACK, 4, 0, 25, -1, vec3(3, 0, 4) };  /* no row */
    ps.event_count = 3;
    E3Game g;
    const Events3Map map = e3_map(&g);
    /* Each TAKEN matches its own row and the EVENTS3_ANY row, in the table's order. */
    CHECK(events3_pickups(&map, &ps) == 4 && g.count == 4);
    CHECK(g.events[0] == E3_KEY && g.values[0] == 7 && g.events[1] == E3_ANY_TAKEN && g.values[1] == 3);
    CHECK(g.events[2] == E3_HEALTH && g.values[2] == 0 && g.events[3] == E3_ANY_TAKEN && g.values[3] == 4);
    CHECK(g.at[2].x == 3.0f && g.at[2].z == 4.0f);
}

static void test_hazards(void)
{
    static Hazards3 hs;
    hazards3_init(&hs, NULL);
    const int b = hazards3_add(&hs, vec3(5, 0, 5), 3);
    hs.events[0] = (Hazard3Event){ HAZARD3_EV_LIT, b, { vec3(5, 0.5f, 5), 0, 0, b, -1 } };   /* no row */
    hs.events[1] = (Hazard3Event){ HAZARD3_EV_BLAST, b, { vec3(5, 0.5f, 5), 3.0f, 80.0f, b, -1 } };
    hs.events[2] = (Hazard3Event){ HAZARD3_EV_BLAST, -1, { vec3(9, 1, 9), 2.0f, 50.0f, -1, 4 } };   /* a rocket */
    hs.event_count = 3;
    E3Game g;
    const Events3Map map = e3_map(&g);
    CHECK(events3_hazards(&map, &hs) == 2 && g.acts == 2 && g.act_before_emit);
    /* The barrel's kind (3) doubled by the act; a blast not from a barrel has type -1. */
    CHECK(g.count == 2 && g.events[0] == E3_BLAST && g.values[0] == 6 && g.values[1] == -2);
    CHECK(g.at[1].x == 9.0f && g.last_act_index == -1);
}

static void test_walkers(void)
{
    static Walkers3 ws;
    walkers3_init(&ws, NULL);
    ws.events[0] = (Walker3Event){ .kind = WALKER3_EV_SPOTTED, .walker = 2, .type = 1, .damage = 0, .pos = vec3(1, 0, 1) };
    ws.events[1] = (Walker3Event){ .kind = WALKER3_EV_HIT, .walker = 2, .type = 1, .damage = 15, .pos = vec3(1, 0, 1) };
    ws.events[2] = (Walker3Event){ .kind = WALKER3_EV_SWING, .walker = 2, .type = 1, .damage = 0, .pos = vec3(1, 0, 1) };   /* no row */
    ws.event_count = 3;
    E3Game g;
    const Events3Map map = e3_map(&g);
    /* The HIT row runs its act and emits nothing (EVENTS3_NONE). */
    CHECK(events3_walkers(&map, &ws) == 2 && g.count == 1 && g.events[0] == E3_SPOTTED && g.values[0] == 1);
    CHECK(g.acts == 1 && g.last_act_index == 2);
    /* No emit function: the acts still run. */
    Events3Map quiet = map;
    quiet.emit = NULL;
    CHECK(events3_walkers(&quiet, &ws) == 2 && g.count == 1 && g.acts == 2);
}

static void test_empty(void)
{
    E3Game g;
    Events3Map map = e3_map(&g);
    map.count = 0;
    const Events3Event ev = { .source = EVENTS3_DOORS, .kind = DOOR3_EV_OPENED };
    CHECK(events3_route(&map, &ev) == 0 && g.count == 0);
}

int main(void)
{
    printf("test_events3d\n");
    test_doors();
    test_pickups();
    test_hazards();
    test_walkers();
    test_empty();
    return test_finish();
}
