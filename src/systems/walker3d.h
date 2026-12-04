/* =============================================================================
 * systems/walker3d.h: a basic ground unit that walks the nav map to a target
 *
 * A WALKER is a body moved exactly as a player is (physics/pmove3d.h: the
 * same box, steps, slopes and falls, through the game's trace callback),
 * driven by a small MIND, a state machine:
 *   IDLE    stands a while, then WANDERs;
 *   WANDER  walks to a spot near its home (on the walking map when there is
 *           one), then idles again;
 *   CHASE   on seeing the target within its sight range: follows the nav's
 *           flow field to it (systems/nav3d.h: round walls, up stairs,
 *           never through a barrier), walking straight where the map says
 *           a straight walk is safe; loses interest after a while unseen;
 *   ATTACK  in reach and seeing it: a wind-up, one blow (an event with its
 *           damage: the game applies it), a pause. A RANGED kind (fire_range
 *           above 0) attacks from that far instead, and its "blow" is a
 *           WALKER3_EV_FIRE: the muzzle and the aim, for the game to send a
 *           shot from; and it KEEPS ITS DISTANCE: one that sees the target
 *           nearer than keep_distance walks backwards, still facing it,
 *           by the walking map (a step the map does not link is not taken);
 *   HURT    a stagger when hit (by its pain chance), then CHASE;
 *   DEAD    lies where it fell (the body still falls and slides to rest).
 * Every number is in a Walker3Config (walker3_config_default), one per KIND
 * (WALKERS3_KINDS of them, a game's own: a fast one, a tough one...); a
 * game with kinds of its own moves adds them on top, reading the states.
 *
 * EVENTS OUT (spotted, swing, hit, fire, hurt, died): the list holds what happened
 * since the tick before, read once after each walkers3_tick (see Walkers3).
 * DETERMINISTIC: each walker has its own random stream (core/rng.h) seeded
 * at its spawn, so the same spawns, world and ticks give the same game.
 * Fixed pool with active flags; no drawing (render3d/props3d.h's rigs draw
 * one from its state, state_time and walk cycle), no clock. The mind
 * chases, idles and wanders. THE WALK CYCLE (Walker3.walk) turns by the
 * metres the feet's ground moved, times the kind's stride, FORWARD when the
 * body moved the way it faces and BACK when it moved the other way, so a
 * walker that steps back steps back, and a planted foot stays where it was
 * set down.
 *
 * Used by halls/ (two kinds: a shambler and a hound). The pattern: a fixed
 * pool with active flags inside the Walkers3, owned by the caller (in its
 * World, for the level's life); a config per kind with an engine default
 * (walker3_config_default); events out. The Walker3World is a small value the
 * game makes where it calls (halls/game/world.c's world_walker_world): its
 * pointers are only used during that call. A dead walker keeps its slot
 * (active, state DEAD) so its body can be drawn; walker3_alive tells them
 * apart.
 *
 * Example (from halls/game/world.c and halls/game/combat.c):
 *     walkers3_init(&w->walkers, NULL);
 *     w->walkers.kinds[1].speed = tune.walker_speed[1];   // a kind of the game's own
 *     walkers3_spawn(&w->walkers, kind, feet, yaw, w->seed ^ (Uint64)t->seed, &w->move);
 *     // each tick:
 *     const Walker3World ww = world_walker_world(w);   // the trace, tuning, map, sight
 *     walkers3_tick(&w->walkers, &ww, w->player.body.pos, w->player.alive, dt);
 *     walkers3_separate(&w->walkers, &ww, w->player.alive ? &w->player.body : NULL);
 *     for (int e = 0; e < w->walkers.event_count; e++) {
 *         const Walker3Event *ev = &w->walkers.events[e];
 *         if (ev->kind == WALKER3_EV_HIT) combat_hurt_player(w, ev->damage, ev->pos);
 *         if (ev->kind == WALKER3_EV_FIRE) shot_spawn(w, ev->muzzle, ev->aim, ev->damage);   // a ranged kind's attack
 *     }
 *     // (halls/ reads the list through a table instead: systems/events3d.h, events3_walkers)
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/rng.h"
#include "physics/pmove3d.h"
#include "render3d/math3d.h"
#include "systems/nav3d.h"

/* The pool's fixed sizes (they size the arrays in a Walkers3). */
enum {
    WALKERS3_MAX = 32,       /* walkers a Walkers3 holds */
    WALKERS3_KINDS = 8,      /* kinds (configs) a Walkers3 holds */
    WALKERS3_EVENTS = 64,    /* events kept a tick (more are counted in 'dropped') */
};

/* The mind's states (Walker3.state; see the list above). */
typedef enum Walker3State {
    WALKER3_IDLE,
    WALKER3_WANDER,
    WALKER3_CHASE,
    WALKER3_ATTACK,
    WALKER3_HURT,
    WALKER3_DEAD,
} Walker3State;

/* One kind's numbers (metres, seconds, radians). */
typedef struct Walker3Config {
    int   health;
    float speed;             /* chasing, metres a second */
    float wander_speed;      /* wandering */
    float turn_rate;         /* radians a second */
    float sight_range;       /* it notices a target it sees this near */
    float lose_time;         /* seconds unseen before a chase is given up */
    float reach;             /* a blow reaches this far (flat) ... */
    float reach_height;      /* ... and this far up or down */
    float fire_range;        /* RANGED: above 0, it attacks from this far (flat and up or down) instead, and its blow
                              * is a WALKER3_EV_FIRE, not a HIT; 0: a blow from 'reach' */
    float keep_distance;     /* above 0: seeing the target nearer than this (flat), it walks backwards, facing it (while
                              * it chases; not in an attack or a stagger) */
    float retreat_speed;     /* ... at this many metres a second */
    float muzzle_ahead;      /* a shot's muzzle (WALKER3_EV_FIRE) is its eye this far along its facing, metres */
    int   damage;
    float windup, recover;   /* seconds to the blow, and after it */
    float cooldown;          /* seconds from one attack's start to the next */
    float hurt_time;         /* a stagger's length */
    float pain_chance;       /* 0..1: how often a hit staggers it */
    float idle_time;         /* seconds it idles (0.5 .. 1.5 times this) */
    float wander_time;       /* the most seconds a wander takes */
    float wander_radius;     /* metres round its home it wanders */
    float repath;            /* seconds between asking the map for the way again */
    float eye_height;        /* its eyes above its feet */
    float stride;            /* walk-cycle radians a metre walked (the drawing's legs) */
    float knockback;         /* metres a second of push a point of damage gives */
    float box_half_x, box_half_z;   /* its HIT BOX (walkers3_box), in its own frame: half its width (to its right) and half
                                     * its length (along its facing), metres; each 0: a standing body's (the bodies'
                                     * tuning). The box turns with the walker. The body that walks and is pushed stays
                                     * the tuning's */
    float box_offset_x, box_offset_z;   /* ... its middle, metres to the walker's right and along its facing, from its feet */
    float box_height;        /* ... and its height from its feet; 0: a standing body's. A low crawler: 0.6 */
} Walker3Config;

/* The engine's numbers (a slow walker): melee only, 60 health, 2.6 m/s chasing,
 * sees 24 m, a 1.5 m reach for 10 damage. Returned by value. */
Walker3Config walker3_config_default(void);

/* One walker of the pool (Walkers3.items): the game reads it to draw it
 * (body, state, state_time, walk, hurt_flash); the tick writes it. */
typedef struct Walker3 {
    bool         active;
    int          kind;          /* 0 .. WALKERS3_KINDS - 1: which config */
    Walker3State state;
    float        state_time;    /* seconds in this state */
    PmoveBody    body;          /* where it is and how it moves; body.yaw is where it faces */
    int          health;        /* left; at 0 or less it is DEAD */
    float        attack_clock;  /* seconds until it may start another attack */
    bool         struck;        /* this attack's blow was dealt */
    bool         sees;          /* it saw the target this tick */
    float        unseen;        /* seconds since it last saw the target */
    int          node, goal;    /* its nav node, and the node it finds its way to (-1 none) */
    float        path_clock;    /* seconds until it asks the map for the way again */
    Vec3         aim;           /* where it walks now (feet) */
    Vec3         home;          /* the middle of its wander */
    Vec3         wander_to;     /* the spot a WANDER walks to */
    float        walk, prev_walk;   /* the walk cycle, radians: turns back while the body goes backwards (see above) */
    float        hurt_flash;    /* 0..1 after a hit, fading */
    Rng          rng;           /* its own randomness */
} Walker3;

/* What happened this tick (Walker3Event.kind). */
typedef enum Walker3EventKind {
    WALKER3_EV_SPOTTED,      /* it saw the target and gives chase */
    WALKER3_EV_SWING,        /* an attack started */
    WALKER3_EV_HIT,          /* the blow landed: 'damage' to the target */
    WALKER3_EV_FIRE,         /* a ranged kind fired: from 'muzzle' along 'aim', 'damage' for the game's shot */
    WALKER3_EV_HURT,         /* it was hit (and lives) */
    WALKER3_EV_DIED,         /* a hit killed it ('damage': that hit's) */
} Walker3EventKind;

/* One event (Walkers3.events): see Walkers3 for how long it is kept. */
typedef struct Walker3Event {
    Walker3EventKind kind;
    int  walker;             /* its index in Walkers3.items */
    int  type;               /* its kind */
    int  damage;             /* HIT, FIRE: to the target; HURT, DIED: the hit's amount; else 0 */
    Vec3 pos;                /* its feet */
    Vec3 muzzle;             /* FIRE: where the shot leaves (its eye, Walker3Config.muzzle_ahead along its facing); else 0 */
    Vec3 aim;                /* FIRE: the unit direction from the muzzle to the target's chest; else 0 */
} Walker3Event;

/* The game's world: the trace the bodies move by, their numbers, the map,
 * and the line of sight. */
typedef struct Walker3World {
    PmoveWorld         move;     /* the trace callback (physics/pmove3d.h) */
    const PmoveTuning *tuning;   /* the bodies' numbers (NULL: pmove3_default_tuning) */
    Nav3d             *nav;      /* the walking map (NULL or unbuilt: they walk straight) */
    void              *user;     /* handed to 'sees' */
    /* True if a walker's eye sees 'target' (a clear line); NULL: always. */
    bool (*sees)(void *user, Vec3 eye, Vec3 target);
} Walker3World;

/* The pool, its kinds and its events: fixed arrays, plain data the caller
 * owns (in its World). There is no count: walkers fill free slots anywhere
 * in items[], so a game loops over all WALKERS3_MAX and skips the inactive
 * ones.
 * THE EVENT LIST: after a walkers3_tick it holds the events made since the
 * tick before: first those of calls between the two ticks (walkers3_hurt, in
 * the order made), then the tick's own. Each tick drops the events that were
 * in the list when the tick before ended (the game had them to read) and
 * keeps the newer ones. So a game reads the list ONCE, after each
 * walkers3_tick, and sees every event once; reading it again elsewhere (right
 * after a walkers3_hurt) would see a between-ticks event twice. */
typedef struct Walkers3 {
    Walker3Config kinds[WALKERS3_KINDS];
    Walker3       items[WALKERS3_MAX];
    Walker3Event  events[WALKERS3_EVENTS];   /* since the tick before (see above) */
    int           event_count;
    int           dropped;                 /* spawns or events refused (full): should stay 0 */
    int           ticked_events;           /* events[0 .. this - 1] were in the list when the last tick ended */
} Walkers3;

/* Empties the pool; every kind gets 'cfg' (NULL: the defaults), copied. A
 * game with kinds of its own then writes ws->kinds[k] directly. */
void walkers3_init(Walkers3 *ws, const Walker3Config *cfg);

/* A walker of 'kind' (clamped to 0 .. WALKERS3_KINDS - 1) standing at 'feet'
 * facing 'yaw', idle, its home there, its randomness from 'seed', its health
 * from its kind; 't' is the bodies' tuning (NULL: pmove3_default_tuning),
 * read during the call only. Takes the first free slot (a dead walker's
 * slot is not free). Its index, -1 if the pool is full. */
int walkers3_spawn(Walkers3 *ws, int kind, Vec3 feet, float yaw, Uint64 seed, const PmoveTuning *t);

/* One tick of every walker: its mind, then its body. 'target' is the
 * target's feet; 'target_alive' false: no one to hunt. The events of the
 * tick before go, the ones made since stay, this tick's are added (see
 * Walkers3). 'w' is only used during the call (its nav, not const,
 * has its flow fields extended: systems/nav3d.h); with no trace in it the
 * bodies do not move. */
void walkers3_tick(Walkers3 *ws, const Walker3World *w, Vec3 target, bool target_alive, float dt);

/* A hit on walker 'i': 'amount' damage, a push along 'dir' (flat, length 1).
 * True if it killed it (once; a dead one or 'amount' <= 0 does nothing). A
 * hit makes it chase (or stagger, by its pain chance). The HURT or DIED
 * event goes into the list now and is still there after the next
 * walkers3_tick, so a game that reads the list after each tick sees it. A
 * game counts its kills from the return value OR from the DIED events, not
 * both. */
bool walkers3_hurt(Walkers3 *ws, int i, int amount, Vec3 dir);

/* Pushes overlapping living walkers (and 'other', a body such as the player;
 * may be NULL; moved too) apart, sideways, never into a wall (w->move.trace;
 * nothing is done without one). Call after walkers3_tick. */
void walkers3_separate(Walkers3 *ws, const Walker3World *w, PmoveBody *other);

/* True if walker 'm' is in the pool and not DEAD; how many of those there are. */
bool walker3_alive(const Walker3 *m);
int  walkers3_alive_count(const Walkers3 *ws);
/* Walker 'i''s HIT box into '*lo' and '*hi' (out, not NULL): standing on
 * its feet, the size its kind's config gives (box_half_x, box_half_z,
 * box_height, its middle box_offset_x, box_offset_z), or a standing body's
 * from the bodies' tuning in 'w' where those are 0. The config's box is in
 * the walker's own frame and TURNS with its yaw: the answer is the
 * axis-aligned box round the turned one. So a shot passes over a low kind
 * and strikes a long one where it is drawn (a machine rig's box:
 * render3d/mech3d.h, mech3_walker_box and the others).
 * A dead or inactive walker still answers with where
 * its body lies. An 'i' out of range (below 0, WALKERS3_MAX or more) answers
 * an empty box at the origin (both corners 0, 0, 0), as hazards3_box does. */
void walkers3_box(const Walkers3 *ws, const Walker3World *w, int i, Vec3 *lo, Vec3 *hi);
