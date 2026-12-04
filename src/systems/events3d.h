/* =============================================================================
 * systems/events3d.h: the world toolset's events turned into a game's, by a table
 *
 * The world toolset's systems (systems/doors3d.h, pickups3d.h, hazards3d.h,
 * walker3d.h, units3d.h) each hand back a list of what happened (Door3Event,
 * Pickup3Event, Hazard3Event, Walker3Event, Unit3Event). A game reads every list after
 * the system's tick and turns each entry into one of ITS events
 * (game/events.def) for the sounds, stats and achievements, often with a
 * little rule on the side (a score, a HUD message, the player's health).
 * Written as five loops of if-lines, that wiring is the same in every
 * first-person game; this header makes it a TABLE instead:
 *
 *     engine event (system, kind, type)  ->  game event, its value, an optional act
 *
 * One Events3Row a line. For each engine event, every row that matches it is
 * used, in the table's order: its act runs first (it may change the value),
 * then the game event is emitted through the game's own emit function.
 * A row with event EVENTS3_NONE only runs its act (a walker's blow hurting
 * the player is a rule, not a sound).
 *
 * The five lists have different shapes; the helper hands every act the same
 * Events3Event (index, type, amount, position, body, and a pointer to the
 * system's own event for anything more).
 *
 * The pattern: a const table in static memory (the game's), a small value
 * (Events3Map) naming it, the emit function and the 'user' pointer handed
 * back (the World); nothing is kept or allocated. Pure: the same lists give
 * the same calls in the same order, so replays stay the same.
 *
 * Example (from halls/game/combat.c):
 *     static const Events3Row ENGINE_EVENTS[] = {
 *         { EVENTS3_DOORS,   DOOR3_EV_OPENED,      EVENTS3_ANY,   EVT_DOOR_OPENED,    EVENTS3_VALUE_TYPE,   NULL },
 *         { EVENTS3_DOORS,   DOOR3_EV_LOCKED_BUMP, EVENTS3_ANY,   EVT_DOOR_LOCKED,    EVENTS3_VALUE_TYPE,   act_locked },
 *         { EVENTS3_WALKERS, WALKER3_EV_HIT,       EVENTS3_ANY,   EVENTS3_NONE,       EVENTS3_VALUE_AMOUNT, act_blow },
 *     };
 *     return (Events3Map){ ENGINE_EVENTS, (int)SDL_arraysize(ENGINE_EVENTS), emit_cb, w };
 *     doors3_tick(&w->doors, bodies, n, dt);
 *     const Events3Map map = engine_events(w);
 *     (void)events3_doors(&map, &w->doors);
 * ============================================================================= */
#pragma once

#include "render3d/math3d.h"
#include "systems/doors3d.h"
#include "systems/hazards3d.h"
#include "systems/pickups3d.h"
#include "systems/units3d.h"
#include "systems/walker3d.h"

/* Which system a row listens to. */
typedef enum Events3Source {
    EVENTS3_DOORS,
    EVENTS3_PICKUPS,
    EVENTS3_HAZARDS,
    EVENTS3_WALKERS,
    EVENTS3_UNITS,
} Events3Source;

/* A row's 'type' that matches every type, and a row's 'event' that emits nothing. */
enum { EVENTS3_ANY = -1, EVENTS3_NONE = -1 };

/* Which of the engine event's numbers becomes the game event's value (before the act). */
typedef enum Events3Value {
    EVENTS3_VALUE_ZERO,      /* 0 */
    EVENTS3_VALUE_TYPE,      /* Events3Event.type */
    EVENTS3_VALUE_AMOUNT,    /* Events3Event.amount */
    EVENTS3_VALUE_INDEX,     /* Events3Event.index */
} Events3Value;

/* One engine event, the same shape whatever its system. Exactly one of the four
 * pointers is set: the system's own event (borrowed: it points into the
 * system's list, valid until that system's next tick).
 *               index        type                 amount               body              pos
 *   doors:      the door     its key              its key              the body's id     the door's lower corner
 *   pickups:    the pickup   its kind             its amount           who took it       its spot
 *   hazards:    the barrel   the barrel's kind    the blast's damage   the blast's source the blast's middle
 *               (-1: a blast not from a barrel, type -1)
 *   walkers:    the walker   its kind             the blow's damage    -1                its feet
 *   units:      the unit     its kind             the shot's or hit's  -1                its pos           */
typedef struct Events3Event {
    Events3Source source;
    int  kind;               /* the system's own kind: DOOR3_EV_OPENED, PICKUP3_EV_TAKEN... */
    int  index;
    int  type;
    int  amount;
    int  body;
    Vec3 pos;
    const Door3Event   *door;
    const Pickup3Event *pickup;
    const Hazard3Event *hazard;
    const Walker3Event *walker;
    const Unit3Event   *unit;     /* UNIT3_EV_FIRE: its muzzle and aim are here */
} Events3Event;

/* A row's act: the game's rule for this engine event (a score, a message, damage).
 * 'value' is the row's value; the act returns the value to emit (return it
 * unchanged when the act only adds a rule). 'user' is Events3Map.user. */
typedef int (*Events3Act)(void *user, const Events3Event *ev, int value);

/* The game's emit: puts the game event 'event' (its EventType) with 'value' at 'at' into its queue. */
typedef void (*Events3Emit)(void *user, int event, int value, Vec3 at);

/* One line of the table: which engine events it takes, and what it makes of them. */
typedef struct Events3Row {
    Events3Source source;
    int           kind;      /* the system's event kind (DOOR3_EV_OPENED, WALKER3_EV_HIT...) */
    int           type;      /* EVENTS3_ANY, or only engine events whose Events3Event.type is this */
    int           event;     /* the game event to emit (an EventType), or EVENTS3_NONE */
    Events3Value  value;     /* where the value comes from */
    Events3Act    act;       /* NULL, or run first (it may change the value) */
} Events3Row;

/* The table and where its events go: a small value, made where it is used.
 * 'rows' is borrowed (normally a static const array); 'emit' may be NULL
 * when every row is EVENTS3_NONE. */
typedef struct Events3Map {
    const Events3Row *rows;
    int               count;
    Events3Emit       emit;
    void             *user;  /* handed back to emit and to every act (the World) */
} Events3Map;

/* One engine event through the table: every matching row in order (act, then
 * emit). Returns how many rows matched. */
int events3_route(const Events3Map *map, const Events3Event *ev);

/* Every event in a system's list through the table, in the list's order.
 * Call each ONCE, right after that system's tick (the lists of hazards3d.h
 * walker3d.h and units3d.h also keep events made between ticks: see their headers).
 * Each returns how many rows matched over the whole list. */
int events3_doors(const Events3Map *map, const Doors3 *doors);
int events3_pickups(const Events3Map *map, const Pickups3 *pickups);
int events3_hazards(const Events3Map *map, const Hazards3 *hazards);
int events3_walkers(const Events3Map *map, const Walkers3 *walkers);
int events3_units(const Events3Map *map, const Units3 *units);
