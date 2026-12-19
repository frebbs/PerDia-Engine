/* =============================================================================
 * states/hiscores.c: the high-score tables (M13)
 *
 * One top-10 table at a time: LEFT / RIGHT pick the mode (Classic, Endless,
 * Daily), UP / DOWN the difficulty: twelve tables. Each row: place, initials,
 * score, the wave reached and the craft flown, and after it the game's
 * word for the run's mark, if it has one (GAME_SCORE_MARK_WORD, 0.18: a
 * run flown with help, say). The Daily table is today's
 * only (the day is UTC's, so it is the same day for everyone, unless the game
 * defines GAME_DAILY_LOCAL_DAY: core/game_mode.h).
 *
 * Opened from the title (HIGH SCORES), or by the name entry after a game
 * that made a table: then it opens on that table with the new row lit, and
 * leaving goes back to the game-over screen underneath (FIRE there plays
 * again, Esc goes to the title), the same as when no table was made.
 *
 * What it shows is a table of parts (ui/screen_layout.h; the default:
 * hiscores_layout_default, states/screen_tables.h): the backdrop, the
 * heading and its line, which table and (Daily) whose day as two lines of
 * words, the table itself (a part of this screen's own kind,
 * HISCORES_PART_TABLE, drawn here in the part's box) and the hint.
 * ============================================================================= */

#include "states/state.h"
#include "states/screen_draw.h"     /* what the screens share: the table's opening, the callbacks */
#include "states/screen_tables.h"   /* hiscores_layout_default, HISCORES_PART_TABLE, the lines */
#include "ui/theme.h"   /* the colours by role (engine 0.28) */

#include <stdio.h>    /* snprintf */
#include "core/app.h"
#include "core/config.h"
#include "render/font.h"
#include "render/neon.h"
#include "core/words.h"    /* the game's words for a wave and a craft */
#include "game/ship.h"     /* the craft's name, for the CRAFT column */
#include "game/game_info.h" /* GAME_SCORE_MARK_WORD, if the game marks its scores */
#include "core/tuning.h"   /* tune.*: the tuned numbers */
#include "ui/screen_layout.h"   /* screen_text: words in the theme's face and layer */

#define HEAD_COLOR (ui_theme()->heading)
#define ROW_COLOR  (ui_theme()->row)
#define GOLD       (ui_theme()->best)
#define HINT_COLOR (ui_theme()->hint)
#define EMPTY_COLOR (ui_theme()->empty)

/* The table's part as the default has it: the band a lit row fills across,
 * from the column headings down to under the tenth row. The drawing below
 * is written for this box (its columns are the tuned ones). */
static ScreenPart table_part(void)
{
    const float top = tune.hiscores_head_y, bottom = tune.hiscores_row_y + (float)SCORES_TOP * tune.hiscores_row_step;
    ScreenPart p = screen_part((ScreenPartKind)HISCORES_PART_TABLE, 0, HUD_TOP_LEFT, vec2(tune.hiscores_highlight_x, (top + bottom) * 0.5f), 0.0f);
    p.width = tune.hiscores_highlight_width;
    p.height = bottom - top;
    return p;
}

void hiscores_layout_default(ScreenLayout *l)
{
    screen_layout_clear(l);
    screen_table_add(l, SCREEN_PART_BACKDROP, 0, 0.0f, 0.0f);
    /* The heading a little brighter than the theme's colour (the content's light); its line is not. */
    screen_table_add(l, SCREEN_PART_HEADING, 0, tune.hiscores_heading_y, tune.hiscores_heading_size);
    ScreenPart *p = screen_table_add(l, SCREEN_PART_RULE, 0, tune.hiscores_heading_line_y, 0.0f);
    p->height = tune.hiscores_heading_line_width;
    p->words.lit = false;
    screen_table_add(l, SCREEN_PART_TEXT, HISCORES_TEXT_TABLE, tune.hiscores_table_name_y, tune.hiscores_table_name_size)->words.alpha = 0.85f;
    screen_table_add(l, SCREEN_PART_TEXT, HISCORES_TEXT_DATE, tune.hiscores_date_y, tune.hiscores_date_size)->words.role = SCREEN_ROLE_HINT;
    const ScreenPart table = table_part();
    screen_layout_add(l, &table);
    screen_table_add(l, SCREEN_PART_HINT, 0, tune.hiscores_hint_y, tune.hiscores_hint_size);
}

static void hiscores_enter(App *app)
{
    ScoresScreen *s = &app->screens.scores;
    screen_open(SCREEN_HISCORES, &s->layout, NULL);
    /* A Daily table from yesterday is not today's: start a fresh one. Not
     * right after a game, though: a Daily run that went past midnight was
     * yesterday's run, and its new entry should be shown, not wiped. */
    if (!s->after_game && scores_set_today(&app->scores, app_today())) app_record_progress(app);
    if (!s->after_game) s->highlight = -1;
    app_play_music(app, MUSIC_MENU);
}

static void hiscores_update(App *app, float dt)
{
    (void)dt;
    ScoresScreen *s = &app->screens.scores;
    Input *in = &app->input;
    bool leave = input_pressed(in, ACTION_BACK) || input_pressed(in, ACTION_MENU) || input_confirm_pressed(in);
    if (leave) {
        app_ui_sound(app, SFX_MENU_BACK);   /* every way out of the table is a way back */
        s->after_game = false;
        state_pop(app);   /* to the title, or to the game-over screen */
        return;
    }
    /* Browsing: any change of table drops the highlight (it belongs to one table). */
    int dm = (input_pressed(in, ACTION_MENU_RIGHT) ? 1 : 0) - (input_pressed(in, ACTION_MENU_LEFT) ? 1 : 0);
    int dd = (input_pressed(in, ACTION_DOWN) ? 1 : 0) - (input_pressed(in, ACTION_UP) ? 1 : 0);
    if (dm != 0) {
        s->mode = game_mode_step(s->mode, dm);   /* only the modes the game offers */
        s->highlight = -1;
        app_ui_sound(app, SFX_MENU_MOVE);
    }
    if (dd != 0) {
        s->difficulty = (Difficulty)(((int)s->difficulty + dd + DIFFICULTY_COUNT) % DIFFICULTY_COUNT);
        s->highlight = -1;
        app_ui_sound(app, SFX_MENU_MOVE);
    }
}

/* HISCORES_PART_TABLE: the column headings and the ten places of the table shown. */
static void draw_table(Renderer *r, const App *app)
{
    const ScoresScreen *s = &app->screens.scores;
    char text[96];
    /* Columns (x of each, by alignment). */
    const float x_rank = tune.hiscores_rank_x, x_name = tune.hiscores_name_x, x_score = tune.hiscores_score_x, x_wave = tune.hiscores_wave_x;
    const float head_y = tune.hiscores_head_y, row_y = tune.hiscores_row_y, step = tune.hiscores_row_step, size = tune.hiscores_row_size;
    screen_text(r, GAME_WORD_SCORES_NAME,  vec2(x_name, head_y), tune.hiscores_head_size, FONT_ALIGN_LEFT, HINT_COLOR);
    screen_text(r, GAME_WORD_SCORES_SCORE, vec2(x_score, head_y), tune.hiscores_head_size, FONT_ALIGN_RIGHT, HINT_COLOR);
    screen_text(r, GAME_WORD_WAVE,  vec2(x_wave, head_y), tune.hiscores_head_size, FONT_ALIGN_RIGHT, HINT_COLOR);
    screen_text(r, GAME_WORD_CRAFT, vec2(tune.hiscores_ship_x, head_y), tune.hiscores_head_size, FONT_ALIGN_LEFT, HINT_COLOR);

    const ScoreTable *t = scores_table(&app->scores, s->mode, s->difficulty);
    for (int i = 0; i < SCORES_TOP; i++) {
        float y = row_y + (float)i * step;
        snprintf(text, sizeof text, "%d", i + 1);
        if (i >= t->count) {   /* an empty place */
            screen_text(r, text, vec2(x_rank, y), size, FONT_ALIGN_RIGHT, EMPTY_COLOR);
            screen_text(r, "...", vec2(x_name, y), size, FONT_ALIGN_LEFT, EMPTY_COLOR);
            screen_text(r, "-------", vec2(x_score, y), size, FONT_ALIGN_RIGHT, EMPTY_COLOR);
            continue;
        }
        const ScoreEntry *e = &t->entries[i];
        Color c = (i == 0) ? GOLD : ROW_COLOR;
        if (i == s->highlight) {
            /* The new entry: a glowing band behind it, pulsing. */
            float pulse = 0.5f + 0.5f * SDL_sinf(app->ui_time * tune.hiscores_highlight_pulse_speed);
            renderer_rect(r, vec2(tune.hiscores_highlight_x, y + size * 0.5f), tune.hiscores_highlight_width, step - tune.hiscores_highlight_gap,
                          color_with_alpha(HEAD_COLOR, 0.12f + 0.12f * pulse));
            c = color_scale(GOLD, tune.hiscores_highlight_bright_base + tune.hiscores_highlight_bright_amp * pulse);
        }
        screen_text(r, text, vec2(x_rank, y), size, FONT_ALIGN_RIGHT, c);
        screen_text(r, e->initials, vec2(x_name, y), size, FONT_ALIGN_LEFT, c);
        snprintf(text, sizeof text, "%07d", e->score);
        screen_text(r, text, vec2(x_score, y), size, FONT_ALIGN_RIGHT, c);
        if (e->wave > 0) {
            snprintf(text, sizeof text, "%d", e->wave);
            screen_text(r, text, vec2(x_wave, y), size, FONT_ALIGN_RIGHT, c);
        }
        /* The craft flown. The file's number is checked here (a hand-edited
         * 57 is shown as nothing rather than indexing outside the table). */
        float mark_x = tune.hiscores_ship_x;
        if (e->ship >= 0 && e->ship < SHIP_COUNT) {
            const char *name = ship_def((ShipType)e->ship)->name;
            screen_text(r, name, vec2(tune.hiscores_ship_x, y + size * 0.15f), size * 0.7f, FONT_ALIGN_LEFT, c);
            mark_x += screen_text_width(name, size * 0.7f) + size * 0.7f;
        }
#ifdef GAME_SCORE_MARK_WORD
        /* The run's mark, smaller and dimmer: a note on the entry, not a column of its own. */
        const char *mark = e->mark > 0 ? GAME_SCORE_MARK_WORD(e->mark) : NULL;
        if (mark != NULL) screen_text(r, mark, vec2(mark_x, y + size * 0.25f), size * 0.5f, FONT_ALIGN_LEFT, color_scale(c, 0.7f));
#else
        (void)mark_x;
#endif
    }
}

/* The table's callback for this screen's own kind: written for its default
 * box, shown in the box its part has now. */
static void hiscores_own(Renderer *r, const ScreenPart *part, ScreenBox box, void *user)
{
    const ScreenDraw *d = user;
    if ((int)part->kind != HISCORES_PART_TABLE) return;
    const ScreenPart made = table_part();
    const ScreenFit fit = screen_fit_begin(r, screen_part_box(&made), box);
    draw_table(r, d->app);
    screen_fit_end(r, &fit);
}

static void hiscores_draw(App *app, float alpha)
{
    const ScoresScreen *s = &app->screens.scores;
    /* Which table: "< CLASSIC >   < NORMAL >"; and for the Daily one, whose day. */
    char name[96], day[96];
    snprintf(name, sizeof name, "< %s >      < %s >", game_mode_name(s->mode), difficulty_profile(s->difficulty)->name);
    const int date = app->scores.daily_date;
    snprintf(day, sizeof day, GAME_WORD_SCORES_RUN_OF " %04d-%02d-%02d%s", date / 10000, (date / 100) % 100, date % 100,
             game_mode_daily_local() ? "" : " " GAME_WORD_UTC);

    ScreenDraw draw = { .app = app, .alpha = alpha, .screen = SCREEN_HISCORES };
    const ScreenContent content = {
        .heading = GAME_WORD_HEAD_HISCORES,
        .hint    = GAME_WORD_HINT_HISCORES,
        .words   = { [HISCORES_TEXT_TABLE] = name, [HISCORES_TEXT_DATE] = s->mode == MODE_DAILY ? day : NULL },
        .light   = tune.hiscores_heading_brightness,
        .time    = app->ui_time,
        .draw_backdrop = screen_draw_title_loop,
        .draw_game     = screen_draw_game_part,
        .draw_row      = screen_row_hook(),
        .draw_own      = hiscores_own,
        .user    = &draw,   /* the address of a local: valid until this function returns, which is after the draw */
    };
    screen_layout_draw(&app->renderer, &s->layout, &content);
}

const StateDef STATE_DEF_HISCORES = {
    .name    = "high scores",
    .overlay = false,
    .enter   = hiscores_enter,
    .update  = hiscores_update,
    .draw    = hiscores_draw,
};
