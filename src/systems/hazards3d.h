/* =============================================================================
 * systems/hazards3d.h: explosive barrels, blasts with falloff, chain reactions
 *
 * A POOL of barrels (Barrel3: a spot, health, a fuse). Hurt to no health, a
 * barrel's FUSE is lit (cfg.shot_fuse); when it runs out the barrel goes off:
 * a BLAST at its middle, cfg.blast_radius wide, cfg.blast_damage at its
 * heart falling in a straight line to none at the rim (hazards3_falloff,
 * measured to the nearest point of a thing's box). A blast in reach of
 * another barrel lights that one's fuse (cfg.chain_delay, longer the farther
 * it was), so a row of barrels goes off one after another, a moment apart.
 *
 * DETERMINISTIC, WHATEVER THE ORDER. Every barrel whose fuse runs out in a
 * tick is taken off the pool FIRST, then each goes off; a fuse is only ever
 * shortened (the nearer blast wins), and a barrel lit this tick waits for
 * the next. So the barrels standing, the fuses and the blasts after a tick
 * do not depend on the order they are in the pool.
 *
 * THE WORLD IS THE GAME'S, through Hazards3World: an optional line test
 * (a wall shelters what is behind it: a barrel behind a wall is not lit),
 * and a DAMAGE callback each blast calls once, with the Blast3: the game
 * hurts its own bodies there (hazards3_damage_to_box gives each its share).
 * EVENTS OUT: lit, blast: the list holds what happened since the tick
 * before, read once after each hazards3_tick (see Hazards3). Pure rules: no drawing, no clock,
 * fixed arrays. The barrels' bodies are boxes: hazards3_trace_box clips a
 * moving box by them (a pmove3 trace), hazards3_ray finds the one a shot
 * meets. The effects are the game's.
 *
 * Used by halls/ (the store room's row of hazard barrels, a few more in the
 * courtyard). The pattern: a fixed pool with active flags inside the
 * Hazards3, owned by the caller (in its World, for the level's life); a
 * config with an engine default (hazards3_config_default); events out. The
 * Hazards3World is a small value the game makes where it calls (its
 * callbacks and user pointer are only used during that call).
 *
 * Example (from halls/game/world.c and halls/game/combat.c):
 *     Hazards3Config hc = hazards3_config_default();
 *     hc.blast_radius = tune.blast_radius;
 *     hazards3_init(&w->hazards, &hc);
 *     hazards3_add(&w->hazards, foot, kind);                // each barrel of the level
 *     hazards3_hurt(&w->hazards, barrel, tune.shot_damage);  // a shot met barrel 'barrel'
 *     // each tick: blast_cb hurts the walkers and the player (hazards3_damage_to_box)
 *     const Hazards3World hw = { w, open_cb, blast_cb };
 *     hazards3_tick(&w->hazards, &hw, dt);
 *     for (int e = 0; e < w->hazards.event_count; e++)
 *         if (w->hazards.events[e].kind == HAZARD3_EV_BLAST) world_emit(w, EVT_BARREL_BLAST, 0, w->hazards.events[e].blast.pos);
 *     // (halls/ reads the list through a table instead: systems/events3d.h, events3_hazards)
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "physics/brush3d.h"
#include "render3d/math3d.h"

/* The pool's fixed sizes (they size the arrays in a Hazards3). */
enum {
    HAZARDS3_MAX = 256,      /* barrels a Hazards3 holds (was 64 before 0.141) */
    HAZARDS3_EVENTS = 256,   /* events kept a tick (more are counted in 'dropped') */
};

/* One barrel of the pool (Hazards3.barrels): the game reads it to draw it. */
typedef struct Barrel3 {
    bool  active;            /* standing (false: gone off, or never placed) */
    Vec3  pos;               /* the middle of its foot, on the floor */
    int   health;            /* left; at 0 or less its fuse is lit */
    bool  lit;               /* its fuse burns */
    float fuse;              /* seconds until it goes off, while lit */
    float hurt_flash;        /* 0..1 after a hit, fading (the drawing) */
    int   kind;              /* the game's (a plain or a hazard barrel...) */
} Barrel3;

/* A blast: where, how big, and what caused it. */
typedef struct Blast3 {
    Vec3  pos;
    float radius;
    float damage;            /* at its heart */
    int   barrel;            /* the barrel that went off, -1 for one from hazards3_blast */
    int   source;            /* the game's number for what caused it (hazards3_blast's; a barrel's: -1) */
} Blast3;

/* What happened this tick (Hazard3Event.kind). */
typedef enum Hazard3EventKind {
    HAZARD3_EV_LIT,          /* a barrel's fuse started */
    HAZARD3_EV_BLAST,        /* a blast went off */
} Hazard3EventKind;

/* One event (Hazards3.events): see Hazards3 for how long it is kept. */
typedef struct Hazard3Event {
    Hazard3EventKind kind;
    int    barrel;           /* -1: a blast not from a barrel */
    Blast3 blast;            /* BLAST: the blast (LIT: its pos is the barrel's middle) */
} Hazard3Event;

/* The numbers (hazards3_config_default gives the engine's). */
typedef struct Hazards3Config {
    int   health;            /* a barrel's health */
    float half_width;        /* its box: half its width ... */
    float height;            /* ... and its height */
    float blast_radius, blast_damage;   /* a barrel's blast: metres wide, damage at its heart */
    float shot_fuse;         /* seconds from no health left to the blast */
    float chain_delay;       /* a blast lights a barrel to go off in chain_delay x (0.5 + its distance / the radius) */
} Hazards3Config;

/* The engine's numbers: 20 health, a 0.68 x 1 m box, a 5 m blast of 90 at
 * its heart, 0.15 s from a shot to the blast, 0.25 s chain delay. Returned
 * by value: the caller edits its own copy. */
Hazards3Config hazards3_config_default(void);

/* The pool, its numbers and its events: fixed arrays, plain data the caller
 * owns (in its World).
 * THE EVENT LIST: after a hazards3_tick it holds the events made since the
 * tick before: first those of calls between the two ticks (hazards3_hurt,
 * hazards3_ignite, hazards3_blast, in the order made), then the tick's own.
 * Each tick drops the events that were in the list when the tick before
 * ended (the game had them to read) and keeps the newer ones. So a game
 * reads the list ONCE, after each hazards3_tick, and sees every event once;
 * reading it again right after such a call would see that event twice. */
typedef struct Hazards3 {
    Hazards3Config cfg;
    Barrel3        barrels[HAZARDS3_MAX];
    int            count;                    /* barrels[0 .. count - 1] were added */
    Hazard3Event   events[HAZARDS3_EVENTS];  /* since the tick before (see above) */
    int            event_count;
    int            dropped;                  /* barrels or events refused (full): should stay 0 */
    int            ticked_events;            /* events[0 .. this - 1] were in the list when the last tick ended */
} Hazards3;

/* The game's side. Both callbacks may be NULL (no shelter; nothing hurt),
 * and a NULL Hazards3World pointer means the same. 'user' is handed back. */
typedef struct Hazards3World {
    void *user;
    /* True if nothing solid lies between 'from' and 'to'. */
    bool (*open_line)(void *user, Vec3 from, Vec3 to);
    /* Hurts the game's bodies by blast 'b' (called once a blast). */
    void (*damage)(void *user, const Blast3 *b);
} Hazards3World;

/* Empties 'h' with the numbers 'cfg' (NULL: the defaults); 'cfg' is copied. */
void hazards3_init(Hazards3 *h, const Hazards3Config *cfg);
/* Places a barrel of the game's 'kind' standing at 'foot', with cfg.health;
 * its index, -1 if full. */
int hazards3_add(Hazards3 *h, Vec3 foot, int kind);

/* One tick: the events of the tick before go, the ones made since stay
 * (see Hazards3); the flashes fade; the fuses burn; every barrel whose fuse
 * runs out goes off (see above). */
void hazards3_tick(Hazards3 *h, const Hazards3World *w, float dt);

/* 'amount' damage to barrel 'i' (a standing one; else nothing): at none left
 * its fuse is lit (once), cfg.shot_fuse long. The LIT event goes into the
 * list now and is still there after the next hazards3_tick. */
void hazards3_hurt(Hazards3 *h, int i, int amount);
/* Lights barrel 'i' to go off in 'seconds' (sooner if it was lit sooner).
 * A LIT event the first time; a barrel already gone does nothing. */
void hazards3_ignite(Hazards3 *h, int i, float seconds);
/* A blast not from a barrel (a rocket): at once, its BLAST event, w->damage
 * called, and barrels in reach lit, as a barrel's. 'source' is the game's,
 * copied into the Blast3. 'w' (may be NULL) is used during the call only. */
void hazards3_blast(Hazards3 *h, const Hazards3World *w, Vec3 pos, float radius, float damage, int source);

/* The middle of barrel 'i' (where its blast starts), and its box into '*lo'
 * and '*hi' (out, not NULL); a barrel gone off still answers where it stood.
 * An 'i' out of range (below 0, 'count' or more) answers the origin: the
 * point (0, 0, 0) and an empty box there (both corners 0, 0, 0), as
 * walkers3_box does. */
Vec3 hazards3_centre(const Hazards3 *h, int i);
void hazards3_box(const Hazards3 *h, int i, Vec3 *lo, Vec3 *hi);

/* Pure functions: 1 at the heart falling in a straight line to 0 at
 * 'radius'; the distance from 'p' to the box lo..hi (0 inside). */
float hazards3_falloff(float dist, float radius);
float hazards3_box_distance(Vec3 p, Vec3 lo, Vec3 hi);
/* The damage blast 'b' does to a thing in the box lo..hi (rounded; 0 out of reach). */
int hazards3_damage_to_box(const Blast3 *b, Vec3 lo, Vec3 hi);
/* True if the blast's heart sees the box: a clear line (w->open_line) to its
 * middle or near its top. Always true with no open_line. */
bool hazards3_reaches(const Hazards3World *w, Vec3 from, Vec3 lo, Vec3 hi);

/* The nearest standing barrel the segment a..b meets: its index, with the
 * share of the way in *t and the face's normal in *normal (either may be NULL); -1 none. */
int hazards3_ray(const Hazards3 *h, Vec3 a, Vec3 b, float *t, Vec3 *normal);
/* Clips a box's move (centre start..end, half size 'half') by every standing
 * barrel's box, barrel i numbered first_hit + i, into trace 't' (between
 * brush3_trace_begin and _finish). */
void hazards3_trace_box(const Hazards3 *h, Trace3 *t, int first_hit, Vec3 start, Vec3 end, Vec3 half);
