/* =============================================================================
 * systems/people2d.h: people who live in a top-down world, and a bot's way
 *
 * A PERSON is a body on a Tilemap (physics/tilemap.h) that keeps a
 * SCHEDULE: a short list of STOPS, each a place to be, when to be there
 * (by a time of day) or how long to stay, which way to face on arrival and
 * an optional BARK (a line id the game turns into words: "MORNING!"). Each
 * tick a person:
 *   WAITING  stands at a stop, turned to its facing, until it is time to
 *            set off for the next stop (the next stop's arrive-by time
 *            less the walk's length, or this stop's stay);
 *   WALKING  follows a path planned round the walls, turning towards the
 *            way it walks at a capped turn rate (never snapping round);
 *   BLOCKED  found no way to the stop: stands, tries again a little later,
 *            and after a few tries gives that stop up and goes on with the
 *            day (a door shut, a cart in the lane);
 *   HOLDING  reached a place it was ORDERED to (people2d_go_now: what a
 *            script's "walk hex market" calls), and stays there until
 *            people2d_resume hands it back to its schedule.
 *
 * THE CLOCK. The pool does not keep time: each tick is handed 'now', the
 * time of day in seconds (0 up to day_length), from the game's clock, so a
 * fast clock, a paused one or a jump to the evening all work. "Time T has
 * come" means 'now' is less than half a day past T (round the end of the
 * day): someone late sets off at once, never a whole day later.
 *
 * THE WAY. A walk is planned once when it starts: straight there if the
 * body passes clear (tilemap_box_path_blocked); otherwise a breadth-first
 * search over the cells the body fits in (east, south, west, north: ties
 * always break the same way), then straightened ("string pulling": only
 * the corners are kept), so a walk across a town is a handful of points.
 * Every move goes through tilemap_move, so a person slides along a wall
 * and never enters one. One who makes no headway for cfg.stuck_time (a
 * wall put up across the path) plans again. People walk through each other;
 * a game that wants them to queue checks people2d_blocks for its player.
 *
 * THE BOT'S WAY. people2d_steer_to turns "walk to that spot" into a move
 * input (-1..1 x and y, as WASD gives), so a demo bot can walk the player
 * to the next goal through a maze: a flow field (physics/flow.h) from the
 * goal, followed a few cells ahead to the farthest one the body reaches in
 * a straight line (a slant across a room, a turn at a doorway's corner).
 *
 * EVENTS OUT (set off, arrived, blocked, gave up): People2d.events holds
 * what happened since the tick before, read once after each people2d_tick
 * (see People2d; an arrival carries its bark id), so the SET_OFF or BLOCKED
 * of an order given between two ticks is seen after the next tick. PURE and
 * DETERMINISTIC: no drawing, no
 * clock, no randomness; the same pool, map, times and ticks give the same
 * bytes, so a replay walks the same way and the tests run headless.
 *
 * Memory: a People2d is plain fixed-size data (about 12 KB), owned by the
 * caller (its World); slots have 'active' flags; a schedule is COPIED in
 * (the caller's array may go away). Nothing is allocated. The path search
 * and people2d_steer_to use static scratch arrays of their own (36 KB and a
 * FlowField of 18 KB), so call them from one thread at a time (a World's
 * rules run on one). The Tilemap is only read and never kept: pass the
 * same map to every call.
 *
 * Example (from labs/game/lab_people2d.c):
 *     people2d_init(&s->people, day_length());
 *     People2dConfig cfg = people2d_config_default(CELL);
 *     const int who = people2d_add(&s->people, stops[0].place, SCHEDULES[i][0].facing, &cfg);
 *     (void)people2d_set_schedule(&s->people, who, &s->town, stops, LAB_STOPS, s->clock);
 *     // each tick (s->clock: the time of day on the lab's fast clock):
 *     people2d_tick(&s->people, &s->town, s->clock, t->dt);
 *     for (int e = 0; e < s->people.event_count; e++) {
 *         const People2dEvent *ev = &s->people.events[e];
 *         if (ev->kind != PEOPLE2D_EV_ARRIVED) continue;
 *         if (ev->bark >= 0 && ev->bark < BARK_COUNT) { s->bark_id[ev->person] = ev->bark; ... }
 *     }
 *     // the player walked to the goal while FIRE is held:
 *     const People2dSteer how = people2d_steer_default(PLAYER_HALF, CELL);
 *     push = people2d_steer_to(&how, &s->town, s->player, s->goal);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "physics/tilemap.h"

/* The pool's fixed sizes (they size the arrays in a People2d). */
enum {
    PEOPLE2D_MAX = 16,         /* people a pool holds */
    PEOPLE2D_STOPS_MAX = 8,    /* stops in one schedule */
    PEOPLE2D_PATH_MAX = 48,    /* corner points of one planned walk (after straightening) */
    PEOPLE2D_EVENTS = 32,      /* events kept a tick (more are counted in 'dropped') */
};

/* A stop's arrive_by when the stop has no time of its own (go there when
 * the stop before has been stayed at long enough), and a bark of none. */
#define PEOPLE2D_ANY_TIME (-1.0f)
enum { PEOPLE2D_NO_BARK = -1 };

/* What a person is doing (Person2d.state; see the list above). */
typedef enum People2dState {
    PEOPLE2D_WAITING,
    PEOPLE2D_WALKING,
    PEOPLE2D_BLOCKED,
    PEOPLE2D_HOLDING,
} People2dState;

/* One stop of a schedule. A plain value: a schedule is an array of these,
 * copied into the person by people2d_set_schedule. */
typedef struct People2dStop {
    Vec2  place;       /* where to stand, map units (a cell's middle is safest: tilemap_cell_center) */
    float arrive_by;   /* the time of day (seconds) to be there by, or PEOPLE2D_ANY_TIME */
    float stay;        /* seconds to stay after arriving, when the NEXT stop has no arrive_by */
    float facing;      /* radians to face on arrival (0 = east, +y is down so positive turns clockwise) */
    int   bark;        /* a line id handed out with the arrival, or PEOPLE2D_NO_BARK */
    bool  face;        /* false: keep the heading he arrived with, ignore 'facing' */
} People2dStop;

/* One person's body and manner (people2d_config_default, then change what
 * differs). All floats and one int: no hidden padding. */
typedef struct People2dConfig {
    float half;         /* half the body's square, units (keep it under half a cell) */
    float speed;        /* walking speed, units a second (speed x dt under a cell) */
    float turn_rate;    /* the fastest turn, radians a second */
    float arrive;       /* this near the place counts as there, units */
    float stuck_time;   /* seconds of no headway before the walk is planned again */
    float retry_time;   /* seconds between tries when there is no way */
    int   give_up;      /* failed tries before the stop is given up */
} People2dConfig;

/* One person. Read freely; change only through the functions. 'prev_pos'
 * and 'prev_heading' are where the last tick left him, for drawing between
 * ticks. 'heading' is kept within -pi..pi, so it may jump by a whole turn
 * between two ticks: people2d_heading_at blends the short way round. */
typedef struct Person2d {
    bool          active;
    People2dState state;
    People2dConfig cfg;
    Vec2  pos, prev_pos;
    float heading, prev_heading, want_heading;
    People2dStop stops[PEOPLE2D_STOPS_MAX];
    int   stop_count;
    int   stop;            /* the stop he is at, or walking to (-1: no schedule) */
    float leave_at;        /* WAITING: the time of day he sets off (leave_by_clock) ... */
    float leave_ref;       /* ... counted from this time of day (see people2d.c, "Waiting") */
    float wait_left;       /* WAITING: seconds still to stay (not leave_by_clock) */
    bool  leave_by_clock;  /* WAITING: which of the two above counts */
    bool  ordered;         /* the walk (or HOLDING) is an order, not the schedule's */
    Vec2  target;          /* where the walk ends */
    float target_facing;   /* the facing at its end ... */
    bool  target_face;     /* ... if any */
    int   target_bark;     /* the bark handed out on arriving */
    Vec2  path[PEOPLE2D_PATH_MAX];   /* the walk's corner points, path[path_next] the next */
    int   path_len, path_next;
    float stuck;           /* seconds without headway */
    float retry;           /* BLOCKED: seconds to the next try */
    int   tries;           /* BLOCKED: failed tries for this stop */
} Person2d;

/* What happened (People2dEvent.kind). */
typedef enum People2dEventKind {
    PEOPLE2D_EV_SET_OFF,   /* started walking to 'stop' (-1: an order) */
    PEOPLE2D_EV_ARRIVED,   /* reached 'stop' (-1: an order); 'bark' is its line, or PEOPLE2D_NO_BARK */
    PEOPLE2D_EV_BLOCKED,   /* found no way to 'stop' (one per failed try) */
    PEOPLE2D_EV_GAVE_UP,   /* gave 'stop' up after cfg.give_up tries; goes on with the day */
} People2dEventKind;

/* One event: who, which stop, the bark and where he stood. */
typedef struct People2dEvent {
    People2dEventKind kind;
    int  person;   /* the slot index */
    int  stop;
    int  bark;
    Vec2 pos;
} People2dEvent;

/* The pool, its day and its events. Embed it in the World.
 *
 * THE EVENT LIST: after a people2d_tick it holds the events made since the
 * tick before: first those of calls between the two ticks (people2d_go_now,
 * people2d_set_schedule, people2d_resume and people2d_place, in the order
 * made), then the tick's own. Each tick drops the events that were in the
 * list when the tick before ended (the game had them to read) and keeps the
 * newer ones. So a game reads the list ONCE, after each people2d_tick, and
 * sees every event once; reading it again elsewhere (right after a
 * people2d_go_now) would see a between-ticks event twice. */
typedef struct People2d {
    Person2d      items[PEOPLE2D_MAX];
    float         day_length;   /* seconds in a day: the clock 'now' runs 0..day_length */
    People2dEvent events[PEOPLE2D_EVENTS];   /* since the tick before (see above) */
    int           event_count;
    int           dropped;         /* events refused (the list was full): should stay 0 */
    int           ticked_events;   /* events[0 .. this - 1] were in the list when the last tick ended */
} People2d;

/* The engine's defaults for a map of 'cell'-unit cells: a body a third of
 * a cell across, a walk of two cells a second, a turn of 7 radians a
 * second, a retry every 1.5 s, three tries. */
People2dConfig people2d_config_default(float cell);

/* Empties the pool and sets its day's length (seconds; at least 1). */
void people2d_init(People2d *p, float day_length);

/* Puts a person in the first free slot, WAITING at 'pos' facing 'heading',
 * with no schedule. 'cfg' is copied. Returns the slot, or -1 if full. */
int people2d_add(People2d *p, Vec2 pos, float heading, const People2dConfig *cfg);

/* Gives person 'who' a schedule: 'count' stops copied from 'stops' (only
 * read; extra stops past PEOPLE2D_STOPS_MAX are left out), and drops any
 * order. He starts with the stop whose arrive-by time came last before
 * 'now' (the first stop for a schedule with no times) and walks there over
 * 'm'. False for a bad slot or no stops. */
bool people2d_set_schedule(People2d *p, int who, const Tilemap *m, const People2dStop *stops, int count, float now);

/* An ORDER: person 'who' walks to 'place' now, whatever his schedule says,
 * faces 'facing' there if 'face', and then HOLDS until people2d_resume.
 * The bark goes out with the arrival. False (and he holds where he is) if
 * there is no way there or the slot is bad. */
bool people2d_go_now(People2d *p, int who, const Tilemap *m, Vec2 place, bool face, float facing, int bark);

/* Hands person 'who' back to his schedule: he walks to the stop the clock
 * says he should be at ('now', as for people2d_set_schedule). */
void people2d_resume(People2d *p, int who, const Tilemap *m, float now);

/* Jumps person 'who' to 'pos' with no walk and no slide (a scene's start,
 * a loaded save). Any walk is dropped; one who was ordered HOLDS there,
 * anyone else goes on with his schedule from there (as people2d_resume). */
void people2d_place(People2d *p, int who, const Tilemap *m, Vec2 pos, float now);

/* One tick at time of day 'now' (seconds): everyone waits, sets off, walks
 * and turns. The events the game had to read after the tick before go, the
 * ones made since stay, this tick's are added (see People2d). */
void people2d_tick(People2d *p, const Tilemap *m, float now, float dt);

/* True if person 'who' is not walking (WAITING, HOLDING, or BLOCKED), or
 * the slot is bad: what a script's "wait for hex" asks. */
bool people2d_arrived(const People2d *p, int who);

/* Person 'who''s position and heading between the last two ticks, for
 * drawing ('alpha' 0..1, the share of a tick gone). The heading blends the
 * short way round. A bad slot gives (0, 0) and 0. */
Vec2  people2d_pos_at(const People2d *p, int who, float alpha);
float people2d_heading_at(const People2d *p, int who, float alpha);

/* True if a square of half-size 'half' at 'pos' overlaps any active
 * person's body: a player cannot walk through people. */
bool people2d_blocks(const People2d *p, Vec2 pos, float half);

/* How "walk there" is steered (people2d_steer_to): the body and the manner. */
typedef struct People2dSteer {
    float half;        /* the walking body's half size, units (as given to tilemap_move) */
    float arrive;      /* this near the goal: no push at all, units */
    float ease;        /* within this of the goal the push eases off, units (0: never) */
    float ease_min;    /* the least push while easing, 0..1 */
    int   lookahead;   /* cells of the way looked along for a straight line (1 or more) */
} People2dSteer;

/* The engine's defaults for a body of half-size 'half' on 'cell'-unit
 * cells: arrive within a quarter of a cell, ease in over one cell, look
 * six cells ahead. */
People2dSteer people2d_steer_default(float half, float cell);

/* The move input that walks a body at 'from' to 'goal' round the walls of
 * 'm': x and y each -1..1, length at most 1 (what WASD or a stick gives a
 * player). (0, 0) once within 'arrive'. If the goal cannot be reached (in a
 * wall, cut off) it pushes straight at it: the walls stop the body, as they
 * would a player. Uses one static FlowField built for each call. */
Vec2 people2d_steer_to(const People2dSteer *how, const Tilemap *m, Vec2 from, Vec2 goal);
