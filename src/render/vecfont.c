/* =============================================================================
 * render/vecfont.c: reading the stroke tables, measuring, wrapping
 *
 * The pure half of the vector font (vecfont.h): no SDL, no renderer, no
 * allocation, no state. The glyph data is in vecfont_glyphs.c and
 * vecfont_glyphs_round.c; drawing is in
 * font.c (render/font.h). Everything here works in GRID UNITS (vecfont.h draws the
 * grid) and multiplies by the unit (size / 6) only at the end.
 * ============================================================================= */

#include "render/vecfont.h"

#include <stddef.h>   /* NULL */
#include "render/vecfont_glyphs.h"

/* ---- The faces -------------------------------------------------------- */

/* One entry per face, in the order of the VecFontFace enum. The display
 * face's gap and stroke are the ones the engine's font has always had (2
 * units between glyphs, a line 0.55 of a unit thick, never under 2), so
 * font_draw_text looks as it did. The reading face is tighter and finer:
 * proportional glyphs need less gap. The round face's strokes are a little
 * heavier than the reading face's (its curves are many short chords, and a
 * heavier line hides their corners) and its glyphs sit closer. */
static const VecFontMetrics METRICS[VECFONT_FACE_COUNT] = {
    [VECFONT_DISPLAY] = {.gap = 2.0f, .line_rows = 10.0f, .stroke = 0.55f,
                         .stroke_min = 2.0f, .fixed_width = true},
    [VECFONT_READING] = {.gap = 1.5f, .line_rows = 10.0f, .stroke = 0.40f,
                         .stroke_min = 1.5f, .fixed_width = false},
    [VECFONT_ROUND]   = {.gap = 1.35f, .line_rows = 10.0f, .stroke = 0.46f,
                         .stroke_min = 1.6f, .fixed_width = false},
};

const VecFontMetrics *vecfont_metrics(VecFontFace face)
{
    if ((int)face < 0 || (int)face >= (int)VECFONT_FACE_COUNT) {
        face = VECFONT_DISPLAY;
    }
    return &METRICS[face];   /* the address of constant data: never dangles */
}

/* The glyph to draw for 'ch': its own when the font has it; none for a
 * control character or DEL (no width, nothing drawn); '?' for anything else
 * (a byte past ASCII, or a negative 'char' on platforms where char is
 * signed), so a missing character shows. */
static VecFontGlyph glyph_for(VecFontFace face, int ch)
{
    if ((ch >= 0 && ch < ' ') || ch == 127) {
        VecFontGlyph none = {NULL, 0, 0.0f};
        return none;
    }
    VecFontGlyph g = vecfont_glyph_data(face, ch);
    if (g.strokes == NULL) {
        g = vecfont_glyph_data(face, '?');
    }
    return g;
}

/* ---- Strokes ---------------------------------------------------------- */

/* The value of one coordinate character: '0'..'9' are 0 to 9 and, for the
 * tables that count in quarter units, 'a'..'z' go on from 10 to 35 (base
 * 36). -1 for any other character (a space, the '\0'). 'c' - '0' turns a
 * digit CHARACTER into its value ('3' -> 3): digit characters are
 * consecutive in ASCII, and so are the lower-case letters. */
static int digit_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'z') {
        return 10 + (c - 'a');
    }
    return -1;
}

/* How many digits start at 's' (a token is 4 digits or 2). */
static int digits_at(const char *s)
{
    int n = 0;
    while (digit_value(s[n]) >= 0) {
        n++;
    }
    return n;
}

/* Reads a stroke string (format: vecfont_glyphs.h) into at most 'max'
 * segments of 'out', in grid units: each coordinate is its digit times
 * 'step' (1 for a table in whole units: the product is then the digit
 * itself, exactly). Returns how many the string holds. A malformed token
 * ends the reading there (the tests compare the count with the tokens, so a
 * typo in a table cannot hide). */
static int read_strokes(const char *s, float step, VecFontSegment *out, int max)
{
    int   count = 0;
    float end_x = 0.0f;   /* where the last stroke ended: a 2-digit token goes on from here */
    float end_y = 0.0f;
    while (*s != '\0') {
        int n = digits_at(s);
        VecFontSegment seg;
        if (n == 4) {
            seg.x1 = (float)digit_value(s[0]) * step;
            seg.y1 = (float)digit_value(s[1]) * step;
            seg.x2 = (float)digit_value(s[2]) * step;
            seg.y2 = (float)digit_value(s[3]) * step;
        } else if (n == 2 && count > 0) {
            seg.x1 = end_x;
            seg.y1 = end_y;
            seg.x2 = (float)digit_value(s[0]) * step;
            seg.y2 = (float)digit_value(s[1]) * step;
        } else {
            break;   /* malformed */
        }
        if (count < max && out != NULL) {
            out[count] = seg;
        }
        count++;
        end_x = seg.x2;
        end_y = seg.y2;
        s += n;              /* pointer arithmetic: move past the token */
        if (*s == ' ') {
            s++;             /* and its separator */
        }
    }
    return count;
}

int vecfont_glyph_strokes(VecFontFace face, int ch, VecFontSegment *out, int max)
{
    VecFontGlyph g = glyph_for(face, ch);
    if (g.strokes == NULL) {
        return 0;
    }
    return read_strokes(g.strokes, g.step, out, max);
}

/* ---- Measuring -------------------------------------------------------- */

/* A glyph's width in grid units: its table counts it in steps. */
static float glyph_units(VecFontGlyph g)
{
    return (float)g.width * g.step;
}

float vecfont_glyph_width(VecFontFace face, int ch)
{
    return glyph_units(glyph_for(face, ch));
}

float vecfont_unit(float size)
{
    return size / (float)VECFONT_CAP_ROWS;
}

float vecfont_line_height(VecFontFace face, float size)
{
    return vecfont_metrics(face)->line_rows * vecfont_unit(size);
}

/* Width in UNITS of up to 'length' characters of 'text': the glyphs'
 * widths plus one gap between each pair. Control characters add nothing. */
static float span_units(VecFontFace face, const char *text, int length)
{
    const float gap = vecfont_metrics(face)->gap;
    float units  = 0.0f;
    int   glyphs = 0;
    for (int i = 0; i < length && text[i] != '\0'; i++) {
        /* (unsigned char) first: a plain 'char' may be negative for a
         * non-ASCII byte; glyph_for draws those as '?'. */
        int ch = (unsigned char)text[i];
        if ((ch < ' ') || ch == 127) {
            continue;
        }
        units += glyph_units(glyph_for(face, ch));
        glyphs++;
    }
    if (glyphs > 1) {
        units += gap * (float)(glyphs - 1);
    }
    return units;
}

float vecfont_span_width(VecFontFace face, const char *text, int length, float size)
{
    if (text == NULL) {
        return 0.0f;
    }
    return span_units(face, text, length) * vecfont_unit(size);
}

float vecfont_text_width(VecFontFace face, const char *text, float size)
{
    if (text == NULL) {
        return 0.0f;
    }
    int length = 0;
    while (text[length] != '\0') {
        length++;
    }
    return vecfont_span_width(face, text, length, size);
}

bool vecfont_drawable(const char *text)
{
    if (text == NULL) {
        return true;
    }
    for (const char *p = text; *p != '\0'; p++) {
        /* (unsigned char): a byte past ASCII is negative as a plain 'char'
         * on most platforms; as an unsigned value it is 128 or more. */
        const int ch = (unsigned char)*p;
        if (ch < ' ' || ch > '~') {
            return false;
        }
    }
    return true;
}

/* ---- Wrapping --------------------------------------------------------- */

/* The length of text[start .. end - 1] without the spaces at its end. */
static int trimmed_length(const char *text, int start, int end)
{
    while (end > start && text[end - 1] == ' ') {
        end--;
    }
    return end - start;
}

/* From text[k], past the spaces at a break, and past one '\n' right after
 * them (the line has already ended there). */
static int skip_break(const char *text, int k)
{
    while (text[k] == ' ') {
        k++;
    }
    if (text[k] == '\n') {
        k++;
    }
    return k;
}

/* Finds the line that starts at text[start] (not at its '\0'): writes its
 * span length to *length and where the next line starts to *next. */
static void next_line(VecFontFace face, const char *text, int start, float unit,
                      float max_width, int *length, int *next)
{
    int best_end = -1;   /* the end of the last whole word that fitted */
    int i = start;       /* where the next word starts */
    for (;;) {
        int j = i;       /* j: the end of the word (a space, '\n' or '\0') */
        while (text[j] != '\0' && text[j] != ' ' && text[j] != '\n') {
            j++;
        }
        if (j == i && text[j] == ' ') {
            i = j + 1;   /* one more space between words: no word to measure */
            continue;
        }
        bool fits = max_width <= 0.0f ||
                    span_units(face, text + start, j - start) * unit <= max_width;
        if (fits && text[j] == ' ') {
            best_end = j;        /* this word fits: try the next one too */
            i = j + 1;
            continue;
        }
        if (fits) {              /* the paragraph ends on this line */
            *length = trimmed_length(text, start, j);
            *next   = (text[j] == '\n') ? j + 1 : j;
            return;
        }
        if (best_end >= 0) {     /* the word goes to the next line */
            *length = trimmed_length(text, start, best_end);
            *next   = skip_break(text, best_end);
            return;
        }
        /* The line's first word alone is too wide: hard-break it after as
         * many characters as fit, at least one (so the text always moves on). */
        int n = 1;
        while (start + n < j &&
               span_units(face, text + start, n + 1) * unit <= max_width) {
            n++;
        }
        /* A sensible place in what fits (just after a dash, a slash, ...,
         * past the first two letters) is taken before the full width. */
        for (int k = n - 1; start + n < j && k >= 2; k--) {
            const char c = text[start + k - 1];
            if (c == '-' || c == '/' || c == '_' || c == '.' || c == ',' || c == ')' || c == ']' || c == '=') {
                n = k;
                break;
            }
        }
        *length = n;
        *next   = (start + n == j) ? skip_break(text, j) : start + n;
        return;
    }
}

int vecfont_wrap(VecFontFace face, const char *text, float size, float max_width,
                 VecFontSpan *out, int max_spans)
{
    if (text == NULL) {
        return 0;
    }
    const float unit = vecfont_unit(size);
    int count = 0;
    int pos   = 0;
    while (text[pos] != '\0') {
        int length = 0;
        int next   = pos;
        next_line(face, text, pos, unit, max_width, &length, &next);
        if (count < max_spans && out != NULL) {
            out[count].start  = pos;
            out[count].length = length;
        }
        count++;   /* counted even past max_spans: the caller learns how many it needs */
        pos = next;
    }
    return count;
}
