/* =============================================================================
 * states/name_entry.c: type your initials for a new high score (M13)
 *
 * Pushed by the play state on top of the game-over screen when the game that
 * just ended makes its top-10 table. Three letters, arcade style:
 *
 *   UP / DOWN     change the letter (hold to run through them)
 *   LEFT / RIGHT  move between the letters and OK
 *   CONFIRM       next letter; on OK (or after the third letter) save it
 *   BACK          the previous letter
 *   or just TYPE: a letter or digit key sets the letter and moves on.
 *
 * The score is always kept: there is no "cancel" (BACK only moves back),
 * and last time's initials are filled in, so a returning player just
 * presses confirm. Afterwards the table is shown with the new row lit.
 *
 * What it shows is a table of parts (ui/screen_layout.h; the default:
 * name_entry_layout_default, states/screen_tables.h): the backdrop, the
 * pulsing heading, three lines of words, the letters with their cursor and
 * OK (a part of this screen's own kind, NAME_ENTRY_PART_LETTERS, drawn
 * here in the part's box) and the hint.
 * ============================================================================= */

#include "states/state.h"
#include "states/screen_draw.h"     /* what the screens share: the table's opening, the callbacks */
#include "states/screen_tables.h"   /* name_entry_layout_default, NAME_ENTRY_PART_LETTERS, the lines */
#include "ui/theme.h"   /* the colours by role (engine 0.28) */
#include "core/words.h"   /* the game's words for a wave and a craft */

#include <stdio.h>    /* snprintf */
#include <string.h>
#include "core/app.h"
#include "core/config.h"
#include "render/font.h"
#include "render/neon.h"
#include "core/tuning.h"   /* tune.*: the tuned numbers */
#include "ui/screen_layout.h"   /* screen_text: words in the theme's face and layer */


/* Cursor positions: the letters 0..SCORES_INITIALS-1, then OK. */
enum { CURSOR_OK = SCORES_INITIALS };

#define GOLD         (ui_theme()->best)
#define LETTER_COLOR (ui_theme()->letter)
#define HINT_COLOR   color_with_alpha(ui_theme()->hint, 0.8f)

/* The letters' part as the default table has it: from the first letter's
 * underline to OK's, from the arrow above a letter to the arrow under it.
 * The drawing below is written for this box (its places are the tuned ones). */
static ScreenPart letters_part(void)
{
    const float cx = (float)GAME_WIDTH * 0.5f, gap = tune.name_entry_letter_gap;
    const float left = cx - gap - tune.name_entry_letters_shift - tune.name_entry_underline_half;
    const float right = cx + 2.0f * gap - tune.name_entry_ok_shift + tune.name_entry_ok_underline_half;
    const float top = tune.name_entry_letters_y - tune.name_entry_arrow_tip;
    const float bottom = tune.name_entry_letters_y + tune.name_entry_letter_size + tune.name_entry_underline_gap + tune.name_entry_arrow_tip;
    ScreenPart p = screen_part((ScreenPartKind)NAME_ENTRY_PART_LETTERS, 0, HUD_TOP_LEFT, vec2((left + right) * 0.5f, (top + bottom) * 0.5f), 0.0f);
    p.width = right - left;
    p.height = bottom - top;
    return p;
}

void name_entry_layout_default(ScreenLayout *l)
{
    screen_layout_clear(l);
    /* Its own screen over the calm space backdrop: the game-over text is
     * HDR-bright and glowed through even a 90 % dark veil. */
    screen_table_add(l, SCREEN_PART_BACKDROP, 0, 0.0f, 0.0f);
    screen_table_add(l, SCREEN_PART_HEADING, 0, tune.name_entry_heading_y, tune.name_entry_heading_size)->words.role = SCREEN_ROLE_BEST;   /* gold, pulsing (the content's light) */
    screen_table_add(l, SCREEN_PART_TEXT, NAME_ENTRY_TEXT_RANK, tune.name_entry_rank_y, tune.name_entry_rank_size)->words.role = SCREEN_ROLE_HEADING;
    screen_table_add(l, SCREEN_PART_TEXT, NAME_ENTRY_TEXT_SCORE, tune.name_entry_score_y, tune.name_entry_score_size)->words.role = SCREEN_ROLE_LETTER;
    ScreenPart *p = screen_table_add(l, SCREEN_PART_TEXT, NAME_ENTRY_TEXT_PROMPT, tune.name_entry_prompt_y, tune.name_entry_prompt_size);
    screen_part_set_text(p, GAME_WORD_NAME_PROMPT);   /* words of the part's own */
    p->words.role = SCREEN_ROLE_HINT;
    p->words.alpha = 0.8f;
    const ScreenPart letters = letters_part();
    screen_layout_add(l, &letters);
    screen_table_add(l, SCREEN_PART_HINT, 0, tune.name_entry_hint_y, tune.name_entry_hint_size)->words.alpha = 0.8f;
}

static void name_entry_enter(App *app)
{
    NameEntryScreen *n = &app->screens.name_entry;
    screen_open(SCREEN_NAME_ENTRY, &n->layout, NULL);
    scores_clean_initials(n->initials);
    n->cursor = 0;
    n->time   = 0.0f;
    n->hold   = 0.0f;
    /* Forget any key pressed during the game (Z to fire, A/D to move...):
     * otherwise it would be typed as the first letter (M14 review). */
    input_take_key(&app->input);
    app_ui_sound(app, SFX_ACHIEVEMENT);   /* the jingle: you made the table */
}

/* Moves the letter under the cursor 'delta' places through the alphabet. */
static void cycle_letter(App *app, NameEntryScreen *n, int delta)
{
    if (n->cursor < 0 || n->cursor >= SCORES_INITIALS) return;   /* the cursor is always on a letter */
    const int count = (int)strlen(SCORES_ALPHABET);
    const char *at = strchr(SCORES_ALPHABET, n->initials[n->cursor]);
    int index = (at != NULL) ? (int)(at - SCORES_ALPHABET) : 0;   /* pointer minus pointer = how far apart */
    index = (index + delta + count) % count;
    n->initials[n->cursor] = SCORES_ALPHABET[index];
    app_ui_sound(app, SFX_MENU_MOVE);
}

/* A typed key as a name letter ('A'..'Z', '0'..'9'), or 0 for any other key. */
static char key_letter(SDL_Scancode key)
{
    if (key >= SDL_SCANCODE_A && key <= SDL_SCANCODE_Z) return (char)('A' + (key - SDL_SCANCODE_A));
    if (key >= SDL_SCANCODE_1 && key <= SDL_SCANCODE_9) return (char)('1' + (key - SDL_SCANCODE_1));
    if (key == SDL_SCANCODE_0) return '0';
    return 0;
}

/* Saves the entry and swaps this screen for the table, with the new row lit. */
static void finish(App *app)
{
    NameEntryScreen *n = &app->screens.name_entry;
    int rank = app_submit_score(app, &n->run, n->initials);
    ScoresScreen *s = &app->screens.scores;
    s->mode       = app->world.mode;
    s->difficulty = app->world.difficulty;
    s->highlight  = rank;
    s->after_game = true;
    app_ui_sound(app, SFX_MENU_SELECT);
    state_pop(app);                    /* off the game-over screen... */
    state_push(app, STATE_HISCORES);   /* ...and the table on top of it */
}

static void name_entry_update(App *app, float dt)
{
    NameEntryScreen *n = &app->screens.name_entry;
    Input *in = &app->input;
    n->time += dt;

    /* Typing first. A typed letter is used and NOTHING else this tick: some
     * letters are also action keys (Z confirms, X uses a special), and one
     * key press shouldn't do two things. */
    char typed = key_letter(input_take_key(in));
    if (typed != 0) {
        if (n->cursor == CURSOR_OK) n->cursor = SCORES_INITIALS - 1;   /* typing on OK changes the last letter */
        n->initials[n->cursor] = typed;
        n->cursor++;
        app_ui_sound(app, SFX_MENU_MOVE);
        return;
    }

    if (input_confirm_pressed(in)) {
        if (n->cursor >= CURSOR_OK) {
            finish(app);
            return;
        }
        n->cursor++;   /* the third letter moves on to OK */
        app_ui_sound(app, SFX_MENU_MOVE);
        return;
    }
    if (input_pressed(in, ACTION_BACK) && n->cursor > 0) {
        n->cursor--;
        app_ui_sound(app, SFX_MENU_MOVE);
        return;
    }
    if (input_pressed(in, ACTION_MENU_LEFT) && n->cursor > 0) {
        n->cursor--;
        app_ui_sound(app, SFX_MENU_MOVE);
    }
    if (input_pressed(in, ACTION_MENU_RIGHT) && n->cursor < CURSOR_OK) {
        n->cursor++;
        app_ui_sound(app, SFX_MENU_MOVE);
    }

    /* UP / DOWN change the letter: once on the press, then repeating
     * while held (after a short delay), like holding a key in a text box. */
    int dir = input_down(in, ACTION_UP) ? -1 : input_down(in, ACTION_DOWN) ? 1 : 0;
    if (dir == 0 || n->cursor == CURSOR_OK) {
        n->hold = 0.0f;
        return;
    }
    if (input_pressed(in, ACTION_UP) || input_pressed(in, ACTION_DOWN)) {
        n->hold = 0.0f;
        cycle_letter(app, n, dir);
        return;
    }
    float before = n->hold;
    n->hold += dt;
    if (n->hold >= tune.name_entry_repeat_delay) {
        /* How many repeat steps have passed by now, and by last tick: one
         * letter for each new step (so the speed doesn't depend on dt). The
         * step is never 0: the tuning list's range for it starts at 0.01 s
         * (a division by 0 would give infinity, and turning that into an
         * int is undefined). */
        int steps_now  = (int)((n->hold - tune.name_entry_repeat_delay) / tune.name_entry_repeat_step);
        int steps_then = before < tune.name_entry_repeat_delay ? -1 : (int)((before - tune.name_entry_repeat_delay) / tune.name_entry_repeat_step);
        if (steps_now > steps_then) cycle_letter(app, n, dir);
    }
}

/* The slow pulse of the heading, the chosen letter and OK. */
static float pulse_now(const NameEntryScreen *n)
{
    return tune.name_entry_pulse_base + tune.name_entry_pulse_amp * SDL_sinf(n->time * tune.name_entry_pulse_speed);
}

/* NAME_ENTRY_PART_LETTERS: the letters, the cursor's marks and OK. */
static void draw_letters(Renderer *r, const NameEntryScreen *n)
{
    const float cx = (float)GAME_WIDTH * 0.5f;
    float pulse = pulse_now(n);
    /* The three letters, big, with the chosen one lit and marked by small
     * chevrons above and below ("up / down changes this one"). Text is
     * placed by its TOP edge (screen_text), so 'top' is the letters' top. */
    const float size = tune.name_entry_letter_size, gap = tune.name_entry_letter_gap, top = tune.name_entry_letters_y;
    const float under = top + size + tune.name_entry_underline_gap;   /* the underline */
    for (int i = 0; i < SCORES_INITIALS; i++) {
        float x = cx + ((float)i - 1.0f) * gap - tune.name_entry_letters_shift;
        char letter[2] = { n->initials[i], '\0' };   /* a one-letter string */
        bool on = (i == n->cursor);
        Color c = on ? color_scale(LETTER_COLOR, tune.name_entry_letter_brightness * pulse) : color_with_alpha(LETTER_COLOR, tune.name_entry_letter_dim_alpha);
        screen_text(r, letter, vec2(x, top), size, FONT_ALIGN_CENTER, c);
        neon_line(r, vec2(x - tune.name_entry_underline_half, under), vec2(x + tune.name_entry_underline_half, under), on ? tune.name_entry_underline_width_sel : tune.name_entry_underline_width, c);
        if (on) {
            Color a = color_with_alpha(HINT_COLOR, tune.name_entry_arrow_alpha);
            neon_line(r, vec2(x - tune.name_entry_arrow_half, top - tune.name_entry_arrow_gap), vec2(x, top - tune.name_entry_arrow_tip), tune.name_entry_arrow_width, a);
            neon_line(r, vec2(x, top - tune.name_entry_arrow_tip), vec2(x + tune.name_entry_arrow_half, top - tune.name_entry_arrow_gap), tune.name_entry_arrow_width, a);
            neon_line(r, vec2(x - tune.name_entry_arrow_half, under + tune.name_entry_arrow_gap), vec2(x, under + tune.name_entry_arrow_tip), tune.name_entry_arrow_width, a);
            neon_line(r, vec2(x, under + tune.name_entry_arrow_tip), vec2(x + tune.name_entry_arrow_half, under + tune.name_entry_arrow_gap), tune.name_entry_arrow_width, a);
        }
    }
    bool ok_on = (n->cursor == CURSOR_OK);
    float ok_x = cx + 2.0f * gap - tune.name_entry_ok_shift;
    Color ok = ok_on ? color_scale(GOLD, tune.name_entry_ok_brightness * pulse) : color_with_alpha(GOLD, tune.name_entry_ok_dim_alpha);
    screen_text(r, GAME_WORD_NAME_OK, vec2(ok_x, top + (size - tune.name_entry_ok_size) * 0.5f), tune.name_entry_ok_size, FONT_ALIGN_CENTER, ok);
    if (ok_on) neon_line(r, vec2(ok_x - tune.name_entry_ok_underline_half, under), vec2(ok_x + tune.name_entry_ok_underline_half, under), tune.name_entry_ok_underline_width, ok);
}

/* The table's callback for this screen's own kind: written for its default
 * box, shown in the box its part has now. */
static void name_entry_own(Renderer *r, const ScreenPart *part, ScreenBox box, void *user)
{
    const ScreenDraw *d = user;
    if ((int)part->kind != NAME_ENTRY_PART_LETTERS) return;
    const ScreenPart made = letters_part();
    const ScreenFit fit = screen_fit_begin(r, screen_part_box(&made), box);
    draw_letters(r, &d->app->screens.name_entry);
    screen_fit_end(r, &fit);
}

static void name_entry_draw(App *app, float alpha)
{
    const NameEntryScreen *n = &app->screens.name_entry;
    const World *w = &app->world;
    char rank[96], score[96];
    snprintf(rank, sizeof rank, GAME_WORD_NAME_NUMBER " %d " GAME_WORD_NAME_IN " %s %s", n->rank + 1, game_mode_name(w->mode),
             difficulty_profile(w->difficulty)->name);
    snprintf(score, sizeof score, "%07d   " GAME_WORD_WAVE " %d", n->run.score, n->run.wave);

    ScreenDraw draw = { .app = app, .alpha = alpha, .screen = SCREEN_NAME_ENTRY };
    const ScreenContent content = {
        .heading = GAME_WORD_HEAD_NAME_ENTRY,
        .hint    = GAME_WORD_HINT_NAME_ENTRY,
        .words   = { [NAME_ENTRY_TEXT_RANK] = rank, [NAME_ENTRY_TEXT_SCORE] = score },
        .light   = tune.name_entry_heading_brightness * pulse_now(n),
        .time    = app->ui_time,
        .draw_backdrop = screen_draw_lights,
        .draw_game     = screen_draw_game_part,
        .draw_row      = screen_row_hook(),
        .draw_own      = name_entry_own,
        .user    = &draw,   /* the address of a local: valid until this function returns, which is after the draw */
    };
    screen_layout_draw(&app->renderer, &n->layout, &content);
}

const StateDef STATE_DEF_NAME_ENTRY = {
    .name    = "name entry",
    .overlay = false,  /* a full screen (the game-over screen waits underneath) */
    .enter   = name_entry_enter,
    .update  = name_entry_update,
    .draw    = name_entry_draw,
};
