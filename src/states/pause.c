/* =============================================================================
 * states/pause.c: the pause menu (an overlay on top of play)
 *
 * While it's on top of the stack, play doesn't update, so the game is
 * frozen underneath and continues unchanged when this state is popped.
 *
 * What it shows is a table of parts (ui/screen_layout.h; the default:
 * pause_layout_default, states/screen_tables.h): a VEIL that darkens the
 * frozen game, a PANEL, the heading and the menu, with no backdrop of its
 * own. A game's GAME_SCREEN_LAYOUT hook may move them (the menu down one
 * side, the game still seen beside it).
 * ============================================================================= */

#include "states/state.h"
#include "states/screen_draw.h"     /* what the screens share: the table's opening, the callbacks */
#include "states/screen_tables.h"   /* pause_layout_default */

#include "core/app.h"
#include "core/config.h"
#include "core/project.h"   /* project_is_world: a world's way out reads LEAVE */
#include "core/words.h"     /* every word this screen prints (GAME_WORD_*) */
#include "core/tuning.h"   /* tune.*: the tuned numbers */

enum { ITEM_RESUME, ITEM_SETTINGS, ITEM_QUIT, ITEM_COUNT };

void pause_layout_default(ScreenLayout *l)
{
    screen_layout_clear(l);
    /* Darken the frozen game a little, then put the menu on a dark panel
     * with a neon frame, so it reads clearly over the bright field. */
    screen_table_add(l, SCREEN_PART_VEIL, 0, 0.0f, 0.0f);   /* no size: the whole screen, black at half strength */
    const float top = tune.pause_panel_top, bottom = tune.pause_panel_bottom, half_w = tune.pause_panel_half_width;
    ScreenPart *p = screen_table_add(l, SCREEN_PART_PANEL, 0, (top + bottom) * 0.5f, 0.0f);   /* M12: the shared panel; its place is its middle */
    p->width = half_w * 2.0f;
    p->height = bottom - top;
    p->pad = tune.pause_panel_fill_alpha;
    p = screen_table_add(l, SCREEN_PART_HEADING, 0, tune.pause_heading_y, tune.pause_heading_size);
    p->words.lit = false;   /* a steady heading: nothing here pulses */
    screen_table_add(l, SCREEN_PART_MENU, 0, tune.pause_menu_y, 0.0f);   /* plain rows (no width), the standard size and spacing */
}

static void pause_enter(App *app)
{
    menu_init(&app->screens.pause.menu, ITEM_COUNT, ITEM_RESUME);
    screen_open(SCREEN_PAUSE, &app->screens.pause.layout, &app->screens.pause.menu);
    app_ui_sound(app, SFX_PAUSE_OPEN);
}

static void pause_update(App *app, float dt)
{
    Menu *m = &app->screens.pause.menu;
    screen_layout_place_menu(&app->screens.pause.layout, m);   /* the same place the layout draws the rows: the mouse can point at them */
    switch (menu_update(m, &app->input, dt)) {
    case MENU_EVENT_MOVED:
        app_ui_sound(app, SFX_MENU_MOVE);
        break;
    case MENU_EVENT_BACK:
        app_ui_sound(app, SFX_PAUSE_CLOSE);
        state_pop(app);   /* resume */
        return;
    case MENU_EVENT_CONFIRM:
        if (m->selected == ITEM_RESUME) {
            app_ui_sound(app, SFX_PAUSE_CLOSE);
            state_pop(app);
            return;
        }
        app_ui_sound(app, SFX_MENU_SELECT);
        if (m->selected == ITEM_SETTINGS) {
            state_push(app, STATE_SETTINGS);
        } else {
            app_record_progress(app);   /* a quit game's score still counts */
            app_play_left(app, GAME_PLAY_LEFT_TITLE);   /* and the game's files get their last turn before the World is left */
            state_reset(app, STATE_TITLE);
        }
        return;
    case MENU_EVENT_LEFT:
    case MENU_EVENT_RIGHT:
    case MENU_EVENT_NONE:
        break;
    }
}

static void pause_draw(App *app, float alpha)
{
    ScreenDraw draw = { .app = app, .alpha = alpha, .screen = SCREEN_PAUSE };
    const MenuItemView items[ITEM_COUNT] = {
        [ITEM_RESUME]   = { .label = GAME_WORD_ROW_RESUME },
        [ITEM_SETTINGS] = { .label = GAME_WORD_ROW_SETTINGS },
        [ITEM_QUIT]     = { .label = project_is_world() ? GAME_WORD_LEAVE : GAME_WORD_QUIT_TO_TITLE },   /* a world is left, a game quit */
    };
    const ScreenContent content = {
        .heading = GAME_WORD_HEAD_PAUSE,
        .menu    = &app->screens.pause.menu,
        .items   = items,
        .light   = 1.0f,
        .time    = app->ui_time,
        .draw_backdrop = screen_draw_lights,   /* (only if a game adds a BACKDROP part: the default has none) */
        .draw_game     = screen_draw_game_part,
        .draw_row      = screen_row_hook(),
        .user    = &draw,   /* the address of a local: valid until this function returns, which is after the draw */
    };
    screen_layout_draw(&app->renderer, &app->screens.pause.layout, &content);
}

const StateDef STATE_DEF_PAUSE = {
    .name    = "pause",
    .overlay = true,
    .enter   = pause_enter,
    .update  = pause_update,
    .draw    = pause_draw,
};
