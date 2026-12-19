/* =============================================================================
 * systems/areas3d.h: boxes in a level that say when someone comes in or goes out
 *
 * An AREA is a box of the level (a room, a corridor's end, a trigger plate:
 * a level text's 'area' line, systems/level3d_text.h) that watches the
 * bodies the game hands it each tick. It says ENTERED when the first body it
 * counts comes in (none were inside, now some are) and LEFT when the last
 * one goes (some were, now none are): a room's lights come on as the player
 * walks in and go off when the room is empty. Which bodies count is the
 * area's 'who': a mask of the game's own body flags (the player 1, a
 * walker 2 ...; 0 counts every body).
 *
 * A body counts as inside when its point (the game's choice: the feet, the
 * middle) is inside the box, faces included. Nothing else is asked: no
 * traces, no history beyond how many were inside at the last tick.
 *
 * The pattern: a fixed pool inside the Areas3, owned by the caller (plain
 * data, no pointers: a snapshot keeps it as bytes); add, then each tick
 * areas3_tick with the bodies (read during the call only) and read the
 * events, which last until the next tick. systems/links3d.h reads them.
 *
 * Example (from halls/game/level_text.c and halls/game/respond.c):
 *     areas3_init(&w->areas);
 *     for (int i = 0; i < g_level.area_count; i++) (void)areas3_add(&w->areas, g_areas[i].lo, g_areas[i].hi, BODY_PLAYER);
 *     // each tick
 *     const Area3Body player = { p->body.pos, BODY_PLAYER, 0 };
 *     areas3_tick(&w->areas, &player, p->alive ? 1 : 0);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"

enum {
    AREAS3_MAX = 64,                   /* areas an Areas3 holds */
    AREAS3_EVENTS = AREAS3_MAX,        /* events a tick: an area makes at most one (it goes from empty to full or back) */
};

/* One area of the pool. */
typedef struct Area3 {
    bool active;
    Vec3 lo, hi;          /* the box, lo below hi on every axis (areas3_add sorts them) */
    int  who;             /* the body flags that count (any one of them); 0: every body */
    int  inside;          /* bodies counted inside at the last tick */
} Area3;

/* One body for areas3_tick: its point, its flags (the game's) and its id. */
typedef struct Area3Body {
    Vec3 pos;
    int  flags;
    int  id;
} Area3Body;

/* What an area saw (Area3Event.kind). */
typedef enum Area3EventKind {
    AREA3_EV_ENTERED,     /* the first body came in */
    AREA3_EV_LEFT,        /* the last body went out */
} Area3EventKind;

/* One event of this tick (Areas3.events). */
typedef struct Area3Event {
    Area3EventKind kind;
    int area;             /* its index */
    int body;             /* ENTERED: the first body (in the list's order) inside; LEFT: -1 */
} Area3Event;

/* The pool and this tick's events. */
typedef struct Areas3 {
    Area3      items[AREAS3_MAX];
    int        count;
    Area3Event events[AREAS3_EVENTS];
    int        event_count;
    int        dropped;   /* areas refused (full): should stay 0 */
} Areas3;

/* Empties 'as'. */
void areas3_init(Areas3 *as);

/* Adds the box between corners 'a' and 'b' (in any order), counting bodies
 * with any flag of 'who' (0: all), empty. Returns its index, -1 if full. */
int areas3_add(Areas3 *as, Vec3 a, Vec3 b, int who);

/* One tick: counts each area's bodies ('bodies', 'count' of them; NULL:
 * none) and makes this tick's events (the last tick's are gone). */
void areas3_tick(Areas3 *as, const Area3Body *bodies, int count);

/* True if 'p' is inside area 'k' (false for a 'k' out of range). */
bool areas3_contains(const Areas3 *as, int k, Vec3 p);
