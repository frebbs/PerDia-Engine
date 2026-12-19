/* =============================================================================
 * systems/links3d.h: links that make a level respond: a source drives a target
 *
 * A level is more than its pieces when they act on each other: a switch
 * opens a door, walking into a room turns its lights on, the last guard
 * killed unlocks the vault, a lift is called, an alarm wakes the walkers. A
 * LINK is one such rule, a row of a small table:
 *
 *     SOURCE (what happened, and to which)  ->  TARGET (what, and the act)
 *
 * SOURCES (Link3From), read each tick from the systems' own event lists:
 * a switch turned on / off / either (systems/switches3d.h), an area entered
 * or left (areas3d.h), a door opened or closed (doors3d.h), a walker killed
 * (walker3d.h), a pickup taken (pickups3d.h), a lift arrived (lifts3d.h);
 * the level's START (the first tick), a TIMER (every 'period' seconds); and
 * a signal of the GAME's own (links3_signal), so a game's own kinds of
 * thing work as sources.
 * TARGETS (Link3To) and the ACT (Link3Act):
 *              ON           OFF          TOGGLE         FREE              SET (value)
 *   door       held open    held shut    open <-> shut  back to its keys  0 free, 1 open, 2 shut
 *   lift       to its last  to stop 0    the other end  back to its mode  to stop 'value'
 *   lamp       on           off          flips          -                 pattern 'value'
 *   switch     on           off          flips          unlocked          locked if 'value'
 *   walker     wakes        held         -              let go            -
 *   link       signalled    disabled     enabled flips  armed afresh      -
 *   game       an event only (Link3Event), for the game's own targets
 * Each act makes a Link3Event (the link, the target, its index, the act, the
 * value) for the game's sounds and its own targets.
 *
 * WHICH ONES. A link's sources and targets are SETS of indices into their
 * systems (Link3Set: LINK3_SET_BITS of them), so one link can watch any of
 * several walkers or light a group of lamps; 'any_source' takes every index.
 *
 * WHEN. A link FIRES when its source has been signalled 'count' times (1:
 * each time; 3: the third guard killed). It then acts after 'delay' seconds
 * (0: in the same tick). Its MODE: ONCE (fires once, then is spent), REPEAT
 * (every time, but not again within 'wait' seconds), TOGGLES (as REPEAT, its
 * act and the opposite by turns: a lever that opens a door, then shuts it).
 *
 * CHAINS AND CYCLES. A link whose target is a LINK signals it (counted like
 * any source, then that link's own delay): a chain. ON PURPOSE, a link fires
 * at most ONCE A TICK: a signal reaching a link that has already fired this
 * tick is dropped, so a cycle of links without delays (A signals B, B
 * signals A) stops after one round, and a cycle WITH delays goes round once
 * per delay (a beacon blinking) instead of locking the tick.
 *
 * ORDER (deterministic): each links3_tick first ages the delayed acts and
 * does those that are due (in their slots' order), then the timers, then
 * the sources in a fixed order: the game's signals, switches, areas, doors,
 * pickups, walkers, lifts; every signal goes to the links in the table's
 * order. Call it once a tick, AFTER the systems' ticks and uses (so their
 * event lists hold this tick's), and before drawing. The walkers' list is
 * read up to the events its last walkers3_tick held (Walkers3.
 * ticked_events): a death made after that tick is read after the next one,
 * so each is counted once. Its acts change the
 * systems now; they move from the next tick (a door held open opens in the
 * next doors3_tick).
 *
 * SAVED WHOLE. A Links3 is plain data without a pointer: the table, every
 * link's count, its spent and toggle marks, its timers, the delayed acts
 * still waiting, the queued game signals. A snapshot (systems/snapshot.h)
 * keeps it as one block, and a load mid-delay acts at the same tick as if
 * the game had never stopped. The systems it acts on are handed in each
 * tick (Links3World: borrowed pointers, never kept).
 *
 * LEVEL TEXT: systems/links3d_level.h reads a level's 'link' lines into the
 * table, names resolved; levels written in C call links3_add.
 *
 * Example (from tests/test_links3d.c and halls/game/respond.c):
 *     links3_init(&ls);
 *     const Link3 shut = link3_make(LINK3_FROM_START, -1, LINK3_TO_DOOR, k, LINK3_OFF);
 *     (void)links3_add(&ls, &shut);
 *     // each tick, after the systems
 *     const Links3World lw = { .doors = &w->doors, .lifts = &w->lifts, .lamps = &w->lamps, .switches = &w->switches,
 *                              .walkers = &w->walkers, .areas = &w->areas, .pickups = &w->pickups };
 *     links3_tick(&w->links, &lw, dt);
 *     (void)doors3_relink(&w->doors, &w->nav, &nw);   // a door a link locked or opened: the map follows
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "systems/areas3d.h"
#include "systems/doors3d.h"
#include "systems/lamps3d.h"
#include "systems/lifts3d.h"
#include "systems/pickups3d.h"
#include "systems/switches3d.h"
#include "systems/walker3d.h"

enum {
    LINKS3_MAX = 128,         /* links a Links3 holds */
    LINKS3_PENDING = 64,      /* delayed acts waiting at once (more are counted in 'dropped') */
    LINKS3_SIGNALS = 32,      /* the game's signals queued between two ticks */
    LINKS3_EVENTS = 256,      /* acts a tick that make an event (more are counted in 'dropped') */
    LINK3_SET_BITS = 256,     /* indices a Link3Set holds: 0 .. LINK3_SET_BITS - 1 */
};

/* A set of indices (bit i: index i). Plain data: copy it, zero it. */
typedef struct Link3Set {
    Uint64 bits[LINK3_SET_BITS / 64];
} Link3Set;

/* What a link listens to (its source's system and what happened). */
typedef enum Link3From {
    LINK3_FROM_NONE,          /* nothing: a link only other links signal */
    LINK3_FROM_SWITCH_ON,
    LINK3_FROM_SWITCH_OFF,
    LINK3_FROM_SWITCH_USED,   /* on or off */
    LINK3_FROM_AREA_ENTERED,
    LINK3_FROM_AREA_LEFT,
    LINK3_FROM_DOOR_OPENED,
    LINK3_FROM_DOOR_CLOSED,
    LINK3_FROM_WALKER_KILLED,
    LINK3_FROM_PICKUP_TAKEN,
    LINK3_FROM_LIFT_ARRIVED,  /* at any stop */
    LINK3_FROM_START,         /* the first links3_tick */
    LINK3_FROM_TIMER,         /* every 'period' seconds */
    LINK3_FROM_GAME,          /* links3_signal(ls, LINK3_FROM_GAME, the game's number) */
    LINK3_FROM_COUNT
} Link3From;

/* What a link acts on. */
typedef enum Link3To {
    LINK3_TO_NONE,
    LINK3_TO_DOOR,
    LINK3_TO_LIFT,
    LINK3_TO_LAMP,
    LINK3_TO_SWITCH,
    LINK3_TO_WALKER,
    LINK3_TO_LINK,
    LINK3_TO_GAME,            /* the game's own target: the event alone (index: the game's number) */
    LINK3_TO_COUNT
} Link3To;

/* What it does to its targets (the table in the header's comment). */
typedef enum Link3Act {
    LINK3_ON,
    LINK3_OFF,
    LINK3_TOGGLE,
    LINK3_FREE,
    LINK3_SET,
    LINK3_ACT_COUNT
} Link3Act;

/* How often it fires. */
typedef enum Link3Mode {
    LINK3_ONCE,
    LINK3_REPEAT,
    LINK3_TOGGLES,
} Link3Mode;

/* One link: what the game (or the level's text) sets, then its state. */
typedef struct Link3 {
    bool      active;
    /* The rule (set before links3_add; link3_make gives the defaults). */
    Link3From from;
    Link3Set  sources;        /* which indices of the source's system count */
    bool      any_source;     /* every index counts */
    int       count;          /* signals for one firing; 1 (or less): each */
    float     period;         /* TIMER: seconds between two signals */
    Link3To   to;
    Link3Set  targets;        /* which indices it acts on (LINK3_TO_GAME: the game's numbers) */
    Link3Act  act;
    int       value;          /* SET's value, and handed on in the events */
    Link3Mode mode;
    float     delay;          /* seconds from firing to acting */
    float     wait;           /* REPEAT, TOGGLES: seconds after firing in which signals are ignored */
    /* Its state (links3_add zeroes it). */
    bool      enabled;        /* false: signals are ignored (a link's OFF) */
    bool      spent;          /* ONCE: it fired */
    bool      flipped;        /* TOGGLES: the next firing does the opposite act */
    int       counted;        /* signals towards the next firing */
    float     clock;          /* TIMER: seconds since its last signal */
    float     waiting;        /* seconds of 'wait' left */
    Uint32    fired_tick;     /* the tick it last fired (0: never) */
    int       fired;          /* times it fired */
} Link3;

/* A delayed act waiting for its time. */
typedef struct Link3Pending {
    bool     active;
    int      link;
    Link3Act act;             /* decided when it fired (a toggle's turn) */
    float    left;            /* seconds until it acts */
    Uint32   born;            /* the tick it was made (it is not aged in that tick) */
} Link3Pending;

/* A signal of the game's own, queued until the next tick. */
typedef struct Link3Signal {
    Link3From from;
    int       index;
} Link3Signal;

/* One act on one target this tick (Links3.events). */
typedef struct Link3Event {
    int      link;            /* the link that acted */
    Link3To  to;
    int      index;           /* the target's index (LINK3_TO_GAME: the game's number) */
    Link3Act act;
    int      value;           /* the link's value */
} Link3Event;

/* The table and its state: plain data the caller owns (in its World). */
typedef struct Links3 {
    Link3        links[LINKS3_MAX];
    int          count;
    Link3Pending pending[LINKS3_PENDING];
    Link3Signal  signals[LINKS3_SIGNALS];
    int          signal_count;
    Link3Event   events[LINKS3_EVENTS];   /* this tick's */
    int          event_count;
    Uint32       tick;                    /* links3_tick calls so far */
    int          dropped;                 /* links, delayed acts, signals or events refused (full): should stay 0 */
} Links3;

/* The systems a tick reads its sources from and acts on. Borrowed for the
 * call; any may be NULL (no sources of it; acts on it do nothing but their
 * event). */
typedef struct Links3World {
    Doors3          *doors;
    Lifts3          *lifts;
    Lamps3          *lamps;
    Switches3       *switches;
    Walkers3        *walkers;
    const Areas3    *areas;
    const Pickups3  *pickups;
} Links3World;

/* ---- Sets ----------------------------------------------------------------- */

/* Adds index 'i' to '*s' (one outside 0 .. LINK3_SET_BITS - 1: nothing). */
void link3_set_add(Link3Set *s, int i);

/* True if '*s' holds 'i'. */
bool link3_set_has(const Link3Set *s, int i);

/* How many indices '*s' holds. */
int link3_set_size(const Link3Set *s);

/* ---- The table -------------------------------------------------------------- */

/* A link from index 'source' of 'from' (-1: any index) to index 'target' of
 * 'to' (-1: none yet; add more with link3_set_add), doing 'act': ONCE,
 * count 1, no delay, no wait, value 0. Returned by value: change its fields,
 * then links3_add. */
Link3 link3_make(Link3From from, int source, Link3To to, int target, Link3Act act);

/* Empties 'ls'. */
void links3_init(Links3 *ls);

/* Adds a copy of 'l' (its state fields start afresh: enabled, nothing
 * counted). Returns its index, -1 if full. */
int links3_add(Links3 *ls, const Link3 *l);

/* Queues a signal of 'from' for index 'index', used at the next tick
 * (LINK3_FROM_GAME with the game's own number; any other source too, for a
 * game that makes it happen itself). Full: counted in 'dropped'. */
void links3_signal(Links3 *ls, Link3From from, int index);

/* One tick (the ORDER above): this tick's events replace the last's. */
void links3_tick(Links3 *ls, const Links3World *w, float dt);

/* The act a TOGGLES link does on its other turns (ON <-> OFF; the others are their own). */
Link3Act link3_opposite(Link3Act act);
