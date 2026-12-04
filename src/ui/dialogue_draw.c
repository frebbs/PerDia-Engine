/* =============================================================================
 * ui/dialogue_draw.c: the dialogue box drawn: who speaks, what they say,
 * and the choices when there are some
 *
 * The drawing half of ui/dialogue.h (the rules are in ui/dialogue.c). It
 * only READS the Dialogue, the Script and the config ('const' pointers):
 * drawing can never move a scene on, so a frame may be drawn any number of
 * times between two ticks. It runs after the game's HUD, in SCREEN
 * coordinates (GAME_WIDTH x GAME_HEIGHT game units, core/config.h).
 *
 * THE LAYOUT (dialogue_layout; every size is the config's):
 *
 *     +--------------------------------------------------+  <- top
 *     |  pad                                             |
 *     |  SPEAKER NAME         (display face, name_size)  |
 *     |  line 1 of the page   (reading face, text_size)  |
 *     |  line 2 ...                                      |
 *     |  line 3 ...                                   v  |  <- "go on" marker
 *     |  pad                                             |
 *     +--------------------------------------------------+  <- box_bottom above
 *                                                            the screen's bottom
 *   The box is centred across the screen; its text area is box_width wide
 *   with box_padding on every side. It is tall enough for the name row and
 *   'lines' lines (or every option, if a choice has more), so it keeps one
 *   size from line to line instead of jumping about.
 *
 * TYPING. While a page types, d->reveal counts the characters shown so far,
 * from the page's first character in the line's text. A wrapped line is a
 * list of spans (start, length) into that text, so a span shows the part of
 * it that lies before start-of-page + reveal: the last visible span is cut
 * part way, and later ones are not drawn at all.
 *
 * Nothing here allocates: the spans live in a small local array (on the
 * stack, gone when the function returns), and every string is borrowed from
 * the Script or the config for the length of the call.
 * ============================================================================= */

#include "ui/dialogue.h"

#include <SDL3/SDL.h>   /* SDL_min, SDL_clamp, SDL_fmodf */
#include "render/font.h"
#include "render/neon.h"

/* Shapes, as shares of the text's cap height (pure geometry, not a game's
 * tuning): both markers are MARKER_SIZE tall. */
static const float MARKER_SIZE = 0.6f;
static const float BLINK_ON    = 0.6f;   /* the share of each blink the go-on marker shows */

/* The box's glass and frame. */
static void draw_box(const DialogueLayout *b, const DialogueConfig *cfg, Renderer *r)
{
    neon_panel(r, b->center, b->size, cfg->box, cfg->fill_alpha);
}

/* The speaker's name, top-left, in the speaker's colour. Nothing for "". */
static void draw_name(const DialogueLayout *b, const Dialogue *d, const Script *s, const DialogueConfig *cfg,
                      Renderer *r)
{
    const char *name = dialogue_speaker_name(s, cfg, d->run.speaker);
    if (name[0] == '\0') return;
    font_draw_face_text(r, VECFONT_DISPLAY, name, b->text, cfg->name_size, FONT_ALIGN_LEFT,
                        dialogue_speaker_color(s, cfg, d->run.speaker));
}

/* The "go on" marker: a small downward triangle at the text area's bottom
 * right, blinking cfg->marker_blink times a second. */
static void draw_go_on(const DialogueLayout *b, const DialogueConfig *cfg, Renderer *r, float time)
{
    if (SDL_fmodf(time * cfg->marker_blink, 1.0f) >= BLINK_ON) return;   /* the "off" part */
    const float size = cfg->text_size * MARKER_SIZE;
    const float cx = b->text.x + b->text_w - size * 0.5f;
    const float tip = b->bottom - cfg->box_padding * 0.5f;   /* in the bottom padding */
    const Vec2 pts[3] = { { cx - size * 0.5f, tip - size }, { cx + size * 0.5f, tip - size }, { cx, tip } };
    neon_poly(r, pts, 3, vec2(0.0f, 0.0f), cfg->line_width, cfg->marker);
}

/* SAYING: the current page's lines, typed up to d->reveal characters. */
static void draw_page(const DialogueLayout *b, const Dialogue *d, const Script *s, const DialogueConfig *cfg,
                      Renderer *r, float time)
{
    VecFontSpan spans[DIALOGUE_MAX_SPANS];   /* a local array: dialogue_line_spans writes at most this many */
    int n = dialogue_line_spans(d, s, cfg, spans, DIALOGUE_MAX_SPANS);
    n = SDL_min(n, DIALOGUE_MAX_SPANS);      /* it returns how many the line NEEDS, which may be more */
    const int per = cfg->lines > 0 ? cfg->lines : 1;
    const int first = d->page * per;
    const int last = SDL_min(first + per, n);
    const bool typed = d->reveal >= (float)dialogue_page_chars(d, s, cfg);
    if (first >= 0 && first < last) {
        const char *text = script_run_text(&d->run, s);
        const int reveal_end = spans[first].start + (int)d->reveal;   /* the first character NOT yet shown */
        float y = b->text.y + b->name_h;
        for (int i = first; i < last; i++, y += b->line_h) {
            const int shown = typed ? spans[i].length : SDL_clamp(reveal_end - spans[i].start, 0, spans[i].length);
            if (!typed && reveal_end < spans[i].start) break;   /* this span and the rest are still to come */
            font_draw_face_span(r, VECFONT_READING, text + spans[i].start, shown, vec2(b->text.x, y),
                                cfg->text_size, FONT_ALIGN_LEFT, cfg->text);
        }
    }
    if (typed) draw_go_on(b, cfg, r, time);
}

/* The option marker: a ">" chevron in the indent left of the line whose
 * cap top is at 'y'. */
static void draw_chevron(const DialogueConfig *cfg, Renderer *r, float x, float y)
{
    const float size = cfg->text_size * MARKER_SIZE;
    const float mid = y + cfg->text_size * 0.5f;   /* half the cap height: the line's middle */
    const Vec2 tip = vec2(x + size * 0.5f, mid);
    neon_line(r, vec2(x, mid - size * 0.5f), tip, cfg->line_width, cfg->marker);
    neon_line(r, tip, vec2(x, mid + size * 0.5f), cfg->line_width, cfg->marker);
}

/* CHOOSING: one option a line, the picked one brighter with a chevron. */
static void draw_options(const DialogueLayout *b, const Dialogue *d, const Script *s, const DialogueConfig *cfg,
                         Renderer *r)
{
    float y = b->text.y + b->name_h;
    for (int i = 0; i < d->run.option_count; i++, y += b->line_h) {
        const bool picked = (i == d->cursor);
        if (picked) draw_chevron(cfg, r, b->text.x, y);
        font_draw_face_text(r, VECFONT_READING, script_run_option(&d->run, s, i), vec2(b->text.x + b->indent, y),
                            cfg->text_size, FONT_ALIGN_LEFT, picked ? cfg->option_picked : cfg->option);
    }
}

void dialogue_draw(const Dialogue *d, const Script *s, const DialogueConfig *cfg, Renderer *r, float time)
{
    if (d == NULL || s == NULL || cfg == NULL || !dialogue_showing(d)) return;
    const DialogueLayout b = dialogue_layout(d, cfg);
    draw_box(&b, cfg, r);
    draw_name(&b, d, s, cfg, r);
    if (d->run.state == SCRIPT_STATE_CHOOSING) draw_options(&b, d, s, cfg, r);
    else                                       draw_page(&b, d, s, cfg, r, time);
}
