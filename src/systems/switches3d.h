/* =============================================================================
 * systems/switches3d.h: switches a player uses, with a state, for links to read
 *
 * A SWITCH is a small usable thing in a level: a lever on a wall, a button
 * by a door. A body that looks at one within reach and presses the game's
 * USE action flips it: a LEVER stays where it was put (on, off, on...), a
 * BUTTON goes on and springs back off by itself after 'reset' seconds. A
 * LOCKED switch does nothing when used but say so (SWITCH3_EV_REFUSED: a
 * click, "no power"). What a switch DOES is not here: a link
 * (systems/links3d.h) reads the events and opens a door, starts a lift,
 * lights a lamp; a game may read them itself.
 *
 * USING ONE. The game decides who uses and when (its own USE action; the
 * engine names none) and hands the line of the look: the eye, the way it
 * looks, and how far it may reach (the nearest wall's distance, from its own
 * trace, so a switch behind a wall is never used). switches3_use picks the
 * nearest switch the line meets inside its box (its 'size', grown by the
 * config's 'grace' so a quick look finds it) and flips it.
 *
 * DRAWING. Nothing here draws: render3d/props3d_controls.h's props3_switch
 * draws a plate and a lever from switches3_lever (0 off .. 1 on, eased as
 * the lever moves, between ticks with 'alpha').
 *
 * EVENTS OUT: ON, OFF (a use, or a button springing back), REFUSED; kept
 * from one switches3_tick to the next (a use between ticks lands in the
 * list after that tick's start, so a game reads the list ONCE a tick, after
 * its uses). A link setting a switch (switches3_set) makes no event: the
 * link's own event says it.
 *
 * The pattern: a fixed pool inside the Switches3, owned by the caller (in
 * its World: plain data, no pointers, so a snapshot (systems/snapshot.h)
 * keeps it as bytes); a config with an engine default; add, then each tick
 * switches3_tick, then the uses. Deterministic: no clock but dt.
 *
 * Example (from halls/game/respond.c, combat_use):
 *     switches3_tick(&w->switches, dt);   // first: clears the events, buttons spring back
 *     if (p->alive && input_pressed(in, ACTION_USE)) {
 *         const float reach = w->switches.cfg.reach;
 *         Trace3 t;
 *         world_trace(w, eye, vec3_add(eye, vec3_scale(dir, reach)), vec3(0, 0, 0), &t);
 *         (void)switches3_use(&w->switches, eye, dir, reach * t.fraction + 0.1f, 0);
 *     }
 *     for (int e = 0; e < w->switches.event_count; e++) ...   // the game's sounds
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"

enum {
    SWITCHES3_MAX = 64,                        /* switches a Switches3 holds */
    SWITCHES3_EVENTS = 2 * SWITCHES3_MAX,      /* a use and a spring back each, a tick at most */
};

/* How a switch behaves when used (Switch3.kind). */
typedef enum Switch3Kind {
    SWITCH3_LEVER,    /* stays where it was put: each use flips it */
    SWITCH3_BUTTON,   /* goes on, and back off by itself after 'reset' seconds (a use while on does nothing) */
} Switch3Kind;

/* One switch of the pool. The game reads it (to draw it); the functions write it. */
typedef struct Switch3 {
    bool        active;
    Vec3        pos;           /* the middle of its plate */
    float       yaw;           /* the way its face looks, radians (0 north, a quarter turn east) */
    Vec3        size;          /* its box's half size round 'pos' (the plate), metres */
    Switch3Kind kind;
    float       reset;         /* a BUTTON: seconds it stays on */
    bool        on;
    bool        locked;        /* used, it refuses (switches3_lock; a link's FREE unlocks it) */
    float       timer;         /* a BUTTON: seconds left on */
    float       lever, prev_lever;   /* 0 off .. 1 on, eased (drawing), now and a tick ago */
    int         uses;          /* times used (refusals not counted) */
} Switch3;

/* What happened to a switch (Switch3Event.kind). */
typedef enum Switch3EventKind {
    SWITCH3_EV_ON,        /* it went on (used) */
    SWITCH3_EV_OFF,       /* it went off (used, or a button sprang back) */
    SWITCH3_EV_REFUSED,   /* used while locked */
} Switch3EventKind;

/* One event (Switches3.events), kept until the next switches3_tick. */
typedef struct Switch3Event {
    Switch3EventKind kind;
    int  sw;              /* its index */
    int  body;            /* who used it (switches3_use's 'body'); -1 for a button springing back */
    Vec3 pos;             /* its place (for a sound) */
} Switch3Event;

/* The numbers (switches3_config_default gives the engine's). */
typedef struct Switches3Config {
    float reach;          /* metres from the eye a switch may be used at */
    float grace;          /* metres the box is grown by for the look's line */
    float lever_speed;    /* the drawn lever's travel, whole throws a second */
    float button_reset;   /* a button's default 'reset', seconds */
} Switches3Config;

/* The engine's numbers: a reach of 1.8 m, 0.15 m of grace, a throw in a
 * fifth of a second, a button on for 1 s. Returned by value. */
Switches3Config switches3_config_default(void);

/* The pool, its numbers and the events: plain data the caller owns. */
typedef struct Switches3 {
    Switches3Config cfg;
    Switch3         items[SWITCHES3_MAX];
    int             count;                     /* items[0 .. count - 1] were added */
    Switch3Event    events[SWITCHES3_EVENTS];
    int             event_count;
    int             dropped;                   /* switches or events refused (full): should stay 0 */
} Switches3;

/* Empties 'ss' and gives it the numbers 'cfg' (NULL: the defaults; copied). */
void switches3_init(Switches3 *ss, const Switches3Config *cfg);

/* Adds a switch at 'pos' facing 'yaw', off and unlocked, its plate the
 * default size (0.15 x 0.22 x 0.06 m half). Returns its index, -1 if full. */
int switches3_add(Switches3 *ss, Vec3 pos, float yaw, Switch3Kind kind);

/* One tick, BEFORE the tick's uses: clears the events, springs buttons back
 * (an OFF event with body -1), eases the levers. */
void switches3_tick(Switches3 *ss, float dt);

/* Which switch the line from 'eye' along 'dir' (any length: it is made
 * length 1) meets first within 'reach' metres (and the config's reach), or
 * -1. Only reads. */
int switches3_aimed(const Switches3 *ss, Vec3 eye, Vec3 dir, float reach);

/* Uses the switch switches3_aimed finds, for body 'body' (the game's id,
 * handed back in the event): flips it (a lever), turns it on (a button that
 * is off), or refuses (locked). Returns its index, -1 when none is aimed at. */
int switches3_use(Switches3 *ss, Vec3 eye, Vec3 dir, float reach, int body);

/* Sets switch 'k' on or off without an event (a link's act; a game's load).
 * A button set on springs back after its reset. 'k' out of range: nothing. */
void switches3_set(Switches3 *ss, int k, bool on);

/* Locks switch 'k' (true) or unlocks it. 'k' out of range: nothing. */
void switches3_lock(Switches3 *ss, int k, bool locked);

/* How far switch 'k''s lever is thrown between the last tick and this
 * ('alpha' 0..1): 0 off .. 1 on. 0 for a 'k' out of range. */
float switches3_lever(const Switches3 *ss, int k, float alpha);
