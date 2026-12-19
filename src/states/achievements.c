/* =============================================================================
 * states/achievements.c: the list of achievements (from the title screen)
 *
 * Shows every achievement with its description and either UNLOCKED, a
 * progress bar (for counts above 1) or LOCKED. The list is longer than the
 * screen, so it SCROLLS: only VISIBLE_ROWS rows are drawn, starting at
 * app->screens.achievements.scroll, and moving the selection past the edge moves
 * that window along. LEFT / RIGHT switch to the STATS page and back.
 *
 * What it shows is a table of parts (ui/screen_layout.h; the default:
 * achievements_layout_default, states/screen_tables.h): the backdrop, the
 * heading, a line of words under it, the hint, and two parts of this
 * screen's own kinds, each drawn here in its part's box and only on its
 * page: the list (ACHIEVEMENTS_PART_LIST) and the stats' two columns
 * (ACHIEVEMENTS_PART_STATS).
 * ============================================================================= */

#include "states/state.h"
#include "states/screen_draw.h"     /* what the screens share: the table's opening, the callbacks */
#include "states/screen_tables.h"   /* achievements_layout_default, the own kinds and the line */
#include "ui/theme.h"   /* the colours by role (engine 0.28) */

#include <stdio.h>   /* snprintf */
#include "core/app.h"
#include "core/config.h"
#include "core/words.h"     /* every word this screen prints (GAME_WORD_*) */
#include "render/font.h"
#include "render/neon.h"
#include "core/tuning.h"   /* tune.*: the tuned numbers */
#include "ui/screen_layout.h"   /* screen_text: words in the theme's face and layer */

enum { VISIBLE_ROWS = 8 };


#define SUB_COLOR   (ui_theme()->subtitle)
#define NAME_ON     (ui_theme()->selected)
#define DESC_ON     (ui_theme()->item)
/* Locked rows are kept dim: neon text is drawn doubled in brightness and
 * blooms, so even a grey-blue reads as "lit" if it's too bright. */
#define LOCKED      (ui_theme()->locked)
#define DONE_COLOR  (ui_theme()->done)
#define BAR_OFF     (ui_theme()->bar_off)
#define BAR_ON      (ui_theme()->value)
#define SELECT      (ui_theme()->selected)

/* The two own parts as the default table has them. The drawing below is
 * written for these boxes (its places are the tuned ones): the list from
 * the arrow above its first row to the arrow under its last, as wide as a
 * row with its icon and its selection frame; the stats' two columns. */
static ScreenPart own_part(int kind)
{
    float left, right, top, bottom;
    if (kind == ACHIEVEMENTS_PART_LIST) {
        const float half = tune.achievements_row_width * 0.5f + tune.achievements_icon_dx + tune.achievements_icon_size * 0.5f;
        left = (float)GAME_WIDTH * 0.5f - half;
        right = (float)GAME_WIDTH * 0.5f + half;
        top = tune.achievements_list_top - tune.achievements_arrow_up_gap - tune.achievements_arrow_height;
        bottom = tune.achievements_list_top + (float)VISIBLE_ROWS * tune.achievements_row_height + tune.achievements_arrow_down_gap + tune.achievements_arrow_height;
    } else {   /* ACHIEVEMENTS_PART_STATS */
        left = tune.achievements_stats_left_x;
        right = tune.achievements_stats_right_x + tune.achievements_stats_col_width;
        top = tune.achievements_stats_top;
        const int stat_rows = (STAT_COUNT + 1) / 2;   /* two columns: half the stats, rounded up */
        bottom = top + (float)stat_rows * tune.achievements_stats_step;
    }
    ScreenPart p = screen_part((ScreenPartKind)kind, 0, HUD_TOP_LEFT, vec2((left + right) * 0.5f, (top + bottom) * 0.5f), 0.0f);
    p.width = right - left;
    p.height = bottom - top;
    return p;
}

void achievements_layout_default(ScreenLayout *l)
{
    screen_layout_clear(l);
    screen_table_add(l, SCREEN_PART_BACKDROP, 0, 0.0f, 0.0f);
    screen_table_add(l, SCREEN_PART_HEADING, 0, tune.achievements_heading_y, tune.achievements_heading_size)->words.lit = false;
    screen_table_add(l, SCREEN_PART_TEXT, ACHIEVEMENTS_TEXT_SUB, tune.achievements_sub_y, tune.achievements_sub_size);
    for (int kind = ACHIEVEMENTS_PART_LIST; kind <= ACHIEVEMENTS_PART_STATS; kind++) {
        const ScreenPart p = own_part(kind);
        screen_layout_add(l, &p);
    }
    screen_table_add(l, SCREEN_PART_HINT, 0, tune.achievements_hint_y, tune.achievements_hint_size);
}

static void achievements_enter(App *app)
{
    menu_init(&app->screens.achievements.menu, app->achievements.count, 0);
    screen_open(SCREEN_ACHIEVEMENTS, &app->screens.achievements.layout, NULL);   /* (no MENU part: the menu only reads the keys) */
    app->screens.achievements.scroll = 0;
    app->screens.achievements.show_stats = false;
}

/* Keeps the selected row inside the visible window. */
static void follow_selection(App *app)
{
    int sel = app->screens.achievements.menu.selected;
    if (sel < app->screens.achievements.scroll) {
        app->screens.achievements.scroll = sel;
    } else if (sel >= app->screens.achievements.scroll + VISIBLE_ROWS) {
        app->screens.achievements.scroll = sel - VISIBLE_ROWS + 1;
    }
}

static void achievements_update(App *app, float dt)
{
    switch (menu_update(&app->screens.achievements.menu, &app->input, dt)) {
    case MENU_EVENT_MOVED:
        app_ui_sound(app, SFX_MENU_MOVE);
        follow_selection(app);
        break;
    case MENU_EVENT_BACK:
    case MENU_EVENT_CONFIRM:
        app_ui_sound(app, SFX_MENU_BACK);   /* OK only leaves too: a way back */
        state_pop(app);
        return;
    case MENU_EVENT_LEFT:
    case MENU_EVENT_RIGHT:
        /* M10: left / right switch between ACHIEVEMENTS and STATS. */
        app->screens.achievements.show_stats = !app->screens.achievements.show_stats;
        app_ui_sound(app, SFX_MENU_MOVE);
        break;
    case MENU_EVENT_NONE:
        break;
    }
}

/* ACHIEVEMENTS_PART_STATS, the STATS page (M10): every lifetime stat, in two columns. */
static void draw_stats(Renderer *r, const App *app)
{
    /* Only the stats shown (a game's records, labelled "", are left out): 'n' counts them. */
    int shown = 0;
    for (int i = 0; i < STAT_COUNT; i++) shown += stats_shown((StatId)i) ? 1 : 0;
    const int per_column = SDL_max(1, (shown + 1) / 2);
    char value[32];
    for (int i = 0, n = 0; i < STAT_COUNT; i++) {
        if (!stats_shown((StatId)i)) continue;
        int   col = n / per_column, row = n % per_column;
        n++;
        float left = (col == 0) ? tune.achievements_stats_left_x : tune.achievements_stats_right_x, right = left + tune.achievements_stats_col_width;
        float y = tune.achievements_stats_top + (float)row * tune.achievements_stats_step;
        stats_value_text(&app->stats, (StatId)i, value, sizeof value);
        screen_text(r, stats_label((StatId)i), vec2(left, y), tune.achievements_stats_size, FONT_ALIGN_LEFT, DESC_ON);
        screen_text(r, value, vec2(right, y), tune.achievements_stats_size, FONT_ALIGN_RIGHT, NAME_ON);
    }
}

/* A small neon triangle pointing up (dir = -1) or down (dir = +1), shown
 * when there are more rows above or below. */
static void draw_arrow(Renderer *r, float cx, float y, float dir)
{
    const Vec2 tri[3] = { { -tune.achievements_arrow_half_width, 0.0f }, { tune.achievements_arrow_half_width, 0.0f }, { 0.0f, tune.achievements_arrow_height * dir } };
    neon_poly(r, tri, 3, vec2(cx, y), tune.achievements_arrow_width, SUB_COLOR);
}

/* One row: name and description on the left, status on the right. */
static void draw_row(Renderer *r, const App *app, int i, float y, bool selected)
{
    const Achievements *a = &app->achievements;
    const AchievementDef *d = &a->defs[i];
    const float cx = (float)GAME_WIDTH * 0.5f;
    const float left = cx - tune.achievements_row_width * 0.5f, right = cx + tune.achievements_row_width * 0.5f;
    bool done = a->unlocked[i];

    const UiTheme *look = ui_theme();
    if (selected && (look->selector == UI_SELECT_HOLO || look->selector == UI_SELECT_BAR)) {
        /* The holographic look: a faint bar in a thin faceted frame, steady. */
        const float hw = tune.achievements_row_width * 0.5f + tune.achievements_select_pad, hh = tune.achievements_row_height * 0.5f - tune.achievements_select_inset;
        const Vec2 mid = vec2(cx, y + tune.achievements_row_height * 0.5f - tune.achievements_select_dy);
        renderer_rect(r, mid, 2.0f * hw, 2.0f * hh, color_with_alpha(look->line, look->line.a * tune.holo_bar_alpha));
        ui_faceted_frame(r, vec2(mid.x - hw, mid.y - hh), vec2(2.0f * hw, 2.0f * hh), look->frame_chamfer, look->line_width, look->line);
    } else if (selected && look->selector == UI_SELECT_CHEVRONS) {
        const float hw = tune.achievements_row_width * 0.5f + tune.achievements_select_pad, hh = tune.achievements_row_height * 0.5f - tune.achievements_select_inset;
        const Vec2 box[4] = { { -hw, -hh }, { hw, -hh }, { hw, hh }, { -hw, hh } };
        float pulse = tune.achievements_select_pulse_base + tune.achievements_select_pulse_amp * SDL_sinf(app->ui_time * tune.achievements_select_pulse_speed);
        neon_poly(r, box, 4, vec2(cx, y + tune.achievements_row_height * 0.5f - tune.achievements_select_dy), tune.achievements_select_width,
                  color_scale(SELECT, pulse));
    }

    /* M12: its icon, left of the name: bright once unlocked, a faint
     * outline while locked. */
    const Texture *icon = (d->icon >= 0 && d->icon < ACH_ICON_COUNT) ? art_get(&app->art, (ArtId)(ART_ICON_KILL + d->icon)) : NULL;
    if (icon != NULL) {
        float k = done ? tune.achievements_icon_bright_on : tune.achievements_icon_bright_off;
        renderer_sprite(r, icon, vec2(left - tune.achievements_icon_dx, y + tune.achievements_row_height * 0.5f - tune.achievements_icon_dy), tune.achievements_icon_size, tune.achievements_icon_size, 0.0f, (Color){ k, k, k, 1.0f });
    }
    screen_text(r, d->name, vec2(left, y + tune.achievements_name_dy), tune.achievements_name_size, FONT_ALIGN_LEFT,
                   done ? NAME_ON : LOCKED);
    screen_text(r, d->desc, vec2(left, y + tune.achievements_desc_dy), tune.achievements_desc_size, FONT_ALIGN_LEFT,
                   done ? DESC_ON : LOCKED);

    if (done) {
        screen_text(r, GAME_WORD_UNLOCKED, vec2(right, y + tune.achievements_status_dy), tune.achievements_status_size, FONT_ALIGN_RIGHT, DONE_COLOR);
    } else if (d->count > 1) {
        /* Progress bar with "57/100" above it. Per-game achievements show
         * no saved progress (it restarts every game). */
        int p = (d->scope == ACH_SCOPE_LIFETIME) ? a->progress[i] : 0;
        char text[32];
        snprintf(text, sizeof text, "%d/%d", p, d->count);
        screen_text(r, text, vec2(right, y + tune.achievements_progress_dy), tune.achievements_progress_size, FONT_ALIGN_RIGHT, DESC_ON);

        float frac = (float)p / (float)d->count;
        float bar_y = y + tune.achievements_bar_dy;
        renderer_rect(r, vec2(right - tune.achievements_bar_width * 0.5f, bar_y), tune.achievements_bar_width, tune.achievements_bar_height, BAR_OFF);
        if (frac > 0.0f) {
            float w = tune.achievements_bar_width * frac;
            renderer_rect(r, vec2(right - tune.achievements_bar_width + w * 0.5f, bar_y), w, tune.achievements_bar_height,
                          color_scale(BAR_ON, tune.achievements_bar_brightness));
        }
    } else {
        screen_text(r, GAME_WORD_LOCKED, vec2(right, y + tune.achievements_status_dy), tune.achievements_status_size, FONT_ALIGN_RIGHT, LOCKED);
    }
}

/* ACHIEVEMENTS_PART_LIST: the rows in view, an arrow where there are more
 * above or below, or the line that says none are loaded. */
static void draw_list(Renderer *r, const App *app)
{
    const Achievements *a = &app->achievements;
    const float cx = (float)GAME_WIDTH * 0.5f;
    if (a->count == 0) {
        screen_text(r, GAME_WORD_ACHIEVEMENTS_NONE, vec2(cx, tune.achievements_empty_y), tune.achievements_empty_size, FONT_ALIGN_CENTER, LOCKED);
    }

    const int count = SDL_min(a->count, (int)SDL_arraysize(a->defs));   /* never past the table */
    const int first = SDL_clamp(app->screens.achievements.scroll, 0, count);
    const int last  = first + SDL_min(VISIBLE_ROWS, count - first);   /* one past the last drawn */
    for (int i = first; i < last; i++) {
        float y = tune.achievements_list_top + (float)(i - first) * tune.achievements_row_height;
        draw_row(r, app, i, y, i == app->screens.achievements.menu.selected);
    }
    if (first > 0) {
        draw_arrow(r, cx, tune.achievements_list_top - tune.achievements_arrow_up_gap, -1.0f);
    }
    if (last < a->count) {
        draw_arrow(r, cx, tune.achievements_list_top + (float)VISIBLE_ROWS * tune.achievements_row_height + tune.achievements_arrow_down_gap, 1.0f);
    }
}

/* The table's callback for this screen's own kinds: each on its own page
 * only, written for its default box and shown in the box its part has now. */
static void achievements_own(Renderer *r, const ScreenPart *part, ScreenBox box, void *user)
{
    const ScreenDraw *d = user;
    const int kind = (int)part->kind;
    const bool stats = d->app->screens.achievements.show_stats;
    if ((kind != ACHIEVEMENTS_PART_LIST && kind != ACHIEVEMENTS_PART_STATS) || stats != (kind == ACHIEVEMENTS_PART_STATS)) return;
    const ScreenPart made = own_part(kind);
    const ScreenFit fit = screen_fit_begin(r, screen_part_box(&made), box);
    if (stats) draw_stats(r, d->app);
    else draw_list(r, d->app);
    screen_fit_end(r, &fit);
}

static void achievements_draw(App *app, float alpha)
{
    const Achievements *a = &app->achievements;
    const bool stats = app->screens.achievements.show_stats;
    char text[96];   /* room for a game's longer words */
    snprintf(text, sizeof text, "%d / %d " GAME_WORD_UNLOCKED "   " GAME_WORD_HEAD_STATS " >", achievements_unlocked_count(a), a->count);

    ScreenDraw draw = { .app = app, .alpha = alpha, .screen = SCREEN_ACHIEVEMENTS };
    const ScreenContent content = {
        .heading = stats ? GAME_WORD_HEAD_STATS : GAME_WORD_HEAD_ACHIEVEMENTS,
        .hint    = stats ? GAME_WORD_HINT_STATS : GAME_WORD_HINT_ACHIEVEMENTS,
        .words   = { [ACHIEVEMENTS_TEXT_SUB] = stats ? "< " GAME_WORD_HEAD_ACHIEVEMENTS : text },
        .light   = 1.0f,
        .time    = app->ui_time,
        .draw_backdrop = screen_draw_title_loop,
        .draw_game     = screen_draw_game_part,
        .draw_row      = screen_row_hook(),
        .draw_own      = achievements_own,
        .user    = &draw,   /* the address of a local: valid until this function returns, which is after the draw */
    };
    screen_layout_draw(&app->renderer, &app->screens.achievements.layout, &content);
}

const StateDef STATE_DEF_ACHIEVEMENTS = {
    .name    = "achievements",
    .overlay = false,
    .enter   = achievements_enter,
    .update  = achievements_update,
    .draw    = achievements_draw,
};
