/* =============================================================================
 * systems/pickups3d.h: things lying about to be picked up (health, ammo, keys)
 *
 * A POOL of pickups (Pickup3: a kind and an amount of the game's, a spot on
 * the floor, an optional respawn time), each touched when a body's box (or
 * ball) reaches it: within cfg.radius of its spot sideways, measured from the
 * nearest side of the box, and overlapping its height. Taken, it waits its
 * respawn time and comes back (0: gone for good; its slot is then handed to the
 * next pickup added).
 *
 * WHO WANTS IT. A body at full health walks over a medkit and leaves it: the
 * game answers through a callback (Pickups3WantFn) whether this body takes
 * this pickup now (it is given the pickup's INDEX as well as its kind and
 * amount, so a game can keep a note of its own for each pickup), and applies
 * it there (heals, adds ammo). No callback: every pickup is taken. A game that
 * decides alone takes one with pickups3_take, and removes one with
 * pickups3_remove.
 *
 * EVENTS OUT (Pickup3Event: taken, back), this tick's only, for the game's
 * sounds and words. Pure rules: no drawing, no clock (dt counts), fixed
 * arrays, deterministic (pickups are tested in pool order). The drawing's
 * bob and turn are pure functions of the caller's clock (pickups3_bob,
 * pickups3_spin) for render3d/props3d.h's boxes.
 *
 * Used by halls/ (health, ammo and the red key). The pattern: a fixed pool
 * with active flags inside the Pickups3, owned by the caller (in its World,
 * for the level's life); a config with an engine default
 * (pickups3_config_default); events out. Unlike doors3_tick, the tick is
 * split in two: pickups3_tick first (clears the events, counts the respawns
 * down), then a pickups3_collect for each body that can take things.
 *
 * Example (from halls/game/world.c and halls/game/combat.c; want_pickup is
 * `bool want_pickup(void *user, int body, int pickup, int kind, int amount)`):
 *     Pickups3Config pc = pickups3_config_default();
 *     pc.radius = tune.pickup_radius;
 *     pickups3_init(&w->pickups, &pc);
 *     pickups3_add(&w->pickups, PICKUP_HEALTH, tune.health_pickup, pos, 0.0f);   // 0: never back
 *     // each tick:
 *     pickups3_tick(&w->pickups, dt);
 *     pickups3_collect(&w->pickups, 0, centre, half, want_pickup, w);   // want_pickup heals, adds ammo...
 *     for (int e = 0; e < w->pickups.event_count; e++) {
 *         const Pickup3Event *ev = &w->pickups.events[e];
 *         if (ev->kind == PICKUP3_EV_TAKEN) world_emit(w, EVT_PICKUP_TAKEN, ev->type, ev->pos);
 *     }
 *     // (halls/ reads the list through a table instead: systems/events3d.h, events3_pickups)
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"

/* The pool's fixed sizes (they size the arrays in a Pickups3). */
enum {
    PICKUPS3_MAX = 512,      /* pickups a Pickups3 holds (a large level's; was 64 before 0.141) */
    PICKUPS3_EVENTS = 128,   /* events kept a tick (more are counted in 'dropped') */
};

/* One pickup of the pool (Pickups3.items): the game reads it to draw it. */
typedef struct Pickup3 {
    bool  active;            /* placed (and not gone for good: a slot that is not active is free for pickups3_add) */
    int   kind;              /* the game's (health, shells, a key...) */
    int   amount;            /* the game's: how much it gives */
    Vec3  pos;               /* its spot, on the floor */
    float respawn_time;      /* seconds it takes to come back once taken; 0: never */
    float wait;              /* > 0: taken, seconds until it is back */
    float phase;             /* radians: its own offset in the bob and turn */
} Pickup3;

/* What happened to a pickup this tick (Pickup3Event.kind). */
typedef enum Pickup3EventKind {
    PICKUP3_EV_TAKEN,        /* a body took it (the game's want callback said yes) */
    PICKUP3_EV_BACK,         /* it came back (respawned) */
} Pickup3EventKind;

/* One event (Pickups3.events), kept until the next pickups3_tick. */
typedef struct Pickup3Event {
    Pickup3EventKind kind;
    int  pickup;             /* its index */
    int  type;               /* its kind */
    int  amount;             /* its amount */
    int  body;               /* who took it (the id given to pickups3_collect), -1 for BACK */
    Vec3 pos;                /* its spot */
} Pickup3Event;

/* The numbers (pickups3_config_default gives the engine's). */
typedef struct Pickups3Config {
    float radius;            /* metres sideways from a body's box that reach it */
    float height;            /* metres it stands tall on its spot (a body must overlap that) */
    float bob, bob_rate;     /* the drawing's bob: metres up and down, radians a second */
    float lift;              /* metres over its spot at the bottom of the bob */
    float spin_rate;         /* radians a second it turns */
} Pickups3Config;

/* The engine's numbers: a reach of 0.6 m, 0.8 m tall, a 0.1 m bob lifted
 * 0.12 m. Returned by value: the caller edits its own copy. */
Pickups3Config pickups3_config_default(void);

/* The pool, its numbers and this tick's events: fixed arrays, plain data the
 * caller owns (in its World). */
typedef struct Pickups3 {
    Pickups3Config cfg;
    Pickup3        items[PICKUPS3_MAX];
    int            count;                    /* items[0 .. count - 1] were used (those not active are free) */
    Pickup3Event   events[PICKUPS3_EVENTS];   /* this tick's */
    int            event_count;
    int            dropped;                  /* pickups or events refused (full): should stay 0 */
} Pickups3;

/* The game's answer: does 'body' take pickup number 'pickup' (its index in
 * Pickups3.items), of 'kind' and 'amount', now? It applies it as it answers
 * yes. 'user' is the game's. */
typedef bool (*Pickups3WantFn)(void *user, int body, int pickup, int kind, int amount);

/* Empties 'ps' with the numbers 'cfg' (NULL: the defaults); 'cfg' is copied. */
void pickups3_init(Pickups3 *ps, const Pickups3Config *cfg);

/* Places a pickup of the game's 'kind' and 'amount' at 'pos' (on the floor),
 * coming back 'respawn_time' seconds after it is taken (0 or less: never).
 * Present at once. It goes in the lowest slot that is free (one never used,
 * or one whose pickup is gone for good), so a pool whose pickups are taken
 * for good does not fill up. Returns its index, -1 if every slot is in use. */
int pickups3_add(Pickups3 *ps, int kind, int amount, Vec3 pos, float respawn_time);

/* The start of a tick: clears the last tick's events and counts down the
 * taken ones (BACK when one returns). Call before collecting. */
void pickups3_tick(Pickups3 *ps, float dt);

/* Body 'body' (the game's id) with its box (centre, half size) takes every
 * present pickup it touches that it wants: 'want' (NULL: take all) is asked
 * for each, with 'user' handed back, and applies it as it says yes. Each one
 * taken makes a TAKEN event. Returns how many it took. */
int pickups3_collect(Pickups3 *ps, int body, Vec3 centre, Vec3 half, Pickups3WantFn want, void *user);

/* Takes pickup 'i' for 'body' without asking anyone, as pickups3_collect does
 * once its callback has said yes: it waits for its respawn time or is gone
 * for good, and a TAKEN event is made. False (nothing done) when 'i' is not
 * present. */
bool pickups3_take(Pickups3 *ps, int i, int body);

/* Removes pickup 'i' for good, present or waiting to come back: its slot is
 * free again, and no event is made. False when 'i' is not a placed pickup. */
bool pickups3_remove(Pickups3 *ps, int i);

/* The same for a ball (centre, radius): a box of that half size. */
int pickups3_collect_ball(Pickups3 *ps, int body, Vec3 centre, float radius, Pickups3WantFn want, void *user);

/* True if pickup 'i' is there to be taken (placed, not waiting to come back);
 * false for an 'i' out of range. */
bool pickups3_present(const Pickups3 *ps, int i);

/* True if a box (centre, half) reaches pickup 'i' (present or not). */
bool pickups3_touches(const Pickups3 *ps, int i, Vec3 centre, Vec3 half);

/* The drawing: how high over its spot pickup 'i' floats at 'time' seconds
 * (cfg.lift .. cfg.lift + cfg.bob), and its yaw in radians. Pure functions
 * of the game's clock: the rules never call them. */
float pickups3_bob(const Pickups3 *ps, int i, float time);
float pickups3_spin(const Pickups3 *ps, int i, float time);
