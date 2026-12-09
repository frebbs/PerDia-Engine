/* =============================================================================
 * render/formula.h: TYPESET MATHS: a formula from a line of markup, laid out
 * and drawn as a textbook prints it
 *
 * "P^2 / a^3 = 1" is how an equation is typed; a person who has never read
 * one needs it DRAWN: the fraction with its bar, the powers raised, the root
 * sign over what it covers, brackets as tall as what they hold, Greek
 * letters. This file turns a small markup into that picture, in the real
 * font (render/sdffont.h), and lets a caller NAME parts of a formula so
 * that one can be lit up while a voice says "the distance, cubed", or
 * found under the pointer.
 *
 * THE MARKUP is a subset of TeX's maths, chosen because it is the one
 * notation for formulas that is written in plain ASCII, is documented
 * everywhere, and that a person who knows it need not learn again. What is
 * read:
 *
 *   x  M  2.5        a letter is a VARIABLE (drawn slanted); digits make a
 *                    number (upright). Spaces mean nothing: "a b" is "ab".
 *   + - = < > , ;    the signs, spaced as maths is ("-" is a true minus).
 *     / ! : * ' |    Also  <=  >=  !=  ->  for the signs they look like.
 *   x^2  x_i  x_i^2  a power and an index. One letter, one number or one
 *   x^{n+1}  r_{ij}  command is taken; more goes in braces.
 *   x'  x''          primes: a rate of change.
 *   { ... }          a group: one thing to what stands before it.
 *   ( ) [ ] \{ \}    brackets. A pair GROWS to the height of what it holds
 *   | ... |          (so does a pair of bars, and \langle ... \rangle).
 *   \frac{a}{b}      a fraction with a bar.
 *   \sqrt{x}  \sqrt[3]{x}     a root, and a root with its degree.
 *   \sum_{j}^{n}  \prod  \int_a^b  \lim_{x \to 0}
 *                    the big signs, their limits above and below (beside
 *                    the integral).
 *   \alpha ... \omega  \Gamma ... \Omega     Greek, by TeX's names
 *                    (\epsilon, \varepsilon, \theta, \vartheta, \phi, \varphi).
 *   \dot{x} \ddot{x} \vec{v} \hat{r} \bar{x}   a dot or two (rates of
 *                    change), an arrow, a hat, a bar over something.
 *   \bold{F}         bold and upright: a vector the other way.
 *   \abs{x}          the same as |x|.
 *   \times \cdot \pm \mp \div \le \ge \ne \approx \sim \propto \equiv \ll \gg
 *   \to \leftarrow \leftrightarrow \implies
 *   \infty \partial \nabla \deg \hbar \ell \prime \dots
 *   \sin \cos \tan \cot \sinh \cosh \tanh \coth \arcsin \arccos \arctan
 *   \ln \log \exp \min \max \erf \sinc       named functions, upright.
 *   \text{any words}  words inside a formula, upright, spaces kept.
 *   \,  \;  \quad  ~  spaces: thin, thick, an em, and a word's space.
 *   \%  \#  \&  \_   those characters.
 *   \left  \right    read and ignored (brackets grow by themselves).
 *   \part{name}{...} NAMES what is in the second braces (below).
 * formula_command_count / formula_command_name list every word after a
 * backslash, for a test or a help page.
 *
 * A NAMED PART. \part{distance}{a^3} draws a^3 and remembers its box under
 * the name "distance" (at most FORMULA_NAME_BYTES - 1 letters, digits,
 * spaces, '_' or '-'). Parts may nest, and one name may be given to several
 * parts (every m of a formula as "mass"). formula_draw lights every part of
 * one name: its glyphs in the caller's colour on a soft box.
 * formula_part_at says which part holds a point (the smallest, so a part
 * inside a part is found); formula_part_box gives a name's box.
 *
 * MALFORMED MARKUP NEVER FAILS TO DRAW. An unknown command, a brace or a
 * bracket without its partner, a missing argument, a character that is not
 * printable ASCII, a formula too long for the fixed buffers: formula_layout
 * returns false, says why (Formula.error, error_at) and lays the markup out
 * as PLAIN TEXT, exactly as it was typed, so the reader still sees it and
 * its author sees what to fix.
 *
 * TOO WIDE. With a 'max_width' above 0: a formula up to a quarter too wide
 * is laid out SMALLER so it fits on its one line (a formula reads best
 * unbroken); a wider one is BROKEN at its outermost = < > + - signs, the
 * later lines indented; and if a line still does not fit, the whole is made
 * smaller until it does. A named part is never split across lines.
 *
 * WHAT IS NOT A GLYPH OF THE FONT. Inter has no nabla, no "proportional
 * to", no "identical to", no angle brackets and no accents that sit over
 * any letter. They are made here: the nabla is the capital delta turned
 * over, minus-or-plus the plus-or-minus turned over, "proportional to" the
 * infinity sign with its right end cut off, "identical to" three rules;
 * root signs, angle brackets, bars, vector arrows and hats are strokes of
 * the fraction bar's weight.
 *
 * TWO HALVES, as render/sdffont.h has:
 *   PURE     formula_layout and the questions about its result: no GPU, no
 *            renderer, no allocation. A test or a tick's pass uses it.
 *   DRAWING  formula_draw pushes a laid-out formula through the renderer.
 *
 * Pattern: a plain value filled by one call. Ownership: a Formula is the
 * CALLER'S, about 16 KB, fine on the stack or in a static; it points at
 * nothing but a constant string (its error) and may be copied. 'markup' and
 * every name are BORROWED for the call. Nothing is allocated: the parser's
 * nodes live on the stack of formula_layout (FORMULA_MAX_NODES of them).
 *
 * Example (from labs/game/lab_formula.c):
 *     Formula f;
 *     (void)formula_layout(&f, "\\part{period}{P^2} = \\part{distance}{a^3}", 44.0f, 0.0f);
 *     formula_draw(r, &f, vec2(BIG_X - f.width * 0.5f, BIG_Y), WORDS, s->lit_name, LIT);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render/renderer.h"

/* The fixed sizes: what one formula may hold. A formula past any of them
 * is "too long": laid out as plain text, as any other malformed one. */
enum {
    FORMULA_MAX_ITEMS  = 320,   /* glyphs, rules and strokes drawn */
    FORMULA_MAX_PARTS  = 24,    /* named parts */
    FORMULA_NAME_BYTES = 24,    /* a part's name with its '\0' */
    FORMULA_MAX_NODES  = 288,   /* the parser's nodes: about one a symbol, group or command */
    FORMULA_MAX_DEPTH  = 24,    /* groups inside groups */
};

/* What one item of a laid-out formula is. */
typedef enum FormulaItemKind {
    FORMULA_GLYPH,    /* a glyph of the real font: a quad of its atlas */
    FORMULA_RULE,     /* a filled box: a fraction's bar, a root's roof, an absolute value's bar */
    FORMULA_STROKE,   /* a line with round ends: a root sign, an arrow, an angle bracket */
} FormulaItemKind;

/* One thing to draw, in the formula's own units: its top-left corner is
 * (0, 0), y grows downwards, and one unit is one logical unit of the
 * renderer at the size it was laid out for. */
typedef struct FormulaItem {
    float x0, y0, x1, y1;         /* GLYPH and RULE: the box's top-left and bottom-right corners (a glyph's box holds the
                                   * field's spread round the letter). STROKE: the line from (x0, y0) to (x1, y1) */
    float u0, v0, u1, v1;         /* GLYPH: the same corners in the face's atlas, 0..1 (v0 > v1: drawn upside down) */
    float lean_top, lean_bottom;  /* GLYPH: how far right the box's top and bottom edges are pushed (a slanted letter) */
    float thickness;              /* STROKE: the line's width */
    unsigned char kind;           /* a FormulaItemKind */
    unsigned char face;           /* GLYPH: an SdfFace (render/sdffont.h) */
    signed char   part;           /* the innermost named part it belongs to (an index into Formula.parts), or -1 */
    unsigned char spare;          /* always 0 */
} FormulaItem;

/* One named part: its name, its box in the formula's units, and which
 * items it holds (items[first .. first + count - 1], parts inside it
 * included). */
typedef struct FormulaPart {
    char  name[FORMULA_NAME_BYTES];
    float x, y, w, h;
    int   first, count;
} FormulaPart;

/* A box in the formula's units: top-left corner, width, height. */
typedef struct FormulaBox {
    float x, y, w, h;
} FormulaBox;

/* A formula laid out. Filled whole by formula_layout; read its fields. */
typedef struct Formula {
    float width, height;    /* the whole formula's box; its top-left corner is (0, 0) */
    float baseline;         /* y of the first line's baseline */
    float size;             /* the capitals' height it was laid out at: the size asked for, or smaller (TOO WIDE above) */
    int   lines;            /* 1, or more when it was broken */
    int   item_count;
    int   part_count;
    bool  ok;               /* false: the markup was malformed and 'items' are its plain text */
    bool  spare[3];         /* always false */
    int   error_at;         /* the byte of the markup where reading stopped (-1 when ok) */
    const char *error;      /* why, a constant string in English for the formula's author (NULL when ok) */
    FormulaItem items[FORMULA_MAX_ITEMS];
    FormulaPart parts[FORMULA_MAX_PARTS];
} Formula;

/* ---- Pure: no GPU ------------------------------------------------------- */

/* Reads 'markup' (the top of this file) and lays it out with capitals
 * 'size' units tall, on lines at most 'max_width' wide (0 or less: one
 * line of any width; TOO WIDE above). '*out' is written whole. True when
 * the markup was well formed; false when it was not and '*out' holds its
 * plain text instead (NULL or "": false and nothing to draw). Pure: the
 * same arguments give the same bytes. */
bool formula_layout(Formula *out, const char *markup, float size, float max_width);

/* True when 'markup' is well formed, without laying anything out; else
 * '*error' (may be NULL) gets the reason and '*error_at' (may be NULL) the
 * byte where reading stopped. For a host's test of its own formulas. */
bool formula_check(const char *markup, const char **error, int *error_at);

/* The index of the next part called 'name' after part number 'after'
 * (-1 to start from the first), or -1 when there is none. */
int formula_part_find(const Formula *f, const char *name, int after);

/* The box round EVERY part called 'name' in '*out' (may be NULL), in the
 * formula's units. False when the formula has no such part. */
bool formula_part_box(const Formula *f, const char *name, FormulaBox *out);

/* The part that holds the point (x, y) of the formula's units: the one
 * with the smallest box when parts nest, each box taken 'pad' units larger
 * all round (a pointer need not hit a thin letter exactly). -1: none. */
int formula_part_at(const Formula *f, float x, float y, float pad);

/* Every command of the markup (a word after a backslash), for a test or a
 * help page: how many there are, the name of number 'index' (NULL out of
 * range), and the code point it draws (0: it draws no glyph of its own: a
 * structure, a space, a sign made of strokes). */
int         formula_command_count(void);
const char *formula_command_name(int index);
int         formula_command_codepoint(int index);

/* ---- Drawing ------------------------------------------------------------ */

/* Draws 'f' with its top-left corner at 'top_left' in 'color', through
 * the renderer's own font (made on first use; nothing is drawn if it
 * cannot be made). 'lit' (NULL: none) names the parts to light up: their
 * glyphs in 'lit_color' on a soft round box of that colour. In the layer
 * and at the scale in force; no rule or stroke is drawn thinner than one
 * unit. 'f' is only read. */
void formula_draw(Renderer *r, const Formula *f, Vec2 top_left, Color color, const char *lit, Color lit_color);
