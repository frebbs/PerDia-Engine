/* =============================================================================
 * tests/test_people2d.c: people who keep a schedule (systems/people2d.h),
 * and the bot's way to a goal, with no window
 *
 * Small maps written as text: a person arrives at his stop, faces its way
 * and hands out its bark; keeps a timed schedule over two whole days,
 * arriving at each stop on time and never hours early; never turns faster
 * than his turn rate; falls back when a stop is walled off (blocked, tries
 * again, gives up, goes on to the next stop) and gets there once the wall
 * is gone, and plans round a wall put up across his path; obeys an order, holds, and goes back to his day; and
 * people2d_steer_to walks a body through a maze to its goal. Two pools
 * given the same ticks end in the same place. Names carry a pp_ prefix
 * (this test is built with every game); maps are big, so they are static.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/people2d.h"

static const float PP_TICK = 1.0f / 60.0f;
static const float PP_CELL = 60.0f;

static Tilemap  pp_map;
static People2d pp_pool, pp_twin;

/* An open yard with one wall down the middle, a gap at the bottom. */
static const char *const PP_YARD[] = {
    "############",
    "#....#.....#",
    "#....#.....#",
    "#....#.....#",
    "#..........#",
    "############",
};

/* A maze of corridors one cell wide. */
static const char *const PP_MAZE[] = {
    "#############",
    "#S..#.......#",
    "###.#.#####.#",
    "#...#.#...#.#",
    "#.###.#.#.#.#",
    "#.....#.#...#",
    "#######.###.#",
    "#G..........#",
    "#############",
};

static void pp_load(const char *const *rows, int count)
{
    REQUIRE(tilemap_from_text(&pp_map, rows, count, PP_CELL, vec2(0.0f, 0.0f)));
}

static Vec2 pp_cell(int col, int row) { return tilemap_cell_center(&pp_map, col, row); }

/* True if the last tick's events hold one of 'kind' for 'stop' (-2: any stop). */
static bool pp_saw(const People2d *p, People2dEventKind kind, int stop)
{
    for (int i = 0; i < p->event_count; i++) {
        if (p->events[i].kind == kind && (stop == -2 || p->events[i].stop == stop)) return true;
    }
    return false;
}

/* A stop with no time: stay 'stay' seconds, face 'facing', bark 'bark'. */
static People2dStop pp_stop(Vec2 place, float arrive_by, float stay, float facing, int bark)
{
    People2dStop s;
    SDL_zero(s);
    s.place = place;
    s.arrive_by = arrive_by;
    s.stay = stay;
    s.facing = facing;
    s.face = true;
    s.bark = bark;
    return s;
}

/* He walks round the wall to his stop, faces its way, and barks. */
static void test_arrives(void)
{
    pp_load(PP_YARD, 6);
    people2d_init(&pp_pool, 100.0f);
    const People2dConfig cfg = people2d_config_default(PP_CELL);
    const int who = people2d_add(&pp_pool, pp_cell(2, 1), 0.0f, &cfg);
    REQUIRE(who == 0);
    const People2dStop stops[2] = {
        pp_stop(pp_cell(9, 1), PEOPLE2D_ANY_TIME, 5.0f, SDL_PI_F * 0.5f, 7),
        pp_stop(pp_cell(2, 1), PEOPLE2D_ANY_TIME, 5.0f, 0.0f, PEOPLE2D_NO_BARK),
    };
    CHECK(people2d_set_schedule(&pp_pool, who, &pp_map, stops, 2, 0.0f));
    CHECK(pp_saw(&pp_pool, PEOPLE2D_EV_SET_OFF, 0));
    CHECK(!people2d_arrived(&pp_pool, who));
    bool barked = false;
    int ticks = 0;
    for (; ticks < 60 * 20 && !barked; ticks++) {
        people2d_tick(&pp_pool, &pp_map, (float)ticks * PP_TICK, PP_TICK);
        for (int e = 0; e < pp_pool.event_count; e++) {
            const People2dEvent *ev = &pp_pool.events[e];
            if (ev->kind == PEOPLE2D_EV_ARRIVED && ev->stop == 0 && ev->bark == 7) barked = true;
        }
        CHECK(!tilemap_box_blocked(&pp_map, pp_pool.items[who].pos, cfg.half));   /* never in a wall */
    }
    CHECK(barked);
    CHECK(people2d_arrived(&pp_pool, who));
    CHECK(vec2_length(vec2_sub(pp_pool.items[who].pos, pp_cell(9, 1))) <= cfg.arrive);
    /* Round the wall: the way is about 14 cells, at 2 cells a second. */
    CHECK(ticks > 60 * 5 && ticks < 60 * 10);
    for (int i = 0; i < 60; i++) people2d_tick(&pp_pool, &pp_map, 10.0f, PP_TICK);
    CHECK(SDL_fabsf(pp_pool.items[who].heading - SDL_PI_F * 0.5f) < 0.001f);   /* turned to the stop's facing */
    CHECK(pp_pool.items[who].state == PEOPLE2D_WAITING);
}

/* Runs both pools a whole number of ticks over a day of 'day' seconds from
 * time 0, checking every timed arrival of pool A: on time (by arrive_by,
 * with a tick or two to spare) and not more than 'early' seconds before. */
static int pp_run_days(float day, int days, float early)
{
    int arrivals = 0;
    const int ticks = (int)(day / PP_TICK) * days;
    for (int t = 0; t < ticks; t++) {
        const float now = SDL_fmodf((float)t * PP_TICK, day);
        people2d_tick(&pp_pool, &pp_map, now, PP_TICK);
        people2d_tick(&pp_twin, &pp_map, now, PP_TICK);
        for (int e = 0; e < pp_pool.event_count; e++) {
            const People2dEvent *ev = &pp_pool.events[e];
            if (ev->kind != PEOPLE2D_EV_ARRIVED || t < (int)(day / PP_TICK)) continue;   /* day 1 starts mid-schedule */
            const float by = pp_pool.items[ev->person].stops[ev->stop].arrive_by;
            float ahead = SDL_fmodf(by - now + day, day);   /* seconds before the time */
            if (ahead > day * 0.5f) ahead -= day;           /* negative: late */
            CHECK(ahead >= -0.1f);
            CHECK(ahead <= early);
            arrivals++;
        }
        CHECK(pp_pool.event_count == pp_twin.event_count);
    }
    return arrivals;
}

/* Three stops by the clock over two days: each reached on time, in order,
 * and two pools from the same ticks stand in the same places. */
static void test_long_day(void)
{
    pp_load(PP_YARD, 6);
    const float day = 120.0f;
    people2d_init(&pp_pool, day);
    people2d_init(&pp_twin, day);
    const People2dConfig cfg = people2d_config_default(PP_CELL);
    const People2dStop stops[3] = {
        pp_stop(pp_cell(1, 1), 20.0f, 0.0f, 0.0f, 1),
        pp_stop(pp_cell(10, 1), 50.0f, 0.0f, 0.0f, 2),
        pp_stop(pp_cell(10, 4), 100.0f, 0.0f, 0.0f, 3),
    };
    for (int k = 0; k < 2; k++) {
        People2d *p = k == 0 ? &pp_pool : &pp_twin;
        const int who = people2d_add(p, pp_cell(3, 3), 0.0f, &cfg);
        REQUIRE(who == 0);
        CHECK(people2d_set_schedule(p, who, &pp_map, stops, 3, 0.0f));
        CHECK(p->items[who].stop == 2);   /* at time 0 the last time to have come is 100 (yesterday) */
    }
    /* Each walk is a few seconds; he leaves just in time, so arrives within a tick or two. */
    const int arrivals = pp_run_days(day, 3, 0.5f);
    CHECK(arrivals == 6);   /* three stops a day, days two and three */
    CHECK(pp_pool.items[0].pos.x == pp_twin.items[0].pos.x && pp_pool.items[0].pos.y == pp_twin.items[0].pos.y);
    CHECK(pp_pool.items[0].heading == pp_twin.items[0].heading);
}

/* Waiting by the clock: before the time to leave he stays; a clock that
 * jumps past it sends him on at once. */
static void test_clock_jump(void)
{
    pp_load(PP_YARD, 6);
    people2d_init(&pp_pool, 100.0f);
    const People2dConfig cfg = people2d_config_default(PP_CELL);
    const int who = people2d_add(&pp_pool, pp_cell(1, 1), 0.0f, &cfg);
    const People2dStop stops[2] = {
        pp_stop(pp_cell(1, 1), 10.0f, 0.0f, 0.0f, PEOPLE2D_NO_BARK),
        pp_stop(pp_cell(3, 1), 60.0f, 0.0f, 0.0f, PEOPLE2D_NO_BARK),
    };
    people2d_set_schedule(&pp_pool, who, &pp_map, stops, 2, 10.0f);
    for (int i = 0; i < 30; i++) people2d_tick(&pp_pool, &pp_map, 10.0f + (float)i * PP_TICK, PP_TICK);
    CHECK(pp_pool.items[who].state == PEOPLE2D_WAITING);
    CHECK(pp_pool.items[who].stop == 0);
    people2d_tick(&pp_pool, &pp_map, 30.0f, PP_TICK);   /* still before 60 less the walk */
    CHECK(pp_pool.items[who].state == PEOPLE2D_WAITING);
    people2d_tick(&pp_pool, &pp_map, 70.0f, PP_TICK);   /* the clock jumps past it: late, he goes */
    CHECK(pp_saw(&pp_pool, PEOPLE2D_EV_SET_OFF, 1));
}

/* No tick turns him more than turn_rate x dt, and he does come round. */
static void test_turn_rate(void)
{
    pp_load(PP_YARD, 6);
    people2d_init(&pp_pool, 100.0f);
    People2dConfig cfg = people2d_config_default(PP_CELL);
    cfg.turn_rate = 3.0f;
    const int who = people2d_add(&pp_pool, pp_cell(4, 2), 0.0f, &cfg);   /* facing east */
    CHECK(people2d_go_now(&pp_pool, who, &pp_map, pp_cell(1, 2), true, -SDL_PI_F * 0.5f, PEOPLE2D_NO_BARK));   /* walk west, then face north */
    const float most = cfg.turn_rate * PP_TICK + 0.0001f;
    bool turned_west = false;
    for (int i = 0; i < 60 * 6; i++) {
        people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
        const Person2d *a = &pp_pool.items[who];
        float d = SDL_fabsf(a->heading - a->prev_heading);
        if (d > SDL_PI_F) d = 2.0f * SDL_PI_F - d;   /* across the -pi..pi seam */
        CHECK(d <= most);
        if (SDL_fabsf(SDL_fabsf(a->heading) - SDL_PI_F) < 0.01f) turned_west = true;
    }
    CHECK(turned_west);
    CHECK(pp_pool.items[who].state == PEOPLE2D_HOLDING);
    CHECK(SDL_fabsf(pp_pool.items[who].heading + SDL_PI_F * 0.5f) < 0.001f);
    CHECK(SDL_fabsf(people2d_heading_at(&pp_pool, who, 0.5f) + SDL_PI_F * 0.5f) < 0.001f);
}

/* A stop walled off: BLOCKED, retries, GAVE_UP, on to the next stop. Then
 * with the wall gone, the same stop is reached. */
static void test_blocked_falls_back(void)
{
    pp_load(PP_YARD, 6);
    tilemap_set(&pp_map, 5, 4, '#');   /* the gap shut: the east side is cut off */
    people2d_init(&pp_pool, 100.0f);
    const People2dConfig cfg = people2d_config_default(PP_CELL);
    const int who = people2d_add(&pp_pool, pp_cell(1, 1), 0.0f, &cfg);
    const People2dStop stops[3] = {
        pp_stop(pp_cell(1, 1), PEOPLE2D_ANY_TIME, 0.5f, 0.0f, PEOPLE2D_NO_BARK),
        pp_stop(pp_cell(9, 2), PEOPLE2D_ANY_TIME, 0.5f, 0.0f, PEOPLE2D_NO_BARK),   /* cut off */
        pp_stop(pp_cell(3, 4), PEOPLE2D_ANY_TIME, 0.5f, 0.0f, PEOPLE2D_NO_BARK),
    };
    people2d_set_schedule(&pp_pool, who, &pp_map, stops, 3, 0.0f);
    int blocked = 0, gave_up = 0;
    bool at_third = false;
    for (int i = 0; i < 60 * 10 && !at_third; i++) {
        people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
        blocked += pp_saw(&pp_pool, PEOPLE2D_EV_BLOCKED, 1) ? 1 : 0;
        gave_up += pp_saw(&pp_pool, PEOPLE2D_EV_GAVE_UP, 1) ? 1 : 0;
        at_third = pp_saw(&pp_pool, PEOPLE2D_EV_ARRIVED, 2);
        CHECK(pp_pool.items[who].pos.x < 5.0f * PP_CELL);   /* never through the wall */
    }
    CHECK(blocked == cfg.give_up);
    CHECK(gave_up == 1);
    CHECK(at_third);

    /* The wall goes while he is blocked again: the next try finds the way. */
    for (int i = 0; i < 60 * 10 && pp_pool.items[who].state != PEOPLE2D_BLOCKED; i++) people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
    CHECK(pp_pool.items[who].state == PEOPLE2D_BLOCKED);
    tilemap_set(&pp_map, 5, 4, '.');
    bool reached = false;
    for (int i = 0; i < 60 * 15 && !reached; i++) {
        people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
        reached = pp_saw(&pp_pool, PEOPLE2D_EV_ARRIVED, 1);
    }
    CHECK(reached);

    /* An order into a wall: refused, and he holds where he is. */
    CHECK(!people2d_go_now(&pp_pool, who, &pp_map, pp_cell(5, 2), false, 0.0f, PEOPLE2D_NO_BARK));
    CHECK(pp_pool.items[who].state == PEOPLE2D_HOLDING);
}

/* A wall put up across his path mid-walk: no headway, so he plans again
 * and goes round it; a wall that cuts the way off makes him give up. */
static void test_wall_mid_walk(void)
{
    static const char *const OPEN[] = {
        "############",
        "#..........#",
        "#..........#",
        "#..........#",
        "#..........#",
        "############",
    };
    pp_load(OPEN, 6);
    people2d_init(&pp_pool, 100.0f);
    const People2dConfig cfg = people2d_config_default(PP_CELL);
    const int who = people2d_add(&pp_pool, pp_cell(1, 2), 0.0f, &cfg);
    CHECK(people2d_go_now(&pp_pool, who, &pp_map, pp_cell(10, 2), false, 0.0f, PEOPLE2D_NO_BARK));
    CHECK(pp_pool.items[who].path_len == 1);   /* straight across the open room */
    for (int i = 0; i < 30; i++) people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
    for (int r = 1; r <= 3; r++) tilemap_set(&pp_map, 6, r, '#');   /* a wall with a gap at row 4 */
    bool arrived = false;
    for (int i = 0; i < 60 * 15 && !arrived; i++) {
        people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
        arrived = pp_saw(&pp_pool, PEOPLE2D_EV_ARRIVED, -1);
        CHECK(!tilemap_box_blocked(&pp_map, pp_pool.items[who].pos, cfg.half));
    }
    CHECK(arrived);

    /* Back west, and the gap shut behind the wall once he is on his way. */
    CHECK(people2d_go_now(&pp_pool, who, &pp_map, pp_cell(1, 2), false, 0.0f, PEOPLE2D_NO_BARK));
    for (int i = 0; i < 20; i++) people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
    tilemap_set(&pp_map, 6, 4, '#');
    bool gave_up = false;
    for (int i = 0; i < 60 * 20 && !gave_up; i++) {
        people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
        gave_up = pp_saw(&pp_pool, PEOPLE2D_EV_GAVE_UP, -1);
    }
    CHECK(gave_up);
    CHECK(pp_pool.items[who].state == PEOPLE2D_HOLDING);
    CHECK(pp_pool.items[who].pos.x > 6.0f * PP_CELL);
}

/* An order, held, then back to the day. */
static void test_order_and_resume(void)
{
    pp_load(PP_YARD, 6);
    people2d_init(&pp_pool, 100.0f);
    const People2dConfig cfg = people2d_config_default(PP_CELL);
    const int who = people2d_add(&pp_pool, pp_cell(1, 1), 0.0f, &cfg);
    const People2dStop stops[2] = {
        pp_stop(pp_cell(1, 1), PEOPLE2D_ANY_TIME, 1.0f, 0.0f, PEOPLE2D_NO_BARK),
        pp_stop(pp_cell(1, 4), PEOPLE2D_ANY_TIME, 1.0f, 0.0f, PEOPLE2D_NO_BARK),
    };
    people2d_set_schedule(&pp_pool, who, &pp_map, stops, 2, 0.0f);
    CHECK(people2d_go_now(&pp_pool, who, &pp_map, pp_cell(8, 3), false, 0.0f, 4));
    bool arrived = false;
    for (int i = 0; i < 60 * 12; i++) {
        people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
        for (int e = 0; e < pp_pool.event_count; e++) {
            if (pp_pool.events[e].kind == PEOPLE2D_EV_ARRIVED && pp_pool.events[e].stop == -1 && pp_pool.events[e].bark == 4) arrived = true;
        }
    }
    CHECK(arrived);
    CHECK(pp_pool.items[who].state == PEOPLE2D_HOLDING);   /* held there, the schedule waits */
    CHECK(vec2_length(vec2_sub(pp_pool.items[who].pos, pp_cell(8, 3))) <= cfg.arrive);
    people2d_resume(&pp_pool, who, &pp_map, 0.0f);
    CHECK(pp_pool.items[who].state == PEOPLE2D_WALKING);
    CHECK(!pp_pool.items[who].ordered);
    people2d_place(&pp_pool, who, &pp_map, pp_cell(1, 1), 0.0f);
    CHECK(pp_pool.items[who].prev_pos.x == pp_pool.items[who].pos.x);
    CHECK(people2d_blocks(&pp_pool, pp_cell(1, 1), 5.0f));
    CHECK(!people2d_blocks(&pp_pool, pp_cell(8, 3), 5.0f));
}

/* Events made BETWEEN ticks (an order's SET_OFF or BLOCKED, a schedule
 * given, a hand back to the day) are still in the list after the next
 * tick, in front of the tick's own, and gone after the tick after that: a
 * game that reads the list once after each tick sees every event once.
 * 'dropped' counts events that found the list full, and is never reset. */
static void test_events_between_ticks(void)
{
    pp_load(PP_YARD, 6);
    people2d_init(&pp_pool, 100.0f);
    const People2dConfig cfg = people2d_config_default(PP_CELL);
    const int who = people2d_add(&pp_pool, pp_cell(1, 1), 0.0f, &cfg);
    people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
    CHECK(pp_pool.event_count == 0);

    /* An order: its SET_OFF is read after the next tick, once. */
    CHECK(people2d_go_now(&pp_pool, who, &pp_map, pp_cell(3, 1), false, 0.0f, PEOPLE2D_NO_BARK));
    people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
    REQUIRE(pp_pool.event_count >= 1);
    CHECK(pp_pool.events[0].kind == PEOPLE2D_EV_SET_OFF && pp_pool.events[0].stop == -1 && pp_pool.events[0].person == who);
    people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
    CHECK(!pp_saw(&pp_pool, PEOPLE2D_EV_SET_OFF, -2));

    /* An order with no way (into the wall): its BLOCKED, once. Then a
     * schedule: the SET_OFF for its stop. Both between the same two ticks,
     * in the order made. */
    CHECK(!people2d_go_now(&pp_pool, who, &pp_map, pp_cell(5, 2), false, 0.0f, PEOPLE2D_NO_BARK));
    const People2dStop stops[2] = {
        pp_stop(pp_cell(1, 1), PEOPLE2D_ANY_TIME, 1.0f, 0.0f, PEOPLE2D_NO_BARK),
        pp_stop(pp_cell(1, 4), PEOPLE2D_ANY_TIME, 1.0f, 0.0f, PEOPLE2D_NO_BARK),
    };
    CHECK(people2d_set_schedule(&pp_pool, who, &pp_map, stops, 2, 0.0f));
    people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
    REQUIRE(pp_pool.event_count >= 2);
    CHECK(pp_pool.events[0].kind == PEOPLE2D_EV_BLOCKED && pp_pool.events[0].stop == -1);
    CHECK(pp_pool.events[1].kind == PEOPLE2D_EV_SET_OFF && pp_pool.events[1].stop == 0);
    people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
    CHECK(!pp_saw(&pp_pool, PEOPLE2D_EV_BLOCKED, -2) && !pp_saw(&pp_pool, PEOPLE2D_EV_SET_OFF, -2));
    CHECK(pp_pool.dropped == 0);

    /* More orders between two ticks than the list holds: the first
     * PEOPLE2D_EVENTS are kept, the rest counted, and the count stays. */
    for (int i = 0; i < PEOPLE2D_EVENTS + 5; i++) (void)people2d_go_now(&pp_pool, who, &pp_map, pp_cell(5, 2), false, 0.0f, PEOPLE2D_NO_BARK);
    CHECK(pp_pool.event_count == PEOPLE2D_EVENTS && pp_pool.dropped == 5);
    people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
    CHECK(pp_pool.event_count == PEOPLE2D_EVENTS && pp_pool.dropped == 5);
    people2d_tick(&pp_pool, &pp_map, 0.0f, PP_TICK);
    CHECK(pp_pool.event_count == 0 && pp_pool.dropped == 5);
}

/* The bot's way: a body steered by people2d_steer_to, moved as a player is
 * (tilemap_move), goes through the maze to its goal. */
static void test_steer_through_maze(void)
{
    pp_load(PP_MAZE, 9);
    Vec2 pos = vec2(0.0f, 0.0f), goal = vec2(0.0f, 0.0f);
    REQUIRE(tilemap_find(&pp_map, 'S', &pos));
    REQUIRE(tilemap_find(&pp_map, 'G', &goal));
    const float half = PP_CELL * 0.3f, speed = PP_CELL * 4.0f;
    const People2dSteer how = people2d_steer_default(half, PP_CELL);
    int ticks = 0;
    for (; ticks < 60 * 30; ticks++) {
        const Vec2 in = people2d_steer_to(&how, &pp_map, pos, goal);
        CHECK(vec2_length(in) <= 1.0001f);
        if (in.x == 0.0f && in.y == 0.0f) break;
        pos = tilemap_move(&pp_map, pos, half, vec2_scale(in, speed * PP_TICK));
    }
    CHECK(vec2_length(vec2_sub(pos, goal)) <= how.arrive);
    CHECK(ticks < 60 * 15);   /* the way is about 30 cells, at 4 cells a second: no wandering */
    /* An unreachable goal: a straight push at it (the walls stop the body). */
    const Vec2 in = people2d_steer_to(&how, &pp_map, pos, pp_cell(0, 0));
    CHECK(vec2_length(in) > 0.5f);
}

int main(void)
{
    printf("test_people2d\n");
    test_arrives();
    test_long_day();
    test_clock_jump();
    test_turn_rate();
    test_blocked_falls_back();
    test_wall_mid_walk();
    test_order_and_resume();
    test_events_between_ticks();
    test_steer_through_maze();
    return test_finish();
}
