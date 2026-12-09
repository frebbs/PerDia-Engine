/* =============================================================================
 * render/sdffont.h: a REAL font (Inter), drawn from a distance-field atlas
 *
 * The vector font (render/font.h) is the arcade face. This is the other
 * kind: Inter, a typeface made for screens (SIL Open Font License,
 * assets/fonts/), in two weights, for interfaces that are read rather than
 * glanced at. The build bakes each weight into an atlas of DISTANCES to the
 * glyphs' outlines (tools/bake_font.c says how and why), so ONE atlas draws
 * sharp text at any size, at 1080p and at 4K. No font file is opened while
 * the program runs.
 *
 * WHAT IT DRAWS. ASCII 32 to 126, Latin-1 160 to 255 (accented letters,
 * the pound, yen and cent signs, the degree sign...), and the Greek
 * alphabet with the signs of mathematics that Inter has (the minus, sum,
 * product, integral and root signs, infinity, the partial d, primes,
 * arrows, the comparisons: the list is SDFFONT_BAKED_EXTRA in
 * render/sdffont_baked.h; render/formula.h sets them as formulas). Text is UTF-8, as C
 * source files are: an e with an acute accent is the two bytes "\xC3\xA9".
 * A character the font lacks, or a byte that is not UTF-8, is drawn as '?';
 * a control character ('\n' among them) draws nothing and takes no room.
 * Pairs of letters are KERNED as the font says ("AV" sits closer than an A
 * and a V apart).
 *
 * 'size' IS THE CAPITALS' HEIGHT, exactly as in font_draw_text: pos.y is
 * the TOP of the capitals and the baseline is at pos.y + size, so a call can
 * swap one font for the other and keep its place. (Inter's descenders reach
 * about size / 3 below the baseline, as the vector font's do.) Sizes and
 * places are the renderer's logical units.
 *
 * SDFFONT_TABULAR gives every digit the same advance (the widest digit's),
 * each centred in it, and kerns no digit: a number that changes every tick
 * keeps its width and its digits their columns. (Inter has such figures as
 * an OpenType feature, 'tnum'; the bake reads plain outlines, so the layout
 * does it.)
 *
 * TWO HALVES:
 *   PURE (no GPU, no renderer, no allocation): decoding UTF-8, measuring,
 *     and sdffont_layout, which turns a string into quads (a screen box and
 *     a box of the atlas each) in the caller's array. A test or a layout
 *     pass measures text headless.
 *   GPU: an SdfFont holds one texture a face. sdffont_gpu_init makes them
 *     from the baked bytes; sdffont_draw_text pushes a string's quads
 *     through the renderer's picture calls. For a collecting renderer (the
 *     tests, no GPU) sdffont_test_init makes an SdfFont of test textures.
 *
 * HOW IT IS DRAWN: the glyphs' quads go into runs of the DISTANCE kind
 * (render/layer.h), whose shader cuts the field at the outline over one
 * pixel: a sharp edge at any size, in the scene (where bright text blooms
 * like anything else) and in an interface layer (where it does not).
 *
 * Ownership: every 'text' is BORROWED for the call. Output arrays are the
 * CALLER'S, with their length passed in. An SdfFont OWNS its GPU textures
 * from sdffont_gpu_init to sdffont_gpu_shutdown; whoever made it (a host, a
 * game's GPU hooks) shuts it down before the device goes. Nothing here
 * allocates in a frame.
 *
 * Example (from labs/game/lab_sdffont.c):
 *     sdffont_draw_text(r, f, SDFFONT_SEMIBOLD, "Tabular", vec2(NUMBER_X, NUMBER_Y), LABEL_SIZE, FONT_ALIGN_LEFT, 0, DIM);
 *     sdffont_draw_text(r, f, SDFFONT_REGULAR, number, vec2(NUMBER_X, NUMBER_Y + NUMBER_STEP), NUMBER_SIZE,
 *                       FONT_ALIGN_LEFT, SDFFONT_TABULAR, TEXT);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "core/math.h"
#include "render/font.h"       /* FontAlign: the same three as the vector font */
#include "render/renderer.h"
#include "render/texture.h"

/* The two faces (weights). SDFFONT_FACE_COUNT is how many there are. */
typedef enum SdfFace {
    SDFFONT_REGULAR,    /* Inter Regular: running text, values */
    SDFFONT_SEMIBOLD,   /* Inter SemiBold: titles, labels, what must stand out */
    SDFFONT_FACE_COUNT
} SdfFace;

/* Flags for measuring, layout and drawing; 0 for none. */
enum {
    SDFFONT_TABULAR = 1 << 0,   /* every digit as wide as the widest, centred, unkerned (see above) */
};

/* One glyph ready to draw: where it goes on the screen and which part of
 * the face's atlas it shows. The box is larger than the letter: it holds
 * the field's spread all round. */
typedef struct SdfQuad {
    float x0, y0, x1, y1;   /* the screen box: top-left and bottom-right corners (y grows down) */
    float u0, v0, u1, v1;   /* the same corners in the atlas, 0..1 */
} SdfQuad;

/* A face's line measures at one size, in the same units as the size. */
typedef struct SdfLineMetrics {
    float cap_height;    /* the capitals' height: 'size' itself */
    float ascent;        /* from the baseline up to the top of the tallest glyphs (accented capitals) */
    float descent;       /* from the baseline down to the lowest (g, j, p, q, y), positive */
    float line_gap;      /* extra room the font asks for between lines (0 for Inter) */
    float line_height;   /* one baseline to the next: ascent + descent + line_gap */
    float em;            /* the em square's side: what a "point size" names (size / 0.73 for Inter) */
} SdfLineMetrics;

/* The font on the GPU: one atlas a face. A plain value its maker holds. */
typedef struct SdfFont {
    Texture atlas[SDFFONT_FACE_COUNT];   /* OWNED from sdffont_gpu_init to sdffont_gpu_shutdown; zeroed: not made */
} SdfFont;

/* ---- Pure: no GPU ------------------------------------------------------- */

/* Reads one UTF-8 character at '*text' and moves '*text' past it; returns
 * its Unicode code point. At the '\0' it returns 0 and does not move. A
 * byte that does not start a well-formed character (a stray continuation
 * byte, a cut-off or overlong sequence, a surrogate) gives '?' and moves on
 * ONE byte, so decoding never stalls and never reads past the '\0'. */
int sdffont_utf8_next(const char **text);

/* The face's line measures at 'size' (the capitals' height). An unknown
 * face gives the regular one's, here and in every call below. */
SdfLineMetrics sdffont_line_metrics(SdfFace face, float size);

/* How far the pen travels over 'text' as one line at 'size': the sum of
 * the glyphs' advances and their kerning. 0 for "" and NULL. It grows in
 * step with the size (twice the size, twice the width). */
float sdffont_text_width(SdfFace face, const char *text, float size, int flags);

/* One line of wrapped text: the bytes text[start .. start + length - 1].
 * Not a C string (it does not end in '\0'): it points into the caller's
 * text. The same shape as the vector font's VecFontSpan. */
typedef struct SdfSpan {
    int start;
    int length;
} SdfSpan;

/* (A word too wide for a line is broken just after a dash, a slash, an
 * underscore, a stop, a comma, a closing bracket or '=' in it when it has
 * one past its first two letters, else where the line is full.)
 * The most bytes one line of sdffont_wrap holds: a longer run with no
 * space in it is broken there even if it would fit the width. */
enum { SDFFONT_WRAP_LINE_BYTES = 255 };

/* Splits 'text' into lines at most 'max_width' wide at 'size', by the
 * rules of the vector font's vecfont_wrap (render/vecfont.h):
 *   - lines break at spaces; the spaces at a break belong to no line, and
 *     spaces at the end of a line are left out of its span;
 *   - a '\n' always ends a line ("a\n\nb" is three lines, the middle one
 *     empty); a '\n' at the very end does not start another line;
 *   - a word wider than 'max_width' on its own is hard-broken: as many of
 *     its characters as fit (at least one; never inside a UTF-8 character),
 *     the rest on the next line;
 *   - max_width <= 0 means no limit (lines end only at '\n').
 * Widths are sdffont_text_width's (kerning and 'flags' included). Writes
 * at most 'max_spans' lines to 'out' (caller-owned; may be NULL when
 * max_spans is 0) and returns how many lines the WHOLE text needs, as
 * snprintf does. "" and NULL are 0 lines. Pure. (Defined in
 * render/sdffont_wrap.c.) */
int sdffont_wrap(SdfFace face, const char *text, float size, float max_width, int flags, SdfSpan *out, int max_spans);

/* How many logical units of distance one face's field spans at 'size',
 * from "as far outside as it knows" to "as far inside": what a shader
 * needs to turn the field into a sharp edge (the interface pass uses it). */
float sdffont_field_range(SdfFace face, float size);

/* Lays 'text' out as one line: the capitals' top at pos.y, and pos.x the
 * left edge, centre or right edge by 'align' (of sdffont_text_width).
 * Writes at most 'max' quads to 'out' (caller-owned; may be NULL when max
 * is 0), in reading order, and returns how many the text HAS, as snprintf
 * does: more than 'max' means some were left out. A space, a control
 * character and the soft hyphen have no quad. */
int sdffont_layout(SdfFace face, const char *text, Vec2 pos, float size, FontAlign align, int flags,
                   SdfQuad *out, int max);

/* ---- The GPU half ------------------------------------------------------- */

/* Zeroes '*f', then makes each face's texture on 'gpu' (BORROWED) from the
 * baked atlas. False (logged, '*f' left zeroed, nothing kept) if the GPU
 * refuses: text is then simply not drawn. Main thread; allocates and frees
 * one temporary copy of each atlas. */
bool sdffont_gpu_init(SdfFont *f, SDL_GPUDevice *gpu);

/* Releases the textures and zeroes '*f'. Safe on a zeroed SdfFont. Not for
 * one made by sdffont_test_init: nothing of it is the GPU's, and it needs
 * no shutdown. */
void sdffont_gpu_shutdown(SdfFont *f, SDL_GPUDevice *gpu);

/* Makes '*f' usable with a COLLECTING renderer (render/renderer.h: tests,
 * no GPU): each face gets a renderer_test_texture of its atlas's size (the
 * last two of them, so a test's own low-numbered ones stay apart). Never
 * for a real renderer. Nothing to release. */
void sdffont_test_init(SdfFont *f);

/* True if 'f' can draw 'face': its texture was made. */
bool sdffont_ready(const SdfFont *f, SdfFace face);

/* Draws 'text' in 'face': font_draw_text's meaning of pos, size and align
 * (see the top). 'flags': SDFFONT_TABULAR or 0. Six vertices a quad of
 * sdffont_layout, all in one draw run when nothing else is drawn between.
 * Draws nothing if 'f' is NULL or the face's texture was never made, so a
 * caller may draw without checking. 'f' and 'text' are BORROWED; the
 * textures must live until renderer_end_frame. */
void sdffont_draw_text(Renderer *r, const SdfFont *f, SdfFace face, const char *text, Vec2 pos, float size,
                       FontAlign align, int flags, Color color);

/* ---- The renderer's own font ---------------------------------------------------
 * Every Renderer can carry the two faces (Renderer.font_atlas), so any code
 * that has a Renderer draws real text with no SdfFont of its own. They are
 * made the FIRST TIME they are asked for (about 3.5 MB of texture data and
 * a few milliseconds, once): a game that only uses the vector font never
 * pays for them. They are released with the renderer. A collecting
 * renderer (tests) carries the two test textures of sdffont_test_init from
 * the start. */

/* Draws 'text' as sdffont_draw_text does, with the renderer's own font,
 * making it first if this is the first call. Nothing is drawn if it could
 * not be made (logged once). */
void sdffont_draw(Renderer *r, SdfFace face, const char *text, Vec2 pos, float size, FontAlign align, int flags, Color color);
/* Makes the renderer's own font if it was never asked for, and says whether
 * 'face' can be drawn. A failure is remembered: it is not tried again. */
bool sdffont_renderer_use(Renderer *r, SdfFace face);
/* True when the renderer's own 'face' has been made (it never makes it). */
bool sdffont_renderer_ready(const Renderer *r, SdfFace face);
/* The renderer's own use: init makes Renderer.font_atlas now (a collecting
 * renderer's test textures: renderer_begin_collect; else sdffont_renderer_use
 * calls it), shutdown releases it (renderer_shutdown). init logs and
 * returns false when the GPU refuses; the renderer goes on without. */
bool sdffont_renderer_init(Renderer *r);
void sdffont_renderer_shutdown(Renderer *r);
