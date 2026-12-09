/* =============================================================================
 * render/sdffont_wrap.c: breaking a text into lines for the real font
 * (see sdffont.h: sdffont_wrap)
 *
 * The real font is PROPORTIONAL and KERNED: a line's width is not the sum
 * of its words' widths (the space before a word may be kerned against its
 * first letter), so the only honest measure of "these bytes as one line"
 * is sdffont_text_width of exactly those bytes. That function wants a C
 * string, and a line is a piece of the middle of one, so each candidate
 * line is copied into a small array on the stack with a '\0' after it and
 * measured there. Nothing is allocated, and the text is only read.
 *
 * The lines are found GREEDILY: a line takes words while the line with
 * the next word still fits; the first word that does not starts the next
 * line. A word too wide for a line of its own is cut letter by letter.
 * ============================================================================= */

#include "render/sdffont.h"

#include <SDL3/SDL.h>

/* The width of text[start .. end - 1] as one line. */
static float piece_width(SdfFace face, const char *text, int start, int end, float size, int flags)
{
    char line[SDFFONT_WRAP_LINE_BYTES + 1];   /* + 1: room for the '\0' */
    const int length = SDL_min(end - start, SDFFONT_WRAP_LINE_BYTES);
    SDL_memcpy(line, text + start, (size_t)length);
    line[length] = '\0';
    return sdffont_text_width(face, line, size, flags);
}

/* Does text[start .. end - 1] fit one line? */
static bool fits(SdfFace face, const char *text, int start, int end, float size, float max_width, int flags)
{
    if (end - start > SDFFONT_WRAP_LINE_BYTES) return false;
    return max_width <= 0.0f || piece_width(face, text, start, end, size, flags) <= max_width;
}

/* Where the UTF-8 character starting at text[at] ends (the index after it). */
static int next_char(const char *text, int at)
{
    const char *p = text + at;
    (void)sdffont_utf8_next(&p);   /* moves p past one character, never past the '\0' */
    return (int)(p - text);
}

/* Can a long word be broken just after 'c' (a dash, a slash, an
 * underscore, a stop, a comma, a closing bracket)? */
static bool breaks_after(char c)
{
    return c == '-' || c == '/' || c == '_' || c == '.' || c == ',' || c == ')' || c == ']' || c == '=';
}

/* A word too wide for a line, starting the line at 'start' with its first
 * letter at 'word': the index after the last character that still fits
 * (at least one character is taken, or nothing would ever move on). When
 * what fits has a place to break SENSIBLY in it (just after a dash, a
 * slash ...: breaks_after), past its first two letters, it breaks there
 * instead: "kg/m^3" goes to the next line as "m^3", not as "^3". */
static int hard_break(SdfFace face, const char *text, int start, int word, float size, float max_width, int flags)
{
    int end = next_char(text, word);
    while (text[end] != '\0' && text[end] != ' ' && text[end] != '\n') {
        const int more = next_char(text, end);
        if (!fits(face, text, start, more, size, max_width, flags)) break;
        end = more;
    }
    if (text[end] == '\0' || text[end] == ' ' || text[end] == '\n') return end;   /* the whole word fitted after all */
    for (int at = end - 1; at > word + 1; at--) {
        if (breaks_after(text[at])) return at + 1;
    }
    return end;
}

int sdffont_wrap(SdfFace face, const char *text, float size, float max_width, int flags, SdfSpan *out, int max_spans)
{
    if (text == NULL) return 0;
    int lines = 0;
    int at = 0;   /* where the next line starts */
    while (text[at] != '\0') {
        const int start = at;
        int end = start;   /* the line so far is text[start .. end - 1] */
        for (;;) {
            int word = end;
            while (text[word] == ' ') word++;   /* the spaces before the next word */
            if (text[word] == '\0' || text[word] == '\n') {
                at = text[word] == '\n' ? word + 1 : word;   /* the line's own end: its trailing spaces are dropped */
                break;
            }
            int word_end = word;
            while (text[word_end] != '\0' && text[word_end] != ' ' && text[word_end] != '\n') word_end++;
            if (fits(face, text, start, word_end, size, max_width, flags)) {
                end = word_end;   /* the word joins the line */
                continue;
            }
            if (end > start) {
                at = word;        /* the line is full: this word starts the next one */
            } else {
                end = hard_break(face, text, start, word, size, max_width, flags);
                at = end;
            }
            break;
        }
        if (lines < max_spans && out != NULL) out[lines] = (SdfSpan){ start, end - start };
        lines++;
    }
    return lines;
}
