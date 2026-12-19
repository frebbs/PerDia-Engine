/* =============================================================================
 * tests/test_screens_pages.c: the screens that are a page to read (how to
 * play, high scores, achievements and stats, the name entry) as tables of
 * parts: THE DEFAULT IS UNCHANGED
 *
 * Headless, for the game this test is built with. The method is
 * tests/screen_test.h's: each screen's drawing as it was written up to
 * engine 0.53, before the screen was a table (ui/screen_layout.h), is
 * copied below as the REFERENCE (its file-level names given a prefix:
 * HO_, HI_, AV_, NE_), and the state's draw must give the same vertices bit
 * for bit, in a handful of cases each (every page, with pictures and
 * without; empty and full tables, a lit row, the Daily table; the list
 * scrolled, the stats; each letter and OK), and the numbers recorded for
 * the starter (re-recorded 2026-12-04 for the lit starter; the table of a
 * game that is not listed is simply not compared). The old drawing copies are
 * kept as they were written: do not bring the references up to date with the engine.
 * ============================================================================= */

#include "screen_test.h"

#include <stdio.h>
#include <string.h>
#include "core/tuning.h"
#include "core/words.h"
#include "game/backdrop.h"
#include "game/ship.h"
#include "render/font.h"
#include "render/neon.h"
#include "states/howto.h"
#include "states/screen_tables.h"
#include "ui/theme.h"

enum { CASES = 6 };   /* cases a screen */
static const Uint64 TICKS[CASES] = { 0, 37, 200, 512, 3000, 70000 };

/* ---- How to play: the reference ------------------------------------------------- */

/* The game's HO_pages (borrowed: a static table in the game's code). */
static const HowtoPage *HO_pages(void)
{
    int count;
    return game_howto_pages(&count);
}

#define HO_HINT_COLOR  color_with_alpha(ui_theme()->hint, 0.8f)

#define HO_TEXT_COLOR  (ui_theme()->text)

#define HO_HEADING     (ui_theme()->heading)

/* A circle of 'radius' round 'c' drawn as a closed outline (a row with 'ring' set). */
static void HO_draw_ring(Renderer *r, Vec2 c, float radius, Color col)
{
    enum { POINTS = 14 };
    Vec2 pts[POINTS];
    for (int i = 0; i < POINTS; i++) {
        const float a = (float)i / (float)POINTS * 2.0f * SDL_PI_F;
        pts[i] = vec2(SDL_cosf(a) * radius, SDL_sinf(a) * radius);
    }
    neon_poly(r, pts, POINTS, c, 2.5f, col);
}

/* The picture of a row whose image is not loaded: the game's vector shape
 * if it draws one (GAME_HOWTO_PICTURE), else a bright dot. */
static void HO_draw_shape(Renderer *r, const HowtoRow *row, Vec2 c, float t)
{
    bool drawn = false;
#ifdef GAME_HOWTO_PICTURE
    drawn = GAME_HOWTO_PICTURE(r, row, c.x, c.y, tune.howto_icon_size, t);
#else
    (void)t;
#endif
    if (!drawn) renderer_glow(r, c, tune.howto_icon_size * 0.3f, color_scale(row->color, 1.6f));
}

/* One row: a dark panel with a coloured accent bar, the sprite in a soft
 * glow of the row's colour, the name over the line of text. A text row (no
 * sprite) has the key on the left and its meaning 'key_column' px further
 * right; 'key' is what goes on the left (its name, or a KEYS row's keys).
 * 'y' is the row's middle; font_draw_text wants the TOP of the letters. */
static void HO_draw_row(Renderer *r, const Art *art, const HowtoRow *row, const char *key, float key_column, float y, float t)
{
    const float left = tune.howto_left, width = (float)GAME_WIDTH - 2.0f * left, h = tune.howto_row_height;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, y), width, h, (Color){ 0.03f, 0.08f, 0.14f, 0.62f });
    renderer_rect(r, vec2(left + 3.0f, y), 6.0f, h, color_scale(row->color, 1.2f));   /* the accent bar */
    if (row->icon >= ART_COUNT) {   /* a text row, or a KEYS row */
        font_draw_text(r, key, vec2(left + 40.0f, y - tune.howto_name_size * 0.5f), tune.howto_name_size, FONT_ALIGN_LEFT, row->color);
        font_draw_text(r, row->text, vec2(left + 40.0f + key_column, y - tune.howto_size * 0.5f), tune.howto_size, FONT_ALIGN_LEFT, HO_TEXT_COLOR);
        return;
    }
    const Vec2 c = vec2(left + 36.0f + tune.howto_icon_size * 0.5f, y);
    renderer_glow(r, c, tune.howto_icon_size * 0.95f, color_with_alpha(row->color, 0.28f + 0.08f * SDL_sinf(t * 2.0f + y * 0.05f)));
    const Texture *tex = art_get(art, row->icon);
    if (tex != NULL) {
        const float fit = tune.howto_icon_size / (float)SDL_max(tex->width, tex->height);
        renderer_sprite(r, tex, c, (float)tex->width * fit, (float)tex->height * fit, 0.0f, row->tint);
    } else {
        HO_draw_shape(r, row, c, t);   /* no art (or GRAPHICS = VECTORS): the game's shape, or a dot */
    }
    if (row->ring) HO_draw_ring(r, c, tune.howto_icon_size * 0.62f, color_scale(row->color, 1.4f));
    const float x = HOWTO_TEXT_X;
    font_draw_text(r, row->name, vec2(x, y - h * 0.5f + 7.0f), tune.howto_name_size, FONT_ALIGN_LEFT, row->color);
    font_draw_text(r, row->text, vec2(x, y + 12.0f), tune.howto_size, FONT_ALIGN_LEFT, HO_TEXT_COLOR);
}

static void HO_howto_draw(App *app, float alpha)
{
    Renderer *r = &app->renderer;
    const HowtoScreen *h = &app->screens.howto;
    const HowtoPage *page = &HO_pages()[h->page];
    const float cx = (float)GAME_WIDTH * 0.5f;
    backdrop_draw_title(r, &app->art, app->ui_ticks, alpha);
    backdrop_draw(r, &app->art, app->ui_ticks, alpha, 1.0f, NULL);
    renderer_rect(r, vec2(cx, (float)GAME_HEIGHT * 0.5f), (float)GAME_WIDTH, (float)GAME_HEIGHT, (Color){ 0.0f, 0.0f, 0.0f, 0.35f });   /* calms the backdrop behind the text */
    font_draw_text(r, "HOW TO PLAY", vec2(cx, tune.howto_heading_y), tune.howto_heading_size, FONT_ALIGN_CENTER, HO_HEADING);
    /* The page: its title in its own colour with a line under it, and what it is about. */
    const float ty = tune.howto_heading_y + tune.howto_heading_size * 1.45f;
    const float tw = font_text_width(page->title, tune.howto_title_size) * 0.5f;
    font_draw_text(r, page->title, vec2(cx, ty), tune.howto_title_size, FONT_ALIGN_CENTER, page->color);
    neon_line(r, vec2(cx - tw - 24.0f, ty + tune.howto_title_size * 1.25f), vec2(cx + tw + 24.0f, ty + tune.howto_title_size * 1.25f), 2.5f, color_scale(page->color, 0.9f));
    font_draw_text(r, page->subtitle, vec2(cx, ty + tune.howto_title_size * 1.6f), tune.howto_size, FONT_ALIGN_CENTER, HO_HINT_COLOR);
    /* Arrows at the sides of the title say there are more HO_pages. */
    font_draw_text(r, "<", vec2(cx - tw - 90.0f, ty), tune.howto_title_size, FONT_ALIGN_CENTER, HO_HINT_COLOR);
    font_draw_text(r, ">", vec2(cx + tw + 90.0f, ty), tune.howto_title_size, FONT_ALIGN_CENTER, HO_HINT_COLOR);
    /* The key column is sized from this page's words as the player's keys
     * are now (a rebinding on the controls screen shows here at once). */
    const float key_column = howto_key_column(&app->input, h->page);
    for (int i = 0; i < howto_line_count(h->page); i++) {
        char key[128];   /* this row's key words, made fresh each frame */
        howto_key_words(&app->input, h->page, i, key, sizeof key);
        HO_draw_row(r, &app->art, &page->rows[i], key, key_column, tune.howto_top + (float)i * tune.howto_step, app->ui_time);
    }
    /* A dot for each page, the current one lit in its colour. */
    for (int p = 0; p < howto_page_count(); p++) {
        const Vec2 d = vec2(cx + ((float)p - (float)(howto_page_count() - 1) * 0.5f) * 34.0f, tune.howto_hint_y - 30.0f);
        renderer_glow(r, d, p == h->page ? 12.0f : 6.0f, p == h->page ? color_scale(page->color, 1.5f) : color_with_alpha(HO_HINT_COLOR, 0.6f));
    }
    font_draw_text(r, "LEFT / RIGHT: PAGE   ESC: BACK", vec2(cx, tune.howto_hint_y), tune.title_hint_size, FONT_ALIGN_CENTER, HO_HINT_COLOR);
}

/* ---- High scores: the reference ------------------------------------------------- */

#define HI_HEAD_COLOR (ui_theme()->heading)

#define HI_SUB_COLOR  color_with_alpha(ui_theme()->subtitle, 0.85f)

#define HI_ROW_COLOR  (ui_theme()->row)

#define HI_GOLD       (ui_theme()->best)

#define HI_HINT_COLOR (ui_theme()->hint)

#define HI_EMPTY_COLOR (ui_theme()->empty)

static void HI_hiscores_draw(App *app, float alpha)
{
    Renderer *r = &app->renderer;
    const ScoresScreen *s = &app->screens.scores;
    const float cx = (float)GAME_WIDTH * 0.5f;
    backdrop_draw_title(r, &app->art, app->ui_ticks, alpha);   /* the title loop under the lights */
    backdrop_draw(r, &app->art, app->ui_ticks, alpha, 1.0f, NULL);

    font_draw_text(r, "HIGH SCORES", vec2(cx, tune.hiscores_heading_y), tune.hiscores_heading_size, FONT_ALIGN_CENTER, color_scale(HI_HEAD_COLOR, tune.hiscores_heading_brightness));
    float w = font_text_width("HIGH SCORES", tune.hiscores_heading_size) * 0.5f;
    neon_line(r, vec2(cx - w, tune.hiscores_heading_line_y), vec2(cx + w, tune.hiscores_heading_line_y), tune.hiscores_heading_line_width, HI_HEAD_COLOR);

    /* Which table: "< CLASSIC >   < NORMAL >". */
    char text[96];
    snprintf(text, sizeof text, "< %s >      < %s >", game_mode_name(s->mode), difficulty_profile(s->difficulty)->name);
    font_draw_text(r, text, vec2(cx, tune.hiscores_table_name_y), tune.hiscores_table_name_size, FONT_ALIGN_CENTER, HI_SUB_COLOR);
    if (s->mode == MODE_DAILY) {
        int date = app->scores.daily_date;
        snprintf(text, sizeof text, "THE RUN OF %04d-%02d-%02d%s", date / 10000, (date / 100) % 100, date % 100,
                 game_mode_daily_local() ? "" : " UTC");
        font_draw_text(r, text, vec2(cx, tune.hiscores_date_y), tune.hiscores_date_size, FONT_ALIGN_CENTER, HI_HINT_COLOR);
    }

    /* Columns (x of each, by alignment). */
    const float x_rank = tune.hiscores_rank_x, x_name = tune.hiscores_name_x, x_score = tune.hiscores_score_x, x_wave = tune.hiscores_wave_x;
    const float head_y = tune.hiscores_head_y, row_y = tune.hiscores_row_y, step = tune.hiscores_row_step, size = tune.hiscores_row_size;
    font_draw_text(r, "NAME",  vec2(x_name, head_y), tune.hiscores_head_size, FONT_ALIGN_LEFT, HI_HINT_COLOR);
    font_draw_text(r, "SCORE", vec2(x_score, head_y), tune.hiscores_head_size, FONT_ALIGN_RIGHT, HI_HINT_COLOR);
    font_draw_text(r, GAME_WORD_WAVE,  vec2(x_wave, head_y), tune.hiscores_head_size, FONT_ALIGN_RIGHT, HI_HINT_COLOR);
    font_draw_text(r, GAME_WORD_CRAFT, vec2(tune.hiscores_ship_x, head_y), tune.hiscores_head_size, FONT_ALIGN_LEFT, HI_HINT_COLOR);

    const ScoreTable *t = scores_table(&app->scores, s->mode, s->difficulty);
    for (int i = 0; i < SCORES_TOP; i++) {
        float y = row_y + (float)i * step;
        snprintf(text, sizeof text, "%d", i + 1);
        if (i >= t->count) {   /* an empty place */
            font_draw_text(r, text, vec2(x_rank, y), size, FONT_ALIGN_RIGHT, HI_EMPTY_COLOR);
            font_draw_text(r, "...", vec2(x_name, y), size, FONT_ALIGN_LEFT, HI_EMPTY_COLOR);
            font_draw_text(r, "-------", vec2(x_score, y), size, FONT_ALIGN_RIGHT, HI_EMPTY_COLOR);
            continue;
        }
        const ScoreEntry *e = &t->entries[i];
        Color c = (i == 0) ? HI_GOLD : HI_ROW_COLOR;
        if (i == s->highlight) {
            /* The new entry: a glowing band behind it, pulsing. */
            float pulse = 0.5f + 0.5f * SDL_sinf(app->ui_time * tune.hiscores_highlight_pulse_speed);
            renderer_rect(r, vec2(tune.hiscores_highlight_x, y + size * 0.5f), tune.hiscores_highlight_width, step - tune.hiscores_highlight_gap,
                          color_with_alpha(HI_HEAD_COLOR, 0.12f + 0.12f * pulse));
            c = color_scale(HI_GOLD, tune.hiscores_highlight_bright_base + tune.hiscores_highlight_bright_amp * pulse);
        }
        font_draw_text(r, text, vec2(x_rank, y), size, FONT_ALIGN_RIGHT, c);
        font_draw_text(r, e->initials, vec2(x_name, y), size, FONT_ALIGN_LEFT, c);
        snprintf(text, sizeof text, "%07d", e->score);
        font_draw_text(r, text, vec2(x_score, y), size, FONT_ALIGN_RIGHT, c);
        if (e->wave > 0) {
            snprintf(text, sizeof text, "%d", e->wave);
            font_draw_text(r, text, vec2(x_wave, y), size, FONT_ALIGN_RIGHT, c);
        }
        /* The craft flown. The file's number is checked here (a hand-edited
         * 57 is shown as nothing rather than indexing outside the table). */
        float mark_x = tune.hiscores_ship_x;
        if (e->ship >= 0 && e->ship < SHIP_COUNT) {
            const char *name = ship_def((ShipType)e->ship)->name;
            font_draw_text(r, name, vec2(tune.hiscores_ship_x, y + size * 0.15f), size * 0.7f, FONT_ALIGN_LEFT, c);
            mark_x += font_text_width(name, size * 0.7f) + size * 0.7f;
        }
#ifdef GAME_SCORE_MARK_WORD
        /* The run's mark, smaller and dimmer: a note on the entry, not a column of its own. */
        const char *mark = e->mark > 0 ? GAME_SCORE_MARK_WORD(e->mark) : NULL;
        if (mark != NULL) font_draw_text(r, mark, vec2(mark_x, y + size * 0.25f), size * 0.5f, FONT_ALIGN_LEFT, color_scale(c, 0.7f));
#else
        (void)mark_x;
#endif
    }

    font_draw_text(r, "LEFT / RIGHT: MODE   UP / DOWN: DIFFICULTY   ESC: BACK", vec2(cx, tune.hiscores_hint_y), tune.hiscores_hint_size,
                   FONT_ALIGN_CENTER, HI_HINT_COLOR);
}

/* ---- Achievements: the reference ------------------------------------------------ */

enum { AV_VISIBLE_ROWS = 8 };

#define AV_HEADING     (ui_theme()->heading)

#define AV_SUB_COLOR   (ui_theme()->subtitle)

#define AV_HINT_COLOR  (ui_theme()->hint)

#define AV_NAME_ON     (ui_theme()->selected)

#define AV_DESC_ON     (ui_theme()->item)

/* Locked rows are kept dim: neon text is drawn doubled in brightness and
 * blooms, so even a grey-blue reads as "lit" if it's too bright. */
#define AV_LOCKED      (ui_theme()->locked)

#define AV_DONE_COLOR  (ui_theme()->done)

#define AV_BAR_OFF     (ui_theme()->bar_off)

#define AV_BAR_ON      (ui_theme()->value)

#define AV_SELECT      (ui_theme()->selected)

/* The STATS page (M10): every lifetime stat, in two columns. */
static void AV_draw_stats(App *app)
{
    Renderer *r = &app->renderer;
    const float cx = (float)GAME_WIDTH * 0.5f;
    font_draw_text(r, "STATS", vec2(cx, tune.achievements_heading_y), tune.achievements_heading_size, FONT_ALIGN_CENTER, AV_HEADING);
    font_draw_text(r, "< ACHIEVEMENTS", vec2(cx, tune.achievements_sub_y), tune.achievements_sub_size, FONT_ALIGN_CENTER, AV_SUB_COLOR);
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
        font_draw_text(r, stats_label((StatId)i), vec2(left, y), tune.achievements_stats_size, FONT_ALIGN_LEFT, AV_DESC_ON);
        font_draw_text(r, value, vec2(right, y), tune.achievements_stats_size, FONT_ALIGN_RIGHT, AV_NAME_ON);
    }
    font_draw_text(r, "LEFT / RIGHT: ACHIEVEMENTS   ESC: BACK", vec2(cx, tune.achievements_hint_y), tune.achievements_hint_size,
                   FONT_ALIGN_CENTER, AV_HINT_COLOR);
}

/* A small neon triangle pointing up (dir = -1) or down (dir = +1), shown
 * when there are more rows above or below. */
static void AV_draw_arrow(Renderer *r, float cx, float y, float dir)
{
    const Vec2 tri[3] = { { -tune.achievements_arrow_half_width, 0.0f }, { tune.achievements_arrow_half_width, 0.0f }, { 0.0f, tune.achievements_arrow_height * dir } };
    neon_poly(r, tri, 3, vec2(cx, y), tune.achievements_arrow_width, AV_SUB_COLOR);
}

/* One row: name and description on the left, status on the right. */
static void AV_draw_row(App *app, int i, float y, bool selected)
{
    Renderer *r = &app->renderer;
    const Achievements *a = &app->achievements;
    const AchievementDef *d = &a->defs[i];
    const float cx = (float)GAME_WIDTH * 0.5f;
    const float left = cx - tune.achievements_row_width * 0.5f, right = cx + tune.achievements_row_width * 0.5f;
    bool done = a->unlocked[i];

    if (selected) {
        const float hw = tune.achievements_row_width * 0.5f + tune.achievements_select_pad, hh = tune.achievements_row_height * 0.5f - tune.achievements_select_inset;
        const Vec2 box[4] = { { -hw, -hh }, { hw, -hh }, { hw, hh }, { -hw, hh } };
        float pulse = tune.achievements_select_pulse_base + tune.achievements_select_pulse_amp * SDL_sinf(app->ui_time * tune.achievements_select_pulse_speed);
        neon_poly(r, box, 4, vec2(cx, y + tune.achievements_row_height * 0.5f - tune.achievements_select_dy), tune.achievements_select_width,
                  color_scale(AV_SELECT, pulse));
    }

    /* M12: its icon, left of the name: bright once unlocked, a faint
     * outline while locked. */
    const Texture *icon = (d->icon >= 0 && d->icon < ACH_ICON_COUNT) ? art_get(&app->art, (ArtId)(ART_ICON_KILL + d->icon)) : NULL;
    if (icon != NULL) {
        float k = done ? tune.achievements_icon_bright_on : tune.achievements_icon_bright_off;
        renderer_sprite(r, icon, vec2(left - tune.achievements_icon_dx, y + tune.achievements_row_height * 0.5f - tune.achievements_icon_dy), tune.achievements_icon_size, tune.achievements_icon_size, 0.0f, (Color){ k, k, k, 1.0f });
    }
    font_draw_text(r, d->name, vec2(left, y + tune.achievements_name_dy), tune.achievements_name_size, FONT_ALIGN_LEFT,
                   done ? AV_NAME_ON : AV_LOCKED);
    font_draw_text(r, d->desc, vec2(left, y + tune.achievements_desc_dy), tune.achievements_desc_size, FONT_ALIGN_LEFT,
                   done ? AV_DESC_ON : AV_LOCKED);

    if (done) {
        font_draw_text(r, "UNLOCKED", vec2(right, y + tune.achievements_status_dy), tune.achievements_status_size, FONT_ALIGN_RIGHT, AV_DONE_COLOR);
    } else if (d->count > 1) {
        /* Progress bar with "57/100" above it. Per-game achievements show
         * no saved progress (it restarts every game). */
        int p = (d->scope == ACH_SCOPE_LIFETIME) ? a->progress[i] : 0;
        char text[32];
        snprintf(text, sizeof text, "%d/%d", p, d->count);
        font_draw_text(r, text, vec2(right, y + tune.achievements_progress_dy), tune.achievements_progress_size, FONT_ALIGN_RIGHT, AV_DESC_ON);

        float frac = (float)p / (float)d->count;
        float bar_y = y + tune.achievements_bar_dy;
        renderer_rect(r, vec2(right - tune.achievements_bar_width * 0.5f, bar_y), tune.achievements_bar_width, tune.achievements_bar_height, AV_BAR_OFF);
        if (frac > 0.0f) {
            float w = tune.achievements_bar_width * frac;
            renderer_rect(r, vec2(right - tune.achievements_bar_width + w * 0.5f, bar_y), w, tune.achievements_bar_height,
                          color_scale(AV_BAR_ON, tune.achievements_bar_brightness));
        }
    } else {
        font_draw_text(r, "LOCKED", vec2(right, y + tune.achievements_status_dy), tune.achievements_status_size, FONT_ALIGN_RIGHT, AV_LOCKED);
    }
}

static void AV_achievements_draw(App *app, float alpha)
{
    (void)alpha;
    Renderer *r = &app->renderer;
    const Achievements *a = &app->achievements;
    const float cx = (float)GAME_WIDTH * 0.5f;

    backdrop_draw_title(r, &app->art, app->ui_ticks, alpha);   /* the title loop under the lights */
    backdrop_draw(r, &app->art, app->ui_ticks, alpha, 1.0f, NULL);
    if (app->screens.achievements.show_stats) {
        AV_draw_stats(app);
        return;
    }

    font_draw_text(r, "ACHIEVEMENTS", vec2(cx, tune.achievements_heading_y), tune.achievements_heading_size, FONT_ALIGN_CENTER, AV_HEADING);
    char text[48];
    snprintf(text, sizeof text, "%d / %d UNLOCKED   STATS >", achievements_unlocked_count(a), a->count);
    font_draw_text(r, text, vec2(cx, tune.achievements_sub_y), tune.achievements_sub_size, FONT_ALIGN_CENTER, AV_SUB_COLOR);

    if (a->count == 0) {
        font_draw_text(r, "NO ACHIEVEMENTS LOADED", vec2(cx, tune.achievements_empty_y), tune.achievements_empty_size, FONT_ALIGN_CENTER, AV_LOCKED);
    }

    int first = app->screens.achievements.scroll;
    int last  = SDL_min(first + AV_VISIBLE_ROWS, a->count);   /* one past the last drawn */
    for (int i = first; i < last; i++) {
        float y = tune.achievements_list_top + (float)(i - first) * tune.achievements_row_height;
        AV_draw_row(app, i, y, i == app->screens.achievements.menu.selected);
    }
    if (first > 0) {
        AV_draw_arrow(r, cx, tune.achievements_list_top - tune.achievements_arrow_up_gap, -1.0f);
    }
    if (last < a->count) {
        AV_draw_arrow(r, cx, tune.achievements_list_top + (float)AV_VISIBLE_ROWS * tune.achievements_row_height + tune.achievements_arrow_down_gap, 1.0f);
    }

    font_draw_text(r, "UP / DOWN: SCROLL   LEFT / RIGHT: STATS   ESC: BACK", vec2(cx, tune.achievements_hint_y), tune.achievements_hint_size,
                   FONT_ALIGN_CENTER, AV_HINT_COLOR);
}

/* ---- Name entry: the reference -------------------------------------------------- */

/* Cursor positions: the letters 0..SCORES_INITIALS-1, then OK. */
enum { NE_CURSOR_OK = SCORES_INITIALS };

#define NE_HEAD_COLOR   (ui_theme()->heading)

#define NE_GOLD         (ui_theme()->best)

#define NE_LETTER_COLOR (ui_theme()->letter)

#define NE_HINT_COLOR   color_with_alpha(ui_theme()->hint, 0.8f)

static void NE_name_entry_draw(App *app, float alpha)
{
    Renderer *r = &app->renderer;
    const NameEntryScreen *n = &app->screens.name_entry;
    const World *w = &app->world;
    const float cx = (float)GAME_WIDTH * 0.5f;

    /* Its own screen over the calm space backdrop: the game-over text is
     * HDR-bright and glowed through even a 90 % dark veil. */
    backdrop_draw(r, &app->art, app->ui_ticks, alpha, 1.0f, NULL);

    float pulse = tune.name_entry_pulse_base + tune.name_entry_pulse_amp * SDL_sinf(n->time * tune.name_entry_pulse_speed);
    font_draw_text(r, "NEW HIGH SCORE", vec2(cx, tune.name_entry_heading_y), tune.name_entry_heading_size, FONT_ALIGN_CENTER, color_scale(NE_GOLD, tune.name_entry_heading_brightness * pulse));
    char line[96];
    snprintf(line, sizeof line, "NUMBER %d IN %s %s", n->rank + 1, game_mode_name(w->mode),
             difficulty_profile(w->difficulty)->name);
    font_draw_text(r, line, vec2(cx, tune.name_entry_rank_y), tune.name_entry_rank_size, FONT_ALIGN_CENTER, NE_HEAD_COLOR);
    snprintf(line, sizeof line, "%07d   " GAME_WORD_WAVE " %d", n->run.score, n->run.wave);   /* (the World's, before the score hooks) */
    font_draw_text(r, line, vec2(cx, tune.name_entry_score_y), tune.name_entry_score_size, FONT_ALIGN_CENTER, NE_LETTER_COLOR);
    font_draw_text(r, "ENTER YOUR INITIALS", vec2(cx, tune.name_entry_prompt_y), tune.name_entry_prompt_size, FONT_ALIGN_CENTER, NE_HINT_COLOR);

    /* The three letters, big, with the chosen one lit and marked by small
     * chevrons above and below ("up / down changes this one"). Text is
     * placed by its TOP edge (font_draw_text), so 'top' is the letters' top. */
    const float size = tune.name_entry_letter_size, gap = tune.name_entry_letter_gap, top = tune.name_entry_letters_y;
    const float under = top + size + tune.name_entry_underline_gap;   /* the underline */
    for (int i = 0; i < SCORES_INITIALS; i++) {
        float x = cx + ((float)i - 1.0f) * gap - tune.name_entry_letters_shift;
        char letter[2] = { n->initials[i], '\0' };   /* a one-letter string */
        bool on = (i == n->cursor);
        Color c = on ? color_scale(NE_LETTER_COLOR, tune.name_entry_letter_brightness * pulse) : color_with_alpha(NE_LETTER_COLOR, tune.name_entry_letter_dim_alpha);
        font_draw_text(r, letter, vec2(x, top), size, FONT_ALIGN_CENTER, c);
        neon_line(r, vec2(x - tune.name_entry_underline_half, under), vec2(x + tune.name_entry_underline_half, under), on ? tune.name_entry_underline_width_sel : tune.name_entry_underline_width, c);
        if (on) {
            Color a = color_with_alpha(NE_HINT_COLOR, tune.name_entry_arrow_alpha);
            neon_line(r, vec2(x - tune.name_entry_arrow_half, top - tune.name_entry_arrow_gap), vec2(x, top - tune.name_entry_arrow_tip), tune.name_entry_arrow_width, a);
            neon_line(r, vec2(x, top - tune.name_entry_arrow_tip), vec2(x + tune.name_entry_arrow_half, top - tune.name_entry_arrow_gap), tune.name_entry_arrow_width, a);
            neon_line(r, vec2(x - tune.name_entry_arrow_half, under + tune.name_entry_arrow_gap), vec2(x, under + tune.name_entry_arrow_tip), tune.name_entry_arrow_width, a);
            neon_line(r, vec2(x, under + tune.name_entry_arrow_tip), vec2(x + tune.name_entry_arrow_half, under + tune.name_entry_arrow_gap), tune.name_entry_arrow_width, a);
        }
    }
    bool ok_on = (n->cursor == NE_CURSOR_OK);
    float ok_x = cx + 2.0f * gap - tune.name_entry_ok_shift;
    Color ok = ok_on ? color_scale(NE_GOLD, tune.name_entry_ok_brightness * pulse) : color_with_alpha(NE_GOLD, tune.name_entry_ok_dim_alpha);
    font_draw_text(r, "OK", vec2(ok_x, top + (size - tune.name_entry_ok_size) * 0.5f), tune.name_entry_ok_size, FONT_ALIGN_CENTER, ok);
    if (ok_on) neon_line(r, vec2(ok_x - tune.name_entry_ok_underline_half, under), vec2(ok_x + tune.name_entry_ok_underline_half, under), tune.name_entry_ok_underline_width, ok);

    font_draw_text(r, "TYPE OR UP / DOWN: LETTER   LEFT / RIGHT: MOVE   ENTER: NEXT / OK   BACKSPACE: BACK",
                   vec2(cx, tune.name_entry_hint_y), tune.name_entry_hint_size, FONT_ALIGN_CENTER, NE_HINT_COLOR);
}

/* ---- RECORDED from the old code (tests/screen_test.h says how; as sums since 2026-12-04) */

static const StRecorded HOWTO_STARTER[] = {
    { 2604, 1, { 2811638.1125, 1758312.1805, 249963.0654, 249963.0654, 295212.9910, 361940.1284, 392288.1940, 226000.1280 } },
    { 5508, 54, { 6508097.2935, 4054731.4707, 528506.4268, 528404.9717, 531325.0516, 592431.1079, 533731.6376, 269937.1108 } },
    { 2604, 1, { 2811638.1125, 1758312.1805, 249963.0654, 249963.0654, 295212.9910, 361940.1284, 392288.1940, 226000.1280 } },
    { 5508, 54, { 6448504.9430, 4083712.6242, 528506.4268, 528404.9717, 531325.0516, 592431.1079, 533731.6376, 270308.5141 } },
    { 2604, 1, { 2811638.1125, 1758312.1805, 249963.0654, 249963.0654, 295212.9910, 361940.1284, 392288.1940, 226000.1280 } },
    { 5508, 54, { 6402779.8107, 3932052.6565, 528506.4268, 528404.9717, 531325.0516, 592431.1079, 533731.6376, 265243.4709 } },
};
static const StGame HOWTO_GAMES[] = {
    { "PERDIA STARTER", HOWTO_STARTER, (int)SDL_arraysize(HOWTO_STARTER) },
};

static const StRecorded HISCORES_STARTER[] = {
    { 2736, 1, { 3824019.6333, 2505487.1926, 262641.9170, 262641.9170, 199794.3360, 300704.5019, 424038.5244, 166640.3173 } },
    { 3486, 1, { 4867587.7881, 2986188.6427, 334643.9111, 334643.9111, 321654.6782, 444204.7884, 534987.9225, 248113.1023 } },
    { 4176, 1, { 5830438.5472, 3603790.6256, 400860.4424, 400860.4424, 455124.1547, 589852.3126, 636502.7767, 324443.7071 } },
    { 3708, 1, { 5212768.6690, 3015110.5589, 355926.9912, 355926.9912, 335296.5514, 461091.2183, 558976.1083, 253963.9782 } },
    { 5082, 1, { 7091601.4695, 4695578.0327, 487816.7256, 487816.7256, 563456.7189, 772359.6056, 833619.5561, 421505.3634 } },
    { 2736, 1, { 3825414.5871, 2505557.8024, 262641.9170, 262641.9170, 199794.3360, 300704.5019, 424038.5244, 166640.3173 } },
};
static const StGame HISCORES_GAMES[] = {
    { "PERDIA STARTER", HISCORES_STARTER, (int)SDL_arraysize(HISCORES_STARTER) },
};

static const StRecorded ACHIEVEMENTS_STARTER[] = {
    { 1872, 1, { 2755878.6876, 1743966.9667, 179629.6484, 179629.6484, 129279.6701, 180898.3868, 255659.7756, 149585.1611 } },
    { 5448, 1, { 6291773.6036, 4961546.0581, 522966.1113, 522966.1113, 307354.1629, 450639.9208, 577628.2143, 492331.2111 } },
    { 5196, 1, { 5928017.2609, 4682515.6275, 498793.3799, 498793.3799, 274055.6144, 399972.8199, 527776.4690, 467806.2136 } },
    { 4722, 1, { 6047831.6486, 3181823.6859, 453276.6768, 453276.6768, 389507.7580, 608971.5608, 801090.8239, 429381.5417 } },
    { 8400, 70, { 9821951.2503, 7279293.6243, 806272.0205, 806142.0342, 545849.8866, 684071.1181, 721714.8045, 533910.5407 } },
    { 4776, 1, { 6202275.0502, 3207530.6163, 458438.6885, 458438.6885, 399974.1552, 611982.2941, 809862.0944, 434553.3788 } },
};
static const StGame ACHIEVEMENTS_GAMES[] = {
    { "PERDIA STARTER", ACHIEVEMENTS_STARTER, (int)SDL_arraysize(ACHIEVEMENTS_STARTER) },
};

static const StRecorded NAME_ENTRY_STARTER[] = {
    { 2886, 1, { 4260458.2336, 2937575.4193, 277021.2334, 277021.2334, 285607.9899, 351150.4548, 433949.2455, 240306.3460 } },
    { 2934, 1, { 4334538.7763, 2952201.3801, 281639.0947, 281639.0947, 306918.1122, 362953.2207, 444489.5844, 245374.8173 } },
    { 2916, 1, { 4324369.6542, 2953729.0944, 279915.7695, 279915.7695, 282751.4244, 347655.6841, 435994.5237, 243218.5756 } },
    { 2886, 1, { 4270885.0867, 2918693.9579, 277021.2334, 277021.2334, 283875.9767, 339706.0607, 427926.4229, 242114.3909 } },
    { 2910, 1, { 4298623.4538, 2950550.1068, 279330.5615, 279330.5615, 300524.6261, 364805.4547, 443164.7820, 242602.7461 } },
    { 2904, 1, { 4298094.7539, 2934087.0367, 278761.3047, 278761.3047, 294995.3560, 348541.7267, 434948.8757, 242522.1854 } },
};
static const StGame NAME_ENTRY_GAMES[] = {
    { "PERDIA STARTER", NAME_ENTRY_STARTER, (int)SDL_arraysize(NAME_ENTRY_STARTER) },
};

/* ---- The cases -------------------------------------------------------------------- */

/* Twelve achievements: single ones, counted ones (a bar), one a game. */
static const char *const DEFS =
    "[a1]\nname = FIRST\ndesc = FIRE ONCE\nevent = shot_fired\n"
    "[a2]\nname = HUNDRED\ndesc = FIRE 100 TIMES\nevent = shot_fired\ncount = 100\n"
    "[a3]\nname = MISSES\ndesc = MISS 5 IN ONE GAME\nevent = shot_missed\ncount = 5\nscope = game\n"
    "[a4]\nname = WAVE THREE\ndesc = REACH WAVE 3\nevent = wave_cleared\nmin_wave = 3\n"
    "[a5]\nname = CLEAN\ndesc = A WAVE WITHOUT A HIT\nevent = wave_cleared\nflawless = 1\n"
    "[a6]\nname = RICH\ndesc = SCORE 500\nevent = score_changed\nmin_score = 500\n"
    "[a7]\nname = SEVEN\ndesc = FIRE 7 TIMES\nevent = shot_fired\ncount = 7\n"
    "[a8]\nname = EIGHT\ndesc = FIRE 8 TIMES\nevent = shot_fired\ncount = 8\n"
    "[a9]\nname = NINE\ndesc = FIRE 9 TIMES\nevent = shot_fired\ncount = 9\n"
    "[a10]\nname = TEN\ndesc = FIRE 10 TIMES\nevent = shot_fired\ncount = 10\n"
    "[a11]\nname = OVER\ndesc = END A GAME\nevent = game_over\n"
    "[a12]\nname = LAST\ndesc = THE LAST ONE\nevent = wave_cleared\nmax_lives = 1\n";

/* Each xx_case(k) puts the App in case k of that screen (after its 'enter'). */

static void howto_case(int k)
{
    st_app.screens.howto.page = k % howto_page_count();
    st_art(k % 2 == 1);
}

/* 'count' scores in the table of 'mode' and 'd', the best first. */
static void fill_table(GameMode mode, Difficulty d, int count)
{
    for (int i = 0; i < count; i++) {
        ScoreEntry e = { .score = 90000 - i * 7001, .wave = i == 2 ? 0 : 12 - i, .ship = i == 4 ? 57 : i % SHIP_COUNT, .mark = i % 3 };
        SDL_snprintf(e.initials, sizeof e.initials, "%c%c%c", 'A' + i, 'Z' - i, '0' + i);
        scores_insert(&st_app.scores, mode, d, &e);
    }
}

static void hiscores_case(int k)
{
    ScoresScreen *s = &st_app.screens.scores;
    scores_clear(&st_app.scores);
    st_app.scores.daily_date = scores_date(2026, 12, 2);   /* a fixed day: the Daily table's line shows it */
    s->mode = MODE_CLASSIC;
    s->difficulty = DIFFICULTY_NORMAL;
    s->highlight = -1;
    switch (k) {
    case 1: fill_table(s->mode, s->difficulty, 3); break;
    case 2: fill_table(s->mode, s->difficulty, 6); s->highlight = 1; break;
    case 3: s->mode = MODE_DAILY; fill_table(s->mode, s->difficulty, 2); s->highlight = 0; break;
    case 4: fill_table(s->mode, s->difficulty, SCORES_TOP); s->highlight = SCORES_TOP - 1; break;
    case 5: s->difficulty = (Difficulty)(DIFFICULTY_COUNT - 1); fill_table(MODE_CLASSIC, DIFFICULTY_NORMAL, 4); break;
    default: break;   /* an empty table */
    }
}

static void achievements_case(int k)
{
    AchievementsScreen *s = &st_app.screens.achievements;
    Achievements *a = &st_app.achievements;
    if (k == 0) {
        achievements_init(a);   /* none loaded */
    } else {
        achievements_parse_defs(a, DEFS);
        a->unlocked[0] = a->unlocked[5] = a->unlocked[10] = true;
        a->progress[1] = 57;
        a->progress[2] = 3;   /* a per-game count: shown as 0 */
        a->progress[8] = 9;
    }
    STATE_DEF_ACHIEVEMENTS.enter(&st_app);   /* the menu's rows are the list's */
    s->show_stats = k == 3 || k == 5;
    s->menu.selected = k == 2 ? 9 : k == 4 ? 3 : 0;
    s->scroll = k == 2 ? 2 : 0;
    st_art(k == 4);
    if (k == 5) {
        GameEvent e = { .type = EVT_SHOT_FIRED };
        for (int i = 0; i < 40; i++) stats_on_event(&st_app.stats, &e);
        stats_add_play_time(&st_app.stats, 3725.0f);
    }
}

static void name_entry_case(int k)
{
    NameEntryScreen *n = &st_app.screens.name_entry;
    World *w = &st_app.world;
    SDL_snprintf(n->initials, sizeof n->initials, "%s", k % 2 == 0 ? "AAA" : "Q7Z");
    n->cursor = k % 4;
    n->rank = k;
    n->time = (float)k * 0.37f;
    n->run = (ScoreEntry){ .score = 1234 * (k + 1), .wave = k + 1 };
    w->mode = MODE_CLASSIC;
    w->difficulty = (Difficulty)(k % DIFFICULTY_COUNT);
}

/* One screen: its state entered, the table checked (tests/screen_test.h),
 * then each case compared with the reference if the table is the default. */
static void run_screen(const StScreen *sc, void (*set)(int), void (*old)(App *, float), const StGame *games, int game_count)
{
    sc->def->enter(&st_app);
    set(1);   /* a case with something on the page */
    const bool is_default = st_table_checks(sc);
    for (int k = 0; k < CASES; k++) {
        set(k);
        if (is_default) {
            CHECK(st_same(sc->name, k, TICKS[k], old, sc->def->draw, st_recorded(games, game_count, k)) > 100);
        } else {   /* the game's own table: it draws, and loses nothing */
            st_clock(TICKS[k]);
            sc->def->draw(&st_app, 0.0f);
            CHECK(renderer_stats(&st_app.renderer).vertices > 100 && renderer_stats(&st_app.renderer).dropped == 0);
        }
    }
    st_art(false);
}

/* How many of the 'n' collected vertices have exactly the colour 'c'. */
static Uint32 vertices_coloured(Uint32 n, Color c)
{
    Uint32 count = 0;
    for (Uint32 i = 0; i < n; i++) {
        const Vertex *v = &st_buffer[i];
        if (v->r == c.r && v->g == c.g && v->b == c.b && v->a == c.a) count++;
    }
    return count;
}

/* The band under a help row is the theme's row_panel role: both looks have
 * the dark blue the rows always lay on, and a theme that changes the role
 * changes every row's band (no colour is left in states/howto.c). */
static void test_howto_row_panel(void)
{
    const Color old_blue = { 0.03f, 0.08f, 0.14f, 0.62f }, own = { 0.31f, 0.17f, 0.05f, 0.59f };
    UiTheme neon, holo, mine;
    ui_theme_neon(&neon);
    ui_theme_defaults(&holo);
    CHECK(same_bytes(&neon.row_panel, &old_blue, sizeof old_blue) && same_bytes(&holo.row_panel, &old_blue, sizeof old_blue));
    STATE_DEF_HOWTO.enter(&st_app);
    if (screen_layout_find(&st_app.screens.howto.layout, (ScreenPartKind)HOWTO_PART_ROWS, -1) < 0 || howto_line_count(0) == 0) return;   /* a game that draws its own help */
    st_clock(TICKS[0]);
    STATE_DEF_HOWTO.draw(&st_app, 0.0f);
    const Uint32 before = vertices_coloured(renderer_stats(&st_app.renderer).vertices, old_blue);
    CHECK(before >= 6u * (Uint32)howto_line_count(0));   /* a rectangle (two triangles) a row at least */
    mine = neon;
    mine.row_panel = own;
    ui_theme_set(&mine);
    st_clock(TICKS[0]);
    STATE_DEF_HOWTO.draw(&st_app, 0.0f);
    const Uint32 n = renderer_stats(&st_app.renderer).vertices;
    CHECK(vertices_coloured(n, own) == before && vertices_coloured(n, old_blue) == 0);
    ui_theme_set(&neon);
}

/* The stats page shows a stat exactly when its label is not "": a game's
 * own (game/stats.def) and the engine's, whose labels are the game's words
 * (GAME_WORD_STAT_*, core/words.h). sizeof of a string literal counts its
 * closing zero byte: 1 for "". */
static void test_stats_labels(void)
{
    static const struct { StatId id; const char *label; size_t size; } ENGINE[] = {
        { STAT_GAMES, GAME_WORD_STAT_GAMES, sizeof GAME_WORD_STAT_GAMES },
        { STAT_GAMES_FINISHED, GAME_WORD_STAT_GAMES_FINISHED, sizeof GAME_WORD_STAT_GAMES_FINISHED },
        { STAT_PLAY_SECONDS, GAME_WORD_STAT_PLAY_TIME, sizeof GAME_WORD_STAT_PLAY_TIME },
        { STAT_TOTAL_SCORE, GAME_WORD_STAT_TOTAL_SCORE, sizeof GAME_WORD_STAT_TOTAL_SCORE },
        { STAT_BEST_SCORE, GAME_WORD_STAT_BEST_SCORE, sizeof GAME_WORD_STAT_BEST_SCORE },
        { STAT_WAVES_CLEARED, GAME_WORD_STAT_WAVES_CLEARED, sizeof GAME_WORD_STAT_WAVES_CLEARED },
        { STAT_BEST_WAVE, GAME_WORD_STAT_BEST_WAVE, sizeof GAME_WORD_STAT_BEST_WAVE },
        { STAT_SHOTS, GAME_WORD_STAT_SHOTS, sizeof GAME_WORD_STAT_SHOTS },
        { STAT_MISSES, GAME_WORD_STAT_ACCURACY, sizeof GAME_WORD_STAT_ACCURACY },
        { STAT_DEATHS, GAME_WORD_STAT_DEATHS, sizeof GAME_WORD_STAT_DEATHS },
        { STAT_BEST_COMBO, GAME_WORD_STAT_BEST_COMBO, sizeof GAME_WORD_STAT_BEST_COMBO },
        { STAT_EXTRA_LIVES, GAME_WORD_STAT_EXTRA_LIVES, sizeof GAME_WORD_STAT_EXTRA_LIVES },
    };
    CHECK(SDL_arraysize(ENGINE) == (size_t)STAT_EXTRA_LIVES + 1);   /* every stat of the engine's has its word */
    for (size_t i = 0; i < SDL_arraysize(ENGINE); i++) {
        CHECK(strcmp(stats_label(ENGINE[i].id), ENGINE[i].label) == 0);
        CHECK(stats_shown(ENGINE[i].id) == (ENGINE[i].size > 1));
    }
    /* A stat off the page is still counted and still in the file. */
    static Stats s;
    stats_init(&s);
    const GameEvent hit = { .type = EVT_PLAYER_HIT };
    stats_on_event(&s, &hit);
    char text[4096];
    CHECK(s.value[STAT_DEATHS] == 1 && stats_format(&s, text, sizeof text) > 0 && strstr(text, "deaths = 1") != NULL);
}

int main(void)
{
    printf("test_screens_pages\n");
    /* The references and recorded drawings below are the neon arcade look
     * (every game's before the holographic HUD): checked in it, whatever
     * the game's own theme (ui/theme.h; test_screen_parts.c checks the
     * holographic look). */
    UiTheme neon;
    ui_theme_neon(&neon);
    ui_theme_set(&neon);
    app_today_set_fixed(20261204);   /* the day the tables were recorded (the Daily draws its date) */
    st_app.unattended = true;   /* no player file is written */
    save_defaults(&st_app.save);
    st_bindings();   /* the how-to pages' KEYS rows say what is bound */
    stats_init(&st_app.stats);
    Screens *s = &st_app.screens;
    const StScreen howto        = { "howto", SCREEN_HOWTO, &STATE_DEF_HOWTO, &s->howto.layout, NULL, howto_layout_default, false };
    const StScreen hiscores     = { "hiscores", SCREEN_HISCORES, &STATE_DEF_HISCORES, &s->scores.layout, NULL, hiscores_layout_default, false };
    const StScreen achievements = { "achievements", SCREEN_ACHIEVEMENTS, &STATE_DEF_ACHIEVEMENTS, &s->achievements.layout, NULL, achievements_layout_default, false };
    const StScreen name_entry   = { "name_entry", SCREEN_NAME_ENTRY, &STATE_DEF_NAME_ENTRY, &s->name_entry.layout, NULL, name_entry_layout_default, false };
    run_screen(&howto, howto_case, HO_howto_draw, HOWTO_GAMES, (int)SDL_arraysize(HOWTO_GAMES));
    test_howto_row_panel();
    test_stats_labels();
    st_app.screens.scores.after_game = true;   /* (so 'enter' leaves the Daily table's day alone) */
    run_screen(&hiscores, hiscores_case, HI_hiscores_draw, HISCORES_GAMES, (int)SDL_arraysize(HISCORES_GAMES));
    run_screen(&achievements, achievements_case, AV_achievements_draw, ACHIEVEMENTS_GAMES, (int)SDL_arraysize(ACHIEVEMENTS_GAMES));
    run_screen(&name_entry, name_entry_case, NE_name_entry_draw, NAME_ENTRY_GAMES, (int)SDL_arraysize(NAME_ENTRY_GAMES));
    return test_finish();
}
