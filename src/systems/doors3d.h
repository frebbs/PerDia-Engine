/* =============================================================================
 * systems/doors3d.h: doors that slide open for whoever may pass, keys by colour
 *
 * A level's DOORS are movers (physics/mover3d.h): slabs that slide out of
 * their doorway (up into the wall, sideways, down into the floor) when
 * someone who may pass comes near, stay open while anyone is about, and
 * slide shut a moment after the last one has gone. A door NEVER closes on a
 * body: a closing door that would touch one stops, and opens again.
 *
 * KEYS. A door may need a KEY: a small number 1..DOORS3_KEYS - 1 (a colour
 * of the game's: red, blue...; 0 is a plain door). A body carries the keys
 * it holds as a Keys3 set (one bit a key). A plain door opens for any body
 * that OPENS doors (DOOR3_BODY_OPENS: the player, a walker); a keyed one only
 * for a body holding its key. A body that is TOLD (DOOR3_BODY_TOLD: the
 * player) walking up to a door it cannot open makes a LOCKED_BUMP event,
 * once each visit.
 *
 * BODIES are a list of boxes the game hands each tick (Door3Body): who is
 * near, who may pass, and what a closing door must not touch (a body with
 * no flags only holds a door open: a corpse, a crate on a lift).
 *
 * EVENTS OUT. Each tick's events (Door3Event: opened, closed, locked-bump)
 * are in the Doors3's list until the next tick: the game turns them into
 * its sounds and words. Pure rules: no drawing, no clock (dt counts the
 * time), fixed arrays, deterministic (the same doors, bodies and ticks give
 * the same states). The drawing of a door is render3d/props3d.h's
 * props3_door.
 *
 * TRACES: doors3_trace clips a box's move by every door in the way, door k
 * numbered first_hit + k (physics/mover3d.h), so a game adds it to its
 * level's trace; doors3_barrier answers systems/nav3d.h's barrier question
 * (a keyed door is a wall to the walking map).
 *
 * Used by halls/ (its two doors, one keyed red). The pattern: a fixed pool
 * inside the Doors3, owned by the caller (in its World, so it lives as long as the level); a config with an engine
 * default (doors3_config_default); init, add the doors, then each tick hand
 * in the bodies and read the events. Nothing is kept from the bodies list:
 * it is read during doors3_tick only, so a local array is fine.
 *
 * Example (from halls/game/level.c and halls/game/combat.c):
 *     doors3_init(&w->doors, NULL);                       // when the level is built
 *     doors3_add(&w->doors, lo, hi, vec3(DOOR_W * 2.0f - 0.1f, 0, 0), LEVEL_RED_KEY, MAT_DOOR);   // slides sideways
 *     // each tick: the bodies near doors, on the stack
 *     Door3Body bodies[1 + WALKERS3_MAX];
 *     int n = 0;
 *     bodies[n++] = (Door3Body){ lo, hi, p->keys, DOOR3_BODY_OPENS | DOOR3_BODY_TOLD, -1 };
 *     doors3_tick(&w->doors, bodies, n, dt);
 *     for (int e = 0; e < w->doors.event_count; e++) {
 *         const Door3Event *ev = &w->doors.events[e];
 *         if (ev->kind == DOOR3_EV_LOCKED_BUMP) world_emit(w, EVT_DOOR_LOCKED, ev->key, at);
 *     }
 *     // (halls/ reads the list through a table instead: systems/events3d.h, events3_doors)
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/brush3d.h"
#include "physics/mover3d.h"
#include "render3d/math3d.h"

struct Nav3d;
struct Nav3dWorld;

/* The pool's fixed sizes (they size the arrays in a Doors3). */
enum {
    DOORS3_MAX = 128,      /* doors a Doors3 holds (a large level's; was 32 before 0.141) */
    DOORS3_KEYS = 8,       /* key numbers 0..7: 0 is a plain door, 1..7 the game's colours */
    DOORS3_EVENTS = 2 * DOORS3_MAX,   /* events kept a tick: the most a full pool can make (below) */
};
/* Why DOORS3_EVENTS cannot overflow: in one doors3_tick a door makes at most
 * TWO events. A LOCKED_BUMP at most once (it marks the door told, and is not
 * made again until every told body has walked away), and at most one of
 * OPENED, BLOCKED and CLOSED (its slab moves one way a tick, and each of the
 * three ends that move). The list is emptied at the start of each tick, so
 * 2 * DOORS3_MAX always fits ('dropped' then counts only refused doors). */
_Static_assert(DOORS3_EVENTS >= 2 * DOORS3_MAX, "a tick of a full pool of doors must fit its events");

/* A set of keys: bit k is key k. */
typedef Uint32 Keys3;

/* 'set' with key 'key' added (a pickup of a key). A key outside
 * 1..DOORS3_KEYS - 1 (0 included) leaves the set as it was. Returns the new
 * set by value: write it back (p->keys = keys3_with(p->keys, k)). */
static inline Keys3 keys3_with(Keys3 set, int key)
{
    return (key > 0 && key < DOORS3_KEYS) ? (set | (1u << key)) : set;
}

/* True if 'set' holds key 'key'. Key 0 (a plain door) is always held; a
 * key at or past DOORS3_KEYS never is. */
static inline bool keys3_has(Keys3 set, int key)
{
    return key <= 0 || (key < DOORS3_KEYS && (set & (1u << key)) != 0);
}

/* Where a door is in its cycle (Door3.state), for a game's drawing or sounds. */
typedef enum Door3State {
    DOOR3_SHUT,
    DOOR3_OPENING,
    DOOR3_OPEN,
    DOOR3_CLOSING,
} Door3State;

/* Who decides whether a door opens (Door3.held): its keys, or a link
 * (systems/links3d.h) through doors3_set_hold. */
typedef enum Door3Hold {
    DOOR3_FREE,           /* as it always was: it opens for a near body that may pass (its key) */
    DOOR3_HELD_OPEN,      /* it opens and stays open, whoever is near */
    DOOR3_HELD_SHUT,      /* it shuts (never on a body) and opens for nobody: locked; a told body is told */
} Door3Hold;

/* One door of the pool (Doors3.doors). The game reads it (to draw it, or
 * for its place: mover.shape.mins); doors3_tick writes it. */
typedef struct Door3 {
    bool       active;
    Mover3     mover;        /* the slab where it stands shut, its offset now, passable when fully open */
    Vec3       slide;        /* the way it opens and the whole distance */
    int        key;          /* 0 plain, 1..DOORS3_KEYS - 1 the key it needs */
    int        material;     /* the slab's material (the game's number, copied into mover.shape) */
    Door3State state;
    float      open, prev_open;   /* 0 shut .. 1 open, now and a tick ago (drawing blends them) */
    float      hold;         /* seconds it stays open with nobody near */
    bool       refused;      /* a told body was refused on this visit */
    Door3Hold  held;         /* its keys decide, or a link holds it open or shut (doors3_set_hold) */
    bool       relink;       /* its barrier changed since the last doors3_relink */
} Door3;

/* What a body may do at a door (Door3Body.flags). */
enum {
    DOOR3_BODY_OPENS = 1,    /* it opens doors it may pass */
    DOOR3_BODY_TOLD = 2,     /* it is told when a door is locked to it (LOCKED_BUMP) */
};

/* One body a door must know of this tick: the game fills an array of these
 * and hands it to doors3_tick. */
typedef struct Door3Body {
    Vec3  lo, hi;            /* its box */
    Keys3 keys;              /* the keys it holds */
    int   flags;             /* DOOR3_BODY_ */
    int   id;                /* the game's number for it (handed back in events) */
} Door3Body;

/* What happened at a door this tick (Door3Event.kind). */
typedef enum Door3EventKind {
    DOOR3_EV_OPENED,         /* it started to open (it was shut) */
    DOOR3_EV_CLOSED,         /* it is shut again */
    DOOR3_EV_LOCKED_BUMP,    /* a told body came to it without its key */
    DOOR3_EV_BLOCKED,        /* closing, it met a body and opens again */
} Door3EventKind;

/* One event of this tick (Doors3.events), kept until the next doors3_tick. */
typedef struct Door3Event {
    Door3EventKind kind;
    int door;                /* its index */
    int key;                 /* the door's key */
    int body;                /* the body's id (LOCKED_BUMP, BLOCKED; the first that opened it for OPENED), -1 none */
} Door3Event;

/* The numbers (doors3_config_default gives the engine's). */
typedef struct Doors3Config {
    float speed;             /* metres a second a slab slides */
    float hold_time;         /* seconds it stays open after the last body leaves */
    float trigger_range;     /* a body's box this near the shut slab opens it, metres */
    float lock_range;        /* a told body this near a door it cannot open is told */
} Doors3Config;

/* The engine's numbers: 4 m/s, open 2 s after the last body, opens for a
 * body 1.5 m from the slab, tells a body 1.2 m away. Returned by value. */
Doors3Config doors3_config_default(void);

/* The doors of a level, their numbers and this tick's events: all fixed
 * arrays, so the whole Doors3 is plain data the caller owns (in its World). */
typedef struct Doors3 {
    Doors3Config cfg;
    Door3        doors[DOORS3_MAX];
    int          count;                   /* doors[0 .. count - 1] were added */
    Door3Event   events[DOORS3_EVENTS];   /* this tick's */
    int          event_count;
    int          dropped;                 /* doors or events refused (full): should stay 0 */
} Doors3;

/* Empties 'ds' and gives it the numbers 'cfg' (NULL: the defaults). 'cfg'
 * is copied; a game may also change ds->cfg later (halls does, from its
 * tuning). */
void doors3_init(Doors3 *ds, const Doors3Config *cfg);

/* Adds a door filling the box mins..maxs, opening by moving along 'slide'
 * (the way and the distance: vec3(0, 3.6f, 0) rises 3.6 m), needing 'key'
 * (0: plain), its slab of 'material' (the game's). Returns its index, -1 if full. */
int doors3_add(Doors3 *ds, Vec3 mins, Vec3 maxs, Vec3 slide, int key, int material);

/* One tick: each door opens for a near body that may pass it, waits, and
 * closes when nobody is in its way; this tick's events replace the last's.
 * 'bodies' (body_count of them; NULL: none) is only read during the call. */
void doors3_tick(Doors3 *ds, const Door3Body *bodies, int body_count, float dt);

/* True if a body holding 'keys' may pass door 'k' (false for a 'k' out of
 * range). */
bool doors3_may_pass(const Doors3 *ds, int k, Keys3 keys);

/* How open door 'k' is between the last tick and this one ('alpha' 0..1),
 * 0 shut .. 1 open, for drawing it smoothly (mover3_slide_offset turns it
 * into the slab's offset). 0 for a 'k' out of range. */
float doors3_open_between(const Doors3 *ds, int k, float alpha);

/* The offset of door 'k''s slab now (as a mover's); (0, 0, 0) for a 'k' out
 * of range. */
Vec3 doors3_offset(const Doors3 *ds, int k);

/* Clips a box's move (centre start..end, half size 'half') by every door in
 * the way, door k numbered first_hit + k, into trace 't' (between
 * brush3_trace_begin and _finish, after the level's brushes). */
void doors3_trace(const Doors3 *ds, Trace3 *t, int first_hit, Vec3 start, Vec3 end, Vec3 half);

/* True if 'p' is inside a door's slab, deeper than 'margin' (a fully open
 * door, being passable, never is). */
bool doors3_point_solid(const Doors3 *ds, Vec3 p, float margin);

/* systems/nav3d.h's barrier question: door 'i''s shut box if it is a wall
 * to the walking map (a keyed door its keys decide, or a door held shut),
 * written to '*lo' and '*hi' (out, not NULL). False for a plain door, a
 * door held open, or none; on purpose, '*lo' and '*hi' are then left as
 * they were (only a yes writes, as physics/collide3d.h's Hit3). */
bool doors3_barrier(const Doors3 *ds, int i, Vec3 *lo, Vec3 *hi);

/* Gives door 'k' to its keys (DOOR3_FREE) or holds it open or shut (a
 * link's act, a game's own rule). A held-shut door still never closes on a
 * body. When the door's answer to doors3_barrier changes, it is marked for
 * doors3_relink. 'k' out of range: nothing. */
void doors3_set_hold(Doors3 *ds, int k, Door3Hold hold);

/* Relinks the walking map round every door marked since the last call
 * (nav3d_relink_box over its shut box) and clears the marks. 'nav' or 'w'
 * NULL: only the marks are cleared. Returns how many doors. */
int doors3_relink(Doors3 *ds, struct Nav3d *nav, const struct Nav3dWorld *w);
