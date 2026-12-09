/* =============================================================================
 * ui/ui_style.c: the interface's three looks, its words and its boxes (see ui.h)
 *
 * The styles are plain values built here. Everything a piece draws goes
 * through this file's few functions, so a piece never names a font or a
 * renderer call: the WORDS through one pair (ui_internal_text to draw,
 * ui_internal_text_width to measure), which is the only place that knows
 * the faces; the BOXES through ui_internal_box and ui_internal_frame.
 * Each drawing function does nothing in a pass with no renderer.
 * ============================================================================= */

#include "ui/ui_internal.h"

#include <SDL3/SDL.h>
#include "render/font.h"
#include "render/layer.h"     /* a round rectangle */
#include "render/sdffont.h"   /* the real font */
#include "render/vecfont.h"

/* The struct has no hidden padding (ui.h says why): one enum, four sizes,
 * eleven colours of four floats, seven more floats, four bools. If a field
 * is added and the sum no longer holds, the build stops here. */
_Static_assert(sizeof(UiStyle) == sizeof(UiFace) + 4 * sizeof(float) + 11 * sizeof(Color) + 7 * sizeof(float) + 4 * sizeof(bool),
               "UiStyle must have no padding: keep its fields 4 bytes wide, the bools in fours");

UiStyle ui_style_neon(void)
{
    UiStyle s;
    SDL_zero(s);
    s.face = UI_FACE_VECTOR_DISPLAY;
    s.text_body = 20.0f;
    s.text_small = 15.0f;
    s.text_heading = 26.0f;
    s.text_title = 26.0f;
    s.text       = (Color){ 0.55f, 0.9f, 1.0f, 1.0f };
    s.dim        = (Color){ 0.3f, 0.6f, 0.8f, 1.0f };
    s.heading    = (Color){ 1.0f, 0.25f, 0.8f, 1.0f };
    s.value      = (Color){ 0.3f, 0.9f, 1.0f, 1.0f };
    s.accent     = (Color){ 1.0f, 0.3f, 0.85f, 1.0f };
    s.warn       = (Color){ 1.0f, 0.55f, 0.1f, 1.0f };
    s.panel      = (Color){ 0.02f, 0.01f, 0.06f, 1.0f };
    s.panel_edge = (Color){ 0.3f, 0.6f, 0.8f, 0.8f };
    s.focus      = (Color){ 1.0f, 0.3f, 0.85f, 1.0f };
    s.bar_fill   = (Color){ 0.3f, 0.9f, 1.0f, 0.75f };
    s.bar_back   = (Color){ 0.12f, 0.18f, 0.25f, 0.8f };
    s.panel_opacity = 0.8f;
    s.padding = 18.0f;
    s.row_gap = 6.0f;
    s.edge_width = 2.0f;
    s.large_scale = 1.25f;
    s.in_scene = true;
    return s;
}

UiStyle ui_style_holo(void)
{
    /* The clean look's sizes, spacing, round panels and layer, in the
     * screens' holographic colours (ui/theme.h's defaults): near-white
     * words with a cyan tint, a quiet cyan-white rule, a pale amber for
     * what is switched on (used sparingly: marks, knobs, what is lit). */
    UiStyle s = ui_style_clean();
    s.text       = (Color){ 0.84f, 0.93f, 1.0f, 1.0f };
    s.dim        = (Color){ 0.52f, 0.64f, 0.74f, 1.0f };
    s.heading    = (Color){ 0.9f, 0.96f, 1.0f, 1.0f };
    s.value      = (Color){ 0.66f, 0.89f, 1.0f, 1.0f };
    s.accent     = (Color){ 1.0f, 0.86f, 0.6f, 1.0f };
    s.warn       = (Color){ 1.0f, 0.5f, 0.32f, 1.0f };
    s.panel      = (Color){ 0.03f, 0.05f, 0.08f, 1.0f };
    s.panel_edge = (Color){ 0.6f, 0.85f, 0.95f, 0.22f };
    s.focus      = (Color){ 0.75f, 0.93f, 1.0f, 1.0f };
    s.bar_fill   = (Color){ 0.6f, 0.85f, 0.95f, 0.85f };
    s.bar_back   = (Color){ 0.55f, 0.7f, 0.8f, 0.14f };
    s.panel_opacity = 0.78f;
    return s;
}

UiStyle ui_style_clean(void)
{
    UiStyle s;
    SDL_zero(s);
    s.face = UI_FACE_REAL;
    s.text_body = 17.0f;
    /* A scale of four sizes, each about an eighth above the one below it
     * (body 17, heading 19, title 21; small 13 for notes and captions),
     * the title in the bold face. Tuned for the look. */
    s.text_small = 13.0f;
    s.text_heading = 19.0f;
    s.text_title = 21.0f;
    s.title_bold = true;
    s.text       = (Color){ 0.9f, 0.92f, 0.95f, 1.0f };
    s.dim        = (Color){ 0.55f, 0.6f, 0.68f, 1.0f };
    s.heading    = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
    s.value      = (Color){ 0.7f, 0.88f, 1.0f, 1.0f };
    s.accent     = (Color){ 0.35f, 0.7f, 1.0f, 1.0f };
    s.warn       = (Color){ 1.0f, 0.7f, 0.3f, 1.0f };
    s.panel      = (Color){ 0.02f, 0.03f, 0.05f, 1.0f };
    s.panel_edge = (Color){ 0.5f, 0.56f, 0.65f, 0.25f };
    s.focus      = (Color){ 0.35f, 0.7f, 1.0f, 1.0f };
    s.bar_fill   = (Color){ 0.35f, 0.7f, 1.0f, 0.9f };
    s.bar_back   = (Color){ 0.5f, 0.56f, 0.65f, 0.18f };
    s.panel_opacity = 0.72f;
    s.padding = 20.0f;
    s.row_gap = 7.0f;
    s.edge_width = 1.0f;
    s.large_scale = 1.25f;
    s.panel_radius = 12.0f;
    s.shadow = 0.5f;
    s.in_scene = false;
    return s;
}

/* ---- Words: the one pair ------------------------------------------------------ */

/* The vector face a style's face is drawn in (a REAL face: only when the
 * renderer has no real font, which a missing GPU object would cause). */
static VecFontFace vector_face(UiFace face)
{
    if (face == UI_FACE_VECTOR_DISPLAY) return VECFONT_DISPLAY;
    return face == UI_FACE_VECTOR_ROUND ? VECFONT_ROUND : VECFONT_READING;
}

/* Is the style's face one of the real font's, and which? */
static bool real_face(UiFace face, SdfFace *out)
{
    if (face != UI_FACE_REAL && face != UI_FACE_REAL_BOLD) return false;
    *out = face == UI_FACE_REAL_BOLD ? SDFFONT_SEMIBOLD : SDFFONT_REGULAR;
    return true;
}

/* The real font's words are drawn with digits of one width, so a number
 * that changes does not make its row shiver. */
static const int REAL_FLAGS = SDFFONT_TABULAR;

float ui_internal_text_width(const Ui *ui, const char *text, float size)
{
    SdfFace real;
    /* Measured from the baked tables: needs no renderer, so a tick's pass
     * lays out exactly as a frame's pass draws. */
    if (real_face(ui->style.face, &real)) return sdffont_text_width(real, text, size, REAL_FLAGS);
    return vecfont_text_width(vector_face(ui->style.face), text, size);
}

void ui_internal_text(Ui *ui, const char *text, Vec2 pos, float size, FontAlign align, Color color, float max_width)
{
    if (ui->r == NULL || text == NULL || text[0] == '\0') return;
    if (ui_internal_culled(ui, pos.y - size, pos.y + size * 1.6f)) return;   /* scrolled out of sight: not drawn (ui_scroll.c) */
    if (max_width > 0.0f) {
        /* The width grows in step with the size, so one division finds the
         * size that just fits; the words stay centred on their row. */
        const float width = ui_internal_text_width(ui, text, size);
        if (width > max_width) {
            const float fit = size * max_width / width;
            pos.y += (size - fit) * 0.5f;
            size = fit;
        }
    }
    SdfFace real;
    if (real_face(ui->style.face, &real) && sdffont_renderer_use(ui->r, real)) {
        sdffont_draw(ui->r, real, text, pos, size, align, REAL_FLAGS, color);
        return;
    }
    font_draw_face_text(ui->r, vector_face(ui->style.face), text, pos, size, align, color);
}

void ui_internal_span(Ui *ui, const char *text, int length, Vec2 pos, float size, FontAlign align, Color color)
{
    if (ui->r == NULL || text == NULL || length <= 0) return;
    /* The drawing calls want a C string, and a span is a piece of the
     * middle of one: it is copied into a small array with a '\0' after it.
     * A longer span is cut (a wrapped line is never this long). */
    char line[256];
    const size_t bytes = SDL_min((size_t)length, sizeof line - 1);
    SDL_memcpy(line, text, bytes);
    line[bytes] = '\0';
    ui_internal_text(ui, line, pos, size, align, color, 0.0f);
}

float ui_internal_text_y(UiRect at, float size)
{
    return at.y + (at.h - size) * 0.5f;
}

Color ui_internal_role(const Ui *ui, UiRole role)
{
    const UiStyle *s = &ui->style;
    switch (role) {
    case UI_ROLE_DIM:     return s->dim;
    case UI_ROLE_HEADING: return s->heading;
    case UI_ROLE_VALUE:   return s->value;
    case UI_ROLE_ACCENT:  return s->accent;
    case UI_ROLE_WARN:    return s->warn;
    case UI_ROLE_TEXT:    break;
    }
    return s->text;   /* UI_ROLE_TEXT, and any number that is no role */
}

/* ---- Boxes -------------------------------------------------------------------- */

void ui_internal_box(Ui *ui, UiRect at, Color color)
{
    if (ui->r == NULL || at.w <= 0.0f || at.h <= 0.0f || color.a <= 0.0f) return;
    if (ui_internal_culled(ui, at.y, at.y + at.h)) return;   /* scrolled out of sight */
    /* renderer_rect takes a rectangle's CENTRE. */
    renderer_rect(ui->r, vec2(at.x + at.w * 0.5f, at.y + at.h * 0.5f), at.w, at.h, color);
}

void ui_internal_round_box(Ui *ui, UiRect at, float radius, Color color)
{
    radius = SDL_min(radius, SDL_min(at.w, at.h) * 0.5f);   /* never rounder than the box is small */
    if (radius <= 0.0f) {
        ui_internal_box(ui, at, color);
        return;
    }
    if (ui->r == NULL || at.w <= 0.0f || at.h <= 0.0f || color.a <= 0.0f) return;
    if (ui_internal_culled(ui, at.y, at.y + at.h)) return;
    renderer_round_rect(ui->r, vec2(at.x + at.w * 0.5f, at.y + at.h * 0.5f), at.w, at.h, radius, color);
}

void ui_internal_frame(Ui *ui, UiRect at, float width, Color color)
{
    if (width <= 0.0f) return;
    /* Never thinner than one unit: a small interface (ui_set_scale 0.5) on a
     * 1080p screen would otherwise draw sub-pixel lines, and some sides of a
     * box would vanish in the rasteriser while others stayed. */
    width = SDL_max(width, 1.0f);
    ui_internal_box(ui, (UiRect){ at.x, at.y, at.w, width }, color);                              /* top */
    ui_internal_box(ui, (UiRect){ at.x, at.y + at.h - width, at.w, width }, color);               /* bottom */
    ui_internal_box(ui, (UiRect){ at.x, at.y + width, width, at.h - 2.0f * width }, color);       /* left */
    ui_internal_box(ui, (UiRect){ at.x + at.w - width, at.y + width, width, at.h - 2.0f * width }, color);   /* right */
}

void ui_internal_back(Ui *ui, UiRect at, const UiTouch *t)
{
    if (ui->disabled) return;   /* a readout has no button-like background and no focus mark */
    const UiStyle *s = &ui->style;
    Color back = s->bar_back;
    if (t->active) back = color_scale(back, 2.2f);
    else if (t->hot) back = color_scale(back, 1.6f);
    /* Round panels, softly round buttons: a third of the panel's radius. */
    ui_internal_round_box(ui, at, s->panel_radius * 0.33f * ui_internal_scale(ui), back);
    if (!t->focus) return;
    /* The focus mark breathes slowly, unless the person asked for no
     * flashing: then it holds still at full strength. */
    const float pulse = ui->reduce_flashing ? 1.0f : 0.8f + 0.2f * SDL_sinf(ui->time * 5.0f);
    ui_internal_frame(ui, at, SDL_max(s->edge_width, 1.0f) * ui_internal_scale(ui), color_scale(s->focus, pulse));
}
