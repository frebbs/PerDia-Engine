/* =============================================================================
 * render/vecfont.h: the vector font's glyphs, measuring and wrapping (pure)
 *
 * Every printable ASCII character (32 to 126) as straight strokes, in three
 * FACES:
 *   VECFONT_DISPLAY  the engine's look: every glyph 4 units wide, the
 *                    capitals, digits and signs the engine always had, a
 *                    boxy lower case and the rest of ASCII to match. It is
 *                    what render/font.h's font_draw_text draws.
 *   VECFONT_READING  for longer text (dialogue, notes, help): rounded
 *                    (chamfered) shapes, each glyph its own width (an 'i'
 *                    is narrow, an 'm' wide) and thinner strokes, so lines
 *                    of lower case read well at small sizes.
 *   VECFONT_ROUND    a friendly face for worlds and longer interface text:
 *                    proportional, with true curves (a bowl or a shoulder
 *                    is an arc, drawn as a chain of short chords), open
 *                    counters and a two-storey 'a'. It costs more strokes
 *                    a glyph than the other two (about 7 on average, an
 *                    '@' 26), so a screen full of it draws more lines.
 *
 * THE GRID. Every glyph is drawn on the same grid of units (the display and
 * reading faces put every point on a whole unit; the round face's curves
 * pass between them, on quarter units):
 *
 *        x: 0 1 2 3 4         y = 0  cap height (tops of capitals, ascenders)
 *           . . . . .         y = 2  x-height (tops of a, c, e, m ...)
 *           . . . . .         y = 6  the BASELINE (where letters stand)
 *           . . . . .         y = 8  descenders (bottoms of g, j, p, q, y)
 *
 * x runs 0..4 left to right, y runs 0..8 top to bottom (y grows DOWN, as on
 * the screen). 'size' in every call is the CAP HEIGHT in game units (rows
 * 0..6), so one grid unit is size / 6, and a descender reaches size / 3
 * below the baseline.
 *
 * WIDTHS. A glyph's 'width' is the width of its box in units (its strokes
 * lie in x = 0..width; in the round face it need not be a whole number); after each glyph comes the face's 'gap'. The width
 * of a run of glyphs is the sum of their widths plus a gap BETWEEN each pair
 * (none after the last), so widths add up: width("ab") = width("a") + gap +
 * width("b"). A space is a glyph with a width and no strokes. Control
 * characters (below 32, such as '\n', and 127) have no width and no
 * strokes. Any other byte (128 and up, e.g. part of a UTF-8 character) is
 * drawn as '?', so a character the font lacks shows instead of vanishing.
 *
 * THIS HEADER IS PURE: no SDL, no renderer, no allocation, no state. It
 * answers "where are the strokes", "how wide" and "where do the lines
 * break", so a World or a test can measure text headless. render/font.h
 * turns the strokes into neon lines (font_draw_face_text, font_draw_face_span).
 *
 * Ownership: every 'text' is BORROWED for the call (read, never kept). Every
 * output array ('out') is OWNED BY THE CALLER, with its length passed in;
 * these functions write at most that many items and never allocate.
 *
 * Example (from labs/game/lab_vecfont.c):
 *     VecFontSpan lines[VECFONT_LAB_MAX_LINES];
 *     const int need = vecfont_wrap(face, PARAGRAPH, size, width, lines, VECFONT_LAB_MAX_LINES);
 *     const int shown = SDL_min(SDL_min(need, VECFONT_LAB_MAX_LINES), fit);
 *     for (int i = 0; i < shown; i++) {
 *         font_draw_face_span(r, face, PARAGRAPH + lines[i].start, lines[i].length,
 *                             vec2(left + BOX_PAD, top + step * (float)i), size, FONT_ALIGN_LEFT, TEXT);
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* The grid (see above), in units. */
#define VECFONT_CAP_ROWS     6   /* rows 0..6: cap height to baseline; 'size' covers them */
#define VECFONT_X_HEIGHT_ROW 2   /* the top of lower case without ascenders */
#define VECFONT_BASELINE_ROW 6
#define VECFONT_BOTTOM_ROW   8   /* the lowest row a descender reaches */
#define VECFONT_MAX_WIDTH    4   /* the widest glyph box */

/* The most segments any glyph has: a big enough buffer for
 * vecfont_glyph_strokes (a test checks every glyph fits). The round face
 * sets it: its curves are many short strokes ('@' has 26). */
#define VECFONT_MAX_SEGMENTS 32

/* The three faces (see above). VECFONT_FACE_COUNT is how many there are. */
typedef enum VecFontFace {
    VECFONT_DISPLAY,   /* the engine's look, fixed width: titles, menus, the HUD */
    VECFONT_READING,   /* finer, proportional, chamfered corners: longer text */
    VECFONT_ROUND,     /* proportional, true curves: friendly text for worlds and interfaces */
    VECFONT_FACE_COUNT
} VecFontFace;

/* What a face is like, in grid units (or as a share of a unit). Constant
 * data inside vecfont.c; vecfont_metrics returns a pointer to it. */
typedef struct VecFontMetrics {
    float gap;               /* space after each glyph, in units */
    float line_rows;         /* one line to the next, in units (8 rows + leading) */
    float stroke;            /* line thickness, as a share of one unit */
    float stroke_min;        /* ... but never thinner than this, in game units */
    bool  fixed_width;       /* true: every glyph is VECFONT_MAX_WIDTH wide */
} VecFontMetrics;

/* One straight stroke, from (x1, y1) to (x2, y2), in grid units (see the
 * grid above; whole numbers in the display and reading faces, quarters in
 * the round face): add the glyph's left edge and multiply by the unit to place it. */
typedef struct VecFontSegment {
    float x1, y1, x2, y2;
} VecFontSegment;

/* One line of wrapped text: the characters text[start .. start + length - 1].
 * Not a C string (it does not end in '\0'): it points into the caller's text. */
typedef struct VecFontSpan {
    int start;
    int length;
} VecFontSpan;

/* The face's metrics. An unknown face gives the display face's. Never NULL. */
const VecFontMetrics *vecfont_metrics(VecFontFace face);

/* The strokes of character 'ch' in 'face': writes at most 'max' segments to
 * 'out' (caller-owned, may be NULL when max is 0) and returns how many the
 * glyph HAS (more than 'max' means some were left out; VECFONT_MAX_SEGMENTS
 * is always enough). A space or a control character has none. */
int vecfont_glyph_strokes(VecFontFace face, int ch, VecFontSegment *out, int max);

/* The width of character 'ch's box in units (0 for a control character). */
float vecfont_glyph_width(VecFontFace face, int ch);

/* One grid unit in game units at 'size' (the cap height): size / 6. */
float vecfont_unit(float size);

/* The distance from one line's top to the next line's top at 'size'. */
float vecfont_line_height(VecFontFace face, float size);

/* Width in game units of the first 'length' characters of 'text' at 'size'
 * (stops early at a '\0'). 0 for no characters or a NULL text. */
float vecfont_span_width(VecFontFace face, const char *text, int length, float size);

/* Width in game units of all of 'text' (to its '\0') at 'size', as one line. */
float vecfont_text_width(VecFontFace face, const char *text, float size);

/* True when every character of 'text' has a glyph of its own: printable
 * ASCII, 32 (space) to 126 ('~'). False for a control character (a '\n'
 * among them) or a byte past ASCII (drawn as '?'). NULL and "" are true.
 * A game's tests check the words it puts on screen with it. */
bool vecfont_drawable(const char *text);

/* Splits 'text' into lines at most 'max_width' wide at 'size':
 *   - lines break at spaces; the spaces at a break belong to no line, and
 *     spaces at the end of a line are left out of its span;
 *   - a '\n' always ends a line ("a\n\nb" is three lines, the middle one
 *     empty); a '\n' at the very end does not start another line;
 *   - a word wider than 'max_width' on its own is hard-broken: just after
 *     a dash, a slash, an underscore, a stop, a comma, a closing bracket or
 *     '=' in what fits (past its first two letters), else as many of its
 *     characters as fit (at least one), the rest on the next line;
 *   - max_width <= 0 means no limit (lines end only at '\n').
 * Writes at most 'max_spans' lines to 'out' (caller-owned) and returns how
 * many lines the WHOLE text needs, as snprintf does: a result larger than
 * max_spans means the text did not fit (a dialogue box pages on). "" and
 * NULL are 0 lines. */
int vecfont_wrap(VecFontFace face, const char *text, float size, float max_width,
                 VecFontSpan *out, int max_spans);
