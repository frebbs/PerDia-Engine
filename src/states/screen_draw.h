/* =============================================================================
 * states/screen_draw.h: what the engine's screens share now that each is a
 * table of parts (ui/screen_layout.h)
 *
 * Every state in states/ that shows a screen does the same three things:
 *   - when it opens, it asks for its table (the default, then the game's
 *     GAME_SCREEN_LAYOUT hook) and tells its Menu where the table's MENU
 *     part puts it: screen_open;
 *   - each tick it tells the Menu again (the pointer's boxes are where the
 *     rows are drawn): ui/screen_layout.h's screen_layout_place_menu;
 *   - to draw, it fills a ScreenContent and hands it the callbacks for what
 *     only the App can draw: the game's backdrop (the menus' lights, or
 *     the title's picture under them) and a GAME part (the game's
 *     GAME_SCREEN_DRAW hook). Those callbacks are here, with the small
 *     ScreenDraw they are handed as their 'user' pointer.
 * screen_table_add is the one-line way the default tables are written
 * (states/screen_tables.h).
 *
 * Engine-only: the .c files of states/ include this; a game does not (its
 * side is game/game_info.h's two hooks and states/screen_tables.h).
 * The pattern: a ScreenDraw lives on the state's draw function's stack for
 * the length of one draw; the callbacks only read it.
 *
 * Example (from states/settings.c):
 *     ScreenDraw draw = { .app = app, .alpha = alpha, .screen = SCREEN_SETTINGS };
 *     const ScreenContent content = {
 *         .heading = "SETTINGS",
 *         .hint    = "LEFT / RIGHT: CHANGE   ESC: BACK",
 *         .menu    = &app->screens.settings.menu,
 *         .items   = items,
 *         .light   = 1.0f,
 *         .time    = app->ui_time,
 *         .draw_backdrop = screen_draw_lights,
 *         .draw_game     = screen_draw_game_part,
 *         .draw_row      = screen_row_hook(),
 *         .user    = &draw,
 *     };
 *     screen_layout_draw(&app->renderer, &app->screens.settings.layout, &content);
 * ============================================================================= */
#pragma once

#include "ui/screen_layout.h"

struct App;   /* core/app.h: only pointers to it here, so its name is enough */

/* What the callbacks below are handed as 'user': whose screen is being
 * drawn. 'more' is the state's own to use (its own kinds' draw_own gets
 * the same pointer). */
typedef struct ScreenDraw {
    struct App *app;      /* BORROWED for the draw */
    float       alpha;    /* this frame's blend between two ticks */
    ScreenId    screen;   /* told to the game's GAME_SCREEN_DRAW hook */
    void       *more;     /* the state's own (BORROWED), or NULL */
} ScreenDraw;

/* Fills '*layout' with 'screen's table (core/app.h's app_screen_layout: the
 * default, then the game's hook) and, if 'menu' is not NULL, tells it
 * where the table's MENU part puts it. Called from a state's 'enter',
 * after menu_init. */
void screen_open(ScreenId screen, ScreenLayout *layout, Menu *menu);

/* ScreenContent.draw_backdrop for a screen over the menus' lights alone
 * (settings, controls, accessibility, the name entry). 'user': a ScreenDraw. */
void screen_draw_lights(Renderer *r, void *user);

/* The same for a screen over the title's picture under the lights (launch,
 * how to play, high scores, achievements). */
void screen_draw_title_loop(Renderer *r, void *user);

/* ScreenContent.draw_game: the game's GAME_SCREEN_DRAW hook draws the part. */
void screen_draw_game_part(Renderer *r, int part_id, ScreenBox box, float time, void *user);

/* ScreenContent.draw_row: the game's GAME_SCREEN_ROW_DRAW hook may draw the
 * row's words (true when it did). */
bool screen_draw_game_row(Renderer *r, const MenuRow *row, float time, void *user);

/* What a state puts in ScreenContent.draw_row: screen_draw_game_row when
 * the game names GAME_SCREEN_ROW_DRAW, NULL when it does not (the menu
 * then never works out a row only to be told the engine draws it). */
MenuRowDraw screen_row_hook(void);

/* Adds to 'l' a part of 'kind' hanging from the top-centre, 'y' down (the
 * way every default screen is laid out: x is the screen's middle), its
 * words 'size' high, and returns it IN THE TABLE for the caller to set
 * more. Never NULL: on a full table it returns a spare part that is not in
 * any table, so the caller's writes are harmless. */
ScreenPart *screen_table_add(ScreenLayout *l, ScreenPartKind kind, int id, float y, float size);
