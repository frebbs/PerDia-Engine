/* =============================================================================
 * ui/ui_text.c: the interface's PARAGRAPH: words broken into lines (see ui.h)
 *
 * The other pieces draw one line and shrink it to fit; an explanation on a
 * help page is longer than a row, so it is WRAPPED: broken at spaces into
 * as many lines as the panel's width asks for. Each kind of font has its
 * own pure wrap (render/vecfont.h: vecfont_wrap for the two vector faces,
 * render/sdffont.h: sdffont_wrap for the real font); both give the lines
 * as spans, a start and a length into the caller's text, so nothing is
 * copied or allocated. The paragraph is one box in the panel, as tall as
 * its lines, laid out the same in a tick's pass (where nothing is drawn)
 * as in a frame's: the pieces after it must land in the same place.
 * ============================================================================= */

#include "ui/ui_internal.h"

#include <SDL3/SDL.h>
#include "render/sdffont.h"
#include "render/vecfont.h"

/* From one line's top to the next, in capitals' heights. */
static const float LINE_STEP = 1.7f;

/* 'text' broken for 'width' in the style's face: at most 'max' lines
 * written to 'out' (the caller's array), the number written returned. */
static int wrap(const Ui *ui, const char *text, float size, float width, SdfSpan *out, int max)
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
        VecFontSpan spans[UI_PARAGRAPH_LINES];
        const int limit = SDL_min(max, UI_PARAGRAPH_LINES);
        const VecFontFace face = ui->style.face == UI_FACE_VECTOR_DISPLAY ? VECFONT_DISPLAY
                               : ui->style.face == UI_FACE_VECTOR_ROUND ? VECFONT_ROUND : VECFONT_READING;
        lines = vecfont_wrap(face, text, size, width, spans, limit);
        for (int i = 0; i < SDL_min(lines, limit); i++) out[i] = (SdfSpan){ spans[i].start, spans[i].length };
        break;
    }
    }
    return SDL_min(lines, max);   /* the wraps return what the whole text needs */
}

void ui_paragraph(Ui *ui, const char *text)
{
    if (!ui->panel.open || text == NULL) return;
    ui_internal_count(ui);
    ui_gap(ui, 0.0f);   /* ends a row of columns left unfilled: a paragraph takes whole rows */
    const float size = ui->style.text_body * ui_internal_scale(ui);
    SdfSpan lines[UI_PARAGRAPH_LINES];
    const int count = wrap(ui, text, size, ui_internal_width(ui), lines, UI_PARAGRAPH_LINES);
    if (count <= 0) return;
    const float step = size * LINE_STEP;
    const UiRect at = ui_internal_place(ui, step * (float)count);
    for (int i = 0; i < count; i++) {
        /* Each line's words sit in the middle of its own step. */
        const Vec2 pos = vec2(at.x, at.y + step * (float)i + (step - size) * 0.5f);
        ui_internal_span(ui, text + lines[i].start, lines[i].length, pos, size, FONT_ALIGN_LEFT, ui->style.text);
    }
}
