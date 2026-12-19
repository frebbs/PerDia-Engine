/* =============================================================================
 * systems/projectiles3d.h: shots that FLY: a pool of points, each stepped as a line
 *
 * A hitscan shot strikes at once; a PROJECTILE is a point that moves a little
 * every tick, so it can be seen coming and stepped away from. A Projectiles3
 * is one fixed pool of them (Projectile3, with an 'active' flag). Each tick
 * every flying projectile makes its STEP as a short LINE from where it is to
 * where its speed takes it, and the first thing on that line ends the
 * flight. Checking the whole line, not only its end, means a fast projectile
 * cannot jump through a thin wall or a body between two ticks.
 *
 * KINDS are numbers the game chooses (0, 1, 2 ... below cfg.kind_count): each
 * has a speed, a life, a radius and a stand-off in a Projectiles3Config (the
 * game fills it from its tuning). The engine knows no kind's meaning: a
 * rocket and a bolt differ only in what the game does when the event comes.
 *
 * THE WORLD IS THE GAME'S, through Projectiles3World (three callbacks):
 *   trace   the line against the level: how far it gets (a Trace3, as the
 *           walking body's trace gives it: fraction, normal, the number of
 *           the thing struck); NULL means nothing is solid;
 *   target  the first BODY on the line, closer than the wall: a box, the
 *           player; NULL means no bodies;
 *   event   told at once, inside the tick, of each ending (below).
 * EVENTS OUT, THREE KINDS (Projectile3Event):
 *   HIT      the line met a body the target callback found: its number,
 *            the place, the damage the projectile carries;
 *   BURST    the line met the level: the place (pulled back by the kind's
 *            stand-off, so that a blast's heart is in the open), the
 *            surface's normal, the number of the thing struck;
 *   EXPIRED  the life ran out in the air: where it was.
 * The projectile is already gone when its event is told, so the handler may
 * look at the pool but must not spawn into it. A blast, a hurt, a spark are
 * the game's: this file carries no damage rules.
 *
 * Pure rules: no drawing, no clock, no malloc, no global. The caller owns the
 * pool (in its World, for the level's life) and passes the config each call.
 * The state is plain bytes, so a snapshot may copy it whole (all zero bytes is
 * a valid empty pool). Used by the labs ("PROJECTILES") and by the games
 * built on the engine.
 *
 * Example (from labs/game/lab_projectiles.c):
 *     static const Projectiles3Config CFG = { { { 6.0f, 4.0f, 0.15f, 0.0f } }, 1 };   // kind 0: 6 m/s, 4 s, 15 cm
 *     const Projectiles3World pw = { s, lab_trace, lab_target, lab_event };
 *     (void)projectiles3_spawn(&s->shots, &CFG, 0, muzzle, dir, 1);
 *     projectiles3_tick(&s->shots, &CFG, &pw, dt);           // event callbacks run inside
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "physics/brush3d.h"   /* Trace3 */
#include "render3d/math3d.h"

/* The pool's fixed sizes (they size the arrays in a Projectiles3 and a config). */
enum {
    PROJECTILES3_MAX = 256,        /* projectiles a pool holds at once (was 64 before 0.141) */
    PROJECTILES3_KINDS_MAX = 8,    /* kinds a config describes */
};

/* One kind's numbers (a column of the game's tuning). */
typedef struct Projectiles3Kind {
    float speed;       /* metres a second it flies */
    float life;        /* seconds it flies at most: then EXPIRED */
    float radius;      /* metres: its size, handed to the target callback (a body's box is grown by it); 0 a point */
    float stand_off;   /* metres a place of impact is pulled back along the line (so that a blast does not start inside a wall) */
} Projectiles3Kind;

/* The kinds. 'kinds' is an array inside the struct, so a config is copied by assignment. */
typedef struct Projectiles3Config {
    Projectiles3Kind kinds[PROJECTILES3_KINDS_MAX];
    int              kind_count;   /* how many of 'kinds' are used */
} Projectiles3Config;

/* One projectile of the pool (Projectiles3.items): the game reads it to draw it. */
typedef struct Projectile3 {
    bool  active;     /* false: the slot is free */
    int   kind;       /* its kind, an index of the config */
    Vec3  pos;        /* where it is */
    Vec3  prev_pos;   /* where it was a tick ago (the drawing blends between the two) */
    Vec3  vel;        /* metres a second */
    int   damage;     /* what a hit does: the game's number, carried to the events */
    float age;        /* seconds flown */
} Projectile3;

/* The pool: fixed size, caller-owned, valid when all zero bytes. */
typedef struct Projectiles3 {
    Projectile3 items[PROJECTILES3_MAX];
} Projectiles3;

/* What an event says. */
typedef enum Projectile3EventKind {
    PROJECTILE3_EV_HIT,       /* ended on a body: 'target' says which */
    PROJECTILE3_EV_BURST,     /* ended on the level: 'hit' says what (the trace's number) */
    PROJECTILE3_EV_EXPIRED,   /* ended in the air, its life spent */
} Projectile3EventKind;

/* One ending. The values a kind of event does not have are zero (target -1, hit -1). */
typedef struct Projectile3Event {
    Projectile3EventKind type;
    int   slot;       /* its place in the pool (it is free already) */
    int   kind;       /* its kind */
    int   damage;     /* the damage it carried */
    int   target;     /* HIT: the body's number the target callback gave; else -1 */
    int   hit;        /* BURST: the trace's number of the thing struck (-1 none: it started inside the level); else -1 */
    Vec3  pos;        /* the place of the ending: the impact pulled back by the kind's stand-off; EXPIRED: where it hung */
    Vec3  from;       /* where the step began (the shooter's side of the hit) */
    Vec3  dir;        /* its direction of flight (length 1) */
    Vec3  normal;     /* BURST: the surface's outward normal; else zero */
} Projectile3Event;

/* The game's side of a tick. 'user' is handed back to each callback; the
 * value only has to live through the projectiles3_tick call that gets it. */
typedef struct Projectiles3World {
    void *user;
    /* Fills '*out' for the line 'a' to 'b' (a point's trace): fraction 1 and hit -1 when nothing is in the way. May be NULL. */
    void (*trace)(void *user, Vec3 a, Vec3 b, Trace3 *out);
    /* The nearest body on the line from 'a' along 'dir' (length 1) within 'len' metres, for a projectile of 'kind' and
     * 'radius': its number (0 or more) with '*dist' set to how far along it is met; -1 none. May be NULL. */
    int  (*target)(void *user, int kind, Vec3 a, Vec3 dir, float len, float radius, float *dist);
    /* Told of each ending, in pool order, at once. May be NULL. */
    void (*event)(void *user, const Projectile3Event *ev);
} Projectiles3World;

/* Empties the pool (every slot free). */
void projectiles3_clear(Projectiles3 *p);

/* Launches a projectile of 'kind' from 'from' along 'dir' (length 1) at the kind's speed, carrying 'damage'.
 * Its slot, -1 if the pool is full or the kind is not in the config (nothing is fired). */
int projectiles3_spawn(Projectiles3 *p, const Projectiles3Config *cfg, int kind, Vec3 from, Vec3 dir, int damage);

/* How many are in flight. */
int projectiles3_count(const Projectiles3 *p);

/* One tick of 'dt' seconds: each projectile ages, flies its step and, if the line meets a body or the level or its
 * life is spent, ends with an event (a body nearer than the wall wins; a wall wins a tie). A projectile that
 * struck nothing moves to the end of its step. */
void projectiles3_tick(Projectiles3 *p, const Projectiles3Config *cfg, const Projectiles3World *w, float dt);
