/* =============================================================================
 * tests/test_links3d.c: links that make a level respond (systems/links3d.h),
 * the switches, areas and lamps they read and drive, and a level text's
 * link lines (systems/links3d_level.h), with no window
 *
 * The table alone first: once, repeat and toggles; a count of signals; a
 * delay; a chain of links; a cycle of links without delays that must stop
 * within its tick; a save in the middle of a delay, put back and played on
 * to the same bytes as a run that never stopped. Then the pieces: a switch
 * used through a line of sight, a button springing back, a locked one; an
 * area's first in and last out; a lamp's fade and its pattern from the tick
 * alone; a door held shut by a link is a barrier and opens for nobody; and
 * a small level text whose link lines resolve to the right sets.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/links3d.h"
#include "systems/links3d_level.h"
#include "systems/snapshot.h"

static const float LK_DT = 1.0f / 60.0f;

/* A table with one game signal source (index 0) driving game target 7. */
static int lk_game_link(Links3 *ls, Link3Mode mode, Link3Act act)
{
    links3_init(ls);
    Link3 l = link3_make(LINK3_FROM_GAME, 0, LINK3_TO_GAME, 7, act);
    l.mode = mode;
    return links3_add(ls, &l);
}

/* Signals game source 0 and ticks once; returns the act done on target 7, or -1. */
static int lk_pulse(Links3 *ls)
{
    links3_signal(ls, LINK3_FROM_GAME, 0);
    links3_tick(ls, NULL, LK_DT);
    for (int e = 0; e < ls->event_count; e++) {
        if (ls->events[e].to == LINK3_TO_GAME && ls->events[e].index == 7) return (int)ls->events[e].act;
    }
    return -1;
}

static void test_modes(void)
{
    static Links3 ls;
    CHECK(lk_game_link(&ls, LINK3_ONCE, LINK3_ON) == 0);
    CHECK(lk_pulse(&ls) == LINK3_ON && lk_pulse(&ls) == -1 && ls.links[0].spent && ls.links[0].fired == 1);
    (void)lk_game_link(&ls, LINK3_REPEAT, LINK3_ON);
    CHECK(lk_pulse(&ls) == LINK3_ON && lk_pulse(&ls) == LINK3_ON && ls.links[0].fired == 2);
    (void)lk_game_link(&ls, LINK3_TOGGLES, LINK3_ON);
    CHECK(lk_pulse(&ls) == LINK3_ON && lk_pulse(&ls) == LINK3_OFF && lk_pulse(&ls) == LINK3_ON);
    /* A wait: signals within it are ignored. */
    (void)lk_game_link(&ls, LINK3_REPEAT, LINK3_ON);
    ls.links[0].wait = 0.1f;
    CHECK(lk_pulse(&ls) == LINK3_ON && lk_pulse(&ls) == -1);
    for (int t = 0; t < 6; t++) links3_tick(&ls, NULL, LK_DT);
    CHECK(lk_pulse(&ls) == LINK3_ON);
    /* A count: the third signal fires it. */
    (void)lk_game_link(&ls, LINK3_REPEAT, LINK3_ON);
    ls.links[0].count = 3;
    CHECK(lk_pulse(&ls) == -1 && lk_pulse(&ls) == -1 && lk_pulse(&ls) == LINK3_ON && lk_pulse(&ls) == -1);
    /* A source that is not in the set does nothing. */
    (void)lk_game_link(&ls, LINK3_REPEAT, LINK3_ON);
    links3_signal(&ls, LINK3_FROM_GAME, 1);
    links3_tick(&ls, NULL, LK_DT);
    CHECK(ls.event_count == 0 && ls.dropped == 0);
}

/* The tick a link's delayed act lands, counted from the signal's tick (1), or -1 within 'ticks'. */
static int lk_act_tick(Links3 *ls, int ticks)
{
    for (int t = 1; t <= ticks; t++) {
        links3_tick(ls, NULL, LK_DT);
        if (ls->event_count > 0) return t;
    }
    return -1;
}

static void test_delay_and_timer(void)
{
    static Links3 ls;
    (void)lk_game_link(&ls, LINK3_ONCE, LINK3_ON);
    ls.links[0].delay = 0.5f;
    links3_signal(&ls, LINK3_FROM_GAME, 0);
    CHECK(lk_act_tick(&ls, 120) == 31);   /* fired at tick 1, 30 ticks (half a second) later */
    /* A timer every 0.25 s, repeating: signals at ticks 15, 30, 45 ... */
    links3_init(&ls);
    Link3 l = link3_make(LINK3_FROM_TIMER, -1, LINK3_TO_GAME, 1, LINK3_TOGGLE);
    l.period = 0.25f;
    l.mode = LINK3_REPEAT;
    (void)links3_add(&ls, &l);
    int fires = 0;
    for (int t = 0; t < 60; t++) {
        links3_tick(&ls, NULL, LK_DT);
        fires += ls.event_count;
    }
    CHECK(fires == 4);
    /* START fires on the first tick only. */
    links3_init(&ls);
    l = link3_make(LINK3_FROM_START, -1, LINK3_TO_GAME, 2, LINK3_ON);
    (void)links3_add(&ls, &l);
    CHECK(lk_act_tick(&ls, 10) == 1 && lk_act_tick(&ls, 10) == -1);
}

static void test_chain_and_cycle(void)
{
    static Links3 ls;
    links3_init(&ls);
    /* 0: game 0 -> signals link 1 (after 0.1 s); 1: (no source) -> game 9, count 2. */
    Link3 a = link3_make(LINK3_FROM_GAME, 0, LINK3_TO_LINK, 1, LINK3_ON);
    a.mode = LINK3_REPEAT;
    a.delay = 0.1f;
    Link3 b = link3_make(LINK3_FROM_NONE, -1, LINK3_TO_GAME, 9, LINK3_ON);
    b.any_source = false;
    b.count = 2;
    b.mode = LINK3_REPEAT;
    (void)links3_add(&ls, &a);
    (void)links3_add(&ls, &b);
    int games = 0;
    for (int round = 0; round < 2; round++) {
        links3_signal(&ls, LINK3_FROM_GAME, 0);
        for (int t = 0; t < 12; t++) {
            links3_tick(&ls, NULL, LK_DT);
            for (int e = 0; e < ls.event_count; e++) games += ls.events[e].to == LINK3_TO_GAME ? 1 : 0;
        }
    }
    CHECK(games == 1 && ls.links[1].fired == 1);   /* the second signal through the chain fired it */
    /* A cycle without delays: 0 -> 1 -> 0 ... must end in its tick, each firing once. */
    links3_init(&ls);
    Link3 c = link3_make(LINK3_FROM_GAME, 0, LINK3_TO_LINK, 1, LINK3_ON);
    c.mode = LINK3_REPEAT;
    Link3 d = link3_make(LINK3_FROM_NONE, -1, LINK3_TO_LINK, 0, LINK3_ON);
    d.any_source = false;
    d.mode = LINK3_REPEAT;
    (void)links3_add(&ls, &c);
    (void)links3_add(&ls, &d);
    links3_signal(&ls, LINK3_FROM_GAME, 0);
    links3_tick(&ls, NULL, LK_DT);
    CHECK(ls.links[0].fired == 1 && ls.links[1].fired == 1 && ls.event_count == 2);
    links3_tick(&ls, NULL, LK_DT);
    CHECK(ls.links[0].fired == 1 && ls.event_count == 0);   /* nothing left going round */
    /* A link's OFF disables another; FREE arms a spent one again. */
    links3_init(&ls);
    Link3 e = link3_make(LINK3_FROM_GAME, 0, LINK3_TO_GAME, 7, LINK3_ON);
    Link3 f = link3_make(LINK3_FROM_GAME, 1, LINK3_TO_LINK, 0, LINK3_FREE);
    f.mode = LINK3_REPEAT;
    (void)links3_add(&ls, &e);
    (void)links3_add(&ls, &f);
    CHECK(lk_pulse(&ls) == LINK3_ON && lk_pulse(&ls) == -1);
    links3_signal(&ls, LINK3_FROM_GAME, 1);
    links3_tick(&ls, NULL, LK_DT);
    CHECK(lk_pulse(&ls) == LINK3_ON);
}

/* Keeps a Links3 as bytes (systems/snapshot.h) and puts it back. */
static bool lk_save_load(Links3 *from, Links3 *into)
{
    static Uint8 bytes[64 * 1024];
    SnapSet set;
    snap_set_begin(&set, 1, 42);
    (void)snap_set_add(&set, "links", from, sizeof *from);
    const size_t len = snap_encode(&set, bytes, sizeof bytes);
    snap_set_begin(&set, 1, 42);
    (void)snap_set_add(&set, "links", into, sizeof *into);
    return len > 0 && snap_decode(&set, bytes, len) == SNAP_OK;
}

static void test_save_mid_delay(void)
{
    static Links3 a, b;
    links3_init(&a);
    Link3 l = link3_make(LINK3_FROM_GAME, 0, LINK3_TO_GAME, 5, LINK3_ON);
    l.delay = 1.0f;
    l.mode = LINK3_TOGGLES;
    (void)links3_add(&a, &l);
    links3_signal(&a, LINK3_FROM_GAME, 0);
    for (int t = 0; t < 20; t++) links3_tick(&a, NULL, LK_DT);   /* a third of the way through the delay */
    CHECK(a.pending[0].active);
    links3_init(&b);
    CHECK(lk_save_load(&a, &b) && same_bytes(&a, &b, sizeof a));
    int at_a = -1, at_b = -1;
    for (int t = 1; t <= 60; t++) {
        links3_tick(&a, NULL, LK_DT);
        links3_tick(&b, NULL, LK_DT);
        if (a.event_count > 0 && at_a < 0) at_a = t;
        if (b.event_count > 0 && at_b < 0) at_b = t;
    }
    CHECK(at_a == 41 && at_b == at_a && same_bytes(&a, &b, sizeof a));
}

static void test_switches(void)
{
    static Switches3 ss;
    switches3_init(&ss, NULL);
    const int lever = switches3_add(&ss, vec3(0, 1.2f, 5), SDL_PI_F, SWITCH3_LEVER);
    const int button = switches3_add(&ss, vec3(3, 1.2f, 5), SDL_PI_F, SWITCH3_BUTTON);
    const Vec3 eye = vec3(0, 1.5f, 4.0f), ahead = vec3(0, -0.3f, 1);
    CHECK(switches3_aimed(&ss, eye, ahead, 10.0f) == lever);
    CHECK(switches3_aimed(&ss, eye, ahead, 0.5f) == -1);            /* a wall nearer than it */
    CHECK(switches3_aimed(&ss, eye, vec3(0, 0, -1), 10.0f) == -1);  /* looking away */
    switches3_tick(&ss, LK_DT);
    CHECK(switches3_use(&ss, eye, ahead, 10.0f, 4) == lever && ss.items[lever].on && ss.event_count == 1
          && ss.events[0].kind == SWITCH3_EV_ON && ss.events[0].body == 4);
    switches3_tick(&ss, LK_DT);
    (void)switches3_use(&ss, eye, ahead, 10.0f, 4);
    CHECK(!ss.items[lever].on && ss.events[0].kind == SWITCH3_EV_OFF);
    /* The button springs back after its reset; a locked switch refuses. */
    const Vec3 eye_b = vec3(3, 1.5f, 4.0f);
    (void)switches3_use(&ss, eye_b, ahead, 10.0f, 0);
    int offs = 0;
    for (int t = 0; t < 70; t++) {
        switches3_tick(&ss, LK_DT);
        offs += (ss.event_count == 1 && ss.events[0].kind == SWITCH3_EV_OFF && ss.events[0].body == -1) ? 1 : 0;
    }
    CHECK(offs == 1 && !ss.items[button].on);
    switches3_lock(&ss, lever, true);
    switches3_tick(&ss, LK_DT);
    (void)switches3_use(&ss, eye, ahead, 10.0f, 0);
    CHECK(!ss.items[lever].on && ss.events[0].kind == SWITCH3_EV_REFUSED);
}

static void test_areas_and_lamps(void)
{
    static Areas3 as;
    areas3_init(&as);
    const int room = areas3_add(&as, vec3(10, 0, 10), vec3(0, 3, 0), 1);
    Area3Body bodies[2] = { { vec3(-1, 0, 5), 1, 0 }, { vec3(5, 0, 5), 2, 1 } };   /* body 1 does not count (flag 2) */
    areas3_tick(&as, bodies, 2);
    CHECK(as.event_count == 0);
    bodies[0].pos = vec3(1, 0, 5);
    areas3_tick(&as, bodies, 2);
    CHECK(as.event_count == 1 && as.events[0].kind == AREA3_EV_ENTERED && as.events[0].area == room && as.events[0].body == 0);
    areas3_tick(&as, bodies, 2);
    CHECK(as.event_count == 0);
    bodies[0].pos = vec3(11, 0, 5);
    areas3_tick(&as, bodies, 2);
    CHECK(as.event_count == 1 && as.events[0].kind == AREA3_EV_LEFT);
    /* A lamp fades on over its fade; its pattern is the same for the same ticks. */
    static Lamps3 la, lb;
    lamps3_init(&la);
    const Depth3Lamp lamp = { .light = { vec3(0, 3, 0), 8.0f, { 1, 1, 1, 1 } } };
    const int k = lamps3_add(&la, &lamp, false);
    la.items[k].fade = 0.5f;
    la.items[k].pattern = LAMP3_FLICKER;
    la.items[k].rate = 8.0f;
    lamps3_tick(&la, LK_DT);
    CHECK(lamps3_brightness(&la, k, 1.0f) == 0.0f);
    lamps3_set(&la, k, true);
    for (int t = 0; t < 15; t++) lamps3_tick(&la, LK_DT);
    CHECK(la.items[k].level > 0.45f && la.items[k].level < 0.55f);
    lb = la;
    for (int t = 0; t < 100; t++) {
        lamps3_tick(&la, LK_DT);
        lamps3_tick(&lb, LK_DT);
    }
    const float b = lamps3_brightness(&la, k, 0.5f);
    CHECK(la.items[k].level == 1.0f && b > 0.0f && b <= 1.0f && b == lamps3_brightness(&lb, k, 0.5f));
    Depth3Lamp out;
    CHECK(lamps3_lamp(&la, k, 0.5f, &out) && SDL_fabsf(out.light.color.r - b) < 1e-5f);
}

static void test_door_held(void)
{
    static Doors3 ds;
    static Links3 ls;
    doors3_init(&ds, NULL);
    const int k = doors3_add(&ds, vec3(-1, 0, -0.1f), vec3(1, 3, 0.1f), vec3(0, 2.9f, 0), 0, 0);
    Vec3 lo, hi;
    CHECK(!doors3_barrier(&ds, k, &lo, &hi));
    links3_init(&ls);
    const Link3 shut = link3_make(LINK3_FROM_START, -1, LINK3_TO_DOOR, k, LINK3_OFF);
    (void)links3_add(&ls, &shut);
    const Links3World w = { .doors = &ds };
    links3_tick(&ls, &w, LK_DT);
    CHECK(ds.doors[k].held == DOOR3_HELD_SHUT && doors3_barrier(&ds, k, &lo, &hi) && doors3_relink(&ds, NULL, NULL) == 1);
    /* A body that opens doors walks up: it stays shut and the body is told. */
    const Door3Body body = { vec3(-0.4f, 0, -1.2f), vec3(0.4f, 1.8f, -0.4f), 0, DOOR3_BODY_OPENS | DOOR3_BODY_TOLD, 0 };
    int bumps = 0;
    for (int t = 0; t < 60; t++) {
        doors3_tick(&ds, &body, 1, LK_DT);
        for (int e = 0; e < ds.event_count; e++) bumps += ds.events[e].kind == DOOR3_EV_LOCKED_BUMP ? 1 : 0;
    }
    CHECK(bumps == 1 && ds.doors[k].open <= 0.0f);
    doors3_set_hold(&ds, k, DOOR3_HELD_OPEN);
    for (int t = 0; t < 120; t++) doors3_tick(&ds, NULL, 0, LK_DT);
    CHECK(ds.doors[k].open >= 1.0f && !doors3_barrier(&ds, k, &lo, &hi));
}

/* A floor for the walker below to stand on. */
static Brush3 g_lk_floor;

static void lk_floor_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    (void)user;
    brush3_trace_begin(out);
    if (brush3_trace_may_touch(&g_lk_floor, start, end, half)) brush3_trace_clip(out, &g_lk_floor, 0, start, end, half);
    brush3_trace_finish(out, start, end);
}

/* A walker killed between two ticks (after its tick, as a barrel's blast does) is counted once. */
static void test_walker_killed_once(void)
{
    static Walkers3 ws;
    static Links3 ls;
    brush3_box(&g_lk_floor, vec3(-20, -1, -20), vec3(20, 0, 20), 0);
    const Walker3World ww = { .move = { lk_floor_trace, NULL } };
    walkers3_init(&ws, NULL);
    const int k = walkers3_spawn(&ws, 0, vec3(0, 0, 0), 0.0f, 5, NULL);
    links3_init(&ls);
    Link3 l = link3_make(LINK3_FROM_WALKER_KILLED, k, LINK3_TO_GAME, 1, LINK3_ON);
    l.mode = LINK3_REPEAT;
    (void)links3_add(&ls, &l);
    const Links3World w = { .walkers = &ws };
    walkers3_tick(&ws, &ww, vec3(9, 0, 9), false, LK_DT);
    CHECK(walkers3_hurt(&ws, k, 10000, vec3(0, 0, 1)));   /* after the walkers' tick */
    links3_tick(&ls, &w, LK_DT);
    walkers3_tick(&ws, &ww, vec3(9, 0, 9), false, LK_DT);
    links3_tick(&ls, &w, LK_DT);
    walkers3_tick(&ws, &ww, vec3(9, 0, 9), false, LK_DT);
    links3_tick(&ls, &w, LK_DT);
    CHECK(ls.links[0].fired == 1);
}

/* ---- A level text's links ---------------------------------------------------------- */

enum { LK_KIND_SWITCH = 1, LK_KIND_DOOR, LK_REC_LINK = 1 };
static const Level3Kind LK_KINDS[] = { { "switch", LK_KIND_SWITCH, NULL, 0 }, { "door", LK_KIND_DOOR, NULL, 0 } };
static const Level3Key LK_LIGHT_KEYS[] = { LAMPS3_LEVEL_LIGHT_KEYS };
static const Level3RecordKind LK_RECORDS[] = { LINKS3_LEVEL_RECORD("link", LK_REC_LINK) };
static const Level3Words LK_WORDS = { .kinds = LK_KINDS, .kind_count = 2, .light_keys = LK_LIGHT_KEYS,
                                      .light_key_count = (int)SDL_arraysize(LK_LIGHT_KEYS), .records = LK_RECORDS, .record_count = 1 };

/* The game's names: a thing's index among the things of its kind. */
static bool lk_find(void *user, const char *name, Link3Thing *thing, Link3Set *set)
{
    const Level3 *l = user;
    const int i = level3_find_thing(l, name, 0);
    if (i < 0) return false;
    int n = 0;
    for (int j = 0; j < i; j++) n += l->things[j].kind == l->things[i].kind ? 1 : 0;
    *thing = l->things[i].kind == LK_KIND_SWITCH ? LINK3_THING_SWITCH : LINK3_THING_DOOR;
    link3_set_add(set, n);
    return true;
}

static void test_level_text(void)
{
    static Level3Thing things[8];
    static Level3Light lights[8];
    static Level3Area areas[4];
    static Level3Record records[8];
    static Level3 l;
    static Links3 ls;
    l = (Level3){ .things = things, .thing_max = 8, .lights = lights, .light_max = 8, .areas = areas, .area_max = 4,
                  .records = records, .record_max = 8 };
    static const char *TEXT =
        "door 0 0 0 name gate\n"
        "switch 1 1 0 name lever\n"
        "light 0 3 0 radius 5 group hall off fade 0.5\n"
        "light 4 3 0 radius 5 group hall pattern pulse rate 2\n"
        "area hall_area 0 0 0 4 3 4\n"
        "link lever used gate toggle toggles delay 0.5 name gate_link\n"
        "link hall_area entered hall on\n"
        "link level every gate_link fire every 2 repeat\n";
    Level3Error err;
    CHECK(level3_parse(&l, TEXT, &LK_WORDS, &err));
    links3_init(&ls);
    CHECK(links3_from_level(&ls, &l, LK_REC_LINK, lk_find, &l, &err) == 3 && ls.count == 3);
    CHECK(ls.links[0].from == LINK3_FROM_SWITCH_USED && link3_set_has(&ls.links[0].sources, 0) && ls.links[0].to == LINK3_TO_DOOR
          && ls.links[0].mode == LINK3_TOGGLES && ls.links[0].delay == 0.5f);
    CHECK(ls.links[1].from == LINK3_FROM_AREA_ENTERED && ls.links[1].to == LINK3_TO_LAMP && link3_set_size(&ls.links[1].targets) == 2);
    CHECK(ls.links[2].from == LINK3_FROM_TIMER && ls.links[2].period == 2.0f && ls.links[2].to == LINK3_TO_LINK
          && link3_set_has(&ls.links[2].targets, 0));
    static Lamps3 lamps;
    lamps3_init(&lamps);
    CHECK(lamps3_add_level(&lamps, &l.lights[0]) == 0 && lamps3_add_level(&lamps, &l.lights[1]) == 1);
    CHECK(!lamps.items[0].on && lamps.items[0].fade == 0.5f && lamps.items[1].on && lamps.items[1].pattern == LAMP3_PULSE);
    /* Mistakes: a name nothing knows, an event its thing cannot have; the table is left as it was. */
    CHECK(level3_parse(&l, "door 0 0 0 name gate\nlink nobody used gate open\n", &LK_WORDS, &err));
    CHECK(links3_from_level(&ls, &l, LK_REC_LINK, lk_find, &l, &err) == -1 && err.line == 2 && ls.count == 3);
    CHECK(level3_parse(&l, "door 0 0 0 name gate\nlink gate entered gate open\n", &LK_WORDS, &err));
    CHECK(links3_from_level(&ls, &l, LK_REC_LINK, lk_find, &l, &err) == -1 && ls.count == 3);
}

int main(void)
{
    printf("test_links3d\n");
    test_modes();
    test_delay_and_timer();
    test_chain_and_cycle();
    test_save_mid_delay();
    test_switches();
    test_areas_and_lamps();
    test_door_held();
    test_walker_killed_once();
    test_level_text();
    return test_finish();
}
