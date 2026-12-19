/* =============================================================================
 * core/events.h: the EVENT BUS (gameplay says what happened, others react)
 *
 * The game rules (game/world.c) don't play sounds or unlock achievements.
 * They only EMIT events: "a shot was fired from this point", "wave 3 was
 * cleared without losing a life". Each event is a small struct, written into
 * a fixed-size queue inside the World during one tick.
 *
 * After the tick, the App DISPATCHES the queue: every event is handed to
 * every LISTENER that subscribed (the sound player, the achievement system).
 * The rules never know who's listening, so new listeners (a stats screen,
 * Steam achievements...) can be added without touching gameplay code.
 *
 *     world_update --emit--> EventQueue --dispatch--> EventBus --> listeners
 *
 * A listener is a FUNCTION POINTER plus a 'void *ctx': an untyped pointer to
 * whatever data that listener needs (the Audio mixer, the Achievements
 * struct). The bus just stores the pointer and passes it back; only the
 * listener knows what it really points to. This "callback + user data" pair
 * is how C does what other languages do with closures or objects.
 *
 * No malloc anywhere: the queue and the listener list are fixed arrays.
 * The queue lives inside the World (World.events) and is refilled every
 * tick; the bus lives inside the App (App.bus) and lasts the whole program.
 *
 * Example (from halls/game/world.c and tests/test_achievements.c):
 *     events_clear(&w->events);            // at the top of world_update
 *     GameEvent e = { .type = type, .value = value, .place = EVENT_PLACE_WORLD, .at = at, .wave = w->wave };
 *     events_push(&w->events, &e);
 *     EventBus bus;
 *     event_bus_init(&bus);
 *     event_bus_subscribe(&bus, stats_listener, &stats);
 *     event_bus_dispatch(&bus, &w.events);   // after each world_update
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"   /* Vec3: a world point (core, despite the folder) */

/* Everything gameplay can report: first the events every arcade game has
 * (the engine's screens, stats and sounds rely on these), then the game's own.
 * Names (for data files) come from event_type_name / event_type_from_name. */
typedef enum EventType {
    EVT_GAME_STARTED,    /* a new game began (also after "play again") */
    EVT_WAVE_STARTED,    /* wave 'wave' is about to start */
    EVT_WAVE_CLEARED,    /* wave 'wave' is beaten; see flawless/perfect */
    EVT_SHOT_FIRED,      /* the player fired; value = the weapon (0 = the basic shot) */
    EVT_SHOT_MISSED,     /* a player shot left the top of the field */
    EVT_PLAYER_HIT,      /* the player lost a life; value = what hit it (the game decides) */
    EVT_COMBO_CHANGED,   /* the multiplier changed; value = the new one (1 = the chain broke) */
    EVT_EXTRA_LIFE,      /* a life was gained */
    EVT_SCORE_CHANGED,   /* value = points just added ('score' is the new total) */
    EVT_GAME_OVER,       /* 'score' and 'wave' are the final ones */
    /* The menus' sounds, for a World that shows a menu of its own (a pack
     * screen, a list drawn in the world): it emits one and the engine plays
     * the sound the engine's own screens play (SFX_MENU_*, audio/sound_events.c).
     * 'value' is the row concerned, or 0. */
    EVT_MENU_MOVE,       /* the cursor moved, or a question opened */
    EVT_MENU_PICK,       /* a row was chosen */
    EVT_MENU_DENIED,     /* a row that cannot be chosen was */
    EVT_MENU_BACK,       /* a menu was left */
    /* The GAME's own events follow (its manifest: game/events.def), each a
     * GAME_EVENT(ID, "name") line that becomes EVT_ID here and a name in
     * events.c. A sound for one goes in game/sounds.def, a stat in
     * game/stats.def. */
#define GAME_EVENT(id, name) EVT_##id,
#include "game/events.def"
#undef GAME_EVENT
    EVT_COUNT
} EventType;

/* WHERE an event happened, for its sound: said by the emitter, never
 * guessed from the numbers. The zero value is EVENT_PLACE_NONE, so an
 * event built with a '{ ... }' initialiser that names no place is heard
 * centred, never by accident at the screen's left edge. */
typedef enum EventPlace {
    EVENT_PLACE_NONE,     /* nowhere in particular: centred (a wave starting, the game over) */
    EVENT_PLACE_SCREEN,   /* at 'screen_x' across the 0..GAME_WIDTH screen: a front screen, a 2D world */
    EVENT_PLACE_WORLD,    /* at the world point 'at' (metres): the mixer pans and fades it from the listener
                             (audio/audio3d.h), and keeps it there while the listener turns */
} EventPlace;

/* One event. Besides the type-specific 'value', every event carries a
 * SNAPSHOT of the game at that moment (wave, lives, score, difficulty), so
 * a listener never has to reach back into the World to make sense of it. */
typedef struct GameEvent {
    EventType type;
    int   value;        /* meaning depends on 'type' (see above) */
    EventPlace place;   /* which of the next two says where it happened (the sound's place) */
    float screen_x;     /* EVENT_PLACE_SCREEN: across the screen, 0..GAME_WIDTH (left to right) */
    Vec3  at;           /* EVENT_PLACE_WORLD: the point in the world, metres (x east, y up, z north) */
    int   wave;
    int   lives;        /* lives left AFTER the event */
    int   score;
    int   difficulty;   /* a Difficulty value */
    int   mode;         /* M13: a GameMode value (an int, like difficulty: core/ doesn't include game/) */
    bool  flawless;     /* EVT_WAVE_CLEARED: no life lost during the wave */
    bool  perfect;      /* EVT_WAVE_CLEARED: no shot missed during the wave */
    bool  cheated;      /* a dev cheat was used this game: achievements ignore the event */
} GameEvent;

/* --------------------------------------------------------------------------
 * The queue: events of ONE tick
 * -------------------------------------------------------------------------- */

/* Far more than one tick normally produces: a bomb that clears a full
 * wave can emit ~280 events in one tick, so 1024 leaves room. */
enum { EVENT_QUEUE_MAX = 1024 };

/* A fixed array of one tick's events: items[0 .. count-1] are live, the
 * rest is old data. Embedded in the World; no pointers, nothing to free. */
typedef struct EventQueue {
    GameEvent items[EVENT_QUEUE_MAX];
    int       count;
    int       dropped;   /* events lost because the queue was full, since the queue was zeroed (should stay 0) */
} EventQueue;

/* Empties the queue for a new tick (count = 0; the old items are simply
 * forgotten, not wiped). Call at the start of every world_update. On
 * purpose, 'dropped' is NOT reset: it counts every event lost since the
 * queue was zeroed (with its World), so a test that plays a whole game and
 * then checks 'dropped == 0' sees a drop in ANY tick, and the log line says
 * so only once. Zero it by hand to count again. */
void events_clear(EventQueue *q);

/* Copies '*e' into the queue. Returns false (and counts a drop in
 * 'dropped', logged the first time) if full.
 * 'const GameEvent *': we only read the caller's event, never change it. */
bool events_push(EventQueue *q, const GameEvent *e);

/* --------------------------------------------------------------------------
 * The bus: who listens
 * -------------------------------------------------------------------------- */

/* The type of a listener function. Read it as: "EventListener is a POINTER
 * to a function that takes (void *, const GameEvent *) and returns nothing". */
typedef void (*EventListener)(void *ctx, const GameEvent *e);

/* How many listeners one bus can hold (the App uses a few: sounds,
 * achievements, stats, craft unlocks). */
enum { EVENT_BUS_MAX_LISTENERS = 8 };

/* The listeners, in the order they subscribed. Plain data: a function
 * pointer and a borrowed context each. There is no unsubscribe. */
typedef struct EventBus {
    struct {
        EventListener fn;
        void         *ctx;   /* BORROWED: the bus never frees it */
    } listeners[EVENT_BUS_MAX_LISTENERS];
    int count;
} EventBus;

/* Empties the bus (every byte zeroed): call once before subscribing. */
void event_bus_init(EventBus *bus);

/* Adds a listener. 'ctx' must stay valid as long as the bus is used (in the
 * game it points into App, which outlives everything). Returns false if
 * the list is full or 'fn' is NULL. */
bool event_bus_subscribe(EventBus *bus, EventListener fn, void *ctx);

/* Sends every event in 'q', oldest first, to every listener in the order
 * they subscribed. The queue is not changed. */
void event_bus_dispatch(const EventBus *bus, const EventQueue *q);

/* "enemy_killed" etc., for data files and logs. event_type_name returns a
 * string literal (never free it), or NULL for an out-of-range type;
 * event_type_from_name reads 'name' (borrowed) and returns EVT_COUNT if no
 * event has that name. */
const char *event_type_name(EventType type);
EventType   event_type_from_name(const char *name);
