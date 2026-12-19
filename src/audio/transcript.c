/* =============================================================================
 * audio/transcript.c: reading a clip's timed words; finding a phrase
 * (transcript.h)
 *
 * THE JSON READER keeps a cursor (where it is, where the text ends) and never
 * looks past the end: the text need not end in a zero. It knows four things:
 * white space, a string (with its escapes), a number, and how to step over a
 * value it has no use for (a string; or brackets counted until they close,
 * strings inside them skipped whole so a bracket in a sentence does not
 * count). Anything it does not expect ends the reading with "no transcript".
 * ============================================================================= */
#include <SDL3/SDL.h>
#include "audio/transcript.h"
#include "core/paths.h"

/* ---- Plain words ----------------------------------------------------------------- */

static bool plain_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

/* Is 'c' white space, or the text's end? */
static bool gap_char(char c)
{
    return c == '\0' || c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/* The next word of the text at '*at' in its plain form (transcript.h), and
 * '*at' moved past it; false when no word is left. '*stop' (may be NULL):
 * the word ends a sentence, its marks up to the next space holding . ? or !
 * ("end." and "end?)" do; "5.2" and "e.g" do not: a letter or digit
 * follows the mark). */
static bool next_word(const char **at, char out[TRANSCRIPT_WORD], bool *stop)
{
    const char *c = *at;
    for (;;) {
        while (*c != '\0' && !plain_char(*c) && *c != '\'') c++;
        if (*c == '\0') break;
        int n = 0;
        for (; plain_char(*c) || *c == '\''; c++) {
            if (*c != '\'' && n < TRANSCRIPT_WORD - 1) out[n++] = (char)SDL_tolower((unsigned char)*c);
        }
        if (n > 0) {   /* (apostrophes alone are no word) */
            out[n] = '\0';
            *at = c;
            if (stop != NULL) {
                bool mark = false;
                const char *k = c;
                for (; !gap_char(*k) && !plain_char(*k) && *k != '\''; k++) mark |= *k == '.' || *k == '?' || *k == '!';
                *stop = mark && gap_char(*k);
            }
            return true;
        }
    }
    *at = c;
    return false;
}

/* Adds the words of 'text' to the transcript, all starting at 'start' and
 * ending at 'end' (one spoken word may be several plain ones: "forty-one").
 * False when they do not all fit. */
static bool add_words(Transcript *t, const char *text, float start, float end)
{
    char word[TRANSCRIPT_WORD];
    bool stop = false;
    while (next_word(&text, word, &stop)) {
        if (t->count >= TRANSCRIPT_WORDS) return false;
        SDL_zeroa(t->word[t->count]);   /* the whole slot, so two transcripts of the same words are the same bytes */
        SDL_strlcpy(t->word[t->count], word, sizeof t->word[t->count]);
        t->start[t->count] = start;
        t->end[t->count] = SDL_max(end, start);
        t->stop[t->count] = stop;
        t->count++;
    }
    return true;
}

bool transcript_from_text(Transcript *t, const char *text, float pace)
{
    SDL_zerop(t);
    if (text == NULL) return true;
    const bool all = add_words(t, text, 0.0f, 0.0f);
    for (int k = 0; k < t->count; k++) {
        t->start[k] = (float)k * pace;
        t->end[k] = (float)(k + 1) * pace;
    }
    t->seconds = (float)t->count * pace;
    return all;
}

int transcript_find(const Transcript *t, const char *phrase, int from, int *length)
{
    enum { PHRASE_WORDS = 16 };
    char want[PHRASE_WORDS][TRANSCRIPT_WORD];
    int n = 0;
    if (phrase != NULL) {
        while (n < PHRASE_WORDS && next_word(&phrase, want[n], NULL)) n++;
        char more[TRANSCRIPT_WORD];
        if (n == PHRASE_WORDS && next_word(&phrase, more, NULL)) n = 0;   /* too long to be a cue: found nowhere */
    }
    if (length != NULL) *length = n;
    if (n == 0) return -1;
    for (int at = SDL_max(from, 0); at + n <= t->count; at++) {
        int k = 0;
        while (k < n && SDL_strcmp(t->word[at + k], want[k]) == 0) k++;
        if (k == n) return at;
    }
    return -1;
}

/* ---- The JSON reader -------------------------------------------------------------- */

typedef struct Cursor {
    const char *at, *end;
} Cursor;

static void skip_space(Cursor *c)
{
    while (c->at < c->end && (*c->at == ' ' || *c->at == '\t' || *c->at == '\n' || *c->at == '\r')) c->at++;
}

/* Steps over white space, then over the character 'want'; false if something else is there. */
static bool take(Cursor *c, char want)
{
    skip_space(c);
    if (c->at >= c->end || *c->at != want) return false;
    c->at++;
    return true;
}

/* The character after the white space, not stepped over (0 at the end). */
static char peek(Cursor *c)
{
    skip_space(c);
    return c->at < c->end ? *c->at : '\0';
}

/* A string, its escapes undone, into 'out' ('size' bytes; NULL: only stepped
 * over; what does not fit is dropped). A character past ASCII written as
 * \uXXXX becomes '?': the words compared are plain ASCII. False when it is
 * not a string or does not end. */
static bool string(Cursor *c, char *out, size_t size)
{
    if (!take(c, '"')) return false;
    size_t n = 0;
    while (c->at < c->end) {
        char ch = *c->at++;
        if (ch == '"') {
            if (out != NULL && size > 0) out[SDL_min(n, size - 1)] = '\0';
            return true;
        }
        if ((unsigned char)ch < 0x20) return false;   /* a raw control character: not JSON */
        if (ch == '\\') {
            if (c->at >= c->end) return false;
            const char e = *c->at++;
            if (e == 'u') {
                unsigned code = 0;
                for (int k = 0; k < 4; k++) {
                    if (c->at >= c->end || !SDL_isxdigit((unsigned char)*c->at)) return false;
                    const char h = (char)SDL_tolower((unsigned char)*c->at++);
                    code = code * 16 + (unsigned)(h <= '9' ? h - '0' : h - 'a' + 10);
                }
                ch = code >= 0x20 && code < 0x7f ? (char)code : code < 0x20 ? ' ' : '?';
            } else if (e == '"' || e == '\\' || e == '/') {
                ch = e;
            } else if (e == 'b' || e == 'f' || e == 'n' || e == 'r' || e == 't') {
                ch = ' ';
            } else {
                return false;
            }
        }
        if (out != NULL && n + 1 < size) out[n] = ch;
        n++;
    }
    return false;   /* the text ended inside the string */
}

/* A number; false when none is there or it is not finite. */
static bool number(Cursor *c, double *out)
{
    skip_space(c);
    char text[40];
    size_t n = 0;
    while (c->at < c->end && n + 1 < sizeof text &&
           ((*c->at >= '0' && *c->at <= '9') || *c->at == '-' || *c->at == '+' || *c->at == '.' || *c->at == 'e' || *c->at == 'E')) {
        text[n++] = *c->at++;
    }
    text[n] = '\0';
    if (n == 0 || !((text[0] >= '0' && text[0] <= '9') || text[0] == '-')) return false;
    char *rest = NULL;
    const double v = SDL_strtod(text, &rest);
    if (rest == NULL || *rest != '\0' || !(v == v) || v > 1e30 || v < -1e30) return false;
    *out = v;
    return true;
}

/* Steps over one value of any kind. */
static bool skip_value(Cursor *c)
{
    const char first = peek(c);
    if (first == '"') return string(c, NULL, 0);
    if (first == '{' || first == '[') {
        int depth = 0;
        while (c->at < c->end) {
            const char ch = *c->at;
            if (ch == '"') {
                if (!string(c, NULL, 0)) return false;
                continue;
            }
            c->at++;
            if (ch == '{' || ch == '[') depth++;
            else if ((ch == '}' || ch == ']') && --depth == 0) return true;
        }
        return false;   /* never closed */
    }
    /* true, false, null or a number: up to what ends it. */
    const char *from = c->at;
    while (c->at < c->end && *c->at != ',' && *c->at != '}' && *c->at != ']' && *c->at != ' ' && *c->at != '\t' &&
           *c->at != '\n' && *c->at != '\r' && *c->at != '"' && *c->at != '{' && *c->at != '[' && *c->at != ':') {
        c->at++;
    }
    return c->at > from;
}

/* One entry of "words": { "word": "Look", "start": 0.0, "end": 0.38 } ("end" may be left out). */
static bool word_entry(Cursor *c, Transcript *t)
{
    char word[64] = "", key[16];
    double start = -1.0, end = -1.0;
    bool has_word = false, has_start = false;
    if (!take(c, '{')) return false;
    if (peek(c) != '}') {
        do {
            if (!string(c, key, sizeof key) || !take(c, ':')) return false;
            if (SDL_strcmp(key, "word") == 0) {
                if (!string(c, word, sizeof word)) return false;
                has_word = true;
            } else if (SDL_strcmp(key, "start") == 0) {
                if (!number(c, &start)) return false;
                has_start = true;
            } else if (SDL_strcmp(key, "end") == 0 && (peek(c) == '-' || (peek(c) >= '0' && peek(c) <= '9'))) {
                if (!number(c, &end)) return false;   /* (any other value, null say, is stepped over: no end known) */
            } else if (!skip_value(c)) {
                return false;
            }
        } while (peek(c) == ',' && take(c, ','));
    }
    if (!take(c, '}') || !has_word || !has_start) return false;
    /* A time before the clip, or before the word that came first: not a transcript to trust. */
    if (start < 0.0 || start > 36000.0 || (t->count > 0 && (float)start < t->start[t->count - 1])) return false;
    return add_words(t, word, (float)start, (float)SDL_min(SDL_max(end, start), 36000.0));
}

static bool word_list(Cursor *c, Transcript *t)
{
    if (!take(c, '[')) return false;
    if (peek(c) == ']') return take(c, ']');
    do {
        if (!word_entry(c, t)) return false;
    } while (peek(c) == ',' && take(c, ','));
    return take(c, ']');
}

static bool object(Cursor *c, Transcript *t)
{
    bool has_words = false;
    char key[16];
    if (!take(c, '{')) return false;
    if (peek(c) != '}') {
        do {
            if (!string(c, key, sizeof key) || !take(c, ':')) return false;
            if (SDL_strcmp(key, "words") == 0) {
                if (has_words || !word_list(c, t)) return false;   /* (said twice: which would it be?) */
                has_words = true;
            } else if (SDL_strcmp(key, "seconds") == 0) {
                double seconds = 0.0;
                if (!number(c, &seconds) || seconds < 0.0) return false;
                t->seconds = (float)seconds;
            } else if (!skip_value(c)) {
                return false;
            }
        } while (peek(c) == ',' && take(c, ','));
    }
    if (!take(c, '}')) return false;
    return has_words && t->count > 0 && peek(c) == '\0' && c->at >= c->end;   /* and nothing after it */
}

bool transcript_parse(Transcript *t, const char *json, size_t size)
{
    SDL_zerop(t);
    if (json == NULL) return false;
    Cursor c = { json, json + size };
    if (object(&c, t)) return true;
    SDL_zerop(t);
    return false;
}

bool transcript_load(Transcript *t, const char *path)
{
    enum { LARGEST = 1 << 20 };   /* a transcript is some 15 KB: a megabyte of one is something else */
    SDL_zerop(t);
    if (path == NULL || path[0] == '\0') return false;
    char full[1024];
    const bool absolute = path[0] == '/' || path[0] == '\\' || (SDL_isalpha((unsigned char)path[0]) && path[1] == ':');
    if (absolute) {
        if (SDL_strlcpy(full, path, sizeof full) >= sizeof full) return false;
    } else if (!asset_path(full, sizeof full, path)) {
        return false;
    }
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(full, &info) || info.type != SDL_PATHTYPE_FILE || info.size > LARGEST) return false;
    size_t size = 0;
    char *json = SDL_LoadFile(full, &size);
    if (json == NULL) return false;
    const bool read = transcript_parse(t, json, size);
    SDL_free(json);
    return read;
}
