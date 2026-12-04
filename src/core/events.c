/* =============================================================================
 * core/events.c: event queue and bus (see events.h)
 * ============================================================================= */

#include "core/events.h"

#include <SDL3/SDL.h>

void events_clear(EventQueue *q)
{
    q->count = 0;   /* the old items stay in memory but count says they're gone */
}

bool events_push(EventQueue *q, const GameEvent *e)
{
    if (q->count >= EVENT_QUEUE_MAX) {
        if (q->dropped++ == 0) SDL_Log("Event queue full: events dropped (counted in EventQueue.dropped; raise EVENT_QUEUE_MAX)");
        return false;
    }
    /* '*e' is the whole struct the pointer points at, so this line COPIES
     * it into the array. The caller's event can go out of scope afterwards. */
    q->items[q->count++] = *e;
    return true;
}

void event_bus_init(EventBus *bus)
{
    SDL_memset(bus, 0, sizeof *bus);
}

bool event_bus_subscribe(EventBus *bus, EventListener fn, void *ctx)
{
    if (fn == NULL || bus->count >= EVENT_BUS_MAX_LISTENERS) {
        SDL_Log("Event bus: can't add a listener (full or NULL)");
        return false;
    }
    bus->listeners[bus->count].fn  = fn;
    bus->listeners[bus->count].ctx = ctx;
    bus->count++;
    return true;
}

void event_bus_dispatch(const EventBus *bus, const EventQueue *q)
{
    for (int i = 0; i < q->count; i++) {
        for (int l = 0; l < bus->count; l++) {
            /* Calling through a function pointer looks just like a normal
             * call. Each listener gets back the ctx it subscribed with. */
            bus->listeners[l].fn(bus->listeners[l].ctx, &q->items[i]);
        }
    }
}

static const char *const EVENT_NAMES[EVT_COUNT] = {
    [EVT_GAME_STARTED]  = "game_started",
    [EVT_WAVE_STARTED]  = "wave_started",
    [EVT_WAVE_CLEARED]  = "wave_cleared",
    [EVT_SHOT_FIRED]    = "shot_fired",
    [EVT_SHOT_MISSED]   = "shot_missed",
    [EVT_PLAYER_HIT]    = "player_hit",
    [EVT_COMBO_CHANGED] = "combo_changed",
    [EVT_EXTRA_LIFE]    = "extra_life",
    [EVT_SCORE_CHANGED] = "score_changed",
    [EVT_GAME_OVER]     = "game_over",
    [EVT_MENU_MOVE]     = "menu_move",
    [EVT_MENU_PICK]     = "menu_pick",
    [EVT_MENU_DENIED]   = "menu_denied",
    [EVT_MENU_BACK]     = "menu_back",
    /* ...and the game's own (game/events.def). */
#define GAME_EVENT(id, name) [EVT_##id] = (name),
#include "game/events.def"
#undef GAME_EVENT
};

const char *event_type_name(EventType type)
{
    return (type >= 0 && type < EVT_COUNT) ? EVENT_NAMES[type] : NULL;
}

EventType event_type_from_name(const char *name)
{
    for (int i = 0; i < EVT_COUNT; i++) {
        /* An event added to the enum but not to EVENT_NAMES has a NULL name:
         * skip it instead of handing NULL to strcmp (a crash). */
        if (EVENT_NAMES[i] != NULL && SDL_strcmp(name, EVENT_NAMES[i]) == 0) {
            return (EventType)i;
        }
    }
    return EVT_COUNT;
}
