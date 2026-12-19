/* =============================================================================
 * states/slots.c: the list of save slots (NEW GAME and LOAD)
 *
 * Opened from the title when a game's own row answers FRONT_ROUTE_SLOTS
 * (ui/front_menu.h). The rules and the drawing of the list are
 * ui/slot_list.h's; this state is the glue:
 *
 *   enter    the table of parts (the default below, then the game's
 *            GAME_SCREEN_LAYOUT) and the list told where its rows are
 *   update   slot_list_tick, and the sound that goes with what it says;
 *            a slot chosen asks the game's GAME_SLOTS_CHOSEN to fill the
 *            GameSetup and starts play; BACK returns to the title.
 *            A plain question (list.mode SLOT_LIST_ASK, from FRONT_ROUTE_ASK):
 *            YES pops to the title and takes the question's yes_action as
 *            if its row had been chosen; NO, BACK and Esc pop to the title
 *   draw     the table of parts, its own kind (SLOTS_PART_LIST) drawn by
 *            slot_list_draw
 *
 * The rows are the GAME'S: core/app.h's app_slots_open asks its
 * GAME_SLOTS_OPEN hook for them when the title opens the screen.
 * ============================================================================= */

#include "states/state.h"
#include "states/screen_draw.h"     /* what the screens share: the table's opening, the callbacks */
#include "states/screen_tables.h"   /* slots_layout_default, SLOTS_PART_LIST */

#include "core/app.h"
#include "core/words.h"             /* every word this screen prints (GAME_WORD_*) */
#include "core/tuning.h"            /* tune.*: the heading's tuned places */
#include "ui/slot_list.h"

/* The list's part as the default has it: 980 wide, tall enough for the
 * three slots and the question under them. The box's top-left is where the
 * rows start. */
static ScreenPart list_part(void)
{
    const float wide = 980.0f, top = 250.0f, high = 4.0f * (float)(SLOT_LIST_ROW_H + SLOT_LIST_GAP);
    ScreenPart p = screen_part((ScreenPartKind)SLOTS_PART_LIST, 0, HUD_TOP_LEFT, vec2(((float)1920 - wide) * 0.5f + wide * 0.5f, top + high * 0.5f), 0.0f);
    p.width = wide;
    p.height = high;
    return p;
}

void slots_layout_default(ScreenLayout *l)
{
    screen_layout_clear(l);
    screen_table_add(l, SCREEN_PART_BACKDROP, 0, 0.0f, 0.0f);
    screen_table_add(l, SCREEN_PART_HEADING, 0, tune.hiscores_heading_y, tune.hiscores_heading_size);
    ScreenPart *p = screen_table_add(l, SCREEN_PART_RULE, 0, tune.hiscores_heading_line_y, 0.0f);
    p->height = tune.hiscores_heading_line_width;
    p->words.lit = false;
    screen_table_add(l, SCREEN_PART_TEXT, SLOTS_TEXT_SUB, tune.hiscores_heading_line_y + 40.0f, 28.0f)->words.role = SCREEN_ROLE_SUBTITLE;
    const ScreenPart list = list_part();
    screen_layout_add(l, &list);
    screen_table_add(l, SCREEN_PART_HINT, 0, tune.hiscores_hint_y, tune.hiscores_hint_size);
}

/* Tells the list where the layout's list part puts its rows (the part's
 * box: top-left and width). Called when the screen opens and every tick, so
 * a layout changed in between is followed. */
static void place_list(SlotsScreen *s)
{
    const int at = screen_layout_find(&s->layout, (ScreenPartKind)SLOTS_PART_LIST, -1);
    if (at < 0) {
        slot_list_place(&s->list, (ScreenBox){ 0 });   /* the game took the part away: no rows, no pointer */
        return;
    }
    const ScreenBox b = screen_part_box(&s->layout.parts[at]);
    slot_list_place(&s->list, (ScreenBox){ b.x, b.y, b.w, 0.0f });
}

static void slots_enter(App *app)
{
    SlotsScreen *s = &app->screens.slots;
    screen_open(SCREEN_SLOTS, &s->layout, NULL);
    place_list(s);
    app_play_music(app, MUSIC_MENU);
}

/* Starts play from the row chosen: the game fills the setup, the settings
 * are remembered as the title's PLAY does. */
static void start_chosen(App *app)
{
    SlotsScreen *s = &app->screens.slots;
    GameSetup setup;   /* filled here, changed by the game, copied by world_start */
    app_game_setup(app, &setup);
    app_slots_chosen(s->action, s->list.rows[s->list.chosen].number, s->list.overwrite, &setup);
    app_save(app);
    app_start_setup(app, &setup);
    state_reset(app, STATE_PLAY);
}

static void slots_update(App *app, float dt)
{
    SlotsScreen *s = &app->screens.slots;
    place_list(s);
    switch (slot_list_tick(&s->list, &app->input, dt)) {
    case SLOT_LIST_MOVED:
    case SLOT_LIST_ASKED:
        app_ui_sound(app, SFX_MENU_MOVE);
        break;
    case SLOT_LIST_CHOSEN:
        if (s->list.mode == SLOT_LIST_ASK) {
            const int yes = s->ask.yes_action;   /* copied: the title's route may open this screen again */
            state_pop(app);   /* to the title, which plays the select sound and follows the route */
            title_do_action(app, yes);
            return;
        }
        app_ui_sound(app, SFX_MENU_SELECT);
        start_chosen(app);
        return;   /* the stack has changed */
    case SLOT_LIST_DENIED:
        app_ui_sound(app, SFX_DENIED);
        break;
    case SLOT_LIST_BACK:
        app_ui_sound(app, SFX_MENU_BACK);
        state_pop(app);   /* to the title */
        return;
    case SLOT_LIST_NOTHING:
        break;
    }
}

/* SLOTS_PART_LIST: the rows and the question, where slot_list_place put them. */
static void slots_own(Renderer *r, const ScreenPart *part, ScreenBox box, void *user)
{
    (void)box;   /* the list draws in the box it was placed in: the part's own */
    const ScreenDraw *d = user;
    if ((int)part->kind != SLOTS_PART_LIST) return;
    slot_list_draw(r, &d->app->screens.slots.list, d->app->ui_time);
}

static void slots_draw(App *app, float alpha)
{
    const SlotsScreen *s = &app->screens.slots;
    const bool load = s->list.mode == SLOT_LIST_LOAD, ask = s->list.mode == SLOT_LIST_ASK;
    ScreenDraw draw = { .app = app, .alpha = alpha, .screen = SCREEN_SLOTS };
    const ScreenContent content = {
        .heading = ask ? s->ask.heading : (load ? GAME_WORD_HEAD_SLOTS_LOAD : GAME_WORD_HEAD_SLOTS_NEW),
        .hint    = s->list.confirm ? GAME_WORD_HINT_SLOTS_CONFIRM : GAME_WORD_HINT_SLOTS,
        .words   = { [SLOTS_TEXT_SUB] = ask ? NULL : (load ? GAME_WORD_SUB_SLOTS_LOAD : GAME_WORD_SUB_SLOTS_NEW) },
        .light   = tune.hiscores_heading_brightness,
        .time    = app->ui_time,
        .draw_backdrop = screen_draw_title_loop,
        .draw_game     = screen_draw_game_part,
        .draw_row      = screen_row_hook(),
        .draw_own      = slots_own,
        .user    = &draw,   /* the address of a local: valid until this function returns, which is after the draw */
    };
    screen_layout_draw(&app->renderer, &s->layout, &content);
}

const StateDef STATE_DEF_SLOTS = {
    .name    = "save slots",
    .overlay = false,
    .enter   = slots_enter,
    .update  = slots_update,
    .draw    = slots_draw,
};
