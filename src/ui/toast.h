/* =============================================================================
 * ui/toast.h: the "ACHIEVEMENT UNLOCKED" popup
 *
 * A neon panel slides down from the top centre, stays for a few seconds and
 * slides back up. If several achievements unlock at once they QUEUE: the
 * next one appears when the current one has gone.
 *
 * The toast is drawn above every screen (title, play, pause...), so the
 * App updates and draws it itself, after the state stack. A game does not
 * call it: an unlock reaches it through the achievements' pending queue.
 *
 * One Toast lives inside the App for the whole run; no allocation (the
 * names are copied into fixed arrays). Its timings and sizes are tuned
 * numbers (tune.toast_*), its colours roles of ui/theme.h.
 *
 * Example (from src/core/app.c):
 *     toast_init(&app->toast);
 *     while ((i = achievements_pop_unlocked(&app->achievements)) >= 0)
 *         toast_push(&app->toast, app->achievements.defs[i].name);
 *     if (toast_update(&app->toast, dt)) { ... }   // the jingle
 *     toast_draw(&app->toast, &app->renderer, app->ui_time);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"

/* How many toasts may wait, and the size of each name (the '\0' included:
 * a longer name is cut short). */
enum {
    TOAST_QUEUE_MAX = 8,
    TOAST_TEXT_LEN  = 32,
};

/* The queue of names and the front one's clock. Owned by the App. */
typedef struct Toast {
    /* The queue: texts[0] is the one showing (when count > 0). The names are
     * COPIED in, so the toast never depends on someone else's string. */
    char  texts[TOAST_QUEUE_MAX][TOAST_TEXT_LEN];
    int   count;
    float time;   /* seconds the front toast has been showing */
} Toast;

/* Empties the queue (every field zero). */
void toast_init(Toast *t);

/* Queues a toast with 'name' as its big line. 'name' is copied (cut to
 * TOAST_TEXT_LEN - 1 characters), so it is only borrowed. False (nothing
 * queued) if the queue is full. */
bool toast_push(Toast *t, const char *name);

/* Advances the animation by 'dt' seconds; when the front toast has slid in,
 * held and slid out, it is dropped and the next moves up. Returns true on
 * the tick a toast STARTS showing (the moment to play the jingle). */
bool toast_update(Toast *t, float dt);

/* Draws the front toast, if any. 'ui_time' (seconds) drives the glow pulse. */
void toast_draw(const Toast *t, Renderer *r, float ui_time);
