/* =============================================================================
 * render/sdffont_baked.h: the real font as the build baked it (constant data)
 *
 * The shape of what tools/bake_font.c writes. The build runs that tool on
 * each font file in assets/fonts/ and compiles its output into the engine,
 * so the program holds each face as one constant SdfBakedFace:
 *   - the ATLAS: one picture of every glyph, one byte a texel, each byte a
 *     DISTANCE to the glyph's outline ('edge' on the outline, more inside,
 *     less outside; tools/bake_font.c explains why);
 *   - the GLYPHS: for each character, its box in the atlas, where the box
 *     goes relative to the pen, and how far the pen then moves;
 *   - the KERNING pairs: two glyphs the font sets closer or further apart
 *     than their advances say ("AV", "To"), sorted for a binary search;
 *   - the face's line measures.
 *
 * TWO UNITS, both whole numbers so the baked file is the same on every
 * machine:
 *   texels      the atlas's own pixels. A box and its place by the pen
 *               (x, y, w, h, left, top) are in texels, at 'em_texels' to
 *               the em.
 *   font units  the font file's own grid, 'units_per_em' to the em (2048
 *               for Inter). Advances, kerning and the line measures are in
 *               font units: finer than texels, so widths add up exactly.
 * render/sdffont.c turns both into screen units; a game calls
 * render/sdffont.h and never reads these tables.
 *
 * Pattern: constant data and one pure function. Ownership: every pointer
 * here points at 'static const' arrays that live for the whole run; nothing
 * is allocated or freed.
 *
 * Example (from src/render/sdffont.c):
 *     const int index = sdffont_baked_index(codepoint);
 *     return index >= 0 ? index : sdffont_baked_index('?');
 * ============================================================================= */
#pragma once

/* How many glyphs a face has: ASCII 32..126 (95), then Latin-1 160..255 (96). */
enum { SDFFONT_BAKED_GLYPHS = 191 };

/* One glyph. A glyph with no picture (a space) has w and h of 0. */
typedef struct SdfBakedGlyph {
    unsigned short x, y;      /* the box's top-left corner in the atlas, texels */
    unsigned short w, h;      /* the box's size, texels: the glyph and 'spread_texels' of field all round */
    short          left, top; /* from the pen's place on the baseline to the box's top-left corner, texels (y grows DOWN: top is negative) */
    unsigned short advance;   /* how far the pen moves on after the glyph, font units */
} SdfBakedGlyph;

/* One kerning pair: when glyph number 'right' follows glyph number 'left'
 * (indices into 'glyphs'), the pen moves 'adjust' font units more (negative:
 * closer together). */
typedef struct SdfBakedKern {
    unsigned char left, right;
    short         adjust;
} SdfBakedKern;

/* One face of the font. */
typedef struct SdfBakedFace {
    const unsigned char *atlas;          /* atlas_width * atlas_height bytes, row by row from the top */
    int atlas_width, atlas_height;       /* texels */
    int em_texels;                       /* the em square's side in the atlas */
    int spread_texels;                   /* texels of distance kept each side of the outline */
    int edge;                            /* the byte that means "on the outline" (128) */
    int units_per_em;                    /* font units in one em */
    int ascent, descent, line_gap;       /* font units: above the baseline, below it (positive), extra between lines */
    int cap_height;                      /* font units: the capitals' height above the baseline */
    const SdfBakedGlyph *glyphs;         /* glyph_count of them, in sdffont_baked_index's order */
    int glyph_count;                     /* SDFFONT_BAKED_GLYPHS */
    const SdfBakedKern *kerns;           /* kern_count pairs, sorted by left, then right */
    int kern_count;
} SdfBakedFace;

/* The two faces, defined in the files the build generates
 * (<build>/sdffont/sdffont_baked_regular.c and ..._semibold.c). */
extern const SdfBakedFace sdffont_baked_regular;
extern const SdfBakedFace sdffont_baked_semibold;

/* Which glyph of a face draws Unicode code point 'codepoint': 0..94 for
 * ASCII 32..126, 95..190 for Latin-1 160..255, and -1 for anything else
 * (the font has no such glyph). tools/bake_font.c writes the glyphs in this
 * order. */
static inline int sdffont_baked_index(int codepoint)
{
    if (codepoint >= 32 && codepoint <= 126) {
        return codepoint - 32;
    }
    if (codepoint >= 160 && codepoint <= 255) {
        return codepoint - 160 + 95;
    }
    return -1;
}
