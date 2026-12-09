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

/* The glyphs past Latin-1 ("the extras"): what TYPESET MATHS needs
 * (render/formula.h) and a text in Greek. Code points in RISING order, so
 * sdffont_baked_index finds one by a binary search, and tools/bake_font.c
 * (which includes this header for this one table) bakes them in the same
 * order. Adding a character is adding its code point here, in its place:
 * the build bakes it, and a font that lacks it stops the bake.
 *   U+0127          h with a stroke (the reduced Planck constant)
 *   U+0391..U+03C9  the Greek capitals and small letters (U+03A2 is no letter)
 *   U+03D1 U+03D5   the script theta and the straight phi
 *   U+03F5          the lunate epsilon
 *   U+2026          the ellipsis
 *   U+2032 U+2033   the prime and the double prime
 *   U+2113          the script l
 *   U+2190..U+2194  arrows left, up, right, down, left-right;  U+21D2: "implies"
 *   U+2202 partial d, U+220F product, U+2211 sum, U+2212 the minus sign,
 *   U+221A square root, U+221E infinity, U+222B integral,
 *   U+2248 almost equal, U+2260 not equal, U+2264 U+2265 less / greater or equal */
static const unsigned short SDFFONT_BAKED_EXTRA[] = {
    0x0127,
    0x0391, 0x0392, 0x0393, 0x0394, 0x0395, 0x0396, 0x0397, 0x0398, 0x0399, 0x039A, 0x039B, 0x039C,
    0x039D, 0x039E, 0x039F, 0x03A0, 0x03A1, 0x03A3, 0x03A4, 0x03A5, 0x03A6, 0x03A7, 0x03A8, 0x03A9,
    0x03B1, 0x03B2, 0x03B3, 0x03B4, 0x03B5, 0x03B6, 0x03B7, 0x03B8, 0x03B9, 0x03BA, 0x03BB, 0x03BC, 0x03BD,
    0x03BE, 0x03BF, 0x03C0, 0x03C1, 0x03C2, 0x03C3, 0x03C4, 0x03C5, 0x03C6, 0x03C7, 0x03C8, 0x03C9,
    0x03D1, 0x03D5, 0x03F5,
    0x2026, 0x2032, 0x2033, 0x2113,
    0x2190, 0x2191, 0x2192, 0x2193, 0x2194, 0x21D2,
    0x2202, 0x220F, 0x2211, 0x2212, 0x221A, 0x221E, 0x222B,
    0x2248, 0x2260, 0x2264, 0x2265,
};

/* How many glyphs a face has: ASCII 32..126 (95), then Latin-1 160..255
 * (96), then the extras above. 'sizeof array / sizeof array[0]' is the
 * number of elements of an ARRAY (never of a pointer). */
enum {
    SDFFONT_BAKED_BASIC  = 191,
    SDFFONT_BAKED_EXTRAS = (int)(sizeof(SDFFONT_BAKED_EXTRA) / sizeof(SDFFONT_BAKED_EXTRA[0])),
    SDFFONT_BAKED_GLYPHS = SDFFONT_BAKED_BASIC + SDFFONT_BAKED_EXTRAS,
};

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
    unsigned short left, right;   /* 16 bits each: a face has more than 256 glyphs */
    short          adjust;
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
 * ASCII 32..126, 95..190 for Latin-1 160..255, 191 and up for the extras
 * (SDFFONT_BAKED_EXTRA, in its order), and -1 for anything else (the font
 * has no such glyph). tools/bake_font.c writes the glyphs in this order. */
static inline int sdffont_baked_index(int codepoint)
{
    if (codepoint >= 32 && codepoint <= 126) {
        return codepoint - 32;
    }
    if (codepoint >= 160 && codepoint <= 255) {
        return codepoint - 160 + 95;
    }
    /* A binary search of the sorted extras: halve the range until it is empty. */
    int lo = 0, hi = SDFFONT_BAKED_EXTRAS - 1;
    while (lo <= hi) {
        const int mid = lo + (hi - lo) / 2;
        const int at = SDFFONT_BAKED_EXTRA[mid];
        if (at == codepoint) {
            return SDFFONT_BAKED_BASIC + mid;
        }
        if (at < codepoint) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return -1;
}

/* The other way round: the code point glyph number 'index' draws
 * (0 .. SDFFONT_BAKED_GLYPHS - 1), or -1 for a number out of range. */
static inline int sdffont_baked_codepoint(int index)
{
    if (index < 0 || index >= SDFFONT_BAKED_GLYPHS) {
        return -1;
    }
    if (index < 95) {
        return 32 + index;
    }
    return index < SDFFONT_BAKED_BASIC ? 160 + (index - 95) : SDFFONT_BAKED_EXTRA[index - SDFFONT_BAKED_BASIC];
}
