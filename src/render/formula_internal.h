/* =============================================================================
 * render/formula_internal.h: what the files behind render/formula.h share
 *
 * A formula goes through two steps, each a file:
 *   formula_parse.c    the markup's characters into a TREE of nodes (a
 *                      fraction is a node with two children, a power a node
 *                      with a base and what is raised ...);
 *   formula_layout.c   the tree into ITEMS with places: glyphs, rules and
 *                      strokes (formula_box.c makes the single shapes).
 * formula_draw.c draws the items. A game or a host includes
 * render/formula.h and never this.
 *
 * THE TREE IS AN ARRAY. No node is allocated: they are the elements of one
 * fixed array inside a FormulaParse, and a node names another by its INDEX
 * in that array (a short, -1 for "none"), not by a pointer. An index stays
 * right when the struct is copied, and the whole tree is gone when the
 * FormulaParse goes out of scope (it lives on formula_layout's stack).
 *
 * Ownership: a FormulaParse BORROWS the markup ('src') for as long as it is
 * read; nodes of words and names point into it by offset and length.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/formula.h"

/* What a node is. 'first' is always the node's first (or only) child. */
typedef enum FormulaNodeKind {
    FN_ROW,       /* things side by side: 'first' and then each one's 'next' */
    FN_SYM,       /* one glyph: 'cp' its code point (or an FS_ value: a sign made here) */
    FN_TEXT,      /* a run of characters of the markup, upright: src[cp .. cp + len - 1] (a number, words, sin) */
    FN_FRAC,      /* 'first' over 'a' */
    FN_SQRT,      /* the root of 'first'; 'a' its degree or -1 */
    FN_FENCE,     /* 'first' between brackets: 'open' and 'close' are FF_ values */
    FN_ACCENT,    /* 'first' with a mark over it: 'open' is an FA_ value */
    FN_BIGOP,     /* a big sign: 'cp' its code point */
    FN_SPACE,     /* an empty width: 'cp' hundredths of the capitals' height */
    FN_PART,      /* 'first' under a name: src[cp .. cp + len - 1] */
    FN_SCRIPTS,   /* 'first' with 'a' raised (or -1), 'b' lowered (or -1) and 'open' primes */
} FormulaNodeKind;

/* How a node is spaced from its neighbours (TeX's classes, fewer). */
typedef enum FormulaClass {
    FC_ORD,      /* a letter, a number, a fraction: no space of its own */
    FC_BIN,      /* + - x: a space each side when it stands BETWEEN two things */
    FC_REL,      /* = < >: a wider space each side */
    FC_PUNCT,    /* a comma: a space after */
    FC_BIGOP,    /* a sum, an integral: a space after */
    FC_FUNC,     /* sin, ln: a space after unless a bracket follows */
    FC_NONE,     /* nothing stood before (the start of a row) */
} FormulaClass;

/* Node flags. */
enum {
    FNF_SLANT  = 1 << 0,   /* drawn slanted: a variable */
    FNF_BOLD   = 1 << 1,   /* drawn in the bold face */
    FNF_FLIP   = 1 << 2,   /* drawn upside down (the nabla from the delta) */
    FNF_LIMITS = 1 << 3,   /* what is raised and lowered goes above and below it (a sum, lim) */
};

/* Signs with no glyph of their own: an FN_SYM's 'cp' (above Unicode's range). */
enum {
    FS_PROPTO = 0x200000,   /* the infinity sign with its right end cut off */
    FS_EQUIV,               /* three rules */
    FS_LL,                  /* two less-than signs */
    FS_GG,                  /* two greater-than signs */
};

/* Brackets (FN_FENCE's 'open' and 'close'). */
enum { FF_NONE, FF_ROUND, FF_SQUARE, FF_CURLY, FF_BAR, FF_ANGLE };

/* Marks over a thing (FN_ACCENT's 'open'). */
enum { FA_DOT, FA_DDOT, FA_VEC, FA_HAT, FA_BAR };

/* One node of the tree. 16 bytes. */
typedef struct FormulaNode {
    unsigned char kind;    /* a FormulaNodeKind */
    unsigned char cls;     /* a FormulaClass */
    unsigned char flags;   /* FNF_ bits */
    unsigned char open;    /* by kind: see FormulaNodeKind */
    unsigned char close;   /* FN_FENCE: the closing bracket */
    unsigned char spare;   /* always 0 */
    short first, next;     /* the first child; the next node of the row this one is in; -1: none */
    short a, b;            /* more children, by kind; -1: none */
    short len;             /* FN_TEXT, FN_PART: bytes of the markup */
    int   cp;              /* by kind: see FormulaNodeKind */
} FormulaNode;

/* The markup being read and the tree made of it. */
typedef struct FormulaParse {
    const char *src;       /* BORROWED: the markup */
    int   at;              /* the next byte to read */
    int   count;           /* nodes used */
    int   depth;           /* groups open now (FORMULA_MAX_DEPTH) */
    int   bold;            /* above 0: inside \bold{...} */
    int   root;            /* the whole formula's row, or -1 after an error */
    int   error_at;        /* where reading stopped */
    const char *error;     /* why (a constant string), or NULL: no error */
    FormulaNode nodes[FORMULA_MAX_NODES];
} FormulaParse;

/* ---- formula_parse.c ---- */

/* Reads 'markup' into '*p' (written whole). True and p->root set when it
 * is well formed; else false with p->error and p->error_at. */
bool formula_parse(FormulaParse *p, const char *markup);

/* ---- formula_box.c: the single shapes ---- */

/* A box on a baseline: how wide, how far above the baseline it reaches and
 * how far below (both positive), and how far its top right leans past its
 * width (a slanted letter: what is raised after it moves that much right). */
typedef struct FormulaBoxed {
    float w, asc, desc, lean;
} FormulaBoxed;

/* A layout in progress: the items go into 'out'. */
typedef struct FormulaLay {
    const FormulaParse *p;
    Formula *out;
    float axis;        /* the height of the minus sign's middle above the baseline, as a share of the size */
    float rule;        /* the minus sign's thickness as a share of the size: every rule and stroke follows it */
    float min_size;    /* nothing is laid out smaller (powers of powers stop shrinking) */
    bool  full;        /* an item or a part did not fit: the formula is too long */
} FormulaLay;

/* Where the items and parts stood at one moment: everything added since
 * is one node's, and can be moved together. */
typedef struct FormulaMark {
    int items, parts;
} FormulaMark;

FormulaMark formula_mark(const FormulaLay *l);

/* Moves every item and part added since 'from' by (dx, dy); the second
 * moves those added from 'from' up to (not including) 'to'. */
void formula_shift(FormulaLay *l, FormulaMark from, float dx, float dy);
void formula_shift_range(FormulaLay *l, FormulaMark from, FormulaMark to, float dx, float dy);

/* Adds one glyph with its pen at x = 0 on the baseline y = 0 (above the
 * baseline is NEGATIVE y, as on the screen) and returns its box; 'flags':
 * FNF_SLANT, FNF_BOLD, FNF_FLIP. A code point the font lacks is drawn as '?'. */
FormulaBoxed formula_add_glyph(FormulaLay *l, int cp, float size, int flags);

/* The same glyph made 'sx' times wider and 'sy' times taller, its middle
 * 'centre' above the baseline: a bracket that grows. */
FormulaBoxed formula_add_stretched(FormulaLay *l, int cp, float size, float sx, float sy, float centre);

/* Adds 'len' bytes of 'text' as upright words from x = 0. */
FormulaBoxed formula_add_text(FormulaLay *l, const char *text, int len, float size, bool bold);

/* Adds a filled box from (x0, y0) to (x1, y1), and a line with round ends. */
void formula_add_rule(FormulaLay *l, float x0, float y0, float x1, float y1);
void formula_add_stroke(FormulaLay *l, float x0, float y0, float x1, float y1, float thickness);

/* Adds one of the signs made here (FS_ values) and returns its box. */
FormulaBoxed formula_add_made(FormulaLay *l, int sign, float size);

/* A root sign over a box 'inner' that starts at x = 0: adds its strokes and
 * roof and returns the whole's box; '*inner_x' gets how far right the
 * inner box must then be moved, '*hook_x' and '*hook_y' where a degree sits
 * (its right end and its baseline). */
FormulaBoxed formula_add_root(FormulaLay *l, FormulaBoxed inner, float size, float *inner_x, float *hook_x, float *hook_y);

/* One bracket of kind 'fence' (FF_) for a content reaching 'half' above
 * and below the maths axis, its left edge at x = 0; 'closing' picks the
 * right-hand one. Returns its box. */
FormulaBoxed formula_add_fence(FormulaLay *l, int fence, bool closing, float half, float size);

/* A mark (FA_) over a box 'base' that starts at x = 0. Returns the box of
 * base and mark together. */
FormulaBoxed formula_add_accent(FormulaLay *l, int accent, FormulaBoxed base, float size);
