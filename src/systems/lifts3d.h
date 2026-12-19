/* =============================================================================
 * systems/lifts3d.h: lifts and moving platforms that carry the bodies on them
 *
 * A LIFT is a mover (physics/mover3d.h: a brush and how far it has been
 * moved) that travels between STOPS (up to LIFTS3_STOPS offsets from where
 * it stands at rest; stop 0 is the rest itself) at a speed, and CARRIES the
 * bodies standing on it. The same pool is every brush that moves on a path
 * of its own: a lift, a platform sliding across a gap, a wall that slides
 * away (a lift with no riders), so there is no second kind of mover.
 *
 * WHAT MOVES IT (Lift3.mode):
 *   CALLED  only lifts3_go moves it (a link, a switch's link, the game);
 *   RIDE    a body stepping onto it at a stop sends it to the other end
 *           after 'wait' seconds; left empty at a stop other than stop 0
 *           for 'wait' seconds, it goes home (stop 0). lifts3_go works too;
 *   LOOP    it goes from stop to stop for ever, resting 'wait' at each
 *           (with two stops: back and forth).
 * lifts3_go(ls, k, stop) sends any of them to a stop; lifts3_free gives a
 * lift its own mode back after a link stopped it (lifts3_hold).
 *
 * CARRYING. Each tick the game hands the bodies near lifts (Lift3Body: a
 * box, whether it stands on the ground, an id). A RIDER is a body whose box
 * stands on the lift's top (its bottom within a few centimetres of it, over
 * the top's area) and is on the ground (or the lift goes up into it). The
 * lift's move this tick is written into the rider's 'carry' (and its index
 * into 'on'): the game adds 'carry' to the body's feet BEFORE the body's
 * own move (pmove3_tick), after it kept its prev_ values, so drawing goes
 * smoothly. A body is carried by one lift a tick, the first in the pool's
 * order.
 *
 * BLOCKED (Lift3.blocked). A lift that would move into a body that is not
 * riding it (a body under a lift coming down, beside a platform sliding at
 * it), or would carry a rider into a ceiling (asked through the game's
 * trace, PmoveWorld, the same callback its bodies move by), does not move
 * that tick and either REVERSES (goes back to the stop it came from, as a
 * door that never closes on a body: the default) or CRUSHES: it stays,
 * pressing, and every LIFTS3_CRUSH_PERIOD seconds makes a CRUSH event with
 * the body and the lift's 'crush' damage for the game to deal.
 *
 * THE WALKING MAP (systems/nav3d.h). A map's NODES never change after its
 * build, so a lift is built into the map at every stop: the floors callback
 * offers the lift's top at every stop (lifts3_floors), the map's trace
 * meets the lift at every stop (lifts3_trace_stops, so a body set down on
 * a stop's top stands there), and each stop is a
 * BARRIER (lifts3_barrier, after the game's other barriers) while the lift
 * is not resting there: a walker's way may cross the lift only at the stop
 * it waits at. When a lift arrives or leaves, the box it travels in is
 * marked; lifts3_relink relinks it (nav3d_relink_box). Two stops should be
 * at least a body's height apart (a stop's barrier is a thin box over its
 * top; the map's links are tested a body's height up).
 *
 * EVENTS OUT: LEFT (a stop), ARRIVED (at a stop), BLOCKED (reversed),
 * CRUSH; this tick's, until the next lifts3_tick.
 *
 * The pattern: a fixed pool owned by the caller (plain data, no pointers:
 * a snapshot keeps it); add, set its stops and mode, then each tick
 * lifts3_tick with the bodies, the carries added, and lifts3_trace in the
 * game's trace (lift k answers first_hit + k). Deterministic: dt is the clock.
 *
 * Example (from halls/game/level_text.c and halls/game/respond.c):
 *     const int k = lifts3_add(lifts, lo, vec3_add(lo, size), MAT_LIFT);
 *     (void)lifts3_add_stop(lifts, k, vec3(0.0f, level3_thing_number(t, KEY_RISE, 0, 3.0f), 0.0f));
 *     lifts->items[k].mode = (Lift3Mode)level3_thing_number(t, KEY_MODE, 0, (float)LIFT3_CALLED);
 *     // each tick, first: the bodies on the stack (the player, then every walker)
 *     lifts3_tick(&w->lifts, bodies, n, &ww.move, dt);
 *     w->carry = bodies[0].carry;   // added to the player's feet after its prev_ values, before pmove3_tick
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "physics/brush3d.h"
#include "physics/mover3d.h"
#include "physics/pmove3d.h"   /* PmoveWorld: the game's trace */
#include "render3d/math3d.h"

struct Nav3d;
struct Nav3dWorld;

enum {
    LIFTS3_MAX = 16,                     /* lifts a Lifts3 holds */
    LIFTS3_STOPS = 4,                    /* stops a lift has at most */
    LIFTS3_EVENTS = 4 * LIFTS3_MAX,      /* events kept a tick (more are counted in 'dropped') */
};

/* Seconds between two CRUSH events of a lift pressing on a body. */
#define LIFTS3_CRUSH_PERIOD 0.5f

typedef enum Lift3Mode {
    LIFT3_CALLED,
    LIFT3_RIDE,
    LIFT3_LOOP,
} Lift3Mode;

typedef enum Lift3Blocked {
    LIFT3_REVERSE,
    LIFT3_CRUSH,
} Lift3Blocked;

/* One lift of the pool. */
typedef struct Lift3 {
    bool         active;
    Mover3       mover;                 /* its brush at rest (stop 0) and its offset now */
    Vec3         stops[LIFTS3_STOPS];   /* each stop's offset; stops[0] is (0, 0, 0) */
    int          stop_count;
    Lift3Mode    mode;
    Lift3Blocked blocked;
    float        speed;                 /* metres a second */
    float        wait;                  /* seconds: RIDE's pause before going, and before going home; LOOP's rest */
    int          crush;                 /* CRUSH: damage an event */
    bool         held;                  /* a link stopped it (lifts3_hold): its mode does nothing; it moves only when sent */
    bool         paused;                /* held while moving: it stands where it is until sent */
    /* Its state: */
    int          at;                    /* the stop it rests at, -1 while moving */
    int          from, to;              /* moving: the stop it left and the stop it goes to */
    Vec3         prev_offset;           /* the offset a tick ago (drawing) */
    float        timer;                 /* seconds resting at this stop (RIDE, LOOP), or empty there (RIDE) */
    int          riders;                /* bodies standing on it at the last tick */
    bool         boarded;               /* RIDE: a body stepped on at this stop (it was empty, now it is not) */
    float        crush_clock;           /* seconds pressing */
    bool         relink;                /* arrived or left since the last lifts3_relink */
} Lift3;

/* One body for lifts3_tick: in, its box, whether it stands on the ground,
 * its id; out, how far the lift it rides moved it this tick and which. */
typedef struct Lift3Body {
    Vec3 lo, hi;          /* in: its box */
    bool grounded;        /* in: standing on something (PmoveBody.on_ground) */
    int  id;              /* in: the game's number, handed back in events */
    Vec3 carry;           /* out: add to its feet before its own move ((0, 0, 0): not carried) */
    int  on;              /* out: the lift it rides, -1 none */
} Lift3Body;

typedef enum Lift3EventKind {
    LIFT3_EV_LEFT,        /* it set off from a stop ('stop') */
    LIFT3_EV_ARRIVED,     /* it came to rest at a stop ('stop') */
    LIFT3_EV_BLOCKED,     /* a body was in its way: it turned back ('body') */
    LIFT3_EV_CRUSH,       /* it presses on a body: 'amount' of damage for the game to deal */
} Lift3EventKind;

typedef struct Lift3Event {
    Lift3EventKind kind;
    int lift;
    int stop;             /* LEFT, ARRIVED: the stop; else -1 */
    int body;             /* BLOCKED, CRUSH: the body's id; else -1 */
    int amount;           /* CRUSH: the damage */
    Vec3 pos;             /* the middle of its top now (a sound) */
} Lift3Event;

/* The pool and this tick's events. */
typedef struct Lifts3 {
    Lift3      items[LIFTS3_MAX];
    int        count;
    Lift3Event events[LIFTS3_EVENTS];
    int        event_count;
    int        dropped;   /* lifts, stops or events refused (full): should stay 0 */
} Lifts3;

/* Empties 'ls'. */
void lifts3_init(Lifts3 *ls);

/* Adds a lift whose brush is the box mins..maxs at rest (stop 0), of
 * 'material' (the game's), CALLED, 2 m/s, a wait of 2 s, reversing; it
 * rests at stop 0. Returns its index, -1 if full. */
int lifts3_add(Lifts3 *ls, Vec3 mins, Vec3 maxs, int material);

/* Adds a stop 'offset' from the rest. Returns the stop's number, -1 if the
 * lift has LIFTS3_STOPS (or 'k' is out of range). */
int lifts3_add_stop(Lifts3 *ls, int k, Vec3 offset);

/* One tick: each lift decides where it goes, moves (or is blocked), and
 * writes its riders' carries into 'bodies' (every body's carry and 'on'
 * are set: zero and -1 for one not carried). 'world' (may be NULL: no
 * ceiling test) is the game's trace, asked whether a rider fits where the
 * lift takes it. This tick's events replace the last's. */
void lifts3_tick(Lifts3 *ls, Lift3Body *bodies, int count, const PmoveWorld *world, float dt);

/* Sends lift 'k' to stop 'stop' (from where it is, the way back included).
 * Out of range: nothing. A held lift goes too, and is held again there. */
void lifts3_go(Lifts3 *ls, int k, int stop);

/* Holds lift 'k' where it is (true: it stops at once and moves only when
 * sent) or lets it go back to its mode (false). Out of range: nothing. */
void lifts3_hold(Lifts3 *ls, int k, bool held);

/* The stop lift 'k' rests at or goes to, -1 for a 'k' out of range. */
int lifts3_target(const Lifts3 *ls, int k);

/* Lift 'k''s offset between the last tick and this ('alpha' 0..1), for
 * drawing its brush; (0, 0, 0) for a 'k' out of range. */
Vec3 lifts3_offset_between(const Lifts3 *ls, int k, float alpha);

/* Clips a box's move by every lift, lift k numbered first_hit + k, into
 * trace 't' (between brush3_trace_begin and _finish). */
void lifts3_trace(const Lifts3 *ls, Trace3 *t, int first_hit, Vec3 start, Vec3 end, Vec3 half);

/* For the walking map's trace (nav3d.h's Nav3dWorld.trace): clips the
 * move by every lift's brush at EVERY one of its stops, all numbered
 * 'hit', whatever the lift is doing now (the map is built once; the
 * barriers say which stop may be walked onto). */
void lifts3_trace_stops(const Lifts3 *ls, Trace3 *t, int hit, Vec3 start, Vec3 end, Vec3 half);

/* True if 'p' is inside a lift's brush deeper than 'margin'. */
bool lifts3_point_solid(const Lifts3 *ls, Vec3 p, float margin);

/* The walking map's floors question: appends the top of every lift whose
 * brush covers (x, z), at every one of its stops, to 'tops' (room for
 * 'max'); returns how many it wrote. */
int lifts3_floors(const Lifts3 *ls, float x, float z, float *tops, int max);

/* The barriers a Lifts3 answers: LIFTS3_MAX * LIFTS3_STOPS, numbered
 * lift * LIFTS3_STOPS + stop (give it to Nav3dWorld.barrier_count after
 * the game's own). */
int lifts3_barrier_count(void);

/* Barrier 'i' (as above): a thin box over the stop's top while the lift is
 * not resting there, written to '*lo' and '*hi'. False (nothing written)
 * when it rests there, or the lift or stop does not exist. */
bool lifts3_barrier(const Lifts3 *ls, int i, Vec3 *lo, Vec3 *hi);

/* Relinks the walking map round every lift that arrived or left since the
 * last call (nav3d_relink_box over the box it travels in) and clears the
 * marks. 'nav' NULL: only the marks are cleared. Returns how many lifts. */
int lifts3_relink(Lifts3 *ls, struct Nav3d *nav, const struct Nav3dWorld *w);
