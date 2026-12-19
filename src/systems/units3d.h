/* =============================================================================
 * systems/units3d.h: units that STAND AND TURN (a turret) and units that HOVER (a drone)
 *
 * The walkers (systems/walker3d.h) are bodies on the ground that walk to a
 * target and strike it from close. This file is the other two kinds of
 * enemy a 3D shooter wants, as a pool of the same shape:
 *   STAND  stands where it was put. While it sees no one it sweeps slowly
 *          from side to side of the way it was set facing; on seeing the target
 *          (in sight range, a clear line) it turns to it, and when it is
 *          aimed and rested it fires a BURST of shots, one every burst_gap
 *          seconds, then waits its cooldown. A turret.
 *   HOVER  floats: a box moved by a trace (it slides along what it touches).
 *          While it sees no one it hangs where it is, slowing to a stop; on
 *          seeing the target it flies to a spot at its STAND-OFF distance from
 *          it, at its hover height above the target's feet, drifting round it
 *          (an orbit), and fires single shots every cooldown. A drone. When it
 *          dies it falls until something stops it.
 * Both have the mind of a small state machine:
 *   IDLE   it has not seen the target;
 *   TRACK  it sees the target, or did lose_time seconds ago or less: it turns
 *          to it and fires; a hit from out of sight wakes an IDLE unit;
 *   DEAD   a wreck that keeps its slot (so it can be drawn); unit3_alive tells
 *          the living from it.
 * Every number is in a Unit3Config, one per KIND (UNITS3_KINDS of them, a
 * game's own); unit3_config_default gives a turret's or a drone's numbers to
 * start from.
 *
 * EVENTS OUT, shaped like the walkers' (walker3d.h): spotted, fire, hurt,
 * died. FIRE carries where the shot starts (the MUZZLE) and the way it goes
 * (the AIM, length 1, a little off true by the config's spread) and its
 * damage: the game makes the bolt, the engine does not know what a bolt is.
 * The list holds what happened since the tick before; read it ONCE after each
 * units3_tick (the same rule as the walkers', described at Units3).
 * Systems/events3d.h turns the list into a game's events by a table
 * (events3_units).
 *
 * DETERMINISTIC: each unit has its own random stream (core/rng.h) seeded at
 * its spawn; there is no clock in it. Fixed pool with 'active' flags, owned
 * by the caller (in its World), no malloc, no drawing (render3d/mech3d.h's
 * turret and drone rigs draw one from its state, age and shot_age).
 * With no trace callback in the Unit3World a hovering unit does not move.
 *
 * TARGETS: a pool of walkers and a pool of units can be addressed by ONE
 * number (systems/targets3d.h), so a weapon need not care which it hit.
 *
 * Example (as a game's machines would use it):
 *     units3_init(&w->units, NULL);
 *     w->units.kinds[0] = unit3_config_default(UNIT3_STAND);
 *     w->units.kinds[1] = unit3_config_default(UNIT3_HOVER);
 *     units3_spawn(&w->units, 0, foot, yaw, w->seed, thing_index);
 *     // each tick:
 *     const Unit3World uw = { .move = { trace_cb, w }, .tuning = &w->move, .user = w, .sees = sees_cb, .muzzle = muzzle_cb };
 *     const Unit3Target tg = { .feet = body.pos, .middle = chest, .alive = player_alive };
 *     units3_tick(&w->units, &uw, &tg, dt);
 *     for (int e = 0; e < w->units.event_count; e++) {
 *         const Unit3Event *ev = &w->units.events[e];
 *         if (ev->kind == UNIT3_EV_FIRE) spawn_bolt(w, ev->muzzle, ev->aim, ev->damage);
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/rng.h"
#include "physics/pmove3d.h"
#include "render3d/math3d.h"

/* The pool's fixed sizes (they size the arrays in a Units3). */
enum {
    UNITS3_MAX = 64,       /* units a Units3 holds (was 16 before 0.141) */
    UNITS3_KINDS = 8,      /* kinds (configs) a Units3 holds */
    UNITS3_EVENTS = 128,   /* events kept a tick (more are counted in 'dropped') */
};

/* How a kind behaves (Unit3Config.mode): see the top of this file. */
typedef enum Unit3Mode {
    UNIT3_STAND,    /* stands, turns, fires bursts */
    UNIT3_HOVER,    /* floats, keeps a distance, fires single shots */
} Unit3Mode;

/* The mind's states (Unit3.state). */
typedef enum Unit3State {
    UNIT3_IDLE,
    UNIT3_TRACK,
    UNIT3_DEAD,
} Unit3State;

/* One kind's numbers (metres, seconds, radians). The fields under STAND or
 * HOVER are read by that mode only. */
typedef struct Unit3Config {
    Unit3Mode mode;
    int   health;
    float sight_range;       /* it notices a target it sees this near */
    float lose_time;         /* seconds unseen before it gives up the hunt */
    float react_time;        /* seconds between seeing the target (or being hit from afar) and the first shot */
    float turn_rate;         /* radians a second, turning to the target (STAND: and sweeping) */
    float eye_height;        /* where it sees from: above its pos (a turret's trunnion; a drone's 0) */
    Vec3  box_centre;        /* its HIT box (units3_box), centre relative to its pos, ... */
    Vec3  box_half;          /* ... and half sizes. A HOVER unit's body is moved by a trace of this box */
    float hurt_fade;         /* Unit3.hurt_flash falls this much a second (3: a third of a second) */
    int   damage;            /* what a shot does (carried by the FIRE event) */
    float cooldown;          /* seconds after a burst (STAND) or a shot (HOVER) before the next */
    float spread;            /* how far off true a shot may go: a share of its aim's length, in each axis */
    /* STAND */
    int   burst;             /* shots in a burst */
    float burst_gap;         /* seconds between a burst's shots */
    float aim_ok;            /* it starts a burst when it is this near (radians) the way to the target */
    float scan_arc;          /* idle: radians either way of its home yaw it sweeps (0: it stands still) */
    float scan_rate;         /* ... the sweep is sin(age * scan_rate): this many radians of phase a second */
    /* HOVER */
    float speed;             /* flying, metres a second */
    float accel;             /* how fast its velocity follows the wanted one (and slows when idle), 1 / second */
    float hover_height;      /* it keeps this high over the target's feet (and at spawn over the foot given) */
    float standoff;          /* it keeps this far (flat) from the target */
    float slow_range;        /* it slows within this many metres of its spot */
    float orbit;             /* the drift across, a share of its speed */
    float knock;             /* a hit's push: metres a second for each unit of the direction */
} Unit3Config;

/* A turret's numbers (UNIT3_STAND: 90 health, sees 16 m, bursts of 3) or a
 * drone's (UNIT3_HOVER: 45 health, sees 18 m, keeps 6.5 m away). Returned by value. */
Unit3Config unit3_config_default(Unit3Mode mode);

/* One unit of the pool (Units3.items): the game reads it to draw it (pos,
 * yaw, state, burst_left, shot_age, hurt_flash, age); the tick writes it. */
typedef struct Unit3 {
    bool       active;
    int        kind;          /* 0 .. UNITS3_KINDS - 1: which config */
    Unit3State state;
    float      state_time;    /* seconds in this state (TRACK: since it last saw the target) */
    Vec3       pos, prev_pos; /* STAND: its foot; HOVER: its middle, in the air (prev_: last tick's, for smooth drawing) */
    Vec3       vel;           /* HOVER: metres a second */
    float      yaw, prev_yaw; /* the way it faces */
    float      home_yaw;      /* the way it was set facing: the middle of its idle sweep */
    int        health;        /* left; at 0 or less it is DEAD */
    float      cooldown;      /* seconds until it may fire (or start a burst) again */
    int        burst_left;    /* STAND: shots still to come in this burst */
    float      burst_clock;   /* STAND: seconds until the burst's next shot */
    float      hurt_flash;    /* 1 at a hit, fading to 0 (the drawing) */
    bool       settled;       /* HOVER, dead: it has fallen and lies still */
    float      age;           /* seconds alive: the clock its idle sweep runs on (and a drawing's hover) */
    float      shot_age;      /* seconds since its last shot (its recoil); long ago at the start */
    int        shots;         /* shots fired: which of its muzzles the next one leaves from */
    int        tag;           /* the game's own number for it (an index into its level's things, say) */
    Rng        rng;           /* its own randomness */
} Unit3;

/* What happened this tick (Unit3Event.kind). */
typedef enum Unit3EventKind {
    UNIT3_EV_SPOTTED,      /* it saw the target and begins to track it */
    UNIT3_EV_FIRE,         /* a shot: 'muzzle', 'aim' and 'damage' say where from, which way and how hard */
    UNIT3_EV_HURT,         /* it was hit (and lives) */
    UNIT3_EV_DIED,         /* a hit killed it ('damage': that hit's) */
} Unit3EventKind;

/* One event (Units3.events): see Units3 for how long it is kept. */
typedef struct Unit3Event {
    Unit3EventKind kind;
    int  unit;             /* its index in Units3.items */
    int  type;             /* its kind */
    int  damage;           /* FIRE: the shot's; HURT, DIED: the hit's amount; else 0 */
    Vec3 pos;              /* its pos */
    Vec3 muzzle;           /* FIRE: where the shot starts */
    Vec3 aim;              /* FIRE: the way it goes, length 1 */
    int  shot;             /* FIRE: which shot this is (0, 1, 2 ...: a game with several muzzles takes them in turn) */
} Unit3Event;

/* What a unit hunts: the target the game hands every tick. */
typedef struct Unit3Target {
    Vec3 feet;             /* where it stands: the units turn to it and a hovering one keeps its distance from it */
    Vec3 middle;           /* its middle: what they look at and fire at */
    bool alive;            /* false: nobody to hunt (every TRACK ends) */
} Unit3Target;

/* The game's world: the trace a hovering body moves by, the gravity its wreck
 * falls by, the line of sight and the muzzle. All callbacks only read. */
typedef struct Unit3World {
    PmoveWorld         move;     /* the trace callback (physics/pmove3d.h); NULL: hovering units do not move */
    const PmoveTuning *tuning;   /* gravity comes from it (NULL: pmove3_default_tuning) */
    void              *user;     /* handed to 'sees' and 'muzzle' */
    /* True if a unit's eye at 'eye' sees 'target' (a clear line); NULL: always. */
    bool (*sees)(void *user, Vec3 eye, Vec3 target);
    /* Where shot number 'shot' of unit 'unit' (its index in the pool) starts, as it is posed at this
     * instant: the unit has already turned this tick and its shot_age is 0, so a game that draws a
     * rig reads the real muzzle from the same state. NULL: from the eye. The shot is moved to the
     * eye if 'sees' finds a wall between the eye and the muzzle. */
    Vec3 (*muzzle)(void *user, int unit, int shot);
} Unit3World;

/* The pool, its kinds and its events: fixed arrays, plain data the caller
 * owns. Units fill free slots anywhere in items[], so a game loops over all
 * UNITS3_MAX and skips the inactive ones.
 * THE EVENT LIST works as the walkers' does (Walkers3): after a units3_tick it
 * holds the events made since the tick before, first those of units3_hurt
 * calls between the two ticks, then the tick's own; each tick drops the ones
 * the tick before left. So read the list ONCE, after each units3_tick. */
typedef struct Units3 {
    Unit3Config kinds[UNITS3_KINDS];
    Unit3       items[UNITS3_MAX];
    Unit3Event  events[UNITS3_EVENTS];   /* since the tick before (see above) */
    int         event_count;
    int         dropped;                 /* spawns or events refused (full): should stay 0 */
    int         ticked_events;           /* events[0 .. this - 1] were in the list when the last tick ended */
} Units3;

/* Empties the pool; every kind gets 'cfg' (NULL: a turret's defaults),
 * copied. A game then writes us->kinds[k] directly, one per kind. */
void units3_init(Units3 *us, const Unit3Config *cfg);

/* A unit of 'kind' (clamped to 0 .. UNITS3_KINDS - 1) at 'foot' facing 'yaw',
 * idle, its health from its kind, its randomness from 'seed' and its slot,
 * 'tag' the game's number kept with it. A HOVER unit starts its hover_height
 * above 'foot'. Takes the first free slot (a dead unit's slot is not free).
 * Its index, -1 if the pool is full. */
int units3_spawn(Units3 *us, int kind, Vec3 foot, float yaw, Uint64 seed, int tag);

/* One tick of every unit: its mind, then its body. The events of the tick
 * before go, the ones made since stay, this tick's are added (see Units3).
 * 'w' and 'target' are only read, during the call. */
void units3_tick(Units3 *us, const Unit3World *w, const Unit3Target *target, float dt);

/* A hit on unit 'i': 'amount' damage, a hovering one pushed along 'dir'
 * (length 1). An idle unit wakes and tracks (it fires after its react_time).
 * True if it killed it (once; a dead one or 'amount' <= 0 does nothing). The
 * HURT or DIED event goes into the list now and is still there after the
 * next units3_tick. A game counts its kills from the return value OR from the
 * DIED events, not both. */
bool units3_hurt(Units3 *us, int i, int amount, Vec3 dir);

/* True if unit 'u' is in the pool and not DEAD; how many of those there are. */
bool unit3_alive(const Unit3 *u);
int  units3_alive_count(const Units3 *us);

/* Unit 'i''s HIT box into '*lo' and '*hi' (out, not NULL): its config's
 * box_centre and box_half where it is, square to the world. A dead unit still
 * answers with where its wreck lies. An 'i' out of range answers an empty box
 * at the origin (both corners 0, 0, 0), as walkers3_box does. */
void units3_box(const Units3 *us, int i, Vec3 *lo, Vec3 *hi);

/* Where unit 'u' sees from (its pos raised by its kind's eye_height). */
Vec3 units3_eye(const Units3 *us, const Unit3 *u);
