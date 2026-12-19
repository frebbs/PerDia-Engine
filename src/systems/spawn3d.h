/* =============================================================================
 * systems/spawn3d.h: a spawner: things that come and go round the players
 * by rules (where, when, how many, how often)
 *
 * A SPAWNER holds a few RULES a game gives as data (a Spawn3Rule each:
 * designated initialisers in a const table of the game's, with its tuned
 * numbers in them) and a pool of the things they made. Once a fixed tick
 * (spawn3_tick) it makes a FIXED number of ATTEMPTS at most, and checks every
 * thing it made for despawning. It makes NO thing itself: a rule names a
 * KIND of the game's, and the game's 'make' callback turns it into a walker,
 * a herd animal, a moth, whatever the game has, and hands back its own id.
 *
 * A RULE SAYS:
 *   WHEN   hours of the clock (hour_from .. hour_to, wrapping past midnight
 *          when from > to: 20 .. 6 is the night) and a range of daylight
 *          (systems/daylight.h: 0 night .. 1 noon). Outside them the rule
 *          WAITS and makes no attempt.
 *   WHERE  a band round a player ('near' .. 'far' metres), on ground the
 *          game's 'stand' callback accepts (it moves the point onto the
 *          ground: a block world's column top, a nav map's floor), in a
 *          LIGHT range (the light at the spot: the larger of the block light
 *          and the sky light times the daylight, both from the game's
 *          'light' callback: see "For a light grid" below), in a ZONE (the
 *          game's tag for a biome or an area; -1: any), and, when 'hidden',
 *          where no player sees.
 *   HOW MANY  'cap' alive at once for the rule; at most 'area_cap' of it
 *          within 'area_radius' of a new spot; a GROUP of group_min ..
 *          group_max spawned together within 'group_radius'; and the
 *          spawner's 'total_cap' over all rules. Caps are SHARED by all the
 *          players: two players do not make twice as many.
 *   HOW OFTEN 'rate' attempts a second round each player.
 *   GOING  despawned when farther than 'despawn_far' from EVERY player for
 *          'despawn_after' seconds; when the sky light at its place reaches
 *          'burn_light' (things that burn in daylight; a roof shields
 *          them); and, with 'recycle', the oldest of a full rule that is no
 *          nearer than 'near' to any player makes room for a new one.
 *
 * NOT IN VIEW, WITHOUT THE RENDERER. Each player gives an eye and the way
 * it looks; a spot is SEEN when it lies within the view's cone (the cosine
 * cfg.view_cos either side of the look) and nearer than cfg.view_range, and
 * the game's 'sees' callback (when given) says the line is clear. Without
 * 'sees' the cone alone decides, so a spot behind a wall but in the cone is
 * refused: it errs towards refusing, never towards a thing appearing in
 * front of a player.
 *
 * THE COST IS FIXED. Attempts a tick are at most cfg.attempts_per_tick
 * (within SPAWN3_ATTEMPTS_MAX), shared by every rule and player; which
 * rule goes first turns round with the tick, so a busy rule cannot starve
 * the others, and which player goes first turns round in the same way.
 * One attempt calls 'stand', 'light' and 'zone' once, 'sees' once per
 * player in whose cone it lies, and reads the pool once (the area
 * cap); a group's members call 'stand' and 'light' again. The despawn check
 * calls 'where' once per thing, and 'light' once per thing of a burning
 * rule while there is daylight. Measured on the Ryzen 9 9950X (built -O2;
 * the case of tests/test_spawn3d.c's test_cost): 23 microseconds a tick at
 * the limits (512 things, 8 players, 64 attempts, recycling, a burning rule
 * asked every tick), 0.5 microseconds for 60 things round 2 players.
 *
 * REPEATS. Every random number is a HASH of the spawner's seed, its own tick
 * count, the rule and the attempt (core/hash.h): no generator whose state a
 * save could miss, and nothing read from a clock. The positions are made
 * with additions, multiplications and square roots only (IEEE 754 gives
 * those the same answer on every machine), so the same seed and the same
 * answers from the game give the same spawns everywhere; another seed,
 * other ones.
 *
 * WHY. Every attempt's outcome, every wait and every despawn is noted
 * (core/why.h: rule "spawn", who = the rule's number), counted by reason
 * (Spawn3.refused) and kept in a short ring (Spawn3.recent) a readout can
 * show: "why is nothing spawning here?" has an answer in the World itself.
 *
 * FOR A LIGHT GRID. 'light' answers two numbers 0..1 for a point: how open
 * it is to the SKY (1 under the open sky, 0 deep in a cave) and the BLOCK
 * light there (lamps, torches, lava). The spawner multiplies the sky's by
 * the daylight itself, so a grid's light answers once for any hour.
 *
 * Ownership: a Spawn3 is plain data the caller owns (in its World: about
 * 28 KB): fixed arrays, no pointers, so a copy is a save
 * (desc_spawn3, systems/describe3d.h). The callbacks (Spawn3Game) are
 * handed to each call and never kept; 'user' is the game's.
 *
 * Example (from labs/game/lab_spawner.c):
 *     spawn3_init(&s->spawn, NULL, seed);
 *     for (int i = 0; i < RULE_COUNT; i++) {
 *         const Spawn3Rule r = rule_of(i);   // spawn3_rule_default, then the rule's own numbers
 *         (void)spawn3_add_rule(&s->spawn, &r);
 *     }
 *     ...
 *     const Spawn3Game game = { .user = s, .stand = cb_stand, .light = cb_light, .make = cb_make, .where = cb_where,
 *                               .remove = cb_remove };
 *     spawn3_tick(&s->spawn, &game, s->players, PLAYER_COUNT, day_clock_hour(&s->clock), light.daylight, t->dt);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/why.h"
#include "render3d/math3d.h"

/* The pool's fixed sizes. */
enum {
    SPAWN3_RULES = 16,          /* rules a spawner holds */
    SPAWN3_MAX = 512,           /* things alive at once, all rules */
    SPAWN3_PLAYERS = 8,         /* players a tick looks round */
    SPAWN3_ATTEMPTS_MAX = 64,   /* attempts a tick, at most (cfg.attempts_per_tick is kept within it) */
    SPAWN3_GROUP_MAX = 8,       /* things one group may hold */
    SPAWN3_RECENT = 8,          /* notes in the ring a readout shows */
    SPAWN3_ANY_ZONE = -1,       /* a rule's 'zone' for any zone */
};

/* Why an attempt came out as it did, why a rule waited, why a thing went. */
typedef enum Spawn3Reason {
    SPAWN3_SPAWNED,        /* made (with its group) */
    SPAWN3_NOT_THE_HOUR,   /* the rule waits: outside its hours */
    SPAWN3_DAYLIGHT,       /* the rule waits: the daylight outside its range */
    SPAWN3_RULE_FULL,      /* the rule is at its cap (and does not recycle) */
    SPAWN3_ALL_FULL,       /* the spawner is at its total cap, or the pool is full */
    SPAWN3_OUT_OF_BAND,    /* the spot is not in the band round its player (also after 'stand' moved it) */
    SPAWN3_NO_GROUND,      /* the game's 'stand' said no */
    SPAWN3_TOO_NEAR,       /* nearer than 'near' to a player (another player's too) */
    SPAWN3_WRONG_ZONE,     /* the game's zone there is not the rule's */
    SPAWN3_TOO_DARK,       /* the light there below 'light_min' */
    SPAWN3_TOO_LIGHT,      /* ... above 'light_max' */
    SPAWN3_IN_VIEW,        /* a player sees it, and the rule is 'hidden' */
    SPAWN3_AREA_FULL,      /* 'area_cap' of the rule already within 'area_radius' */
    SPAWN3_REFUSED,        /* the game's 'make' said no */
    SPAWN3_GONE_FAR,       /* despawned: too far from every player for too long */
    SPAWN3_GONE_BURNED,    /* despawned: the sky light at it reached 'burn_light' */
    SPAWN3_GONE_OLDEST,    /* despawned: the oldest, making room in a full rule ('recycle') */
    SPAWN3_GONE_LOST,      /* the game's thing is no longer there ('where' said so, or spawn3_forget) */
    SPAWN3_REASON_COUNT,
} Spawn3Reason;

/* ONE RULE (a game's data: spawn3_rule_default, then what it changes). */
typedef struct Spawn3Rule {
    int   kind;                        /* the game's: what 'make' is asked for */
    int   zone;                        /* the zone it spawns in (the game's 'zone' answer); SPAWN3_ANY_ZONE: any */
    float hour_from, hour_to;          /* 0..24: the hours it spawns in, from <= hour < to (from > to: past midnight;
                                        * equal: every hour) */
    float daylight_min, daylight_max;  /* 0..1: the daylight it spawns in */
    float light_min, light_max;        /* 0..1: the light at the spot it spawns on */
    float near, far;                   /* metres from a player: the band it spawns in */
    bool  hidden;                      /* only where no player sees */
    bool  recycle;                     /* full: the oldest not near a player goes, to make room */
    int   cap;                         /* alive at once */
    int   area_cap;                    /* at most this many of it within 'area_radius' of a new spot (0: no such cap) */
    float area_radius;                 /* metres */
    int   group_min, group_max;        /* things spawned together, 1 .. SPAWN3_GROUP_MAX */
    float group_radius;                /* metres from the first that the others of a group stand */
    float rate;                        /* attempts a second round each player */
    float despawn_far;                 /* metres: farther from every player than this ... (0: never) */
    float despawn_after;               /* ... for this many seconds, and it goes */
    float burn_light;                  /* > 0: it goes when the sky light at it (sky x daylight) reaches this */
} Spawn3Rule;

/* A rule of kind 'kind' with the engine's numbers: any hour and light,
 * 16 .. 48 m from a player, hidden, a cap of 8 (no area cap), alone, one
 * attempt a second, gone after 10 s beyond 64 m, never burned. */
Spawn3Rule spawn3_rule_default(int kind);

/* The spawner's own numbers (spawn3_config_default). */
typedef struct Spawn3Config {
    int   total_cap;           /* things alive at once over all rules (1 .. SPAWN3_MAX) */
    int   attempts_per_tick;   /* attempts one tick may make, all rules and players (1 .. SPAWN3_ATTEMPTS_MAX) */
    float view_cos;            /* a player sees a spot within this cosine of its look (0.5: 60 degrees either side) */
    float view_range;          /* ... nearer than this, metres (0: at any distance) */
} Spawn3Config;

/* A total cap of 256, 16 attempts a tick, a view of 60 degrees either side
 * to 128 m. */
Spawn3Config spawn3_config_default(void);

/* A player as the spawner sees it this tick. */
typedef struct Spawn3Player {
    Vec3 eye;    /* where it is (its eye: distances and views are measured from here) */
    Vec3 look;   /* the way it looks (any length but 0) */
} Spawn3Player;

/* The light at a point, from the game (see "For a light grid"). */
typedef struct Spawn3Light {
    float sky;     /* 0..1: how open to the sky (times the daylight by the spawner) */
    float block;   /* 0..1: light from lamps and blocks */
} Spawn3Light;

/* THE GAME'S SIDE, handed to each call (never kept). 'user' is handed back
 * to each callback. The callbacks may read anything of the game's; 'make'
 * and 'remove' change the game's World (they add and remove its things);
 * none of them may call the spawner. */
typedef struct Spawn3Game {
    void *user;
    /* Can a thing of 'kind' stand at or near 'at'? Writes the spot it stands
     * on (the ground under or over 'at'). Required. */
    bool (*stand)(void *user, int kind, Vec3 at, Vec3 *spot);
    /* The light at 'at'. NULL: open sky, no block light. */
    Spawn3Light (*light)(void *user, Vec3 at);
    /* The zone (biome, area) 'at' is in. NULL: zone 0 everywhere. */
    int (*zone)(void *user, Vec3 at);
    /* Can 'player' see 'at' (no wall between)? Asked only for spots in its
     * view's cone. NULL: the cone alone decides. */
    bool (*sees)(void *user, int player, Vec3 at);
    /* Makes a thing of 'kind' for rule 'rule' at 'at', in the spawner's slot
     * 'slot', with a 'random' number of its own (a hash: its look, its
     * mood); returns the game's id for it (0 or more), or below 0 to refuse.
     * Required. */
    int (*make)(void *user, int rule, int kind, Vec3 at, int slot, Uint32 random);
    /* Where the game's thing 'thing' is now; false when it is gone (killed,
     * eaten: its slot is then freed with SPAWN3_GONE_LOST). NULL: things
     * stay where they were made. */
    bool (*where)(void *user, int thing, Vec3 *at);
    /* The spawner despawns the game's thing 'thing' for 'reason' (a
     * Spawn3Reason, SPAWN3_GONE_...): the game removes it. NULL: nothing told. */
    void (*remove)(void *user, int thing, int reason);
} Spawn3Game;

/* One thing the spawner made (a slot of the pool). */
typedef struct Spawn3Thing {
    bool   active;      /* in use */
    int    rule;        /* the rule that made it */
    int    thing;       /* the game's id ('make''s answer) */
    Vec3   pos;         /* where it was last (its spot, or 'where''s answer) */
    Uint64 born;        /* the spawner's tick it was made on (the oldest goes first) */
    Uint32 far_ticks;   /* ticks it has been beyond 'despawn_far' of every player */
    float  near_sq;     /* its squared distance to the nearest player at this tick's look (0 when just made) */
} Spawn3Thing;

/* A rule's counts. */
typedef struct Spawn3Count {
    int    alive;       /* its things now */
    int    waiting;     /* a Spawn3Reason: why it made no attempt this tick (SPAWN3_SPAWNED: it was free to) */
    Uint32 attempts;    /* attempts made, ever */
    Uint32 spawned;     /* things made, ever */
    Uint32 despawned;   /* things it made that went, ever (lost ones too) */
} Spawn3Count;

/* One note of the ring a readout shows (Spawn3.recent): one outcome of one
 * rule. While it is in the ring, the same outcome of the same rule again
 * raises its repeats and moves its tick on: the ring holds the last
 * SPAWN3_RECENT DIFFERENT outcomes. */
typedef struct Spawn3Note {
    Uint64 tick;        /* the spawner's tick it was last made on */
    int    rule;
    int    reason;      /* a Spawn3Reason */
    Uint32 repeats;     /* how many times more it happened while in the ring */
    Vec3   at;          /* where (the spot tried, or the thing that went) */
} Spawn3Note;

/* THE SPAWNER: fixed arrays, plain data the caller owns (in its World). */
typedef struct Spawn3 {
    Spawn3Config cfg;
    Spawn3Rule   rules[SPAWN3_RULES];
    int          rule_count;
    Spawn3Thing  things[SPAWN3_MAX];
    int          alive;                              /* things in use, all rules */
    Spawn3Count  counts[SPAWN3_RULES];
    Uint32       outcomes[SPAWN3_REASON_COUNT];      /* attempts by outcome, waits (a rule's tick each) and despawns, ever */
    Spawn3Note   recent[SPAWN3_RECENT];              /* the newest new outcome is recent[(recent_total - 1) % SPAWN3_RECENT] */
    Uint32       recent_total;
    Uint64       seed;                               /* the World's: every random number comes from it */
    Uint64       tick;                               /* spawn3_tick's calls: the other half of the random numbers */
    int          attempts_last;                      /* attempts the last tick made */
    int          first_rule;                         /* the rule the last tick's attempts started with */
} Spawn3;

/* The rule the spawner's decisions are noted under (core/why.h): "spawn",
 * who: a rule's number; choices SPAWN, REFUSE, WAIT, DESPAWN. */
extern const WhyRule spawn3_why_rule;

/* The choices of spawn3_why_rule. */
enum { SPAWN3_CHOICE_SPAWN, SPAWN3_CHOICE_REFUSE, SPAWN3_CHOICE_WAIT, SPAWN3_CHOICE_DESPAWN };

/* A reason's name ("TOO_DARK"); "?" for a number that is none. */
const char *spawn3_reason_name(int reason);

/* Empties '*s' (every byte written) with the numbers 'cfg' (NULL: the
 * defaults; copied, kept within the limits) and the World's 'seed'. */
void spawn3_init(Spawn3 *s, const Spawn3Config *cfg, Uint64 seed);

/* Adds a rule (copied; its numbers kept within their limits: group sizes
 * 1 .. SPAWN3_GROUP_MAX, far at least near, ...). Returns its number, or
 * -1 when the spawner holds SPAWN3_RULES. */
int spawn3_add_rule(Spawn3 *s, const Spawn3Rule *rule);

/* One fixed tick of 'dt' seconds: despawns by the rules, then attempts.
 * 'players' points at 'player_count' players (at most SPAWN3_PLAYERS are
 * read; 0: nothing spawns, and everything counts as far); 'hour' is the
 * clock's (0..24), 'daylight' its daylight (0..1). Cost: at most
 * cfg.attempts_per_tick attempts and one look at each thing (the file's
 * comment). */
void spawn3_tick(Spawn3 *s, const Spawn3Game *g, const Spawn3Player *players, int player_count, double hour,
                 float daylight, float dt);

/* The game's thing in slot 'slot' is gone (killed): the slot is freed, no
 * 'remove' is called. False for a slot not in use. */
bool spawn3_forget(Spawn3 *s, int slot);

/* Despawns everything (each told to 'remove' with SPAWN3_GONE_LOST): a new
 * level, a reset. The counts and notes are kept. */
void spawn3_clear(Spawn3 *s, const Spawn3Game *g);

/* Every place the spawner keeps (its things' and its notes') moved by -'by':
 * what a game does when its floats' zero moves by 'by', a floating origin's
 * rebase (physics/block3d_origin.h). Nothing else changes. */
void spawn3_shift(Spawn3 *s, Vec3 by);

/* True when 'rule' may spawn at 'hour' and 'daylight' (its hours and its
 * daylight range). Pure. */
bool spawn3_rule_awake(const Spawn3Rule *rule, double hour, float daylight);

/* The note at 'age' of the ring (0: the newest outcome to enter it, 1:
 * the one before ...), or NULL past the oldest kept. */
const Spawn3Note *spawn3_recent(const Spawn3 *s, Uint32 age);
