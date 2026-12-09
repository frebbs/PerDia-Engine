/* =============================================================================
 * render/sdffont.c: the real font's measuring, layout and drawing
 *
 * Everything walks a string the same way, through one small cursor (Run):
 * decode a character, find its glyph in the baked face, kern it against
 * the glyph before, give back its quad, move the pen. Measuring reads only
 * the pen; sdffont_layout keeps the quads; sdffont_draw_text hands them to
 * the renderer. One walk means the three can never disagree.
 *
 * UNITS. The baked tables are in texels and font units
 * (render/sdffont_baked.h). At a 'size' (the capitals' height in logical
 * units) the em is size * units_per_em / cap_height, and from it:
 *     one font unit = em / units_per_em      (advances, kerning, lines)
 *     one texel     = em / em_texels         (a glyph's box and its place)
 *
 * The textures are made in sdffont_gpu.c; this file never calls the GPU.
 * ============================================================================= */

#include "render/sdffont.h"

#include "render/layer.h"   /* the DISTANCE kind of run */

#include "render/sdffont_baked.h"

/* The baked face for 'face'; the regular one for a value out of range. */
static const SdfBakedFace *baked(SdfFace face)
{
    return face == SDFFONT_SEMIBOLD ? &sdffont_baked_semibold : &sdffont_baked_regular;
}

/* The em square's side in logical units when the capitals are 'size' tall. */
static float em_at(const SdfBakedFace *b, float size)
{
    return size * (float)b->units_per_em / (float)b->cap_height;
}

int sdffont_utf8_next(const char **text)
{
    /* (unsigned char): a plain 'char' may be signed, and a byte of 0x80 or
     * more would then be negative. */
    const unsigned char *s = (const unsigned char *)*text;
    const int lead = s[0];
    if (lead == 0) {
        return 0;
    }
    if (lead < 0x80) {   /* ASCII: one byte */
        *text += 1;
        return lead;
    }
    /* A lead byte says how many bytes follow, each of the form 10xxxxxx
     * carrying six bits. 'least' is the smallest code point that NEEDS this
     * many bytes: a smaller one written long ("overlong") is refused. */
    int more = 0, cp = 0, least = 0;
    if (lead >= 0xC2 && lead <= 0xDF)      { more = 1; cp = lead & 0x1F; least = 0x80; }
    else if (lead >= 0xE0 && lead <= 0xEF) { more = 2; cp = lead & 0x0F; least = 0x800; }
    else if (lead >= 0xF0 && lead <= 0xF4) { more = 3; cp = lead & 0x07; least = 0x10000; }
    /* The loop stops at the first byte that is not a continuation, and a
     * '\0' is not one: it never reads past the end of the string. */
    int got = 0;
    while (got < more && (s[got + 1] & 0xC0) == 0x80) {
        cp = (cp << 6) | (s[got + 1] & 0x3F);
        got++;
    }
    const bool surrogate = cp >= 0xD800 && cp <= 0xDFFF;   /* halves of a UTF-16 pair: never valid here */
    if (more == 0 || got < more || cp < least || cp > 0x10FFFF || surrogate) {
        *text += 1;
        return '?';
    }
    *text += more + 1;
    return cp;
}

/* The adjustment, in font units, when glyph 'right' follows glyph 'left':
 * a binary search of the face's sorted pairs. 0 for most pairs. */
static int kern_between(const SdfBakedFace *b, int left, int right)
{
    const int key = left * 65536 + right;   /* one number a pair, in the pairs' sorted order */
    int lo = 0, hi = b->kern_count - 1;
    while (lo <= hi) {
        const int mid = lo + (hi - lo) / 2;
        const int at = b->kerns[mid].left * 65536 + b->kerns[mid].right;
        if (at == key) {
            return b->kerns[mid].adjust;
        }
        if (at < key) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return 0;
}

/* A walk along one string. */
typedef struct Run {
    const SdfBakedFace *b;
    const char *at;        /* the next byte to read (BORROWED: the caller's text; NULL: no text, nothing to read) */
    float unit;            /* one font unit in logical units */
    float texel;           /* one atlas texel in logical units */
    float pen;             /* where the next glyph starts, x */
    float baseline;        /* y of the baseline */
    int   prev;            /* the glyph before (its index), or -1: nothing to kern against */
    int   digit_advance;   /* SDFFONT_TABULAR: every digit's advance, font units; 0: off */
} Run;

static Run run_start(SdfFace face, const char *text, float x, float top, float size, int flags)
{
    const SdfBakedFace *b = baked(face);
    const float em = em_at(b, size);
    Run run = {
        .b = b, .at = text, .unit = em / (float)b->units_per_em, .texel = em / (float)b->em_texels,
        .pen = x, .baseline = top + size, .prev = -1, .digit_advance = 0,
    };
    if ((flags & SDFFONT_TABULAR) != 0) {
        for (int d = '0'; d <= '9'; d++) {
            run.digit_advance = SDL_max(run.digit_advance, (int)b->glyphs[sdffont_baked_index(d)].advance);
        }
    }
    return run;
}

/* Takes the next character. False at the end of the string. Otherwise the
 * pen has moved, and '*has_quad' says whether the character has a picture,
 * in which case '*q' is its quad. */
static bool run_next(Run *run, SdfQuad *q, bool *has_quad)
{
    const SdfBakedFace *b = run->b;
    *has_quad = false;
    if (run->at == NULL) {
        return false;   /* no text at all: the same as an empty one */
    }
    const int cp = sdffont_utf8_next(&run->at);
    if (cp == 0) {
        return false;
    }
    if (cp < 32 || cp == 127) {
        return true;   /* a control character: no glyph, no room; the letters round it still kern */
    }
    int index = sdffont_baked_index(cp);
    if (index < 0) {
        index = sdffont_baked_index('?');   /* a character the font lacks shows, instead of vanishing */
    }
    const SdfBakedGlyph *g = &b->glyphs[index];
    const bool tabular_digit = run->digit_advance > 0 && cp >= '0' && cp <= '9';
    int advance = g->advance;
    float shift = 0.0f;   /* a tabular digit is centred in the wider column */
    if (tabular_digit) {
        shift = (float)(run->digit_advance - advance) * 0.5f * run->unit;
        advance = run->digit_advance;
    } else if (run->prev >= 0) {
        run->pen += (float)kern_between(b, run->prev, index) * run->unit;
    }
    if (g->w > 0) {
        q->x0 = run->pen + shift + (float)g->left * run->texel;
        q->y0 = run->baseline + (float)g->top * run->texel;
        q->x1 = q->x0 + (float)g->w * run->texel;
        q->y1 = q->y0 + (float)g->h * run->texel;
        q->u0 = (float)g->x / (float)b->atlas_width;
        q->v0 = (float)g->y / (float)b->atlas_height;
        q->u1 = (float)(g->x + g->w) / (float)b->atlas_width;
        q->v1 = (float)(g->y + g->h) / (float)b->atlas_height;
        *has_quad = true;
    }
    run->pen += (float)advance * run->unit;
    run->prev = tabular_digit ? -1 : index;   /* nothing kerns against a tabular digit */
    return true;
}

SdfLineMetrics sdffont_line_metrics(SdfFace face, float size)
{
    const SdfBakedFace *b = baked(face);
    const float unit = em_at(b, size) / (float)b->units_per_em;
    SdfLineMetrics m = {
        .cap_height = size, .ascent = (float)b->ascent * unit, .descent = (float)b->descent * unit,
        .line_gap = (float)b->line_gap * unit, .em = em_at(b, size),
    };
    m.line_height = m.ascent + m.descent + m.line_gap;
    return m;
}

float sdffont_text_width(SdfFace face, const char *text, float size, int flags)
{
    Run run = run_start(face, text, 0.0f, 0.0f, size, flags);
    SdfQuad q;
    bool has_quad = false;
    while (run_next(&run, &q, &has_quad)) {
        /* only the pen matters here */
    }
    return run.pen;
}

float sdffont_field_range(SdfFace face, float size)
{
    const SdfBakedFace *b = baked(face);
    return 2.0f * (float)b->spread_texels * em_at(b, size) / (float)b->em_texels;
}

/* pos.x is the left edge, the centre or the right edge: the line's left edge. */
static float left_edge(SdfFace face, const char *text, float x, float size, FontAlign align, int flags)
{
    if (align == FONT_ALIGN_CENTER) {
        return x - sdffont_text_width(face, text, size, flags) * 0.5f;
    }
    if (align == FONT_ALIGN_RIGHT) {
        return x - sdffont_text_width(face, text, size, flags);
    }
    return x;
}

int sdffont_layout(SdfFace face, const char *text, Vec2 pos, float size, FontAlign align, int flags,
                   SdfQuad *out, int max)
{
    Run run = run_start(face, text, left_edge(face, text, pos.x, size, align, flags), pos.y, size, flags);
    SdfQuad q;
    bool has_quad = false;
    int count = 0;
    while (run_next(&run, &q, &has_quad)) {
        if (!has_quad) {
            continue;
        }
        if (out != NULL && count < max) {
            out[count] = q;   /* a struct assignment copies all eight floats */
        }
        count++;
    }
    return count;
}

bool sdffont_ready(const SdfFont *f, SdfFace face)
{
    return f != NULL && face >= 0 && face < SDFFONT_FACE_COUNT && f->atlas[face].gpu_texture != NULL;
}

/* ---- THE ONE PLACE QUADS REACH THE RENDERER --------------------------------
 * Every glyph sdffont_draw_text draws goes through this function and no
 * other, as a run of quads from one atlas. */
static void push_quads(Renderer *r, const Texture *atlas, const SdfQuad *quads, int count, Color color)
{
    /* The run is a DISTANCE FIELD (render/layer.h): the shader cuts it at
     * the glyph's outline over one pixel, so the edge is sharp at any size,
     * in the scene and in an interface layer. The kind in force is put back. */
    const RenderKind before = renderer_set_kind(r, RENDER_KIND_DISTANCE);
    for (int i = 0; i < count; i++) {
        const SdfQuad *q = &quads[i];
        renderer_sprite_region(r, atlas, vec2((q->x0 + q->x1) * 0.5f, (q->y0 + q->y1) * 0.5f),
                               q->x1 - q->x0, q->y1 - q->y0, q->u0, q->v0, q->u1, q->v1, color);
    }
    renderer_set_kind(r, before);
}

void sdffont_draw_text(Renderer *r, const SdfFont *f, SdfFace face, const char *text, Vec2 pos, float size,
                       FontAlign align, int flags, Color color)
{
    if (!sdffont_ready(f, face)) {
        return;
    }
    Run run = run_start(face, text, left_edge(face, text, pos.x, size, align, flags), pos.y, size, flags);
    /* The quads go to the renderer a small batch at a time, from an array
     * on the stack (2 KB, gone when this function returns): a string of any
     * length is drawn without allocating. */
    enum { BATCH = 64 };
    SdfQuad quads[BATCH];
    int count = 0;
    bool has_quad = false;
    bool more = true;
    while (more) {
        more = run_next(&run, &quads[count], &has_quad);
        if (more && has_quad) {
            count++;
        }
        if (count == BATCH || !more) {
            push_quads(r, &f->atlas[face], quads, count, color);
            count = 0;
        }
    }
}
