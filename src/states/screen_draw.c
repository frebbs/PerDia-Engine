/* =============================================================================
 * states/screen_draw.c: what the engine's screens share (see screen_draw.h)
 *
 * Small glue between a state, its table of parts and the App: opening a
 * screen's table, the two backdrops, a GAME part, a menu row the game
 * draws, and the helper the default tables are written with.
 * ============================================================================= */

#include "states/screen_draw.h"

#include "core/app.h"
#include "game/game_info.h"   /* GAME_SCREEN_ROW_DRAW, if the game names it */
#include "game/backdrop.h"

void screen_open(ScreenId screen, ScreenLayout *layout, Menu *menu)
{
    app_screen_layout(screen, layout);
    if (menu != NULL) screen_layout_place_menu(layout, menu);
}

void screen_draw_lights(Renderer *r, void *user)
{
    const ScreenDraw *d = user;   /* a void pointer turns back into the type it was made from without a cast */
    backdrop_draw(r, &d->app->art, d->app->ui_ticks, d->alpha, 1.0f, NULL);
}

void screen_draw_title_loop(Renderer *r, void *user)
{
    const ScreenDraw *d = user;
    backdrop_draw_title(r, &d->app->art, d->app->ui_ticks, d->alpha);   /* the title loop under the lights */
    backdrop_draw(r, &d->app->art, d->app->ui_ticks, d->alpha, 1.0f, NULL);
}

void screen_draw_game_part(Renderer *r, int part_id, ScreenBox box, float time, void *user)
{
    const ScreenDraw *d = user;
    app_screen_draw_part(d->app, r, d->screen, part_id, box, time);
}

bool screen_draw_game_row(Renderer *r, const MenuRow *row, float time, void *user)
{
    const ScreenDraw *d = user;
    return app_screen_draw_row(d->app, r, d->screen, row, time);
}

MenuRowDraw screen_row_hook(void)
{
#ifdef GAME_SCREEN_ROW_DRAW
    return screen_draw_game_row;
#else
    return NULL;
#endif
}

ScreenPart *screen_table_add(ScreenLayout *l, ScreenPartKind kind, int id, float y, float size)
{
    static ScreenPart spare;   /* 'static': it outlives the call, so the pointer handed back stays valid */
    const ScreenPart p = screen_part(kind, id, HUD_TOP_CENTRE, vec2(0.0f, y), size);
    const int at = screen_layout_add(l, &p);
    if (at >= 0) return &l->parts[at];
    spare = p;
    return &spare;
}
