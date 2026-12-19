/* =============================================================================
 * states/state.c: the state stack itself
 * ============================================================================= */

#include "states/state.h"

#include "core/app.h"
#include "core/config.h"
#include "core/tuning.h"   /* tune.*: the tuned numbers */


/* StateId -> its definition. An array of POINTERS to the StateDef structs
 * defined in title.c, play.c, pause.c, settings.c and achievements.c. */
static const StateDef *const DEFS[STATE_COUNT] = {
    [STATE_TITLE]    = &STATE_DEF_TITLE,
    [STATE_PLAY]     = &STATE_DEF_PLAY,
    [STATE_PAUSE]    = &STATE_DEF_PAUSE,
    [STATE_SETTINGS] = &STATE_DEF_SETTINGS,
    [STATE_ACHIEVEMENTS] = &STATE_DEF_ACHIEVEMENTS,
    [STATE_CONTROLS]     = &STATE_DEF_CONTROLS,
    [STATE_ACCESS]       = &STATE_DEF_ACCESS,
    [STATE_LAUNCH]       = &STATE_DEF_LAUNCH,
    [STATE_DEMO]         = &STATE_DEF_DEMO,
    [STATE_NAME_ENTRY]   = &STATE_DEF_NAME_ENTRY,
    [STATE_HISCORES]     = &STATE_DEF_HISCORES,
    [STATE_HOWTO]        = &STATE_DEF_HOWTO,
    [STATE_SLOTS]        = &STATE_DEF_SLOTS,
};

StateId state_top(const StateStack *stack)
{
    return stack->count > 0 ? stack->items[stack->count - 1] : STATE_COUNT;
}

/* Whether screen 'id' draws the title's picture under its menu (the title
 * and the screens opened from it); the other menus draw the backdrop alone. */
static bool shows_title_loop(StateId id)
{
    return id == STATE_TITLE || id == STATE_LAUNCH || id == STATE_ACHIEVEMENTS || id == STATE_HISCORES || id == STATE_HOWTO || id == STATE_SLOTS;
}

static bool is_game(StateId id)
{
    return id == STATE_PLAY || id == STATE_DEMO;
}

ScreenView state_view(const StateStack *stack)
{
    ScreenView v = { .top = STATE_COUNT, .bottom = STATE_COUNT, .shown = STATE_COUNT };
    if (stack->count <= 0) return v;
    v.top    = stack->items[stack->count - 1];
    v.bottom = stack->items[0];
    /* The same walk as state_draw: down from the top while screens are overlays. */
    int first = stack->count - 1;
    while (first > 0 && DEFS[stack->items[first]]->overlay) first--;
    v.shown = stack->items[first];
    v.game_shown       = is_game(v.shown);
    v.backdrop_shown   = !v.game_shown;
    v.title_loop_shown = shows_title_loop(v.shown);
    for (int i = 0; i < stack->count; i++) {
        if (is_game(stack->items[i])) v.game_waiting = true;
    }
    return v;
}

void state_push(App *app, StateId id)
{
    StateStack *s = &app->states;
    if (s->count >= STATE_STACK_MAX) {
        SDL_Log("State stack full; can't push %s", DEFS[id]->name);
        return;
    }
    s->items[s->count++] = id;
    if (!DEFS[id]->overlay) {
        s->fade = 1.0f;     /* a new full screen: fade it in */
    }
    DEFS[id]->enter(app);   /* call through the function pointer */
}

void state_pop(App *app)
{
    StateStack *s = &app->states;
    if (s->count > 0) {
        s->count--;
        /* Closing a full screen (settings, achievements) reveals what was
         * under it: fade that in too. Closing an overlay (pause) doesn't:
         * the game was visible behind it all along. */
        if (!DEFS[s->items[s->count]]->overlay) {   /* items[count] is the state just removed */
            s->fade = 1.0f;
        }
    }
}

void state_reset(App *app, StateId id)
{
    app->states.count = 0;
    state_push(app, id);
}

/* The ScreenId a screen's hooks know 'id' by (ui/screen_layout.h);
 * SCREEN_COUNT for a game and the demo, which are no such screen. */
static ScreenId screen_of(StateId id)
{
    switch (id) {
    case STATE_TITLE:        return SCREEN_TITLE;
    case STATE_LAUNCH:       return SCREEN_LAUNCH;
    case STATE_PAUSE:        return SCREEN_PAUSE;
    case STATE_SETTINGS:     return SCREEN_SETTINGS;
    case STATE_ACCESS:       return SCREEN_ACCESS;
    case STATE_CONTROLS:     return SCREEN_CONTROLS;
    case STATE_HOWTO:        return SCREEN_HOWTO;
    case STATE_HISCORES:     return SCREEN_HISCORES;
    case STATE_ACHIEVEMENTS: return SCREEN_ACHIEVEMENTS;
    case STATE_NAME_ENTRY:   return SCREEN_NAME_ENTRY;
    case STATE_SLOTS:        return SCREEN_SLOTS;
    case STATE_PLAY:
    case STATE_DEMO:
    case STATE_COUNT:        break;
    }
    return SCREEN_COUNT;
}

void state_update(App *app, float dt)
{
    app->states.fade = SDL_max(app->states.fade - dt / tune.screen_fade_time, 0.0f);
    StateId top = state_top(&app->states);
    if (top != STATE_COUNT) {
        DEFS[top]->update(app, dt);
    }
    /* The game's GAME_SCREEN_TICK for the screen on top AFTER the update:
     * a tick that left a screen (PLAY chosen, the demo begun, another
     * opened over it) asks the one it left nothing more. */
    const ScreenId screen = screen_of(state_top(&app->states));
    if (screen != SCREEN_COUNT) app_screen_tick(app, screen);
}

void state_draw(App *app, float alpha)
{
    /* Walk DOWN from the top while states are overlays, to find the lowest
     * state that's visible; then draw from there back UP, so the top state
     * ends up in front. */
    int first = app->states.count - 1;
    while (first > 0 && DEFS[app->states.items[first]]->overlay) {
        first--;
    }
    for (int i = SDL_max(first, 0); i < app->states.count; i++) {
        DEFS[app->states.items[i]]->draw(app, alpha);
    }
    /* The fade: black over everything, its opacity easing out (squared, so
     * it lifts quickly at first and settles gently). */
    float f = app->states.fade;
    if (f > 0.0f) {
        renderer_rect(&app->renderer, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f),
                      (float)GAME_WIDTH, (float)GAME_HEIGHT, (Color){ 0.0f, 0.0f, 0.0f, f * f });
    }
}
