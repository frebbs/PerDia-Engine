/* =============================================================================
 * systems/lineparse.c: pieces of a text-file reader (see lineparse.h)
 * ============================================================================= */

#include "systems/lineparse.h"

#include <SDL3/SDL.h>

void lineparse_init(LineParse *lp, char *error, size_t error_size)
{
    *lp = (LineParse){ .error = error, .error_size = error_size };
    if (error != NULL && error_size > 0) error[0] = '\0';
}

bool lineparse_fail(LineParse *lp, const char *fmt, ...)
{
    if (!lp->failed && lp->error != NULL && lp->error_size > 0) {
        const int used = SDL_snprintf(lp->error, lp->error_size, "line %d: ", lp->line);
        if (used > 0 && (size_t)used < lp->error_size) {
            va_list args;   /* the "..." arguments, handed on to vsnprintf */
            va_start(args, fmt);
            SDL_vsnprintf(lp->error + used, lp->error_size - (size_t)used, fmt, args);
            va_end(args);
        }
    }
    lp->failed = true;
    return false;
}

bool lineparse_next_line(LineParse *lp, const char **at, char *line, size_t size, bool *too_long)
{
    const char *p = *at;
    *too_long = false;
    if (size == 0) return false;
    line[0] = '\0';
    if (*p == '\0') return false;
    size_t n = 0;
    bool comment = false;
    bool quoted = false;   /* inside "double quotes": a '#' there is text */
    while (*p != '\0' && *p != '\n') {
        if (!quoted && *p == '#') comment = true;
        if (!comment) {
            if (*p == '"') quoted = !quoted;
            /* Inside quotes a backslash keeps the next character (\" or \\): copy both. */
            const int take = (quoted && *p == '\\' && p[1] != '\0' && p[1] != '\n') ? 2 : 1;
            for (int k = 0; k < take; k++) {
                if (n < size - 1) line[n++] = p[k];
                else *too_long = true;
            }
            p += take - 1;
        }
        p++;
    }
    if (*p == '\n') p++;
    line[n] = '\0';
    *at = p;
    lp->line++;
    return true;
}

char *lineparse_word(char **rest)
{
    char *at = *rest;
    if (at == NULL) return NULL;
    while (*at == ' ' || *at == '\t' || *at == '\r') at++;
    if (*at == '\0') return NULL;
    char *word = at;
    while (*at != '\0' && *at != ' ' && *at != '\t' && *at != '\r') at++;
    if (*at != '\0') *at++ = '\0';
    *rest = at;
    return word;
}

char lineparse_peek(const char *rest)
{
    if (rest == NULL) return '\0';
    while (*rest == ' ' || *rest == '\t' || *rest == '\r') rest++;
    return *rest;
}

char *lineparse_quoted(LineParse *lp, char **rest)
{
    if (lineparse_peek(*rest) != '"') {
        (void)lineparse_fail(lp, "a text in \"quotes\" is missing");
        return NULL;
    }
    char *at = *rest;
    while (*at != '"') at++;
    at++;                    /* past the opening quote */
    char *text = at;         /* the text starts here ... */
    char *out = at;          /* ... and is rewritten here, never ahead of 'at' */
    for (;;) {
        char c = *at;
        if (c == '\0') {
            (void)lineparse_fail(lp, "the text's closing quote is missing");
            return NULL;
        }
        at++;
        if (c == '"') break;
        if (c == '\\') {
            c = *at;
            if (c != '"' && c != '\\') {
                (void)lineparse_fail(lp, "only \\\" and \\\\ may follow a backslash");
                return NULL;
            }
            at++;
        }
        *out++ = c;
    }
    *out = '\0';   /* 'out' is behind 'at': the closing quote or earlier, never past it */
    *rest = at;
    return text;
}

char *lineparse_item(char **rest)
{
    char *item = *rest;
    if (item == NULL || *item == '\0') return NULL;
    char *comma = SDL_strchr(item, ',');
    if (comma != NULL) {
        *comma = '\0';
        *rest = comma + 1;
    } else {
        *rest = NULL;
    }
    return item;
}

bool lineparse_whole(const char *text, int *out)
{
    char *end = NULL;
    const long v = SDL_strtol(text, &end, 10);
    if (end == text || *end != '\0' || v < -100000 || v > 100000) return false;
    *out = (int)v;
    return true;
}

bool lineparse_decimal(const char *text, float *out)
{
    char *end = NULL;
    const double v = SDL_strtod(text, &end);
    if (end == text || *end != '\0' || !(v == v) || v < -1.0e6 || v > 1.0e6) return false;   /* (v == v) is false for NaN */
    *out = (float)v;
    return true;
}

int lineparse_key(const char *word, const char *const *keys, int count)
{
    for (int i = 0; i < count; i++) {
        if (SDL_strcmp(word, keys[i]) == 0) return i;
    }
    return -1;
}
