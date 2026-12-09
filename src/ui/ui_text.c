/* =============================================================================
 * ui/ui_text.c: the interface's PARAGRAPH: words broken into lines (see ui.h)
 *
 * The other pieces draw one line and shrink it to fit; an explanation on a
 * help page is longer than a row, so it is WRAPPED: broken at spaces into
 * as many lines as the panel's width asks for, however many (a panel made
 * too tall scrolls: ui/ui_scroll.h). Each kind of font has its
 * own pure wrap (render/vecfont.h: vecfont_wrap for the two vector faces,
 * render/sdffont.h: sdffont_wrap for the real font); both give the lines
 * as spans, a start and a length into the caller's text, so nothing is
 * copied or allocated. The paragraph is one box in the panel, as tall as
 * its lines, laid out the same in a tick's pass (where nothing is drawn)
 * as in a frame's: the pieces after it must land in the same place.
 *
 * NO LINE LIMIT, NO ARRAY OF ALL THE LINES. The wraps write at most the
 * spans they are given room for (and count the rest), so a long text is
 * drawn in CHUNKS: the lines of one chunk, then the wrap is started again
 * at the first line of the next. A wrap is greedy from each line's start,
 * so starting it at a line's start gives exactly the lines that followed.
 * A line scrolled out of sight is not drawn (ui_internal_text culls it).
 * ============================================================================= */

#include "ui/ui_internal.h"

#include <SDL3/SDL.h>
#include "render/sdffont.h"
#include "render/vecfont.h"

/* From one line's top to the next, in capitals' heights. */
static const float LINE_STEP = 1.75f;

/* The lines one wrap writes: one chunk of a paragraph. */
enum { CHUNK = 32 };

/* The wrap of the style's face: at most 'max' spans (and CHUNK + 1) written,
 * and how many lines the whole text needs returned. */
static int wrap_all(const Ui *ui, const char *text, float size, float width, SdfSpan *out, int max)
{
    int lines = 0;
    switch (ui->style.face) {
    case UI_FACE_REAL:
    case UI_FACE_REAL_BOLD:
        lines = sdffont_wrap(ui->style.face == UI_FACE_REAL_BOLD ? SDFFONT_SEMIBOLD : SDFFONT_REGULAR, text, size, width,
                             SDFFONT_TABULAR, out, max);
        break;
    default: {
        /* The vector font's spans are the same two ints under another name:
         * they are wrapped into an array of their own type and copied over. */
        VecFontSpan spans[CHUNK + 1];
        const int limit = SDL_min(max, CHUNK + 1);
        const VecFontFace face = ui->style.face == UI_FACE_VECTOR_DISPLAY ? VECFONT_DISPLAY
                               : ui->style.face == UI_FACE_VECTOR_ROUND ? VECFONT_ROUND : VECFONT_READING;
        lines = vecfont_wrap(face, text, size, width, spans, limit);
        for (int i = 0; i < SDL_min(lines, limit); i++) out[i] = (SdfSpan){ spans[i].start, spans[i].length };
        break;
    }
    }
    return lines;
}

int ui_internal_wrap(const Ui *ui, const char *text, float size, float width, SdfSpan *out, int max)
{
    return SDL_min(wrap_all(ui, text, size, width, out, max), max);   /* the wraps return what the whole text needs */
}

int ui_internal_wrap_count(const Ui *ui, const char *text, float size, float width)
{
    return wrap_all(ui, text, size, width, NULL, 0);
}

void ui_paragraph(Ui *ui, const char *text)
{
    if (!ui->panel.open || text == NULL) return;
    ui_internal_count(ui);
    ui_gap(ui, 0.0f);   /* ends a row of columns left unfilled: a paragraph takes whole rows */
    const float size = ui->style.text_body * ui_internal_scale(ui), width = ui_internal_width(ui);
    const int count = ui_internal_wrap_count(ui, text, size, width);   /* how many lines, all of them */
    if (count <= 0) return;
    const float step = size * LINE_STEP;
    const UiRect at = ui_internal_place(ui, step * (float)count);
    if (ui->r == NULL) return;   /* a tick's pass: the box is all the layout needs */
    SdfSpan lines[CHUNK + 1];   /* one chunk, and the start of the next */
    int done = 0, from = 0;     /* lines drawn, and the byte the next chunk starts at */
    while (done < count) {
        const int got = wrap_all(ui, text + from, size, width, lines, CHUNK + 1);
        const int draw = SDL_min(SDL_min(got, CHUNK), count - done);
        for (int i = 0; i < draw; i++) {
            /* Each line's words sit in the middle of its own step. */
            const Vec2 pos = vec2(at.x, at.y + step * (float)(done + i) + (step - size) * 0.5f);
            ui_internal_span(ui, text + from + lines[i].start, lines[i].length, pos, size, FONT_ALIGN_LEFT, ui->style.text);
        }
        done += draw;
        if (got <= CHUNK || draw <= 0) break;
        from += lines[CHUNK].start;   /* the next chunk starts where its first line does */
    }
}
