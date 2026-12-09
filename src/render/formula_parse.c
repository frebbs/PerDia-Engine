/* =============================================================================
 * render/formula_parse.c: a formula's markup read into a tree (render/formula.h)
 *
 * A RECURSIVE DESCENT parser: one function for each thing the markup can
 * hold, each calling the others for what is inside it. parse_row reads
 * things side by side until the character that closes it; parse_atom reads
 * ONE thing (a letter, a number, a group, a command with its arguments) and
 * then whatever is raised or lowered on it. A group inside a group is a
 * call inside a call, and 'depth' stops a markup of a thousand open braces
 * from using up the stack.
 *
 * ERRORS. The first thing that cannot be read sets p->error (a constant
 * string) and p->error_at, and every function then returns -1 at once: no
 * second error is looked for. The caller draws the markup as plain text.
 *
 * Nothing is allocated: a node is the next free element of p->nodes.
 * ============================================================================= */

#include "render/formula_internal.h"

#include <SDL3/SDL_stdinc.h>

/* What a command (a word after a backslash) is. */
typedef enum CommandKind {
    CK_SYM,       /* one glyph: 'cp', 'cls', 'flags' */
    CK_MADE,      /* a sign made here: 'cp' is an FS_ value */
    CK_BIGOP,     /* a big sign */
    CK_FUNC,      /* a named function: its own letters, upright */
    CK_FRAC, CK_SQRT, CK_TEXT, CK_PART, CK_BOLD, CK_ABS,
    CK_ACCENT,    /* 'cp' is an FA_ value */
    CK_SPACE,     /* 'cp' hundredths of the capitals' height */
    CK_IGNORE,    /* \left, \right */
    CK_LANGLE,    /* opens an angle bracket */
    CK_RANGLE,    /* closes one: only read as a row's end */
} CommandKind;

typedef struct Command {
    const char *name;
    unsigned char kind, cls, flags;
    int cp;
} Command;

#define GREEK(name, cp) { name, CK_SYM, FC_ORD, FNF_SLANT, cp }   /* a small Greek letter: a variable */
#define UPPER(name, cp) { name, CK_SYM, FC_ORD, 0, cp }           /* a Greek capital: upright, as in print */
#define SIGN(name, cls, cp) { name, CK_SYM, cls, 0, cp }
#define FUNC(name) { name, CK_FUNC, FC_FUNC, 0, 0 }

/* Every command. A plain search finds one: the list is short and a
 * formula has a handful. */
static const Command COMMANDS[] = {
    GREEK("alpha", 0x3B1), GREEK("beta", 0x3B2), GREEK("gamma", 0x3B3), GREEK("delta", 0x3B4),
    GREEK("epsilon", 0x3F5), GREEK("varepsilon", 0x3B5), GREEK("zeta", 0x3B6), GREEK("eta", 0x3B7),
    GREEK("theta", 0x3B8), GREEK("vartheta", 0x3D1), GREEK("iota", 0x3B9), GREEK("kappa", 0x3BA),
    GREEK("lambda", 0x3BB), GREEK("mu", 0x3BC), GREEK("nu", 0x3BD), GREEK("xi", 0x3BE), GREEK("pi", 0x3C0),
    GREEK("rho", 0x3C1), GREEK("sigma", 0x3C3), GREEK("tau", 0x3C4), GREEK("upsilon", 0x3C5),
    GREEK("phi", 0x3D5), GREEK("varphi", 0x3C6), GREEK("chi", 0x3C7), GREEK("psi", 0x3C8), GREEK("omega", 0x3C9),
    UPPER("Gamma", 0x393), UPPER("Delta", 0x394), UPPER("Theta", 0x398), UPPER("Lambda", 0x39B), UPPER("Xi", 0x39E),
    UPPER("Pi", 0x3A0), UPPER("Sigma", 0x3A3), UPPER("Upsilon", 0x3A5), UPPER("Phi", 0x3A6), UPPER("Psi", 0x3A8),
    UPPER("Omega", 0x3A9),
    SIGN("times", FC_BIN, 0xD7), SIGN("cdot", FC_BIN, 0xB7), SIGN("pm", FC_BIN, 0xB1), SIGN("div", FC_BIN, 0xF7),
    { "mp", CK_SYM, FC_BIN, FNF_FLIP, 0xB1 },
    SIGN("le", FC_REL, 0x2264), SIGN("leq", FC_REL, 0x2264), SIGN("ge", FC_REL, 0x2265), SIGN("geq", FC_REL, 0x2265),
    SIGN("ne", FC_REL, 0x2260), SIGN("neq", FC_REL, 0x2260), SIGN("approx", FC_REL, 0x2248), SIGN("sim", FC_REL, '~'),
    SIGN("to", FC_REL, 0x2192), SIGN("rightarrow", FC_REL, 0x2192), SIGN("leftarrow", FC_REL, 0x2190),
    SIGN("leftrightarrow", FC_REL, 0x2194), SIGN("implies", FC_REL, 0x21D2),
    { "propto", CK_MADE, FC_REL, 0, FS_PROPTO }, { "equiv", CK_MADE, FC_REL, 0, FS_EQUIV },
    { "ll", CK_MADE, FC_REL, 0, FS_LL }, { "gg", CK_MADE, FC_REL, 0, FS_GG },
    SIGN("infty", FC_ORD, 0x221E), SIGN("partial", FC_ORD, 0x2202), SIGN("deg", FC_ORD, 0xB0),
    { "nabla", CK_SYM, FC_ORD, FNF_FLIP, 0x394 }, { "hbar", CK_SYM, FC_ORD, FNF_SLANT, 0x127 },
    SIGN("ell", FC_ORD, 0x2113), SIGN("prime", FC_ORD, 0x2032), SIGN("dots", FC_ORD, 0x2026),
    { "sum", CK_BIGOP, FC_BIGOP, FNF_LIMITS, 0x2211 }, { "prod", CK_BIGOP, FC_BIGOP, FNF_LIMITS, 0x220F },
    { "int", CK_BIGOP, FC_BIGOP, 0, 0x222B },
    { "lim", CK_FUNC, FC_FUNC, FNF_LIMITS, 0 },
    FUNC("sin"), FUNC("cos"), FUNC("tan"), FUNC("cot"), FUNC("sinh"), FUNC("cosh"), FUNC("tanh"), FUNC("coth"),
    FUNC("arcsin"), FUNC("arccos"), FUNC("arctan"), FUNC("ln"), FUNC("log"), FUNC("exp"), FUNC("min"), FUNC("max"),
    FUNC("erf"), FUNC("sinc"),
    { "frac", CK_FRAC, FC_ORD, 0, 0 }, { "sqrt", CK_SQRT, FC_ORD, 0, 0 }, { "text", CK_TEXT, FC_ORD, 0, 0 },
    { "part", CK_PART, FC_ORD, 0, 0 }, { "bold", CK_BOLD, FC_ORD, 0, 0 }, { "abs", CK_ABS, FC_ORD, 0, 0 },
    { "dot", CK_ACCENT, FC_ORD, 0, FA_DOT }, { "ddot", CK_ACCENT, FC_ORD, 0, FA_DDOT },
    { "vec", CK_ACCENT, FC_ORD, 0, FA_VEC }, { "hat", CK_ACCENT, FC_ORD, 0, FA_HAT },
    { "bar", CK_ACCENT, FC_ORD, 0, FA_BAR },
    { "quad", CK_SPACE, FC_ORD, 0, 137 },
    { "left", CK_IGNORE, FC_ORD, 0, 0 }, { "right", CK_IGNORE, FC_ORD, 0, 0 },
    { "langle", CK_LANGLE, FC_ORD, 0, 0 }, { "rangle", CK_RANGLE, FC_ORD, 0, 0 },
};
enum { COMMAND_COUNT = (int)(sizeof(COMMANDS) / sizeof(COMMANDS[0])) };

int formula_command_count(void)
{
    return COMMAND_COUNT;
}

const char *formula_command_name(int index)
{
    return index >= 0 && index < COMMAND_COUNT ? COMMANDS[index].name : NULL;
}

int formula_command_codepoint(int index)
{
    if (index < 0 || index >= COMMAND_COUNT) return 0;
    const Command *c = &COMMANDS[index];
    return c->kind == CK_SYM || c->kind == CK_BIGOP ? c->cp : 0;
}

/* ---- Small steps ----------------------------------------------------------------- */

/* Notes the first error, at byte 'at'. Always returns -1: "no node". */
static int fail(FormulaParse *p, int at, const char *why)
{
    if (p->error == NULL) {
        p->error = why;
        p->error_at = at;
    }
    return -1;
}

static bool is_letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static void skip_spaces(FormulaParse *p)
{
    while (p->src[p->at] == ' ' || p->src[p->at] == '\n' || p->src[p->at] == '\t') p->at++;
}

/* A new node of 'kind', every link "none". -1 (an error noted) when the
 * array is full. */
static int new_node(FormulaParse *p, FormulaNodeKind kind, FormulaClass cls)
{
    if (p->count >= FORMULA_MAX_NODES) return fail(p, p->at, "the formula is too long");
    FormulaNode *n = &p->nodes[p->count];
    SDL_zerop(n);
    n->kind = (unsigned char)kind;
    n->cls = (unsigned char)cls;
    n->first = n->next = n->a = n->b = -1;
    return p->count++;
}

static int new_sym(FormulaParse *p, int cp, FormulaClass cls, int flags)
{
    const int n = new_node(p, FN_SYM, cls);
    if (n < 0) return -1;
    p->nodes[n].cp = cp;
    /* Inside \bold{...} everything is bold and upright. */
    p->nodes[n].flags = (unsigned char)(p->bold > 0 ? ((flags & ~FNF_SLANT) | FNF_BOLD) : flags);
    return n;
}

static int parse_row(FormulaParse *p, int stop);
static int parse_atom(FormulaParse *p, int stop, bool scripts, bool *ended);

/* The character that ends a row opened with 'stop' is next: 0 the end of
 * the markup, '}' ')' ']' '|' themselves, 'R' a backslash and a closing
 * brace, 'A' the command rangle. */
static bool at_stop(const FormulaParse *p, int stop)
{
    const char *s = p->src + p->at;
    if (stop == 'R') return s[0] == '\\' && s[1] == '}';
    if (stop == 'A') return SDL_strncmp(s, "\\rangle", 7) == 0 && !is_letter(s[7]);
    return s[0] == (char)stop;
}

/* Things side by side until 'stop', which is read too. The row's node. */
static int parse_row(FormulaParse *p, int stop)
{
    const int open_at = p->at;
    if (p->depth >= FORMULA_MAX_DEPTH) return fail(p, p->at, "too many groups inside each other");
    p->depth++;
    const int row = new_node(p, FN_ROW, FC_ORD);
    int last = -1;
    while (row >= 0 && p->error == NULL) {
        bool ended = false;
        const int atom = parse_atom(p, stop, true, &ended);
        if (ended || atom < 0) break;
        if (last < 0) p->nodes[row].first = (short)atom;
        else p->nodes[last].next = (short)atom;
        last = atom;
    }
    p->depth--;
    if (p->error != NULL || row < 0) return -1;
    if (!at_stop(p, stop)) return fail(p, open_at, "a group or a bracket is opened and never closed");
    if (stop == 'R') p->at += 2;
    else if (stop == 'A') p->at += 7;
    else if (stop != 0) p->at += 1;
    return row;
}

/* An ARGUMENT: a group in braces, or else one thing (a letter, a whole
 * number, a command with its own arguments), WITHOUT what is raised or
 * lowered after it: in "x^a_b" the b is lowered on the x, not on the a. */
static int parse_arg(FormulaParse *p)
{
    skip_spaces(p);
    const char c = p->src[p->at];
    if (c == '{') {
        p->at++;
        return parse_row(p, '}');
    }
    if (c == '\0' || c == '}' || c == '^' || c == '_') return fail(p, p->at, "something is missing here");
    /* A command's argument may be a command with an argument, and so on
     * ("\\sqrt\\sqrt\\sqrt x"): counted like groups, so it cannot go on for ever. */
    if (p->depth >= FORMULA_MAX_DEPTH) return fail(p, p->at, "too many groups inside each other");
    p->depth++;
    bool ended = false;
    /* Stop 1 is never a character of a markup: nothing ends this "row" early. */
    const int atom = parse_atom(p, 1, false, &ended);
    p->depth--;
    if (atom < 0 && p->error == NULL) return fail(p, p->at, "something is missing here");
    return atom;
}

/* The raw characters between braces: a part's name, the words of \text.
 * '*start' and '*len' get where they are in the markup. False (an error
 * noted) without the braces. */
static bool parse_braced(FormulaParse *p, int *start, int *len)
{
    skip_spaces(p);
    if (p->src[p->at] != '{') {
        (void)fail(p, p->at, "a { is expected here");
        return false;
    }
    const int from = ++p->at;
    while (p->src[p->at] != '\0' && p->src[p->at] != '}') {
        const unsigned char c = (unsigned char)p->src[p->at];
        if (c < 32 || c > 126 || c == '{') {
            (void)fail(p, p->at, "only plain characters may stand here");
            return false;
        }
        p->at++;
    }
    if (p->src[p->at] != '}' || p->at - from > 255) {
        (void)fail(p, from - 1, p->src[p->at] != '}' ? "a { is opened and never closed" : "these words are too long");
        return false;
    }
    *start = from;
    *len = p->at - from;
    p->at++;
    return true;
}

/* 'first' between the brackets 'open' and 'close' (FF_). */
static int new_fence(FormulaParse *p, int open, int close, int first)
{
    const int n = first >= 0 ? new_node(p, FN_FENCE, FC_ORD) : -1;
    if (n < 0) return -1;
    p->nodes[n].open = (unsigned char)open;
    p->nodes[n].close = (unsigned char)close;
    p->nodes[n].first = (short)first;
    return n;
}

/* \part{name}{...}. */
static int parse_part(FormulaParse *p)
{
    int start = 0, len = 0;
    const int at = p->at;
    if (!parse_braced(p, &start, &len)) return -1;
    if (len == 0 || len >= FORMULA_NAME_BYTES) return fail(p, at, "a part's name must have 1 to 23 characters");
    for (int i = 0; i < len; i++) {
        const char c = p->src[start + i];
        if (!is_letter(c) && !is_digit(c) && c != ' ' && c != '_' && c != '-') {
            return fail(p, start + i, "a part's name holds letters, digits, spaces, _ and - only");
        }
    }
    const int body = parse_arg(p);
    const int n = body >= 0 ? new_node(p, FN_PART, FC_ORD) : -1;
    if (n < 0) return -1;
    p->nodes[n].first = (short)body;
    p->nodes[n].cp = start;
    p->nodes[n].len = (short)len;
    return n;
}

/* A command that takes arguments: \frac, \sqrt, \text, \bold, \abs, an accent. */
static int parse_structure(FormulaParse *p, const Command *c)
{
    if (c->kind == CK_PART) return parse_part(p);
    if (c->kind == CK_TEXT) {
        int start = 0, len = 0;
        if (!parse_braced(p, &start, &len)) return -1;
        const int n = new_node(p, FN_TEXT, FC_ORD);
        if (n < 0) return -1;
        p->nodes[n].cp = start;
        p->nodes[n].len = (short)len;
        if (p->bold > 0) p->nodes[n].flags = FNF_BOLD;
        return n;
    }
    if (c->kind == CK_BOLD) {
        p->bold++;
        const int body = parse_arg(p);
        p->bold--;
        return body;
    }
    if (c->kind == CK_ABS) return new_fence(p, FF_BAR, FF_BAR, parse_arg(p));
    int degree = -1;
    if (c->kind == CK_SQRT) {
        skip_spaces(p);
        if (p->src[p->at] == '[') {
            p->at++;
            degree = parse_row(p, ']');
            if (degree < 0) return -1;
        }
    }
    const int first = parse_arg(p);
    const int second = first >= 0 && c->kind == CK_FRAC ? parse_arg(p) : -1;
    if (first < 0 || (c->kind == CK_FRAC && second < 0)) return -1;
    const FormulaNodeKind kind = c->kind == CK_FRAC ? FN_FRAC : c->kind == CK_SQRT ? FN_SQRT : FN_ACCENT;
    const int n = new_node(p, kind, FC_ORD);
    if (n < 0) return -1;
    p->nodes[n].first = (short)first;
    p->nodes[n].a = (short)(c->kind == CK_FRAC ? second : degree);
    if (c->kind == CK_ACCENT) p->nodes[n].open = (unsigned char)c->cp;
    return n;
}

/* A backslash was read: a command, or one of the few two-character ones. */
static int parse_command(FormulaParse *p)
{
    const int at = p->at - 1;   /* the backslash */
    const char c = p->src[p->at];
    if (!is_letter(c)) {
        if (c != '\0') p->at++;
        switch (c) {
        case ',': case ';': case ' ': {
            const int n = new_node(p, FN_SPACE, FC_ORD);
            if (n >= 0) p->nodes[n].cp = c == ',' ? 23 : c == ';' ? 38 : 34;
            return n;
        }
        case '{': return new_fence(p, FF_CURLY, FF_CURLY, parse_row(p, 'R'));
        case '%': case '#': case '&': case '_': case '$': return new_sym(p, c, FC_ORD, 0);
        default:  return fail(p, at, "a command's name is expected after the backslash");
        }
    }
    int len = 0;
    while (is_letter(p->src[p->at + len])) len++;
    const Command *found = NULL;
    for (int i = 0; i < COMMAND_COUNT && found == NULL; i++) {
        if ((int)SDL_strlen(COMMANDS[i].name) == len && SDL_strncmp(COMMANDS[i].name, p->src + p->at, (size_t)len) == 0) {
            found = &COMMANDS[i];
        }
    }
    if (found == NULL) return fail(p, at, "this command is not known");
    const int name_at = p->at;
    p->at += len;
    switch (found->kind) {
    case CK_SYM:
    case CK_MADE:  return new_sym(p, found->cp, (FormulaClass)found->cls, found->flags);
    case CK_BIGOP:
    case CK_SPACE: {
        const int n = new_node(p, found->kind == CK_BIGOP ? FN_BIGOP : FN_SPACE, (FormulaClass)found->cls);
        if (n >= 0) p->nodes[n].cp = found->cp;
        if (n >= 0) p->nodes[n].flags = found->flags;
        return n;
    }
    case CK_FUNC: {   /* the command's own letters are the words drawn */
        const int n = new_node(p, FN_TEXT, FC_FUNC);
        if (n < 0) return -1;
        p->nodes[n].cp = name_at;
        p->nodes[n].len = (short)len;
        p->nodes[n].flags = found->flags;
        return n;
    }
    case CK_LANGLE: return new_fence(p, FF_ANGLE, FF_ANGLE, parse_row(p, 'A'));
    case CK_RANGLE: return fail(p, at, "a closing bracket has no opening one");
    case CK_IGNORE: return -2;   /* nothing: the caller reads on */
    default:        return parse_structure(p, found);
    }
}

/* One plain character: a letter, a number, a sign, a bracket. */
static int parse_plain(FormulaParse *p)
{
    const int at = p->at;
    const char c = p->src[p->at++];
    const char next = p->src[p->at];
    if (is_letter(c)) return new_sym(p, c, FC_ORD, FNF_SLANT);
    if (is_digit(c) || (c == '.' && is_digit(next))) {   /* a whole number is one node, so "x^12" raises 12 */
        while (p->at - at < 64 && (is_digit(p->src[p->at]) || (p->src[p->at] == '.' && is_digit(p->src[p->at + 1])))) p->at++;
        const int n = new_node(p, FN_TEXT, FC_ORD);
        if (n < 0) return -1;
        p->nodes[n].cp = at;
        p->nodes[n].len = (short)(p->at - at);
        if (p->bold > 0) p->nodes[n].flags = FNF_BOLD;
        return n;
    }
    const bool pair = next == '=' || (c == '-' && next == '>');   /* <= >= != -> */
    switch (c) {
    case '{': return parse_row(p, '}');
    case '(': return new_fence(p, FF_ROUND, FF_ROUND, parse_row(p, ')'));
    case '[': return new_fence(p, FF_SQUARE, FF_SQUARE, parse_row(p, ']'));
    case '|': return new_fence(p, FF_BAR, FF_BAR, parse_row(p, '|'));
    case '}': case ')': case ']': return fail(p, at, "a closing bracket has no opening one");
    case '^': case '_': case '\'': return fail(p, at, "nothing stands before this to raise or lower");
    case '\\': return parse_command(p);
    case '~': {
        const int n = new_node(p, FN_SPACE, FC_ORD);
        if (n >= 0) p->nodes[n].cp = 34;
        return n;
    }
    case '+': return new_sym(p, '+', FC_BIN, 0);
    case '-': if (pair) p->at++;
              return pair ? new_sym(p, 0x2192, FC_REL, 0) : new_sym(p, 0x2212, FC_BIN, 0);
    case '=': return new_sym(p, '=', FC_REL, 0);
    case '<': if (pair) p->at++;
              return new_sym(p, pair ? 0x2264 : '<', FC_REL, 0);
    case '>': if (pair) p->at++;
              return new_sym(p, pair ? 0x2265 : '>', FC_REL, 0);
    case '!': if (pair) p->at++;
              return new_sym(p, pair ? 0x2260 : '!', pair ? FC_REL : FC_ORD, 0);
    case ',': case ';': return new_sym(p, c, FC_PUNCT, 0);
    default:  break;
    }
    if ((unsigned char)c < 32 || (unsigned char)c > 126) return fail(p, at, "only plain ASCII characters are read");
    return new_sym(p, c, FC_ORD, 0);   /* / : * . ? and the like: themselves */
}

/* What is raised and lowered on 'base': ^ and _ with their arguments, and
 * primes. Returns 'base' itself when there is nothing. */
static int parse_scripts(FormulaParse *p, int base)
{
    int sup = -1, sub = -1, primes = 0;
    for (;;) {
        skip_spaces(p);
        const char c = p->src[p->at];
        if (c == '\'') {
            if (sup >= 0) return fail(p, p->at, "a prime goes before what is raised");
            primes++;
            p->at++;
        } else if (c == '^' || c == '_') {
            if ((c == '^' ? sup : sub) >= 0) return fail(p, p->at, "raised or lowered twice: use braces");
            p->at++;
            const int arg = parse_arg(p);
            if (arg < 0) return -1;
            if (c == '^') sup = arg;
            else sub = arg;
        } else {
            break;
        }
    }
    if (sup < 0 && sub < 0 && primes == 0) return base;
    const int n = new_node(p, FN_SCRIPTS, (FormulaClass)p->nodes[base].cls);
    if (n < 0) return -1;
    p->nodes[n].first = (short)base;
    p->nodes[n].a = (short)sup;
    p->nodes[n].b = (short)sub;
    p->nodes[n].open = (unsigned char)SDL_min(primes, 3);
    return n;
}

/* ONE thing and, with 'scripts', what is raised or lowered on it. '*ended'
 * is set when the row's 'stop' (or the markup's end) came instead; -1 with
 * an error noted when it cannot be read. */
static int parse_atom(FormulaParse *p, int stop, bool scripts, bool *ended)
{
    for (;;) {
        skip_spaces(p);
        if (p->src[p->at] == '\0' || at_stop(p, stop)) {
            *ended = true;
            return -1;
        }
        const int base = parse_plain(p);
        if (base == -2) {   /* \left or \right: nothing; an argument must not end on it */
            if (stop == 1) return fail(p, p->at, "something is missing here");
            continue;
        }
        if (base < 0) return -1;
        return !scripts || p->nodes[base].kind == FN_SPACE ? base : parse_scripts(p, base);
    }
}

bool formula_parse(FormulaParse *p, const char *markup)
{
    p->src = markup != NULL ? markup : "";
    p->at = p->count = p->depth = p->bold = 0;
    p->error = NULL;
    p->error_at = -1;
    p->root = -1;
    if (p->src[0] == '\0') {
        (void)fail(p, 0, "there is no formula");
        return false;
    }
    p->root = parse_row(p, 0);
    if (p->root >= 0 && p->nodes[p->root].first < 0) p->root = fail(p, 0, "there is no formula");
    return p->root >= 0;
}

bool formula_check(const char *markup, const char **error, int *error_at)
{
    /* 'static' would make this function unsafe to call from two threads;
     * the tree is small enough (about 5 KB) for the stack. */
    FormulaParse p;
    const bool ok = formula_parse(&p, markup);
    if (error != NULL) *error = p.error;
    if (error_at != NULL) *error_at = p.error_at;
    return ok;
}
