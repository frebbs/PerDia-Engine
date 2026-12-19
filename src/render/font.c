/* =============================================================================
 * render/font.c: drawing the vector font's strokes as neon lines
 *
 * The only part of the vector font that touches the renderer: it asks
 * render/vecfont.c for each glyph's strokes (in grid units), places and
 * scales them, and draws each as a line in the style asked for (FontStyle). The glyphs themselves are the
 * tables in vecfont_glyphs.c and vecfont_glyphs_round.c; measuring and wrapping are in vecfont.c.
 * ============================================================================= */

#include "render/font.h"

#include "render/layer.h"  /* renderer_capsule: a stroke with round ends */
#include "render/neon.h"   /* neon_intensity: a neon tube's brightness */

FontStyle font_style(VecFontFace face, Color color)
{
    return (FontStyle){ .face = face, .color = color };
}

/* How many glyphs of the first 'length' characters take room (control characters take none). */
static int glyph_count(const char *text, int length)
{
    int n = 0;
    for (int i = 0; i < length && text[i] != '\0'; i++) {
        const int ch = (unsigned char)text[i];
        if (ch >= ' ' && ch != 127) n++;
    }
    return n;
}

static float styled_span_width(const char *text, int length, float size, const FontStyle *st)
{
    const int n = glyph_count(text, length);
    return vecfont_span_width(st->face, text, length, size) + (n > 1 ? st->spacing * vecfont_unit(size) * (float)(n - 1) : 0.0f);
}

float font_styled_width(const char *text, float size, const FontStyle *style)
{
    if (text == NULL || style == NULL) return 0.0f;
    return styled_span_width(text, (int)SDL_strlen(text), size, style);
}

/* What one pass over the text needs (the shadow is one pass, the text another). */
typedef struct StyledPass {
    float top, size;       /* the capitals' top and height: the gradient runs between them */
    float thickness, slant;
    Color high, low;       /* the colours at the top and at the baseline, already at their brightness */
    bool  gradient;
    bool  round;           /* round ends (renderer_capsule) in place of square ones */
    Vec2  pivot;           /* the point the whole string turns about (the caller's 'pos') */
    float turn_cos, turn_sin;   /* the string's rotation, worked out once: cos and sin of FontStyle.rotation */
} StyledPass;

/* 'v' turned about the pass's pivot. With y growing DOWN a positive angle
 * turns clockwise on the screen. A zero rotation (cos 1, sin 0) gives 'v'
 * back exactly, so an unrotated string is drawn as it always was. */
static Vec2 styled_turn(const StyledPass *p, Vec2 v)
{
    if (p->turn_sin == 0.0f && p->turn_cos == 1.0f) return v;   /* no rotation: not even a rounding changes it */
    const float dx = v.x - p->pivot.x, dy = v.y - p->pivot.y;
    return vec2(p->pivot.x + dx * p->turn_cos - dy * p->turn_sin, p->pivot.y + dx * p->turn_sin + dy * p->turn_cos);
}

/* One stroke from a to b (already placed, not yet leaned). With a gradient a
 * stroke that climbs is cut into pieces, each in the colour of its middle:
 * a line has one colour, so the pieces are what makes the colour change. */
static void styled_stroke(Renderer *r, const StyledPass *p, Vec2 a, Vec2 b)
{
    const float base = p->top + p->size;   /* the baseline */
    int pieces = 1;
    if (p->gradient) pieces = SDL_clamp((int)SDL_ceilf(SDL_fabsf(b.y - a.y) / (p->size / 3.0f)), 1, 4);
    for (int k = 0; k < pieces; k++) {
        const float t0 = (float)k / (float)pieces, t1 = (float)(k + 1) / (float)pieces;
        Vec2 c = vec2(a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0);
        Vec2 d = vec2(a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1);
        Color color = p->high;
        if (p->gradient) {
            const float t = SDL_clamp(((c.y + d.y) * 0.5f - p->top) / p->size, 0.0f, 1.0f);   /* 0 top, 1 baseline and below */
            color = (Color){ p->high.r + (p->low.r - p->high.r) * t, p->high.g + (p->low.g - p->high.g) * t,
                             p->high.b + (p->low.b - p->high.b) * t, p->high.a + (p->low.a - p->high.a) * t };
        }
        c.x += p->slant * (base - c.y);   /* the lean: more the higher above the baseline */
        d.x += p->slant * (base - d.y);
        c = styled_turn(p, c);   /* last, so the lean turns with the letters */
        d = styled_turn(p, d);
        if (p->round) renderer_capsule(r, c, d, p->thickness, color);
        else renderer_line(r, c, d, p->thickness, color);
    }
}

/* One pass: every glyph's strokes from 'x' on, through styled_stroke. */
static void styled_pass(Renderer *r, const FontStyle *st, const StyledPass *p, const char *text, int length, float x, float y)
{
    const VecFontMetrics *m = vecfont_metrics(st->face);
    const float unit = vecfont_unit(p->size);
    /* One glyph's strokes at a time, into a small array on the stack: it
     * lives until this function returns, and VECFONT_MAX_SEGMENTS is enough
     * for every glyph (tests/test_vecfont.c checks). */
    VecFontSegment segs[VECFONT_MAX_SEGMENTS];
    for (int i = 0; i < length && text[i] != '\0'; i++) {
        /* (unsigned char) first: a plain 'char' can be negative for a
         * non-ASCII byte, and the font draws those as '?'. */
        const int ch = (unsigned char)text[i];
        if (ch < ' ' || ch == 127) {
            continue;   /* a control character: no glyph, no width, no gap */
        }
        const int n = SDL_min(vecfont_glyph_strokes(st->face, ch, segs, VECFONT_MAX_SEGMENTS), VECFONT_MAX_SEGMENTS);
        for (int s = 0; s < n; s++) {
            styled_stroke(r, p, vec2(x + segs[s].x1 * unit, y + segs[s].y1 * unit), vec2(x + segs[s].x2 * unit, y + segs[s].y2 * unit));
        }
        x += (vecfont_glyph_width(st->face, ch) + m->gap + st->spacing) * unit;
    }
}

void font_draw_styled_span(Renderer *r, const char *text, int length, Vec2 pos, float size, FontAlign align,
                           const FontStyle *st)
{
    if (text == NULL || st == NULL) {
        return;
    }
    const VecFontMetrics *m = vecfont_metrics(st->face);
    const float weight = st->weight > 0.0f ? st->weight : 1.0f;
    /* The brightness: the style's, or the usual. In the scene that is a
     * neon tube's (the bloom makes it glow); in an interface layer nothing
     * blooms, and a colour above 1 would only be cut off at white. */
    const float glow = st->glow > 0.0f ? st->glow : neon_intensity(r);
    float x = pos.x;
    if (align == FONT_ALIGN_CENTER) {
        x -= styled_span_width(text, length, size, st) * 0.5f;
    } else if (align == FONT_ALIGN_RIGHT) {
        x -= styled_span_width(text, length, size, st);
    }
    StyledPass p = { .top = pos.y, .size = size, .slant = st->slant, .round = st->round,
                     .thickness = SDL_max(m->stroke_min, vecfont_unit(size) * m->stroke) * weight,
                     .pivot = pos, .turn_cos = SDL_cosf(st->rotation), .turn_sin = SDL_sinf(st->rotation) };
    if (st->shadow.a > 0.0f) {   /* first, so the text lies over it; never brightened: a shadow does not glow */
        const bool given = st->shadow_offset.x != 0.0f || st->shadow_offset.y != 0.0f;
        const Vec2 off = given ? vec2_scale(st->shadow_offset, size) : vec2(0.07f * size, 0.07f * size);
        p.top = pos.y + off.y;
        p.high = p.low = st->shadow;
        styled_pass(r, st, &p, text, length, x + off.x, pos.y + off.y);
        p.top = pos.y;
    }
    p.gradient = st->color_low.a > 0.0f;
    p.high = color_scale(st->color, glow);
    p.low = color_scale(st->color_low, glow);
    styled_pass(r, st, &p, text, length, x, pos.y);
}

void font_draw_styled(Renderer *r, const char *text, Vec2 pos, float size, FontAlign align, const FontStyle *style)
{
    if (text == NULL) {
        return;
    }
    font_draw_styled_span(r, text, (int)SDL_strlen(text), pos, size, align, style);
}

void font_draw_face_span(Renderer *r, VecFontFace face, const char *text, int length,
                         Vec2 pos, float size, FontAlign align, Color color)
{
    const FontStyle plain = font_style(face, color);
    font_draw_styled_span(r, text, length, pos, size, align, &plain);
}

void font_draw_face_text(Renderer *r, VecFontFace face, const char *text, Vec2 pos,
                         float size, FontAlign align, Color color)
{
    if (text == NULL) {
        return;
    }
    /* SDL_strlen counts the characters before the '\0'; the span form then
     * stops at the same place. */
    font_draw_face_span(r, face, text, (int)SDL_strlen(text), pos, size, align, color);
}

void font_draw_text(Renderer *r, const char *text, Vec2 pos, float size,
                    FontAlign align, Color color)
{
    font_draw_face_text(r, VECFONT_DISPLAY, text, pos, size, align, color);
}

float font_text_width(const char *text, float size)
{
    return vecfont_text_width(VECFONT_DISPLAY, text, size);
}

float font_fit_size(const char *text, float size, float max_width)
{
    const float width = font_text_width(text, size);
    if (max_width <= 0.0f || width <= max_width) return size;
    return size * (max_width / width);
}
