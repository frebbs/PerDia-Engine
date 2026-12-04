/* =============================================================================
 * render/vecfont_glyphs.h: the stroke tables, as vecfont.c reads them
 *
 * Inside the vector font only (vecfont.c and the engine test's look at the
 * raw data); a game uses render/vecfont.h and render/font.h. The tables
 * themselves are constant data in vecfont_glyphs.c (the display and reading
 * faces, written by hand) and vecfont_glyphs_round.c (the round face, written
 * by tools/vecfont_round.py, which works out its arcs).
 *
 * A glyph's strokes are a STRING of tokens separated by single spaces:
 *   - a 4-digit token "x1y1x2y2" is a stroke from (x1,y1) to (x2,y2):
 *     "0006" runs from (0,0) down to (0,6);
 *   - a 2-digit token "xy" goes on from where the last stroke ended to (x,y),
 *     so a curve is a chain: "1222 33 35" is (1,2)-(2,2), (2,2)-(3,3),
 *     (3,3)-(3,5).
 * Storing strokes as text keeps the tables compact and easy to edit by eye.
 *
 * THE STEP. One character is one coordinate, counted in STEPS
 * of the glyph's table. The display and reading faces count whole units
 * (step 1) and use the digits '0'..'9' only. A curve needs points BETWEEN
 * the grid's lines, so the round face counts quarter units (step 0.25) and,
 * to reach past 9 quarters, goes on in base 36: 'a' is 10, 'b' 11 ... 'z'
 * 35. "0g" there is (0, 16 quarters) = (0, 4). A glyph's width is counted
 * in the same steps. vecfont.c multiplies by the step as it reads, so
 * everything outside these two files sees grid units only.
 * ============================================================================= */
#pragma once

#include "render/vecfont.h"

/* One entry of a proportional face's table: a glyph's strokes (a string
 * literal in read-only memory, "" for none) and the width of its box, in
 * the table's steps. */
typedef struct VecFontEntry {
    const char *strokes;
    int         width;
} VecFontEntry;

/* One glyph, as vecfont_glyph_data hands it out: a table's entry and the
 * table's step, which is how many grid units one count of a coordinate or
 * of the width is (1, or 0.25 in the round face). */
typedef struct VecFontGlyph {
    const char *strokes;
    int         width;
    float       step;
} VecFontGlyph;

/* The round face's table, one entry per ASCII code (vecfont_glyphs_round.c).
 * 'extern': the array is DEFINED in that file; this line only says it exists,
 * so vecfont_glyphs.c can read it. Use vecfont_glyph_data, not the table. */
extern const VecFontEntry VECFONT_ROUND_GLYPHS[128];

/* The glyph of 'ch' (32..126) in 'face'. Any other value of 'ch' gives
 * strokes NULL, width 0 and step 0: the caller decides what to draw instead. */
VecFontGlyph vecfont_glyph_data(VecFontFace face, int ch);
