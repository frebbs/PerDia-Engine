/* =============================================================================
 * systems/walker3d.h: a basic ground unit that walks the nav map to a target
 *
 * A WALKER is a body moved exactly as a player is (physics/pmove3d.h: the
 * same box, steps, slopes and falls, through the game's trace callback),
 * driven by a small MIND, a state machine:
 *   IDLE    stands a while, then WANDERs;
 *   WANDER  walks a while near its home, then idles again. On the walking
 *           map it walks the map's LINKS, node by node, keeping a heading,
 *           keeping a wall it meets on its right, and turning where a wall
 *           or the edge of its wander radius stops it: round corners, along
 *           corridors and through doorways, with no search of the map (a
 *           crowd of wanderers costs the map's search nothing). Off a map:
 *           straight to a spot near home;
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
 *           a ranged kind with a claw_reach closes and claws a target that near
 *           (a HIT, no stepping back), and fires beyond it;
 *   HURT    a stagger when hit (by its pain chance), then CHASE;
 *   DEAD    lies where it fell (the body still falls and slides to rest);
 *   LEAP    a POUNCE, for a kind with a leap (leap_max above 0; the
 *           engine's own: none). Chasing, on the ground, seeing the target
 *           between leap_min and leap_max away (flat), its leap's clock run
 *           out: it CROUCHES (Walker3.leap_phase) leap_crouch seconds, facing
 *           the target, then SPRINGS in an arc whose top is leap_height over
 *           its start, aimed at the target's feet. In the AIR it is a body
 *           like any other (pmove3: gravity, and the slide along what it
 *           meets), so a leap stops at a wall. Within leap_reach of the
 *           target, in the air or as it lands, and seeing it, it BITES once
 *           (WALKER3_EV_BITE, with its damage). Landed, it RECOVERS
 *           leap_recover seconds, then CHASEs; it may leap again after
 *           leap_cooldown seconds, varied by leap_jitter from its own stream.
 * HELD: a walker the game holds (walkers3_hold: one in a vent that has not
 * burst) stays in the pool, but the tick, the separation and the targets
 * (systems/targets3d.h) pass it by; walkers3_wake sends it hunting.
 * ITS BODY: each kind moves, collides and is pushed apart with a body of its
 * own size (body_half_width, body_height; 0: the bodies' tuning's), so a
 * small kind slips through a gap a big one stops at. A kind may walk a MAP
 * of its own (Walker3World.kind_nav), built for its body: on the shared map,
 * built for the biggest body, a small one walks safely but never finds a
 * way only it fits through.
 * IN A BLOCK WORLD (physics/block3d.h): a Walker3World with 'paths' and
 * 'blocks' (systems/blockpath3d.h) walks every walker by paths searched
 * through the grid, a little each tick and mended when blocks change,
 * instead of by a map: a CHASE to the cell under the target, a WANDER to a
 * floor near its spot (systems/walker3d_blocks.c). A walker climbs the
 * whole blocks its body's step_height walks up (none at the engine's
 * 0.55 m) and is planned as one cell wide (a body wider than a cell stops
 * at a gap one cell wide); a retreat there takes the straight way back.
 * Every number is in a Walker3Config (walker3_config_default), one per KIND
 * (WALKERS3_KINDS of them, a game's own: a fast one, a tough one...); a
 * game with kinds of its own moves adds them on top, reading the states.
 *
 * EVENTS OUT (spotted, swing, hit, fire, hurt, died): the list holds what happened
 * since the tick before, read once after each walkers3_tick (see Walkers3).
 * WHY: every change of a mind's state is noted with its reason and numbers
 * (core/why.h, walker3_mind_rule: "walker 7 mind: WALKER3_CHASE because
 * SAW_TARGET (distance 12.4, sight_range 24)"), and so is a way the map
 * cannot give (walker3_path_rule); observed only, and kept only while a log
 * is attached.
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
#include "core/why.h"
#include "physics/pmove3d.h"
#include "render3d/math3d.h"
#include "systems/blockpath3d.h"
#include "systems/nav3d.h"

/* The pool's fixed sizes (they size the arrays in a Walkers3). */
enum {
    WALKERS3_MAX = 256,      /* walkers a Walkers3 holds (a large level's; was 32 before 0.141) */
    WALKERS3_KINDS = 8,      /* kinds (configs) a Walkers3 holds */
    WALKERS3_EVENTS = 512,   /* events kept a tick (more are counted in 'dropped') */
    WALKERS3_FLOODS = 1,     /* walkers a tick that may look for the nearest place they can reach (a flood of the map) */
};

/* The mind's states (Walker3.state; see the list above). */
typedef enum Walker3State {
    WALKER3_IDLE,
    WALKER3_WANDER,
    WALKER3_CHASE,
    WALKER3_ATTACK,
    WALKER3_HURT,
    WALKER3_DEAD,
    WALKER3_LEAP,     /* a pounce: Walker3.leap_phase says which part */
} Walker3State;

/* The parts of a pounce (Walker3.leap_phase, while the state is WALKER3_LEAP). */
typedef enum Walker3LeapPhase {
    WALKER3_LEAP_CROUCH,   /* about to spring, facing the target: the target's warning */
    WALKER3_LEAP_AIR,      /* in the air */
    WALKER3_LEAP_LAND,     /* landed: crouched a moment before it runs again */
} Walker3LeapPhase;

/* One kind's numbers (metres, seconds, radians). */
typedef struct Walker3Config {
    int   health;
    float speed;             /* chasing, metres a second */
    float wander_speed;      /* wandering. A pace (this or speed) under the slowest the body's friction lets it
                              * keep, stop_speed * friction / ground_accelerate (1.24 m/s with pmove3_default_tuning),
                              * is raised to 1.25 times that (1.55 m/s): below it a body only creeps. Paces at or
                              * above it are kept */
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
    float claw_reach;        /* RANGED kind with a claw (fire_range above 0): 0 none (the kind only fires, as ever). Above 0:
                              * a target within this far (flat, and reach_height up or down) it CLOSES on and strikes with a
                              * WALKER3_EV_HIT of claw_damage instead of firing, and it does not step back (keep_distance)
                              * while it is there; beyond it fires as before. Both attacks share one attack_clock. It
                              * leaves claw mode only past 1.2 times this, so it does not flicker at the edge. Ignored
                              * by a kind without fire_range (its 'reach' is its claw) */
    int   claw_damage;       /* ... the claw's damage (0: 'damage') */
    float muzzle_ahead;      /* a shot's muzzle (WALKER3_EV_FIRE) is its eye this far along its facing, metres */
    int   damage;
    float windup, recover;   /* seconds to the blow, and after it */
    float cooldown;          /* seconds from one attack's start to the next */
    float hurt_time;         /* a stagger's length */
    float pain_chance;       /* 0..1: how often a hit staggers it */
    float idle_time;         /* seconds it idles (0.5 .. 1.5 times this) */
    float wander_time;       /* the most seconds a wander takes */
    float wander_radius;     /* metres round its home it wanders (as the crow flies; on a map the walk there may turn
                              * corners), and the longest one wander's walk is */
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
    float body_half_width;   /* its BODY: the box it walks, collides and is pushed apart with, half its width and depth,
                              * metres (0: the bodies' tuning's, PmoveTuning.half_width). Its hit box's sizes left 0
                              * are this body's too */
    float body_height;       /* ... and its height (0: the tuning's standing height). Its crouch and its eye are kept
                              * inside it */
    /* THE LEAP (a pounce; see the state list above). leap_max 0: the kind never leaps. */
    float leap_min, leap_max;   /* it leaps at a target it sees this far away (flat), metres, no nearer, no farther */
    float leap_rise;         /* ... standing at most this far above its feet, metres */
    float leap_crouch;       /* seconds it crouches before it springs */
    float leap_height;       /* the arc's top above its start, metres */
    float leap_speed;        /* the most flat speed of the spring, metres a second (0: no cap) */
    float leap_time;         /* seconds in the air at most before it counts as landed (0: until it lands) */
    float leap_reach;        /* it bites a target this near (flat), metres ... */
    float leap_below, leap_above;   /* ... its feet at most this far below and above the target's */
    int   leap_damage;       /* the bite's damage (WALKER3_EV_BITE) */
    float leap_recover;      /* seconds it stays crouched after landing */
    float leap_cooldown;     /* seconds from a landing (or a crouch that did not spring) to the next leap ... */
    float leap_jitter;       /* ... times 1 plus or minus up to this (0..1), from its own stream: a pack does not leap as one */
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
    int          node, goal;    /* its nav node, and the node of the field it reads (its goal's; a chase reads the
                                 * map's followed target and keeps here only the nearest node it can reach when the
                                 * target cannot be: -1 none) */
    float        path_clock;    /* seconds until it asks the map for the way again */
    Vec3         aim;           /* where it walks now (feet) */
    Vec3         home;          /* the middle of its wander */
    Vec3         wander_to;     /* the spot a WANDER walks to now (on a map: the node its walk has come to) */
    int          wander_node;   /* on a map: the node a WANDER's walk over the links has come to (-1 none) ... */
    int          wander_next;   /* ... the next node of the walk, chosen but not yet taken (-1 none) ... */
    int          wander_dir;    /* ... the walk's heading, a direction 0..7 (systems/nav3d.h; kept from one wander
                                 * to the next, so a walker goes on the way it went; turned back when held up) ... */
    float        wander_left;   /* ... and the metres of walk still to be laid */
    Vec3         headway_at;    /* where a WANDER last made headway (it gives up after a second without) ... */
    float        no_headway;    /* ... and the seconds since */
    float        walk, prev_walk;   /* the walk cycle, radians: turns back while the body goes backwards (see above) */
    float        hurt_flash;    /* 0..1 after a hit, fading */
    bool         held;          /* held by the game (walkers3_hold): the tick, the separation and the targets pass it by */
    bool         clawing;       /* a ranged kind with a claw_reach is in claw mode (the target within it, with hysteresis) */
    int          leap_phase;    /* WALKER3_LEAP: a Walker3LeapPhase */
    float        leap_clock;    /* seconds until it may leap again */
    bool         path_owned;    /* in a block world: it has taken its path slot (the path a walker before it left is gone) */
    int          path_at;       /* ... the cell of its block path it stands on (0: the path's start) ... */
    Uint32       path_serial;   /* ... and the answer it walks (BlockPath3.serial): a new one is walked from its start */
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
    WALKER3_EV_CROUCH,       /* it crouched to leap (the target's warning) */
    WALKER3_EV_LEAP,         /* it sprang */
    WALKER3_EV_BITE,         /* the leap's bite landed: 'damage' to the target (as a HIT: a game hurts the target on both) */
    WALKER3_EV_LAND,         /* the leap came down */
} Walker3EventKind;

/* One event (Walkers3.events): see Walkers3 for how long it is kept. */
typedef struct Walker3Event {
    Walker3EventKind kind;
    int  walker;             /* its index in Walkers3.items */
    int  type;               /* its kind */
    int  damage;             /* HIT, BITE, FIRE: to the target; HURT, DIED: the hit's amount; else 0 */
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
    Nav3d             *kind_nav[WALKERS3_KINDS];   /* a kind's own map, built for its body (NULL: 'nav'). Each map
                                                    * has a followed target of its own (nav3d_follow) */
    void              *user;     /* handed to 'sees' */
    /* A BLOCK WORLD (systems/blockpath3d.h): with both set, a chase and a
     * wander walk by paths searched through the grid (walker i by path slot
     * i), the maps ('nav', 'kind_nav') are not read, and walkers3_tick
     * runs blockpath3_step first. NULL: none. The frame is the grid, its
     * kinds and the cell the bodies' floats are measured from. */
    BlockPaths3       *paths;
    const Block3Frame *blocks;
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
    int           floods_left;             /* this tick's: how many more walkers may flood the map (WALKERS3_FLOODS) */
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
 * bodies do not move. Each walker moves as its kind's body; a held one
 * (walkers3_hold) is passed by. */
void walkers3_tick(Walkers3 *ws, const Walker3World *w, Vec3 target, bool target_alive, float dt);

/* A hit on walker 'i': 'amount' damage, a push along 'dir' (flat, length 1).
 * True if it killed it (once; a dead one or 'amount' <= 0 does nothing). A
 * hit makes it chase (or stagger, by its pain chance), but a blow being
 * dealt (ATTACK) or a leap in the air goes on. The HURT or DIED
 * event goes into the list now and is still there after the next
 * walkers3_tick, so a game that reads the list after each tick sees it. A
 * game counts its kills from the return value OR from the DIED events, not
 * both. */
bool walkers3_hurt(Walkers3 *ws, int i, int amount, Vec3 dir);

/* Holds walker 'i' out of the game ('held' true) or lets it back in. A held
 * walker stays in the pool as it is (its state, its body where it stands:
 * the game may move it itself), but walkers3_tick does not think for it or
 * move it (it only sets its prev_ values to its present ones, so it is drawn
 * standing still), walkers3_separate neither pushes it nor pushes with it,
 * and a target list (systems/targets3d.h) does not see it. walkers3_hurt
 * still hurts it. Let go, it goes on from the state it was held in. An 'i'
 * out of range or not active does nothing. */
void walkers3_hold(Walkers3 *ws, int i, bool held);

/* Sends living walker 'i' hunting now, as if it had just seen the target:
 * it is let go (no longer held) and CHASEs, with its search asked afresh;
 * a staggering one (HURT) goes on staggering, then chases. It chases for
 * its lose_time before it gives up unseen. No event is made (the game knows
 * why it woke it). A dead one, or an 'i' out of range, does nothing. */
void walkers3_wake(Walkers3 *ws, int i);

/* Every place the pool keeps moved by -'by': each walker's body (pos and
 * prev_pos, as pmove3_shift), aim, home, wander_to and headway_at, and the
 * events still in the list (their feet, a FIRE's muzzle). What a game does
 * when its floats' zero moves by 'by', a floating origin's rebase
 * (physics/block3d_origin.h). A block world's paths (systems/blockpath3d.h)
 * are whole cells and need nothing. Inactive walkers are left as they are. */
void walkers3_shift(Walkers3 *ws, Vec3 by);

/* Pushes overlapping living walkers (and 'other', a body such as the player;
 * may be NULL; moved too) apart, sideways, never into a wall (w->move.trace;
 * nothing is done without one). Each walker is its kind's body (body_half_width,
 * body_height), 'other' the bodies' tuning's. A held walker is passed by.
 * Call after walkers3_tick. */
void walkers3_separate(Walkers3 *ws, const Walker3World *w, PmoveBody *other);

/* True if walker 'm' is in the pool and not DEAD; how many of those there are. */
bool walker3_alive(const Walker3 *m);
int  walkers3_alive_count(const Walkers3 *ws);
/* Walker 'i''s HIT box into '*lo' and '*hi' (out, not NULL): standing on
 * its feet, the size its kind's config gives (box_half_x, box_half_z,
 * box_height, its middle box_offset_x, box_offset_z), or its kind's standing
 * body's (body_half_width, body_height, else the bodies' tuning in 'w')
 * where those are 0. The config's box is in
 * the walker's own frame and TURNS with its yaw: the answer is the
 * axis-aligned box round the turned one. So a shot passes over a low kind
 * and strikes a long one where it is drawn (a machine rig's box:
 * render3d/mech3d.h, mech3_walker_box and the others).
 * A dead or inactive walker still answers with where
 * its body lies. An 'i' out of range (below 0, WALKERS3_MAX or more) answers
 * an empty box at the origin (both corners 0, 0, 0), as hazards3_box does. */
void walkers3_box(const Walkers3 *ws, const Walker3World *w, int i, Vec3 *lo, Vec3 *hi);
/* A SPHERE round every hit box walkers3_box gives a walker of 'kind' (clamped
 * to 0 .. WALKERS3_KINDS - 1), at any yaw: its middle '*rise' metres above
 * the feet, its radius '*radius' (both out, not NULL). For a cheap first
 * test before the box (systems/targets3d.h, targets3_on_line): a line that
 * misses the sphere misses the box. */
void walkers3_bound(const Walkers3 *ws, const Walker3World *w, int kind, float *rise, float *radius);

/* ---- Why (core/why.h) ------------------------------------------------------------ */

/* Why a walker's mind changed state: the reasons of walker3_mind_rule, whose
 * choices are the Walker3States and whose 'who' is the walker's slot. The
 * numbers each note carries are named after the reason. */
typedef enum Walker3Why {
    WALKER3_WHY_SAW_TARGET,    /* calm, it saw the target: CHASE (distance, sight_range) */
    WALKER3_WHY_TARGET_GONE,   /* the target is no more (dead, or none): IDLE */
    WALKER3_WHY_LOST_TARGET,   /* unseen for its lose_time: IDLE (unseen, lose_time) */
    WALKER3_WHY_IN_REACH,      /* seeing it in reach, its attack ready: ATTACK (distance, reach) */
    WALKER3_WHY_IDLED,         /* its idle time is over: WANDER (seconds, idle_time) */
    WALKER3_WHY_ARRIVED,       /* its wander's walk came to its end: IDLE (seconds, wander_time) */
    WALKER3_WHY_WANDERED,      /* its wander time is over: IDLE (seconds, wander_time) */
    WALKER3_WHY_NO_HEADWAY,    /* held up (a body in its way): IDLE, its next wander turned back (seconds, the most) */
    WALKER3_WHY_BLOW_DONE,     /* its attack's wind-up and recovery are over: CHASE (seconds) */
    WALKER3_WHY_STAGGER_DONE,  /* its stagger is over: CHASE (seconds) */
    WALKER3_WHY_HIT,           /* hit, and alive: HURT or, by its pain chance, CHASE (damage, health, pain_chance) */
    WALKER3_WHY_KILLED,        /* a hit took its last health: DEAD (damage, health) */
    WALKER3_WHY_WOKEN,         /* the game woke it (walkers3_wake): CHASE */
    WALKER3_WHY_LEAP_BAND,     /* chasing, it saw the target within its leap's band: LEAP (distance, leap_min, leap_max) */
    WALKER3_WHY_NO_SPRING,     /* crouched to leap, but the target hid or no arc reaches it: CHASE */
    WALKER3_WHY_LANDED,        /* its leap's recovery is over: CHASE */
    WALKER3_WHY_COUNT
} Walker3Why;

/* What a walker does when the map has no way to its goal: the choices of
 * walker3_path_rule (a note is made only then: a way that exists is
 * walked without one). */
typedef enum Walker3PathChoice {
    WALKER3_PATH_NEAREST,   /* it walks to the node nearest the goal that it can reach */
    WALKER3_PATH_STAND,     /* it stands where it is */
    WALKER3_PATH_WAIT,      /* it stands this tick and asks again */
    WALKER3_PATH_CHOICES
} Walker3PathChoice;

/* ... and why (the numbers: its node, the goal's node, the node it walks to). */
typedef enum Walker3PathWhy {
    WALKER3_PATH_NO_WAY,     /* the map links no way to the goal's node (systems/nav3d.h, nav3d_why_unreached says where it stops) */
    WALKER3_PATH_AS_NEAR,    /* no way, and no reachable node is nearer the goal than its own */
    WALKER3_PATH_NO_FLOOD,   /* no way, and this tick's floods of the map (WALKERS3_FLOODS) are spent */
    WALKER3_PATH_REASONS
} Walker3PathWhy;

/* The two rules the walkers note under (systems/walker3d_why.c). */
extern const WhyRule walker3_mind_rule;
extern const WhyRule walker3_path_rule;
