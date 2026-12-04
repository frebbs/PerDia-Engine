/* =============================================================================
 * game/lab_effects.c: the EFFECTS lab (systems/effects.h): timed effects
 *
 * What it shows: four named timed effects (a shield, haste, a filter, rage),
 * each a bar that drains in real seconds. ALT picks the next effect, FIRE
 * starts it: one that is off begins, one that is running is REFILLED to its
 * full time (never added to). A bar that runs out is flagged for a moment
 * and plays a sound (the engine reports which effects ran out in a step).
 * What an effect would DO is a game's business: here the lab only draws.
 *
 * The state is the engine's own Effects plus the lab's small bookkeeping;
 * fixed size, no pointer.
 *
 * Start and update are pure (the engine's Effects does the counting); draw
 * only reads. The effects' numbers are the game's, so here they are the lab's:
 * a name, a duration and a colour for each of four kinds.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "systems/effects.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"

enum { LAB_EFFECTS_KINDS = 4 };   /* how many of the Effects' kinds the lab uses */

typedef struct LabEffects {
    Effects fx;                              /* the clocks (the feature under test) */
    int     selected;                        /* the effect FIRE starts */
    float   spent_flash[LAB_EFFECTS_KINDS];  /* 1 just after an effect ran out, fading to 0 */
    int     starts;                          /* times an effect began from off */
    int     refills;                         /* times a running one was refilled */
    int     ends;                            /* times one ran out (the tests read these three) */
} LabEffects;

/* Starts the lab: everything off, the first effect selected. */
static void lab_effects_start(LabEffects *s, Uint64 seed);

/* One tick: ALT selects the next effect, FIRE starts it, the clocks count down. */
static void lab_effects_update(LabEffects *s, const LabTick *t);

/* The four bars, the selected one marked, a line of help under them. */
static void lab_effects_draw(const LabEffects *s, Renderer *r, float alpha, float time);

/* Selects and starts effects on a rhythm, so bars run out and are refilled. */
static void lab_effects_bot(const LabEffects *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units and seconds. */
static const float BAR_X      = 560.0f;    /* the bars' left edge */
static const float BAR_W      = 800.0f;
static const float BAR_H      = 46.0f;
static const float BAR_Y      = 330.0f;    /* the first bar's top */
static const float BAR_STEP   = 120.0f;
static const float NAME_SIZE  = 30.0f;
static const float HELP_Y     = 900.0f;
static const float HELP_SIZE  = 24.0f;
static const float FLASH_TIME = 0.8f;      /* seconds the "spent" flash lasts */

/* The four kinds of this lab (the numbers of the Effects): a name, how long each runs and its colour. */
static const char *const NAMES[LAB_EFFECTS_KINDS] = { "SHIELD", "HASTE", "FILTER", "RAGE" };
static const float DURATIONS[LAB_EFFECTS_KINDS]   = { 12.0f, 6.0f, 9.0f, 4.0f };
static const Color COLORS[LAB_EFFECTS_KINDS] = {
    { 0.3f, 0.9f, 1.0f, 1.0f }, { 1.0f, 0.85f, 0.3f, 1.0f }, { 0.45f, 1.0f, 0.45f, 1.0f }, { 1.0f, 0.35f, 0.35f, 1.0f },
};
static const Color HELP  = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color TRACK = { 0.08f, 0.1f, 0.16f, 1.0f };

static void lab_effects_start(LabEffects *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    effects_clear(&s->fx);
    s->selected = 0;
}

static void lab_effects_update(LabEffects *s, const LabTick *t)
{
    if (input_pressed(t->in, ACTION_ALT)) s->selected = (s->selected + 1) % LAB_EFFECTS_KINDS;
    if (input_pressed(t->in, ACTION_FIRE)) {
        const bool was_on = effects_on(&s->fx, s->selected);
        (void)effects_start(&s->fx, s->selected, DURATIONS[s->selected]);
        if (was_on) s->refills++;
        else s->starts++;
        lab_emit(t, EVT_LAB_PING, s->selected, BAR_X + BAR_W * 0.5f);
    }
    for (int k = 0; k < LAB_EFFECTS_KINDS; k++) s->spent_flash[k] = SDL_max(0.0f, s->spent_flash[k] - t->dt / FLASH_TIME);
    int ended[EFFECTS_MAX];
    const int n = effects_tick(&s->fx, t->dt, ended, EFFECTS_MAX);
    for (int i = 0; i < n && i < EFFECTS_MAX; i++) {
        if (ended[i] < LAB_EFFECTS_KINDS) s->spent_flash[ended[i]] = 1.0f;
        s->ends++;
        lab_emit(t, EVT_LAB_PING, 10 + ended[i], BAR_X + BAR_W * 0.5f);   /* the "worn off" sound */
    }
}

static void lab_effects_draw(const LabEffects *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing here moves between ticks except the bars, which the tick drains fast enough */
    (void)time;
    for (int k = 0; k < LAB_EFFECTS_KINDS; k++) {
        const float top = BAR_Y + BAR_STEP * (float)k;
        const float left = effects_left(&s->fx, k);
        const Color c = COLORS[k];
        char text[64];   /* snprintf never writes past 'sizeof text' bytes */
        snprintf(text, sizeof text, "%s%s  %4.1f", k == s->selected ? "> " : "  ", NAMES[k], (double)left);
        font_draw_text(r, text, vec2(BAR_X, top - NAME_SIZE - 6.0f), NAME_SIZE, FONT_ALIGN_LEFT, left > 0.0f ? c : color_scale(c, 0.4f));
        renderer_rect(r, vec2(BAR_X + BAR_W * 0.5f, top + BAR_H * 0.5f), BAR_W, BAR_H, TRACK);
        const float share = left / DURATIONS[k];
        if (share > 0.0f) renderer_rect(r, vec2(BAR_X + BAR_W * share * 0.5f, top + BAR_H * 0.5f), BAR_W * share, BAR_H, c);
        if (s->spent_flash[k] > 0.0f) {
            renderer_rect(r, vec2(BAR_X + BAR_W * 0.5f, top + BAR_H * 0.5f), BAR_W, BAR_H, (Color){ c.r, c.g, c.b, 0.5f * s->spent_flash[k] });
        }
    }
    char help[96];
    snprintf(help, sizeof help, "ALT: NEXT EFFECT  FIRE: START OR REFILL  BEGAN %d  REFILLED %d  RAN OUT %d", s->starts, s->refills, s->ends);
    font_draw_text(r, help, vec2((float)GAME_WIDTH * 0.5f, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, HELP);
}

static void lab_effects_bot(const LabEffects *s, Input *in, Uint64 tick)
{
    (void)s;   /* the bot's rhythm needs nothing from the state */
    in->down[ACTION_ALT] = (tick % 70) < 3;     /* the next effect now and then */
    in->down[ACTION_FIRE] = (tick % 70) >= 12 && (tick % 70) < 15;   /* a tap soon after, on the new one; the quicker ones run out between */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(effects, LabEffects, "EFFECTS", "TIMED EFFECTS: START, REFILL AND RUN OUT. ALT: NEXT EFFECT  FIRE: START", "basics", NULL);
