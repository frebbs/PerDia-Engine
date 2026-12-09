/* =============================================================================
 * tools/bake_font.c: bakes a TrueType font into a distance-field atlas, as C
 *
 * A BUILD-TIME tool: CMake compiles it for the machine doing the build and
 * runs it once for each face of the real font (render/sdffont.h):
 *
 *     perdia_bake_font assets/fonts/Inter-Regular.ttf <build>/sdffont/sdffont_baked_regular.c regular
 *
 * It writes ONE .c file that defines 'const SdfBakedFace sdffont_baked_<name>'
 * (declared in render/sdffont_baked.h): the atlas's bytes, a table of
 * glyphs, a table of kerning pairs and the face's line measures. The program
 * holds the font as data and never opens a font file while it runs.
 *
 * WHAT A DISTANCE FIELD IS. An ordinary glyph picture stores, in each texel,
 * how much of it the letter covers: sharp at the size it was made for,
 * blurred or jagged at any other. A SIGNED DISTANCE FIELD stores instead how
 * FAR the texel's middle is from the letter's outline: BAKE_EDGE (128) on
 * the outline, more inside, less outside, one step of
 * BAKE_SPREAD / 128 pixels a level. Distances change smoothly, so the GPU's
 * blending between texels gives the right distance in between, and a shader
 * that draws "everything at 128 or more" finds a sharp outline at any size.
 * One small atlas then serves 12-pixel labels and 96-pixel titles, at 1080p
 * and at 4K.
 *
 * THE NUMBERS (chosen 2026-12-02):
 *   BAKE_EM 48      the em square is 48 texels: a capital is about 35 tall.
 *                   Enough for Inter's thinnest strokes (about 4 texels in
 *                   Regular); twice that would only quadruple the atlas.
 *   BAKE_SPREAD 6   the field reaches 6 texels each side of the outline, and
 *                   each glyph's box is padded by as much. It is the widest
 *                   outline, glow or soft shadow a shader can draw from the
 *                   field (an eighth of the em), and what keeps the edge
 *                   smooth when text is drawn small.
 *   BAKE_WIDTH 512  the atlas's width; its height is whatever the rows need.
 *
 * THE GLYPHS: ASCII 32 to 126, Latin-1 160 to 255, then the extras (Greek
 * and the signs of mathematics: SDFFONT_BAKED_EXTRA), in that order. The
 * rule is render/sdffont_baked.h's, the ONE engine header this tool
 * includes (constants and two small functions, no code to link), so the
 * bake and the program can never disagree about which glyph is which.
 * A font without one of them stops the bake, but for U+00AD, the soft
 * hyphen, which is baked as nothing (no picture, no advance) when absent.
 *
 * DETERMINISTIC: the same font gives the same bytes on every run. Glyphs are
 * packed in the order of their code points, in rows ("shelves"), with no
 * sorting by size and no clock, and every number written is a whole number.
 *
 * A FILE THAT IS NOT A FONT is refused with a message and exit code 1
 * (check_font) BEFORE stb_truetype sees it. On purpose: stb_truetype trusts
 * every offset a file gives it and reads wherever they point, so a stray
 * file (a text file, a cut-off download) would crash it, not fail. The
 * check covers what stbtt_InitFont and the character map read: the tag, the
 * table directory, every table lying inside the file, and the few fields
 * of cmap, head, hhea and maxp it reads at fixed places. The glyphs'
 * outlines inside glyf or CFF are still trusted: the tool bakes fonts the
 * engine ships (assets/fonts/), and a damaged one of those is a bug to see.
 *
 * Memory: everything is malloc'd once and lives until the program ends (it
 * runs for a second and exits; the operating system takes the memory back).
 * The font's file is read whole into one block that stb_truetype points
 * into, so that block must outlive every stbtt_ call.
 *
 * Uses stb_truetype (src/third_party/stb_truetype.h, public domain), the
 * C library and the glyph list of render/sdffont_baked.h only: no SDL, no
 * engine code to link, so it builds before anything else.
 * ============================================================================= */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* stb_truetype is a "single-header library": this define turns on its code
 * part, in this one file. The #pragma lines silence warnings in code that
 * is not ours (as audio/stb_vorbis_impl.c does). */
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#include "stb_truetype.h"
#pragma GCC diagnostic pop

#include "render/sdffont_baked.h"   /* which glyphs, in which order */

enum {
    BAKE_EM      = 48,    /* the em square's side in atlas texels */
    BAKE_SPREAD  = 6,     /* texels of distance kept each side of the outline; each box's padding */
    BAKE_EDGE    = 128,   /* the byte that means "on the outline" */
    BAKE_WIDTH   = 512,   /* the atlas's width in texels */
    BAKE_GAP     = 1,     /* empty texels between two boxes, so blending never reads a neighbour */
    BAKE_GLYPHS  = SDFFONT_BAKED_GLYPHS,   /* ASCII, Latin-1 and the extras (render/sdffont_baked.h) */
};

/* One glyph while baking: its picture (malloc'd by stb_truetype, w x h
 * bytes, NULL for a glyph with no outline such as a space) and where it
 * went. */
typedef struct BakeGlyph {
    unsigned char *field;      /* OWNED by the process; never freed (see the top) */
    int codepoint;
    int w, h;                  /* the box in texels, padding included; 0 x 0 with no picture */
    int left, top;             /* from the pen's place on the baseline to the box's top-left corner (y down) */
    int x, y;                  /* the box's top-left corner in the atlas */
    int advance;               /* how far the pen moves on, in font units */
} BakeGlyph;

/* The code point of glyph number 'index' (0 .. BAKE_GLYPHS - 1). */
static int codepoint_of(int index)
{
    return sdffont_baked_codepoint(index);
}

/* Reads the whole file into one malloc'd block; NULL (with a message) if it
 * cannot. The caller owns the block. '*size_out' gets its length in bytes:
 * a pointer alone does not say how far the block goes, so the length
 * travels beside it. */
static unsigned char *read_file(const char *path, size_t *size_out)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "bake_font: cannot open %s\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *data = size > 0 ? malloc((size_t)size) : NULL;
    if (data == NULL || fread(data, 1, (size_t)size, f) != (size_t)size) {
        fprintf(stderr, "bake_font: cannot read %s\n", path);
        fclose(f);
        free(data);
        return NULL;
    }
    fclose(f);
    *size_out = (size_t)size;
    return data;
}

/* Big-endian numbers, as every TrueType field is written (the most
 * significant byte first). The caller has checked the bytes are there. */
static unsigned be16(const unsigned char *p)
{
    return (unsigned)p[0] << 8 | (unsigned)p[1];
}

static unsigned long be32(const unsigned char *p)
{
    return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | (unsigned long)p[3];
}

/* A table of the font, as the table directory gives it. */
typedef struct FontTable {
    size_t offset, length;   /* from the start of the file; length 0 when the font has no such table */
} FontTable;

/* The FIRST table with this tag, as stb_truetype's own search takes; the
 * directory has been checked to lie inside the file. */
static FontTable find_table(const unsigned char *data, size_t start, const char *tag)
{
    const unsigned count = be16(data + start + 4);
    for (unsigned i = 0; i < count; i++) {
        const unsigned char *entry = data + start + 12 + 16 * (size_t)i;
        if (memcmp(entry, tag, 4) == 0) {
            return (FontTable){ (size_t)be32(entry + 8), (size_t)be32(entry + 12) };
        }
    }
    return (FontTable){ 0, 0 };
}

/* NULL when stb_truetype can read 'data' ('size' bytes) without reading
 * past its end (see "A file that is not a font" at the top), or else the
 * reason it is refused. '*start' gets the offset stbtt_InitFont takes. */
static const char *check_font(const unsigned char *data, size_t size, int *start_out)
{
    if (size < 12) {
        return "too short to be a font";
    }
    /* The first four bytes say what the file is: a TrueType or OpenType
     * font, or a collection ("ttcf") of them, whose header then needs
     * its version, its count and the first font's offset (16 bytes). */
    const bool collection = memcmp(data, "ttcf", 4) == 0;
    const bool single = memcmp(data, "\0\1\0\0", 4) == 0 || memcmp(data, "OTTO", 4) == 0 ||
                        memcmp(data, "true", 4) == 0 || memcmp(data, "1\0\0\0", 4) == 0;
    if (!single && !collection) {
        return "it does not start with a TrueType or OpenType tag";
    }
    if (collection && size < 16) {
        return "the collection's header is cut off";
    }
    const int start = stbtt_GetFontOffsetForIndex(data, 0);
    if (start < 0) {
        return "it holds no font this tool reads";
    }
    /* The table directory: a 12-byte header, then 16 bytes a table. Sizes
     * are compared by subtraction, never by adding to an offset, so a
     * huge offset cannot wrap round to a small sum. */
    const size_t base = (size_t)start;
    if (base > size || size - base < 12) {
        return "the table directory starts past the end of the file";
    }
    const size_t count = be16(data + base + 4);
    if ((size - base - 12) / 16 < count) {
        return "the table directory is cut off";
    }
    for (size_t i = 0; i < count; i++) {
        const unsigned char *entry = data + base + 12 + 16 * i;
        const unsigned long offset = be32(entry + 8), length = be32(entry + 12);
        if (offset > size || length > size - offset) {
            return "a table lies past the end of the file";
        }
    }
    /* The tables stbtt_InitFont needs, and the bytes it reads in each
     * (head: indexToLocFormat at 50; hhea: numberOfHMetrics at 34;
     * maxp: numGlyphs at 4; cmap: its count, its records and the start
     * of the subtable it picks). */
    const FontTable cmap = find_table(data, base, "cmap"), head = find_table(data, base, "head");
    const FontTable hhea = find_table(data, base, "hhea"), hmtx = find_table(data, base, "hmtx");
    const FontTable maxp = find_table(data, base, "maxp");
    if (cmap.length < 4 || head.length < 54 || hhea.length < 36 || hmtx.length == 0 ||
        (maxp.offset != 0 && maxp.length < 6)) {
        return "a table it needs (cmap, head, hhea, hmtx, maxp) is missing or too short";
    }
    const bool outlines = find_table(data, base, "glyf").offset != 0 ? find_table(data, base, "loca").length > 0
                                                                     : find_table(data, base, "CFF ").length > 0;
    if (!outlines) {
        return "it has no outlines (glyf and loca, or CFF)";
    }
    const size_t records = be16(data + cmap.offset + 2);
    if ((cmap.length - 4) / 8 < records) {
        return "the character map's records are cut off";
    }
    for (size_t i = 0; i < records; i++) {
        const unsigned long sub = be32(data + cmap.offset + 4 + 8 * i + 4);
        if (sub > cmap.length || cmap.length - sub < 4) {
            return "a character map lies past the end of its table";
        }
    }
    *start_out = start;
    return NULL;
}

/* Makes each glyph's distance field and reads its advance. False if the
 * font lacks one of the characters. */
static bool make_glyphs(const stbtt_fontinfo *font, BakeGlyph *glyphs)
{
    const float scale = stbtt_ScaleForMappingEmToPixels(font, (float)BAKE_EM);
    for (int i = 0; i < BAKE_GLYPHS; i++) {
        BakeGlyph *g = &glyphs[i];
        g->codepoint = codepoint_of(i);
        if (stbtt_FindGlyphIndex(font, g->codepoint) == 0) {
            if (g->codepoint == 0xAD) {
                continue;   /* the SOFT HYPHEN marks where a word may break and shows nothing: no picture, no advance */
            }
            fprintf(stderr, "bake_font: the font has no glyph for U+%04X\n", (unsigned)g->codepoint);
            return false;
        }
        int lsb = 0;
        stbtt_GetCodepointHMetrics(font, g->codepoint, &g->advance, &lsb);
        /* A byte of the field is BAKE_EDGE + distance * (BAKE_EDGE / BAKE_SPREAD),
         * the distance in texels, positive inside the letter: 0 at
         * BAKE_SPREAD texels outside, 255 at almost as far inside. */
        g->field = stbtt_GetCodepointSDF(font, scale, g->codepoint, BAKE_SPREAD, BAKE_EDGE,
                                         (float)BAKE_EDGE / (float)BAKE_SPREAD, &g->w, &g->h, &g->left, &g->top);
        if (g->field == NULL) {
            g->w = g->h = g->left = g->top = 0;   /* a space: an advance and no picture */
        }
    }
    return true;
}

/* Gives every box its place: left to right in rows, a new row when the
 * next box would pass the atlas's edge, each row as tall as its tallest
 * box. Returns the atlas's height, or 0 if a box is wider than the atlas. */
static int pack_glyphs(BakeGlyph *glyphs)
{
    int x = BAKE_GAP, y = BAKE_GAP, row = 0;
    for (int i = 0; i < BAKE_GLYPHS; i++) {
        BakeGlyph *g = &glyphs[i];
        if (g->field == NULL) {
            continue;
        }
        if (g->w + 2 * BAKE_GAP > BAKE_WIDTH) {
            return 0;
        }
        if (x + g->w + BAKE_GAP > BAKE_WIDTH) {
            x = BAKE_GAP;
            y += row + BAKE_GAP;
            row = 0;
        }
        g->x = x;
        g->y = y;
        x += g->w + BAKE_GAP;
        if (g->h > row) {
            row = g->h;
        }
    }
    return y + row + BAKE_GAP;
}

/* Writes the atlas: 'height' rows of BAKE_WIDTH bytes, 0 ("far outside")
 * wherever no glyph lies. */
static bool write_atlas(FILE *out, const BakeGlyph *glyphs, int height)
{
    /* calloc gives zeroed memory: the atlas starts all "far outside". */
    unsigned char *atlas = calloc((size_t)BAKE_WIDTH * (size_t)height, 1);
    if (atlas == NULL) {
        return false;
    }
    for (int i = 0; i < BAKE_GLYPHS; i++) {
        const BakeGlyph *g = &glyphs[i];
        for (int row = 0; g->field != NULL && row < g->h; row++) {
            memcpy(atlas + (size_t)(g->y + row) * BAKE_WIDTH + (size_t)g->x, g->field + (size_t)row * (size_t)g->w, (size_t)g->w);
        }
    }
    fprintf(out, "static const unsigned char ATLAS[%d * %d] = {", BAKE_WIDTH, height);
    const size_t count = (size_t)BAKE_WIDTH * (size_t)height;
    for (size_t i = 0; i < count; i++) {
        fprintf(out, "%s%d,", i % 32 == 0 ? "\n    " : "", atlas[i]);
    }
    fprintf(out, "\n};\n\n");
    free(atlas);
    return true;
}

static void write_glyphs(FILE *out, const BakeGlyph *glyphs)
{
    fprintf(out, "/* x, y, w, h (the box in the atlas), left, top (pen to the box's corner), advance (font units) */\n");
    fprintf(out, "static const SdfBakedGlyph GLYPHS[%d] = {\n", BAKE_GLYPHS);
    for (int i = 0; i < BAKE_GLYPHS; i++) {
        const BakeGlyph *g = &glyphs[i];
        fprintf(out, "    { %d, %d, %d, %d, %d, %d, %d },   /* U+%04X */\n",
                g->x, g->y, g->w, g->h, g->left, g->top, g->advance, (unsigned)g->codepoint);
    }
    fprintf(out, "};\n\n");
}

/* Writes every pair of baked glyphs the font moves closer or apart, in the
 * order of (left, right) glyph numbers, which is the order the program's
 * binary search needs. Returns how many. */
static int write_kerns(FILE *out, const stbtt_fontinfo *font)
{
    int count = 0;
    fprintf(out, "/* left glyph, right glyph (numbers in GLYPHS), adjustment (font units), sorted by left then right */\n");
    fprintf(out, "static const SdfBakedKern KERNS[] = {");
    for (int a = 0; a < BAKE_GLYPHS; a++) {
        for (int b = 0; b < BAKE_GLYPHS; b++) {
            const int k = stbtt_GetCodepointKernAdvance(font, codepoint_of(a), codepoint_of(b));
            if (k != 0) {
                fprintf(out, "%s{%d,%d,%d},", count % 8 == 0 ? "\n    " : " ", a, b, k);
                count++;
            }
        }
    }
    if (count == 0) {
        fprintf(out, "\n    {0,0,0},   /* no pairs: C has no empty array */");
    }
    fprintf(out, "\n};\n\n");
    return count;
}

/* Writes the SdfBakedFace itself: the tables above and the face's measures. */
static void write_face(FILE *out, const stbtt_fontinfo *font, const char *name, int height, int kern_count)
{
    int ascent = 0, descent = 0, line_gap = 0;
    stbtt_GetFontVMetrics(font, &ascent, &descent, &line_gap);
    /* The capitals' height: the top of a flat capital, H, above the baseline. */
    int x0 = 0, y0 = 0, x1 = 0, cap_height = 0;
    stbtt_GetCodepointBox(font, 'H', &x0, &y0, &x1, &cap_height);
    /* The scale that maps the em to 1 pixel is 1 / (font units in an em). */
    const int units_per_em = (int)(1.0f / stbtt_ScaleForMappingEmToPixels(font, 1.0f) + 0.5f);
    fprintf(out, "const SdfBakedFace sdffont_baked_%s = {\n", name);
    fprintf(out, "    .atlas = ATLAS, .atlas_width = %d, .atlas_height = %d,\n", BAKE_WIDTH, height);
    fprintf(out, "    .em_texels = %d, .spread_texels = %d, .edge = %d,\n", BAKE_EM, BAKE_SPREAD, BAKE_EDGE);
    fprintf(out, "    .units_per_em = %d, .ascent = %d, .descent = %d, .line_gap = %d, .cap_height = %d,\n",
            units_per_em, ascent, -descent, line_gap, cap_height);
    fprintf(out, "    .glyphs = GLYPHS, .glyph_count = %d,\n", BAKE_GLYPHS);
    fprintf(out, "    .kerns = KERNS, .kern_count = %d,\n};\n", kern_count);
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: %s <font.ttf> <out.c> <name>\n", argv[0]);
        return 2;
    }
    size_t size = 0;
    const unsigned char *data = read_file(argv[1], &size);
    if (data == NULL) {
        return 1;
    }
    int start = 0;
    const char *problem = check_font(data, size, &start);
    if (problem != NULL) {
        fprintf(stderr, "bake_font: %s is not a font this tool reads: %s\n", argv[1], problem);
        return 1;
    }
    stbtt_fontinfo font;
    if (!stbtt_InitFont(&font, data, start)) {
        fprintf(stderr, "bake_font: %s is not a font this tool reads\n", argv[1]);
        return 1;
    }
    /* 'static': a few hundred glyphs of a few dozen bytes; zeroed, as all static data is. */
    static BakeGlyph glyphs[BAKE_GLYPHS];
    if (!make_glyphs(&font, glyphs)) {
        return 1;
    }
    const int height = pack_glyphs(glyphs);
    FILE *out = height > 0 ? fopen(argv[2], "wb") : NULL;
    if (out == NULL) {
        fprintf(stderr, "bake_font: cannot write %s\n", argv[2]);
        return 1;
    }
    /* The font's file name without its folders: the build's own paths stay out of the output. */
    const char *slash = strrchr(argv[1], '/');
    fprintf(out, "/* Written by tools/bake_font.c from %s: do not edit. */\n", slash != NULL ? slash + 1 : argv[1]);
    fprintf(out, "#include \"render/sdffont_baked.h\"\n\n");
    bool ok = write_atlas(out, glyphs, height);
    write_glyphs(out, glyphs);
    const int kern_count = write_kerns(out, &font);
    write_face(out, &font, argv[3], height, kern_count);
    ok = ok && ferror(out) == 0;
    ok = fclose(out) == 0 && ok;
    if (!ok) {
        fprintf(stderr, "bake_font: writing %s failed\n", argv[2]);
        return 1;
    }
    return 0;
}
